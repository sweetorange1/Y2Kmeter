#include "source/ui/modules/winamp/WinampRadioStream.h"
#include "source/Y2KLogging.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>

namespace y2k::winamp
{

namespace
{
    // Deep anti-stutter caching buffers for cross-border / high-jitter internet radio:
    // - 1 MB compressed byte ring (~65 seconds of 128 kbps MP3)
    // - 20 seconds decoded stereo float PCM FIFO @ 48 kHz (~7.6 MB total)
    constexpr size_t kByteRingCapacity  = 1024u * 1024u;
    constexpr int    kPcmFifoCapacity   = 960000; // 20 sec @ 48 kHz stereo
    constexpr float  kMinBufferSec      = 1.0f;
    constexpr float  kMaxBufferSec      = 15.0f;
    constexpr int    kMaxAutoReconnects = 2;

    juce::String stripUtf8Bom (juce::String s)
    {
        if (s.isNotEmpty() && s[0] == (juce::juce_wchar) 0xFEFF)
            return s.substring (1);
        return s;
    }

    juce::String findHeaderCaseInsensitive (const juce::StringPairArray& headers,
                                            const juce::String& wantedKey)
    {
        const auto& keys = headers.getAllKeys();
        const auto& vals = headers.getAllValues();
        for (int i = 0; i < keys.size(); ++i)
        {
            if (keys[i].trim().equalsIgnoreCase (wantedKey))
                return vals[i].trim();
        }
        return {};
    }

    juce::String decodeIcyString (const uint8_t* data, size_t len)
    {
        while (len > 0 && data[len - 1] == 0)
            --len;
        if (len == 0)
            return {};

        const char* p = reinterpret_cast<const char*> (data);
        if (juce::CharPointer_UTF8::isValidString (p, (int) len))
            return juce::String (juce::CharPointer_UTF8 (p), juce::CharPointer_UTF8 (p + len));

        return juce::String::createStringFromData (data, (int) len);
    }

    juce::String resolveLocalPath (juce::String line, const juce::File& baseDir)
    {
        if (line.startsWithIgnoreCase ("file:///"))
            line = juce::URL::removeEscapeChars (line.substring (8));
        else if (line.startsWithIgnoreCase ("file://"))
            line = juce::URL::removeEscapeChars (line.substring (7));

        const juce::File resolved = juce::File::isAbsolutePath (line)
                                        ? juce::File (line)
                                        : baseDir.getChildFile (line);
        return resolved.getFullPathName();
    }

    // Bounded blocking byte ring buffer connecting NetworkThread -> DecodeThread
    // with lock-free atomic buffered-byte readout for live UI cache telemetry.
    class ByteRingBuffer
    {
    public:
        explicit ByteRingBuffer (size_t cap = kByteRingCapacity)
            : buf_ (cap)
        {
        }

        void push (const uint8_t* data, size_t len, const std::atomic<bool>& cancelled)
        {
            size_t offset = 0;
            while (offset < len && ! cancelled.load (std::memory_order_relaxed))
            {
                std::unique_lock<std::mutex> lk (mutex_);
                cvSpace_.wait_for (lk, std::chrono::milliseconds (50), [&]
                {
                    return aborted_ || cancelled.load (std::memory_order_relaxed) || count_ < buf_.size();
                });

                if (aborted_ || cancelled.load (std::memory_order_relaxed))
                    return;

                const size_t avail = buf_.size() - count_;
                if (avail == 0)
                    continue;

                const size_t n = std::min (avail, len - offset);
                const size_t first = std::min (n, buf_.size() - writePos_);
                std::memcpy (buf_.data() + writePos_, data + offset, first);
                if (n > first)
                    std::memcpy (buf_.data(), data + offset + first, n - first);

                writePos_ = (writePos_ + n) % buf_.size();
                count_ += n;
                countAtomic_.store (count_, std::memory_order_relaxed);
                offset += n;
                cvData_.notify_all();
            }
        }

        // Wait until at least minBytes are buffered (or eof/aborted)
        bool waitForInitialBytes (size_t minBytes, const std::atomic<bool>& cancelled)
        {
            std::unique_lock<std::mutex> lk (mutex_);
            cvData_.wait (lk, [&]
            {
                return aborted_ || eof_ || cancelled.load (std::memory_order_relaxed) || count_ >= minBytes;
            });
            return ! aborted_ && ! cancelled.load (std::memory_order_relaxed) && count_ > 0;
        }

        size_t pop (uint8_t* dest, size_t maxBytes, const std::atomic<bool>& cancelled)
        {
            if (maxBytes == 0)
                return 0;

            std::unique_lock<std::mutex> lk (mutex_);
            cvData_.wait (lk, [&]
            {
                return aborted_ || eof_ || cancelled.load (std::memory_order_relaxed) || count_ > 0;
            });

            if (aborted_ || cancelled.load (std::memory_order_relaxed) || count_ == 0)
                return 0;

            const size_t n = std::min (maxBytes, count_);
            const size_t first = std::min (n, buf_.size() - readPos_);
            std::memcpy (dest, buf_.data() + readPos_, first);
            if (n > first)
                std::memcpy (dest + first, buf_.data(), n - first);

            readPos_ = (readPos_ + n) % buf_.size();
            count_ -= n;
            countAtomic_.store (count_, std::memory_order_relaxed);
            if (eof_ && count_ == 0)
                finishedAtomic_.store (true, std::memory_order_release);
            cvSpace_.notify_all();
            return n;
        }

        void markEof()
        {
            std::lock_guard<std::mutex> lk (mutex_);
            eof_ = true;
            if (count_ == 0)
                finishedAtomic_.store (true, std::memory_order_release);
            cvData_.notify_all();
            cvSpace_.notify_all();
        }

        void abort()
        {
            std::lock_guard<std::mutex> lk (mutex_);
            aborted_ = true;
            finishedAtomic_.store (true, std::memory_order_release);
            cvData_.notify_all();
            cvSpace_.notify_all();
        }

        bool isFinishedAndEmpty() const
        {
            std::lock_guard<std::mutex> lk (mutex_);
            return aborted_ || (eof_ && count_ == 0);
        }

        bool isFinishedAndEmptyLockFree() const noexcept
        {
            return finishedAtomic_.load (std::memory_order_acquire);
        }

        size_t getBufferedBytesApprox() const noexcept
        {
            return countAtomic_.load (std::memory_order_relaxed);
        }

    private:
        mutable std::mutex      mutex_;
        std::condition_variable cvData_;
        std::condition_variable cvSpace_;
        std::vector<uint8_t>    buf_;
        size_t                  readPos_  = 0;
        size_t                  writePos_ = 0;
        size_t                  count_    = 0;
        std::atomic<size_t>     countAtomic_ { 0 };
        std::atomic<bool>       finishedAtomic_ { false };
        bool                    eof_      = false;
        bool                    aborted_  = false;
    };

    // Streaming juce::InputStream adapter over ByteRingBuffer:
    // - Maintains a rolling 64 KB lookback window so MP3Stream's skipID3(), readVBRHeader(),
    //   and scanForNextFrameHeader() backward seeks work seamlessly forever in bounded RAM.
    // - Always fills requested maxBytesToRead unless cancelled or true EOF.
    // - Reports a large virtual total length for MP3AudioFormat so findLength() > 0.
    class LiveRadioInputStream final : public juce::InputStream
    {
    public:
        static constexpr size_t kWindowSize = 65536u;

        LiveRadioInputStream (ByteRingBuffer& ring,
                              const std::atomic<bool>& cancelled,
                              bool reportInfiniteLength)
            : ring_ (ring),
              cancelled_ (cancelled),
              reportInfiniteLength_ (reportInfiniteLength),
              window_ (kWindowSize, 0)
        {
        }

        juce::int64 getTotalLength() override
        {
            return reportInfiniteLength_ ? (juce::int64 (200) * 1024 * 1024 * 1024) : -1;
        }

        bool isExhausted() override
        {
            if (cancelled_.load (std::memory_order_relaxed))
                return true;
            if (pos_ < windowEnd_)
                return false;
            return ring_.isFinishedAndEmpty();
        }

        juce::int64 getPosition() override
        {
            return pos_;
        }

        bool setPosition (juce::int64 newPosition) override
        {
            if (newPosition == pos_)
                return true;
            if (newPosition >= windowStart_ && newPosition <= windowEnd_)
            {
                pos_ = newPosition;
                return true;
            }
            return false;
        }

        int read (void* destBuffer, int maxBytesToRead) override
        {
            if (destBuffer == nullptr || maxBytesToRead <= 0)
                return 0;

            auto* dst = static_cast<uint8_t*> (destBuffer);
            int totalCopied = 0;

            while (totalCopied < maxBytesToRead)
            {
                if (pos_ < windowEnd_)
                {
                    const juce::int64 avail = windowEnd_ - pos_;
                    const int n = (int) std::min ((juce::int64) (maxBytesToRead - totalCopied), avail);
                    const size_t ringOff = (size_t) (pos_ % (juce::int64) kWindowSize);
                    const size_t first   = std::min ((size_t) n, kWindowSize - ringOff);
                    std::memcpy (dst + totalCopied, window_.data() + ringOff, first);
                    if ((size_t) n > first)
                        std::memcpy (dst + totalCopied + first, window_.data(), (size_t) n - first);

                    pos_        += n;
                    totalCopied += n;
                    continue;
                }

                const size_t want = std::min ((size_t) (maxBytesToRead - totalCopied), (size_t) 8192u);
                const size_t got  = ring_.pop (dst + totalCopied, want, cancelled_);
                if (got == 0)
                    break;

                const size_t writeOff = (size_t) (windowEnd_ % (juce::int64) kWindowSize);
                const size_t first    = std::min (got, kWindowSize - writeOff);
                std::memcpy (window_.data() + writeOff, dst + totalCopied, first);
                if (got > first)
                    std::memcpy (window_.data(), dst + totalCopied + first, got - first);

                windowEnd_ += (juce::int64) got;
                if (windowEnd_ - windowStart_ > (juce::int64) kWindowSize)
                    windowStart_ = windowEnd_ - (juce::int64) kWindowSize;

                pos_         = windowEnd_;
                totalCopied += (int) got;
            }

            return totalCopied;
        }

    private:
        ByteRingBuffer&          ring_;
        const std::atomic<bool>& cancelled_;
        bool                     reportInfiniteLength_ = true;
        std::vector<uint8_t>     window_;
        juce::int64              windowStart_ = 0;
        juce::int64              windowEnd_   = 0;
        juce::int64              pos_         = 0;
    };
} // namespace

// ============================================================================
// Pure URL / ICY / Playlist / Telemetry Helpers
// ============================================================================
bool isHttpStreamUrl (const juce::String& text) noexcept
{
    const auto trimmed = text.trim();
    return trimmed.startsWithIgnoreCase ("http://")
        || trimmed.startsWithIgnoreCase ("https://");
}

juce::String parseIcyStreamTitle (const juce::String& metaBlock)
{
    if (metaBlock.isEmpty())
        return {};

    const auto lower = metaBlock.toLowerCase();
    const int keyIdx = lower.indexOf ("streamtitle='");
    if (keyIdx < 0)
        return {};

    const int valStart = keyIdx + 13; // length of "streamtitle='"
    int valEnd = metaBlock.indexOf (valStart, "';");
    if (valEnd < 0)
        valEnd = metaBlock.lastIndexOfChar ('\'');
    if (valEnd <= valStart)
        return {};

    return metaBlock.substring (valStart, valEnd).trim();
}

std::vector<PlaylistUrlEntry> parseM3uPlaylistEntries (const juce::String& text,
                                                       const juce::File& baseDir)
{
    std::vector<PlaylistUrlEntry> result;
    juce::StringArray lines;
    lines.addLines (stripUtf8Bom (text));

    juce::String pendingTitle;
    int pendingLen = -1;

    for (auto line : lines)
    {
        line = line.trim();
        if (line.isEmpty())
            continue;

        if (line.startsWithChar ('#'))
        {
            if (line.startsWithIgnoreCase ("#EXTINF:"))
            {
                const auto body = line.substring (8);
                const int comma = body.indexOfChar (',');
                if (comma >= 0)
                {
                    pendingLen   = body.substring (0, comma).trim().getIntValue();
                    pendingTitle = body.substring (comma + 1).trim();
                }
                else
                {
                    pendingLen   = body.trim().getIntValue();
                    pendingTitle.clear();
                }
            }
            continue;
        }

        PlaylistUrlEntry entry;
        entry.title     = pendingTitle;
        entry.lengthSec = pendingLen;
        pendingTitle.clear();
        pendingLen = -1;

        if (isHttpStreamUrl (line))
        {
            entry.target   = line;
            entry.isStream = true;
        }
        else
        {
            entry.target   = resolveLocalPath (line, baseDir);
            entry.isStream = false;
        }
        result.push_back (std::move (entry));
    }
    return result;
}

std::vector<PlaylistUrlEntry> parsePlsPlaylistEntries (const juce::String& text,
                                                       const juce::File& baseDir)
{
    std::map<int, PlaylistUrlEntry> indexed;
    juce::StringArray lines;
    lines.addLines (stripUtf8Bom (text));

    for (auto line : lines)
    {
        line = line.trim();
        if (line.isEmpty() || line.startsWithChar ('#') || line.startsWithChar (';') || line.startsWithChar ('['))
            continue;

        const int eqPos = line.indexOfChar ('=');
        if (eqPos <= 0)
            continue;

        const auto key = line.substring (0, eqPos).trim();
        const auto val = line.substring (eqPos + 1).trim();
        if (val.isEmpty())
            continue;

        auto extractIndex = [] (const juce::String& k, const char* prefix) -> int
        {
            if (! k.startsWithIgnoreCase (prefix))
                return -1;
            const auto suffix = k.substring ((int) std::strlen (prefix));
            if (suffix.isEmpty() || ! suffix.containsOnly ("0123456789"))
                return -1;
            return suffix.getIntValue();
        };

        if (const int idx = extractIndex (key, "File"); idx > 0)
        {
            auto& entry = indexed[idx];
            if (isHttpStreamUrl (val))
            {
                entry.target   = val;
                entry.isStream = true;
            }
            else
            {
                entry.target   = resolveLocalPath (val, baseDir);
                entry.isStream = false;
            }
        }
        else if (const int idxT = extractIndex (key, "Title"); idxT > 0)
        {
            indexed[idxT].title = val;
        }
        else if (const int idxL = extractIndex (key, "Length"); idxL > 0)
        {
            indexed[idxL].lengthSec = val.getIntValue();
        }
    }

    std::vector<PlaylistUrlEntry> result;
    result.reserve (indexed.size());
    for (auto& kv : indexed)
    {
        if (kv.second.target.isNotEmpty())
            result.push_back (std::move (kv.second));
    }
    return result;
}

float computeSmoothedDownloadSpeedKBps (float prevKBps, uint64_t deltaBytes, double deltaSec) noexcept
{
    if (deltaSec <= 0.001 || ! std::isfinite (deltaSec))
        return juce::jmax (0.0f, prevKBps);

    const float instantKBps = (float) ((double) deltaBytes / (1024.0 * deltaSec));
    if (prevKBps <= 0.01f)
        return juce::jmax (0.0f, instantKBps);

    // Responsive exponential moving average (time constant ~0.65s)
    const float alpha = juce::jlimit (0.12f, 0.70f, (float) (deltaSec / (0.65 + deltaSec)));
    return juce::jmax (0.0f, prevKBps + alpha * (instantKBps - prevKBps));
}

float computeRadioBufferSeconds (int pcmReadyFrames,
                                 int sampleRateHz,
                                 size_t compressedBytes,
                                 int bitrateKbps) noexcept
{
    const float sr = (float) juce::jmax (8000, sampleRateHz);
    const float pcmSec = (float) juce::jmax (0, pcmReadyFrames) / sr;

    // Conservative fallback bitrate (128 kbps = 16 KB/s) when icy-br is absent
    const float effectiveKbps = (bitrateKbps >= 24 && bitrateKbps <= 1500) ? (float) bitrateKbps : 128.0f;
    const float bytesPerSec   = (effectiveKbps * 1000.0f) / 8.0f;
    const float compSec       = (bytesPerSec > 100.0f) ? ((float) compressedBytes / bytesPerSec) : 0.0f;

    return juce::jmax (0.0f, pcmSec + compSec);
}

// ============================================================================
// StreamSession (per-stream network + decoder state with deep cache & telemetry)
// ============================================================================
struct WinampRadioStreamSource::StreamSession : public std::enable_shared_from_this<StreamSession>
{
    StreamSession (const juce::String& url,
                   float initialTargetBufferSec,
                   std::shared_ptr<std::atomic<bool>> ownerAlive,
                   std::function<void()> onMetaCb)
        : initialUrl (url),
          ownerAliveFlag (std::move (ownerAlive)),
          onMetaCallback (std::move (onMetaCb)),
          targetBufferSec (juce::jlimit (kMinBufferSec, kMaxBufferSec, initialTargetBufferSec)),
          pcmL ((size_t) kPcmFifoCapacity, 0.0f),
          pcmR ((size_t) kPcmFifoCapacity, 0.0f)
    {
    }

    void cancelNow()
    {
        cancelled.store (true, std::memory_order_release);
        byteRing.abort();
    }

    void cancelWebAndJoin()
    {
        cancelled.store (true, std::memory_order_release);
        byteRing.abort();
        {
            std::shared_ptr<juce::WebInputStream> ws;
            {
                std::lock_guard<std::mutex> lk (webMutex);
                ws = activeWebStream;
            }
            if (ws != nullptr)
                ws->cancel();
        }
        if (netThread.joinable())
            netThread.join();
        if (decThread.joinable())
            decThread.join();
    }

    void notifyMetadataAsync()
    {
        if (cancelled.load (std::memory_order_relaxed))
            return;
        auto alive = ownerAliveFlag;
        auto cb    = onMetaCallback;
        if (! cb)
            return;
        juce::MessageManager::callAsync ([alive, cb]
        {
            if (alive != nullptr && alive->load (std::memory_order_acquire))
                cb();
        });
    }

    void setStatus (RadioStreamStatus st, const juce::String& err = {})
    {
        status.store ((int) st, std::memory_order_release);
        if (err.isNotEmpty())
        {
            const juce::SpinLock::ScopedLockType sl (metaLock);
            errorMessage = err;
        }
        notifyMetadataAsync();
    }

    void startThreads()
    {
        auto self = shared_from_this();
        netThread = std::thread ([self] { self->runNetworkLoop(); });
        decThread = std::thread ([self] { self->runDecodeLoop(); });
    }

    std::shared_ptr<juce::WebInputStream> openStreamWithFallback (const juce::String& targetUrl,
                                                                  juce::String& outContentType,
                                                                  int& outMetaInt)
    {
        juce::StringArray candidates;
        candidates.add (targetUrl);
        if (targetUrl.startsWithIgnoreCase ("https://"))
            candidates.add ("http://" + targetUrl.substring (8));

        for (const auto& candUrl : candidates)
        {
            if (cancelled.load (std::memory_order_relaxed))
                return nullptr;

            auto web = std::make_shared<juce::WebInputStream> (juce::URL (candUrl), false);
            web->withExtraHeaders ("Icy-MetaData: 1\r\nUser-Agent: Y2Kmeter-Winamp/3.5\r\nAccept: */*\r\n");
            web->withConnectionTimeout (10000);
            web->withNumRedirectsToFollow (5);

            {
                std::lock_guard<std::mutex> lk (webMutex);
                activeWebStream = web;
            }

            if (cancelled.load (std::memory_order_relaxed))
                return nullptr;

            const bool ok = web->connect (nullptr);
            if (cancelled.load (std::memory_order_relaxed))
                return nullptr;

            const int code = web->getStatusCode();
            if (! ok || (code >= 400))
            {
                Y2K_LOG ("[WinampRadio] connect failed (" + juce::String (code) + "): " + candUrl);
                continue;
            }

            const auto hdrs = web->getResponseHeaders();
            outContentType = findHeaderCaseInsensitive (hdrs, "content-type");
            const auto metaIntStr = findHeaderCaseInsensitive (hdrs, "icy-metaint");
            outMetaInt = metaIntStr.isNotEmpty() ? juce::jmax (0, metaIntStr.getIntValue()) : 0;

            const auto icyName = findHeaderCaseInsensitive (hdrs, "icy-name");
            const auto icyBr   = findHeaderCaseInsensitive (hdrs, "icy-br");
            {
                const juce::SpinLock::ScopedLockType sl (metaLock);
                if (icyName.isNotEmpty())
                    stationName = icyName;
            }
            if (icyBr.isNotEmpty())
                bitrateKbps.store (juce::jlimit (16, 2000, icyBr.getIntValue()), std::memory_order_relaxed);

            return web;
        }
        return nullptr;
    }

    void runNetworkLoop()
    {
        juce::String currentUrl = initialUrl;
        std::shared_ptr<juce::WebInputStream> web;
        juce::String contentType;
        int icyMetaInt = 0;

        // Follow up to 2 nested remote playlist hops (.pls / .m3u)
        for (int hop = 0; hop < 3 && ! cancelled.load (std::memory_order_relaxed); ++hop)
        {
            contentType.clear();
            icyMetaInt = 0;
            web = openStreamWithFallback (currentUrl, contentType, icyMetaInt);
            if (web == nullptr || cancelled.load (std::memory_order_relaxed))
                break;

            const bool looksLikePlaylist =
                contentType.containsIgnoreCase ("scpls")
                || contentType.containsIgnoreCase ("mpegurl")
                || contentType.containsIgnoreCase ("text/plain")
                || currentUrl.endsWithIgnoreCase (".pls")
                || currentUrl.endsWithIgnoreCase (".m3u")
                || currentUrl.endsWithIgnoreCase (".m3u8");

            if (looksLikePlaylist && icyMetaInt == 0)
            {
                juce::MemoryBlock mb;
                uint8_t tmp[4096];
                while (mb.getSize() < 65536 && ! cancelled.load (std::memory_order_relaxed))
                {
                    const int n = web->read (tmp, (int) sizeof (tmp));
                    if (n <= 0)
                        break;
                    mb.append (tmp, (size_t) n);
                }
                const auto body = juce::String::createStringFromData (mb.getData(), (int) mb.getSize());
                std::vector<PlaylistUrlEntry> entries;
                if (body.containsIgnoreCase ("[playlist]"))
                    entries = parsePlsPlaylistEntries (body, juce::File());
                else
                    entries = parseM3uPlaylistEntries (body, juce::File());

                juce::String nextUrl;
                for (const auto& e : entries)
                {
                    if (e.isStream && isHttpStreamUrl (e.target))
                    {
                        nextUrl = e.target;
                        if (e.title.isNotEmpty())
                        {
                            const juce::SpinLock::ScopedLockType sl (metaLock);
                            if (stationName.isEmpty())
                                stationName = e.title;
                        }
                        break;
                    }
                }
                if (nextUrl.isNotEmpty() && nextUrl != currentUrl)
                {
                    currentUrl = nextUrl;
                    web.reset();
                    continue;
                }
                if (mb.getSize() > 0)
                {
                    totalBytesRead.fetch_add ((uint64_t) mb.getSize(), std::memory_order_relaxed);
                    byteRing.push (static_cast<const uint8_t*> (mb.getData()), mb.getSize(), cancelled);
                }
            }
            break;
        }

        if (cancelled.load (std::memory_order_relaxed))
        {
            byteRing.abort();
            return;
        }

        if (web == nullptr)
        {
            setStatus (RadioStreamStatus::error, "Unable to connect to radio stream");
            byteRing.markEof();
            return;
        }

        if (contentType.containsIgnoreCase ("aac") && ! contentType.containsIgnoreCase ("mpeg"))
        {
            setStatus (RadioStreamStatus::error, "AAC radio stream unsupported (use MP3 / OGG)");
            byteRing.markEof();
            return;
        }

        {
            const juce::SpinLock::ScopedLockType sl (metaLock);
            detectedContentType = contentType;
        }
        setStatus (RadioStreamStatus::buffering);

        // Stream reading loop with ICY metadata stripping, live download-speed telemetry,
        // and automatic transient reconnect (up to kMaxAutoReconnects times).
        int reconnectAttempts = 0;
        double speedWindowStartSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        uint64_t speedWindowBytes  = 0;

        while (! cancelled.load (std::memory_order_relaxed))
        {
            enum class IcyPhase { audio, metaLen, metaBody };
            IcyPhase phase = IcyPhase::audio;
            int bytesUntilMeta = icyMetaInt;
            int metaRemaining  = 0;
            std::vector<uint8_t> metaBuf;
            metaBuf.reserve (4096);

            uint8_t chunk[16384];
            bool readAnyInConnection = false;

            while (! cancelled.load (std::memory_order_relaxed))
            {
                const int got = web->read (chunk, (int) sizeof (chunk));
                if (got <= 0)
                    break;

                readAnyInConnection = true;
                totalBytesRead.fetch_add ((uint64_t) got, std::memory_order_relaxed);

                const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
                lastDataArrivalMs.store (juce::Time::currentTimeMillis(), std::memory_order_relaxed);
                speedWindowBytes += (uint64_t) got;
                const double elapsed = nowSec - speedWindowStartSec;
                if (elapsed >= 0.25)
                {
                    const float prev = downloadSpeedKBps.load (std::memory_order_relaxed);
                    const float next = computeSmoothedDownloadSpeedKBps (prev, speedWindowBytes, elapsed);
                    downloadSpeedKBps.store (next, std::memory_order_relaxed);
                    speedWindowBytes    = 0;
                    speedWindowStartSec = nowSec;
                }

                if (icyMetaInt <= 0)
                {
                    byteRing.push (chunk, (size_t) got, cancelled);
                    continue;
                }

                int pos = 0;
                while (pos < got && ! cancelled.load (std::memory_order_relaxed))
                {
                    if (phase == IcyPhase::audio)
                    {
                        const int take = std::min (got - pos, bytesUntilMeta);
                        if (take > 0)
                        {
                            byteRing.push (chunk + pos, (size_t) take, cancelled);
                            pos += take;
                            bytesUntilMeta -= take;
                        }
                        if (bytesUntilMeta <= 0)
                            phase = IcyPhase::metaLen;
                    }
                    else if (phase == IcyPhase::metaLen)
                    {
                        const uint8_t lenByte = chunk[pos++];
                        metaRemaining = (int) lenByte * 16;
                        metaBuf.clear();
                        if (metaRemaining == 0)
                        {
                            bytesUntilMeta = icyMetaInt;
                            phase = IcyPhase::audio;
                        }
                        else
                        {
                            phase = IcyPhase::metaBody;
                        }
                    }
                    else // metaBody
                    {
                        const int take = std::min (got - pos, metaRemaining);
                        metaBuf.insert (metaBuf.end(), chunk + pos, chunk + pos + take);
                        pos += take;
                        metaRemaining -= take;
                        if (metaRemaining <= 0)
                        {
                            const auto metaStr = decodeIcyString (metaBuf.data(), metaBuf.size());
                            const auto title   = parseIcyStreamTitle (metaStr);
                            if (title.isNotEmpty())
                            {
                                bool changed = false;
                                {
                                    const juce::SpinLock::ScopedLockType sl (metaLock);
                                    if (liveTitle != title)
                                    {
                                        liveTitle = title;
                                        changed = true;
                                    }
                                }
                                if (changed)
                                    notifyMetadataAsync();
                            }
                            bytesUntilMeta = icyMetaInt;
                            phase = IcyPhase::audio;
                        }
                    }
                }
            }

            if (cancelled.load (std::memory_order_relaxed))
                break;

            // Only auto-reconnect for live MP3 streams that actually streamed before dropping
            // (OGG Vorbis chains reset serial headers on reconnect, so leave OGG clean)
            const bool isOgg = contentType.containsIgnoreCase ("ogg") || currentUrl.endsWithIgnoreCase (".ogg");
            if (! readAnyInConnection || isOgg || reconnectAttempts >= kMaxAutoReconnects)
                break;

            ++reconnectAttempts;
            downloadSpeedKBps.store (0.0f, std::memory_order_relaxed);
            Y2K_LOG ("[WinampRadio] Stream dropped; attempting reconnect #" + juce::String (reconnectAttempts));

            for (int w = 0; w < 12 && ! cancelled.load (std::memory_order_relaxed); ++w)
                std::this_thread::sleep_for (std::chrono::milliseconds (100));

            if (cancelled.load (std::memory_order_relaxed))
                break;

            juce::String nextCt;
            int nextMetaInt = 0;
            auto nextWeb = openStreamWithFallback (currentUrl, nextCt, nextMetaInt);
            if (nextWeb == nullptr)
                break;

            web        = std::move (nextWeb);
            icyMetaInt = nextMetaInt;
            speedWindowStartSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
            speedWindowBytes    = 0;
        }

        downloadSpeedKBps.store (0.0f, std::memory_order_relaxed);
        byteRing.markEof();
    }

    void runDecodeLoop()
    {
        // Wait for enough initial stream bytes so format header / MP3 sync frame resolves cleanly
        if (! byteRing.waitForInitialBytes (8192, cancelled))
            return;

        juce::String ctype;
        {
            const juce::SpinLock::ScopedLockType sl (metaLock);
            ctype = detectedContentType;
        }

        const bool preferOgg = ctype.containsIgnoreCase ("ogg")
                            || initialUrl.endsWithIgnoreCase (".ogg");

        std::unique_ptr<juce::AudioFormatReader> reader;
        if (preferOgg)
        {
           #if JUCE_USE_OGGVORBIS
            juce::OggVorbisAudioFormat oggFmt;
            auto* stream = new LiveRadioInputStream (byteRing, cancelled, false);
            reader.reset (oggFmt.createReaderFor (stream, true));
           #endif
        }
        else
        {
           #if JUCE_USE_MP3AUDIOFORMAT
            juce::MP3AudioFormat mp3Fmt;
            auto* stream = new LiveRadioInputStream (byteRing, cancelled, true);
            reader.reset (mp3Fmt.createReaderFor (stream, true));
           #endif
        }

        if (cancelled.load (std::memory_order_relaxed))
            return;

        if (reader == nullptr)
        {
            setStatus (RadioStreamStatus::error, "Unsupported stream format (MP3 / OGG expected)");
            return;
        }

        const int sr = juce::jlimit (8000, 192000, (int) std::llround (reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0));
        const int ch = juce::jlimit (1, 2, (int) reader->numChannels);
        streamSampleRate.store (sr, std::memory_order_release);
        streamNumChannels.store (ch, std::memory_order_release);

        constexpr int kBlockSamples = 2048;
        juce::AudioBuffer<float> tmpBuf (2, kBlockSamples);

        auto currentPrebufferFrames = [&]() noexcept -> int
        {
            const float sec = juce::jlimit (kMinBufferSec, kMaxBufferSec,
                                            targetBufferSec.load (std::memory_order_relaxed));
            return juce::jlimit (sr, kPcmFifoCapacity - kBlockSamples * 4, (int) std::lround ((double) sr * (double) sec));
        };

        juce::int64 readPos = 0;
        while (! cancelled.load (std::memory_order_relaxed))
        {
            if (underrunNotifyPending.exchange (false, std::memory_order_acq_rel))
                notifyMetadataAsync();

            tmpBuf.clear();
            const bool ok = reader->read (&tmpBuf, 0, kBlockSamples, readPos, true, true);
            if (! ok && byteRing.isFinishedAndEmpty())
                break;

            readPos += kBlockSamples;

            const float* srcL = tmpBuf.getReadPointer (0);
            const float* srcR = (ch >= 2) ? tmpBuf.getReadPointer (1) : srcL;

            // Push decoded stereo block into 20-second lock-free PCM FIFO
            int written = 0;
            while (written < kBlockSamples && ! cancelled.load (std::memory_order_relaxed))
            {
                if (underrunNotifyPending.exchange (false, std::memory_order_acq_rel))
                    notifyMetadataAsync();

                const int want = kBlockSamples - written;
                int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
                pcmFifo.prepareToWrite (want, start1, size1, start2, size2);
                const int total = size1 + size2;
                if (total == 0)
                {
                    std::this_thread::sleep_for (std::chrono::milliseconds (12));
                    continue;
                }

                if (size1 > 0)
                {
                    std::memcpy (pcmL.data() + start1, srcL + written, (size_t) size1 * sizeof (float));
                    std::memcpy (pcmR.data() + start1, srcR + written, (size_t) size1 * sizeof (float));
                }
                if (size2 > 0)
                {
                    std::memcpy (pcmL.data() + start2, srcL + written + size1, (size_t) size2 * sizeof (float));
                    std::memcpy (pcmR.data() + start2, srcR + written + size1, (size_t) size2 * sizeof (float));
                }
                pcmFifo.finishedWrite (total);
                written += total;
            }

            // Hysteresis gate: stay in BUFFERING until full target runway is cached
            // (both on initial startup AND after any network underrun!)
            if (! bufferingReady.load (std::memory_order_acquire)
                && pcmFifo.getNumReady() >= currentPrebufferFrames())
            {
                bufferingReady.store (true, std::memory_order_release);
                setStatus (RadioStreamStatus::playing);
            }
        }

        if (! cancelled.load (std::memory_order_relaxed))
        {
            if (! bufferingReady.load (std::memory_order_relaxed) && pcmFifo.getNumReady() > 0)
            {
                bufferingReady.store (true, std::memory_order_release);
                setStatus (RadioStreamStatus::playing);
            }
            else if (status.load (std::memory_order_relaxed) != (int) RadioStreamStatus::error)
            {
                setStatus (RadioStreamStatus::error, "Radio stream disconnected");
            }
        }
    }

    juce::String                       initialUrl;
    std::shared_ptr<std::atomic<bool>> ownerAliveFlag;
    std::function<void()>              onMetaCallback;

    std::atomic<bool>                  cancelled             { false };
    std::atomic<bool>                  bufferingReady        { false };
    std::atomic<bool>                  underrunNotifyPending { false };
    std::atomic<int>                   status                { (int) RadioStreamStatus::connecting };
    std::atomic<int>                   streamSampleRate      { 44100 };
    std::atomic<int>                   streamNumChannels     { 2 };
    std::atomic<int>                   bitrateKbps           { 0 };
    std::atomic<float>                 targetBufferSec       { 4.0f };
    std::atomic<float>                 downloadSpeedKBps     { 0.0f };
    std::atomic<int64_t>               lastDataArrivalMs     { 0 };
    std::atomic<uint64_t>              totalBytesRead        { 0 };
    std::atomic<int>                   underrunCount         { 0 };
    std::atomic<int64_t>               playedOutputSamples   { 0 };

    mutable juce::SpinLock             metaLock;
    juce::String                       stationName;
    juce::String                       liveTitle;
    juce::String                       errorMessage;
    juce::String                       detectedContentType;

    ByteRingBuffer                     byteRing { kByteRingCapacity };

    juce::AbstractFifo                 pcmFifo  { kPcmFifoCapacity };
    std::vector<float>                 pcmL;
    std::vector<float>                 pcmR;

    std::mutex                         webMutex;
    std::shared_ptr<juce::WebInputStream> activeWebStream;

    std::thread                        netThread;
    std::thread                        decThread;
};

// ============================================================================
// WinampRadioStreamSource Implementation
// ============================================================================
struct WinampRadioStreamSource::ReaperState
{
    std::mutex                         mutex;
    std::condition_variable            cv;
    std::condition_variable            exitCv;
    std::vector<std::shared_ptr<StreamSession>> retiringSessions;
    bool                               stop   = false;
    bool                               exited = false;
};

WinampRadioStreamSource::WinampRadioStreamSource()
    : reaperState_ (std::make_shared<ReaperState>()),
      aliveFlag_ (std::make_shared<std::atomic<bool>> (true))
{
    auto st = reaperState_;
    reaperThread_ = std::thread ([st = std::move (st)] { reaperLoop (st); });
}

WinampRadioStreamSource::~WinampRadioStreamSource()
{
    aliveFlag_->store (false, std::memory_order_release);
    stopStream();

    bool finishedPromptly = false;
    if (reaperState_ != nullptr)
    {
        std::unique_lock<std::mutex> lk (reaperState_->mutex);
        reaperState_->stop = true;
        reaperState_->cv.notify_all();
        finishedPromptly = reaperState_->exitCv.wait_for (
            lk, std::chrono::milliseconds (80),
            [this] { return reaperState_->exited; });
    }

    if (reaperThread_.joinable())
    {
        if (finishedPromptly)
            reaperThread_.join();
        else
            reaperThread_.detach();
    }
}

void WinampRadioStreamSource::reaperLoop (std::shared_ptr<ReaperState> state)
{
    if (state == nullptr)
        return;

    for (;;)
    {
        std::vector<std::shared_ptr<StreamSession>> batch;
        {
            std::unique_lock<std::mutex> lk (state->mutex);
            state->cv.wait (lk, [&state] { return state->stop || ! state->retiringSessions.empty(); });
            batch.swap (state->retiringSessions);
            if (batch.empty() && state->stop)
                break;
        }
        for (auto& s : batch)
            if (s != nullptr)
                s->cancelWebAndJoin();
    }

    {
        std::lock_guard<std::mutex> lk (state->mutex);
        state->exited = true;
    }
    state->exitCv.notify_all();
}

void WinampRadioStreamSource::retireSession (std::shared_ptr<StreamSession> session)
{
    if (session == nullptr || reaperState_ == nullptr)
        return;
    session->cancelNow();
    {
        std::lock_guard<std::mutex> lk (reaperState_->mutex);
        reaperState_->retiringSessions.push_back (std::move (session));
    }
    reaperState_->cv.notify_one();
}

void WinampRadioStreamSource::setTargetBufferSeconds (float seconds) noexcept
{
    const float clamped = juce::jlimit (kMinBufferSec, kMaxBufferSec, seconds);
    targetBufferSec_.store (clamped, std::memory_order_relaxed);
    std::shared_ptr<StreamSession> s;
    {
        const juce::SpinLock::ScopedLockType sl (sessionLock_);
        s = activeSession_;
    }
    if (s != nullptr)
        s->targetBufferSec.store (clamped, std::memory_order_relaxed);
}

void WinampRadioStreamSource::startStream (const juce::String& url)
{
    stopStream();
    paused_.store (false, std::memory_order_release);

    const float bufSec = targetBufferSec_.load (std::memory_order_relaxed);
    auto next = std::make_shared<StreamSession> (url.trim(), bufSec, aliveFlag_, [this]
    {
        if (onMetadataChanged)
            onMetadataChanged();
    });

    {
        const juce::SpinLock::ScopedLockType sl (sessionLock_);
        activeSession_ = next;
    }

    next->startThreads();
    next->notifyMetadataAsync();
}

void WinampRadioStreamSource::stopStream()
{
    std::shared_ptr<StreamSession> prev;
    {
        const juce::SpinLock::ScopedLockType sl (sessionLock_);
        prev = std::move (activeSession_);
    }
    paused_.store (false, std::memory_order_release);
    retireSession (std::move (prev));
}

void WinampRadioStreamSource::setPaused (bool paused) noexcept
{
    paused_.store (paused, std::memory_order_release);
}

bool WinampRadioStreamSource::isActive() const noexcept
{
    const juce::SpinLock::ScopedLockType sl (const_cast<juce::SpinLock&> (sessionLock_));
    return activeSession_ != nullptr;
}

double WinampRadioStreamSource::getElapsedSec() const noexcept
{
    std::shared_ptr<StreamSession> s;
    {
        const juce::SpinLock::ScopedLockType sl (const_cast<juce::SpinLock&> (sessionLock_));
        s = activeSession_;
    }
    if (s == nullptr)
        return 0.0;
    const double sr = juce::jmax (8000.0, outputSampleRate_.load (std::memory_order_relaxed));
    return (double) s->playedOutputSamples.load (std::memory_order_relaxed) / sr;
}

RadioStreamMetadata WinampRadioStreamSource::getMetadata() const
{
    RadioStreamMetadata out;
    out.targetBufferSec = targetBufferSec_.load (std::memory_order_relaxed);

    std::shared_ptr<StreamSession> s;
    {
        const juce::SpinLock::ScopedLockType sl (const_cast<juce::SpinLock&> (sessionLock_));
        s = activeSession_;
    }
    if (s == nullptr)
        return out;

    out.status          = static_cast<RadioStreamStatus> (s->status.load (std::memory_order_acquire));
    out.bitrateKbps     = s->bitrateKbps.load (std::memory_order_relaxed);
    out.sampleRateHz    = s->streamSampleRate.load (std::memory_order_relaxed);
    out.numChannels     = s->streamNumChannels.load (std::memory_order_relaxed);
    out.targetBufferSec = s->targetBufferSec.load (std::memory_order_relaxed);
    out.underrunCount   = s->underrunCount.load (std::memory_order_relaxed);
    out.totalBytesRead  = s->totalBytesRead.load (std::memory_order_relaxed);

    // Decay displayed download speed smoothly to 0 if the socket stalls > 1.2s
    float spd = s->downloadSpeedKBps.load (std::memory_order_relaxed);
    const int64_t lastMs = s->lastDataArrivalMs.load (std::memory_order_relaxed);
    if (lastMs > 0)
    {
        const int64_t ageMs = juce::Time::currentTimeMillis() - lastMs;
        if (ageMs > 1200)
        {
            const float decay = std::exp (-(float) (ageMs - 1200) / 1400.0f);
            spd *= decay;
            if (spd < 0.05f)
                spd = 0.0f;
        }
    }
    out.downloadSpeedKBps = spd;

    const int    pcmReady  = s->pcmFifo.getNumReady();
    const size_t compBytes = s->byteRing.getBufferedBytesApprox();
    out.bufferedSec = computeRadioBufferSeconds (pcmReady, out.sampleRateHz, compBytes, out.bitrateKbps);
    const float pcmOnlySec = (float) pcmReady / (float) juce::jmax (8000, out.sampleRateHz);
    const float denom = juce::jmax (0.5f, out.targetBufferSec);
    out.bufferProgress01 = (out.status == RadioStreamStatus::buffering)
                               ? juce::jlimit (0.0f, 1.0f, pcmOnlySec / denom)
                               : juce::jlimit (0.0f, 1.0f, out.bufferedSec / denom);

    {
        const juce::SpinLock::ScopedLockType msl (s->metaLock);
        out.stationName  = s->stationName;
        out.liveTitle    = s->liveTitle;
        out.errorMessage = s->errorMessage;
    }
    return out;
}

void WinampRadioStreamSource::prepareToPlay (int, double sampleRate)
{
    outputSampleRate_.store (sampleRate > 8000.0 ? sampleRate : 44100.0, std::memory_order_release);
    resampleFrac_    = 0.0;
    prevL_ = prevR_  = 0.0f;
    currL_ = currR_  = 0.0f;
    hasResamplePair_ = false;
    fadeGain_        = 0.0f;
}

void WinampRadioStreamSource::releaseResources()
{
    hasResamplePair_ = false;
    fadeGain_        = 0.0f;
}

void WinampRadioStreamSource::getNextAudioBlock (const juce::AudioSourceChannelInfo& info)
{
    info.clearActiveBufferRegion();

    if (info.buffer == nullptr || info.numSamples <= 0)
        return;

    std::shared_ptr<StreamSession> s;
    if (sessionLock_.tryEnter())
    {
        s = activeSession_;
        sessionLock_.exit();
    }
    if (s == nullptr || s->cancelled.load (std::memory_order_relaxed)
        || ! s->bufferingReady.load (std::memory_order_acquire))
    {
        fadeGain_ = 0.0f;
        hasResamplePair_ = false;
        return;
    }

    const bool isPausedNow = paused_.load (std::memory_order_relaxed);
    const int  nOut        = info.numSamples;
    const int  numCh       = info.buffer->getNumChannels();
    float* dstL = (numCh >= 1) ? info.buffer->getWritePointer (0, info.startSample) : nullptr;
    float* dstR = (numCh >= 2) ? info.buffer->getWritePointer (1, info.startSample) : nullptr;

    // While paused on a live radio stream, keep a healthy cached buffer up to targetBufferSec
    // (don't discard everything to 0.5s, so resuming is instant and glitch-free!)
    if (isPausedNow)
    {
        fadeGain_ = 0.0f;
        const int ready = s->pcmFifo.getNumReady();
        const int sr    = juce::jmax (8000, s->streamSampleRate.load (std::memory_order_relaxed));
        const int keep  = juce::jlimit (sr, kPcmFifoCapacity / 2,
                                        (int) std::lround ((double) sr * (double) s->targetBufferSec.load (std::memory_order_relaxed)));
        if (ready > keep)
        {
            const int drop = ready - keep;
            int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
            s->pcmFifo.prepareToRead (drop, s1, n1, s2, n2);
            s->pcmFifo.finishedRead (n1 + n2);
        }
        return;
    }

    // Lock-free underrun handler: switches cleanly back to BUFFERING hysteresis
    // instead of choppy single-frame machine-gun stutter!
    auto triggerRebuffer = [&] () noexcept
    {
        fadeGain_        = 0.0f;
        hasResamplePair_ = false;
        if (! s->byteRing.isFinishedAndEmptyLockFree())
        {
            s->bufferingReady.store (false, std::memory_order_release);
            s->underrunCount.fetch_add (1, std::memory_order_relaxed);
            s->status.store ((int) RadioStreamStatus::buffering, std::memory_order_release);
            s->underrunNotifyPending.store (true, std::memory_order_release);
        }
    };

    const double srcSr = (double) juce::jmax (8000, s->streamSampleRate.load (std::memory_order_relaxed));
    const double outSr = juce::jmax (8000.0, outputSampleRate_.load (std::memory_order_relaxed));
    const double step  = srcSr / outSr;

    auto popOneFrame = [&] (float& outL, float& outR) noexcept -> bool
    {
        int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
        s->pcmFifo.prepareToRead (1, s1, n1, s2, n2);
        if (n1 == 0)
            return false;
        outL = s->pcmL[(size_t) s1];
        outR = s->pcmR[(size_t) s1];
        s->pcmFifo.finishedRead (1);
        return true;
    };

    // Fast 1:1 path when stream sample rate matches output device sample rate
    if (std::abs (step - 1.0) < 0.0005)
    {
        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        s->pcmFifo.prepareToRead (nOut, start1, size1, start2, size2);
        const int avail = size1 + size2;
        if (avail == 0)
        {
            triggerRebuffer();
            return;
        }

        const bool willUnderrun = (avail < nOut);
        int outIdx = 0;
        auto copySeg = [&] (int segStart, int segLen) noexcept
        {
            for (int i = 0; i < segLen; ++i)
            {
                if (willUnderrun && (avail - outIdx) <= 64)
                    fadeGain_ = juce::jmax (0.0f, fadeGain_ - (1.0f / 64.0f));
                else
                    fadeGain_ = juce::jmin (1.0f, fadeGain_ + (1.0f / 64.0f));

                const float l = s->pcmL[(size_t) (segStart + i)] * fadeGain_;
                const float r = s->pcmR[(size_t) (segStart + i)] * fadeGain_;
                if (dstL != nullptr) dstL[outIdx] = l;
                if (dstR != nullptr) dstR[outIdx] = r;
                ++outIdx;
            }
        };
        if (size1 > 0) copySeg (start1, size1);
        if (size2 > 0) copySeg (start2, size2);
        s->pcmFifo.finishedRead (avail);
        s->playedOutputSamples.fetch_add ((int64_t) avail, std::memory_order_relaxed);
        if (willUnderrun)
            triggerRebuffer();
        return;
    }

    // Inline lock-free linear resampler (handles 44.1kHz stream -> 48kHz WASAPI smoothly)
    if (! hasResamplePair_)
    {
        if (! popOneFrame (prevL_, prevR_) || ! popOneFrame (currL_, currR_))
        {
            triggerRebuffer();
            return;
        }
        resampleFrac_    = 0.0;
        hasResamplePair_ = true;
    }

    int produced = 0;
    for (int i = 0; i < nOut; ++i)
    {
        while (resampleFrac_ >= 1.0)
        {
            prevL_ = currL_;
            prevR_ = currR_;
            if (! popOneFrame (currL_, currR_))
            {
                // Smoothly fade the tail of already-produced samples if we hit underrun mid-block
                const int fadeLen = juce::jmin (produced, 48);
                for (int k = 0; k < fadeLen; ++k)
                {
                    const float g = (float) (fadeLen - 1 - k) / (float) juce::jmax (1, fadeLen);
                    const int idx = produced - fadeLen + k;
                    if (dstL != nullptr) dstL[idx] *= g;
                    if (dstR != nullptr) dstR[idx] *= g;
                }
                s->playedOutputSamples.fetch_add ((int64_t) produced, std::memory_order_relaxed);
                triggerRebuffer();
                return;
            }
            resampleFrac_ -= 1.0;
        }

        fadeGain_ = juce::jmin (1.0f, fadeGain_ + (1.0f / 64.0f));
        const float f = (float) resampleFrac_;
        const float l = (prevL_ + (currL_ - prevL_) * f) * fadeGain_;
        const float r = (prevR_ + (currR_ - prevR_) * f) * fadeGain_;
        if (dstL != nullptr) dstL[i] = l;
        if (dstR != nullptr) dstR[i] = r;

        resampleFrac_ += step;
        ++produced;
    }
    s->playedOutputSamples.fetch_add ((int64_t) produced, std::memory_order_relaxed);
}

} // namespace y2k::winamp
