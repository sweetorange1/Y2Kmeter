#include "source/ui/modules/BeatMatrixModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <cmath>

namespace
{
    constexpr const char* kBandNames[4] = { "KICK", "SNARE", "CLAP", "HAT" };

    // Band bin ranges inside 48-bin log spectrum (30 Hz..16 kHz)
    constexpr int kBandLo[4] = {  0, 12, 26, 36 };
    constexpr int kBandHi[4] = { 11, 25, 35, 47 };
}

BeatMatrixModule::BeatMatrixModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::beatMatrix),
      hub (h)
{
    setTitleText ("Beat Matrix");
    setDefaultSize (340, 300);
    setControlPanelEnabled (true);

    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.retain (AnalyserHub::Kind::MusicAnalysis);
    hub.addFrameListener (this);
}

BeatMatrixModule::~BeatMatrixModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::MusicAnalysis);
    hub.release (AnalyserHub::Kind::Spectrum);
}

juce::Rectangle<int> BeatMatrixModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content.reduced (4);
}

juce::Rectangle<int> BeatMatrixModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> BeatMatrixModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

juce::Colour BeatMatrixModule::bandColour (int band, float intensity) const noexcept
{
    const int b = juce::jlimit (0, kNumBands - 1, band);
    const float a = juce::jlimit (0.0f, 1.0f, intensity);
    if (colorMode == ColorMode::fourBand)
    {
        static constexpr juce::uint32 kCols[4] = {
            0xFFFF2D6Au, // KICK  - Electric Crimson Pink
            0xFFFFA818u, // SNARE - Acid Amber
            0xFF36F288u, // CLAP  - Cyber Mint
            0xFF1CE4FFu  // HAT   - Laser Cyan
        };
        auto c = juce::Colour (kCols[b]);
        if (! y2k::lab::isDarkCanvas())
            c = c.withMultipliedBrightness (0.80f);
        return c.withMultipliedAlpha (a);
    }
    if (colorMode == ColorMode::cyber)
    {
        const float u = (float) b / 3.0f;
        return y2k::lab::sampleStudioColour (1, u, a);
    }
    // Theme ramp
    const float u = 0.25f + 0.72f * ((float) b / 3.0f);
    return y2k::lab::sampleStudioColour (0, u, a);
}

void BeatMatrixModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

void BeatMatrixModule::updateOnsets (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;

    // Tempo clock from MusicAnalysis
    if (beatClock == BeatClock::fixed120)
    {
        activeBpm = 120.0f;
        bpmLocked = false;
    }
    else if (frame.has (AnalyserHub::Kind::MusicAnalysis)
             && frame.musicAnalysis.bpmValid
             && frame.musicAnalysis.bpm >= 50.0f && frame.musicAnalysis.bpm <= 220.0f)
    {
        activeBpm += (frame.musicAnalysis.bpm - activeBpm) * (1.0f - std::exp (-dt * 4.0f));
        bpmLocked = true;
    }
    else
    {
        bpmLocked = false;
    }

    const float barSeconds = (240.0f / juce::jmax (50.0f, activeBpm))
                             * (beatClock == BeatClock::halfBar ? 2.0f : 1.0f);
    barPhase01 = std::fmod (barPhase01 + dt / barSeconds, 1.0f);
    const int stepIdx = juce::jlimit (0, kRingSteps - 1, (int) (barPhase01 * (float) kRingSteps));
    currentBeat = (stepIdx / 4) % 4;

    // Pull L/R log spectrum
    hub.getSpectrumMagnitudesBlendedLR (specL, specR, kSpecN, 30.0f, 16000.0f, false, y2k::fscale::Scale::log);

    std::array<float, kNumBands> bandFlux {};
    std::array<float, kNumBands> bandSumL {};
    std::array<float, kNumBands> bandSumR {};
    std::array<float, kNumBands> bandMag  {};

    for (int i = 0; i < kSpecN; ++i)
    {
        const float l = (i < specL.size()) ? specL[i] : 0.0f;
        const float r = (i < specR.size()) ? specR[i] : 0.0f;
        const float m = std::log1p (120.0f * 0.5f * (l + r));
        const float posDiff = juce::jmax (0.0f, m - prevSpec[(size_t) i]);
        prevSpec[(size_t) i] = m;

        for (int b = 0; b < kNumBands; ++b)
        {
            if (i >= kBandLo[b] && i <= kBandHi[b])
            {
                bandFlux[(size_t) b] += posDiff;
                bandSumL[(size_t) b] += l;
                bandSumR[(size_t) b] += r;
                bandMag[(size_t) b]  += m;
            }
        }
    }

    const float decMul = 0.5f + decaySpeed * 0.85f;
    const float ringDecay = std::exp (-dt * 0.32f * decMul);
    const float padDecay  = std::exp (-dt * 6.5f * decMul);
    const float ripDecay  = std::exp (-dt * 4.2f * decMul);

    for (int b = 0; b < kNumBands; ++b)
    {
        for (int s = 0; s < kRingSteps; ++s)
            ringHits[(size_t) b][(size_t) s] *= ringDecay;
        for (int c = 0; c < 4; ++c)
        {
            padGlow[(size_t) b][(size_t) c]   *= padDecay;
            padRipple[(size_t) b][(size_t) c] *= ripDecay;
        }
    }

    for (int b = 0; b < kNumBands; ++b)
    {
        const float width = (float) (kBandHi[b] - kBandLo[b] + 1);
        const float flux  = bandFlux[(size_t) b] / width;
        const float mag   = bandMag[(size_t) b] / width;

        // Adaptive rolling flux baseline
        fluxAvg[(size_t) b] += (flux - fluxAvg[(size_t) b]) * (1.0f - std::exp (-dt * 4.5f));
        bandCooldown[(size_t) b] = juce::jmax (0.0f, bandCooldown[(size_t) b] - dt);
        bandFlash[(size_t) b]   *= std::exp (-dt * 7.5f * decMul);
        bandLevel[(size_t) b]   += (juce::jlimit (0.0f, 1.0f, mag * 0.28f) - bandLevel[(size_t) b]) * (1.0f - std::exp (-dt * 16.0f));

        const float totLR = bandSumL[(size_t) b] + bandSumR[(size_t) b];
        if (totLR > 1e-5f)
            bandPan[(size_t) b] = juce::jlimit (-1.0f, 1.0f, (bandSumR[(size_t) b] - bandSumL[(size_t) b]) / totLR);

        const float thresh = juce::jmax (0.055f, fluxAvg[(size_t) b] * (1.65f / juce::jmax (0.35f, sensitivity)));
        if (flux > thresh && bandCooldown[(size_t) b] <= 0.0f)
        {
            const float strength = juce::jlimit (0.30f, 1.0f, (flux - thresh * 0.5f) * 2.2f * sensitivity);
            bandFlash[(size_t) b]    = juce::jmax (bandFlash[(size_t) b], strength);
            bandCooldown[(size_t) b] = (b == 0) ? 0.095f : (b == 3 ? 0.055f : 0.075f);

            // Stamp Groove Ring step
            ringHits[(size_t) b][(size_t) stepIdx] = juce::jmax (ringHits[(size_t) b][(size_t) stepIdx], strength);

            // Light MPC pad matching stereo pan + slight rhythmic column variation
            float panNorm = 0.5f + bandPan[(size_t) b] * 0.9f;
            if (std::abs (bandPan[(size_t) b]) < 0.08f)
                panNorm = ((float) (stepIdx % 4) + 0.5f) / 4.0f;
            const int col = juce::jlimit (0, 3, (int) std::floor (juce::jlimit (0.0f, 0.999f, panNorm) * 4.0f));
            padGlow[(size_t) b][(size_t) col] = juce::jmax (padGlow[(size_t) b][(size_t) col], strength);

            // Spread subtle shockwave to adjacent pads
            for (int db = -1; db <= 1; ++db)
            {
                for (int dc = -1; dc <= 1; ++dc)
                {
                    if (db == 0 && dc == 0) continue;
                    const int nb = b + db, nc = col + dc;
                    if (nb >= 0 && nb < 4 && nc >= 0 && nc < 4)
                        padRipple[(size_t) nb][(size_t) nc] = juce::jmax (padRipple[(size_t) nb][(size_t) nc], strength * 0.45f);
                }
            }
        }
    }

    // Advance 4-lane Drum Roll history
    rollAccum += dt * 42.0f;
    const int steps = juce::jmin (4, (int) std::floor (rollAccum));
    rollAccum -= (float) steps;
    for (int s = 0; s < steps; ++s)
    {
        const bool newQuarter = (stepIdx % 4 == 0) && (stepIdx != lastBeatStep);
        if (newQuarter) lastBeatStep = stepIdx;
        rollBeatMark[(size_t) rollWrite] = newQuarter ? (stepIdx == 0 ? 2 : 1) : 0;
        for (int b = 0; b < kNumBands; ++b)
            rollHist[(size_t) b][(size_t) rollWrite] = juce::jmax (bandFlash[(size_t) b], bandLevel[(size_t) b] * 0.35f);
        rollWrite = (rollWrite + 1) % kRollHistory;
    }
}

void BeatMatrixModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    updateOnsets (frame);

    if (wantsGlSnapshot())
        buildGlSnapshot();

    repaintFrameContent();
}

void BeatMatrixModule::buildGrooveRingVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);
    const float hubR = maxR * 0.28f;
    const float ringBand = (maxR - hubR - 4.0f) / (float) kNumBands;

    const auto gridCol = PinkXP::ink.withAlpha (dark ? 0.24f : 0.16f);
    const float stepAngle = y2k::lab::kTwoPi / (float) kRingSteps;

    // 4 concentric 16-step groove tracks (KICK inner -> HAT outer)
    for (int b = 0; b < kNumBands; ++b)
    {
        const float rIn  = hubR + 2.0f + (float) b * ringBand + 1.5f;
        const float rOut = rIn + ringBand - 3.5f;
        const auto baseCol = bandColour (b, 1.0f);

        for (int s = 0; s < kRingSteps; ++s)
        {
            const float a0 = -y2k::lab::kPi * 0.5f + (float) s * stepAngle + 0.025f;
            const float a1 = a0 + stepAngle - 0.050f;
            const float hit = ringHits[(size_t) b][(size_t) s];

            if (! chromaKey)
            {
                const float restAlpha = (s % 4 == 0) ? (dark ? 0.16f : 0.11f) : (dark ? 0.08f : 0.06f);
                y2k::lab::appendClippedRingArc (v, cx, cy, rIn, rOut, a0, a1, 2,
                                                baseCol.withAlpha (restAlpha), baseCol.withAlpha (restAlpha), clip);
            }

            if (hit > 0.05f)
            {
                const float grow = (rOut - rIn) * (0.28f + 0.72f * hit);
                const float mR = 0.5f * (rIn + rOut);
                const auto litIn  = baseCol.withAlpha (0.40f + 0.55f * hit);
                const auto litOut = PinkXP::Craft::adaptiveNeonCore (baseCol, 0.42f * hit).withAlpha (0.55f + 0.45f * hit);
                y2k::lab::appendClippedRingArc (v, cx, cy, mR - grow * 0.5f, mR + grow * 0.5f, a0, a1, 2, litIn, litOut, clip);
            }
        }
    }

    // Quarter-note beat divider spokes
    if (! chromaKey)
    {
        for (int q = 0; q < 4; ++q)
        {
            const float a = -y2k::lab::kPi * 0.5f + (float) q * (y2k::lab::kPi * 0.5f);
            y2k::lab::appendClippedLine (v, cx + std::cos (a) * hubR, cy + std::sin (a) * hubR,
                                         cx + std::cos (a) * maxR, cy + std::sin (a) * maxR,
                                         0.85f, gridCol.withMultipliedAlpha (1.5f), clip);
        }
    }

    // Rotating BPM playhead sweep needle
    const float headA = -y2k::lab::kPi * 0.5f + barPhase01 * y2k::lab::kTwoPi;
    const auto headCol = PinkXP::Craft::adaptiveNeonCore (y2k::lab::primaryAccent(), 0.55f);
    y2k::lab::appendSkinLine (v, cx + std::cos (headA) * hubR, cy + std::sin (headA) * hubR,
                              cx + std::cos (headA) * (maxR + 2.0f), cy + std::sin (headA) * (maxR + 2.0f),
                              1.6f, headCol, clip, true);

    // Center BPM / Kick pulse hub
    const float kickBump = showFlash ? bandFlash[0] : 0.0f;
    if (! chromaKey)
        y2k::lab::appendClippedDisc (v, cx, cy, hubR - 1.0f, PinkXP::content.interpolatedWith (bandColour (0, 1.0f), kickBump * 0.28f), clip, 32);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, hubR, 1.8f + kickBump * 1.5f,
                                          bandColour (0, 0.70f + kickBump * 0.30f), clip, 36);
}

void BeatMatrixModule::buildMpcPadsVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float pad = 8.0f;
    const float gap = 6.0f;
    const float gridW = clip.getWidth() - pad * 2.0f;
    const float gridH = clip.getHeight() - pad * 2.0f;
    if (gridW < 40.0f || gridH < 40.0f) return;

    const float cellW = (gridW - gap * 3.0f) / 4.0f;
    const float cellH = (gridH - gap * 3.0f) / 4.0f;

    // Rows bottom-to-top: row 0 = KICK at bottom, row 3 = HAT at top (just like real MPC!)
    for (int b = 0; b < 4; ++b)
    {
        const int visualRow = 3 - b;
        const auto baseCol = bandColour (b, 1.0f);

        for (int c = 0; c < 4; ++c)
        {
            const float x = clip.getX() + pad + (float) c * (cellW + gap);
            const float y = clip.getY() + pad + (float) visualRow * (cellH + gap);
            const float glow = padGlow[(size_t) b][(size_t) c];
            const float rip  = padRipple[(size_t) b][(size_t) c];
            const float press = glow * 2.0f;

            const auto padR = juce::Rectangle<float> (x, y + press, cellW, juce::jmax (4.0f, cellH - press));

            // Hard pixel shadow under unpressed pad
            if (! chromaKey && press < 1.5f)
                y2k::lab::appendClippedQuad (v, { x + 2.0f, y + 2.0f, cellW, cellH }, clip,
                                             juce::Colours::black.withAlpha (dark ? 0.45f : 0.22f));

            // Pad rubber surface
            const auto restSurf = dark ? juce::Colour (0xFF1D202Bu) : PinkXP::face.darker (0.06f);
            if (! chromaKey)
                y2k::lab::appendClippedQuad (v, padR, clip, restSurf);

            // Glowing backlit fill + neighbor shockwave
            const float litAmt = juce::jlimit (0.0f, 1.0f, glow + rip * 0.45f);
            if (litAmt > 0.04f)
            {
                const auto fillCol = baseCol.withAlpha (litAmt * (dark ? 0.72f : 0.62f));
                y2k::lab::appendClippedQuad (v, padR.reduced (2.0f), clip, fillCol);

                // Inner hot velocity core
                if (glow > 0.25f)
                {
                    const auto coreR = padR.reduced (padR.getWidth() * 0.22f, padR.getHeight() * 0.22f);
                    y2k::lab::appendClippedQuad (v, coreR, clip,
                                                 PinkXP::Craft::adaptiveNeonCore (baseCol, 0.55f).withAlpha (glow * 0.85f));
                }
            }

            // Crisp 2px Y2K backlit rim
            const auto rimCol = (litAmt > 0.12f)
                                    ? PinkXP::Craft::adaptiveNeonCore (baseCol, 0.35f * litAmt)
                                    : baseCol.withAlpha (chromaKey ? 0.35f : (dark ? 0.38f : 0.48f));
            y2k::lab::appendClippedBorder (v, padR, litAmt > 0.25f ? 2.2f : 1.5f, rimCol, clip);
        }
    }
}

void BeatMatrixModule::buildDrumRollVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float pad = 6.0f;
    const float labelW = showLabels ? 42.0f : 4.0f;
    const float laneGap = 4.0f;
    const float totalH = clip.getHeight() - pad * 2.0f - laneGap * 3.0f;
    const float laneH  = juce::jmax (10.0f, totalH / 4.0f);
    const float plotX  = clip.getX() + pad + labelW;
    const float plotW  = juce::jmax (20.0f, clip.getRight() - pad - plotX);

    const float colW = plotW / (float) kRollHistory;

    for (int b = 0; b < kNumBands; ++b)
    {
        // Top to bottom: HAT -> CLAP -> SNARE -> KICK (or KICK top? KICK bottom feels natural like DAW drum rack!)
        const int visRow = 3 - b;
        const float y0 = clip.getY() + pad + (float) visRow * (laneH + laneGap);
        const auto laneR = juce::Rectangle<float> (plotX, y0, plotW, laneH);
        const auto baseCol = bandColour (b, 1.0f);

        if (! chromaKey)
        {
            y2k::lab::appendClippedQuad (v, laneR, clip, baseCol.withAlpha (dark ? 0.07f : 0.05f));
            y2k::lab::appendClippedBorder (v, laneR, 1.0f, baseCol.withAlpha (0.28f), clip);
        }

        // Live flash indicator block on left of lane
        const float fl = bandFlash[(size_t) b];
        if (showLabels)
        {
            const auto ledR = juce::Rectangle<float> (clip.getX() + pad, y0 + 2.0f, 5.0f, laneH - 4.0f);
            y2k::lab::appendClippedQuad (v, ledR, clip, baseCol.withAlpha (0.22f + 0.78f * fl));
        }

        // Scrolling impulse bars (newest at right edge!)
        for (int i = 0; i < kRollHistory; ++i)
        {
            const int ringIdx = (rollWrite + i) % kRollHistory;
            const float x = laneR.getX() + (float) i * colW;

            if (! chromaKey && rollBeatMark[(size_t) ringIdx] > 0)
            {
                const float alpha = (rollBeatMark[(size_t) ringIdx] == 2) ? 0.36f : 0.16f;
                y2k::lab::appendClippedQuad (v, { x, laneR.getY(), 1.0f, laneR.getHeight() }, clip, PinkXP::ink.withAlpha (alpha));
            }

            const float val = rollHist[(size_t) b][(size_t) ringIdx];
            if (val < 0.06f) continue;

            const float h = val * (laneR.getHeight() - 4.0f);
            const auto barCol = (val > 0.60f)
                                    ? PinkXP::Craft::adaptiveNeonCore (baseCol, (val - 0.60f) * 1.2f)
                                    : baseCol.withAlpha (0.35f + 0.65f * val);
            y2k::lab::appendClippedQuad (v, { x, laneR.getBottom() - 2.0f - h, juce::jmax (1.2f, colW + 0.3f), h }, clip, barCol);
        }
    }
}

void BeatMatrixModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = false;

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch (style)
    {
        case Style::grooveRing: buildGrooveRingVerts (stream.vertices, canvas); break;
        case Style::mpcPads:    buildMpcPadsVerts    (stream.vertices, canvas); break;
        case Style::drumRoll:   buildDrumRollVerts   (stream.vertices, canvas); break;
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void BeatMatrixModule::buildGlSnapshot()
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

void BeatMatrixModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (! showLabels || canvas.getWidth() < 60 || canvas.getHeight() < 50)
        return;

    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);

    if (style == Style::grooveRing)
    {
        const float maxR = juce::jmin ((float) canvas.getWidth(), (float) canvas.getHeight()) * 0.45f;
        const int hubS = juce::jmax (20, juce::roundToInt (maxR * 0.48f));
        const auto hubR = juce::Rectangle<int> (canvas.getCentreX() - hubS, canvas.getCentreY() - 16, hubS * 2, 32);

        const juce::String bpmStr = juce::String (juce::roundToInt (activeBpm));
        g.setFont (PinkXP::getFont (juce::jlimit (9.0f, 15.0f, maxR * 0.13f), juce::Font::bold));
        g.setColour (bpmLocked ? y2k::lab::primaryAccent() : ink.withAlpha (0.75f));
        g.drawText (bpmStr, hubR.withHeight (18), juce::Justification::centred, false);

        const juce::String beatStr = juce::String (currentBeat + 1) + "/4";
        g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
        g.setColour (ink.withAlpha (0.65f));
        g.drawText (beatStr, hubR.withTrimmedTop (18), juce::Justification::centred, false);

        if (! PinkXP::isChromaKeySkin())
        {
            // Tiny band legend in top-left corner
            for (int b = 0; b < 4; ++b)
            {
                PinkXP::drawCachedText (g, kBandNames[b],
                                        juce::Rectangle<int> (canvas.getX() + 6, canvas.getY() + 4 + b * 11, 44, 11),
                                        juce::Justification::centredLeft, 7.5f, juce::Font::bold,
                                        bandColour (b, 0.90f), true);
            }
        }
    }
    else if (style == Style::mpcPads)
    {
        const int pad = 8, gap = 6;
        const float cellW = ((float) (canvas.getWidth() - pad * 2) - (float) gap * 3.0f) / 4.0f;
        const float cellH = ((float) (canvas.getHeight() - pad * 2) - (float) gap * 3.0f) / 4.0f;
        if (cellW >= 26.0f && cellH >= 18.0f)
        {
            for (int b = 0; b < 4; ++b)
            {
                const int visRow = 3 - b;
                for (int c = 0; c < 4; ++c)
                {
                    const int x = canvas.getX() + pad + juce::roundToInt ((float) c * (cellW + (float) gap));
                    const int y = canvas.getY() + pad + juce::roundToInt ((float) visRow * (cellH + (float) gap));
                    const juce::String tag = (c == 0) ? juce::String (kBandNames[b]) : juce::String (b * 4 + c + 1).paddedLeft ('0', 2);
                    PinkXP::drawCachedText (g, tag,
                                            juce::Rectangle<int> (x + 4, y + 3, (int) cellW - 8, 12),
                                            juce::Justification::centredLeft, 7.5f, juce::Font::bold,
                                            bandColour (b, 0.85f), true);
                }
            }
        }
    }
    else // Drum Roll
    {
        const float pad = 6.0f, laneGap = 4.0f;
        const float laneH = juce::jmax (10.0f, ((float) canvas.getHeight() - pad * 2.0f - laneGap * 3.0f) / 4.0f);
        for (int b = 0; b < 4; ++b)
        {
            const int visRow = 3 - b;
            const int y = canvas.getY() + juce::roundToInt (pad + (float) visRow * (laneH + laneGap));
            PinkXP::drawCachedText (g, kBandNames[b],
                                    juce::Rectangle<int> (canvas.getX() + 13, y, 36, juce::roundToInt (laneH)),
                                    juce::Justification::centredLeft, 8.0f, juce::Font::bold,
                                    bandColour (b, 0.95f), true);
        }
    }
}

void BeatMatrixModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

void BeatMatrixModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (style != Style::mpcPads || ! e.mods.isLeftButtonDown())
        return;

    const auto canvas = canvasBounds();
    if (! canvas.contains (e.getPosition()))
        return;

    const float pad = 8.0f, gap = 6.0f;
    const float cellW = ((float) canvas.getWidth() - pad * 2.0f - gap * 3.0f) / 4.0f;
    const float cellH = ((float) canvas.getHeight() - pad * 2.0f - gap * 3.0f) / 4.0f;
    const int col = juce::jlimit (0, 3, (int) (((float) (e.getPosition().x - canvas.getX()) - pad) / (cellW + gap)));
    const int visRow = juce::jlimit (0, 3, (int) (((float) (e.getPosition().y - canvas.getY()) - pad) / (cellH + gap)));
    const int b = 3 - visRow;

    padGlow[(size_t) b][(size_t) col] = 1.0f;
    for (int db = -1; db <= 1; ++db)
        for (int dc = -1; dc <= 1; ++dc)
            if ((db != 0 || dc != 0) && b + db >= 0 && b + db < 4 && col + dc >= 0 && col + dc < 4)
                padRipple[(size_t) (b + db)][(size_t) (col + dc)] = 0.7f;
}

void BeatMatrixModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("style", "Visual style",
                                     { "Groove Ring", "MPC Pads", "Drum Roll" },
                                     y2k::help::make ("Visual style",
                                                      "Groove Ring: 16-step BPM circular drum mandala.\n"
                                                      "MPC Pads: interactive 4x4 stereo backlit drum pad matrix.\n"
                                                      "Drum Roll: 4-lane scrolling KICK/SNARE/CLAP/HAT seismograph."))
                       .in ("Display"));

    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
                                     { "4-Band Split", "Theme", "Cyber Dual" },
                                     y2k::help::make ("Colour mode", "Distinct color per drum band, current theme ramp, or cyber dual accent."))
                       .in ("Display"));

    out.push_back (ParamDef::choice ("beatClock", "Beat clock",
                                     { "Auto BPM", "Fixed 120", "2-Bar Slow" },
                                     y2k::help::make ("Beat clock", "Controls how the Groove Ring sweep locks to detected BPM."))
                       .in ("Timing")
                       .when ([this] { return style != Style::mpcPads; }));

    out.push_back (ParamDef::slider ("sensitivity", "Transient sens", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Transient sens", "Higher values catch subtle ghost notes and hi-hats; lower values isolate big kicks and snares."))
                       .in ("Detection"));

    out.push_back (ParamDef::slider ("decaySpeed", "Decay speed", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Decay speed", "Controls how fast hit glows and ring patterns fade."))
                       .in ("Detection"));

    out.push_back (ParamDef::toggle ("showLabels", "Band labels",
                                     y2k::help::make ("Band labels", "Shows KICK / SNARE / CLAP / HAT tags and BPM center counter."))
                       .in ("Overlay"));

    out.push_back (ParamDef::toggle ("showFlash", "Kick pulse",
                                     y2k::help::make ("Kick pulse", "Pulses the center hub ring on every detected kick drum."))
                       .in ("Overlay")
                       .when ([this] { return style == Style::grooveRing; }));
}

double BeatMatrixModule::getParamValue (const juce::String& id) const
{
    if (id == "style")       return (double) (int) style;
    if (id == "colorMode")   return (double) (int) colorMode;
    if (id == "beatClock")   return (double) (int) beatClock;
    if (id == "sensitivity") return (double) sensitivity;
    if (id == "decaySpeed")  return (double) decaySpeed;
    if (id == "showLabels")  return showLabels ? 1.0 : 0.0;
    if (id == "showFlash")   return showFlash ? 1.0 : 0.0;
    return 0.0;
}

void BeatMatrixModule::setParamValue (const juce::String& id, double v)
{
    if (id == "style")            style       = (Style) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "colorMode")   colorMode   = (ColorMode) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "beatClock")   beatClock   = (BeatClock) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "sensitivity") sensitivity = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "decaySpeed")  decaySpeed  = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "showLabels")  showLabels  = (v >= 0.5);
    else if (id == "showFlash")   showFlash   = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree BeatMatrixModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("style",       (int) style, nullptr);
    st.setProperty ("colorMode",   (int) colorMode, nullptr);
    st.setProperty ("beatClock",   (int) beatClock, nullptr);
    st.setProperty ("sensitivity", (double) sensitivity, nullptr);
    st.setProperty ("decaySpeed",  (double) decaySpeed, nullptr);
    st.setProperty ("showLabels",  showLabels, nullptr);
    st.setProperty ("showFlash",   showFlash, nullptr);
    return st;
}

void BeatMatrixModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("style"))       style       = (Style) juce::jlimit (0, 2, (int) st.getProperty ("style"));
    if (st.hasProperty ("colorMode"))   colorMode   = (ColorMode) juce::jlimit (0, 2, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("beatClock"))   beatClock   = (BeatClock) juce::jlimit (0, 2, (int) st.getProperty ("beatClock"));
    if (st.hasProperty ("sensitivity")) sensitivity = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("sensitivity"));
    if (st.hasProperty ("decaySpeed"))  decaySpeed  = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("decaySpeed"));
    if (st.hasProperty ("showLabels"))  showLabels  = (bool) st.getProperty ("showLabels");
    if (st.hasProperty ("showFlash"))   showFlash   = (bool) st.getProperty ("showFlash");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
