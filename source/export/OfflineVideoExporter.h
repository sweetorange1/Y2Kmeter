#pragma once

// ============================================================================
// source/export/OfflineVideoExporter.h
//   P08 "WYSIWYG One-Click Beat Visual MV Exporter"
//   Deterministic, Isolated Offline Audio-to-Video Rendering Engine.
//
//   Invariants:
//     · Completely isolated offline Y2KmeterAudioProcessor + ModuleWorkspace
//       (ZERO live playback interference, ZERO main-window GL contention,
//        ZERO RT audio-thread mallocs, ZERO mutation of user theme/skin/layout);
//     · Exact rational Bresenham sample stepping per video frame
//       (0 sample drift across 30/60fps & 44.1k/48k/96kHz; A/V sync <= 1ms);
//     · Pure juce::SoftwareImageType rendering (zero Direct2D, zero Image::rescaled);
//     · Dedicated joinable encoder worker thread (ZERO .detach(), instant Cancel < 500ms);
//     · Zero extra full-screen watermarks (strictly WYSIWYG — reuses user's canvas);
//     · Zero Steamworks headers or symbols.
// ============================================================================

#include <JuceHeader.h>

#include "source/export/Mp4VideoEncoder.h"
#include "source/ui/PinkXPStyle.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class Y2KmeterAudioProcessor;
class ModuleWorkspace;

namespace y2k::video_export
{

constexpr int kExportTargetSampleRate = 48000;

struct LoadedExportAudio
{
    juce::String            displayName;
    juce::File              sourceFile;
    bool                    isBuiltInDemo              = false;
    bool                    wasTruncatedToMaxDuration  = false;
    int                     sampleRate                 = kExportTargetSampleRate;
    int                     originalRate    = kExportTargetSampleRate;
    int                     originalChannels = 2;
    int64_t                 numSamples      = 0;
    double                  durationSeconds = 0.0;
    juce::AudioBuffer<float> stereoPcm;      // Always stereo (2 ch) at kExportTargetSampleRate (48000 Hz)
    std::vector<float>      waveformPeaks;   // 160 normalized [0..1] peaks for interactive trim bar

    bool isValid() const noexcept
    {
        return numSamples > 0 && stereoPcm.getNumChannels() == 2 && stereoPcm.getNumSamples() == (int) numSamples;
    }
};

// Load WAV / MP3 / FLAC and resample cleanly to 48000 Hz stereo PCM for universal MP4 AAC compatibility.
LoadedExportAudio loadAudioFileForExport (const juce::File& file, juce::String& errorOut);

// Synthesize a vivid, multi-band 128 BPM electronic Y2K breakbeat demo track (kick, snare, hats, chords, arp)
// so users & automated tests can verify 1-click MP4 export without needing external files.
LoadedExportAudio generateBuiltInDemoTrack (double durationSeconds = 5.0);

// Clamp & sanitize [trimStartSec, trimEndSec] against total audio duration.
void clampTrimRange (double totalDurationSec, double& trimStartSec, double& trimEndSec) noexcept;

// Exact rational Bresenham sample boundaries for video frame `frameIndex` (0 sample drift).
inline int64_t frameStartSample (int64_t frameIndex, int sampleRate, int fps) noexcept
{
    return (frameIndex * static_cast<int64_t> (sampleRate)) / juce::jmax (1, fps);
}

inline int64_t frameSampleCount (int64_t frameIndex, int sampleRate, int fps) noexcept
{
    return frameStartSample (frameIndex + 1, sampleRate, fps) - frameStartSample (frameIndex, sampleRate, fps);
}

// Default timestamped MP4 filename: Y2Kmeter_BeatMV_YYYYMMDD_HHMMSS.mp4
juce::String makeDefaultExportVideoFilename (juce::Time now = juce::Time::getCurrentTime());

struct OfflineExportSpec
{
    juce::String         layoutXml;
    juce::Point<int>     sourceCanvasSize { 1108, 610 };
    PinkXP::BackdropMode sourceBackdrop   = PinkXP::BackdropMode::normal;
    bool                 isPluginHost     = false;

    VideoExportFormat    format           = VideoExportFormat::landscape16x9;
    int                  fps              = 60;
    double               trimStartSec     = 0.0;
    double               trimEndSec       = 5.0;

    juce::File           outputFile;
    LoadedExportAudio    audio;
};

struct OfflineExportProgress
{
    bool         running             = false;
    bool         finalizing          = false;
    bool         completed           = false;
    bool         cancelled           = false;
    bool         failed              = false;
    int          currentFrame        = 0;
    int          totalFrames         = 0;
    double       fraction            = 0.0;
    double       etaSeconds          = 0.0;
    juce::String errorMessage;
    juce::File   outputFile;
    bool         usedHardwareEncoder = false;
};

class OfflineVideoExporter
{
public:
    OfflineVideoExporter();
    ~OfflineVideoExporter();

    // Non-blocking interactive lifecycle (call start(), then pumpInteractiveSlice() from a UI timer).
    bool start (const OfflineExportSpec& spec);
    bool pumpInteractiveSlice (double maxWallMs = 14.0);
    void cancel();

    // Blocking headless lifecycle (used by CTest & --test-export-video-out CLI).
    OfflineExportProgress runBlocking (const OfflineExportSpec& spec,
                                       std::function<void (const OfflineExportProgress&)> onProgress = nullptr);

    OfflineExportProgress getProgress() const;
    bool                  isRunning() const noexcept;
    std::thread::id       getEncoderWorkerThreadIdForTest() const noexcept { return encoderWorkerThreadId_; }

private:
    struct QueuedFrame
    {
        int64_t              frameIndex       = 0;
        int64_t              audioStartSample = 0;
        juce::Image          rgbFrame;
        std::vector<int16_t> pcm16Stereo;
    };

    bool initializeOfflineWorkspace (const OfflineExportSpec& spec, juce::String& errorOut);
    void runTrimPreRollWarmup();
    void renderNextFrameAndEnqueue();
    void renderSingleFrameInto (juce::Image& dst);
    void encoderWorkerLoop();
    void stopAndJoinWorker (bool abortEncoder);
    void teardownOfflineWorkspace();

    OfflineExportSpec                        spec_;
    Mp4EncoderConfig                         pendingEncCfg_;
    int                                      outW_             = 1920;
    int                                      outH_             = 1080;
    int64_t                                  trimStartSample_  = 0;
    int64_t                                  trimEndSample_    = 0;
    int                                      totalFrames_      = 0;
    int                                      producedFrames_   = 0;
    double                                   simTimeSec_       = 0.0;
    double                                   simTimeOffsetSec_ = 0.0;
    double                                   startWallSec_     = 0.0;

    // Pre-computed static showcase mat background (painted once per export for maximum speed!)
    juce::Image                              staticBackdrop_;
    juce::Rectangle<int>                     canvasDrawRc_;
    float                                    canvasDrawScale_  = 1.0f;
    bool                                     drawFrameBezel_   = false;
    bool                                     usedLightMat_     = false;
    juce::Rectangle<int>                     bezelFrameRc_;

    std::unique_ptr<Y2KmeterAudioProcessor>  offlineProc_;
    std::unique_ptr<ModuleWorkspace>         offlineWorkspace_;
    juce::AudioBuffer<float>                 scratchAudioBuf_;
    juce::MidiBuffer                         emptyMidi_;

    Mp4VideoEncoder                          encoder_;
    std::thread                              encoderThread_;
    std::thread::id                          encoderWorkerThreadId_ {};
    std::mutex                               openMutex_;
    std::condition_variable                  openCv_;
    bool                                     openReady_        = false;
    bool                                     openSucceeded_    = false;
    std::mutex                               queueMutex_;
    std::condition_variable                  queueCv_;
    std::deque<QueuedFrame>                  pendingQueue_;
    bool                                     producerFinished_ = false;
    std::atomic<bool>                        cancelRequested_  { false };
    std::atomic<bool>                        workerFailed_     { false };
    std::atomic<bool>                        running_          { false };
    std::atomic<bool>                        finalizing_       { false };
    std::atomic<bool>                        completed_        { false };
    std::atomic<bool>                        cancelled_        { false };
    std::atomic<int>                         encodedFrames_    { 0 };
    std::atomic<bool>                        usedHwEncoder_    { false };
    mutable std::mutex                       errorMutex_;
    juce::String                             lastError_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OfflineVideoExporter)
};

} // namespace y2k::video_export
