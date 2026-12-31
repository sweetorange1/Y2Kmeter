#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include <array>
#include <memory>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/analysis/HarmonicPitchEngine.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/HoldSlowMo.h"

// ==========================================================
// HarmonicRollModule ("Transcriber")
//
// Powered by y2k::harmonic::HarmonicPitchEngine (16384-pt Blackman-Harris FFT
// + YIN CMNDF sub-bass lock + Klapuri iterative polyphonic harmonic subtraction).
// Independent of toolbar FFT Size -- consumes continuous PCM from AnalyserHub::Oscilloscope.
//
// Three independently toggleable sub-views (all 3 ON by default, same UX as PhaseModule):
//   - Piano Roll   (itemRoll)  : Vertical keyboard (A0..C7) + scrolling note ribbons + chord badge
//   - Chroma Wheel (itemWheel) : 12-spoke Circle-of-Fifths mandala + chord constellation
//   - Tuner        (itemTuner) : Sub-cent chromatic LED strobe bar (-50c..+50c) + pitch trace
// ==========================================================
class HarmonicRollModule : public GlDirectModuleBase,
                           public AnalyserHub::FrameListener
{
public:
    enum class OctaveRange
    {
        full  = 0, // A0..C7 (76 semitones)
        bass  = 1, // A0..B3 (39 semitones, 808 / bass focus)
        mid   = 2, // C2..B5 (48 semitones, chords / keys)
        vocal = 3  // C3..C7 (49 semitones, vocal / lead)
    };

    enum class ColorMode
    {
        pitch     = 0, // 12-tone chromatic color wheel
        theme     = 1, // Current Y2KMeter theme ramp
        dual      = 2, // Dual-accent vivid contrast
        heat      = 3, // Unified thermal ramp
        miniMeter = 4, // MiniMeter indigo-magenta neon
        magma     = 5, // Perceptual Magma
        inferno   = 6, // Perceptual Inferno
        plasma    = 7, // Perceptual Plasma
        ice       = 8, // Arctic Ice cyan
        viridis   = 9, // Perceptual Viridis
        mono      = 10, // Studio OLED monochrome
        rainbow   = 11
    };
    static constexpr int kNumColorModes = 12;

    static constexpr int kMinMidi      = y2k::harmonic::kMinMidi;
    static constexpr int kNumSemitones = y2k::harmonic::kNumNotes;
    static constexpr int kHistoryCols  = 180;
    static constexpr int kTunerHistLen = 200;

    explicit HarmonicRollModule (AnalyserHub& hub);
    ~HarmonicRollModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void mouseMove (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    bool canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const override;

    // ---- Toybox 与可弹奏钢琴键交互 ----
    enum class ToyZone : int
    {
        pianoKey = 0,
        roll     = 1,
        wheel    = 2,
        tuner    = 3
    };

    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;
    void onToyInteractionEnabledChanged (bool enabled) override;

    int  hitTestPianoKey (juce::Point<int> localPos,
                          juce::Rectangle<float>* outKeyRect  = nullptr,
                          juce::Rectangle<float>* outLaneRect = nullptr) const noexcept;
    int  hitTestWheelPitchClass (juce::Point<int> localPos) const noexcept;
    void pressPianoKey (int midi);
    void releasePianoKey();
    int  getPressedKeyMidi() const noexcept { return pressedKeyMidi; }
    bool isHoldFreezeActive() const noexcept { return holdFreeze.active; }
    float getKeyPressFlashForTest (int midi) const noexcept
    {
        const int idx = midi - kMinMidi;
        return (idx >= 0 && idx < kNumSemitones) ? keyPressFlash[(size_t) idx] : 0.0f;
    }
    void  feedAnalysisFrameForTest (const AnalyserHub::FrameSnapshot& frame) { updateAnalysis (frame, false); }
    void  buildPianoRollVertsForTest (std::vector<float>& v, juce::Rectangle<int> pane) const { buildPianoRollVerts (v, pane); }
    float getRollColAccumForTest() const noexcept { return rollColAccum; }
    int   getRollWriteColForTest() const noexcept { return rollWriteCol; }
    float getNoteSmoothForTest (int midi) const noexcept
    {
        const int idx = midi - kMinMidi;
        return (idx >= 0 && idx < kNumSemitones) ? noteSmooth[(size_t) idx] : 0.0f;
    }

    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

protected:
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return canvasBounds(); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
   #endif
    struct PaneRects
    {
        juce::Rectangle<int> roll;
        juce::Rectangle<int> wheel;
        juce::Rectangle<int> tuner;
        juce::Rectangle<int> divPrimary;   // Optional 1px divider between primary split
        juce::Rectangle<int> divSecondary; // Optional 1px divider between secondary split
    };

    juce::Rectangle<int> canvasBounds() const;
    juce::Rectangle<int> canvasFromContent (juce::Rectangle<int> content) const;
    PaneRects computePaneRects (juce::Rectangle<int> canvas) const noexcept;
    void getVisibleMidiBounds (int& loMidi, int& hiMidi) const noexcept;
    void updateAnalysis (const AnalyserHub::FrameSnapshot& frame, bool useAsyncWorker = true);
    void ensureNoteColorLut() const noexcept;
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;
    void buildPianoRollVerts   (std::vector<float>& v, juce::Rectangle<int> pane) const;
    void buildChromaWheelVerts (std::vector<float>& v, juce::Rectangle<int> pane) const;
    void buildTunerVerts       (std::vector<float>& v, juce::Rectangle<int> pane) const;

    void paintRollOverlay  (juce::Graphics& g, juce::Rectangle<int> pane) const;
    void paintWheelOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const;
    void paintTunerOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const;

    juce::Colour noteColour (int midi, float energy01) const noexcept;
    static juce::String midiToName (int midi);

    AnalyserHub& hub;

    // Harmonic pitch DSP engine (independent of toolbar FFT size)
    // Live onFrame() offloads heavy FFT/YIN/Klapuri to asyncWorker_ (0ms UI-thread DSP);
    // synchronous `engine` is kept lazily for deterministic test/sync fallback.
    struct AsyncAnalysisWorker;
    std::unique_ptr<AsyncAnalysisWorker> asyncWorker_;
    y2k::harmonic::HarmonicPitchEngine   engine;
    y2k::harmonic::AnalysisOutput        lastResult;
    double       preparedSampleRate = 0.0;
    juce::uint64 lastOscTotal       = 0;
    bool         hasOscCursor       = false;
    float        analysisTimerSec   = 0.0f;
    uint64_t     consumedAsyncGen_  = 0;

    // 16Hz overlay dirty tracking for requestGlFrameOnly()
    struct OverlayStateSig
    {
        juce::uint32 appearanceGen   = 0;
        juce::String label;
        juce::String subLabel;
        int          rootPc          = -1;
        bool         tunerValid      = false;
        int          tunerMidi       = -1;
        int          tunerCentHalf   = 0;
        int          tunerFreqFifth  = 0;
        uint16_t     wheelMask       = 0;
        int          pressedKey      = -1;
        int          hoveredKey      = -1;
        int          lastPlayedKey   = -1;
        int          keyBadgeQ       = 0;
        bool         hoverActive     = false;
        int          hoverX          = 0;
        int          hoverY          = 0;
        uint8_t      flags           = 0;
        uint8_t      colorModeIdx    = 0;

        bool operator== (const OverlayStateSig& o) const noexcept
        {
            return appearanceGen == o.appearanceGen
                && rootPc == o.rootPc
                && tunerValid == o.tunerValid
                && tunerMidi == o.tunerMidi
                && tunerCentHalf == o.tunerCentHalf
                && tunerFreqFifth == o.tunerFreqFifth
                && wheelMask == o.wheelMask
                && pressedKey == o.pressedKey
                && hoveredKey == o.hoveredKey
                && lastPlayedKey == o.lastPlayedKey
                && keyBadgeQ == o.keyBadgeQ
                && hoverActive == o.hoverActive
                && hoverX == o.hoverX
                && hoverY == o.hoverY
                && flags == o.flags
                && colorModeIdx == o.colorModeIdx
                && label == o.label
                && subLabel == o.subLabel;
        }
        bool operator!= (const OverlayStateSig& o) const noexcept { return ! (*this == o); }
    };
    OverlayStateSig lastOverlaySig_;
    bool            hasLastOverlaySig_ = false;
    double          lastOverlayPaintMs_ = 0.0;

    // Cached 2D note color LUT (76 semitones x 16 energy levels)
    static constexpr int kEnergyLutSteps = 16;
    mutable bool         noteLutValid_     = false;
    mutable juce::uint32 noteLutGen_       = 0;
    mutable int          noteLutColorMode_ = -1;
    mutable int          noteLutSkin_      = -1;
    mutable bool         noteLutDark_      = true;
    mutable std::array<std::array<juce::Colour, kEnergyLutSteps>, kNumSemitones> noteLut_ {};

    // Sub-module visibility toggles (all 3 ON by default, matching PhaseModule pattern)
    bool showRoll  = true;
    bool showWheel = true;
    bool showTuner = true;

    using FftWindowMode = y2k::harmonic::FftWindowMode;

    // Analysis & Style parameters
    OctaveRange   octaveRange    = OctaveRange::full;
    ColorMode     colorMode      = ColorMode::theme;
    FftWindowMode fftWindow      = FftWindowMode::multiRes;
    float         scrollSpeed    = 65.0f;  // px/sec
    float       sensitivity    = 1.0f;   // 0.4..2.4
    bool        polyphonic     = true;   // true = polyphonic chords, false = strict mono / 808
    bool        harmonicReject = true;   // Klapuri iterative harmonic subtraction
    bool        showChord      = true;
    bool        showGrid       = true;

    // Smoothed UI state
    std::array<float, kNumSemitones> noteSmooth {};
    std::array<float, kNumSemitones> noteHoldSec {};
    std::array<float, 12> chroma {};
    std::array<float, 12> chromaTrail {};

    // Piano roll scrolling ring buffer (col * kNumSemitones + note)
    std::vector<uint8_t> rollCols;
    int   rollWriteCol = 0;
    float rollColAccum = 0.0f;

    // Displayed chord / note badge with gentle hysteresis
    juce::String displayedLabel;
    juce::String displayedSubLabel;
    juce::String candidateLabel;
    float        candidateHoldSec = 0.0f;
    float        labelConfidence  = 0.0f;
    int          detectedRootPc   = -1;

    // Dominant tuner pitch state
    bool  tunerValid      = false;
    int   tunerMidi       = 60;
    float tunerFreqHz     = 261.63f;
    float tunerCents      = 0.0f;
    float tunerSmoothCent = 0.0f;
    float tunerConfidence = 0.0f;
    std::array<float, kTunerHistLen>   tunerCentHist {};
    std::array<uint8_t, kTunerHistLen> tunerValidHist {};
    int   tunerHistWrite  = 0;
    float tunerHistAccum  = 0.0f;

    // Interaction & Playable Piano Keyboard
    HoldSlowMo       holdFreeze;
    bool             hoverActive = false;
    juce::Point<int> hoverPos;
    int              pressedKeyMidi    = -1;
    int              hoveredKeyMidi    = -1;
    int              lastPlayedKeyMidi = -1;
    float            keyBadgeAlpha     = 0.0f;
    std::array<float, kNumSemitones> keyPressFlash {};
    double           lastToyPokeTime_  = 0.0;

    // Cached static Chroma Wheel reticle & fifths spokes geometry
    mutable std::vector<float>   wheelReticleCache_;
    mutable juce::Rectangle<int> wheelReticlePane_;
    mutable juce::uint32         wheelReticleAppGen_ = 0;
    mutable uint8_t              wheelReticleFlags_  = 0xFFu;
    juce::uint64                 settledSilentKey_   = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HarmonicRollModule)
};
