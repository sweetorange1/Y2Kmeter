// ============================================================================
// source/preset/Y2KWorkshopWeb.cpp
//   Pure JUCE HTTP implementation of the cross-platform Community Web Workshop
//   backend (zero Steamworks dependencies).
// ============================================================================
#include "source/preset/Y2KWorkshopWeb.h"
#include "source/preset/DeskShortCode.h"
#include "source/ui/UiPrefs.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace y2k::workshop_web
{

namespace
{
    struct CachedItemMeta
    {
        juce::String codeId;
        juce::String title;
        juce::String authorName;
        juce::String packageUrl;
        juce::String packageSha256;
        juce::String shortCode;
        juce::String thumbUrl;
        juce::String steamUrl;
        juce::String kind;
        juce::int64  packageBytes = 0;
        uint32_t     updatedAt    = 0;
    };

    juce::String resolveDefaultBaseUrl()
    {
        auto env = juce::SystemStats::getEnvironmentVariable ("Y2K_WORKSHOP_BASE_URL", "").trim();
        while (env.endsWithChar ('/'))
            env = env.dropLastCharacters (1);
        if (env.startsWithIgnoreCase ("http://") || env.startsWithIgnoreCase ("https://"))
            return env;
        return "https://iisaacbeats.cn";
    }

    struct WorkerEntry
    {
        std::thread                        thread;
        std::shared_ptr<std::atomic<bool>> done;
    };

    struct WebWorkshopState
    {
        std::mutex                                         mutex;
        std::mutex                                         streamsMutex;
        juce::String                                       baseUrl { resolveDefaultBaseUrl() };
        juce::File                                         cacheRootOverride;
        std::unordered_map<uint64_t, CachedItemMeta>       itemIndex;
        std::unordered_map<uint64_t, juce::String>         submissionIdToCode;
        std::unordered_map<uint64_t, juce::String>         lastDownloadErrors;
        std::unordered_set<uint64_t>                       downloadingIds;
        std::unordered_set<uint64_t>                       cancelledUnsubscribeIds;
        std::atomic<bool>                                  shuttingDown  { false };
        std::atomic<uint64_t>                              generation    { 1 };
        std::atomic<int>                                   lifecycleRefs { 0 };
        std::atomic<bool>                                  uploadActive  { false };
        std::atomic<int>                                   uploadStage   { 0 };
        std::vector<WorkerEntry>                           workers;
        std::vector<std::shared_ptr<juce::WebInputStream>> activeStreams;

        void cancelAllActiveStreams()
        {
            std::vector<std::shared_ptr<juce::WebInputStream>> snap;
            {
                std::lock_guard<std::mutex> lk (streamsMutex);
                snap = activeStreams;
            }
            for (auto& s : snap)
                if (s != nullptr)
                    s->cancel();
        }

        void joinAllWorkers()
        {
            std::vector<WorkerEntry> toJoin;
            {
                std::lock_guard<std::mutex> lk (mutex);
                toJoin.swap (workers);
            }
            for (auto& w : toJoin)
                if (w.thread.joinable())
                    w.thread.join();
        }

        ~WebWorkshopState()
        {
            shuttingDown.store (true, std::memory_order_release);
            cancelAllActiveStreams();
            std::vector<WorkerEntry> stray;
            {
                std::lock_guard<std::mutex> lk (mutex);
                stray.swap (workers);
            }
            // Never join inside static destructor (Windows DllMain DLL_PROCESS_DETACH holds LdrpLoaderLock).
            // Clean callers invoke releaseClientLifecycle() / shutdown() before unload.
            for (auto& w : stray)
                if (w.thread.joinable())
                    w.thread.detach();
        }
    };

    WebWorkshopState& state()
    {
        static WebWorkshopState s;
        return s;
    }

    struct ScopedActiveStream
    {
        std::shared_ptr<juce::WebInputStream> stream;
        bool registered = false;

        explicit ScopedActiveStream (std::shared_ptr<juce::WebInputStream> s)
            : stream (std::move (s))
        {
            auto& st = state();
            std::lock_guard<std::mutex> lk (st.streamsMutex);
            if (! st.shuttingDown.load (std::memory_order_acquire) && stream != nullptr)
            {
                st.activeStreams.push_back (stream);
                registered = true;
            }
        }

        ~ScopedActiveStream()
        {
            if (! registered)
                return;
            auto& st = state();
            std::lock_guard<std::mutex> lk (st.streamsMutex);
            st.activeStreams.erase (
                std::remove_if (st.activeStreams.begin(), st.activeStreams.end(),
                                [this] (const auto& sp) { return sp.get() == stream.get(); }),
                st.activeStreams.end());
        }
    };

    // Minimal FIPS 180-4 SHA-256 (zero external crypto dependencies) for
    // verifying downloaded .y2kpkg.zip integrity against package_sha256.
    juce::String computeSha256Hex (const void* data, size_t len)
    {
        static constexpr uint32_t kK[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        auto rotr = [] (uint32_t x, uint32_t n) noexcept -> uint32_t { return (x >> n) | (x << (32u - n)); };

        uint32_t h[8] = {
            0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
        };

        auto processBlock = [&] (const uint8_t* blk) noexcept
        {
            uint32_t w[64];
            for (int i = 0; i < 16; ++i)
                w[i] = ((uint32_t) blk[i * 4] << 24)
                     | ((uint32_t) blk[i * 4 + 1] << 16)
                     | ((uint32_t) blk[i * 4 + 2] << 8)
                     | ((uint32_t) blk[i * 4 + 3]);
            for (int i = 16; i < 64; ++i)
            {
                const uint32_t s0 = rotr (w[i - 15], 7) ^ rotr (w[i - 15], 18) ^ (w[i - 15] >> 3);
                const uint32_t s1 = rotr (w[i - 2], 17) ^ rotr (w[i - 2], 19) ^ (w[i - 2] >> 10);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            }
            uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
            for (int i = 0; i < 64; ++i)
            {
                const uint32_t S1 = rotr (e, 6) ^ rotr (e, 11) ^ rotr (e, 25);
                const uint32_t ch = (e & f) ^ ((~e) & g);
                const uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
                const uint32_t S0 = rotr (a, 2) ^ rotr (a, 13) ^ rotr (a, 22);
                const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                const uint32_t t2 = S0 + maj;
                hh = g; g = f; f = e; e = d + t1;
                d = c; c = b; b = a; a = t1 + t2;
            }
            h[0] += a; h[1] += b; h[2] += c; h[3] += d;
            h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
        };

        const auto* bytes = static_cast<const uint8_t*> (data);
        size_t offset = 0;
        while (offset + 64 <= len)
        {
            processBlock (bytes + offset);
            offset += 64;
        }

        uint8_t tail[128] = {};
        const size_t rem = len - offset;
        if (rem > 0 && bytes != nullptr)
            std::memcpy (tail, bytes + offset, rem);
        tail[rem] = 0x80u;
        const size_t totalPad = (rem < 56) ? 64 : 128;
        const uint64_t bitLen = static_cast<uint64_t> (len) * 8ull;
        for (int i = 0; i < 8; ++i)
            tail[totalPad - 1 - i] = static_cast<uint8_t> ((bitLen >> (i * 8)) & 0xffu);
        processBlock (tail);
        if (totalPad == 128)
            processBlock (tail + 64);

        static constexpr char kHex[] = "0123456789abcdef";
        char out[65] = {};
        for (int i = 0; i < 8; ++i)
        {
            for (int j = 0; j < 8; ++j)
                out[i * 8 + j] = kHex[(h[i] >> ((7 - j) * 4)) & 0xfu];
        }
        return juce::String (out, 64);
    }

    bool isAllowedUrlAgainstBase (const juce::String& base, const juce::String& candidate)
    {
        const auto s = candidate.trim();
        if (s.isEmpty() || s.containsAnyOf ("\r\n"))
            return false;

        const bool isHttps = s.startsWithIgnoreCase ("https://");
        const bool isHttp  = s.startsWithIgnoreCase ("http://");
        if (! isHttps && ! isHttp)
            return false;

        // Reject userinfo ("https://user@evil.host/")
        const int schemeEnd = s.indexOf ("://");
        const int pathStart = s.indexOfChar (schemeEnd + 3, '/');
        const auto authority = (pathStart > 0) ? s.substring (schemeEnd + 3, pathStart)
                                               : s.substring (schemeEnd + 3);
        if (authority.isEmpty() || authority.containsChar ('@'))
            return false;

        const juce::URL candUrl (s);
        const auto candScheme = candUrl.getScheme().toLowerCase();
        const auto candDomain = candUrl.getDomain().toLowerCase();
        const int  candPort   = candUrl.getPort();
        if (candDomain.isEmpty())
            return false;

        // Same-origin as configured baseUrl (covers https://iisaacbeats.cn in prod
        // AND http://127.0.0.1:<port> when CTest overrides baseUrl).
        if (base.isNotEmpty())
        {
            const juce::URL baseUrlObj (base.trim());
            if (candScheme == baseUrlObj.getScheme().toLowerCase()
                && candDomain == baseUrlObj.getDomain().toLowerCase()
                && candPort == baseUrlObj.getPort())
            {
                return true;
            }
        }

        // External absolute URLs MUST be HTTPS and on our official domain or Steam CDN allowlist.
        if (candScheme != "https")
            return false;

        if (candDomain == "iisaacbeats.cn" || candDomain.endsWith (".iisaacbeats.cn"))
            return true;

        static const char* const kAllowedCdnHosts[] = {
            "steamuserimages-a.akamaihd.net",
            "images.steamusercontent.com",
            "shared.akamai.steamstatic.com",
            "cdn.akamai.steamstatic.com",
            "clan.akamai.steamstatic.com",
            "steamcdn-a.akamaihd.net"
        };
        for (const char* host : kAllowedCdnHosts)
            if (candDomain == host)
                return true;

        return false;
    }

    juce::String resolveUrl (const juce::String& base, const juce::String& relOrAbs)
    {
        const auto s = relOrAbs.trim();
        if (s.isEmpty() || s.containsAnyOf ("\r\n"))
            return {};
        if (s.startsWith ("//"))
            return {}; // Reject protocol-relative redirects to arbitrary hosts
        if (s.startsWithIgnoreCase ("http://") || s.startsWithIgnoreCase ("https://"))
            return isAllowedUrlAgainstBase (base, s) ? s : juce::String {};
        // Reject other schemes like file://, javascript:, ftp://
        if (s.contains ("://"))
            return {};
        auto b = base.trim();
        while (b.endsWithChar ('/'))
            b = b.dropLastCharacters (1);
        const auto joined = s.startsWithChar ('/') ? (b + s) : (b + "/" + s);
        return isAllowedUrlAgainstBase (base, joined) ? joined : juce::String {};
    }

    // Caller MUST already hold state().mutex! Never re-locks state().mutex.
    juce::File getWebWorkshopCacheRootLocked (bool createIfMissing = false)
    {
        juce::File root = state().cacheRootOverride;
        if (root == juce::File {})
        {
            root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                       .getChildFile ("Y2Kmeter")
                       .getChildFile ("workshop_cache")
                       .getChildFile ("web");
        }
        if (createIfMissing)
            root.createDirectory();
        return root;
    }

    juce::File getItemsCacheDir (bool createIfMissing = false)
    {
        juce::File root;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            root = getWebWorkshopCacheRootLocked (createIfMissing);
        }
        auto d = root.getChildFile ("items");
        if (createIfMissing)
            d.createDirectory();
        return d;
    }

    juce::File getItemFolderForCode (const juce::String& codeId, bool createParent = false)
    {
        const auto safe = codeId.retainCharacters ("SWsw0123456789");
        return getItemsCacheDir (createParent).getChildFile (safe.isNotEmpty() ? safe : "unknown");
    }

    juce::File getSavedIdsFileLocked()
    {
        return getWebWorkshopCacheRootLocked (false).getChildFile ("saved_ids.json");
    }

    juce::File getMySubmissionsFileLocked()
    {
        return getWebWorkshopCacheRootLocked (false).getChildFile ("my_submissions.json");
    }

    // Persistent random non-PII UUIDv4 voter identifier (never sends device name / PII).
    juce::String getOrCreateVoterIdLocked()
    {
        const auto f = getWebWorkshopCacheRootLocked (true).getChildFile ("voter_id.txt");
        if (f.existsAsFile())
        {
            const auto existing = f.loadFileAsString().trim();
            if (existing.length() >= 16 && existing.length() <= 64
                && existing.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == existing)
            {
                return existing;
            }
        }
        const auto generated = "app-" + juce::Uuid().toDashedString().toLowerCase();
        f.getParentDirectory().createDirectory();
        f.replaceWithText (generated);
        return generated;
    }

    juce::File getSubmissionFolderLocked (const juce::String& subCode, bool createParent = false)
    {
        auto dir = getWebWorkshopCacheRootLocked (createParent).getChildFile ("submissions");
        if (createParent)
            dir.createDirectory();
        const auto safe = subCode.trim().toUpperCase().retainCharacters ("SUB-0123456789ABCDEF");
        return dir.getChildFile (safe.isNotEmpty() ? safe : "UNKNOWN");
    }

    bool copyDirectoryFilesRecursive (const juce::File& srcDir, const juce::File& dstDir)
    {
        if (! srcDir.isDirectory())
            return false;
        dstDir.createDirectory();
        bool ok = true;
        for (const auto& entry : juce::RangedDirectoryIterator (srcDir, false, "*", juce::File::findFilesAndDirectories))
        {
            const auto child = entry.getFile();
            const auto target = dstDir.getChildFile (child.getFileName());
            if (child.isDirectory())
                ok = copyDirectoryFilesRecursive (child, target) && ok;
            else
                ok = child.copyFileTo (target) && ok;
        }
        return ok;
    }

    juce::String findLocalPreviewFileInFolder (const juce::File& folder, const juce::String& hintName = {})
    {
        if (! folder.isDirectory())
            return {};
        if (hintName.isNotEmpty())
        {
            const auto hinted = folder.getChildFile (hintName);
            if (hinted.existsAsFile())
                return hinted.getFullPathName();
        }
        static const char* kCandidates[] = { "preview.png", "preview.jpg", "preview.jpeg", "preview.webp" };
        for (const char* name : kCandidates)
        {
            const auto f = folder.getChildFile (name);
            if (f.existsAsFile())
                return f.getFullPathName();
        }
        return {};
    }

    juce::String kindSlugToTagLabel (const juce::String& kindSlug)
    {
        const auto low = kindSlug.trim().toLowerCase();
        if (low == "palette") return "Palette";
        if (low == "layout")  return "Layout";
        return "Full Setup";
    }

    std::vector<y2k::steam::workshop::ItemId> loadSavedIdsLocked()
    {
        std::vector<y2k::steam::workshop::ItemId> out;
        const auto f = getSavedIdsFileLocked();
        if (! f.existsAsFile())
            return out;
        const auto v = juce::JSON::parse (f.loadFileAsString());
        if (auto* arr = v.getArray())
        {
            for (const auto& el : *arr)
            {
                const auto s = el.toString().trim().toUpperCase();
                if (s.length() >= 2 && (s[0] == 'S' || s[0] == 'W'))
                {
                    const uint64_t raw = (uint64_t) s.substring (1).getLargeIntValue();
                    if (raw > 0)
                        out.push_back (y2k::steam::workshop::encodeCommunityItemId (s[0] == 'S', raw));
                }
            }
        }
        return out;
    }

    void saveSavedIdsLocked (const std::vector<y2k::steam::workshop::ItemId>& ids)
    {
        juce::Array<juce::var> arr;
        std::unordered_set<std::string> seen;
        for (auto id : ids)
        {
            const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
            if (! code.empty() && seen.insert (code).second)
                arr.add (juce::String (code));
        }
        const auto f = getSavedIdsFileLocked();
        f.getParentDirectory().createDirectory();
        f.replaceWithText (juce::JSON::toString (juce::var (arr), true));
    }

    void upsertMySubmissionLocked (const juce::String& oldSubCodeToReplace,
                                   const juce::String& subCode,
                                   const juce::String& title,
                                   const juce::String& description,
                                   const juce::String& kindSlug,
                                   const juce::StringArray& tags,
                                   const juce::String& authorName,
                                   const juce::String& editToken,
                                   const juce::String& previewFileName,
                                   const juce::var& metaVar)
    {
        const auto normNew = subCode.trim().toUpperCase();
        const auto normOld = oldSubCodeToReplace.trim().toUpperCase();
        if (normNew.isEmpty())
            return;

        juce::Array<juce::var> arr;
        const auto f = getMySubmissionsFileLocked();
        if (f.existsAsFile())
        {
            const auto parsed = juce::JSON::parse (f.loadFileAsString());
            if (auto* existing = parsed.getArray())
                arr = *existing;
        }

        juce::String preservedToken = editToken.trim();
        for (int i = arr.size(); --i >= 0;)
        {
            if (auto* o = arr[i].getDynamicObject())
            {
                const auto existingCode = o->getProperty ("sub_code").toString().trim().toUpperCase();
                if (existingCode == normNew || (normOld.isNotEmpty() && existingCode == normOld))
                {
                    if (preservedToken.isEmpty())
                        preservedToken = o->getProperty ("edit_token").toString().trim();
                    arr.remove (i);
                }
            }
        }

        if (normOld.isNotEmpty() && normOld != normNew)
        {
            getSubmissionFolderLocked (normOld, false).deleteRecursively();
            state().submissionIdToCode.erase (y2k::steam::workshop::encodeCommunitySubmissionId (normOld.toStdString()));
        }

        auto obj = std::make_unique<juce::DynamicObject>();
        obj->setProperty ("sub_code",     normNew);
        obj->setProperty ("title",        title);
        obj->setProperty ("description",  description);
        obj->setProperty ("kind",         kindSlug.isNotEmpty() ? kindSlug : juce::String ("full"));
        juce::Array<juce::var> tagsVar;
        for (const auto& t : tags)
            if (t.trim().isNotEmpty())
                tagsVar.add (t.trim());
        obj->setProperty ("tags",         juce::var (tagsVar));
        obj->setProperty ("author_name",  authorName);
        if (preservedToken.isNotEmpty())
            obj->setProperty ("edit_token", preservedToken);
        if (previewFileName.isNotEmpty())
            obj->setProperty ("preview_file", previewFileName);
        if (metaVar.isObject())
            obj->setProperty ("meta", metaVar);
        obj->setProperty ("updated_at",   (juce::int64) juce::Time::currentTimeMillis());

        arr.insert (0, juce::var (obj.release()));
        while (arr.size() > 50)
            arr.removeLast();

        state().submissionIdToCode[y2k::steam::workshop::encodeCommunitySubmissionId (normNew.toStdString())] = normNew;
        f.getParentDirectory().createDirectory();
        f.replaceWithText (juce::JSON::toString (juce::var (arr), true));
    }

    void removeMySubmissionLocked (const juce::String& subCode)
    {
        const auto norm = subCode.trim().toUpperCase();
        if (norm.isEmpty())
            return;

        juce::Array<juce::var> arr;
        const auto f = getMySubmissionsFileLocked();
        if (f.existsAsFile())
        {
            const auto parsed = juce::JSON::parse (f.loadFileAsString());
            if (auto* existing = parsed.getArray())
                arr = *existing;
        }

        for (int i = arr.size(); --i >= 0;)
        {
            if (auto* o = arr[i].getDynamicObject())
                if (o->getProperty ("sub_code").toString().trim().toUpperCase() == norm)
                    arr.remove (i);
        }

        f.getParentDirectory().createDirectory();
        f.replaceWithText (juce::JSON::toString (juce::var (arr), true));
        getSubmissionFolderLocked (norm, false).deleteRecursively();
        state().submissionIdToCode.erase (y2k::steam::workshop::encodeCommunitySubmissionId (norm.toStdString()));
    }

    juce::String findEditTokenForSubmissionLocked (const juce::String& subCode)
    {
        const auto norm = subCode.trim().toUpperCase();
        if (norm.isEmpty())
            return {};
        const auto f = getMySubmissionsFileLocked();
        if (! f.existsAsFile())
            return {};
        const auto parsed = juce::JSON::parse (f.loadFileAsString());
        if (auto* arr = parsed.getArray())
        {
            for (const auto& entry : *arr)
                if (auto* o = entry.getDynamicObject())
                    if (o->getProperty ("sub_code").toString().trim().toUpperCase() == norm)
                        return o->getProperty ("edit_token").toString().trim();
        }
        return {};
    }

    juce::String resolveSubmissionCodeByIdLocked (y2k::steam::workshop::ItemId id)
    {
        if (auto it = state().submissionIdToCode.find (id); it != state().submissionIdToCode.end())
            return it->second;
        const auto f = getMySubmissionsFileLocked();
        if (f.existsAsFile())
        {
            const auto parsed = juce::JSON::parse (f.loadFileAsString());
            if (auto* arr = parsed.getArray())
            {
                for (const auto& entry : *arr)
                {
                    if (auto* o = entry.getDynamicObject())
                    {
                        const auto code = o->getProperty ("sub_code").toString().trim().toUpperCase();
                        if (code.isNotEmpty())
                        {
                            const auto subId = y2k::steam::workshop::encodeCommunitySubmissionId (code.toStdString());
                            state().submissionIdToCode[subId] = code;
                            if (subId == id)
                                return code;
                        }
                    }
                }
            }
        }
        return {};
    }

    juce::Array<juce::var> loadMySubmissionsLocked()
    {
        const auto f = getMySubmissionsFileLocked();
        if (! f.existsAsFile())
            return {};
        const auto parsed = juce::JSON::parse (f.loadFileAsString());
        if (auto* arr = parsed.getArray())
            return *arr;
        return {};
    }

    void postAsyncCallback (std::function<void()> fn)
    {
        if (! fn)
            return;
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            juce::MessageManager::callAsync (std::move (fn));
        else
            fn();
    }

    bool launchWorker (std::function<void()> fn)
    {
        std::vector<WorkerEntry> finishedToJoin;
        {
            auto& st = state();
            std::lock_guard<std::mutex> lk (st.mutex);
            if (st.shuttingDown.load (std::memory_order_acquire))
                return false;

            // Safely reap completed worker threads outside the mutex
            std::vector<WorkerEntry> stillRunning;
            stillRunning.reserve (st.workers.size() + 1);
            for (auto& w : st.workers)
            {
                if (w.done != nullptr && w.done->load (std::memory_order_acquire))
                    finishedToJoin.push_back (std::move (w));
                else
                    stillRunning.push_back (std::move (w));
            }
            st.workers = std::move (stillRunning);

            auto done = std::make_shared<std::atomic<bool>> (false);
            std::thread t ([fn = std::move (fn), done]()
            {
                try { fn(); } catch (...) {}
                done->store (true, std::memory_order_release);
            });
            st.workers.push_back ({ std::move (t), std::move (done) });
        }

        for (auto& w : finishedToJoin)
            if (w.thread.joinable())
                w.thread.join();
        return true;
    }

    struct CancelPollListener final : public juce::WebInputStream::Listener
    {
        uint64_t expectedGen = 0;

        explicit CancelPollListener (uint64_t gen) noexcept : expectedGen (gen) {}

        bool postDataSendProgress (juce::WebInputStream&, int, int) override
        {
            return ! state().shuttingDown.load (std::memory_order_acquire)
                && state().generation.load (std::memory_order_acquire) == expectedGen;
        }
    };

    bool httpGetBytes (const juce::String& fullUrl,
                       juce::MemoryBlock& outBytes,
                       int& outStatus,
                       juce::String& outError,
                       int timeoutMs = 15000,
                       juce::int64 maxBytes = y2k::preset::Limits::kMaxTotalPackageBytes)
    {
        outBytes.reset();
        outStatus = 0;
        if (fullUrl.isEmpty())
        {
            outError = "Blocked invalid or disallowed Workshop URL.";
            return false;
        }
        const uint64_t startGen = state().generation.load (std::memory_order_acquire);
        CancelPollListener cancelListener (startGen);
        auto stream = std::make_shared<juce::WebInputStream> (juce::URL (fullUrl), false);
        stream->withConnectionTimeout (timeoutMs)
               .withNumRedirectsToFollow (4)
               .withExtraHeaders ("User-Agent: Y2Kmeter-Workshop/1.0\r\nAccept: application/json, */*\r\n");

        ScopedActiveStream active (stream);
        if (! active.registered || ! stream->connect (&cancelListener))
        {
            outStatus = stream->getStatusCode();
            outError  = state().shuttingDown.load (std::memory_order_acquire)
                            ? "Cancelled."
                            : "Network request failed (cannot reach server).";
            return false;
        }
        outStatus = stream->getStatusCode();
        char chunk[16384];
        while (! stream->isExhausted())
        {
            if (state().shuttingDown.load (std::memory_order_acquire))
            {
                outError = "Cancelled.";
                return false;
            }
            const int n = stream->read (chunk, (int) sizeof (chunk));
            if (n <= 0)
                break;
            if ((juce::int64) outBytes.getSize() + n > maxBytes)
            {
                outError = "Response exceeded size limit.";
                return false;
            }
            outBytes.append (chunk, (size_t) n);
        }
        return outStatus >= 200 && outStatus < 300;
    }

    bool httpPostJson (const juce::String& fullUrl,
                       const juce::String& jsonBody,
                       juce::String& outResponseText,
                       int& outStatus,
                       juce::String& outError,
                       int timeoutMs = 25000,
                       juce::int64 maxResponseBytes = 256 * 1024)
    {
        outResponseText.clear();
        outStatus = 0;
        if (fullUrl.isEmpty())
        {
            outError = "Blocked invalid or disallowed Workshop URL.";
            return false;
        }
        const uint64_t startGen = state().generation.load (std::memory_order_acquire);
        CancelPollListener cancelListener (startGen);
        juce::URL url = juce::URL (fullUrl).withPOSTData (jsonBody);
        auto stream = std::make_shared<juce::WebInputStream> (url, true);
        stream->withConnectionTimeout (timeoutMs)
               .withNumRedirectsToFollow (2)
               .withExtraHeaders ("User-Agent: Y2Kmeter-Workshop/1.0\r\nContent-Type: application/json\r\nAccept: application/json\r\n");

        ScopedActiveStream active (stream);
        if (! active.registered || ! stream->connect (&cancelListener))
        {
            outStatus = stream->getStatusCode();
            outError  = state().shuttingDown.load (std::memory_order_acquire)
                            ? "Cancelled."
                            : "Network POST failed (cannot reach server).";
            return false;
        }
        outStatus = stream->getStatusCode();
        juce::MemoryBlock respBytes;
        char chunk[8192];
        while (! stream->isExhausted())
        {
            if (state().shuttingDown.load (std::memory_order_acquire))
            {
                outError = "Cancelled.";
                return false;
            }
            const int n = stream->read (chunk, (int) sizeof (chunk));
            if (n <= 0)
                break;
            if ((juce::int64) respBytes.getSize() + n > maxResponseBytes)
            {
                outError = "Server response exceeded size limit.";
                return false;
            }
            respBytes.append (chunk, (size_t) n);
        }
        outResponseText = respBytes.toString();
        return outStatus >= 200 && outStatus < 300;
    }

    y2k::steam::workshop::ItemInfo parseServerItem (const juce::var& v, const juce::String& baseUrl)
    {
        y2k::steam::workshop::ItemInfo info;
        auto* obj = v.getDynamicObject();
        if (obj == nullptr)
            return info;

        const auto codeId = obj->getProperty ("code_id").toString().trim().toUpperCase();
        const bool isSteam = codeId.startsWithChar ('S');
        const uint64_t rawNum = (uint64_t) codeId.substring (1).getLargeIntValue();
        info.id          = y2k::steam::workshop::encodeCommunityItemId (isSteam, rawNum);
        info.title       = obj->getProperty ("title").toString().toStdString();
        info.description = obj->getProperty ("description").toString().toStdString();
        info.authorName  = obj->getProperty ("author_name").toString().toStdString();
        if (info.authorName.empty())
            info.authorName = "Anonymous";

        const auto thumbRel = obj->getProperty ("thumb_url").toString();
        const auto prevRel  = obj->getProperty ("preview_url").toString();
        info.previewUrl     = resolveUrl (baseUrl, thumbRel.isNotEmpty() ? thumbRel : prevRel).toStdString();

        const auto kindStr = obj->getProperty ("kind").toString().trim().toLowerCase();
        if (kindStr == "palette")     info.tags.push_back ("Palette");
        else if (kindStr == "layout") info.tags.push_back ("Layout");
        else                          info.tags.push_back ("Full Setup");

        if ((bool) obj->getProperty ("featured"))
            info.tags.push_back ("Featured");
        if (isSteam)
            info.tags.push_back ("Steam Sync");

        if (auto* tArr = obj->getProperty ("tags").getArray())
        {
            for (const auto& tv : *tArr)
            {
                const auto s = tv.toString().trim().toStdString();
                if (! s.empty())
                    info.tags.push_back (s);
            }
        }

        info.votesUp       = (uint32_t) juce::jmax (0, (int) obj->getProperty ("votes_up"));
        info.subscriptions = (uint64_t) juce::jmax (0, (int) obj->getProperty ("apply_count"))
                           + (uint64_t) juce::jmax (0, (int) obj->getProperty ("steam_subs"));
        info.timeUpdated   = (uint32_t) juce::jmax (0, (int) obj->getProperty ("source_updated_at"));

        // Merge server meta with community metadata fields for UI cards & short-code copy
        juce::DynamicObject::Ptr mergedMeta = new juce::DynamicObject();
        if (auto* mObj = obj->getProperty ("meta").getDynamicObject())
        {
            for (const auto& prop : mObj->getProperties())
                mergedMeta->setProperty (prop.name, prop.value);
        }
        mergedMeta->setProperty ("kind",          kindStr.isNotEmpty() ? kindStr : juce::String ("full"));
        mergedMeta->setProperty ("codeId",        codeId);
        mergedMeta->setProperty ("wksCode",       "Y2K-WKS://" + codeId);
        mergedMeta->setProperty ("shortCode",     obj->getProperty ("short_code").toString());
        mergedMeta->setProperty ("source",        obj->getProperty ("source").toString());
        mergedMeta->setProperty ("featured",      (bool) obj->getProperty ("featured"));
        mergedMeta->setProperty ("steamUrl",      obj->getProperty ("steam_url").toString());
        mergedMeta->setProperty ("packageUrl",    resolveUrl (baseUrl, obj->getProperty ("package_url").toString()));
        mergedMeta->setProperty ("packageSha256", obj->getProperty ("package_sha256").toString());
        info.metadata = juce::JSON::toString (juce::var (mergedMeta.get()), true).toStdString();

        // Cache index entry so subscribe/download knows URL & SHA256
        if (info.id != 0)
        {
            CachedItemMeta cm;
            cm.codeId        = codeId;
            cm.title         = obj->getProperty ("title").toString();
            cm.authorName    = obj->getProperty ("author_name").toString();
            cm.packageUrl    = resolveUrl (baseUrl, obj->getProperty ("package_url").toString());
            cm.packageSha256 = obj->getProperty ("package_sha256").toString();
            cm.shortCode     = obj->getProperty ("short_code").toString();
            cm.thumbUrl      = juce::String::fromUTF8 (info.previewUrl.c_str());
            cm.steamUrl      = obj->getProperty ("steam_url").toString();
            cm.kind          = kindStr;
            cm.packageBytes  = (juce::int64) obj->getProperty ("package_bytes");
            cm.updatedAt     = info.timeUpdated;

            std::lock_guard<std::mutex> lk (state().mutex);
            state().itemIndex[info.id] = std::move (cm);
        }

        // Populate local install state
        const auto itemDir = getItemFolderForCode (codeId);
        if (itemDir.getChildFile ("payload.xml").existsAsFile())
        {
            info.local.installed     = true;
            info.local.installFolder = itemDir.getFullPathName().toStdString();
        }
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            const auto saved = loadSavedIdsLocked();
            info.local.subscribed  = std::find (saved.begin(), saved.end(), info.id) != saved.end();
            info.local.downloading = state().downloadingIds.count (info.id) > 0;
        }
        return info;
    }

    bool ensurePackageMaterialized (const CachedItemMeta& meta,
                                    juce::File& outFolder,
                                    y2k::preset::PresetPackage* outPkg,
                                    juce::String& outError)
    {
        outFolder = getItemFolderForCode (meta.codeId, true);
        const auto shaFile = outFolder.getChildFile (".sha256");

        // Fast cache hit if SHA-256 matches and payload.xml is already unpacked
        if (outFolder.getChildFile ("payload.xml").existsAsFile())
        {
            const bool shaOk = meta.packageSha256.isEmpty()
                            || (shaFile.existsAsFile() && shaFile.loadFileAsString().trim() == meta.packageSha256);
            if (shaOk)
            {
                if (outPkg != nullptr)
                    return y2k::preset::loadPackageFromDirectory (outFolder, *outPkg, outError);
                return true;
            }
        }

        // Download full .y2kpkg.zip if available
        if (meta.packageUrl.isNotEmpty())
        {
            juce::MemoryBlock zipBytes;
            int status = 0;
            if (! httpGetBytes (meta.packageUrl, zipBytes, status, outError))
            {
                if (outError.isEmpty())
                    outError = "Failed to download preset package (HTTP " + juce::String (status) + ").";
                return false;
            }
            if (meta.packageSha256.isNotEmpty())
            {
                const auto actualSha   = computeSha256Hex (zipBytes.getData(), zipBytes.getSize());
                const auto expectedSha = meta.packageSha256.trim().toLowerCase();
                if (! actualSha.equalsIgnoreCase (expectedSha))
                {
                    outError = "Package integrity check failed (SHA-256 mismatch).";
                    return false;
                }
            }
            if (! y2k::preset::unpackPackageZipToDirectory (
                    zipBytes.getData(), zipBytes.getSize(), outFolder, outError))
            {
                return false;
            }
            if (meta.packageSha256.isNotEmpty())
                shaFile.replaceWithText (meta.packageSha256.trim().toLowerCase());
            if (outPkg != nullptr)
                return y2k::preset::loadPackageFromDirectory (outFolder, *outPkg, outError);
            return true;
        }

        // Fallback for short-code-only web submissions
        if (meta.shortCode.isNotEmpty())
        {
            const auto decoded = y2k::preset::decodeDeskShortCode (meta.shortCode);
            if (! decoded.isValid() || decoded.kind != y2k::preset::DecodedShortCodeKind::offlineSetup)
            {
                outError = "Item short code could not be decoded.";
                return false;
            }
            auto pkg = decoded.package;
            if (pkg.title.isEmpty())
                pkg.title = meta.title;
            if (! y2k::preset::writePackageToDirectory (pkg, outFolder, outError))
                return false;
            if (outPkg != nullptr)
            {
                pkg.sourceDir = outFolder;
                *outPkg = std::move (pkg);
            }
            return true;
        }

        outError = "Workshop item has no downloadable package or short code.";
        return false;
    }

    // ---- y2k::steam::workshop::Backend implementation ----

    bool webAvailable() { return true; }

    std::vector<y2k::steam::workshop::ItemId> webGetSubscribedIds()
    {
        std::lock_guard<std::mutex> lk (state().mutex);
        return loadSavedIdsLocked();
    }

    y2k::steam::workshop::LocalItemState webGetLocalItemState (y2k::steam::workshop::ItemId id)
    {
        y2k::steam::workshop::LocalItemState st;
        if (y2k::steam::workshop::isCommunitySubmissionId (id))
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            const auto subCode = resolveSubmissionCodeByIdLocked (id);
            if (subCode.isNotEmpty())
            {
                const auto folder = getSubmissionFolderLocked (subCode, false);
                if (folder.getChildFile ("payload.xml").existsAsFile())
                {
                    st.installed     = true;
                    st.installFolder = folder.getFullPathName().toStdString();
                }
            }
            return st;
        }

        const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
        if (code.empty())
            return st;

        const auto folder = getItemFolderForCode (juce::String (code));
        if (folder.getChildFile ("payload.xml").existsAsFile())
        {
            st.installed     = true;
            st.installFolder = folder.getFullPathName().toStdString();
        }
        std::lock_guard<std::mutex> lk (state().mutex);
        const auto saved = loadSavedIdsLocked();
        st.subscribed  = std::find (saved.begin(), saved.end(), id) != saved.end();
        st.downloading = state().downloadingIds.count (id) > 0;
        return st;
    }

    bool webRequestDownload (y2k::steam::workshop::ItemId id, bool /*highPriority*/)
    {
        const auto codeStd = y2k::steam::workshop::formatWorkshopCodeId (id);
        if (codeStd.empty())
            return false;

        CachedItemMeta meta;
        juce::String baseUrl;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            if (state().downloadingIds.count (id) > 0)
                return true;
            state().downloadingIds.insert (id);
            state().cancelledUnsubscribeIds.erase (id);
            state().lastDownloadErrors.erase (id);
            baseUrl = state().baseUrl;
            auto it = state().itemIndex.find (id);
            if (it != state().itemIndex.end())
                meta = it->second;
            else
                meta.codeId = juce::String (codeStd);
        }

        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([id, meta, baseUrl, reqGen]() mutable
        {
            juce::String err;
            if (meta.packageUrl.isEmpty() && meta.shortCode.isEmpty())
            {
                juce::MemoryBlock resp;
                int status = 0;
                const auto detailUrl = resolveUrl (baseUrl, "/api/workshop/items/" + meta.codeId);
                if (httpGetBytes (detailUrl, resp, status, err, 10000, 256 * 1024))
                {
                    const auto parsed = juce::JSON::parse (resp.toString());
                    if (auto* root = parsed.getDynamicObject())
                    {
                        parseServerItem (root->getProperty ("item"), baseUrl);
                        std::lock_guard<std::mutex> lk (state().mutex);
                        if (auto it = state().itemIndex.find (id); it != state().itemIndex.end())
                            meta = it->second;
                    }
                }
            }

            juce::File folder;
            const bool ok = ensurePackageMaterialized (meta, folder, nullptr, err);

            bool shouldRemoveUnpacked = false;
            {
                std::lock_guard<std::mutex> lk (state().mutex);
                state().downloadingIds.erase (id);
                const bool wasUnsubscribed = (state().cancelledUnsubscribeIds.erase (id) > 0);
                if (wasUnsubscribed)
                {
                    shouldRemoveUnpacked = true;
                    state().lastDownloadErrors.erase (id);
                }
                else if (ok)
                {
                    state().lastDownloadErrors.erase (id);
                }
                else
                {
                    state().lastDownloadErrors[id] = err.isNotEmpty() ? err : juce::String ("Download failed.");
                }
            }

            if (shouldRemoveUnpacked && folder != juce::File())
                folder.deleteRecursively();

            // Notify UI immediately once package bytes are verified and unpacked so
            // "Sub & Apply" does not stall waiting for the fire-and-forget /apply telemetry POST.
            juce::MessageManager::callAsync ([id, reqGen]()
            {
                if (! state().shuttingDown.load (std::memory_order_acquire)
                    && state().generation.load (std::memory_order_acquire) == reqGen)
                {
                    y2k::steam::workshop::detail::notifyItemsChanged (id);
                }
            });

            if (ok && ! shouldRemoveUnpacked && ! state().shuttingDown.load (std::memory_order_acquire))
            {
                // Fire-and-forget apply counter telemetry
                juce::String dummy;
                int st = 0;
                juce::String postErr;
                httpPostJson (resolveUrl (baseUrl, "/api/workshop/items/" + meta.codeId + "/apply"),
                              "{}", dummy, st, postErr, 4000);
            }
        }))
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            state().downloadingIds.erase (id);
            state().lastDownloadErrors[id] = "Workshop backend is shut down.";
            return false;
        }
        return true;
    }

    bool webQueryBrowse (const y2k::steam::workshop::QueryRequest& req,
                         std::function<void (y2k::steam::workshop::QueryResult)> cb)
    {
        juce::String baseUrl;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
        }

        auto cbPtr = std::make_shared<std::function<void (y2k::steam::workshop::QueryResult)>> (std::move (cb));
        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([req, cbPtr, baseUrl, reqGen]()
        {
            juce::String sortSlug = "popular";
            switch (req.sort)
            {
                case y2k::steam::workshop::QuerySort::newest:         sortSlug = "newest"; break;
                case y2k::steam::workshop::QuerySort::lastUpdated:    sortSlug = "updated"; break;
                case y2k::steam::workshop::QuerySort::mostSubscribed: sortSlug = "most_applied"; break;
                case y2k::steam::workshop::QuerySort::popular:
                default:                                              sortSlug = "popular"; break;
            }

            juce::String kindSlug;
            for (const auto& tag : req.requiredTags)
            {
                const auto low = juce::String::fromUTF8 (tag.c_str()).trim().toLowerCase();
                if (low == "full setup")  kindSlug = "full";
                else if (low == "layout") kindSlug = "layout";
                else if (low == "palette") kindSlug = "palette";
            }

            juce::String path = "/api/workshop/items?sort=" + sortSlug
                              + "&page=" + juce::String ((int) juce::jmax (1u, req.page))
                              + "&limit=24";
            if (kindSlug.isNotEmpty())
                path << "&kind=" << kindSlug;
            if (! req.searchText.empty())
                path << "&q=" << juce::URL::addEscapeChars (juce::String::fromUTF8 (req.searchText.c_str()), true);

            juce::MemoryBlock resp;
            int status = 0;
            juce::String err;
            y2k::steam::workshop::QueryResult res;
            if (httpGetBytes (resolveUrl (baseUrl, path), resp, status, err, 12000, 2 * 1024 * 1024))
            {
                const auto parsed = juce::JSON::parse (resp.toString());
                if (auto* obj = parsed.getDynamicObject(); obj != nullptr && (bool) obj->getProperty ("ok"))
                {
                    res.ok            = true;
                    res.totalMatching = (uint32_t) juce::jmax (0, (int) obj->getProperty ("total"));
                    if (auto* arr = obj->getProperty ("items").getArray())
                        for (const auto& el : *arr)
                            res.items.push_back (parseServerItem (el, baseUrl));
                }
                else
                {
                    res.errorMessage = "Invalid response from Workshop server.";
                }
            }
            else
            {
                res.resultCode   = status;
                res.errorMessage = err.isNotEmpty() ? err.toStdString()
                                                    : ("HTTP error " + std::to_string (status));
            }

            if (*cbPtr)
            {
                juce::MessageManager::callAsync ([cbPtr, res = std::move (res), reqGen]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire)
                        && state().generation.load (std::memory_order_acquire) == reqGen
                        && *cbPtr)
                    {
                        (*cbPtr) (std::move (res));
                    }
                });
            }
        }))
        {
            if (*cbPtr)
            {
                y2k::steam::workshop::QueryResult res;
                res.ok           = false;
                res.errorMessage = "Workshop backend is shut down.";
                postAsyncCallback ([cbPtr, res = std::move (res)]() mutable
                {
                    if (*cbPtr)
                        (*cbPtr) (std::move (res));
                });
            }
            return false;
        }
        return true;
    }

    bool webQueryItemDetails (const std::vector<y2k::steam::workshop::ItemId>& ids,
                              std::function<void (y2k::steam::workshop::QueryResult)> cb)
    {
        juce::String baseUrl;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
        }

        auto cbPtr = std::make_shared<std::function<void (y2k::steam::workshop::QueryResult)>> (std::move (cb));
        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([ids, cbPtr, baseUrl, reqGen]()
        {
            y2k::steam::workshop::QueryResult res;
            res.ok = true;
            for (auto id : ids)
            {
                const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
                if (code.empty())
                    continue;
                juce::MemoryBlock resp;
                int status = 0;
                juce::String err;
                if (httpGetBytes (resolveUrl (baseUrl, "/api/workshop/items/" + juce::String (code)),
                                  resp, status, err, 8000, 256 * 1024))
                {
                    const auto parsed = juce::JSON::parse (resp.toString());
                    if (auto* root = parsed.getDynamicObject(); root != nullptr && (bool) root->getProperty ("ok"))
                        res.items.push_back (parseServerItem (root->getProperty ("item"), baseUrl));
                }
            }
            res.totalMatching = (uint32_t) res.items.size();
            if (*cbPtr)
            {
                juce::MessageManager::callAsync ([cbPtr, res = std::move (res), reqGen]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire)
                        && state().generation.load (std::memory_order_acquire) == reqGen
                        && *cbPtr)
                    {
                        (*cbPtr) (std::move (res));
                    }
                });
            }
        }))
        {
            if (*cbPtr)
            {
                y2k::steam::workshop::QueryResult res;
                res.ok           = false;
                res.errorMessage = "Workshop backend is shut down.";
                postAsyncCallback ([cbPtr, res = std::move (res)]() mutable
                {
                    if (*cbPtr)
                        (*cbPtr) (std::move (res));
                });
            }
            return false;
        }
        return true;
    }

    bool webQueryUserPublished (uint32_t /*page*/,
                                std::function<void (y2k::steam::workshop::QueryResult)> cb)
    {
        juce::String baseUrl;
        juce::Array<juce::var> subs;
        juce::File submissionsRoot;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl         = state().baseUrl;
            subs            = loadMySubmissionsLocked();
            submissionsRoot = getWebWorkshopCacheRootLocked (false).getChildFile ("submissions");
            for (const auto& entry : subs)
                if (auto* o = entry.getDynamicObject())
                {
                    const auto code = o->getProperty ("sub_code").toString().trim().toUpperCase();
                    if (code.isNotEmpty())
                        state().submissionIdToCode[y2k::steam::workshop::encodeCommunitySubmissionId (code.toStdString())] = code;
                }
        }

        auto cbPtr = std::make_shared<std::function<void (y2k::steam::workshop::QueryResult)>> (std::move (cb));
        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([subs, cbPtr, baseUrl, submissionsRoot, reqGen]()
        {
            auto buildLocalSubmissionCard = [&submissionsRoot] (const juce::DynamicObject& localObj,
                                                                const juce::DynamicObject* serverObj,
                                                                const juce::String& subCode) -> y2k::steam::workshop::ItemInfo
            {
                y2k::steam::workshop::ItemInfo info;
                info.id             = y2k::steam::workshop::encodeCommunitySubmissionId (subCode.toStdString());
                info.submissionCode = subCode.toStdString();

                const auto serverStatus = (serverObj != nullptr)
                                              ? serverObj->getProperty ("status").toString().trim().toLowerCase()
                                              : juce::String ("pending");
                info.submissionStatus = (serverStatus == "rejected")
                                            ? y2k::steam::workshop::SubmissionStatus::rejected
                                            : y2k::steam::workshop::SubmissionStatus::pending;

                if (serverObj != nullptr)
                    info.rejectReason = serverObj->getProperty ("reject_reason").toString().trim().toStdString();

                const auto srvTitle = (serverObj != nullptr) ? serverObj->getProperty ("title").toString().trim() : juce::String {};
                const auto locTitle = localObj.getProperty ("title").toString().trim();
                info.title          = (srvTitle.isNotEmpty() ? srvTitle : locTitle).toStdString();

                const auto srvDesc  = (serverObj != nullptr) ? serverObj->getProperty ("description").toString().trim() : juce::String {};
                const auto locDesc  = localObj.getProperty ("description").toString().trim();
                info.description    = (srvDesc.isNotEmpty() ? srvDesc : locDesc).toStdString();

                const auto srvAuth  = (serverObj != nullptr) ? serverObj->getProperty ("author_name").toString().trim() : juce::String {};
                const auto locAuth  = localObj.getProperty ("author_name").toString().trim();
                info.authorName     = (srvAuth.isNotEmpty() ? srvAuth : (locAuth.isNotEmpty() ? locAuth : juce::String ("Anonymous"))).toStdString();

                const auto srvKind  = (serverObj != nullptr) ? serverObj->getProperty ("kind").toString().trim() : juce::String {};
                const auto locKind  = localObj.getProperty ("kind").toString().trim();
                const auto kindSlug = srvKind.isNotEmpty() ? srvKind : locKind;
                info.tags.push_back (kindSlugToTagLabel (kindSlug).toStdString());

                auto appendTags = [&] (const juce::var& v)
                {
                    if (auto* arr = v.getArray())
                    {
                        for (const auto& tv : *arr)
                        {
                            const auto s = tv.toString().trim().toStdString();
                            if (! s.empty() && std::find (info.tags.begin(), info.tags.end(), s) == info.tags.end())
                                info.tags.push_back (s);
                        }
                    }
                };
                if (serverObj != nullptr && serverObj->hasProperty ("tags"))
                    appendTags (serverObj->getProperty ("tags"));
                else
                    appendTags (localObj.getProperty ("tags"));

                const juce::var srvMeta = (serverObj != nullptr) ? serverObj->getProperty ("meta") : juce::var {};
                const juce::var locMeta = localObj.getProperty ("meta");
                if (srvMeta.isObject())
                    info.metadata = juce::JSON::toString (srvMeta, true).toStdString();
                else if (locMeta.isObject())
                    info.metadata = juce::JSON::toString (locMeta, true).toStdString();

                const auto safeFolder = subCode.trim().toUpperCase().retainCharacters ("SUB-0123456789ABCDEF");
                const auto subDir     = submissionsRoot.getChildFile (safeFolder.isNotEmpty() ? safeFolder : "UNKNOWN");
                const auto prevPath   = findLocalPreviewFileInFolder (subDir, localObj.getProperty ("preview_file").toString());
                if (prevPath.isNotEmpty())
                    info.previewUrl = prevPath.toStdString();

                if (subDir.getChildFile ("payload.xml").existsAsFile())
                {
                    info.local.installed     = true;
                    info.local.installFolder = subDir.getFullPathName().toStdString();
                }
                info.local.downloading = false;
                return info;
            };

            y2k::steam::workshop::QueryResult res;
            res.ok = true;
            for (const auto& entry : subs)
            {
                auto* obj = entry.getDynamicObject();
                if (obj == nullptr)
                    continue;
                const auto subCode = obj->getProperty ("sub_code").toString().trim().toUpperCase();
                if (subCode.isEmpty())
                    continue;

                juce::MemoryBlock resp;
                int status = 0;
                juce::String err;
                if (httpGetBytes (resolveUrl (baseUrl, "/api/workshop/submissions/" + subCode),
                                  resp, status, err, 8000, 64 * 1024))
                {
                    const auto parsed = juce::JSON::parse (resp.toString());
                    if (auto* root = parsed.getDynamicObject(); root != nullptr && (bool) root->getProperty ("ok"))
                    {
                        if (auto* sObj = root->getProperty ("submission").getDynamicObject())
                        {
                            const auto pubCode = sObj->getProperty ("published_code_id").toString().trim().toUpperCase();
                            if (pubCode.length() >= 2 && (pubCode[0] == 'W' || pubCode[0] == 'S'))
                            {
                                juce::MemoryBlock itemResp;
                                int st2 = 0;
                                juce::String e2;
                                if (httpGetBytes (resolveUrl (baseUrl, "/api/workshop/items/" + pubCode),
                                                  itemResp, st2, e2, 8000, 256 * 1024))
                                {
                                    const auto p2 = juce::JSON::parse (itemResp.toString());
                                    if (auto* r2 = p2.getDynamicObject(); r2 != nullptr && (bool) r2->getProperty ("ok"))
                                    {
                                        res.items.push_back (parseServerItem (r2->getProperty ("item"), baseUrl));
                                        continue;
                                    }
                                }
                            }

                            // Pending or rejected submission card (unique non-zero ID, rich metadata & local preview)
                            res.items.push_back (buildLocalSubmissionCard (*obj, sObj, subCode));
                            continue;
                        }
                    }
                }
                else if (status == 0)
                {
                    // Offline / network timeout: still display local pending card cleanly instead of dropping it
                    res.items.push_back (buildLocalSubmissionCard (*obj, nullptr, subCode));
                }
            }
            res.totalMatching = (uint32_t) res.items.size();
            if (*cbPtr)
            {
                juce::MessageManager::callAsync ([cbPtr, res = std::move (res), reqGen]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire)
                        && state().generation.load (std::memory_order_acquire) == reqGen
                        && *cbPtr)
                    {
                        (*cbPtr) (std::move (res));
                    }
                });
            }
        }))
        {
            if (*cbPtr)
            {
                y2k::steam::workshop::QueryResult res;
                res.ok           = false;
                res.errorMessage = "Workshop backend is shut down.";
                postAsyncCallback ([cbPtr, res = std::move (res)]() mutable
                {
                    if (*cbPtr)
                        (*cbPtr) (std::move (res));
                });
            }
            return false;
        }
        return true;
    }

    bool webSubscribe (y2k::steam::workshop::ItemId id, std::function<void (y2k::steam::workshop::ActionResult)> cb)
    {
        if (id == 0)
            return false;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            auto ids = loadSavedIdsLocked();
            if (std::find (ids.begin(), ids.end(), id) == ids.end())
            {
                ids.insert (ids.begin(), id);
                saveSavedIdsLocked (ids);
            }
        }
        webRequestDownload (id, true);
        if (cb)
        {
            y2k::steam::workshop::ActionResult r;
            r.ok     = true;
            r.itemId = id;
            juce::MessageManager::callAsync ([cb = std::move (cb), r]() mutable { cb (r); });
        }
        return true;
    }

    bool webUnsubscribe (y2k::steam::workshop::ItemId id, std::function<void (y2k::steam::workshop::ActionResult)> cb)
    {
        if (id == 0)
            return false;
        bool currentlyDownloading = false;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            auto ids = loadSavedIdsLocked();
            ids.erase (std::remove (ids.begin(), ids.end(), id), ids.end());
            saveSavedIdsLocked (ids);
            currentlyDownloading = (state().downloadingIds.count (id) > 0);
            if (currentlyDownloading)
                state().cancelledUnsubscribeIds.insert (id);
        }
        // If a download worker is actively unpacking this folder, defer cleanup to worker completion
        // so we never race deleteRecursively() on the Message Thread against file writes.
        if (! currentlyDownloading)
        {
            const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
            if (! code.empty())
                getItemFolderForCode (juce::String (code)).deleteRecursively();
        }

        y2k::steam::workshop::detail::notifyItemsChanged (id);
        if (cb)
        {
            y2k::steam::workshop::ActionResult r;
            r.ok     = true;
            r.itemId = id;
            juce::MessageManager::callAsync ([cb = std::move (cb), r]() mutable { cb (r); });
        }
        return true;
    }

    bool webVoteUp (y2k::steam::workshop::ItemId id, bool /*up*/, std::function<void (y2k::steam::workshop::ActionResult)> cb)
    {
        const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
        if (code.empty())
            return false;
        juce::String baseUrl, voterId;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
            voterId = getOrCreateVoterIdLocked();
        }

        auto cbPtr = std::make_shared<std::function<void (y2k::steam::workshop::ActionResult)>> (std::move (cb));
        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([id, code, baseUrl, voterId, cbPtr, reqGen]()
        {
            auto body = std::make_unique<juce::DynamicObject>();
            body->setProperty ("voter_id", voterId);
            juce::String resp, err;
            int status = 0;
            const bool httpOk = httpPostJson (resolveUrl (baseUrl, "/api/workshop/items/" + juce::String (code) + "/vote"),
                                              juce::JSON::toString (juce::var (body.release()), true),
                                              resp, status, err, 8000);
            y2k::steam::workshop::ActionResult r;
            r.resultCode = status;
            r.itemId     = id;
            if (httpOk)
            {
                const auto parsed = juce::JSON::parse (resp);
                if (auto* obj = parsed.getDynamicObject())
                {
                    if (obj->hasProperty ("ok") && ! (bool) obj->getProperty ("ok"))
                    {
                        r.ok = false;
                        const auto e = obj->getProperty ("error").toString();
                        r.errorMessage = (e.isNotEmpty() ? e : juce::String ("Vote failed.")).toStdString();
                    }
                    else if (obj->hasProperty ("voted") && ! (bool) obj->getProperty ("voted"))
                    {
                        r.ok           = false;
                        r.errorMessage = "Already upvoted.";
                    }
                    else
                    {
                        r.ok = true;
                    }
                }
                else
                {
                    r.ok = true;
                }
            }
            else
            {
                r.ok = false;
                const auto parsed = juce::JSON::parse (resp);
                if (auto* obj = parsed.getDynamicObject(); obj != nullptr && obj->hasProperty ("error"))
                    r.errorMessage = obj->getProperty ("error").toString().toStdString();
                else
                    r.errorMessage = err.isNotEmpty() ? err.toStdString()
                                                      : ("Vote failed (HTTP " + std::to_string (status) + ")");
            }
            if (*cbPtr)
            {
                juce::MessageManager::callAsync ([cbPtr, r = std::move (r), reqGen]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire)
                        && state().generation.load (std::memory_order_acquire) == reqGen
                        && *cbPtr)
                    {
                        (*cbPtr) (std::move (r));
                    }
                });
            }
        }))
        {
            if (*cbPtr)
            {
                y2k::steam::workshop::ActionResult r;
                r.ok           = false;
                r.itemId       = id;
                r.errorMessage = "Workshop backend is shut down.";
                postAsyncCallback ([cbPtr, r = std::move (r)]() mutable
                {
                    if (*cbPtr)
                        (*cbPtr) (std::move (r));
                });
            }
            return false;
        }
        return true;
    }

    bool webDeleteItem (y2k::steam::workshop::ItemId id, std::function<void (y2k::steam::workshop::ActionResult)> cb)
    {
        if (! y2k::steam::workshop::isCommunitySubmissionId (id))
        {
            if (cb)
            {
                y2k::steam::workshop::ActionResult r;
                r.ok           = false;
                r.itemId       = id;
                r.errorMessage = "Published Workshop items cannot be deleted directly from the client.";
                juce::MessageManager::callAsync ([cb = std::move (cb), r = std::move (r)]() mutable { cb (std::move (r)); });
            }
            return false;
        }

        juce::String baseUrl, subCode, editToken;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl   = state().baseUrl;
            subCode   = resolveSubmissionCodeByIdLocked (id);
            editToken = findEditTokenForSubmissionLocked (subCode);
        }

        if (subCode.isEmpty())
        {
            if (cb)
            {
                y2k::steam::workshop::ActionResult r;
                r.ok           = false;
                r.itemId       = id;
                r.errorMessage = "Pending submission record not found.";
                juce::MessageManager::callAsync ([cb = std::move (cb), r = std::move (r)]() mutable { cb (std::move (r)); });
            }
            return false;
        }

        auto cbPtr = std::make_shared<std::function<void (y2k::steam::workshop::ActionResult)>> (std::move (cb));
        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([id, baseUrl, subCode, editToken, cbPtr, reqGen]()
        {
            auto body = std::make_unique<juce::DynamicObject>();
            if (editToken.isNotEmpty())
                body->setProperty ("edit_token", editToken);
            juce::String respText, postErr;
            int status = 0;
            const bool httpOk = httpPostJson (resolveUrl (baseUrl, "/api/workshop/submissions/" + subCode + "/withdraw"),
                                              juce::JSON::toString (juce::var (body.release()), true),
                                              respText, status, postErr, 10000);

            y2k::steam::workshop::ActionResult r;
            r.itemId     = id;
            r.resultCode = status;
            // Accept 2xx, 404/405 (older server without /withdraw or already removed) -> clean local record.
            // Never wipe local edit_token on offline / network failure (status == 0)!
            if (httpOk || status == 404 || status == 405)
            {
                {
                    std::lock_guard<std::mutex> lk (state().mutex);
                    removeMySubmissionLocked (subCode);
                }
                r.ok = true;
            }
            else
            {
                const auto parsed = juce::JSON::parse (respText);
                if (parsed.isObject() && parsed.hasProperty ("error"))
                    r.errorMessage = parsed.getProperty ("error", "").toString().toStdString();
                else
                    r.errorMessage = postErr.isNotEmpty() ? postErr.toStdString()
                                                          : ("Withdraw failed (HTTP " + std::to_string (status) + ")");
            }

            juce::MessageManager::callAsync ([cbPtr, r = std::move (r), reqGen]() mutable
            {
                if (! state().shuttingDown.load (std::memory_order_acquire)
                    && state().generation.load (std::memory_order_acquire) == reqGen)
                {
                    if (r.ok)
                        y2k::steam::workshop::detail::notifyItemsChanged (r.itemId);
                    if (*cbPtr)
                        (*cbPtr) (std::move (r));
                }
            });
        }))
        {
            if (*cbPtr)
            {
                y2k::steam::workshop::ActionResult r;
                r.ok           = false;
                r.itemId       = id;
                r.errorMessage = "Workshop backend is shut down.";
                postAsyncCallback ([cbPtr, r = std::move (r)]() mutable
                {
                    if (*cbPtr)
                        (*cbPtr) (std::move (r));
                });
            }
            return false;
        }
        return true;
    }

    bool webPublishItem (const y2k::steam::workshop::PublishRequest& req,
                         std::function<void (y2k::steam::workshop::PublishResult)> cb)
    {
        bool expected = false;
        if (! state().uploadActive.compare_exchange_strong (expected, true, std::memory_order_acq_rel))
        {
            if (cb)
            {
                y2k::steam::workshop::PublishResult busy;
                busy.ok           = false;
                busy.errorMessage = "An upload is already in progress.";
                juce::MessageManager::callAsync ([cb = std::move (cb), busy = std::move (busy)]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire))
                        cb (std::move (busy));
                });
            }
            return false;
        }

        const auto revisingCode = juce::String::fromUTF8 (req.existingSubmissionCode.c_str()).trim().toUpperCase();
        juce::String baseUrl, existingEditToken;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
            if (revisingCode.isNotEmpty())
                existingEditToken = findEditTokenForSubmissionLocked (revisingCode);
        }
        const auto authorName = getSavedAuthorName();

        state().uploadStage.store ((int) y2k::steam::workshop::UploadStage::preparingContent, std::memory_order_release);

        auto cbPtr = std::make_shared<std::function<void (y2k::steam::workshop::PublishResult)>> (std::move (cb));
        const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
        if (! launchWorker ([req, baseUrl, authorName, revisingCode, existingEditToken, cbPtr, reqGen]()
        {
            y2k::steam::workshop::PublishResult res;
            const juce::File contentDir (juce::String::fromUTF8 (req.contentFolder.c_str()));
            const juce::File previewFile (juce::String::fromUTF8 (req.previewFile.c_str()));

            constexpr size_t kMaxUploadZipBytes = 8u * 1024u * 1024u;
            juce::MemoryBlock zipBytes;
            juce::String err;
            if (! y2k::preset::packPackageDirectoryToZip (contentDir, zipBytes, err))
            {
                res.errorMessage = err.toStdString();
            }
            else if (zipBytes.getSize() > kMaxUploadZipBytes)
            {
                res.errorMessage = "Preset package exceeds the 8 MB upload limit.";
            }
            else
            {
                // Compute companion offline short code (best-effort)
                juce::String shortCode;
                y2k::preset::PresetPackage loaded;
                juce::String loadErr;
                if (y2k::preset::loadPackageFromDirectory (contentDir, loaded, loadErr))
                {
                    const auto enc = y2k::preset::encodeDeskShortCode (loaded);
                    if (enc.ok)
                        shortCode = enc.code;
                }

                juce::MemoryBlock prevBytes;
                if (previewFile.existsAsFile())
                    previewFile.loadFileAsData (prevBytes);

                const auto titleStr = juce::String::fromUTF8 (req.title.c_str());
                const auto descStr  = juce::String::fromUTF8 (req.description.c_str());

                juce::String kindSlug = "full";
                juce::StringArray cleanTags;
                juce::Array<juce::var> tagsArr;
                for (const auto& t : req.tags)
                {
                    const auto ts = juce::String::fromUTF8 (t.c_str()).trim();
                    const auto low = ts.toLowerCase();
                    if (low == "layout")          kindSlug = "layout";
                    else if (low == "palette")    kindSlug = "palette";
                    else if (low == "full setup") kindSlug = "full";
                    else if (ts.isNotEmpty())
                    {
                        cleanTags.addIfNotAlreadyThere (ts);
                        tagsArr.add (ts);
                    }
                }

                juce::var parsedMeta;
                if (! req.metadata.empty())
                {
                    const auto m = juce::JSON::parse (juce::String::fromUTF8 (req.metadata.c_str()));
                    if (m.isObject())
                        parsedMeta = m;
                }

                auto buildBodyJson = [&] (bool includeEditToken)
                {
                    auto obj = std::make_unique<juce::DynamicObject>();
                    obj->setProperty ("title",       titleStr);
                    obj->setProperty ("description", descStr);
                    obj->setProperty ("author_name", authorName);
                    obj->setProperty ("kind",        kindSlug);
                    obj->setProperty ("tags",        juce::var (tagsArr));
                    obj->setProperty ("short_code",  shortCode);
                    obj->setProperty ("package_b64", juce::Base64::toBase64 (zipBytes.getData(), zipBytes.getSize()));
                    if (prevBytes.getSize() > 0)
                        obj->setProperty ("preview_b64", juce::Base64::toBase64 (prevBytes.getData(), prevBytes.getSize()));
                    if (parsedMeta.isObject())
                        obj->setProperty ("meta", parsedMeta);
                    if (includeEditToken && existingEditToken.isNotEmpty())
                        obj->setProperty ("edit_token", existingEditToken);
                    return juce::JSON::toString (juce::var (obj.release()), true);
                };

                state().uploadStage.store ((int) y2k::steam::workshop::UploadStage::uploadingContent, std::memory_order_release);

                juce::String respText, postErr;
                int status = 0;
                bool httpOk = false;

                if (revisingCode.isNotEmpty())
                {
                    // Prefer in-place server revision of the pending/rejected submission
                    httpOk = httpPostJson (resolveUrl (baseUrl, "/api/workshop/submissions/" + revisingCode + "/resubmit"),
                                           buildBodyJson (true), respText, status, postErr, 30000);
                    // Backward-compatible fallback if live server hasn't deployed /resubmit yet
                    if (! httpOk && (status == 404 || status == 405))
                    {
                        respText.clear();
                        postErr.clear();
                        status = 0;
                        httpOk = httpPostJson (resolveUrl (baseUrl, "/api/workshop/submissions"),
                                               buildBodyJson (false), respText, status, postErr, 30000);
                    }
                }
                else
                {
                    httpOk = httpPostJson (resolveUrl (baseUrl, "/api/workshop/submissions"),
                                           buildBodyJson (false), respText, status, postErr, 30000);
                }

                const auto parsedResp = juce::JSON::parse (respText);
                if (httpOk && parsedResp.isObject() && (bool) parsedResp.getProperty ("ok", false))
                {
                    const auto subCode   = parsedResp.getProperty ("sub_code", revisingCode).toString().trim().toUpperCase();
                    const auto editToken = parsedResp.getProperty ("edit_token", existingEditToken).toString().trim();

                    // Persist a full local copy of the submitted package + preview for "My Submissions" preview/apply/edit
                    juce::String localPreviewName;
                    {
                        std::lock_guard<std::mutex> lk (state().mutex);
                        const auto subFolder = getSubmissionFolderLocked (subCode, true);
                        subFolder.deleteRecursively();
                        subFolder.createDirectory();
                        copyDirectoryFilesRecursive (contentDir, subFolder);
                        if (previewFile.existsAsFile())
                        {
                            const auto ext = previewFile.getFileExtension().isNotEmpty()
                                                 ? previewFile.getFileExtension().toLowerCase()
                                                 : juce::String (".png");
                            localPreviewName = "preview" + ext;
                            previewFile.copyFileTo (subFolder.getChildFile (localPreviewName));
                        }
                        upsertMySubmissionLocked (revisingCode, subCode, titleStr, descStr, kindSlug,
                                                  cleanTags, authorName, editToken, localPreviewName, parsedMeta);
                    }
                    res.ok           = true;
                    res.resultCode   = status;
                    res.itemId       = y2k::steam::workshop::encodeCommunitySubmissionId (subCode.toStdString());
                    res.errorMessage = subCode.toStdString(); // Carry SUB-XXXX tracking code back to UI
                }
                else
                {
                    res.resultCode = status;
                    if (parsedResp.isObject() && parsedResp.hasProperty ("error"))
                        res.errorMessage = parsedResp.getProperty ("error", "").toString().toStdString();
                    else
                        res.errorMessage = postErr.isNotEmpty() ? postErr.toStdString()
                                                                : ("Upload failed (HTTP " + std::to_string (status) + ")");
                }
            }

            state().uploadActive.store (false, std::memory_order_release);
            state().uploadStage.store (0, std::memory_order_release);

            if (*cbPtr)
            {
                juce::MessageManager::callAsync ([cbPtr, res = std::move (res), reqGen]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire)
                        && state().generation.load (std::memory_order_acquire) == reqGen
                        && *cbPtr)
                    {
                        (*cbPtr) (std::move (res));
                    }
                });
            }
        }))
        {
            state().uploadActive.store (false, std::memory_order_release);
            state().uploadStage.store (0, std::memory_order_release);
            if (*cbPtr)
            {
                y2k::steam::workshop::PublishResult res;
                res.ok           = false;
                res.errorMessage = "Workshop backend is shut down.";
                postAsyncCallback ([cbPtr, res = std::move (res)]() mutable
                {
                    if (*cbPtr)
                        (*cbPtr) (std::move (res));
                });
            }
            return false;
        }
        return true;
    }

    y2k::steam::workshop::UploadProgress webGetUploadProgress()
    {
        y2k::steam::workshop::UploadProgress p;
        p.active = state().uploadActive.load (std::memory_order_acquire);
        p.stage  = static_cast<y2k::steam::workshop::UploadStage> (state().uploadStage.load (std::memory_order_acquire));
        return p;
    }

    const y2k::steam::workshop::Backend g_webBackend = []()
    {
        y2k::steam::workshop::Backend b {};
        b.available          = &webAvailable;
        b.getSubscribedItemIds = &webGetSubscribedIds;
        b.getLocalItemState  = &webGetLocalItemState;
        b.requestDownload    = &webRequestDownload;
        b.queryBrowse        = &webQueryBrowse;
        b.queryUserPublished = &webQueryUserPublished;
        b.queryItemDetails   = &webQueryItemDetails;
        b.subscribe          = &webSubscribe;
        b.unsubscribe        = &webUnsubscribe;
        b.voteUp             = &webVoteUp;
        b.deleteItem         = &webDeleteItem;
        b.publishItem        = &webPublishItem;
        b.getUploadProgress  = &webGetUploadProgress;
        return b;
    }();
} // namespace

void ensureRegistered()
{
    state().shuttingDown.store (false, std::memory_order_release);
    if (! y2k::steam::workshop::communityBackendLinked())
        y2k::steam::workshop::detail::installCommunityBackend (&g_webBackend);
}

void retainClientLifecycle()
{
    const int prev = state().lifecycleRefs.fetch_add (1, std::memory_order_acq_rel);
    if (prev < 0)
        state().lifecycleRefs.store (1, std::memory_order_release);
    state().shuttingDown.store (false, std::memory_order_release);
}

void releaseClientLifecycle()
{
    const int prev = state().lifecycleRefs.fetch_sub (1, std::memory_order_acq_rel);
    if (prev <= 1)
    {
        if (prev < 1)
            state().lifecycleRefs.store (0, std::memory_order_release);
        state().generation.fetch_add (1, std::memory_order_acq_rel);
        state().shuttingDown.store (true, std::memory_order_release);
        state().cancelAllActiveStreams();
        state().joinAllWorkers();
    }
}

void shutdown()
{
    state().lifecycleRefs.store (0, std::memory_order_release);
    state().generation.fetch_add (1, std::memory_order_acq_rel);
    state().shuttingDown.store (true, std::memory_order_release);
    y2k::steam::workshop::detail::installCommunityBackend (nullptr);
    state().cancelAllActiveStreams();
    state().joinAllWorkers();
}

bool isAllowedMediaUrl (const juce::String& url)
{
    juce::String baseUrl;
    {
        std::lock_guard<std::mutex> lk (state().mutex);
        baseUrl = state().baseUrl;
    }
    return isAllowedUrlAgainstBase (baseUrl, url);
}

juce::String getLastDownloadError (y2k::steam::workshop::ItemId id)
{
    std::lock_guard<std::mutex> lk (state().mutex);
    if (auto it = state().lastDownloadErrors.find (id); it != state().lastDownloadErrors.end())
        return it->second;
    return {};
}

void clearLastDownloadError (y2k::steam::workshop::ItemId id)
{
    std::lock_guard<std::mutex> lk (state().mutex);
    state().lastDownloadErrors.erase (id);
}

void setBaseUrl (const juce::String& url)
{
    std::lock_guard<std::mutex> lk (state().mutex);
    auto trimmed = url.trim();
    while (trimmed.endsWithChar ('/'))
        trimmed = trimmed.dropLastCharacters (1);
    if (trimmed.isNotEmpty())
    {
        state().baseUrl = trimmed;
        state().shuttingDown.store (false, std::memory_order_release);
    }
}

juce::String getBaseUrl()
{
    std::lock_guard<std::mutex> lk (state().mutex);
    return state().baseUrl;
}

void setCacheRootOverride (const juce::File& dir)
{
    std::lock_guard<std::mutex> lk (state().mutex);
    state().cacheRootOverride = dir;
    if (dir != juce::File {})
        state().shuttingDown.store (false, std::memory_order_release);
}

juce::File getWebWorkshopCacheRoot()
{
    std::lock_guard<std::mutex> lk (state().mutex);
    return getWebWorkshopCacheRootLocked (true);
}

juce::String getSavedAuthorName()
{
    const auto saved = y2k::prefs::getString ("workshopAuthorName", "").trim();
    if (saved.isNotEmpty())
        return saved.substring (0, 48);
    return "Anonymous";
}

void setSavedAuthorName (const juce::String& name)
{
    y2k::prefs::setString ("workshopAuthorName", name.trim().substring (0, 48));
}

void fetchAndLoadPackageByCode (const juce::String& rawCodeId,
                                std::function<void (FetchPackageResult)> onComplete)
{
    const auto codeId = rawCodeId.trim().replace ("Y2K-WKS://", "", true).toUpperCase();
    juce::String baseUrl;
    {
        std::lock_guard<std::mutex> lk (state().mutex);
        baseUrl = state().baseUrl;
    }

    auto cbPtr = std::make_shared<std::function<void (FetchPackageResult)>> (std::move (onComplete));
    const uint64_t reqGen = state().generation.load (std::memory_order_acquire);
    if (! launchWorker ([codeId, baseUrl, cbPtr, reqGen]()
    {
        FetchPackageResult res;
        res.codeId = codeId;
        if (codeId.length() < 2 || (codeId[0] != 'S' && codeId[0] != 'W'))
        {
            res.errorMessage = "Invalid Workshop pointer code.";
        }
        else
        {
            juce::MemoryBlock resp;
            int status = 0;
            juce::String err;
            if (! httpGetBytes (resolveUrl (baseUrl, "/api/workshop/items/" + codeId),
                                resp, status, err, 12000, 256 * 1024))
            {
                res.errorMessage = (status == 404)
                    ? "Workshop preset not found on iisaacbeats.cn (may still be pending sync or removed)."
                    : (err.isNotEmpty() ? err : ("HTTP error " + juce::String (status)));
            }
            else
            {
                const auto parsed = juce::JSON::parse (resp.toString());
                if (auto* root = parsed.getDynamicObject(); root != nullptr && (bool) root->getProperty ("ok"))
                {
                    const auto itemVar = root->getProperty ("item");
                    const auto info    = parseServerItem (itemVar, baseUrl);
                    CachedItemMeta meta;
                    {
                        std::lock_guard<std::mutex> lk (state().mutex);
                        if (auto it = state().itemIndex.find (info.id); it != state().itemIndex.end())
                            meta = it->second;
                    }
                    juce::File folder;
                    juce::String matErr;
                    if (ensurePackageMaterialized (meta, folder, &res.package, matErr))
                    {
                        res.ok         = true;
                        res.title      = meta.title;
                        res.authorName = meta.authorName;
                        if (res.package.title.isEmpty())
                            res.package.title = meta.title;

                        // Record apply count asynchronously
                        juce::String dummy, pe;
                        int ps = 0;
                        httpPostJson (resolveUrl (baseUrl, "/api/workshop/items/" + codeId + "/apply"),
                                      "{}", dummy, ps, pe, 4000);
                    }
                    else
                    {
                        res.errorMessage = matErr;
                    }
                }
                else
                {
                    res.errorMessage = "Invalid item metadata returned from Workshop.";
                }
            }
        }

        if (*cbPtr)
        {
            juce::MessageManager::callAsync ([cbPtr, res = std::move (res), reqGen]() mutable
            {
                if (! state().shuttingDown.load (std::memory_order_acquire)
                    && state().generation.load (std::memory_order_acquire) == reqGen
                    && *cbPtr)
                {
                    (*cbPtr) (std::move (res));
                }
            });
        }
    }))
    {
        if (*cbPtr)
        {
            FetchPackageResult res;
            res.ok           = false;
            res.codeId       = codeId;
            res.errorMessage = "Workshop backend is shut down.";
            postAsyncCallback ([cbPtr, res = std::move (res)]() mutable
            {
                if (*cbPtr)
                    (*cbPtr) (std::move (res));
            });
        }
    }
}

} // namespace y2k::workshop_web
