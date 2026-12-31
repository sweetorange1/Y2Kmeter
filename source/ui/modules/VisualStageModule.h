#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; }
#endif

#include <JuceHeader.h>
#include <array>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"

// ==========================================================
// VisualStageModule ("Polar Radar")
//
// Focused 8-mode polar audio visualizer with orthogonal Skin x Theme craft:
//   0. Orbital Ring   : 360-deg radial spectrum ring + stereo width arc + bass shockwaves
//   1. Sonic Sonar    : Rotating 360-deg persistence radar sweep + frequency echo blips
//   2. Wireframe 3D   : Interactive 3D/4D polyhedra (Ico / 4D Hypercube / Torus / Octa-Core)
//   3. Polar Wave     : Dual-channel L/R oscilloscope ribbon wrapped in 360-deg polar space
//   4. Lissajous Rose : Morphing harmonic polar rose & Lissajous orbital trails (drag to warp)
//   5. Vortex Tunnel  : 3D perspective spectral hyperspace tunnel flying toward the viewer
//   6. Gravity Nebula : Orbital particle swarm + dynamic constellation web (click/drag attractor)
//   7. Prism Kaleido  : N-fold symmetrical crystalline acoustic kaleidoscope mandala
//
// Orthogonal Skin (6 styles) x Theme (all presets + custom) Craft Engine:
//   - Pixel XP   : Quantized LED steps, pixel-snapped geometry, hard shadows, dotted reticles
//   - Chrome     : Machined dual-tone metallic bevels, CNC dial ticks, specular highlights
//   - Modern     : Razor-clean minimalist studio hairlines, refined geometric proportions
//   - Glass      : Frosted translucent shells, specular top-left crescents, crystal facets
//   - Neon Cyber : Multi-pass neon bloom tubes, incandescent cores, dashed cyber HUD rings
//   - CRT        : Etched phosphor vector-oscilloscope beams, vertex dots, raster scanlines
//   - Theme      : Full OKLab chartRamp + accent2 polarity + signature DesktopPattern bezel motifs
// ==========================================================
class VisualStageModule : public GlDirectModuleBase,
                          public AnalyserHub::FrameListener
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
   #endif

public:
    enum class Mode
    {
        orbitalRing   = 0,
        sonicSonar    = 1,
        wireframe3D   = 2,
        polarWave     = 3,
        lissajousRose = 4,
        vortexTunnel  = 5,
        gravityNebula = 6,
        prismKaleido  = 7
    };

    explicit VisualStageModule (AnalyserHub& hub);
    ~VisualStageModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;

    bool  isInteractiveDragging() const noexcept { return draggingInteractive; }
    float getAttractorStrength()  const noexcept { return attractorStrength; }

    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;
    void onToyInteractionEnabledChanged (bool enabled) override;

    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

protected:
    void processFrameSnapshot (const AnalyserHub::FrameSnapshot& frame);
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return canvasBounds(); }

private:
    static constexpr int kMaxBars        = 96;
    static constexpr int kSonarSlots     = 180;
    static constexpr int kSonarRings     = 12;
    static constexpr int kMaxShockwaves  = 6;
    static constexpr int kTunnelRings    = 18;
    static constexpr int kTunnelBins     = 32;
    static constexpr int kMaxParticles   = 96;
    static constexpr int kRoseTrailCount = 5;
    static constexpr int kRosePts        = 96;

    struct Shockwave
    {
        float radius01 = 0.0f;
        float alpha    = 0.0f;
    };

    struct TunnelRing
    {
        float z     = 1.0f; // 1.0 (far) -> 0.0 (near)
        float twist = 0.0f;
        float kick  = 0.0f;
        std::array<float, kTunnelBins> bins {};
    };

    struct NebulaParticle
    {
        float angle       = 0.0f;
        float radius01    = 0.5f;
        float baseRadius  = 0.5f;
        float angularVel  = 0.6f;
        float radialVel   = 0.0f;
        float size        = 2.0f;
        float energy      = 0.0f;
        int   bandIdx     = 0;
        float prevX       = 0.0f;
        float prevY       = 0.0f;
        bool  hasPrev     = false;
    };

    struct RoseTrail
    {
        double phase = 0.0;
        float morph  = 0.0f;
        float gain   = 0.0f;
        float alpha  = 0.0f;
        std::array<float, kRosePts> wave {};
    };

    juce::Rectangle<int> canvasBounds() const;
    juce::Rectangle<int> canvasFromContent (juce::Rectangle<int> content) const;
    void applyRandomCuratedPreset();
    void initSimulationBuffers();
    void resetTunnelRings (int activeRings);

    void ensureColorLut() const noexcept;
    juce::Colour sampleColor (float t, float alpha = 1.0f) const noexcept;
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;

    // Orthogonal Skin x Theme helpers
    void drawSkinReticle (std::vector<float>& v, float cx, float cy, float maxR,
                          float innerR, juce::Rectangle<float> clip) const;
    void drawThemeBezelMotifs (std::vector<float>& v, float cx, float cy, float radius,
                               juce::Colour col, juce::Rectangle<float> clip) const;
    void drawSkinCrtScanlines (std::vector<float>& v, juce::Rectangle<float> clip) const;
    void drawSkinCoreHub (std::vector<float>& v, float cx, float cy, float coreR,
                          float energy, juce::Rectangle<float> clip) const;

    void themeExclusiveChanged() override;
    int interactionMode() const noexcept { return isThemeExclusive() ? (int) Mode::orbitalRing : mode; }
    void buildResonator (std::vector<float>&, juce::Rectangle<float>,float,float,float) const;
    void buildPurikuraExclusive (std::vector<float>& v, juce::Rectangle<float> clip,
                                 float cx, float cy, float maxR) const;

    // 8 Visual Mode vertex builders
    void buildOrbitalRingVerts   (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildSonicSonarVerts    (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildWireframe3DVerts   (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildPolarWaveVerts     (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildLissajousRoseVerts (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildVortexTunnelVerts  (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildGravityNebulaVerts (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;
    void buildPrismKaleidoVerts  (std::vector<float>& v, juce::Rectangle<float> clip, float cx, float cy, float maxR) const;

    AnalyserHub& hub;

    // Parameters (strictly 2 constant tabs: Mode | Tuning, 7..8 visible rows in all 8 modes)
    AnalyserHub::FftSpec activeFftSpec() const noexcept;
    int   mode          = 0;     // 0..7 (Mode enum)
    int   wireShape     = 0;     // 0=Ico, 1=4D Hypercube, 2=Torus, 3=OctaCore (mode==2)
    int   mirrorMode    = 0;     // 0=Mirrored, 1=Full360, 2=StereoLR (mode==0)
    int   foldsIdx      = 1;     // 0=Low, 1=Medium, 2=High (mode==4,5,7)
    int   barCountIdx   = 2;     // 0=32, 1=48, 2=64, 3=96 (density across all 8 modes)
    int   fftMode       = 0;     // 0=Multi-Res, 1=Beat 512, 2=Balanced 2K, 3=Harmonic 4K
    int   colorMode     = 0;     // Canonical Polar Radar roster index (0=Theme, 1=Dual Accent, 2..10 studio maps)
    float rotationSpeed = 0.50f; // 0.0..2.0x
    float reactivity    = 1.20f; // 0.4..2.4x
    bool  glitchKick    = true;
    bool  showReticle   = true;

    // Shared real-time audio state
    juce::Array<float> specL, specR;
    std::array<float, kMaxBars> barValL {}, barValR {}, peakValL {}, peakValR {};
    std::array<float, 128>      waveSamples {}, waveSamplesR {};

    float bassEnergy  = 0.0f, midEnergy = 0.0f, highEnergy = 0.0f;
    float prevBass    = 0.0f, bassPulse = 0.0f, stereoWidth = 0.35f, correlation = 0.5f;
    float kickEnvelope = 0.f, stereoPan = 0.f;
    float glitchTimer = 0.0f;
    double phaseAngle = 0.0, simTime = 0.0;

    // 3D/4D orbit & interactive drag state
    double rotX = 0.45, rotY = 0.30, rotZ = 0.0, rotW = 0.0;
    float velX = 0.0f,  velY = 0.0f;
    float roseWarpX = 0.0f, roseWarpY = 0.0f;
    bool  draggingInteractive = false;
    juce::Point<int> lastDragPos;
    juce::Point<float> attractorNorm { 0.5f, 0.5f };
    float attractorStrength = 0.0f;
    double lastToyPokeTime_ = -1.0;

    // Sonar persistence grid
    std::vector<float> sonarGrid;
    float sonarAngle    = 0.0f;
    int   lastSonarSlot = -1;

    // Kick shockwaves
    std::array<Shockwave, kMaxShockwaves> shockwaves {};
    int nextShockwave = 0;

    // Vortex Tunnel rings
    std::array<TunnelRing, kTunnelRings> tunnelRings {};
    int   lastTunnelActiveRings = 0;
    float tunnelSpawnAccum = 0.0f;

    // Gravity Nebula particles
    std::array<NebulaParticle, kMaxParticles> particles {};

    // Lissajous Rose trails
    std::array<RoseTrail, kRoseTrailCount> roseTrails {};
    float roseTrailAccum = 0.0f;
    int   roseTrailWrite = 0;

    // Precomputed 256-entry skin-baked color LUT (rebuilt only on theme/skin/colorMode change)
    static constexpr int kColorLutSize = 256;
    mutable bool         colorLutValid_ = false;
    mutable juce::uint32 colorLutGen_   = 0;
    mutable int          colorLutMode_  = -1;
    mutable int          colorLutSkin_  = -1;
    mutable bool         colorLutDark_  = true;
    mutable std::array<juce::Colour, kColorLutSize> colorLut_ {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VisualStageModule)
};
