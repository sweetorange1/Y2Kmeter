#include "source/system/SystemMediaInfo.h"

#include <algorithm>
#include <cmath>

namespace y2k::media
{

uint64_t computeArtworkBytesHash (const void* data, size_t numBytes) noexcept
{
    if (data == nullptr || numBytes == 0)
        return 0;
    const auto* bytes = static_cast<const uint8_t*> (data);
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < numBytes; ++i)
    {
        h ^= static_cast<uint64_t> (bytes[i]);
        h *= 1099511628211ull;
    }
    return h != 0 ? h : 1ull;
}

juce::String friendlyMediaAppName (const juce::String& rawAppId)
{
    const auto raw = rawAppId.trim();
    if (raw.isEmpty())
        return {};

    const auto low = raw.toLowerCase();
    if (low.contains ("cloudmusic") || low.contains ("netease"))
        return "NetEase Cloud";
    if (low.contains ("qqmusic"))
        return "QQ Music";
    if (low.contains ("sodamusic") || low.contains ("qishui") || low.contains ("luna"))
        return "Soda Music";
    if (low.contains ("kugou"))
        return "KuGou";
    if (low.contains ("kuwo"))
        return "KuWo";
    if (low.contains ("spotify"))
        return "Spotify";
    if (low.contains ("applemusic") || low.contains ("com.apple.music") || low.contains ("itunes"))
        return "Apple Music";
    if (low.contains ("foobar2000"))
        return "foobar2000";
    if (low.contains ("potplayer"))
        return "PotPlayer";
    if (low.contains ("vlc"))
        return "VLC";
    if (low.contains ("chrome"))
        return "Chrome";
    if (low.contains ("msedge") || low.contains ("edge"))
        return "Edge";
    if (low.contains ("firefox"))
        return "Firefox";
    if (low.contains ("brave"))
        return "Brave";
    if (low.contains ("bilibili"))
        return "Bilibili";
    if (low.contains ("musicbee"))
        return "MusicBee";
    if (low.contains ("aimp"))
        return "AIMP";
    if (low.contains ("winamp"))
        return "Winamp";
    if (low.contains ("y2kmeter"))
        return "Y2Kmeter";

    // 从 AUMID / 路径提取最后一段易读标识
    juce::String leaf = raw;
    const int bang = leaf.lastIndexOfChar ('!');
    if (bang >= 0 && bang + 1 < leaf.length())
        leaf = leaf.substring (bang + 1);
    const int slash = juce::jmax (leaf.lastIndexOfChar ('\\'), leaf.lastIndexOfChar ('/'));
    if (slash >= 0 && slash + 1 < leaf.length())
        leaf = leaf.substring (slash + 1);
    if (leaf.endsWithIgnoreCase (".exe"))
        leaf = leaf.dropLastCharacters (4);
    if (leaf.length() > 18)
        leaf = leaf.substring (0, 18);
    return leaf.trim();
}

juce::Image pixelateAlbumCoverSoftware (const juce::Image& src, int pixelGrid, int colorLevels)
{
    if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
        return {};

    const int grid   = juce::jlimit (8, 64, pixelGrid);
    const int levels = juce::jlimit (4, 32, colorLevels);

    // 1) 居中裁成正方形并最近邻下采样到 grid x grid（严格 SoftwareImageType，零 D2D）
    const int side = juce::jmin (src.getWidth(), src.getHeight());
    const int sx   = (src.getWidth()  - side) / 2;
    const int sy   = (src.getHeight() - side) / 2;

    juce::Image tiny (juce::Image::ARGB, grid, grid, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (tiny);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (src, 0, 0, grid, grid, sx, sy, side, side);
    }

    // 2) 硬朗千禧色彩量化（按通道离散台阶）
    {
        juce::Image::BitmapData bd (tiny, juce::Image::BitmapData::readWrite);
        const float step = 255.0f / (float) (levels - 1);
        for (int y = 0; y < grid; ++y)
        {
            for (int x = 0; x < grid; ++x)
            {
                const auto c = bd.getPixelColour (x, y);
                auto quant = [step] (juce::uint8 v) noexcept -> juce::uint8
                {
                    const float q = std::round ((float) v / step) * step;
                    return (juce::uint8) juce::jlimit (0, 255, (int) std::lround (q));
                };
                bd.setPixelColour (x, y, juce::Colour::fromRGBA (
                    quant (c.getRed()),
                    quant (c.getGreen()),
                    quant (c.getBlue()),
                    c.getAlpha()));
            }
        }
    }

    return tiny;
}

bool isSelfY2KMeterApp (const juce::String& rawAppId) noexcept
{
    const auto lower = rawAppId.toLowerCase();
    return lower.contains ("y2kmeter") || lower.contains ("iisaacbeats");
}

bool isDedicatedMusicApp (const juce::String& rawAppId) noexcept
{
    const auto lower = rawAppId.toLowerCase();
    return lower.contains ("spotify")
        || lower.contains ("cloudmusic")
        || lower.contains ("netease")
        || lower.contains ("qqmusic")
        || lower.contains ("kugou")
        || lower.contains ("kuwo")
        || lower.contains ("soda")
        || lower.contains ("qishui")
        || lower.contains ("applemusic")
        || lower.contains ("com.apple.music")
        || lower.contains ("itunes")
        || lower.contains ("foobar")
        || lower.contains ("musicbee")
        || lower.contains ("aimp")
        || lower.contains ("tidal")
        || lower.contains ("deezer")
        || lower.contains ("soundcloud")
        || lower.contains ("vlc")
        || lower.contains ("potplayer")
        || lower.contains ("winamp");
}

int selectBestMediaSession (const std::vector<SessionCandidate>& candidates) noexcept
{
    int bestIndex = -1;
    int bestScore = -1;

    for (size_t i = 0; i < candidates.size(); ++i)
    {
        const auto& c = candidates[i];
        if (isSelfY2KMeterApp (c.sourceAppId))
            continue;
        if (! c.playing && ! c.paused)
            continue;

        int score = c.playing ? 1000 : 100;
        if (isDedicatedMusicApp (c.sourceAppId))
            score += 50;
        if (c.hasTitle)
            score += 20;
        if (c.isCurrentSession)
            score += 10;

        if (score > bestScore)
        {
            bestScore = score;
            bestIndex = static_cast<int> (i);
        }
    }

    return bestIndex;
}

double computeAnchoredPositionFromFileTime (double reportedPosSec,
                                            int64_t lastUpdatedFileTime100ns,
                                            int64_t nowFileTime100ns,
                                            bool playing,
                                            double durationSec) noexcept
{
    double pos = juce::jmax (0.0, reportedPosSec);
    if (playing && lastUpdatedFileTime100ns > 0 && nowFileTime100ns > lastUpdatedFileTime100ns)
    {
        const double elapsedSec = static_cast<double> (nowFileTime100ns - lastUpdatedFileTime100ns) / 10000000.0;
        if (elapsedSec > 0.0 && elapsedSec <= 86400.0)
            pos += elapsedSec;
    }

    if (durationSec > 0.0)
        pos = juce::jlimit (0.0, durationSec, pos);

    return pos;
}

bool snapshotContentEquals (const SystemMediaSnapshot& a,
                            const SystemMediaSnapshot& b) noexcept
{
    if (a.sessionId != b.sessionId || a.canControl != b.canControl
        || a.canSkipNext != b.canSkipNext || a.canSkipPrevious != b.canSkipPrevious
        || a.active != b.active
        || a.playing != b.playing
        || a.title != b.title
        || a.artist != b.artist
        || a.album != b.album
        || a.sourceAppId != b.sourceAppId
        || a.sourceAppName != b.sourceAppName
        || a.artworkHash != b.artworkHash)
        return false;

    if (std::abs (a.durationSec - b.durationSec) > 0.25)
        return false;

    if (! a.active)
        return true;

    const double refWall = juce::jmax (a.snapshotWallSec, b.snapshotWallSec);
    const double posA = computeInterpolatedPositionSec (a, refWall);
    const double posB = computeInterpolatedPositionSec (b, refWall);
    return std::abs (posA - posB) <= 0.35;
}

double computeInterpolatedPositionSec (const SystemMediaSnapshot& snap, double nowWallSec) noexcept
{
    if (! snap.active)
        return 0.0;

    double pos = juce::jmax (0.0, snap.positionSec);
    if (snap.playing && snap.snapshotWallSec > 0.0 && nowWallSec > snap.snapshotWallSec)
    {
        const double dt = juce::jmin (86400.0, nowWallSec - snap.snapshotWallSec);
        pos += dt;
    }

    if (snap.durationSec > 0.0)
        pos = juce::jlimit (0.0, snap.durationSec, pos);

    return pos;
}

#if ! JUCE_WINDOWS && ! JUCE_MAC
std::unique_ptr<IPlatformMediaBackend> createPlatformMediaBackend()
{
    return nullptr;
}
#endif

// ==========================================================
// SystemMediaService::Subscription
// ==========================================================
SystemMediaService::Subscription::Subscription()
{
    SystemMediaService::getInstance().retainConsumer();
    active_ = true;
}

SystemMediaService::Subscription::~Subscription()
{
    release();
}

SystemMediaService::Subscription::Subscription (Subscription&& other) noexcept
    : active_ (other.active_)
{
    other.active_ = false;
}

SystemMediaService::Subscription& SystemMediaService::Subscription::operator= (Subscription&& other) noexcept
{
    if (this != &other)
    {
        release();
        active_       = other.active_;
        other.active_ = false;
    }
    return *this;
}

void SystemMediaService::Subscription::release()
{
    if (active_)
    {
        active_ = false;
        SystemMediaService::getInstance().releaseConsumer();
    }
}

// ==========================================================
// SystemMediaService
// ==========================================================
SystemMediaService& SystemMediaService::getInstance()
{
    static SystemMediaService instance;
    return instance;
}

void SystemMediaService::Shutdown()
{
    std::unique_ptr<IPlatformMediaBackend> toStop;
    {
        std::lock_guard<std::mutex> lk (mutex_);
        shuttingDown_ = true;
        toStop = std::move (backend_);
    }

    if (toStop != nullptr)
        toStop->stop();
}

void SystemMediaService::retainConsumer()
{
    std::unique_ptr<IPlatformMediaBackend> toStart;
    {
        std::lock_guard<std::mutex> lk (mutex_);
        ++consumerCount_;
        if (shuttingDown_ || mockEnabled_)
            return;

        if (consumerCount_ == 1 && backend_ == nullptr)
        {
            backend_ = createPlatformMediaBackend();
            if (backend_ != nullptr)
            {
                auto* raw = backend_.get();
                raw->start ([this] (SystemMediaSnapshot snap)
                {
                    handleBackendSnapshot (std::move (snap));
                });
            }
        }
    }
}

void SystemMediaService::releaseConsumer()
{
    std::unique_ptr<IPlatformMediaBackend> toStop;
    {
        std::lock_guard<std::mutex> lk (mutex_);
        if (consumerCount_ > 0)
            --consumerCount_;

        if (consumerCount_ == 0 && backend_ != nullptr)
        {
            toStop = std::move (backend_);
            liveSnapshot_ = {};
            publishedSerial_.store (0, std::memory_order_release);
        }
    }

    if (toStop != nullptr)
        toStop->stop();
}

int SystemMediaService::getActiveConsumerCount() const noexcept
{
    std::lock_guard<std::mutex> lk (mutex_);
    return consumerCount_;
}

bool SystemMediaService::isBackendRunning() const noexcept
{
    std::lock_guard<std::mutex> lk (mutex_);
    return backend_ != nullptr;
}

void SystemMediaService::handleBackendSnapshot (SystemMediaSnapshot incoming)
{
    std::lock_guard<std::mutex> lk (mutex_);
    if (shuttingDown_ || backend_ == nullptr)
        return;

    if (incoming.sourceAppName.isEmpty() && incoming.sourceAppId.isNotEmpty())
        incoming.sourceAppName = friendlyMediaAppName (incoming.sourceAppId);

    if (incoming.artworkHash != 0 && incoming.artworkHash == lastArtworkHash_
        && ! incoming.artwork.isValid() && liveSnapshot_.artwork.isValid())
    {
        incoming.artwork    = liveSnapshot_.artwork;
        incoming.artworkGen = artworkGen_;
    }
    else if (incoming.artworkHash != lastArtworkHash_)
    {
        lastArtworkHash_    = incoming.artworkHash;
        incoming.artworkGen = ++artworkGen_;
    }
    else
    {
        incoming.artworkGen = artworkGen_;
    }

    if (liveSnapshot_.serial != 0 && snapshotContentEquals (liveSnapshot_, incoming))
        return;

    incoming.serial = ++serialCounter_;
    liveSnapshot_   = std::move (incoming);
    if (! mockEnabled_)
        publishedSerial_.store (liveSnapshot_.serial, std::memory_order_release);
}

SystemMediaSnapshot SystemMediaService::getSnapshot() const
{
    std::lock_guard<std::mutex> lk (mutex_);
    if (mockEnabled_)
        return mockSnapshot_;
    return liveSnapshot_;
}

uint32_t SystemMediaService::getSerial() const noexcept
{
    return publishedSerial_.load (std::memory_order_acquire);
}

bool SystemMediaService::getSnapshotIfChanged (uint32_t& ioLastSerial, SystemMediaSnapshot& outSnapshot) const
{
    const uint32_t cur = publishedSerial_.load (std::memory_order_acquire);
    if (cur == ioLastSerial)
        return false;

    std::lock_guard<std::mutex> lk (mutex_);
    outSnapshot  = mockEnabled_ ? mockSnapshot_ : liveSnapshot_;
    ioLastSerial = publishedSerial_.load (std::memory_order_relaxed);
    return true;
}

bool SystemMediaService::playPause()     { return sendCommand (TransportCommand::playPause); }

bool TransportRequest::matches (const SystemMediaSnapshot& actual) const
{
    return sessionId != 0 && sessionId == actual.sessionId
        && actual.active && actual.permits (command) && actual.playing == wasPlaying
        && sourceAppId.isNotEmpty() && sourceAppId == actual.sourceAppId
        && title.isNotEmpty() && title == actual.title && artist == actual.artist
        && juce::Time::getMillisecondCounterHiRes() < expiresMs;
}

bool SystemMediaService::playPauseFor (const SystemMediaSnapshot& shown)
{
    return commandFor (shown, TransportCommand::playPause);
}

bool SystemMediaService::commandFor (const SystemMediaSnapshot& shown, TransportCommand command)
{
    if (! shown.active || ! shown.permits (command)) return false;
    TransportRequest request;
    request.command = command;
    request.sessionId = shown.sessionId;
    request.wasPlaying = shown.playing;
    request.sourceAppId = shown.sourceAppId;
    request.title = shown.title;
    request.artist = shown.artist;
    request.expiresMs = juce::Time::getMillisecondCounterHiRes() + 1400.0;
    std::function<void (TransportCommand)> mockFn;
    {
        std::lock_guard<std::mutex> lock (mutex_);
        if (! request.matches (mockEnabled_ ? mockSnapshot_ : liveSnapshot_))
            return false;
        if (! mockEnabled_)
            return backend_ != nullptr && backend_->sendCommand (request);
        mockFn = mockTransportHandler_;
    }
    if (! mockFn)
        return false;
    mockFn (request.command);
    return true;
}

bool SystemMediaService::nextTrack()     { return sendCommand (TransportCommand::nextTrack); }
bool SystemMediaService::previousTrack() { return sendCommand (TransportCommand::prevTrack); }

bool SystemMediaService::sendCommand (TransportCommand cmd)
{
    std::function<void (TransportCommand)> mockFn;
    {
        std::lock_guard<std::mutex> lk (mutex_);
        if (mockEnabled_)
        {
            mockFn = mockTransportHandler_;
        }
        else if (backend_ != nullptr)
        {
            TransportRequest request;
            request.command = cmd;
            return backend_->sendCommand (request);
        }
        else
        {
            return false;
        }
    }

    if (mockFn)
        mockFn (cmd);
    return true;
}

void SystemMediaService::setMockSnapshotOverride (bool enabled, const SystemMediaSnapshot& snapshot)
{
    std::unique_ptr<IPlatformMediaBackend> toStop;
    {
        std::lock_guard<std::mutex> lk (mutex_);
        mockEnabled_ = enabled;
        if (enabled)
        {
            mockSnapshot_ = snapshot;
            if (mockSnapshot_.sourceAppName.isEmpty() && mockSnapshot_.sourceAppId.isNotEmpty())
                mockSnapshot_.sourceAppName = friendlyMediaAppName (mockSnapshot_.sourceAppId);
            if (mockSnapshot_.snapshotWallSec <= 0.0)
                mockSnapshot_.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
            if (mockSnapshot_.artworkGen == 0 && mockSnapshot_.artwork.isValid())
                mockSnapshot_.artworkGen = ++artworkGen_;
            mockSnapshot_.serial = ++serialCounter_;
            publishedSerial_.store (mockSnapshot_.serial, std::memory_order_release);
            // 启用 Mock 时停止真实 OS 后端，保证单测与离屏截图 100% 确定性隔离
            if (backend_ != nullptr)
                toStop = std::move (backend_);
        }
        else
        {
            mockSnapshot_ = {};
            publishedSerial_.store (liveSnapshot_.serial, std::memory_order_release);
            if (consumerCount_ > 0 && ! shuttingDown_ && backend_ == nullptr)
            {
                backend_ = createPlatformMediaBackend();
                if (backend_ != nullptr)
                {
                    backend_->start ([this] (SystemMediaSnapshot snap)
                    {
                        handleBackendSnapshot (std::move (snap));
                    });
                }
            }
        }
    }

    if (toStop != nullptr)
        toStop->stop();
}

bool SystemMediaService::isMockOverrideEnabled() const noexcept
{
    std::lock_guard<std::mutex> lk (mutex_);
    return mockEnabled_;
}

void SystemMediaService::setMockTransportHandler (std::function<void (TransportCommand)> handler)
{
    std::lock_guard<std::mutex> lk (mutex_);
    mockTransportHandler_ = std::move (handler);
}

} // namespace y2k::media
