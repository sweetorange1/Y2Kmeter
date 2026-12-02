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
    constexpr int kPolarBarChoices[4]  = { 32, 48, 64, 96 };
    constexpr int kRosePetalChoices[3] = { 3, 5, 8 };
    constexpr int kTunnelSideChoices[3]= { 6, 8, 12 };
    constexpr int kKaleidoFoldChoices[3]= { 6, 8, 12 };

    struct Vec3 { float x, y, z; };
    struct Vec4 { float x, y, z, w; };

    enum class CraftSkin
    {
        pixelXP = 0,
        chrome  = 1,
        modern  = 2,
        glass   = 3,
        neon    = 4,
        crt     = 5
    };

    inline CraftSkin activeCraftSkin() noexcept
    {
        switch (PinkXP::getSkinTokens().frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome: return CraftSkin::chrome;
            case PinkXP::FrameStyle::modernStudio:   return CraftSkin::modern;
            case PinkXP::FrameStyle::frostedGlass:   return CraftSkin::glass;
            case PinkXP::FrameStyle::neonTube:       return CraftSkin::neon;
            case PinkXP::FrameStyle::crtPhosphor:    return CraftSkin::crt;
            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::chromaNone:
            default:                                 return CraftSkin::pixelXP;
        }
    }

    inline Vec3 rotate3D (Vec3 p, float rx, float ry, float rz) noexcept
    {
        const float cx = std::cos (rx), sx = std::sin (rx);
        const float cy = std::cos (ry), sy = std::sin (ry);
        const float cz = std::cos (rz), sz = std::sin (rz);
        const float y1 = p.y * cx - p.z * sx;
        const float z1 = p.y * sx + p.z * cx;
        const float x2 = p.x * cy + z1 * sy;
        const float z2 = -p.x * sy + z1 * cy;
        const float x3 = x2 * cz - y1 * sz;
        const float y3 = x2 * sz + y1 * cz;
        return { x3, y3, z2 };
    }

    inline float polarDbToNorm (float linMag, float freqNorm) noexcept
    {
        const float db = 20.0f * std::log10 (juce::jmax (1e-6f, linMag)) + freqNorm * 12.0f;
        return juce::jlimit (0.0f, 1.0f, (db + 68.0f) / 56.0f);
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

    inline float quantizePx (float v, bool snap) noexcept
    {
        return snap ? std::floor (v) + 0.5f : v;
    }

    // Orthogonal Skin-crafted line primitive:
    //   pixelXP : sharp quantized stroke + crisp dark shadow
    //   chrome  : dark forged edge + bright specular silver spine
    //   modern  : slim anti-aliased hairline
    //   glass   : soft translucent outer sheen + bright crystal ridge
    //   neon    : double-pass neon bloom + white-hot incandescent core
    //   crt     : phosphor beam bloom + crisp high-intensity trace
    inline void appendCraftStroke (std::vector<float>& v,
                                   float x0, float y0, float x1, float y1,
                                   float halfWidth,
                                   juce::Colour col,
                                   juce::Rectangle<float> clip,
                                   CraftSkin skin,
                                   bool chromaKey)
    {
        if (col.getFloatAlpha() <= 0.004f)
            return;

        switch (skin)
        {
            case CraftSkin::pixelXP:
            {
                const float px0 = quantizePx (x0, true), py0 = quantizePx (y0, true);
                const float px1 = quantizePx (x1, true), py1 = quantizePx (y1, true);
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, px0 + 1.5f, py0 + 1.5f, px1 + 1.5f, py1 + 1.5f,
                                                 halfWidth * 0.95f,
                                                 juce::Colours::black.withAlpha (col.getFloatAlpha() * 0.34f), clip);
                y2k::lab::appendClippedLine (v, px0, py0, px1, py1, juce::jmax (0.85f, halfWidth * 1.05f), col, clip);
                break;
            }
            case CraftSkin::chrome:
            {
                const auto darkEdge = PinkXP::dark.withAlpha (col.getFloatAlpha() * 0.55f);
                const auto sheen    = col.interpolatedWith (PinkXP::hl, 0.52f);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.45f, darkEdge, clip);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 0.92f, col, clip);
                y2k::lab::appendClippedLine (v, x0 - 0.5f, y0 - 0.5f, x1 - 0.5f, y1 - 0.5f,
                                             juce::jmax (0.35f, halfWidth * 0.40f), sheen, clip);
                break;
            }
            case CraftSkin::modern:
            {
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.45f, halfWidth * 0.80f), col, clip);
                break;
            }
            case CraftSkin::glass:
            {
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 2.35f,
                                                 col.withMultipliedAlpha (0.20f), clip);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.05f, col.withMultipliedAlpha (0.84f), clip);
                y2k::lab::appendClippedLine (v, x0 - 0.6f, y0 - 0.6f, x1 - 0.6f, y1 - 0.6f,
                                             juce::jmax (0.35f, halfWidth * 0.38f),
                                             juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.45f), clip);
                break;
            }
            case CraftSkin::neon:
            {
                if (! chromaKey)
                {
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 3.1f, col.withMultipliedAlpha (0.16f), clip);
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.8f, col.withMultipliedAlpha (0.38f), clip);
                }
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 0.95f, col, clip);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.35f, halfWidth * 0.42f),
                                             PinkXP::Craft::adaptiveNeonCore (col, 0.72f), clip);
                break;
            }
            case CraftSkin::crt:
            {
                const float px0 = quantizePx (x0, true), py0 = quantizePx (y0, true);
                const float px1 = quantizePx (x1, true), py1 = quantizePx (y1, true);
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, px0, py0, px1, py1, halfWidth * 2.25f,
                                                 col.withMultipliedAlpha (0.26f), clip);
                y2k::lab::appendClippedLine (v, px0, py0, px1, py1, juce::jmax (0.60f, halfWidth * 0.82f),
                                             PinkXP::Craft::adaptiveNeonCore (col, 0.45f), clip);
                break;
            }
        }
    }

    // Orthogonal Skin-crafted node/vertex/particle primitive
    inline void appendCraftNode (std::vector<float>& v,
                                 float x, float y, float radius,
                                 juce::Colour col,
                                 juce::Rectangle<float> clip,
                                 CraftSkin skin,
                                 bool chromaKey)
    {
        if (radius <= 0.3f || col.getFloatAlpha() <= 0.004f)
            return;

        switch (skin)
        {
            case CraftSkin::pixelXP:
            {
                const float s = std::floor (juce::jmax (2.0f, radius * 2.0f));
                const float px = std::floor (x - s * 0.5f);
                const float py = std::floor (y - s * 0.5f);
                if (! chromaKey)
                    y2k::lab::appendClippedQuad (v, { px + 1.5f, py + 1.5f, s, s }, clip,
                                                 juce::Colours::black.withAlpha (col.getFloatAlpha() * 0.40f));
                y2k::lab::appendClippedQuad (v, { px, py, s, s }, clip, col);
                if (s >= 3.0f)
                    y2k::lab::appendClippedQuad (v, { px, py, juce::jmax (1.0f, s * 0.45f), 1.0f }, clip,
                                                 PinkXP::hl.withAlpha (col.getFloatAlpha() * 0.65f));
                break;
            }
            case CraftSkin::chrome:
            {
                y2k::lab::appendClippedDisc (v, x, y, radius * 1.12f, PinkXP::dark.withAlpha (col.getFloatAlpha() * 0.72f), clip, 10);
                y2k::lab::appendClippedDisc (v, x, y, radius * 0.90f, col, clip, 10);
                y2k::lab::appendClippedDisc (v, x - radius * 0.28f, y - radius * 0.28f,
                                             juce::jmax (0.8f, radius * 0.36f),
                                             PinkXP::hl.withAlpha (col.getFloatAlpha() * 0.90f), clip, 8);
                break;
            }
            case CraftSkin::modern:
            {
                y2k::lab::appendClippedDisc (v, x, y, radius * 0.85f, col, clip, 10);
                break;
            }
            case CraftSkin::glass:
            {
                if (! chromaKey)
                    y2k::lab::appendClippedDisc (v, x, y, radius * 1.65f, col.withMultipliedAlpha (0.20f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, radius * 1.05f, col.withMultipliedAlpha (0.68f), clip, 12);
                y2k::lab::appendClippedCircleOutline (v, x, y, radius * 1.05f, 0.9f,
                                                      juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.55f), clip, 12);
                y2k::lab::appendClippedDisc (v, x - radius * 0.30f, y - radius * 0.30f,
                                             juce::jmax (0.7f, radius * 0.30f),
                                             juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.78f), clip, 8);
                break;
            }
            case CraftSkin::neon:
            {
                if (! chromaKey)
                    y2k::lab::appendClippedDisc (v, x, y, radius * 2.15f, col.withMultipliedAlpha (0.22f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, radius * 1.10f, col, clip, 10);
                y2k::lab::appendClippedDisc (v, x, y, juce::jmax (0.9f, radius * 0.55f),
                                             PinkXP::Craft::adaptiveNeonCore (col, 0.82f), clip, 8);
                break;
            }
            case CraftSkin::crt:
            {
                const float px = std::floor (x), py = std::floor (y);
                if (! chromaKey)
                    y2k::lab::appendClippedDisc (v, px, py, radius * 1.60f, col.withMultipliedAlpha (0.28f), clip, 8);
                const float h = juce::jmax (1.2f, radius * 0.85f);
                y2k::lab::appendClippedQuad (v, { px - h, py - 0.6f, h * 2.0f, 1.2f }, clip, PinkXP::Craft::adaptiveNeonCore (col, 0.55f));
                y2k::lab::appendClippedQuad (v, { px - 0.6f, py - h, 1.2f, h * 2.0f }, clip, PinkXP::Craft::adaptiveNeonCore (col, 0.55f));
                break;
            }
        }
    }

    // Diamond helper (used by Prism Kaleido, Chrome rivets & Theme motifs)
    inline void appendDiamond (std::vector<float>& v, float cx, float cy, float rx, float ry,
                               juce::Colour c, juce::Rectangle<float> clip)
    {
        const auto top = y2k::lab::makeColorVert (cx, cy - ry, c);
        const auto rgt = y2k::lab::makeColorVert (cx + rx, cy, c);
        const auto bot = y2k::lab::makeColorVert (cx, cy + ry, c);
        const auto lft = y2k::lab::makeColorVert (cx - rx, cy, c);
        y2k::lab::appendClippedTri (v, top, rgt, bot, clip);
        y2k::lab::appendClippedTri (v, top, bot, lft, clip);
    }
}

// ==========================================================
// Lifecycle & Curated Random Spawn
// ==========================================================
VisualStageModule::VisualStageModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::visualStage),
      hub (h)
{
    setTitleText ("Polar Radar");
    setDefaultSize (420, 320);
    setControlPanelEnabled (true);

    initSimulationBuffers();
    applyRandomCuratedPreset();

    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.retain (AnalyserHub::Kind::Phase);
    hub.addFrameListener (this);
}

VisualStageModule::~VisualStageModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Phase);
    hub.release (AnalyserHub::Kind::Oscilloscope);
    hub.release (AnalyserHub::Kind::Spectrum);
}

void VisualStageModule::initSimulationBuffers()
{
    sonarGrid.assign ((size_t) (kSonarSlots * kSonarRings), 0.0f);

    for (int i = 0; i < kTunnelRings; ++i)
    {
        auto& ring = tunnelRings[(size_t) i];
        ring.z     = (float) (i + 1) / (float) kTunnelRings;
        ring.twist = (float) i * 0.14f;
        ring.kick  = 0.0f;
        ring.bins.fill (0.0f);
    }

    for (int i = 0; i < kMaxParticles; ++i)
    {
        const uint32_t h1 = fastHash ((uint32_t) (i * 2654435761u + 17u));
        const uint32_t h2 = fastHash (h1 ^ 0x9E3779B9u);
        auto& p = particles[(size_t) i];
        p.angle      = ((float) (h1 & 0xFFFFu) / 65535.0f) * y2k::lab::kTwoPi;
        const float shell = (float) (i % 3) * 0.24f + 0.18f;
        p.baseRadius = juce::jlimit (0.14f, 0.90f, shell + ((float) (h2 & 0xFFu) / 255.0f) * 0.22f);
        p.radius01   = p.baseRadius;
        p.angularVel = (0.28f + ((float) ((h2 >> 8) & 0xFFu) / 255.0f) * 0.85f) * (((i & 1) == 0) ? 1.0f : -0.75f);
        p.radialVel  = 0.0f;
        p.size       = 1.7f + ((float) ((h2 >> 16) & 0xFFu) / 255.0f) * 2.6f;
        p.bandIdx    = (i * kMaxBars) / kMaxParticles;
        p.energy     = 0.0f;
        p.hasPrev    = false;
    }

    for (auto& rt : roseTrails)
    {
        rt.alpha = 0.0f;
        rt.wave.fill (0.0f);
    }
}

void VisualStageModule::applyRandomCuratedPreset()
{
    // 12 curated flagship combinations across all 8 polar visual modes.
    // All default to Theme or Dual Accent so switching Y2KMeter Themes
    // immediately transforms every newly spawned Polar Radar!
    struct CuratedPreset
    {
        int mode;
        int wireShape;
        int mirrorMode;
        int foldsIdx;
        int barCountIdx;
        int colorMode;
    };

    static constexpr CuratedPreset kCurated[] = {
        { 0, 0, 0, 1, 2, 0 }, // Orbital Ring: Mirrored, 64, Theme
        { 0, 0, 2, 1, 1, 1 }, // Orbital Ring: Stereo L|R, 48, Dual Accent
        { 1, 0, 0, 1, 2, 0 }, // Sonic Sonar: Theme
        { 2, 0, 0, 1, 2, 1 }, // Wireframe 3D: Icosahedron, Dual Accent
        { 2, 1, 0, 1, 2, 0 }, // Wireframe 3D: 4D Hypercube, Theme
        { 3, 0, 0, 1, 2, 1 }, // Polar Wave: Dual Accent
        { 4, 0, 0, 1, 2, 0 }, // Lissajous Rose: 5-Petal, Theme
        { 4, 0, 0, 2, 3, 1 }, // Lissajous Rose: 8-Petal, Dual Accent
        { 5, 0, 0, 1, 2, 0 }, // Vortex Tunnel: Octagon, Theme
        { 5, 0, 0, 2, 3, 1 }, // Vortex Tunnel: 12-Gon, Dual Accent
        { 6, 0, 0, 1, 2, 1 }, // Gravity Nebula: 64 satellites, Dual Accent
        { 7, 0, 0, 1, 2, 0 }  // Prism Kaleido: 8-Fold, Theme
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

            if (kCount > 1 && bag.back() == lastPicked)
                std::swap (bag.back(), bag.front());
        }
        pick = bag.back();
        bag.pop_back();
        lastPicked = pick;
    }

    const auto& p = kCurated[juce::jlimit (0, kCount - 1, pick)];
    mode        = p.mode;
    wireShape   = p.wireShape;
    mirrorMode  = p.mirrorMode;
    foldsIdx    = p.foldsIdx;
    barCountIdx = p.barCountIdx;
    colorMode   = p.colorMode;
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
// Orthogonal Theme + Skin Colour Sampling
// ==========================================================
juce::Colour VisualStageModule::sampleColor (float t, float alpha) const noexcept
{
    const float u = juce::jlimit (0.0f, 1.0f, t);
    const auto skin = activeCraftSkin();
    const bool dark = y2k::lab::isDarkCanvas();

    juce::Colour c;
    if (colorMode == 0)
    {
        // Theme mode: rich OKLab ramp infused with secondary theme accent2
        const float mapped = dark ? (0.16f + u * 0.84f) : (0.88f - u * 0.68f);
        const auto rampC = PinkXP::sampleChartRamp (juce::jlimit (0.0f, 1.0f, mapped));
        const auto secC  = y2k::lab::secondaryAccent();
        // Smoothly weave theme secondary accent into high-register highlights
        const float secMix = (u > 0.55f) ? ((u - 0.55f) / 0.45f) * 0.42f : 0.0f;
        c = PinkXP::Craft::interpolateVivid (rampC, secC, secMix);
    }
    else
    {
        const int idx = juce::jlimit (1, 4, colorMode);
        c = y2k::lab::sampleStudioColour (idx, u, 1.0f);
    }

    // Orthogonal Skin optical character
    switch (skin)
    {
        case CraftSkin::chrome:
            if (u > 0.68f)
                c = c.interpolatedWith (PinkXP::hl, (u - 0.68f) / 0.32f * 0.45f);
            break;
        case CraftSkin::glass:
            c = c.interpolatedWith (juce::Colours::white, dark ? 0.14f : 0.08f);
            break;
        case CraftSkin::neon:
            c = c.withMultipliedSaturation (1.14f);
            if (u > 0.72f)
                c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.72f) / 0.28f * 0.55f);
            break;
        case CraftSkin::crt:
            if (u > 0.76f)
                c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.76f) / 0.24f * 0.50f);
            break;
        case CraftSkin::pixelXP:
        case CraftSkin::modern:
        default:
            break;
    }

    return c.withMultipliedAlpha (juce::jlimit (0.0f, 1.0f, alpha));
}

// ==========================================================
// Real-Time Frame Analysis & Simulation (All 8 Modes)
// ==========================================================
void VisualStageModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    const float dt = frame.dtSec;
    simTime += dt;

    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    hub.getSpectrumMagnitudesBlendedLR (specL, specR, nBars, 28.0f, 18000.0f, false, y2k::fscale::Scale::log);

    const float atk = 1.0f - std::exp (-dt * 30.0f);
    const float rel = 1.0f - std::exp (-dt * 11.0f);
    const float pkFall = dt * 0.42f;
    float bSum = 0.0f, mSum = 0.0f, hSum = 0.0f;
    int   bCnt = 0,    mCnt = 0,    hCnt = 0;

    for (int i = 0; i < nBars; ++i)
    {
        const float u  = (float) i / (float) juce::jmax (1, nBars - 1);
        const float cL = juce::jlimit (0.0f, 1.0f, (i < specL.size() ? polarDbToNorm (specL[i], u) : 0.0f) * reactivity);
        const float cR = juce::jlimit (0.0f, 1.0f, (i < specR.size() ? polarDbToNorm (specR[i], u) : 0.0f) * reactivity);
        barValL[(size_t) i] += (cL - barValL[(size_t) i]) * (cL > barValL[(size_t) i] ? atk : rel);
        barValR[(size_t) i] += (cR - barValR[(size_t) i]) * (cR > barValR[(size_t) i] ? atk : rel);
        peakValL[(size_t) i] = juce::jmax (barValL[(size_t) i], juce::jmax (0.0f, peakValL[(size_t) i] - pkFall));
        peakValR[(size_t) i] = juce::jmax (barValR[(size_t) i], juce::jmax (0.0f, peakValR[(size_t) i] - pkFall));

        const float avg = 0.5f * (barValL[(size_t) i] + barValR[(size_t) i]);
        if (u < 0.22f)      { bSum += avg; ++bCnt; }
        else if (u < 0.65f) { mSum += avg; ++mCnt; }
        else                { hSum += avg; ++hCnt; }
    }

    bassEnergy  = bCnt > 0 ? (bSum / (float) bCnt) : 0.0f;
    midEnergy   = mCnt > 0 ? (mSum / (float) mCnt) : 0.0f;
    highEnergy  = hCnt > 0 ? (hSum / (float) hCnt) : 0.0f;
    stereoWidth = frame.has (AnalyserHub::Kind::Phase) ? frame.phase.width : 0.35f;
    correlation = frame.has (AnalyserHub::Kind::Phase) ? frame.phase.correlation : 0.5f;

    const float bassDelta = bassEnergy - prevBass;
    prevBass = bassEnergy;
    bool kickTriggered = false;
    if (bassDelta > 0.10f && bassEnergy > 0.38f && bassPulse < 0.58f)
    {
        kickTriggered = true;
        bassPulse = 1.0f;
        shockwaves[(size_t) nextShockwave] = { 0.02f, 0.94f };
        nextShockwave = (nextShockwave + 1) % kMaxShockwaves;
        if (glitchKick && bassDelta > 0.12f)
            glitchTimer = 0.15f;
    }
    bassPulse  *= std::exp (-dt * 8.2f);
    glitchTimer = juce::jmax (0.0f, glitchTimer - dt);

    for (auto& sw : shockwaves)
    {
        if (sw.alpha > 0.01f)
        {
            sw.radius01 += dt * 1.15f;
            sw.alpha    *= std::exp (-dt * 3.3f);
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
            waveSamples[(size_t) i]  += (frame.oscL[(size_t) idx] * reactivity - waveSamples[(size_t) i])  * 0.55f;
            waveSamplesR[(size_t) i] += (frame.oscR[(size_t) idx] * reactivity - waveSamplesR[(size_t) i]) * 0.55f;
        }
    }

    const float speedMul = 0.30f + rotationSpeed * 1.75f;
    phaseAngle = std::fmod (phaseAngle + dt * speedMul * (0.65f + bassEnergy * 0.85f), y2k::lab::kTwoPi);

    // 3D/4D orbit inertia (Mode 2)
    if (! draggingInteractive)
    {
        velX *= std::exp (-dt * 3.5f);
        velY *= std::exp (-dt * 3.5f);
        rotX += dt * (0.28f * speedMul + velX);
        rotY += dt * (0.48f * speedMul * (1.0f + bassPulse * 1.4f) + velY);
        rotZ += dt * (0.14f * speedMul);
        rotW += dt * (0.36f * speedMul * (0.5f + stereoWidth * 1.4f));
        roseWarpX *= std::exp (-dt * 1.8f);
        roseWarpY *= std::exp (-dt * 1.8f);
        attractorStrength *= std::exp (-dt * 3.2f);
    }

    // Mode 1: Sonic Sonar persistence sweep
    if (mode == (int) Mode::sonicSonar)
    {
        sonarAngle = std::fmod (sonarAngle + dt * (0.85f + rotationSpeed * 2.4f), y2k::lab::kTwoPi);
        const float decay = std::exp (-dt * (activeCraftSkin() == CraftSkin::crt ? 0.48f : 0.72f));
        for (float& cell : sonarGrid) cell *= decay;
        const int curSlot = juce::jlimit (0, kSonarSlots - 1,
                                          (int) ((sonarAngle / y2k::lab::kTwoPi) * (float) kSonarSlots));
        if (lastSonarSlot < 0) lastSonarSlot = curSlot;
        int s = lastSonarSlot;
        for (int step = 0; step < 8; ++step)
        {
            for (int r = 0; r < kSonarRings; ++r)
            {
                const int bIdx = juce::jlimit (0, nBars - 1, (r * nBars) / kSonarRings);
                const float val = 0.5f * (barValL[(size_t) bIdx] + barValR[(size_t) bIdx]);
                if (val > 0.10f)
                    sonarGrid[(size_t) (s * kSonarRings + r)] =
                        juce::jmax (sonarGrid[(size_t) (s * kSonarRings + r)], val);
            }
            if (s == curSlot) break;
            s = (s + 1) % kSonarSlots;
        }
        lastSonarSlot = curSlot;
    }
    // Mode 4: Lissajous Rose trailing harmonic echoes
    else if (mode == (int) Mode::lissajousRose)
    {
        for (auto& rt : roseTrails)
            rt.alpha *= std::exp (-dt * 3.0f);

        roseTrailAccum += dt * (10.0f + rotationSpeed * 8.0f);
        if (roseTrailAccum >= 1.0f)
        {
            roseTrailAccum = 0.0f;
            auto& dst = roseTrails[(size_t) roseTrailWrite];
            dst.phase = phaseAngle;
            dst.morph = stereoWidth * 0.85f + midEnergy * 0.45f;
            dst.gain  = 0.25f + bassEnergy * 0.65f + highEnergy * 0.35f;
            dst.alpha = 0.85f;
            for (int i = 0; i < kRosePts; ++i)
            {
                const int wi = (i * 128) / kRosePts;
                dst.wave[(size_t) i] = 0.5f * (waveSamples[(size_t) wi] + waveSamplesR[(size_t) wi]);
            }
            roseTrailWrite = (roseTrailWrite + 1) % kRoseTrailCount;
        }
    }
    // Mode 5: Vortex Tunnel 3D flight
    else if (mode == (int) Mode::vortexTunnel)
    {
        const float flySpeed = dt * (0.26f + rotationSpeed * 0.52f + bassEnergy * 0.38f + bassPulse * 0.22f);
        for (auto& ring : tunnelRings)
        {
            ring.z -= flySpeed;
            ring.twist += dt * (0.18f * speedMul * (0.6f + stereoWidth));
            if (ring.z <= 0.03f)
            {
                ring.z += 1.0f;
                ring.twist = phaseAngle * 0.65f;
                ring.kick  = kickTriggered ? 1.0f : bassPulse;
                for (int b = 0; b < kTunnelBins; ++b)
                {
                    const int src = juce::jlimit (0, nBars - 1, (b * nBars) / kTunnelBins);
                    ring.bins[(size_t) b] = 0.5f * (barValL[(size_t) src] + barValR[(size_t) src]);
                }
            }
        }
    }
    // Mode 6: Gravity Nebula orbital physics
    else if (mode == (int) Mode::gravityNebula)
    {
        const int activeN = juce::jlimit (36, kMaxParticles, nBars);
        for (int i = 0; i < activeN; ++i)
        {
            auto& p = particles[(size_t) i];
            const int b = juce::jlimit (0, nBars - 1, (i * nBars) / activeN);
            const float e = 0.5f * (barValL[(size_t) b] + barValR[(size_t) b]);
            p.energy += (e - p.energy) * (1.0f - std::exp (-dt * 18.0f));

            const float wMul = (0.35f + rotationSpeed * 1.35f) * (0.65f + p.energy * 1.45f);
            p.angle = std::fmod (p.angle + p.angularVel * wMul * dt + y2k::lab::kTwoPi, y2k::lab::kTwoPi);

            if (kickTriggered && (i % 3 == 0))
                p.radialVel += 0.55f + bassEnergy * 0.65f;

            const float targetR = juce::jlimit (0.12f, 0.94f, p.baseRadius + (p.energy - 0.25f) * 0.28f);
            const float spring  = (targetR - p.radius01) * 7.5f;
            p.radialVel = (p.radialVel + spring * dt) * std::exp (-dt * 4.2f);
            p.radius01  = juce::jlimit (0.08f, 0.98f, p.radius01 + p.radialVel * dt);
        }
    }

    if (wantsGlSnapshot())
        buildGlSnapshot();

    if (! requestGlFrameOnly())
        repaintFrameContent();
}

// ==========================================================
// Orthogonal Skin x Theme Reticle, Motif & Core Hub
// ==========================================================
void VisualStageModule::drawThemeBezelMotifs (std::vector<float>& v,
                                              float cx, float cy, float radius,
                                              juce::Colour col,
                                              juce::Rectangle<float> clip) const
{
    const auto pat = PinkXP::getCurrentTheme().desktopPattern;
    const auto accentA = y2k::lab::primaryAccent();
    const float baseSz = juce::jlimit (2.4f, 5.4f, radius * 0.036f);

    auto drawMotif = [&] (float mx, float my, float sz, juce::Colour mc)
    {
        switch (pat)
        {
            case PinkXP::DesktopPattern::pixelStars:
                y2k::lab::appendClippedQuad (v, { mx - sz * 1.25f, my - 0.8f, sz * 2.5f, 1.6f }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - 0.8f, my - sz * 1.25f, 1.6f, sz * 2.5f }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - 1.2f, my - 1.2f, 2.4f, 2.4f }, clip, PinkXP::hl.withAlpha (mc.getFloatAlpha()));
                break;
            case PinkXP::DesktopPattern::hearts:
                y2k::lab::appendBitmapGlyph (v, 43, { mx - sz, my - sz, sz * 2.0f, sz * 2.0f }, mc, clip);
                break;
            case PinkXP::DesktopPattern::pixelFlower:
            {
                const float d = sz * 0.65f;
                const float p = juce::jmax (1.4f, sz * 0.46f);
                y2k::lab::appendClippedQuad (v, { mx - d - p * 0.5f, my - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx + d - p * 0.5f, my - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - p * 0.5f, my - d - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - p * 0.5f, my + d - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - p * 0.4f, my - p * 0.4f, p * 0.8f, p * 0.8f }, clip,
                                             PinkXP::hl.withAlpha (mc.getFloatAlpha()));
                break;
            }
            case PinkXP::DesktopPattern::bubbles:
                y2k::lab::appendClippedCircleOutline (v, mx, my, sz * 0.90f, 1.1f, mc, clip, 12);
                y2k::lab::appendClippedDisc (v, mx - sz * 0.28f, my - sz * 0.28f, sz * 0.28f,
                                             PinkXP::hl.withAlpha (mc.getFloatAlpha() * 0.90f), clip, 6);
                break;
            case PinkXP::DesktopPattern::bigDots:
                y2k::lab::appendClippedDisc (v, mx, my, sz * 0.85f, mc, clip, 10);
                break;
            case PinkXP::DesktopPattern::checker:
            {
                const float h = sz * 0.58f;
                y2k::lab::appendClippedQuad (v, { mx - h, my - h, h, h }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx, my, h, h }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx, my - h, h, h }, clip, accentA.withAlpha (mc.getFloatAlpha() * 0.45f));
                break;
            }
            case PinkXP::DesktopPattern::diagStripes:
                y2k::lab::appendClippedLine (v, mx - sz, my + sz * 0.7f, mx + sz * 0.3f, my - sz * 0.7f, 1.0f, mc, clip);
                y2k::lab::appendClippedLine (v, mx - sz * 0.3f, my + sz * 0.7f, mx + sz, my - sz * 0.7f, 1.0f, mc, clip);
                break;
            case PinkXP::DesktopPattern::zigzag:
                y2k::lab::appendClippedLine (v, mx - sz, my + sz * 0.45f, mx, my - sz * 0.55f, 0.95f, mc, clip);
                y2k::lab::appendClippedLine (v, mx, my - sz * 0.55f, mx + sz, my + sz * 0.45f, 0.95f, mc, clip);
                break;
            case PinkXP::DesktopPattern::crossHatch:
                y2k::lab::appendClippedLine (v, mx - sz * 0.8f, my - sz * 0.8f, mx + sz * 0.8f, my + sz * 0.8f, 0.8f, mc, clip);
                y2k::lab::appendClippedLine (v, mx + sz * 0.8f, my - sz * 0.8f, mx - sz * 0.8f, my + sz * 0.8f, 0.8f, mc, clip);
                break;
            case PinkXP::DesktopPattern::scanGrid:
            default:
                appendDiamond (v, mx, my, sz * 0.78f, sz * 0.78f, mc, clip);
                break;
        }
    };

    // 1. Four diagonal bezel anchor emblems (pulse subtly on kicks)
    const float anchorSz = baseSz * (1.0f + bassPulse * 0.32f);
    for (int i = 0; i < 4; ++i)
    {
        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kPi * 0.5f) + y2k::lab::kPi * 0.25f;
        drawMotif (cx + std::cos (a) * radius, cy + std::sin (a) * radius, anchorSz, col);
    }

    // 2. Audio-reactive orbiting Theme Signature Halo (8 drifting micro-motifs in outer ring)
    const float haloEnergy = juce::jlimit (0.0f, 1.0f, highEnergy * 0.7f + midEnergy * 0.4f + bassPulse * 0.5f);
    for (int i = 0; i < 8; ++i)
    {
        const float dir = (i % 2 == 0) ? 0.32f : -0.24f;
        const float a = (float) i * (y2k::lab::kTwoPi / 8.0f) + phaseAngle * dir;
        const float twinkle = 0.5f + 0.5f * std::sin (simTime * (2.2f + (float) (i % 3) * 0.9f) + (float) i * 1.7f);
        const float rOff = radius * (0.86f + 0.16f * twinkle + bassPulse * 0.06f);
        const float s = baseSz * (0.55f + 0.55f * twinkle * (0.5f + haloEnergy * 0.7f));
        const float ma = (0.16f + 0.48f * twinkle * (0.35f + haloEnergy * 0.85f)) * col.getFloatAlpha();
        const auto mc = (i % 2 == 0) ? col.withAlpha (ma) : accentA.withAlpha (ma);
        drawMotif (cx + std::cos (a) * rOff, cy + std::sin (a) * rOff, s, mc);
    }
}

void VisualStageModule::drawSkinReticle (std::vector<float>& v,
                                         float cx, float cy, float maxR, float innerR,
                                         juce::Rectangle<float> clip) const
{
    if (PinkXP::isChromaKeySkin() || ! showReticle)
        return;

    const auto skin = activeCraftSkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const auto baseInk = PinkXP::ink.withAlpha (dark ? 0.24f : 0.18f);
    const auto accentA = y2k::lab::primaryAccent();
    const auto accentB = y2k::lab::secondaryAccent();

    switch (skin)
    {
        case CraftSkin::pixelXP:
        {
            // Dotted 8-bit pixel perimeter ring + Y2K 4-corner pixel L-brackets
            const int dots = 48;
            for (int i = 0; i < dots; ++i)
            {
                const float a = (float) i * (y2k::lab::kTwoPi / (float) dots);
                const float x = std::floor (cx + std::cos (a) * maxR * 0.97f);
                const float y = std::floor (cy + std::sin (a) * maxR * 0.97f);
                const float s = (i % 6 == 0) ? 2.5f : 1.5f;
                y2k::lab::appendClippedQuad (v, { x, y, s, s }, clip, (i % 6 == 0) ? accentA.withAlpha (0.48f) : baseInk);
            }
            if (innerR > 10.0f)
            {
                for (int i = 0; i < 32; ++i)
                {
                    const float a = (float) i * (y2k::lab::kTwoPi / 32.0f);
                    y2k::lab::appendClippedQuad (v, { std::floor (cx + std::cos (a) * innerR),
                                                      std::floor (cy + std::sin (a) * innerR), 1.5f, 1.5f }, clip, baseInk);
                }
            }
            // Y2K corner L-brackets
            const float arm = juce::jlimit (6.0f, 12.0f, maxR * 0.10f);
            const auto bCol = accentA.withAlpha (0.42f);
            const float xL = clip.getX() + 5.0f, xR = clip.getRight() - 5.0f;
            const float yT = clip.getY() + 5.0f, yB = clip.getBottom() - 5.0f;
            y2k::lab::appendClippedQuad (v, { xL, yT, arm, 2.0f }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xL, yT, 2.0f, arm }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xR - arm, yT, arm, 2.0f }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xR - 2.0f, yT, 2.0f, arm }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xL, yB - 2.0f, arm, 2.0f }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xL, yB - arm, 2.0f, arm }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xR - arm, yB - 2.0f, arm, 2.0f }, clip, bCol);
            y2k::lab::appendClippedQuad (v, { xR - 2.0f, yB - arm, 2.0f, arm }, clip, bCol);
            break;
        }
        case CraftSkin::chrome:
        {
            // Machined CNC double bezel + 36 watch-dial degree ticks
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.98f, 2.0f, PinkXP::dark.withAlpha (0.36f), clip, 64);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.96f, 1.0f, PinkXP::hl.withAlpha (0.50f), clip, 64);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.2f, PinkXP::hl.withAlpha (0.35f), clip, 48);
            for (int i = 0; i < 36; ++i)
            {
                const float a = (float) i * (y2k::lab::kTwoPi / 36.0f);
                const bool maj = (i % 3 == 0);
                const float r0 = maxR * (maj ? 0.88f : 0.92f);
                y2k::lab::appendClippedLine (v, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                                             cx + std::cos (a) * maxR * 0.96f, cy + std::sin (a) * maxR * 0.96f,
                                             maj ? 0.9f : 0.45f,
                                             maj ? PinkXP::hl.withAlpha (0.48f) : baseInk, clip);
            }
            break;
        }
        case CraftSkin::modern:
        {
            // Minimalist precision studio hairlines + 4 architectural cardinal ticks
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 0.8f, baseInk.withMultipliedAlpha (0.85f), clip, 64);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 0.8f, baseInk.withMultipliedAlpha (0.70f), clip, 56);
            for (int q = 0; q < 4; ++q)
            {
                const float a = (float) q * (y2k::lab::kPi * 0.5f);
                y2k::lab::appendClippedLine (v, cx + std::cos (a) * maxR * 0.92f, cy + std::sin (a) * maxR * 0.92f,
                                             cx + std::cos (a) * maxR * 1.01f, cy + std::sin (a) * maxR * 1.01f,
                                             0.6f, accentA.withAlpha (0.45f), clip);
            }
            break;
        }
        case CraftSkin::glass:
        {
            // Frosted outer halo ring + curved glossy top-left specular dome highlight
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 2.4f, accentA.withAlpha (0.14f), clip, 64);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 0.9f, juce::Colours::white.withAlpha (dark ? 0.34f : 0.55f), clip, 64);
            y2k::lab::appendClippedRingArc (v, cx, cy, maxR * 0.78f, maxR * 0.96f,
                                            -2.45f, -0.72f, 20,
                                            juce::Colours::white.withAlpha (0.01f),
                                            juce::Colours::white.withAlpha (dark ? 0.14f : 0.24f), clip);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.0f, juce::Colours::white.withAlpha (0.28f), clip, 48);
            break;
        }
        case CraftSkin::neon:
        {
            // Rotating dashed cyber HUD arcs + glowing accent ticks
            const int segs = 12;
            const float step = y2k::lab::kTwoPi / (float) segs;
            for (int i = 0; i < segs; ++i)
            {
                const float a0 = phaseAngle * 0.35f + (float) i * step + 0.06f;
                const float a1 = a0 + step * 0.58f;
                const auto arcCol = (i % 2 == 0) ? accentA : accentB;
                y2k::lab::appendClippedRingArc (v, cx, cy, maxR * 0.95f, maxR * 0.99f, a0, a1, 3,
                                                arcCol.withAlpha (0.16f), arcCol.withAlpha (0.42f), clip);
            }
            if (innerR > 10.0f)
            {
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 2.8f, accentA.withAlpha (0.14f), clip, 48);
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.0f, accentA.withAlpha (0.50f), clip, 48);
            }
            break;
        }
        case CraftSkin::crt:
        {
            // Calibrated oscilloscope X/Y graticule crosshair with tick notches
            const auto pCol = sampleColor (0.72f, dark ? 0.32f : 0.24f);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 1.2f, pCol, clip, 60);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 0.9f, pCol.withMultipliedAlpha (0.75f), clip, 48);
            y2k::lab::appendClippedLine (v, cx - maxR, cy, cx + maxR, cy, 0.45f, pCol.withMultipliedAlpha (0.65f), clip);
            y2k::lab::appendClippedLine (v, cx, cy - maxR, cx, cy + maxR, 0.45f, pCol.withMultipliedAlpha (0.65f), clip);
            for (int k = -4; k <= 4; ++k)
            {
                if (k == 0) continue;
                const float off = (float) k * (maxR * 0.22f);
                y2k::lab::appendClippedLine (v, cx + off, cy - 3.5f, cx + off, cy + 3.5f, 0.55f, pCol, clip);
                y2k::lab::appendClippedLine (v, cx - 3.5f, cy + off, cx + 3.5f, cy + off, 0.55f, pCol, clip);
            }
            break;
        }
    }

    // Theme-signature decorative perimeter motifs (hearts / stars / flowers / bubbles / checkers...)
    drawThemeBezelMotifs (v, cx, cy, maxR * 0.97f, accentB.withAlpha (dark ? 0.62f : 0.50f), clip);
}

void VisualStageModule::drawSkinCoreHub (std::vector<float>& v,
                                         float cx, float cy, float coreR,
                                         float energy,
                                         juce::Rectangle<float> clip) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const auto cIn  = sampleColor (0.20f + energy * 0.35f, 0.30f + energy * 0.42f);
    const auto cRim = sampleColor (0.85f, 0.92f);

    switch (skin)
    {
        case CraftSkin::pixelXP:
        {
            // Chunky octagon pixel core + hard offset shadow
            const float s = std::floor (coreR * 1.55f);
            const float px = std::floor (cx - s * 0.5f), py = std::floor (cy - s * 0.5f);
            if (! chromaKey)
                y2k::lab::appendClippedQuad (v, { px + 2.0f, py + 2.0f, s, s }, clip, juce::Colours::black.withAlpha (0.36f));
            y2k::lab::appendClippedQuad (v, { px, py, s, s }, clip, cIn);
            y2k::lab::appendClippedBorder (v, { px, py, s, s }, 2.0f, cRim, clip);
            break;
        }
        case CraftSkin::chrome:
        {
            // Brushed metallic dome with diagonal silver sheen
            y2k::lab::appendClippedDisc (v, cx, cy, coreR, PinkXP::dark.interpolatedWith (cIn, 0.55f), clip, 28);
            y2k::lab::appendClippedRingArc (v, cx, cy, coreR * 0.15f, coreR * 0.92f, -2.35f, -0.80f, 10,
                                            cIn.withAlpha (0.1f), PinkXP::hl.withAlpha (0.55f), clip);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 2.0f, PinkXP::hl.interpolatedWith (cRim, 0.45f), clip, 32);
            break;
        }
        case CraftSkin::modern:
        {
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 0.85f, cIn.withMultipliedAlpha (0.65f), clip, 28);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.2f, cRim, clip, 32);
            break;
        }
        case CraftSkin::glass:
        {
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 1.15f, cIn.withMultipliedAlpha (0.32f), clip, 28);
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 0.88f, cIn.withMultipliedAlpha (0.58f), clip, 28);
            y2k::lab::appendClippedRingArc (v, cx, cy, coreR * 0.45f, coreR * 0.86f, -2.5f, -0.6f, 12,
                                            juce::Colours::white.withAlpha (0.04f), juce::Colours::white.withAlpha (0.48f), clip);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.4f, juce::Colours::white.withAlpha (0.55f), clip, 32);
            break;
        }
        case CraftSkin::neon:
        {
            if (! chromaKey)
                y2k::lab::appendClippedDisc (v, cx, cy, coreR * 1.55f, cRim.withAlpha (0.16f + energy * 0.12f), clip, 28);
            y2k::lab::appendClippedDisc (v, cx, cy, coreR, cIn, clip, 28);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 3.2f, cRim.withAlpha (0.35f), clip, 32);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.3f, PinkXP::Craft::adaptiveNeonCore (cRim, 0.72f), clip, 32);
            break;
        }
        case CraftSkin::crt:
        {
            // Hollow vector phosphor reticle core
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 2.2f, cRim.withAlpha (0.28f), clip, 24);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.0f, PinkXP::Craft::adaptiveNeonCore (cRim, 0.55f), clip, 24);
            y2k::lab::appendClippedLine (v, cx - coreR * 0.5f, cy, cx + coreR * 0.5f, cy, 0.6f, cRim, clip);
            y2k::lab::appendClippedLine (v, cx, cy - coreR * 0.5f, cx, cy + coreR * 0.5f, 0.6f, cRim, clip);
            break;
        }
    }
}

void VisualStageModule::drawSkinCrtScanlines (std::vector<float>& v, juce::Rectangle<float> clip) const
{
    if (PinkXP::isChromaKeySkin() || activeCraftSkin() != CraftSkin::crt)
        return;

    const auto scanCol = juce::Colours::black.withAlpha (y2k::lab::isDarkCanvas() ? 0.22f : 0.08f);
    for (float y = std::floor (clip.getY()); y < clip.getBottom(); y += 3.0f)
        y2k::lab::appendClippedQuad (v, { clip.getX(), y, clip.getWidth(), 1.0f }, clip, scanCol);
}

// ==========================================================
// Mode 0: Orbital Ring (360-deg Spectrum + Skin-Crafted Bars)
// ==========================================================
void VisualStageModule::buildOrbitalRingVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                               float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const float baseR = maxR * (0.41f + bassPulse * 0.05f);
    const float barMaxLen = maxR * 0.52f;

    drawSkinReticle (v, cx, cy, maxR, baseR, clip);

    for (const auto& sw : shockwaves)
    {
        if (sw.alpha > 0.02f)
        {
            const float sr = baseR + sw.radius01 * (maxR - baseR);
            const auto sc = sampleColor (0.90f, sw.alpha * (skin == CraftSkin::neon ? 0.72f : 0.52f));
            y2k::lab::appendClippedCircleOutline (v, cx, cy, sr, skin == CraftSkin::neon ? 2.4f : 1.5f, sc, clip, 48);
        }
    }

    const float coreR = baseR * (0.34f + bassEnergy * 0.34f + bassPulse * 0.14f);
    drawSkinCoreHub (v, cx, cy, coreR, bassEnergy, clip);

    if (glitchKick && glitchTimer > 0.0f)
    {
        const float gs = (glitchTimer / 0.15f) * 6.5f * std::sin (phaseAngle * 23.0f);
        if (std::abs (gs) > 0.6f)
        {
            y2k::lab::appendClippedCircleOutline (v, cx + gs, cy, baseR, 1.4f, y2k::lab::primaryAccent().withAlpha (0.50f), clip, 48);
            y2k::lab::appendClippedCircleOutline (v, cx - gs, cy, baseR, 1.4f, y2k::lab::secondaryAccent().withAlpha (0.50f), clip, 48);
        }
    }

    const float wArc = juce::jlimit (0.08f, 1.0f, stereoWidth) * y2k::lab::kPi * 0.85f;
    y2k::lab::appendClippedRingArc (v, cx, cy, baseR * 0.78f, baseR * 0.86f,
                                    -y2k::lab::kPi * 0.5f - wArc, -y2k::lab::kPi * 0.5f + wArc,
                                    24, sampleColor (0.65f, 0.55f), sampleColor (0.95f, 0.82f), clip);

    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const int totalSlots = (mirrorMode == 1) ? nBars : (nBars * 2);
    const float slotStep = y2k::lab::kTwoPi / (float) totalSlots;
    const float halfArc  = slotStep * (skin == CraftSkin::modern ? 0.28f : 0.37f);

    for (int s = 0; s < totalSlots; ++s)
    {
        float val = 0.0f, pk = 0.0f, colorU = 0.0f;
        if (mirrorMode == 1)
        {
            val = 0.5f * (barValL[(size_t) s] + barValR[(size_t) s]);
            pk  = 0.5f * (peakValL[(size_t) s] + peakValR[(size_t) s]);
            colorU = (float) s / (float) juce::jmax (1, nBars - 1);
        }
        else if (mirrorMode == 0)
        {
            const int idx = (s < nBars) ? s : (totalSlots - 1 - s);
            val = 0.5f * (barValL[(size_t) idx] + barValR[(size_t) idx]);
            pk  = 0.5f * (peakValL[(size_t) idx] + peakValR[(size_t) idx]);
            colorU = (float) idx / (float) juce::jmax (1, nBars - 1);
        }
        else
        {
            const bool rightHalf = (s < nBars);
            const int idx = rightHalf ? s : (totalSlots - 1 - s);
            val = rightHalf ? barValR[(size_t) idx] : barValL[(size_t) idx];
            pk  = rightHalf ? peakValR[(size_t) idx] : peakValL[(size_t) idx];
            colorU = rightHalf ? (0.55f + 0.45f * ((float) idx / (float) juce::jmax (1, nBars - 1)))
                               : (0.45f * (1.0f - (float) idx / (float) juce::jmax (1, nBars - 1)));
        }

        const float a = -y2k::lab::kPi * 0.5f + ((float) s + 0.5f) * slotStep + (mirrorMode == 1 ? phaseAngle : 0.0f);
        const auto cIn  = sampleColor (colorU, 0.55f + 0.45f * val);
        const auto cOut = PinkXP::Craft::adaptiveNeonCore (sampleColor (colorU, 0.96f), 0.35f * val);

        if (skin == CraftSkin::pixelXP)
        {
            // Quantized discrete 8-bit LED segments along each spoke
            constexpr int kCells = 7;
            const int litCells = juce::roundToInt (val * (float) kCells);
            const float cellLen = barMaxLen / (float) kCells;
            for (int k = 0; k < litCells; ++k)
            {
                const float r0 = baseR + 2.0f + (float) k * cellLen;
                const float r1 = r0 + cellLen - 2.0f;
                const auto cc = sampleColor (juce::jlimit (0.0f, 1.0f, colorU * 0.7f + (float) k / (float) kCells * 0.35f), 0.94f);
                y2k::lab::appendClippedRingArc (v, cx, cy, r0, r1, a - halfArc * 0.92f, a + halfArc * 0.92f, 1, cc, cc, clip);
            }
        }
        else if (skin == CraftSkin::chrome)
        {
            // Dual-half machined chrome blade (left bright silver, right dark forged tint)
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a - halfArc, a, 1,
                                            cIn.interpolatedWith (PinkXP::hl, 0.35f), PinkXP::hl.interpolatedWith (cOut, 0.45f), clip);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a, a + halfArc, 1,
                                            PinkXP::dark.interpolatedWith (cIn, 0.55f), cIn, clip);
        }
        else if (skin == CraftSkin::glass)
        {
            // Layered translucent glass wedge + glossy inner highlight shell
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a - halfArc * 1.12f, a + halfArc * 1.12f, 1,
                                            cIn.withMultipliedAlpha (0.35f), cOut.withMultipliedAlpha (0.68f), clip);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 2.0f, rEnd - 1.0f, a - halfArc * 0.45f, a + halfArc * 0.45f, 1,
                                            juce::Colours::white.withAlpha (0.28f), juce::Colours::white.withAlpha (0.62f * val), clip);
        }
        else if (skin == CraftSkin::neon)
        {
            // Wide outer bloom + blazing incandescent center spine
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            if (! chromaKey)
                y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.0f, rEnd + 2.5f, a - halfArc * 1.35f, a + halfArc * 1.35f, 1,
                                                cIn.withMultipliedAlpha (0.14f), cOut.withMultipliedAlpha (0.26f), clip);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a - halfArc * 0.72f, a + halfArc * 0.72f, 1, cIn, cOut, clip);
            if (val > 0.25f)
                y2k::lab::appendClippedLine (v, cx + std::cos (a) * (baseR + 2.0f), cy + std::sin (a) * (baseR + 2.0f),
                                             cx + std::cos (a) * rEnd, cy + std::sin (a) * rEnd,
                                             0.55f, PinkXP::Craft::adaptiveNeonCore (cOut, 0.78f), clip);
        }
        else if (skin == CraftSkin::crt)
        {
            // Crisp vector beam spoke + bright phosphor tip dot
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            appendCraftStroke (v, cx + std::cos (a) * (baseR + 1.5f), cy + std::sin (a) * (baseR + 1.5f),
                               cx + std::cos (a) * rEnd, cy + std::sin (a) * rEnd, 0.9f, cOut, clip, skin, chromaKey);
        }
        else // modern
        {
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, baseR + 2.0f + val * barMaxLen,
                                            a - halfArc, a + halfArc, 2, cIn, cOut, clip);
        }

        // Inner counter-spokes
        if (val > 0.15f)
            y2k::lab::appendClippedRingArc (v, cx, cy, juce::jmax (coreR + 2.0f, baseR - 2.0f - val * baseR * 0.25f), baseR - 1.5f,
                                            a - halfArc * 0.75f, a + halfArc * 0.75f, 1,
                                            cIn.withMultipliedAlpha (0.22f), cIn.withMultipliedAlpha (0.62f), clip);

        // Peak hold cap
        if (pk > 0.06f)
        {
            const float rPk = baseR + 3.8f + pk * barMaxLen;
            if (skin == CraftSkin::pixelXP || skin == CraftSkin::crt)
                appendCraftNode (v, cx + std::cos (a) * rPk, cy + std::sin (a) * rPk, 1.5f, cOut, clip, skin, chromaKey);
            else
                y2k::lab::appendClippedRingArc (v, cx, cy, rPk, rPk + 2.2f, a - halfArc * 0.9f, a + halfArc * 0.9f, 1, cOut, cOut, clip);
        }
    }
}

// ==========================================================
// Mode 1: Sonic Sonar (360-deg Persistence Radar Sweep)
// ==========================================================
void VisualStageModule::buildSonicSonarVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                              float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const float innerR = maxR * 0.12f;

    drawSkinReticle (v, cx, cy, maxR, maxR * 0.50f, clip);
    if (! chromaKey && showReticle)
    {
        const auto gc = sampleColor (0.68f, 0.20f);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.25f, 0.8f, gc, clip, 48);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.75f, 0.8f, gc, clip, 56);
    }

    const int slotStride = (barCountIdx == 0) ? 3 : (barCountIdx == 1 ? 2 : 1);
    const float slotStep = y2k::lab::kTwoPi / (float) kSonarSlots;
    const float ringStep = (maxR - innerR) / (float) kSonarRings;

    for (int s = 0; s < kSonarSlots; s += slotStride)
    {
        const float a = -y2k::lab::kPi * 0.5f + (float) s * slotStep;
        const float arcSpan = slotStep * (float) slotStride * (skin == CraftSkin::pixelXP ? 0.76f : 0.92f);
        for (int r = 0; r < kSonarRings; ++r)
        {
            const float val = sonarGrid[(size_t) (s * kSonarRings + r)];
            if (val < 0.05f) continue;
            const float r0 = innerR + (float) r * ringStep + 1.0f;
            const float rt = (float) r / (float) (kSonarRings - 1);
            const auto col = sampleColor (rt, juce::jlimit (0.0f, 1.0f, val * 0.92f));

            if (skin == CraftSkin::pixelXP)
            {
                const float rm = r0 + ringStep * 0.5f;
                const float px = std::floor (cx + std::cos (a) * rm);
                const float py = std::floor (cy + std::sin (a) * rm);
                const float bs = juce::jmax (2.0f, ringStep * (0.45f + 0.35f * val));
                y2k::lab::appendClippedQuad (v, { px - bs * 0.5f, py - bs * 0.5f, bs, bs }, clip, col);
            }
            else if (skin == CraftSkin::chrome)
            {
                y2k::lab::appendClippedRingArc (v, cx, cy, r0, r0 + ringStep - 1.8f, a, a + arcSpan, 1,
                                                PinkXP::dark.interpolatedWith (col, 0.65f),
                                                col.interpolatedWith (PinkXP::hl, 0.35f * val), clip);
            }
            else if (skin == CraftSkin::glass)
            {
                y2k::lab::appendClippedRingArc (v, cx, cy, r0, r0 + ringStep - 1.2f, a, a + arcSpan, 1,
                                                col.withMultipliedAlpha (0.55f),
                                                col.interpolatedWith (juce::Colours::white, 0.30f).withMultipliedAlpha (0.85f), clip);
            }
            else
            {
                y2k::lab::appendClippedRingArc (v, cx, cy, r0, r0 + ringStep - 1.5f, a, a + arcSpan, 1, col, col, clip);
            }
        }
    }

    const float sweepA = -y2k::lab::kPi * 0.5f + sonarAngle;
    const int fanSteps = (skin == CraftSkin::pixelXP) ? 6 : 14;
    const float fanWidth = (skin == CraftSkin::crt) ? 1.15f : 0.88f;
    for (int i = 0; i < fanSteps; ++i)
    {
        const float t0 = (float) i / (float) fanSteps;
        const float t1 = (float) (i + 1) / (float) fanSteps;
        const auto c = sampleColor (0.85f, t1 * t1 * (skin == CraftSkin::neon ? 0.42f : 0.32f));
        y2k::lab::appendClippedRingArc (v, cx, cy, innerR * 0.3f, maxR,
                                        sweepA - fanWidth * (1.0f - t0), sweepA - fanWidth * (1.0f - t1),
                                        1, c.withMultipliedAlpha (0.35f), c, clip);
    }

    const auto needleCol = PinkXP::Craft::adaptiveNeonCore (sampleColor (0.95f, 1.0f), 0.55f);
    if (glitchKick && glitchTimer > 0.0f)
    {
        const float gAmt = glitchTimer / 0.15f;
        const float gs = gAmt * 0.09f * std::sin (phaseAngle * 23.0f);
        y2k::lab::appendClippedLine (v, cx, cy, cx + std::cos (sweepA + gs) * maxR, cy + std::sin (sweepA + gs) * maxR,
                                     1.2f, y2k::lab::primaryAccent().withAlpha (0.55f * gAmt), clip);
        y2k::lab::appendClippedLine (v, cx, cy, cx + std::cos (sweepA - gs) * maxR, cy + std::sin (sweepA - gs) * maxR,
                                     1.2f, y2k::lab::secondaryAccent().withAlpha (0.55f * gAmt), clip);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * (0.22f + (1.0f - gAmt) * 0.74f), 1.5f,
                                              needleCol.withAlpha (0.52f * gAmt), clip, 48);
    }

    appendCraftStroke (v, cx, cy, cx + std::cos (sweepA) * maxR, cy + std::sin (sweepA) * maxR, 1.5f, needleCol, clip, skin, chromaKey);
    appendCraftNode (v, cx, cy, 4.0f + bassPulse * 2.5f, needleCol, clip, skin, chromaKey);
}

// ==========================================================
// Mode 2: Wireframe 3D/4D (Interactive Drag to Orbit)
// ==========================================================
void VisualStageModule::buildWireframe3DVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                               float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const float scale = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.36f)
                        * (0.90f + bassEnergy * 0.24f + bassPulse * 0.14f);

    drawSkinReticle (v, cx, cy, maxR, 0.0f, clip);

    for (const auto& sw : shockwaves)
        if (sw.alpha > 0.02f)
            y2k::lab::appendClippedCircleOutline (v, cx, cy, scale * (0.65f + sw.radius01 * 0.85f), 1.4f,
                                                  sampleColor (0.85f, sw.alpha * 0.48f), clip, 36);

    std::vector<Vec3> verts3;
    std::vector<std::pair<int, int>> edges;
    std::vector<std::array<int, 3>> faces;
    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    auto bandAt = [&] (int idx) noexcept -> float
    {
        const int b = ((idx % nBars) + nBars) % nBars;
        return 0.5f * (barValL[(size_t) b] + barValR[(size_t) b]);
    };

    if (wireShape == 0) // Icosahedron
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
    else if (wireShape == 1) // 4D Hypercube (Tesseract)
    {
        const float cw = std::cos (rotW), sw = std::sin (rotW);
        const float cw2 = std::cos (rotW * 0.63f), sw2 = std::sin (rotW * 0.63f);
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
    else if (wireShape == 2) // Cyber Torus
    {
        const int kU = (barCountIdx == 0) ? 10 : (barCountIdx == 3 ? 18 : 14);
        const int kV = (barCountIdx == 0) ? 7  : 9;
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
    else // Octa-Core
    {
        const Vec3 baseOct[6] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
        for (int i = 0; i < 6; ++i) { const float s = 1.0f + bandAt (i * 8) * 0.45f; verts3.push_back ({ baseOct[i].x * s, baseOct[i].y * s, baseOct[i].z * s }); }
        for (int i = 0; i < 6; ++i) { const auto in = rotate3D (baseOct[i], -rotX * 2.f, -rotY * 2.f, rotZ * 1.5f); const float s = 0.50f + highEnergy * 0.30f; verts3.push_back ({ in.x * s, in.y * s, in.z * s }); }
        static constexpr int kOE[12][2] = { {0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{1,4},{1,5},{2,4},{4,3},{3,5},{5,2} };
        for (const auto& e : kOE) { edges.push_back ({ e[0], e[1] }); edges.push_back ({ e[0] + 6, e[1] + 6 }); }
        static constexpr int kOF[8][3] = { {0,2,4},{0,4,3},{0,3,5},{0,5,2},{1,4,2},{1,3,4},{1,5,3},{1,2,5} };
        for (const auto& f : kOF) faces.push_back ({ f[0], f[1], f[2] });
    }

    struct ProjV { float x, y, z, d01; Vec3 rot; };
    std::vector<ProjV> proj;
    proj.reserve (verts3.size());
    for (const auto& p : verts3)
    {
        const auto r = rotate3D (p, rotX, rotY, rotZ);
        const float persp = 3.2f / juce::jmax (0.8f, 3.2f - r.z);
        proj.push_back ({ cx + r.x * scale * persp, cy + r.y * scale * persp, r.z,
                          juce::jlimit (0.0f, 1.0f, (r.z + 1.4f) / 2.8f), r });
    }

    // Skin-orthogonal face shading:
    //   CRT: pure hollow vector oscilloscope (NO face fill)
    //   Chrome: directional specular metallic facet shading
    //   Glass: rich translucent crystal prism facets
    //   Pixel XP: retro PS1 flat-shaded faceted polygons
    //   Modern/Neon: subtle depth-tinted translucent faces
    if (! faces.empty() && skin != CraftSkin::crt)
    {
        std::vector<std::pair<float, int>> order;
        for (int i = 0; i < (int) faces.size(); ++i)
            order.push_back ({ (proj[(size_t) faces[(size_t) i][0]].z + proj[(size_t) faces[(size_t) i][1]].z + proj[(size_t) faces[(size_t) i][2]].z) / 3.0f, i });
        std::sort (order.begin(), order.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });

        for (const auto& it : order)
        {
            const auto& f = faces[(size_t) it.second];
            const auto& v0 = proj[(size_t) f[0]];
            const auto& v1 = proj[(size_t) f[1]];
            const auto& v2 = proj[(size_t) f[2]];
            const float d01 = juce::jlimit (0.0f, 1.0f, (it.first + 1.2f) / 2.4f);

            // Compute pseudo-lighting from rotated face normal
            const Vec3 e1 { v1.rot.x - v0.rot.x, v1.rot.y - v0.rot.y, v1.rot.z - v0.rot.z };
            const Vec3 e2 { v2.rot.x - v0.rot.x, v2.rot.y - v0.rot.y, v2.rot.z - v0.rot.z };
            const float nx = e1.y * e2.z - e1.z * e2.y;
            const float ny = e1.z * e2.x - e1.x * e2.z;
            const float nz = e1.x * e2.y - e1.y * e2.x;
            const float nLen = juce::jmax (1e-4f, std::sqrt (nx * nx + ny * ny + nz * nz));
            const float light = juce::jlimit (0.0f, 1.0f, std::abs ((-nx * 0.4f - ny * 0.6f + nz * 0.7f) / nLen));

            juce::Colour fc;
            if (skin == CraftSkin::chrome)
            {
                fc = PinkXP::dark.interpolatedWith (sampleColor (d01, 1.0f), 0.45f + light * 0.35f)
                         .interpolatedWith (PinkXP::hl, light * light * 0.55f)
                         .withAlpha (0.22f + d01 * 0.24f);
            }
            else if (skin == CraftSkin::glass)
            {
                fc = sampleColor (d01, 0.14f + light * 0.24f).interpolatedWith (juce::Colours::white, light * 0.32f);
            }
            else if (skin == CraftSkin::pixelXP)
            {
                const float qLight = std::floor (light * 3.99f) / 3.0f;
                fc = sampleColor (qLight, 0.20f + qLight * 0.22f);
            }
            else
            {
                fc = sampleColor (d01, 0.08f + d01 * 0.14f);
            }

            y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (v0.x, v0.y, fc),
                                        y2k::lab::makeColorVert (v1.x, v1.y, fc),
                                        y2k::lab::makeColorVert (v2.x, v2.y, fc), clip);
        }
    }

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 8.0f * std::sin (phaseAngle * 23.0f) : 0.0f;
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
        const auto& a = proj[(size_t) e.first];
        const auto& b = proj[(size_t) e.second];
        const float d = 0.5f * (a.d01 + b.d01);
        appendCraftStroke (v, a.x, a.y, b.x, b.y, 0.72f + d * 1.05f, sampleColor (d, 0.38f + d * 0.62f), clip, skin, chromaKey);
    }

    for (const auto& p : proj)
        if (p.d01 > 0.22f)
            appendCraftNode (v, p.x, p.y, 1.5f + p.d01 * 2.5f,
                             PinkXP::Craft::adaptiveNeonCore (sampleColor (p.d01, 0.96f), 0.45f), clip, skin, chromaKey);
}

// ==========================================================
// Mode 3: Polar Wave (Dual-Channel L/R Polar Oscilloscope)
// ==========================================================
void VisualStageModule::buildPolarWaveVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                             float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const float baseR = maxR * 0.56f;

    drawSkinReticle (v, cx, cy, maxR, baseR, clip);

    const int segN = (skin == CraftSkin::pixelXP)
                         ? juce::jmin (48, kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)])
                         : kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    std::array<juce::Point<float>, 96> ptsL {}, ptsR {};

    for (int i = 0; i < segN; ++i)
    {
        const float t = (float) i / (float) segN;
        const int wi  = juce::jlimit (0, 127, (int) (t * 127.0f));
        const float a = -y2k::lab::kPi * 0.5f + t * y2k::lab::kTwoPi + phaseAngle * 0.5f;
        const float seam = std::sin (t * y2k::lab::kPi);
        float sL = waveSamples[(size_t) wi];
        float sR = waveSamplesR[(size_t) wi];
        if (skin == CraftSkin::pixelXP)
        {
            // 8-bit quantized amplitude steps
            sL = std::round (sL * 6.0f) / 6.0f;
            sR = std::round (sR * 6.0f) / 6.0f;
        }
        const float rL = juce::jlimit (maxR * 0.14f, maxR * 0.97f, baseR + sL * (0.25f + 0.75f * seam) * maxR * 0.40f);
        const float rR = juce::jlimit (maxR * 0.14f, maxR * 0.97f, baseR * 0.74f + sR * (0.25f + 0.75f * seam) * maxR * 0.32f);
        ptsL[(size_t) i] = { cx + std::cos (a) * rL, cy + std::sin (a) * rL };
        ptsR[(size_t) i] = { cx + std::cos (a) * rR, cy + std::sin (a) * rR };
    }

    const float ribbonAlphaL = (skin == CraftSkin::crt) ? 0.06f : (skin == CraftSkin::glass ? 0.34f : 0.22f);
    const float ribbonAlphaR = (skin == CraftSkin::crt) ? 0.04f : (skin == CraftSkin::glass ? 0.20f : 0.14f);

    for (int i = 0; i < segN; ++i)
    {
        const int j = (i + 1) % segN;
        const float u = (float) i / (float) segN;
        const auto cL = sampleColor (u, ribbonAlphaL);
        const auto cR = sampleColor (1.0f - u, ribbonAlphaR);

        y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (ptsL[(size_t) i].x, ptsL[(size_t) i].y, cL),
                                    y2k::lab::makeColorVert (ptsL[(size_t) j].x, ptsL[(size_t) j].y, cL),
                                    y2k::lab::makeColorVert (ptsR[(size_t) j].x, ptsR[(size_t) j].y, cR), clip);
        y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (ptsL[(size_t) i].x, ptsL[(size_t) i].y, cL),
                                    y2k::lab::makeColorVert (ptsR[(size_t) j].x, ptsR[(size_t) j].y, cR),
                                    y2k::lab::makeColorVert (ptsR[(size_t) i].x, ptsR[(size_t) i].y, cR), clip);

        appendCraftStroke (v, ptsR[(size_t) i].x, ptsR[(size_t) i].y, ptsR[(size_t) j].x, ptsR[(size_t) j].y,
                           0.9f, sampleColor (0.25f + 0.5f * u, 0.72f), clip, skin, chromaKey);
        appendCraftStroke (v, ptsL[(size_t) i].x, ptsL[(size_t) i].y, ptsL[(size_t) j].x, ptsL[(size_t) j].y,
                           1.45f, PinkXP::Craft::adaptiveNeonCore (sampleColor (u, 0.96f), 0.35f), clip, skin, chromaKey);

        if (skin == CraftSkin::pixelXP && (i % 4 == 0))
            appendCraftNode (v, ptsL[(size_t) i].x, ptsL[(size_t) i].y, 1.8f, sampleColor (u, 0.95f), clip, skin, chromaKey);
    }

    if (glitchKick && glitchTimer > 0.0f)
    {
        const float gs = (glitchTimer / 0.15f) * 6.5f * std::sin (phaseAngle * 23.0f);
        if (std::abs (gs) > 0.6f)
        {
            const auto gA = y2k::lab::primaryAccent().withAlpha (0.48f);
            const auto gB = y2k::lab::secondaryAccent().withAlpha (0.48f);
            for (int i = 0; i < segN; i += 2)
            {
                const int j = (i + 2) % segN;
                y2k::lab::appendClippedLine (v, ptsL[(size_t) i].x + gs, ptsL[(size_t) i].y, ptsL[(size_t) j].x + gs, ptsL[(size_t) j].y, 0.9f, gA, clip);
                y2k::lab::appendClippedLine (v, ptsL[(size_t) i].x - gs, ptsL[(size_t) i].y, ptsL[(size_t) j].x - gs, ptsL[(size_t) j].y, 0.9f, gB, clip);
            }
        }
    }

    drawSkinCoreHub (v, cx, cy, maxR * (0.11f + bassEnergy * 0.13f + bassPulse * 0.04f), bassEnergy, clip);
}

// ==========================================================
// Mode 4: Lissajous Rose (Harmonic Polar Rose + Trails)
// ==========================================================
void VisualStageModule::buildLissajousRoseVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                 float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const float kPetals = (float) kRosePetalChoices[juce::jlimit (0, 2, foldsIdx)] + roseWarpX * 2.0f;
    const int trailLayers = juce::jlimit (2, kRoseTrailCount, 2 + barCountIdx);

    drawSkinReticle (v, cx, cy, maxR, maxR * 0.34f, clip);

    auto evalRose = [&] (float t, float ph, float morph, float gain, const std::array<float, kRosePts>* wPtr) noexcept -> juce::Point<float>
    {
        const float theta = t * y2k::lab::kTwoPi;
        const float wVal  = (wPtr != nullptr) ? (*wPtr)[(size_t) juce::jlimit (0, kRosePts - 1, (int) (t * (float) (kRosePts - 1)))] : 0.0f;
        const float baseA = 0.42f + 0.14f * std::sin (ph * 0.5f + roseWarpY);
        const float petal = std::cos (kPetals * theta + ph) * (0.34f + gain * 0.24f);
        const float harm2 = std::sin ((kPetals * 2.0f - 1.0f) * theta - ph * 1.4f) * (0.08f + morph * 0.12f);
        const float r     = juce::jlimit (maxR * 0.08f, maxR * 0.96f,
                                          maxR * (baseA + petal + harm2) + wVal * maxR * 0.18f);
        const float rotA  = theta + ph * 0.35f;
        return { cx + std::cos (rotA) * r, cy + std::sin (rotA) * r };
    };

    // Draw trailing harmonic orbits back-to-front
    for (int tIdx = 0; tIdx < trailLayers; ++tIdx)
    {
        const int idx = (roseTrailWrite + kRoseTrailCount - 1 - tIdx) % kRoseTrailCount;
        const auto& tr = roseTrails[(size_t) idx];
        if (tr.alpha < 0.04f) continue;

        const float layerFade = tr.alpha * (1.0f - (float) tIdx / (float) (trailLayers + 1)) * 0.55f;
        juce::Point<float> prev = evalRose (0.0f, tr.phase, tr.morph, tr.gain, &tr.wave);
        const int step = (skin == CraftSkin::pixelXP) ? 2 : 1;
        for (int i = step; i <= kRosePts; i += step)
        {
            const float u = (float) (i % kRosePts) / (float) kRosePts;
            const auto cur = evalRose (u, tr.phase, tr.morph, tr.gain, &tr.wave);
            const auto c = sampleColor (u, layerFade);
            y2k::lab::appendClippedLine (v, prev.x, prev.y, cur.x, cur.y, 0.75f, c, clip);
            prev = cur;
        }
    }

    // Live primary Lissajous Rose curve + optional Glass/Chrome petal fill
    std::array<float, kRosePts> liveW {};
    for (int i = 0; i < kRosePts; ++i)
    {
        const int wi = (i * 128) / kRosePts;
        liveW[(size_t) i] = 0.5f * (waveSamples[(size_t) wi] + waveSamplesR[(size_t) wi]);
    }
    const float liveMorph = stereoWidth * 0.85f + midEnergy * 0.45f;
    const float liveGain  = 0.25f + bassEnergy * 0.65f + highEnergy * 0.35f;

    std::array<juce::Point<float>, kRosePts> pts {};
    for (int i = 0; i < kRosePts; ++i)
        pts[(size_t) i] = evalRose ((float) i / (float) kRosePts, phaseAngle, liveMorph, liveGain, &liveW);

    if (skin == CraftSkin::glass || skin == CraftSkin::chrome || skin == CraftSkin::modern)
    {
        const auto ctrV = y2k::lab::makeColorVert (cx, cy, sampleColor (0.15f, skin == CraftSkin::glass ? 0.26f : 0.14f));
        for (int i = 0; i < kRosePts; ++i)
        {
            const int j = (i + 1) % kRosePts;
            const float u = (float) i / (float) kRosePts;
            const auto fc = sampleColor (u, skin == CraftSkin::glass ? 0.24f : (skin == CraftSkin::chrome ? 0.18f : 0.10f));
            y2k::lab::appendClippedTri (v, ctrV,
                                        y2k::lab::makeColorVert (pts[(size_t) i].x, pts[(size_t) i].y, fc),
                                        y2k::lab::makeColorVert (pts[(size_t) j].x, pts[(size_t) j].y, fc), clip);
        }
    }

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 6.0f * std::sin (phaseAngle * 23.0f) : 0.0f;
    const int step = (skin == CraftSkin::pixelXP) ? 2 : 1;
    for (int i = 0; i < kRosePts; i += step)
    {
        const int j = (i + step) % kRosePts;
        const float u = (float) i / (float) kRosePts;
        const auto col = PinkXP::Craft::adaptiveNeonCore (sampleColor (u, 0.96f), 0.38f);
        if (std::abs (gs) > 0.6f)
        {
            y2k::lab::appendClippedLine (v, pts[(size_t) i].x + gs, pts[(size_t) i].y, pts[(size_t) j].x + gs, pts[(size_t) j].y,
                                         0.85f, y2k::lab::primaryAccent().withAlpha (0.45f), clip);
            y2k::lab::appendClippedLine (v, pts[(size_t) i].x - gs, pts[(size_t) i].y, pts[(size_t) j].x - gs, pts[(size_t) j].y,
                                         0.85f, y2k::lab::secondaryAccent().withAlpha (0.45f), clip);
        }
        appendCraftStroke (v, pts[(size_t) i].x, pts[(size_t) i].y, pts[(size_t) j].x, pts[(size_t) j].y,
                           1.35f, col, clip, skin, chromaKey);
        if ((skin == CraftSkin::pixelXP || skin == CraftSkin::crt) && (i % 6 == 0))
            appendCraftNode (v, pts[(size_t) i].x, pts[(size_t) i].y, 1.9f, col, clip, skin, chromaKey);
    }

    drawSkinCoreHub (v, cx, cy, maxR * (0.09f + bassEnergy * 0.10f + bassPulse * 0.04f), bassEnergy, clip);
}

// ==========================================================
// Mode 5: Vortex Tunnel (3D Perspective Hyperspace Corridor)
// ==========================================================
void VisualStageModule::buildVortexTunnelVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const int sides = kTunnelSideChoices[juce::jlimit (0, 2, foldsIdx)];
    const int activeRings = juce::jlimit (8, kTunnelRings, 8 + barCountIdx * 3);

    drawSkinReticle (v, cx, cy, maxR, 0.0f, clip);

    // Sort active rings back-to-front (largest z first)
    std::array<int, kTunnelRings> order {};
    for (int i = 0; i < activeRings; ++i) order[(size_t) i] = i;
    std::sort (order.begin(), order.begin() + activeRings, [this] (int a, int b)
    {
        return tunnelRings[(size_t) a].z > tunnelRings[(size_t) b].z;
    });

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 6.5f * std::sin (phaseAngle * 23.0f) : 0.0f;

    std::array<juce::Point<float>, 12> prevRingPts {};
    bool hasPrevRing = false;

    for (int oi = 0; oi < activeRings; ++oi)
    {
        const auto& ring = tunnelRings[(size_t) order[(size_t) oi]];
        const float z = juce::jlimit (0.05f, 1.0f, ring.z);
        const float depth = 1.0f - z; // 0 = far vanishing point, 1 = close viewer
        const float perspR = maxR * (0.08f + std::pow (depth, 1.65f) * 0.94f);
        const float alpha  = juce::jlimit (0.08f, 0.98f, 0.14f + depth * 0.86f);

        // Subtle curved tunnel camera sway driven by stereo width
        const float swayX = std::sin (phaseAngle * 0.7f + z * 3.2f) * maxR * 0.09f * z * (0.4f + stereoWidth);
        const float swayY = std::cos (phaseAngle * 0.5f + z * 2.8f) * maxR * 0.07f * z;
        const float rcx = cx + swayX;
        const float rcy = cy + swayY;

        std::array<juce::Point<float>, 12> pts {};
        for (int s = 0; s < sides; ++s)
        {
            const float a = ring.twist + (float) s * (y2k::lab::kTwoPi / (float) sides);
            const int bIdx = (s * kTunnelBins) / sides;
            const float amp = ring.bins[(size_t) bIdx];
            const float rr = perspR * (1.0f + amp * 0.28f + ring.kick * 0.12f);
            pts[(size_t) s] = { rcx + std::cos (a) * rr, rcy + std::sin (a) * rr };
        }

        const auto ringCol = sampleColor (juce::jlimit (0.0f, 1.0f, depth * 0.85f + ring.kick * 0.25f), alpha);

        // Longitudinal tunnel rails connecting previous (farther) ring to current ring
        if (hasPrevRing && (oi % 2 == 1 || skin == CraftSkin::neon || skin == CraftSkin::chrome))
        {
            const auto railCol = sampleColor (depth * 0.7f, alpha * (skin == CraftSkin::glass ? 0.24f : 0.36f));
            for (int s = 0; s < sides; ++s)
            {
                if (skin == CraftSkin::glass && (s % 2 == 0))
                {
                    const int ns = (s + 1) % sides;
                    const auto paneCol = sampleColor ((float) s / (float) sides, alpha * 0.10f);
                    y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (prevRingPts[(size_t) s].x, prevRingPts[(size_t) s].y, paneCol),
                                                y2k::lab::makeColorVert (pts[(size_t) s].x, pts[(size_t) s].y, paneCol),
                                                y2k::lab::makeColorVert (pts[(size_t) ns].x, pts[(size_t) ns].y, paneCol), clip);
                }
                y2k::lab::appendClippedLine (v, prevRingPts[(size_t) s].x, prevRingPts[(size_t) s].y,
                                             pts[(size_t) s].x, pts[(size_t) s].y, 0.55f + depth * 0.45f, railCol, clip);
            }
        }

        // Draw current ring polygon
        const float strokeW = 0.65f + depth * 1.45f + ring.kick * 0.65f;
        for (int s = 0; s < sides; ++s)
        {
            const int ns = (s + 1) % sides;
            const auto segCol = (ring.kick > 0.45f)
                                    ? PinkXP::Craft::adaptiveNeonCore (ringCol, 0.55f)
                                    : ringCol;
            if (std::abs (gs) > 0.7f && depth > 0.45f)
            {
                y2k::lab::appendClippedLine (v, pts[(size_t) s].x + gs, pts[(size_t) s].y, pts[(size_t) ns].x + gs, pts[(size_t) ns].y,
                                             0.8f, y2k::lab::primaryAccent().withAlpha (0.40f * depth), clip);
                y2k::lab::appendClippedLine (v, pts[(size_t) s].x - gs, pts[(size_t) s].y, pts[(size_t) ns].x - gs, pts[(size_t) ns].y,
                                             0.8f, y2k::lab::secondaryAccent().withAlpha (0.40f * depth), clip);
            }
            appendCraftStroke (v, pts[(size_t) s].x, pts[(size_t) s].y, pts[(size_t) ns].x, pts[(size_t) ns].y,
                               strokeW, segCol, clip, skin, chromaKey);
            if ((skin == CraftSkin::pixelXP || skin == CraftSkin::chrome) && depth > 0.35f)
                appendCraftNode (v, pts[(size_t) s].x, pts[(size_t) s].y, 1.2f + depth * 1.6f, segCol, clip, skin, chromaKey);
        }

        prevRingPts = pts;
        hasPrevRing = true;
    }

    drawSkinCoreHub (v, cx, cy, maxR * (0.07f + bassPulse * 0.05f), bassEnergy, clip);
}

// ==========================================================
// Mode 6: Gravity Nebula (Orbital Swarm + Constellation Web)
// ==========================================================
void VisualStageModule::buildGravityNebulaVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                 float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const int nBars   = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const int activeN = juce::jlimit (36, kMaxParticles, nBars);

    drawSkinReticle (v, cx, cy, maxR, maxR * 0.45f, clip);

    // Subtle concentric gravity well orbit tracks
    if (! chromaKey && showReticle)
    {
        const auto trk = sampleColor (0.45f, skin == CraftSkin::neon ? 0.22f : 0.14f);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.28f, 0.8f, trk, clip, 48);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.62f, 0.8f, trk, clip, 56);
    }

    // Compute live particle screen positions (with optional mouse gravity attractor)
    std::array<juce::Point<float>, kMaxParticles> pos {};
    const float attX = clip.getX() + attractorNorm.x * clip.getWidth();
    const float attY = clip.getY() + attractorNorm.y * clip.getHeight();

    for (int i = 0; i < activeN; ++i)
    {
        const auto& p = particles[(size_t) i];
        float px = cx + std::cos (p.angle) * p.radius01 * maxR;
        float py = cy + std::sin (p.angle) * p.radius01 * maxR;
        if (attractorStrength > 0.02f)
        {
            const float pull = attractorStrength * 0.36f * (0.4f + p.energy * 0.6f);
            px += (attX - px) * pull;
            py += (attY - py) * pull;
        }
        pos[(size_t) i] = { px, py };
    }

    // Dynamic constellation filaments between nearby active satellites
    const float linkDist = maxR * (skin == CraftSkin::modern ? 0.30f : 0.34f);
    const float linkDistSq = linkDist * linkDist;
    int edgeBudget = 160;
    for (int i = 0; i < activeN && edgeBudget > 0; ++i)
    {
        const float ei = particles[(size_t) i].energy;
        if (ei < 0.14f) continue;
        for (int j = i + 1; j < activeN && edgeBudget > 0; ++j)
        {
            const float ej = particles[(size_t) j].energy;
            if (ej < 0.14f) continue;
            const float dx = pos[(size_t) j].x - pos[(size_t) i].x;
            const float dy = pos[(size_t) j].y - pos[(size_t) i].y;
            const float dSq = dx * dx + dy * dy;
            if (dSq < linkDistSq && dSq > 4.0f)
            {
                const float prox = 1.0f - std::sqrt (dSq) / linkDist;
                const float a = prox * (0.20f + 0.55f * juce::jmax (ei, ej));
                const auto lc = sampleColor (0.5f * (particles[(size_t) i].radius01 + particles[(size_t) j].radius01), a);
                y2k::lab::appendClippedLine (v, pos[(size_t) i].x, pos[(size_t) i].y,
                                             pos[(size_t) j].x, pos[(size_t) j].y,
                                             skin == CraftSkin::neon ? 1.0f : 0.65f, lc, clip);
                --edgeBudget;
            }
        }
    }

    // Render orbital satellites + short motion tails
    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 6.0f * std::sin (phaseAngle * 23.0f) : 0.0f;
    for (int i = 0; i < activeN; ++i)
    {
        const auto& p = particles[(size_t) i];
        const float px = pos[(size_t) i].x;
        const float py = pos[(size_t) i].y;
        const auto col = sampleColor (juce::jlimit (0.0f, 1.0f, p.radius01 * 0.78f + p.energy * 0.30f), 0.52f + p.energy * 0.48f);

        // Short tangential orbit trail
        const float tailAngle = p.angle - p.angularVel * (0.10f + p.energy * 0.18f);
        const float tx = cx + std::cos (tailAngle) * p.radius01 * maxR;
        const float ty = cy + std::sin (tailAngle) * p.radius01 * maxR;
        y2k::lab::appendClippedLine (v, tx, ty, px, py, 0.7f + p.energy * 0.6f, col.withMultipliedAlpha (0.45f), clip);

        if (std::abs (gs) > 0.7f && p.energy > 0.35f)
        {
            y2k::lab::appendClippedDisc (v, px + gs, py, p.size * 0.7f, y2k::lab::primaryAccent().withAlpha (0.42f), clip, 6);
            y2k::lab::appendClippedDisc (v, px - gs, py, p.size * 0.7f, y2k::lab::secondaryAccent().withAlpha (0.42f), clip, 6);
        }

        appendCraftNode (v, px, py, p.size * (0.68f + p.energy * 0.95f), col, clip, skin, chromaKey);

        // CRT tactical lock brackets on hottest particles
        if (skin == CraftSkin::crt && p.energy > 0.55f)
            y2k::lab::appendClippedBorder (v, { px - 5.5f, py - 5.5f, 11.0f, 11.0f }, 0.8f, col.withAlpha (0.55f), clip);
    }

    // Active mouse gravity attractor pulse ring
    if (attractorStrength > 0.05f)
        y2k::lab::appendClippedCircleOutline (v, attX, attY, 10.0f + (1.0f - attractorStrength) * 26.0f, 1.4f,
                                              sampleColor (0.95f, attractorStrength * 0.8f), clip, 24);

    // Central singularity hub
    drawSkinCoreHub (v, cx, cy, maxR * (0.12f + bassEnergy * 0.12f + bassPulse * 0.06f), bassEnergy, clip);
}

// ==========================================================
// Mode 7: Prism Kaleido (N-Fold Symmetrical Acoustic Mandala)
// ==========================================================
void VisualStageModule::buildPrismKaleidoVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const int folds = kKaleidoFoldChoices[juce::jlimit (0, 2, foldsIdx)];
    const int tiers = juce::jlimit (3, 6, 3 + barCountIdx);
    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const float sector = y2k::lab::kTwoPi / (float) folds;

    drawSkinReticle (v, cx, cy, maxR, maxR * 0.28f, clip);

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 6.0f * std::sin (phaseAngle * 23.0f) : 0.0f;

    for (int t = 0; t < tiers; ++t)
    {
        const float tn = (float) t / (float) juce::jmax (1, tiers - 1);
        const int bIdx = juce::jlimit (0, nBars - 1, (t * nBars) / tiers);
        const float eL = barValL[(size_t) bIdx];
        const float eR = barValR[(size_t) bIdx];
        const float e  = 0.5f * (eL + eR);

        const float rInner = maxR * (0.14f + tn * 0.56f);
        const float rTip   = juce::jmin (maxR * 0.97f, rInner + maxR * (0.10f + e * 0.28f + (t == 0 ? bassPulse * 0.08f : 0.0f)));
        const float rMid   = 0.5f * (rInner + rTip);
        const float halfW  = sector * (0.24f + 0.22f * e);
        const float spin   = phaseAngle * ((t % 2 == 0) ? 0.55f : -0.45f) + (float) t * 0.22f;

        const auto baseCol = sampleColor (tn, 0.35f + 0.60f * e);
        const auto tipCol  = PinkXP::Craft::adaptiveNeonCore (sampleColor (juce::jlimit (0.0f, 1.0f, tn + 0.18f), 0.96f), 0.35f * e);

        for (int f = 0; f < folds; ++f)
        {
            const float aC = -y2k::lab::kPi * 0.5f + (float) f * sector + spin;
            const float aL = aC - halfW;
            const float aR = aC + halfW;

            const float ix = cx + std::cos (aC) * rInner, iy = cy + std::sin (aC) * rInner;
            const float tx = cx + std::cos (aC) * rTip,   ty = cy + std::sin (aC) * rTip;
            const float lx = cx + std::cos (aL) * rMid,   ly = cy + std::sin (aL) * rMid;
            const float rx = cx + std::cos (aR) * rMid,   ry = cy + std::sin (aR) * rMid;

            if (skin != CraftSkin::crt)
            {
                // Left and right mirrored crystal facets (different specular tone per skin!)
                juce::Colour colLeft  = baseCol;
                juce::Colour colRight = baseCol;
                if (skin == CraftSkin::chrome)
                {
                    colLeft  = baseCol.interpolatedWith (PinkXP::hl, 0.45f).withAlpha (0.55f + 0.38f * e);
                    colRight = PinkXP::dark.interpolatedWith (baseCol, 0.55f).withAlpha (0.55f + 0.38f * e);
                }
                else if (skin == CraftSkin::glass)
                {
                    colLeft  = baseCol.interpolatedWith (juce::Colours::white, 0.32f).withAlpha (0.28f + 0.34f * e);
                    colRight = sampleColor (1.0f - tn, 0.22f + 0.30f * e);
                }
                else if (skin == CraftSkin::pixelXP)
                {
                    colLeft  = baseCol.withAlpha (0.78f);
                    colRight = sampleColor (juce::jlimit (0.0f, 1.0f, tn * 0.8f), 0.62f);
                }
                else if (skin == CraftSkin::neon)
                {
                    colLeft  = baseCol.withAlpha (0.14f + 0.20f * e);
                    colRight = baseCol.withAlpha (0.10f + 0.16f * e);
                }
                else // modern
                {
                    colLeft  = baseCol.withAlpha (0.28f + 0.32f * e);
                    colRight = baseCol.withAlpha (0.18f + 0.24f * e);
                }

                y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (ix, iy, colLeft),
                                            y2k::lab::makeColorVert (lx, ly, colLeft),
                                            y2k::lab::makeColorVert (tx, ty, tipCol.withAlpha (colLeft.getFloatAlpha())), clip);
                y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (ix, iy, colRight),
                                            y2k::lab::makeColorVert (tx, ty, tipCol.withAlpha (colRight.getFloatAlpha())),
                                            y2k::lab::makeColorVert (rx, ry, colRight), clip);
            }

            // Facet outlines crafted by active Skin
            const float edgeW = (skin == CraftSkin::neon || skin == CraftSkin::crt) ? (0.85f + e * 0.75f) : (0.65f + e * 0.45f);
            const auto edgeC = (skin == CraftSkin::glass) ? juce::Colours::white.withAlpha (0.45f + 0.40f * e) : tipCol;
            appendCraftStroke (v, ix, iy, lx, ly, edgeW, edgeC, clip, skin, chromaKey);
            appendCraftStroke (v, lx, ly, tx, ty, edgeW, edgeC, clip, skin, chromaKey);
            appendCraftStroke (v, tx, ty, rx, ry, edgeW, edgeC, clip, skin, chromaKey);
            appendCraftStroke (v, rx, ry, ix, iy, edgeW, edgeC, clip, skin, chromaKey);

            if (std::abs (gs) > 0.7f && t == tiers - 1)
            {
                y2k::lab::appendClippedLine (v, lx + gs, ly, tx + gs, ty, 0.85f, y2k::lab::primaryAccent().withAlpha (0.45f), clip);
                y2k::lab::appendClippedLine (v, rx - gs, ry, tx - gs, ty, 0.85f, y2k::lab::secondaryAccent().withAlpha (0.45f), clip);
            }

            if (e > 0.38f && (skin == CraftSkin::neon || skin == CraftSkin::crt || skin == CraftSkin::pixelXP))
                appendCraftNode (v, tx, ty, 1.4f + e * 1.8f, tipCol, clip, skin, chromaKey);
        }
    }

    drawSkinCoreHub (v, cx, cy, maxR * (0.11f + bassEnergy * 0.09f + bassPulse * 0.04f), bassEnergy, clip);
}

// ==========================================================
// Vertex Stream Assembly & GL/CPU Rendering
// ==========================================================
void VisualStageModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const float cx  = clip.getCentreX();
    const float cy  = clip.getCentreY();
    const float maxR = juce::jmax (24.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);

    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = PinkXP::getSkinTokens().pixelSnapped;

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch ((Mode) juce::jlimit (0, 7, mode))
    {
        case Mode::orbitalRing:   buildOrbitalRingVerts   (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::sonicSonar:    buildSonicSonarVerts    (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::wireframe3D:   buildWireframe3DVerts   (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::polarWave:     buildPolarWaveVerts     (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::lissajousRose: buildLissajousRoseVerts (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::vortexTunnel:  buildVortexTunnelVerts  (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::gravityNebula: buildGravityNebulaVerts (stream.vertices, clip, cx, cy, maxR); break;
        case Mode::prismKaleido:  buildPrismKaleidoVerts  (stream.vertices, clip, cx, cy, maxR); break;
    }

    drawSkinCrtScanlines (stream.vertices, clip);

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

    auto snap = beginGlSnapshot();
    populateVertexStream (*snap, canvas);
    publishGlSnapshot (std::move (snap));
}

void VisualStageModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (PinkXP::isChromaKeySkin() || ! showReticle || canvas.getWidth() < 80 || canvas.getHeight() < 80)
        return;

    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.0f).withAlpha (0.58f);
    const char* tag = "ORBITAL";
    switch ((Mode) juce::jlimit (0, 7, mode))
    {
        case Mode::orbitalRing:   tag = "ORBITAL RING"; break;
        case Mode::sonicSonar:    tag = "SONIC SONAR"; break;
        case Mode::wireframe3D:   tag = (wireShape == 1) ? "4D TESSERACT" : "WIREFRAME 3D"; break;
        case Mode::polarWave:     tag = "POLAR WAVE"; break;
        case Mode::lissajousRose: tag = "LISSAJOUS ROSE"; break;
        case Mode::vortexTunnel:  tag = "VORTEX TUNNEL"; break;
        case Mode::gravityNebula: tag = "GRAVITY NEBULA"; break;
        case Mode::prismKaleido:  tag = "PRISM KALEIDO"; break;
    }

    PinkXP::drawCachedText (g, tag, juce::Rectangle<int> (canvas.getX() + 7, canvas.getY() + 5, 130, 13),
                            juce::Justification::centredLeft, 8.0f, juce::Font::bold, ink, true);

    const char* hint = nullptr;
    if (mode == (int) Mode::wireframe3D)        hint = "DRAG TO ORBIT";
    else if (mode == (int) Mode::lissajousRose) hint = "DRAG TO WARP";
    else if (mode == (int) Mode::gravityNebula) hint = "HOLD TO ATTRACT";

    if (hint != nullptr)
        PinkXP::drawCachedText (g, hint, juce::Rectangle<int> (canvas.getRight() - 112, canvas.getBottom() - 16, 106, 13),
                                juce::Justification::centredRight, 7.5f, juce::Font::plain, ink.withMultipliedAlpha (0.82f), true);
}

void VisualStageModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

// ==========================================================
// Interactive Mouse Control (3D Orbit / Rose Warp / Gravity)
// ==========================================================
void VisualStageModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (! e.mods.isLeftButtonDown())
        return;
    const auto canvas = canvasBounds();
    if (! canvas.contains (e.getPosition()))
        return;

    if (mode == (int) Mode::wireframe3D || mode == (int) Mode::lissajousRose)
    {
        draggingInteractive = true;
        lastDragPos = e.getPosition();
    }
    else if (mode == (int) Mode::gravityNebula)
    {
        draggingInteractive = true;
        attractorNorm = {
            (float) (e.getPosition().x - canvas.getX()) / juce::jmax (1.0f, (float) canvas.getWidth()),
            (float) (e.getPosition().y - canvas.getY()) / juce::jmax (1.0f, (float) canvas.getHeight())
        };
        attractorStrength = 1.0f;
    }
}

void VisualStageModule::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingInteractive && mode == (int) Mode::wireframe3D)
    {
        const auto d = e.getPosition() - lastDragPos;
        lastDragPos = e.getPosition();
        rotY += (float) d.x * 0.015f;
        rotX += (float) d.y * 0.015f;
        velY  = juce::jlimit (-6.0f, 6.0f, (float) d.x * 0.14f);
        velX  = juce::jlimit (-6.0f, 6.0f, (float) d.y * 0.14f);
        return;
    }
    if (draggingInteractive && mode == (int) Mode::lissajousRose)
    {
        const auto d = e.getPosition() - lastDragPos;
        lastDragPos = e.getPosition();
        roseWarpX = juce::jlimit (-1.5f, 1.5f, roseWarpX + (float) d.x * 0.012f);
        roseWarpY = juce::jlimit (-1.5f, 1.5f, roseWarpY + (float) d.y * 0.012f);
        return;
    }
    if (draggingInteractive && mode == (int) Mode::gravityNebula)
    {
        const auto canvas = canvasBounds();
        attractorNorm = {
            juce::jlimit (0.0f, 1.0f, (float) (e.getPosition().x - canvas.getX()) / juce::jmax (1.0f, (float) canvas.getWidth())),
            juce::jlimit (0.0f, 1.0f, (float) (e.getPosition().y - canvas.getY()) / juce::jmax (1.0f, (float) canvas.getHeight()))
        };
        attractorStrength = 1.0f;
        return;
    }
    ModulePanel::mouseDrag (e);
}

void VisualStageModule::mouseUp (const juce::MouseEvent& e)
{
    draggingInteractive = false;
    ModulePanel::mouseUp (e);
}

// ==========================================================
// Unified 2-Tab Gear Drawer (Mode | Tuning -- always 7..8 rows)
// ==========================================================
void VisualStageModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // Tab 1: Visual (3..4 rows in every one of the 8 modes)
    out.push_back (ParamDef::choice ("polar_mode", "Visual mode",
                                     { "Orbital Ring", "Sonic Sonar", "Wireframe 3D", "Polar Wave",
                                       "Lissajous Rose", "Vortex Tunnel", "Gravity Nebula", "Prism Kaleido" },
                                     y2k::help::make ("Visual mode",
                                                      "Choose from 8 polar audio visualizers -- each transforms orthogonally with your active Skin (6 styles) & Theme."))
                       .in ("Visual"));

    out.push_back (ParamDef::choice ("polar_wireShape", "3D geometry",
                                     { "Icosahedron", "4D Hypercube", "Cyber Torus", "Octa-Core" },
                                     y2k::help::make ("3D geometry", "Select the 3D/4D wireframe polyhedron. Drag canvas to orbit!"))
                       .in ("Visual")
                       .when ([this] { return mode == (int) Mode::wireframe3D; }));

    out.push_back (ParamDef::choice ("polar_mirror", "Symmetry",
                                     { "Mirrored", "Full 360", "Stereo L|R" },
                                     y2k::help::make ("Symmetry", "How spectrum bars wrap around the orbital ring."))
                       .in ("Visual")
                       .when ([this] { return mode == (int) Mode::orbitalRing; }));

    out.push_back (ParamDef::choice ("polar_folds", "Symmetry folds",
                                     { "Low", "Medium", "High" },
                                     y2k::help::make ("Symmetry folds", "Sets petal count (Lissajous Rose), polygon sides (Vortex Tunnel), or kaleidoscope folds (Prism Kaleido)."))
                       .in ("Visual")
                       .when ([this]
                       {
                           return mode == (int) Mode::lissajousRose
                               || mode == (int) Mode::vortexTunnel
                               || mode == (int) Mode::prismKaleido;
                       }));

    out.push_back (ParamDef::choice ("polar_bars", "Density",
                                     { "32", "48", "64", "96" },
                                     y2k::help::make ("Density", "Controls spoke count, sonar resolution, tunnel rings, orbital particles, or prism tiers."))
                       .in ("Visual"));

    out.push_back (ParamDef::choice ("polar_color", "Colour mode",
                                     { "Theme", "Dual Accent", "Heat", "Ice", "Phosphor" },
                                     y2k::help::make ("Colour mode", "Theme & Dual Accent follow your active Y2K Theme; or pick studio Heat / Ice / Phosphor ramps."))
                       .in ("Visual"));

    // Tab 2: Tuning (always 4 rows -> total always 7..8 > 6, rock-solid 2 tabs!)
    out.push_back (ParamDef::slider ("polar_speed", "Motion speed", 0.0, 2.0, 0.05, "x",
                                     y2k::help::make ("Motion speed", "Controls orbit spin, sonar RPM, tunnel velocity, and 3D rotation speed."))
                       .in ("Tuning"));

    out.push_back (ParamDef::slider ("polar_react", "Reactivity", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Reactivity", "Audio responsiveness and amplitude gain."))
                       .in ("Tuning"));

    out.push_back (ParamDef::toggle ("polar_glitch", "Glitch kick",
                                     y2k::help::make ("Glitch kick", "Adds chromatic split impulse on heavy bass transients."))
                       .in ("Tuning"));

    out.push_back (ParamDef::toggle ("polar_reticle", "Polar reticle",
                                     y2k::help::make ("Polar reticle", "Shows Skin-crafted radar bezel, Theme decorative motifs, and mode tag."))
                       .in ("Tuning"));
}

double VisualStageModule::getParamValue (const juce::String& id) const
{
    if (id == "polar_mode")      return (double) mode;
    if (id == "polar_wireShape") return (double) wireShape;
    if (id == "polar_mirror")    return (double) mirrorMode;
    if (id == "polar_folds")     return (double) foldsIdx;
    if (id == "polar_bars")      return (double) barCountIdx;
    if (id == "polar_color")     return (double) colorMode;
    if (id == "polar_speed")     return (double) rotationSpeed;
    if (id == "polar_react")     return (double) reactivity;
    if (id == "polar_glitch")    return glitchKick ? 1.0 : 0.0;
    if (id == "polar_reticle")   return showReticle ? 1.0 : 0.0;
    return 0.0;
}

void VisualStageModule::setParamValue (const juce::String& id, double v)
{
    if (id == "polar_mode")           mode          = juce::jlimit (0, 7, juce::roundToInt (v));
    else if (id == "polar_wireShape") wireShape     = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_mirror")    mirrorMode    = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "polar_folds")     foldsIdx      = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "polar_bars")      barCountIdx   = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_color")     colorMode     = juce::jlimit (0, 4, juce::roundToInt (v));
    else if (id == "polar_speed")     rotationSpeed = (float) juce::jlimit (0.0, 2.0, v);
    else if (id == "polar_react")     reactivity    = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "polar_glitch")    glitchKick    = (v >= 0.5);
    else if (id == "polar_reticle")   showReticle   = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree VisualStageModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("polar_mode",      mode, nullptr);
    st.setProperty ("polar_wireShape", wireShape, nullptr);
    st.setProperty ("polar_mirror",    mirrorMode, nullptr);
    st.setProperty ("polar_folds",     foldsIdx, nullptr);
    st.setProperty ("polar_bars",      barCountIdx, nullptr);
    st.setProperty ("polar_color",     colorMode, nullptr);
    st.setProperty ("polar_speed",     (double) rotationSpeed, nullptr);
    st.setProperty ("polar_react",     (double) reactivity, nullptr);
    st.setProperty ("polar_glitch",    glitchKick, nullptr);
    st.setProperty ("polar_reticle",   showReticle, nullptr);
    return st;
}

void VisualStageModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid())
        return;

    if (st.hasProperty ("polar_mode"))      mode          = juce::jlimit (0, 7, (int) st.getProperty ("polar_mode"));
    if (st.hasProperty ("polar_wireShape")) wireShape     = juce::jlimit (0, 3, (int) st.getProperty ("polar_wireShape"));
    if (st.hasProperty ("polar_mirror"))    mirrorMode    = juce::jlimit (0, 2, (int) st.getProperty ("polar_mirror"));
    if (st.hasProperty ("polar_folds"))     foldsIdx      = juce::jlimit (0, 2, (int) st.getProperty ("polar_folds"));
    if (st.hasProperty ("polar_bars"))      barCountIdx   = juce::jlimit (0, 3, (int) st.getProperty ("polar_bars"));
    if (st.hasProperty ("polar_color"))     colorMode     = juce::jlimit (0, 4, (int) st.getProperty ("polar_color"));
    if (st.hasProperty ("polar_speed"))     rotationSpeed = (float) juce::jlimit (0.0, 2.0, (double) st.getProperty ("polar_speed"));
    if (st.hasProperty ("polar_react"))     reactivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("polar_react"));
    if (st.hasProperty ("polar_glitch"))    glitchKick    = (bool) st.getProperty ("polar_glitch");
    if (st.hasProperty ("polar_reticle"))   showReticle   = (bool) st.getProperty ("polar_reticle");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
