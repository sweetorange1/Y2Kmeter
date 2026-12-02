#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace
{
    constexpr int kPolarBarChoices[4] = { 32, 48, 64, 96 };
    constexpr const char* kBeatBandNames[4] = { "KICK", "SNARE", "CLAP", "HAT" };
    constexpr int kBeatBandLo[4] = {  0, 12, 26, 36 };
    constexpr int kBeatBandHi[4] = { 11, 25, 35, 47 };

    constexpr uint8_t kBayer4x4[4][4] = {
        {  0,  8,  2, 10 },
        { 12,  4, 14,  6 },
        {  3, 11,  1,  9 },
        { 15,  7, 13,  5 }
    };

    struct Vec3 { float x, y, z; };
    struct Vec4 { float x, y, z, w; };

    inline Vec3 rotate3D (Vec3 p, float rx, float ry, float rz) noexcept
    {
        const float cx = std::cos (rx), sx = std::sin (rx);
        const float cy = std::cos (ry), sy = std::sin (ry);
        const float cz = std::cos (rz), sz = std::sin (rz);
        float y1 = p.y * cx - p.z * sx;
        float z1 = p.y * sx + p.z * cx;
        float x2 = p.x * cy + z1 * sy;
        float z2 = -p.x * sy + z1 * cy;
        float x3 = x2 * cz - y1 * sz;
        float y3 = x2 * sz + y1 * cz;
        return { x3, y3, z2 };
    }

    inline float polarDbToNorm (float linMag, float freqNorm) noexcept
    {
        const float db = 20.0f * std::log10 (juce::jmax (1e-6f, linMag)) + freqNorm * 12.0f;
        return juce::jlimit (0.0f, 1.0f, (db + 68.0f) / 56.0f);
    }

    inline float deckDbTo01 (float db) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, (db + 54.0f) / 54.0f);
    }

    inline uint32_t fastHash (uint32_t x) noexcept
    {
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;
        return x;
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
        y2k::lab::appendClippedDisc (v, cx, cy, outerTapeR, tapeCol, clip, 36);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, outerTapeR, 1.2f, ringCol.withMultipliedAlpha (0.55f), clip, 36);
        if (outerTapeR > hubR + 6.0f)
            y2k::lab::appendClippedCircleOutline (v, cx, cy, hubR + (outerTapeR - hubR) * 0.55f, 0.8f,
                                                  ringCol.withMultipliedAlpha (0.24f), clip, 28);

        y2k::lab::appendClippedDisc (v, cx, cy, hubR, hubCol, clip, 24);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, hubR, 1.3f, ringCol, clip, 24);

        const float holeR = hubR * 0.52f;
        y2k::lab::appendClippedDisc (v, cx, cy, holeR, tapeCol.darker (0.4f), clip, 18);

        for (int t = 0; t < 6; ++t)
        {
            const float a = angle + (float) t * (y2k::lab::kTwoPi / 6.0f);
            y2k::lab::appendClippedRingArc (v, cx, cy, holeR * 0.62f, holeR * 1.08f,
                                            a - 0.16f, a + 0.16f, 1, toothCol, toothCol, clip);
        }
        for (int s = 0; s < 3; ++s)
        {
            const float a = angle + (float) s * (y2k::lab::kTwoPi / 3.0f);
            y2k::lab::appendClippedRingArc (v, cx, cy, holeR * 1.15f, hubR * 0.88f, a - 0.22f, a + 0.22f,
                                            2, ringCol.withMultipliedAlpha (0.65f), ringCol.withMultipliedAlpha (0.65f), clip);
        }
    }
}

// ==========================================================
// Lifecycle & Dynamic Subscriptions
// ==========================================================
VisualStageModule::VisualStageModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::visualStage),
      hub (h)
{
    setTitleText ("Visual Stage");
    setDefaultSize (420, 300);
    setControlPanelEnabled (true);

    polar.sonarGrid.assign ((size_t) (PolarState::kSonarSlots * PolarState::kSonarRings), 0.0f);
    applyRandomCuratedPreset();

    hub.retain (AnalyserHub::Kind::Spectrum);
    syncSubscriptions();
    hub.addFrameListener (this);
}

void VisualStageModule::applyRandomCuratedPreset()
{
    // 16 curated flagship combinations spanning all 4 scenes & 14 sub-modes.
    // Drawn from a thread-safe shuffle bag so consecutive "+ Visual Stage"
    // spawns feel fresh, sensible, and never repeat back-to-back.
    struct CuratedPreset
    {
        Scene scene;
        int   subMode;
        int   variant;   // polar: mirrorMode/wireShape, deck: spinMode, beat: beatClock, glyph: source
        int   colorMode;
        int   extra;     // polar Orbital barCountIdx (otherwise 0)
    };

    static constexpr CuratedPreset kCurated[] = {
        // Polar Radar (6)
        { Scene::polarRadar,  0, 0, 1, 2 }, // Orbital Ring: Mirrored, 64 bars, Dual Accent
        { Scene::polarRadar,  0, 2, 3, 1 }, // Orbital Ring: Stereo L|R, 48 bars, Ice
        { Scene::polarRadar,  1, 0, 4, 2 }, // Sonic Sonar: Phosphor
        { Scene::polarRadar,  2, 0, 1, 2 }, // Wireframe 3D: Icosahedron, Dual Accent
        { Scene::polarRadar,  2, 1, 3, 2 }, // Wireframe 3D: 4D Hypercube, Ice
        { Scene::polarRadar,  3, 0, 2, 2 }, // Polar Wave: Heat
        // Retro Deck (3)
        { Scene::retroDeck,   0, 0, 1, 0 }, // Cassette: Classic Hardware, Audio Reactive
        { Scene::retroDeck,   1, 0, 0, 0 }, // CD / MiniDisc: Theme, Audio Reactive
        { Scene::retroDeck,   2, 0, 2, 0 }, // Vinyl: Cyber Neon, Audio Reactive
        // Beat Matrix (3)
        { Scene::beatMatrix,  0, 0, 0, 0 }, // Groove Ring: Auto BPM, 4-Band Split
        { Scene::beatMatrix,  1, 0, 0, 0 }, // MPC Pads: 4-Band Split
        { Scene::beatMatrix,  2, 0, 2, 0 }, // Drum Roll: Auto BPM, Cyber Dual
        // Glyph Matrix (4)
        { Scene::glyphMatrix, 0, 0, 2, 0 }, // Flip-Dot: Spectrum, Flip-Dot Gold
        { Scene::glyphMatrix, 1, 0, 3, 0 }, // Cyber Rain: Phosphor Green
        { Scene::glyphMatrix, 2, 1, 4, 0 }, // Bayer Glitch: Radial Ripple, Amber CRT
        { Scene::glyphMatrix, 3, 2, 0, 0 }  // Braille Scope: Waveform, Theme
    };

    constexpr int kCount = (int) std::size (kCurated);

    int pick = 0;
    {
        static std::mutex bagMutex;
        static std::vector<int> bag;
        static int lastPicked = -1;

        std::lock_guard<std::mutex> lock (bagMutex);
        if (bag.empty())
        {
            bag.resize ((size_t) kCount);
            for (int i = 0; i < kCount; ++i)
                bag[(size_t) i] = i;

            auto& rng = juce::Random::getSystemRandom();
            for (int i = kCount - 1; i > 0; --i)
                std::swap (bag[(size_t) i], bag[(size_t) rng.nextInt (i + 1)]);

            // Avoid repeating the previous bag's tail immediately
            if (kCount > 1 && bag.back() == lastPicked)
                std::swap (bag.back(), bag.front());
        }
        pick = bag.back();
        bag.pop_back();
        lastPicked = pick;
    }

    const auto& p = kCurated[juce::jlimit (0, kCount - 1, pick)];
    scene = p.scene;
    switch (scene)
    {
        case Scene::polarRadar:
            polar.mode      = p.subMode;
            polar.colorMode = p.colorMode;
            if (p.subMode == 0)
            {
                polar.mirrorMode  = p.variant;
                polar.barCountIdx = p.extra;
            }
            else if (p.subMode == 2)
            {
                polar.wireShape = p.variant;
            }
            break;

        case Scene::retroDeck:
            deck.carrier   = p.subMode;
            deck.spinMode  = p.variant;
            deck.colorMode = p.colorMode;
            break;

        case Scene::beatMatrix:
            beat.style     = p.subMode;
            beat.beatClock = p.variant;
            beat.colorMode = p.colorMode;
            break;

        case Scene::glyphMatrix:
            glyph.mode      = p.subMode;
            glyph.source    = p.variant;
            glyph.colorMode = p.colorMode;
            break;
    }
}

VisualStageModule::~VisualStageModule()
{
    hub.removeFrameListener (this);
    if (subOsc)      hub.release (AnalyserHub::Kind::Oscilloscope);
    if (subPhase)    hub.release (AnalyserHub::Kind::Phase);
    if (subLoudness) hub.release (AnalyserHub::Kind::Loudness);
    if (subMusic)    hub.release (AnalyserHub::Kind::MusicAnalysis);
    hub.release (AnalyserHub::Kind::Spectrum);
}

void VisualStageModule::syncSubscriptions()
{
    const bool wantOsc      = (scene == Scene::polarRadar || scene == Scene::retroDeck || scene == Scene::glyphMatrix);
    const bool wantPhase    = (scene == Scene::polarRadar);
    const bool wantLoudness = (scene == Scene::retroDeck);
    const bool wantMusic    = (scene == Scene::beatMatrix && beat.beatClock != 1)
                              || (scene == Scene::retroDeck && deck.spinMode == 2);

    auto toggle = [this] (bool& cur, bool want, AnalyserHub::Kind kind)
    {
        if (cur == want) return;
        if (want) hub.retain (kind);
        else      hub.release (kind);
        cur = want;
    };

    toggle (subOsc,      wantOsc,      AnalyserHub::Kind::Oscilloscope);
    toggle (subPhase,    wantPhase,    AnalyserHub::Kind::Phase);
    toggle (subLoudness, wantLoudness, AnalyserHub::Kind::Loudness);
    toggle (subMusic,    wantMusic,    AnalyserHub::Kind::MusicAnalysis);
}

juce::Rectangle<int> VisualStageModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content.reduced (4);
}

juce::Rectangle<int> VisualStageModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> VisualStageModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

void VisualStageModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

// ==========================================================
// Scene Colour / Grid Helpers
// ==========================================================
juce::Colour VisualStageModule::PolarState::sampleColor (float t, float alpha) const noexcept
{
    const int idx = (colorMode == 0) ? 0 : (colorMode == 1 ? 1 : (colorMode == 2 ? 2 : (colorMode == 3 ? 3 : 4)));
    return y2k::lab::sampleStudioColour (idx, t, alpha);
}

juce::Colour VisualStageModule::BeatState::bandColour (int band, float intensity) const noexcept
{
    const int b = juce::jlimit (0, kNumBands - 1, band);
    const float a = juce::jlimit (0.0f, 1.0f, intensity);
    if (colorMode == 0)
    {
        static constexpr juce::uint32 kCols[4] = { 0xFFFF2D6Au, 0xFFFFA818u, 0xFF36F288u, 0xFF1CE4FFu };
        auto c = juce::Colour (kCols[b]);
        if (! y2k::lab::isDarkCanvas())
            c = c.withMultipliedBrightness (0.80f);
        return c.withMultipliedAlpha (a);
    }
    if (colorMode == 2)
        return y2k::lab::sampleStudioColour (1, (float) b / 3.0f, a);
    return y2k::lab::sampleStudioColour (0, 0.25f + 0.72f * ((float) b / 3.0f), a);
}

juce::Colour VisualStageModule::GlyphState::sampleColor (float t, float alpha) const noexcept
{
    const float u = juce::jlimit (0.0f, 1.0f, t);
    if (colorMode == 2)
    {
        auto c = juce::Colour (0xFF2B2814u).interpolatedWith (juce::Colour (0xFFFFE12Au), u);
        if (u > 0.85f)
            c = c.interpolatedWith (juce::Colour (0xFFFFFFC8u), (u - 0.85f) / 0.15f);
        return c.withMultipliedAlpha (alpha);
    }
    const int idx = (colorMode == 0) ? 0 : (colorMode == 1 ? 1 : (colorMode == 3 ? 4 : (colorMode == 4 ? 5 : 6)));
    return y2k::lab::sampleStudioColour (idx, u, alpha);
}

void VisualStageModule::GlyphState::ensureGridSize (int cols, int rows)
{
    cols = juce::jlimit (4, 96, cols);
    rows = juce::jlimit (4, 64, rows);
    if (cols != gridCols || rows != gridRows)
    {
        gridCols = cols;
        gridRows = rows;
        flipState.assign ((size_t) (cols * rows), 0.0f);
    }
    if ((int) rainCols.size() != cols)
    {
        rainCols.resize ((size_t) cols);
        for (int c = 0; c < cols; ++c)
        {
            const uint32_t h = fastHash ((uint32_t) (c * 2654435761u + 97u));
            rainCols[(size_t) c].headRow = (float) (h % (uint32_t) juce::jmax (1, rows));
            rainCols[(size_t) c].speed   = 5.0f + (float) (h % 9u);
            rainCols[(size_t) c].length  = 5.0f + (float) ((h >> 8) % 9u);
            rainCols[(size_t) c].seed    = (int) (h & 0xFFFFu);
        }
    }
}

float VisualStageModule::GlyphState::evaluatePattern01 (float u, float v) const noexcept
{
    float val = 0.0f;
    if (source == 0) // Spectrum
    {
        const int idx = juce::jlimit (0, 63, (int) (u * 63.99f));
        const float barH = bandSmooth[(size_t) idx];
        const float fromBot = 1.0f - v;
        val = (fromBot <= barH) ? juce::jlimit (0.0f, 1.0f, 0.45f + 0.55f * (fromBot / juce::jmax (0.05f, barH))) : 0.0f;
    }
    else if (source == 1) // Radial Ripple
    {
        const float dx = (u - 0.5f) * 2.0f, dy = (v - 0.5f) * 2.0f;
        const float dist = std::hypot (dx, dy);
        const float wave = 0.5f + 0.5f * std::sin (dist * (9.5f + midEnergy * 4.0f) - simTime * (4.5f + bassEnergy * 5.0f));
        const int bIdx = juce::jlimit (0, 63, (int) (juce::jlimit (0.0f, 1.0f, dist * 0.72f) * 63.0f));
        val = juce::jlimit (0.0f, 1.0f, (wave * 0.55f + bandSmooth[(size_t) bIdx] * 0.75f) * juce::jlimit (0.0f, 1.0f, 1.15f - dist * 0.72f));
    }
    else if (source == 2) // Waveform
    {
        const int idx = juce::jlimit (0, 63, (int) (u * 63.99f));
        const float w = juce::jlimit (-0.95f, 0.95f, waveSmooth[(size_t) idx] * 1.45f);
        const float d = std::abs (v - (0.5f - w * 0.44f));
        val = juce::jlimit (0.0f, 1.0f, 1.0f - d / (0.08f + bassEnergy * 0.10f));
    }
    else // Interference
    {
        const float t = simTime * (1.2f + bassEnergy * 1.4f);
        const float f1 = std::sin (u * 8.0f + t * 1.7f);
        const float f2 = std::cos (v * 7.0f - t * 1.3f);
        const float f3 = std::sin ((u + v) * 6.5f + t * 1.1f + midEnergy * 3.0f);
        const float f4 = std::sin (std::hypot (u - 0.5f, v - 0.5f) * 14.0f - t * 2.6f);
        val = juce::jlimit (0.0f, 1.0f, (0.5f + 0.125f * (f1 + f2 + f3 + f4)) * (0.35f + 0.85f * juce::jmax (bassEnergy, midEnergy)));
    }

    for (const auto& rip : ripples)
    {
        if (rip.alpha > 0.02f)
        {
            const float dist = std::hypot (u - rip.u, v - rip.v);
            val = juce::jmax (val, juce::jmax (0.0f, 1.0f - std::abs (dist - rip.radius) * 10.0f) * rip.alpha);
        }
    }
    return val;
}

// ==========================================================
// Frame Updates (Only Active Scene Runs!)
// ==========================================================
void VisualStageModule::updatePolar (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;
    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, polar.barCountIdx)];
    hub.getSpectrumMagnitudesBlendedLR (polar.specL, polar.specR, nBars, 28.0f, 18000.0f, false, y2k::fscale::Scale::log);

    const float atk = 1.0f - std::exp (-dt * 30.0f);
    const float rel = 1.0f - std::exp (-dt * 11.0f);
    const float pkFall = dt * 0.42f;
    float bSum = 0.0f, mSum = 0.0f, hSum = 0.0f;
    int   bCnt = 0,    mCnt = 0,    hCnt = 0;

    for (int i = 0; i < nBars; ++i)
    {
        const float u = (float) i / (float) juce::jmax (1, nBars - 1);
        const float cL = juce::jlimit (0.0f, 1.0f, (i < polar.specL.size() ? polarDbToNorm (polar.specL[i], u) : 0.0f) * polar.reactivity);
        const float cR = juce::jlimit (0.0f, 1.0f, (i < polar.specR.size() ? polarDbToNorm (polar.specR[i], u) : 0.0f) * polar.reactivity);
        polar.barValL[(size_t) i] += (cL - polar.barValL[(size_t) i]) * (cL > polar.barValL[(size_t) i] ? atk : rel);
        polar.barValR[(size_t) i] += (cR - polar.barValR[(size_t) i]) * (cR > polar.barValR[(size_t) i] ? atk : rel);
        polar.peakValL[(size_t) i] = juce::jmax (polar.barValL[(size_t) i], juce::jmax (0.0f, polar.peakValL[(size_t) i] - pkFall));
        polar.peakValR[(size_t) i] = juce::jmax (polar.barValR[(size_t) i], juce::jmax (0.0f, polar.peakValR[(size_t) i] - pkFall));

        const float avg = 0.5f * (polar.barValL[(size_t) i] + polar.barValR[(size_t) i]);
        if (u < 0.22f)      { bSum += avg; ++bCnt; }
        else if (u < 0.65f) { mSum += avg; ++mCnt; }
        else                { hSum += avg; ++hCnt; }
    }
    polar.bassEnergy  = bCnt > 0 ? (bSum / (float) bCnt) : 0.0f;
    polar.midEnergy   = mCnt > 0 ? (mSum / (float) mCnt) : 0.0f;
    polar.highEnergy  = hCnt > 0 ? (hSum / (float) hCnt) : 0.0f;
    polar.stereoWidth = frame.has (AnalyserHub::Kind::Phase) ? frame.phase.width : 0.35f;

    const float bassDelta = polar.bassEnergy - polar.prevBass;
    polar.prevBass = polar.bassEnergy;
    if (bassDelta > 0.11f && polar.bassEnergy > 0.42f && polar.bassPulse < 0.55f)
    {
        polar.bassPulse = 1.0f;
        polar.shockwaves[(size_t) polar.nextShockwave] = { 0.02f, 0.92f };
        polar.nextShockwave = (polar.nextShockwave + 1) % PolarState::kMaxShockwaves;
        if (polar.glitchKick && bassDelta > 0.12f)
            polar.glitchTimer = 0.14f;
    }
    polar.bassPulse  *= std::exp (-dt * 8.5f);
    polar.glitchTimer = juce::jmax (0.0f, polar.glitchTimer - dt);

    for (auto& sw : polar.shockwaves)
    {
        if (sw.alpha > 0.01f)
        {
            sw.radius01 += dt * 1.15f;
            sw.alpha    *= std::exp (-dt * 3.4f);
            if (sw.radius01 >= 1.15f) sw.alpha = 0.0f;
        }
    }

    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int oscN = AnalyserHub::oscilloscopeBufferSize;
        int start = oscN - 512;
        for (int i = oscN - 384; i > oscN - 1024; --i)
            if (frame.oscL[(size_t) (i - 1)] <= 0.0f && frame.oscL[(size_t) i] > 0.0f) { start = i; break; }
        for (int i = 0; i < 128; ++i)
        {
            const int idx = juce::jlimit (0, oscN - 1, start + (i * 384) / 128);
            polar.waveSamples[(size_t) i]  += (frame.oscL[(size_t) idx] * polar.reactivity - polar.waveSamples[(size_t) i])  * 0.55f;
            polar.waveSamplesR[(size_t) i] += (frame.oscR[(size_t) idx] * polar.reactivity - polar.waveSamplesR[(size_t) i]) * 0.55f;
        }
    }

    const float speedMul = 0.35f + polar.rotationSpeed * 1.8f;
    polar.phaseAngle = std::fmod (polar.phaseAngle + dt * speedMul * (0.65f + polar.bassEnergy * 0.85f), y2k::lab::kTwoPi);
    if (! polar.draggingOrbit)
    {
        polar.velX *= std::exp (-dt * 3.5f);
        polar.velY *= std::exp (-dt * 3.5f);
        polar.rotX += dt * (0.28f * speedMul + polar.velX);
        polar.rotY += dt * (0.48f * speedMul * (1.0f + polar.bassPulse * 1.4f) + polar.velY);
        polar.rotZ += dt * (0.14f * speedMul);
        polar.rotW += dt * (0.36f * speedMul * (0.5f + polar.stereoWidth * 1.4f));
    }

    polar.sonarAngle = std::fmod (polar.sonarAngle + dt * (0.85f + polar.rotationSpeed * 2.4f), y2k::lab::kTwoPi);
    const float decay = std::exp (-dt * 0.72f);
    for (float& cell : polar.sonarGrid) cell *= decay;
    const int curSlot = juce::jlimit (0, PolarState::kSonarSlots - 1,
                                      (int) ((polar.sonarAngle / y2k::lab::kTwoPi) * (float) PolarState::kSonarSlots));
    if (polar.lastSonarSlot < 0) polar.lastSonarSlot = curSlot;
    int s = polar.lastSonarSlot;
    for (int step = 0; step < 8; ++step)
    {
        for (int r = 0; r < PolarState::kSonarRings; ++r)
        {
            const int bIdx = juce::jlimit (0, nBars - 1, (r * nBars) / PolarState::kSonarRings);
            const float val = 0.5f * (polar.barValL[(size_t) bIdx] + polar.barValR[(size_t) bIdx]);
            if (val > 0.12f)
                polar.sonarGrid[(size_t) (s * PolarState::kSonarRings + r)] =
                    juce::jmax (polar.sonarGrid[(size_t) (s * PolarState::kSonarRings + r)], val);
        }
        if (s == curSlot) break;
        s = (s + 1) % PolarState::kSonarSlots;
    }
    polar.lastSonarSlot = curSlot;
}

void VisualStageModule::updateDeck (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;
    float rawL = 0.0f, rawR = 0.0f;
    if (frame.has (AnalyserHub::Kind::Loudness))
    {
        rawL = deckDbTo01 (frame.loudness.rmsL);
        rawR = deckDbTo01 (frame.loudness.rmsR);
    }
    const float atk = 1.0f - std::exp (-dt * 26.0f);
    const float rel = 1.0f - std::exp (-dt * 10.0f);
    deck.levelL += (rawL - deck.levelL) * (rawL > deck.levelL ? atk : rel);
    deck.levelR += (rawR - deck.levelR) * (rawR > deck.levelR ? atk : rel);
    deck.peakHoldL = juce::jmax (deck.levelL, juce::jmax (0.0f, deck.peakHoldL - dt * 0.35f));
    deck.peakHoldR = juce::jmax (deck.levelR, juce::jmax (0.0f, deck.peakHoldR - dt * 0.35f));

    hub.getSpectrumMagnitudesBlended (deck.specBands, 32, 32.0f, 16000.0f, false, y2k::fscale::Scale::log);
    float bSum = 0.0f, hSum = 0.0f;
    for (int i = 0; i < 32; ++i)
    {
        const float mag = (i < deck.specBands.size()) ? deck.specBands[i] : 0.0f;
        const float n = juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (juce::jmax (1e-6f, mag)) + (float) i * 0.35f + 66.0f) / 54.0f);
        deck.bandSmooth[(size_t) i] += (n - deck.bandSmooth[(size_t) i]) * (n > deck.bandSmooth[(size_t) i] ? atk : rel);
        if (i < 6) bSum += deck.bandSmooth[(size_t) i];
        if (i >= 20) hSum += deck.bandSmooth[(size_t) i];
    }
    deck.bassEnergy = bSum / 6.0f;
    deck.highEnergy = hSum / 12.0f;
    const float bDelta = deck.bassEnergy - deck.prevBass;
    deck.prevBass = deck.bassEnergy;
    if (bDelta > 0.10f && deck.bassEnergy > 0.35f)
        deck.kickImpulse = juce::jmin (1.0f, deck.kickImpulse + 0.75f);
    deck.kickImpulse *= std::exp (-dt * 9.0f);

    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int oscN = AnalyserHub::oscilloscopeBufferSize;
        for (int i = 0; i < 64; ++i)
        {
            const int idx = oscN - 512 + i * 8;
            const float s = 0.5f * (frame.oscL[(size_t) idx] + frame.oscR[(size_t) idx]);
            deck.tapeWave[(size_t) i] += (s - deck.tapeWave[(size_t) i]) * 0.55f;
        }
    }
    if (frame.has (AnalyserHub::Kind::MusicAnalysis) && frame.musicAnalysis.bpmValid && frame.musicAnalysis.bpm > 40.0f)
        deck.detectedBpm = frame.musicAnalysis.bpm;

    const float totalLvl = 0.5f * (deck.levelL + deck.levelR);
    deck.playingAudio = (totalLvl > 0.06f) || (deck.bassEnergy > 0.08f);

    float targetVel = 0.0f;
    if (deck.spinMode == 1)
        targetVel = (deck.carrier == 1) ? 4.2f : (deck.carrier == 2 ? 3.49f : 2.1f);
    else if (deck.spinMode == 2)
        targetVel = deck.playingAudio ? ((deck.detectedBpm / 60.0f) * y2k::lab::kPi * (deck.carrier == 1 ? 1.0f : 0.5f)) : 0.0f;
    else
    {
        const float baseRpm = (deck.carrier == 1) ? 3.8f : (deck.carrier == 2 ? 3.3f : 2.0f);
        targetVel = deck.playingAudio ? (baseRpm * (0.55f + totalLvl * 0.75f + deck.kickImpulse * 0.45f * deck.bassPulseAmt)) : 0.0f;
    }

    if (! deck.draggingScratch)
    {
        const float inertia = (targetVel > deck.spinVelocity) ? (1.0f - std::exp (-dt * 7.0f)) : (1.0f - std::exp (-dt * 2.8f));
        deck.spinVelocity += (targetVel - deck.spinVelocity) * inertia;
        deck.reelAngle = std::fmod (deck.reelAngle + deck.spinVelocity * dt, y2k::lab::kTwoPi * 16.0f);
        if (deck.reelAngle < 0.0f) deck.reelAngle += y2k::lab::kTwoPi * 16.0f;
    }

    const float transportStep = std::abs (deck.spinVelocity) * dt;
    if (transportStep > 0.0005f)
    {
        deck.counterValue = std::fmod (deck.counterValue + transportStep * 1.4f, 10000.0f);
        deck.tapeProgress += (float) deck.tapeDir * transportStep * 0.008f;
        if (deck.tapeProgress >= 0.88f)      { deck.tapeProgress = 0.88f; deck.tapeDir = -1; }
        else if (deck.tapeProgress <= 0.12f) { deck.tapeProgress = 0.12f; deck.tapeDir =  1; }
        deck.laserTrack = std::fmod (deck.laserTrack + transportStep * 0.015f, 1.0f);
    }
}

void VisualStageModule::updateBeat (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;
    if (beat.beatClock == 1)
    {
        beat.activeBpm = 120.0f;
        beat.bpmLocked = false;
    }
    else if (frame.has (AnalyserHub::Kind::MusicAnalysis) && frame.musicAnalysis.bpmValid
             && frame.musicAnalysis.bpm >= 50.0f && frame.musicAnalysis.bpm <= 220.0f)
    {
        beat.activeBpm += (frame.musicAnalysis.bpm - beat.activeBpm) * (1.0f - std::exp (-dt * 4.0f));
        beat.bpmLocked = true;
    }
    else
    {
        beat.bpmLocked = false;
    }

    const float barSeconds = (240.0f / juce::jmax (50.0f, beat.activeBpm)) * (beat.beatClock == 2 ? 2.0f : 1.0f);
    beat.barPhase01 = std::fmod (beat.barPhase01 + dt / barSeconds, 1.0f);
    const int stepIdx = juce::jlimit (0, BeatState::kRingSteps - 1, (int) (beat.barPhase01 * (float) BeatState::kRingSteps));
    beat.currentBeat = (stepIdx / 4) % 4;

    hub.getSpectrumMagnitudesBlendedLR (beat.specL, beat.specR, BeatState::kSpecN, 30.0f, 16000.0f, false, y2k::fscale::Scale::log);

    std::array<float, 4> bandFlux {}, bandSumL {}, bandSumR {}, bandMag {};
    for (int i = 0; i < BeatState::kSpecN; ++i)
    {
        const float l = (i < beat.specL.size()) ? beat.specL[i] : 0.0f;
        const float r = (i < beat.specR.size()) ? beat.specR[i] : 0.0f;
        const float m = std::log1p (120.0f * 0.5f * (l + r));
        const float posDiff = juce::jmax (0.0f, m - beat.prevSpec[(size_t) i]);
        beat.prevSpec[(size_t) i] = m;
        for (int b = 0; b < 4; ++b)
        {
            if (i >= kBeatBandLo[b] && i <= kBeatBandHi[b])
            {
                bandFlux[(size_t) b] += posDiff;
                bandSumL[(size_t) b] += l;
                bandSumR[(size_t) b] += r;
                bandMag[(size_t) b]  += m;
            }
        }
    }

    const float decMul    = 0.5f + beat.decaySpeed * 0.85f;
    const float ringDecay = std::exp (-dt * 0.32f * decMul);
    const float padDecay  = std::exp (-dt * 6.5f * decMul);
    const float ripDecay  = std::exp (-dt * 4.2f * decMul);

    for (int b = 0; b < 4; ++b)
    {
        for (int s = 0; s < BeatState::kRingSteps; ++s) beat.ringHits[(size_t) b][(size_t) s] *= ringDecay;
        for (int c = 0; c < 4; ++c)
        {
            beat.padGlow[(size_t) b][(size_t) c]   *= padDecay;
            beat.padRipple[(size_t) b][(size_t) c] *= ripDecay;
        }
    }

    for (int b = 0; b < 4; ++b)
    {
        const float width = (float) (kBeatBandHi[b] - kBeatBandLo[b] + 1);
        const float flux  = bandFlux[(size_t) b] / width;
        const float mag   = bandMag[(size_t) b] / width;

        beat.fluxAvg[(size_t) b]     += (flux - beat.fluxAvg[(size_t) b]) * (1.0f - std::exp (-dt * 4.5f));
        beat.bandCooldown[(size_t) b] = juce::jmax (0.0f, beat.bandCooldown[(size_t) b] - dt);
        beat.bandFlash[(size_t) b]   *= std::exp (-dt * 7.5f * decMul);
        beat.bandLevel[(size_t) b]   += (juce::jlimit (0.0f, 1.0f, mag * 0.28f) - beat.bandLevel[(size_t) b]) * (1.0f - std::exp (-dt * 16.0f));

        const float totLR = bandSumL[(size_t) b] + bandSumR[(size_t) b];
        if (totLR > 1e-5f)
            beat.bandPan[(size_t) b] = juce::jlimit (-1.0f, 1.0f, (bandSumR[(size_t) b] - bandSumL[(size_t) b]) / totLR);

        const float thresh = juce::jmax (0.055f, beat.fluxAvg[(size_t) b] * (1.65f / juce::jmax (0.35f, beat.sensitivity)));
        if (flux > thresh && beat.bandCooldown[(size_t) b] <= 0.0f)
        {
            const float strength = juce::jlimit (0.30f, 1.0f, (flux - thresh * 0.5f) * 2.2f * beat.sensitivity);
            beat.bandFlash[(size_t) b]    = juce::jmax (beat.bandFlash[(size_t) b], strength);
            beat.bandCooldown[(size_t) b] = (b == 0) ? 0.095f : (b == 3 ? 0.055f : 0.075f);
            beat.ringHits[(size_t) b][(size_t) stepIdx] = juce::jmax (beat.ringHits[(size_t) b][(size_t) stepIdx], strength);

            float panNorm = 0.5f + beat.bandPan[(size_t) b] * 0.9f;
            if (std::abs (beat.bandPan[(size_t) b]) < 0.08f)
                panNorm = ((float) (stepIdx % 4) + 0.5f) / 4.0f;
            const int col = juce::jlimit (0, 3, (int) std::floor (juce::jlimit (0.0f, 0.999f, panNorm) * 4.0f));
            beat.padGlow[(size_t) b][(size_t) col] = juce::jmax (beat.padGlow[(size_t) b][(size_t) col], strength);

            for (int db = -1; db <= 1; ++db)
                for (int dc = -1; dc <= 1; ++dc)
                    if ((db != 0 || dc != 0) && b + db >= 0 && b + db < 4 && col + dc >= 0 && col + dc < 4)
                        beat.padRipple[(size_t) (b + db)][(size_t) (col + dc)] =
                            juce::jmax (beat.padRipple[(size_t) (b + db)][(size_t) (col + dc)], strength * 0.45f);
        }
    }

    beat.rollAccum += dt * 42.0f;
    const int steps = juce::jmin (4, (int) std::floor (beat.rollAccum));
    beat.rollAccum -= (float) steps;
    for (int s = 0; s < steps; ++s)
    {
        const bool newQ = (stepIdx % 4 == 0) && (stepIdx != beat.lastBeatStep);
        if (newQ) beat.lastBeatStep = stepIdx;
        beat.rollBeatMark[(size_t) beat.rollWrite] = newQ ? (stepIdx == 0 ? 2 : 1) : 0;
        for (int b = 0; b < 4; ++b)
            beat.rollHist[(size_t) b][(size_t) beat.rollWrite] = juce::jmax (beat.bandFlash[(size_t) b], beat.bandLevel[(size_t) b] * 0.35f);
        beat.rollWrite = (beat.rollWrite + 1) % BeatState::kRollHistory;
    }
}

void VisualStageModule::updateGlyph (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;
    glyph.simTime += dt * glyph.speedScale;
    glyph.frameHash = fastHash (glyph.frameHash + 1u);

    hub.getSpectrumMagnitudesBlended (glyph.specBands, 64, 30.0f, 16000.0f, false, y2k::fscale::Scale::log);
    const float atk = 1.0f - std::exp (-dt * 28.0f);
    const float rel = 1.0f - std::exp (-dt * 11.0f);
    float bSum = 0.0f, mSum = 0.0f, hSum = 0.0f;

    for (int i = 0; i < 64; ++i)
    {
        const float mag = (i < glyph.specBands.size()) ? glyph.specBands[i] : 0.0f;
        const float db = 20.0f * std::log10 (juce::jmax (1e-6f, mag)) + ((float) i / 63.0f) * 11.0f;
        const float n = juce::jlimit (0.0f, 1.0f, (db + 66.0f) / 54.0f);
        glyph.bandSmooth[(size_t) i] += (n - glyph.bandSmooth[(size_t) i]) * (n > glyph.bandSmooth[(size_t) i] ? atk : rel);
        if (i < 12) bSum += glyph.bandSmooth[(size_t) i];
        else if (i < 42) mSum += glyph.bandSmooth[(size_t) i];
        else hSum += glyph.bandSmooth[(size_t) i];
    }
    glyph.bassEnergy = bSum / 12.0f;
    glyph.midEnergy  = mSum / 30.0f;
    glyph.highEnergy = hSum / 22.0f;

    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int oscN = AnalyserHub::oscilloscopeBufferSize;
        for (int i = 0; i < 64; ++i)
        {
            const int idx = oscN - 512 + i * 8;
            const float s = 0.5f * (frame.oscL[(size_t) idx] + frame.oscR[(size_t) idx]);
            glyph.waveSmooth[(size_t) i] += (s - glyph.waveSmooth[(size_t) i]) * 0.60f;
        }
    }

    const float bassDelta = glyph.bassEnergy - glyph.prevBass;
    glyph.prevBass = glyph.bassEnergy;
    if (bassDelta > 0.10f && glyph.bassEnergy > 0.36f && glyph.glitchAmount > 0.05f)
        glyph.glitchBurst = juce::jmin (1.0f, glyph.glitchBurst + 0.85f * glyph.glitchAmount);
    glyph.glitchBurst *= std::exp (-dt * 9.0f);

    for (auto& rip : glyph.ripples)
    {
        if (rip.alpha > 0.01f)
        {
            rip.radius += dt * 1.05f;
            rip.alpha  *= std::exp (-dt * 2.6f);
        }
    }

    const auto canvas = canvasBounds();
    const int pitch = juce::jlimit (7, 22, glyph.cellSizePx);
    glyph.ensureGridSize (juce::jlimit (6, 84, (canvas.getWidth() - 6) / pitch),
                          juce::jlimit (4, 56, (canvas.getHeight() - 6) / pitch));

    if (glyph.mode == 0)
    {
        const float flipSpeed = dt * (8.5f + glyph.speedScale * 5.5f);
        for (int r = 0; r < glyph.gridRows; ++r)
        {
            const float v = ((float) r + 0.5f) / (float) glyph.gridRows;
            for (int c = 0; c < glyph.gridCols; ++c)
            {
                const float u = ((float) c + 0.5f) / (float) glyph.gridCols;
                const float target = (glyph.evaluatePattern01 (u, v) >= 0.34f) ? 1.0f : 0.0f;
                float& cur = glyph.flipState[(size_t) (r * glyph.gridCols + c)];
                if (cur < target) cur = juce::jmin (target, cur + flipSpeed);
                else if (cur > target) cur = juce::jmax (target, cur - flipSpeed * 0.82f);
            }
        }
    }
    else if (glyph.mode == 1)
    {
        for (int c = 0; c < glyph.gridCols; ++c)
        {
            const int bIdx = juce::jlimit (0, 63, (c * 64) / juce::jmax (1, glyph.gridCols));
            const float e = glyph.bandSmooth[(size_t) bIdx];
            auto& st = glyph.rainCols[(size_t) c];
            st.energy += (e - st.energy) * (1.0f - std::exp (-dt * 12.0f));
            st.headRow += (2.2f + st.speed * 0.45f + st.energy * 18.0f) * glyph.speedScale * dt;
            if (st.headRow - st.length > (float) glyph.gridRows)
            {
                const uint32_t h = fastHash (glyph.frameHash ^ (uint32_t) (c * 19349663u));
                st.headRow = -(float) (h % 5u);
                st.speed   = 4.5f + (float) (h % 9u);
                st.length  = 4.0f + (float) ((h >> 6) % juce::jmax (4, glyph.gridRows / 2 + 2));
                st.seed    = (int) (h & 0xFFFFu);
            }
        }
    }
}

void VisualStageModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    switch (scene)
    {
        case Scene::polarRadar:  updatePolar (frame); break;
        case Scene::retroDeck:   updateDeck  (frame); break;
        case Scene::beatMatrix:  updateBeat  (frame); break;
        case Scene::glyphMatrix: updateGlyph (frame); break;
    }

    if (wantsGlSnapshot())
        buildGlSnapshot();

    // Retro Deck (counter) & Beat Matrix (BPM/beat) have dynamic overlay text
    const bool dynamicOverlay = (scene == Scene::retroDeck && deck.showCounter)
                                || (scene == Scene::beatMatrix && beat.showLabels && beat.style == 0);
    if (dynamicOverlay || ! requestGlFrameOnly())
        repaintFrameContent();
}

// ==========================================================
// Vertex Builders (All 4 Scenes, 100% Canvas-Clipped)
// ==========================================================
void VisualStageModule::buildPolarVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const float cx = clip.getCentreX(), cy = clip.getCentreY();
    const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);

    if (polar.mode == 0) // Orbital Ring
    {
        const float baseR = maxR * (0.42f + polar.bassPulse * 0.05f);
        const float barMaxLen = maxR * 0.52f;
        const auto reticleCol = PinkXP::ink.withAlpha (dark ? 0.22f : 0.16f);

        if (! chromaKey && polar.showReticle)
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
        for (const auto& sw : polar.shockwaves)
            if (sw.alpha > 0.02f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, baseR + sw.radius01 * (maxR - baseR), 1.6f,
                                                      polar.sampleColor (0.9f, sw.alpha * 0.55f), clip, 48);

        const float coreR = baseR * (0.34f + polar.bassEnergy * 0.36f + polar.bassPulse * 0.14f);
        y2k::lab::appendClippedDisc (v, cx, cy, coreR, polar.sampleColor (0.15f, 0.28f + polar.bassEnergy * 0.35f), clip, 32);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.8f, polar.sampleColor (0.85f, 0.90f), clip, 36);
        if (polar.glitchKick && polar.glitchTimer > 0.0f)
        {
            const float gs = (polar.glitchTimer / 0.14f) * 6.5f * std::sin (polar.phaseAngle * 23.0f);
            if (std::abs (gs) > 0.6f)
            {
                y2k::lab::appendClippedCircleOutline (v, cx + gs, cy, baseR, 1.4f, y2k::lab::primaryAccent().withAlpha (0.50f), clip, 48);
                y2k::lab::appendClippedCircleOutline (v, cx - gs, cy, baseR, 1.4f, y2k::lab::secondaryAccent().withAlpha (0.50f), clip, 48);
            }
        }

        const float wArc = juce::jlimit (0.08f, 1.0f, polar.stereoWidth) * y2k::lab::kPi * 0.85f;
        y2k::lab::appendClippedRingArc (v, cx, cy, baseR * 0.78f, baseR * 0.86f,
                                        -y2k::lab::kPi * 0.5f - wArc, -y2k::lab::kPi * 0.5f + wArc,
                                        24, polar.sampleColor (0.65f, 0.55f), polar.sampleColor (0.95f, 0.80f), clip);

        const int nBars = kPolarBarChoices[juce::jlimit (0, 3, polar.barCountIdx)];
        const int totalSlots = (polar.mirrorMode == 1) ? nBars : (nBars * 2);
        const float slotStep = y2k::lab::kTwoPi / (float) totalSlots;
        const float halfArc  = slotStep * 0.36f;

        for (int s = 0; s < totalSlots; ++s)
        {
            float val = 0.0f, pk = 0.0f, colorU = 0.0f;
            if (polar.mirrorMode == 1)
            {
                val = 0.5f * (polar.barValL[(size_t) s] + polar.barValR[(size_t) s]);
                pk  = 0.5f * (polar.peakValL[(size_t) s] + polar.peakValR[(size_t) s]);
                colorU = (float) s / (float) juce::jmax (1, nBars - 1);
            }
            else if (polar.mirrorMode == 0)
            {
                const int idx = (s < nBars) ? s : (totalSlots - 1 - s);
                val = 0.5f * (polar.barValL[(size_t) idx] + polar.barValR[(size_t) idx]);
                pk  = 0.5f * (polar.peakValL[(size_t) idx] + polar.peakValR[(size_t) idx]);
                colorU = (float) idx / (float) juce::jmax (1, nBars - 1);
            }
            else
            {
                const bool rightHalf = (s < nBars);
                const int idx = rightHalf ? s : (totalSlots - 1 - s);
                val = rightHalf ? polar.barValR[(size_t) idx] : polar.barValL[(size_t) idx];
                pk  = rightHalf ? polar.peakValR[(size_t) idx] : polar.peakValL[(size_t) idx];
                colorU = rightHalf ? (0.55f + 0.45f * ((float) idx / (float) juce::jmax (1, nBars - 1)))
                                   : (0.45f * (1.0f - (float) idx / (float) juce::jmax (1, nBars - 1)));
            }
            const float a = -y2k::lab::kPi * 0.5f + ((float) s + 0.5f) * slotStep + (polar.mirrorMode == 1 ? polar.phaseAngle : 0.0f);
            const auto cIn  = polar.sampleColor (colorU, 0.55f + 0.45f * val);
            const auto cOut = PinkXP::Craft::adaptiveNeonCore (polar.sampleColor (colorU, 0.96f), 0.35f * val);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, baseR + 2.0f + val * barMaxLen, a - halfArc, a + halfArc, 2, cIn, cOut, clip);
            if (val > 0.15f)
                y2k::lab::appendClippedRingArc (v, cx, cy, juce::jmax (coreR + 2.0f, baseR - 2.0f - val * baseR * 0.26f), baseR - 1.5f,
                                                a - halfArc * 0.8f, a + halfArc * 0.8f, 1, cIn.withMultipliedAlpha (0.25f), cIn.withMultipliedAlpha (0.65f), clip);
            if (pk > 0.06f)
            {
                const float rPk = baseR + 3.5f + pk * barMaxLen;
                y2k::lab::appendClippedRingArc (v, cx, cy, rPk, rPk + 2.4f, a - halfArc * 0.9f, a + halfArc * 0.9f, 1, cOut, cOut, clip);
            }
        }
    }
    else if (polar.mode == 1) // Sonic Sonar
    {
        const float innerR = maxR * 0.12f;
        const auto gridCol = (dark ? polar.sampleColor (0.68f, 1.0f) : PinkXP::ink).withAlpha (dark ? 0.26f : 0.20f);
        if (! chromaKey && polar.showReticle)
        {
            for (int k = 1; k <= 4; ++k)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * ((float) k / 4.0f), k == 4 ? 1.5f : 0.9f, gridCol, clip, 60);
            y2k::lab::appendClippedLine (v, cx - maxR, cy, cx + maxR, cy, 0.55f, gridCol, clip);
            y2k::lab::appendClippedLine (v, cx, cy - maxR, cx, cy + maxR, 0.55f, gridCol, clip);
        }
        const float slotStep = y2k::lab::kTwoPi / (float) PolarState::kSonarSlots;
        const float ringStep = (maxR - innerR) / (float) PolarState::kSonarRings;
        for (int s = 0; s < PolarState::kSonarSlots; ++s)
        {
            const float a = -y2k::lab::kPi * 0.5f + (float) s * slotStep;
            for (int r = 0; r < PolarState::kSonarRings; ++r)
            {
                const float val = polar.sonarGrid[(size_t) (s * PolarState::kSonarRings + r)];
                if (val < 0.05f) continue;
                const float r0 = innerR + (float) r * ringStep + 1.0f;
                const auto col = polar.sampleColor ((float) r / (float) (PolarState::kSonarRings - 1), juce::jlimit (0.0f, 1.0f, val * 0.92f));
                y2k::lab::appendClippedRingArc (v, cx, cy, r0, r0 + ringStep - 1.5f, a, a + slotStep * 0.92f, 1, col, col, clip);
            }
        }
        const float sweepA = -y2k::lab::kPi * 0.5f + polar.sonarAngle;
        for (int i = 0; i < 14; ++i)
        {
            const float t0 = (float) i / 14.0f, t1 = (float) (i + 1) / 14.0f;
            const auto c = polar.sampleColor (0.85f, t1 * t1 * 0.34f);
            y2k::lab::appendClippedRingArc (v, cx, cy, innerR * 0.3f, maxR,
                                            sweepA - 0.88f * (1.0f - t0), sweepA - 0.88f * (1.0f - t1),
                                            1, c.withMultipliedAlpha (0.4f), c, clip);
        }
        const auto needleCol = PinkXP::Craft::adaptiveNeonCore (polar.sampleColor (0.95f, 1.0f), 0.55f);
        if (polar.glitchKick && polar.glitchTimer > 0.0f)
        {
            const float gAmt = polar.glitchTimer / 0.14f;
            const float gs = gAmt * 0.085f * std::sin (polar.phaseAngle * 23.0f);
            y2k::lab::appendClippedLine (v, cx, cy, cx + std::cos (sweepA + gs) * maxR, cy + std::sin (sweepA + gs) * maxR,
                                         1.2f, y2k::lab::primaryAccent().withAlpha (0.55f * gAmt), clip);
            y2k::lab::appendClippedLine (v, cx, cy, cx + std::cos (sweepA - gs) * maxR, cy + std::sin (sweepA - gs) * maxR,
                                         1.2f, y2k::lab::secondaryAccent().withAlpha (0.55f * gAmt), clip);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * (0.25f + (1.0f - gAmt) * 0.72f), 1.4f,
                                                  needleCol.withAlpha (0.50f * gAmt), clip, 48);
        }
        y2k::lab::appendSkinLine (v, cx, cy, cx + std::cos (sweepA) * maxR, cy + std::sin (sweepA) * maxR, 1.6f, needleCol, clip, true);
        y2k::lab::appendClippedDisc (v, cx, cy, 4.0f + polar.bassPulse * 2.5f, needleCol, clip, 14);
    }
    else if (polar.mode == 2) // 3D/4D Wireframe Core
    {
        const float scale = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.36f)
                            * (0.90f + polar.bassEnergy * 0.24f + polar.bassPulse * 0.14f);
        if (! chromaKey && polar.showReticle)
        {
            const auto gCol = PinkXP::ink.withAlpha (dark ? 0.18f : 0.14f);
            const float rr = juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f;
            y2k::lab::appendClippedCircleOutline (v, cx, cy, rr, 1.0f, gCol, clip, 48);
        }
        for (const auto& sw : polar.shockwaves)
            if (sw.alpha > 0.02f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, scale * (0.65f + sw.radius01 * 0.85f), 1.4f,
                                                      polar.sampleColor (0.85f, sw.alpha * 0.45f), clip, 36);

        std::vector<Vec3> verts3;
        std::vector<std::pair<int, int>> edges;
        std::vector<std::array<int, 3>> faces;
        const int nBars = kPolarBarChoices[juce::jlimit (0, 3, polar.barCountIdx)];
        auto bandAt = [&] (int idx) noexcept -> float
        {
            const int b = ((idx % nBars) + nBars) % nBars;
            return 0.5f * (polar.barValL[(size_t) b] + polar.barValR[(size_t) b]);
        };

        if (polar.wireShape == 0)
        {
            const float phi = (1.0f + std::sqrt (5.0f)) * 0.5f;
            const float inv = 1.0f / std::sqrt (1.0f + phi * phi);
            const Vec3 raw[12] = { {-1,phi,0},{1,phi,0},{-1,-phi,0},{1,-phi,0},{0,-1,phi},{0,1,phi},{0,-1,-phi},{0,1,-phi},{phi,0,-1},{phi,0,1},{-phi,0,-1},{-phi,0,1} };
            for (int i = 0; i < 12; ++i)
            {
                const float sp = 1.0f + bandAt (i * 4) * 0.58f;
                verts3.push_back ({ raw[i].x * inv * sp, raw[i].y * inv * sp, raw[i].z * inv * sp });
            }
            static constexpr int kFaces[20][3] = {
                {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},{1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
                {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},{4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1}
            };
            for (const auto& f : kFaces)
            {
                faces.push_back ({ f[0], f[1], f[2] });
                auto addE = [&] (int a, int b) { if (a > b) std::swap (a, b); for (const auto& e : edges) if (e.first == a && e.second == b) return; edges.push_back ({ a, b }); };
                addE (f[0], f[1]); addE (f[1], f[2]); addE (f[2], f[0]);
            }
        }
        else if (polar.wireShape == 1)
        {
            const float cw = std::cos (polar.rotW), sw = std::sin (polar.rotW);
            const float cw2 = std::cos (polar.rotW * 0.63f), sw2 = std::sin (polar.rotW * 0.63f);
            for (int i = 0; i < 16; ++i)
            {
                Vec4 p { (i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f, (i & 8) ? 1.f : -1.f };
                float nx = p.x * cw - p.w * sw, nw = p.x * sw + p.w * cw; p.x = nx; p.w = nw;
                float ny = p.y * cw2 - p.w * sw2, nw2 = p.y * sw2 + p.w * cw2; p.y = ny; p.w = nw2;
                const float proj4 = (1.55f / juce::jmax (0.6f, 2.65f - p.w * 0.72f)) * (1.0f + bandAt (i * 3) * 0.30f);
                verts3.push_back ({ p.x * proj4 * 0.65f, p.y * proj4 * 0.65f, p.z * proj4 * 0.65f });
            }
            for (int i = 0; i < 16; ++i)
                for (int bit = 0; bit < 4; ++bit)
                    if ((i & (1 << bit)) == 0) edges.push_back ({ i, i | (1 << bit) });
        }
        else if (polar.wireShape == 2)
        {
            constexpr int kU = 14, kV = 9;
            for (int iu = 0; iu < kU; ++iu)
            {
                const float u = (float) iu * (y2k::lab::kTwoPi / (float) kU);
                const float rM = 0.24f + bandAt (iu * 4) * 0.26f;
                for (int iv = 0; iv < kV; ++iv)
                {
                    const float tv = (float) iv * (y2k::lab::kTwoPi / (float) kV);
                    const float rr = 0.72f + rM * std::cos (tv);
                    verts3.push_back ({ rr * std::cos (u), rr * std::sin (u), rM * std::sin (tv) });
                }
            }
            for (int iu = 0; iu < kU; ++iu)
                for (int iv = 0; iv < kV; ++iv)
                {
                    edges.push_back ({ iu * kV + iv, ((iu + 1) % kU) * kV + iv });
                    edges.push_back ({ iu * kV + iv, iu * kV + ((iv + 1) % kV) });
                }
        }
        else
        {
            const Vec3 baseOct[6] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
            for (int i = 0; i < 6; ++i) { const float s = 1.0f + bandAt (i * 8) * 0.45f; verts3.push_back ({ baseOct[i].x * s, baseOct[i].y * s, baseOct[i].z * s }); }
            for (int i = 0; i < 6; ++i) { const auto in = rotate3D (baseOct[i], -polar.rotX * 2.f, -polar.rotY * 2.f, polar.rotZ * 1.5f); const float s = 0.50f + polar.highEnergy * 0.30f; verts3.push_back ({ in.x * s, in.y * s, in.z * s }); }
            static constexpr int kOE[12][2] = { {0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{1,4},{1,5},{2,4},{4,3},{3,5},{5,2} };
            for (const auto& e : kOE) { edges.push_back ({ e[0], e[1] }); edges.push_back ({ e[0] + 6, e[1] + 6 }); }
            static constexpr int kOF[8][3] = { {0,2,4},{0,4,3},{0,3,5},{0,5,2},{1,4,2},{1,3,4},{1,5,3},{1,2,5} };
            for (const auto& f : kOF) faces.push_back ({ f[0], f[1], f[2] });
        }

        struct ProjV { float x, y, z, d01; };
        std::vector<ProjV> proj;
        proj.reserve (verts3.size());
        for (const auto& p : verts3)
        {
            const auto r = rotate3D (p, polar.rotX, polar.rotY, polar.rotZ);
            const float persp = 3.2f / juce::jmax (0.8f, 3.2f - r.z);
            proj.push_back ({ cx + r.x * scale * persp, cy + r.y * scale * persp, r.z, juce::jlimit (0.0f, 1.0f, (r.z + 1.4f) / 2.8f) });
        }
        if (! faces.empty())
        {
            std::vector<std::pair<float, int>> order;
            for (int i = 0; i < (int) faces.size(); ++i)
                order.push_back ({ (proj[(size_t) faces[(size_t) i][0]].z + proj[(size_t) faces[(size_t) i][1]].z + proj[(size_t) faces[(size_t) i][2]].z) / 3.0f, i });
            std::sort (order.begin(), order.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& it : order)
            {
                const auto& f = faces[(size_t) it.second];
                const float d01 = juce::jlimit (0.0f, 1.0f, (it.first + 1.2f) / 2.4f);
                const auto fc = polar.sampleColor (d01, 0.08f + d01 * 0.14f);
                y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (proj[(size_t) f[0]].x, proj[(size_t) f[0]].y, fc),
                                            y2k::lab::makeColorVert (proj[(size_t) f[1]].x, proj[(size_t) f[1]].y, fc),
                                            y2k::lab::makeColorVert (proj[(size_t) f[2]].x, proj[(size_t) f[2]].y, fc), clip);
            }
        }
        const float gs = (polar.glitchKick && polar.glitchTimer > 0.0f) ? (polar.glitchTimer / 0.14f) * 8.0f * std::sin (polar.phaseAngle * 23.0f) : 0.0f;
        if (std::abs (gs) > 0.8f)
        {
            const auto gA = y2k::lab::primaryAccent().withAlpha (0.45f), gB = y2k::lab::secondaryAccent().withAlpha (0.45f);
            for (const auto& e : edges)
            {
                y2k::lab::appendClippedLine (v, proj[(size_t) e.first].x + gs, proj[(size_t) e.first].y, proj[(size_t) e.second].x + gs, proj[(size_t) e.second].y, 0.9f, gA, clip);
                y2k::lab::appendClippedLine (v, proj[(size_t) e.first].x - gs, proj[(size_t) e.first].y, proj[(size_t) e.second].x - gs, proj[(size_t) e.second].y, 0.9f, gB, clip);
            }
        }
        for (const auto& e : edges)
        {
            const auto& a = proj[(size_t) e.first]; const auto& b = proj[(size_t) e.second];
            const float d = 0.5f * (a.d01 + b.d01);
            y2k::lab::appendSkinLine (v, a.x, a.y, b.x, b.y, 0.75f + d * 1.15f, polar.sampleColor (d, 0.35f + d * 0.65f), clip, d > 0.45f);
        }
        for (const auto& p : proj)
            if (p.d01 > 0.25f)
                y2k::lab::appendClippedDisc (v, p.x, p.y, 1.6f + p.d01 * 2.6f, PinkXP::Craft::adaptiveNeonCore (polar.sampleColor (p.d01, 0.95f), 0.45f), clip, 8);
    }
    else // Polar Wave
    {
        const float baseR = maxR * 0.56f;
        if (! chromaKey && polar.showReticle)
        {
            const auto gCol = PinkXP::ink.withAlpha (dark ? 0.20f : 0.15f);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, baseR, 1.0f, gCol, clip, 60);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR,  1.0f, gCol.withMultipliedAlpha (0.7f), clip, 60);
        }
        std::array<juce::Point<float>, 128> ptsL {}, ptsR {};
        for (int i = 0; i < 128; ++i)
        {
            const float t = (float) i / 128.0f;
            const float a = -y2k::lab::kPi * 0.5f + t * y2k::lab::kTwoPi + polar.phaseAngle * 0.5f;
            const float seam = std::sin (t * y2k::lab::kPi);
            const float rL = juce::jlimit (maxR * 0.14f, maxR * 0.98f, baseR + polar.waveSamples[(size_t) i] * (0.25f + 0.75f * seam) * maxR * 0.42f);
            const float rR = juce::jlimit (maxR * 0.14f, maxR * 0.98f, baseR * 0.76f + polar.waveSamplesR[(size_t) i] * (0.25f + 0.75f * seam) * maxR * 0.34f);
            ptsL[(size_t) i] = { cx + std::cos (a) * rL, cy + std::sin (a) * rL };
            ptsR[(size_t) i] = { cx + std::cos (a) * rR, cy + std::sin (a) * rR };
        }
        for (int i = 0; i < 128; ++i)
        {
            const int j = (i + 1) % 128;
            const float u = (float) i / 128.0f;
            const auto cL = polar.sampleColor (u, 0.22f), cR = polar.sampleColor (1.0f - u, 0.14f);
            y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (ptsL[(size_t) i].x, ptsL[(size_t) i].y, cL),
                                        y2k::lab::makeColorVert (ptsL[(size_t) j].x, ptsL[(size_t) j].y, cL),
                                        y2k::lab::makeColorVert (ptsR[(size_t) j].x, ptsR[(size_t) j].y, cR), clip);
            y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (ptsL[(size_t) i].x, ptsL[(size_t) i].y, cL),
                                        y2k::lab::makeColorVert (ptsR[(size_t) j].x, ptsR[(size_t) j].y, cR),
                                        y2k::lab::makeColorVert (ptsR[(size_t) i].x, ptsR[(size_t) i].y, cR), clip);
            y2k::lab::appendSkinLine (v, ptsR[(size_t) i].x, ptsR[(size_t) i].y, ptsR[(size_t) j].x, ptsR[(size_t) j].y, 1.0f, polar.sampleColor (0.25f + 0.5f * u, 0.72f), clip, false);
            y2k::lab::appendSkinLine (v, ptsL[(size_t) i].x, ptsL[(size_t) i].y, ptsL[(size_t) j].x, ptsL[(size_t) j].y, 1.55f, PinkXP::Craft::adaptiveNeonCore (polar.sampleColor (u, 0.96f), 0.35f), clip, true);
        }
        if (polar.glitchKick && polar.glitchTimer > 0.0f)
        {
            const float gs = (polar.glitchTimer / 0.14f) * 6.5f * std::sin (polar.phaseAngle * 23.0f);
            if (std::abs (gs) > 0.6f)
            {
                const auto gA = y2k::lab::primaryAccent().withAlpha (0.45f);
                const auto gB = y2k::lab::secondaryAccent().withAlpha (0.45f);
                for (int i = 0; i < 128; i += 2)
                {
                    const int j = (i + 2) % 128;
                    y2k::lab::appendClippedLine (v, ptsL[(size_t) i].x + gs, ptsL[(size_t) i].y, ptsL[(size_t) j].x + gs, ptsL[(size_t) j].y, 0.9f, gA, clip);
                    y2k::lab::appendClippedLine (v, ptsL[(size_t) i].x - gs, ptsL[(size_t) i].y, ptsL[(size_t) j].x - gs, ptsL[(size_t) j].y, 0.9f, gB, clip);
                }
            }
        }
        y2k::lab::appendClippedDisc (v, cx, cy, maxR * (0.10f + polar.bassEnergy * 0.14f), polar.sampleColor (0.85f, 0.78f), clip, 24);
    }
}

void VisualStageModule::buildDeckVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const auto accentA = y2k::lab::primaryAccent();
    const auto accentB = y2k::lab::secondaryAccent();

    if (deck.carrier == 0) // Cassette
    {
        const float availW = clip.getWidth() - 16.0f, availH = clip.getHeight() - 16.0f;
        if (availW < 60.0f || availH < 40.0f) return;
        float shellW = availW, shellH = shellW / 1.58f;
        if (shellH > availH) { shellH = availH; shellW = shellH * 1.58f; }
        const float kickShake = deck.kickImpulse * deck.bassPulseAmt * 2.2f;
        const auto shell = juce::Rectangle<float> (clip.getCentreX() - shellW * 0.5f, clip.getCentreY() - shellH * 0.5f - kickShake * 0.5f, shellW, shellH);

        juce::Colour shellFill, shellBorder, labelBg, colA, colB, windowBg, tapePackCol, hubCol;
        if (deck.colorMode == 1)
        {
            shellFill = juce::Colour (0xFF23252Eu).withAlpha (chromaKey ? 0.82f : 0.94f);
            shellBorder = juce::Colour (0xFF8C92A4u); labelBg = juce::Colour (0xFFF4EFE4u);
            colA = juce::Colour (0xFFFF4D2Au); colB = juce::Colour (0xFFFFB800u);
            windowBg = juce::Colour (0xFF101218u); tapePackCol = juce::Colour (0xFF3A231Au); hubCol = juce::Colour (0xFFEDEBE6u);
        }
        else if (deck.colorMode == 2)
        {
            shellFill = juce::Colour (0xFF0E0B1Eu).withAlpha (chromaKey ? 0.78f : 0.92f);
            shellBorder = accentA; labelBg = juce::Colour (0xFF1A1432u);
            colA = accentA; colB = accentB; windowBg = juce::Colour (0xFF070512u);
            tapePackCol = accentA.withMultipliedBrightness (0.35f); hubCol = accentB;
        }
        else
        {
            shellFill = (dark ? PinkXP::face.darker (0.25f) : PinkXP::face).withAlpha (chromaKey ? 0.84f : 0.96f);
            shellBorder = PinkXP::ink.withAlpha (0.85f); labelBg = PinkXP::content;
            colA = accentA; colB = accentB;
            windowBg = dark ? juce::Colour (0xFF0D0A12u) : PinkXP::dark.withMultipliedBrightness (0.45f);
            tapePackCol = dark ? accentA.withMultipliedBrightness (0.28f) : juce::Colour (0xFF3D1E2Cu);
            hubCol = PinkXP::hl;
        }

        if (! chromaKey) y2k::lab::appendClippedQuad (v, shell.translated (4.0f, 4.0f), clip, juce::Colours::black.withAlpha (dark ? 0.42f : 0.22f));
        y2k::lab::appendClippedQuad (v, shell, clip, shellFill);
        y2k::lab::appendClippedBorder (v, shell, 2.0f, shellBorder, clip);

        const float scOff = juce::jmax (6.0f, shellH * 0.055f), scR = juce::jmax (2.2f, shellH * 0.022f);
        const float scXs[4] = { shell.getX() + scOff, shell.getRight() - scOff, shell.getX() + scOff, shell.getRight() - scOff };
        const float scYs[4] = { shell.getY() + scOff, shell.getY() + scOff, shell.getBottom() - scOff, shell.getBottom() - scOff };
        for (int i = 0; i < 4; ++i) y2k::lab::appendClippedDisc (v, scXs[i], scYs[i], scR, shellBorder.withAlpha (0.65f), clip, 8);

        const auto labelR = juce::Rectangle<float> (shell.getX() + shellW * 0.07f, shell.getY() + shellH * 0.08f, shellW * 0.86f, shellH * 0.64f);
        y2k::lab::appendClippedQuad (v, labelR, clip, labelBg);
        y2k::lab::appendClippedBorder (v, labelR, 1.5f, shellBorder.withAlpha (0.75f), clip);
        const float stH = juce::jmax (4.0f, labelR.getHeight() * 0.09f);
        y2k::lab::appendClippedQuad (v, { labelR.getX() + 2.f, labelR.getY() + labelR.getHeight() * 0.22f, labelR.getWidth() - 4.f, stH }, clip, colA);
        y2k::lab::appendClippedQuad (v, { labelR.getX() + 2.f, labelR.getY() + labelR.getHeight() * 0.22f + stH + 2.f, labelR.getWidth() - 4.f, stH * 0.55f }, clip, colB);

        const auto winR = juce::Rectangle<float> (shell.getX() + shellW * 0.16f, labelR.getY() + labelR.getHeight() * 0.42f, shellW * 0.68f, labelR.getHeight() * 0.48f);
        y2k::lab::appendClippedQuad (v, winR, clip, windowBg);
        y2k::lab::appendClippedBorder (v, winR, 2.0f, shellBorder, clip);

        const float hubR = juce::jmax (7.0f, winR.getHeight() * 0.27f), maxPack = winR.getHeight() * 0.58f;
        const auto winIn = winR.reduced (2.0f).getIntersection (clip);
        appendSprocketReel (v, winR.getX() + winR.getWidth() * 0.25f, winR.getCentreY(), hubR + (maxPack - hubR) * (1.0f - deck.tapeProgress * 0.85f), hubR, deck.reelAngle, tapePackCol, hubCol, windowBg, colA, winIn);
        appendSprocketReel (v, winR.getX() + winR.getWidth() * 0.75f, winR.getCentreY(), hubR + (maxPack - hubR) * (0.15f + deck.tapeProgress * 0.85f), hubR, deck.reelAngle * 1.03f, tapePackCol, hubCol, windowBg, colB, winIn);

        const auto midWin = juce::Rectangle<float> (winR.getCentreX() - winR.getWidth() * 0.17f, winR.getY() + 4.f, winR.getWidth() * 0.34f, winR.getHeight() - 8.f);
        y2k::lab::appendClippedQuad (v, midWin, clip, windowBg.withAlpha (0.85f));
        y2k::lab::appendClippedBorder (v, midWin, 1.0f, shellBorder.withAlpha (0.5f), clip);
        const float segW = (midWin.getWidth() - 6.0f - 10.5f) / 8.0f, barH = (midWin.getHeight() - 9.0f) * 0.5f;
        if (segW >= 1.5f && barH >= 2.0f)
        {
            for (int s = 0; s < 8; ++s)
            {
                const float th = (float) (s + 1) / 8.0f, x = midWin.getX() + 3.0f + (float) s * (segW + 1.5f);
                const auto sc = (s >= 6) ? PinkXP::danger : (s >= 4 ? PinkXP::warn : colA);
                y2k::lab::appendClippedQuad (v, { x, midWin.getY() + 3.0f, segW, barH }, clip, deck.levelL >= th * 0.92f ? sc : sc.withAlpha (0.14f));
                y2k::lab::appendClippedQuad (v, { x, midWin.getY() + 6.0f + barH, segW, barH }, clip, deck.levelR >= th * 0.92f ? sc : sc.withAlpha (0.14f));
            }
        }

        const auto bayR = juce::Rectangle<float> (shell.getX() + shellW * 0.14f, shell.getBottom() - shellH * 0.22f, shellW * 0.72f, shellH * 0.20f);
        y2k::lab::appendClippedQuad (v, bayR, clip, windowBg.interpolatedWith (shellFill, 0.35f));
        y2k::lab::appendClippedBorder (v, bayR, 1.5f, shellBorder, clip);
        const float rRol = juce::jmax (3.0f, bayR.getHeight() * 0.24f);
        y2k::lab::appendClippedDisc (v, bayR.getX() + rRol * 2.4f, bayR.getCentreY(), rRol, shellBorder, clip, 12);
        y2k::lab::appendClippedDisc (v, bayR.getRight() - rRol * 2.4f, bayR.getCentreY(), rRol, shellBorder, clip, 12);

        if (deck.showWaveform)
        {
            const float wx0 = bayR.getX() + rRol * 3.8f, wx1 = bayR.getRight() - rRol * 3.8f;
            if (wx1 - wx0 > 16.0f)
            {
                const auto wClip = bayR.reduced (2.0f).getIntersection (clip);
                for (int i = 0; i < 63; ++i)
                {
                    const float x0 = wx0 + ((float) i / 63.0f) * (wx1 - wx0), x1 = wx0 + ((float) (i + 1) / 63.0f) * (wx1 - wx0);
                    const float y0 = bayR.getCentreY() - juce::jlimit (-1.f, 1.f, deck.tapeWave[(size_t) i] * 1.6f) * bayR.getHeight() * 0.42f;
                    const float y1 = bayR.getCentreY() - juce::jlimit (-1.f, 1.f, deck.tapeWave[(size_t) (i + 1)] * 1.6f) * bayR.getHeight() * 0.42f;
                    y2k::lab::appendSkinLine (v, x0, y0, x1, y1, 1.25f, colA, wClip, true);
                }
            }
        }
        const float ledR = juce::jmax (2.5f, shellH * 0.026f);
        y2k::lab::appendClippedDisc (v, shell.getX() + shellW * 0.08f, bayR.getCentreY(), ledR, deck.playingAudio ? PinkXP::ok : PinkXP::ok.withAlpha (0.22f), clip, 10);
        y2k::lab::appendClippedDisc (v, shell.getRight() - shellW * 0.08f, bayR.getCentreY(), ledR, (deck.peakHoldL > 0.88f || deck.peakHoldR > 0.88f) ? PinkXP::danger : PinkXP::danger.withAlpha (0.20f), clip, 10);
    }
    else if (deck.carrier == 1) // CD / MiniDisc
    {
        const float cx = clip.getCentreX(), cy = clip.getCentreY();
        const float discR = juce::jmax (28.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f) * (1.0f + deck.kickImpulse * deck.bassPulseAmt * 0.035f);
        const float clampR = discR * 0.30f, holeR = discR * 0.13f;
        const auto discBase = (deck.colorMode == 2) ? juce::Colour (0xFF141226u) : (dark ? juce::Colour (0xFFC8D0DEu) : juce::Colour (0xFFDCE2ECu));
        if (! chromaKey) y2k::lab::appendClippedDisc (v, cx + 3.f, cy + 3.f, discR, juce::Colours::black.withAlpha (0.24f), clip, 48);
        y2k::lab::appendClippedRingArc (v, cx, cy, holeR, discR, 0.f, y2k::lab::kTwoPi, 64, discBase.withAlpha (0.94f), discBase.darker (0.14f).withAlpha (0.94f), clip);

        for (int i = 0; i < 12; ++i)
        {
            const float a0 = deck.reelAngle + (float) i * (y2k::lab::kTwoPi / 12.0f);
            const auto wCol = (deck.colorMode == 1) ? y2k::lab::pitchClassColour (i, 0.24f + 0.18f * deck.bandSmooth[(size_t) ((i * 2) % 32)])
                                                    : ((i % 2 == 0) ? accentA : accentB).withAlpha (0.18f + 0.22f * deck.bandSmooth[(size_t) ((i * 2) % 32)]);
            y2k::lab::appendClippedRingArc (v, cx, cy, clampR + 2.f, discR - 3.f, a0, a0 + 0.30f, 3, wCol.withMultipliedAlpha (0.4f), wCol, clip);
        }
        for (int i = 0; i < 16; ++i)
        {
            const float e = deck.bandSmooth[(size_t) (i * 2)];
            if (e <= 0.14f) continue;
            const float r = clampR + 5.f + ((float) i / 15.f) * (discR - clampR - 10.f);
            const float a0 = deck.reelAngle * (1.f + (float) (i % 3) * 0.15f) + (float) i * 0.7f;
            const auto tc = (deck.colorMode == 1) ? y2k::lab::pitchClassColour (i % 12, 0.50f + 0.45f * e)
                                                  : PinkXP::Craft::interpolateVivid (accentA, accentB, (float) i / 15.f).withAlpha (0.45f + 0.50f * e);
            y2k::lab::appendClippedRingArc (v, cx, cy, r - 1.1f, r + 1.1f, a0, a0 + 0.45f + e * 3.8f, 10, tc, tc, clip);
        }
        y2k::lab::appendClippedCircleOutline (v, cx, cy, discR, 2.0f, PinkXP::ink.withAlpha (0.75f), clip, 64);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, clampR, 1.5f, accentA.withAlpha (0.85f), clip, 40);
        for (int n = 0; n < 4; ++n)
        {
            const float a = deck.reelAngle + (float) n * (y2k::lab::kPi * 0.5f);
            y2k::lab::appendClippedRingArc (v, cx, cy, holeR + 1.5f, clampR * 0.72f, a - 0.12f, a + 0.12f, 1, PinkXP::ink.withAlpha (0.65f), PinkXP::ink.withAlpha (0.65f), clip);
        }
        if (! chromaKey) y2k::lab::appendClippedDisc (v, cx, cy, holeR, PinkXP::content, clip, 24);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, holeR, 1.8f, PinkXP::ink.withAlpha (0.85f), clip, 24);

        const float laserR = clampR + 6.f + deck.laserTrack * (discR - clampR - 14.f);
        const float lx = cx + std::cos (0.58f) * laserR, ly = cy + std::sin (0.58f) * laserR;
        y2k::lab::appendClippedLine (v, lx, ly, cx + std::cos (0.58f) * (discR + 10.f), cy + std::sin (0.58f) * (discR + 10.f), 2.4f, PinkXP::ink.withAlpha (0.75f), clip);
        const auto lCol = (deck.colorMode == 1) ? juce::Colour (0xFFFF2244u) : accentA;
        y2k::lab::appendClippedDisc (v, lx, ly, 4.5f + deck.highEnergy * 3.5f, lCol.withAlpha (0.35f), clip, 12);
        y2k::lab::appendClippedDisc (v, lx, ly, 2.4f, PinkXP::Craft::adaptiveNeonCore (lCol, 0.7f), clip, 10);
    }
    else // Vinyl
    {
        const float cx = clip.getCentreX() - clip.getWidth() * 0.06f, cy = clip.getCentreY();
        const float platterR = juce::jmax (28.0f, juce::jmin (clip.getWidth() * 0.42f, clip.getHeight() * 0.45f));
        const float vinylR = platterR * 0.91f, labelR = vinylR * (0.34f + deck.kickImpulse * deck.bassPulseAmt * 0.03f);
        y2k::lab::appendClippedDisc (v, cx, cy, platterR, juce::Colour (0xFF282C36u).withAlpha (chromaKey ? 0.85f : 0.98f), clip, 56);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, platterR, 1.8f, PinkXP::ink.withAlpha (0.8f), clip, 56);
        for (int i = 0; i < 36; ++i)
        {
            const float a = deck.reelAngle + (float) i * (y2k::lab::kTwoPi / 36.0f), r = (platterR + vinylR) * 0.5f;
            y2k::lab::appendClippedDisc (v, cx + std::cos (a) * r, cy + std::sin (a) * r, (i % 3 == 0) ? 1.8f : 1.1f,
                                         (i % 3 == 0) ? accentA : juce::Colour (0xFFDDE4F0u).withAlpha (0.78f), clip, 6);
        }
        y2k::lab::appendClippedDisc (v, cx, cy, vinylR, (deck.colorMode == 2) ? juce::Colour (0xFF0C0818u) : juce::Colour (0xFF101116u), clip, 56);
        y2k::lab::appendClippedRingArc (v, cx, cy, labelR + 2.f, vinylR - 2.f, -0.95f, -0.35f, 6, juce::Colours::white.withAlpha (0.04f), juce::Colours::white.withAlpha (0.14f), clip);
        y2k::lab::appendClippedRingArc (v, cx, cy, labelR + 2.f, vinylR - 2.f,  2.18f,  2.78f, 6, juce::Colours::white.withAlpha (0.04f), juce::Colours::white.withAlpha (0.12f), clip);
        for (int i = 0; i < 12; ++i)
        {
            const float e = deck.bandSmooth[(size_t) (i * 2 + 2)];
            const float r = labelR + 4.f + ((float) i / 11.f) * (vinylR - labelR - 8.f);
            const auto gc = (e > 0.18f) ? PinkXP::Craft::interpolateVivid (accentA, accentB, (float) i / 11.f).withAlpha (0.20f + e * 0.65f) : juce::Colours::white.withAlpha (0.06f);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, r, e > 0.35f ? 1.4f : 0.7f, gc, clip, 48);
        }
        y2k::lab::appendClippedDisc (v, cx, cy, labelR, accentA, clip, 36);
        y2k::lab::appendClippedRingArc (v, cx, cy, labelR * 0.35f, labelR, deck.reelAngle, deck.reelAngle + y2k::lab::kPi, 18, accentB, accentB, clip);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, labelR, 1.5f, juce::Colours::white.withAlpha (0.75f), clip, 36);
        y2k::lab::appendClippedDisc (v, cx, cy, labelR * 0.14f, juce::Colour (0xFFE5EAF2u), clip, 12);

        const float pivotX = juce::jmin (clip.getRight() - 18.f, cx + platterR + 22.f);
        const float pivotY = juce::jmax (clip.getY() + 18.f, cy - platterR * 0.72f);
        const float armLen = platterR * 1.18f, tA = 1.92f + deck.laserTrack * 0.38f + deck.highEnergy * 0.015f;
        const float tipX = pivotX + std::cos (tA) * armLen, tipY = pivotY + std::sin (tA) * armLen;
        const float midX = pivotX + std::cos (tA - 0.14f) * (armLen * 0.58f), midY = pivotY + std::sin (tA - 0.14f) * (armLen * 0.58f);
        const auto armCol = juce::Colour (0xFFD2DAE8u);
        y2k::lab::appendClippedDisc (v, pivotX, pivotY, 10.f, juce::Colour (0xFF3A4050u), clip, 18);
        y2k::lab::appendClippedCircleOutline (v, pivotX, pivotY, 10.f, 1.5f, armCol, clip, 18);
        y2k::lab::appendClippedLine (v, pivotX, pivotY, midX, midY, 2.4f, armCol, clip);
        y2k::lab::appendClippedLine (v, midX, midY, tipX, tipY, 2.0f, armCol, clip);
        y2k::lab::appendClippedDisc (v, tipX, tipY, 4.2f, accentA, clip, 10);
        y2k::lab::appendClippedDisc (v, tipX, tipY, 2.0f, PinkXP::Craft::adaptiveNeonCore (accentA, 0.7f), clip, 8);
    }
}

void VisualStageModule::buildBeatVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    if (beat.style == 0) // Groove Ring
    {
        const float cx = clip.getCentreX(), cy = clip.getCentreY();
        const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);
        const float hubR = maxR * 0.28f, ringBand = (maxR - hubR - 4.0f) / 4.0f;
        const float stepAngle = y2k::lab::kTwoPi / (float) BeatState::kRingSteps;

        for (int b = 0; b < 4; ++b)
        {
            const float rIn = hubR + 2.0f + (float) b * ringBand + 1.5f, rOut = rIn + ringBand - 3.5f;
            const auto baseCol = beat.bandColour (b, 1.0f);
            for (int s = 0; s < BeatState::kRingSteps; ++s)
            {
                const float a0 = -y2k::lab::kPi * 0.5f + (float) s * stepAngle + 0.025f;
                const float a1 = a0 + stepAngle - 0.050f;
                const float hit = beat.ringHits[(size_t) b][(size_t) s];
                if (! chromaKey)
                {
                    const float ra = (s % 4 == 0) ? (dark ? 0.16f : 0.11f) : (dark ? 0.08f : 0.06f);
                    y2k::lab::appendClippedRingArc (v, cx, cy, rIn, rOut, a0, a1, 2, baseCol.withAlpha (ra), baseCol.withAlpha (ra), clip);
                }
                if (hit > 0.05f)
                {
                    const float grow = (rOut - rIn) * (0.28f + 0.72f * hit), mR = 0.5f * (rIn + rOut);
                    y2k::lab::appendClippedRingArc (v, cx, cy, mR - grow * 0.5f, mR + grow * 0.5f, a0, a1, 2,
                                                    baseCol.withAlpha (0.40f + 0.55f * hit),
                                                    PinkXP::Craft::adaptiveNeonCore (baseCol, 0.42f * hit).withAlpha (0.55f + 0.45f * hit), clip);
                }
            }
        }
        if (! chromaKey)
        {
            const auto gc = PinkXP::ink.withAlpha (dark ? 0.32f : 0.22f);
            for (int q = 0; q < 4; ++q)
            {
                const float a = -y2k::lab::kPi * 0.5f + (float) q * (y2k::lab::kPi * 0.5f);
                y2k::lab::appendClippedLine (v, cx + std::cos (a) * hubR, cy + std::sin (a) * hubR,
                                             cx + std::cos (a) * maxR, cy + std::sin (a) * maxR, 0.85f, gc, clip);
            }
        }
        const float headA = -y2k::lab::kPi * 0.5f + beat.barPhase01 * y2k::lab::kTwoPi;
        y2k::lab::appendSkinLine (v, cx + std::cos (headA) * hubR, cy + std::sin (headA) * hubR,
                                  cx + std::cos (headA) * (maxR + 2.f), cy + std::sin (headA) * (maxR + 2.f),
                                  1.6f, PinkXP::Craft::adaptiveNeonCore (y2k::lab::primaryAccent(), 0.55f), clip, true);
        const float kb = beat.showFlash ? beat.bandFlash[0] : 0.0f;
        if (! chromaKey)
            y2k::lab::appendClippedDisc (v, cx, cy, hubR - 1.f, PinkXP::content.interpolatedWith (beat.bandColour (0, 1.f), kb * 0.28f), clip, 32);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, hubR, 1.8f + kb * 1.5f, beat.bandColour (0, 0.70f + kb * 0.30f), clip, 36);
    }
    else if (beat.style == 1) // MPC Pads
    {
        const float pad = 8.0f, gap = 6.0f;
        const float cellW = (clip.getWidth() - pad * 2.0f - gap * 3.0f) / 4.0f;
        const float cellH = (clip.getHeight() - pad * 2.0f - gap * 3.0f) / 4.0f;
        if (cellW < 8.0f || cellH < 8.0f) return;

        for (int b = 0; b < 4; ++b)
        {
            const int visRow = 3 - b;
            const auto baseCol = beat.bandColour (b, 1.0f);
            for (int c = 0; c < 4; ++c)
            {
                const float x = clip.getX() + pad + (float) c * (cellW + gap);
                const float y = clip.getY() + pad + (float) visRow * (cellH + gap);
                const float glow = beat.padGlow[(size_t) b][(size_t) c], rip = beat.padRipple[(size_t) b][(size_t) c];
                const float press = glow * 2.0f;
                const auto padR = juce::Rectangle<float> (x, y + press, cellW, juce::jmax (4.0f, cellH - press));
                if (! chromaKey && press < 1.5f)
                    y2k::lab::appendClippedQuad (v, { x + 2.f, y + 2.f, cellW, cellH }, clip, juce::Colours::black.withAlpha (dark ? 0.45f : 0.22f));
                if (! chromaKey)
                    y2k::lab::appendClippedQuad (v, padR, clip, dark ? juce::Colour (0xFF1D202Bu) : PinkXP::face.darker (0.06f));
                const float lit = juce::jlimit (0.0f, 1.0f, glow + rip * 0.45f);
                if (lit > 0.04f)
                {
                    y2k::lab::appendClippedQuad (v, padR.reduced (2.0f), clip, baseCol.withAlpha (lit * (dark ? 0.72f : 0.62f)));
                    if (glow > 0.25f)
                        y2k::lab::appendClippedQuad (v, padR.reduced (padR.getWidth() * 0.22f, padR.getHeight() * 0.22f), clip,
                                                     PinkXP::Craft::adaptiveNeonCore (baseCol, 0.55f).withAlpha (glow * 0.85f));
                }
                const auto rimCol = (lit > 0.12f) ? PinkXP::Craft::adaptiveNeonCore (baseCol, 0.35f * lit)
                                                  : baseCol.withAlpha (chromaKey ? 0.35f : (dark ? 0.38f : 0.48f));
                y2k::lab::appendClippedBorder (v, padR, lit > 0.25f ? 2.2f : 1.5f, rimCol, clip);
            }
        }
        if (beat.showFlash && beat.bandFlash[0] > 0.05f)
        {
            const auto kc = beat.bandColour (0, beat.bandFlash[0] * 0.65f);
            y2k::lab::appendClippedBorder (v, clip.reduced (2.0f), 2.0f + beat.bandFlash[0] * 1.5f, kc, clip);
        }
    }
    else // Drum Roll
    {
        const float pad = 6.0f, labelW = beat.showLabels ? 42.0f : 4.0f, laneGap = 4.0f;
        const float laneH = juce::jmax (10.0f, (clip.getHeight() - pad * 2.0f - laneGap * 3.0f) / 4.0f);
        const float plotX = clip.getX() + pad + labelW, plotW = juce::jmax (20.0f, clip.getRight() - pad - plotX);
        const float colW = plotW / (float) BeatState::kRollHistory;

        for (int b = 0; b < 4; ++b)
        {
            const int visRow = 3 - b;
            const float y0 = clip.getY() + pad + (float) visRow * (laneH + laneGap);
            const auto laneR = juce::Rectangle<float> (plotX, y0, plotW, laneH);
            const auto baseCol = beat.bandColour (b, 1.0f);
            const float flashAmt = beat.showFlash ? beat.bandFlash[(size_t) b] : 0.0f;
            if (! chromaKey)
            {
                y2k::lab::appendClippedQuad (v, laneR, clip, baseCol.withAlpha ((dark ? 0.07f : 0.05f) + flashAmt * 0.14f));
                y2k::lab::appendClippedBorder (v, laneR, 1.0f + flashAmt * 0.9f, baseCol.withAlpha (0.28f + flashAmt * 0.60f), clip);
            }
            if (beat.showLabels)
                y2k::lab::appendClippedQuad (v, { clip.getX() + pad, y0 + 2.f, 5.f, laneH - 4.f }, clip, baseCol.withAlpha (0.22f + 0.78f * flashAmt));
            for (int i = 0; i < BeatState::kRollHistory; ++i)
            {
                const int rIdx = (beat.rollWrite + i) % BeatState::kRollHistory;
                const float x = laneR.getX() + (float) i * colW;
                if (! chromaKey && beat.rollBeatMark[(size_t) rIdx] > 0)
                    y2k::lab::appendClippedQuad (v, { x, laneR.getY(), 1.f, laneR.getHeight() }, clip,
                                                 PinkXP::ink.withAlpha (beat.rollBeatMark[(size_t) rIdx] == 2 ? 0.36f : 0.16f));
                const float val = beat.rollHist[(size_t) b][(size_t) rIdx];
                if (val < 0.06f) continue;
                const float h = val * (laneR.getHeight() - 4.0f);
                const auto bc = (val > 0.60f) ? PinkXP::Craft::adaptiveNeonCore (baseCol, (val - 0.60f) * 1.2f) : baseCol.withAlpha (0.35f + 0.65f * val);
                y2k::lab::appendClippedQuad (v, { x, laneR.getBottom() - 2.f - h, juce::jmax (1.2f, colW + 0.3f), h }, clip, bc);
            }
        }
    }
}

void VisualStageModule::buildGlyphVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    if (glyph.gridCols <= 0 || glyph.gridRows <= 0) return;

    if (glyph.mode == 0) // Flip-Dot
    {
        const float pad = 4.0f;
        const float cw = (clip.getWidth() - pad * 2.0f) / (float) glyph.gridCols;
        const float ch = (clip.getHeight() - pad * 2.0f) / (float) glyph.gridRows;
        const float dotR = juce::jmax (1.6f, juce::jmin (cw, ch) * 0.43f);
        const auto backCol = dark ? juce::Colour (0xFF1A1D26u) : PinkXP::ink.withAlpha (0.14f);
        const auto slotCol = dark ? juce::Colour (0xFF0C0E14u) : PinkXP::ink.withAlpha (0.06f);
        const auto glint   = juce::Colours::white.withAlpha (0.88f);

        for (int r = 0; r < glyph.gridRows; ++r)
        {
            const float cy = clip.getY() + pad + ((float) r + 0.5f) * ch;
            const float vn = 1.0f - ((float) r + 0.5f) / (float) glyph.gridRows;
            float rowShift = 0.0f;
            if (glyph.glitchBurst > 0.14f)
            {
                const uint32_t rh = fastHash ((uint32_t) r ^ (glyph.frameHash & 0xFFu));
                if ((rh % 6u) == 0u)
                    rowShift = (((rh & 8u) != 0u) ? 1.f : -1.f) * glyph.glitchBurst * cw * 1.15f;
            }
            for (int c = 0; c < glyph.gridCols; ++c)
            {
                const float cx = clip.getX() + pad + ((float) c + 0.5f) * cw + rowShift;
                const float st = glyph.flipState[(size_t) (r * glyph.gridCols + c)];
                if (! chromaKey && glyph.showGrid)
                    y2k::lab::appendClippedQuad (v, { cx - dotR, cy - dotR, dotR * 2.f, dotR * 2.f }, clip, slotCol);
                const float absCos = std::abs (std::cos (st * y2k::lab::kPi));
                const bool front = (st >= 0.5f);
                if (! front && chromaKey) continue;
                const float rx = juce::jmax (1.1f, dotR * absCos);
                const auto dc = (absCos < 0.22f) ? glint
                                                 : (front ? glyph.sampleColor (0.35f + 0.65f * vn, 0.72f + 0.28f * absCos)
                                                          : backCol.withMultipliedAlpha (0.65f + 0.35f * absCos));
                if (dotR <= 4.0f || PinkXP::getSkinTokens().pixelSnapped)
                    y2k::lab::appendClippedQuad (v, { cx - rx, cy - dotR, rx * 2.f, dotR * 2.f }, clip, dc);
                else
                {
                    const auto ctr = y2k::lab::makeColorVert (cx, cy, dc);
                    for (int i = 0; i < 8; ++i)
                    {
                        const float a0 = (float) i * (y2k::lab::kTwoPi / 8.0f), a1 = (float) (i + 1) * (y2k::lab::kTwoPi / 8.0f);
                        y2k::lab::appendClippedTri (v, ctr,
                                                    y2k::lab::makeColorVert (cx + std::cos (a0) * rx, cy + std::sin (a0) * dotR, dc),
                                                    y2k::lab::makeColorVert (cx + std::cos (a1) * rx, cy + std::sin (a1) * dotR, dc), clip);
                    }
                }
            }
        }
    }
    else if (glyph.mode == 1) // Cyber Rain
    {
        if ((int) glyph.rainCols.size() != glyph.gridCols) return;
        const float pad = 4.0f;
        const float cw = (clip.getWidth() - pad * 2.0f) / (float) glyph.gridCols;
        const float ch = (clip.getHeight() - pad * 2.0f) / (float) glyph.gridRows;
        if (! chromaKey && glyph.showGrid)
        {
            const auto gc = glyph.sampleColor (0.35f, dark ? 0.08f : 0.06f);
            for (int c = 1; c < glyph.gridCols; c += 2)
                y2k::lab::appendClippedQuad (v, { clip.getX() + pad + (float) c * cw, clip.getY() + pad, 1.f, clip.getHeight() - pad * 2.f }, clip, gc);
        }
        const uint32_t mTick = (uint32_t) (glyph.simTime * 7.0f);
        for (int c = 0; c < glyph.gridCols; ++c)
        {
            const auto& st = glyph.rainCols[(size_t) c];
            const int headI = (int) std::floor (st.headRow);
            const int tailLen = juce::jmax (3, juce::roundToInt (st.length * (0.7f + st.energy * 0.9f)));
            if (st.energy > 0.14f)
            {
                const float fH = st.energy * (clip.getHeight() * 0.30f);
                y2k::lab::appendClippedGradQuadV (v, { clip.getX() + pad + (float) c * cw + 0.5f, clip.getBottom() - pad - fH, juce::jmax (1.f, cw - 1.f), fH },
                                                  clip, glyph.sampleColor (st.energy, 0.02f), glyph.sampleColor (st.energy, 0.24f * st.energy));
            }
            for (int k = 0; k <= tailLen; ++k)
            {
                const int r = headI - k;
                if (r < 0 || r >= glyph.gridRows) continue;
                const float fade = 1.0f - (float) k / (float) (tailLen + 1);
                const float br = fade * fade * (0.32f + 0.68f * juce::jmax (0.25f, st.energy));
                if (br < 0.06f) continue;
                const bool isHead = (k == 0);
                const float gx = (glyph.glitchBurst > 0.15f && ((fastHash ((uint32_t) r ^ glyph.frameHash) & 7u) == 0u))
                                     ? (glyph.glitchBurst * 7.0f * (((r & 1) == 0) ? 1.f : -1.f)) : 0.0f;
                const auto cr = juce::Rectangle<float> (clip.getX() + pad + (float) c * cw + gx + 1.f, clip.getY() + pad + (float) r * ch + 1.f,
                                                        juce::jmax (3.f, cw - 2.f), juce::jmax (4.f, ch - 2.f));
                const int gIdx = (int) (fastHash ((uint32_t) (c * 73856093u) ^ (uint32_t) (r * 19349663u) ^ (isHead ? mTick : (mTick >> 2))) % 48u);
                const auto col = isHead ? PinkXP::Craft::adaptiveNeonCore (glyph.sampleColor (0.95f, 0.96f), 0.72f)
                                        : glyph.sampleColor (0.25f + 0.72f * fade, juce::jlimit (0.f, 1.f, br * 1.1f));
                y2k::lab::appendBitmapGlyph (v, gIdx, cr, col, clip);
            }
        }
    }
    else if (glyph.mode == 2) // Bayer Glitch
    {
        const float pad = 3.0f;
        const float cw = (clip.getWidth() - pad * 2.0f) / (float) glyph.gridCols;
        const float ch = (clip.getHeight() - pad * 2.0f) / (float) glyph.gridRows;
        const auto offCol = glyph.sampleColor (0.04f, chromaKey ? 0.0f : 0.90f);
        for (int r = 0; r < glyph.gridRows; ++r)
        {
            const float vn = ((float) r + 0.5f) / (float) glyph.gridRows;
            float tearU = 0.0f; bool inv = false;
            if (glyph.glitchBurst > 0.12f)
            {
                const uint32_t bh = fastHash ((uint32_t) (r / 2) ^ (glyph.frameHash & 0xFFu));
                if ((bh % 5u) == 0u) tearU = (((bh & 8u) != 0u) ? 1.f : -1.f) * glyph.glitchBurst * 0.16f;
                if ((bh % 11u) == 0u && glyph.glitchBurst > 0.45f) inv = true;
            }
            const float y = clip.getY() + pad + (float) r * ch;
            for (int c = 0; c < glyph.gridCols; ++c)
            {
                float un = ((float) c + 0.5f) / (float) glyph.gridCols + tearU;
                un -= std::floor (un);
                float lv = glyph.evaluatePattern01 (un, vn);
                if (inv) lv = 1.0f - lv;
                const float th = ((float) kBayer4x4[r & 3][c & 3] + 0.5f) / 16.0f;
                const int tone = juce::jlimit (0, 3, (int) std::floor (juce::jlimit (0.f, 3.f, lv * 3.f + (th - 0.5f)) + 0.5f));
                if (tone == 0 && chromaKey) continue;
                const auto col = (tone == 0) ? offCol : glyph.sampleColor ((float) tone / 3.0f, 0.95f);
                const float gap = (glyph.showGrid && cw >= 7.0f) ? 1.0f : 0.0f;
                y2k::lab::appendClippedQuad (v, { clip.getX() + pad + (float) c * cw, y, juce::jmax (1.f, cw - gap + 0.35f), juce::jmax (1.f, ch - gap + 0.35f) }, clip, col);
            }
        }
    }
    else // Braille Scope
    {
        const float pad = 5.0f;
        const float cw = (clip.getWidth() - pad * 2.0f) / (float) glyph.gridCols;
        const float ch = (clip.getHeight() - pad * 2.0f) / (float) glyph.gridRows;
        const float subW = cw / 2.0f, subH = ch / 4.0f;
        const float dotW = juce::jmax (1.2f, subW * 0.58f), dotH = juce::jmax (1.2f, subH * 0.58f);
        const auto unlit = PinkXP::ink.withAlpha (dark ? 0.11f : 0.08f);
        const int totC = glyph.gridCols * 2, totR = glyph.gridRows * 4;

        for (int sc = 0; sc < totC; ++sc)
        {
            const float un = ((float) sc + 0.5f) / (float) totC;
            const int bIdx = juce::jlimit (0, 63, (int) (un * 63.99f));
            const float sH = glyph.bandSmooth[(size_t) bIdx];
            const float wY = 0.5f - juce::jlimit (-0.95f, 0.95f, glyph.waveSmooth[(size_t) bIdx] * 1.4f) * 0.42f;
            const float x = clip.getX() + pad + (float) (sc / 2) * cw + (float) (sc % 2) * subW + (subW - dotW) * 0.5f;
            for (int sr = 0; sr < totR; ++sr)
            {
                const float vn = ((float) sr + 0.5f) / (float) totR;
                const float fromBot = 1.0f - vn;
                bool lit = false; float colT = fromBot;
                if (glyph.source == 0) lit = (fromBot <= sH * 0.94f);
                else if (glyph.source == 2) { lit = (std::abs (vn - wY) <= 0.045f + glyph.bassEnergy * 0.03f); colT = 0.5f + std::abs (vn - 0.5f); }
                else { const float p = glyph.evaluatePattern01 (un, vn); lit = (p >= 0.36f); colT = p; }
                const float y = clip.getY() + pad + (float) (sr / 4) * ch + (float) (sr % 4) * subH + (subH - dotH) * 0.5f;
                float gx = 0.0f;
                if (glyph.glitchBurst > 0.14f)
                {
                    const uint32_t rh = fastHash ((uint32_t) (sr / 4) ^ (glyph.frameHash & 0xFFu));
                    if ((rh % 6u) == 0u)
                        gx = (((rh & 8u) != 0u) ? 1.f : -1.f) * glyph.glitchBurst * cw * 0.9f;
                }
                if (! lit)
                {
                    if (! chromaKey && glyph.showGrid && (sr % 2 == 0))
                        y2k::lab::appendClippedQuad (v, { x, y, dotW, dotH }, clip, unlit);
                    continue;
                }
                y2k::lab::appendClippedQuad (v, { x + gx, y, dotW, dotH }, clip, glyph.sampleColor (colT, 0.96f));
            }
        }
    }
}

void VisualStageModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = (scene == Scene::glyphMatrix && (glyph.mode == 2 || glyph.mode == 3));

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch (scene)
    {
        case Scene::polarRadar:  buildPolarVerts (stream.vertices, canvas); break;
        case Scene::retroDeck:   buildDeckVerts  (stream.vertices, canvas); break;
        case Scene::beatMatrix:  buildBeatVerts  (stream.vertices, canvas); break;
        case Scene::glyphMatrix: buildGlyphVerts (stream.vertices, canvas); break;
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void VisualStageModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;
    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 32 || canvas.getHeight() < 32)
        return;

    if (scene == Scene::glyphMatrix)
    {
        const int pitch = juce::jlimit (7, 22, glyph.cellSizePx);
        glyph.ensureGridSize (juce::jlimit (6, 84, (canvas.getWidth() - 6) / pitch),
                              juce::jlimit (4, 56, (canvas.getHeight() - 6) / pitch));
    }

    auto snap = beginGlSnapshot();
    populateVertexStream (*snap, canvas);
    publishGlSnapshot (std::move (snap));
}

// ==========================================================
// Overlays
// ==========================================================
void VisualStageModule::paintPolarOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::isChromaKeySkin() || ! polar.showReticle || canvas.getWidth() < 80 || canvas.getHeight() < 80)
        return;
    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.0f).withAlpha (0.55f);
    const char* tag = (polar.mode == 0) ? "ORBITAL" : (polar.mode == 1 ? "SONAR" : (polar.mode == 2 ? (polar.wireShape == 1 ? "4D TESSERACT" : "WIREFRAME 3D") : "POLAR WAVE"));
    PinkXP::drawCachedText (g, tag, juce::Rectangle<int> (canvas.getX() + 6, canvas.getY() + 4, 110, 13), juce::Justification::centredLeft, 8.0f, juce::Font::bold, ink, true);
    if (polar.mode == 2)
        PinkXP::drawCachedText (g, "DRAG TO ORBIT", juce::Rectangle<int> (canvas.getRight() - 104, canvas.getBottom() - 16, 98, 13), juce::Justification::centredRight, 7.5f, juce::Font::plain, ink.withMultipliedAlpha (0.8f), true);
}

void VisualStageModule::paintDeckOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (canvas.getWidth() < 80 || canvas.getHeight() < 56) return;
    const auto badge = PinkXP::Craft::axisBadgeColours (PinkXP::content);
    const bool chromaKey = PinkXP::isChromaKeySkin();
    if (deck.showCounter)
    {
        const juce::String cntTxt = juce::String (((int) deck.counterValue) % 10000).paddedLeft ('0', 4);
        const auto pill = juce::Rectangle<int> (canvas.getRight() - 56, canvas.getY() + 6, 50, 17);
        if (! chromaKey) { g.setColour (badge.fill); g.fillRect (pill); g.setColour (badge.border); g.drawRect (pill, 1); }
        g.setFont (PinkXP::getAxisFont (9.5f, juce::Font::bold));
        g.setColour (deck.playingAudio ? y2k::lab::primaryAccent() : badge.text.withAlpha (0.65f));
        g.drawText (cntTxt, pill, juce::Justification::centred, false);
    }
    if (deck.showLabel && ! chromaKey)
    {
        const char* tag = (deck.carrier == 0) ? "SIDE A  Y2K-90" : (deck.carrier == 1 ? "CD-DA  48KHZ" : "33 RPM  DIRECT");
        const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.0f).withAlpha (0.68f);
        PinkXP::drawCachedText (g, tag, juce::Rectangle<int> (canvas.getX() + 8, canvas.getY() + 6, 120, 14), juce::Justification::centredLeft, 8.0f, juce::Font::bold, ink, true);
    }
}

void VisualStageModule::paintBeatOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (! beat.showLabels || canvas.getWidth() < 60 || canvas.getHeight() < 50) return;
    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);
    if (beat.style == 0)
    {
        const float maxR = juce::jmin ((float) canvas.getWidth(), (float) canvas.getHeight()) * 0.45f;
        const int hubS = juce::jmax (20, juce::roundToInt (maxR * 0.48f));
        const auto hubR = juce::Rectangle<int> (canvas.getCentreX() - hubS, canvas.getCentreY() - 16, hubS * 2, 32);
        g.setFont (PinkXP::getFont (juce::jlimit (9.0f, 15.0f, maxR * 0.13f), juce::Font::bold));
        g.setColour (beat.bpmLocked ? y2k::lab::primaryAccent() : ink.withAlpha (0.75f));
        g.drawText (juce::String (juce::roundToInt (beat.activeBpm)), hubR.withHeight (18), juce::Justification::centred, false);
        g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
        g.setColour (ink.withAlpha (0.65f));
        g.drawText (juce::String (beat.currentBeat + 1) + "/4", hubR.withTrimmedTop (18), juce::Justification::centred, false);
        if (! PinkXP::isChromaKeySkin())
            for (int b = 0; b < 4; ++b)
                PinkXP::drawCachedText (g, kBeatBandNames[b], juce::Rectangle<int> (canvas.getX() + 6, canvas.getY() + 4 + b * 11, 44, 11),
                                        juce::Justification::centredLeft, 7.5f, juce::Font::bold, beat.bandColour (b, 0.90f), true);
    }
    else if (beat.style == 1)
    {
        const int pad = 8, gap = 6;
        const float cw = ((float) (canvas.getWidth() - pad * 2) - (float) gap * 3.0f) / 4.0f;
        const float ch = ((float) (canvas.getHeight() - pad * 2) - (float) gap * 3.0f) / 4.0f;
        if (cw >= 26.0f && ch >= 18.0f)
            for (int b = 0; b < 4; ++b)
                for (int c = 0; c < 4; ++c)
                    PinkXP::drawCachedText (g, (c == 0) ? juce::String (kBeatBandNames[b]) : juce::String (b * 4 + c + 1).paddedLeft ('0', 2),
                                            juce::Rectangle<int> (canvas.getX() + pad + juce::roundToInt ((float) c * (cw + (float) gap)) + 4,
                                                                  canvas.getY() + pad + juce::roundToInt ((float) (3 - b) * (ch + (float) gap)) + 3, (int) cw - 8, 12),
                                            juce::Justification::centredLeft, 7.5f, juce::Font::bold, beat.bandColour (b, 0.85f), true);
    }
    else
    {
        const float pad = 6.0f, laneGap = 4.0f;
        const float laneH = juce::jmax (10.0f, ((float) canvas.getHeight() - pad * 2.0f - laneGap * 3.0f) / 4.0f);
        for (int b = 0; b < 4; ++b)
            PinkXP::drawCachedText (g, kBeatBandNames[b],
                                    juce::Rectangle<int> (canvas.getX() + 13, canvas.getY() + juce::roundToInt (pad + (float) (3 - b) * (laneH + laneGap)), 36, juce::roundToInt (laneH)),
                                    juce::Justification::centredLeft, 8.0f, juce::Font::bold, beat.bandColour (b, 0.95f), true);
    }
}

void VisualStageModule::paintGlyphOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::isChromaKeySkin() || ! glyph.showGrid || canvas.getWidth() < 90 || canvas.getHeight() < 48)
        return;
    const char* tag = (glyph.mode == 0) ? "FLIP-DOT" : (glyph.mode == 1 ? "CYBER RAIN" : (glyph.mode == 2 ? "BAYER 4X4" : "BRAILLE TTY"));
    const auto badge = PinkXP::Craft::axisBadgeColours (PinkXP::content, 0.80f);
    const auto r = juce::Rectangle<int> (canvas.getX() + 6, canvas.getY() + 5, 76, 14);
    g.setColour (badge.fill); g.fillRect (r); g.setColour (badge.border); g.drawRect (r, 1);
    PinkXP::drawCachedText (g, tag, r, juce::Justification::centred, 7.5f, juce::Font::bold, badge.text, true);
}

void VisualStageModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    switch (scene)
    {
        case Scene::polarRadar:  paintPolarOverlay (g, canvas); break;
        case Scene::retroDeck:   paintDeckOverlay  (g, canvas); break;
        case Scene::beatMatrix:  paintBeatOverlay  (g, canvas); break;
        case Scene::glyphMatrix: paintGlyphOverlay (g, canvas); break;
    }
}

void VisualStageModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    if (scene == Scene::glyphMatrix)
    {
        const int pitch = juce::jlimit (7, 22, glyph.cellSizePx);
        glyph.ensureGridSize (juce::jlimit (6, 84, (canvas.getWidth() - 6) / pitch),
                              juce::jlimit (4, 56, (canvas.getHeight() - 6) / pitch));
    }

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

// ==========================================================
// Mouse Interaction (Per Active Scene)
// ==========================================================
void VisualStageModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (! e.mods.isLeftButtonDown()) return;
    const auto canvas = canvasBounds();
    if (! canvas.contains (e.getPosition())) return;

    if (scene == Scene::polarRadar && polar.mode == 2)
    {
        polar.draggingOrbit = true;
        polar.lastDragPos   = e.getPosition();
    }
    else if (scene == Scene::retroDeck)
    {
        deck.draggingScratch = true;
        deck.lastMousePos    = e.getPosition();
    }
    else if (scene == Scene::beatMatrix && beat.style == 1)
    {
        const float pad = 8.0f, gap = 6.0f;
        const float cw = ((float) canvas.getWidth() - pad * 2.0f - gap * 3.0f) / 4.0f;
        const float ch = ((float) canvas.getHeight() - pad * 2.0f - gap * 3.0f) / 4.0f;
        const int col = juce::jlimit (0, 3, (int) (((float) (e.getPosition().x - canvas.getX()) - pad) / (cw + gap)));
        const int b   = 3 - juce::jlimit (0, 3, (int) (((float) (e.getPosition().y - canvas.getY()) - pad) / (ch + gap)));
        beat.padGlow[(size_t) b][(size_t) col] = 1.0f;
        for (int db = -1; db <= 1; ++db)
            for (int dc = -1; dc <= 1; ++dc)
                if ((db != 0 || dc != 0) && b + db >= 0 && b + db < 4 && col + dc >= 0 && col + dc < 4)
                    beat.padRipple[(size_t) (b + db)][(size_t) (col + dc)] = 0.7f;
    }
    else if (scene == Scene::glyphMatrix)
    {
        const float u = (float) (e.getPosition().x - canvas.getX()) / juce::jmax (1.0f, (float) canvas.getWidth());
        const float v = (float) (e.getPosition().y - canvas.getY()) / juce::jmax (1.0f, (float) canvas.getHeight());
        glyph.ripples[(size_t) glyph.nextRipple] = { u, v, 0.02f, 1.0f };
        glyph.nextRipple = (glyph.nextRipple + 1) % (int) glyph.ripples.size();
        glyph.glitchBurst = juce::jmin (1.0f, glyph.glitchBurst + 0.6f * glyph.glitchAmount);
    }
}

void VisualStageModule::mouseDrag (const juce::MouseEvent& e)
{
    if (scene == Scene::polarRadar && polar.draggingOrbit)
    {
        const auto d = e.getPosition() - polar.lastDragPos;
        polar.lastDragPos = e.getPosition();
        polar.rotY += (float) d.x * 0.015f;
        polar.rotX += (float) d.y * 0.015f;
        polar.velY  = juce::jlimit (-6.0f, 6.0f, (float) d.x * 0.14f);
        polar.velX  = juce::jlimit (-6.0f, 6.0f, (float) d.y * 0.14f);
        return;
    }
    if (scene == Scene::retroDeck && deck.draggingScratch)
    {
        const auto d = e.getPosition() - deck.lastMousePos;
        deck.lastMousePos = e.getPosition();
        const float imp = ((float) d.x - (float) d.y * 0.5f) * 0.045f;
        deck.reelAngle   += imp;
        deck.spinVelocity = juce::jlimit (-18.0f, 18.0f, imp * 28.0f);
        return;
    }
    if (scene == Scene::glyphMatrix && e.mods.isLeftButtonDown() && canvasBounds().contains (e.getPosition()))
    {
        const auto canvas = canvasBounds();
        const float u = (float) (e.getPosition().x - canvas.getX()) / juce::jmax (1.0f, (float) canvas.getWidth());
        const float v = (float) (e.getPosition().y - canvas.getY()) / juce::jmax (1.0f, (float) canvas.getHeight());
        glyph.ripples[(size_t) glyph.nextRipple] = { u, v, 0.02f, 0.85f };
        glyph.nextRipple = (glyph.nextRipple + 1) % (int) glyph.ripples.size();
        return;
    }
    ModulePanel::mouseDrag (e);
}

void VisualStageModule::mouseUp (const juce::MouseEvent& e)
{
    polar.draggingOrbit  = false;
    deck.draggingScratch = false;
    ModulePanel::mouseUp (e);
}

// ==========================================================
// Unified Gear Drawer & Independent Scene Persistence
// ==========================================================
void VisualStageModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    auto isPolar = [this] { return scene == Scene::polarRadar; };
    auto isDeck  = [this] { return scene == Scene::retroDeck; };
    auto isBeat  = [this] { return scene == Scene::beatMatrix; };
    auto isGlyph = [this] { return scene == Scene::glyphMatrix; };

    // =========================================================================
    // Tab 1: Scene  (3..5 rows in every sub-mode; never collapses or jumps)
    // =========================================================================
    out.push_back (ParamDef::choice ("scene", "Visual scene",
                                     { "Polar Radar", "Retro Deck", "Beat Matrix", "Glyph Matrix" },
                                     y2k::help::make ("Visual scene",
                                                      "Switch between four interactive audio visualizers inside one module:\n"
                                                      "Polar Radar: 360-deg rings, sonar, 3D/4D wireframe.\n"
                                                      "Retro Deck: interactive cassette, CD/MD, vinyl.\n"
                                                      "Beat Matrix: 16-step groove ring, 4x4 MPC pads, drum roll.\n"
                                                      "Glyph Matrix: flip-dot board, cyber rain, Bayer glitch, Braille."))
                       .in ("Scene"));

    // Polar Radar -> Scene
    out.push_back (ParamDef::choice ("polar_mode", "Visual mode",
                                     { "Orbital Ring", "Sonic Sonar", "Wireframe 3D", "Polar Wave" },
                                     y2k::help::make ("Visual mode", "Switch polar geometry mode."))
                       .in ("Scene").when (isPolar));
    out.push_back (ParamDef::choice ("polar_wireShape", "3D geometry",
                                     { "Icosahedron", "4D Hypercube", "Cyber Torus", "Octa-Core" },
                                     y2k::help::make ("3D geometry", "Select the 3D/4D wireframe polyhedron."))
                       .in ("Scene").when ([this] { return scene == Scene::polarRadar && polar.mode == 2; }));
    out.push_back (ParamDef::choice ("polar_mirror", "Symmetry",
                                     { "Mirrored", "Full 360", "Stereo L|R" },
                                     y2k::help::make ("Symmetry", "How spectrum bars wrap around the ring."))
                       .in ("Scene").when ([this] { return scene == Scene::polarRadar && polar.mode == 0; }));
    out.push_back (ParamDef::choice ("polar_bars", "Resolution", { "32", "48", "64", "96" },
                                     y2k::help::make ("Resolution", "Number of frequency spokes."))
                       .in ("Scene").when ([this] { return scene == Scene::polarRadar && polar.mode == 0; }));
    out.push_back (ParamDef::choice ("polar_color", "Colour mode", { "Theme", "Dual Accent", "Heat", "Ice", "Phosphor" },
                                     y2k::help::make ("Colour mode", "Color palette for rings, radar, and wireframe."))
                       .in ("Scene").when (isPolar));

    // Retro Deck -> Scene
    out.push_back (ParamDef::choice ("deck_carrier", "Media carrier", { "Cassette", "CD / MiniDisc", "Vinyl" },
                                     y2k::help::make ("Media carrier", "Choose Cassette, CD/MiniDisc, or Vinyl. Drag to scratch!"))
                       .in ("Scene").when (isDeck));
    out.push_back (ParamDef::choice ("deck_spin", "Spin behaviour", { "Audio Reactive", "Constant", "BPM Synced" },
                                     y2k::help::make ("Spin behaviour", "Audio Reactive coasts on silence; BPM Synced follows tempo."))
                       .in ("Scene").when (isDeck));
    out.push_back (ParamDef::choice ("deck_color", "Deck finish", { "Theme", "Classic Hardware", "Cyber Neon" },
                                     y2k::help::make ("Deck finish", "Match Y2K theme, classic hardware, or cyber finish."))
                       .in ("Scene").when (isDeck));

    // Beat Matrix -> Scene
    out.push_back (ParamDef::choice ("beat_style", "Visual style", { "Groove Ring", "MPC Pads", "Drum Roll" },
                                     y2k::help::make ("Visual style", "16-step groove mandala, 4x4 MPC pads, or 4-lane seismograph."))
                       .in ("Scene").when (isBeat));
    out.push_back (ParamDef::choice ("beat_clock", "Beat clock", { "Auto BPM", "Fixed 120", "2-Bar Slow" },
                                     y2k::help::make ("Beat clock", "Controls how Groove Ring and Drum Roll lock to detected BPM."))
                       .in ("Scene").when ([this] { return scene == Scene::beatMatrix && beat.style != 1; }));
    out.push_back (ParamDef::choice ("beat_color", "Colour mode", { "4-Band Split", "Theme", "Cyber Dual" },
                                     y2k::help::make ("Colour mode", "Distinct color per drum band, theme ramp, or cyber dual."))
                       .in ("Scene").when (isBeat));

    // Glyph Matrix -> Scene
    out.push_back (ParamDef::choice ("glyph_mode", "Display mode", { "Flip-Dot", "Cyber Rain", "Bayer Glitch", "Braille Scope" },
                                     y2k::help::make ("Display mode", "Electromechanical flip-dots, cyber rain, Bayer glitch, or Braille."))
                       .in ("Scene").when (isGlyph));
    out.push_back (ParamDef::choice ("glyph_source", "Signal pattern", { "Spectrum", "Radial Ripple", "Waveform", "Interference" },
                                     y2k::help::make ("Signal pattern", "Audio pattern driving the matrix."))
                       .in ("Scene").when ([this] { return scene == Scene::glyphMatrix && glyph.mode != 1; }));
    out.push_back (ParamDef::choice ("glyph_color", "Colour mode", { "Theme", "Dual Accent", "Flip-Dot Gold", "Phosphor Green", "Amber CRT", "GameBoy DMG" },
                                     y2k::help::make ("Colour mode", "Theme sync or retro hardware display palettes."))
                       .in ("Scene").when (isGlyph));

    // =========================================================================
    // Tab 2: Tuning (3..4 rows in every sub-mode; total rows always 7..9 > 6)
    // =========================================================================
    // Polar Radar -> Tuning
    out.push_back (ParamDef::slider ("polar_speed", "Motion speed", 0.0, 2.0, 0.05, "x",
                                     y2k::help::make ("Motion speed", "Controls orbit spin, sonar RPM, and 3D rotation speed."))
                       .in ("Tuning").when (isPolar));
    out.push_back (ParamDef::slider ("polar_react", "Reactivity", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Reactivity", "Audio responsiveness and amplitude gain."))
                       .in ("Tuning").when (isPolar));
    out.push_back (ParamDef::toggle ("polar_glitch", "Glitch kick",
                                     y2k::help::make ("Glitch kick", "Adds chromatic split impulse on heavy bass transients."))
                       .in ("Tuning").when (isPolar));
    out.push_back (ParamDef::toggle ("polar_reticle", "Polar reticle",
                                     y2k::help::make ("Polar reticle", "Shows radar rings, ticks, and mode HUD tag."))
                       .in ("Tuning").when (isPolar));

    // Retro Deck -> Tuning
    out.push_back (ParamDef::slider ("deck_bass", "Bass punch", 0.0, 1.0, 0.05, "",
                                     y2k::help::make ("Bass punch", "Physical kick wobble and spindle torque impulse."))
                       .in ("Tuning").when (isDeck));
    out.push_back (ParamDef::toggle ("deck_wave", "Tape waveform",
                                     y2k::help::make ("Tape waveform", "Vibrates the magnetic tape ribbon inside the head bay."))
                       .in ("Tuning").when ([this] { return scene == Scene::retroDeck && deck.carrier == 0; }));
    out.push_back (ParamDef::toggle ("deck_counter", "Tape counter",
                                     y2k::help::make ("Tape counter", "Displays the 4-digit mechanical transport counter."))
                       .in ("Tuning").when (isDeck));
    out.push_back (ParamDef::toggle ("deck_label", "Deck label",
                                     y2k::help::make ("Deck label", "Displays retro hardware format badge."))
                       .in ("Tuning").when (isDeck));

    // Beat Matrix -> Tuning
    out.push_back (ParamDef::slider ("beat_sens", "Transient sens", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Transient sens", "Adjusts percussive onset detection sensitivity."))
                       .in ("Tuning").when (isBeat));
    out.push_back (ParamDef::slider ("beat_decay", "Decay speed", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Decay speed", "Controls how fast hit glows and ring patterns fade."))
                       .in ("Tuning").when (isBeat));
    out.push_back (ParamDef::toggle ("beat_flash", "Kick pulse",
                                     y2k::help::make ("Kick pulse", "Pulses the hub ring, pad bank frame, or lane highlight on drum transients."))
                       .in ("Tuning").when (isBeat));
    out.push_back (ParamDef::toggle ("beat_labels", "Band labels",
                                     y2k::help::make ("Band labels", "Shows KICK / SNARE / CLAP / HAT tags and BPM counter."))
                       .in ("Tuning").when (isBeat));

    // Glyph Matrix -> Tuning
    out.push_back (ParamDef::slider ("glyph_cell", "Cell size", 7.0, 20.0, 1.0, " px",
                                     y2k::help::make ("Cell size", "Controls dot/glyph pitch density."))
                       .in ("Tuning").when (isGlyph));
    out.push_back (ParamDef::slider ("glyph_speed", "Animation speed", 0.3, 2.4, 0.05, "x",
                                     y2k::help::make ("Animation speed", "Controls flip speed, rain drop rate, and wave motion."))
                       .in ("Tuning").when (isGlyph));
    out.push_back (ParamDef::slider ("glyph_glitch", "Glitch intensity", 0.0, 1.0, 0.05, "",
                                     y2k::help::make ("Glitch intensity", "VHS sync-tear and row jitter triggered on bass transients."))
                       .in ("Tuning").when (isGlyph));
    out.push_back (ParamDef::toggle ("glyph_grid", "Matrix grid",
                                     y2k::help::make ("Matrix grid", "Shows recessed dot slots, unlit dots, and mode badge."))
                       .in ("Tuning").when (isGlyph));
}

double VisualStageModule::getParamValue (const juce::String& id) const
{
    if (id == "scene")           return (double) (int) scene;
    if (id == "polar_mode")      return (double) polar.mode;
    if (id == "polar_wireShape") return (double) polar.wireShape;
    if (id == "polar_mirror")    return (double) polar.mirrorMode;
    if (id == "polar_bars")      return (double) polar.barCountIdx;
    if (id == "polar_color")     return (double) polar.colorMode;
    if (id == "polar_speed")     return (double) polar.rotationSpeed;
    if (id == "polar_react")     return (double) polar.reactivity;
    if (id == "polar_glitch")    return polar.glitchKick ? 1.0 : 0.0;
    if (id == "polar_reticle")   return polar.showReticle ? 1.0 : 0.0;

    if (id == "deck_carrier")    return (double) deck.carrier;
    if (id == "deck_spin")       return (double) deck.spinMode;
    if (id == "deck_color")      return (double) deck.colorMode;
    if (id == "deck_bass")       return (double) deck.bassPulseAmt;
    if (id == "deck_wave")       return deck.showWaveform ? 1.0 : 0.0;
    if (id == "deck_counter")    return deck.showCounter ? 1.0 : 0.0;
    if (id == "deck_label")      return deck.showLabel ? 1.0 : 0.0;

    if (id == "beat_style")      return (double) beat.style;
    if (id == "beat_color")      return (double) beat.colorMode;
    if (id == "beat_clock")      return (double) beat.beatClock;
    if (id == "beat_sens")       return (double) beat.sensitivity;
    if (id == "beat_decay")      return (double) beat.decaySpeed;
    if (id == "beat_labels")     return beat.showLabels ? 1.0 : 0.0;
    if (id == "beat_flash")      return beat.showFlash ? 1.0 : 0.0;

    if (id == "glyph_mode")      return (double) glyph.mode;
    if (id == "glyph_source")    return (double) glyph.source;
    if (id == "glyph_color")     return (double) glyph.colorMode;
    if (id == "glyph_cell")      return (double) glyph.cellSizePx;
    if (id == "glyph_glitch")    return (double) glyph.glitchAmount;
    if (id == "glyph_speed")     return (double) glyph.speedScale;
    if (id == "glyph_grid")      return glyph.showGrid ? 1.0 : 0.0;
    return 0.0;
}

void VisualStageModule::setParamValue (const juce::String& id, double v)
{
    bool subMayChange = false;
    if (id == "scene")               { scene = (Scene) juce::jlimit (0, 3, juce::roundToInt (v)); subMayChange = true; }
    else if (id == "polar_mode")      polar.mode          = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_wireShape") polar.wireShape     = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_mirror")    polar.mirrorMode    = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "polar_bars")      polar.barCountIdx   = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_color")     polar.colorMode     = juce::jlimit (0, 4, juce::roundToInt (v));
    else if (id == "polar_speed")     polar.rotationSpeed = (float) juce::jlimit (0.0, 2.0, v);
    else if (id == "polar_react")     polar.reactivity    = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "polar_glitch")    polar.glitchKick    = (v >= 0.5);
    else if (id == "polar_reticle")   polar.showReticle   = (v >= 0.5);

    else if (id == "deck_carrier")    deck.carrier        = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "deck_spin")       { deck.spinMode     = juce::jlimit (0, 2, juce::roundToInt (v)); subMayChange = true; }
    else if (id == "deck_color")      deck.colorMode      = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "deck_bass")       deck.bassPulseAmt   = (float) juce::jlimit (0.0, 1.0, v);
    else if (id == "deck_wave")       deck.showWaveform   = (v >= 0.5);
    else if (id == "deck_counter")    deck.showCounter    = (v >= 0.5);
    else if (id == "deck_label")      deck.showLabel      = (v >= 0.5);

    else if (id == "beat_style")      beat.style          = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "beat_color")      beat.colorMode      = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "beat_clock")      { beat.beatClock    = juce::jlimit (0, 2, juce::roundToInt (v)); subMayChange = true; }
    else if (id == "beat_sens")       beat.sensitivity    = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "beat_decay")      beat.decaySpeed     = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "beat_labels")     beat.showLabels     = (v >= 0.5);
    else if (id == "beat_flash")      beat.showFlash      = (v >= 0.5);

    else if (id == "glyph_mode")      glyph.mode          = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "glyph_source")    glyph.source        = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "glyph_color")     glyph.colorMode     = juce::jlimit (0, 5, juce::roundToInt (v));
    else if (id == "glyph_cell")      glyph.cellSizePx    = juce::jlimit (7, 20, juce::roundToInt (v));
    else if (id == "glyph_glitch")    glyph.glitchAmount  = (float) juce::jlimit (0.0, 1.0, v);
    else if (id == "glyph_speed")     glyph.speedScale    = (float) juce::jlimit (0.3, 2.4, v);
    else if (id == "glyph_grid")      glyph.showGrid      = (v >= 0.5);

    if (subMayChange)
        syncSubscriptions();

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree VisualStageModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("scene",           (int) scene, nullptr);
    st.setProperty ("polar_mode",      polar.mode, nullptr);
    st.setProperty ("polar_wireShape", polar.wireShape, nullptr);
    st.setProperty ("polar_mirror",    polar.mirrorMode, nullptr);
    st.setProperty ("polar_bars",      polar.barCountIdx, nullptr);
    st.setProperty ("polar_color",     polar.colorMode, nullptr);
    st.setProperty ("polar_speed",     (double) polar.rotationSpeed, nullptr);
    st.setProperty ("polar_react",     (double) polar.reactivity, nullptr);
    st.setProperty ("polar_glitch",    polar.glitchKick, nullptr);
    st.setProperty ("polar_reticle",   polar.showReticle, nullptr);

    st.setProperty ("deck_carrier",    deck.carrier, nullptr);
    st.setProperty ("deck_spin",       deck.spinMode, nullptr);
    st.setProperty ("deck_color",      deck.colorMode, nullptr);
    st.setProperty ("deck_bass",       (double) deck.bassPulseAmt, nullptr);
    st.setProperty ("deck_wave",       deck.showWaveform, nullptr);
    st.setProperty ("deck_counter",    deck.showCounter, nullptr);
    st.setProperty ("deck_label",      deck.showLabel, nullptr);

    st.setProperty ("beat_style",      beat.style, nullptr);
    st.setProperty ("beat_color",      beat.colorMode, nullptr);
    st.setProperty ("beat_clock",      beat.beatClock, nullptr);
    st.setProperty ("beat_sens",       (double) beat.sensitivity, nullptr);
    st.setProperty ("beat_decay",      (double) beat.decaySpeed, nullptr);
    st.setProperty ("beat_labels",     beat.showLabels, nullptr);
    st.setProperty ("beat_flash",      beat.showFlash, nullptr);

    st.setProperty ("glyph_mode",      glyph.mode, nullptr);
    st.setProperty ("glyph_source",    glyph.source, nullptr);
    st.setProperty ("glyph_color",     glyph.colorMode, nullptr);
    st.setProperty ("glyph_cell",      glyph.cellSizePx, nullptr);
    st.setProperty ("glyph_glitch",    (double) glyph.glitchAmount, nullptr);
    st.setProperty ("glyph_speed",     (double) glyph.speedScale, nullptr);
    st.setProperty ("glyph_grid",      glyph.showGrid, nullptr);
    return st;
}

void VisualStageModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("scene"))           scene               = (Scene) juce::jlimit (0, 3, (int) st.getProperty ("scene"));
    if (st.hasProperty ("polar_mode"))      polar.mode          = juce::jlimit (0, 3, (int) st.getProperty ("polar_mode"));
    if (st.hasProperty ("polar_wireShape")) polar.wireShape     = juce::jlimit (0, 3, (int) st.getProperty ("polar_wireShape"));
    if (st.hasProperty ("polar_mirror"))    polar.mirrorMode    = juce::jlimit (0, 2, (int) st.getProperty ("polar_mirror"));
    if (st.hasProperty ("polar_bars"))      polar.barCountIdx   = juce::jlimit (0, 3, (int) st.getProperty ("polar_bars"));
    if (st.hasProperty ("polar_color"))     polar.colorMode     = juce::jlimit (0, 4, (int) st.getProperty ("polar_color"));
    if (st.hasProperty ("polar_speed"))     polar.rotationSpeed = (float) juce::jlimit (0.0, 2.0, (double) st.getProperty ("polar_speed"));
    if (st.hasProperty ("polar_react"))     polar.reactivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("polar_react"));
    if (st.hasProperty ("polar_glitch"))    polar.glitchKick    = (bool) st.getProperty ("polar_glitch");
    if (st.hasProperty ("polar_reticle"))   polar.showReticle   = (bool) st.getProperty ("polar_reticle");

    if (st.hasProperty ("deck_carrier"))    deck.carrier        = juce::jlimit (0, 2, (int) st.getProperty ("deck_carrier"));
    if (st.hasProperty ("deck_spin"))       deck.spinMode       = juce::jlimit (0, 2, (int) st.getProperty ("deck_spin"));
    if (st.hasProperty ("deck_color"))      deck.colorMode      = juce::jlimit (0, 2, (int) st.getProperty ("deck_color"));
    if (st.hasProperty ("deck_bass"))       deck.bassPulseAmt   = (float) juce::jlimit (0.0, 1.0, (double) st.getProperty ("deck_bass"));
    if (st.hasProperty ("deck_wave"))       deck.showWaveform   = (bool) st.getProperty ("deck_wave");
    if (st.hasProperty ("deck_counter"))    deck.showCounter    = (bool) st.getProperty ("deck_counter");
    if (st.hasProperty ("deck_label"))      deck.showLabel      = (bool) st.getProperty ("deck_label");

    if (st.hasProperty ("beat_style"))      beat.style          = juce::jlimit (0, 2, (int) st.getProperty ("beat_style"));
    if (st.hasProperty ("beat_color"))      beat.colorMode      = juce::jlimit (0, 2, (int) st.getProperty ("beat_color"));
    if (st.hasProperty ("beat_clock"))      beat.beatClock      = juce::jlimit (0, 2, (int) st.getProperty ("beat_clock"));
    if (st.hasProperty ("beat_sens"))       beat.sensitivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("beat_sens"));
    if (st.hasProperty ("beat_decay"))      beat.decaySpeed     = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("beat_decay"));
    if (st.hasProperty ("beat_labels"))     beat.showLabels     = (bool) st.getProperty ("beat_labels");
    if (st.hasProperty ("beat_flash"))      beat.showFlash      = (bool) st.getProperty ("beat_flash");

    if (st.hasProperty ("glyph_mode"))      glyph.mode          = juce::jlimit (0, 3, (int) st.getProperty ("glyph_mode"));
    if (st.hasProperty ("glyph_source"))    glyph.source        = juce::jlimit (0, 3, (int) st.getProperty ("glyph_source"));
    if (st.hasProperty ("glyph_color"))     glyph.colorMode     = juce::jlimit (0, 5, (int) st.getProperty ("glyph_color"));
    if (st.hasProperty ("glyph_cell"))      glyph.cellSizePx    = juce::jlimit (7, 20, (int) st.getProperty ("glyph_cell"));
    if (st.hasProperty ("glyph_glitch"))    glyph.glitchAmount  = (float) juce::jlimit (0.0, 1.0, (double) st.getProperty ("glyph_glitch"));
    if (st.hasProperty ("glyph_speed"))     glyph.speedScale    = (float) juce::jlimit (0.3, 2.4, (double) st.getProperty ("glyph_speed"));
    if (st.hasProperty ("glyph_grid"))      glyph.showGrid      = (bool) st.getProperty ("glyph_grid");

    syncSubscriptions();
    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
