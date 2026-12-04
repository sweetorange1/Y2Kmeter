#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <vector>

namespace y2k::winamp
{

// ============================================================================
// Pure URL, ICY Metadata, Playlist & Stream Buffering Helpers (unit-tested)
// ============================================================================
struct PlaylistUrlEntry
{
    juce::String target;          // absolute local path OR http(s):// stream URL
    juce::String title;           // optional #EXTINF or TitleN display name
    int          lengthSec = -1;  // -1 / 0 for live streams or unknown duration
    bool         isStream  = false;
};

bool isHttpStreamUrl (const juce::String& text) noexcept;
juce::String parseIcyStreamTitle (const juce::String& metaBlock);

std::vector<PlaylistUrlEntry> parseM3uPlaylistEntries (const juce::String& text,
                                                       const juce::File& baseDir);
std::vector<PlaylistUrlEntry> parsePlsPlaylistEntries (const juce::String& text,
                                                       const juce::File& baseDir);

// Pure telemetry math helpers (unit-tested)
float computeSmoothedDownloadSpeedKBps (float prevKBps, uint64_t deltaBytes, double deltaSec) noexcept;
float computeRadioBufferSeconds (int pcmReadyFrames,
                                 int sampleRateHz,
                                 size_t compressedBytes,
                                 int bitrateKbps) noexcept;

// ============================================================================
// WinampRadioStreamSource
//   Non-blocking HTTP/HTTPS Shoutcast & Icecast live internet radio AudioSource:
//   - Connects on a background network thread with Icy-MetaData: 1 & auto-reconnect
//   - Follows HTTP redirects and unpacks nested remote .pls / .m3u playlists
//   - Strips interleaved ICY metadata frames cleanly (zero audio glitches) and
//     extracts live StreamTitle='Artist - Song' updates for the Winamp marquee
//   - Deep anti-stutter caching: 1 MB compressed byte ring + 20 s decoded PCM FIFO
//     with configurable pre-buffer target (2s / 4s / 8s / 15s) and smooth
//     underrun re-buffering hysteresis (eliminates choppy frame-by-frame stutter)
//   - Real-time lock-free download speed (KB/s) & buffered runway (seconds) telemetry
//   - Audio thread getNextAudioBlock() is strictly non-blocking / lock-free
//   - UI stopStream() returns in < 1 ms (teardown handled off-UI-thread)
// ============================================================================
enum class RadioStreamStatus
{
    idle = 0,
    connecting,
    buffering,
    playing,
    error
};

struct RadioStreamMetadata
{
    RadioStreamStatus status            = RadioStreamStatus::idle;
    juce::String      stationName;
    juce::String      liveTitle;
    juce::String      errorMessage;
    int               bitrateKbps       = 0;
    int               sampleRateHz      = 44100;
    int               numChannels       = 2;
    float             downloadSpeedKBps = 0.0f;  // live smoothed download speed (KB/s)
    float             bufferedSec       = 0.0f;  // total cached audio runway (PCM + compressed bytes)
    float             targetBufferSec   = 4.0f;  // user-selected pre-buffer target (seconds)
    float             bufferProgress01  = 0.0f;  // [0..1] progress toward pre-buffer target
    int               underrunCount     = 0;     // re-buffer events during this session
    uint64_t          totalBytesRead    = 0;     // total compressed bytes received
};

class WinampRadioStreamSource final : public juce::AudioSource
{
public:
    WinampRadioStreamSource();
    ~WinampRadioStreamSource() override;

    // Start streaming an http:// or https:// audio stream (or remote .pls/.m3u URL)
    void startStream (const juce::String& url);

    // Stop current stream immediately (< 1ms on UI thread; background reaper joins threads)
    void stopStream();

    // Pause / resume audio output (keeps buffering or silences cleanly)
    void setPaused (bool paused) noexcept;
    bool isPaused() const noexcept { return paused_.load (std::memory_order_relaxed); }

    // Configurable pre-buffer / cache runway in seconds (clamped [1.0, 15.0], default 4.0s)
    void  setTargetBufferSeconds (float seconds) noexcept;
    float getTargetBufferSeconds() const noexcept { return targetBufferSec_.load (std::memory_order_relaxed); }

    bool   isActive() const noexcept;
    double getElapsedSec() const noexcept;
    RadioStreamMetadata getMetadata() const;

    // juce::AudioSource interface
    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override;
    void releaseResources() override;
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override;

    // Called asynchronously on the JUCE message thread when status or ICY title changes
    std::function<void()> onMetadataChanged;

private:
    struct StreamSession;

    void retireSession (std::shared_ptr<StreamSession> session);
    void reaperLoop();

    juce::SpinLock                     sessionLock_;
    std::shared_ptr<StreamSession>     activeSession_;

    std::atomic<double>                outputSampleRate_ { 44100.0 };
    std::atomic<bool>                  paused_           { false };
    std::atomic<float>                 targetBufferSec_  { 4.0f };

    // Inline audio-thread linear resampler state (audio thread only)
    double                             resampleFrac_     = 0.0;
    float                              prevL_            = 0.0f;
    float                              prevR_            = 0.0f;
    float                              currL_            = 0.0f;
    float                              currR_            = 0.0f;
    bool                               hasResamplePair_  = false;
    float                              fadeGain_         = 0.0f;

    // Dedicated off-UI-thread session reaper (avoids detached threads & UI blocking)
    std::mutex                         reaperMutex_;
    std::condition_variable            reaperCv_;
    std::vector<std::shared_ptr<StreamSession>> retiringSessions_;
    bool                               reaperStop_       = false;
    std::thread                        reaperThread_;

    std::shared_ptr<std::atomic<bool>> aliveFlag_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampRadioStreamSource)
};

} // namespace y2k::winamp
