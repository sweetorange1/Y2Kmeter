#pragma once

// ============================================================================
// source/ui/ExportVideoDialog.h
//   P08 "WYSIWYG One-Click Beat Visual MV Exporter" — 3-Step Minimal Dialog
//   (ExportVideoContent + ExportVideoDialog).
//
//   Charter & PRD v2.0 invariants:
//     · Strict WYSIWYG: zero extra song-title/cover form fields, zero extra
//       full-screen watermarks (reuses user's live workspace + TrackCard);
//     · All controls unified via PinkXP::Craft::drawControlChrome (0px hard
//       corners on Pixel XP, skin-consistent corners on Modern/Glass);
//     · Step 1: Drag-and-drop all 16+ audio formats + Browse + [5s Demo Track]
//               + <1ms header probe + async cancellable waveform peak scan
//               + adaptive light/dark high-contrast (>= 4.5:1) waveform trim;
//     · Step 2: 16:9 | 9:16 | 1:1 + 1080p/2K/4K + 30/60/120 fps + remembered
//               settings + transparent-backdrop matte notice;
//     · Step 3: Live progress bar (% + frames + ETA) + [Export MP4] / [Cancel]
//               + inline abort confirmation overlay while export is running
//               + [Open Output Folder] on completion;
//     · 100% & 150% DPI zero-clipping in ZH & EN, zero live workspace mutation.
// ============================================================================

#include <JuceHeader.h>

#include "source/export/OfflineVideoExporter.h"
#include "source/ui/HoverHelp.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace y2k::video_export
{

struct ExportVideoWorkspaceSnapshot
{
    juce::String                        layoutXml;
    juce::Point<int>                    canvasSize        { 1108, 610 };
    PinkXP::BackdropMode                backdropMode      = PinkXP::BackdropMode::normal;
    bool                                isPluginHost      = false;
    bool                                pureMeterMode     = false;
    float                               inputGainDb       = 0.0f;
    int                                 fftSize           = 0;
    std::vector<FloatingModuleSnapshot> floatingModules;
    bool                                hasWinampSnapshot = false;
    WinampModule::OfflineExportState    winampSnapshot;
    MilkdropFrameProvider               milkdropFrameProvider;
    MilkdropAsyncProvider               milkdropAsyncProvider;
    std::function<void()>               onMilkdropExportStarted;
    std::function<void()>               onMilkdropExportFinished;
    juce::Image                         liveMilkdropSnapshot;
};

struct ExportVideoCallbacks
{
    std::function<ExportVideoWorkspaceSnapshot()> queryWorkspaceSnapshot;
    std::function<void()>                         requestLiveMilkdropSnapshot;
    std::function<void()>                         onCloseRequested;
    std::function<void (const juce::String&)>     onStatusFeedback;
};

class ExportVideoContent final : public juce::Component,
                                 public juce::FileDragAndDropTarget,
                                 public juce::TooltipClient,
                                 private juce::Timer
{
public:
    explicit ExportVideoContent (ExportVideoCallbacks callbacks = {});
    ~ExportVideoContent() override;

    juce::Point<int> computeRequiredSize() const;

    bool loadAudioFile (const juce::File& file);
    void loadDemoTrack (double durationSec = 5.0);
    void setFormat (VideoExportFormat fmt);
    void setResolution (VideoExportResolution res);
    void setFps (int fps);
    void setTrimRange (double startSec, double endSec);
    void applyQuickClipDuration (double secondsOrZeroForFull);
    void startExportToFile (const juce::File& destFile);
    void cancelExport(); // Direct programmatic cancel for C++ callers & destructors
    void requestAbortExportConfirmation (bool closeDialogAfterAbort = false);
    void persistLastUsedExportSettings() const;
    static void clearPersistedExportSettingsForTest();
    juce::String buildSuggestedExportFilename() const;
    void refreshIdlePreview (bool requestFreshMilkdrop = false);
    void updateLiveMilkdropSnapshot (juce::Image snapshot);
    void refreshLanguageAndTheme();

    bool isExportRunning() const noexcept           { return exporter_.isRunning(); }
    bool isIdleTimerRunningForTest() const noexcept { return isTimerRunning(); }

    // #07: Abort confirmation overlay test hooks
    bool isAbortConfirmVisibleForTest() const noexcept { return abortConfirmVisible_; }
    void confirmAbortExportForTest();
    void dismissAbortConfirmForTest();
    juce::Rectangle<int> getContinueExportButtonBoundsForTest() const noexcept { return abortContinueBtnRc_; }
    juce::Rectangle<int> getAbortConfirmButtonBoundsForTest() const noexcept   { return abortConfirmBtnRc_; }

    // #08 & #09 & #10 test hooks
    bool         isWaveformScanningForTest() const noexcept { return waveformScanRunning_; }
    bool         waitForWaveformScanForTest (int timeoutMs = 4000);
    juce::String getSuggestedExportFilenameForTest() const  { return buildSuggestedExportFilename(); }
    juce::String getFramingTipTextForTest() const           { return computeFramingTipText(); }

    // Top-level window drag hooks
    std::function<void (const juce::MouseEvent&)> onTitleDragStart;
    std::function<void (const juce::MouseEvent&)> onTitleDragMove;

    // juce::Component
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;
    juce::String getTooltip() override;

    // juce::FileDragAndDropTarget
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    // Automated verification & screenshot helpers
    juce::Rectangle<int> getBrowseButtonBoundsForTest() const noexcept         { return browseBtnRc_; }
    juce::Rectangle<int> getDemoButtonBoundsForTest() const noexcept           { return demoBtnRc_; }
    juce::Rectangle<int> getWaveformBoundsForTest() const noexcept             { return waveformRc_; }
    juce::Rectangle<int> getFormatButtonBoundsForTest (VideoExportFormat fmt) const;
    juce::Rectangle<int> getResolutionButtonBoundsForTest (VideoExportResolution res) const;
    juce::Rectangle<int> getFpsButtonBoundsForTest (int fps) const;
    VideoExportFormat     getFormatForTest() const noexcept                    { return format_; }
    VideoExportResolution getResolutionForTest() const noexcept                { return resolution_; }
    int                   getFpsForTest() const noexcept                       { return fps_; }
    double                getTrimStartSecForTest() const noexcept              { return trimStartSec_; }
    double                getTrimEndSecForTest() const noexcept                { return trimEndSec_; }
    juce::Rectangle<int> getExportButtonBoundsForTest() const noexcept         { return exportBtnRc_; }
    juce::Rectangle<int> getOpenFolderButtonBoundsForTest() const noexcept     { return openFolderBtnRc_; }
    juce::Rectangle<int> getPreviewWellBoundsForTest() const noexcept          { return previewWellRc_; }
    juce::Rectangle<int> getRefreshPreviewButtonBoundsForTest() const noexcept { return refreshPreviewBtnRc_; }
    const juce::Image&   getDisplayedPreviewImageForTest() const noexcept      { return displayedPreview_; }
    juce::String         getWindowTitleTextForTest() const;
    juce::String         getStatusTextForTest() const;
    juce::String         getExportButtonTextForTest() const;
    juce::String         getRefreshPreviewButtonTextForTest() const;
    void                 setHoveredIdForTest (const juce::String& id)          { hoveredId_ = id; }
    void setVisualProgressOverrideForTest (bool active, int curFrame, int totalFrames, double etaSec, bool hwEncoder = true);
    void setVisualCompletedOverrideForTest (const juce::String& fileName, int totalFrames);

    // Stage 2 Req 1: Synchronous peer paint flush & painted progress telemetry for CTests
    uint64_t getPaintCountForTest() const noexcept                { return paintCount_; }
    uint64_t getSynchronousPeerFlushCountForTest() const noexcept { return synchronousPeerFlushCount_; }
    double   getLastPaintWallMsForTest() const noexcept           { return lastPaintWallMs_; }
    double   getLastPaintedProgressForTest() const noexcept       { return lastPaintedProgressFraction_; }
    int      getLastPaintedPercentForTest() const noexcept        { return lastPaintedPercent_; }
    int      getLastPaintedCurrentFrameForTest() const noexcept   { return lastPaintedCurrentFrame_; }
    void     resetPaintTelemetryForTest() noexcept
    {
        paintCount_                  = 0;
        synchronousPeerFlushCount_   = 0;
        lastPaintWallMs_             = 0.0;
        lastPaintedProgressFraction_ = 0.0;
        lastPaintedPercent_          = -1;
        lastPaintedCurrentFrame_     = -1;
    }

private:
    enum class DragHandle { none, start, end, span };

    enum class StatusKind
    {
        wysiwygHint,
        audioLoadError,
        audioLoaded,
        audioLoadedTruncated,
        demoLoaded,
        exportStarting,
        exportStartError,
        exportRunningHw,
        exportRunningSw,
        exportFinalizing,
        exportComplete,
        exportCancelled,
        exportFailed
    };

    struct LivePreviewMailbox
    {
        std::mutex  mtx;
        juce::Image frame;
        double      timeSec = 0.0;
        bool        dirty   = false;
    };

    struct FormatBtn { VideoExportFormat fmt;     juce::Rectangle<int> bounds; };
    struct ResBtn    { VideoExportResolution res; juce::Rectangle<int> bounds; };
    struct FpsBtn    { int fps;                   juce::Rectangle<int> bounds; };
    struct ClipBtn   { double sec;                juce::Rectangle<int> bounds; };

    void timerCallback() override;
    void flushPendingPeerRepaintIfDue (bool forceNow = false);
    void rebuildLayout();
    void rebuildAbortOverlayLayout();
    void rebuildPreviewScaleCache();
    void loadPersistedExportSettings();
    void startAsyncWaveformScan (const juce::File& file, double maxDurationSec);
    void cancelAsyncWaveformScan();
    bool isSourceBackdropTransparent() const noexcept;
    juce::String resolveStatusNote() const;
    juce::String computeStyleLanguageKey() const;
    void openAudioFileChooser();
    void openExportSaveChooser();
    void openOutputFolder();
    juce::String computeFramingTipText() const;
    double xToSeconds (int x) const noexcept;
    int    secondsToX (double sec) const noexcept;
    static juce::String formatTimestamp (double sec);

    ExportVideoCallbacks callbacks_;
    OfflineVideoExporter exporter_;
    std::shared_ptr<LivePreviewMailbox> livePreviewMailbox_ { std::make_shared<LivePreviewMailbox>() };

    LoadedExportAudio     audio_;
    double                trimStartSec_ = 0.0;
    double                trimEndSec_   = 0.0;
    VideoExportFormat     format_       = VideoExportFormat::landscape16x9;
    VideoExportResolution resolution_   = VideoExportResolution::p2k;
    int                   fps_          = 60;
    juce::File            lastExportedFile_;

    // Async background waveform peak scan state (#08)
    std::thread           waveformScanThread_;
    std::atomic<bool>     waveformScanCancel_    { false };
    std::atomic<bool>     waveformScanThreadDone_{ true };
    bool                  waveformScanRunning_   = false;
    int                   waveformScanPercent_   = 0;
    uint64_t              waveformScanGen_       = 0;
    std::mutex            waveformResultMutex_;
    std::vector<float>    waveformPendingPeaks_;

    // Snapshot backdrop state (#10-dialog)
    PinkXP::BackdropMode  cachedSourceBackdrop_    = PinkXP::BackdropMode::normal;
    bool                  hasCachedSourceBackdrop_ = false;

    // Inline abort confirmation overlay state (#07)
    bool                  abortConfirmVisible_       = false;
    bool                  closeDialogAfterAbort_     = false;
    juce::Rectangle<int>  abortCardRc_;
    juce::Rectangle<int>  abortContinueBtnRc_;
    juce::Rectangle<int>  abortConfirmBtnRc_;

    StatusKind            statusKind_      = StatusKind::wysiwygHint;
    juce::String          statusDetail_;
    bool                  statusIsSuccess_ = false;
    bool                  statusIsError_   = false;
    bool                  fileDragHover_   = false;

    // Live / Idle WYSIWYG preview state
    juce::Image           latestLiveMilkdropSnapshot_;
    juce::Image           displayedPreview_;
    juce::Image           previewScaledCache_;
    juce::Rectangle<int>  previewDrawRc_;
    double                livePreviewTimeSec_     = 0.0;
    bool                  previewCompletedState_  = false;
    juce::String          lastPreviewStyleLangKey_;

    // Test-only visual progress / completed overrides (for deterministic screenshots)
    bool                  visualProgressOverride_  = false;
    bool                  visualCompletedOverride_ = false;
    int                   overrideCurFrame_        = 0;
    int                   overrideTotalFrames_     = 300;
    double                overrideEtaSec_          = 0.0;
    bool                  overrideHwEncoder_       = true;
    juce::String          overrideCompletedFile_;

    // Layout rects
    juce::Rectangle<int>  titleBarRc_;
    juce::Rectangle<int>  closeBtnRc_;
    juce::Rectangle<int>  step1CardRc_;
    juce::Rectangle<int>  audioRowRc_;
    juce::Rectangle<int>  browseBtnRc_;
    juce::Rectangle<int>  demoBtnRc_;
    juce::Rectangle<int>  waveformRc_;
    juce::Rectangle<int>  trimBarRc_;
    juce::Rectangle<int>  trimHintRc_;
    juce::Rectangle<int>  trimReadoutRc_;
    juce::Rectangle<int>  step2CardRc_;
    juce::Rectangle<int>  framingTipRc_;
    juce::Rectangle<int>  step3CardRc_;
    juce::Rectangle<int>  progressBarRc_;
    juce::Rectangle<int>  statusStripRc_;
    juce::Rectangle<int>  footerRc_;
    juce::Rectangle<int>  exportBtnRc_;
    juce::Rectangle<int>  openFolderBtnRc_;
    juce::Rectangle<int>  previewCardRc_;
    juce::Rectangle<int>  previewHeaderRc_;
    juce::Rectangle<int>  refreshPreviewBtnRc_;
    juce::Rectangle<int>  previewWellRc_;
    juce::Rectangle<int>  previewMetaRc_;

    std::vector<ClipBtn>   clipBtns_;
    std::vector<FormatBtn> formatBtns_;
    std::vector<ResBtn>    resBtns_;
    std::vector<FpsBtn>    fpsBtns_;

    double                lastDialogInteractionSec_ = -100.0;
    juce::String          hoveredId_;
    juce::String          pressedId_;
    DragHandle            activeTrimDrag_     = DragHandle::none;
    double                spanDragAnchorSec_  = 0.0;
    double                spanDragInitStart_  = 0.0;
    double                spanDragInitLen_    = 0.0;
    bool                  draggingTitleBar_   = false;

    // Deterministic 30 Hz synchronous peer repaint state & test telemetry
    double                lastPaintWallMs_             = 0.0;
    double                lastPaintedProgressFraction_ = 0.0;
    int                   lastPaintedPercent_          = -1;
    int                   lastPaintedCurrentFrame_     = -1;
    int                   lastPaintedStatusKind_       = -1;
    bool                  lastPaintedFinalizing_       = false;
    bool                  lastPaintedCompleted_        = false;
    bool                  inSynchronousPeerFlush_      = false;
    uint64_t              paintCount_                  = 0;
    uint64_t              synchronousPeerFlushCount_   = 0;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportVideoContent)
};

class ExportVideoDialog final : public juce::DocumentWindow
{
public:
    ExportVideoDialog (juce::Rectangle<int> anchorScreenBounds,
                       ExportVideoCallbacks callbacks);
    ~ExportVideoDialog() override;

    ExportVideoContent* getExportVideoContent() const noexcept { return content_; }
    void refreshLanguageAndTheme();
    void updateLiveMilkdropSnapshot (juce::Image snapshot);

    // Convenience forwarding test telemetry hooks on top-level DocumentWindow
    uint64_t getPaintCountForTest() const noexcept
    {
        return content_ != nullptr ? content_->getPaintCountForTest() : 0;
    }
    uint64_t getSynchronousPeerFlushCountForTest() const noexcept
    {
        return content_ != nullptr ? content_->getSynchronousPeerFlushCountForTest() : 0;
    }
    double getLastPaintedProgressForTest() const noexcept
    {
        return content_ != nullptr ? content_->getLastPaintedProgressForTest() : 0.0;
    }
    int getLastPaintedPercentForTest() const noexcept
    {
        return content_ != nullptr ? content_->getLastPaintedPercentForTest() : -1;
    }
    int getLastPaintedCurrentFrameForTest() const noexcept
    {
        return content_ != nullptr ? content_->getLastPaintedCurrentFrameForTest() : -1;
    }

    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds);

    ExportVideoContent*    content_ = nullptr;
    std::unique_ptr<Y2KTooltipWindow> tooltipWindow_;
    juce::Rectangle<int>   anchorScreenBounds_;
    juce::ComponentDragger dragger_;
    std::function<void()>  onCloseRequested_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportVideoDialog)
};

// Full-window gray-out & input-lock shield mounted over PluginEditor and FloatingModuleWindows
// while video export is running (matching MilkdropModule's EXPORT LOCK visual craft).
class VideoExportBusyShield final : public juce::Component
{
public:
    explicit VideoExportBusyShield (std::function<void()> onClickedBringDialogToFront = {});
    ~VideoExportBusyShield() override = default;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    std::function<void()> onClicked_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VideoExportBusyShield)
};

} // namespace y2k::video_export
