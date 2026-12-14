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
        std::unordered_set<uint64_t>                       downloadingIds;
        std::atomic<bool>                                  shuttingDown { false };
        std::atomic<bool>                                  uploadActive { false };
        std::atomic<int>                                   uploadStage  { 0 };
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
            joinAllWorkers();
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

    juce::String resolveUrl (const juce::String& base, const juce::String& relOrAbs)
    {
        const auto s = relOrAbs.trim();
        if (s.isEmpty())
            return {};
        if (s.startsWithIgnoreCase ("http://") || s.startsWithIgnoreCase ("https://"))
            return s;
        auto b = base.trim();
        while (b.endsWithChar ('/'))
            b = b.dropLastCharacters (1);
        if (s.startsWithChar ('/'))
            return b + s;
        return b + "/" + s;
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

    void recordMySubmissionLocked (const juce::String& subCode, const juce::String& title)
    {
        juce::Array<juce::var> arr;
        const auto f = getMySubmissionsFileLocked();
        if (f.existsAsFile())
        {
            const auto parsed = juce::JSON::parse (f.loadFileAsString());
            if (auto* existing = parsed.getArray())
                arr = *existing;
        }
        auto obj = std::make_unique<juce::DynamicObject>();
        obj->setProperty ("sub_code", subCode);
        obj->setProperty ("title", title);
        arr.insert (0, juce::var (obj.release()));
        while (arr.size() > 50)
            arr.removeLast();
        f.getParentDirectory().createDirectory();
        f.replaceWithText (juce::JSON::toString (juce::var (arr), true));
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

    void launchWorker (std::function<void()> fn)
    {
        std::vector<WorkerEntry> finishedToJoin;
        {
            auto& st = state();
            std::lock_guard<std::mutex> lk (st.mutex);
            if (st.shuttingDown.load (std::memory_order_acquire))
                return;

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
    }

    bool httpGetBytes (const juce::String& fullUrl,
                       juce::MemoryBlock& outBytes,
                       int& outStatus,
                       juce::String& outError,
                       int timeoutMs = 15000,
                       juce::int64 maxBytes = y2k::preset::Limits::kMaxTotalPackageBytes)
    {
        outBytes.reset();
        outStatus = 0;
        auto stream = std::make_shared<juce::WebInputStream> (juce::URL (fullUrl), false);
        stream->withConnectionTimeout (timeoutMs)
               .withNumRedirectsToFollow (4)
               .withExtraHeaders ("User-Agent: Y2Kmeter-Workshop/1.0\r\nAccept: application/json, */*\r\n");

        ScopedActiveStream active (stream);
        if (! active.registered || ! stream->connect (nullptr))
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
                       int timeoutMs = 25000)
    {
        outResponseText.clear();
        outStatus = 0;
        juce::URL url = juce::URL (fullUrl).withPOSTData (jsonBody);
        auto stream = std::make_shared<juce::WebInputStream> (url, true);
        stream->withConnectionTimeout (timeoutMs)
               .withNumRedirectsToFollow (2)
               .withExtraHeaders ("User-Agent: Y2Kmeter-Workshop/1.0\r\nContent-Type: application/json\r\nAccept: application/json\r\n");

        ScopedActiveStream active (stream);
        if (! active.registered || ! stream->connect (nullptr))
        {
            outStatus = stream->getStatusCode();
            outError  = state().shuttingDown.load (std::memory_order_acquire)
                            ? "Cancelled."
                            : "Network POST failed (cannot reach server).";
            return false;
        }
        outStatus       = stream->getStatusCode();
        outResponseText = stream->readEntireStreamAsString();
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
            if (! y2k::preset::unpackPackageZipToDirectory (
                    zipBytes.getData(), zipBytes.getSize(), outFolder, outError))
            {
                return false;
            }
            if (meta.packageSha256.isNotEmpty())
                shaFile.replaceWithText (meta.packageSha256);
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
            baseUrl = state().baseUrl;
            auto it = state().itemIndex.find (id);
            if (it != state().itemIndex.end())
                meta = it->second;
            else
                meta.codeId = juce::String (codeStd);
        }

        launchWorker ([id, meta, baseUrl]() mutable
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
            if (ok)
            {
                // Fire-and-forget apply counter telemetry
                juce::String dummy;
                int st = 0;
                juce::String postErr;
                httpPostJson (resolveUrl (baseUrl, "/api/workshop/items/" + meta.codeId + "/apply"),
                              "{}", dummy, st, postErr, 4000);
            }

            {
                std::lock_guard<std::mutex> lk (state().mutex);
                state().downloadingIds.erase (id);
            }

            juce::MessageManager::callAsync ([id]()
            {
                if (! state().shuttingDown.load (std::memory_order_acquire))
                    y2k::steam::workshop::detail::notifyItemsChanged (id);
            });
        });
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

        launchWorker ([req, cb = std::move (cb), baseUrl]()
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
                    res.errorMessage = "Invalid response from Community Workshop server.";
                }
            }
            else
            {
                res.resultCode   = status;
                res.errorMessage = err.isNotEmpty() ? err.toStdString()
                                                    : ("HTTP error " + std::to_string (status));
            }

            if (cb)
            {
                juce::MessageManager::callAsync ([cb = std::move (cb), res = std::move (res)]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire))
                        cb (std::move (res));
                });
            }
        });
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

        launchWorker ([ids, cb = std::move (cb), baseUrl]()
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
            if (cb)
            {
                juce::MessageManager::callAsync ([cb = std::move (cb), res = std::move (res)]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire))
                        cb (std::move (res));
                });
            }
        });
        return true;
    }

    bool webQueryUserPublished (uint32_t /*page*/,
                                std::function<void (y2k::steam::workshop::QueryResult)> cb)
    {
        juce::String baseUrl;
        juce::Array<juce::var> subs;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
            subs    = loadMySubmissionsLocked();
        }

        launchWorker ([subs, cb = std::move (cb), baseUrl]()
        {
            y2k::steam::workshop::QueryResult res;
            res.ok = true;
            for (const auto& entry : subs)
            {
                auto* obj = entry.getDynamicObject();
                if (obj == nullptr)
                    continue;
                const auto subCode = obj->getProperty ("sub_code").toString().trim();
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

                            // Pending or rejected submission card
                            y2k::steam::workshop::ItemInfo info;
                            const auto stStr = sObj->getProperty ("status").toString().toUpperCase();
                            const auto rej   = sObj->getProperty ("reject_reason").toString();
                            info.id          = 0;
                            info.title       = ("[" + stStr + "] " + sObj->getProperty ("title").toString()).toStdString();
                            info.authorName  = (subCode + (rej.isNotEmpty() ? (" - " + rej) : juce::String {})).toStdString();
                            info.tags.push_back (stStr.toStdString());
                            res.items.push_back (std::move (info));
                        }
                    }
                }
            }
            res.totalMatching = (uint32_t) res.items.size();
            if (cb)
            {
                juce::MessageManager::callAsync ([cb = std::move (cb), res = std::move (res)]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire))
                        cb (std::move (res));
                });
            }
        });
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
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            auto ids = loadSavedIdsLocked();
            ids.erase (std::remove (ids.begin(), ids.end(), id), ids.end());
            saveSavedIdsLocked (ids);
        }
        const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
        if (! code.empty())
            getItemFolderForCode (juce::String (code)).deleteRecursively();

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
        juce::String baseUrl;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
        }

        launchWorker ([id, code, baseUrl, cb = std::move (cb)]()
        {
            auto body = std::make_unique<juce::DynamicObject>();
            body->setProperty ("voter_id", "app-" + juce::SystemStats::getDeviceDescription().substring (0, 24));
            juce::String resp, err;
            int status = 0;
            const bool ok = httpPostJson (resolveUrl (baseUrl, "/api/workshop/items/" + juce::String (code) + "/vote"),
                                          juce::JSON::toString (juce::var (body.release()), true),
                                          resp, status, err, 8000);
            y2k::steam::workshop::ActionResult r;
            r.ok           = ok;
            r.resultCode   = status;
            r.itemId       = id;
            r.errorMessage = err.toStdString();
            if (cb)
            {
                juce::MessageManager::callAsync ([cb = std::move (cb), r = std::move (r)]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire))
                        cb (std::move (r));
                });
            }
        });
        return true;
    }

    bool webPublishItem (const y2k::steam::workshop::PublishRequest& req,
                         std::function<void (y2k::steam::workshop::PublishResult)> cb)
    {
        juce::String baseUrl;
        {
            std::lock_guard<std::mutex> lk (state().mutex);
            baseUrl = state().baseUrl;
        }
        const auto authorName = getSavedAuthorName();

        state().uploadActive.store (true, std::memory_order_release);
        state().uploadStage.store ((int) y2k::steam::workshop::UploadStage::preparingContent, std::memory_order_release);

        launchWorker ([req, baseUrl, authorName, cb = std::move (cb)]()
        {
            y2k::steam::workshop::PublishResult res;
            const juce::File contentDir (juce::String::fromUTF8 (req.contentFolder.c_str()));
            const juce::File previewFile (juce::String::fromUTF8 (req.previewFile.c_str()));

            juce::MemoryBlock zipBytes;
            juce::String err;
            if (! y2k::preset::packPackageDirectoryToZip (contentDir, zipBytes, err))
            {
                res.errorMessage = err.toStdString();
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

                auto obj = std::make_unique<juce::DynamicObject>();
                obj->setProperty ("title",       juce::String::fromUTF8 (req.title.c_str()));
                obj->setProperty ("description", juce::String::fromUTF8 (req.description.c_str()));
                obj->setProperty ("author_name", authorName);

                juce::String kindSlug = "full";
                juce::Array<juce::var> tagsArr;
                for (const auto& t : req.tags)
                {
                    const auto ts = juce::String::fromUTF8 (t.c_str()).trim();
                    const auto low = ts.toLowerCase();
                    if (low == "layout")       kindSlug = "layout";
                    else if (low == "palette") kindSlug = "palette";
                    else if (low == "full setup") kindSlug = "full";
                    else if (ts.isNotEmpty())  tagsArr.add (ts);
                }
                obj->setProperty ("kind",        kindSlug);
                obj->setProperty ("tags",        juce::var (tagsArr));
                obj->setProperty ("short_code",  shortCode);
                obj->setProperty ("package_b64", juce::Base64::toBase64 (zipBytes.getData(), zipBytes.getSize()));
                if (prevBytes.getSize() > 0)
                    obj->setProperty ("preview_b64", juce::Base64::toBase64 (prevBytes.getData(), prevBytes.getSize()));
                if (! req.metadata.empty())
                {
                    const auto parsedMeta = juce::JSON::parse (juce::String::fromUTF8 (req.metadata.c_str()));
                    if (parsedMeta.isObject())
                        obj->setProperty ("meta", parsedMeta);
                }

                state().uploadStage.store ((int) y2k::steam::workshop::UploadStage::uploadingContent, std::memory_order_release);

                juce::String respText, postErr;
                int status = 0;
                const bool httpOk = httpPostJson (resolveUrl (baseUrl, "/api/workshop/submissions"),
                                                  juce::JSON::toString (juce::var (obj.release()), true),
                                                  respText, status, postErr, 30000);
                const auto parsedResp = juce::JSON::parse (respText);
                if (httpOk && parsedResp.isObject() && (bool) parsedResp.getProperty ("ok", false))
                {
                    const auto subCode = parsedResp.getProperty ("sub_code", "").toString();
                    {
                        std::lock_guard<std::mutex> lk (state().mutex);
                        recordMySubmissionLocked (subCode, juce::String::fromUTF8 (req.title.c_str()));
                    }
                    res.ok           = true;
                    res.resultCode   = status;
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

            if (cb)
            {
                juce::MessageManager::callAsync ([cb = std::move (cb), res = std::move (res)]() mutable
                {
                    if (! state().shuttingDown.load (std::memory_order_acquire))
                        cb (std::move (res));
                });
            }
        });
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

void shutdown()
{
    state().shuttingDown.store (true, std::memory_order_release);
    y2k::steam::workshop::detail::installCommunityBackend (nullptr);
    state().cancelAllActiveStreams();
    state().joinAllWorkers();
}

void setBaseUrl (const juce::String& url)
{
    std::lock_guard<std::mutex> lk (state().mutex);
    auto trimmed = url.trim();
    while (trimmed.endsWithChar ('/'))
        trimmed = trimmed.dropLastCharacters (1);
    if (trimmed.isNotEmpty())
        state().baseUrl = trimmed;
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

    launchWorker ([codeId, baseUrl, onComplete = std::move (onComplete)]()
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
                    res.errorMessage = "Invalid item metadata returned from Community Workshop.";
                }
            }
        }

        if (onComplete)
        {
            juce::MessageManager::callAsync ([onComplete = std::move (onComplete), res = std::move (res)]() mutable
            {
                if (! state().shuttingDown.load (std::memory_order_acquire))
                    onComplete (std::move (res));
            });
        }
    });
}

} // namespace y2k::workshop_web
