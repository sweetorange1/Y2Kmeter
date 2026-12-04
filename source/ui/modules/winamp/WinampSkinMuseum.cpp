#include "source/ui/modules/winamp/WinampSkinMuseum.h"
#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/Y2KLogging.h"

#include <algorithm>
#include <random>

namespace y2k::winamp
{

struct WinampSkinMuseumClient::ActiveStreamRegistry
{
    std::mutex mutex;
    std::vector<std::shared_ptr<juce::WebInputStream>> streams;

    void add (const std::shared_ptr<juce::WebInputStream>& s)
    {
        std::lock_guard<std::mutex> lock (mutex);
        streams.push_back (s);
    }

    void remove (const juce::WebInputStream* raw)
    {
        std::lock_guard<std::mutex> lock (mutex);
        streams.erase (std::remove_if (streams.begin(), streams.end(),
                                       [raw] (const auto& p) { return p.get() == raw; }),
                       streams.end());
    }

    std::vector<std::shared_ptr<juce::WebInputStream>> snapshot()
    {
        std::lock_guard<std::mutex> lock (mutex);
        return streams;
    }

    void cancelAll()
    {
        auto snap = snapshot();
        for (auto& s : snap)
            if (s != nullptr)
                s->cancel();
    }
};

namespace
{
    constexpr int kHttpTimeoutMs = 8000;

    struct ScopedStreamRegistration
    {
        std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry> reg;
        std::shared_ptr<juce::WebInputStream> stream;

        ScopedStreamRegistration (std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry> r,
                                  std::shared_ptr<juce::WebInputStream> s)
            : reg (std::move (r)), stream (std::move (s))
        {
            if (reg != nullptr && stream != nullptr)
                reg->add (stream);
        }

        ~ScopedStreamRegistration()
        {
            if (reg != nullptr && stream != nullptr)
                reg->remove (stream.get());
        }
    };

    juce::String sanitizeFileComponent (const juce::String& raw)
    {
        juce::String out;
        out.preallocateBytes (raw.getNumBytesAsUTF8() + 4);
        for (auto ch : raw)
        {
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')
                out += juce::String::charToString (ch);
            else if (ch == ' ')
                out += '_';
        }
        out = out.trimCharactersAtStart ("._ ").trimCharactersAtEnd ("._ ");
        if (out.length() > 64)
            out = out.substring (0, 64);
        return out.isNotEmpty() ? out : juce::String ("skin");
    }

    juce::String escapeGraphqlString (const juce::String& s)
    {
        juce::String out;
        out.preallocateBytes (s.getNumBytesAsUTF8() + 16);
        for (auto ch : s)
        {
            if (ch == '\\')      out += "\\\\";
            else if (ch == '"')  out += "\\\"";
            else if (ch == '\n') out += " ";
            else if (ch == '\r') {}
            else                 out += juce::String::charToString (ch);
        }
        return out;
    }

    // Cancellable HTTP POST with JSON body using juce::WebInputStream
    bool httpPostJson (const juce::String& urlStr,
                       const juce::String& jsonBody,
                       const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                       const std::function<bool()>& isCancelled,
                       juce::String& responseOut,
                       juce::String& errorOut)
    {
        if (isCancelled && isCancelled())
        {
            errorOut = "Cancelled";
            return false;
        }

        juce::URL url (urlStr);
        url = url.withPOSTData (jsonBody);

        auto stream = std::make_shared<juce::WebInputStream> (url, true);
        stream->withCustomRequestCommand ("POST")
               .withExtraHeaders ("Content-Type: application/json\r\n"
                                  "Accept: application/json\r\n"
                                  "User-Agent: Y2Kmeter/3.5.7\r\n")
               .withConnectionTimeout (kHttpTimeoutMs)
               .withNumRedirectsToFollow (5);

        ScopedStreamRegistration guard (reg, stream);
        if (isCancelled && isCancelled())
        {
            stream->cancel();
            errorOut = "Cancelled";
            return false;
        }

        if (! stream->connect (nullptr) || stream->isError())
        {
            const int sc = stream->getStatusCode();
            Y2K_LOG ("[WinampMuseum] POST connect failed url=" + urlStr
                     + " status=" + juce::String (sc)
                     + " bodyBytes=" + juce::String ((int) jsonBody.getNumBytesAsUTF8()));
            errorOut = "Network error: unable to connect to skins.webamp.org";
            return false;
        }

        const int statusCode = stream->getStatusCode();
        juce::MemoryBlock mb;
        char buf[16384];
        while (! stream->isExhausted())
        {
            if (isCancelled && isCancelled())
            {
                stream->cancel();
                errorOut = "Cancelled";
                return false;
            }
            const int got = stream->read (buf, (int) sizeof (buf));
            if (got <= 0)
                break;
            mb.append (buf, (size_t) got);
        }

        if (statusCode != 0 && (statusCode < 200 || statusCode >= 300))
        {
            errorOut = "HTTP " + juce::String (statusCode) + " from skin server";
            return false;
        }

        responseOut = mb.toString();
        if (responseOut.isEmpty())
        {
            errorOut = "Empty response from skin server";
            return false;
        }
        return true;
    }

    // Cancellable HTTP GET returning binary bytes
    bool httpGetBytes (const juce::String& urlStr,
                       const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                       const std::function<bool()>& isCancelled,
                       juce::MemoryBlock& outBytes,
                       juce::String& errorOut)
    {
        if (urlStr.isEmpty())
        {
            errorOut = "Empty download URL";
            return false;
        }
        if (isCancelled && isCancelled())
        {
            errorOut = "Cancelled";
            return false;
        }

        juce::URL url (urlStr);
        auto stream = std::make_shared<juce::WebInputStream> (url, false);
        stream->withCustomRequestCommand ("GET")
               .withExtraHeaders ("User-Agent: Y2Kmeter/3.5.7\r\n")
               .withConnectionTimeout (kHttpTimeoutMs)
               .withNumRedirectsToFollow (5);

        ScopedStreamRegistration guard (reg, stream);
        if (isCancelled && isCancelled())
        {
            stream->cancel();
            errorOut = "Cancelled";
            return false;
        }

        if (! stream->connect (nullptr) || stream->isError())
        {
            errorOut = "Network error while downloading asset";
            return false;
        }

        const int statusCode = stream->getStatusCode();
        outBytes.reset();
        char buf[16384];
        while (! stream->isExhausted())
        {
            if (isCancelled && isCancelled())
            {
                stream->cancel();
                errorOut = "Cancelled";
                return false;
            }
            const int got = stream->read (buf, (int) sizeof (buf));
            if (got <= 0)
                break;
            outBytes.append (buf, (size_t) got);
        }

        if (statusCode != 0 && (statusCode < 200 || statusCode >= 300))
        {
            errorOut = "HTTP " + juce::String (statusCode) + " downloading asset";
            return false;
        }
        if (outBytes.getSize() == 0)
        {
            errorOut = "Downloaded 0 bytes";
            return false;
        }
        return true;
    }

    // GraphQL POST with automatic GET (?query=...) fallback for WinINet/proxy resilience
    bool httpGraphqlQuery (const juce::String& urlStr,
                           const juce::String& jsonBody,
                           const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                           const std::function<bool()>& isCancelled,
                           juce::String& responseOut,
                           juce::String& errorOut)
    {
        if (httpPostJson (urlStr, jsonBody, reg, isCancelled, responseOut, errorOut))
            return true;

        if (isCancelled && isCancelled())
            return false;

        // Extract raw GraphQL "query" string from jsonBody and retry via GET
        juce::var parsed;
        if (juce::JSON::parse (jsonBody, parsed).wasOk() && parsed.isObject())
        {
            const auto gql = parsed.getProperty ("query", juce::var()).toString();
            if (gql.isNotEmpty())
            {
                const juce::String getUrl = urlStr + "?query=" + juce::URL::addEscapeChars (gql, true);
                juce::MemoryBlock mb;
                juce::String getErr;
                if (httpGetBytes (getUrl, reg, isCancelled, mb, getErr))
                {
                    responseOut = mb.toString();
                    if (responseOut.isNotEmpty())
                    {
                        Y2K_LOG ("[WinampMuseum] GraphQL GET fallback succeeded (" + juce::String ((int) mb.getSize()) + " bytes)");
                        return true;
                    }
                }
                Y2K_LOG ("[WinampMuseum] GraphQL GET fallback failed: " + getErr);
            }
        }
        return false;
    }

    class LambdaJob final : public juce::ThreadPoolJob
    {
    public:
        LambdaJob (const juce::String& name, std::function<void (const juce::ThreadPoolJob&)> fn)
            : juce::ThreadPoolJob (name), fn_ (std::move (fn)) {}

        JobStatus runJob() override
        {
            if (! shouldExit() && fn_)
                fn_ (*this);
            return jobHasFinished;
        }

    private:
        std::function<void (const juce::ThreadPoolJob&)> fn_;
    };
}

// ============================================================================
// Persistent cache directories
// ============================================================================
juce::File getWinampSkinsDir()
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile ("Application Support");
   #endif
    auto dir = base.getChildFile ("Y2Kmeter").getChildFile ("winamp_skins");
    dir.createDirectory();
    return dir;
}

juce::File getWinampThumbsDir()
{
    auto dir = getWinampSkinsDir().getChildFile ("thumbs");
    dir.createDirectory();
    return dir;
}

juce::String formatSkinDisplayName (const juce::String& filename)
{
    auto name = filename.trim();
    if (name.endsWithIgnoreCase (".wsz") || name.endsWithIgnoreCase (".zip"))
        name = name.dropLastCharacters (4);

    const int sep = name.indexOf ("__");
    if (sep == 32)
        name = name.substring (34);

    name = name.replaceCharacter ('_', ' ').trim();
    return name.isNotEmpty() ? name : juce::String ("Unnamed Skin");
}

// ============================================================================
// Pure GraphQL builders & parsers (unit-tested)
// ============================================================================
juce::String buildMuseumBrowseGraphqlBody (int first, int offset)
{
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    juce::String gql;
    gql << "{ skins(first: " << first << ", offset: " << offset << ", sort: MUSEUM) { "
        << "count nodes { __typename md5 filename download_url screenshot_url nsfw } } }";

    auto obj = std::make_unique<juce::DynamicObject>();
    obj->setProperty ("query", gql);
    return juce::JSON::toString (juce::var (obj.release()), true);
}

juce::String buildMuseumSearchGraphqlBody (const juce::String& query, int first, int offset)
{
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    juce::String gql;
    gql << "{ search_classic_skins(query: \"" << escapeGraphqlString (query.trim())
        << "\", first: " << first << ", offset: " << offset << ", nsfw: false) { "
        << "md5 filename download_url screenshot_url nsfw } }";

    auto obj = std::make_unique<juce::DynamicObject>();
    obj->setProperty ("query", gql);
    return juce::JSON::toString (juce::var (obj.release()), true);
}

MuseumPageResult parseMuseumGraphqlResponse (const juce::String& jsonText, bool isSearchResponse)
{
    MuseumPageResult res;
    juce::var parsed;
    auto err = juce::JSON::parse (jsonText, parsed);
    if (err.failed() || ! parsed.isObject())
    {
        res.error = "Invalid JSON response from skin server";
        return res;
    }

    auto* root = parsed.getDynamicObject();
    if (root == nullptr)
    {
        res.error = "Malformed JSON root";
        return res;
    }

    if (auto errors = root->getProperty ("errors"); errors.isArray() && errors.size() > 0)
    {
        if (auto* e0 = errors[0].getDynamicObject())
            res.error = e0->getProperty ("message").toString();
        if (res.error.isEmpty())
            res.error = "GraphQL query error";
        return res;
    }

    auto* dataObj = root->getProperty ("data").getDynamicObject();
    if (dataObj == nullptr)
    {
        res.error = "Missing data field in response";
        return res;
    }

    juce::var listVar;
    if (isSearchResponse)
    {
        listVar = dataObj->getProperty ("search_classic_skins");
    }
    else
    {
        auto* skinsObj = dataObj->getProperty ("skins").getDynamicObject();
        if (skinsObj == nullptr)
        {
            res.error = "Missing skins field in response";
            return res;
        }
        res.totalCount = (int) skinsObj->getProperty ("count");
        listVar = skinsObj->getProperty ("nodes");
    }

    if (! listVar.isArray())
    {
        res.ok = true;
        return res;
    }

    const int n = listVar.size();
    res.skins.reserve ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        auto* item = listVar[i].getDynamicObject();
        if (item == nullptr)
            continue;

        const auto typeName = item->getProperty ("__typename").toString();
        if (typeName.isNotEmpty() && typeName != "ClassicSkin")
            continue;

        const bool isNsfw = (bool) item->getProperty ("nsfw");
        if (isNsfw)
            continue;

        MuseumSkinInfo info;
        info.md5           = item->getProperty ("md5").toString().trim();
        info.filename      = item->getProperty ("filename").toString().trim();
        info.displayName   = formatSkinDisplayName (info.filename);
        info.downloadUrl   = item->getProperty ("download_url").toString().trim();
        info.screenshotUrl = item->getProperty ("screenshot_url").toString().trim();
        info.nsfw          = false;

        if (info.md5.isEmpty() || info.downloadUrl.isEmpty())
            continue;

        info.localFile = WinampSkinMuseumClient::findCachedSkinFile (info.md5);
        res.skins.push_back (std::move (info));
    }

    if (isSearchResponse)
        res.totalCount = (int) res.skins.size();

    res.ok = true;
    return res;
}

// ============================================================================
// Local cache helpers
// ============================================================================
juce::File WinampSkinMuseumClient::findCachedSkinFile (const juce::String& md5)
{
    if (md5.isEmpty())
        return {};
    auto dir = getWinampSkinsDir();
    juce::Array<juce::File> matches;
    dir.findChildFiles (matches, juce::File::findFiles, false, md5 + "__*.wsz");
    if (! matches.isEmpty())
        return matches[0];
    auto direct = dir.getChildFile (md5 + ".wsz");
    if (direct.existsAsFile())
        return direct;
    return {};
}

juce::File WinampSkinMuseumClient::importLocalSkinToCache (const juce::File& sourceWsz)
{
    if (! sourceWsz.existsAsFile())
        return {};
    auto dir = getWinampSkinsDir();
    if (sourceWsz.getParentDirectory() == dir)
        return sourceWsz;

    const auto cleanName = sanitizeFileComponent (sourceWsz.getFileNameWithoutExtension()) + ".wsz";
    auto dst = dir.getChildFile (cleanName);
    if (sourceWsz.copyFileTo (dst))
        return dst;
    return sourceWsz;
}

bool WinampSkinMuseumClient::deleteCachedSkin (const MuseumSkinInfo& info)
{
    const auto skinsDir = getWinampSkinsDir();
    juce::File target = info.localFile;
    if (! target.existsAsFile() && info.md5.isNotEmpty())
        target = findCachedSkinFile (info.md5);

    if (! target.existsAsFile() || ! target.isAChildOf (skinsDir))
        return false;

    const bool deleted = target.deleteFile();
    if (deleted && info.md5.isNotEmpty())
    {
        const auto thumb = getWinampThumbsDir().getChildFile (info.md5 + ".png");
        if (thumb.existsAsFile() && thumb.isAChildOf (getWinampThumbsDir()))
            thumb.deleteFile();
    }
    return deleted;
}

std::vector<MuseumSkinInfo> WinampSkinMuseumClient::listLocalCachedSkins()
{
    std::vector<MuseumSkinInfo> out;
    auto dir = getWinampSkinsDir();
    juce::Array<juce::File> files;
    dir.findChildFiles (files, juce::File::findFiles, false, "*.wsz;*.zip");

    std::sort (files.begin(), files.end(),
               [] (const juce::File& a, const juce::File& b)
               {
                   return a.getLastModificationTime() > b.getLastModificationTime();
               });

    for (const auto& f : files)
    {
        MuseumSkinInfo info;
        const auto stem = f.getFileNameWithoutExtension();
        if (stem.indexOf ("__") == 32)
            info.md5 = stem.substring (0, 32);
        else
            info.md5 = juce::String::toHexString (f.getFullPathName().hashCode64());
        info.filename    = f.getFileName();
        info.displayName = formatSkinDisplayName (f.getFileName());
        info.localFile   = f;
        out.push_back (std::move (info));
    }
    return out;
}

// ============================================================================
// WinampSkinMuseumClient lifecycle & async calls
// ============================================================================
WinampSkinMuseumClient::WinampSkinMuseumClient()
    : alive_ (std::make_shared<std::atomic<bool>> (true)),
      generation_ (std::make_shared<std::atomic<int>> (1)),
      activeStreams_ (std::make_shared<ActiveStreamRegistry>())
{
}

WinampSkinMuseumClient::~WinampSkinMuseumClient()
{
    alive_->store (false, std::memory_order_release);
    generation_->fetch_add (1, std::memory_order_acq_rel);
    activeStreams_->cancelAll();
    pool_.removeAllJobs (true, 1500);
    cancelPool_.removeAllJobs (true, 500);
}

void WinampSkinMuseumClient::cancelPendingJobs()
{
    // 100% NON-BLOCKING (< 0.1 ms guaranteed on UI thread even under hung WinINet/DNS):
    //   1) Bump generation so stale callbacks are discarded immediately.
    //   2) Snapshot active streams and abort them on dedicated cancelPool_ off UI thread.
    //   3) Remove queued jobs without waiting (timeOutMilliseconds = 0).
    generation_->fetch_add (1, std::memory_order_acq_rel);
    auto snap = activeStreams_->snapshot();
    if (! snap.empty())
    {
        cancelPool_.addJob (new LambdaJob ("WinampCancelStreams",
                                           [snap = std::move (snap)] (const juce::ThreadPoolJob&)
                                           {
                                               for (const auto& s : snap)
                                                   if (s != nullptr)
                                                       s->cancel();
                                           }),
                            true);
    }
    pool_.removeAllJobs (true, 0);
}

void WinampSkinMuseumClient::fetchMuseumPageAsync (int first, int offset,
                                                   std::function<void (MuseumPageResult)> onDone)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    const auto body = buildMuseumBrowseGraphqlBody (first, offset);

    pool_.addJob (new LambdaJob ("WinampMuseumBrowse",
                                 [body, gen, alive, genPtr, reg, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     juce::String resp, err;
                                     MuseumPageResult res;
                                     if (httpGraphqlQuery (kGraphqlEndpoint, body, reg, cancelled, resp, err))
                                         res = parseMuseumGraphqlResponse (resp, false);
                                     else
                                         res.error = err;

                                     if (cancelled())
                                         return;

                                     juce::MessageManager::callAsync (
                                         [alive, genPtr, gen, res = std::move (res), cb = std::move (cb)]() mutable
                                         {
                                             if (! alive->load (std::memory_order_acquire))
                                                 return;
                                             if (genPtr->load (std::memory_order_acquire) != gen)
                                                 return;
                                             if (cb)
                                                 cb (std::move (res));
                                         });
                                 }),
                  true);
}

void WinampSkinMuseumClient::searchSkinsAsync (const juce::String& query, int first, int offset,
                                               std::function<void (MuseumPageResult)> onDone)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    const auto body = buildMuseumSearchGraphqlBody (query, first, offset);

    pool_.addJob (new LambdaJob ("WinampMuseumSearch",
                                 [body, gen, alive, genPtr, reg, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     juce::String resp, err;
                                     MuseumPageResult res;
                                     if (httpGraphqlQuery (kGraphqlEndpoint, body, reg, cancelled, resp, err))
                                         res = parseMuseumGraphqlResponse (resp, true);
                                     else
                                         res.error = err;

                                     if (cancelled())
                                         return;

                                     juce::MessageManager::callAsync (
                                         [alive, genPtr, gen, res = std::move (res), cb = std::move (cb)]() mutable
                                         {
                                             if (! alive->load (std::memory_order_acquire))
                                                 return;
                                             if (genPtr->load (std::memory_order_acquire) != gen)
                                                 return;
                                             if (cb)
                                                 cb (std::move (res));
                                         });
                                 }),
                  true);
}

void WinampSkinMuseumClient::downloadSkinAsync (const MuseumSkinInfo& info,
                                                std::function<void (bool ok,
                                                                    juce::File localWsz,
                                                                    juce::String error)> onDone)
{
    if (info.localFile.existsAsFile())
    {
        if (onDone)
            onDone (true, info.localFile, {});
        return;
    }

    auto alive = alive_;
    auto reg   = activeStreams_;
    pool_.addJob (new LambdaJob ("WinampDownloadWsz",
                                 [info, alive, reg, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit() || ! alive->load (std::memory_order_acquire);
                                     };

                                     if (auto cached = findCachedSkinFile (info.md5); cached.existsAsFile())
                                     {
                                         juce::MessageManager::callAsync ([alive, cached, cb = std::move (cb)]() mutable
                                         {
                                             if (alive->load (std::memory_order_acquire) && cb)
                                                 cb (true, cached, {});
                                         });
                                         return;
                                     }

                                     juce::MemoryBlock bytes;
                                     juce::String err;
                                     bool ok = httpGetBytes (info.downloadUrl, reg, cancelled, bytes, err);
                                     juce::File outFile;
                                     if (ok && ! cancelled())
                                     {
                                         const auto cleanName = sanitizeFileComponent (
                                             info.filename.endsWithIgnoreCase (".wsz")
                                                 ? info.filename.dropLastCharacters (4)
                                                 : info.filename);
                                         outFile = getWinampSkinsDir().getChildFile (info.md5 + "__" + cleanName + ".wsz");
                                         if (! outFile.replaceWithData (bytes.getData(), bytes.getSize()))
                                         {
                                             ok = false;
                                             err = "Failed to save skin to local cache";
                                         }
                                     }

                                     if (cancelled())
                                         return;

                                     juce::MessageManager::callAsync ([alive, ok, outFile, err, cb = std::move (cb)]() mutable
                                     {
                                         if (alive->load (std::memory_order_acquire) && cb)
                                             cb (ok, outFile, err);
                                     });
                                 }),
                  true);
}

void WinampSkinMuseumClient::fetchRandomSkinAsync (std::function<void (bool ok,
                                                                       MuseumSkinInfo info,
                                                                       juce::File localWsz,
                                                                       juce::String error)> onDone)
{
    auto alive = alive_;
    auto reg   = activeStreams_;
    pool_.addJob (new LambdaJob ("WinampRandomSkin",
                                 [alive, reg, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit() || ! alive->load (std::memory_order_acquire);
                                     };

                                     std::random_device rd;
                                     std::mt19937 rng (rd());
                                     std::uniform_int_distribution<int> dist (0, 15000);
                                     const int offset = dist (rng);

                                     juce::String resp, err;
                                     const auto body = buildMuseumBrowseGraphqlBody (12, offset);
                                     MuseumPageResult page;
                                     if (httpGraphqlQuery (kGraphqlEndpoint, body, reg, cancelled, resp, err))
                                         page = parseMuseumGraphqlResponse (resp, false);
                                     else
                                         page.error = err;

                                     if (cancelled())
                                         return;

                                     if (! page.ok || page.skins.empty())
                                     {
                                         const auto failMsg = page.error.isNotEmpty() ? page.error : juce::String ("No skin found");
                                         juce::MessageManager::callAsync ([alive, failMsg, cb = std::move (cb)]() mutable
                                         {
                                             if (alive->load (std::memory_order_acquire) && cb)
                                                 cb (false, {}, {}, failMsg);
                                         });
                                         return;
                                     }

                                     std::uniform_int_distribution<size_t> pickDist (0, page.skins.size() - 1);
                                     auto chosen = page.skins[pickDist (rng)];

                                     juce::File outFile = findCachedSkinFile (chosen.md5);
                                     bool ok = outFile.existsAsFile();
                                     if (! ok)
                                     {
                                         juce::MemoryBlock bytes;
                                         ok = httpGetBytes (chosen.downloadUrl, reg, cancelled, bytes, err);
                                         if (ok && ! cancelled())
                                         {
                                             const auto cleanName = sanitizeFileComponent (
                                                 chosen.filename.endsWithIgnoreCase (".wsz")
                                                     ? chosen.filename.dropLastCharacters (4)
                                                     : chosen.filename);
                                             outFile = getWinampSkinsDir().getChildFile (chosen.md5 + "__" + cleanName + ".wsz");
                                             if (! outFile.replaceWithData (bytes.getData(), bytes.getSize()))
                                             {
                                                 ok = false;
                                                 err = "Failed to save downloaded skin";
                                             }
                                         }
                                     }

                                     if (cancelled())
                                         return;

                                     chosen.localFile = outFile;
                                     juce::MessageManager::callAsync ([alive, ok, chosen, outFile, err, cb = std::move (cb)]() mutable
                                     {
                                         if (alive->load (std::memory_order_acquire) && cb)
                                             cb (ok, chosen, outFile, err);
                                     });
                                 }),
                  true);
}

void WinampSkinMuseumClient::fetchThumbnailAsync (const MuseumSkinInfo& info,
                                                  std::function<void (juce::String md5, juce::Image img)> onDone)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;

    pool_.addJob (new LambdaJob ("WinampThumbFetch",
                                 [info, gen, alive, genPtr, reg, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     if (cancelled())
                                         return;

                                     const auto thumbFile = getWinampThumbsDir().getChildFile (info.md5 + ".png");
                                     juce::Image img;

                                     if (thumbFile.existsAsFile())
                                     {
                                         juce::MemoryBlock mb;
                                         if (thumbFile.loadFileAsData (mb) && mb.getSize() > 8)
                                             img = decodeSkinImageData (mb.getData(), mb.getSize());
                                     }
                                     else if (info.screenshotUrl.isNotEmpty())
                                     {
                                         juce::MemoryBlock mb;
                                         juce::String err;
                                         if (httpGetBytes (info.screenshotUrl, reg, cancelled, mb, err) && mb.getSize() > 8)
                                         {
                                             img = decodeSkinImageData (mb.getData(), mb.getSize());
                                             if (img.isValid())
                                                 thumbFile.replaceWithData (mb.getData(), mb.getSize());
                                         }
                                     }
                                     else if (info.localFile.existsAsFile())
                                     {
                                         if (auto skin = WinampSkin::loadFromFile (info.localFile))
                                             img = skin->mainBmp;
                                     }

                                     if (! img.isValid() || cancelled())
                                         return;

                                     juce::MessageManager::callAsync (
                                         [alive, genPtr, gen, md5 = info.md5, img, cb = std::move (cb)]() mutable
                                         {
                                             if (! alive->load (std::memory_order_acquire))
                                                 return;
                                             if (genPtr->load (std::memory_order_acquire) != gen)
                                                 return;
                                             if (cb)
                                                 cb (md5, img);
                                         });
                                 }),
                  true);
}

} // namespace y2k::winamp
