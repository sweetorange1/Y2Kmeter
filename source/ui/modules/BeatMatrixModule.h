#pragma once

#include <JuceHeader.h>
#include <array>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"

// ==========================================================
// BeatMatrixModule -- Percussive Transient & Groove Visualizer
//
// Real-time 4-band spectral-flux percussive onset detector:
//   Band 0: KICK  (30-140 Hz)
//   Band 1: SNARE (160-1400 Hz)
//   Band 2: CLAP  (1.4-5.0 kHz)
//   Band 3: HAT   (5.0-16 kHz)
// with per-band stereo pan localization.
//
// Three selectable styles behind the gear drawer:
//   1. Groove Ring : 16-step circular sequencer mandala locked to BPM
//                    stamping glowing KICK/SNARE/CLAP/HAT hits in real time
//   2. MPC Pads    : Tactile 4x4 backlit hardware drum-pad matrix responding
//                    to band + stereo pan + interactive click shockwaves
//   3. Drum Roll   : 4-lane scrolling transient seismograph with beat ticks
// ==========================================================
class BeatMatrixModule : public GlDirectModuleBase,
                         public AnalyserHub::FrameListener
{
public:
    enum class Style
    {
        grooveRing = 0,
        mpcPads    = 1,
        drumRoll   = 2
    };

    enum class ColorMode
    {
        fourBand = 0, // Distinct high-contrast colors per drum band
        theme    = 1, // Y2KMeter current theme ramp
        cyber    = 2  // Neon cyber dual-accent
    };

    enum class BeatClock
    {
        autoBpm = 0, // Uses MusicAnalysis detected BPM (fallback 120)
        fixed120 = 1,
        halfBar  = 2 // 2-bar (32-step) slower cycle
    };

    static constexpr int kNumBands    = 4;
    static constexpr int kRingSteps   = 16;
    static constexpr int kRollHistory = 160;

    explicit BeatMatrixModule (AnalyserHub& hub);
    ~BeatMatrixModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void mouseDown (const juce::MouseEvent& e) override;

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
    juce::Rectangle<int> canvasBounds() const;
    juce::Rectangle<int> canvasFromContent (juce::Rectangle<int> content) const;

    void updateOnsets (const AnalyserHub::FrameSnapshot& frame);
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;
    void buildGrooveRingVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildMpcPadsVerts    (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildDrumRollVerts   (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    juce::Colour bandColour (int band, float intensity = 1.0f) const noexcept;

    AnalyserHub& hub;

    // Parameters
    Style     style       = Style::grooveRing;
    ColorMode colorMode   = ColorMode::fourBand;
    BeatClock beatClock   = BeatClock::autoBpm;
    float     sensitivity = 1.0f;  // 0.4..2.4
    float     decaySpeed  = 1.0f;  // 0.4..2.5
    bool      showLabels  = true;
    bool      showFlash   = true;

    // Spectral flux onset state (48 log bands)
    static constexpr int kSpecN = 48;
    juce::Array<float> specL, specR;
    std::array<float, kSpecN> prevSpec {};
    std::array<float, kNumBands> fluxAvg {};
    std::array<float, kNumBands> bandCooldown {};
    std::array<float, kNumBands> bandFlash {};
    std::array<float, kNumBands> bandPan {};
    std::array<float, kNumBands> bandLevel {};

    // Circular 16-step beat groove memory [band][step]
    std::array<std::array<float, kRingSteps>, kNumBands> ringHits {};
    float barPhase01  = 0.0f;
    float activeBpm   = 120.0f;
    bool  bpmLocked   = false;
    int   currentBeat = 0;

    // 4x4 MPC pad velocities [row 0..3 (KICK..HAT)][col 0..3]
    std::array<std::array<float, 4>, 4> padGlow {};
    std::array<std::array<float, 4>, 4> padRipple {};

    // 4-lane scrolling drum seismograph history
    std::array<std::array<float, kRollHistory>, kNumBands> rollHist {};
    std::array<uint8_t, kRollHistory> rollBeatMark {};
    int   rollWrite = 0;
    float rollAccum = 0.0f;
    int   lastBeatStep = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatMatrixModule)
};
