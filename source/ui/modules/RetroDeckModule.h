#pragma once

#include <JuceHeader.h>
#include <array>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"

// ==========================================================
// RetroDeckModule -- Iconic Y2K Physical Media Carrier Deck
//
// Three physical audio carriers behind the gear drawer:
//   1. Cassette    : Translucent Y2K cassette shell with dual 6-tooth reels,
//                    realistic tape-pack transfer, live vibrating magnetic
//                    tape waveform across the head bridge, twin L/R LED bars,
//                    and mechanical 4-digit counter
//   2. CD / MD     : Spinning polycarbonate disc with iridescent diffraction
//                    wedges, laser-etched FFT data rings, and optical sled
//   3. Vinyl       : Turntable platter with Technics-style rim strobe dots,
//                    groove-reactive spectrum rings, pulsing center label,
//                    and tracking tonearm + stylus
//
// Interactive: grab & drag reels / disc / platter to scratch with inertia!
// ==========================================================
class RetroDeckModule : public GlDirectModuleBase,
                        public AnalyserHub::FrameListener
{
public:
    enum class Carrier
    {
        cassette = 0,
        cdDisc   = 1,
        vinyl    = 2
    };

    enum class SpinMode
    {
        audioReactive = 0, // Spins with audio energy, coasts smoothly to stop on silence
        constant      = 1, // Steady hardware RPM
        bpmSynced     = 2  // Locks spin cadence to detected BPM
    };

    enum class ColorMode
    {
        theme   = 0,
        classic = 1, // Authentic translucent smoke / rainbow CD / classic black vinyl
        cyber   = 2  // High-contrast dual-accent neon cyber deck
    };

    explicit RetroDeckModule (AnalyserHub& hub);
    ~RetroDeckModule() override;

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

    void updateDeckPhysics (const AnalyserHub::FrameSnapshot& frame);
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;
    void buildCassetteVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildCdDiscVerts   (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildVinylVerts    (std::vector<float>& v, juce::Rectangle<int> canvas) const;

    AnalyserHub& hub;

    // Parameters
    Carrier   carrier      = Carrier::cassette;
    SpinMode  spinMode     = SpinMode::audioReactive;
    ColorMode colorMode    = ColorMode::theme;
    float     bassPulseAmt = 0.75f;
    bool      showWaveform = true;
    bool      showCounter  = true;
    bool      showLabel    = true;

    // Live audio state
    juce::Array<float> specBands;
    std::array<float, 32> bandSmooth {};
    std::array<float, 64> tapeWave {};
    float levelL      = 0.0f;
    float levelR      = 0.0f;
    float peakHoldL   = 0.0f;
    float peakHoldR   = 0.0f;
    float bassEnergy  = 0.0f;
    float highEnergy  = 0.0f;
    float prevBass    = 0.0f;
    float kickImpulse = 0.0f;
    float detectedBpm = 120.0f;
    bool  playingAudio = false;

    // Mechanical kinematics
    float reelAngle    = 0.0f;
    float spinVelocity = 0.0f;
    float tapeProgress = 0.32f; // 0..1 left->right tape distribution
    int   tapeDir      = 1;
    float counterValue = 0.0f;
    float laserTrack   = 0.25f;

    // Interactive scratch drag
    bool             draggingScratch = false;
    juce::Point<int> lastMousePos;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RetroDeckModule)
};
