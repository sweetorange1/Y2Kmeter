#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; }
#endif

#include <JuceHeader.h>
#include <functional>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/ModuleWorkspace.h"

#include "source/analysis/RecorderMonitor.h"

// The instrument face is per module. Recording, format and rolling history
// belong to the capture engine shared by all recorder modules.
class RecorderModule : public ModulePanel,
                       private juce::Timer
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
   #endif

public:
    explicit RecorderModule (AnalyserHub& hub);
    ~RecorderModule() override;

    static void setGlobalExportMvHandler (
        std::function<void (juce::Component* sourceModule, const juce::File& savedAudioFile)> handler);

    juce::File getLastSavedAudioFileForTest() const noexcept;
    void       setLastSavedAudioFileForTest (const juce::File& f);
    void       setExportMvEnabled (bool enabled);
    bool       isExportMvEnabled() const noexcept { return exportMvEnabled_; }
    bool       isExportMvButtonVisibleForTest() const noexcept { return exportMvButton.isVisible(); }
    juce::Rectangle<int> getDotHitBoundsForTest() const { return getDotHitBounds(); }
    juce::Rectangle<int> getDotBandBoundsForTest() const
    {
        return computeRects (getContentBounds()).transport;
    }

    AudioRecorder::OutputFormat getOutputFormat() const noexcept { return recorder.getOutputFormat(); }
    void                        setOutputFormat (AudioRecorder::OutputFormat fmt);
    bool                        isTakingForTest() const noexcept { return recorder.isTaking(); }

    juce::ValueTree saveModuleSpecificState() const override;
    void            restoreModuleSpecificState (const juce::ValueTree& state) override;
    void            buildParamDefs (std::vector<ParamDef>& out) const override;
    double          getParamValue  (const juce::String& id) const override;
    void            setParamValue  (const juce::String& id, double v) override;

    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    // Format and record are painted directly, other controls are child components.
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;
    bool      canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const override;
    bool      toyAccepts (juce::Point<int> panelPos) const override;
    bool      toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void      toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

protected:
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override;
    void onMeterOnlyModeChanged (bool enabled) override;

private:
    enum class Display { history = 0, digital, cassette, needles };
    Display display = Display::history;
    Display activeDisplay() const noexcept { return isThemeExclusive() ? Display::needles : display; }
    RecorderMonitor monitor;
    bool meterLive = false;

    // 所有行切片的唯一来源（paint / layout / 命中测试共用，避免位置漂移）
    struct Rects
    {
        juce::Rectangle<int> instrument, transport, dot, time, status, formatChip;
        juce::Rectangle<int> footer, savedCaption, openFolderBtn, exportMvBtn, button, slider, lengthLabel;
    };

    struct FaceLayout
    {
        juce::Rectangle<int> design, control;
        juce::Point<float> origin;
        float scale = 1.f;
    };
    enum class LookbackHit { none, handle, ruler, wind };
    FaceLayout faceLayout (juce::Rectangle<int> instrument) const;
    LookbackHit lookbackHit (juce::Point<int>, const FaceLayout&) const;
    void setLookbackHover (bool);
    void dragLookback (float x);
    bool lookbackHovered = false, draggingLookback = false;
    double dragStartSeconds = 0., secondsPerPixel = 0.;
    float dragStartX = 0.f;

    Rects computeRects (juce::Rectangle<int> contentBounds) const;
    juce::Rectangle<int> getDotHitBounds() const;

    void timerCallback() override;

    void saveNow();
    void toggleTake();
    void updateButtonText();
    void syncChildChromeVisibility();
    bool hasSavedAudioActions() const noexcept;
    bool syncSavedFileFromRecorder();
    void syncFooterActionButtons();
    void openSavedAudioFolder();
    void triggerExportMv();
    void showFormatPopupMenu (juce::Rectangle<int> anchorLocal);

    AudioRecorder& recorder;

    struct CtrlWheelPassThroughSlider final : public juce::Slider
    {
        void paint (juce::Graphics& g) override;
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (ModulePanel::isCtrlWheelModifierDown (e.mods))
            {
                juce::Component::mouseWheelMove (e, w);
                return;
            }
            juce::Slider::mouseWheelMove (e, w);
        }
    };

    CtrlWheelPassThroughSlider durationSlider;
    struct ActionButton final : juce::TextButton
    {
        void paintButton (juce::Graphics&, bool hover, bool down) override;
    };
    ActionButton saveButton, openFolderButton, exportMvButton;

    juce::File   lastSavedAudioFile_;
    juce::File   lastObservedRecorderFile_;
    bool         hasTestSavedFileOverride_ = false;
    bool         exportMvEnabled_          = true;
    bool         formatChipHovered_        = false;

    double       selectedSeconds = 10.0;
    double       lastTakeSeconds = -1.0;
    juce::uint32 lastFilePollMs = 0;
    int lastBuffered = -1;
    juce::String lastStatus;
    bool         lastTaking      = false;

    bool dotHovered        = false;
    bool dotPressed        = false;
    double dotReleasedMs   = -1.0;
    int  themeSubToken     = -1;
    int  chromaRevealToken = -1;

    Display              lastPaintedDisplay_         = Display::history;
    juce::Rectangle<int> lastPaintedInstrument_;
    bool                 lastPaintedInstrumentValid_ = false;
    bool                 lastPaintedHistoryAllZero_  = false;
    int                  lastPaintedHistoryFilled_   = -1;
    bool                 lastPaintedDigitalSilent_   = false;
    int                  lastPaintedDigitalPk0_      = -2;
    int                  lastPaintedDigitalPk1_      = -2;
    float                lastPaintedNeedleL_         = -1.0f;
    float                lastPaintedNeedleR_         = -1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RecorderModule)
};
