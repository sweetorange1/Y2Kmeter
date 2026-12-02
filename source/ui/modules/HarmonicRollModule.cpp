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

    inline int keyStripWidthFor (juce::Rectangle<int> pane) noexcept
    {
        return juce::jlimit (22, 42, pane.getWidth() / 8);
    }
}

HarmonicRollModule::HarmonicRollModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::harmonicRoll),
      hub (h)
{
    setTitleText ("Transcriber");
    setDefaultSize (600, 300);
    setControlPanelEnabled (true);

    rollCols.assign ((size_t) (kHistoryCols * kNumSemitones), 0);
    preparedSampleRate = hub.getSampleRate();
    engine.prepare (preparedSampleRate);

    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.addFrameListener (this);
}

HarmonicRollModule::~HarmonicRollModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Oscilloscope);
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

HarmonicRollModule::PaneRects HarmonicRollModule::computePaneRects (juce::Rectangle<int> canvas) const noexcept
{
    PaneRects p;
    const auto inner = canvas.reduced (2);
    if (inner.getWidth() < 16 || inner.getHeight() < 16)
        return p;

    const int activeCount = (showRoll ? 1 : 0) + (showWheel ? 1 : 0) + (showTuner ? 1 : 0);
    constexpr int kDiv = 3;

    if (activeCount <= 1)
    {
        if (showRoll)       p.roll  = inner;
        else if (showWheel) p.wheel = inner;
        else                p.tuner = inner;
        return p;
    }

    const bool wide = inner.getWidth() >= (int) ((float) inner.getHeight() * 1.05f);

    if (activeCount == 2)
    {
        if (wide)
        {
            const float split = showRoll ? (showWheel ? 0.58f : 0.62f) : 0.50f;
            const int leftW = juce::jlimit (20, juce::jmax (20, inner.getWidth() - kDiv - 20),
                                            juce::roundToInt ((float) (inner.getWidth() - kDiv) * split));
            const auto leftR  = inner.withWidth (leftW);
            p.divPrimary      = { inner.getX() + leftW + 1, inner.getY() + 2, 1, juce::jmax (0, inner.getHeight() - 4) };
            const auto rightR = inner.withTrimmedLeft (leftW + kDiv);

            if (showRoll && showWheel)      { p.roll = leftR;  p.wheel = rightR; }
            else if (showRoll && showTuner) { p.roll = leftR;  p.tuner = rightR; }
            else                            { p.wheel = leftR; p.tuner = rightR; }
        }
        else
        {
            const float split = showRoll ? 0.58f : 0.54f;
            const int topH = juce::jlimit (20, juce::jmax (20, inner.getHeight() - kDiv - 20),
                                           juce::roundToInt ((float) (inner.getHeight() - kDiv) * split));
            const auto topR = inner.withHeight (topH);
            p.divPrimary    = { inner.getX() + 2, inner.getY() + topH + 1, juce::jmax (0, inner.getWidth() - 4), 1 };
            const auto botR = inner.withTrimmedTop (topH + kDiv);

            if (showRoll && showWheel)      { p.roll = topR;  p.wheel = botR; }
            else if (showRoll && showTuner) { p.roll = topR;  p.tuner = botR; }
            else                            { p.wheel = topR; p.tuner = botR; }
        }
        return p;
    }

    // All 3 active (default!)
    if (wide)
    {
        // Left 56% = Piano Roll, Right 44% = Top Chroma Wheel (58%) + Bottom Tuner (42%)
        const int leftW = juce::jlimit (30, juce::jmax (30, inner.getWidth() - kDiv - 30),
                                        juce::roundToInt ((float) (inner.getWidth() - kDiv) * 0.56f));
        p.roll       = inner.withWidth (leftW);
        p.divPrimary = { inner.getX() + leftW + 1, inner.getY() + 2, 1, juce::jmax (0, inner.getHeight() - 4) };

        const auto rightArea = inner.withTrimmedLeft (leftW + kDiv);
        const int topH = juce::jlimit (24, juce::jmax (24, rightArea.getHeight() - kDiv - 24),
                                       juce::roundToInt ((float) (rightArea.getHeight() - kDiv) * 0.56f));
        p.wheel        = rightArea.withHeight (topH);
        p.divSecondary = { rightArea.getX() + 2, rightArea.getY() + topH + 1, juce::jmax (0, rightArea.getWidth() - 4), 1 };
        p.tuner        = rightArea.withTrimmedTop (topH + kDiv);
    }
    else
    {
        // Top 54% = Piano Roll, Bottom 46% = Left Chroma Wheel (50%) + Right Tuner (50%)
        const int topH = juce::jlimit (30, juce::jmax (30, inner.getHeight() - kDiv - 30),
                                       juce::roundToInt ((float) (inner.getHeight() - kDiv) * 0.54f));
        p.roll       = inner.withHeight (topH);
        p.divPrimary = { inner.getX() + 2, inner.getY() + topH + 1, juce::jmax (0, inner.getWidth() - 4), 1 };

        const auto botArea = inner.withTrimmedTop (topH + kDiv);
        const int leftW = juce::jlimit (24, juce::jmax (24, botArea.getWidth() - kDiv - 24),
                                        (botArea.getWidth() - kDiv) / 2);
        p.wheel        = botArea.withWidth (leftW);
        p.divSecondary = { botArea.getX() + leftW + 1, botArea.getY() + 2, 1, juce::jmax (0, botArea.getHeight() - 4) };
        p.tuner        = botArea.withTrimmedLeft (leftW + kDiv);
    }

    return p;
}

void HarmonicRollModule::getVisibleMidiBounds (int& loMidi, int& hiMidi) const noexcept
{
    switch (octaveRange)
    {
        case OctaveRange::bass:  loMidi = 21; hiMidi = 59; break; // A0..B3 (808 / bass)
        case OctaveRange::mid:   loMidi = 36; hiMidi = 83; break; // C2..B5 (chords / piano)
        case OctaveRange::vocal: loMidi = 48; hiMidi = 96; break; // C3..C7 (vocal / lead)
        case OctaveRange::full:
        default:                 loMidi = 21; hiMidi = 96; break; // A0..C7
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

void HarmonicRollModule::updateAnalysis (const AnalyserHub::FrameSnapshot& frame)
{
    const float dtSec = frame.dtSec;

    const double srNow = hub.getSampleRate();
    if (srNow > 1000.0 && std::abs (srNow - preparedSampleRate) > 1.0)
    {
        preparedSampleRate = srNow;
        engine.prepare (preparedSampleRate);
        hasOscCursor = false;
    }

    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int kBufN = AnalyserHub::oscilloscopeBufferSize;
        int toTake = 0;

        if (! hasOscCursor || frame.oscTotalSamples < lastOscTotal)
        {
            toTake = kBufN;
            hasOscCursor = true;
        }
        else
        {
            const juce::uint64 delta = frame.oscTotalSamples - lastOscTotal;
            toTake = (int) juce::jmin<juce::uint64> (delta, (juce::uint64) kBufN);
        }
        lastOscTotal = frame.oscTotalSamples;

        if (toTake > 0)
        {
            const int offset = kBufN - toTake;
            engine.pushStereoAsMono (frame.oscL.data() + offset,
                                     frame.oscR.data() + offset,
                                     toTake);
        }
    }

    analysisTimerSec += dtSec;
    if (analysisTimerSec >= 0.028f)
    {
        analysisTimerSec = 0.0f;

        y2k::harmonic::AnalysisConfig cfg;
        cfg.sensitivity    = sensitivity;
        cfg.harmonicReject = harmonicReject;
        cfg.polyphonic     = polyphonic && (showRoll || showWheel);
        getVisibleMidiBounds (cfg.minMidi, cfg.maxMidi);

        lastResult = engine.analyse (cfg);
    }

    const float atk = 1.0f - std::exp (-dtSec * 34.0f);
    const float rel = 1.0f - std::exp (-dtSec * 12.0f);
    for (int i = 0; i < kNumSemitones; ++i)
    {
        const float target = lastResult.noteEnergy[(size_t) i];
        const float cur    = noteSmooth[(size_t) i];
        noteSmooth[(size_t) i] = cur + (target - cur) * (target > cur ? atk : rel);
        if (noteSmooth[(size_t) i] < 0.01f)
            noteSmooth[(size_t) i] = 0.0f;
    }

    const float cSmooth = 1.0f - std::exp (-dtSec * 16.0f);
    const float tDecay  = std::exp (-dtSec * 2.6f);
    for (int pc = 0; pc < 12; ++pc)
    {
        chroma[(size_t) pc] += (lastResult.chroma[(size_t) pc] - chroma[(size_t) pc]) * cSmooth;
        chromaTrail[(size_t) pc] = juce::jmax (chroma[(size_t) pc], chromaTrail[(size_t) pc] * tDecay);
    }

    if (lastResult.pitchValid)
    {
        const bool noteChanged = (! tunerValid || lastResult.dominantMidi != tunerMidi);
        tunerValid      = true;
        tunerMidi       = lastResult.dominantMidi;
        tunerFreqHz     = lastResult.dominantFreqHz;
        tunerCents      = lastResult.dominantCents;
        tunerConfidence = lastResult.pitchConfidence;
        if (noteChanged)
            tunerSmoothCent = tunerCents;
        else
            tunerSmoothCent += (tunerCents - tunerSmoothCent) * (1.0f - std::exp (-dtSec * 20.0f));
    }
    else
    {
        tunerConfidence *= std::exp (-dtSec * 8.0f);
        if (tunerConfidence < 0.08f)
            tunerValid = false;
    }

    if (lastResult.pitchValid && ! lastResult.chordName.empty())
    {
        const juce::String nextLbl (lastResult.chordName);
        if (nextLbl == candidateLabel)
        {
            candidateHoldSec += dtSec;
            if (candidateHoldSec >= 0.055f || displayedLabel.isEmpty())
            {
                displayedLabel  = nextLbl;
                detectedRootPc  = lastResult.chordRootPc;
                labelConfidence = juce::jmax (lastResult.chordConfidence, lastResult.pitchConfidence);

                if (lastResult.isSingleNote)
                {
                    const int cInt = juce::roundToInt (tunerSmoothCent);
                    displayedSubLabel = juce::String (tunerFreqHz, 1) + " Hz  "
                                        + (cInt >= 0 ? "+" : "") + juce::String (cInt) + "c";
                }
                else
                {
                    auto sorted = lastResult.activeNotes;
                    std::sort (sorted.begin(), sorted.end(),
                               [] (const auto& a, const auto& b) { return a.midi < b.midi; });
                    juce::String notesStr;
                    for (size_t k = 0; k < sorted.size() && k < 4; ++k)
                    {
                        if (k > 0) notesStr += " ";
                        notesStr += midiToName (sorted[k].midi);
                    }
                    displayedSubLabel = notesStr;
                }
            }
        }
        else
        {
            candidateLabel   = nextLbl;
            candidateHoldSec = 0.0f;
        }
    }
    else
    {
        labelConfidence *= std::exp (-dtSec * 5.0f);
        if (labelConfidence < 0.08f)
        {
            displayedLabel.clear();
            displayedSubLabel.clear();
            detectedRootPc = -1;
        }
    }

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

    updateAnalysis (frame);

    if (wantsGlSnapshot())
        buildGlSnapshot();

    repaintFrameContent();
}

void HarmonicRollModule::buildPianoRollVerts (std::vector<float>& v, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 30 || pane.getHeight() < 24)
        return;

    const auto clip = pane.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const int numVis = hiMidi - loMidi + 1;

    const int keyW = keyStripWidthFor (pane);
    const auto keyRect  = juce::Rectangle<float> ((float) pane.getX(),
                                                  (float) pane.getY(),
                                                  (float) keyW,
                                                  (float) pane.getHeight());
    const auto rollRect = juce::Rectangle<float> (keyRect.getRight() + 2.0f,
                                                  keyRect.getY(),
                                                  juce::jmax (10.0f, (float) pane.getRight() - (keyRect.getRight() + 2.0f)),
                                                  keyRect.getHeight());

    const float rowH = rollRect.getHeight() / (float) numVis;

    if (! chromaKey && showGrid)
    {
        const auto laneShade  = dark ? juce::Colours::black.withAlpha (0.24f)
                                     : PinkXP::ink.withAlpha (0.055f);
        const auto octLineCol = PinkXP::ink.withAlpha (dark ? 0.28f : 0.20f);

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

    const float colW = rollRect.getWidth() / (float) kHistoryCols;
    const float gapY = (rowH > 4.0f) ? 0.6f : 0.0f;

    for (int colOffset = 0; colOffset < kHistoryCols; ++colOffset)
    {
        const int ringIdx = (rollWriteCol - 1 - colOffset + kHistoryCols) % kHistoryCols;
        const uint8_t* colData = rollCols.data() + (size_t) ringIdx * kNumSemitones;
        const float x0 = rollRect.getX() + (float) colOffset * colW;
        const float xW = colW + 0.45f;
        const float ageFade = 1.0f - 0.50f * ((float) colOffset / (float) kHistoryCols);

        for (int i = 0; i < numVis; ++i)
        {
            const int noteIdx = (loMidi - kMinMidi) + i;
            const uint8_t raw = colData[noteIdx];
            if (raw < 20)
                continue;

            const float e = (float) raw / 255.0f;
            const float yBottom = rollRect.getBottom() - (float) i * rowH;
            const float yTop    = yBottom - rowH;
            const auto col = noteColour (loMidi + i, e).withMultipliedAlpha (ageFade * (0.35f + 0.65f * e));

            y2k::lab::appendClippedQuad (v,
                                         { x0, yTop + gapY * 0.5f, xW, juce::jmax (1.5f, rowH - gapY) },
                                         clip, col);

            if (e > 0.50f && rowH >= 3.0f)
            {
                const auto core = PinkXP::Craft::adaptiveNeonCore (col, 0.55f).withAlpha (ageFade * 0.88f);
                const float ch = juce::jmax (1.0f, rowH * 0.36f);
                y2k::lab::appendClippedQuad (v, { x0, yTop + (rowH - ch) * 0.5f, xW, ch }, clip, core);
            }
        }
    }

    const auto whiteRest = dark ? juce::Colour (0xFFDCE2ECu).withAlpha (chromaKey ? 0.65f : 0.90f)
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
        const float kw      = blk ? (keyRect.getWidth() * 0.66f) : keyRect.getWidth();

        if (! blk)
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, keyRect.getWidth(), rowH }, clip, whiteRest);
        else
        {
            y2k::lab::appendClippedQuad (v, { keyRect.getX() + kw, yTop, keyRect.getWidth() - kw, rowH }, clip, whiteRest.withMultipliedAlpha (0.85f));
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, kw, rowH }, clip, blackRest);
        }

        if (e > 0.08f)
        {
            const auto lit = noteColour (midi, e).withAlpha (juce::jlimit (0.0f, 1.0f, 0.35f + e * 0.65f));
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, kw, rowH }, clip, lit);
            y2k::lab::appendClippedQuad (v, { keyRect.getX() + kw - 3.0f, yTop, 3.0f, rowH }, clip,
                                         PinkXP::Craft::adaptiveNeonCore (lit, 0.65f));
        }

        if (rowH >= 2.5f)
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yBottom - 0.7f, keyRect.getWidth(), 0.7f }, clip, keyLine);
    }

    y2k::lab::appendClippedQuad (v, { keyRect.getRight(), keyRect.getY(), 2.0f, keyRect.getHeight() }, clip,
                                 PinkXP::ink.withAlpha (chromaKey ? 0.55f : 0.72f));

    if (hoverActive && rollRect.contains (hoverPos.toFloat()))
    {
        const auto hCol = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 3.0f).withAlpha (0.75f);
        y2k::lab::appendClippedQuad (v, { rollRect.getX(), (float) hoverPos.y - 0.5f, rollRect.getWidth(), 1.0f }, clip, hCol);
        y2k::lab::appendClippedQuad (v, { (float) hoverPos.x - 0.5f, rollRect.getY(), 1.0f, rollRect.getHeight() }, clip, hCol.withAlpha (0.45f));
    }
}

void HarmonicRollModule::buildChromaWheelVerts (std::vector<float>& v, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 32 || pane.getHeight() < 32)
        return;

    const auto clip = pane.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR   = juce::jmax (16.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f);
    const float innerR = maxR * 0.30f;
    const float nodeR  = maxR * 0.74f;

    const auto gridCol = PinkXP::ink.withAlpha (dark ? 0.24f : 0.18f);

    if (! chromaKey && showGrid)
    {
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR,   1.1f, gridCol, clip, 56);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, nodeR,  0.9f, gridCol.withMultipliedAlpha (0.75f), clip, 56);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.3f, gridCol.withMultipliedAlpha (1.2f), clip, 44);

        for (int i = 0; i < 12; ++i)
        {
            const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
            y2k::lab::appendClippedLine (v,
                                         cx + std::cos (a) * innerR, cy + std::sin (a) * innerR,
                                         cx + std::cos (a) * maxR,   cy + std::sin (a) * maxR,
                                         0.50f, gridCol.withMultipliedAlpha (0.55f), clip);
        }
    }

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

        if (tr > 0.05f)
        {
            const float rOut = innerR + (nodeR - innerR) * (0.15f + 0.85f * tr);
            y2k::lab::appendClippedRingArc (v, cx, cy, innerR + 1.2f, rOut,
                                            a - sectorStep * 0.36f, a + sectorStep * 0.36f,
                                            5, col.withMultipliedAlpha (0.12f * tr),
                                            col.withMultipliedAlpha (0.38f * tr), clip);
        }

        if (e > 0.08f)
        {
            const float rBar = nodeR + (maxR - nodeR) * e;
            y2k::lab::appendClippedRingArc (v, cx, cy, nodeR, rBar,
                                            a - sectorStep * 0.32f, a + sectorStep * 0.32f,
                                            5, col.withMultipliedAlpha (0.68f),
                                            PinkXP::Craft::adaptiveNeonCore (col, 0.38f), clip);
        }

        const float px = cx + std::cos (a) * nodeR;
        const float py = cy + std::sin (a) * nodeR;
        const float orbR = juce::jlimit (2.0f, 7.5f, maxR * 0.035f + e * maxR * 0.048f);
        y2k::lab::appendClippedDisc (v, px, py, orbR,
                                     e > 0.14f ? col : gridCol.withMultipliedAlpha (1.2f), clip, 12);
        if (e > 0.30f)
            y2k::lab::appendClippedDisc (v, px, py, orbR * 0.48f,
                                         PinkXP::Craft::adaptiveNeonCore (col, 0.65f), clip, 8);

        if (e > 0.22f)
            activePts.push_back ({ px, py, e, pc, col });
    }

    if (activePts.size() == 1)
    {
        const auto& p = activePts.front();
        const float dx = p.x - cx, dy = p.y - cy;
        const float len = juce::jmax (1.0f, std::hypot (dx, dy));
        y2k::lab::appendSkinLine (v, cx + (dx / len) * innerR, cy + (dy / len) * innerR,
                                  p.x, p.y, 1.8f, p.col.withAlpha (0.92f), clip, true);
    }
    else if (activePts.size() >= 2)
    {
        if (activePts.size() >= 3)
        {
            float avgX = 0.0f, avgY = 0.0f;
            for (const auto& p : activePts) { avgX += p.x; avgY += p.y; }
            avgX /= (float) activePts.size();
            avgY /= (float) activePts.size();

            const auto coreCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 0.9f)
                                                      : y2k::lab::primaryAccent()).withAlpha (0.20f);
            const auto centerV = y2k::lab::makeColorVert (avgX, avgY, coreCol);
            for (size_t i = 0; i < activePts.size(); ++i)
            {
                const auto& p0 = activePts[i];
                const auto& p1 = activePts[(i + 1) % activePts.size()];
                y2k::lab::appendClippedTri (v, centerV,
                                            y2k::lab::makeColorVert (p0.x, p0.y, p0.col.withAlpha (0.30f)),
                                            y2k::lab::makeColorVert (p1.x, p1.y, p1.col.withAlpha (0.30f)),
                                            clip);
            }
        }
        for (size_t i = 0; i < activePts.size(); ++i)
        {
            const auto& p0 = activePts[i];
            const auto& p1 = activePts[(i + 1) % activePts.size()];
            y2k::lab::appendSkinLine (v, p0.x, p0.y, p1.x, p1.y, 1.35f,
                                      p0.col.interpolatedWith (p1.col, 0.5f).withAlpha (0.90f), clip, true);
        }
    }

    const auto hubBg = chromaKey ? juce::Colours::transparentBlack
                                 : PinkXP::content.interpolatedWith (PinkXP::ink, dark ? 0.08f : 0.04f);
    if (! chromaKey)
        y2k::lab::appendClippedDisc (v, cx, cy, innerR - 1.0f, hubBg, clip, 32);
    const auto hubRing = (detectedRootPc >= 0 && labelConfidence > 0.15f)
                             ? noteColour (60 + detectedRootPc, 1.0f)
                             : y2k::lab::primaryAccent().withAlpha (0.55f);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.6f, hubRing, clip, 36);
}

void HarmonicRollModule::buildTunerVerts (std::vector<float>& v, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 40 || pane.getHeight() < 36)
        return;

    const auto clip = pane.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float pad = juce::jlimit (4.0f, 10.0f, clip.getHeight() * 0.06f);
    const float w   = clip.getWidth() - pad * 2.0f;
    const float h   = clip.getHeight() - pad * 2.0f;
    if (w < 30.0f || h < 28.0f)
        return;

    const bool compact = (h < 140.0f);
    const float barY = clip.getY() + pad + h * (compact ? 0.34f : 0.40f);
    const float barH = juce::jlimit (10.0f, 24.0f, h * (compact ? 0.18f : 0.14f));
    const auto  barR = juce::Rectangle<float> (clip.getX() + pad, barY, w, barH);

    constexpr int kNumLeds = 21;
    const float gap = (w > 180.0f) ? 2.0f : 1.0f;
    const float cellW = (barR.getWidth() - (float) (kNumLeds - 1) * gap) / (float) kNumLeds;
    const int activeIdx = tunerValid ? juce::jlimit (0, kNumLeds - 1, juce::roundToInt ((tunerSmoothCent + 50.0f) / 5.0f)) : -1;
    const bool inTune = tunerValid && std::abs (tunerSmoothCent) <= 5.5f;

    for (int i = 0; i < kNumLeds; ++i)
    {
        const float x = barR.getX() + (float) i * (cellW + gap);
        const bool isCenter = (i == 10);
        const float distFromCenter = std::abs ((float) i - 10.0f) / 10.0f;
        const auto segBase = isCenter ? PinkXP::ok
                                      : (distFromCenter < 0.45f ? PinkXP::warn : PinkXP::danger);

        bool lit = false;
        if (activeIdx >= 0)
            lit = (i == activeIdx) || (activeIdx < 10 && i > activeIdx && i <= 10)
                  || (activeIdx > 10 && i < activeIdx && i >= 10);

        const float yOff = isCenter ? -2.0f : 0.0f;
        const float ch   = isCenter ? barH + 4.0f : barH;
        const auto cellRect = juce::Rectangle<float> (x, barR.getY() + yOff, juce::jmax (1.2f, cellW), ch);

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

    if (tunerValid)
    {
        const float norm = (tunerSmoothCent + 50.0f) / 100.0f;
        const float nx = barR.getX() + norm * barR.getWidth();
        const auto needleCol = inTune ? PinkXP::ok : y2k::lab::primaryAccent();
        y2k::lab::appendSkinLine (v, nx, barR.getY() - 3.5f, nx, barR.getBottom() + 3.5f, 1.6f, needleCol, clip, true);
    }

    const float traceTop = barR.getBottom() + (compact ? 7.0f : 13.0f);
    const float traceH   = clip.getBottom() - pad - traceTop;
    if (traceH < 12.0f)
        return;

    const auto traceR = juce::Rectangle<float> (clip.getX() + pad, traceTop, w, traceH);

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
            y2k::lab::appendSkinLine (v, prevX, prevY, x, y, 1.25f, segCol, clip, true);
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

    const auto panes = computePaneRects (canvas);
    const auto clip  = canvas.toFloat();

    if (showRoll  && ! panes.roll.isEmpty())  buildPianoRollVerts   (stream.vertices, panes.roll);
    if (showWheel && ! panes.wheel.isEmpty()) buildChromaWheelVerts (stream.vertices, panes.wheel);
    if (showTuner && ! panes.tuner.isEmpty()) buildTunerVerts       (stream.vertices, panes.tuner);

    // Subtle 1px dividers between active sub-panes
    if (! PinkXP::isChromaKeySkin())
    {
        const auto divCol = PinkXP::ink.withAlpha (y2k::lab::isDarkCanvas() ? 0.28f : 0.22f);
        if (! panes.divPrimary.isEmpty())
            y2k::lab::appendClippedQuad (stream.vertices, panes.divPrimary.toFloat(), clip, divCol);
        if (! panes.divSecondary.isEmpty())
            y2k::lab::appendClippedQuad (stream.vertices, panes.divSecondary.toFloat(), clip, divCol);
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

void HarmonicRollModule::paintRollOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 30 || pane.getHeight() < 24)
        return;

    const bool chromaKey = PinkXP::isChromaKeySkin();
    const auto inkCol = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);
    const auto badge  = PinkXP::Craft::axisBadgeColours (PinkXP::content);

    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const int numVis = hiMidi - loMidi + 1;
    const int keyW   = keyStripWidthFor (pane);
    const float rowH = (float) pane.getHeight() / (float) numVis;

    if (! chromaKey)
    {
        for (int i = 0; i < numVis; ++i)
        {
            const int midi = loMidi + i;
            if ((midi % 12) == 0)
            {
                const float yBot = (float) pane.getBottom() - (float) i * rowH;
                const auto labelR = juce::Rectangle<int> (pane.getX() + 2,
                                                          juce::roundToInt (yBot - juce::jmax (10.0f, rowH)),
                                                          keyW - 3, 11);
                PinkXP::drawCachedText (g, midiToName (midi), labelR,
                                        juce::Justification::centredLeft, 7.5f, juce::Font::bold,
                                        juce::Colour (0xFF202028u), true);
            }
        }
    }

    if (showChord && pane.getWidth() >= 110)
    {
        const juce::String mainTxt = displayedLabel.isNotEmpty() ? displayedLabel : "--";
        const bool showSub = displayedSubLabel.isNotEmpty() && pane.getWidth() >= 160;
        const int boxW = showSub ? juce::jmin (128, pane.getWidth() - keyW - 14) : 56;
        const int boxH = showSub ? 32 : 20;
        const auto pill = juce::Rectangle<int> (pane.getRight() - boxW - 4, pane.getY() + 4, boxW, boxH);
        if (! chromaKey)
        {
            g.setColour (badge.fill);
            g.fillRect (pill);
            g.setColour (badge.border);
            g.drawRect (pill, 1);
        }
        const auto accentCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 1.0f) : y2k::lab::primaryAccent());
        g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
        g.setColour (displayedLabel.isNotEmpty() ? accentCol : inkCol.withAlpha (0.55f));
        g.drawText (mainTxt, pill.withHeight (showSub ? 17 : boxH).reduced (3, 0),
                    juce::Justification::centred, false);

        if (showSub)
        {
            g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::plain));
            g.setColour (badge.text.withAlpha (0.88f));
            g.drawText (displayedSubLabel, pill.withTrimmedTop (16).reduced (3, 0),
                        juce::Justification::centred, false);
        }
    }

    if (hoverActive && pane.contains (hoverPos) && hoverPos.x > pane.getX() + keyW + 2)
    {
        const float normY = 1.0f - (float) (hoverPos.y - pane.getY()) / juce::jmax (1.0f, (float) pane.getHeight());
        const int hoveredMidi = juce::jlimit (loMidi, hiMidi, loMidi + (int) std::floor (normY * (float) numVis));
        const float hz = y2k::harmonic::midiToFreq ((float) hoveredMidi);
        const juce::String txt = midiToName (hoveredMidi) + "  " + juce::String (hz, 1) + " Hz";
        const int tw = 92;
        const int tx = juce::jlimit (pane.getX() + keyW + 4, juce::jmax (pane.getX() + keyW + 4, pane.getRight() - tw - 4), hoverPos.x + 10);
        const int ty = juce::jlimit (pane.getY() + 4, juce::jmax (pane.getY() + 4, pane.getBottom() - 20), hoverPos.y - 18);
        const auto r = juce::Rectangle<int> (tx, ty, tw, 16);
        g.setColour (badge.fill);
        g.fillRect (r);
        g.setColour (badge.border);
        g.drawRect (r, 1);
        g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
        g.setColour (badge.text);
        g.drawText (txt, r, juce::Justification::centred, false);
    }
}

void HarmonicRollModule::paintWheelOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 48 || pane.getHeight() < 48)
        return;

    const bool dark = y2k::lab::isDarkCanvas();
    const auto inkCol = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);

    const float cx = (float) pane.getCentreX();
    const float cy = (float) pane.getCentreY();
    const float maxR = juce::jmax (16.0f, juce::jmin ((float) pane.getWidth(), (float) pane.getHeight()) * 0.44f);
    const float labelR = maxR * 0.90f;

    if (maxR >= 32.0f)
    {
        const float fontSz = maxR >= 65.0f ? 8.5f : 7.5f;
        for (int i = 0; i < 12; ++i)
        {
            const int pc = kFifthsOrder[i];
            const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
            const float lx = cx + std::cos (a) * labelR;
            const float ly = cy + std::sin (a) * labelR;
            const bool active = chroma[(size_t) pc] > 0.25f;
            const auto col = active ? noteColour (60 + pc, 1.0f) : inkCol.withAlpha (dark ? 0.68f : 0.62f);
            PinkXP::drawCachedText (g, kNoteNames[pc],
                                    juce::Rectangle<int> (juce::roundToInt (lx - 13.0f), juce::roundToInt (ly - 6.5f), 26, 13),
                                    juce::Justification::centred, active ? (fontSz + 0.8f) : fontSz,
                                    active ? juce::Font::bold : juce::Font::plain, col, true);
        }
    }

    if (showChord)
    {
        const juce::String txt = displayedLabel.isNotEmpty() ? displayedLabel : "--";
        const auto cCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 1.0f) : inkCol.withAlpha (0.55f));
        const int boxS = juce::jmax (14, juce::roundToInt (maxR * 0.52f));
        g.setFont (PinkXP::getFont (juce::jlimit (8.0f, 15.0f, maxR * 0.16f), juce::Font::bold));
        g.setColour (cCol);
        g.drawText (txt, juce::Rectangle<int> (juce::roundToInt (cx) - boxS, juce::roundToInt (cy) - 12, boxS * 2, 24),
                    juce::Justification::centred, false);
    }
}

void HarmonicRollModule::paintTunerOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 48 || pane.getHeight() < 36)
        return;

    const bool chromaKey = PinkXP::isChromaKeySkin();
    const auto inkCol = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);

    const int pad = juce::jlimit (4, 10, (int) ((float) pane.getHeight() * 0.06f));
    const int h   = pane.getHeight() - pad * 2;
    const bool compact = (h < 140);

    const juce::String noteTxt = tunerValid ? midiToName (tunerMidi) : "--";
    const int cInt = juce::roundToInt (tunerSmoothCent);
    const bool inTune = tunerValid && std::abs (tunerSmoothCent) <= 5.5f;
    const auto mainCol = tunerValid ? (inTune ? PinkXP::ok : y2k::lab::primaryAccent())
                                    : inkCol.withAlpha (0.45f);

    const juce::String detail = tunerValid
                                    ? (juce::String (tunerFreqHz, 1) + " Hz  "
                                       + (cInt >= 0 ? "+" : "") + juce::String (cInt) + "c")
                                    : y2k::tr ("Listening for pitch...");

    const auto topArea = juce::Rectangle<int> (pane.getX() + pad, pane.getY() + pad,
                                               pane.getWidth() - pad * 2,
                                               juce::jmax (18, (int) ((float) h * (compact ? 0.30f : 0.36f))));

    if (compact)
    {
        // Compact single-row header: Note on left, Hz + cents on right
        const int noteW = juce::jmin (62, topArea.getWidth() * 38 / 100);
        g.setFont (PinkXP::getFont (juce::jlimit (10.0f, 16.0f, (float) topArea.getHeight() * 0.52f), juce::Font::bold));
        g.setColour (mainCol);
        g.drawText (noteTxt, topArea.withWidth (noteW), juce::Justification::centredLeft, false);

        g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::bold));
        g.setColour (inkCol.withAlpha (tunerValid ? 0.85f : 0.48f));
        g.drawText (detail, topArea.withTrimmedLeft (noteW), juce::Justification::centredRight, false);
    }
    else
    {
        g.setFont (PinkXP::getFont (juce::jlimit (14.0f, 28.0f, (float) topArea.getHeight() * 0.42f), juce::Font::bold));
        g.setColour (mainCol);
        g.drawText (noteTxt, topArea.withHeight (topArea.getHeight() * 64 / 100), juce::Justification::centred, false);

        g.setFont (PinkXP::getAxisFont (9.5f, juce::Font::bold));
        g.setColour (inkCol.withAlpha (tunerValid ? 0.85f : 0.48f));
        g.drawText (detail, topArea.withTrimmedTop (topArea.getHeight() * 62 / 100), juce::Justification::centred, false);

        if (! chromaKey)
        {
            const int barY = pane.getY() + pad + (int) ((float) h * 0.40f) + juce::jlimit (10, 24, (int) ((float) h * 0.14f)) + 1;
            const auto mkCol = inkCol.withAlpha (0.55f);
            PinkXP::drawCachedText (g, "-50c", juce::Rectangle<int> (pane.getX() + pad, barY, 36, 12), juce::Justification::centredLeft, 8.0f, juce::Font::plain, mkCol, true);
            PinkXP::drawCachedText (g, "0c",   juce::Rectangle<int> (pane.getCentreX() - 18, barY, 36, 12), juce::Justification::centred, 8.0f, juce::Font::bold, PinkXP::ok.withAlpha (0.85f), true);
            PinkXP::drawCachedText (g, "+50c", juce::Rectangle<int> (pane.getRight() - pad - 36, barY, 36, 12), juce::Justification::centredRight, 8.0f, juce::Font::plain, mkCol, true);
        }
    }
}

void HarmonicRollModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (canvas.getWidth() < 32 || canvas.getHeight() < 32)
        return;

    const auto panes = computePaneRects (canvas);
    if (showRoll  && ! panes.roll.isEmpty())  paintRollOverlay  (g, panes.roll);
    if (showWheel && ! panes.wheel.isEmpty()) paintWheelOverlay (g, panes.wheel);
    if (showTuner && ! panes.tuner.isEmpty()) paintTunerOverlay (g, panes.tuner);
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
    const auto panes = computePaneRects (canvasBounds());
    const bool inside = showRoll && panes.roll.contains (hoverPos);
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
    const auto panes = computePaneRects (canvasBounds());
    hoverActive = showRoll && panes.roll.contains (hoverPos);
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
    // Tab 1: Show (exact PhaseModule toggle pattern, default all 3 ON)
    out.push_back (ParamDef::toggle ("itemRoll", "Piano roll",
                                     y2k::help::make ("Piano roll", "Vertical A0-C7 keyboard with scrolling harmonic note ribbons and chord readout."))
                       .in ("Show"));
    out.push_back (ParamDef::toggle ("itemWheel", "Chroma wheel",
                                     y2k::help::make ("Chroma wheel", "12-tone Circle-of-Fifths radial mandala with live chord constellation geometry."))
                       .in ("Show"));
    out.push_back (ParamDef::toggle ("itemTuner", "Tuner",
                                     y2k::help::make ("Tuner", "Sub-cent chromatic LED tuning bar (-50c..+50c) with scrolling pitch glide trace."))
                       .in ("Show"));

    // Tab 2: Analysis
    out.push_back (ParamDef::choice ("polyMode", "Pitch mode",
                                     { "Polyphonic", "Mono / 808" },
                                     y2k::help::make ("Pitch mode",
                                                      "Polyphonic: tracks chords and up to 6 simultaneous notes with harmonic cancellation.\n"
                                                      "Mono / 808: strict single-fundamental tracking with YIN sub-cent lock."))
                       .in ("Analysis"));
    out.push_back (ParamDef::toggle ("harmonicReject", "Harmonic filter",
                                     y2k::help::make ("Harmonic filter",
                                                      "Uses iterative harmonic matching & overtone subtraction so single notes do not leak octave/fifth ghost keys."))
                       .in ("Analysis"));
    out.push_back (ParamDef::slider ("sensitivity", "Sensitivity", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Sensitivity", "Boosts quiet melodic harmonics or tightens gate for loud mixes."))
                       .in ("Analysis"));
    out.push_back (ParamDef::choice ("octaveRange", "Octave range",
                                     { "Full (A0-C7)", "Bass / 808 (A0-B3)", "Mid (C2-B5)", "Vocal (C3-C7)" },
                                     y2k::help::make ("Octave range", "Focus on sub-bass 808s, mid harmony, vocals, or full piano range."))
                       .in ("Analysis")
                       .when ([this] { return showRoll || showTuner; }));

    // Tab 3: Style
    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
                                     { "Pitch", "Theme", "Dual Accent", "Heat" },
                                     y2k::help::make ("Colour mode", "Color notes by 12-tone pitch class, current theme, dual accent, or magma heat."))
                       .in ("Style"));
    out.push_back (ParamDef::slider ("scrollSpeed", "Scroll speed", 20.0, 180.0, 5.0, " px/s",
                                     y2k::help::make ("Scroll speed", "Horizontal scrolling speed of the piano roll."))
                       .in ("Style")
                       .when ([this] { return showRoll; }));
    out.push_back (ParamDef::toggle ("showChord", "Chord readout",
                                     y2k::help::make ("Chord readout", "Shows real-time detected note or chord badge."))
                       .in ("Style")
                       .when ([this] { return showRoll || showWheel; }));
    out.push_back (ParamDef::toggle ("showGrid", "Reference grid",
                                     y2k::help::make ("Reference grid", "Shows octave lanes, fifths spokes, and tuner reference lines."))
                       .in ("Style"));
}

double HarmonicRollModule::getParamValue (const juce::String& id) const
{
    if (id == "itemRoll")       return showRoll ? 1.0 : 0.0;
    if (id == "itemWheel")      return showWheel ? 1.0 : 0.0;
    if (id == "itemTuner")      return showTuner ? 1.0 : 0.0;
    if (id == "octaveRange")    return (double) (int) octaveRange;
    if (id == "colorMode")      return (double) (int) colorMode;
    if (id == "polyMode")       return polyphonic ? 0.0 : 1.0;
    if (id == "harmonicReject") return harmonicReject ? 1.0 : 0.0;
    if (id == "scrollSpeed")    return (double) scrollSpeed;
    if (id == "sensitivity")    return (double) sensitivity;
    if (id == "showChord")      return showChord ? 1.0 : 0.0;
    if (id == "showGrid")       return showGrid ? 1.0 : 0.0;
    return 0.0;
}

void HarmonicRollModule::setParamValue (const juce::String& id, double v)
{
    if (id == "itemRoll" || id == "itemWheel" || id == "itemTuner")
    {
        bool r = showRoll, w = showWheel, t = showTuner;
        const bool on = (v >= 0.5);
        if (id == "itemRoll")       r = on;
        else if (id == "itemWheel") w = on;
        else                        t = on;
        if (! r && ! w && ! t)
            return; // Keep at least one sub-module visible (matches PhaseModule)
        showRoll  = r;
        showWheel = w;
        showTuner = t;
    }
    else if (id == "octaveRange")    octaveRange    = (OctaveRange) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "colorMode")      colorMode      = (ColorMode) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polyMode")       polyphonic     = (juce::roundToInt (v) == 0);
    else if (id == "harmonicReject") harmonicReject = (v >= 0.5);
    else if (id == "scrollSpeed")    scrollSpeed    = (float) juce::jlimit (20.0, 180.0, v);
    else if (id == "sensitivity")    sensitivity    = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "showChord")      showChord      = (v >= 0.5);
    else if (id == "showGrid")       showGrid       = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree HarmonicRollModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("itemRoll",       showRoll, nullptr);
    st.setProperty ("itemWheel",      showWheel, nullptr);
    st.setProperty ("itemTuner",      showTuner, nullptr);
    st.setProperty ("octaveRange",    (int) octaveRange, nullptr);
    st.setProperty ("colorMode",      (int) colorMode, nullptr);
    st.setProperty ("polyMode",       polyphonic ? 0 : 1, nullptr);
    st.setProperty ("harmonicReject", harmonicReject, nullptr);
    st.setProperty ("scrollSpeed",    (double) scrollSpeed, nullptr);
    st.setProperty ("sensitivity",    (double) sensitivity, nullptr);
    st.setProperty ("showChord",      showChord, nullptr);
    st.setProperty ("showGrid",       showGrid, nullptr);
    return st;
}

void HarmonicRollModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("itemRoll"))  showRoll  = (bool) st.getProperty ("itemRoll");
    if (st.hasProperty ("itemWheel")) showWheel = (bool) st.getProperty ("itemWheel");
    if (st.hasProperty ("itemTuner")) showTuner = (bool) st.getProperty ("itemTuner");
    if (! showRoll && ! showWheel && ! showTuner)
        showRoll = showWheel = showTuner = true;

    if (st.hasProperty ("octaveRange"))    octaveRange    = (OctaveRange) juce::jlimit (0, 3, (int) st.getProperty ("octaveRange"));
    if (st.hasProperty ("colorMode"))      colorMode      = (ColorMode) juce::jlimit (0, 3, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("polyMode"))       polyphonic     = ((int) st.getProperty ("polyMode") == 0);
    if (st.hasProperty ("harmonicReject")) harmonicReject = (bool) st.getProperty ("harmonicReject");
    if (st.hasProperty ("scrollSpeed"))    scrollSpeed    = (float) juce::jlimit (20.0, 180.0, (double) st.getProperty ("scrollSpeed"));
    if (st.hasProperty ("sensitivity"))    sensitivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("sensitivity"));
    if (st.hasProperty ("showChord"))      showChord      = (bool) st.getProperty ("showChord");
    if (st.hasProperty ("showGrid"))       showGrid       = (bool) st.getProperty ("showGrid");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
