#pragma once

#include <JuceHeader.h>
#include <array>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/HoldSlowMo.h"

// ==========================================================
// HarmonicRollModule -- Musical Pitch, Harmony & Tuning Visualizer
//
// Three selectable views behind the gear drawer:
//   1. Piano Roll   : Pixel-crisp vertical keyboard + scrolling note ribbons
//                     + live chord badge + hover note/Hz ruler + hold-to-freeze
//   2. Chroma Wheel : 12-spoke Circle-of-Fifths radial mandala with live
//                     harmonic chord constellation polygon & phosphor decay
//   3. Tuner        : High-precision sub-cent chromatic tuner (-50c..+50c)
//                     + scrolling pitch-glide / vibrato contour trace
//
// Pure UI-thread consumer of AnalyserHub::Kind::Spectrum (zero audio-thread changes).
// ==========================================================
class HarmonicRollModule : public GlDirectModuleBase,
                           public AnalyserHub::FrameListener
{
public:
    enum class ViewMode
    {
        pianoRoll   = 0,
        chromaWheel = 1,
        tuner       = 2
    };

    enum class OctaveRange
    {
        full  = 0, // C1..B6 (72 semitones)
        bass  = 1, // C1..B3 (36 semitones, 808 / bass focus)
        mid   = 2, // C2..B5 (48 semitones, chords / keys)
        vocal = 3  // C3..B6 (48 semitones, vocal / lead)
    };

    enum class ColorMode
    {
        pitch = 0, // 12-tone chromatic color wheel
        theme = 1, // Current Y2KMeter theme ramp
        dual  = 2, // Dual-accent vivid contrast
        heat  = 3  // Magma studio heat
    };

    static constexpr int kMinMidi      = 24;  // C1 (32.70 Hz)
    static constexpr int kNumSemitones = 72;  // C1..B6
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
    void getVisibleMidiBounds (int& loMidi, int& hiMidi) const noexcept;
    void updateAnalysis (float dtSec);
    void populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const;
    void buildPianoRollVerts  (std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildChromaWheelVerts(std::vector<float>& v, juce::Rectangle<int> canvas) const;
    void buildTunerVerts      (std::vector<float>& v, juce::Rectangle<int> canvas) const;

    juce::Colour noteColour (int midi, float energy01) const noexcept;
    static juce::String midiToName (int midi);

    AnalyserHub& hub;

    // Parameters
    ViewMode    viewMode    = ViewMode::pianoRoll;
    OctaveRange octaveRange = OctaveRange::full;
    ColorMode   colorMode   = ColorMode::pitch;
    float       scrollSpeed = 65.0f;  // px/sec
    float       sensitivity = 1.0f;   // 0.4..2.5
    bool        sharpFocus  = true;   // Blend phase-vocoder reassigned peaks
    bool        showChord   = true;
    bool        showGrid    = true;

    // Analysis buffers
    juce::Array<float> rawBins;
    std::vector<AnalyserHub::ReassignedPeak> peaks;
    std::array<float, kNumSemitones> noteEnergy {};
    std::array<float, kNumSemitones> noteSmooth {};
    std::array<float, 12> chroma {};
    std::array<float, 12> chromaTrail {};

    // Piano roll scrolling ring buffer (row-major: col * kNumSemitones + note)
    std::vector<uint8_t> rollCols;
    int   rollWriteCol = 0;
    float rollColAccum = 0.0f;

    // Detected chord state
    juce::String detectedChord;
    juce::String candidateChord;
    float        chordConfidence  = 0.0f;
    float        candidateHoldSec = 0.0f;
    int          detectedRootPc   = -1;

    // Dominant tuner pitch state
    bool  tunerValid      = false;
    int   tunerMidi       = 69;
    float tunerFreqHz     = 440.0f;
    float tunerCents      = 0.0f;
    float tunerSmoothCent = 0.0f;
    float tunerConfidence = 0.0f;
    std::array<float, kTunerHistLen> tunerCentHist {};
    std::array<uint8_t, kTunerHistLen> tunerValidHist {};
    int   tunerHistWrite  = 0;
    float tunerHistAccum  = 0.0f;

    // Interaction
    HoldSlowMo       holdFreeze;
    bool             hoverActive = false;
    juce::Point<int> hoverPos;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HarmonicRollModule)
};
