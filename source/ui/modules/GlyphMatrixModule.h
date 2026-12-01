#pragma once

#include <JuceHeader.h>
#include <array>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"

// ==========================================================
// GlyphMatrixModule -- Electromechanical Flip-Dot, Cyber Rain,
// Bayer Ordered-Dither Glitch & Braille Terminal Visualizer
//
// Four subculture / underground hardware display modes:
//   1. Flip-Dot     : Electromechanical dot board with physical flip angle
//                     physics, metallic edge flash mid-flip, and mouse ripple
//   2. Cyber Rain   : Audio-driven falling 5x7 pixel-art cyber glyph columns
//                     (column speed & glow coupled to logarithmic FFT bands)
//   3. Bayer Glitch : 4x4 ordered Bayer dithered audio interference field
//                     with VHS horizontal tear offsets on percussive kicks
//   4. Braille Scope: High-density 2x4 terminal Braille dot-matrix spectrum
//                     and mirrored waveform display
// ==========================================================
class GlyphMatrixModule : public GlDirectModuleBase,
                          public AnalyserHub::FrameListener
{
public:
    enum class Mode
    {
        flipDot      = 0,
        cyberRain    = 1,
        bayerGlitch  = 2,
        brailleScope = 3
    };

    enum class SourcePattern
    {
        spectrum     = 0,
        radialRipple = 1,
        waveform     = 2,
        interference = 3
    };

    enum class ColorMode
    {
        theme    = 0,
        dual     = 1,
        flipGold = 2, // Classic airport yellow flip-dot
        phosphor = 3, // CRT phosphor green
        amber    = 4, // Vintage amber terminal
        gameboy  = 5  // 4-tone GameBoy DMG
    };

    explicit GlyphMatrixModule (AnalyserHub& hub);
    ~GlyphMatrixModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;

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
    struct RainStream
    {
        float headRow   = 0.0f;
        float speed     = 6.0f;
        float length    = 8.0f;
        float energy    = 0.0f;
        int   seed      = 0;
    };

    struct ClickRipple
    {
        float u = 0.5f, v = 0.5f;
        float radius = 0.0f;
        float alpha  = 0.0f;
    };

    juce::Rectangle<int> canvasBounds() const;
    juce::Rectangle<int> canvasFromContent (juce::Rectangle<int> content) const;

    void ensureGridSize (int cols, int rows);
    float evaluatePattern01 (float u, float v) const noexcept;
    void updateSimulation (const AnalyserHub::FrameSnapshot& frame);
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;
    void buildFlipDotVerts      (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildCyberRainVerts    (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildBayerGlitchVerts  (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildBrailleScopeVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    juce::Colour sampleColor (float t, float alpha = 1.0f) const noexcept;

    AnalyserHub& hub;

    // Parameters
    Mode          mode         = Mode::flipDot;
    SourcePattern source       = SourcePattern::spectrum;
    ColorMode     colorMode    = ColorMode::flipGold;
    int           cellSizePx   = 11;    // 7..20
    float         glitchAmount = 0.45f; // 0..1
    float         speedScale   = 1.0f;  // 0.3..2.5
    bool          showGrid     = true;

    // Audio features
    juce::Array<float> specBands;
    std::array<float, 64> bandSmooth {};
    std::array<float, 64> waveSmooth {};
    float bassEnergy  = 0.0f;
    float midEnergy   = 0.0f;
    float highEnergy  = 0.0f;
    float prevBass    = 0.0f;
    float glitchBurst = 0.0f;
    float simTime     = 0.0f;
    uint32_t frameHash = 0x13579BDFu;

    // Flip-Dot persistent angle state (0 = dark face, 1 = bright face)
    int gridCols = 0;
    int gridRows = 0;
    std::vector<float> flipState;

    // Cyber Rain column streams
    std::vector<RainStream> rainCols;

    // Interactive click ripples
    std::array<ClickRipple, 4> ripples {};
    int nextRipple = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GlyphMatrixModule)
};
