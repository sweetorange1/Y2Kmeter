#include "source/ui/modules/PolarRadarModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr int kBarChoices[4] = { 32, 48, 64, 96 };

    struct Vec3 { float x, y, z; };
    struct Vec4 { float x, y, z, w; };

    inline Vec3 rotate3D (Vec3 p, float rx, float ry, float rz) noexcept
    {
        const float cx = std::cos (rx), sx = std::sin (rx);
        const float cy = std::cos (ry), sy = std::sin (ry);
        const float cz = std::cos (rz), sz = std::sin (rz);

        // X
        float y1 = p.y * cx - p.z * sx;
        float z1 = p.y * sx + p.z * cx;
        // Y
        float x2 = p.x * cy + z1 * sy;
        float z2 = -p.x * sy + z1 * cy;
        // Z
        float x3 = x2 * cz - y1 * sz;
        float y3 = x2 * sz + y1 * cz;
        return { x3, y3, z2 };
    }

    inline float dbToNorm (float linMag, float freqNorm) noexcept
    {
        // Tilt slightly upward for highs so circular spectrum stays balanced
        const float tiltDb = freqNorm * 12.0f;
        const float db = 20.0f * std::log10 (juce::jmax (1e-6f, linMag)) + tiltDb;
        return juce::jlimit (0.0f, 1.0f, (db + 68.0f) / 56.0f);
    }
}

PolarRadarModule::PolarRadarModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::polarRadar),
      hub (h)
{
    setTitleText ("Polar Radar");
    setDefaultSize (340, 320);
    setControlPanelEnabled (true);

    sonarGrid.assign ((size_t) (kSonarSlots * kSonarRings), 0.0f);

    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.retain (AnalyserHub::Kind::Phase);
    hub.addFrameListener (this);
}

PolarRadarModule::~PolarRadarModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Phase);
    hub.release (AnalyserHub::Kind::Oscilloscope);
    hub.release (AnalyserHub::Kind::Spectrum);
}

juce::Rectangle<int> PolarRadarModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content.reduced (4);
}

juce::Rectangle<int> PolarRadarModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> PolarRadarModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

juce::Colour PolarRadarModule::sampleColor (float t, float alpha) const noexcept
{
    const int studioIdx = (colorMode == ColorMode::theme) ? 0
                        : (colorMode == ColorMode::dual)  ? 1
                        : (colorMode == ColorMode::heat)  ? 2
                        : (colorMode == ColorMode::ice)   ? 3 : 4;
    return y2k::lab::sampleStudioColour (studioIdx, t, alpha);
}

void PolarRadarModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

void PolarRadarModule::updateAudioState (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;
    const int nBars = kBarChoices[juce::jlimit (0, 3, barCountIdx)];

    hub.getSpectrumMagnitudesBlendedLR (specL, specR, nBars, 28.0f, 18000.0f, false, y2k::fscale::Scale::log);

    const float atk = 1.0f - std::exp (-dt * 30.0f);
    const float rel = 1.0f - std::exp (-dt * 11.0f);
    const float pkFall = dt * 0.42f;

    float bSum = 0.0f, mSum = 0.0f, hSum = 0.0f;
    int   bCnt = 0,    mCnt = 0,    hCnt = 0;

    for (int i = 0; i < nBars; ++i)
    {
        const float u = (float) i / (float) juce::jmax (1, nBars - 1);
        const float vL = (i < specL.size()) ? dbToNorm (specL[i], u) * reactivity : 0.0f;
        const float vR = (i < specR.size()) ? dbToNorm (specR[i], u) * reactivity : 0.0f;
        const float cL = juce::jlimit (0.0f, 1.0f, vL);
        const float cR = juce::jlimit (0.0f, 1.0f, vR);

        barValL[(size_t) i] += (cL - barValL[(size_t) i]) * (cL > barValL[(size_t) i] ? atk : rel);
        barValR[(size_t) i] += (cR - barValR[(size_t) i]) * (cR > barValR[(size_t) i] ? atk : rel);

        peakValL[(size_t) i] = juce::jmax (barValL[(size_t) i], juce::jmax (0.0f, peakValL[(size_t) i] - pkFall));
        peakValR[(size_t) i] = juce::jmax (barValR[(size_t) i], juce::jmax (0.0f, peakValR[(size_t) i] - pkFall));

        const float avg = 0.5f * (barValL[(size_t) i] + barValR[(size_t) i]);
        if (u < 0.22f)      { bSum += avg; ++bCnt; }
        else if (u < 0.65f) { mSum += avg; ++mCnt; }
        else                { hSum += avg; ++hCnt; }
    }

    bassEnergy = bCnt > 0 ? (bSum / (float) bCnt) : 0.0f;
    midEnergy  = mCnt > 0 ? (mSum / (float) mCnt) : 0.0f;
    highEnergy = hCnt > 0 ? (hSum / (float) hCnt) : 0.0f;
    stereoWidth = frame.has (AnalyserHub::Kind::Phase) ? frame.phase.width : 0.35f;

    // Detect sub-bass transient impulse -> shockwave + glitch kick
    const float bassDelta = bassEnergy - prevBass;
    prevBass = bassEnergy;
    if (bassDelta > 0.11f && bassEnergy > 0.42f && bassPulse < 0.55f)
    {
        bassPulse = 1.0f;
        shockwaves[(size_t) nextShockwave] = { 0.02f, 0.92f };
        nextShockwave = (nextShockwave + 1) % kMaxShockwaves;
        if (glitchKick && bassDelta > 0.16f)
            glitchTimer = 0.13f;
    }
    bassPulse  *= std::exp (-dt * 8.5f);
    glitchTimer = juce::jmax (0.0f, glitchTimer - dt);

    for (auto& sw : shockwaves)
    {
        if (sw.alpha > 0.01f)
        {
            sw.radius01 += dt * 1.15f;
            sw.alpha    *= std::exp (-dt * 3.4f);
            if (sw.radius01 >= 1.15f)
                sw.alpha = 0.0f;
        }
    }

    // Waveform downsampling for Polar Wave mode
    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int oscN = AnalyserHub::oscilloscopeBufferSize;
        // Find clean positive-going zero-crossing near tail for steady polar petal lock
        int start = oscN - 512;
        for (int i = oscN - 384; i > oscN - 1024; --i)
        {
            if (frame.oscL[(size_t) (i - 1)] <= 0.0f && frame.oscL[(size_t) i] > 0.0f)
            {
                start = i;
                break;
            }
        }
        const int span = 384;
        for (int i = 0; i < 128; ++i)
        {
            const int idx = juce::jlimit (0, oscN - 1, start + (i * span) / 128);
            const float sL = frame.oscL[(size_t) idx] * reactivity;
            const float sR = frame.oscR[(size_t) idx] * reactivity;
            waveSamples[(size_t) i]  += (sL - waveSamples[(size_t) i])  * 0.55f;
            waveSamplesR[(size_t) i] += (sR - waveSamplesR[(size_t) i]) * 0.55f;
        }
    }

    // Advance orbital angle & 3D rotation
    const float speedMul = 0.35f + rotationSpeed * 1.8f;
    phaseAngle = std::fmod (phaseAngle + dt * speedMul * (0.65f + bassEnergy * 0.85f), y2k::lab::kTwoPi);

    if (! draggingOrbit)
    {
        velX *= std::exp (-dt * 3.5f);
        velY *= std::exp (-dt * 3.5f);
        rotX += dt * (0.28f * speedMul + velX);
        rotY += dt * (0.48f * speedMul * (1.0f + bassPulse * 1.4f) + velY);
        rotZ += dt * (0.14f * speedMul);
        rotW += dt * (0.36f * speedMul * (0.5f + stereoWidth * 1.4f));
    }

    // Advance Sonic Sonar sweep & paint phosphor blips
    const float sonarSpeed = 0.85f + rotationSpeed * 2.4f;
    sonarAngle = std::fmod (sonarAngle + dt * sonarSpeed, y2k::lab::kTwoPi);
    const float decay = std::exp (-dt * 0.72f);
    for (float& cell : sonarGrid)
        cell *= decay;

    const int curSlot = juce::jlimit (0, kSonarSlots - 1, (int) ((sonarAngle / y2k::lab::kTwoPi) * (float) kSonarSlots));
    if (lastSonarSlot < 0) lastSonarSlot = curSlot;
    int s = lastSonarSlot;
    for (int step = 0; step < 8; ++step)
    {
        for (int r = 0; r < kSonarRings; ++r)
        {
            const int bIdx = juce::jlimit (0, nBars - 1, (r * nBars) / kSonarRings);
            const float val = 0.5f * (barValL[(size_t) bIdx] + barValR[(size_t) bIdx]);
            if (val > 0.12f)
                sonarGrid[(size_t) (s * kSonarRings + r)] = juce::jmax (sonarGrid[(size_t) (s * kSonarRings + r)], val);
        }
        if (s == curSlot) break;
        s = (s + 1) % kSonarSlots;
    }
    lastSonarSlot = curSlot;
}

void PolarRadarModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    updateAudioState (frame);

    if (wantsGlSnapshot())
        buildGlSnapshot();

    if (! requestGlFrameOnly())
        repaintFrameContent();
}

void PolarRadarModule::buildOrbitalRingVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR  = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);
    const float baseR = maxR * (0.42f + bassPulse * 0.05f);
    const float barMaxLen = maxR * 0.52f;

    const auto reticleCol = PinkXP::ink.withAlpha (dark ? 0.22f : 0.16f);

    if (! chromaKey && showReticle)
    {
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.96f, 1.0f, reticleCol, clip, 64);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, baseR,        1.3f, reticleCol.withMultipliedAlpha (1.35f), clip, 56);
        for (int q = 0; q < 8; ++q)
        {
            const float a = (float) q * (y2k::lab::kTwoPi / 8.0f);
            const float r0 = maxR * ((q % 2 == 0) ? 0.88f : 0.92f);
            y2k::lab::appendClippedLine (v, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                                         cx + std::cos (a) * maxR, cy + std::sin (a) * maxR,
                                         0.7f, reticleCol.withMultipliedAlpha (1.4f), clip);
        }
    }

    // Shockwave rings radiating on bass kicks
    for (const auto& sw : shockwaves)
    {
        if (sw.alpha > 0.02f)
        {
            const float sr = baseR + sw.radius01 * (maxR - baseR);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, sr, 1.6f,
                                                  sampleColor (0.9f, sw.alpha * 0.55f), clip, 48);
        }
    }

    // Inner breathing core disc & halo
    const float coreR = baseR * (0.34f + bassEnergy * 0.36f + bassPulse * 0.14f);
    y2k::lab::appendClippedDisc (v, cx, cy, coreR, sampleColor (0.15f, 0.28f + bassEnergy * 0.35f), clip, 32);
    y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.8f, sampleColor (0.85f, 0.90f), clip, 36);

    // Stereo width inner arc
    const float wArc = juce::jlimit (0.08f, 1.0f, stereoWidth) * y2k::lab::kPi * 0.85f;
    y2k::lab::appendClippedRingArc (v, cx, cy, baseR * 0.78f, baseR * 0.86f,
                                    -y2k::lab::kPi * 0.5f - wArc, -y2k::lab::kPi * 0.5f + wArc,
                                    24, sampleColor (0.65f, 0.55f), sampleColor (0.95f, 0.80f), clip);

    // 360-degree radial spectrum bars + floating gravity peak caps
    const int nBars = kBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const int totalSlots = (mirrorMode == MirrorMode::full360) ? nBars : (nBars * 2);
    const float slotStep = y2k::lab::kTwoPi / (float) totalSlots;
    const float halfArc  = slotStep * 0.36f;

    for (int s = 0; s < totalSlots; ++s)
    {
        int idx = s;
        float val = 0.0f, pk = 0.0f;
        float colorU = 0.0f;

        if (mirrorMode == MirrorMode::full360)
        {
            val = 0.5f * (barValL[(size_t) s] + barValR[(size_t) s]);
            pk  = 0.5f * (peakValL[(size_t) s] + peakValR[(size_t) s]);
            colorU = (float) s / (float) juce::jmax (1, nBars - 1);
        }
        else if (mirrorMode == MirrorMode::mirrored)
        {
            const bool rightHalf = (s < nBars);
            idx = rightHalf ? s : (totalSlots - 1 - s);
            val = 0.5f * (barValL[(size_t) idx] + barValR[(size_t) idx]);
            pk  = 0.5f * (peakValL[(size_t) idx] + peakValR[(size_t) idx]);
            colorU = (float) idx / (float) juce::jmax (1, nBars - 1);
        }
        else // stereoLR
        {
            const bool rightHalf = (s < nBars);
            idx = rightHalf ? s : (totalSlots - 1 - s);
            val = rightHalf ? barValR[(size_t) idx] : barValL[(size_t) idx];
            pk  = rightHalf ? peakValR[(size_t) idx] : peakValL[(size_t) idx];
            colorU = rightHalf ? (0.55f + 0.45f * ((float) idx / (float) juce::jmax (1, nBars - 1)))
                               : (0.45f * (1.0f - (float) idx / (float) juce::jmax (1, nBars - 1)));
        }

        const float a = -y2k::lab::kPi * 0.5f + ((float) s + 0.5f) * slotStep
                        + (mirrorMode == MirrorMode::full360 ? phaseAngle : 0.0f);

        const float rOut = baseR + 2.0f + val * barMaxLen;
        const auto cIn   = sampleColor (colorU, 0.55f + 0.45f * val);
        const auto cOut  = PinkXP::Craft::adaptiveNeonCore (sampleColor (colorU, 0.96f), 0.35f * val);

        y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rOut, a - halfArc, a + halfArc, 2, cIn, cOut, clip);

        // Inward reflection tick
        if (val > 0.15f)
        {
            const float rIn = juce::jmax (coreR + 2.0f, baseR - 2.0f - val * (baseR * 0.26f));
            y2k::lab::appendClippedRingArc (v, cx, cy, rIn, baseR - 1.5f, a - halfArc * 0.8f, a + halfArc * 0.8f,
                                            1, cIn.withMultipliedAlpha (0.25f), cIn.withMultipliedAlpha (0.65f), clip);
        }

        // Gravity peak cap
        if (pk > 0.06f)
        {
            const float rPk = baseR + 3.5f + pk * barMaxLen;
            y2k::lab::appendClippedRingArc (v, cx, cy, rPk, rPk + 2.4f, a - halfArc * 0.9f, a + halfArc * 0.9f,
                                            1, cOut, cOut, clip);
        }
    }
}

void PolarRadarModule::buildSonicSonarVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);
    const float innerR = maxR * 0.12f;

    const auto radarCol = sampleColor (0.68f, 1.0f);
    const auto gridCol  = (dark ? radarCol : PinkXP::ink).withAlpha (dark ? 0.26f : 0.20f);

    if (! chromaKey && showReticle)
    {
        for (int k = 1; k <= 4; ++k)
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * ((float) k / 4.0f), k == 4 ? 1.5f : 0.9f, gridCol, clip, 60);
        y2k::lab::appendClippedLine (v, cx - maxR, cy, cx + maxR, cy, 0.55f, gridCol, clip);
        y2k::lab::appendClippedLine (v, cx, cy - maxR, cx, cy + maxR, 0.55f, gridCol, clip);
    }

    // Phosphor blip cells across polar grid
    const float slotStep = y2k::lab::kTwoPi / (float) kSonarSlots;
    const float ringStep = (maxR - innerR) / (float) kSonarRings;

    for (int s = 0; s < kSonarSlots; ++s)
    {
        const float a = -y2k::lab::kPi * 0.5f + (float) s * slotStep;
        for (int r = 0; r < kSonarRings; ++r)
        {
            const float val = sonarGrid[(size_t) (s * kSonarRings + r)];
            if (val < 0.05f)
                continue;
            const float r0 = innerR + (float) r * ringStep + 1.0f;
            const float r1 = r0 + ringStep - 1.5f;
            const float u  = (float) r / (float) (kSonarRings - 1);
            const auto col = sampleColor (u, juce::jlimit (0.0f, 1.0f, val * 0.92f));
            y2k::lab::appendClippedRingArc (v, cx, cy, r0, r1, a, a + slotStep * 0.92f, 1, col, col, clip);
        }
    }

    // Fading sweep wedge (50 degrees trailing behind sweep arm)
    const float sweepA = -y2k::lab::kPi * 0.5f + sonarAngle;
    constexpr int kWedgeSteps = 14;
    const float wedgeSpan = 0.88f;
    for (int i = 0; i < kWedgeSteps; ++i)
    {
        const float t0 = (float) i / (float) kWedgeSteps;
        const float t1 = (float) (i + 1) / (float) kWedgeSteps;
        const float a0 = sweepA - wedgeSpan * (1.0f - t0);
        const float a1 = sweepA - wedgeSpan * (1.0f - t1);
        const float alpha = t1 * t1 * 0.34f;
        const auto c = sampleColor (0.85f, alpha);
        y2k::lab::appendClippedRingArc (v, cx, cy, innerR * 0.3f, maxR, a0, a1, 1,
                                        c.withMultipliedAlpha (0.4f), c, clip);
    }

    // Bright leading radar needle
    const auto needleCol = PinkXP::Craft::adaptiveNeonCore (sampleColor (0.95f, 1.0f), 0.55f);
    y2k::lab::appendSkinLine (v, cx, cy, cx + std::cos (sweepA) * maxR, cy + std::sin (sweepA) * maxR, 1.6f, needleCol, clip, true);
    y2k::lab::appendClippedDisc (v, cx, cy, 4.0f + bassPulse * 2.5f, needleCol, clip, 14);
}

void PolarRadarModule::buildWireframeCoreVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float scale = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.36f)
                        * (0.90f + bassEnergy * 0.24f + bassPulse * 0.14f);

    if (! chromaKey && showReticle)
    {
        const auto gCol = PinkXP::ink.withAlpha (dark ? 0.18f : 0.14f);
        const float rr = juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f;
        y2k::lab::appendClippedCircleOutline (v, cx, cy, rr, 1.0f, gCol, clip, 48);
        // Subtle retro corner brackets
        const float bx0 = cx - rr, bx1 = cx + rr, by0 = cy - rr, by1 = cy + rr;
        const float arm = 12.0f;
        y2k::lab::appendClippedLine (v, bx0, by0, bx0 + arm, by0, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx0, by0, bx0, by0 + arm, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx1, by0, bx1 - arm, by0, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx1, by0, bx1, by0 + arm, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx0, by1, bx0 + arm, by1, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx0, by1, bx0, by1 - arm, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx1, by1, bx1 - arm, by1, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
        y2k::lab::appendClippedLine (v, bx1, by1, bx1, by1 - arm, 1.0f, gCol.withMultipliedAlpha (1.6f), clip);
    }

    // Shockwave halo behind 3D artifact
    for (const auto& sw : shockwaves)
    {
        if (sw.alpha > 0.02f)
            y2k::lab::appendClippedCircleOutline (v, cx, cy, scale * (0.65f + sw.radius01 * 0.85f),
                                                  1.4f, sampleColor (0.85f, sw.alpha * 0.45f), clip, 36);
    }

    // Build mesh vertices + edges
    std::vector<Vec3> verts3;
    std::vector<std::pair<int, int>> edges;
    std::vector<std::array<int, 3>> faces;

    const int nBars = kBarChoices[juce::jlimit (0, 3, barCountIdx)];
    auto bandAt = [&] (int idx) noexcept -> float
    {
        const int b = ((idx % nBars) + nBars) % nBars;
        return 0.5f * (barValL[(size_t) b] + barValR[(size_t) b]);
    };

    if (wireShape == WireShape::icosahedron)
    {
        const float phi = (1.0f + std::sqrt (5.0f)) * 0.5f;
        const float inv = 1.0f / std::sqrt (1.0f + phi * phi);
        const Vec3 raw[12] = {
            { -1,  phi,  0 }, {  1,  phi,  0 }, { -1, -phi,  0 }, {  1, -phi,  0 },
            {  0, -1,  phi }, {  0,  1,  phi }, {  0, -1, -phi }, {  0,  1, -phi },
            {  phi,  0, -1 }, {  phi,  0,  1 }, { -phi,  0, -1 }, { -phi,  0,  1 }
        };
        verts3.reserve (12);
        for (int i = 0; i < 12; ++i)
        {
            const float spike = 1.0f + bandAt (i * 4) * 0.58f;
            verts3.push_back ({ raw[i].x * inv * spike, raw[i].y * inv * spike, raw[i].z * inv * spike });
        }
        static constexpr int kFaces[20][3] = {
            {0,11,5}, {0,5,1},  {0,1,7},   {0,7,10}, {0,10,11},
            {1,5,9},  {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
            {3,9,4},  {3,4,2},  {3,2,6},   {3,6,8},  {3,8,9},
            {4,9,5},  {2,4,11}, {6,2,10},  {8,6,7},  {9,8,1}
        };
        for (const auto& f : kFaces)
        {
            faces.push_back ({ f[0], f[1], f[2] });
            auto addEdge = [&] (int a, int b)
            {
                if (a > b) std::swap (a, b);
                for (const auto& e : edges)
                    if (e.first == a && e.second == b) return;
                edges.push_back ({ a, b });
            };
            addEdge (f[0], f[1]); addEdge (f[1], f[2]); addEdge (f[2], f[0]);
        }
    }
    else if (wireShape == WireShape::hypercube)
    {
        // Authentic 4D Tesseract projected 4D -> 3D -> 2D
        const float cw = std::cos (rotW), sw = std::sin (rotW);
        const float cw2 = std::cos (rotW * 0.63f), sw2 = std::sin (rotW * 0.63f);
        verts3.reserve (16);
        for (int i = 0; i < 16; ++i)
        {
            Vec4 p {
                (i & 1) ? 1.0f : -1.0f,
                (i & 2) ? 1.0f : -1.0f,
                (i & 4) ? 1.0f : -1.0f,
                (i & 8) ? 1.0f : -1.0f
            };
            // XW rotation
            const float nx = p.x * cw - p.w * sw;
            const float nw = p.x * sw + p.w * cw;
            p.x = nx; p.w = nw;
            // YZ-W rotation
            const float ny = p.y * cw2 - p.w * sw2;
            const float nw2 = p.y * sw2 + p.w * cw2;
            p.y = ny; p.w = nw2;

            const float wDist = 2.65f - p.w * 0.72f;
            const float proj4 = (1.55f / juce::jmax (0.6f, wDist)) * (1.0f + bandAt (i * 3) * 0.30f);
            verts3.push_back ({ p.x * proj4 * 0.65f, p.y * proj4 * 0.65f, p.z * proj4 * 0.65f });
        }
        for (int i = 0; i < 16; ++i)
            for (int bit = 0; bit < 4; ++bit)
                if ((i & (1 << bit)) == 0)
                    edges.push_back ({ i, i | (1 << bit) });
    }
    else if (wireShape == WireShape::torus)
    {
        constexpr int kU = 14, kV = 9;
        verts3.reserve (kU * kV);
        const float R = 0.72f;
        for (int iu = 0; iu < kU; ++iu)
        {
            const float u = (float) iu * (y2k::lab::kTwoPi / (float) kU);
            const float rMinor = 0.24f + bandAt (iu * 4) * 0.26f;
            for (int iv = 0; iv < kV; ++iv)
            {
                const float tv = (float) iv * (y2k::lab::kTwoPi / (float) kV);
                const float rr = R + rMinor * std::cos (tv);
                verts3.push_back ({ rr * std::cos (u), rr * std::sin (u), rMinor * std::sin (tv) });
            }
        }
        for (int iu = 0; iu < kU; ++iu)
        {
            const int iuN = (iu + 1) % kU;
            for (int iv = 0; iv < kV; ++iv)
            {
                const int ivN = (iv + 1) % kV;
                edges.push_back ({ iu * kV + iv, iuN * kV + iv });
                edges.push_back ({ iu * kV + iv, iu * kV + ivN });
            }
        }
    }
    else // octaCore: dual counter-rotating nested crystal octahedra
    {
        const Vec3 baseOct[6] = {
            { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
        };
        for (int i = 0; i < 6; ++i)
        {
            const float s = 1.0f + bandAt (i * 8) * 0.45f;
            verts3.push_back ({ baseOct[i].x * s, baseOct[i].y * s, baseOct[i].z * s });
        }
        for (int i = 0; i < 6; ++i)
        {
            const auto inner = rotate3D (baseOct[i], -rotX * 2.0f, -rotY * 2.0f, rotZ * 1.5f);
            const float s = 0.50f + highEnergy * 0.30f;
            verts3.push_back ({ inner.x * s, inner.y * s, inner.z * s });
        }
        static constexpr int kOctEdges[12][2] = {
            {0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{1,4},{1,5},{2,4},{4,3},{3,5},{5,2}
        };
        for (const auto& e : kOctEdges)
        {
            edges.push_back ({ e[0], e[1] });
            edges.push_back ({ e[0] + 6, e[1] + 6 });
        }
        static constexpr int kOctFaces[8][3] = {
            {0,2,4},{0,4,3},{0,3,5},{0,5,2},{1,4,2},{1,3,4},{1,5,3},{1,2,5}
        };
        for (const auto& f : kOctFaces)
            faces.push_back ({ f[0], f[1], f[2] });
    }

    // Perspective transform
    struct ProjVert { float x, y, z, depth01; };
    std::vector<ProjVert> proj;
    proj.reserve (verts3.size());
    constexpr float camDist = 3.2f;

    for (const auto& p : verts3)
    {
        const auto r = rotate3D (p, rotX, rotY, rotZ);
        const float persp = camDist / juce::jmax (0.8f, camDist - r.z);
        const float d01 = juce::jlimit (0.0f, 1.0f, (r.z + 1.4f) / 2.8f);
        proj.push_back ({ cx + r.x * scale * persp, cy + r.y * scale * persp, r.z, d01 });
    }

    // Translucent shaded facets (back-to-front)
    if (! faces.empty())
    {
        std::vector<std::pair<float, int>> order;
        order.reserve (faces.size());
        for (int i = 0; i < (int) faces.size(); ++i)
        {
            const auto& f = faces[(size_t) i];
            const float avgZ = (proj[(size_t) f[0]].z + proj[(size_t) f[1]].z + proj[(size_t) f[2]].z) / 3.0f;
            order.push_back ({ avgZ, i });
        }
        std::sort (order.begin(), order.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });

        for (const auto& item : order)
        {
            const auto& f = faces[(size_t) item.second];
            const auto& a = proj[(size_t) f[0]];
            const auto& b = proj[(size_t) f[1]];
            const auto& c = proj[(size_t) f[2]];
            const float d01 = juce::jlimit (0.0f, 1.0f, (item.first + 1.2f) / 2.4f);
            const auto fCol = sampleColor (d01, 0.08f + d01 * 0.14f);
            y2k::lab::appendClippedTri (v,
                                        y2k::lab::makeColorVert (a.x, a.y, fCol),
                                        y2k::lab::makeColorVert (b.x, b.y, fCol),
                                        y2k::lab::makeColorVert (c.x, c.y, fCol),
                                        clip);
        }
    }

    // Optional Y2K chromatic glitch ghost on hard transient kicks
    const float glitchShift = (glitchKick && glitchTimer > 0.0f)
                                  ? (glitchTimer / 0.13f) * 8.0f * std::sin (phaseAngle * 23.0f)
                                  : 0.0f;
    if (std::abs (glitchShift) > 0.8f)
    {
        const auto gColA = y2k::lab::primaryAccent().withAlpha (0.45f);
        const auto gColB = y2k::lab::secondaryAccent().withAlpha (0.45f);
        for (const auto& e : edges)
        {
            const auto& a = proj[(size_t) e.first];
            const auto& b = proj[(size_t) e.second];
            y2k::lab::appendClippedLine (v, a.x + glitchShift, a.y, b.x + glitchShift, b.y, 0.9f, gColA, clip);
            y2k::lab::appendClippedLine (v, a.x - glitchShift, a.y, b.x - glitchShift, b.y, 0.9f, gColB, clip);
        }
    }

    // Main depth-shaded wireframe edges
    for (const auto& e : edges)
    {
        const auto& a = proj[(size_t) e.first];
        const auto& b = proj[(size_t) e.second];
        const float d = 0.5f * (a.depth01 + b.depth01);
        const auto col = sampleColor (d, 0.35f + d * 0.65f);
        const float hw = 0.75f + d * 1.15f;
        y2k::lab::appendSkinLine (v, a.x, a.y, b.x, b.y, hw, col, clip, d > 0.45f);
    }

    // Glowing vertex nodes
    for (const auto& p : proj)
    {
        if (p.depth01 > 0.25f)
        {
            const float nr = 1.6f + p.depth01 * 2.6f;
            const auto col = PinkXP::Craft::adaptiveNeonCore (sampleColor (p.depth01, 0.95f), 0.45f);
            y2k::lab::appendClippedDisc (v, p.x, p.y, nr, col, clip, 8);
        }
    }
}

void PolarRadarModule::buildPolarWaveVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f);
    const float baseR = maxR * 0.56f;

    if (! chromaKey && showReticle)
    {
        const auto gCol = PinkXP::ink.withAlpha (dark ? 0.20f : 0.15f);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, baseR, 1.0f, gCol, clip, 60);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR,  1.0f, gCol.withMultipliedAlpha (0.7f), clip, 60);
    }

    constexpr int N = 128;
    std::array<juce::Point<float>, N> ptsL {};
    std::array<juce::Point<float>, N> ptsR {};

    for (int i = 0; i < N; ++i)
    {
        const float t = (float) i / (float) N;
        const float a = -y2k::lab::kPi * 0.5f + t * y2k::lab::kTwoPi + phaseAngle * 0.5f;
        // Seamless window crossfade at endpoints so loop closes cleanly
        const float seam = std::sin (t * y2k::lab::kPi);
        const float wL = waveSamples[(size_t) i] * (0.25f + 0.75f * seam);
        const float wR = waveSamplesR[(size_t) i] * (0.25f + 0.75f * seam);

        const float rL = juce::jlimit (maxR * 0.14f, maxR * 0.98f, baseR + wL * maxR * 0.42f);
        const float rR = juce::jlimit (maxR * 0.14f, maxR * 0.98f, baseR * 0.76f + wR * maxR * 0.34f);

        ptsL[(size_t) i] = { cx + std::cos (a) * rL, cy + std::sin (a) * rL };
        ptsR[(size_t) i] = { cx + std::cos (a) * rR, cy + std::sin (a) * rR };
    }

    // Translucent ribbon between L and R polar orbits
    for (int i = 0; i < N; ++i)
    {
        const int j = (i + 1) % N;
        const float u = (float) i / (float) N;
        const auto cL = sampleColor (u, 0.22f);
        const auto cR = sampleColor (1.0f - u, 0.14f);
        y2k::lab::appendClippedTri (v,
                                    y2k::lab::makeColorVert (ptsL[(size_t) i].x, ptsL[(size_t) i].y, cL),
                                    y2k::lab::makeColorVert (ptsL[(size_t) j].x, ptsL[(size_t) j].y, cL),
                                    y2k::lab::makeColorVert (ptsR[(size_t) j].x, ptsR[(size_t) j].y, cR),
                                    clip);
        y2k::lab::appendClippedTri (v,
                                    y2k::lab::makeColorVert (ptsL[(size_t) i].x, ptsL[(size_t) i].y, cL),
                                    y2k::lab::makeColorVert (ptsR[(size_t) j].x, ptsR[(size_t) j].y, cR),
                                    y2k::lab::makeColorVert (ptsR[(size_t) i].x, ptsR[(size_t) i].y, cR),
                                    clip);
    }

    // Crisp outer and inner waveforms
    for (int i = 0; i < N; ++i)
    {
        const int j = (i + 1) % N;
        const float u = (float) i / (float) N;
        y2k::lab::appendSkinLine (v, ptsR[(size_t) i].x, ptsR[(size_t) i].y,
                                  ptsR[(size_t) j].x, ptsR[(size_t) j].y,
                                  1.0f, sampleColor (0.25f + 0.5f * u, 0.72f), clip, false);
        y2k::lab::appendSkinLine (v, ptsL[(size_t) i].x, ptsL[(size_t) i].y,
                                  ptsL[(size_t) j].x, ptsL[(size_t) j].y,
                                  1.55f, PinkXP::Craft::adaptiveNeonCore (sampleColor (u, 0.96f), 0.35f), clip, true);
    }

    // Pulsing center bass orb
    y2k::lab::appendClippedDisc (v, cx, cy, maxR * (0.10f + bassEnergy * 0.14f),
                                 sampleColor (0.85f, 0.78f), clip, 24);
}

void PolarRadarModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = false;

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch (mode)
    {
        case Mode::orbitalRing:   buildOrbitalRingVerts   (stream.vertices, canvas); break;
        case Mode::sonicSonar:    buildSonicSonarVerts    (stream.vertices, canvas); break;
        case Mode::wireframeCore: buildWireframeCoreVerts (stream.vertices, canvas); break;
        case Mode::polarWave:     buildPolarWaveVerts     (stream.vertices, canvas); break;
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void PolarRadarModule::buildGlSnapshot()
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

void PolarRadarModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (PinkXP::isChromaKeySkin() || ! showReticle || canvas.getWidth() < 80 || canvas.getHeight() < 80)
        return;

    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.0f).withAlpha (0.55f);
    const char* modeTag = (mode == Mode::orbitalRing)   ? "ORBITAL"
                        : (mode == Mode::sonicSonar)    ? "SONAR"
                        : (mode == Mode::wireframeCore) ? (wireShape == WireShape::hypercube ? "4D TESSERACT" : "WIREFRAME 3D")
                                                        : "POLAR WAVE";

    PinkXP::drawCachedText (g, modeTag,
                            juce::Rectangle<int> (canvas.getX() + 6, canvas.getY() + 4, 110, 13),
                            juce::Justification::centredLeft, 8.0f, juce::Font::bold, ink, true);

    if (mode == Mode::wireframeCore)
    {
        PinkXP::drawCachedText (g, "DRAG TO ORBIT",
                                juce::Rectangle<int> (canvas.getRight() - 104, canvas.getBottom() - 16, 98, 13),
                                juce::Justification::centredRight, 7.5f, juce::Font::plain, ink.withMultipliedAlpha (0.8f), true);
    }
}

void PolarRadarModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

void PolarRadarModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (mode == Mode::wireframeCore && e.mods.isLeftButtonDown() && canvasBounds().contains (e.getPosition()))
    {
        draggingOrbit = true;
        lastDragPos   = e.getPosition();
    }
}

void PolarRadarModule::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingOrbit)
    {
        const auto delta = e.getPosition() - lastDragPos;
        lastDragPos = e.getPosition();
        rotY += (float) delta.x * 0.015f;
        rotX += (float) delta.y * 0.015f;
        velY  = juce::jlimit (-6.0f, 6.0f, (float) delta.x * 0.14f);
        velX  = juce::jlimit (-6.0f, 6.0f, (float) delta.y * 0.14f);
        return;
    }
    ModulePanel::mouseDrag (e);
}

void PolarRadarModule::mouseUp (const juce::MouseEvent& e)
{
    draggingOrbit = false;
    ModulePanel::mouseUp (e);
}

void PolarRadarModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("mode", "Visual mode",
                                     { "Orbital Ring", "Sonic Sonar", "Wireframe 3D", "Polar Wave" },
                                     y2k::help::make ("Visual mode",
                                                      "Orbital Ring: 360-deg spectrum halo.\n"
                                                      "Sonic Sonar: rotating phosphor sweep radar.\n"
                                                      "Wireframe 3D: audio-reactive 3D/4D wireframe artifact (drag to spin).\n"
                                                      "Polar Wave: 360-deg stereo waveform flower."))
                       .in ("Display"));

    out.push_back (ParamDef::choice ("wireShape", "3D geometry",
                                     { "Icosahedron", "4D Hypercube", "Cyber Torus", "Octa-Core" },
                                     y2k::help::make ("3D geometry", "Select the 3D/4D wireframe polyhedron."))
                       .in ("Display")
                       .when ([this] { return mode == Mode::wireframeCore; }));

    out.push_back (ParamDef::choice ("mirrorMode", "Symmetry",
                                     { "Mirrored", "Full 360", "Stereo L|R" },
                                     y2k::help::make ("Symmetry", "How spectrum bars wrap around the ring."))
                       .in ("Display")
                       .when ([this] { return mode == Mode::orbitalRing; }));

    out.push_back (ParamDef::choice ("barCount", "Resolution",
                                     { "32", "48", "64", "96" },
                                     y2k::help::make ("Resolution", "Number of frequency spokes."))
                       .in ("Display")
                       .when ([this] { return mode == Mode::orbitalRing; }));

    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
                                     { "Theme", "Dual Accent", "Heat", "Ice", "Phosphor" },
                                     y2k::help::make ("Colour mode", "Color palette for rings, radar, and wireframe."))
                       .in ("Display"));

    out.push_back (ParamDef::slider ("rotationSpeed", "Motion speed", 0.0, 2.0, 0.05, "x",
                                     y2k::help::make ("Motion speed", "Controls orbit spin, sonar RPM, and 3D rotation speed."))
                       .in ("Dynamics"));

    out.push_back (ParamDef::slider ("reactivity", "Reactivity", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Reactivity", "Audio responsiveness and amplitude gain."))
                       .in ("Dynamics"));

    out.push_back (ParamDef::toggle ("glitchKick", "Glitch kick",
                                     y2k::help::make ("Glitch kick", "Adds chromatic split impulse on heavy bass transients."))
                       .in ("Dynamics")
                       .when ([this] { return mode == Mode::wireframeCore; }));

    out.push_back (ParamDef::toggle ("showReticle", "Polar reticle",
                                     y2k::help::make ("Polar reticle", "Shows radar rings, ticks, and mode HUD tag."))
                       .in ("Overlay"));
}

double PolarRadarModule::getParamValue (const juce::String& id) const
{
    if (id == "mode")          return (double) (int) mode;
    if (id == "wireShape")     return (double) (int) wireShape;
    if (id == "mirrorMode")    return (double) (int) mirrorMode;
    if (id == "barCount")      return (double) barCountIdx;
    if (id == "colorMode")     return (double) (int) colorMode;
    if (id == "rotationSpeed") return (double) rotationSpeed;
    if (id == "reactivity")    return (double) reactivity;
    if (id == "glitchKick")    return glitchKick ? 1.0 : 0.0;
    if (id == "showReticle")   return showReticle ? 1.0 : 0.0;
    return 0.0;
}

void PolarRadarModule::setParamValue (const juce::String& id, double v)
{
    if (id == "mode")               mode          = (Mode) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "wireShape")     wireShape     = (WireShape) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "mirrorMode")    mirrorMode    = (MirrorMode) juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "barCount")      barCountIdx   = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "colorMode")     colorMode     = (ColorMode) juce::jlimit (0, 4, juce::roundToInt (v));
    else if (id == "rotationSpeed") rotationSpeed = (float) juce::jlimit (0.0, 2.0, v);
    else if (id == "reactivity")    reactivity    = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "glitchKick")    glitchKick    = (v >= 0.5);
    else if (id == "showReticle")   showReticle   = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree PolarRadarModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("mode",          (int) mode, nullptr);
    st.setProperty ("wireShape",     (int) wireShape, nullptr);
    st.setProperty ("mirrorMode",    (int) mirrorMode, nullptr);
    st.setProperty ("barCount",      barCountIdx, nullptr);
    st.setProperty ("colorMode",     (int) colorMode, nullptr);
    st.setProperty ("rotationSpeed", (double) rotationSpeed, nullptr);
    st.setProperty ("reactivity",    (double) reactivity, nullptr);
    st.setProperty ("glitchKick",    glitchKick, nullptr);
    st.setProperty ("showReticle",   showReticle, nullptr);
    return st;
}

void PolarRadarModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("mode"))          mode          = (Mode) juce::jlimit (0, 3, (int) st.getProperty ("mode"));
    if (st.hasProperty ("wireShape"))     wireShape     = (WireShape) juce::jlimit (0, 3, (int) st.getProperty ("wireShape"));
    if (st.hasProperty ("mirrorMode"))    mirrorMode    = (MirrorMode) juce::jlimit (0, 2, (int) st.getProperty ("mirrorMode"));
    if (st.hasProperty ("barCount"))      barCountIdx   = juce::jlimit (0, 3, (int) st.getProperty ("barCount"));
    if (st.hasProperty ("colorMode"))     colorMode     = (ColorMode) juce::jlimit (0, 4, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("rotationSpeed")) rotationSpeed = (float) juce::jlimit (0.0, 2.0, (double) st.getProperty ("rotationSpeed"));
    if (st.hasProperty ("reactivity"))    reactivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("reactivity"));
    if (st.hasProperty ("glitchKick"))    glitchKick    = (bool) st.getProperty ("glitchKick");
    if (st.hasProperty ("showReticle"))   showReticle   = (bool) st.getProperty ("showReticle");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
