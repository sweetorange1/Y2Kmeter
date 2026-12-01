#include "source/ui/modules/RetroDeckModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <cmath>

namespace
{
    inline float dbTo01 (float db) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, (db + 54.0f) / 54.0f);
    }

    inline void appendSprocketReel (std::vector<float>& v,
                                    float cx, float cy,
                                    float outerTapeR, float hubR,
                                    float angle,
                                    juce::Colour tapeCol,
                                    juce::Colour hubCol,
                                    juce::Colour toothCol,
                                    juce::Colour ringCol,
                                    juce::Rectangle<float> clip)
    {
        // Magnetic tape pack around spool
        y2k::lab::appendClippedDisc (v, cx, cy, outerTapeR, tapeCol, clip, 36);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, outerTapeR, 1.2f, ringCol.withMultipliedAlpha (0.55f), clip, 36);
        // Subtle groove rings in tape pack
        if (outerTapeR > hubR + 6.0f)
        {
            const float midR = hubR + (outerTapeR - hubR) * 0.55f;
            y2k::lab::appendClippedCircleOutline (v, cx, cy, midR, 0.8f, ringCol.withMultipliedAlpha (0.24f), clip, 28);
        }

        // White/accent plastic spool hub
        y2k::lab::appendClippedDisc (v, cx, cy, hubR, hubCol, clip, 24);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, hubR, 1.3f, ringCol, clip, 24);

        // Inner spindle hole
        const float holeR = hubR * 0.52f;
        y2k::lab::appendClippedDisc (v, cx, cy, holeR, tapeCol.darker (0.4f), clip, 18);

        // 6 iconic cassette gear teeth rotating cleanly
        for (int t = 0; t < 6; ++t)
        {
            const float a = angle + (float) t * (y2k::lab::kTwoPi / 6.0f);
            const float r0 = holeR * 0.62f;
            const float r1 = holeR * 1.08f;
            y2k::lab::appendClippedRingArc (v, cx, cy, r0, r1, a - 0.16f, a + 0.16f, 1, toothCol, toothCol, clip);
        }

        // 3 radial spoke cutouts on hub flange so rotation is unmistakable
        for (int s = 0; s < 3; ++s)
        {
            const float a = angle + (float) s * (y2k::lab::kTwoPi / 3.0f);
            y2k::lab::appendClippedRingArc (v, cx, cy, holeR * 1.15f, hubR * 0.88f, a - 0.22f, a + 0.22f,
                                            2, ringCol.withMultipliedAlpha (0.65f), ringCol.withMultipliedAlpha (0.65f), clip);
        }
    }
}

RetroDeckModule::RetroDeckModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::retroDeck),
      hub (h)
{
    setTitleText ("Retro Deck");
    setDefaultSize (420, 260);
    setControlPanelEnabled (true);

    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.retain (AnalyserHub::Kind::Loudness);
    hub.retain (AnalyserHub::Kind::MusicAnalysis);
    hub.addFrameListener (this);
}

RetroDeckModule::~RetroDeckModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::MusicAnalysis);
    hub.release (AnalyserHub::Kind::Loudness);
    hub.release (AnalyserHub::Kind::Oscilloscope);
    hub.release (AnalyserHub::Kind::Spectrum);
}

juce::Rectangle<int> RetroDeckModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content.reduced (4);
}

juce::Rectangle<int> RetroDeckModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> RetroDeckModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

void RetroDeckModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

void RetroDeckModule::updateDeckPhysics (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;

    // Loudness L/R
    float rawL = 0.0f, rawR = 0.0f;
    if (frame.has (AnalyserHub::Kind::Loudness))
    {
        rawL = dbTo01 (frame.loudness.rmsL);
        rawR = dbTo01 (frame.loudness.rmsR);
    }

    const float lvlAtk = 1.0f - std::exp (-dt * 26.0f);
    const float lvlRel = 1.0f - std::exp (-dt * 10.0f);
    levelL += (rawL - levelL) * (rawL > levelL ? lvlAtk : lvlRel);
    levelR += (rawR - levelR) * (rawR > levelR ? lvlAtk : lvlRel);
    peakHoldL = juce::jmax (levelL, juce::jmax (0.0f, peakHoldL - dt * 0.35f));
    peakHoldR = juce::jmax (levelR, juce::jmax (0.0f, peakHoldR - dt * 0.35f));

    // Spectrum 32 bands for disc/groove shimmer & bass/high energy
    hub.getSpectrumMagnitudesBlended (specBands, 32, 32.0f, 16000.0f, false, y2k::fscale::Scale::log);
    float bSum = 0.0f, hSum = 0.0f;
    for (int i = 0; i < 32; ++i)
    {
        const float mag = (i < specBands.size()) ? specBands[i] : 0.0f;
        const float db = 20.0f * std::log10 (juce::jmax (1e-6f, mag)) + (float) i * 0.35f;
        const float n = juce::jlimit (0.0f, 1.0f, (db + 66.0f) / 54.0f);
        bandSmooth[(size_t) i] += (n - bandSmooth[(size_t) i]) * (n > bandSmooth[(size_t) i] ? lvlAtk : lvlRel);
        if (i < 6) bSum += bandSmooth[(size_t) i];
        if (i >= 20) hSum += bandSmooth[(size_t) i];
    }
    bassEnergy = bSum / 6.0f;
    highEnergy = hSum / 12.0f;

    const float bDelta = bassEnergy - prevBass;
    prevBass = bassEnergy;
    if (bDelta > 0.10f && bassEnergy > 0.35f)
        kickImpulse = juce::jmin (1.0f, kickImpulse + 0.75f);
    kickImpulse *= std::exp (-dt * 9.0f);

    // Waveform strip for magnetic tape vibration / groove wave
    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int oscN = AnalyserHub::oscilloscopeBufferSize;
        for (int i = 0; i < 64; ++i)
        {
            const int idx = oscN - 512 + i * 8;
            const float s = 0.5f * (frame.oscL[(size_t) idx] + frame.oscR[(size_t) idx]);
            tapeWave[(size_t) i] += (s - tapeWave[(size_t) i]) * 0.55f;
        }
    }

    if (frame.has (AnalyserHub::Kind::MusicAnalysis) && frame.musicAnalysis.bpmValid && frame.musicAnalysis.bpm > 40.0f)
        detectedBpm = frame.musicAnalysis.bpm;

    const float totalLvl = 0.5f * (levelL + levelR);
    playingAudio = (totalLvl > 0.06f) || (bassEnergy > 0.08f);

    // Mechanical spin velocity
    float targetVel = 0.0f;
    if (spinMode == SpinMode::constant)
    {
        targetVel = (carrier == Carrier::cdDisc) ? 4.2f : (carrier == Carrier::vinyl ? 3.49f : 2.1f);
    }
    else if (spinMode == SpinMode::bpmSynced)
    {
        const float bps = detectedBpm / 60.0f;
        targetVel = playingAudio ? (bps * y2k::lab::kPi * (carrier == Carrier::cdDisc ? 1.0f : 0.5f)) : 0.0f;
    }
    else // audioReactive
    {
        const float baseRpm = (carrier == Carrier::cdDisc) ? 3.8f : (carrier == Carrier::vinyl ? 3.3f : 2.0f);
        targetVel = playingAudio ? (baseRpm * (0.55f + totalLvl * 0.75f + kickImpulse * 0.45f * bassPulseAmt)) : 0.0f;
    }

    if (! draggingScratch)
    {
        const float inertia = (targetVel > spinVelocity) ? (1.0f - std::exp (-dt * 7.0f))
                                                         : (1.0f - std::exp (-dt * 2.8f));
        spinVelocity += (targetVel - spinVelocity) * inertia;
        reelAngle = std::fmod (reelAngle + spinVelocity * dt, y2k::lab::kTwoPi * 16.0f);
        if (reelAngle < 0.0f) reelAngle += y2k::lab::kTwoPi * 16.0f;
    }

    // Advance tape pack transfer & mechanical counter
    const float transportStep = std::abs (spinVelocity) * dt;
    if (transportStep > 0.0005f)
    {
        counterValue = std::fmod (counterValue + transportStep * 1.4f, 10000.0f);
        tapeProgress += (float) tapeDir * transportStep * 0.008f;
        if (tapeProgress >= 0.88f)      { tapeProgress = 0.88f; tapeDir = -1; }
        else if (tapeProgress <= 0.12f) { tapeProgress = 0.12f; tapeDir =  1; }

        laserTrack = std::fmod (laserTrack + transportStep * 0.015f, 1.0f);
    }
}

void RetroDeckModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    updateDeckPhysics (frame);

    if (wantsGlSnapshot())
        buildGlSnapshot();

    repaintFrameContent();
}

void RetroDeckModule::buildCassetteVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    // Maintain classic cassette aspect ratio (1.58 : 1) centered in canvas
    const float availW = clip.getWidth() - 16.0f;
    const float availH = clip.getHeight() - 16.0f;
    if (availW < 60.0f || availH < 40.0f) return;

    float shellW = availW;
    float shellH = shellW / 1.58f;
    if (shellH > availH)
    {
        shellH = availH;
        shellW = shellH * 1.58f;
    }
    const float kickShake = kickImpulse * bassPulseAmt * 2.2f;
    const auto shell = juce::Rectangle<float> (clip.getCentreX() - shellW * 0.5f,
                                               clip.getCentreY() - shellH * 0.5f - kickShake * 0.5f,
                                               shellW, shellH);

    // Palette by ColorMode
    juce::Colour shellFill, shellBorder, labelBg, accentA, accentB, windowBg, tapePackCol, hubCol;
    if (colorMode == ColorMode::classic)
    {
        shellFill   = juce::Colour (0xFF23252Eu).withAlpha (chromaKey ? 0.82f : 0.94f);
        shellBorder = juce::Colour (0xFF8C92A4u);
        labelBg     = juce::Colour (0xFFF4EFE4u);
        accentA     = juce::Colour (0xFFFF4D2Au);
        accentB     = juce::Colour (0xFFFFB800u);
        windowBg    = juce::Colour (0xFF101218u);
        tapePackCol = juce::Colour (0xFF3A231Au);
        hubCol      = juce::Colour (0xFFEDEBE6u);
    }
    else if (colorMode == ColorMode::cyber)
    {
        shellFill   = juce::Colour (0xFF0E0B1Eu).withAlpha (chromaKey ? 0.78f : 0.92f);
        shellBorder = y2k::lab::primaryAccent();
        labelBg     = juce::Colour (0xFF1A1432u);
        accentA     = y2k::lab::primaryAccent();
        accentB     = y2k::lab::secondaryAccent();
        windowBg    = juce::Colour (0xFF070512u);
        tapePackCol = accentA.withMultipliedBrightness (0.35f);
        hubCol      = accentB;
    }
    else // Theme
    {
        shellFill   = (dark ? PinkXP::face.darker (0.25f) : PinkXP::face).withAlpha (chromaKey ? 0.84f : 0.96f);
        shellBorder = PinkXP::ink.withAlpha (0.85f);
        labelBg     = PinkXP::content;
        accentA     = y2k::lab::primaryAccent();
        accentB     = y2k::lab::secondaryAccent();
        windowBg    = dark ? juce::Colour (0xFF0D0A12u) : PinkXP::dark.withMultipliedBrightness (0.45f);
        tapePackCol = dark ? accentA.withMultipliedBrightness (0.28f) : juce::Colour (0xFF3D1E2Cu);
        hubCol      = PinkXP::hl;
    }

    // Hard Y2K drop shadow under cassette shell
    if (! chromaKey)
        y2k::lab::appendClippedQuad (v, shell.translated (4.0f, 4.0f), clip, juce::Colours::black.withAlpha (dark ? 0.42f : 0.22f));

    // Main translucent cassette shell + 2px pixel border
    y2k::lab::appendClippedQuad (v, shell, clip, shellFill);
    y2k::lab::appendClippedBorder (v, shell, 2.0f, shellBorder, clip);

    // 4 tiny corner screws
    const float scOff = juce::jmax (6.0f, shellH * 0.055f);
    const float scR   = juce::jmax (2.2f, shellH * 0.022f);
    const float scXs[4] = { shell.getX() + scOff, shell.getRight() - scOff, shell.getX() + scOff, shell.getRight() - scOff };
    const float scYs[4] = { shell.getY() + scOff, shell.getY() + scOff, shell.getBottom() - scOff, shell.getBottom() - scOff };
    for (int i = 0; i < 4; ++i)
        y2k::lab::appendClippedDisc (v, scXs[i], scYs[i], scR, shellBorder.withAlpha (0.65f), clip, 8);

    // Top sticker label
    const auto labelR = juce::Rectangle<float> (shell.getX() + shellW * 0.07f,
                                                shell.getY() + shellH * 0.08f,
                                                shellW * 0.86f,
                                                shellH * 0.64f);
    y2k::lab::appendClippedQuad (v, labelR, clip, labelBg);
    y2k::lab::appendClippedBorder (v, labelR, 1.5f, shellBorder.withAlpha (0.75f), clip);

    // Classic Y2K double horizontal color stripes across upper label
    const float stripeH = juce::jmax (4.0f, labelR.getHeight() * 0.09f);
    y2k::lab::appendClippedQuad (v, { labelR.getX() + 2.0f, labelR.getY() + labelR.getHeight() * 0.22f, labelR.getWidth() - 4.0f, stripeH }, clip, accentA);
    y2k::lab::appendClippedQuad (v, { labelR.getX() + 2.0f, labelR.getY() + labelR.getHeight() * 0.22f + stripeH + 2.0f, labelR.getWidth() - 4.0f, stripeH * 0.55f }, clip, accentB);

    // Center recessed tape window (holds the two spinning spools)
    const auto winR = juce::Rectangle<float> (shell.getX() + shellW * 0.16f,
                                              labelR.getY() + labelR.getHeight() * 0.42f,
                                              shellW * 0.68f,
                                              labelR.getHeight() * 0.48f);
    y2k::lab::appendClippedQuad (v, winR, clip, windowBg);
    y2k::lab::appendClippedBorder (v, winR, 2.0f, shellBorder, clip);

    // Dual spools clipped cleanly inside winR
    const float reelCy = winR.getCentreY();
    const float leftCx  = winR.getX() + winR.getWidth() * 0.25f;
    const float rightCx = winR.getX() + winR.getWidth() * 0.75f;
    const float hubR    = juce::jmax (7.0f, winR.getHeight() * 0.27f);
    const float maxPack = winR.getHeight() * 0.58f;
    const float leftPackR  = hubR + (maxPack - hubR) * (1.0f - tapeProgress * 0.85f);
    const float rightPackR = hubR + (maxPack - hubR) * (0.15f + tapeProgress * 0.85f);

    const auto winInner = winR.reduced (2.0f).getIntersection (clip);
    appendSprocketReel (v, leftCx,  reelCy, leftPackR,  hubR, reelAngle,        tapePackCol, hubCol, windowBg, accentA, winInner);
    appendSprocketReel (v, rightCx, reelCy, rightPackR, hubR, reelAngle * 1.03f, tapePackCol, hubCol, windowBg, accentB, winInner);

    // Center transparent bridge window showing twin L/R mini LED bars
    const auto midWin = juce::Rectangle<float> (winR.getCentreX() - winR.getWidth() * 0.17f,
                                                winR.getY() + 4.0f,
                                                winR.getWidth() * 0.34f,
                                                winR.getHeight() - 8.0f);
    y2k::lab::appendClippedQuad (v, midWin, clip, windowBg.withAlpha (0.85f));
    y2k::lab::appendClippedBorder (v, midWin, 1.0f, shellBorder.withAlpha (0.5f), clip);

    // 8-segment twin stereo level bars inside center bridge
    constexpr int kSegs = 8;
    const float barPad = 3.0f;
    const float segW = (midWin.getWidth() - barPad * 2.0f - (float) (kSegs - 1) * 1.5f) / (float) kSegs;
    const float barH = (midWin.getHeight() - barPad * 3.0f) * 0.5f;
    if (segW >= 1.5f && barH >= 2.0f)
    {
        for (int s = 0; s < kSegs; ++s)
        {
            const float thresh = (float) (s + 1) / (float) kSegs;
            const float x = midWin.getX() + barPad + (float) s * (segW + 1.5f);
            const auto segCol = (s >= 6) ? PinkXP::danger : (s >= 4 ? PinkXP::warn : accentA);
            const bool litL = levelL >= thresh * 0.92f;
            const bool litR = levelR >= thresh * 0.92f;
            y2k::lab::appendClippedQuad (v, { x, midWin.getY() + barPad, segW, barH }, clip,
                                         litL ? segCol : segCol.withAlpha (0.14f));
            y2k::lab::appendClippedQuad (v, { x, midWin.getY() + barPad * 2.0f + barH, segW, barH }, clip,
                                         litR ? segCol : segCol.withAlpha (0.14f));
        }
    }

    // Bottom trapezoid head bay (magnetic head + live vibrating tape ribbon!)
    const auto bayR = juce::Rectangle<float> (shell.getX() + shellW * 0.14f,
                                              shell.getBottom() - shellH * 0.22f,
                                              shellW * 0.72f,
                                              shellH * 0.20f);
    y2k::lab::appendClippedQuad (v, bayR, clip, windowBg.interpolatedWith (shellFill, 0.35f));
    y2k::lab::appendClippedBorder (v, bayR, 1.5f, shellBorder, clip);

    // Guide rollers at left/right of bay
    const float rRoller = juce::jmax (3.0f, bayR.getHeight() * 0.24f);
    y2k::lab::appendClippedDisc (v, bayR.getX() + rRoller * 2.4f, bayR.getCentreY(), rRoller, shellBorder, clip, 12);
    y2k::lab::appendClippedDisc (v, bayR.getRight() - rRoller * 2.4f, bayR.getCentreY(), rRoller, shellBorder, clip, 12);

    // Live vibrating magnetic tape waveform spanning across head bay
    if (showWaveform)
    {
        const float wx0 = bayR.getX() + rRoller * 3.8f;
        const float wx1 = bayR.getRight() - rRoller * 3.8f;
        const float wSpan = wx1 - wx0;
        const float wCy = bayR.getCentreY();
        const float wAmp = bayR.getHeight() * 0.42f;
        if (wSpan > 16.0f)
        {
            for (int i = 0; i + 1 < 64; ++i)
            {
                const float x0 = wx0 + ((float) i / 63.0f) * wSpan;
                const float x1 = wx0 + ((float) (i + 1) / 63.0f) * wSpan;
                const float y0 = wCy - juce::jlimit (-1.0f, 1.0f, tapeWave[(size_t) i] * 1.6f) * wAmp;
                const float y1 = wCy - juce::jlimit (-1.0f, 1.0f, tapeWave[(size_t) (i + 1)] * 1.6f) * wAmp;
                y2k::lab::appendSkinLine (v, x0, y0, x1, y1, 1.25f, accentA, bayR.reduced (2.0f).getIntersection (clip), true);
            }
        }
    }

    // Status PLAY / PEAK LEDs in lower corners of shell
    const float ledR = juce::jmax (2.5f, shellH * 0.026f);
    y2k::lab::appendClippedDisc (v, shell.getX() + shellW * 0.08f, bayR.getCentreY(), ledR,
                                 playingAudio ? PinkXP::ok : PinkXP::ok.withAlpha (0.22f), clip, 10);
    const bool hotPeak = (peakHoldL > 0.88f || peakHoldR > 0.88f);
    y2k::lab::appendClippedDisc (v, shell.getRight() - shellW * 0.08f, bayR.getCentreY(), ledR,
                                 hotPeak ? PinkXP::danger : PinkXP::danger.withAlpha (0.20f), clip, 10);
}

void RetroDeckModule::buildCdDiscVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float discR = juce::jmax (28.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f)
                        * (1.0f + kickImpulse * bassPulseAmt * 0.035f);
    const float clampR = discR * 0.30f;
    const float holeR  = discR * 0.13f;

    const auto accentA = y2k::lab::primaryAccent();
    const auto accentB = y2k::lab::secondaryAccent();

    // Outer metallic polycarbonate disc base
    const auto discBase = (colorMode == ColorMode::cyber)
                              ? juce::Colour (0xFF141226u)
                              : (dark ? juce::Colour (0xFFC8D0DEu) : juce::Colour (0xFFDCE2ECu));
    if (! chromaKey)
        y2k::lab::appendClippedDisc (v, cx + 3.0f, cy + 3.0f, discR, juce::Colours::black.withAlpha (0.24f), clip, 48);

    y2k::lab::appendClippedRingArc (v, cx, cy, holeR, discR, 0.0f, y2k::lab::kTwoPi, 64,
                                    discBase.withAlpha (0.94f), discBase.darker (0.14f).withAlpha (0.94f), clip);

    // Rotating iridescent diffraction wedges (iconic Y2K rainbow / dual-accent CD sheen!)
    constexpr int kWedges = 12;
    const float wStep = y2k::lab::kTwoPi / (float) kWedges;
    for (int i = 0; i < kWedges; ++i)
    {
        const float a0 = reelAngle + (float) i * wStep;
        const float a1 = a0 + wStep * 0.58f;
        juce::Colour wCol;
        if (colorMode == ColorMode::classic)
            wCol = y2k::lab::pitchClassColour (i, 0.24f + 0.18f * bandSmooth[(size_t) ((i * 2) % 32)]);
        else
            wCol = ((i % 2 == 0) ? accentA : accentB).withAlpha (0.18f + 0.22f * bandSmooth[(size_t) ((i * 2) % 32)]);

        y2k::lab::appendClippedRingArc (v, cx, cy, clampR + 2.0f, discR - 3.0f, a0, a1, 3,
                                        wCol.withMultipliedAlpha (0.4f), wCol, clip);
    }

    // Concentric audio-reactive laser data tracks (16 rings driven by FFT!)
    const float trackSpan = (discR - 5.0f) - (clampR + 5.0f);
    for (int i = 0; i < 16; ++i)
    {
        const float e = bandSmooth[(size_t) (i * 2)];
        const float r = clampR + 5.0f + ((float) i / 15.0f) * trackSpan;
        if (e > 0.14f)
        {
            const float arcLen = 0.45f + e * 3.8f;
            const float aStart = reelAngle * (1.0f + (float) (i % 3) * 0.15f) + (float) i * 0.7f;
            const auto tCol = (colorMode == ColorMode::classic)
                                  ? y2k::lab::pitchClassColour (i % 12, 0.50f + 0.45f * e)
                                  : PinkXP::Craft::interpolateVivid (accentA, accentB, (float) i / 15.0f).withAlpha (0.45f + 0.50f * e);
            y2k::lab::appendClippedRingArc (v, cx, cy, r - 1.1f, r + 1.1f, aStart, aStart + arcLen, 10, tCol, tCol, clip);
        }
    }

    // Outer specular bezel & polycarbonate clamping ring
    y2k::lab::appendClippedCircleOutline (v, cx, cy, discR,  2.0f, PinkXP::ink.withAlpha (0.75f), clip, 64);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, clampR, 1.5f, accentA.withAlpha (0.85f), clip, 40);
    y2k::lab::appendClippedRingArc (v, cx, cy, holeR, clampR, 0.0f, y2k::lab::kTwoPi, 40,
                                    accentA.withAlpha (0.20f), accentB.withAlpha (0.28f), clip);

    // Rotating hub notch ticks
    for (int n = 0; n < 4; ++n)
    {
        const float a = reelAngle + (float) n * (y2k::lab::kPi * 0.5f);
        y2k::lab::appendClippedRingArc (v, cx, cy, holeR + 1.5f, clampR * 0.72f, a - 0.12f, a + 0.12f, 1,
                                        PinkXP::ink.withAlpha (0.65f), PinkXP::ink.withAlpha (0.65f), clip);
    }

    // Center spindle hole
    if (! chromaKey)
        y2k::lab::appendClippedDisc (v, cx, cy, holeR, PinkXP::content, clip, 24);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, holeR, 1.8f, PinkXP::ink.withAlpha (0.85f), clip, 24);

    // Optical Laser Pickup Sled tracking radially along bottom-right
    const float laserR = clampR + 6.0f + laserTrack * (discR - clampR - 14.0f);
    const float laserAngle = 0.58f;
    const float lx = cx + std::cos (laserAngle) * laserR;
    const float ly = cy + std::sin (laserAngle) * laserR;
    const float armEndX = cx + std::cos (laserAngle) * (discR + 10.0f);
    const float armEndY = cy + std::sin (laserAngle) * (discR + 10.0f);

    y2k::lab::appendClippedLine (v, lx, ly, armEndX, armEndY, 2.4f, PinkXP::ink.withAlpha (0.75f), clip);
    const auto laserCol = (colorMode == ColorMode::classic) ? juce::Colour (0xFFFF2244u) : accentA;
    y2k::lab::appendClippedDisc (v, lx, ly, 4.5f + highEnergy * 3.5f, laserCol.withAlpha (0.35f), clip, 12);
    y2k::lab::appendClippedDisc (v, lx, ly, 2.4f, PinkXP::Craft::adaptiveNeonCore (laserCol, 0.7f), clip, 10);
}

void RetroDeckModule::buildVinylVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();

    const float cx = clip.getCentreX() - clip.getWidth() * 0.06f;
    const float cy = clip.getCentreY();
    const float platterR = juce::jmax (28.0f, juce::jmin (clip.getWidth() * 0.42f, clip.getHeight() * 0.45f));
    const float vinylR   = platterR * 0.91f;
    const float labelR   = vinylR * (0.34f + kickImpulse * bassPulseAmt * 0.03f);

    const auto accentA = y2k::lab::primaryAccent();
    const auto accentB = y2k::lab::secondaryAccent();

    // Aluminum platter rim + Technics-style strobe dots
    y2k::lab::appendClippedDisc (v, cx, cy, platterR, juce::Colour (0xFF282C36u).withAlpha (chromaKey ? 0.85f : 0.98f), clip, 56);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, platterR, 1.8f, PinkXP::ink.withAlpha (0.8f), clip, 56);
    constexpr int kStrobeDots = 36;
    for (int i = 0; i < kStrobeDots; ++i)
    {
        const float a = reelAngle + (float) i * (y2k::lab::kTwoPi / (float) kStrobeDots);
        const float r = (platterR + vinylR) * 0.5f;
        const auto dotCol = (i % 3 == 0) ? accentA : juce::Colour (0xFFDDE4F0u).withAlpha (0.78f);
        y2k::lab::appendClippedDisc (v, cx + std::cos (a) * r, cy + std::sin (a) * r, (i % 3 == 0) ? 1.8f : 1.1f, dotCol, clip, 6);
    }

    // Deep glossy vinyl disc
    const auto vinylCol = (colorMode == ColorMode::cyber) ? juce::Colour (0xFF0C0818u) : juce::Colour (0xFF101116u);
    y2k::lab::appendClippedDisc (v, cx, cy, vinylR, vinylCol, clip, 56);

    // Specular diagonal vinyl sheen wedges
    y2k::lab::appendClippedRingArc (v, cx, cy, labelR + 2.0f, vinylR - 2.0f, -0.95f, -0.35f, 6,
                                    juce::Colours::white.withAlpha (0.04f), juce::Colours::white.withAlpha (0.14f), clip);
    y2k::lab::appendClippedRingArc (v, cx, cy, labelR + 2.0f, vinylR - 2.0f, 2.18f, 2.78f, 6,
                                    juce::Colours::white.withAlpha (0.04f), juce::Colours::white.withAlpha (0.12f), clip);

    // Groove-reactive audio shimmer rings
    for (int i = 0; i < 12; ++i)
    {
        const float e = bandSmooth[(size_t) (i * 2 + 2)];
        const float r = labelR + 4.0f + ((float) i / 11.0f) * (vinylR - labelR - 8.0f);
        const auto gCol = (e > 0.18f)
                              ? PinkXP::Craft::interpolateVivid (accentA, accentB, (float) i / 11.0f).withAlpha (0.20f + e * 0.65f)
                              : juce::Colours::white.withAlpha (0.06f);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, r, e > 0.35f ? 1.4f : 0.7f, gCol, clip, 48);
    }

    // Rotating center record label
    y2k::lab::appendClippedDisc (v, cx, cy, labelR, accentA, clip, 36);
    y2k::lab::appendClippedRingArc (v, cx, cy, labelR * 0.35f, labelR, reelAngle, reelAngle + y2k::lab::kPi, 18,
                                    accentB, accentB, clip);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, labelR, 1.5f, juce::Colours::white.withAlpha (0.75f), clip, 36);
    y2k::lab::appendClippedDisc (v, cx, cy, labelR * 0.14f, juce::Colour (0xFFE5EAF2u), clip, 12);

    // Articulated Tonearm pivoting from top-right corner
    const float pivotX = juce::jmin (clip.getRight() - 18.0f, cx + platterR + 22.0f);
    const float pivotY = juce::jmax (clip.getY() + 18.0f, cy - platterR * 0.72f);
    const float armLen = platterR * 1.18f;
    const float trackAngle = 1.92f + laserTrack * 0.38f + highEnergy * 0.015f;
    const float tipX = pivotX + std::cos (trackAngle) * armLen;
    const float tipY = pivotY + std::sin (trackAngle) * armLen;
    const float midX = pivotX + std::cos (trackAngle - 0.14f) * (armLen * 0.58f);
    const float midY = pivotY + std::sin (trackAngle - 0.14f) * (armLen * 0.58f);

    const auto armCol = juce::Colour (0xFFD2DAE8u);
    y2k::lab::appendClippedDisc (v, pivotX, pivotY, 10.0f, juce::Colour (0xFF3A4050u), clip, 18);
    y2k::lab::appendClippedCircleOutline (v, pivotX, pivotY, 10.0f, 1.5f, armCol, clip, 18);
    y2k::lab::appendClippedLine (v, pivotX, pivotY, midX, midY, 2.4f, armCol, clip);
    y2k::lab::appendClippedLine (v, midX, midY, tipX, tipY, 2.0f, armCol, clip);
    // Cartridge headshell + glowing stylus tip
    y2k::lab::appendClippedDisc (v, tipX, tipY, 4.2f, accentA, clip, 10);
    y2k::lab::appendClippedDisc (v, tipX, tipY, 2.0f, PinkXP::Craft::adaptiveNeonCore (accentA, 0.7f), clip, 8);
}

void RetroDeckModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = false;

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch (carrier)
    {
        case Carrier::cassette: buildCassetteVerts (stream.vertices, canvas); break;
        case Carrier::cdDisc:   buildCdDiscVerts   (stream.vertices, canvas); break;
        case Carrier::vinyl:    buildVinylVerts    (stream.vertices, canvas); break;
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void RetroDeckModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;
    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 48 || canvas.getHeight() < 40)
        return;

    auto snap = beginGlSnapshot();
    populateVertexStream (*snap, canvas);
    publishGlSnapshot (std::move (snap));
}

void RetroDeckModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (canvas.getWidth() < 80 || canvas.getHeight() < 56)
        return;

    const auto badge = PinkXP::Craft::axisBadgeColours (PinkXP::content);
    const bool chromaKey = PinkXP::isChromaKeySkin();

    if (showCounter)
    {
        const int cnt = ((int) counterValue) % 10000;
        const juce::String cntTxt = juce::String (cnt).paddedLeft ('0', 4);
        const auto pill = juce::Rectangle<int> (canvas.getRight() - 56, canvas.getY() + 6, 50, 17);
        if (! chromaKey)
        {
            g.setColour (badge.fill);
            g.fillRect (pill);
            g.setColour (badge.border);
            g.drawRect (pill, 1);
        }
        g.setFont (PinkXP::getAxisFont (9.5f, juce::Font::bold));
        g.setColour (playingAudio ? y2k::lab::primaryAccent() : badge.text.withAlpha (0.65f));
        g.drawText (cntTxt, pill, juce::Justification::centred, false);
    }

    if (showLabel && ! chromaKey)
    {
        const char* tag = (carrier == Carrier::cassette) ? "SIDE A  Y2K-90"
                        : (carrier == Carrier::cdDisc)   ? "CD-DA  48KHZ"
                                                         : "33 RPM  DIRECT";
        const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.0f).withAlpha (0.68f);
        PinkXP::drawCachedText (g, tag,
                                juce::Rectangle<int> (canvas.getX() + 8, canvas.getY() + 6, 120, 14),
                                juce::Justification::centredLeft, 8.0f, juce::Font::bold, ink, true);
    }
}

void RetroDeckModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

void RetroDeckModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (e.mods.isLeftButtonDown() && canvasBounds().contains (e.getPosition()))
    {
        draggingScratch = true;
        lastMousePos    = e.getPosition();
    }
}

void RetroDeckModule::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingScratch)
    {
        const auto d = e.getPosition() - lastMousePos;
        lastMousePos = e.getPosition();
        const float impulse = ((float) d.x - (float) d.y * 0.5f) * 0.045f;
        reelAngle   += impulse;
        spinVelocity = juce::jlimit (-18.0f, 18.0f, impulse * 28.0f);
        return;
    }
    ModulePanel::mouseDrag (e);
}

void RetroDeckModule::mouseUp (const juce::MouseEvent& e)
{
    draggingScratch = false;
    ModulePanel::mouseUp (e);
}

void RetroDeckModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("carrier", "Media carrier",
                                     { "Cassette", "CD / MiniDisc", "Vinyl" },
                                     y2k::help::make ("Media carrier",
                                                      "Choose between translucent Cassette deck, spinning CD/MiniDisc, or Vinyl turntable. Drag the reels or platter to scratch!"))
                       .in ("Deck"));

    out.push_back (ParamDef::choice ("spinMode", "Spin behaviour",
                                     { "Audio Reactive", "Constant", "BPM Synced" },
                                     y2k::help::make ("Spin behaviour", "Audio Reactive coasts to a stop on silence; BPM Synced locks rotation to detected tempo."))
                       .in ("Deck"));

    out.push_back (ParamDef::choice ("colorMode", "Deck finish",
                                     { "Theme", "Classic Hardware", "Cyber Neon" },
                                     y2k::help::make ("Deck finish", "Match current Y2K theme, classic retro hardware, or cyber translucent finish."))
                       .in ("Deck"));

    out.push_back (ParamDef::slider ("bassPulse", "Bass punch", 0.0, 1.0, 0.05, "",
                                     y2k::help::make ("Bass punch", "Physical kick wobble and spindle torque impulse."))
                       .in ("Motion"));

    out.push_back (ParamDef::toggle ("showWaveform", "Tape waveform",
                                     y2k::help::make ("Tape waveform", "Vibrates the magnetic tape ribbon inside the cassette head bay with live audio."))
                       .in ("Overlay")
                       .when ([this] { return carrier == Carrier::cassette; }));

    out.push_back (ParamDef::toggle ("showCounter", "Tape counter",
                                     y2k::help::make ("Tape counter", "Displays the 4-digit mechanical transport counter."))
                       .in ("Overlay"));

    out.push_back (ParamDef::toggle ("showLabel", "Deck label",
                                     y2k::help::make ("Deck label", "Displays retro hardware format badge."))
                       .in ("Overlay"));
}

double RetroDeckModule::getParamValue (const juce::String& id) const
{
    if (id == "carrier")      return (double) (int) carrier;
    if (id == "spinMode")     return (double) (int) spinMode;
    if (id == "colorMode")    return (double) (int) colorMode;
    if (id == "bassPulse")    return (double) bassPulseAmt;
    if (id == "showWaveform") return showWaveform ? 1.0 : 0.0;
    if (id == "showCounter")  return showCounter ? 1.0 : 0.0;
    if (id == "showLabel")    return showLabel ? 1.0 : 0.0;
    return 0.0;
}

void RetroDeckModule::setParamValue (const juce::String& id, double v)
{
    if (id == "carrier")           carrier      = (Carrier) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "spinMode")     spinMode     = (SpinMode) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "colorMode")    colorMode    = (ColorMode) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "bassPulse")    bassPulseAmt = (float) juce::jlimit (0.0, 1.0, v);
    else if (id == "showWaveform") showWaveform = (v >= 0.5);
    else if (id == "showCounter")  showCounter  = (v >= 0.5);
    else if (id == "showLabel")    showLabel    = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree RetroDeckModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("carrier",      (int) carrier, nullptr);
    st.setProperty ("spinMode",     (int) spinMode, nullptr);
    st.setProperty ("colorMode",    (int) colorMode, nullptr);
    st.setProperty ("bassPulse",    (double) bassPulseAmt, nullptr);
    st.setProperty ("showWaveform", showWaveform, nullptr);
    st.setProperty ("showCounter",  showCounter, nullptr);
    st.setProperty ("showLabel",    showLabel, nullptr);
    return st;
}

void RetroDeckModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("carrier"))      carrier      = (Carrier) juce::jlimit (0, 2, (int) st.getProperty ("carrier"));
    if (st.hasProperty ("spinMode"))     spinMode     = (SpinMode) juce::jlimit (0, 2, (int) st.getProperty ("spinMode"));
    if (st.hasProperty ("colorMode"))    colorMode    = (ColorMode) juce::jlimit (0, 2, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("bassPulse"))    bassPulseAmt = (float) juce::jlimit (0.0, 1.0, (double) st.getProperty ("bassPulse"));
    if (st.hasProperty ("showWaveform")) showWaveform = (bool) st.getProperty ("showWaveform");
    if (st.hasProperty ("showCounter"))  showCounter  = (bool) st.getProperty ("showCounter");
    if (st.hasProperty ("showLabel"))    showLabel    = (bool) st.getProperty ("showLabel");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
