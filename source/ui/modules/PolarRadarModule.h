#pragma once

#include <JuceHeader.h>
#include <array>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"

// ==========================================================
// PolarRadarModule -- 360-Degree Polar Audio Geometry & 3D Wireframe Core
//
// Four selectable modes behind the gear drawer:
//   1. Orbital Ring  : 360-degree circular spectrum halo with floating gravity
//                      peak caps, pulsing sub-bass core, and kick shockwaves
//   2. Sonic Sonar   : Rotating radar sweep arm painting phosphor-decaying
//                      frequency & stereo-azimuth blips across polar rings
//   3. Wireframe Core: True 3D/4D perspective-projected wireframe artifact
//                      (Icosahedron / 4D Hypercube / Cyber Torus / Octa-Core)
//                      deformed by FFT bands + drag-to-orbit inertia + glitch kick
//   4. Polar Wave    : 3-band concentric waveform flower wrapped 360 degrees
//
// 100% GL direct rendered + CPU fallback + transparent click-through ready.
// ==========================================================
class PolarRadarModule : public GlDirectModuleBase,
                         public AnalyserHub::FrameListener
{
public:
    enum class Mode
    {
        orbitalRing   = 0,
        sonicSonar    = 1,
        wireframeCore = 2,
        polarWave     = 3
    };

    enum class WireShape
    {
        icosahedron = 0,
        hypercube   = 1,
        torus       = 2,
        octaCore    = 3
    };

    enum class MirrorMode
    {
        mirrored = 0, // Symmetric butterfly around vertical axis
        full360  = 1, // Continuous 360-degree wrap
        stereoLR = 2  // Left channel on left arc, Right channel on right arc
    };

    enum class ColorMode
    {
        theme = 0,
        dual  = 1,
        heat  = 2,
        ice   = 3,
        green = 4
    };

    static constexpr int kMaxBars       = 96;
    static constexpr int kSonarSlots    = 180;
    static constexpr int kSonarRings    = 12;
    static constexpr int kMaxShockwaves = 6;

    explicit PolarRadarModule (AnalyserHub& hub);
    ~PolarRadarModule() override;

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
    struct Shockwave { float radius01 = 0.0f; float alpha = 0.0f; };

    juce::Rectangle<int> canvasBounds() const;
    juce::Rectangle<int> canvasFromContent (juce::Rectangle<int> content) const;

    void updateAudioState (const AnalyserHub::FrameSnapshot& frame);
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;
    void buildOrbitalRingVerts   (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildSonicSonarVerts    (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildWireframeCoreVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildPolarWaveVerts     (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    juce::Colour sampleColor (float t, float alpha = 1.0f) const noexcept;

    AnalyserHub& hub;

    // Parameters
    Mode       mode          = Mode::orbitalRing;
    WireShape  wireShape     = WireShape::icosahedron;
    MirrorMode mirrorMode    = MirrorMode::mirrored;
    ColorMode  colorMode     = ColorMode::dual;
    int        barCountIdx   = 2;     // 0=32, 1=48, 2=64, 3=96
    float      rotationSpeed = 0.45f; // rad/s base
    float      reactivity    = 1.2f;  // 0.4..2.5
    bool       showReticle   = true;
    bool       glitchKick    = true;

    // Audio buffers & kinematics
    juce::Array<float> specMid, specL, specR;
    std::array<float, kMaxBars> barValL {};
    std::array<float, kMaxBars> barValR {};
    std::array<float, kMaxBars> peakValL {};
    std::array<float, kMaxBars> peakValR {};
    std::array<float, 128>      waveSamples {};
    std::array<float, 128>      waveSamplesR {};

    float bassEnergy      = 0.0f;
    float midEnergy       = 0.0f;
    float highEnergy      = 0.0f;
    float prevBass        = 0.0f;
    float bassPulse       = 0.0f;
    float stereoWidth     = 0.0f;
    float glitchTimer     = 0.0f;
    float phaseAngle      = 0.0f;

    // 3D / 4D orbit orientation + drag inertia
    float rotX = 0.45f, rotY = 0.30f, rotZ = 0.0f, rotW = 0.0f;
    float velX = 0.0f,  velY = 0.0f;
    bool  draggingOrbit = false;
    juce::Point<int> lastDragPos;

    // Sonar phosphor persistence grid [slot * kSonarRings + ring]
    std::vector<float> sonarGrid;
    float sonarAngle    = 0.0f;
    int   lastSonarSlot = -1;

    // Kick shockwave rings
    std::array<Shockwave, kMaxShockwaves> shockwaves {};
    int nextShockwave = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PolarRadarModule)
};
