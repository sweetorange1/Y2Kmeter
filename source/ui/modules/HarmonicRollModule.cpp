#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr const char* kNoteNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };

    // Circle of Fifths pitch-class ordering clockwise from 12 o'clock
    constexpr int kFifthsOrder[12] = { 0, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10, 5 };

    constexpr bool isBlackKey (int pc) noexcept
    {
        const int p = ((pc % 12) + 12) % 12;
        return p == 1 || p == 3 || p == 6 || p == 8 || p == 10;
    }

    struct ChordTemplate
    {
        const char* suffix;
        int         count;
        int         intervals[4];
        float       weightBias;
    };

    constexpr ChordTemplate kChordTemplates[] = {
        { "",     3, { 0, 4, 7, -1 }, 1.04f }, // Major
        { "m",    3, { 0, 3, 7, -1 }, 1.03f }, // Minor
        { "5",    2, { 0, 7, -1, -1 }, 0.86f }, // Power 5th
        { "sus4", 3, { 0, 5, 7, -1 }, 0.94f }, // Sus4
        { "sus2", 3, { 0, 2, 7, -1 }, 0.92f }, // Sus2
        { "dim",  3, { 0, 3, 6, -1 }, 0.90f }, // Diminished
        { "7",    4, { 0, 4, 7, 10 }, 0.98f }, // Dominant 7
        { "maj7", 4, { 0, 4, 7, 11 }, 0.98f }, // Major 7
        { "m7",   4, { 0, 3, 7, 10 }, 0.98f }  // Minor 7
    };

    inline float midiToFreq (float midi) noexcept
    {
        return 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f);
    }

    inline float freqToMidi (float hz) noexcept
    {
        if (hz <= 1.0f) return 0.0f;
        return 69.0f + 12.0f * std::log2 (hz / 440.0f);
    }

    inline int keyStripWidthFor (juce::Rectangle<int> canvas) noexcept
    {
        return juce::jlimit (24, 44, canvas.getWidth() / 8);
    }
}

HarmonicRollModule::HarmonicRollModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::harmonicRoll),
      hub (h)
{
    setTitleText ("Harmonic Roll");
    setDefaultSize (520, 280);
    setControlPanelEnabled (true);

    rollCols.assign ((size_t) (kHistoryCols * kNumSemitones), 0);
    peaks.reserve (48);

    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.addFrameListener (this);
}

HarmonicRollModule::~HarmonicRollModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Spectrum);
}

juce::Rectangle<int> HarmonicRollModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content.reduced (4);
}

juce::Rectangle<int> HarmonicRollModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> HarmonicRollModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

void HarmonicRollModule::getVisibleMidiBounds (int& loMidi, int& hiMidi) const noexcept
{
    switch (octaveRange)
    {
        case OctaveRange::bass:  loMidi = 24; hiMidi = 59; break; // C1..B3
        case OctaveRange::mid:   loMidi = 36; hiMidi = 83; break; // C2..B5
        case OctaveRange::vocal: loMidi = 48; hiMidi = 95; break; // C3..B6
        case OctaveRange::full:
        default:                 loMidi = 24; hiMidi = 95; break; // C1..B6
    }
}

juce::String HarmonicRollModule::midiToName (int midi)
{
    const int pc  = ((midi % 12) + 12) % 12;
    const int oct = (midi / 12) - 1;
    return juce::String (kNoteNames[pc]) + juce::String (oct);
}

juce::Colour HarmonicRollModule::noteColour (int midi, float energy01) const noexcept
{
    const float e = juce::jlimit (0.0f, 1.0f, energy01);
    switch (colorMode)
    {
        case ColorMode::pitch:
            return y2k::lab::pitchClassColour (midi % 12, 0.25f + 0.75f * e);
        case ColorMode::theme:
            return y2k::lab::sampleStudioColour (0, e);
        case ColorMode::dual:
        {
            const float normNote = (float) juce::jlimit (0, kNumSemitones - 1, midi - kMinMidi)
                                   / (float) (kNumSemitones - 1);
            auto c = y2k::lab::sampleStudioColour (1, normNote);
            if (e > 0.72f && y2k::lab::isDarkCanvas())
                c = PinkXP::Craft::adaptiveNeonCore (c, (e - 0.72f) * 1.8f);
            return c.withMultipliedAlpha (0.28f + 0.72f * e);
        }
        case ColorMode::heat:
        default:
            return y2k::lab::sampleStudioColour (2, e);
    }
}

void HarmonicRollModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

void HarmonicRollModule::updateAnalysis (float dtSec)
{
    double binHz = 0.0;
    hub.copySpectrumBins (rawBins, AnalyserHub::SpectrumSource::mid, binHz);
    const int numBins = rawBins.size();

    std::array<float, kNumSemitones> rawDb {};
    rawDb.fill (-120.0f);

    if (numBins > 8 && binHz > 0.01)
    {
        for (int i = 0; i < kNumSemitones; ++i)
        {
            const float midi = (float) (kMinMidi + i);
            const float fLo  = midiToFreq (midi - 0.45f);
            const float fHi  = midiToFreq (midi + 0.45f);
            const float fMid = midiToFreq (midi);

            const int bLo = juce::jlimit (1, numBins - 1, (int) std::floor (fLo / binHz));
            const int bHi = juce::jlimit (1, numBins - 1, (int) std::ceil  (fHi / binHz));

            float mag = 0.0f;
            if (bHi <= bLo)
            {
                const float exact = (float) (fMid / binHz);
                const int b0 = juce::jlimit (1, numBins - 2, (int) std::floor (exact));
                const float frac = exact - (float) b0;
                mag = rawBins[b0] * (1.0f - frac) + rawBins[b0 + 1] * frac;
            }
            else
            {
                for (int b = bLo; b <= bHi; ++b)
                    mag = juce::jmax (mag, rawBins[b]);
            }

            // Gentle perceptual tilt (+3 dB/oct relative to 220 Hz)
            const float tiltDb = 3.0f * std::log2 (juce::jmax (30.0f, fMid) / 220.0f);
            rawDb[(size_t) i] = 20.0f * std::log10 (juce::jmax (1e-6f, mag)) + tiltDb;
        }
    }

    // Phase-vocoder reassigned peaks for sub-bin harmonic sharpness + tuner precision
    peaks.clear();
    if (sharpFocus || viewMode == ViewMode::tuner)
        hub.getSpectrumReassignedPeaks (peaks, 28.0f, 2200.0f, 36);

    std::array<float, kNumSemitones> peakBonus {};
    if (sharpFocus)
    {
        for (const auto& pk : peaks)
        {
            const float mf = freqToMidi ((float) pk.freqHz);
            const int idx = juce::roundToInt (mf) - kMinMidi;
            if (idx >= 0 && idx < kNumSemitones)
            {
                const float dist = std::abs (mf - (float) (kMinMidi + idx));
                const float focus = juce::jmax (0.0f, 1.0f - dist * 1.6f);
                const float db = 20.0f * std::log10 (juce::jmax (1e-6f, pk.mag));
                const float norm = juce::jlimit (0.0f, 1.0f, (db + 64.0f) / 48.0f);
                peakBonus[(size_t) idx] = juce::jmax (peakBonus[(size_t) idx], norm * focus);
            }
        }
    }

    // Local spectral whitening + harmonic de-masking so tonal notes pop cleanly above drums
    const float floorDb = -66.0f - (sensitivity - 1.0f) * 14.0f;
    const float spanDb  = 46.0f;

    std::array<float, kNumSemitones> whitened {};
    for (int i = 0; i < kNumSemitones; ++i)
    {
        float sumNbr = 0.0f;
        int   cntNbr = 0;
        for (int d = -6; d <= 6; ++d)
        {
            if (std::abs (d) < 2) continue;
            const int j = i + d;
            if (j >= 0 && j < kNumSemitones)
            {
                sumNbr += rawDb[(size_t) j];
                ++cntNbr;
            }
        }
        const float localBase = (cntNbr > 0) ? (sumNbr / (float) cntNbr) : -90.0f;
        const float prominence = juce::jmax (0.0f, rawDb[(size_t) i] - localBase);
        const float absNorm    = juce::jlimit (0.0f, 1.0f, (rawDb[(size_t) i] - floorDb) / spanDb);
        const float promGate   = juce::jlimit (0.0f, 1.0f, (prominence - 2.0f) / 14.0f);

        float val = absNorm * (0.35f + 0.65f * promGate);
        if (sharpFocus)
            val = juce::jmax (val * 0.85f, peakBonus[(size_t) i] * (0.45f + 0.55f * absNorm));

        whitened[(size_t) i] = juce::jlimit (0.0f, 1.0f, val * sensitivity);
    }

    // Gentle octave & fifth harmonic suppression so fundamentals lead
    for (int i = 0; i < kNumSemitones; ++i)
    {
        float v = whitened[(size_t) i];
        if (i >= 12) v = juce::jmax (0.0f, v - whitened[(size_t) (i - 12)] * 0.24f);
        if (i >= 19) v = juce::jmax (0.0f, v - whitened[(size_t) (i - 19)] * 0.14f);
        noteEnergy[(size_t) i] = juce::jlimit (0.0f, 1.0f, v);
    }

    // Frame-rate independent attack / release smoothing
    const float atk = 1.0f - std::exp (-dtSec * 28.0f);
    const float rel = 1.0f - std::exp (-dtSec * 9.5f);
    for (int i = 0; i < kNumSemitones; ++i)
    {
        const float target = noteEnergy[(size_t) i];
        const float cur    = noteSmooth[(size_t) i];
        noteSmooth[(size_t) i] = cur + (target - cur) * (target > cur ? atk : rel);
    }

    // Fold into 12-tone Chroma vector (favor musical harmony octaves C2..B5)
    std::array<float, 12> rawChroma {};
    float chromaMax = 0.0f;
    for (int i = 0; i < kNumSemitones; ++i)
    {
        const int midi = kMinMidi + i;
        const float octWeight = (midi >= 36 && midi <= 83) ? 1.0f : 0.65f;
        const int pc = midi % 12;
        rawChroma[(size_t) pc] += noteSmooth[(size_t) i] * noteSmooth[(size_t) i] * octWeight;
    }
    for (int pc = 0; pc < 12; ++pc)
    {
        rawChroma[(size_t) pc] = std::sqrt (rawChroma[(size_t) pc]);
        chromaMax = juce::jmax (chromaMax, rawChroma[(size_t) pc]);
    }

    const float cSmooth = 1.0f - std::exp (-dtSec * 12.0f);
    const float tDecay  = std::exp (-dtSec * 2.4f);
    for (int pc = 0; pc < 12; ++pc)
    {
        const float norm = (chromaMax > 0.14f) ? juce::jlimit (0.0f, 1.0f, rawChroma[(size_t) pc] / chromaMax) : 0.0f;
        chroma[(size_t) pc] += (norm - chroma[(size_t) pc]) * cSmooth;
        chromaTrail[(size_t) pc] = juce::jmax (chroma[(size_t) pc], chromaTrail[(size_t) pc] * tDecay);
    }

    // Real-time chord template matcher
    juce::String bestName;
    float bestScore = 0.0f;
    int   bestRoot  = -1;

    if (chromaMax > 0.16f)
    {
        // Detect lowest prominent bass pitch class for root bonus
        int bassPc = -1;
        for (int i = 0; i < 36; ++i) // C1..B3
        {
            if (noteSmooth[(size_t) i] > 0.30f)
            {
                bassPc = (kMinMidi + i) % 12;
                break;
            }
        }

        float chromaNormSq = 0.0f;
        for (int pc = 0; pc < 12; ++pc)
            chromaNormSq += chroma[(size_t) pc] * chroma[(size_t) pc];
        const float chromaNorm = std::sqrt (juce::jmax (1e-5f, chromaNormSq));

        for (int root = 0; root < 12; ++root)
        {
            if (chroma[(size_t) root] < 0.25f)
                continue;
            for (const auto& tmpl : kChordTemplates)
            {
                float dot = 0.0f;
                float minTone = 1.0f;
                for (int k = 0; k < tmpl.count; ++k)
                {
                    const int pc = (root + tmpl.intervals[k]) % 12;
                    const float cVal = chroma[(size_t) pc];
                    dot += cVal;
                    minTone = juce::jmin (minTone, cVal);
                }
                if (minTone < 0.16f)
                    continue;

                float score = (dot / (chromaNorm * std::sqrt ((float) tmpl.count))) * tmpl.weightBias;
                if (root == bassPc)
                    score += 0.10f;
                if (score > bestScore)
                {
                    bestScore = score;
                    bestRoot  = root;
                    bestName  = juce::String (kNoteNames[root]) + tmpl.suffix;
                }
            }
        }
    }

    if (bestScore >= 0.66f && bestName.isNotEmpty())
    {
        if (bestName == candidateChord)
        {
            candidateHoldSec += dtSec;
            if (candidateHoldSec >= 0.10f || detectedChord.isEmpty())
            {
                detectedChord   = bestName;
                detectedRootPc  = bestRoot;
                chordConfidence = juce::jlimit (0.0f, 1.0f, (bestScore - 0.5f) * 2.0f);
            }
        }
        else
        {
            candidateChord   = bestName;
            candidateHoldSec = 0.0f;
        }
    }
    else
    {
        chordConfidence *= std::exp (-dtSec * 4.0f);
        if (chordConfidence < 0.08f)
        {
            detectedChord.clear();
            detectedRootPc = -1;
        }
    }

    // Dominant pitch + sub-cent deviation for Tuner & HUD
    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const float minHz = midiToFreq ((float) loMidi - 0.5f);
    const float maxHz = midiToFreq ((float) hiMidi + 0.5f);

    float bestPeakMag  = 0.0f;
    float bestPeakFreq = 0.0f;
    for (const auto& pk : peaks)
    {
        if (pk.freqHz >= minHz && pk.freqHz <= maxHz)
        {
            // Slight preference for lower fundamental frequencies over harmonics
            const float score = pk.mag * (1.0f + 0.35f * (1.0f - (float) ((pk.freqHz - minHz) / juce::jmax (1.0f, maxHz - minHz))));
            if (score > bestPeakMag)
            {
                bestPeakMag  = score;
                bestPeakFreq = (float) pk.freqHz;
            }
        }
    }

    const float peakDb = 20.0f * std::log10 (juce::jmax (1e-6f, bestPeakMag));
    if (bestPeakFreq > 20.0f && peakDb > -54.0f)
    {
        const float mf      = freqToMidi (bestPeakFreq);
        const int   nearest = juce::roundToInt (mf);
        const float cents   = juce::jlimit (-50.0f, 50.0f, (mf - (float) nearest) * 100.0f);

        const bool noteChanged = (! tunerValid || std::abs (nearest - tunerMidi) >= 1);
        tunerValid      = true;
        tunerMidi       = juce::jlimit (kMinMidi, kMinMidi + kNumSemitones - 1, nearest);
        tunerFreqHz     = bestPeakFreq;
        tunerCents      = cents;
        tunerConfidence = juce::jlimit (0.0f, 1.0f, (peakDb + 54.0f) / 36.0f);

        if (noteChanged)
            tunerSmoothCent = cents;
        else
            tunerSmoothCent += (cents - tunerSmoothCent) * (1.0f - std::exp (-dtSec * 18.0f));
    }
    else
    {
        tunerConfidence *= std::exp (-dtSec * 6.0f);
        if (tunerConfidence < 0.08f)
            tunerValid = false;
    }

    // Advance scrolling piano roll & tuner history (unless frozen by mouse hold)
    if (! holdFreeze.active)
    {
        const float colRate = juce::jlimit (10.0f, 160.0f, scrollSpeed * 0.45f);
        rollColAccum += dtSec * colRate;
        const int steps = juce::jmin (6, (int) std::floor (rollColAccum));
        rollColAccum -= (float) steps;

        for (int s = 0; s < steps; ++s)
        {
            uint8_t* dst = rollCols.data() + (size_t) rollWriteCol * kNumSemitones;
            for (int n = 0; n < kNumSemitones; ++n)
                dst[n] = (uint8_t) juce::jlimit (0, 255, juce::roundToInt (noteSmooth[(size_t) n] * 255.0f));
            rollWriteCol = (rollWriteCol + 1) % kHistoryCols;
        }

        tunerHistAccum += dtSec * 36.0f;
        const int tSteps = juce::jmin (4, (int) std::floor (tunerHistAccum));
        tunerHistAccum -= (float) tSteps;
        for (int s = 0; s < tSteps; ++s)
        {
            tunerCentHist[(size_t) tunerHistWrite]  = tunerSmoothCent;
            tunerValidHist[(size_t) tunerHistWrite] = tunerValid ? 1 : 0;
            tunerHistWrite = (tunerHistWrite + 1) % kTunerHistLen;
        }
    }
}

void HarmonicRollModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    updateAnalysis (frame.dtSec);

    if (wantsGlSnapshot())
        buildGlSnapshot();

    repaintFrameContent();
}

void HarmonicRollModule::buildPianoRollVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const int numVis = hiMidi - loMidi + 1;

    const int keyW = keyStripWidthFor (canvas);
    const auto keyRect  = juce::Rectangle<float> ((float) canvas.getX() + 2.0f,
                                                  (float) canvas.getY() + 2.0f,
                                                  (float) keyW,
                                                  (float) canvas.getHeight() - 4.0f);
    const auto rollRect = juce::Rectangle<float> (keyRect.getRight() + 2.0f,
                                                  keyRect.getY(),
                                                  juce::jmax (10.0f, (float) canvas.getRight() - 2.0f - (keyRect.getRight() + 2.0f)),
                                                  keyRect.getHeight());

    const float rowH = rollRect.getHeight() / (float) numVis;

    // 1. Roll background lanes (subtle black-key shading + octave lines)
    if (! chromaKey && showGrid)
    {
        const auto laneShade = dark ? juce::Colours::black.withAlpha (0.24f)
                                    : PinkXP::ink.withAlpha (0.055f);
        const auto octLineCol = PinkXP::ink.withAlpha (dark ? 0.24f : 0.18f);

        for (int i = 0; i < numVis; ++i)
        {
            const int midi = loMidi + i;
            const float yBottom = rollRect.getBottom() - (float) i * rowH;
            const float yTop    = yBottom - rowH;
            if (isBlackKey (midi))
                y2k::lab::appendClippedQuad (v, { rollRect.getX(), yTop, rollRect.getWidth(), rowH }, clip, laneShade);
            if ((midi % 12) == 0)
                y2k::lab::appendClippedQuad (v, { rollRect.getX(), yBottom - 0.8f, rollRect.getWidth(), 1.0f }, clip, octLineCol);
        }
    }

    // 2. Scrolling note ribbon columns (newest right next to keyboard or flowing right -> left)
    // Flowing Left -> Right: newest touches keyboard right edge, history drifts rightward!
    const float colW = rollRect.getWidth() / (float) kHistoryCols;
    const float gapY = (rowH > 4.0f) ? 0.6f : 0.0f;

    for (int colOffset = 0; colOffset < kHistoryCols; ++colOffset)
    {
        const int ringIdx = (rollWriteCol - 1 - colOffset + kHistoryCols) % kHistoryCols;
        const uint8_t* colData = rollCols.data() + (size_t) ringIdx * kNumSemitones;
        const float x0 = rollRect.getX() + (float) colOffset * colW;
        const float xW = colW + 0.45f; // tiny overlap avoids subpixel cracks
        const float ageFade = 1.0f - 0.55f * ((float) colOffset / (float) kHistoryCols);

        for (int i = 0; i < numVis; ++i)
        {
            const int noteIdx = (loMidi - kMinMidi) + i;
            const uint8_t raw = colData[noteIdx];
            if (raw < 24)
                continue;

            const float e = (float) raw / 255.0f;
            const float yBottom = rollRect.getBottom() - (float) i * rowH;
            const float yTop    = yBottom - rowH;
            const auto col = noteColour (loMidi + i, e).withMultipliedAlpha (ageFade * (0.28f + 0.72f * e));

            y2k::lab::appendClippedQuad (v,
                                         { x0, yTop + gapY * 0.5f, xW, juce::jmax (1.2f, rowH - gapY) },
                                         clip, col);

            // Bright hot core filament for strong notes
            if (e > 0.65f && rowH >= 3.0f)
            {
                const auto core = PinkXP::Craft::adaptiveNeonCore (col, 0.52f).withAlpha (ageFade * 0.85f);
                const float ch = juce::jmax (1.0f, rowH * 0.34f);
                y2k::lab::appendClippedQuad (v, { x0, yTop + (rowH - ch) * 0.5f, xW, ch }, clip, core);
            }
        }
    }

    // 3. Left Piano Keyboard Strip (crisp white/black keys with active glow)
    const auto whiteRest = dark ? juce::Colour (0xFFDCE2ECu).withAlpha (chromaKey ? 0.65f : 0.88f)
                                : juce::Colour (0xFFFFFFFFu).withAlpha (chromaKey ? 0.70f : 0.96f);
    const auto blackRest = dark ? juce::Colour (0xFF141822u).withAlpha (chromaKey ? 0.72f : 0.96f)
                                : juce::Colour (0xFF282030u).withAlpha (chromaKey ? 0.75f : 0.94f);
    const auto keyLine   = dark ? juce::Colours::black.withAlpha (0.55f)
                                : PinkXP::ink.withAlpha (0.35f);

    for (int i = 0; i < numVis; ++i)
    {
        const int midi    = loMidi + i;
        const int noteIdx = midi - kMinMidi;
        const float e     = noteSmooth[(size_t) noteIdx];
        const bool blk    = isBlackKey (midi);

        const float yBottom = keyRect.getBottom() - (float) i * rowH;
        const float yTop    = yBottom - rowH;

        const float kw = blk ? (keyRect.getWidth() * 0.66f) : keyRect.getWidth();
        const auto baseCol = blk ? blackRest : whiteRest;

        if (! blk)
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, keyRect.getWidth(), rowH }, clip, baseCol);
        else
        {
            // White key stub behind black key on the right
            y2k::lab::appendClippedQuad (v, { keyRect.getX() + kw, yTop, keyRect.getWidth() - kw, rowH }, clip, whiteRest.withMultipliedAlpha (0.85f));
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, kw, rowH }, clip, baseCol);
        }

        if (e > 0.10f)
        {
            const auto lit = noteColour (midi, e).withAlpha (juce::jlimit (0.0f, 1.0f, 0.25f + e * 0.75f));
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, kw, rowH }, clip, lit);
            // Bright edge tip pointing into piano roll
            y2k::lab::appendClippedQuad (v, { keyRect.getX() + kw - 2.5f, yTop, 2.5f, rowH }, clip,
                                         PinkXP::Craft::adaptiveNeonCore (lit, 0.6f));
        }

        // Crisp key separator
        if (rowH >= 2.6f)
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yBottom - 0.7f, keyRect.getWidth(), 0.7f }, clip, keyLine);
    }

    // Hard divider between keyboard and roll
    y2k::lab::appendClippedQuad (v, { keyRect.getRight(), keyRect.getY(), 2.0f, keyRect.getHeight() }, clip,
                                 PinkXP::ink.withAlpha (chromaKey ? 0.55f : 0.70f));

    // Hover crosshair in piano roll
    if (hoverActive && rollRect.contains (hoverPos.toFloat()))
    {
        const auto hCol = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 3.0f).withAlpha (0.75f);
        y2k::lab::appendClippedQuad (v, { rollRect.getX(), (float) hoverPos.y - 0.5f, rollRect.getWidth(), 1.0f }, clip, hCol);
        y2k::lab::appendClippedQuad (v, { (float) hoverPos.x - 0.5f, rollRect.getY(), 1.0f, rollRect.getHeight() }, clip, hCol.withAlpha (0.45f));
    }
}

void HarmonicRollModule::buildChromaWheelVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f);
    const float innerR = maxR * 0.30f;
    const float nodeR  = maxR * 0.76f;

    const auto gridCol = PinkXP::ink.withAlpha (dark ? 0.24f : 0.18f);

    // Concentric guide rings & 12 spokes
    if (! chromaKey && showGrid)
    {
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR,   1.2f, gridCol, clip, 60);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, nodeR,  1.0f, gridCol.withMultipliedAlpha (0.75f), clip, 60);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.4f, gridCol.withMultipliedAlpha (1.2f), clip, 48);

        for (int i = 0; i < 12; ++i)
        {
            const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
            y2k::lab::appendClippedLine (v,
                                         cx + std::cos (a) * innerR, cy + std::sin (a) * innerR,
                                         cx + std::cos (a) * maxR,   cy + std::sin (a) * maxR,
                                         0.55f, gridCol.withMultipliedAlpha (0.55f), clip);
        }
    }

    // Collect active pitch-class vertices along Circle of Fifths
    struct WheelPt { float x, y, e; int pc; juce::Colour col; };
    std::vector<WheelPt> activePts;
    activePts.reserve (12);

    const float sectorStep = y2k::lab::kTwoPi / 12.0f;
    for (int i = 0; i < 12; ++i)
    {
        const int pc = kFifthsOrder[i];
        const float a = -y2k::lab::kPi * 0.5f + (float) i * sectorStep;
        const float e = chroma[(size_t) pc];
        const float tr = chromaTrail[(size_t) pc];
        const auto col = noteColour (60 + pc, juce::jmax (0.35f, e));

        // Outer radial arc petal for each pitch class
        if (tr > 0.05f)
        {
            const float rOut = innerR + (nodeR - innerR) * (0.15f + 0.85f * tr);
            y2k::lab::appendClippedRingArc (v, cx, cy, innerR + 1.5f, rOut,
                                            a - sectorStep * 0.36f, a + sectorStep * 0.36f,
                                            6, col.withMultipliedAlpha (0.10f * tr),
                                            col.withMultipliedAlpha (0.34f * tr), clip);
        }

        if (e > 0.08f)
        {
            const float rBar = nodeR + (maxR - nodeR) * e;
            y2k::lab::appendClippedRingArc (v, cx, cy, nodeR, rBar,
                                            a - sectorStep * 0.32f, a + sectorStep * 0.32f,
                                            6, col.withMultipliedAlpha (0.65f),
                                            PinkXP::Craft::adaptiveNeonCore (col, 0.35f), clip);
        }

        const float px = cx + std::cos (a) * nodeR;
        const float py = cy + std::sin (a) * nodeR;
        const float orbR = 3.2f + e * 5.2f;
        y2k::lab::appendClippedDisc (v, px, py, orbR,
                                     e > 0.14f ? col : gridCol.withMultipliedAlpha (1.2f), clip, 14);
        if (e > 0.30f)
            y2k::lab::appendClippedDisc (v, px, py, orbR * 0.48f,
                                         PinkXP::Craft::adaptiveNeonCore (col, 0.65f), clip, 10);

        if (e > 0.24f)
            activePts.push_back ({ px, py, e, pc, col });
    }

    // Harmonic constellation polygon connecting active notes (shows geometric chord symmetry!)
    if (activePts.size() >= 2)
    {
        if (activePts.size() >= 3)
        {
            // Fill translucent harmonic fan from centroid
            float avgX = 0.0f, avgY = 0.0f;
            for (const auto& p : activePts) { avgX += p.x; avgY += p.y; }
            avgX /= (float) activePts.size();
            avgY /= (float) activePts.size();

            const auto coreCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 0.9f)
                                                      : y2k::lab::primaryAccent()).withAlpha (0.18f);
            const auto centerV = y2k::lab::makeColorVert (avgX, avgY, coreCol);
            for (size_t i = 0; i < activePts.size(); ++i)
            {
                const auto& p0 = activePts[i];
                const auto& p1 = activePts[(i + 1) % activePts.size()];
                y2k::lab::appendClippedTri (v, centerV,
                                            y2k::lab::makeColorVert (p0.x, p0.y, p0.col.withAlpha (0.28f)),
                                            y2k::lab::makeColorVert (p1.x, p1.y, p1.col.withAlpha (0.28f)),
                                            clip);
            }
        }

        // Glowing harmonic edges
        for (size_t i = 0; i < activePts.size(); ++i)
        {
            const auto& p0 = activePts[i];
            const auto& p1 = activePts[(i + 1) % activePts.size()];
            const auto edgeCol = p0.col.interpolatedWith (p1.col, 0.5f).withAlpha (0.88f);
            y2k::lab::appendSkinLine (v, p0.x, p0.y, p1.x, p1.y, 1.35f, edgeCol, clip, true);
        }
    }

    // Center chord hub
    const auto hubBg = chromaKey ? juce::Colours::transparentBlack
                                 : PinkXP::content.interpolatedWith (PinkXP::ink, dark ? 0.08f : 0.04f);
    if (! chromaKey)
        y2k::lab::appendClippedDisc (v, cx, cy, innerR - 1.0f, hubBg, clip, 36);
    const auto hubRing = (detectedRootPc >= 0 && chordConfidence > 0.2f)
                             ? noteColour (60 + detectedRootPc, 1.0f)
                             : y2k::lab::primaryAccent().withAlpha (0.55f);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.8f, hubRing, clip, 40);
}

void HarmonicRollModule::buildTunerVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float pad = 10.0f;
    const float w   = clip.getWidth() - pad * 2.0f;
    const float h   = clip.getHeight() - pad * 2.0f;
    if (w < 40.0f || h < 40.0f)
        return;

    // Top section: LED cents tuning bar (-50c .. 0 .. +50c)
    const float barY = clip.getY() + h * 0.42f;
    const float barH = juce::jlimit (14.0f, 26.0f, h * 0.14f);
    const auto  barR = juce::Rectangle<float> (clip.getX() + pad, barY, w, barH);

    constexpr int kNumLeds = 21; // -50..+50 in 5-cent steps
    const float cellW = (barR.getWidth() - (float) (kNumLeds - 1) * 2.0f) / (float) kNumLeds;
    const int activeIdx = tunerValid ? juce::jlimit (0, kNumLeds - 1, juce::roundToInt ((tunerSmoothCent + 50.0f) / 5.0f)) : -1;
    const bool inTune = tunerValid && std::abs (tunerSmoothCent) <= 5.5f;

    for (int i = 0; i < kNumLeds; ++i)
    {
        const float x = barR.getX() + (float) i * (cellW + 2.0f);
        const bool isCenter = (i == 10);
        const float distFromCenter = std::abs ((float) i - 10.0f) / 10.0f;
        const auto segBase = isCenter ? PinkXP::ok
                                      : (distFromCenter < 0.45f ? PinkXP::warn : PinkXP::danger);

        bool lit = false;
        if (activeIdx >= 0)
            lit = (i == activeIdx) || (activeIdx < 10 && i > activeIdx && i <= 10)
                  || (activeIdx > 10 && i < activeIdx && i >= 10);

        const float yOff = isCenter ? -3.0f : 0.0f;
        const float ch   = isCenter ? barH + 6.0f : barH;
        const auto cellRect = juce::Rectangle<float> (x, barR.getY() + yOff, cellW, ch);

        if (lit)
        {
            const auto litCol = (i == activeIdx) ? PinkXP::Craft::adaptiveNeonCore (segBase, 0.35f)
                                                 : segBase.withAlpha (0.82f);
            y2k::lab::appendClippedQuad (v, cellRect, clip, litCol);
        }
        else if (! chromaKey)
        {
            y2k::lab::appendClippedQuad (v, cellRect, clip, segBase.withAlpha (dark ? 0.16f : 0.12f));
        }
    }

    // Smooth sub-cent indicator needle sliding across the bar
    if (tunerValid)
    {
        const float norm = (tunerSmoothCent + 50.0f) / 100.0f;
        const float nx = barR.getX() + norm * barR.getWidth();
        const auto needleCol = inTune ? PinkXP::ok : y2k::lab::primaryAccent();
        y2k::lab::appendSkinLine (v, nx, barR.getY() - 5.0f, nx, barR.getBottom() + 5.0f, 1.8f, needleCol, clip, true);
    }

    // Bottom section: Scrolling pitch-cent trace (-50c..+50c)
    const float traceTop = barR.getBottom() + 14.0f;
    const float traceH   = juce::jmax (16.0f, clip.getBottom() - pad - traceTop);
    const auto traceR    = juce::Rectangle<float> (clip.getX() + pad, traceTop, w, traceH);

    if (! chromaKey && showGrid)
    {
        const auto gCol = PinkXP::ink.withAlpha (dark ? 0.22f : 0.16f);
        y2k::lab::appendClippedBorder (v, traceR, 1.0f, gCol, clip);
        y2k::lab::appendClippedQuad (v, { traceR.getX(), traceR.getCentreY() - 0.5f, traceR.getWidth(), 1.0f },
                                     clip, PinkXP::ok.withAlpha (0.45f));
    }

    const float dx = traceR.getWidth() / (float) (kTunerHistLen - 1);
    bool havePrev = false;
    float prevX = 0.0f, prevY = 0.0f;
    for (int i = 0; i < kTunerHistLen; ++i)
    {
        const int idx = (tunerHistWrite + i) % kTunerHistLen;
        if (tunerValidHist[(size_t) idx] == 0)
        {
            havePrev = false;
            continue;
        }
        const float cent = tunerCentHist[(size_t) idx];
        const float x = traceR.getX() + (float) i * dx;
        const float y = traceR.getCentreY() - (cent / 50.0f) * (traceR.getHeight() * 0.44f);
        if (havePrev)
        {
            const float absC = std::abs (cent);
            const auto segCol = (absC <= 6.0f) ? PinkXP::ok
                                               : (absC <= 22.0f ? y2k::lab::primaryAccent() : PinkXP::warn);
            y2k::lab::appendSkinLine (v, prevX, prevY, x, y, 1.35f, segCol, clip, true);
        }
        prevX = x;
        prevY = y;
        havePrev = true;
    }
}

void HarmonicRollModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = false;

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch (viewMode)
    {
        case ViewMode::pianoRoll:   buildPianoRollVerts   (stream.vertices, canvas); break;
        case ViewMode::chromaWheel: buildChromaWheelVerts (stream.vertices, canvas); break;
        case ViewMode::tuner:       buildTunerVerts       (stream.vertices, canvas); break;
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void HarmonicRollModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;
    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 32 || canvas.getHeight() < 32)
        return;

    auto snap = beginGlSnapshot();
    populateVertexStream (*snap, canvas);
    publishGlSnapshot (std::move (snap));
}

void HarmonicRollModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (canvas.getWidth() < 32 || canvas.getHeight() < 32)
        return;

    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const auto inkCol = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);
    const auto badge  = PinkXP::Craft::axisBadgeColours (PinkXP::content);

    if (viewMode == ViewMode::pianoRoll)
    {
        int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
        getVisibleMidiBounds (loMidi, hiMidi);
        const int numVis = hiMidi - loMidi + 1;
        const int keyW = keyStripWidthFor (canvas);
        const float rowH = (float) (canvas.getHeight() - 4) / (float) numVis;

        // Octave labels on white C keys
        if (! chromaKey)
        {
            g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
            for (int i = 0; i < numVis; ++i)
            {
                const int midi = loMidi + i;
                if ((midi % 12) == 0)
                {
                    const float yBot = (float) (canvas.getBottom() - 2) - (float) i * rowH;
                    const auto labelR = juce::Rectangle<int> (canvas.getX() + 3,
                                                              juce::roundToInt (yBot - juce::jmax (10.0f, rowH)),
                                                              keyW - 4, 11);
                    PinkXP::drawCachedText (g, midiToName (midi), labelR,
                                            juce::Justification::centredLeft, 8.0f, juce::Font::bold,
                                            juce::Colour (0xFF202028u), true);
                }
            }
        }

        // Top-right Chord + Dominant Note badge
        if (showChord)
        {
            const juce::String chordTxt = detectedChord.isNotEmpty() ? detectedChord : "--";
            juce::String subTxt;
            if (tunerValid)
            {
                const int cInt = juce::roundToInt (tunerSmoothCent);
                subTxt = midiToName (tunerMidi) + (cInt >= 0 ? " +" : " ") + juce::String (cInt) + "c";
            }

            const int boxW = subTxt.isNotEmpty() ? 116 : 62;
            const int boxH = subTxt.isNotEmpty() ? 32 : 22;
            const auto pill = juce::Rectangle<int> (canvas.getRight() - boxW - 6, canvas.getY() + 6, boxW, boxH);
            if (! chromaKey)
            {
                g.setColour (badge.fill);
                g.fillRect (pill);
                g.setColour (badge.border);
                g.drawRect (pill, 1);
            }
            const auto accentCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 1.0f) : y2k::lab::primaryAccent());
            g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
            g.setColour (detectedChord.isNotEmpty() ? accentCol : inkCol.withAlpha (0.55f));
            g.drawText (chordTxt, pill.withHeight (subTxt.isNotEmpty() ? 18 : boxH).reduced (4, 0),
                        juce::Justification::centred, false);

            if (subTxt.isNotEmpty())
            {
                g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::plain));
                g.setColour (badge.text.withAlpha (0.85f));
                g.drawText (subTxt, pill.withTrimmedTop (17).reduced (4, 0),
                            juce::Justification::centred, false);
            }
        }

        // Hover readout pill
        if (hoverActive && canvas.contains (hoverPos) && hoverPos.x > canvas.getX() + keyW + 4)
        {
            const float normY = 1.0f - (float) (hoverPos.y - (canvas.getY() + 2)) / juce::jmax (1.0f, (float) (canvas.getHeight() - 4));
            const int hoveredMidi = juce::jlimit (loMidi, hiMidi, loMidi + (int) std::floor (normY * (float) numVis));
            const float hz = midiToFreq ((float) hoveredMidi);
            const juce::String txt = midiToName (hoveredMidi) + "  " + juce::String (hz, 1) + " Hz";
            const int tw = 96;
            const int tx = juce::jlimit (canvas.getX() + keyW + 6, canvas.getRight() - tw - 4, hoverPos.x + 10);
            const int ty = juce::jlimit (canvas.getY() + 4, canvas.getBottom() - 20, hoverPos.y - 18);
            const auto r = juce::Rectangle<int> (tx, ty, tw, 16);
            g.setColour (badge.fill);
            g.fillRect (r);
            g.setColour (badge.border);
            g.drawRect (r, 1);
            g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::bold));
            g.setColour (badge.text);
            g.drawText (txt, r, juce::Justification::centred, false);
        }
    }
    else if (viewMode == ViewMode::chromaWheel)
    {
        const float cx = (float) canvas.getCentreX();
        const float cy = (float) canvas.getCentreY();
        const float maxR = juce::jmax (24.0f, juce::jmin ((float) canvas.getWidth(), (float) canvas.getHeight()) * 0.44f);
        const float labelR = maxR * 0.90f;

        // 12 pitch-class labels around the Circle of Fifths
        for (int i = 0; i < 12; ++i)
        {
            const int pc = kFifthsOrder[i];
            const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
            const float lx = cx + std::cos (a) * labelR;
            const float ly = cy + std::sin (a) * labelR;
            const bool active = chroma[(size_t) pc] > 0.28f;
            const auto col = active ? noteColour (60 + pc, 1.0f) : inkCol.withAlpha (dark ? 0.68f : 0.62f);
            PinkXP::drawCachedText (g, kNoteNames[pc],
                                    juce::Rectangle<int> (juce::roundToInt (lx - 14.0f), juce::roundToInt (ly - 7.0f), 28, 14),
                                    juce::Justification::centred, active ? 9.5f : 8.5f,
                                    active ? juce::Font::bold : juce::Font::plain, col, true);
        }

        // Center live chord readout
        if (showChord)
        {
            const juce::String txt = detectedChord.isNotEmpty() ? detectedChord : "--";
            const auto cCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 1.0f) : inkCol.withAlpha (0.55f));
            const int boxS = juce::roundToInt (maxR * 0.54f);
            g.setFont (PinkXP::getFont (juce::jlimit (9.0f, 16.0f, maxR * 0.14f), juce::Font::bold));
            g.setColour (cCol);
            g.drawText (txt, juce::Rectangle<int> (juce::roundToInt (cx) - boxS, juce::roundToInt (cy) - 14, boxS * 2, 28),
                        juce::Justification::centred, false);
        }
    }
    else // ViewMode::tuner
    {
        const int pad = 10;
        const int h = canvas.getHeight() - pad * 2;
        const juce::String noteTxt = tunerValid ? midiToName (tunerMidi) : "--";
        const int cInt = juce::roundToInt (tunerSmoothCent);
        const bool inTune = tunerValid && std::abs (tunerSmoothCent) <= 5.5f;
        const auto mainCol = tunerValid ? (inTune ? PinkXP::ok : y2k::lab::primaryAccent())
                                        : inkCol.withAlpha (0.45f);

        const auto topArea = juce::Rectangle<int> (canvas.getX() + pad, canvas.getY() + pad,
                                                   canvas.getWidth() - pad * 2, juce::jmax (24, (int) (h * 0.36f)));
        g.setFont (PinkXP::getFont (juce::jlimit (14.0f, 28.0f, (float) topArea.getHeight() * 0.42f), juce::Font::bold));
        g.setColour (mainCol);
        g.drawText (noteTxt, topArea.withHeight (topArea.getHeight() * 65 / 100), juce::Justification::centred, false);

        const juce::String detail = tunerValid
                                        ? (juce::String (tunerFreqHz, 1) + " Hz   "
                                           + (cInt >= 0 ? "+" : "") + juce::String (cInt) + " cents")
                                        : y2k::tr ("Listening for pitch...");
        g.setFont (PinkXP::getAxisFont (9.5f, juce::Font::bold));
        g.setColour (inkCol.withAlpha (tunerValid ? 0.85f : 0.48f));
        g.drawText (detail, topArea.withTrimmedTop (topArea.getHeight() * 64 / 100), juce::Justification::centred, false);

        // -50 / 0 / +50 scale markers
        if (! chromaKey)
        {
            const int barY = canvas.getY() + (int) ((float) h * 0.42f) + juce::jlimit (14, 26, (int) ((float) h * 0.14f)) + 1;
            const auto mkCol = inkCol.withAlpha (0.55f);
            PinkXP::drawCachedText (g, "-50c", juce::Rectangle<int> (canvas.getX() + pad, barY, 36, 12), juce::Justification::centredLeft, 8.0f, juce::Font::plain, mkCol, true);
            PinkXP::drawCachedText (g, "0c",   juce::Rectangle<int> (canvas.getCentreX() - 18, barY, 36, 12), juce::Justification::centred, 8.0f, juce::Font::bold, PinkXP::ok.withAlpha (0.85f), true);
            PinkXP::drawCachedText (g, "+50c", juce::Rectangle<int> (canvas.getRight() - pad - 36, barY, 36, 12), juce::Justification::centredRight, 8.0f, juce::Font::plain, mkCol, true);
        }
    }
}

void HarmonicRollModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

void HarmonicRollModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    hoverPos = e.getPosition();
    const bool inside = canvasBounds().contains (hoverPos);
    if (inside != hoverActive || inside)
    {
        hoverActive = inside;
        repaintHover (canvasBounds());
    }
}

void HarmonicRollModule::mouseDrag (const juce::MouseEvent& e)
{
    ModulePanel::mouseDrag (e);
    hoverPos = e.getPosition();
    hoverActive = canvasBounds().contains (hoverPos);
    if (hoverActive)
        repaintHover (canvasBounds());
}

void HarmonicRollModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (hoverActive)
    {
        hoverActive = false;
        repaintHover (canvasBounds());
    }
}

void HarmonicRollModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (e.mods.isLeftButtonDown() && canvasBounds().contains (e.getPosition()))
        holdFreeze.press();
}

void HarmonicRollModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);
    holdFreeze.release();
}

void HarmonicRollModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("viewMode", "View mode",
                                     { "Piano Roll", "Chroma Wheel", "Tuner" },
                                     y2k::help::make ("View mode",
                                                      "Piano Roll: scrolling keyboard note ribbons.\n"
                                                      "Chroma Wheel: 12-tone Circle-of-Fifths chord mandala.\n"
                                                      "Tuner: sub-cent chromatic tuning bar & pitch trace."))
                       .in ("Display"));

    out.push_back (ParamDef::choice ("octaveRange", "Octave range",
                                     { "Full (C1-B6)", "Bass (C1-B3)", "Mid (C2-B5)", "Vocal (C3-B6)" },
                                     y2k::help::make ("Octave range", "Focus on 808 bass, mid harmony, vocals, or full 6 octaves."))
                       .in ("Display")
                       .when ([this] { return viewMode != ViewMode::chromaWheel; }));

    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
                                     { "Pitch", "Theme", "Dual Accent", "Heat" },
                                     y2k::help::make ("Colour mode", "Color notes by 12-tone pitch class, current theme, dual accent, or magma heat."))
                       .in ("Display"));

    out.push_back (ParamDef::slider ("scrollSpeed", "Scroll speed", 20.0, 180.0, 5.0, " px/s",
                                     y2k::help::make ("Scroll speed", "Horizontal scrolling speed of the piano roll."))
                       .in ("Analysis")
                       .when ([this] { return viewMode == ViewMode::pianoRoll; }));

    out.push_back (ParamDef::slider ("sensitivity", "Sensitivity", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Sensitivity", "Boosts quiet melodic harmonics or tightens gate for loud mixes."))
                       .in ("Analysis"));

    out.push_back (ParamDef::toggle ("sharpFocus", "Harmonic focus",
                                     y2k::help::make ("Harmonic focus", "Blends phase-vocoder reassigned peaks for razor-sharp note separation."))
                       .in ("Analysis"));

    out.push_back (ParamDef::toggle ("showChord", "Chord readout",
                                     y2k::help::make ("Chord readout", "Shows real-time detected chord badge and dominant pitch."))
                       .in ("Overlay"));

    out.push_back (ParamDef::toggle ("showGrid", "Reference grid",
                                     y2k::help::make ("Reference grid", "Shows octave lanes, fifths spokes, or tuner reference lines."))
                       .in ("Overlay"));
}

double HarmonicRollModule::getParamValue (const juce::String& id) const
{
    if (id == "viewMode")    return (double) (int) viewMode;
    if (id == "octaveRange") return (double) (int) octaveRange;
    if (id == "colorMode")   return (double) (int) colorMode;
    if (id == "scrollSpeed") return (double) scrollSpeed;
    if (id == "sensitivity") return (double) sensitivity;
    if (id == "sharpFocus")  return sharpFocus ? 1.0 : 0.0;
    if (id == "showChord")   return showChord ? 1.0 : 0.0;
    if (id == "showGrid")    return showGrid ? 1.0 : 0.0;
    return 0.0;
}

void HarmonicRollModule::setParamValue (const juce::String& id, double v)
{
    if (id == "viewMode")         viewMode    = (ViewMode) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "octaveRange") octaveRange = (OctaveRange) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "colorMode")   colorMode   = (ColorMode) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "scrollSpeed") scrollSpeed = (float) juce::jlimit (20.0, 180.0, v);
    else if (id == "sensitivity") sensitivity = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "sharpFocus")  sharpFocus  = (v >= 0.5);
    else if (id == "showChord")   showChord   = (v >= 0.5);
    else if (id == "showGrid")    showGrid    = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree HarmonicRollModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("viewMode",    (int) viewMode, nullptr);
    st.setProperty ("octaveRange", (int) octaveRange, nullptr);
    st.setProperty ("colorMode",   (int) colorMode, nullptr);
    st.setProperty ("scrollSpeed", (double) scrollSpeed, nullptr);
    st.setProperty ("sensitivity", (double) sensitivity, nullptr);
    st.setProperty ("sharpFocus",  sharpFocus, nullptr);
    st.setProperty ("showChord",   showChord, nullptr);
    st.setProperty ("showGrid",    showGrid, nullptr);
    return st;
}

void HarmonicRollModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("viewMode"))    viewMode    = (ViewMode) juce::jlimit (0, 2, (int) st.getProperty ("viewMode"));
    if (st.hasProperty ("octaveRange")) octaveRange = (OctaveRange) juce::jlimit (0, 3, (int) st.getProperty ("octaveRange"));
    if (st.hasProperty ("colorMode"))   colorMode   = (ColorMode) juce::jlimit (0, 3, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("scrollSpeed")) scrollSpeed = (float) juce::jlimit (20.0, 180.0, (double) st.getProperty ("scrollSpeed"));
    if (st.hasProperty ("sensitivity")) sensitivity = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("sensitivity"));
    if (st.hasProperty ("sharpFocus"))  sharpFocus  = (bool) st.getProperty ("sharpFocus");
    if (st.hasProperty ("showChord"))   showChord   = (bool) st.getProperty ("showChord");
    if (st.hasProperty ("showGrid"))    showGrid    = (bool) st.getProperty ("showGrid");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
