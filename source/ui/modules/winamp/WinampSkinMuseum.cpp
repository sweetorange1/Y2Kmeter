#include "source/ui/modules/winamp/WinampSkinMuseum.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/ui/modules/winamp/WmpSkin.h"
#include "source/steam/Y2KSteam.h"
#include "source/Y2KLogging.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <random>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <objbase.h>
 #include <wincodec.h>
 #if defined (_MSC_VER)
  #pragma comment (lib, "windowscodecs.lib")
  #pragma comment (lib, "ole32.lib")
 #endif
#endif

namespace y2k::winamp
{

struct WinampSkinMuseumClient::ActiveStreamRegistry
{
    std::mutex mutex;
    bool       shuttingDown = false;
    std::vector<std::shared_ptr<juce::WebInputStream>> streams;

    void add (const std::shared_ptr<juce::WebInputStream>& s)
    {
        bool cancelImmediately = false;
        {
            std::lock_guard<std::mutex> lock (mutex);
            if (shuttingDown)
                cancelImmediately = true;
            else
                streams.push_back (s);
        }
        if (cancelImmediately && s != nullptr)
            s->cancel();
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

    std::vector<std::shared_ptr<juce::WebInputStream>> shutdownAndTakeAll()
    {
        std::vector<std::shared_ptr<juce::WebInputStream>> out;
        std::lock_guard<std::mutex> lock (mutex);
        shuttingDown = true;
        out.swap (streams);
        return out;
    }

    void cancelAll()
    {
        auto snap = snapshot();
        for (auto& s : snap)
            if (s != nullptr)
                s->cancel();
    }
};

struct WinampSkinMuseumClient::SharedCatalogCache
{
    std::mutex mutex;

    struct CachedMuseumPage
    {
        MuseumPageResult result;
        juce::int64      savedEpochMs = 0;
    };
    std::unordered_map<std::string, CachedMuseumPage> museumPages;
    bool museumPage0NormalRevalidating = false;
    bool museumPage0ShapedRevalidating = false;

    std::vector<MuseumSkinInfo>     wmpClassicCatalog;
    std::unordered_set<std::string> wmpClassicMd5s;
    juce::int64                     wmpClassicSavedAtMs    = 0;
    bool                            wmpClassicLoaded       = false;
    bool                            wmpClassicRevalidating = false;

    std::vector<MuseumSkinInfo>     wmpArchiveCatalog;
    juce::int64                     wmpArchiveSavedAtMs    = 0;
    bool                            wmpArchiveLoaded       = false;
    bool                            wmpArchiveRevalidating = false;

    std::vector<MuseumSkinInfo>     plingCatalog;
    juce::int64                     plingSavedAtMs    = 0;
    bool                            plingLoaded       = false;
    bool                            plingRevalidating = false;

    std::unordered_set<std::string> failedThumbMd5s;
};

struct InFlightDownload
{
    MuseumSkinInfo info;
    std::atomic<juce::int64> bytesDownloaded { 0 };
    std::atomic<juce::int64> totalBytes      { -1 };
    std::atomic<juce::int64> lastActivityMs  { 0 };
    std::atomic<bool>        stalled         { false };
    std::atomic<bool>        finished        { false };

    std::mutex streamMutex;
    std::shared_ptr<juce::WebInputStream> currentStream;

    std::mutex cbMutex;
    std::vector<WinampSkinMuseumClient::DownloadDoneCallback>     doneCallbacks;
    std::vector<WinampSkinMuseumClient::DownloadProgressCallback> progressCallbacks;
};

struct WinampSkinMuseumClient::DownloadRegistry
{
    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<InFlightDownload>> inFlight;
    std::vector<std::shared_ptr<InFlightDownload>> anonymousActive; // e.g. random-skin transfers

    std::vector<std::shared_ptr<InFlightDownload>> snapshotAllActive()
    {
        std::lock_guard<std::mutex> lock (mutex);
        std::vector<std::shared_ptr<InFlightDownload>> out;
        out.reserve (inFlight.size() + anonymousActive.size());
        for (const auto& kv : inFlight)
            if (kv.second != nullptr)
                out.push_back (kv.second);
        for (const auto& a : anonymousActive)
            if (a != nullptr)
                out.push_back (a);
        return out;
    }

    void addAnonymous (const std::shared_ptr<InFlightDownload>& entry)
    {
        std::lock_guard<std::mutex> lock (mutex);
        anonymousActive.push_back (entry);
    }

    void removeAnonymous (const InFlightDownload* raw)
    {
        std::lock_guard<std::mutex> lock (mutex);
        anonymousActive.erase (std::remove_if (anonymousActive.begin(), anonymousActive.end(),
                                               [raw] (const auto& p) { return p.get() == raw; }),
                               anonymousActive.end());
    }
};

namespace
{
    constexpr int         kHttpTimeoutMs           = 15000;
    constexpr int         kDownloadTimeoutMs       = 25000;
    constexpr juce::int64 kDownloadStallTimeoutMs  = 25000;
    constexpr int         kMaxDownloadAttempts     = 4;
    constexpr int         kDownloadChunkBytes      = 65536;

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

    class GuaranteedJob final : public juce::ThreadPoolJob
    {
    public:
        GuaranteedJob (const juce::String& name,
                       std::function<void (const juce::ThreadPoolJob&)> runFn,
                       std::function<void()> onDroppedWithoutRun)
            : juce::ThreadPoolJob (name),
              runFn_ (std::move (runFn)),
              onDropped_ (std::move (onDroppedWithoutRun)) {}

        ~GuaranteedJob() override
        {
            if (! ran_ && onDropped_)
                onDropped_();
        }

        JobStatus runJob() override
        {
            ran_ = true;
            if (runFn_)
                runFn_ (*this);
            return jobHasFinished;
        }

    private:
        std::function<void (const juce::ThreadPoolJob&)> runFn_;
        std::function<void()> onDropped_;
        bool ran_ = false;
    };
}

struct WinampSkinMuseumClient::DownloadStallWatchdog
{
    DownloadStallWatchdog (std::shared_ptr<DownloadRegistry> reg,
                           std::shared_ptr<juce::ThreadPool> cancelPool)
        : registry_ (std::move (reg)), cancelPool_ (std::move (cancelPool)) {}

    ~DownloadStallWatchdog()
    {
        stop();
    }

    void ensureStarted()
    {
        std::lock_guard<std::mutex> lk (mutex_);
        if (stopping_ || started_)
            return;
        started_ = true;
        worker_ = std::thread ([this] { runLoop(); });
    }

    void stop()
    {
        {
            std::lock_guard<std::mutex> lk (mutex_);
            if (stopping_)
                return;
            stopping_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }

private:
    void runLoop()
    {
        std::unique_lock<std::mutex> lk (mutex_);
        while (! stopping_)
        {
            cv_.wait_for (lk, std::chrono::milliseconds (1500), [this] { return stopping_; });
            if (stopping_)
                break;

            lk.unlock();
            checkStalls();
            lk.lock();
        }
    }

    void checkStalls()
    {
        if (registry_ == nullptr)
            return;

        const juce::int64 nowMs = juce::Time::currentTimeMillis();
        auto entries = registry_->snapshotAllActive();
        for (const auto& entry : entries)
        {
            if (entry == nullptr || entry->finished.load (std::memory_order_acquire))
                continue;
            const juce::int64 lastMs = entry->lastActivityMs.load (std::memory_order_acquire);
            if (lastMs <= 0 || (nowMs - lastMs) <= kDownloadStallTimeoutMs)
                continue;

            if (! entry->stalled.exchange (true, std::memory_order_acq_rel))
            {
                std::shared_ptr<juce::WebInputStream> streamToCancel;
                {
                    std::lock_guard<std::mutex> sl (entry->streamMutex);
                    streamToCancel = entry->currentStream;
                }
                Y2K_LOG ("[WinampMuseum] Download stalled (>25s without data): " + entry->info.displayName
                         + " bytes=" + juce::String (entry->bytesDownloaded.load (std::memory_order_acquire))
                         + "/" + juce::String (entry->totalBytes.load (std::memory_order_acquire)));
                if (streamToCancel != nullptr)
                {
                    cancelPool_->addJob (new LambdaJob ("WinampCancelStalledDownload",
                                                       [streamToCancel] (const juce::ThreadPoolJob&)
                                                       {
                                                           streamToCancel->cancel();
                                                       }),
                                        true);
                }
            }
        }
    }

    std::shared_ptr<DownloadRegistry> registry_;
    std::shared_ptr<juce::ThreadPool> cancelPool_;
    std::mutex                        mutex_;
    std::condition_variable           cv_;
    bool                              started_  = false;
    bool                              stopping_ = false;
    std::thread                       worker_;
};

namespace
{
    struct ScopedEntryStream
    {
        std::shared_ptr<InFlightDownload> entry;

        ScopedEntryStream (std::shared_ptr<InFlightDownload> e,
                           std::shared_ptr<juce::WebInputStream> s)
            : entry (std::move (e))
        {
            if (entry != nullptr)
            {
                std::lock_guard<std::mutex> lk (entry->streamMutex);
                entry->currentStream = std::move (s);
            }
        }

        ~ScopedEntryStream()
        {
            if (entry != nullptr)
            {
                std::lock_guard<std::mutex> lk (entry->streamMutex);
                entry->currentStream.reset();
            }
        }
    };

    struct ScopedAnonymousEntry
    {
        std::shared_ptr<WinampSkinMuseumClient::DownloadRegistry> reg;
        std::shared_ptr<InFlightDownload> entry;

        ScopedAnonymousEntry (std::shared_ptr<WinampSkinMuseumClient::DownloadRegistry> r,
                              std::shared_ptr<InFlightDownload> e)
            : reg (std::move (r)), entry (std::move (e))
        {
            if (reg != nullptr && entry != nullptr)
                reg->addAnonymous (entry);
        }

        ~ScopedAnonymousEntry()
        {
            if (entry != nullptr)
                entry->finished.store (true, std::memory_order_release);
            if (reg != nullptr && entry != nullptr)
                reg->removeAnonymous (entry.get());
        }
    };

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

    // Deterministic 32-char lowercase hex identifier (compatible with 32-char md5__name cache keys)
    juce::String makeDeterministicHexId32 (const juce::String& input)
    {
        const auto utf8 = input.toRawUTF8();
        const size_t len = std::strlen (utf8);
        uint64_t h1 = 14695981039346656037ull;
        uint64_t h2 = 1099511628211ull ^ 0x9E3779B97F4A7C15ull;
        for (size_t i = 0; i < len; ++i)
        {
            const uint8_t b = (uint8_t) utf8[i];
            h1 ^= b;
            h1 *= 1099511628211ull;
            h2 ^= (uint64_t) (b + (uint8_t) (i * 31u));
            h2 *= 14029467366897019727ull;
        }
        h1 ^= (h1 >> 33);
        h2 ^= (h2 >> 31);
        return juce::String::toHexString ((juce::int64) h1).paddedLeft ('0', 16).toLowerCase()
             + juce::String::toHexString ((juce::int64) h2).paddedLeft ('0', 16).toLowerCase();
    }

    juce::String unescapeHtmlBasic (juce::String s)
    {
        s = s.replace ("&amp;",  "&")
             .replace ("&lt;",   "<")
             .replace ("&gt;",   ">")
             .replace ("&quot;", "\"")
             .replace ("&#39;",  "'")
             .replace ("&apos;", "'")
             .replace ("&nbsp;", " ");
        return s;
    }

    juce::String stripHtmlTags (const juce::String& html)
    {
        juce::String out;
        out.preallocateBytes (html.getNumBytesAsUTF8() + 4);
        bool inTag = false;
        for (auto ch : html)
        {
            if (ch == '<')      inTag = true;
            else if (ch == '>') inTag = false;
            else if (! inTag)   out += juce::String::charToString (ch);
        }
        return unescapeHtmlBasic (out).trim();
    }

    juce::String extractFirstHtmlAttr (const juce::String& snippet, const juce::String& attrName)
    {
        const auto lower = snippet.toLowerCase();
        const auto needle = attrName.toLowerCase() + "=";
        int pos = 0;
        while ((pos = lower.indexOf (pos, needle)) >= 0)
        {
            const int valStart = pos + needle.length();
            if (valStart >= snippet.length())
                break;
            const auto quote = snippet[valStart];
            if (quote == '"' || quote == '\'')
            {
                const int end = snippet.indexOfChar (valStart + 1, quote);
                if (end > valStart + 1)
                    return unescapeHtmlBasic (snippet.substring (valStart + 1, end).trim());
            }
            pos = valStart + 1;
        }
        return {};
    }

    juce::String encodeUrlSpaces (const juce::String& u)
    {
        return u.trim().replace (" ", "%20");
    }

    juce::String stripKnownSkinExtension (const juce::String& filename)
    {
        auto s = filename.trim();
        if (s.endsWithIgnoreCase (".wsz") || s.endsWithIgnoreCase (".zip") || s.endsWithIgnoreCase (".wmz"))
            return s.dropLastCharacters (4);
        return s;
    }

    bool isWmpInfo (const MuseumSkinInfo& info)
    {
        return info.isWmpFreeform
            || info.filename.endsWithIgnoreCase (".wmz")
            || info.downloadUrl.endsWithIgnoreCase (".wmz")
            || info.localFile.hasFileExtension (".wmz");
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
                                  "User-Agent: Y2Kmeter/3.7.4\r\n")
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
            if (mb.getSize() + (size_t) got > 8u * 1024u * 1024u)
            {
                stream->cancel();
                errorOut = "Response exceeded 8 MB safety limit";
                return false;
            }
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

    // Cancellable HTTP GET returning binary bytes (bounded by maxBytes to block unbounded stream bombs)
    bool httpGetBytes (const juce::String& urlStr,
                       const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                       const std::function<bool()>& isCancelled,
                       juce::MemoryBlock& outBytes,
                       juce::String& errorOut,
                       int timeoutMs = kHttpTimeoutMs,
                       size_t maxBytes = 32u * 1024u * 1024u)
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

        juce::URL url (encodeUrlSpaces (urlStr));
        auto stream = std::make_shared<juce::WebInputStream> (url, false);
        stream->withCustomRequestCommand ("GET")
               .withExtraHeaders ("User-Agent: Y2Kmeter/3.7.4\r\n")
               .withConnectionTimeout (timeoutMs)
               .withNumRedirectsToFollow (6);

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
        const juce::int64 expectedLen = stream->getTotalLength();
        if (expectedLen > (juce::int64) maxBytes)
        {
            stream->cancel();
            errorOut = "Remote asset exceeds maximum allowed size";
            return false;
        }
        const size_t initialCap = (expectedLen > 0 && expectedLen <= 16 * 1024 * 1024)
                                      ? (size_t) expectedLen
                                      : (size_t) 16384;
        juce::MemoryOutputStream mos (initialCap);
        char buf[32768];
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
            if (mos.getDataSize() + (size_t) got > maxBytes)
            {
                stream->cancel();
                errorOut = "Remote asset exceeded maximum allowed size";
                return false;
            }
            mos.write (buf, (size_t) got);
        }

        if (statusCode != 0 && (statusCode < 200 || statusCode >= 300))
        {
            errorOut = "HTTP " + juce::String (statusCode) + " downloading asset";
            return false;
        }
        if (mos.getDataSize() == 0)
        {
            errorOut = "Downloaded 0 bytes";
            return false;
        }
        outBytes.replaceAll (mos.getData(), mos.getDataSize());
        return true;
    }

    juce::int64 parseContentLengthHeader (const juce::StringPairArray& headers)
    {
        const auto val = headers.getValue ("Content-Length", {}).trim();
        if (val.isEmpty())
            return -1;
        const juce::int64 parsed = val.getLargeIntValue();
        return parsed > 0 ? parsed : -1;
    }

    juce::int64 parseContentRangeTotal (const juce::StringPairArray& headers)
    {
        // Format: "bytes 1048576-60530990/60530991"
        const auto val = headers.getValue ("Content-Range", {}).trim();
        const int slash = val.lastIndexOfChar ('/');
        if (slash < 0)
            return -1;
        const auto totalStr = val.substring (slash + 1).trim();
        if (totalStr == "*" || totalStr.isEmpty())
            return -1;
        const juce::int64 parsed = totalStr.getLargeIntValue();
        return parsed > 0 ? parsed : -1;
    }

    bool parseContentRangeBounds (const juce::StringPairArray& headers,
                                  juce::int64& outStart,
                                  juce::int64& outTotal)
    {
        // Format: "bytes 45688-111223/111224"
        const auto val = headers.getValue ("Content-Range", {}).trim();
        if (! val.startsWithIgnoreCase ("bytes "))
            return false;
        const auto rest = val.substring (6).trim();
        const int dash  = rest.indexOfChar ('-');
        const int slash = rest.indexOfChar ('/');
        if (dash <= 0 || slash <= dash)
            return false;
        outStart = rest.substring (0, dash).trim().getLargeIntValue();
        const auto totStr = rest.substring (slash + 1).trim();
        outTotal = (totStr == "*" || totStr.isEmpty()) ? -1 : totStr.getLargeIntValue();
        return outStart >= 0;
    }

   #if JUCE_WINDOWS
    template <typename T>
    struct ScopedThumbComPtr
    {
        T* ptr = nullptr;
        ~ScopedThumbComPtr() { if (ptr != nullptr) ptr->Release(); }
        T** put() noexcept { return &ptr; }
        T* operator->() const noexcept { return ptr; }
        explicit operator bool() const noexcept { return ptr != nullptr; }
    };

    // Pure-CPU Windows WIC decoder -> SoftwareImageType ARGB (thread-local factory, zero D2D/CoUninit on UI)
    juce::Image decodeThumbWithWicToSoftwareArgb (const uint8_t* bytes, size_t sizeBytes)
    {
        if (bytes == nullptr || sizeBytes < 8 || sizeBytes > 16u * 1024u * 1024u)
            return {};
        return y2k::winwic::decodeMemoryToSoftwareArgb (bytes, sizeBytes, 4096);
    }
   #endif

    juce::Image decodeThumbnailImageFast (const void* data, size_t sizeBytes)
    {
        if (data == nullptr || sizeBytes < 8)
            return {};
        const auto* bytes = static_cast<const uint8_t*> (data);
        // BMP is already pure-CPU software decoded inside decodeSkinImageData
        if (bytes[0] == 'B' && bytes[1] == 'M')
            return decodeSkinImageData (data, sizeBytes);
       #if JUCE_WINDOWS
        if (auto wicImg = decodeThumbWithWicToSoftwareArgb (bytes, sizeBytes); wicImg.isValid())
            return wicImg;
       #endif
        return decodeSkinImageData (data, sizeBytes);
    }

    juce::Image scaleThumbnailSoftware (const juce::Image& src, int maxW, int maxH)
    {
        if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
            return {};
        if (src.getWidth() <= maxW && src.getHeight() <= maxH)
            return src;

        const float sx = (float) maxW / (float) src.getWidth();
        const float sy = (float) maxH / (float) src.getHeight();
        const float s  = juce::jmin (sx, sy);
        const int dstW = juce::jmax (1, (int) std::round ((float) src.getWidth() * s));
        const int dstH = juce::jmax (1, (int) std::round ((float) src.getHeight() * s));

        juce::Image dst (juce::Image::ARGB, dstW, dstH, true, juce::SoftwareImageType());
        juce::Graphics g (dst);
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImage (src, 0, 0, dstW, dstH, 0, 0, src.getWidth(), src.getHeight());
        return dst;
    }

    void applySimpleColorKeySoftware (juce::Image& img, juce::Colour keyCol)
    {
        if (! img.isValid())
            return;
        const uint8_t kr = keyCol.getRed();
        const uint8_t kg = keyCol.getGreen();
        const uint8_t kb = keyCol.getBlue();
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readWrite);
        if (bd.pixelStride != 4)
            return;
        for (int y = 0; y < bd.height; ++y)
        {
            auto* row = bd.getLinePointer (y);
            for (int x = 0; x < bd.width; ++x)
            {
                auto* px = row + x * 4;
                // JUCE Software ARGB little-endian is BGRA premultiplied
                if (std::abs ((int) px[2] - (int) kr) <= 4
                    && std::abs ((int) px[1] - (int) kg) <= 4
                    && std::abs ((int) px[0] - (int) kb) <= 4)
                {
                    px[0] = px[1] = px[2] = px[3] = 0;
                }
            }
        }
    }

    // Bounded HTTP GET with explicit Range header for lazy Archive.org ZIP EOCD/entry peeking
    bool httpGetRangeBytes (const juce::String& urlStr,
                            const juce::String& rangeHeader,
                            const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                            const std::function<bool()>& isCancelled,
                            juce::MemoryBlock& outBytes,
                            juce::int64& outRangeStart,
                            juce::int64& outTotalSize,
                            size_t maxAllowedBytes,
                            int timeoutMs = 7000)
    {
        outBytes.reset();
        outRangeStart = 0;
        outTotalSize  = -1;

        if (urlStr.isEmpty() || (isCancelled && isCancelled()))
            return false;

        juce::String headers = "User-Agent: Y2Kmeter/3.7.4\r\nAccept-Encoding: identity\r\n";
        if (rangeHeader.isNotEmpty())
            headers << "Range: " << rangeHeader << "\r\n";

        juce::URL url (encodeUrlSpaces (urlStr));
        auto stream = std::make_shared<juce::WebInputStream> (url, false);
        stream->withCustomRequestCommand ("GET")
               .withExtraHeaders (headers)
               .withConnectionTimeout (timeoutMs)
               .withNumRedirectsToFollow (6);

        ScopedStreamRegistration guard (reg, stream);
        if (isCancelled && isCancelled())
        {
            stream->cancel();
            return false;
        }
        if (! stream->connect (nullptr) || stream->isError())
            return false;

        const int statusCode = stream->getStatusCode();
        if (statusCode != 206 && statusCode != 200)
            return false;

        const auto respHeaders = stream->getResponseHeaders();
        if (statusCode == 206)
        {
            parseContentRangeBounds (respHeaders, outRangeStart, outTotalSize);
        }
        else
        {
            // Server returned full 200 OK (e.g. file smaller than requested tail)
            const juce::int64 cl = stream->getTotalLength();
            if (cl > (juce::int64) maxAllowedBytes)
            {
                stream->cancel();
                return false;
            }
            outRangeStart = 0;
            outTotalSize  = cl;
        }

        juce::MemoryOutputStream mos (std::min (maxAllowedBytes, size_t { 65536 }));
        char buf[16384];
        while (! stream->isExhausted())
        {
            if (isCancelled && isCancelled())
            {
                stream->cancel();
                return false;
            }
            const int got = stream->read (buf, (int) sizeof (buf));
            if (got <= 0)
                break;
            if (mos.getDataSize() + (size_t) got > maxAllowedBytes)
            {
                stream->cancel();
                return false;
            }
            mos.write (buf, (size_t) got);
        }

        if (mos.getDataSize() == 0)
            return false;

        if (statusCode == 200 && outTotalSize <= 0)
            outTotalSize = (juce::int64) mos.getDataSize();

        outBytes.replaceAll (mos.getData(), mos.getDataSize());
        return true;
    }

    inline uint16_t readLe16 (const uint8_t* p) noexcept
    {
        return (uint16_t) ((uint16_t) p[0] | ((uint16_t) p[1] << 8));
    }

    inline uint32_t readLe32 (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0]
             | ((uint32_t) p[1] << 8)
             | ((uint32_t) p[2] << 16)
             | ((uint32_t) p[3] << 24);
    }

    bool inflateRemoteZipEntry (const RemoteZipEntry& entry,
                                const juce::String& urlStr,
                                const juce::MemoryBlock& tailBuf,
                                juce::int64 tailStart,
                                const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                                const std::function<bool()>& isCancelled,
                                juce::MemoryBlock& outRawBytes,
                                size_t maxCompressedBytes,
                                size_t maxUncompressedBytes)
    {
        outRawBytes.reset();
        if (entry.compressionMethod != 0 && entry.compressionMethod != 8)
            return false;
        if (entry.compressedSize == 0 || entry.compressedSize > maxCompressedBytes)
            return false;
        const size_t ratioCap = juce::jmax<size_t> (256u * 1024u, (size_t) entry.compressedSize * 1000u);
        const size_t effectiveMaxUncomp = juce::jmin (maxUncompressedBytes, ratioCap);
        if (entry.uncompressedSize > effectiveMaxUncomp)
            return false;

        const juce::int64 lo = (juce::int64) entry.localHeaderOffset;
        const size_t approxHeader = 30u + (size_t) entry.name.getNumBytesAsUTF8() + 512u;
        const size_t wantLen = approxHeader + (size_t) entry.compressedSize;

        juce::MemoryBlock chunk;
        const juce::int64 tailEnd = tailStart + (juce::int64) tailBuf.getSize();
        if (lo >= tailStart && lo + 30 <= tailEnd)
        {
            const auto* tData = static_cast<const uint8_t*> (tailBuf.getData());
            const size_t relOff = (size_t) (lo - tailStart);
            if (relOff + 30 <= tailBuf.getSize()
                && tData[relOff] == 'P' && tData[relOff + 1] == 'K'
                && tData[relOff + 2] == 3 && tData[relOff + 3] == 4)
            {
                const size_t lfNameLen  = readLe16 (tData + relOff + 26);
                const size_t lfExtraLen = readLe16 (tData + relOff + 28);
                const size_t dataStart  = relOff + 30u + lfNameLen + lfExtraLen;
                if (dataStart + entry.compressedSize <= tailBuf.getSize())
                    chunk.replaceAll (tData + relOff, 30u + lfNameLen + lfExtraLen + entry.compressedSize);
            }
        }

        if (chunk.getSize() == 0)
        {
            juce::int64 rStart = 0, rTotal = -1;
            const juce::String rHdr = "bytes=" + juce::String (lo) + "-" + juce::String (lo + (juce::int64) wantLen - 1);
            if (! httpGetRangeBytes (urlStr, rHdr, reg, isCancelled, chunk, rStart, rTotal, wantLen + 65536u, 7000))
                return false;
        }

        if (chunk.getSize() < 30)
            return false;
        const auto* cData = static_cast<const uint8_t*> (chunk.getData());
        if (cData[0] != 'P' || cData[1] != 'K' || cData[2] != 3 || cData[3] != 4)
            return false;

        const size_t lfNameLen  = readLe16 (cData + 26);
        const size_t lfExtraLen = readLe16 (cData + 28);
        const size_t payloadOff = 30u + lfNameLen + lfExtraLen;

        const uint8_t* compPtr = nullptr;
        juce::MemoryBlock exactCompBuf;
        if (payloadOff + entry.compressedSize <= chunk.getSize())
        {
            compPtr = cData + payloadOff;
        }
        else
        {
            // Rare >512B local extra field: do one exact Range fetch for the compressed payload
            const juce::int64 dataOff = lo + (juce::int64) payloadOff;
            juce::int64 rStart = 0, rTotal = -1;
            const juce::String rHdr = "bytes=" + juce::String (dataOff) + "-"
                                    + juce::String (dataOff + (juce::int64) entry.compressedSize - 1);
            if (! httpGetRangeBytes (urlStr, rHdr, reg, isCancelled, exactCompBuf, rStart, rTotal,
                                     maxCompressedBytes + 4096u, 7000)
                || exactCompBuf.getSize() < entry.compressedSize)
            {
                return false;
            }
            compPtr = static_cast<const uint8_t*> (exactCompBuf.getData());
        }

        if (entry.compressionMethod == 0)
        {
            outRawBytes.replaceAll (compPtr, entry.compressedSize);
            return true;
        }

        juce::MemoryInputStream mis (compPtr, entry.compressedSize, false);
        juce::GZIPDecompressorInputStream inflater (&mis, false,
                                                    juce::GZIPDecompressorInputStream::deflateFormat,
                                                    entry.uncompressedSize > 0 ? (juce::int64) entry.uncompressedSize : -1);
        juce::MemoryOutputStream mos (entry.uncompressedSize > 0 && entry.uncompressedSize <= maxUncompressedBytes
                                          ? (size_t) entry.uncompressedSize
                                          : (size_t) 16384);
        char ibuf[16384];
        while (! inflater.isExhausted())
        {
            if (isCancelled && isCancelled())
                return false;
            const int got = inflater.read (ibuf, (int) sizeof (ibuf));
            if (got <= 0)
                break;
            if (mos.getDataSize() + (size_t) got > effectiveMaxUncomp)
                return false;
            mos.write (ibuf, (size_t) got);
        }
        if (mos.getDataSize() == 0)
            return false;
        outRawBytes.replaceAll (mos.getData(), mos.getDataSize());
        return true;
    }

    // Lazy HTTP 206 Range remote .wmz thumbnail extractor:
    //   1) Range: bytes=-65536 -> ZIP EOCD + Central Directory
    //   2) Optional tiny Range peek of .wms -> main <view backgroundImage> + transparencyColor
    //   3) Single Range fetch of best background image (<= 1.5 MB compressed), inflate, CPU-decode & scale <= 240x160
    juce::Image extractRemoteWmzThumbViaRange (const MuseumSkinInfo& info,
                                               const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                                               const std::function<bool()>& isCancelled)
    {
        if (info.downloadUrl.isEmpty() || (isCancelled && isCancelled()))
            return {};

        juce::MemoryBlock tailBuf;
        juce::int64 tailStart = 0;
        juce::int64 totalSize = -1;
        if (! httpGetRangeBytes (info.downloadUrl, "bytes=-65536", reg, isCancelled,
                                 tailBuf, tailStart, totalSize, 128u * 1024u, 7000))
        {
            return {};
        }

        RemoteZipEocd eocd;
        if (! parseZipEocdFromTail (tailBuf.getData(), tailBuf.getSize(), eocd))
            return {};
        if (eocd.centralDirSize == 0 || eocd.centralDirSize > 512u * 1024u)
            return {};

        const juce::int64 cdOff  = (juce::int64) eocd.centralDirOffset;
        const juce::int64 cdSize = (juce::int64) eocd.centralDirSize;
        juce::MemoryBlock cdBuf;
        const void* cdPtr = nullptr;
        size_t      cdLen = 0;

        if (cdOff >= tailStart && (cdOff - tailStart) + cdSize <= (juce::int64) tailBuf.getSize())
        {
            cdPtr = static_cast<const uint8_t*> (tailBuf.getData()) + (size_t) (cdOff - tailStart);
            cdLen = (size_t) cdSize;
        }
        else
        {
            juce::int64 rStart = 0, rTotal = -1;
            const juce::String rHdr = "bytes=" + juce::String (cdOff) + "-" + juce::String (cdOff + cdSize - 1);
            if (! httpGetRangeBytes (info.downloadUrl, rHdr, reg, isCancelled,
                                     cdBuf, rStart, rTotal, 512u * 1024u + 4096u, 7000)
                || cdBuf.getSize() < (size_t) cdSize)
            {
                return {};
            }
            cdPtr = cdBuf.getData();
            cdLen = (size_t) cdSize;
        }

        const auto entries = parseZipCentralDirectoryFromBytes (cdPtr, cdLen);
        if (entries.empty())
            return {};

        // Optional quick .wms peek to discover main <view backgroundImage> + transparencyColor
        juce::String wmsPreferredImage;
        juce::String wmsTransColor;
        juce::String wmsClipColor;
        for (const auto& e : entries)
        {
            if (e.name.endsWithIgnoreCase (".wms") && e.compressedSize > 0 && e.compressedSize <= 256u * 1024u)
            {
                juce::MemoryBlock wmsRaw;
                if (inflateRemoteZipEntry (e, info.downloadUrl, tailBuf, tailStart, reg, isCancelled,
                                           wmsRaw, 256u * 1024u, 2u * 1024u * 1024u))
                {
                    const auto wmsText = decodeWmpTextBytes (wmsRaw.getData(), wmsRaw.getSize());
                    if (auto root = parseWmsXml (wmsText))
                    {
                        const WmpXmlNode* bestView = nullptr;
                        for (const auto& child : root->children)
                        {
                            if (child == nullptr || child->tag != "view")
                                continue;
                            const auto bg = child->getAttr ("backgroundimage").trim();
                            if (bg.isEmpty())
                                continue;
                            const auto idLow = child->getAttr ("id").toLowerCase();
                            if (bestView == nullptr
                                || idLow.contains ("main")
                                || idLow.contains ("player"))
                            {
                                bestView = child.get();
                                if (idLow.contains ("main") || idLow.contains ("player"))
                                    break;
                            }
                        }
                        if (bestView != nullptr)
                        {
                            wmsPreferredImage = bestView->getAttr ("backgroundimage").trim();
                            wmsTransColor     = bestView->getAttr ("transparencycolor").trim();
                            wmsClipColor      = bestView->getAttr ("clippingcolor").trim();
                        }
                        else
                        {
                            // Fallback: first <subview backgroundImage=...>
                            for (const auto& child : root->children)
                            {
                                if (child == nullptr || child->tag != "view")
                                    continue;
                                for (const auto& sub : child->children)
                                {
                                    if (sub != nullptr && sub->tag == "subview")
                                    {
                                        const auto bg = sub->getAttr ("backgroundimage").trim();
                                        if (bg.isNotEmpty())
                                        {
                                            wmsPreferredImage = bg;
                                            wmsTransColor     = sub->getAttr ("transparencycolor").trim();
                                            break;
                                        }
                                    }
                                }
                                if (wmsPreferredImage.isNotEmpty())
                                    break;
                            }
                        }
                    }
                }
                break;
            }
        }

        if (isCancelled && isCancelled())
            return {};

        const int bestIdx = pickBestWmpPreviewEntryIndex (entries, wmsPreferredImage);
        if (bestIdx < 0 || bestIdx >= (int) entries.size())
            return {};

        juce::MemoryBlock imgRaw;
        if (! inflateRemoteZipEntry (entries[(size_t) bestIdx], info.downloadUrl, tailBuf, tailStart,
                                     reg, isCancelled, imgRaw, 1536u * 1024u, 16u * 1024u * 1024u))
        {
            return {};
        }

        juce::Image decoded = decodeThumbnailImageFast (imgRaw.getData(), imgRaw.getSize());
        if (! decoded.isValid())
            return {};

        juce::Colour keyCol;
        if (wmsTransColor.isNotEmpty() && parseWmpColor (wmsTransColor, keyCol))
            applySimpleColorKeySoftware (decoded, keyCol);
        else if (wmsClipColor.isNotEmpty() && parseWmpColor (wmsClipColor, keyCol))
            applySimpleColorKeySoftware (decoded, keyCol);

        return scaleThumbnailSoftware (decoded, 240, 160);
    }

    void sleepCancellableMs (int totalMs, const std::function<bool()>& isCancelled)
    {
        int waited = 0;
        while (waited < totalMs)
        {
            if (isCancelled && isCancelled())
                return;
            const int step = juce::jmin (50, totalMs - waited);
            juce::Thread::sleep (step);
            waited += step;
        }
    }

    // Streaming HTTP GET directly into a .part temp file with:
    //   - Constant 64 KB RAM buffer (fixes O(N^2) MemoryBlock::append thrashing on 60+ MB .wmz)
    //   - Live throttled byte/total progress callbacks
    //   - Automatic Range: bytes=<offset>- resume on WinINet mid-stream truncation/timeout
    //   - Watchdog stall detection (>25s with 0 bytes received)
    //   - ZIP archive verification + atomic rename .part -> finalFile
    bool httpDownloadToFile (const juce::String& urlStr,
                             const juce::File& finalFile,
                             const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                             const std::shared_ptr<InFlightDownload>& entry,
                             const std::function<bool()>& isCancelled,
                             const std::function<void (juce::int64, juce::int64)>& onProgress,
                             juce::String& errorOut,
                             int* outHttpStatus = nullptr)
    {
        if (outHttpStatus != nullptr)
            *outHttpStatus = 0;
        if (urlStr.isEmpty())
        {
            errorOut = "Empty download URL";
            return false;
        }
        if (isCancelled && isCancelled())
        {
            errorOut = "Download cancelled";
            return false;
        }

        finalFile.getParentDirectory().createDirectory();
        static std::atomic<uint64_t> sPartSeq { 1 };
        const juce::File partFile = finalFile.getSiblingFile (
            finalFile.getFileName() + "." + juce::String ((juce::int64) sPartSeq.fetch_add (1, std::memory_order_relaxed)) + ".part");
        partFile.deleteFile();

        juce::int64 expectedTotalBytes = -1;
        juce::int64 bytesWritten       = 0;
        bool        serverSupportsRanges = false;
        bool        transferComplete     = false;

        std::vector<char> buf ((size_t) kDownloadChunkBytes);

        for (int attempt = 0; attempt < kMaxDownloadAttempts; ++attempt)
        {
            if (isCancelled && isCancelled())
            {
                partFile.deleteFile();
                errorOut = "Download cancelled";
                return false;
            }

            const bool tryingResume = (bytesWritten > 0 && serverSupportsRanges && partFile.existsAsFile());
            if (! tryingResume && bytesWritten > 0)
            {
                bytesWritten = 0;
                partFile.deleteFile();
            }

            juce::String extraHeaders = "User-Agent: Y2Kmeter/3.7.4\r\nAccept-Encoding: identity\r\n";
            if (tryingResume)
                extraHeaders << "Range: bytes=" << juce::String (bytesWritten) << "-\r\n";

            juce::URL url (encodeUrlSpaces (urlStr));
            auto stream = std::make_shared<juce::WebInputStream> (url, false);
            stream->withCustomRequestCommand ("GET")
                   .withExtraHeaders (extraHeaders)
                   .withConnectionTimeout (kDownloadTimeoutMs)
                   .withNumRedirectsToFollow (8);

            if (entry != nullptr)
            {
                entry->stalled.store (false, std::memory_order_release);
                entry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);
            }

            ScopedStreamRegistration regGuard (reg, stream);
            ScopedEntryStream        entryStreamGuard (entry, stream);

            if (isCancelled && isCancelled())
            {
                stream->cancel();
                partFile.deleteFile();
                errorOut = "Download cancelled";
                return false;
            }

            if (! stream->connect (nullptr) || stream->isError())
            {
                if (isCancelled && isCancelled())
                {
                    partFile.deleteFile();
                    errorOut = "Download cancelled";
                    return false;
                }
                const bool wasStalled = (entry != nullptr && entry->stalled.load (std::memory_order_acquire));
                errorOut = wasStalled ? "Download stalled (no data received)"
                                      : "Network error while downloading skin";
                Y2K_LOG ("[WinampMuseum] Download connect failed attempt=" + juce::String (attempt + 1)
                         + " url=" + urlStr + " err=" + errorOut);
                if (attempt + 1 < kMaxDownloadAttempts)
                {
                    sleepCancellableMs (500 * (attempt + 1), isCancelled);
                    continue;
                }
                partFile.deleteFile();
                return false;
            }

            if (entry != nullptr)
                entry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);

            const int statusCode = stream->getStatusCode();
            if (outHttpStatus != nullptr)
                *outHttpStatus = statusCode;
            const auto respHeaders = stream->getResponseHeaders();
            if (respHeaders.getValue ("Accept-Ranges", {}).containsIgnoreCase ("bytes"))
                serverSupportsRanges = true;

            if (statusCode == 206)
            {
                serverSupportsRanges = true;
                const juce::int64 crTotal = parseContentRangeTotal (respHeaders);
                if (crTotal > 0)
                {
                    expectedTotalBytes = crTotal;
                }
                else if (expectedTotalBytes <= 0)
                {
                    juce::int64 partLen = stream->getTotalLength();
                    if (partLen <= 0)
                        partLen = parseContentLengthHeader (respHeaders);
                    if (partLen > 0)
                        expectedTotalBytes = bytesWritten + partLen;
                }
            }
            else if (statusCode == 200 || statusCode == 0)
            {
                if (tryingResume)
                {
                    // Server ignored Range header and sent the full payload from byte 0
                    bytesWritten = 0;
                    partFile.deleteFile();
                }
                juce::int64 cl = stream->getTotalLength();
                if (cl <= 0)
                    cl = parseContentLengthHeader (respHeaders);
                if (cl > 0)
                    expectedTotalBytes = cl;
            }
            else if (statusCode == 416)
            {
                // Range not satisfiable: reset to full download on next attempt
                bytesWritten = 0;
                expectedTotalBytes = -1;
                serverSupportsRanges = false;
                partFile.deleteFile();
                continue;
            }
            else
            {
                errorOut = "HTTP " + juce::String (statusCode) + " downloading asset";
                if ((statusCode >= 500 || statusCode == 429) && attempt + 1 < kMaxDownloadAttempts)
                {
                    sleepCancellableMs (600 * (attempt + 1), isCancelled);
                    continue;
                }
                partFile.deleteFile();
                return false;
            }

            constexpr juce::int64 kMaxSkinDownloadBytes = 128ll * 1024ll * 1024ll;
            if (expectedTotalBytes > kMaxSkinDownloadBytes)
            {
                stream->cancel();
                partFile.deleteFile();
                errorOut = "Skin archive exceeds 128 MB safety limit";
                return false;
            }

            if (entry != nullptr)
            {
                entry->totalBytes.store (expectedTotalBytes, std::memory_order_release);
                entry->bytesDownloaded.store (bytesWritten, std::memory_order_release);
            }
            if (onProgress)
                onProgress (bytesWritten, expectedTotalBytes);

            bool diskWriteError = false;
            bool needSeekReset  = false;
            bool sizeLimitExceeded = false;
            {
                if (bytesWritten == 0)
                    partFile.deleteFile();

                juce::FileOutputStream fos (partFile);
                if (! fos.openedOk())
                {
                    errorOut = "Failed to write skin file to local cache";
                    diskWriteError = true;
                }
                else if (bytesWritten > 0 && ! fos.setPosition (bytesWritten))
                {
                    needSeekReset = true;
                }
                else
                {
                    if (bytesWritten > 0)
                        fos.truncate();

                    juce::int64 lastReportMs    = juce::Time::currentTimeMillis();
                    juce::int64 lastReportBytes = bytesWritten;

                    while (! stream->isExhausted())
                    {
                        if (isCancelled && isCancelled())
                        {
                            stream->cancel();
                            errorOut = "Download cancelled";
                            break;
                        }
                        if (entry != nullptr && entry->stalled.load (std::memory_order_acquire))
                        {
                            errorOut = "Download stalled (no data received)";
                            break;
                        }

                        const int got = stream->read (buf.data(), (int) buf.size());
                        if (got <= 0)
                            break;

                        if (bytesWritten + got > kMaxSkinDownloadBytes)
                        {
                            stream->cancel();
                            sizeLimitExceeded = true;
                            errorOut = "Skin archive exceeds 128 MB safety limit";
                            break;
                        }

                        if (! fos.write (buf.data(), (size_t) got))
                        {
                            diskWriteError = true;
                            errorOut = "Failed to write skin file to local cache";
                            break;
                        }

                        bytesWritten += got;
                        const juce::int64 nowMs = juce::Time::currentTimeMillis();
                        if (entry != nullptr)
                        {
                            entry->bytesDownloaded.store (bytesWritten, std::memory_order_release);
                            entry->lastActivityMs.store (nowMs, std::memory_order_release);
                        }

                        if (onProgress
                            && ((nowMs - lastReportMs) >= 100
                                || (bytesWritten - lastReportBytes) >= 262144
                                || (expectedTotalBytes > 0 && bytesWritten >= expectedTotalBytes)))
                        {
                            lastReportMs    = nowMs;
                            lastReportBytes = bytesWritten;
                            onProgress (bytesWritten, expectedTotalBytes);
                        }
                    }
                    fos.flush();
                }
            }

            if (needSeekReset)
            {
                bytesWritten = 0;
                partFile.deleteFile();
                continue;
            }

            if (isCancelled && isCancelled())
            {
                partFile.deleteFile();
                errorOut = "Download cancelled";
                return false;
            }
            if (diskWriteError || sizeLimitExceeded)
            {
                partFile.deleteFile();
                return false;
            }

            const bool wasStalled = (entry != nullptr && entry->stalled.load (std::memory_order_acquire));

            if (expectedTotalBytes > 0)
            {
                if (bytesWritten == expectedTotalBytes)
                {
                    transferComplete = true;
                    break;
                }
                if (bytesWritten > expectedTotalBytes)
                {
                    bytesWritten = 0;
                    partFile.deleteFile();
                    errorOut = "Incomplete download (connection interrupted)";
                    continue;
                }

                // Truncated transfer (e.g. WinINet silent EOF on timeout or reset socket)
                errorOut = wasStalled ? "Download stalled (no data received)"
                                      : "Incomplete download (connection interrupted)";
                Y2K_LOG ("[WinampMuseum] Truncated download attempt=" + juce::String (attempt + 1)
                         + " bytes=" + juce::String (bytesWritten) + "/" + juce::String (expectedTotalBytes)
                         + " ranges=" + juce::String (serverSupportsRanges ? "yes" : "no")
                         + " url=" + urlStr);
                if (attempt + 1 < kMaxDownloadAttempts)
                {
                    sleepCancellableMs (400 * (attempt + 1), isCancelled);
                    continue;
                }
                partFile.deleteFile();
                return false;
            }

            // Unknown Content-Length: accept if stream ended cleanly with non-empty data
            if (! wasStalled && bytesWritten > 0)
            {
                transferComplete = true;
                break;
            }

            errorOut = wasStalled ? "Download stalled (no data received)" : "Downloaded 0 bytes";
            bytesWritten = 0;
            partFile.deleteFile();
            if (attempt + 1 < kMaxDownloadAttempts)
                sleepCancellableMs (400 * (attempt + 1), isCancelled);
        }

        if (! transferComplete || ! partFile.existsAsFile() || partFile.getSize() <= 0)
        {
            partFile.deleteFile();
            if (errorOut.isEmpty())
                errorOut = "Incomplete download (connection interrupted)";
            return false;
        }

        // Verify valid ZIP central directory & zip-bomb bounds before promoting .part into persistent skin cache
        {
            juce::ZipFile zipCheck (partFile);
            const int numZipEntries = zipCheck.getNumEntries();
            if (numZipEntries <= 0 || numZipEntries > 16384)
            {
                partFile.deleteFile();
                errorOut = "Downloaded skin archive is invalid or incomplete";
                return false;
            }
            uint64_t declaredUncomp = 0;
            const uint64_t maxDeclaredUncomp = juce::jmax<uint64_t> (256ull * 1024ull * 1024ull,
                                                                     (uint64_t) juce::jmax<juce::int64> (1, bytesWritten) * 1000ull);
            for (int zi = 0; zi < numZipEntries; ++zi)
            {
                if (const auto* ze = zipCheck.getEntry (zi))
                {
                    if (ze->uncompressedSize < 0)
                    {
                        partFile.deleteFile();
                        errorOut = "Downloaded skin archive contains corrupted ZIP header";
                        return false;
                    }
                    declaredUncomp += (uint64_t) ze->uncompressedSize;
                    if (declaredUncomp > maxDeclaredUncomp)
                    {
                        partFile.deleteFile();
                        errorOut = "Rejected skin archive exceeding decompression safety limits";
                        return false;
                    }
                }
            }
        }

        if (finalFile.existsAsFile())
            finalFile.deleteFile();

        if (! partFile.moveFileTo (finalFile))
        {
            if (finalFile.existsAsFile() && finalFile.getSize() > 0)
            {
                partFile.deleteFile();
            }
            else
            {
                partFile.deleteFile();
                errorOut = "Failed to save skin to local cache";
                return false;
            }
        }

        if (onProgress)
            onProgress (bytesWritten, expectedTotalBytes > 0 ? expectedTotalBytes : bytesWritten);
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

juce::File getWinampCatalogCacheDir()
{
    auto dir = getWinampSkinsDir().getChildFile ("catalog_cache");
    dir.createDirectory();
    return dir;
}

juce::String formatSkinDisplayName (const juce::String& filename)
{
    auto name = stripKnownSkinExtension (filename);

    const int sep = name.indexOf ("__");
    if (sep == 32)
        name = name.substring (34);

    name = name.replaceCharacter ('_', ' ').trim();
    return name.isNotEmpty() ? name : juce::String ("Unnamed Skin");
}

juce::String formatSupporterSkinDisplayName (const juce::String& filename)
{
    auto name = stripKnownSkinExtension (filename);
    const int sep = name.indexOf ("__");
    if (sep == 32)
        name = name.substring (34);

    // Strip optional leading numeric sort prefix like "01_" .. "99_" on curated DLC files
    if (name.length() >= 4
        && juce::CharacterFunctions::isDigit (name[0])
        && juce::CharacterFunctions::isDigit (name[1])
        && (name[2] == '_' || name[2] == '-' || name[2] == ' '))
    {
        name = name.substring (3);
    }

    name = name.replaceCharacter ('_', ' ').trim();
    return name.isNotEmpty() ? name : formatSkinDisplayName (filename);
}

namespace
{
    // Extracts `"key"  "value"` from a single Valve VDF/ACF line (handles escaped \\ and \", UTF-8 safe).
    bool parseVdfQuotedPair (const juce::String& rawLine, juce::String& keyOut, juce::String& valOut)
    {
        auto s = rawLine.trim();
        if (s.isEmpty() || s.startsWith ("//") || s[0] != '"')
            return false;

        auto readQuoted = [&s] (int& idx, juce::String& out) -> bool
        {
            while (idx < s.length() && juce::CharacterFunctions::isWhitespace (s[idx]))
                ++idx;
            if (idx >= s.length() || s[idx] != '"')
                return false;
            ++idx;
            out.clear();
            while (idx < s.length())
            {
                const auto ch = s[idx++];
                if (ch == '\\' && idx < s.length())
                {
                    const auto next = s[idx++];
                    if (next == '\\' || next == '"')
                        out += juce::String::charToString (next);
                    else if (next == 'n')
                        out += "\n";
                    else if (next == 't')
                        out += "\t";
                    else
                        out += juce::String::charToString (next);
                }
                else if (ch == '"')
                {
                    return true;
                }
                else
                {
                    out += juce::String::charToString (ch);
                }
            }
            return false;
        };

        int pos = 0;
        if (! readQuoted (pos, keyOut))
            return false;
        if (! readQuoted (pos, valOut))
            return false;
        return true;
    }

    juce::String canonicalDirKey (const juce::File& dir)
    {
        auto p = dir.getFullPathName().trimCharactersAtEnd ("\\/");
       #if JUCE_WINDOWS
        p = p.replaceCharacter ('/', '\\').toLowerCase();
       #endif
        return p;
    }

    void appendUniqueExistingDir (std::vector<juce::File>& out,
                                  std::unordered_set<std::string>& seen,
                                  const juce::File& candidate)
    {
        if (! candidate.isDirectory())
            return;
        const auto key = canonicalDirKey (candidate).toStdString();
        if (key.empty() || ! seen.insert (key).second)
            return;
        out.push_back (candidate);
    }

    void appendSupporterPackCandidate (std::vector<juce::File>& out,
                                       std::unordered_set<std::string>& seen,
                                       const juce::File& appRootDir)
    {
        if (! appRootDir.isDirectory())
            return;
        appendUniqueExistingDir (out, seen,
                                 appRootDir.getChildFile ("Y2KMeter_SupporterPack").getChildFile ("Winamp_Skins"));
    }

    std::vector<juce::File> findSteamRootDirs()
    {
        std::vector<juce::File> roots;
        std::unordered_set<std::string> seen;

       #if JUCE_WINDOWS
        const auto regPath = juce::WindowsRegistry::getValue (
            "HKEY_CURRENT_USER\\Software\\Valve\\Steam\\SteamPath").trim();
        if (regPath.isNotEmpty())
            appendUniqueExistingDir (roots, seen, juce::File (regPath));

        const auto regPath2 = juce::WindowsRegistry::getValue (
            "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Valve\\Steam\\InstallPath").trim();
        if (regPath2.isNotEmpty())
            appendUniqueExistingDir (roots, seen, juce::File (regPath2));

        appendUniqueExistingDir (roots, seen, juce::File ("C:\\Program Files (x86)\\Steam"));
        appendUniqueExistingDir (roots, seen, juce::File ("C:\\Program Files\\Steam"));
       #elif JUCE_MAC
        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
        appendUniqueExistingDir (roots, seen,
                                 home.getChildFile ("Library/Application Support/Steam"));
       #endif
        return roots;
    }
}

std::vector<juce::String> parseSteamLibraryFoldersVdf (const juce::String& vdfText)
{
    std::vector<juce::String> paths;
    std::unordered_set<std::string> seen;
    juce::StringArray lines;
    lines.addLines (vdfText);

    auto addPath = [&] (juce::String p)
    {
        p = p.trim().trimCharactersAtEnd ("\\/");
        if (p.isEmpty())
            return;
        auto normKey = p;
       #if JUCE_WINDOWS
        normKey = normKey.replaceCharacter ('/', '\\').toLowerCase();
       #endif
        if (seen.insert (normKey.toStdString()).second)
            paths.push_back (p);
    };

    for (const auto& line : lines)
    {
        juce::String key, val;
        if (! parseVdfQuotedPair (line, key, val))
            continue;

        if (key.equalsIgnoreCase ("path"))
        {
            addPath (val);
            continue;
        }

        // Legacy Steam libraryfolders.vdf format: numeric key ("1", "2", ...) mapped directly to path
        if (key.isNotEmpty() && key.containsOnly ("0123456789")
            && (val.containsChar (':') || val.startsWithChar ('/')))
        {
            addPath (val);
        }
    }
    return paths;
}

juce::String parseSteamAppManifestInstallDir (const juce::String& acfText)
{
    juce::StringArray lines;
    lines.addLines (acfText);
    for (const auto& line : lines)
    {
        juce::String key, val;
        if (! parseVdfQuotedPair (line, key, val))
            continue;
        if (key.equalsIgnoreCase ("installdir"))
        {
            val = val.trim();
            if (val.isEmpty() || val.contains ("..") || val.containsChar ('/') || val.containsChar ('\\'))
                return {};
            return val;
        }
    }
    return {};
}

std::vector<juce::File> findSupporterDlcSkinDirs()
{
    std::vector<juce::File> dirs;
    std::unordered_set<std::string> seen;

    // Tier 0: Explicit environment override (for deterministic unit tests & live visual QA)
    const auto envOverride = juce::SystemStats::getEnvironmentVariable ("Y2K_SUPPORTER_DLC_DIR", {}).trim();
    if (envOverride.isNotEmpty())
    {
        if (envOverride.equalsIgnoreCase ("none") || envOverride == "0")
            return {};

        const juce::File ov (envOverride);
        appendUniqueExistingDir (dirs, seen, ov.getChildFile ("Winamp_Skins"));
        appendSupporterPackCandidate (dirs, seen, ov);
        if (dirs.empty())
            appendUniqueExistingDir (dirs, seen, ov);
        return dirs;
    }

    // Tier 1: Exact Steamworks ISteamApps query (message-thread safe; active in Steam Standalone build)
    if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        mm != nullptr && mm->isThisTheMessageThread()
        && y2k::steam::available()
        && y2k::steam::isDlcInstalled (kSteamSupporterDlcAppId))
    {
        char installBuf[2048] {};
        if (y2k::steam::getAppInstallDir (kSteamMainAppId, installBuf, (int) sizeof (installBuf)) > 0)
        {
            const auto installPath = juce::String::fromUTF8 (installBuf).trim();
            if (installPath.isNotEmpty())
                appendSupporterPackCandidate (dirs, seen, juce::File (installPath));
        }
    }

    // Tier 2: Relative to current executable / macOS .app bundle (works offline in Standalone)
    const auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    appendSupporterPackCandidate (dirs, seen, exeDir);
   #if JUCE_MAC
    // Inside Y2Kmeter.app/Contents/MacOS -> sibling folder next to Y2Kmeter.app, plus Resources fallback
    appendSupporterPackCandidate (dirs, seen, exeDir.getParentDirectory().getParentDirectory().getParentDirectory());
    appendSupporterPackCandidate (dirs, seen, exeDir.getParentDirectory().getChildFile ("Resources"));
   #endif

    // Tier 3: Read-only Steam libraryfolders.vdf + appmanifest_4972120.acf discovery
    // (Zero Steam SDK dependency — enables DAW VST3/AU & offline Standalone to surface installed DLC skins!)
    const auto steamRoots = findSteamRootDirs();
    std::vector<juce::File> libraryRoots;
    std::unordered_set<std::string> seenLibs;
    for (const auto& sr : steamRoots)
    {
        appendUniqueExistingDir (libraryRoots, seenLibs, sr);
        const auto vdfFile = sr.getChildFile ("steamapps").getChildFile ("libraryfolders.vdf");
        if (vdfFile.existsAsFile() && vdfFile.getSize() < 1024 * 1024)
        {
            const auto parsed = parseSteamLibraryFoldersVdf (vdfFile.loadFileAsString());
            for (const auto& libPath : parsed)
                appendUniqueExistingDir (libraryRoots, seenLibs, juce::File (libPath));
        }
    }

    const juce::String manifestName = "appmanifest_" + juce::String (kSteamMainAppId) + ".acf";
    for (const auto& lib : libraryRoots)
    {
        const auto steamapps = lib.getChildFile ("steamapps");
        const auto acfFile   = steamapps.getChildFile (manifestName);
        if (! acfFile.existsAsFile() || acfFile.getSize() >= 1024 * 1024)
            continue;

        const auto installDir = parseSteamAppManifestInstallDir (acfFile.loadFileAsString());
        if (installDir.isNotEmpty())
            appendSupporterPackCandidate (dirs, seen, steamapps.getChildFile ("common").getChildFile (installDir));
    }

    return dirs;
}

bool isSupporterDlcSkinFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    const auto targetName = file.getFileName();
    const auto targetSize = file.getSize();
    const auto dlcDirs    = findSupporterDlcSkinDirs();
    for (const auto& dlcDir : dlcDirs)
    {
        if (file.isAChildOf (dlcDir))
            return true;

        // Also catch copies that the user previously dragged from DLC folder into local cache
        const auto sameName = dlcDir.getChildFile (targetName);
        if (sameName.existsAsFile() && sameName.getSize() == targetSize)
            return true;
    }
    return false;
}

juce::File findSupporterDlcSkinByFileName (const juce::String& fileName)
{
    const auto clean = fileName.trim();
    if (clean.isEmpty() || clean.length() > 200
        || clean.contains ("..") || clean.containsChar ('/')
        || clean.containsChar ('\\') || clean.containsChar (':'))
    {
        return {};
    }
    if (! clean.endsWithIgnoreCase (".wsz")
        && ! clean.endsWithIgnoreCase (".wmz")
        && ! clean.endsWithIgnoreCase (".zip"))
    {
        return {};
    }

    const auto dlcDirs = findSupporterDlcSkinDirs();
    for (const auto& dlcDir : dlcDirs)
    {
        const auto exact = dlcDir.getChildFile (clean);
        if (exact.existsAsFile() && exact.isAChildOf (dlcDir))
            return exact;

        juce::Array<juce::File> files;
        dlcDir.findChildFiles (files, juce::File::findFiles, false, "*.wsz;*.zip;*.wmz");
        for (const auto& f : files)
            if (f.getFileName().equalsIgnoreCase (clean))
                return f;
    }
    return {};
}

juce::String formatDownloadSizeProgress (juce::int64 bytesDownloaded, juce::int64 totalBytes)
{
    bytesDownloaded = juce::jmax<juce::int64> (0, bytesDownloaded);

    auto formatSingle = [] (juce::int64 bytes) -> juce::String
    {
        if (bytes >= 1024 * 1024)
            return juce::String ((double) bytes / (1024.0 * 1024.0), 1) + " MB";
        if (bytes >= 1024)
            return juce::String ((int) std::llround ((double) bytes / 1024.0)) + " KB";
        return juce::String (bytes) + " B";
    };

    if (totalBytes > 0)
    {
        const juce::int64 clamped = juce::jmin (bytesDownloaded, totalBytes);
        const int pct = juce::jlimit (0, 100, (int) std::llround (100.0 * (double) clamped / (double) totalBytes));
        if (totalBytes >= 1024 * 1024)
        {
            const double curMb = (double) clamped / (1024.0 * 1024.0);
            const double totMb = (double) totalBytes / (1024.0 * 1024.0);
            return juce::String (curMb, 1) + " / " + juce::String (totMb, 1) + " MB (" + juce::String (pct) + "%)";
        }
        if (totalBytes >= 1024)
        {
            const int curKb = (int) std::llround ((double) clamped / 1024.0);
            const int totKb = juce::jmax (1, (int) std::llround ((double) totalBytes / 1024.0));
            return juce::String (curKb) + " / " + juce::String (totKb) + " KB (" + juce::String (pct) + "%)";
        }
        return juce::String (clamped) + " / " + juce::String (totalBytes) + " B (" + juce::String (pct) + "%)";
    }

    if (bytesDownloaded > 0)
        return formatSingle (bytesDownloaded);
    return {};
}

juce::String formatCompactFileSize (juce::int64 bytes)
{
    if (bytes <= 0)
        return {};
    if (bytes >= 10ll * 1024ll * 1024ll)
        return juce::String ((juce::int64) std::llround ((double) bytes / (1024.0 * 1024.0))) + " MB";
    if (bytes >= 1024ll * 1024ll)
        return juce::String ((double) bytes / (1024.0 * 1024.0), 1) + " MB";
    if (bytes >= 1024ll)
        return juce::String ((juce::int64) std::llround ((double) bytes / 1024.0)) + " KB";
    return juce::String (bytes) + " B";
}

// ============================================================================
// Pure GraphQL / Archive.org / Remote-ZIP / Pling OCS v1 helpers (unit-tested)
// ============================================================================
juce::String buildWebampShapedQuery (const juce::String& userQuery)
{
    juce::String q = userQuery.trim();
    const auto low = q.toLowerCase();
    if (! low.contains ("has:transparency"))
        q = q.isEmpty() ? juce::String ("has:transparency") : (q + " has:transparency");
    if (! low.contains ("-filter:nsfw"))
        q << " -filter:nsfw";
    return q;
}

juce::String buildMuseumBrowseGraphqlBody (int first, int offset)
{
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    juce::String gql;
    gql << "{ skins(first: " << first << ", offset: " << offset << ", sort: MUSEUM) { "
        << "count nodes { __typename md5 filename download_url screenshot_url nsfw "
        << "... on ClassicSkin { transparent_pixels } } } }";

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
        << "md5 filename download_url screenshot_url nsfw transparent_pixels } }";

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

    // GraphQL partial errors (e.g. a single node with null transparent_pixels) must NOT
    // discard valid data nodes. Record the first error only as fallback if data is absent.
    juce::String firstGraphqlError;
    if (auto errors = root->getProperty ("errors"); errors.isArray() && errors.size() > 0)
    {
        if (auto* e0 = errors[0].getDynamicObject())
            firstGraphqlError = e0->getProperty ("message").toString();
        if (firstGraphqlError.isEmpty())
            firstGraphqlError = "GraphQL query error";
    }

    auto* dataObj = root->getProperty ("data").getDynamicObject();
    if (dataObj == nullptr)
    {
        res.error = firstGraphqlError.isNotEmpty() ? firstGraphqlError : juce::String ("Missing data field in response");
        return res;
    }

    juce::var listVar;
    if (isSearchResponse)
    {
        listVar = dataObj->getProperty ("search_classic_skins");
        if (listVar.isVoid() && firstGraphqlError.isNotEmpty())
        {
            res.error = firstGraphqlError;
            return res;
        }
    }
    else
    {
        auto* skinsObj = dataObj->getProperty ("skins").getDynamicObject();
        if (skinsObj == nullptr)
        {
            res.error = firstGraphqlError.isNotEmpty() ? firstGraphqlError : juce::String ("Missing skins field in response");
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
        info.isWmpFreeform = false;

        const auto tpVar = item->getProperty ("transparent_pixels");
        if (! tpVar.isVoid() && (tpVar.isInt() || tpVar.isInt64() || tpVar.isDouble()))
            info.transparentPixels = juce::jmax (0, (int) tpVar);

        if (info.md5.isEmpty() || info.downloadUrl.isEmpty())
            continue;

        res.skins.push_back (std::move (info));
    }

    if (isSearchResponse)
        res.totalCount = (int) res.skins.size();

    res.ok = true;
    return res;
}

std::vector<MuseumSkinInfo> parseWmpArchiveCatalogHtml (const juce::String& htmlText)
{
    std::vector<MuseumSkinInfo> out;
    if (htmlText.isEmpty())
        return out;

    static const juce::String kBaseUrl ("https://wmpskinsarchive.neocities.org/");
    const auto lower = htmlText.toLowerCase();
    std::unordered_set<std::string> seen;

    int pos = 0;
    while (true)
    {
        const int trStart = lower.indexOf (pos, "<tr");
        if (trStart < 0)
            break;
        const int trOpenEnd = lower.indexOfChar (trStart, '>');
        if (trOpenEnd < 0)
            break;
        const int trEnd = lower.indexOf (trOpenEnd + 1, "</tr>");
        if (trEnd < 0)
            break;
        pos = trEnd + 5;

        const auto rowHtml  = htmlText.substring (trOpenEnd + 1, trEnd);
        const auto rowLower = lower.substring (trOpenEnd + 1, trEnd);

        // Extract <td>...</td> cells in order
        juce::StringArray cells;
        int cpos = 0;
        while (true)
        {
            const int tdStart = rowLower.indexOf (cpos, "<td");
            if (tdStart < 0)
                break;
            const int tdOpenEnd = rowLower.indexOfChar (tdStart, '>');
            if (tdOpenEnd < 0)
                break;
            const int tdEnd = rowLower.indexOf (tdOpenEnd + 1, "</td>");
            if (tdEnd < 0)
                break;
            cells.add (rowHtml.substring (tdOpenEnd + 1, tdEnd));
            cpos = tdEnd + 5;
        }
        if (cells.size() < 3)
            continue;

        // Cell 0: preview image URL
        juce::String previewHref = extractFirstHtmlAttr (cells[0], "href");
        if (previewHref.isEmpty())
            previewHref = extractFirstHtmlAttr (cells[0], "src");
        if (previewHref.isNotEmpty() && ! previewHref.startsWithIgnoreCase ("http://")
            && ! previewHref.startsWithIgnoreCase ("https://"))
        {
            if (previewHref.startsWithChar ('/'))
                previewHref = previewHref.substring (1);
            previewHref = kBaseUrl + previewHref;
        }

        // Cell 1: human-readable display name
        const juce::String displayName = stripHtmlTags (cells[1]);

        // Cell 2: .wmz download link
        const juce::String dlUrl = extractFirstHtmlAttr (cells[2], "href");
        if (dlUrl.isEmpty() || ! dlUrl.endsWithIgnoreCase (".wmz"))
            continue;

        const int lastSlash = dlUrl.lastIndexOfChar ('/');
        const juce::String rawFilename = (lastSlash >= 0)
                                             ? juce::URL::removeEscapeChars (dlUrl.substring (lastSlash + 1))
                                             : juce::String ("skin.wmz");

        MuseumSkinInfo info;
        info.md5               = makeDeterministicHexId32 ("wmp:" + dlUrl);
        if (! seen.insert (info.md5.toStdString()).second)
            continue;
        info.filename          = rawFilename.isNotEmpty() ? rawFilename : juce::String ("skin.wmz");
        info.displayName       = displayName.isNotEmpty() ? displayName : formatSkinDisplayName (info.filename);
        info.downloadUrl       = encodeUrlSpaces (dlUrl);
        info.screenshotUrl     = encodeUrlSpaces (previewHref);
        info.nsfw              = false;
        info.transparentPixels = 0;
        info.isWmpFreeform     = true;
        out.push_back (std::move (info));
    }

    return out;
}

juce::String encodeArchiveOrgPath (const juce::String& relativePath)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    const auto utf8 = relativePath.toRawUTF8();
    const size_t len = std::strlen (utf8);
    std::string out;
    out.reserve (len + 16);
    for (size_t i = 0; i < len; ++i)
    {
        const uint8_t c = static_cast<uint8_t> (utf8[i]);
        const bool safe = (c >= 'A' && c <= 'Z')
                       || (c >= 'a' && c <= 'z')
                       || (c >= '0' && c <= '9')
                       || c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
        if (safe)
        {
            out.push_back (static_cast<char> (c));
        }
        else
        {
            out.push_back ('%');
            out.push_back (kHex[(c >> 4) & 0x0F]);
            out.push_back (kHex[c & 0x0F]);
        }
    }
    return juce::String::fromUTF8 (out.data(), (int) out.size());
}

bool isFilteredArchiveSkin (const juce::String& pathOrFilename)
{
    return pathOrFilename.containsIgnoreCase ("blackface");
}

std::vector<MuseumSkinInfo> parseArchiveOrgMetadataJson (const juce::String& jsonText,
                                                         const juce::String& iaIdentifier,
                                                         SkinCatalogSource source)
{
    std::vector<MuseumSkinInfo> out;
    if (jsonText.isEmpty() || iaIdentifier.isEmpty())
        return out;

    juce::var parsed;
    if (juce::JSON::parse (jsonText, parsed).failed() || ! parsed.isObject())
        return out;

    auto* root = parsed.getDynamicObject();
    if (root == nullptr)
        return out;

    const auto filesVar = root->getProperty ("files");
    if (! filesVar.isArray())
        return out;

    const int n = filesVar.size();
    std::unordered_map<std::string, juce::String> imgByLower;
    imgByLower.reserve ((size_t) n);

    for (int i = 0; i < n; ++i)
    {
        auto* item = filesVar[i].getDynamicObject();
        if (item == nullptr)
            continue;
        const auto name = item->getProperty ("name").toString().trim();
        if (name.endsWithIgnoreCase (".jpg") || name.endsWithIgnoreCase (".jpeg")
            || name.endsWithIgnoreCase (".png") || name.endsWithIgnoreCase (".gif"))
        {
            imgByLower[name.toLowerCase().toStdString()] = name;
        }
    }

    auto isValidHex32 = [] (const juce::String& s) -> bool
    {
        if (s.length() != 32)
            return false;
        for (auto ch : s)
        {
            const bool hex = (ch >= '0' && ch <= '9')
                          || (ch >= 'a' && ch <= 'f')
                          || (ch >= 'A' && ch <= 'F');
            if (! hex)
                return false;
        }
        return true;
    };

    const juce::String dlPrefix = "https://archive.org/download/" + iaIdentifier + "/";
    std::unordered_set<std::string> seenMd5;
    out.reserve ((size_t) n / 2 + 8);

    for (int i = 0; i < n; ++i)
    {
        auto* item = filesVar[i].getDynamicObject();
        if (item == nullptr)
            continue;

        const auto rawName = item->getProperty ("name").toString().trim();
        if (! rawName.endsWithIgnoreCase (".wmz"))
            continue;
        if (isFilteredArchiveSkin (rawName))
            continue;

        const juce::String rawMd5 = item->getProperty ("md5").toString().trim().toLowerCase();
        const juce::String md5 = isValidHex32 (rawMd5)
                                     ? rawMd5
                                     : makeDeterministicHexId32 ("ia:" + iaIdentifier + ":" + rawName);
        if (! seenMd5.insert (md5.toStdString()).second)
            continue;

        const int slashPos = rawName.lastIndexOfChar ('/');
        const juce::String baseFilename = (slashPos >= 0) ? rawName.substring (slashPos + 1) : rawName;

        const auto stemLower = rawName.dropLastCharacters (4).toLowerCase().toStdString();
        juce::String primaryThumb;
        juce::String fallbackThumb;

        auto itThumbJpg = imgByLower.find (stemLower + "_thumb.jpg");
        auto itPng      = imgByLower.find (stemLower + ".png");
        auto itJpg      = imgByLower.find (stemLower + ".jpg");

        if (itThumbJpg != imgByLower.end())
        {
            primaryThumb = dlPrefix + encodeArchiveOrgPath (itThumbJpg->second);
            if (itPng != imgByLower.end())
                fallbackThumb = dlPrefix + encodeArchiveOrgPath (itPng->second);
            else if (itJpg != imgByLower.end())
                fallbackThumb = dlPrefix + encodeArchiveOrgPath (itJpg->second);
        }
        else if (itPng != imgByLower.end())
        {
            primaryThumb = dlPrefix + encodeArchiveOrgPath (itPng->second);
            if (itJpg != imgByLower.end())
                fallbackThumb = dlPrefix + encodeArchiveOrgPath (itJpg->second);
        }
        else if (itJpg != imgByLower.end())
        {
            primaryThumb = dlPrefix + encodeArchiveOrgPath (itJpg->second);
        }

        MuseumSkinInfo info;
        info.md5                   = md5;
        info.filename              = baseFilename;
        info.displayName           = formatSkinDisplayName (baseFilename);
        info.downloadUrl           = dlPrefix + encodeArchiveOrgPath (rawName);
        info.screenshotUrl         = primaryThumb;
        info.screenshotFallbackUrl = fallbackThumb;
        info.fileSizeBytes         = juce::jmax<juce::int64> (0, item->getProperty ("size").toString().trim().getLargeIntValue());
        info.nsfw                  = false;
        info.transparentPixels     = 0;
        info.isWmpFreeform         = true;
        info.source                = source;
        info.sourceItemId          = iaIdentifier;
        info.remoteRangeThumb      = primaryThumb.isEmpty();
        out.push_back (std::move (info));
    }

    return out;
}

bool parseZipEocdFromTail (const void* tailBytes, size_t tailLen, RemoteZipEocd& outEocd)
{
    if (tailBytes == nullptr || tailLen < 22)
        return false;
    const auto* p = static_cast<const uint8_t*> (tailBytes);

    // Search backwards for End-of-Central-Directory signature PK\x05\x06
    size_t bestPos = SIZE_MAX;
    for (size_t pos = tailLen - 22; ; --pos)
    {
        if (p[pos] == 0x50 && p[pos + 1] == 0x4B && p[pos + 2] == 0x05 && p[pos + 3] == 0x06)
        {
            const uint16_t commentLen = readLe16 (p + pos + 20);
            if (pos + 22u + commentLen == tailLen)
            {
                bestPos = pos;
                break;
            }
            if (bestPos == SIZE_MAX && pos + 22u + commentLen <= tailLen)
                bestPos = pos;
        }
        if (pos == 0)
            break;
    }

    if (bestPos == SIZE_MAX)
        return false;

    outEocd.totalEntries     = readLe16 (p + bestPos + 10);
    outEocd.centralDirSize   = readLe32 (p + bestPos + 12);
    outEocd.centralDirOffset = readLe32 (p + bestPos + 16);
    return outEocd.totalEntries > 0 && outEocd.centralDirSize >= 46;
}

std::vector<RemoteZipEntry> parseZipCentralDirectoryFromBytes (const void* cdBytes, size_t cdLen)
{
    std::vector<RemoteZipEntry> out;
    if (cdBytes == nullptr || cdLen < 46)
        return out;

    const auto* p = static_cast<const uint8_t*> (cdBytes);
    size_t pos = 0;
    while (pos + 46 <= cdLen && out.size() < 8192)
    {
        if (p[pos] != 0x50 || p[pos + 1] != 0x4B || p[pos + 2] != 0x01 || p[pos + 3] != 0x02)
            break;

        const uint16_t method     = readLe16 (p + pos + 10);
        const uint32_t compSize   = readLe32 (p + pos + 20);
        const uint32_t uncompSize = readLe32 (p + pos + 24);
        const uint16_t nameLen    = readLe16 (p + pos + 28);
        const uint16_t extraLen   = readLe16 (p + pos + 30);
        const uint16_t commentLen = readLe16 (p + pos + 32);
        const uint32_t localOff   = readLe32 (p + pos + 42);

        const size_t entryTotal = 46u + (size_t) nameLen + (size_t) extraLen + (size_t) commentLen;
        if (pos + entryTotal > cdLen)
            break;

        RemoteZipEntry e;
        e.name              = juce::String::fromUTF8 (reinterpret_cast<const char*> (p + pos + 46), (int) nameLen);
        e.compressionMethod = method;
        e.compressedSize    = compSize;
        e.uncompressedSize  = uncompSize;
        e.localHeaderOffset = localOff;
        out.push_back (std::move (e));
        pos += entryTotal;
    }

    return out;
}

int pickBestWmpPreviewEntryIndex (const std::vector<RemoteZipEntry>& entries,
                                  const juce::String& wmsPreferredImage)
{
    constexpr uint32_t kMaxCompressedThumbBytes = 1536u * 1024u;

    auto baseLower = [] (juce::String s) -> juce::String
    {
        s = s.replaceCharacter ('\\', '/').trim();
        const int slash = s.lastIndexOfChar ('/');
        if (slash >= 0)
            s = s.substring (slash + 1);
        return s.toLowerCase();
    };

    auto isSupportedEntry = [&] (const RemoteZipEntry& e) -> bool
    {
        return (e.compressionMethod == 0 || e.compressionMethod == 8)
            && e.compressedSize > 0
            && e.compressedSize <= kMaxCompressedThumbBytes;
    };

    // 1) Exact match against .wms <view backgroundImage="..."> if provided
    if (wmsPreferredImage.isNotEmpty())
    {
        const auto prefFull = wmsPreferredImage.replaceCharacter ('\\', '/').trim().toLowerCase();
        const auto prefBase = baseLower (wmsPreferredImage);
        for (int i = 0; i < (int) entries.size(); ++i)
        {
            if (! isSupportedEntry (entries[(size_t) i]))
                continue;
            const auto eFull = entries[(size_t) i].name.replaceCharacter ('\\', '/').trim().toLowerCase();
            if (eFull == prefFull || baseLower (eFull) == prefBase)
                return i;
        }
    }

    // 2) Heuristic scoring over image entries (prefer main/back/bg/player, penalize maps/masks/buttons/tiny tiles)
    int bestIdx   = -1;
    int bestScore = -100000;
    uint32_t bestUncomp = 0;

    for (int i = 0; i < (int) entries.size(); ++i)
    {
        const auto& e = entries[(size_t) i];
        if (! isSupportedEntry (e))
            continue;
        const auto low = baseLower (e.name);
        if (! (low.endsWith (".bmp") || low.endsWith (".png") || low.endsWith (".jpg")
               || low.endsWith (".jpeg") || low.endsWith (".gif")))
            continue;

        const auto stem = low.upToLastOccurrenceOf (".", false, false);
        int score = 0;

        if (stem.contains ("preview"))    score += 90;
        if (stem.contains ("screenshot")) score += 85;
        if (stem.contains ("main"))       score += 65;
        if (stem.contains ("background")) score += 60;
        if (stem.contains ("back"))       score += 55;
        if (stem.contains ("player"))     score += 50;
        if (stem == "bg" || stem.startsWith ("bg") || stem.endsWith ("bg") || stem.contains ("_bg")) score += 45;
        if (stem.contains ("base"))       score += 40;
        if (stem.contains ("skin"))       score += 35;
        if (stem.contains ("face"))       score += 35;
        if (stem.contains ("pod"))        score += 35;
        if (stem.contains ("compact"))    score += 30;
        if (stem.contains ("body"))       score += 25;

        if (stem.contains ("map"))        score -= 95;
        if (stem.contains ("mask"))       score -= 95;
        if (stem.contains ("hit"))        score -= 80;
        if (stem.contains ("hover"))      score -= 70;
        if (stem.contains ("down"))       score -= 70;
        if (stem.contains ("over"))       score -= 65;
        if (stem.contains ("dis"))        score -= 65;
        if (stem.contains ("slider"))     score -= 60;
        if (stem.contains ("btn"))        score -= 55;
        if (stem.contains ("button"))     score -= 55;
        if (stem.contains ("thumb"))      score -= 50;
        if (stem.contains ("knob"))       score -= 50;
        if (stem.contains ("icon"))       score -= 45;
        if (stem.contains ("font"))       score -= 60;
        if (stem.contains ("digit"))      score -= 60;
        if (stem.contains ("num"))        score -= 45;
        if (stem.contains ("led"))        score -= 45;
        if (stem.contains ("eq"))         score -= 35;
        if (stem.contains ("vis"))        score -= 30;
        if (stem.startsWith ("_bc") || stem.startsWith ("_bl") || stem.startsWith ("_br")
            || stem.startsWith ("_lc") || stem.startsWith ("_rc") || stem.startsWith ("_tc")
            || stem.startsWith ("_tl") || stem.startsWith ("_tr"))
            score -= 85;

        const uint32_t sz = e.uncompressedSize > 0 ? e.uncompressedSize : e.compressedSize;
        if (sz >= 32768u)      score += 40;
        else if (sz >= 8192u)  score += 20;
        else if (sz < 1024u)   score -= 45;

        if (score > bestScore || (score == bestScore && sz > bestUncomp))
        {
            bestScore  = score;
            bestIdx    = i;
            bestUncomp = sz;
        }
    }

    return bestIdx;
}

juce::String encodePlingDownloadUrl (const juce::String& rawUrl)
{
    // Encode raw ASCII spaces without mutating existing %XX escapes, JWT tokens, or query strings
    return rawUrl.trim().replace (" ", "%20");
}

std::vector<MuseumSkinInfo> parsePlingOcsJson (const juce::String& jsonText,
                                               int* totalItemsOut,
                                               int* rawItemCountOut)
{
    std::vector<MuseumSkinInfo> out;
    if (totalItemsOut != nullptr)
        *totalItemsOut = 0;
    if (rawItemCountOut != nullptr)
        *rawItemCountOut = 0;
    if (jsonText.isEmpty())
        return out;

    juce::var parsed;
    if (juce::JSON::parse (jsonText, parsed).failed() || ! parsed.isObject())
        return out;

    auto* root = parsed.getDynamicObject();
    if (root == nullptr)
        return out;

    juce::var dataVar = root->getProperty ("data");
    juce::var totalVar = root->getProperty ("totalitems");
    if (! dataVar.isArray())
    {
        if (auto* ocsObj = root->getProperty ("ocs").getDynamicObject())
        {
            dataVar = ocsObj->getProperty ("data");
            if (auto* metaObj = ocsObj->getProperty ("meta").getDynamicObject())
                totalVar = metaObj->getProperty ("totalitems");
        }
    }

    if (totalItemsOut != nullptr && ! totalVar.isVoid())
        *totalItemsOut = juce::jmax (0, (int) totalVar.toString().getIntValue());

    if (! dataVar.isArray())
        return out;

    auto isValidHex32 = [] (const juce::String& s) -> bool
    {
        if (s.length() != 32)
            return false;
        for (auto ch : s)
        {
            const bool hex = (ch >= '0' && ch <= '9')
                          || (ch >= 'a' && ch <= 'f')
                          || (ch >= 'A' && ch <= 'F');
            if (! hex)
                return false;
        }
        return true;
    };

    auto isSupportedClassicArchive = [] (const juce::String& nameOrPath) -> bool
    {
        const auto clean = nameOrPath.upToFirstOccurrenceOf ("?", false, false).trim().toLowerCase();
        if (clean.endsWith (".tar.gz") || clean.endsWith (".tar.bz2") || clean.endsWith (".tgz")
            || clean.endsWith (".rar") || clean.endsWith (".7z") || clean.endsWith (".wal"))
            return false;
        return clean.endsWith (".wsz") || clean.endsWith (".zip");
    };

    const int n = dataVar.size();
    if (rawItemCountOut != nullptr)
        *rawItemCountOut = n;
    out.reserve ((size_t) n);
    std::unordered_set<std::string> seenIds;

    for (int i = 0; i < n; ++i)
    {
        auto* item = dataVar[i].getDynamicObject();
        if (item == nullptr)
            continue;

        const juce::String idStr   = item->getProperty ("id").toString().trim();
        const juce::String rawName = item->getProperty ("name").toString().trim();

        juce::String chosenLink;
        juce::String chosenFile;
        juce::String chosenMd5;
        juce::int64  chosenSizeBytes = 0;

        for (int slot = 1; slot <= 4; ++slot)
        {
            const juce::String sfx (slot);
            const juce::String dlName = item->getProperty ("downloadname" + sfx).toString().trim();
            const juce::String dlLink = item->getProperty ("downloadlink" + sfx).toString().trim();
            if (dlLink.isEmpty())
                continue;

            const bool okExt = dlName.isNotEmpty()
                                   ? isSupportedClassicArchive (dlName)
                                   : isSupportedClassicArchive (dlLink);
            if (! okExt)
                continue;

            chosenLink = encodePlingDownloadUrl (dlLink);
            if (dlName.isNotEmpty())
            {
                chosenFile = dlName;
            }
            else
            {
                const auto urlNoQuery = dlLink.upToFirstOccurrenceOf ("?", false, false);
                const int slash = urlNoQuery.lastIndexOfChar ('/');
                chosenFile = (slash >= 0) ? juce::URL::removeEscapeChars (urlNoQuery.substring (slash + 1))
                                          : juce::String ("pling_skin.wsz");
            }
            chosenMd5 = item->getProperty ("downloadmd5sum" + sfx).toString().trim().toLowerCase();
            const juce::int64 sizeKb = item->getProperty ("downloadsize" + sfx).toString().trim().getLargeIntValue();
            if (sizeKb > 0)
                chosenSizeBytes = sizeKb * 1024ll;
            break;
        }

        if (chosenLink.isEmpty())
            continue;

        const juce::String md5 = isValidHex32 (chosenMd5)
                                     ? chosenMd5
                                     : makeDeterministicHexId32 ("pling:" + idStr + ":" + chosenFile);
        const std::string dedupeKey = idStr.isNotEmpty() ? ("id:" + idStr.toStdString()) : md5.toStdString();
        if (! seenIds.insert (dedupeKey).second)
            continue;

        const juce::String smallThumb = encodePlingDownloadUrl (item->getProperty ("smallpreviewpic1").toString());
        const juce::String fullThumb  = encodePlingDownloadUrl (item->getProperty ("previewpic1").toString());

        MuseumSkinInfo info;
        info.md5                   = md5;
        info.filename              = chosenFile;
        info.displayName           = rawName.isNotEmpty() ? rawName : formatSkinDisplayName (chosenFile);
        info.downloadUrl           = chosenLink;
        info.screenshotUrl         = smallThumb.isNotEmpty() ? smallThumb : fullThumb;
        info.screenshotFallbackUrl = (fullThumb.isNotEmpty() && fullThumb != info.screenshotUrl) ? fullThumb : juce::String();
        info.fileSizeBytes         = chosenSizeBytes;
        info.nsfw                  = false;
        info.transparentPixels     = 0;
        info.isWmpFreeform         = false;
        info.source                = SkinCatalogSource::plingOss;
        info.sourceItemId          = idStr;
        info.remoteRangeThumb      = false;
        out.push_back (std::move (info));
    }

    return out;
}

// ============================================================================
// Pure persistent disk-catalog cache serialization & TTL helpers (zero network)
// ============================================================================
juce::String serializeCatalogCacheJson (const CatalogCacheEntry& entry)
{
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("schemaVersion", entry.schemaVersion);
    root->setProperty ("savedEpochMs",  entry.savedEpochMs);
    root->setProperty ("totalCount",    entry.totalCount);
    root->setProperty ("hasMore",       entry.hasMore);

    juce::Array<juce::var> skinsArr;
    skinsArr.ensureStorageAllocated ((int) entry.skins.size());
    for (const auto& s : entry.skins)
    {
        auto item = std::make_unique<juce::DynamicObject>();
        item->setProperty ("md5",               s.md5);
        item->setProperty ("filename",          s.filename);
        item->setProperty ("displayName",       s.displayName);
        item->setProperty ("downloadUrl",       s.downloadUrl);
        if (s.screenshotUrl.isNotEmpty())
            item->setProperty ("screenshotUrl", s.screenshotUrl);
        if (s.screenshotFallbackUrl.isNotEmpty())
            item->setProperty ("screenshotFallbackUrl", s.screenshotFallbackUrl);
        if (s.fileSizeBytes > 0)
            item->setProperty ("fileSizeBytes", s.fileSizeBytes);
        if (s.nsfw)
            item->setProperty ("nsfw", true);
        if (s.transparentPixels > 0)
            item->setProperty ("transparentPixels", s.transparentPixels);
        if (s.isWmpFreeform)
            item->setProperty ("isWmpFreeform", true);
        item->setProperty ("source",            static_cast<int> (s.source));
        if (s.sourceItemId.isNotEmpty())
            item->setProperty ("sourceItemId",  s.sourceItemId);
        if (s.remoteRangeThumb)
            item->setProperty ("remoteRangeThumb", true);
        if (s.isShapedConfirmed)
            item->setProperty ("isShapedConfirmed", true);
        skinsArr.add (juce::var (item.release()));
    }
    root->setProperty ("skins", juce::var (std::move (skinsArr)));
    return juce::JSON::toString (juce::var (root.release()), true);
}

bool deserializeCatalogCacheJson (const juce::String& jsonText, CatalogCacheEntry& outEntry)
{
    outEntry = CatalogCacheEntry {};
    if (jsonText.isEmpty())
        return false;

    juce::var parsed;
    if (juce::JSON::parse (jsonText, parsed).failed() || ! parsed.isObject())
        return false;

    auto* root = parsed.getDynamicObject();
    if (root == nullptr)
        return false;

    auto readInt64 = [] (const juce::var& v) -> juce::int64
    {
        if (v.isInt64() || v.isInt())
            return (juce::int64) v;
        if (v.isDouble())
            return (juce::int64) (double) v;
        if (v.isString())
            return v.toString().trim().getLargeIntValue();
        return 0;
    };

    const int schemaVer = (int) readInt64 (root->getProperty ("schemaVersion"));
    if (schemaVer != kCatalogCacheSchemaVersion)
        return false;

    const juce::int64 savedMs = readInt64 (root->getProperty ("savedEpochMs"));
    if (savedMs <= 0)
        return false;

    const auto skinsVar = root->getProperty ("skins");
    if (! skinsVar.isArray())
        return false;

    outEntry.schemaVersion = schemaVer;
    outEntry.savedEpochMs  = savedMs;
    outEntry.totalCount    = juce::jmax (0, (int) readInt64 (root->getProperty ("totalCount")));
    outEntry.hasMore       = (bool) root->getProperty ("hasMore");

    const int n = skinsVar.size();
    outEntry.skins.reserve ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        auto* obj = skinsVar[i].getDynamicObject();
        if (obj == nullptr)
            continue;

        MuseumSkinInfo info;
        info.md5                   = obj->getProperty ("md5").toString().trim();
        info.filename              = obj->getProperty ("filename").toString().trim();
        info.displayName           = obj->getProperty ("displayName").toString().trim();
        info.downloadUrl           = obj->getProperty ("downloadUrl").toString().trim();
        info.screenshotUrl         = obj->getProperty ("screenshotUrl").toString().trim();
        info.screenshotFallbackUrl = obj->getProperty ("screenshotFallbackUrl").toString().trim();
        info.fileSizeBytes         = juce::jmax<juce::int64> (0, readInt64 (obj->getProperty ("fileSizeBytes")));
        info.nsfw                  = (bool) obj->getProperty ("nsfw");
        info.transparentPixels     = juce::jmax (0, (int) readInt64 (obj->getProperty ("transparentPixels")));
        info.isWmpFreeform         = (bool) obj->getProperty ("isWmpFreeform");

        const int srcInt = (int) readInt64 (obj->getProperty ("source"));
        if (srcInt >= static_cast<int> (SkinCatalogSource::winampMuseum)
            && srcInt <= static_cast<int> (SkinCatalogSource::localCache))
        {
            info.source = static_cast<SkinCatalogSource> (srcInt);
        }
        else
        {
            info.source = SkinCatalogSource::winampMuseum;
        }

        info.sourceItemId          = obj->getProperty ("sourceItemId").toString().trim();
        info.remoteRangeThumb      = (bool) obj->getProperty ("remoteRangeThumb");
        info.isShapedConfirmed     = (bool) obj->getProperty ("isShapedConfirmed");

        if (info.md5.isEmpty() || info.downloadUrl.isEmpty())
            continue;
        if (info.displayName.isEmpty())
            info.displayName = formatSkinDisplayName (info.filename);

        outEntry.skins.push_back (std::move (info));
    }

    if (outEntry.totalCount == 0 && ! outEntry.skins.empty())
        outEntry.totalCount = (int) outEntry.skins.size();

    return true;
}

bool isCatalogCacheExpired (juce::int64 savedEpochMs,
                            juce::int64 nowEpochMs,
                            juce::int64 ttlMs) noexcept
{
    if (savedEpochMs <= 0 || ttlMs <= 0)
        return true;
    if (nowEpochMs < savedEpochMs)
        return true;
    return (nowEpochMs - savedEpochMs) >= ttlMs;
}

bool shouldRevalidateCatalogCache (juce::int64 savedEpochMs,
                                   juce::int64 nowEpochMs,
                                   juce::int64 softTtlMs) noexcept
{
    return isCatalogCacheExpired (savedEpochMs, nowEpochMs, softTtlMs);
}

bool writeCatalogCacheFileAtomically (const juce::File& targetFile,
                                      const CatalogCacheEntry& entry)
{
    if (targetFile == juce::File())
        return false;

    static std::mutex sDiskCacheWriteMutex;
    static std::atomic<uint64_t> sTmpSeq { 1 };

    const juce::String json = serializeCatalogCacheJson (entry);
    const auto utf8 = json.toRawUTF8();
    const size_t numBytes = std::strlen (utf8);
    if (numBytes == 0)
        return false;

    std::lock_guard<std::mutex> writeGuard (sDiskCacheWriteMutex);
    targetFile.getParentDirectory().createDirectory();

    const juce::File tmpFile = targetFile.getSiblingFile (
        targetFile.getFileName() + "." + juce::String ((juce::int64) sTmpSeq.fetch_add (1, std::memory_order_relaxed)) + ".tmp");
    tmpFile.deleteFile();

    bool wroteOk = false;
    {
        juce::FileOutputStream fos (tmpFile);
        if (fos.openedOk() && fos.write (utf8, numBytes))
        {
            fos.flush();
            wroteOk = fos.getStatus().wasOk();
        }
    }

    if (! wroteOk)
    {
        tmpFile.deleteFile();
        return false;
    }

    if (targetFile.existsAsFile())
        targetFile.deleteFile();

    if (! tmpFile.moveFileTo (targetFile))
    {
        tmpFile.deleteFile();
        return false;
    }

    return true;
}

bool readCatalogCacheFile (const juce::File& sourceFile,
                           CatalogCacheEntry& outEntry)
{
    outEntry = CatalogCacheEntry {};
    if (! sourceFile.existsAsFile())
        return false;
    const juce::int64 sz = sourceFile.getSize();
    if (sz <= 0 || sz > 32ll * 1024ll * 1024ll)
        return false;
    const juce::String content = sourceFile.loadFileAsString();
    return deserializeCatalogCacheJson (content, outEntry);
}

// ============================================================================
// Local cache helpers (.wsz, .zip, and .wmz)
// ============================================================================
juce::File WinampSkinMuseumClient::findCachedSkinFile (const juce::String& md5)
{
    if (md5.isEmpty())
        return {};
    auto dir = getWinampSkinsDir();
    juce::Array<juce::File> matches;
    dir.findChildFiles (matches, juce::File::findFiles, false,
                        md5 + "__*.wsz;" + md5 + "__*.zip;" + md5 + "__*.wmz");
    if (! matches.isEmpty())
        return matches[0];
    for (const char* ext : { ".wsz", ".zip", ".wmz" })
    {
        auto direct = dir.getChildFile (md5 + ext);
        if (direct.existsAsFile())
            return direct;
    }
    return {};
}

juce::File WinampSkinMuseumClient::importLocalSkinToCache (const juce::File& sourceSkinFile)
{
    if (! sourceSkinFile.existsAsFile())
        return {};
    auto dir = getWinampSkinsDir();
    if (sourceSkinFile.getParentDirectory() == dir)
        return sourceSkinFile;

    const bool isWmp = sourceSkinFile.hasFileExtension (".wmz") || WmpSkin::isWmpSkinArchive (sourceSkinFile);
    const juce::String ext = isWmp ? ".wmz" : ".wsz";
    const auto cleanName = sanitizeFileComponent (sourceSkinFile.getFileNameWithoutExtension()) + ext;
    auto dst = dir.getChildFile (cleanName);
    if (sourceSkinFile.copyFileTo (dst))
        return dst;
    return sourceSkinFile;
}

bool WinampSkinMuseumClient::deleteCachedSkin (const MuseumSkinInfo& info)
{
    if (info.isSupporterDlc)
        return false;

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

    // 1) Auto-discovered Supporter Pack DLC skins (pinned to top, protected from accidental delete)
    std::unordered_set<std::string> seenSupporterNames;
    std::unordered_set<std::string> seenSupporterNameAndSize;
    std::vector<MuseumSkinInfo> dlcSkins;
    const auto dlcDirs = findSupporterDlcSkinDirs();
    for (const auto& dlcDir : dlcDirs)
    {
        juce::Array<juce::File> dlcFiles;
        dlcDir.findChildFiles (dlcFiles, juce::File::findFiles, false, "*.wsz;*.zip;*.wmz");
        for (const auto& f : dlcFiles)
        {
            const auto lowName = f.getFileName().toLowerCase().toStdString();
            if (! seenSupporterNames.insert (lowName).second)
                continue;

            const auto sz = f.getSize();
            seenSupporterNameAndSize.insert (lowName + "#" + std::to_string (sz));

            MuseumSkinInfo info;
            info.md5 = makeDeterministicHexId32 (
                "supporter_dlc::" + f.getFileName().toLowerCase()
                + "::" + juce::String (sz)
                + "::" + juce::String (f.getLastModificationTime().toMilliseconds()));
            info.filename       = f.getFileName();
            info.displayName    = formatSupporterSkinDisplayName (f.getFileName());
            info.localFile      = f;
            info.fileSizeBytes  = sz;
            info.source         = SkinCatalogSource::localCache;
            info.isSupporterDlc = true;
            info.isWmpFreeform  = f.hasFileExtension (".wmz")
                               || (f.hasFileExtension (".zip") && WmpSkin::isWmpSkinArchive (f));
            dlcSkins.push_back (std::move (info));
        }
    }

    // Showcase animated freeform (.wmz) relics first, then classic (.wsz), sorted naturally by filename
    std::sort (dlcSkins.begin(), dlcSkins.end(),
               [] (const MuseumSkinInfo& a, const MuseumSkinInfo& b)
               {
                   if (a.isWmpFreeform != b.isWmpFreeform)
                       return a.isWmpFreeform && ! b.isWmpFreeform;
                   return a.filename.compareIgnoreCase (b.filename) < 0;
               });
    out.reserve (dlcSkins.size() + 32);
    for (auto& s : dlcSkins)
        out.push_back (std::move (s));

    // 2) User local cache (%APPDATA%/Y2Kmeter/winamp_skins)
    auto dir = getWinampSkinsDir();
    juce::Array<juce::File> files;
    dir.findChildFiles (files, juce::File::findFiles, false, "*.wsz;*.zip;*.wmz");

    // Pre-fetch mtimes once instead of repeated stat() syscalls inside std::sort comparator
    std::vector<std::pair<juce::int64, juce::File>> datedFiles;
    datedFiles.reserve ((size_t) files.size());
    for (const auto& f : files)
        datedFiles.emplace_back (f.getLastModificationTime().toMilliseconds(), f);
    std::sort (datedFiles.begin(), datedFiles.end(),
               [] (const auto& a, const auto& b) { return a.first > b.first; });

    for (const auto& entry : datedFiles)
    {
        const auto& f = entry.second;
        // Deduplicate if the user previously dragged an exact copy of a Supporter DLC skin into cache
        auto bareName = f.getFileName();
        const int sep = bareName.indexOf ("__");
        if (sep == 32)
            bareName = bareName.substring (34);
        const auto dedupKey = bareName.toLowerCase().toStdString() + "#" + std::to_string (f.getSize());
        if (seenSupporterNameAndSize.find (dedupKey) != seenSupporterNameAndSize.end())
            continue;

        MuseumSkinInfo info;
        const auto stem = f.getFileNameWithoutExtension();
        if (stem.indexOf ("__") == 32)
            info.md5 = stem.substring (0, 32);
        else
            info.md5 = juce::String::toHexString (f.getFullPathName().hashCode64());
        info.filename      = f.getFileName();
        info.displayName   = formatSkinDisplayName (f.getFileName());
        info.localFile     = f;
        info.fileSizeBytes = f.getSize();
        info.source        = SkinCatalogSource::localCache;
        info.isWmpFreeform = f.hasFileExtension (".wmz")
                          || (f.hasFileExtension (".zip") && WmpSkin::isWmpSkinArchive (f));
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
      activeStreams_ (std::make_shared<ActiveStreamRegistry>()),
      downloadStreams_ (std::make_shared<ActiveStreamRegistry>()),
      downloadRegistry_ (std::make_shared<DownloadRegistry>()),
      catalogCache_ (std::make_shared<SharedCatalogCache>()),
      watchdog_ (std::make_unique<DownloadStallWatchdog> (downloadRegistry_, cancelPool_))
{
}

WinampSkinMuseumClient::~WinampSkinMuseumClient()
{
    alive_->store (false, std::memory_order_release);
    generation_->fetch_add (1, std::memory_order_acq_rel);
    if (watchdog_ != nullptr)
        watchdog_->stop();

    auto activeSnap   = activeStreams_ != nullptr ? activeStreams_->shutdownAndTakeAll()
                                                  : std::vector<std::shared_ptr<juce::WebInputStream>>{};
    auto downloadSnap = downloadStreams_ != nullptr ? downloadStreams_->shutdownAndTakeAll()
                                                    : std::vector<std::shared_ptr<juce::WebInputStream>>{};

    // Drop queued-but-unstarted jobs immediately without blocking, then abort active streams
    // before joining worker pools so no detached thread can outlive object/VST3 DLL unload.
    if (pool_ != nullptr)         pool_->removeAllJobs (false, 0);
    if (thumbPool_ != nullptr)    thumbPool_->removeAllJobs (false, 0);
    if (downloadPool_ != nullptr) downloadPool_->removeAllJobs (false, 0);
    if (cancelPool_ != nullptr)   cancelPool_->removeAllJobs (false, 0);

    if (pool_ != nullptr)         pool_->removeAllJobs (true, 0);
    if (thumbPool_ != nullptr)    thumbPool_->removeAllJobs (true, 0);
    if (downloadPool_ != nullptr) downloadPool_->removeAllJobs (true, 0);

    for (auto& s : activeSnap)
        if (s != nullptr)
            s->cancel();
    for (auto& s : downloadSnap)
        if (s != nullptr)
            s->cancel();

    auto drainAndJoinPool = [] (std::shared_ptr<juce::ThreadPool>& p)
    {
        if (p == nullptr)
            return;
        while (p->getNumJobs() > 0)
        {
            p->removeAllJobs (true, 250);
            if (p->getNumJobs() > 0)
                juce::Thread::sleep (10);
        }
        p.reset();
    };

    drainAndJoinPool (pool_);
    drainAndJoinPool (thumbPool_);
    drainAndJoinPool (downloadPool_);
    drainAndJoinPool (cancelPool_);
}

void WinampSkinMuseumClient::cancelPendingJobs()
{
    // 100% NON-BLOCKING (< 0.1 ms guaranteed on UI thread even under hung WinINet/DNS):
    //   1) Bump generation so stale catalog/thumbnail callbacks are discarded immediately.
    //   2) Snapshot active catalog/thumbnail streams and abort them on cancelPool_.
    //   3) Drop queued browse/thumbnail jobs without waiting (timeOutMilliseconds = 0).
    //   NOTE: In-flight skin downloads run on dedicated downloadPool_ + downloadStreams_
    //         and continue uninterrupted across page/tab/search changes!
    generation_->fetch_add (1, std::memory_order_acq_rel);
    auto snap = activeStreams_->snapshot();
    if (! snap.empty())
    {
        cancelPool_->addJob (new LambdaJob ("WinampCancelStreams",
                                           [snap = std::move (snap)] (const juce::ThreadPoolJob&)
                                           {
                                               for (const auto& s : snap)
                                                   if (s != nullptr)
                                                       s->cancel();
                                           }),
                            true);
    }
    pool_->removeAllJobs (true, 0);
    thumbPool_->removeAllJobs (true, 0);
}

bool WinampSkinMuseumClient::isDownloadActive (const juce::String& md5) const
{
    if (md5.isEmpty() || downloadRegistry_ == nullptr)
        return false;
    std::lock_guard<std::mutex> lock (downloadRegistry_->mutex);
    return downloadRegistry_->inFlight.find (md5.toStdString()) != downloadRegistry_->inFlight.end();
}

std::vector<ActiveDownloadStatus> WinampSkinMuseumClient::getActiveDownloadsSnapshot() const
{
    std::vector<ActiveDownloadStatus> out;
    if (downloadRegistry_ == nullptr)
        return out;
    std::lock_guard<std::mutex> lock (downloadRegistry_->mutex);
    out.reserve (downloadRegistry_->inFlight.size());
    for (const auto& kv : downloadRegistry_->inFlight)
    {
        if (kv.second == nullptr || kv.second->finished.load (std::memory_order_acquire))
            continue;
        ActiveDownloadStatus st;
        st.info            = kv.second->info;
        st.bytesDownloaded = kv.second->bytesDownloaded.load (std::memory_order_acquire);
        st.totalBytes      = kv.second->totalBytes.load (std::memory_order_acquire);
        out.push_back (std::move (st));
    }
    return out;
}

void WinampSkinMuseumClient::cancelAllDownloads()
{
    auto snap = downloadStreams_->snapshot();
    if (! snap.empty())
    {
        cancelPool_->addJob (new LambdaJob ("WinampCancelDownloads",
                                           [snap = std::move (snap)] (const juce::ThreadPoolJob&)
                                           {
                                               for (const auto& s : snap)
                                                   if (s != nullptr)
                                                       s->cancel();
                                           }),
                            true);
    }
    downloadPool_->removeAllJobs (true, 0);
}

namespace
{
    static const char* kWmpArchiveExtraCollections[] = {
        "wmpskins_202111",
        "windows-media-player-skins-archive",
        "windowsmediaplayerskinsarchive"
    };

    using LocalSkinIndex = std::unordered_map<std::string, juce::File>;

    LocalSkinIndex buildLocalSkinIndex()
    {
        LocalSkinIndex index;
        const auto dir = getWinampSkinsDir();
        juce::Array<juce::File> files;
        dir.findChildFiles (files, juce::File::findFiles, false, "*.wsz;*.zip;*.wmz");
        index.reserve ((size_t) files.size() * 2 + 8);
        for (const auto& f : files)
        {
            const auto stem = f.getFileNameWithoutExtension();
            const int sep = stem.indexOf ("__");
            if (sep == 32)
            {
                index.emplace (stem.substring (0, 32).toLowerCase().toStdString(), f);
            }
            else if (stem.length() == 32)
            {
                index.emplace (stem.toLowerCase().toStdString(), f);
            }
        }
        return index;
    }

    void attachLocalCachedFiles (std::vector<MuseumSkinInfo>& skins)
    {
        if (skins.empty())
            return;

        const auto index = buildLocalSkinIndex();
        for (auto& item : skins)
        {
            item.localFile = juce::File();
            if (item.md5.isEmpty())
                continue;

            auto it = index.find (item.md5.toLowerCase().toStdString());
            if (it != index.end())
            {
                item.localFile = it->second;
                continue;
            }

            if (item.source == SkinCatalogSource::wmpClassic && item.downloadUrl.isNotEmpty())
            {
                // Backwards compatibility with skins cached from legacy Neocities deterministic key
                const auto legacyEncodedKey = makeDeterministicHexId32 ("wmp:" + item.downloadUrl).toStdString();
                if (auto legIt = index.find (legacyEncodedKey); legIt != index.end())
                {
                    item.localFile = legIt->second;
                    continue;
                }
                const auto legacyDecodedKey = makeDeterministicHexId32 (
                    "wmp:" + juce::URL::removeEscapeChars (item.downloadUrl)).toStdString();
                if (auto legIt = index.find (legacyDecodedKey); legIt != index.end())
                    item.localFile = legIt->second;
            }
        }
    }

    juce::File getWmpClassicCacheFile()
    {
        return getWinampCatalogCacheDir().getChildFile ("wmp_classic_v1.json");
    }

    juce::File getWmpArchiveCacheFile()
    {
        return getWinampCatalogCacheDir().getChildFile ("wmp_archive_v1.json");
    }

    juce::File getPlingOssCacheFile()
    {
        return getWinampCatalogCacheDir().getChildFile ("pling_oss_v1.json");
    }

    juce::File getMuseumPage0CacheFile (bool shapedOnly)
    {
        return getWinampCatalogCacheDir().getChildFile (
            shapedOnly ? "winamp_shaped_p0_v1.json" : "winamp_classic_p0_v1.json");
    }

    std::string makeMuseumPageCacheKey (bool shapedOnly, int first, int offset)
    {
        return std::string (shapedOnly ? "s:" : "c:")
             + std::to_string (offset) + ":" + std::to_string (first);
    }

    struct ScopedRevalidateGuard
    {
        std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache> cache;
        bool WinampSkinMuseumClient::SharedCatalogCache::* flag = nullptr;
        bool acquired = false;

        ScopedRevalidateGuard (std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache> c,
                               bool WinampSkinMuseumClient::SharedCatalogCache::* memberFlag)
            : cache (std::move (c)), flag (memberFlag)
        {
            if (cache != nullptr && flag != nullptr)
            {
                std::lock_guard<std::mutex> lk (cache->mutex);
                if (! (cache.get()->*flag))
                {
                    cache.get()->*flag = true;
                    acquired = true;
                }
            }
        }

        ~ScopedRevalidateGuard()
        {
            if (acquired && cache != nullptr && flag != nullptr)
            {
                std::lock_guard<std::mutex> lk (cache->mutex);
                cache.get()->*flag = false;
            }
        }
    };

    struct ScopedThreadJoiner
    {
        std::vector<std::thread>& threads;
        ~ScopedThreadJoiner()
        {
            for (auto& t : threads)
                if (t.joinable())
                    t.join();
        }
    };

    juce::File makeCacheFileForSkin (const MuseumSkinInfo& info, const juce::String& effectiveMd5)
    {
        juce::String ext;
        if (isWmpInfo (info))
            ext = ".wmz";
        else if (info.filename.endsWithIgnoreCase (".zip"))
            ext = ".zip";
        else
            ext = ".wsz";

        const auto cleanName = sanitizeFileComponent (stripKnownSkinExtension (info.filename));
        return getWinampSkinsDir().getChildFile (effectiveMd5 + "__" + cleanName + ext);
    }

    void storeMuseumPageInMemory (const std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache>& cache,
                                  bool shapedOnly,
                                  int first,
                                  int offset,
                                  const MuseumPageResult& page,
                                  juce::int64 savedEpochMs)
    {
        if (cache == nullptr || ! page.ok)
            return;

        std::lock_guard<std::mutex> lk (cache->mutex);
        if (cache->museumPages.size() >= 32)
        {
            for (auto it = cache->museumPages.begin(); it != cache->museumPages.end(); )
            {
                // Preserve landing page-0 entries when pruning
                if (it->first.find (":0:") == std::string::npos)
                    it = cache->museumPages.erase (it);
                else
                    ++it;
            }
        }
        WinampSkinMuseumClient::SharedCatalogCache::CachedMuseumPage entry;
        entry.result       = page;
        entry.savedEpochMs = savedEpochMs;
        cache->museumPages[makeMuseumPageCacheKey (shapedOnly, first, offset)] = std::move (entry);
    }

    MuseumPageResult fetchMuseumPageFromNetwork (int first,
                                                 int offset,
                                                 bool shapedOnly,
                                                 const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                                                 const std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache>& cache,
                                                 const std::function<bool()>& cancelled)
    {
        MuseumPageResult res;
        juce::String resp, err;
        if (! shapedOnly)
        {
            const auto body = buildMuseumBrowseGraphqlBody (first, offset);
            if (httpGraphqlQuery ("https://skins.webamp.org/graphql", body, reg, cancelled, resp, err))
            {
                res = parseMuseumGraphqlResponse (resp, false);
                res.hasMore = ((int) res.skins.size() >= juce::jmax (1, first - 3));
            }
            else
            {
                res.error = err;
            }
        }
        else
        {
            // Server-side SQLite FTS shaped filter: unlocks 2,477 shaped .wsz skins
            // pre-sorted most-liked first and fixes transparent_pixels:null misses!
            const auto body = buildMuseumSearchGraphqlBody (buildWebampShapedQuery ({}), first, offset);
            if (httpGraphqlQuery ("https://skins.webamp.org/graphql", body, reg, cancelled, resp, err))
            {
                res = parseMuseumGraphqlResponse (resp, true);
                for (auto& s : res.skins)
                    s.isShapedConfirmed = true;
                res.totalCount = res.skins.empty() ? 0 : 2477;
                res.hasMore = ((int) res.skins.size() >= juce::jmax (1, first - 3));
            }
            else
            {
                res.error = err;
            }
        }

        if (res.ok && ! res.skins.empty())
        {
            const juce::int64 nowMs = juce::Time::currentTimeMillis();
            storeMuseumPageInMemory (cache, shapedOnly, first, offset, res, nowMs);

            if (offset == 0)
            {
                CatalogCacheEntry diskEntry;
                diskEntry.schemaVersion = kCatalogCacheSchemaVersion;
                diskEntry.savedEpochMs  = nowMs;
                diskEntry.totalCount    = res.totalCount;
                diskEntry.hasMore       = res.hasMore;
                diskEntry.skins         = res.skins;
                writeCatalogCacheFileAtomically (getMuseumPage0CacheFile (shapedOnly), diskEntry);
            }

            attachLocalCachedFiles (res.skins);
        }

        return res;
    }

    bool loadWmpClassicCatalog (const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                                const std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache>& cache,
                                const std::function<bool()>& cancelled,
                                std::vector<MuseumSkinInfo>& outList,
                                std::unordered_set<std::string>& outMd5s,
                                juce::String& errorOut,
                                bool forceRefresh = false,
                                bool* outFromCache = nullptr,
                                juce::int64* outSavedAtMs = nullptr)
    {
        if (outFromCache != nullptr)
            *outFromCache = false;
        if (outSavedAtMs != nullptr)
            *outSavedAtMs = 0;

        if (! forceRefresh && cache != nullptr)
        {
            {
                std::lock_guard<std::mutex> lk (cache->mutex);
                if (cache->wmpClassicLoaded && ! cache->wmpClassicCatalog.empty())
                {
                    outList = cache->wmpClassicCatalog;
                    outMd5s = cache->wmpClassicMd5s;
                    if (outFromCache != nullptr)
                        *outFromCache = true;
                    if (outSavedAtMs != nullptr)
                        *outSavedAtMs = cache->wmpClassicSavedAtMs;
                    return true;
                }
            }

            CatalogCacheEntry diskEntry;
            if (readCatalogCacheFile (getWmpClassicCacheFile(), diskEntry) && ! diskEntry.skins.empty())
            {
                std::unordered_set<std::string> md5Set;
                md5Set.reserve (diskEntry.skins.size() * 2);
                for (const auto& s : diskEntry.skins)
                    if (s.md5.isNotEmpty())
                        md5Set.insert (s.md5.toLowerCase().toStdString());

                {
                    std::lock_guard<std::mutex> lk (cache->mutex);
                    cache->wmpClassicCatalog   = diskEntry.skins;
                    cache->wmpClassicMd5s      = md5Set;
                    cache->wmpClassicSavedAtMs = diskEntry.savedEpochMs;
                    cache->wmpClassicLoaded    = true;
                }
                outList = std::move (diskEntry.skins);
                outMd5s = std::move (md5Set);
                if (outFromCache != nullptr)
                    *outFromCache = true;
                if (outSavedAtMs != nullptr)
                    *outSavedAtMs = diskEntry.savedEpochMs;
                return true;
            }
        }

        juce::MemoryBlock mb;
        juce::String err;
        const juce::String metaUrl = "https://archive.org/metadata/windowsmediaplayerskinscollection";
        if (! httpGetBytes (metaUrl, reg, cancelled, mb, err, kHttpTimeoutMs))
        {
            errorOut = err.isNotEmpty()
                           ? err
                           : juce::String ("Network error: unable to connect to archive.org");
            return false;
        }

        const auto json = juce::String::fromUTF8 (static_cast<const char*> (mb.getData()), (int) mb.getSize());
        auto parsed = parseArchiveOrgMetadataJson (json, "windowsmediaplayerskinscollection",
                                                   SkinCatalogSource::wmpClassic);
        if (parsed.empty())
        {
            errorOut = "Unable to parse Archive.org WMP skin metadata";
            return false;
        }

        std::unordered_set<std::string> md5Set;
        md5Set.reserve (parsed.size() * 2);
        for (const auto& s : parsed)
            if (s.md5.isNotEmpty())
                md5Set.insert (s.md5.toLowerCase().toStdString());

        const juce::int64 nowMs = juce::Time::currentTimeMillis();
        if (cache != nullptr)
        {
            std::lock_guard<std::mutex> lk (cache->mutex);
            cache->wmpClassicCatalog   = parsed;
            cache->wmpClassicMd5s      = md5Set;
            cache->wmpClassicSavedAtMs = nowMs;
            cache->wmpClassicLoaded    = true;
        }

        CatalogCacheEntry diskEntry;
        diskEntry.schemaVersion = kCatalogCacheSchemaVersion;
        diskEntry.savedEpochMs  = nowMs;
        diskEntry.totalCount    = (int) parsed.size();
        diskEntry.hasMore       = false;
        diskEntry.skins         = parsed;
        writeCatalogCacheFileAtomically (getWmpClassicCacheFile(), diskEntry);

        outList = std::move (parsed);
        outMd5s = std::move (md5Set);
        if (outSavedAtMs != nullptr)
            *outSavedAtMs = nowMs;
        return true;
    }

    bool loadWmpArchiveCatalog (const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                                const std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache>& cache,
                                const std::function<bool()>& cancelled,
                                std::vector<MuseumSkinInfo>& outList,
                                juce::String& errorOut,
                                bool forceRefresh = false,
                                bool* outFromCache = nullptr,
                                juce::int64* outSavedAtMs = nullptr)
    {
        if (outFromCache != nullptr)
            *outFromCache = false;
        if (outSavedAtMs != nullptr)
            *outSavedAtMs = 0;

        if (! forceRefresh && cache != nullptr)
        {
            {
                std::lock_guard<std::mutex> lk (cache->mutex);
                if (cache->wmpArchiveLoaded && ! cache->wmpArchiveCatalog.empty())
                {
                    outList = cache->wmpArchiveCatalog;
                    if (outFromCache != nullptr)
                        *outFromCache = true;
                    if (outSavedAtMs != nullptr)
                        *outSavedAtMs = cache->wmpArchiveSavedAtMs;
                    return true;
                }
            }

            CatalogCacheEntry diskEntry;
            if (readCatalogCacheFile (getWmpArchiveCacheFile(), diskEntry) && ! diskEntry.skins.empty())
            {
                {
                    std::lock_guard<std::mutex> lk (cache->mutex);
                    cache->wmpArchiveCatalog   = diskEntry.skins;
                    cache->wmpArchiveSavedAtMs = diskEntry.savedEpochMs;
                    cache->wmpArchiveLoaded    = true;
                }
                outList = std::move (diskEntry.skins);
                if (outFromCache != nullptr)
                    *outFromCache = true;
                if (outSavedAtMs != nullptr)
                    *outSavedAtMs = diskEntry.savedEpochMs;
                return true;
            }
        }

        // Check whether WMP Classic MD5 deduplication baseline is already available without network
        std::unordered_set<std::string> fallbackClassicMd5s;
        bool needClassicFetch = forceRefresh;
        if (cache != nullptr)
        {
            std::lock_guard<std::mutex> lk (cache->mutex);
            if (cache->wmpClassicLoaded && ! cache->wmpClassicMd5s.empty())
                fallbackClassicMd5s = cache->wmpClassicMd5s;
        }
        if (fallbackClassicMd5s.empty())
        {
            CatalogCacheEntry classicDisk;
            if (readCatalogCacheFile (getWmpClassicCacheFile(), classicDisk) && ! classicDisk.skins.empty())
            {
                fallbackClassicMd5s.reserve (classicDisk.skins.size() * 2);
                for (const auto& s : classicDisk.skins)
                    if (s.md5.isNotEmpty())
                        fallbackClassicMd5s.insert (s.md5.toLowerCase().toStdString());

                if (cache != nullptr)
                {
                    std::lock_guard<std::mutex> lk (cache->mutex);
                    if (! cache->wmpClassicLoaded)
                    {
                        cache->wmpClassicCatalog   = std::move (classicDisk.skins);
                        cache->wmpClassicMd5s      = fallbackClassicMd5s;
                        cache->wmpClassicSavedAtMs = classicDisk.savedEpochMs;
                        cache->wmpClassicLoaded    = true;
                    }
                }
            }
        }
        if (fallbackClassicMd5s.empty())
            needClassicFetch = true;

        if (cancelled && cancelled())
            return false;

        // Fetch the 3 Archive.org extra collections (+ WMP Classic baseline if cold/forced) IN PARALLEL!
        struct CollectionFetchResult
        {
            std::vector<MuseumSkinInfo> items;
            juce::String                err;
            bool                        ok = false;
        };

        constexpr size_t kExtraCount = sizeof (kWmpArchiveExtraCollections) / sizeof (kWmpArchiveExtraCollections[0]);
        CollectionFetchResult extraResults[kExtraCount];
        CollectionFetchResult classicResult;

        {
            std::vector<std::thread> workers;
            workers.reserve (kExtraCount + (needClassicFetch ? 1u : 0u));
            ScopedThreadJoiner joiner { workers };

            if (needClassicFetch)
            {
                workers.emplace_back ([&, reg] ()
                {
                    if (cancelled && cancelled())
                        return;
                    juce::MemoryBlock mb;
                    const juce::String metaUrl = "https://archive.org/metadata/windowsmediaplayerskinscollection";
                    if (! httpGetBytes (metaUrl, reg, cancelled, mb, classicResult.err, kHttpTimeoutMs))
                        return;
                    const auto json = juce::String::fromUTF8 (static_cast<const char*> (mb.getData()), (int) mb.getSize());
                    classicResult.items = parseArchiveOrgMetadataJson (json, "windowsmediaplayerskinscollection",
                                                                       SkinCatalogSource::wmpClassic);
                    classicResult.ok = ! classicResult.items.empty();
                });
            }

            for (size_t idx = 0; idx < kExtraCount; ++idx)
            {
                const char* iaId = kWmpArchiveExtraCollections[idx];
                workers.emplace_back ([&, idx, iaId, reg] ()
                {
                    if (cancelled && cancelled())
                        return;
                    juce::MemoryBlock mb;
                    const juce::String metaUrl = juce::String ("https://archive.org/metadata/") + iaId;
                    if (! httpGetBytes (metaUrl, reg, cancelled, mb, extraResults[idx].err, kHttpTimeoutMs))
                    {
                        Y2K_LOG ("[WinampMuseum] WMP Archive metadata fetch failed for " + juce::String (iaId)
                                 + ": " + extraResults[idx].err);
                        return;
                    }
                    const auto json = juce::String::fromUTF8 (static_cast<const char*> (mb.getData()), (int) mb.getSize());
                    extraResults[idx].items = parseArchiveOrgMetadataJson (json, iaId, SkinCatalogSource::wmpArchive);
                    extraResults[idx].ok    = ! extraResults[idx].items.empty();
                });
            }
        }

        if (cancelled && cancelled())
            return false;

        const juce::int64 nowMs = juce::Time::currentTimeMillis();
        std::unordered_set<std::string> seenMd5s;
        if (classicResult.ok)
        {
            seenMd5s.reserve (classicResult.items.size() * 2);
            for (const auto& s : classicResult.items)
                if (s.md5.isNotEmpty())
                    seenMd5s.insert (s.md5.toLowerCase().toStdString());

            if (cache != nullptr)
            {
                std::lock_guard<std::mutex> lk (cache->mutex);
                cache->wmpClassicCatalog   = classicResult.items;
                cache->wmpClassicMd5s      = seenMd5s;
                cache->wmpClassicSavedAtMs = nowMs;
                cache->wmpClassicLoaded    = true;
            }
            CatalogCacheEntry classicDisk;
            classicDisk.schemaVersion = kCatalogCacheSchemaVersion;
            classicDisk.savedEpochMs  = nowMs;
            classicDisk.totalCount    = (int) classicResult.items.size();
            classicDisk.hasMore       = false;
            classicDisk.skins         = std::move (classicResult.items);
            writeCatalogCacheFileAtomically (getWmpClassicCacheFile(), classicDisk);
        }
        else
        {
            seenMd5s = std::move (fallbackClassicMd5s);
        }

        std::vector<MuseumSkinInfo> aggregated;
        juce::String lastErr;
        int succeededSources = 0;

        for (size_t idx = 0; idx < kExtraCount; ++idx)
        {
            if (extraResults[idx].ok)
            {
                ++succeededSources;
                for (auto& s : extraResults[idx].items)
                {
                    const auto md5Key = s.md5.toLowerCase().toStdString();
                    if (md5Key.empty() || seenMd5s.insert (md5Key).second)
                        aggregated.push_back (std::move (s));
                }
            }
            else if (extraResults[idx].err.isNotEmpty())
            {
                lastErr = extraResults[idx].err;
            }
        }

        if (aggregated.empty())
        {
            errorOut = (succeededSources == 0 && lastErr.isNotEmpty())
                           ? lastErr
                           : (classicResult.err.isNotEmpty()
                                  ? classicResult.err
                                  : juce::String ("Unable to load WMP Archive collections from archive.org"));
            return false;
        }

        if (cache != nullptr)
        {
            std::lock_guard<std::mutex> lk (cache->mutex);
            cache->wmpArchiveCatalog   = aggregated;
            cache->wmpArchiveSavedAtMs = nowMs;
            cache->wmpArchiveLoaded    = true;
        }

        CatalogCacheEntry diskEntry;
        diskEntry.schemaVersion = kCatalogCacheSchemaVersion;
        diskEntry.savedEpochMs  = nowMs;
        diskEntry.totalCount    = (int) aggregated.size();
        diskEntry.hasMore       = false;
        diskEntry.skins         = aggregated;
        writeCatalogCacheFileAtomically (getWmpArchiveCacheFile(), diskEntry);

        outList = std::move (aggregated);
        if (outSavedAtMs != nullptr)
            *outSavedAtMs = nowMs;
        return true;
    }

    bool loadPlingOssCatalog (const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                              const std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache>& cache,
                              const std::function<bool()>& cancelled,
                              std::vector<MuseumSkinInfo>& outList,
                              juce::String& errorOut,
                              bool forceRefresh = false,
                              bool* outFromCache = nullptr,
                              juce::int64* outSavedAtMs = nullptr)
    {
        if (outFromCache != nullptr)
            *outFromCache = false;
        if (outSavedAtMs != nullptr)
            *outSavedAtMs = 0;

        if (! forceRefresh && cache != nullptr)
        {
            {
                std::lock_guard<std::mutex> lk (cache->mutex);
                if (cache->plingLoaded && ! cache->plingCatalog.empty())
                {
                    outList = cache->plingCatalog;
                    if (outFromCache != nullptr)
                        *outFromCache = true;
                    if (outSavedAtMs != nullptr)
                        *outSavedAtMs = cache->plingSavedAtMs;
                    return true;
                }
            }

            CatalogCacheEntry diskEntry;
            if (readCatalogCacheFile (getPlingOssCacheFile(), diskEntry) && ! diskEntry.skins.empty())
            {
                {
                    std::lock_guard<std::mutex> lk (cache->mutex);
                    cache->plingCatalog   = diskEntry.skins;
                    cache->plingSavedAtMs = diskEntry.savedEpochMs;
                    cache->plingLoaded    = true;
                }
                outList = std::move (diskEntry.skins);
                if (outFromCache != nullptr)
                    *outFromCache = true;
                if (outSavedAtMs != nullptr)
                    *outSavedAtMs = diskEntry.savedEpochMs;
                return true;
            }
        }

        constexpr int kPageSize = 100;
        constexpr int kMaxPages = 8;

        struct PlingPageFetch
        {
            std::vector<MuseumSkinInfo> items;
            int          totalItems   = 0;
            int          rawPageCount = 0;
            juce::String err;
            bool         ok = false;
        };

        auto fetchOnePlingPage = [&] (int pg) -> PlingPageFetch
        {
            PlingPageFetch r;
            if (cancelled && cancelled())
                return r;
            const juce::String url = "https://api.pling.com/ocs/v1/content/data?categories=129&page="
                                   + juce::String (pg) + "&pagesize=" + juce::String (kPageSize) + "&format=json";
            juce::MemoryBlock mb;
            if (! httpGetBytes (url, reg, cancelled, mb, r.err, kHttpTimeoutMs))
                return r;
            const auto json = juce::String::fromUTF8 (static_cast<const char*> (mb.getData()), (int) mb.getSize());
            r.items = parsePlingOcsJson (json, &r.totalItems, &r.rawPageCount);
            r.ok = true;
            return r;
        };

        std::vector<MuseumSkinInfo> allItems;
        std::unordered_set<std::string> seenKeys;
        auto appendPage = [&] (std::vector<MuseumSkinInfo>& pageItems)
        {
            for (auto& item : pageItems)
            {
                const std::string key = item.sourceItemId.isNotEmpty()
                                            ? ("id:" + item.sourceItemId.toStdString())
                                            : item.md5.toStdString();
                if (seenKeys.insert (key).second)
                    allItems.push_back (std::move (item));
            }
        };

        juce::String lastErr;
        PlingPageFetch page0 = fetchOnePlingPage (0);
        if (cancelled && cancelled())
            return false;

        if (! page0.ok)
        {
            lastErr = page0.err;
        }
        else
        {
            appendPage (page0.items);
            const bool moreLikely = (page0.rawPageCount >= kPageSize)
                                 && (page0.totalItems <= 0 || page0.rawPageCount < page0.totalItems);

            if (moreLikely)
            {
                if (page0.totalItems > kPageSize)
                {
                    // Fetch remaining pages in bounded parallel batches (max 4 concurrent streams)
                    const int lastPage = juce::jmin (kMaxPages - 1, (page0.totalItems - 1) / kPageSize);
                    for (int batchStart = 1; batchStart <= lastPage; batchStart += 4)
                    {
                        if (cancelled && cancelled())
                            return false;
                        const int batchEnd = juce::jmin (lastPage, batchStart + 3);
                        const int batchLen = batchEnd - batchStart + 1;
                        std::vector<PlingPageFetch> batchResults ((size_t) batchLen);
                        {
                            std::vector<std::thread> workers;
                            workers.reserve ((size_t) batchLen);
                            ScopedThreadJoiner joiner { workers };
                            for (int bi = 0; bi < batchLen; ++bi)
                            {
                                const int pg = batchStart + bi;
                                workers.emplace_back ([&, bi, pg] ()
                                {
                                    batchResults[(size_t) bi] = fetchOnePlingPage (pg);
                                });
                            }
                        }
                        if (cancelled && cancelled())
                            return false;
                        for (int bi = 0; bi < batchLen; ++bi)
                        {
                            if (batchResults[(size_t) bi].ok)
                                appendPage (batchResults[(size_t) bi].items);
                            else if (batchResults[(size_t) bi].err.isNotEmpty())
                                lastErr = batchResults[(size_t) bi].err;
                        }
                    }
                }
                else
                {
                    int fetchedRawTotal = page0.rawPageCount;
                    for (int pg = 1; pg < kMaxPages; ++pg)
                    {
                        if (cancelled && cancelled())
                            return false;
                        PlingPageFetch r = fetchOnePlingPage (pg);
                        if (! r.ok)
                        {
                            lastErr = r.err;
                            break;
                        }
                        appendPage (r.items);
                        fetchedRawTotal += r.rawPageCount;
                        if (r.rawPageCount == 0 || r.rawPageCount < kPageSize
                            || (r.totalItems > 0 && fetchedRawTotal >= r.totalItems))
                        {
                            break;
                        }
                    }
                }
            }
        }

        if (allItems.empty())
        {
            errorOut = lastErr.isNotEmpty()
                           ? lastErr
                           : juce::String ("Network error: unable to connect to api.pling.com");
            return false;
        }

        const juce::int64 nowMs = juce::Time::currentTimeMillis();
        if (cache != nullptr)
        {
            std::lock_guard<std::mutex> lk (cache->mutex);
            cache->plingCatalog   = allItems;
            cache->plingSavedAtMs = nowMs;
            cache->plingLoaded    = true;
        }

        CatalogCacheEntry diskEntry;
        diskEntry.schemaVersion = kCatalogCacheSchemaVersion;
        diskEntry.savedEpochMs  = nowMs;
        diskEntry.totalCount    = (int) allItems.size();
        diskEntry.hasMore       = false;
        diskEntry.skins         = allItems;
        writeCatalogCacheFileAtomically (getPlingOssCacheFile(), diskEntry);

        outList = std::move (allItems);
        if (outSavedAtMs != nullptr)
            *outSavedAtMs = nowMs;
        return true;
    }

    juce::String refreshPlingDownloadUrlOnce (const juce::String& plingItemId,
                                              const std::shared_ptr<WinampSkinMuseumClient::ActiveStreamRegistry>& reg,
                                              const std::shared_ptr<WinampSkinMuseumClient::SharedCatalogCache>& cache,
                                              const std::function<bool()>& cancelled)
    {
        if (plingItemId.isEmpty())
            return {};

        const juce::String url = "https://api.pling.com/ocs/v1/content/data/" + plingItemId + "?format=json";
        juce::MemoryBlock mb;
        juce::String err;
        if (! httpGetBytes (url, reg, cancelled, mb, err, kHttpTimeoutMs))
            return {};

        const auto json = juce::String::fromUTF8 (static_cast<const char*> (mb.getData()), (int) mb.getSize());
        auto parsed = parsePlingOcsJson (json, nullptr);
        if (parsed.empty() || parsed[0].downloadUrl.isEmpty())
            return {};

        const auto freshUrl = parsed[0].downloadUrl;
        CatalogCacheEntry updatedDiskEntry;
        bool shouldPersist = false;
        if (cache != nullptr)
        {
            std::lock_guard<std::mutex> lk (cache->mutex);
            for (auto& item : cache->plingCatalog)
            {
                if (item.sourceItemId == plingItemId)
                {
                    item.downloadUrl = freshUrl;
                    shouldPersist = ! cache->plingCatalog.empty();
                }
            }
            if (shouldPersist)
            {
                updatedDiskEntry.schemaVersion = kCatalogCacheSchemaVersion;
                updatedDiskEntry.savedEpochMs  = cache->plingSavedAtMs > 0
                                                     ? cache->plingSavedAtMs
                                                     : juce::Time::currentTimeMillis();
                updatedDiskEntry.totalCount    = (int) cache->plingCatalog.size();
                updatedDiskEntry.hasMore       = false;
                updatedDiskEntry.skins         = cache->plingCatalog;
            }
        }
        if (shouldPersist)
            writeCatalogCacheFileAtomically (getPlingOssCacheFile(), updatedDiskEntry);

        return freshUrl;
    }

    MuseumPageResult filterAndSliceCatalog (const std::vector<MuseumSkinInfo>& fullList,
                                            const juce::String& query,
                                            int first,
                                            int offset)
    {
        MuseumPageResult res;
        const auto q = query.trim().toLowerCase();
        std::vector<MuseumSkinInfo> filtered;
        filtered.reserve (fullList.size());
        for (const auto& s : fullList)
        {
            if (q.isEmpty()
                || s.displayName.toLowerCase().contains (q)
                || s.filename.toLowerCase().contains (q))
            {
                filtered.push_back (s);
            }
        }

        res.ok = true;
        res.totalCount = (int) filtered.size();
        const int endIdx = juce::jmin ((int) filtered.size(), offset + first);
        res.skins.reserve ((size_t) juce::jmax (0, endIdx - offset));
        for (int i = offset; i < endIdx; ++i)
            res.skins.push_back (filtered[(size_t) i]);
        attachLocalCachedFiles (res.skins);
        res.hasMore = (endIdx < (int) filtered.size());
        return res;
    }
}

bool WinampSkinMuseumClient::hasWarmCatalogInMemory (SkinCatalogSource source,
                                                     bool shapedOnly,
                                                     int offset,
                                                     int first) const
{
    if (catalogCache_ == nullptr)
        return false;
    std::lock_guard<std::mutex> lk (catalogCache_->mutex);
    switch (source)
    {
        case SkinCatalogSource::wmpClassic:
            return catalogCache_->wmpClassicLoaded && ! catalogCache_->wmpClassicCatalog.empty();
        case SkinCatalogSource::wmpArchive:
            return catalogCache_->wmpArchiveLoaded && ! catalogCache_->wmpArchiveCatalog.empty();
        case SkinCatalogSource::plingOss:
            return catalogCache_->plingLoaded && ! catalogCache_->plingCatalog.empty();
        case SkinCatalogSource::winampMuseum:
        {
            const auto key = makeMuseumPageCacheKey (shapedOnly, juce::jlimit (1, 60, first), juce::jmax (0, offset));
            auto it = catalogCache_->museumPages.find (key);
            return it != catalogCache_->museumPages.end() && it->second.result.ok;
        }
        case SkinCatalogSource::localCache:
        default:
            return true;
    }
}

void WinampSkinMuseumClient::clearFailedThumbnails()
{
    if (catalogCache_ == nullptr)
        return;
    std::lock_guard<std::mutex> lk (catalogCache_->mutex);
    catalogCache_->failedThumbMd5s.clear();
}

void WinampSkinMuseumClient::fetchMuseumPageAsync (int first, int offset, bool shapedOnly, bool forceRefresh,
                                                   std::function<void (MuseumPageResult)> onDone,
                                                   std::function<void (MuseumPageResult)> onBackgroundUpdated)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    auto cache  = catalogCache_;
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    pool_->addJob (new LambdaJob ("WinampMuseumBrowse",
                                 [first, offset, shapedOnly, forceRefresh, gen, alive, genPtr, reg, cache,
                                  cb = std::move (onDone), bgCb = std::move (onBackgroundUpdated)]
                                 (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     auto postResult = [alive, genPtr, gen] (MuseumPageResult r,
                                                                             std::function<void (MuseumPageResult)> fn)
                                     {
                                         if (! fn)
                                             return;
                                         juce::MessageManager::callAsync (
                                             [alive, genPtr, gen, r = std::move (r), fn = std::move (fn)]() mutable
                                             {
                                                 if (! alive->load (std::memory_order_acquire))
                                                     return;
                                                 if (genPtr->load (std::memory_order_acquire) != gen)
                                                     return;
                                                 fn (std::move (r));
                                             });
                                     };

                                     const juce::int64 nowMs = juce::Time::currentTimeMillis();
                                     bool servedFromCache = false;
                                     bool needsRevalidate = false;
                                     MuseumPageResult cachedRes;

                                     if (! forceRefresh && cache != nullptr)
                                     {
                                         // 1) Fast RAM page cache (<1ms)
                                         const auto key = makeMuseumPageCacheKey (shapedOnly, first, offset);
                                         {
                                             std::lock_guard<std::mutex> lk (cache->mutex);
                                             auto it = cache->museumPages.find (key);
                                             if (it != cache->museumPages.end() && it->second.result.ok)
                                             {
                                                 const bool expired = isCatalogCacheExpired (
                                                     it->second.savedEpochMs, nowMs, kMuseumPage0CatalogCacheTtlMs);
                                                 if (! expired || offset == 0)
                                                 {
                                                     cachedRes       = it->second.result;
                                                     servedFromCache = true;
                                                     needsRevalidate = (offset == 0 && expired);
                                                 }
                                             }
                                         }

                                         // 2) Persistent disk cache for landing page 0 (<10ms)
                                         if (! servedFromCache && offset == 0)
                                         {
                                             CatalogCacheEntry diskEntry;
                                             if (readCatalogCacheFile (getMuseumPage0CacheFile (shapedOnly), diskEntry)
                                                 && ! diskEntry.skins.empty()
                                                 && ((int) diskEntry.skins.size() >= first || ! diskEntry.hasMore))
                                             {
                                                 cachedRes.ok         = true;
                                                 cachedRes.totalCount = diskEntry.totalCount;
                                                 cachedRes.hasMore    = diskEntry.hasMore || ((int) diskEntry.skins.size() > first);
                                                 const int keepN      = juce::jmin (first, (int) diskEntry.skins.size());
                                                 cachedRes.skins.assign (diskEntry.skins.begin(),
                                                                         diskEntry.skins.begin() + keepN);
                                                 storeMuseumPageInMemory (cache, shapedOnly, first, offset,
                                                                          cachedRes, diskEntry.savedEpochMs);
                                                 servedFromCache = true;
                                                 needsRevalidate = isCatalogCacheExpired (
                                                     diskEntry.savedEpochMs, nowMs, kMuseumPage0CatalogCacheTtlMs);
                                             }
                                         }
                                     }

                                     if (servedFromCache)
                                     {
                                         attachLocalCachedFiles (cachedRes.skins);
                                         cachedRes.fromLocalCache       = true;
                                         cachedRes.backgroundRefreshing = needsRevalidate;
                                         if (cancelled())
                                             return;
                                         postResult (std::move (cachedRes), std::move (cb));

                                         if (needsRevalidate && ! cancelled())
                                         {
                                             auto flagMember = shapedOnly
                                                                   ? &WinampSkinMuseumClient::SharedCatalogCache::museumPage0ShapedRevalidating
                                                                   : &WinampSkinMuseumClient::SharedCatalogCache::museumPage0NormalRevalidating;
                                             ScopedRevalidateGuard revalGuard (cache, flagMember);
                                             if (revalGuard.acquired)
                                             {
                                                 MuseumPageResult freshRes = fetchMuseumPageFromNetwork (
                                                     first, offset, shapedOnly, reg, cache, cancelled);
                                                 if (freshRes.ok && ! cancelled() && bgCb)
                                                     postResult (std::move (freshRes), std::move (bgCb));
                                             }
                                         }
                                         return;
                                     }

                                     MuseumPageResult res = fetchMuseumPageFromNetwork (
                                         first, offset, shapedOnly, reg, cache, cancelled);
                                     if (cancelled())
                                         return;
                                     postResult (std::move (res), std::move (cb));
                                 }),
                  true);
}

void WinampSkinMuseumClient::searchSkinsAsync (const juce::String& query, int first, int offset, bool shapedOnly,
                                               std::function<void (MuseumPageResult)> onDone)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    pool_->addJob (new LambdaJob ("WinampMuseumSearch",
                                 [query, first, offset, shapedOnly, gen, alive, genPtr, reg, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     MuseumPageResult res;
                                     juce::String resp, err;
                                     const auto effectiveQuery = shapedOnly ? buildWebampShapedQuery (query) : query;
                                     const auto body = buildMuseumSearchGraphqlBody (effectiveQuery, first, offset);
                                     if (httpGraphqlQuery (kGraphqlEndpoint, body, reg, cancelled, resp, err))
                                     {
                                         res = parseMuseumGraphqlResponse (resp, true);
                                         if (shapedOnly)
                                             for (auto& s : res.skins)
                                                 s.isShapedConfirmed = true;
                                         attachLocalCachedFiles (res.skins);
                                         res.hasMore = ((int) res.skins.size() >= juce::jmax (1, first - 3));
                                     }
                                     else
                                     {
                                         res.error = err;
                                     }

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

void WinampSkinMuseumClient::fetchWmpFreeformPageAsync (const juce::String& query, int first, int offset, bool forceRefresh,
                                                        std::function<void (MuseumPageResult)> onDone,
                                                        std::function<void (MuseumPageResult)> onBackgroundUpdated)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    auto cache  = catalogCache_;
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    pool_->addJob (new LambdaJob ("WmpClassicBrowse",
                                 [query, first, offset, forceRefresh, gen, alive, genPtr, reg, cache,
                                  cb = std::move (onDone), bgCb = std::move (onBackgroundUpdated)]
                                 (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     auto postResult = [alive, genPtr, gen] (MuseumPageResult r,
                                                                             std::function<void (MuseumPageResult)> fn)
                                     {
                                         if (! fn)
                                             return;
                                         juce::MessageManager::callAsync (
                                             [alive, genPtr, gen, r = std::move (r), fn = std::move (fn)]() mutable
                                             {
                                                 if (! alive->load (std::memory_order_acquire))
                                                     return;
                                                 if (genPtr->load (std::memory_order_acquire) != gen)
                                                     return;
                                                 fn (std::move (r));
                                             });
                                     };

                                     std::vector<MuseumSkinInfo> fullList;
                                     std::unordered_set<std::string> md5s;
                                     bool fromCache = false;
                                     juce::int64 savedAtMs = 0;
                                     MuseumPageResult res;
                                     const bool ok = loadWmpClassicCatalog (
                                         reg, cache, cancelled, fullList, md5s, res.error,
                                         forceRefresh, &fromCache, &savedAtMs);
                                     if (ok)
                                         res = filterAndSliceCatalog (fullList, query, first, offset);

                                     const juce::int64 nowMs = juce::Time::currentTimeMillis();
                                     const bool needsRevalidate = ok && fromCache
                                                               && isCatalogCacheExpired (savedAtMs, nowMs, kWmpCatalogCacheTtlMs);
                                     res.fromLocalCache       = fromCache;
                                     res.backgroundRefreshing = needsRevalidate;

                                     if (cancelled())
                                         return;

                                     postResult (std::move (res), std::move (cb));

                                     if (needsRevalidate && ! cancelled())
                                     {
                                         ScopedRevalidateGuard revalGuard (
                                             cache, &WinampSkinMuseumClient::SharedCatalogCache::wmpClassicRevalidating);
                                         if (revalGuard.acquired)
                                         {
                                             std::vector<MuseumSkinInfo> freshList;
                                             std::unordered_set<std::string> freshMd5s;
                                             juce::String revalErr;
                                             if (loadWmpClassicCatalog (reg, cache, cancelled, freshList, freshMd5s, revalErr, true)
                                                 && ! cancelled() && bgCb)
                                             {
                                                 MuseumPageResult freshRes = filterAndSliceCatalog (freshList, query, first, offset);
                                                 postResult (std::move (freshRes), std::move (bgCb));
                                             }
                                         }
                                     }
                                 }),
                  true);
}

void WinampSkinMuseumClient::fetchWmpArchivePageAsync (const juce::String& query, int first, int offset, bool forceRefresh,
                                                       std::function<void (MuseumPageResult)> onDone,
                                                       std::function<void (MuseumPageResult)> onBackgroundUpdated)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    auto cache  = catalogCache_;
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    pool_->addJob (new LambdaJob ("WmpArchiveMultiBrowse",
                                 [query, first, offset, forceRefresh, gen, alive, genPtr, reg, cache,
                                  cb = std::move (onDone), bgCb = std::move (onBackgroundUpdated)]
                                 (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     auto postResult = [alive, genPtr, gen] (MuseumPageResult r,
                                                                             std::function<void (MuseumPageResult)> fn)
                                     {
                                         if (! fn)
                                             return;
                                         juce::MessageManager::callAsync (
                                             [alive, genPtr, gen, r = std::move (r), fn = std::move (fn)]() mutable
                                             {
                                                 if (! alive->load (std::memory_order_acquire))
                                                     return;
                                                 if (genPtr->load (std::memory_order_acquire) != gen)
                                                     return;
                                                 fn (std::move (r));
                                             });
                                     };

                                     std::vector<MuseumSkinInfo> fullList;
                                     bool fromCache = false;
                                     juce::int64 savedAtMs = 0;
                                     MuseumPageResult res;
                                     const bool ok = loadWmpArchiveCatalog (
                                         reg, cache, cancelled, fullList, res.error,
                                         forceRefresh, &fromCache, &savedAtMs);
                                     if (ok)
                                         res = filterAndSliceCatalog (fullList, query, first, offset);

                                     const juce::int64 nowMs = juce::Time::currentTimeMillis();
                                     const bool needsRevalidate = ok && fromCache
                                                               && isCatalogCacheExpired (savedAtMs, nowMs, kWmpCatalogCacheTtlMs);
                                     res.fromLocalCache       = fromCache;
                                     res.backgroundRefreshing = needsRevalidate;

                                     if (cancelled())
                                         return;

                                     postResult (std::move (res), std::move (cb));

                                     if (needsRevalidate && ! cancelled())
                                     {
                                         ScopedRevalidateGuard revalGuard (
                                             cache, &WinampSkinMuseumClient::SharedCatalogCache::wmpArchiveRevalidating);
                                         if (revalGuard.acquired)
                                         {
                                             std::vector<MuseumSkinInfo> freshList;
                                             juce::String revalErr;
                                             if (loadWmpArchiveCatalog (reg, cache, cancelled, freshList, revalErr, true)
                                                 && ! cancelled() && bgCb)
                                             {
                                                 MuseumPageResult freshRes = filterAndSliceCatalog (freshList, query, first, offset);
                                                 postResult (std::move (freshRes), std::move (bgCb));
                                             }
                                         }
                                     }
                                 }),
                  true);
}

void WinampSkinMuseumClient::fetchPlingOssPageAsync (const juce::String& query, int first, int offset, bool forceRefresh,
                                                     std::function<void (MuseumPageResult)> onDone,
                                                     std::function<void (MuseumPageResult)> onBackgroundUpdated)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    auto cache  = catalogCache_;
    first  = juce::jlimit (1, 60, first);
    offset = juce::jmax (0, offset);

    pool_->addJob (new LambdaJob ("PlingOssBrowse",
                                 [query, first, offset, forceRefresh, gen, alive, genPtr, reg, cache,
                                  cb = std::move (onDone), bgCb = std::move (onBackgroundUpdated)]
                                 (const juce::ThreadPoolJob& job) mutable
                                 {
                                     auto cancelled = [&]() -> bool
                                     {
                                         return job.shouldExit()
                                             || ! alive->load (std::memory_order_acquire)
                                             || genPtr->load (std::memory_order_acquire) != gen;
                                     };

                                     auto postResult = [alive, genPtr, gen] (MuseumPageResult r,
                                                                             std::function<void (MuseumPageResult)> fn)
                                     {
                                         if (! fn)
                                             return;
                                         juce::MessageManager::callAsync (
                                             [alive, genPtr, gen, r = std::move (r), fn = std::move (fn)]() mutable
                                             {
                                                 if (! alive->load (std::memory_order_acquire))
                                                     return;
                                                 if (genPtr->load (std::memory_order_acquire) != gen)
                                                     return;
                                                 fn (std::move (r));
                                             });
                                     };

                                     std::vector<MuseumSkinInfo> fullList;
                                     bool fromCache = false;
                                     juce::int64 savedAtMs = 0;
                                     MuseumPageResult res;
                                     const bool ok = loadPlingOssCatalog (
                                         reg, cache, cancelled, fullList, res.error,
                                         forceRefresh, &fromCache, &savedAtMs);
                                     if (ok)
                                         res = filterAndSliceCatalog (fullList, query, first, offset);

                                     const juce::int64 nowMs = juce::Time::currentTimeMillis();
                                     // Pling JWT links expire ~48h: soft-revalidate silently if age > 6h (hard TTL 24h)
                                     const bool needsRevalidate = ok && fromCache
                                                               && (shouldRevalidateCatalogCache (savedAtMs, nowMs, kPlingCatalogSoftRevalidateMs)
                                                                   || isCatalogCacheExpired (savedAtMs, nowMs, kPlingCatalogCacheTtlMs));
                                     res.fromLocalCache       = fromCache;
                                     res.backgroundRefreshing = needsRevalidate;

                                     if (cancelled())
                                         return;

                                     postResult (std::move (res), std::move (cb));

                                     if (needsRevalidate && ! cancelled())
                                     {
                                         ScopedRevalidateGuard revalGuard (
                                             cache, &WinampSkinMuseumClient::SharedCatalogCache::plingRevalidating);
                                         if (revalGuard.acquired)
                                         {
                                             std::vector<MuseumSkinInfo> freshList;
                                             juce::String revalErr;
                                             if (loadPlingOssCatalog (reg, cache, cancelled, freshList, revalErr, true)
                                                 && ! cancelled() && bgCb)
                                             {
                                                 MuseumPageResult freshRes = filterAndSliceCatalog (freshList, query, first, offset);
                                                 postResult (std::move (freshRes), std::move (bgCb));
                                             }
                                         }
                                     }
                                 }),
                  true);
}

void WinampSkinMuseumClient::downloadSkinAsync (const MuseumSkinInfo& info,
                                                DownloadDoneCallback onDone,
                                                DownloadProgressCallback onProgress)
{
    if (info.localFile.existsAsFile())
    {
        if (onDone)
            onDone (true, info.localFile, {});
        return;
    }

    if (auto cached = findCachedSkinFile (info.md5); cached.existsAsFile())
    {
        if (onDone)
            onDone (true, cached, {});
        return;
    }

    const juce::String effectiveMd5 = info.md5.isNotEmpty()
                                          ? info.md5
                                          : makeDeterministicHexId32 (info.downloadUrl + "|" + info.filename);
    const std::string md5Key = effectiveMd5.toStdString();

    auto alive = alive_;
    auto reg   = downloadStreams_;
    auto dlReg = downloadRegistry_;

    std::shared_ptr<InFlightDownload> entry;
    {
        std::lock_guard<std::mutex> regLock (dlReg->mutex);
        auto it = dlReg->inFlight.find (md5Key);
        if (it != dlReg->inFlight.end() && it->second != nullptr
            && ! it->second->finished.load (std::memory_order_acquire))
        {
            // Deduplicate concurrent download for the same md5: attach callbacks to in-flight job!
            auto existing = it->second;
            {
                std::lock_guard<std::mutex> cbLock (existing->cbMutex);
                if (onDone)
                    existing->doneCallbacks.push_back (std::move (onDone));
                if (onProgress)
                    existing->progressCallbacks.push_back (onProgress);
            }
            if (onProgress)
            {
                const juce::int64 bytes = existing->bytesDownloaded.load (std::memory_order_acquire);
                const juce::int64 total = existing->totalBytes.load (std::memory_order_acquire);
                juce::MessageManager::callAsync ([alive, existing, bytes, total, pb = std::move (onProgress)]() mutable
                {
                    if (alive->load (std::memory_order_acquire)
                        && ! existing->finished.load (std::memory_order_acquire)
                        && pb)
                    {
                        pb (bytes, total);
                    }
                });
            }
            return;
        }

        entry = std::make_shared<InFlightDownload>();
        entry->info = info;
        if (entry->info.md5.isEmpty())
            entry->info.md5 = effectiveMd5;
        entry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);
        {
            std::lock_guard<std::mutex> cbLock (entry->cbMutex);
            if (onDone)
                entry->doneCallbacks.push_back (std::move (onDone));
            if (onProgress)
                entry->progressCallbacks.push_back (std::move (onProgress));
        }
        dlReg->inFlight[md5Key] = entry;
    }

    if (watchdog_ != nullptr)
        watchdog_->ensureStarted();

    auto finishEntry = [alive, dlReg, md5Key, entry] (bool ok, juce::File outFile, juce::String err)
    {
        if (entry->finished.exchange (true, std::memory_order_acq_rel))
            return;

        std::vector<DownloadDoneCallback> cbs;
        {
            std::lock_guard<std::mutex> regLock (dlReg->mutex);
            auto it = dlReg->inFlight.find (md5Key);
            if (it != dlReg->inFlight.end() && it->second.get() == entry.get())
                dlReg->inFlight.erase (it);

            std::lock_guard<std::mutex> cbLock (entry->cbMutex);
            cbs = std::move (entry->doneCallbacks);
            entry->progressCallbacks.clear();
        }

        if (! alive->load (std::memory_order_acquire) || cbs.empty())
            return;

        juce::MessageManager::callAsync ([alive, ok, outFile, err, cbs = std::move (cbs)]() mutable
        {
            if (! alive->load (std::memory_order_acquire))
                return;
            for (auto& cb : cbs)
                if (cb)
                    cb (ok, outFile, err);
        });
    };

    auto notifyProgress = [alive, entry] (juce::int64 bytes, juce::int64 total)
    {
        if (! alive->load (std::memory_order_acquire)
            || entry->finished.load (std::memory_order_acquire))
            return;

        std::vector<DownloadProgressCallback> pbs;
        {
            std::lock_guard<std::mutex> cbLock (entry->cbMutex);
            pbs = entry->progressCallbacks;
        }
        if (pbs.empty())
            return;

        juce::MessageManager::callAsync ([alive, entry, bytes, total, pbs = std::move (pbs)]() mutable
        {
            if (! alive->load (std::memory_order_acquire)
                || entry->finished.load (std::memory_order_acquire))
                return;
            for (auto& pb : pbs)
                if (pb)
                    pb (bytes, total);
        });
    };

    auto runFn = [info, effectiveMd5, alive, reg, cache = catalogCache_, entry, finishEntry, notifyProgress] (const juce::ThreadPoolJob& job) mutable
    {
        auto cancelled = [&]() -> bool
        {
            return job.shouldExit() || ! alive->load (std::memory_order_acquire);
        };

        if (cancelled())
        {
            finishEntry (false, {}, "Download cancelled");
            return;
        }

        if (auto cached = findCachedSkinFile (effectiveMd5); cached.existsAsFile())
        {
            finishEntry (true, cached, {});
            return;
        }

        const juce::File outFile = makeCacheFileForSkin (info, effectiveMd5);

        juce::String activeUrl = info.downloadUrl;
        juce::String err;
        int httpStatus = 0;
        bool ok = httpDownloadToFile (activeUrl, outFile, reg, entry, cancelled, notifyProgress, err, &httpStatus);

        // Pling OSS JWT links expire (~48h): on 401/403/410, refresh /ocs/v1/content/data/<id> ONCE and retry!
        if (! ok && ! cancelled()
            && info.source == SkinCatalogSource::plingOss
            && info.sourceItemId.isNotEmpty()
            && (httpStatus == 401 || httpStatus == 403 || httpStatus == 410))
        {
            Y2K_LOG ("[WinampMuseum] Pling JWT returned HTTP " + juce::String (httpStatus)
                     + " for id=" + info.sourceItemId + "; refreshing download URL once...");
            const auto freshUrl = refreshPlingDownloadUrlOnce (info.sourceItemId, reg, cache, cancelled);
            if (freshUrl.isNotEmpty() && ! cancelled())
            {
                err.clear();
                httpStatus = 0;
                ok = httpDownloadToFile (freshUrl, outFile, reg, entry, cancelled, notifyProgress, err, &httpStatus);
            }
        }

        if (! ok)
            finishEntry (false, {}, err.isNotEmpty() ? err : juce::String ("Download failed"));
        else
            finishEntry (true, outFile, {});
    };

    auto droppedFn = [finishEntry]() mutable
    {
        finishEntry (false, {}, "Download cancelled");
    };

    downloadPool_->addJob (new GuaranteedJob ("WinampDownloadSkin", std::move (runFn), std::move (droppedFn)), true);
}

void WinampSkinMuseumClient::fetchRandomWmpSkinAsync (std::function<void (bool ok,
                                                                          MuseumSkinInfo info,
                                                                          juce::File localSkin,
                                                                          juce::String error)> onDone)
{
    auto alive = alive_;
    auto reg   = downloadStreams_;
    auto dlReg = downloadRegistry_;
    auto cache = catalogCache_;
    if (watchdog_ != nullptr)
        watchdog_->ensureStarted();

    auto cbShared = std::make_shared<std::function<void (bool, MuseumSkinInfo, juce::File, juce::String)>> (std::move (onDone));
    auto delivered = std::make_shared<std::atomic<bool>> (false);

    auto finishRandom = [alive, cbShared, delivered] (bool ok, MuseumSkinInfo chosen, juce::File outFile, juce::String err)
    {
        if (delivered->exchange (true, std::memory_order_acq_rel))
            return;
        if (! alive->load (std::memory_order_acquire))
            return;
        juce::MessageManager::callAsync ([alive, ok, chosen = std::move (chosen), outFile, err, cbShared]() mutable
        {
            if (alive->load (std::memory_order_acquire) && cbShared != nullptr && *cbShared)
                (*cbShared) (ok, std::move (chosen), outFile, err);
        });
    };

    auto runFn = [alive, reg, dlReg, cache, finishRandom] (const juce::ThreadPoolJob& job) mutable
    {
        auto cancelled = [&]() -> bool
        {
            return job.shouldExit() || ! alive->load (std::memory_order_acquire);
        };

        std::vector<MuseumSkinInfo> list;
        std::unordered_set<std::string> md5s;
        juce::String err;
        loadWmpClassicCatalog (reg, cache, cancelled, list, md5s, err);

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        if (list.empty())
        {
            finishRandom (false, {}, {}, err.isNotEmpty() ? err : juce::String ("No WMP skin found"));
            return;
        }

        std::random_device rd;
        std::mt19937 rng (rd());
        std::uniform_int_distribution<size_t> pickDist (0, list.size() - 1);
        auto chosen = list[pickDist (rng)];

        juce::File outFile = chosen.localFile.existsAsFile() ? chosen.localFile : findCachedSkinFile (chosen.md5);
        bool ok = outFile.existsAsFile();
        if (! ok)
        {
            outFile = makeCacheFileForSkin (chosen, chosen.md5);
            auto anonEntry = std::make_shared<InFlightDownload>();
            anonEntry->info = chosen;
            anonEntry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);
            ScopedAnonymousEntry anonGuard (dlReg, anonEntry);
            ok = httpDownloadToFile (chosen.downloadUrl, outFile, reg, anonEntry, cancelled, {}, err);
        }

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        chosen.localFile = ok ? outFile : juce::File();
        finishRandom (ok, std::move (chosen), outFile, err);
    };

    auto droppedFn = [finishRandom]() mutable
    {
        finishRandom (false, {}, {}, "Download cancelled");
    };

    downloadPool_->addJob (new GuaranteedJob ("WmpRandomSkin", std::move (runFn), std::move (droppedFn)), true);
}

void WinampSkinMuseumClient::fetchRandomWmpArchiveSkinAsync (std::function<void (bool ok,
                                                                                 MuseumSkinInfo info,
                                                                                 juce::File localSkin,
                                                                                 juce::String error)> onDone)
{
    auto alive = alive_;
    auto reg   = downloadStreams_;
    auto dlReg = downloadRegistry_;
    auto cache = catalogCache_;
    if (watchdog_ != nullptr)
        watchdog_->ensureStarted();

    auto cbShared = std::make_shared<std::function<void (bool, MuseumSkinInfo, juce::File, juce::String)>> (std::move (onDone));
    auto delivered = std::make_shared<std::atomic<bool>> (false);

    auto finishRandom = [alive, cbShared, delivered] (bool ok, MuseumSkinInfo chosen, juce::File outFile, juce::String err)
    {
        if (delivered->exchange (true, std::memory_order_acq_rel))
            return;
        if (! alive->load (std::memory_order_acquire))
            return;
        juce::MessageManager::callAsync ([alive, ok, chosen = std::move (chosen), outFile, err, cbShared]() mutable
        {
            if (alive->load (std::memory_order_acquire) && cbShared != nullptr && *cbShared)
                (*cbShared) (ok, std::move (chosen), outFile, err);
        });
    };

    auto runFn = [alive, reg, dlReg, cache, finishRandom] (const juce::ThreadPoolJob& job) mutable
    {
        auto cancelled = [&]() -> bool
        {
            return job.shouldExit() || ! alive->load (std::memory_order_acquire);
        };

        std::vector<MuseumSkinInfo> list;
        juce::String err;
        loadWmpArchiveCatalog (reg, cache, cancelled, list, err);

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        if (list.empty())
        {
            finishRandom (false, {}, {}, err.isNotEmpty() ? err : juce::String ("No WMP skin found"));
            return;
        }

        std::random_device rd;
        std::mt19937 rng (rd());
        std::uniform_int_distribution<size_t> pickDist (0, list.size() - 1);
        auto chosen = list[pickDist (rng)];

        juce::File outFile = findCachedSkinFile (chosen.md5);
        bool ok = outFile.existsAsFile();
        if (! ok)
        {
            outFile = makeCacheFileForSkin (chosen, chosen.md5);
            auto anonEntry = std::make_shared<InFlightDownload>();
            anonEntry->info = chosen;
            anonEntry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);
            ScopedAnonymousEntry anonGuard (dlReg, anonEntry);
            ok = httpDownloadToFile (chosen.downloadUrl, outFile, reg, anonEntry, cancelled, {}, err);
        }

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        chosen.localFile = ok ? outFile : juce::File();
        finishRandom (ok, std::move (chosen), outFile, err);
    };

    auto droppedFn = [finishRandom]() mutable
    {
        finishRandom (false, {}, {}, "Download cancelled");
    };

    downloadPool_->addJob (new GuaranteedJob ("WmpArchiveRandomSkin", std::move (runFn), std::move (droppedFn)), true);
}

void WinampSkinMuseumClient::fetchRandomPlingSkinAsync (std::function<void (bool ok,
                                                                            MuseumSkinInfo info,
                                                                            juce::File localSkin,
                                                                            juce::String error)> onDone)
{
    auto alive = alive_;
    auto reg   = downloadStreams_;
    auto dlReg = downloadRegistry_;
    auto cache = catalogCache_;
    if (watchdog_ != nullptr)
        watchdog_->ensureStarted();

    auto cbShared = std::make_shared<std::function<void (bool, MuseumSkinInfo, juce::File, juce::String)>> (std::move (onDone));
    auto delivered = std::make_shared<std::atomic<bool>> (false);

    auto finishRandom = [alive, cbShared, delivered] (bool ok, MuseumSkinInfo chosen, juce::File outFile, juce::String err)
    {
        if (delivered->exchange (true, std::memory_order_acq_rel))
            return;
        if (! alive->load (std::memory_order_acquire))
            return;
        juce::MessageManager::callAsync ([alive, ok, chosen = std::move (chosen), outFile, err, cbShared]() mutable
        {
            if (alive->load (std::memory_order_acquire) && cbShared != nullptr && *cbShared)
                (*cbShared) (ok, std::move (chosen), outFile, err);
        });
    };

    auto runFn = [alive, reg, dlReg, cache, finishRandom] (const juce::ThreadPoolJob& job) mutable
    {
        auto cancelled = [&]() -> bool
        {
            return job.shouldExit() || ! alive->load (std::memory_order_acquire);
        };

        std::vector<MuseumSkinInfo> list;
        juce::String err;
        loadPlingOssCatalog (reg, cache, cancelled, list, err);

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        if (list.empty())
        {
            finishRandom (false, {}, {}, err.isNotEmpty() ? err : juce::String ("No skin found"));
            return;
        }

        std::random_device rd;
        std::mt19937 rng (rd());
        std::uniform_int_distribution<size_t> pickDist (0, list.size() - 1);
        auto chosen = list[pickDist (rng)];

        juce::File outFile = findCachedSkinFile (chosen.md5);
        bool ok = outFile.existsAsFile();
        if (! ok)
        {
            outFile = makeCacheFileForSkin (chosen, chosen.md5);
            auto anonEntry = std::make_shared<InFlightDownload>();
            anonEntry->info = chosen;
            anonEntry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);
            ScopedAnonymousEntry anonGuard (dlReg, anonEntry);

            int httpStatus = 0;
            ok = httpDownloadToFile (chosen.downloadUrl, outFile, reg, anonEntry, cancelled, {}, err, &httpStatus);
            if (! ok && ! cancelled() && chosen.sourceItemId.isNotEmpty()
                && (httpStatus == 401 || httpStatus == 403 || httpStatus == 410))
            {
                const auto freshUrl = refreshPlingDownloadUrlOnce (chosen.sourceItemId, reg, cache, cancelled);
                if (freshUrl.isNotEmpty() && ! cancelled())
                {
                    err.clear();
                    httpStatus = 0;
                    ok = httpDownloadToFile (freshUrl, outFile, reg, anonEntry, cancelled, {}, err, &httpStatus);
                }
            }
        }

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        chosen.localFile = ok ? outFile : juce::File();
        finishRandom (ok, std::move (chosen), outFile, err);
    };

    auto droppedFn = [finishRandom]() mutable
    {
        finishRandom (false, {}, {}, "Download cancelled");
    };

    downloadPool_->addJob (new GuaranteedJob ("PlingRandomSkin", std::move (runFn), std::move (droppedFn)), true);
}

void WinampSkinMuseumClient::fetchRandomSkinAsync (bool shapedOnly,
                                                   std::function<void (bool ok,
                                                                       MuseumSkinInfo info,
                                                                       juce::File localWsz,
                                                                       juce::String error)> onDone)
{
    auto alive = alive_;
    auto reg   = downloadStreams_;
    auto dlReg = downloadRegistry_;
    if (watchdog_ != nullptr)
        watchdog_->ensureStarted();

    auto cbShared = std::make_shared<std::function<void (bool, MuseumSkinInfo, juce::File, juce::String)>> (std::move (onDone));
    auto delivered = std::make_shared<std::atomic<bool>> (false);

    auto finishRandom = [alive, cbShared, delivered] (bool ok, MuseumSkinInfo chosen, juce::File outFile, juce::String err)
    {
        if (delivered->exchange (true, std::memory_order_acq_rel))
            return;
        if (! alive->load (std::memory_order_acquire))
            return;
        juce::MessageManager::callAsync ([alive, ok, chosen = std::move (chosen), outFile, err, cbShared]() mutable
        {
            if (alive->load (std::memory_order_acquire) && cbShared != nullptr && *cbShared)
                (*cbShared) (ok, std::move (chosen), outFile, err);
        });
    };

    auto runFn = [shapedOnly, alive, reg, dlReg, finishRandom] (const juce::ThreadPoolJob& job) mutable
    {
        auto cancelled = [&]() -> bool
        {
            return job.shouldExit() || ! alive->load (std::memory_order_acquire);
        };

        std::random_device rd;
        std::mt19937 rng (rd());
        std::uniform_int_distribution<int> dist (0, shapedOnly ? 2400 : 15000);
        const int offset = dist (rng);

        juce::String resp, err;
        const auto body = shapedOnly
                              ? buildMuseumSearchGraphqlBody (buildWebampShapedQuery ({}), 12, offset)
                              : buildMuseumBrowseGraphqlBody (12, offset);
        MuseumPageResult page;
        if (httpGraphqlQuery (kGraphqlEndpoint, body, reg, cancelled, resp, err))
            page = parseMuseumGraphqlResponse (resp, shapedOnly);
        else
            page.error = err;

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        if (! page.ok || page.skins.empty())
        {
            finishRandom (false, {}, {}, page.error.isNotEmpty() ? page.error : juce::String ("No skin found"));
            return;
        }

        std::uniform_int_distribution<size_t> pickDist (0, page.skins.size() - 1);
        auto chosen = page.skins[pickDist (rng)];
        if (shapedOnly)
            chosen.isShapedConfirmed = true;

        juce::File outFile = findCachedSkinFile (chosen.md5);
        bool ok = outFile.existsAsFile();
        if (! ok)
        {
            outFile = makeCacheFileForSkin (chosen, chosen.md5);
            auto anonEntry = std::make_shared<InFlightDownload>();
            anonEntry->info = chosen;
            anonEntry->lastActivityMs.store (juce::Time::currentTimeMillis(), std::memory_order_release);
            ScopedAnonymousEntry anonGuard (dlReg, anonEntry);
            ok = httpDownloadToFile (chosen.downloadUrl, outFile, reg, anonEntry, cancelled, {}, err);
        }

        if (cancelled())
        {
            finishRandom (false, {}, {}, "Download cancelled");
            return;
        }

        chosen.localFile = ok ? outFile : juce::File();
        finishRandom (ok, std::move (chosen), outFile, err);
    };

    auto droppedFn = [finishRandom]() mutable
    {
        finishRandom (false, {}, {}, "Download cancelled");
    };

    downloadPool_->addJob (new GuaranteedJob ("WinampRandomSkin", std::move (runFn), std::move (droppedFn)), true);
}

void WinampSkinMuseumClient::fetchThumbnailAsync (const MuseumSkinInfo& info,
                                                  std::function<void (juce::String md5, juce::Image img)> onDone)
{
    const int gen = generation_->load (std::memory_order_acquire);
    auto alive  = alive_;
    auto genPtr = generation_;
    auto reg    = activeStreams_;
    auto cache  = catalogCache_;

    thumbPool_->addJob (new LambdaJob ("WinampThumbFetch",
                                      [info, gen, alive, genPtr, reg, cache, cb = std::move (onDone)] (const juce::ThreadPoolJob& job) mutable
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
                                          const std::string md5Key = info.md5.toStdString();
                                          juce::Image img;

                                          auto savePngToCache = [&thumbFile] (const juce::Image& imageToSave)
                                          {
                                              if (! imageToSave.isValid())
                                                  return;
                                              juce::PNGImageFormat png;
                                              juce::MemoryOutputStream mos;
                                              if (png.writeImageToStream (imageToSave, mos) && mos.getDataSize() > 8)
                                                  thumbFile.replaceWithData (mos.getData(), mos.getDataSize());
                                          };

                                          if (thumbFile.existsAsFile())
                                          {
                                              juce::MemoryBlock mb;
                                              if (thumbFile.loadFileAsData (mb) && mb.getSize() > 8)
                                                  img = decodeThumbnailImageFast (mb.getData(), mb.getSize());
                                          }

                                          if (! img.isValid() && info.localFile.existsAsFile())
                                          {
                                              if (isWmpInfo (info) || WmpSkin::isWmpSkinArchive (info.localFile))
                                              {
                                                  auto raw = WmpSkin::extractPreviewImage (info.localFile);
                                                  if (raw.isValid())
                                                  {
                                                      img = scaleThumbnailSoftware (raw, 240, 160);
                                                      savePngToCache (img);
                                                  }
                                              }
                                              else
                                              {
                                                  auto rawMain = WinampSkin::extractMainBitmapOnly (info.localFile);
                                                  if (rawMain.isValid())
                                                  {
                                                      img = scaleThumbnailSoftware (rawMain, 240, 160);
                                                      savePngToCache (img);
                                                  }
                                              }
                                          }

                                          bool previouslyFailed = false;
                                          if (! img.isValid() && cache != nullptr)
                                          {
                                              std::lock_guard<std::mutex> lk (cache->mutex);
                                              previouslyFailed = (cache->failedThumbMd5s.find (md5Key) != cache->failedThumbMd5s.end());
                                          }

                                          if (! img.isValid() && ! previouslyFailed)
                                          {
                                              if (info.screenshotUrl.isNotEmpty())
                                              {
                                                  auto tryWebThumb = [&] (const juce::String& url) -> bool
                                                  {
                                                      if (url.isEmpty() || cancelled())
                                                          return false;
                                                      juce::MemoryBlock mb;
                                                      juce::String err;
                                                      if (httpGetBytes (url, reg, cancelled, mb, err, 9000) && mb.getSize() > 8)
                                                      {
                                                          auto decoded = decodeThumbnailImageFast (mb.getData(), mb.getSize());
                                                          if (decoded.isValid())
                                                          {
                                                              img = scaleThumbnailSoftware (decoded, 240, 160);
                                                              savePngToCache (img);
                                                              return true;
                                                          }
                                                      }
                                                      return false;
                                                  };

                                                  if (! tryWebThumb (info.screenshotUrl) && info.screenshotFallbackUrl.isNotEmpty())
                                                      tryWebThumb (info.screenshotFallbackUrl);
                                              }
                                              else if (info.remoteRangeThumb && info.downloadUrl.isNotEmpty())
                                              {
                                                  img = extractRemoteWmzThumbViaRange (info, reg, cancelled);
                                                  if (img.isValid())
                                                      savePngToCache (img);
                                              }
                                          }

                                          if (cancelled())
                                              return;

                                          if (cache != nullptr)
                                          {
                                              std::lock_guard<std::mutex> lk (cache->mutex);
                                              if (img.isValid())
                                                  cache->failedThumbMd5s.erase (md5Key);
                                              else
                                                  cache->failedThumbMd5s.insert (md5Key);
                                          }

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
