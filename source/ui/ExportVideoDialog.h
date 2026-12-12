#pragma once

// ============================================================================
// source/ui/ExportVideoDialog.h
//   P08 "WYSIWYG One-Click Beat Visual MV Exporter" — 3-Step Minimal Dialog
//   (ExportVideoContent + ExportVideoDialog).
//
//   Charter & PRD v2.0 invariants:
//     · Strict WYSIWYG: zero extra song-title/cover form fields, zero extra
//       full-screen watermarks (reuses user's live workspace + TrackCard);
//     · Hard 2px borders, 0px corners, zero smooth gradients, Software renderer;
//     · Step 1: Drag-and-drop WAV/MP3/FLAC + Browse + 1-click [5s Demo Track]
//               + interactive waveform Start/End trim handles + Full/15s/30s/60s;
//     · Step 2: 16:9 (1920x1080) | 9:16 (1080x1920) | 1:1 (1080x1080) + 30/60 fps;
//     · Step 3: Live progress bar (% + frames + ETA) + [Export MP4] / [Cancel]
//               + [Open Folder] on completion;
//     · 100% & 150% DPI zero-clipping in ZH & EN, zero live workspace mutation.
// ============================================================================

#include <JuceHeader.h>

#include "source/export/OfflineVideoExporter.h"
#include "source/ui/HoverHelp.h"

#include <functional>
#include <memory>
#include <vector>

namespace y2k::video_export
{

struct ExportVideoWorkspaceSnapshot
{
    juce::String                        layoutXml;
    juce::Point<int>                    canvasSize        { 1108, 610 };
    PinkXP::BackdropMode                backdropMode      = PinkXP::BackdropMode::normal;
    bool                                isPluginHost      = false;
    std::vector<FloatingModuleSnapshot> floatingModules;
    bool                                hasWinampSnapshot = false;
    WinampModule::OfflineExportState    winampSnapshot;
    MilkdropFrameProvider               milkdropFrameProvider;
    MilkdropAsyncProvider               milkdropAsyncProvider;
    std::function<void()>               onMilkdropExportFinished;
};

struct ExportVideoCallbacks
{
    std::function<ExportVideoWorkspaceSnapshot()> queryWorkspaceSnapshot;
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
    void setFps (int fps);
    void setTrimRange (double startSec, double endSec);
    void applyQuickClipDuration (double secondsOrZeroForFull);
    void startExportToFile (const juce::File& destFile);
    void cancelExport();

    bool isExportRunning() const noexcept { return exporter_.isRunning(); }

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
    bool keyPressed (const juce::KeyPress& key) override;
    juce::String getTooltip() override;

    // juce::FileDragAndDropTarget
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    // Automated verification & screenshot helpers
    juce::Rectangle<int> getBrowseButtonBoundsForTest() const noexcept     { return browseBtnRc_; }
    juce::Rectangle<int> getDemoButtonBoundsForTest() const noexcept       { return demoBtnRc_; }
    juce::Rectangle<int> getWaveformBoundsForTest() const noexcept         { return waveformRc_; }
    juce::Rectangle<int> getFormatButtonBoundsForTest (VideoExportFormat fmt) const;
    juce::Rectangle<int> getFpsButtonBoundsForTest (int fps) const;
    juce::Rectangle<int> getExportButtonBoundsForTest() const noexcept     { return exportBtnRc_; }
    juce::Rectangle<int> getOpenFolderButtonBoundsForTest() const noexcept { return openFolderBtnRc_; }
    void setVisualProgressOverrideForTest (bool active, int curFrame, int totalFrames, double etaSec, bool hwEncoder = true);

private:
    enum class DragHandle { none, start, end };

    struct FormatBtn { VideoExportFormat fmt; juce::Rectangle<int> bounds; };
    struct FpsBtn    { int fps;               juce::Rectangle<int> bounds; };
    struct ClipBtn   { double sec;            juce::Rectangle<int> bounds; };

    void timerCallback() override;
    void rebuildLayout();
    void openAudioFileChooser();
    void openExportSaveChooser();
    void openOutputFolder();
    juce::String computeFramingTipText() const;
    double xToSeconds (int x) const noexcept;
    int    secondsToX (double sec) const noexcept;
    static juce::String formatTimestamp (double sec);

    ExportVideoCallbacks callbacks_;
    OfflineVideoExporter exporter_;

    LoadedExportAudio    audio_;
    double               trimStartSec_ = 0.0;
    double               trimEndSec_   = 0.0;
    VideoExportFormat    format_       = VideoExportFormat::landscape16x9;
    int                  fps_          = 60;
    juce::File           lastExportedFile_;

    juce::String         statusNote_;
    bool                 statusIsSuccess_ = false;
    bool                 statusIsError_   = false;
    bool                 fileDragHover_   = false;

    // Test-only visual progress override (renders active progress/ETA/Cancel state cleanly in screenshots)
    bool                 visualProgressOverride_ = false;
    int                  overrideCurFrame_       = 0;
    int                  overrideTotalFrames_    = 300;
    double               overrideEtaSec_         = 0.0;
    bool                 overrideHwEncoder_      = true;

    // Layout rects
    juce::Rectangle<int> titleBarRc_;
    juce::Rectangle<int> closeBtnRc_;
    juce::Rectangle<int> step1CardRc_;
    juce::Rectangle<int> audioRowRc_;
    juce::Rectangle<int> browseBtnRc_;
    juce::Rectangle<int> demoBtnRc_;
    juce::Rectangle<int> waveformRc_;
    juce::Rectangle<int> trimBarRc_;
    juce::Rectangle<int> trimReadoutRc_;
    juce::Rectangle<int> step2CardRc_;
    juce::Rectangle<int> step3CardRc_;
    juce::Rectangle<int> progressBarRc_;
    juce::Rectangle<int> statusStripRc_;
    juce::Rectangle<int> footerRc_;
    juce::Rectangle<int> exportBtnRc_;
    juce::Rectangle<int> openFolderBtnRc_;

    std::vector<ClipBtn>   clipBtns_;
    std::vector<FormatBtn> formatBtns_;
    std::vector<FpsBtn>    fpsBtns_;

    double               lastDialogInteractionSec_ = -100.0;
    juce::String         hoveredId_;
    juce::String         pressedId_;
    DragHandle           activeTrimDrag_   = DragHandle::none;
    bool                 draggingTitleBar_ = false;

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

} // namespace y2k::video_export
