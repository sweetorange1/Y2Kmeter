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
//       (0 sample drift across 30/60/120fps & 44.1k/48k/96kHz; A/V sync <= 1ms);
//     · Supports long-form tracks (> 12:00 up to 2 hours / 7200s) via <1ms
//       synchronous header probing, cancellable async waveform peak scanning,
//       and worker-thread windowed [trimStartSec, trimEndSec] decoding;
//     · Pure juce::SoftwareImageType rendering (zero Direct2D, zero Image::rescaled);
//     · Dedicated joinable encoder worker thread (ZERO .detach(), instant Cancel < 500ms);
//     · Zero extra full-screen watermarks (strictly WYSIWYG — reuses user's canvas);
//     · Zero Steamworks headers or symbols.
// ============================================================================

#include <JuceHeader.h>

#include "source/export/Mp4VideoEncoder.h"
#include "source/export/BackgroundVideoReader.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/WinampModule.h"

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
class VirtuPetModule;

namespace y2k::video_export
{

constexpr int    kExportTargetSampleRate     = 48000;
constexpr double kMaxExportTrackDurationSec  = 7200.0; // Up to 2 hours (7200s)
constexpr int    kExportWaveformBins         = 160;

struct LoadedExportAudio
{
    juce::String             displayName;
    juce::File               sourceFile;
    bool                     isBuiltInDemo             = false;
    bool                     wasTruncatedToMaxDuration = false;
    bool                     hasDeferredFileSource     = false; // Header-probed; worker decodes selected [trimStart, trimEnd]
    int                      sampleRate                = kExportTargetSampleRate;
    int                      originalRate              = kExportTargetSampleRate;
    int                      originalChannels          = 2;
    int64_t                  numSamples                = 0;
    double                   durationSeconds           = 0.0;
    int64_t                  pcmWindowOffsetSamples    = 0; // Offset in 48kHz timeline where stereoPcm[0] starts
    juce::AudioBuffer<float> stereoPcm;                     // Always stereo (2 ch) at kExportTargetSampleRate (48000 Hz)
    std::vector<float>       waveformPeaks;                 // 160 normalized [0..1] peaks for interactive trim bar

    bool hasDecodedPcm() const noexcept
    {
        return stereoPcm.getNumChannels() == 2 && stereoPcm.getNumSamples() > 0;
    }

    bool isValid() const noexcept
    {
        if (numSamples <= 0 || durationSeconds <= 0.0)
            return false;
        if (hasDecodedPcm())
            return true;
        return hasDeferredFileSource && sourceFile.existsAsFile();
    }
};

// Load WAV / MP3 / FLAC / M4A / OGG / etc. and resample cleanly to 48000 Hz stereo PCM (supports up to 2 hours / 7200s).
LoadedExportAudio loadAudioFileForExport (const juce::File& file, juce::String& errorOut);

// Fast (<1ms) synchronous header/container metadata probe (duration, sample rate, channels) with ZERO full-file PCM decode.
bool probeAudioFileMetadataForExport (const juce::File& file,
                                      LoadedExportAudio& outMeta,
                                      juce::String& errorOut);

// Cancellable background full-track 160-bin waveform peak scanner (supports tracks up to 2 hours with live 0..1 progress).
bool scanAudioWaveformPeaks (const juce::File& file,
                             double maxDurationSec,
                             std::vector<float>& outPeaks,
                             const std::atomic<bool>& cancelFlag,
                             std::function<void (float progress01)> onProgress = {});

// Decode & resample ONLY the requested [windowStartSec, windowEndSec] window to 48000 Hz stereo PCM (worker-thread safe).
bool decodeAudioWindowForExport (const juce::File& file,
                                 double windowStartSec,
                                 double windowEndSec,
                                 LoadedExportAudio& ioAudio,
                                 const std::atomic<bool>* cancelFlag,
                                 juce::String& errorOut);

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

// Sanitized track-based MP4 filename: <TrackName>_Y2K_<ratio>_<res><fps>.mp4
juce::String makeDefaultExportVideoFilenameForTrack (const juce::String& rawTrackName,
                                                     VideoExportFormat fmt,
                                                     VideoExportResolution res,
                                                     int fps);

struct FloatingModuleSnapshot
{
    ModuleType           type = ModuleType::spectrum;
    juce::Rectangle<int> boundsInCanvas;
    juce::ValueTree      moduleState;
};

// Called once per exported video frame when MilkDrop is present in the layout.
// Returns a SoftwareImageType juce::Image of size (width, height), or an invalid Image to use the beat-reactive software fallback.
using MilkdropFrameProvider = std::function<juce::Image (const float* pcmInterleaved,
                                                         int numFrames,
                                                         int width,
                                                         int height,
                                                         double simTimeSec)>;

enum class MilkdropPollResult : int
{
    ready = 0,
    pending = 1,
    unavailable = 2
};

struct MilkdropFrameRequest
{
    const float* pcmInterleaved = nullptr;
    int          numFrames      = 0;
    int          width          = 0;
    int          height         = 0;
    int          exportFps      = 60;
    double       simTimeSec     = 0.0;
};

// Strictly non-blocking async GPU MilkDrop frame provider (zero blocking executeOnGLThread on Message Thread).
struct MilkdropAsyncProvider
{
    std::function<bool (const MilkdropFrameRequest&)>          submit;
    std::function<MilkdropPollResult (juce::Image& outImage)> poll;
    std::function<void()>                                     cancelPending;

    bool isValid() const noexcept { return static_cast<bool> (submit) && static_cast<bool> (poll); }
};

struct OfflineExportSpec
{
    juce::String                        layoutXml;
    juce::Point<int>                    sourceCanvasSize { 1108, 610 };
    PinkXP::BackdropMode                sourceBackdrop   = PinkXP::BackdropMode::normal;
    bool                                isPluginHost     = false;
    bool                                pureMeterMode    = false;
    float                               inputGainDb      = 0.0f;
    int                                 fftSize          = 0;
    std::vector<FloatingModuleSnapshot> floatingModules;
    bool                                hasWinampSnapshot = false;
    WinampModule::OfflineExportState    winampSnapshot;
    MilkdropFrameProvider               milkdropFrameProvider;
    MilkdropAsyncProvider               milkdropAsyncProvider;
    std::function<void()>               onMilkdropExportStarted;
    std::function<void()>               onMilkdropExportFinished;
    juce::Image                         liveMilkdropSnapshot; // Optional read-only live MilkDrop frame for idle WYSIWYG preview

    // Optional live preview frame callback during active export (throttled ~13fps, called on encoder worker thread)
    std::function<void (juce::Image previewFrame, int currentFrame, int totalFrames, double currentTimeSec)> onPreviewFrame;
    int                                 previewMaxEdge   = 540;

    VideoExportFormat                   format           = VideoExportFormat::landscape16x9;
    VideoExportResolution               resolution       = VideoExportResolution::p2k;
    int                                 fps              = 60; // 30, 60, or 120 (4K capped to 60)
    double                              trimStartSec     = 0.0;
    double                              trimEndSec       = 5.0;

    // Optional background video / static image composited underneath transparent backdrop
    juce::File                          backgroundVideoFile;
    juce::File                          backgroundImageFile;
    BackgroundFit                       backgroundFit    = BackgroundFit::autoFit;
    float                               backgroundDim    = 0.0f;
    bool                                backgroundLoop   = true;
    float                               overlayOpacity   = 1.0f;
    double                              previewTimeSec   = -1.0;
    uint32_t                            videoBitrateBpsOverride = 0; // 0 = recommendedVideoBitrateBps()

    juce::File                          outputFile;
    LoadedExportAudio                   audio;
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
    // Strictly yields immediately when OS user mouse/keyboard input is pending and paints at most
    // 1 lightweight source-canvas frame per slice; all 1080p/2K/4K scaling, matting, NV12 & H.264/AAC run on worker thread.
    bool start (const OfflineExportSpec& spec);
    bool pumpInteractiveSlice (double maxWallMs = 14.0);
    void cancel();

    // Returns true if the OS currently has unread mouse-button/keyboard input or a pending inter-thread SendMessage queued.
    static bool hasPendingOsUserInput() noexcept;

    // Hermetic test override for input-yield starvation testing (-1 = real OS, 0 = false, 1 = forced pending).
    static void setPendingInputOverrideForTest (int mode) noexcept;
    static constexpr int kMaxConsecutiveInputYields = 3;

    // Bug 4 test hook: verify offline workspace & cloned floating panels attach PinkXPLookAndFeel
    static bool verifyOfflineLookAndFeelForTest (const OfflineExportSpec& spec,
                                                 int& outCheckedControls,
                                                 int& outPinkXpControls);

    // Item 2: Fast, isolated single-frame WYSIWYG preview framed in the exact selected output format
    // (16:9 / 9:16 / 1:1) — NEVER starts an encoder and NEVER locks live MilkDrop!
    static juce::Image renderSinglePreviewFrame (const OfflineExportSpec& spec,
                                                 int maxPreviewEdge = 640);

    // Last interactive UI-thread paint duration in milliseconds (for adaptive breathing-gap timer pacing).
    double getLastInteractivePaintMs() const noexcept { return lastInteractivePaintMs_; }
    int    getProducedFramesForTest() const noexcept  { return producedFrames_; }
    int    getConsecutiveInputYieldsForTest() const noexcept { return consecutiveInputYields_; }
    bool   isWaitingForAsyncMilkdropForTest() const noexcept { return mdAsyncPending_; }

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
        juce::Image          srcCanvasFrame;
        std::vector<int16_t> pcm16Stereo;
    };

    struct PendingFrameContext
    {
        int                  frameIndex       = 0;
        int64_t              audioStartSample = 0;
        double               simTimeSec       = 0.0;
        std::vector<int16_t> pcm16Stereo;
        std::vector<float>   frameL;
        std::vector<float>   frameR;
        std::vector<float>   pcmInterleaved;
        int                  frameSamps       = 0;
        int                  mdWidth          = 0;
        int                  mdHeight         = 0;
    };

    bool initializeOfflineWorkspace (const OfflineExportSpec& spec, juce::String& errorOut);
    void prepareTrimPreRollWarmup();
    bool stepTrimPreRollWarmup (int maxSteps);
    void prepareFrameDspAndWinamp (int fIdx, PendingFrameContext& ctx);
    void finishAndEnqueueFrame (PendingFrameContext& ctx, const juce::Image& milkdropImg);
    void renderNextFrameAndEnqueue();
    void renderSourceCanvasFrameInto (juce::Image& dst);
    void compositeSourceOntoOutputFrame (const juce::Image& srcCanvas,
                                         juce::Image& outFullFrame,
                                         const juce::Image* dynamicBackdrop = nullptr) const;
    void encoderWorkerLoop();
    void stopAndJoinWorker (bool abortEncoder);
    void teardownOfflineWorkspace (bool invokeExportFinishedCallback = true);

    OfflineExportSpec                        spec_;
    Mp4EncoderConfig                         pendingEncCfg_;
    int                                      srcW_             = 1108;
    int                                      srcH_             = 610;
    int                                      outW_             = 1920;
    int                                      outH_             = 1080;
    int64_t                                  trimStartSample_  = 0;
    int64_t                                  trimEndSample_    = 0;
    int64_t                                  warmStartSample_  = 0;
    int64_t                                  warmTotalSamples_ = 0;
    int                                      warmTotalFrames_  = 0;
    int                                      warmFramesDone_   = 0;
    bool                                     warmupPrepared_   = false;
    int                                      totalFrames_      = 0;
    int                                      producedFrames_   = 0;
    double                                   simTimeSec_       = 0.0;
    double                                   simTimeOffsetSec_ = 0.0;
    double                                   startWallSec_     = 0.0;
    double                                   lastInteractivePaintMs_ = 0.0;
    int                                      consecutiveInputYields_ = 0;
    bool                                     mdAsyncPending_   = false;
    double                                   mdPendingSinceMs_ = 0.0;
    // 导出期 MilkDrop 自适应降采样：按 submit→ready 的实测耗时把请求尺寸降档
    //   （1/2、1/4）。弱 GPU（Intel iGPU）+ 重 warp shader 预设下，3840x2160 的
    //   projectM 单帧要几百毫秒到数秒，不降档时每帧都会撞等待超时、只能反复丢帧，
    //   表现为"导出一晚上也完成不了"。
    int                                      mdExportDownscale_   = 1;
    double                                   mdFrameMsEma_        = 0.0;
    double                                   mdLastFrameMs_       = 0.0;
    int                                      mdDownscaleCooldown_ = 0;
    int                                      mdSlowStreak_        = 0;
    int                                      mdFastStreak_        = 0;
    int                                      mdTimeoutStreak_     = 0;
    bool                                     mdAsyncDisabled_     = false;
    void noteMilkdropExportFrameMs (double frameMs, bool timedOut);
    int  milkdropExportRequestWidth (int reqW) const noexcept;
    int  milkdropExportRequestHeight (int reqH) const noexcept;
    double milkdropWaitTimeoutMs() const noexcept;
    PendingFrameContext                      pendingFrameCtx_;

    // Deferred worker-thread windowed audio decode state (#08: tracks > 12:00 up to 2 hours)
    double                                   pendingDecodeStartSec_ = 0.0;
    double                                   pendingDecodeEndSec_   = 0.0;
    std::atomic<bool>                        audioDecodeReady_      { true };
    LoadedExportAudio                        workerDecodedAudio_;

    // Pre-computed static showcase mat background & module-display-area backdrop (painted once per export!)
    juce::Image                              staticBackdrop_;
    juce::Image                              cachedCanvasBackdrop_;
    juce::Rectangle<int>                     canvasDrawRc_;
    float                                    canvasDrawScale_  = 1.0f;
    bool                                     drawFrameBezel_   = false;
    bool                                     usedLightMat_     = false;
    bool                                     isGreenScreenMat_ = false;
    juce::Colour                             bezelInnerCol_    { 0xffff4fb5 };
    juce::Colour                             bezelOuterCol_    { 0xff1a0c16 };
    juce::Rectangle<int>                     bezelFrameRc_;

    std::unique_ptr<Y2KmeterAudioProcessor>  offlineProc_;
    std::unique_ptr<ModuleWorkspace>         offlineWorkspace_;
    std::vector<WinampModule*>               offlineWinampPanels_;
    std::vector<ModulePanel*>                offlineMilkdropPanels_;
    std::vector<VirtuPetModule*>             offlineVirtuPetPanels_;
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
    std::vector<juce::Image>                 freeCanvasPool_;
    std::vector<std::vector<int16_t>>        freePcmPool_;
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
