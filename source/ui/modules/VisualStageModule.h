#pragma once

#include <JuceHeader.h>
#include <array>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"

// ==========================================================
// VisualStageModule -- Unified Multi-Scene Audio-Reactive Visual Playground
//
// Combines four distinct visual playgrounds selectable in the gear drawer:
//   0. Polar Radar  : Orbital Ring / Sonic Sonar / 3D-4D Wireframe (drag to spin) / Polar Wave
//   1. Retro Deck   : Interactive Y2K Cassette / CD-MiniDisc / Vinyl (drag to scratch)
//   2. Beat Matrix  : 16-Step Groove Ring / 4x4 Interactive MPC Pads / 4-Lane Drum Roll
//   3. Glyph Matrix : Flip-Dot Board / Cyber Rain / Bayer 4x4 Glitch / Braille Scope
//
// Features:
//   - Dynamic AnalyserHub::retain/release per active scene (inactive scenes cost zero CPU)
//   - Independent parameter persistence per scene so switching scenes never loses settings
//   - Full GL direct rendering + CPU fallback parity + 6 skins + Transparent/Green Screen
// ==========================================================
class VisualStageModule : public GlDirectModuleBase,
                          public AnalyserHub::FrameListener
{
public:
    enum class Scene
    {
        polarRadar  = 0,
        retroDeck   = 1,
        beatMatrix  = 2,
        glyphMatrix = 3
    };

    explicit VisualStageModule (AnalyserHub& hub);
    ~VisualStageModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;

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
    void applyRandomCuratedPreset();
    void syncSubscriptions();

    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;

    // ---- Scene 0: Polar Radar ----
    struct PolarState
    {
        static constexpr int kMaxBars       = 96;
        static constexpr int kSonarSlots    = 180;
        static constexpr int kSonarRings    = 12;
        static constexpr int kMaxShockwaves = 6;
        struct Shockwave { float radius01 = 0.0f; float alpha = 0.0f; };

        int   mode          = 0;     // 0=Orbital, 1=Sonar, 2=Wireframe, 3=PolarWave
        int   wireShape     = 0;     // 0=Ico, 1=Hypercube, 2=Torus, 3=OctaCore
        int   mirrorMode    = 0;     // 0=Mirrored, 1=Full360, 2=StereoLR
        int   colorMode     = 1;     // 0=Theme, 1=Dual, 2=Heat, 3=Ice, 4=Phosphor
        int   barCountIdx   = 2;     // 0=32, 1=48, 2=64, 3=96
        float rotationSpeed = 0.45f;
        float reactivity    = 1.2f;
        bool  showReticle   = true;
        bool  glitchKick    = true;

        juce::Array<float> specL, specR;
        std::array<float, kMaxBars> barValL {}, barValR {}, peakValL {}, peakValR {};
        std::array<float, 128>      waveSamples {}, waveSamplesR {};

        float bassEnergy  = 0.0f, midEnergy = 0.0f, highEnergy = 0.0f;
        float prevBass    = 0.0f, bassPulse = 0.0f, stereoWidth = 0.0f;
        float glitchTimer = 0.0f, phaseAngle = 0.0f;

        float rotX = 0.45f, rotY = 0.30f, rotZ = 0.0f, rotW = 0.0f;
        float velX = 0.0f,  velY = 0.0f;
        bool  draggingOrbit = false;
        juce::Point<int> lastDragPos;

        std::vector<float> sonarGrid;
        float sonarAngle    = 0.0f;
        int   lastSonarSlot = -1;

        std::array<Shockwave, kMaxShockwaves> shockwaves {};
        int nextShockwave = 0;

        juce::Colour sampleColor (float t, float alpha = 1.0f) const noexcept;
    };

    // ---- Scene 1: Retro Deck ----
    struct DeckState
    {
        int   carrier      = 0;     // 0=Cassette, 1=CD, 2=Vinyl
        int   spinMode     = 0;     // 0=AudioReactive, 1=Constant, 2=BpmSynced
        int   colorMode    = 0;     // 0=Theme, 1=Classic, 2=Cyber
        float bassPulseAmt = 0.75f;
        bool  showWaveform = true;
        bool  showCounter  = true;
        bool  showLabel    = true;

        juce::Array<float> specBands;
        std::array<float, 32> bandSmooth {};
        std::array<float, 64> tapeWave {};
        float levelL = 0.0f, levelR = 0.0f, peakHoldL = 0.0f, peakHoldR = 0.0f;
        float bassEnergy = 0.0f, highEnergy = 0.0f, prevBass = 0.0f, kickImpulse = 0.0f;
        float detectedBpm = 120.0f;
        bool  playingAudio = false;

        float reelAngle = 0.0f, spinVelocity = 0.0f, tapeProgress = 0.32f;
        int   tapeDir = 1;
        float counterValue = 0.0f, laserTrack = 0.25f;

        bool             draggingScratch = false;
        juce::Point<int> lastMousePos;
    };

    // ---- Scene 2: Beat Matrix ----
    struct BeatState
    {
        static constexpr int kNumBands    = 4;
        static constexpr int kRingSteps   = 16;
        static constexpr int kRollHistory = 160;
        static constexpr int kSpecN       = 48;

        int   style       = 0;     // 0=GrooveRing, 1=MpcPads, 2=DrumRoll
        int   colorMode   = 0;     // 0=4Band, 1=Theme, 2=Cyber
        int   beatClock   = 0;     // 0=AutoBPM, 1=Fixed120, 2=2BarSlow
        float sensitivity = 1.0f;
        float decaySpeed  = 1.0f;
        bool  showLabels  = true;
        bool  showFlash   = true;

        juce::Array<float> specL, specR;
        std::array<float, kSpecN>    prevSpec {};
        std::array<float, kNumBands> fluxAvg {}, bandCooldown {}, bandFlash {}, bandPan {}, bandLevel {};

        std::array<std::array<float, kRingSteps>, kNumBands> ringHits {};
        float barPhase01  = 0.0f;
        float activeBpm   = 120.0f;
        bool  bpmLocked   = false;
        int   currentBeat = 0;

        std::array<std::array<float, 4>, 4> padGlow {}, padRipple {};

        std::array<std::array<float, kRollHistory>, kNumBands> rollHist {};
        std::array<uint8_t, kRollHistory> rollBeatMark {};
        int   rollWrite = 0;
        float rollAccum = 0.0f;
        int   lastBeatStep = -1;

        juce::Colour bandColour (int band, float intensity = 1.0f) const noexcept;
    };

    // ---- Scene 3: Glyph Matrix ----
    struct GlyphState
    {
        struct RainStream { float headRow = 0.0f, speed = 6.0f, length = 8.0f, energy = 0.0f; int seed = 0; };
        struct ClickRipple { float u = 0.5f, v = 0.5f, radius = 0.0f, alpha = 0.0f; };

        int   mode         = 0;     // 0=FlipDot, 1=CyberRain, 2=BayerGlitch, 3=BrailleScope
        int   source       = 0;     // 0=Spectrum, 1=RadialRipple, 2=Waveform, 3=Interference
        int   colorMode    = 2;     // 0=Theme, 1=Dual, 2=FlipGold, 3=Phosphor, 4=Amber, 5=GameBoy
        int   cellSizePx   = 11;
        float glitchAmount = 0.45f;
        float speedScale   = 1.0f;
        bool  showGrid     = true;

        juce::Array<float> specBands;
        std::array<float, 64> bandSmooth {}, waveSmooth {};
        float bassEnergy = 0.0f, midEnergy = 0.0f, highEnergy = 0.0f;
        float prevBass = 0.0f, glitchBurst = 0.0f, simTime = 0.0f;
        uint32_t frameHash = 0x13579BDFu;

        int gridCols = 0, gridRows = 0;
        std::vector<float> flipState;
        std::vector<RainStream> rainCols;
        std::array<ClickRipple, 4> ripples {};
        int nextRipple = 0;

        void ensureGridSize (int cols, int rows);
        float evaluatePattern01 (float u, float v) const noexcept;
        juce::Colour sampleColor (float t, float alpha = 1.0f) const noexcept;
    };

    // Per-scene update / vertex / overlay helpers
    void updatePolar (const AnalyserHub::FrameSnapshot& frame);
    void updateDeck  (const AnalyserHub::FrameSnapshot& frame);
    void updateBeat  (const AnalyserHub::FrameSnapshot& frame);
    void updateGlyph (const AnalyserHub::FrameSnapshot& frame);

    void buildPolarVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildDeckVerts  (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildBeatVerts  (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildGlyphVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const;

    void paintPolarOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void paintDeckOverlay  (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void paintBeatOverlay  (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void paintGlyphOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) const;

    AnalyserHub& hub;
    Scene scene = Scene::polarRadar;

    // Dynamic subscription tracking
    bool subOsc      = false;
    bool subPhase    = false;
    bool subLoudness = false;
    bool subMusic    = false;

    PolarState polar;
    DeckState  deck;
    BeatState  beat;
    GlyphState glyph;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VisualStageModule)
};
