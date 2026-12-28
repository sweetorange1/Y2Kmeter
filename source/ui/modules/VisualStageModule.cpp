#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/ExclusiveVisualStage.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumLab.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace
{
    constexpr auto kPolarColorRoster = y2k::palette::withStandardIds (y2k::palette::PaletteId::phosphor);
    constexpr int kPolarColorCount = (int) kPolarColorRoster.size();

    inline y2k::palette::PaletteId polarColorAt (int idx) noexcept
    {
        return y2k::palette::paletteAtRoster (kPolarColorRoster.data(), kPolarColorCount, idx);
    }

    inline int polarColorIndexFor (y2k::palette::PaletteId pid) noexcept
    {
        return y2k::palette::indexInRoster (kPolarColorRoster.data(), kPolarColorCount, pid, 0);
    }

    // Migrate legacy polar_color integer (0=Theme, 1=Dual Accent, 2=Heat, 3=Ice, 4=Phosphor)
    inline int migrateLegacyPolarColor (int legacyIdx) noexcept
    {
        switch (legacyIdx)
        {
            case 0:  return polarColorIndexFor (y2k::palette::PaletteId::theme);
            case 1:  return polarColorIndexFor (y2k::palette::PaletteId::dualAccent);
            case 2:  return polarColorIndexFor (y2k::palette::PaletteId::heat);
            case 3:  return polarColorIndexFor (y2k::palette::PaletteId::ice);
            case 4:  return polarColorIndexFor (y2k::palette::PaletteId::phosphor);
            default: return juce::jlimit (0, kPolarColorCount - 1, legacyIdx);
        }
    }
    constexpr int kPolarBarChoices[4]   = { 32, 48, 64, 96 };
    constexpr int kRosePetalChoices[3]  = { 3, 5, 7 };
    constexpr int kTunnelSideChoices[3] = { 6, 8, 12 };
    constexpr int kKaleidoFoldChoices[3]= { 6, 8, 12 };

    inline int tunnelActiveRingsFor (int barCountIdx) noexcept
    {
        return juce::jlimit (7, 14, 7 + juce::jlimit (0, 3, barCountIdx) * 2);
    }

    // Wrap (phase * mult) to (-2pi, 2pi) AFTER applying mult in double precision.
    // Prevents discontinuous jumps whenever a monotonic phase crosses 2pi while
    // preserving full float precision for sin/cos over multi-day runtimes.
    inline float wrappedPhase (double phase, double mult) noexcept
    {
        constexpr double kTwoPiD = juce::MathConstants<double>::twoPi;
        return (float) std::fmod (phase * mult, kTwoPiD);
    }

    struct Vec3 { float x, y, z; };
    struct Vec4 { float x, y, z, w; };

    using y2k::lab::device::CraftSkin;
    using y2k::lab::device::activeCraftSkin;

    struct RotMat3
    {
        float cx, sx, cy, sy, cz, sz;

        static RotMat3 make (float rx, float ry, float rz) noexcept
        {
            return { std::cos (rx), std::sin (rx),
                     std::cos (ry), std::sin (ry),
                     std::cos (rz), std::sin (rz) };
        }

        Vec3 apply (Vec3 p) const noexcept
        {
            const float y1 = p.y * cx - p.z * sx;
            const float z1 = p.y * sx + p.z * cx;
            const float x2 = p.x * cy + z1 * sy;
            const float z2 = -p.x * sy + z1 * cy;
            const float x3 = x2 * cz - y1 * sz;
            const float y3 = x2 * sz + y1 * cz;
            return { x3, y3, z2 };
        }
    };

    inline Vec3 rotate3D (Vec3 p, float rx, float ry, float rz) noexcept
    {
        return RotMat3::make (rx, ry, rz).apply (p);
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

    // Authentic 8-bit symmetric pixel-art circle (exact 2px grid Bresenham inclusion,
    // 100% circular symmetry -- zero pill distortion, zero awkward square!)
    inline void appendSteppedPixelDisc (std::vector<float>& v,
                                        float cx, float cy, float radius,
                                        float stepPx,
                                        juce::Colour fillCol,
                                        juce::Colour rimCol,
                                        juce::Rectangle<float> clip)
    {
        if (radius < 1.5f)
            return;
        const float st = juce::jmax (2.0f, std::floor (stepPx));
        const int rCells = juce::jlimit (1, 18, juce::roundToInt (radius / st));
        const float rLimitSq = ((float) rCells + 0.15f) * ((float) rCells + 0.15f);
        const float icx = std::floor (cx);
        const float icy = std::floor (cy);

        auto inside = [rLimitSq] (int gx, int gy) noexcept -> bool
        {
            const float fx = (float) gx;
            const float fy = (float) gy;
            return (fx * fx + fy * fy) <= rLimitSq;
        };

        for (int gy = -rCells; gy <= rCells; ++gy)
        {
            // Find exact symmetric horizontal extent for this scanline
            int xMax = -1;
            for (int gx = rCells; gx >= 0; --gx)
            {
                if (inside (gx, gy))
                {
                    xMax = gx;
                    break;
                }
            }
            if (xMax < 0)
                continue;

            const float py = icy + ((float) gy - 0.5f) * st;

            // Compute interior fill span (pixels whose 4-neighbors are all inside)
            int fillMax = -1;
            for (int gx = xMax; gx >= 0; --gx)
            {
                if (inside (gx + 1, gy) && inside (gx - 1, gy) && inside (gx, gy + 1) && inside (gx, gy - 1))
                {
                    fillMax = gx;
                    break;
                }
            }

            if (fillMax >= 0)
            {
                const float x0 = icx + ((float) (-fillMax) - 0.5f) * st;
                const float w  = (float) (fillMax * 2 + 1) * st;
                y2k::lab::appendClippedQuad (v, { x0, py, w, st }, clip, fillCol);
            }

            // Left & right staircase rim runs (or full row if cap row)
            if (fillMax < 0)
            {
                const float x0 = icx + ((float) (-xMax) - 0.5f) * st;
                const float w  = (float) (xMax * 2 + 1) * st;
                y2k::lab::appendClippedQuad (v, { x0, py, w, st }, clip, rimCol);
            }
            else if (xMax > fillMax)
            {
                const int rimCells = xMax - fillMax;
                const float rw = (float) rimCells * st;
                const float lx = icx + ((float) (-xMax) - 0.5f) * st;
                const float rx = icx + ((float) (fillMax + 1) - 0.5f) * st;
                y2k::lab::appendClippedQuad (v, { lx, py, rw, st }, clip, rimCol);
                y2k::lab::appendClippedQuad (v, { rx, py, rw, st }, clip, rimCol);
            }
        }
    }

    // Orthogonal Skin-crafted line primitive (polarity-aware for BOTH Dark & Light themes)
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

        const bool dark = y2k::lab::isDarkCanvas();

        switch (skin)
        {
            case CraftSkin::device:
                y2k::lab::device::stroke (v, x0, y0, x1, y1, halfWidth, col, clip, chromaKey);
                break;
            case CraftSkin::pixelXP:
            {
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, x0 + 1.2f, y0 + 1.2f, x1 + 1.2f, y1 + 1.2f,
                                                 halfWidth * 0.85f,
                                                 (dark ? juce::Colours::black : PinkXP::dark).withAlpha (col.getFloatAlpha() * 0.24f), clip);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.80f, halfWidth), col, clip);
                break;
            }
            case CraftSkin::chrome:
            {
                const auto darkEdge = (dark ? juce::Colours::black : PinkXP::dark).withAlpha (col.getFloatAlpha() * (dark ? 0.58f : 0.42f));
                const auto sheen    = dark ? col.interpolatedWith (PinkXP::hl, 0.58f)
                                           : col.interpolatedWith (juce::Colours::white, 0.48f);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.40f, darkEdge, clip);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 0.90f, col, clip);
                y2k::lab::appendClippedLine (v, x0 - 0.5f, y0 - 0.5f, x1 - 0.5f, y1 - 0.5f,
                                             juce::jmax (0.35f, halfWidth * 0.38f), sheen, clip);
                break;
            }
            case CraftSkin::modern:
            {
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.45f, halfWidth * 0.78f), col, clip);
                break;
            }
            case CraftSkin::glass:
            {
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 2.20f,
                                                 col.withMultipliedAlpha (dark ? 0.22f : 0.16f), clip);
                const auto rimCol = dark ? col.withMultipliedAlpha (0.86f)
                                         : col.darker (0.22f).withMultipliedAlpha (0.88f);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.02f, rimCol, clip);
                if (dark)
                    y2k::lab::appendClippedLine (v, x0 - 0.5f, y0 - 0.5f, x1 - 0.5f, y1 - 0.5f,
                                                 juce::jmax (0.35f, halfWidth * 0.36f),
                                                 juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.48f), clip);
                break;
            }
            case CraftSkin::neon:
            {
                if (! chromaKey)
                {
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 2.95f, col.withMultipliedAlpha (dark ? 0.16f : 0.12f), clip);
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.72f, col.withMultipliedAlpha (dark ? 0.36f : 0.28f), clip);
                }
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 0.92f, col, clip);
                if (dark)
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.35f, halfWidth * 0.40f),
                                                 PinkXP::Craft::adaptiveNeonCore (col, 0.70f), clip);
                break;
            }
            case CraftSkin::crt:
            {
                const auto beam = dark ? PinkXP::Craft::adaptiveNeonCore (col, 0.48f)
                                       : col.darker (0.28f);
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 2.05f,
                                                 col.withMultipliedAlpha (dark ? 0.26f : 0.16f), clip);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.58f, halfWidth * 0.80f), beam, clip);
                break;
            }
        }
    }

    // Orthogonal Skin-crafted node/vertex/particle primitive (refined proportional sizing)
    inline void appendCraftNode (std::vector<float>& v,
                                 float x, float y, float radius,
                                 juce::Colour col,
                                 juce::Rectangle<float> clip,
                                 CraftSkin skin,
                                 bool chromaKey)
    {
        if (radius <= 0.3f || col.getFloatAlpha() <= 0.004f)
            return;

        const bool dark = y2k::lab::isDarkCanvas();

        switch (skin)
        {
            case CraftSkin::device:
                y2k::lab::device::marker (v, PinkXP::getCurrentSkin(), x, y,
                                          juce::jlimit (1.25f, 4.5f, radius), col, clip);
                break;
            case CraftSkin::pixelXP:
            {
                // Crisp Y2K pixel star (+) for bright/larger nodes, tidy 2..3px pixel dot for small nodes
                const float px = x, py = y;
                const float rClamped = juce::jlimit (1.2f, 3.6f, radius * 0.85f);
                if (rClamped >= 2.2f)
                {
                    const float arm = std::floor (rClamped * 1.45f);
                    const float w = 2.0f;
                    y2k::lab::appendClippedQuad (v, { px - arm, py - 1.0f, arm * 2.0f, w }, clip, col);
                    y2k::lab::appendClippedQuad (v, { px - 1.0f, py - arm, w, arm * 2.0f }, clip, col);
                    y2k::lab::appendClippedQuad (v, { px - 1.0f, py - 1.0f, 2.0f, 2.0f }, clip,
                                                 (dark ? PinkXP::hl : juce::Colours::white).withAlpha (col.getFloatAlpha() * 0.90f));
                }
                else
                {
                    const float s = (rClamped >= 1.6f) ? 3.0f : 2.0f;
                    y2k::lab::appendClippedQuad (v, { px - s * 0.5f, py - s * 0.5f, s, s }, clip, col);
                }
                break;
            }
            case CraftSkin::chrome:
            {
                const float r = juce::jmin (4.5f, radius);
                y2k::lab::appendClippedDisc (v, x, y, r * 1.10f, PinkXP::dark.withAlpha (col.getFloatAlpha() * 0.65f), clip, 10);
                y2k::lab::appendClippedDisc (v, x, y, r * 0.88f, col, clip, 10);
                y2k::lab::appendClippedDisc (v, x - r * 0.28f, y - r * 0.28f,
                                             juce::jmax (0.7f, r * 0.34f),
                                             PinkXP::hl.withAlpha (col.getFloatAlpha() * 0.92f), clip, 8);
                break;
            }
            case CraftSkin::modern:
            {
                y2k::lab::appendClippedDisc (v, x, y, juce::jmin (3.8f, radius * 0.82f), col, clip, 10);
                break;
            }
            case CraftSkin::glass:
            {
                const float r = juce::jmin (4.6f, radius);
                if (! chromaKey)
                    y2k::lab::appendClippedDisc (v, x, y, r * 1.55f, col.withMultipliedAlpha (dark ? 0.20f : 0.14f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, r, col.withMultipliedAlpha (0.68f), clip, 12);
                const auto rim = dark ? juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.60f)
                                      : col.darker (0.30f).withAlpha (col.getFloatAlpha() * 0.65f);
                y2k::lab::appendClippedCircleOutline (v, x, y, r, 0.85f, rim, clip, 12);
                y2k::lab::appendClippedDisc (v, x - r * 0.28f, y - r * 0.28f,
                                             juce::jmax (0.7f, r * 0.28f),
                                             juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.82f), clip, 8);
                break;
            }
            case CraftSkin::neon:
            {
                const float r = juce::jmin (4.6f, radius);
                if (! chromaKey)
                    y2k::lab::appendClippedDisc (v, x, y, r * 2.10f, col.withMultipliedAlpha (dark ? 0.22f : 0.16f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, r * 1.05f, col, clip, 10);
                y2k::lab::appendClippedDisc (v, x, y, juce::jmax (0.8f, r * 0.50f),
                                             PinkXP::Craft::adaptiveNeonCore (col, 0.82f), clip, 8);
                break;
            }
            case CraftSkin::crt:
            {
                const float px = x, py = y;
                const float r = juce::jmin (4.0f, radius);
                const auto beam = dark ? PinkXP::Craft::adaptiveNeonCore (col, 0.58f) : col.darker (0.28f);
                if (! chromaKey)
                    y2k::lab::appendClippedDisc (v, px, py, r * 1.45f, col.withMultipliedAlpha (dark ? 0.26f : 0.16f), clip, 8);
                const float h = juce::jmax (1.2f, r * 0.85f);
                y2k::lab::appendClippedQuad (v, { px - h, py - 0.6f, h * 2.0f, 1.2f }, clip, beam);
                y2k::lab::appendClippedQuad (v, { px - 0.6f, py - h, 1.2f, h * 2.0f }, clip, beam);
                break;
            }
        }
    }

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
    resetTunnelRings (tunnelActiveRingsFor (barCountIdx));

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

void VisualStageModule::resetTunnelRings (int activeRings)
{
    const int count = juce::jlimit (1, kTunnelRings, activeRings);
    const float baseTwist = wrappedPhase (phaseAngle, 0.65);
    for (int i = 0; i < kTunnelRings; ++i)
    {
        auto& ring = tunnelRings[(size_t) i];
        ring.z     = (i < count) ? ((float) (i + 1) / (float) count) : 1.0f;
        ring.twist = baseTwist + (float) i * 0.14f;
        ring.kick  = 0.0f;
        ring.bins.fill (0.0f);
    }
    lastTunnelActiveRings = count;
}

void VisualStageModule::initSimulationBuffers()
{
    sonarGrid.assign ((size_t) (kSonarSlots * kSonarRings), 0.0f);

    resetTunnelRings (tunnelActiveRingsFor (barCountIdx));

    for (int i = 0; i < kMaxParticles; ++i)
    {
        const uint32_t h1 = fastHash ((uint32_t) (i * 2654435761u + 17u));
        const uint32_t h2 = fastHash (h1 ^ 0x9E3779B9u);
        auto& p = particles[(size_t) i];
        p.angle      = ((float) (h1 & 0xFFFFu) / 65535.0f) * y2k::lab::kTwoPi;
        const float shell = (float) (i % 3) * 0.24f + 0.18f;
        p.baseRadius = juce::jlimit (0.16f, 0.88f, shell + ((float) (h2 & 0xFFu) / 255.0f) * 0.20f);
        p.radius01   = p.baseRadius;
        p.angularVel = (0.28f + ((float) ((h2 >> 8) & 0xFFu) / 255.0f) * 0.85f) * (((i & 1) == 0) ? 1.0f : -0.75f);
        p.radialVel  = 0.0f;
        p.size       = 1.5f + ((float) ((h2 >> 16) & 0xFFu) / 255.0f) * 2.1f;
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
        { 4, 0, 0, 2, 3, 1 }, // Lissajous Rose: 7-Petal, Dual Accent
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
    return content;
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
// Orthogonal Theme + Skin Colour Sampling (Dark & Light Polarity Safe)
// ==========================================================
void VisualStageModule::ensureColorLut() const noexcept
{
    const juce::uint32 gen  = PinkXP::getAppearanceGeneration();
    const auto         skin = activeCraftSkin();
    const bool         dark = y2k::lab::isDarkCanvas();
    const int          sk   = (int) skin;

    if (colorLutValid_ && colorLutGen_ == gen && colorLutMode_ == colorMode
        && colorLutSkin_ == sk && colorLutDark_ == dark)
        return;

    const auto pid    = polarColorAt (colorMode);
    const bool hasSec = PinkXP::Craft::hasDistinctAccent2();

    for (int i = 0; i < kColorLutSize; ++i)
    {
        const float u = (float) i / (float) (kColorLutSize - 1);
        juce::Colour c;
        if (pid == y2k::palette::PaletteId::theme)
        {
            const float mapped = dark ? (0.18f + u * 0.82f) : (0.20f + u * 0.76f);
            const auto rampC = PinkXP::sampleChartRamp (juce::jlimit (0.0f, 1.0f, mapped));
            if (hasSec && u > 0.55f)
            {
                const auto secC = y2k::palette::meterSecondaryOn (PinkXP::content, false, rampC, dark ? 2.8f : 2.4f);
                const float secMix = ((u - 0.55f) / 0.45f) * 0.44f;
                c = PinkXP::Craft::interpolateVivid (rampC, secC, secMix);
            }
            else
            {
                c = rampC;
            }
            if (! dark)
                c = c.withMultipliedSaturation (1.06f);
        }
        else if (pid == y2k::palette::PaletteId::dualAccent)
        {
            c = y2k::palette::sampleDualPole (u, PinkXP::content, true, dark ? 2.8f : 2.5f);
            if (dark && u > 0.78f)
                c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.78f) * 2.0f);
        }
        else
        {
            c = y2k::palette::samplePalette (pid, u, ! dark);
        }

        switch (skin)
        {
            case CraftSkin::chrome:
                if (dark && u > 0.68f)
                    c = c.interpolatedWith (PinkXP::hl, (u - 0.68f) / 0.32f * 0.42f);
                else if (! dark && u < 0.38f)
                    c = c.darker (0.20f);
                break;
            case CraftSkin::glass:
                if (dark)
                    c = c.interpolatedWith (juce::Colours::white, 0.14f);
                else
                    c = c.withMultipliedSaturation (1.12f).darker (0.10f);
                break;
            case CraftSkin::neon:
                c = c.withMultipliedSaturation (1.15f);
                if (dark && u > 0.72f)
                    c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.72f) / 0.28f * 0.55f);
                break;
            case CraftSkin::crt:
                if (dark && u > 0.74f)
                    c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.74f) / 0.26f * 0.50f);
                else if (! dark)
                    c = c.darker (0.22f);
                break;
            case CraftSkin::pixelXP:
            case CraftSkin::modern:
            default:
                break;
        }

        colorLut_[(size_t) i] = c;
    }

    colorLutGen_   = gen;
    colorLutMode_  = colorMode;
    colorLutSkin_  = sk;
    colorLutDark_  = dark;
    colorLutValid_ = true;
}

juce::Colour VisualStageModule::sampleColor (float t, float alpha) const noexcept
{
    ensureColorLut();
    const int idx = juce::jlimit (0, kColorLutSize - 1,
                                  juce::roundToInt (juce::jlimit (0.0f, 1.0f, t) * (float) (kColorLutSize - 1)));
    return colorLut_[(size_t) idx].withMultipliedAlpha (juce::jlimit (0.0f, 1.0f, alpha));
}

// ==========================================================
// Real-Time Frame Analysis & Simulation (All 8 Modes)
// ==========================================================
void VisualStageModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this))
        return;
    processFrameSnapshot (frame);
}

AnalyserHub::FftSpec VisualStageModule::activeFftSpec() const noexcept
{
    switch (fftMode)
    {
        case 1:  return AnalyserHub::FftSpec::beatClub();
        case 2:  return AnalyserHub::FftSpec::fixed (2048);
        case 3:  return AnalyserHub::FftSpec::fixed (4096);
        case 0:
        default: return AnalyserHub::FftSpec::multiRes();
    }
}

void VisualStageModule::processFrameSnapshot (const AnalyserHub::FrameSnapshot& frame)
{
    // A stalled editor must not skip a whole turn, or destabilise the particle springs.
    const float dt = std::isfinite (frame.dtSec) ? juce::jlimit (0.f, .10f, frame.dtSec) : 0.f;
    simTime += (double) dt;

    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const float fMinBar = (fftMode == 1) ? 34.0f : 28.0f;
    hub.getSpectrumMagnitudesBlendedLR (specL, specR, nBars, fMinBar, 18000.0f, false, y2k::fscale::Scale::log, activeFftSpec());

    // 按 FFT 响应挡位匹配极坐标辐条包络动力学与径向对比度：
    //   · Beat 512   : 极速俱乐部鼓点弹跳（快起快落 + 峰值陡降 + 辐条对比锐化，杜绝糊成半圆死墙）
    //   · Multi-Res  : 低频锁定 + 外圈敏捷的默认均衡响应
    //   · Balanced 2K: 经典工作室平滑阻尼
    //   · Harmonic 4K: 丝滑泛音花瓣绽放与舒缓余韵
    float atkRate = 34.0f, relRate = 13.0f, pkRate = 0.45f, contrastPow = 1.0f;
    switch (fftMode)
    {
        case 1: atkRate = 54.0f; relRate = 24.0f; pkRate = 0.78f; contrastPow = 1.24f; break;
        case 2: atkRate = 28.0f; relRate = 10.5f; pkRate = 0.40f; contrastPow = 1.02f; break;
        case 3: atkRate = 22.0f; relRate =  7.5f; pkRate = 0.28f; contrastPow = 0.96f; break;
        case 0:
        default: break;
    }

    const float atk = 1.0f - std::exp (-dt * atkRate);
    const float rel = 1.0f - std::exp (-dt * relRate);
    const float pkFall = dt * pkRate;
    float panSum = 0.f;
    float bSum = 0.0f, mSum = 0.0f, hSum = 0.0f;
    int   bCnt = 0,    mCnt = 0,    hCnt = 0;

    for (int i = 0; i < nBars; ++i)
    {
        const float u     = (float) i / (float) juce::jmax (1, nBars - 1);
        float normL = (i < specL.size() ? polarDbToNorm (specL[i], u) : 0.0f);
        float normR = (i < specR.size() ? polarDbToNorm (specR[i], u) : 0.0f);
        if (contrastPow != 1.0f)
        {
            normL = (normL > 0.0f) ? std::pow (normL, contrastPow) : 0.0f;
            normR = (normR > 0.0f) ? std::pow (normR, contrastPow) : 0.0f;
        }
        const float rawCL = normL * reactivity;
        const float rawCR = normR * reactivity;
        const float cL    = std::isfinite (rawCL) ? juce::jlimit (0.0f, 1.0f, rawCL) : 0.0f;
        const float cR    = std::isfinite (rawCR) ? juce::jlimit (0.0f, 1.0f, rawCR) : 0.0f;
        if (! std::isfinite (barValL[(size_t) i]))  barValL[(size_t) i]  = 0.0f;
        if (! std::isfinite (barValR[(size_t) i]))  barValR[(size_t) i]  = 0.0f;
        if (! std::isfinite (peakValL[(size_t) i])) peakValL[(size_t) i] = 0.0f;
        if (! std::isfinite (peakValR[(size_t) i])) peakValR[(size_t) i] = 0.0f;
        barValL[(size_t) i] += (cL - barValL[(size_t) i]) * (cL > barValL[(size_t) i] ? atk : rel);
        barValR[(size_t) i] += (cR - barValR[(size_t) i]) * (cR > barValR[(size_t) i] ? atk : rel);
        peakValL[(size_t) i] = juce::jmax (barValL[(size_t) i], juce::jmax (0.0f, peakValL[(size_t) i] - pkFall));
        peakValR[(size_t) i] = juce::jmax (barValR[(size_t) i], juce::jmax (0.0f, peakValR[(size_t) i] - pkFall));

        panSum += barValR[(size_t) i] - barValL[(size_t) i];
        const float avg = 0.5f * (barValL[(size_t) i] + barValR[(size_t) i]);
        if (u < 0.22f)      { bSum += avg; ++bCnt; }
        else if (u < 0.65f) { mSum += avg; ++mCnt; }
        else                { hSum += avg; ++hCnt; }
    }

    const float priorLow = bassEnergy, priorMid = midEnergy, priorHigh = highEnergy;
    bassEnergy  = bCnt > 0 ? (bSum / (float) bCnt) : 0.0f;
    midEnergy   = mCnt > 0 ? (mSum / (float) mCnt) : 0.0f;
    highEnergy  = hCnt > 0 ? (hSum / (float) hCnt) : 0.0f;
    const float rawWidth = frame.has (AnalyserHub::Kind::Phase) ? frame.phase.width : 0.35f;
    const float rawCorr  = frame.has (AnalyserHub::Kind::Phase) ? frame.phase.correlation : 0.5f;
    const float widthTarget = std::isfinite (rawWidth) ? juce::jlimit (0.0f, 2.0f, rawWidth) : 0.35f;
    const float followStereo = -std::expm1 (-dt * 12.f);
    const float corrTarget = std::isfinite (rawCorr) ? juce::jlimit (-1.f, 1.f, rawCorr) : .5f;
    stereoWidth += (widthTarget - stereoWidth) * followStereo;
    correlation += (corrTarget - correlation) * followStereo;
    stereoPan += (panSum / nBars - stereoPan) * followStereo;

    // Compare the rise at a consistent time scale, independent of display refresh rate.
    const float bassDelta = (bassEnergy - prevBass) / juce::jmax (.25f, dt * 60.f);
    prevBass = bassEnergy;
    bool kickTriggered = false;
    if (bassDelta > 0.10f && bassEnergy > 0.38f && kickEnvelope < 0.58f)
    {
        kickTriggered = true;
        kickEnvelope = 1.0f;
        shockwaves[(size_t) nextShockwave] = { 0.02f, 0.94f };
        nextShockwave = (nextShockwave + 1) % kMaxShockwaves;
        if (glitchKick && bassDelta > 0.12f)
            glitchTimer = 0.15f;
    }
    // Exact cascade of a decaying impulse and a mechanical follower. The wheel
    // accelerates into a beat instead of teleporting to its maximum excursion.
    const float release = std::exp (-dt * 8.2f), attack = std::exp (-dt * 28.f);
    bassPulse = bassPulse * attack + kickEnvelope * (28.f / (28.f - 8.2f)) * (release - attack);
    kickEnvelope *= release;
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
        const int oscN = (int) juce::jmin (frame.oscL.size(), frame.oscR.size());
        if (oscN >= 1024)
        {
            int start = oscN - 512;
            for (int i = oscN - 384; i > oscN - 1024; --i)
            {
                const float prevS = frame.oscL[(size_t) (i - 1)];
                const float curS  = frame.oscL[(size_t) i];
                if (std::isfinite (prevS) && std::isfinite (curS) && prevS <= 0.0f && curS > 0.0f)
                {
                    start = i;
                    break;
                }
            }
            const float safeReact = std::isfinite (reactivity) ? reactivity : 1.0f;
            // A triangular low-pass before 3:1 decimation removes single-sample
            // flicker. Track the sub-sample crossing with the same delay on L and R.
            const float s0 = frame.oscL[(size_t) (start - 1)], s1 = frame.oscL[(size_t) start];
            const float fraction = s0 <= 0.f && s1 > 0.f && std::isfinite (s1 - s0)
                                 ? s1 / (s1 - s0) : 0.f;
            const float blend = -std::expm1 (-dt * (fftMode == 1 ? 28.f : 18.f));
            auto sample = [fraction, safeReact] (const auto& buffer, int idx)
            {
                float sum = 0.f;
                for (int k = -3; k <= 2; ++k)
                {
                    const float x = buffer[(size_t) (idx + k)];
                    if (std::isfinite (x))
                        sum += juce::jlimit (-4.f, 4.f, x) * (3.f - std::abs (k + fraction));
                }
                return sum * (safeReact / 9.f);
            };
            for (size_t i = 0; i < waveSamples.size(); ++i)
            {
                const int idx = juce::jlimit (3, oscN - 3, start + int (3 * i));
                waveSamples[i] += (sample (frame.oscL, idx) - waveSamples[i]) * blend;
                waveSamplesR[i] += (sample (frame.oscR, idx) - waveSamplesR[i]) * blend;
            }
        }
    }

    // Integrate a damped shaft angle. Multiplying an instantaneous reading by
    // elapsed time would make even a small level change jump across the dial.
    if (isThemeExclusive())
    {
        const float step = juce::jlimit(0.f,.10f,dt);
        auto follow = [step] (float previous, float input, float gain)
        {
            const auto target = juce::jlimit (0.f,1.f,input*gain);
            const float blend = 1.f - std::exp (-step * (target > previous ? 16.f : 6.f));
            return previous + (target-previous)*blend;
        };
        bassEnergy = follow(priorLow,bassEnergy,1.32f);
        midEnergy = follow(priorMid,midEnergy,1.48f);
        highEnergy = follow(priorHigh,highEnergy,1.58f);
        const float drive = juce::jmin (1.f,bassEnergy*.85f+midEnergy*.57f+highEnergy*.49f);
        phaseAngle += (double) step * rotationSpeed * (2.45*drive + .73*bassPulse);
    }
    const float speedMul = 0.30f + rotationSpeed * 1.75f;
    const double speedMulD = 0.30 + (double) rotationSpeed * 1.75;
    if (! isThemeExclusive()) phaseAngle += (double) dt * speedMulD * (0.65 + (double) bassEnergy * 0.85);

    if (! draggingInteractive)
    {
        velX *= std::exp (-dt * 3.5f);
        velY *= std::exp (-dt * 3.5f);
        rotX += (double) dt * (0.28 * speedMulD + (double) velX);
        rotY += (double) dt * (0.48 * speedMulD * (1.0 + (double) bassPulse * 1.4) + (double) velY);
        rotZ += (double) dt * (0.14 * speedMulD);
        rotW += (double) dt * (0.36 * speedMulD * (0.5 + (double) stereoWidth * 1.4));
        roseWarpX *= std::exp (-dt * 1.8f);
        roseWarpY *= std::exp (-dt * 1.8f);
        attractorStrength *= std::exp (-dt * 3.2f);
    }

    // Do not show frozen history when returning from a different preset.
    const float decayTrail = std::exp (-dt * 2.6f);
    for (auto& rt : roseTrails)
        rt.alpha *= decayTrail;
    if (interactionMode() == (int) Mode::sonicSonar)
    {
        sonarAngle = std::fmod (sonarAngle + dt * (1.05f + rotationSpeed * 2.5f), y2k::lab::kTwoPi);
        const float decay = std::exp (-dt * (activeCraftSkin() == CraftSkin::crt ? 0.42f : 0.62f));
        for (float& cell : sonarGrid) cell *= decay;
        const int curSlot = juce::jlimit (0, kSonarSlots - 1,
                                          (int) ((sonarAngle / y2k::lab::kTwoPi) * (float) kSonarSlots));
        if (lastSonarSlot < 0) lastSonarSlot = curSlot;
        int s = lastSonarSlot;
        for (int step = 0; step < kSonarSlots; ++step)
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
    else if (interactionMode() == (int) Mode::lissajousRose)
    {
        roseTrailAccum += dt * (10.0f + rotationSpeed * 8.0f);
        if (roseTrailAccum >= 1.0f)
        {
            roseTrailAccum -= std::floor (roseTrailAccum);
            auto& dst = roseTrails[(size_t) roseTrailWrite];
            dst.phase = phaseAngle;
            dst.morph = stereoWidth * 0.85f + midEnergy * 0.45f;
            dst.gain  = 0.25f + bassEnergy * 0.58f + highEnergy * 0.32f;
            dst.alpha = 0.88f;
            for (int i = 0; i < kRosePts; ++i)
            {
                const int wi = (i * 128) / kRosePts;
                dst.wave[(size_t) i] = 0.5f * (waveSamples[(size_t) wi] + waveSamplesR[(size_t) wi]);
            }
            roseTrailWrite = (roseTrailWrite + 1) % kRoseTrailCount;
        }
    }
    else if (interactionMode() == (int) Mode::vortexTunnel)
    {
        const int activeRings = tunnelActiveRingsFor (barCountIdx);
        if (lastTunnelActiveRings != activeRings)
            resetTunnelRings (activeRings);

        const float flySpeed = dt * (0.24f + rotationSpeed * 0.48f + bassEnergy * 0.34f + bassPulse * 0.18f);
        for (int i = 0; i < activeRings; ++i)
        {
            auto& ring = tunnelRings[(size_t) i];
            ring.z -= flySpeed;
            ring.twist += dt * (0.18f * speedMul * (0.6f + stereoWidth));
            if (ring.z <= 0.0f)
            {
                ring.z += 1.0f;
                if (ring.z <= 0.0f)
                    ring.z = 1.0f;
                ring.twist = wrappedPhase (phaseAngle, 0.65);
                ring.kick  = kickTriggered ? 1.0f : bassPulse;
                for (int b = 0; b < kTunnelBins; ++b)
                {
                    const int src = juce::jlimit (0, nBars - 1, (b * nBars) / kTunnelBins);
                    ring.bins[(size_t) b] = 0.5f * (barValL[(size_t) src] + barValR[(size_t) src]);
                }
            }
        }
    }
    else if (interactionMode() == (int) Mode::gravityNebula)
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
                p.radialVel += 0.50f + bassEnergy * 0.60f;

            const float targetR = juce::jlimit (0.16f, 0.90f, p.baseRadius + (p.energy - 0.25f) * 0.24f);
            const float spring  = (targetR - p.radius01) * 7.5f;
            p.radialVel = (p.radialVel + spring * dt) * std::exp (-dt * 4.2f);
            p.radius01  = juce::jlimit (0.12f, 0.93f, p.radius01 + p.radialVel * dt);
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
    const float baseSz = juce::jlimit (2.2f, 4.6f, radius * 0.034f);

    auto drawMotif = [&] (float mx, float my, float sz, juce::Colour mc)
    {
        switch (pat)
        {
            case PinkXP::DesktopPattern::pixelStars:
                y2k::lab::appendClippedQuad (v, { mx - sz * 1.2f, my - 0.75f, sz * 2.4f, 1.5f }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - 0.75f, my - sz * 1.2f, 1.5f, sz * 2.4f }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - 1.0f, my - 1.0f, 2.0f, 2.0f }, clip, PinkXP::hl.withAlpha (mc.getFloatAlpha()));
                break;
            case PinkXP::DesktopPattern::hearts:
                y2k::lab::appendBitmapGlyph (v, 43, { mx - sz, my - sz, sz * 2.0f, sz * 2.0f }, mc, clip);
                break;
            case PinkXP::DesktopPattern::pixelFlower:
            {
                const float d = sz * 0.65f;
                const float p = juce::jmax (1.4f, sz * 0.45f);
                y2k::lab::appendClippedQuad (v, { mx - d - p * 0.5f, my - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx + d - p * 0.5f, my - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - p * 0.5f, my - d - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - p * 0.5f, my + d - p * 0.5f, p, p }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx - p * 0.4f, my - p * 0.4f, p * 0.8f, p * 0.8f }, clip,
                                             PinkXP::hl.withAlpha (mc.getFloatAlpha()));
                break;
            }
            case PinkXP::DesktopPattern::bubbles:
                y2k::lab::appendClippedCircleOutline (v, mx, my, sz * 0.88f, 1.0f, mc, clip, 12);
                y2k::lab::appendClippedDisc (v, mx - sz * 0.25f, my - sz * 0.25f, sz * 0.25f,
                                             PinkXP::hl.withAlpha (mc.getFloatAlpha() * 0.90f), clip, 6);
                break;
            case PinkXP::DesktopPattern::bigDots:
                y2k::lab::appendClippedDisc (v, mx, my, sz * 0.80f, mc, clip, 10);
                break;
            case PinkXP::DesktopPattern::checker:
            {
                const float h = sz * 0.55f;
                y2k::lab::appendClippedQuad (v, { mx - h, my - h, h, h }, clip, mc);
                y2k::lab::appendClippedQuad (v, { mx, my, h, h }, clip, mc);
                break;
            }
            case PinkXP::DesktopPattern::diagStripes:
                y2k::lab::appendClippedLine (v, mx - sz, my + sz * 0.65f, mx + sz * 0.3f, my - sz * 0.65f, 0.9f, mc, clip);
                y2k::lab::appendClippedLine (v, mx - sz * 0.3f, my + sz * 0.65f, mx + sz, my - sz * 0.65f, 0.9f, mc, clip);
                break;
            case PinkXP::DesktopPattern::zigzag:
                y2k::lab::appendClippedLine (v, mx - sz, my + sz * 0.45f, mx, my - sz * 0.55f, 0.9f, mc, clip);
                y2k::lab::appendClippedLine (v, mx, my - sz * 0.55f, mx + sz, my + sz * 0.45f, 0.9f, mc, clip);
                break;
            case PinkXP::DesktopPattern::crossHatch:
                y2k::lab::appendClippedLine (v, mx - sz * 0.75f, my - sz * 0.75f, mx + sz * 0.75f, my + sz * 0.75f, 0.75f, mc, clip);
                y2k::lab::appendClippedLine (v, mx + sz * 0.75f, my - sz * 0.75f, mx - sz * 0.75f, my + sz * 0.75f, 0.75f, mc, clip);
                break;
            case PinkXP::DesktopPattern::scanGrid:
            default:
                appendDiamond (v, mx, my, sz * 0.75f, sz * 0.75f, mc, clip);
                break;
        }
    };

    const float anchorSz = baseSz * (1.0f + bassPulse * 0.28f);
    for (int i = 0; i < 4; ++i)
    {
        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kPi * 0.5f) + y2k::lab::kPi * 0.25f;
        drawMotif (cx + std::cos (a) * radius, cy + std::sin (a) * radius, anchorSz, col);
    }

    const float haloEnergy = juce::jlimit (0.0f, 1.0f, highEnergy * 0.7f + midEnergy * 0.4f + bassPulse * 0.5f);
    for (int i = 0; i < 8; ++i)
    {
        const double dir = (i % 2 == 0) ? 0.30 : -0.22;
        const float a = (float) i * (y2k::lab::kTwoPi / 8.0f) + wrappedPhase (phaseAngle, dir);
        const float twinkle = 0.5f + 0.5f * std::sin (wrappedPhase (simTime, 2.2 + (double) (i % 3) * 0.9) + (float) i * 1.7f);
        const float rOff = radius * (0.91f + 0.09f * twinkle + bassPulse * 0.04f);
        const float s = baseSz * (0.52f + 0.48f * twinkle * (0.5f + haloEnergy * 0.7f));
        const float ma = (0.14f + 0.46f * twinkle * (0.35f + haloEnergy * 0.85f)) * col.getFloatAlpha();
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
        case CraftSkin::device:
            y2k::lab::device::dial (v, cx, cy, maxR * .97f, innerR, accentA.withAlpha (.67f), baseInk, clip);
            break;
        case CraftSkin::pixelXP:
        {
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
            const float arm = juce::jlimit (6.0f, 11.0f, maxR * 0.09f);
            const auto bCol = accentA.withAlpha (0.44f);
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
            const auto rimDark = (dark ? PinkXP::dark : PinkXP::ink).withAlpha (dark ? 0.38f : 0.24f);
            const auto rimHi   = (dark ? PinkXP::hl : accentA).withAlpha (dark ? 0.46f : 0.30f);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.98f, 1.8f, rimDark, clip, 64);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.96f, 0.9f, rimHi, clip, 64);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.1f, rimHi.withMultipliedAlpha (0.75f), clip, 48);
            for (int i = 0; i < 36; ++i)
            {
                const float a = (float) i * (y2k::lab::kTwoPi / 36.0f);
                const bool maj = (i % 3 == 0);
                const float r0 = maxR * (maj ? 0.89f : 0.93f);
                y2k::lab::appendClippedLine (v, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                                             cx + std::cos (a) * maxR * 0.96f, cy + std::sin (a) * maxR * 0.96f,
                                             maj ? 0.85f : 0.45f, maj ? rimHi : baseInk, clip);
            }
            break;
        }
        case CraftSkin::modern:
        {
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 0.8f, baseInk.withMultipliedAlpha (0.85f), clip, 64);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 0.8f, baseInk.withMultipliedAlpha (0.70f), clip, 56);
            for (int q = 0; q < 4; ++q)
            {
                const float a = (float) q * (y2k::lab::kPi * 0.5f);
                y2k::lab::appendClippedLine (v, cx + std::cos (a) * maxR * 0.92f, cy + std::sin (a) * maxR * 0.92f,
                                             cx + std::cos (a) * maxR * 1.00f, cy + std::sin (a) * maxR * 1.00f,
                                             0.6f, accentA.withAlpha (0.45f), clip);
            }
            break;
        }
        case CraftSkin::glass:
        {
            const auto rimCol = dark ? juce::Colours::white.withAlpha (0.34f)
                                     : accentA.withAlpha (0.34f);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 2.2f, accentA.withAlpha (0.14f), clip, 64);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.97f, 0.9f, rimCol, clip, 64);
            if (dark)
                y2k::lab::appendClippedRingArc (v, cx, cy, maxR * 0.80f, maxR * 0.96f,
                                                -2.45f, -0.72f, 20,
                                                juce::Colours::white.withAlpha (0.01f),
                                                juce::Colours::white.withAlpha (0.13f), clip);
            if (innerR > 10.0f)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.0f, rimCol.withMultipliedAlpha (0.75f), clip, 48);
            break;
        }
        case CraftSkin::neon:
        {
            const int segs = 12;
            const float step = y2k::lab::kTwoPi / (float) segs;
            const float neonSpin = wrappedPhase (phaseAngle, 0.35);
            for (int i = 0; i < segs; ++i)
            {
                const float a0 = neonSpin + (float) i * step + 0.06f;
                const float a1 = a0 + step * 0.58f;
                const auto arcCol = (i % 2 == 0) ? accentA : accentB;
                y2k::lab::appendClippedRingArc (v, cx, cy, maxR * 0.95f, maxR * 0.99f, a0, a1, 3,
                                                arcCol.withAlpha (0.16f), arcCol.withAlpha (0.42f), clip);
            }
            if (innerR > 10.0f)
            {
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 2.6f, accentA.withAlpha (0.14f), clip, 48);
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.0f, accentA.withAlpha (0.50f), clip, 48);
            }
            break;
        }
        case CraftSkin::crt:
        {
            const auto pCol = sampleColor (0.72f, dark ? 0.32f : 0.28f);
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

    drawThemeBezelMotifs (v, cx, cy, maxR * 0.97f, accentB.withAlpha (dark ? 0.62f : 0.50f), clip);
}

void VisualStageModule::drawSkinCoreHub (std::vector<float>& v,
                                         float cx, float cy, float coreR,
                                         float energy,
                                         juce::Rectangle<float> clip) const
{
    if (coreR < 2.0f)
        return;

    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const auto cIn  = sampleColor (0.22f + energy * 0.32f, 0.28f + energy * 0.40f);
    const auto cRim = sampleColor (0.85f, 0.94f);

    switch (skin)
    {
        case CraftSkin::device:
            if (! chromaKey)
                y2k::lab::appendClippedDisc (v, cx, cy, coreR, cIn, clip, 20);
            y2k::lab::device::marker (v, PinkXP::getCurrentSkin(), cx, cy, coreR * .86f, cRim, clip);
            break;
        case CraftSkin::pixelXP:
        {
            // Authentic 8-bit symmetric pixel circle + crisp inner pixel glint (NO awkward square!)
            const float stepPx = (coreR >= 22.0f) ? 3.0f : 2.0f;
            appendSteppedPixelDisc (v, cx, cy, coreR, stepPx, cIn, cRim, clip);
            if (coreR >= 7.0f)
            {
                const float icx = std::floor (cx);
                const float icy = std::floor (cy);
                const auto hiCol = (dark ? PinkXP::hl : juce::Colours::white).withAlpha (0.82f);
                // Crisp center 4-point pixel sparkle
                const float arm = (coreR >= 14.0f) ? 4.0f : 2.0f;
                y2k::lab::appendClippedQuad (v, { icx - arm, icy - 1.0f, arm * 2.0f, 2.0f }, clip, cRim.withAlpha (0.72f));
                y2k::lab::appendClippedQuad (v, { icx - 1.0f, icy - arm, 2.0f, arm * 2.0f }, clip, cRim.withAlpha (0.72f));
                y2k::lab::appendClippedQuad (v, { icx - 1.0f, icy - 1.0f, 2.0f, 2.0f }, clip, hiCol);
                // Subtle top-left retro dome glint pixel
                if (coreR >= 11.0f)
                    y2k::lab::appendClippedQuad (v, { std::floor (cx - coreR * 0.42f), std::floor (cy - coreR * 0.42f), 2.0f, 2.0f }, clip, hiCol);
            }
            break;
        }
        case CraftSkin::chrome:
        {
            // Machined CNC concentric metallic cap + smooth specular crescent + center spindle pin
            const auto outerMetal = dark ? PinkXP::dark.interpolatedWith (cIn, 0.45f)
                                         : cIn.darker (0.28f).withAlpha (0.82f);
            const auto innerMetal = cIn.interpolatedWith (PinkXP::hl, dark ? 0.28f : 0.20f);
            y2k::lab::appendClippedDisc (v, cx, cy, coreR, outerMetal, clip, 32);
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 0.72f, innerMetal, clip, 28);
            // Smooth curved specular rim arc along top-left
            y2k::lab::appendClippedRingArc (v, cx, cy, coreR * 0.74f, coreR * 0.94f, -2.55f, -0.60f, 14,
                                            PinkXP::hl.withAlpha (0.10f), PinkXP::hl.withAlpha (dark ? 0.65f : 0.85f), clip);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.8f,
                                                  PinkXP::hl.interpolatedWith (cRim, 0.50f), clip, 32);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR * 0.72f, 0.9f,
                                                  (dark ? juce::Colours::black : PinkXP::dark).withAlpha (0.38f), clip, 28);
            y2k::lab::appendClippedDisc (v, cx, cy, juce::jmax (1.5f, coreR * 0.16f), PinkXP::hl.withAlpha (0.85f), clip, 10);
            break;
        }
        case CraftSkin::modern:
        {
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 0.86f, cIn.withMultipliedAlpha (0.60f), clip, 28);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.15f, cRim, clip, 32);
            break;
        }
        case CraftSkin::glass:
        {
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 1.12f, cIn.withMultipliedAlpha (0.26f), clip, 28);
            y2k::lab::appendClippedDisc (v, cx, cy, coreR * 0.88f, cIn.withMultipliedAlpha (0.56f), clip, 28);
            y2k::lab::appendClippedRingArc (v, cx, cy, coreR * 0.48f, coreR * 0.85f, -2.5f, -0.6f, 12,
                                            juce::Colours::white.withAlpha (0.04f), juce::Colours::white.withAlpha (0.55f), clip);
            const auto glassRim = dark ? juce::Colours::white.withAlpha (0.55f)
                                       : cRim.darker (0.18f).withAlpha (0.72f);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.3f, glassRim, clip, 32);
            break;
        }
        case CraftSkin::neon:
        {
            if (! chromaKey)
                y2k::lab::appendClippedDisc (v, cx, cy, coreR * 1.50f, cRim.withAlpha (dark ? (0.16f + energy * 0.12f) : 0.10f), clip, 28);
            y2k::lab::appendClippedDisc (v, cx, cy, coreR, cIn, clip, 28);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 3.0f, cRim.withAlpha (0.34f), clip, 32);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.25f, PinkXP::Craft::adaptiveNeonCore (cRim, 0.72f), clip, 32);
            break;
        }
        case CraftSkin::crt:
        {
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 2.0f, cRim.withAlpha (0.26f), clip, 24);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, coreR, 1.0f,
                                                  dark ? PinkXP::Craft::adaptiveNeonCore (cRim, 0.55f) : cRim.darker (0.25f), clip, 24);
            y2k::lab::appendClippedLine (v, cx - coreR * 0.48f, cy, cx + coreR * 0.48f, cy, 0.6f, cRim, clip);
            y2k::lab::appendClippedLine (v, cx, cy - coreR * 0.48f, cx, cy + coreR * 0.48f, 0.6f, cRim, clip);
            break;
        }
    }
}

void VisualStageModule::drawSkinCrtScanlines (std::vector<float>& v, juce::Rectangle<float> clip) const
{
    // SkinCraft::drawCanvasFinishOverlay already renders calibrated CRT scanlines & vignette.
    // Adding extra opaque black bands inside the vertex stream double-darkened light themes.
    juce::ignoreUnused (v, clip);
}

// ==========================================================
// Mode 0: Orbital Ring (360-deg Spectrum + Skin-Crafted Bars)
// ==========================================================
void VisualStageModule::buildOrbitalRingVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                               float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const float baseR = maxR * (0.40f + bassPulse * 0.045f);
    const float barMaxLen = maxR * 0.52f;

    drawSkinReticle (v, cx, cy, maxR, baseR, clip);

    for (const auto& sw : shockwaves)
    {
        if (sw.alpha > 0.02f)
        {
            const float sr = baseR + sw.radius01 * (maxR - baseR);
            const auto sc = sampleColor (0.90f, sw.alpha * (skin == CraftSkin::neon ? 0.72f : 0.50f));
            y2k::lab::appendClippedCircleOutline (v, cx, cy, sr, skin == CraftSkin::neon ? 2.2f : 1.4f, sc, clip, 48);
        }
    }

    const float coreR = baseR * (0.34f + bassEnergy * 0.30f + bassPulse * 0.12f);
    drawSkinCoreHub (v, cx, cy, coreR, bassEnergy, clip);

    if (glitchKick && glitchTimer > 0.0f)
    {
        const float gs = (glitchTimer / 0.15f) * 6.0f * std::sin (wrappedPhase (phaseAngle, 23.0));
        if (std::abs (gs) > 0.6f)
        {
            y2k::lab::appendClippedCircleOutline (v, cx + gs, cy, baseR, 1.3f, y2k::lab::primaryAccent().withAlpha (0.48f), clip, 48);
            y2k::lab::appendClippedCircleOutline (v, cx - gs, cy, baseR, 1.3f, y2k::lab::secondaryAccent().withAlpha (0.48f), clip, 48);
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

        const float a = -y2k::lab::kPi * 0.5f + ((float) s + 0.5f) * slotStep + (mirrorMode == 1 ? wrappedPhase (phaseAngle, 1.0) : 0.0f);
        const float cosA = std::cos (a);
        const float sinA = std::sin (a);
        const auto cIn  = sampleColor (colorU, 0.58f + 0.42f * val);
        const auto cOut = dark ? PinkXP::Craft::adaptiveNeonCore (sampleColor (colorU, 0.96f), 0.35f * val)
                               : sampleColor (colorU, 0.96f);

        if (skin == CraftSkin::device)
        {
            // Split deck and LCD lamps within the unquantised bin amplitude.
            using Id = PinkXP::SkinId;
            const auto id = PinkXP::getCurrentSkin();
            const float width = id == Id::basementRave ? (s % 3 == 0 ? 1.16f : .62f)
                              : id == Id::airPop ? .79f : id == Id::miniDV ? .71f
                              : id == Id::redline ? (s % 4 == 0 ? 1.05f : .86f)
                              : id == Id::purikura ? .82f : 1.f;
            const float length = val * barMaxLen;
            const float pitch = id == Id::dolphinDeck ? 5.f : id == Id::flipPhone ? 7.f
                              : id == Id::miniDV ? 4.f : id == Id::redline ? 9.f : 0.f;
            // Fixed cell boundaries. Only the last illuminated lamp grows.
            const float step = pitch > 0.f ? juce::jmax (pitch, barMaxLen / 10.f) : length;
            const int n = step > 0.f ? juce::jlimit (1, 10, (int) std::ceil (length / step)) : 0;
            const float a0 = a - halfArc * width, a1 = a + halfArc * width;
            const float c0 = std::cos (a0), s0 = std::sin (a0);
            const float c1 = std::cos (a1), s1 = std::sin (a1);
            if (id == Id::airPop && length > 3.f)
            {
                const float radial = baseR + 2.f + length;
                const float r = juce::jmin (3.5f, halfArc * radial * width, length * .47f);
                y2k::lab::appendClippedDisc (v, cx + cosA * (radial - r), cy + sinA * (radial - r),
                                             r, cOut, clip, 8);
            }
            for (int k = 0; k < n && step > 0.f; ++k)
            {
                const float start = baseR + 2.f + (float) k * step;
                const float extent = juce::jmin (length - k * step, step - (pitch > 0.f ? 1.f : 0.f));
                const float end = start + extent
                                - (id == Id::airPop && length > 3.f
                                    ? juce::jmin (3.5f, halfArc * (start + step) * width, length * .47f) : 0.f);
                const auto colour = k + 1 == n ? cOut : cIn;
                y2k::lab::appendClippedRingSectorPrecomp (v, cx, cy, start, end, c0, s0, c1, s1,
                                                          colour, colour, clip);
            }
        }
        else if (skin == CraftSkin::pixelXP)
        {
            constexpr int kCells = 7;
            const int litCells = (int) std::ceil (val * kCells);
            if (litCells > 0)
            {
                const float a0 = a - halfArc * 0.90f;
                const float da = (a + halfArc * 0.90f) - a0;
                const float c0 = std::cos (a0), s0 = std::sin (a0);
                const float dC = std::cos (da), dS = std::sin (da);
                const float c1 = c0 * dC - s0 * dS;
                const float s1 = s0 * dC + c0 * dS;
                const float cellLen = barMaxLen / (float) kCells;
                for (int k = 0; k < litCells; ++k)
                {
                    const float r0 = baseR + 2.0f + (float) k * cellLen;
                    const float r1 = r0 + cellLen - juce::jmin (2.f, cellLen * .32f);
                    const auto cc = sampleColor (juce::jlimit (0.0f, 1.0f, colorU * 0.7f + (float) k / (float) kCells * 0.35f), 0.94f * juce::jlimit (0.f, 1.f, val * kCells - k));
                    y2k::lab::appendClippedRingSectorPrecomp (v, cx, cy, r0, r1, c0, s0, c1, s1, cc, cc, clip);
                }
            }
        }
        else if (skin == CraftSkin::chrome)
        {
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a - halfArc, a, 1,
                                            cIn.interpolatedWith (PinkXP::hl, 0.35f), PinkXP::hl.interpolatedWith (cOut, 0.50f), clip);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a, a + halfArc, 1,
                                            PinkXP::dark.interpolatedWith (cIn, 0.58f), cIn, clip);
        }
        else if (skin == CraftSkin::glass)
        {
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a - halfArc * 1.12f, a + halfArc * 1.12f, 1,
                                            cIn.withMultipliedAlpha (dark ? 0.38f : 0.48f),
                                            cOut.withMultipliedAlpha (dark ? 0.72f : 0.80f), clip);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 2.0f, rEnd - 1.0f, a - halfArc * 0.42f, a + halfArc * 0.42f, 1,
                                            juce::Colours::white.withAlpha (dark ? 0.28f : 0.35f),
                                            juce::Colours::white.withAlpha ((dark ? 0.62f : 0.55f) * val), clip);
        }
        else if (skin == CraftSkin::neon)
        {
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            if (! chromaKey)
                y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.0f, rEnd + 2.2f, a - halfArc * 1.32f, a + halfArc * 1.32f, 1,
                                                cIn.withMultipliedAlpha (dark ? 0.14f : 0.10f),
                                                cOut.withMultipliedAlpha (dark ? 0.26f : 0.18f), clip);
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, rEnd, a - halfArc * 0.72f, a + halfArc * 0.72f, 1, cIn, cOut, clip);
            if (dark && val > 0.25f)
                y2k::lab::appendClippedLine (v, cx + cosA * (baseR + 2.0f), cy + sinA * (baseR + 2.0f),
                                             cx + cosA * rEnd, cy + sinA * rEnd,
                                             0.52f, PinkXP::Craft::adaptiveNeonCore (cOut, 0.78f), clip);
        }
        else if (skin == CraftSkin::crt)
        {
            const float rEnd = baseR + 2.0f + val * barMaxLen;
            appendCraftStroke (v, cx + cosA * (baseR + 1.5f), cy + sinA * (baseR + 1.5f),
                               cx + cosA * rEnd, cy + sinA * rEnd, 0.85f, cOut, clip, skin, chromaKey);
        }
        else // modern
        {
            y2k::lab::appendClippedRingArc (v, cx, cy, baseR + 1.5f, baseR + 2.0f + val * barMaxLen,
                                            a - halfArc, a + halfArc, 2, cIn, cOut, clip);
        }

        if (val > 0.15f)
            y2k::lab::appendClippedRingArc (v, cx, cy, juce::jmax (coreR + 2.5f, baseR - 2.0f - val * baseR * 0.24f), baseR - 1.5f,
                                            a - halfArc * 0.75f, a + halfArc * 0.75f, 1,
                                            cIn.withMultipliedAlpha (0.22f), cIn.withMultipliedAlpha (0.60f), clip);

        if (pk > 0.06f)
        {
            const float rPk = baseR + 3.6f + pk * barMaxLen;
            if (rPk * slotStep < 2.9f)
                y2k::lab::appendClippedRingArc (v,cx,cy,rPk,rPk+1.6f,a-halfArc,a+halfArc,1,cOut,cOut,clip);
            else if (skin == CraftSkin::device || skin == CraftSkin::pixelXP || skin == CraftSkin::crt)
                appendCraftNode (v, cx + cosA * rPk, cy + sinA * rPk, 1.4f, cOut, clip, skin, chromaKey);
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
    const bool dark = y2k::lab::isDarkCanvas();
    const float innerR = maxR * 0.12f;

    drawSkinReticle (v, cx, cy, maxR, maxR * 0.50f, clip);
    if (! chromaKey && showReticle)
    {
        const auto gc = sampleColor (0.68f, dark ? 0.20f : 0.24f);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.25f, 0.8f, gc, clip, 48);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.75f, 0.8f, gc, clip, 56);
    }

    const int slotStride = (barCountIdx == 0) ? 3 : (barCountIdx == 1 ? 2 : 1);
    const float slotStep = y2k::lab::kTwoPi / (float) kSonarSlots;
    const float ringStep = (maxR - innerR) / (float) kSonarRings;

    for (int s = 0; s < kSonarSlots; s += slotStride)
    {
        const size_t slotBase = (size_t) (s * kSonarRings);
        bool anySlotActive = false;
        for (int r = 0; r < kSonarRings; ++r)
        {
            if (sonarGrid[slotBase + (size_t) r] >= 0.05f)
            {
                anySlotActive = true;
                break;
            }
        }
        if (! anySlotActive)
            continue;

        const float a = -y2k::lab::kPi * 0.5f + (float) s * slotStep;
        const float arcSpan = slotStep * (float) slotStride * (skin == CraftSkin::pixelXP ? 0.76f : 0.92f);
        const float c0 = std::cos (a);
        const float s0 = std::sin (a);
        float c1 = 0.0f, s1 = 0.0f;
        if (skin != CraftSkin::pixelXP)
        {
            const float da   = (a + arcSpan) - a;
            const float dCos = std::cos (da);
            const float dSin = std::sin (da);
            c1 = c0 * dCos - s0 * dSin;
            s1 = s0 * dCos + c0 * dSin;
        }

        for (int r = 0; r < kSonarRings; ++r)
        {
            const float val = sonarGrid[slotBase + (size_t) r];
            if (val < 0.05f) continue;
            const float r0 = innerR + (float) r * ringStep + 1.0f;
            const float rt = (float) r / (float) (kSonarRings - 1);
            const auto col = sampleColor (rt, juce::jlimit (0.0f, 1.0f, val * 0.92f));

            if (skin == CraftSkin::device)
            {
                const float rm = r0 + ringStep * .5f;
                appendCraftNode (v, cx + c0 * rm, cy + s0 * rm,
                                 juce::jlimit (1.2f, 2.6f, ringStep * (.18f + .14f * val)), col, clip, skin, chromaKey);
            }
            else if (skin == CraftSkin::pixelXP)
            {
                const float rm = r0 + ringStep * 0.5f;
                const float px = std::floor (cx + c0 * rm);
                const float py = std::floor (cy + s0 * rm);
                const float bs = juce::jlimit (2.0f, 5.0f, ringStep * (0.42f + 0.32f * val));
                y2k::lab::appendClippedQuad (v, { px - bs * 0.5f, py - bs * 0.5f, bs, bs }, clip, col);
            }
            else if (skin == CraftSkin::chrome)
            {
                y2k::lab::appendClippedRingSectorPrecomp (v, cx, cy, r0, r0 + ringStep - 1.8f, c0, s0, c1, s1,
                                                          PinkXP::dark.interpolatedWith (col, 0.65f),
                                                          col.interpolatedWith (PinkXP::hl, 0.35f * val), clip);
            }
            else if (skin == CraftSkin::glass)
            {
                const auto gCol = dark ? col.interpolatedWith (juce::Colours::white, 0.28f)
                                       : col.darker (0.14f);
                y2k::lab::appendClippedRingSectorPrecomp (v, cx, cy, r0, r0 + ringStep - 1.2f, c0, s0, c1, s1,
                                                          col.withMultipliedAlpha (0.55f), gCol.withMultipliedAlpha (0.86f), clip);
            }
            else
            {
                y2k::lab::appendClippedRingSectorPrecomp (v, cx, cy, r0, r0 + ringStep - 1.5f, c0, s0, c1, s1, col, col, clip);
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

    const auto needleCol = dark ? PinkXP::Craft::adaptiveNeonCore (sampleColor (0.95f, 1.0f), 0.55f)
                                : sampleColor (0.95f, 1.0f).darker (0.18f);
    if (glitchKick && glitchTimer > 0.0f)
    {
        const float gAmt = glitchTimer / 0.15f;
        const float gs = gAmt * 0.09f * std::sin (wrappedPhase (phaseAngle, 23.0));
        y2k::lab::appendClippedLine (v, cx, cy, cx + std::cos (sweepA + gs) * maxR, cy + std::sin (sweepA + gs) * maxR,
                                     1.2f, y2k::lab::primaryAccent().withAlpha (0.55f * gAmt), clip);
        y2k::lab::appendClippedLine (v, cx, cy, cx + std::cos (sweepA - gs) * maxR, cy + std::sin (sweepA - gs) * maxR,
                                     1.2f, y2k::lab::secondaryAccent().withAlpha (0.55f * gAmt), clip);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * (0.22f + (1.0f - gAmt) * 0.74f), 1.5f,
                                              needleCol.withAlpha (0.52f * gAmt), clip, 48);
    }

    appendCraftStroke (v, cx, cy, cx + std::cos (sweepA) * maxR, cy + std::sin (sweepA) * maxR, 1.4f, needleCol, clip, skin, chromaKey);
    drawSkinCoreHub (v, cx, cy, juce::jlimit (4.0f, 8.5f, maxR * 0.075f + bassPulse * 2.2f), bassEnergy, clip);
}

// ==========================================================
// Mode 2: Wireframe 3D/4D (Properly Framed Inside Reticle!)
// ==========================================================
void VisualStageModule::buildWireframe3DVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                               float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    // Properly framed scale so even peak audio spikes float comfortably inside the reticle!
    const float scale = maxR * (0.58f + bassEnergy * 0.09f + bassPulse * 0.05f);

    drawSkinReticle (v, cx, cy, maxR, 0.0f, clip);

    for (const auto& sw : shockwaves)
        if (sw.alpha > 0.02f)
            y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * (0.35f + sw.radius01 * 0.58f), 1.3f,
                                                  sampleColor (0.85f, sw.alpha * 0.44f), clip, 36);

    static constexpr int kMaxVerts3 = 162; // max = Torus 18 * 9
    static constexpr int kMaxEdges3 = 324; // max = Torus 18 * 9 * 2
    static constexpr int kMaxFaces3 = 20;  // max = Ico 20
    std::array<Vec3, kMaxVerts3>               verts3;
    std::array<std::pair<int, int>, kMaxEdges3> edges;
    std::array<std::array<int, 3>, kMaxFaces3>  faces;
    std::array<float, kMaxVerts3> facing;
    int torusSides = 0;
    int numVerts3 = 0;
    int numEdges3 = 0;
    int numFaces3 = 0;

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
            const float sp = 0.88f + bandAt (i * 4) * 0.34f;
            verts3[(size_t) numVerts3++] = { raw[i].x * inv * sp, raw[i].y * inv * sp, raw[i].z * inv * sp };
        }
        static constexpr int kFaces[20][3] = {
            {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},{1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
            {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},{4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1}
        };
        for (const auto& f : kFaces)
        {
            faces[(size_t) numFaces3++] = { f[0], f[1], f[2] };
            auto addE = [&] (int a, int b)
            {
                if (a > b) std::swap (a, b);
                for (int ei = 0; ei < numEdges3; ++ei)
                    if (edges[(size_t) ei].first == a && edges[(size_t) ei].second == b)
                        return;
                edges[(size_t) numEdges3++] = { a, b };
            };
            addE (f[0], f[1]); addE (f[1], f[2]); addE (f[2], f[0]);
        }
    }
    else if (wireShape == 1) // 4D Hypercube (Tesseract)
    {
        const float rw1 = wrappedPhase (rotW, 1.0);
        const float rw2 = wrappedPhase (rotW, 0.63);
        const float cw = std::cos (rw1), sw = std::sin (rw1);
        const float cw2 = std::cos (rw2), sw2 = std::sin (rw2);
        for (int i = 0; i < 16; ++i)
        {
            Vec4 p { (i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f, (i & 8) ? 1.f : -1.f };
            float nx = p.x * cw - p.w * sw, nw = p.x * sw + p.w * cw; p.x = nx; p.w = nw;
            float ny = p.y * cw2 - p.w * sw2, nw2 = p.y * sw2 + p.w * cw2; p.y = ny; p.w = nw2;
            const float proj4 = (1.35f / juce::jmax (0.8f, 2.85f - p.w * 0.65f)) * (0.85f + bandAt (i * 3) * 0.24f);
            verts3[(size_t) numVerts3++] = { p.x * proj4 * 0.78f, p.y * proj4 * 0.78f, p.z * proj4 * 0.78f };
        }
        for (int i = 0; i < 16; ++i)
            for (int bit = 0; bit < 4; ++bit)
                if ((i & (1 << bit)) == 0) edges[(size_t) numEdges3++] = { i, i | (1 << bit) };
    }
    else if (wireShape == 2) // Cyber Torus
    {
        const int kU = juce::jmin (maxR < 48 ? 10 : 18, barCountIdx == 0 ? 10 : (barCountIdx == 3 ? 18 : 14));
        const int kV = maxR < 48 ? 5 : (maxR < 110 || barCountIdx == 0 ? 7 : 9);
        torusSides = kV;
        float cosV[9], sinV[9];
        for (int iv = 0; iv < kV; ++iv)
        {
            const float tv = (float) iv * (y2k::lab::kTwoPi / (float) kV);
            cosV[iv] = std::cos (tv);
            sinV[iv] = std::sin (tv);
        }
        for (int iu = 0; iu < kU; ++iu)
        {
            const float u    = (float) iu * (y2k::lab::kTwoPi / (float) kU);
            const float cosU = std::cos (u);
            const float sinU = std::sin (u);
            const int bin = iu * nBars / kU;
            const float localEnergy = .6f * bandAt (bin) + .2f * (bandAt (bin-1) + bandAt (bin+1));
            const float rM   = 0.24f + localEnergy * 0.16f;
            for (int iv = 0; iv < kV; ++iv)
            {
                const float rr = 0.68f + rM * cosV[iv];
                verts3[(size_t) numVerts3++] = { rr * cosU, rr * sinU, rM * sinV[iv] };
            }
        }
        for (int iu = 0; iu < kU; ++iu)
            for (int iv = 0; iv < kV; ++iv)
            {
                edges[(size_t) numEdges3++] = { iu * kV + iv, ((iu + 1) % kU) * kV + iv };
                edges[(size_t) numEdges3++] = { iu * kV + iv, iu * kV + ((iv + 1) % kV) };
            }
    }
    else // Octa-Core
    {
        const Vec3 baseOct[6] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
        for (int i = 0; i < 6; ++i) { const float s = 0.90f + bandAt (i * 8) * 0.30f; verts3[(size_t) numVerts3++] = { baseOct[i].x * s, baseOct[i].y * s, baseOct[i].z * s }; }
        for (int i = 0; i < 6; ++i) { const auto in = rotate3D (baseOct[i], wrappedPhase (rotX, -2.0), wrappedPhase (rotY, -2.0), wrappedPhase (rotZ, 1.5)); const float s = 0.45f + highEnergy * 0.24f; verts3[(size_t) numVerts3++] = { in.x * s, in.y * s, in.z * s }; }
        static constexpr int kOE[12][2] = { {0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{1,4},{1,5},{2,4},{4,3},{3,5},{5,2} };
        for (const auto& e : kOE) { edges[(size_t) numEdges3++] = { e[0], e[1] }; edges[(size_t) numEdges3++] = { e[0] + 6, e[1] + 6 }; }
        static constexpr int kOF[8][3] = { {0,2,4},{0,4,3},{0,3,5},{0,5,2},{1,4,2},{1,3,4},{1,5,3},{1,2,5} };
        for (const auto& f : kOF) faces[(size_t) numFaces3++] = { f[0], f[1], f[2] };
    }

    struct ProjV { float x, y, z, d01; Vec3 rot; };
    std::array<ProjV, kMaxVerts3> proj;
    const auto rotMat = RotMat3::make (wrappedPhase (rotX, 1.0),
                                       wrappedPhase (rotY, 1.0),
                                       wrappedPhase (rotZ, 1.0));
    for (int vi = 0; vi < numVerts3; ++vi)
    {
        const auto local = verts3[(size_t) vi];
        const auto r = rotMat.apply (local);
        if (torusSides > 0)
        {
            // Shading follows the tube normal and camera, not a binary front/back
            // test. Fade the rear lattice continuously as it turns edge-on.
            const float radial = .68f / std::hypot (local.x, local.y);
            const auto normal = rotMat.apply ({local.x*(1-radial), local.y*(1-radial), local.z});
            const float len = std::sqrt (normal.x*normal.x + normal.y*normal.y + normal.z*normal.z);
            const float along = (normal.z*(3.8f-r.z) - normal.x*r.x - normal.y*r.y) / (3.8f*len);
            facing[(size_t)vi] = juce::jlimit (0.f, 1.f, .46f + along*.85f);
        }
        const float persp = 3.8f / juce::jmax (1.4f, 3.8f - r.z);
        proj[(size_t) vi] = { cx + r.x * scale * persp, cy + r.y * scale * persp, r.z,
                              juce::jlimit (0.0f, 1.0f, (r.z + 1.3f) / 2.6f), r };
    }

    if (numFaces3 > 0 && skin != CraftSkin::crt)
    {
        std::array<std::pair<float, int>, kMaxFaces3> order;
        for (int i = 0; i < numFaces3; ++i)
        {
            const float zSum = proj[(size_t) faces[(size_t) i][0]].z
                             + proj[(size_t) faces[(size_t) i][1]].z
                             + proj[(size_t) faces[(size_t) i][2]].z;
            const float avgZ = std::isfinite (zSum) ? (zSum / 3.0f) : 0.0f;
            order[(size_t) i] = { avgZ, i };
        }
        std::sort (order.begin(), order.begin() + numFaces3,
                   [] (const auto& a, const auto& b) { return a.first < b.first; });

        for (int oi = 0; oi < numFaces3; ++oi)
        {
            const auto& ord = order[(size_t) oi];
            const auto& f  = faces[(size_t) ord.second];
            const auto& v0 = proj[(size_t) f[0]];
            const auto& v1 = proj[(size_t) f[1]];
            const auto& v2 = proj[(size_t) f[2]];
            const float d01 = juce::jlimit (0.0f, 1.0f, (ord.first + 1.2f) / 2.4f);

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
                         .interpolatedWith (PinkXP::hl, light * light * 0.52f)
                         .withAlpha (0.24f + d01 * 0.24f);
            }
            else if (skin == CraftSkin::glass)
            {
                fc = dark ? sampleColor (d01, 0.14f + light * 0.22f).interpolatedWith (juce::Colours::white, light * 0.30f)
                          : sampleColor (d01, 0.18f + light * 0.24f);
            }
            else if (skin == CraftSkin::pixelXP)
            {
                const float qLight = std::floor (light * 3.99f) / 3.0f;
                fc = sampleColor (qLight, 0.22f + qLight * 0.22f);
            }
            else
            {
                fc = sampleColor (d01, 0.10f + d01 * 0.14f);
            }

            y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (v0.x, v0.y, fc),
                                        y2k::lab::makeColorVert (v1.x, v1.y, fc),
                                        y2k::lab::makeColorVert (v2.x, v2.y, fc), clip);
        }
    }

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 6.5f * std::sin (wrappedPhase (phaseAngle, 23.0)) : 0.0f;
    if (std::abs (gs) > 0.8f)
    {
        const float opacity = (torusSides ? .105f : .45f) * juce::jmin (1.f, (std::abs (gs)-.8f) * .6f);
        const auto gA = y2k::lab::primaryAccent().withAlpha (opacity), gB = y2k::lab::secondaryAccent().withAlpha (opacity);
        for (int ei = 0; ei < numEdges3; ++ei)
        {
            const auto& e = edges[(size_t) ei];
            y2k::lab::appendClippedLine (v, proj[(size_t) e.first].x + gs, proj[(size_t) e.first].y, proj[(size_t) e.second].x + gs, proj[(size_t) e.second].y, 0.85f, gA, clip);
            y2k::lab::appendClippedLine (v, proj[(size_t) e.first].x - gs, proj[(size_t) e.first].y, proj[(size_t) e.second].x - gs, proj[(size_t) e.second].y, 0.85f, gB, clip);
        }
    }

    for (int ei = 0; ei < numEdges3; ++ei)
    {
        const auto& e = edges[(size_t) ei];
        const auto& a = proj[(size_t) e.first];
        const auto& b = proj[(size_t) e.second];
        const float d = 0.5f * (a.d01 + b.d01);
        if (torusSides > 0)
        {
            const float exposure = .5f * (facing[(size_t)e.first] + facing[(size_t)e.second]);
            const auto wire = sampleColor (d, .10f + exposure * (.25f + .54f*d));
            const float hw = .43f + .40f*d*exposure;
            if (ei % 2 == 0 && !chromaKey && (skin == CraftSkin::neon || skin == CraftSkin::glass))
                y2k::lab::appendClippedLine (v,a.x,a.y,b.x,b.y,hw*2.5f,wire.withMultipliedAlpha(.18f),clip);
            y2k::lab::appendClippedLine (v,a.x,a.y,b.x,b.y,hw,wire,clip);
        }
        else
            appendCraftStroke (v, a.x, a.y, b.x, b.y, 0.65f + d * 0.95f, sampleColor (d, 0.42f + d * 0.58f), clip, skin, chromaKey);
    }

    for (int vi = 0; vi < numVerts3; ++vi)
    {
        const auto& p = proj[(size_t) vi];
        if (torusSides > 0)
        {
            if (vi % torusSides == 0)
                y2k::lab::appendClippedDisc (v, p.x, p.y, .8f + 1.5f*p.d01,
                    sampleColor (.94f, facing[(size_t)vi]), clip, 10);
            continue;
        }
        if (p.d01 > 0.22f)
            appendCraftNode (v, p.x, p.y, 1.4f + p.d01 * 2.1f,
                             dark ? PinkXP::Craft::adaptiveNeonCore (sampleColor (p.d01, 0.96f), 0.45f)
                                  : sampleColor (p.d01, 0.96f), clip, skin, chromaKey);
    }
}

// ==========================================================
// Mode 3: Polar Wave (Generous Full-Scale L/R Polar Ribbon)
// ==========================================================
void VisualStageModule::buildPolarWaveVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                             float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    drawSkinReticle (v, cx, cy, maxR, maxR * 0.64f, clip);

    // Density controls the audio bandwidth. Integrate one bin per knot instead
    // of taking the nearest single sample, then draw the periodic cubic spline
    // at twice that resolution. Both channels follow exactly the same clock.
    const int knots = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const int segN = knots * 2;
    const float pitch = (float) waveSamples.size() / (float) knots;
    using Point = juce::Point<float>;
    std::array<Point, kMaxBars> lr {};
    for (int i = 0; i < knots; ++i)
    {
        const float p = i * pitch;
        float weight = 0.f;
        Point sum;
        for (int j = (int) std::ceil (p - pitch); j <= (int) (p + pitch); ++j)
        {
            const float w = juce::jmax (0.f, 1.f - std::abs (p - j) / pitch);
            const auto k = (size_t) juce::jlimit (0, (int) waveSamples.size() - 1, j);
            sum += Point (waveSamples[k], waveSamplesR[k]) * w;
            weight += w;
        }
        lr[(size_t) i] = sum / weight;
    }

    struct Section
    {
        Point left, right, halo;
        float colour, delta;
    };
    std::array<Section, kMaxBars * 2> ring;
    const float waveSpin = wrappedPhase (phaseAngle, 0.5);
    for (int i = 0; i < segN; ++i)
    {
        const int k = i / 2;
        const auto a = lr[(size_t) ((k + knots - 1) % knots)];
        const auto b = lr[(size_t) k];
        const auto c = lr[(size_t) ((k + 1) % knots)];
        const auto d = lr[(size_t) ((k + 2) % knots)];
        const Point s = (i & 1) ? (a + (b + c) * 23.f + d) / 48.f
                                : (a + b * 4.f + c) / 6.f;
        const float t = (float) i / (float) segN;
        const float theta = t * y2k::lab::kTwoPi;
        const float angle = theta + waveSpin - y2k::lab::kPi * 0.5f;
        // The capture window need not contain whole cycles. Match both value
        // and slope at the join, and use a cyclic palette even on a linear LUT.
        const float edge = juce::jmin (1.f, 12.f * juce::jmin (t, 1.f - t));
        const float amp = edge * edge * (3.f - 2.f * edge) * (0.28f + 0.72f * std::sin (theta * 0.5f));
        const float rL = 0.64f + 0.302f * std::tanh (s.x * amp * 1.13f);
        const float rR = 0.46f + 0.280f * std::tanh (s.y * amp * 0.93f);
        const float gap = 0.045f + highEnergy * 0.08f;
        const float rH = rL + gap * (0.98f - rL) / (0.98f - rL + gap);
        const Point centre (cx, cy), ray (std::cos (angle) * maxR, std::sin (angle) * maxR);
        ring[(size_t) i] = { centre + ray * rL, centre + ray * rR, centre + ray * rH,
                            0.5f - 0.5f * std::cos (theta), rL - rR };
    }

    const float ribbonAlphaL = skin == CraftSkin::crt ? 0.06f : (skin == CraftSkin::glass ? 0.32f : 0.22f);
    const float ribbonAlphaR = skin == CraftSkin::crt ? 0.04f : (skin == CraftSkin::glass ? 0.18f : 0.12f);
    const float kick = glitchKick ? juce::jlimit (0.f, 1.f, glitchTimer / 0.15f) : 0.f;
    const float split = kick * juce::jmin (5.f, maxR * 0.07f);
    auto vertex = [] (Point p, juce::Colour c) { return y2k::lab::makeColorVert (p.x, p.y, c); };
    for (int i = 0; i < segN; ++i)
    {
        const auto& a = ring[(size_t) i];
        const auto& b = ring[(size_t) ((i + 1) % segN)];
        const auto l0 = vertex (a.left, sampleColor (a.colour, ribbonAlphaL));
        const auto l1 = vertex (b.left, sampleColor (b.colour, ribbonAlphaL));
        const auto r0 = vertex (a.right, sampleColor (1.f - a.colour, ribbonAlphaR));
        const auto r1 = vertex (b.right, sampleColor (1.f - b.colour, ribbonAlphaR));
        if (a.delta * b.delta < 0.f)
        {
            // Opposite-polarity signals can cross. Split at the intersection
            // so the two translucent triangles do not fold over each other.
            const Point dl = b.left - a.left, dr = b.right - a.right, offset = a.right - a.left;
            const float det = dl.x * dr.y - dl.y * dr.x;
            const float f = std::abs (det) < 1.e-6f ? 0.5f
                          : juce::jlimit (0.f, 1.f, (offset.x * dr.y - offset.y * dr.x) / det);
            const auto join = vertex (a.left + dl * f, sampleColor (0.5f, (ribbonAlphaL + ribbonAlphaR) * 0.5f));
            y2k::lab::appendClippedTri (v, l0, join, r0, clip);
            y2k::lab::appendClippedTri (v, join, l1, r1, clip);
        }
        else
        {
            y2k::lab::appendClippedTri (v, l0, l1, r1, clip);
            y2k::lab::appendClippedTri (v, l0, r1, r0, clip);
        }
        y2k::lab::appendClippedLine (v, a.halo.x, a.halo.y, b.halo.x, b.halo.y,
                                     0.55f, sampleColor (1.f - a.colour, 0.20f + highEnergy * 0.22f), clip);
        if (kick > 0.f)
        {
            y2k::lab::appendClippedLine (v, a.left.x + split, a.left.y, b.left.x + split, b.left.y,
                                         0.85f, y2k::lab::primaryAccent().withAlpha (0.42f * kick), clip);
            y2k::lab::appendClippedLine (v, a.left.x - split, a.left.y, b.left.x - split, b.left.y,
                                         0.85f, y2k::lab::secondaryAccent().withAlpha (0.42f * kick), clip);
        }
    }

    const int nodeStep = maxR < 66.f ? 16 : 8;
    for (int i = 0; i < segN; ++i)
    {
        const auto& a = ring[(size_t) i];
        const auto& b = ring[(size_t) ((i + 1) % segN)];
        const auto colour = sampleColor (a.colour, 0.96f);
        appendCraftStroke (v, a.right.x, a.right.y, b.right.x, b.right.y,
                           0.85f, sampleColor (0.25f + 0.5f * a.colour, 0.72f), clip, skin, chromaKey);
        appendCraftStroke (v, a.left.x, a.left.y, b.left.x, b.left.y,
                           1.35f, dark ? PinkXP::Craft::adaptiveNeonCore (colour, 0.35f) : colour, clip, skin, chromaKey);
        if ((skin == CraftSkin::device || skin == CraftSkin::pixelXP) && i % nodeStep == 0)
            appendCraftNode (v, a.left.x, a.left.y, 1.5f, colour, clip, skin, chromaKey);
    }

    drawSkinCoreHub (v, cx, cy, maxR * (0.14f + bassEnergy * 0.10f + bassPulse * 0.04f), bassEnergy, clip);
}

// ==========================================================
// Mode 4: Lissajous Rose (Dual-Harmonic Interlocking Spirograph)
// ==========================================================
void VisualStageModule::buildLissajousRoseVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                 float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    drawSkinReticle (v, cx, cy, maxR, maxR * 0.42f, clip);

    // Fractional frequencies leave a radial cut where 2pi meets zero during
    // a drag. Crossfade complete neighbouring harmonics instead. The angular
    // basis is shared by the live curves and all the snapshots in the trail.
    using Point = juce::Point<float>;
    using Wave = std::array<float, kRosePts>;
    static constexpr int segN = 2 * kRosePts;
    const float petals = juce::jmax (1.f, kRosePetalChoices[juce::jlimit (0, 2, foldsIdx)] + roseWarpX * 2.f);
    const int n = (int) petals;
    const float fraction = petals - n;
    const float mix = fraction * fraction * (3.f - 2.f * fraction);
    const float detail = juce::jlimit (0.32f, 1.f, maxR / 85.f);
    static const auto circle = []
    {
        std::array<Point, segN> table;
        for (int i = 0; i < segN; ++i)
        {
            const float a = i * (y2k::lab::kTwoPi / segN);
            table[(size_t) i] = { std::cos (a), std::sin (a) };
        }
        return table;
    }();
    std::array<Point, segN> first, second;
    std::array<float, segN> taper, ramp;
    for (int i = 0; i < segN; ++i)
    {
        auto harmonic = [i, mix] (int lo, int hi)
        {
            return circle[(size_t) ((i * lo) % segN)] * (1.f - mix)
                 + circle[(size_t) ((i * hi) % segN)] * mix;
        };
        first[(size_t) i] = harmonic (n, n + 1);
        second[(size_t) i] = harmonic (2 * n - 1, 2 * n + 1);
        const float edge = juce::jmin (1.f, 12.f * juce::jmin (i, segN - i) / segN);
        taper[(size_t) i] = edge * edge * (3.f - 2.f * edge);
        ramp[(size_t) i] = 0.5f - 0.5f * circle[(size_t) i].x;
    }

    // Evaluate at a fixed angular resolution, independent of colour and
    // shape. Soft shoulders retain curvature in loud passages at high gain.
    auto trace = [&] (auto& points, double ph, float morph, float gain, float scale, const Wave* wave)
    {
        const float base = 0.48f + 0.10f * std::sin (wrappedPhase (ph, 0.5) + roseWarpY);
        const float p = wrappedPhase (ph, 1.0), h = wrappedPhase (ph, 1.3), rot = wrappedPhase (ph, 0.30);
        const float c = std::cos (rot), s = std::sin (rot);
        const Point main = Point (std::cos (p), -std::sin (p)) * (0.30f + gain * 0.16f);
        const Point fine = Point (-std::sin (h), std::cos (h)) * (0.06f + morph * 0.10f) * (0.72f + 0.28f * detail);
        const int stride = segN / (int) points.size();
        for (size_t j = 0; j < points.size(); ++j)
        {
            const size_t i = j * stride;
            const auto x = first[i], y = second[i];
            float radius = base + x.x * main.x + x.y * main.y + y.x * fine.x + y.y * fine.y;
            if (wave != nullptr)
            {
                const auto& w = *wave;
                const size_t k = i / 2;
                const float a = w[(k + kRosePts - 1) % kRosePts], b = w[k];
                const float d = w[(k + 1) % kRosePts], e = w[(k + 2) % kRosePts];
                const float value = (i & 1) ? (a + (b + d) * 23.f + e) / 48.f : (a + b * 4.f + d) / 6.f;
                radius += 0.12f * taper[i] * std::tanh (value);
            }
            radius *= scale;
            if (radius < 0.18f) radius = 0.06f + 0.12f * 0.12f / (0.30f - radius);
            if (radius > 0.79f) radius = 0.94f - 0.15f * 0.15f / (radius - 0.64f);
            const auto ray = circle[i];
            points[j] = { cx + maxR * radius * (c * ray.x - s * ray.y),
                          cy + maxR * radius * (s * ray.x + c * ray.y) };
        }
    };

    // Ease each historical layer in and out over fractional capture time.
    // The oldest layer reaches zero before its slot is reused.
    const int trailLayers = juce::jlimit (2, kRoseTrailCount, 2 + barCountIdx);
    std::array<Point, kRosePts> echo;
    for (int t = trailLayers - 1; t >= 0; --t)
    {
        const auto& tr = roseTrails[(size_t) ((roseTrailWrite + kRoseTrailCount - 1 - t) % kRoseTrailCount)];
        const float age = t + roseTrailAccum;
        const float fade = 1.f - age / trailLayers;
        const float alpha = tr.alpha * juce::jmin (1.f, age * 2.f) * fade * fade * (0.16f + 0.22f * detail);
        if (alpha < 0.004f) continue;
        trace (echo, tr.phase, tr.morph, tr.gain, 1.f, &tr.wave);
        for (size_t i = 0; i < echo.size(); ++i)
        {
            const auto a = echo[i], b = echo[(i + 1) % echo.size()];
            y2k::lab::appendClippedLine (v, a.x, a.y, b.x, b.y, 0.70f, sampleColor (ramp[2 * i], alpha), clip);
        }
    }

    Wave liveW;
    for (size_t i = 0; i < liveW.size(); ++i)
    {
        const size_t wi = i * waveSamples.size() / liveW.size();
        liveW[i] = 0.5f * (waveSamples[wi] + waveSamplesR[wi]);
    }
    const float liveMorph = stereoWidth * 0.85f + midEnergy * 0.45f;
    const float liveGain  = 0.25f + bassEnergy * 0.58f + highEnergy * 0.32f;
    const double counter = -phaseAngle * 1.25 + (double) (y2k::lab::kPi / petals);
    std::array<Point, segN> outer, inner;
    trace (outer, phaseAngle, liveMorph, liveGain, 1.f, &liveW);
    trace (inner, counter, liveMorph * 0.7f, liveGain * 0.85f, 0.62f, nullptr);

    if (skin == CraftSkin::glass || skin == CraftSkin::chrome || skin == CraftSkin::modern)
    {
        const auto centre = y2k::lab::makeColorVert (cx, cy, sampleColor (0.15f, skin == CraftSkin::glass ? 0.22f : 0.12f));
        const float opacity = skin == CraftSkin::glass ? 0.22f : (skin == CraftSkin::chrome ? 0.16f : 0.09f);
        auto rim = [&] (size_t i) { return y2k::lab::makeColorVert (outer[i].x, outer[i].y, sampleColor (ramp[i], opacity)); };
        for (size_t i = 0; i < outer.size(); ++i)
            y2k::lab::appendClippedTri (v, centre, rim (i), rim ((i + 1) % segN), clip);
    }

    // The two roses counter-rotate. Match the web by angle, not by sample
    // number, so it stays radial instead of sweeping chords across the hub.
    const float offset = wrappedPhase (phaseAngle - counter, 0.30) * segN / y2k::lab::kTwoPi;
    const int whole = (int) std::floor (offset);
    const float blend = offset - whole;
    const int spokeStep = maxR < 66.f ? segN / 6 : segN / 12;
    for (int i = 0; i < segN; i += spokeStep)
    {
        const auto k = (size_t) ((i + whole + segN) % segN);
        const auto a = inner[k] * (1.f - blend) + inner[(k + 1) % segN] * blend;
        const auto b = outer[(size_t) i];
        y2k::lab::appendClippedLine (v, a.x, a.y, b.x, b.y, 0.55f, sampleColor (ramp[(size_t) i], 0.21f * detail), clip);
    }

    const float kick = glitchKick ? juce::jlimit (0.f, 1.f, glitchTimer / 0.15f) : 0.f;
    const float split = kick * juce::jmin (5.f, maxR * 0.07f);
    for (size_t i = 0; i < inner.size(); ++i)
    {
        const auto j = (i + 1) % segN;
        const auto a = inner[i], b = inner[j];
        appendCraftStroke (v, a.x, a.y, b.x, b.y, 0.95f, sampleColor (1.f - ramp[i], 0.72f), clip, skin, chromaKey);
        if (kick > 0.f)
        {
            const auto l = outer[i], r = outer[j];
            y2k::lab::appendClippedLine (v, l.x + split, l.y, r.x + split, r.y, 0.8f,
                                         y2k::lab::primaryAccent().withAlpha (0.40f * kick), clip);
            y2k::lab::appendClippedLine (v, l.x - split, l.y, r.x - split, r.y, 0.8f,
                                         y2k::lab::secondaryAccent().withAlpha (0.40f * kick), clip);
        }
    }

    for (size_t i = 0; i < outer.size(); ++i)
    {
        const auto a = outer[i], b = outer[(i + 1) % segN];
        const auto colour = sampleColor (ramp[i], 0.96f);
        const auto col = dark ? PinkXP::Craft::adaptiveNeonCore (colour, 0.38f) : colour;
        appendCraftStroke (v, a.x, a.y, b.x, b.y, 1.25f, col, clip, skin, chromaKey);
        if ((skin == CraftSkin::device || skin == CraftSkin::pixelXP || skin == CraftSkin::crt) && i % spokeStep == 0)
            appendCraftNode (v, a.x, a.y, 1.5f, col, clip, skin, chromaKey);
    }
    drawSkinCoreHub (v, cx, cy, maxR * (0.065f + bassEnergy * 0.045f + bassPulse * 0.025f), bassEnergy, clip);
}

// ==========================================================
// Mode 5: Vortex Tunnel (Cleanly Framed Receding Hyperspace)
// ==========================================================
void VisualStageModule::buildVortexTunnelVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const int sides = kTunnelSideChoices[juce::jlimit (0, 2, foldsIdx)];
    const int activeRings = tunnelActiveRingsFor (barCountIdx);

    drawSkinReticle (v, cx, cy, maxR, 0.0f, clip);

    std::array<float, kTunnelRings> safeRingZ {};
    std::array<int, kTunnelRings> order {};
    for (int i = 0; i < activeRings; ++i)
    {
        const float rz = tunnelRings[(size_t) i].z;
        safeRingZ[(size_t) i] = std::isfinite (rz) ? rz : 0.0f;
        order[(size_t) i] = i;
    }
    std::sort (order.begin(), order.begin() + activeRings, [&safeRingZ] (int a, int b)
    {
        return safeRingZ[(size_t) a] > safeRingZ[(size_t) b];
    });

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 6.0f * std::sin (wrappedPhase (phaseAngle, 23.0)) : 0.0f;
    const float swayPhaseX = wrappedPhase (phaseAngle, 0.7);
    const float swayPhaseY = wrappedPhase (phaseAngle, 0.5);

    std::array<juce::Point<float>, 12> prevRingPts {};
    bool hasPrevRing = false;

    for (int oi = 0; oi < activeRings; ++oi)
    {
        const int ringSlot = order[(size_t) oi];
        const auto& ring = tunnelRings[(size_t) ringSlot];
        const float z = juce::jlimit (0.0f, 1.0f, ring.z);
        const float depth = 1.0f - z; // 0 = far vanishing point, 1 = close rim
        // True exponential perspective curve keeps rings breathing cleanly & never clipping edges!
        const float perspR = maxR * (0.06f + std::pow (depth, 2.05f) * 0.78f);
        const float farFade  = juce::jlimit (0.0f, 1.0f, depth / 0.12f);
        const float nearFade = (depth > 0.86f) ? juce::jlimit (0.0f, 1.0f, (1.0f - depth) / 0.14f) : 1.0f;
        const float edgeFade = farFade * nearFade;
        const float alpha  = juce::jlimit (0.02f, 0.96f, (0.16f + depth * 0.84f) * edgeFade);

        const float swayX = std::sin (swayPhaseX + z * 3.0f) * maxR * 0.06f * z * (0.4f + stereoWidth);
        const float swayY = std::cos (swayPhaseY + z * 2.6f) * maxR * 0.05f * z;
        const float rcx = cx + swayX;
        const float rcy = cy + swayY;

        std::array<juce::Point<float>, 12> pts {};
        for (int s = 0; s < sides; ++s)
        {
            const float a = ring.twist + (float) s * (y2k::lab::kTwoPi / (float) sides);
            const int bIdx = (s * kTunnelBins) / sides;
            const float amp = ring.bins[(size_t) bIdx];
            const float rr = juce::jmin (maxR * 0.94f, perspR * (1.0f + amp * 0.16f + ring.kick * 0.08f));
            pts[(size_t) s] = { rcx + std::cos (a) * rr, rcy + std::sin (a) * rr };
        }

        const auto ringCol = sampleColor (juce::jlimit (0.0f, 1.0f, depth * 0.85f + ring.kick * 0.25f), alpha);

        if (hasPrevRing)
        {
            const bool emphasized = ((ringSlot & 1) == 1 || skin == CraftSkin::neon || skin == CraftSkin::chrome);
            const float railAlphaMul = emphasized ? (skin == CraftSkin::glass ? 0.22f : 0.34f)
                                                  : (skin == CraftSkin::glass ? 0.12f : 0.16f);
            const auto railCol = sampleColor (depth * 0.7f, alpha * railAlphaMul);
            for (int s = 0; s < sides; ++s)
            {
                if (skin == CraftSkin::glass && (s % 2 == 0) && emphasized)
                {
                    const int ns = (s + 1) % sides;
                    const auto paneCol = sampleColor ((float) s / (float) sides, alpha * 0.11f);
                    y2k::lab::appendClippedTri (v, y2k::lab::makeColorVert (prevRingPts[(size_t) s].x, prevRingPts[(size_t) s].y, paneCol),
                                                y2k::lab::makeColorVert (pts[(size_t) s].x, pts[(size_t) s].y, paneCol),
                                                y2k::lab::makeColorVert (pts[(size_t) ns].x, pts[(size_t) ns].y, paneCol), clip);
                }
                y2k::lab::appendClippedLine (v, prevRingPts[(size_t) s].x, prevRingPts[(size_t) s].y,
                                             pts[(size_t) s].x, pts[(size_t) s].y, 0.45f + depth * 0.35f, railCol, clip);
            }
        }

        const float strokeW = 0.45f + depth * 1.05f + ring.kick * 0.45f;
        for (int s = 0; s < sides; ++s)
        {
            const int ns = (s + 1) % sides;
            const auto segCol = (dark && ring.kick > 0.45f)
                                    ? PinkXP::Craft::adaptiveNeonCore (ringCol, 0.55f)
                                    : ringCol;
            if (std::abs (gs) > 0.7f && depth > 0.45f)
            {
                y2k::lab::appendClippedLine (v, pts[(size_t) s].x + gs, pts[(size_t) s].y, pts[(size_t) ns].x + gs, pts[(size_t) ns].y,
                                             0.70f, y2k::lab::primaryAccent().withAlpha (0.38f * depth * edgeFade), clip);
                y2k::lab::appendClippedLine (v, pts[(size_t) s].x - gs, pts[(size_t) s].y, pts[(size_t) ns].x - gs, pts[(size_t) ns].y,
                                             0.70f, y2k::lab::secondaryAccent().withAlpha (0.38f * depth * edgeFade), clip);
            }
            appendCraftStroke (v, pts[(size_t) s].x, pts[(size_t) s].y, pts[(size_t) ns].x, pts[(size_t) ns].y,
                               strokeW, segCol, clip, skin, chromaKey);
            if ((skin == CraftSkin::device || skin == CraftSkin::pixelXP || skin == CraftSkin::chrome) && depth > 0.40f)
                appendCraftNode (v, pts[(size_t) s].x, pts[(size_t) s].y, 1.1f + depth * 1.3f, segCol, clip, skin, chromaKey);
        }

        prevRingPts = pts;
        hasPrevRing = true;
    }

    // Delicate vanishing-point beacon (tiny so the tunnel feels genuinely deep)
    appendCraftNode (v, cx, cy, 2.2f + bassPulse * 2.2f, sampleColor (0.95f, 0.90f), clip, skin, chromaKey);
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

    if (! chromaKey && showReticle)
    {
        const auto trk = sampleColor (0.45f, skin == CraftSkin::neon ? 0.22f : 0.14f);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.28f, 0.8f, trk, clip, 48);
        y2k::lab::appendClippedCircleOutline (v, cx, cy, maxR * 0.64f, 0.8f, trk, clip, 56);
    }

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
                                             skin == CraftSkin::neon ? 0.95f : 0.60f, lc, clip);
                --edgeBudget;
            }
        }
    }

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 5.5f * std::sin (wrappedPhase (phaseAngle, 23.0)) : 0.0f;
    for (int i = 0; i < activeN; ++i)
    {
        const auto& p = particles[(size_t) i];
        const float px = pos[(size_t) i].x;
        const float py = pos[(size_t) i].y;
        const auto col = sampleColor (juce::jlimit (0.0f, 1.0f, p.radius01 * 0.78f + p.energy * 0.30f), 0.54f + p.energy * 0.46f);

        const float tailAngle = p.angle - p.angularVel * (0.09f + p.energy * 0.16f);
        const float tx = cx + std::cos (tailAngle) * p.radius01 * maxR;
        const float ty = cy + std::sin (tailAngle) * p.radius01 * maxR;
        y2k::lab::appendClippedLine (v, tx, ty, px, py, 0.65f + p.energy * 0.55f, col.withMultipliedAlpha (0.44f), clip);

        if (std::abs (gs) > 0.7f && p.energy > 0.35f)
        {
            y2k::lab::appendClippedDisc (v, px + gs, py, p.size * 0.65f, y2k::lab::primaryAccent().withAlpha (0.40f), clip, 6);
            y2k::lab::appendClippedDisc (v, px - gs, py, p.size * 0.65f, y2k::lab::secondaryAccent().withAlpha (0.40f), clip, 6);
        }

        // Keep all stars, but scale their footprints to the spacing of the
        // projected orbits. At tile size adjacent halos otherwise merge.
        const float footprint = juce::jlimit (.28f, 1.f, maxR / 95.f);
        const float radius = footprint * p.size * (.65f + p.energy*.80f);
        if (radius < 1.25f)
            y2k::lab::appendClippedDisc (v,px,py,juce::jmax(.65f,radius),col,clip,8);
        else
            appendCraftNode (v, px, py, radius, col, clip, skin, chromaKey);

        if (skin == CraftSkin::crt && p.energy > 0.58f)
            y2k::lab::appendClippedBorder (v, { px - 5.0f, py - 5.0f, 10.0f, 10.0f }, 0.8f, col.withAlpha (0.52f), clip);
    }

    if (attractorStrength > 0.05f)
        y2k::lab::appendClippedCircleOutline (v, attX, attY, 10.0f + (1.0f - attractorStrength) * 24.0f, 1.3f,
                                              sampleColor (0.95f, attractorStrength * 0.8f), clip, 24);

    drawSkinCoreHub (v, cx, cy, maxR * (0.11f + bassEnergy * 0.09f + bassPulse * 0.04f), bassEnergy, clip);
}

// ==========================================================
// Mode 7: Prism Kaleido (N-Fold Symmetrical Acoustic Mandala)
// ==========================================================
void VisualStageModule::buildPrismKaleidoVerts (std::vector<float>& v, juce::Rectangle<float> clip,
                                                float cx, float cy, float maxR) const
{
    const auto skin = activeCraftSkin();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();
    const int folds = kKaleidoFoldChoices[juce::jlimit (0, 2, foldsIdx)];
    const int tiers = juce::jmin (3 + barCountIdx, maxR < 48.f ? 3 : maxR < 85.f ? 4 : 6);
    const float spacing = juce::jlimit (.35f, 1.f, maxR / 120.f);
    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    const float sector = y2k::lab::kTwoPi / (float) folds;

    drawSkinReticle (v, cx, cy, maxR, maxR * 0.28f, clip);

    const float gs = (glitchKick && glitchTimer > 0.0f) ? (glitchTimer / 0.15f) * 5.5f * std::sin (wrappedPhase (phaseAngle, 23.0)) : 0.0f;

    for (int t = 0; t < tiers; ++t)
    {
        const float tn = (float) t / (float) juce::jmax (1, tiers - 1);
        const int bIdx = juce::jlimit (0, nBars - 1, (t * nBars) / tiers);
        const float e  = 0.5f * (barValL[(size_t) bIdx] + barValR[(size_t) bIdx]);

        const float rInner = maxR * (0.13f + tn * 0.54f);
        const float rTip   = juce::jmin (maxR * 0.95f, rInner + maxR * (0.10f + e * 0.25f + (t == 0 ? bassPulse * 0.07f : 0.0f)));
        const float rMid   = 0.5f * (rInner + rTip);
        const float halfW  = sector * (0.24f + 0.20f * e);
        const float spin   = wrappedPhase (phaseAngle, (t % 2 == 0) ? 0.55 : -0.45) + (float) t * 0.22f;

        const auto baseCol = sampleColor (tn, 0.38f + 0.58f * e);
        const auto tipCol  = dark ? PinkXP::Craft::adaptiveNeonCore (sampleColor (juce::jlimit (0.0f, 1.0f, tn + 0.18f), 0.96f), 0.35f * e)
                                  : sampleColor (juce::jlimit (0.0f, 1.0f, tn + 0.18f), 0.96f);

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
                juce::Colour colLeft  = baseCol;
                juce::Colour colRight = baseCol;
                if (skin == CraftSkin::chrome)
                {
                    colLeft  = baseCol.interpolatedWith (PinkXP::hl, 0.45f).withAlpha (0.56f + 0.36f * e);
                    colRight = PinkXP::dark.interpolatedWith (baseCol, 0.56f).withAlpha (0.56f + 0.36f * e);
                }
                else if (skin == CraftSkin::glass)
                {
                    colLeft  = dark ? baseCol.interpolatedWith (juce::Colours::white, 0.30f).withAlpha (0.28f + 0.32f * e)
                                    : baseCol.withAlpha (0.34f + 0.34f * e);
                    colRight = sampleColor (1.0f - tn, dark ? (0.22f + 0.28f * e) : (0.28f + 0.30f * e));
                }
                else if (skin == CraftSkin::pixelXP)
                {
                    colLeft  = baseCol.withAlpha (0.76f);
                    colRight = sampleColor (juce::jlimit (0.0f, 1.0f, tn * 0.78f), 0.58f);
                }
                else if (skin == CraftSkin::neon)
                {
                    colLeft  = baseCol.withAlpha (0.15f + 0.22f * e);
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

            // Facet outlines -- polarity-safe on Glass Light theme (deepened tinted prism edge, NEVER white-on-white!)
            const float edgeW = (skin == CraftSkin::neon || skin == CraftSkin::crt) ? (0.80f + e * 0.70f) : (0.62f + e * 0.42f);
            juce::Colour edgeC = tipCol;
            if (skin == CraftSkin::glass)
                edgeC = dark ? juce::Colours::white.withAlpha (0.48f + 0.38f * e)
                             : tipCol.darker (0.26f).withAlpha (0.68f + 0.28f * e);
            else if (skin == CraftSkin::pixelXP && ! dark)
                edgeC = tipCol.darker (0.18f);

            edgeC = edgeC.withMultipliedAlpha ((.45f+.55f*spacing) * (.60f+.40f*tn));
            appendCraftStroke (v, ix, iy, lx, ly, edgeW, edgeC, clip, skin, chromaKey);
            appendCraftStroke (v, lx, ly, tx, ty, edgeW, edgeC, clip, skin, chromaKey);
            appendCraftStroke (v, tx, ty, rx, ry, edgeW, edgeC, clip, skin, chromaKey);
            appendCraftStroke (v, rx, ry, ix, iy, edgeW, edgeC, clip, skin, chromaKey);

            if (std::abs (gs) > 0.7f && t == tiers - 1)
            {
                y2k::lab::appendClippedLine (v, lx + gs, ly, tx + gs, ty, 0.80f, y2k::lab::primaryAccent().withAlpha (0.45f), clip);
                y2k::lab::appendClippedLine (v, rx - gs, ry, tx - gs, ty, 0.80f, y2k::lab::secondaryAccent().withAlpha (0.45f), clip);
            }

            if (t == tiers - 1 && e > .30f && (skin == CraftSkin::device || skin == CraftSkin::neon
                                               || skin == CraftSkin::crt || skin == CraftSkin::pixelXP))
                appendCraftNode (v, tx, ty, spacing*(1.3f + e*1.5f),
                                 tipCol.withMultipliedAlpha (juce::jmin (1.f, (e-.30f)*3.f)), clip, skin, chromaKey);
        }
    }

    drawSkinCoreHub (v, cx, cy, maxR * (0.095f + bassEnergy * 0.065f + bassPulse * 0.03f), bassEnergy, clip);
}

// ==========================================================
// Vertex Stream Assembly & GL/CPU Rendering
// ==========================================================
void VisualStageModule::themeExclusiveChanged()
{
    draggingInteractive = false;
    GlDirectModuleBase::themeExclusiveChanged();
}

// Shibuya Purikura Theme Exclusive (style == 12):
// Clean, iconic, uncluttered Y2K Purikura scalloped pastel sticker-charm medallion
// with a glossy circular photo-window, smooth audio-reactive berry/mint halo ribbons,
// plump glossy center heart sticker, dainty ribbon bow clasp, and airy sparkles.
void VisualStageModule::buildPurikuraExclusive (std::vector<float>& v, juce::Rectangle<float> clip,
                                                float cx, float cy, float) const
{
    const float minDim = juce::jmin (clip.getWidth(), clip.getHeight());
    if (minDim < 18.0f)
        return;

    const float R = minDim * 0.415f;
    const float u = R / 100.0f;

    const auto bg   = PinkXP::content;
    const bool dark = bg.getPerceivedBrightness() < 0.5f;
    const bool bare = PinkXP::isChromaKeySkin();
    const bool guides = showReticle && ! PinkXP::shouldHideModuleGuides() && ! bare;
    const auto ink  = PinkXP::readableInkOn (bg);

    auto readable = [this, bg] (float pos)
    {
        return PinkXP::Craft::readableAccentOn (sampleColor (pos), bg, 3.1f);
    };
    auto accentA = readable (0.65f);
    auto accentB = readable (0.10f);
    if (polarColorAt (colorMode) == y2k::palette::PaletteId::theme)
    {
        accentA = y2k::palette::meterPrimaryOn (bg, 3.2f);
        accentB = y2k::palette::meterSecondaryOn (bg, false, accentA, 3.1f);
    }

    const float kick = juce::jlimit (0.0f, 1.0f, bassPulse * 1.35f);
    const float gate = glitchKick ? juce::jlimit (0.0f, 1.0f, glitchTimer / 0.15f) : 0.0f;

    const auto stickerWhite = juce::Colours::white;
    const auto berryInk     = dark ? juce::Colour (0xff2b0d35).interpolatedWith (accentA, 0.18f)
                                   : ink.interpolatedWith (accentA, 0.15f);
    const auto outerContour = dark ? stickerWhite : berryInk;
    const auto stickerRim   = stickerWhite;
    const auto pastelFrame  = dark ? accentA.interpolatedWith (stickerWhite, 0.28f)
                                   : accentA.interpolatedWith (stickerWhite, 0.72f);
    const auto innerWindow  = dark ? bg.interpolatedWith (accentA, 0.08f)
                                   : bg.interpolatedWith (stickerWhite, 0.62f);
    const auto softBlush    = accentA.interpolatedWith (stickerWhite, dark ? 0.24f : 0.46f);
    const auto ribbonFill   = dark ? accentB.interpolatedWith (stickerWhite, 0.22f)
                                   : accentB.interpolatedWith (stickerWhite, 0.28f);

    auto smoothDisc = [&] (float x, float y, float rad, juce::Colour col)
    {
        if (rad <= 0.25f || col.getFloatAlpha() <= 0.002f) return;
        const int segs = juce::jlimit (12, 48, (int) (std::sqrt (rad) * 5.2f) + 6);
        y2k::lab::appendClippedDisc (v, x, y, rad, col, clip, segs);
    };

    auto smoothRing = [&] (float x, float y, float rad, float thickness, juce::Colour col)
    {
        if (rad <= 0.5f || col.getFloatAlpha() <= 0.002f) return;
        const int segs = juce::jlimit (18, 64, (int) (std::sqrt (rad) * 6.0f) + 8);
        y2k::lab::appendClippedCircleOutline (v, x, y, rad, juce::jmax (0.85f, thickness), col, clip, segs);
    };

    // Unified 12-scallop die-cut Purikura biscuit-lace silhouette
    constexpr int kScallops = 12;
    const float frameRot = wrappedPhase (phaseAngle, 0.075);
    auto drawScallopSeal = [&] (float ox, float oy, float baseR, float lobeRingR, float lobeR, juce::Colour col)
    {
        smoothDisc (ox, oy, baseR, col);
        for (int i = 0; i < kScallops; ++i)
        {
            const float a = frameRot - y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / (float) kScallops);
            smoothDisc (ox + std::cos (a) * lobeRingR, oy + std::sin (a) * lobeRingR, lobeR, col);
        }
    };

    // Smooth symmetrical plump Y2K parametric heart sticker
    auto drawPlumpHeart = [&] (float hx, float hy, float sz, float tilt, juce::Colour col, bool softenCleft)
    {
        if (sz <= 0.5f || col.getFloatAlpha() <= 0.002f) return;
        constexpr int kSteps = 36;
        const float ct = std::cos (tilt);
        const float st = std::sin (tilt);
        const auto cVert = y2k::lab::makeColorVert (hx, hy, col);
        auto heartPt = [&] (int idx) noexcept -> juce::Point<float>
        {
            const float th = ((float) idx / (float) kSteps) * y2k::lab::kTwoPi;
            const float s  = std::sin (th);
            const float lx = (16.0f * s * s * s) / 16.0f;
            const float ly = (-(13.0f * std::cos (th) - 5.0f * std::cos (2.0f * th)
                              - 2.0f * std::cos (3.0f * th) - std::cos (4.0f * th)) - 1.8f) / 16.0f;
            return { hx + (lx * ct - ly * st) * sz, hy + (lx * st + ly * ct) * sz };
        };
        auto prev = heartPt (0);
        for (int i = 1; i <= kSteps; ++i)
        {
            const auto cur = heartPt (i % kSteps);
            y2k::lab::appendClippedTri (v, cVert,
                                        y2k::lab::makeColorVert (prev.x, prev.y, col),
                                        y2k::lab::makeColorVert (cur.x, cur.y, col), clip);
            prev = cur;
        }
        if (softenCleft)
        {
            const float cleftOff = -0.38f * sz;
            smoothDisc (hx - cleftOff * st, hy + cleftOff * ct, sz * 0.24f, col);
        }
    };

    // Clean 4-point kawaii Purikura gel-pen sparkle
    auto drawSparkle4 = [&] (float sx, float sy, float rad, float rot, float innerRatio, juce::Colour col)
    {
        if (rad <= 0.5f || col.getFloatAlpha() <= 0.002f) return;
        const auto cv = y2k::lab::makeColorVert (sx, sy, col);
        auto spPt = [&] (int k) noexcept -> juce::Point<float>
        {
            const float a = rot - y2k::lab::kPi * 0.5f + (float) k * (y2k::lab::kPi * 0.25f);
            const float rr = (k & 1) ? (rad * innerRatio) : rad;
            return { sx + std::cos (a) * rr, sy + std::sin (a) * rr };
        };
        auto prev = spPt (0);
        for (int k = 1; k <= 8; ++k)
        {
            const auto cur = spPt (k % 8);
            y2k::lab::appendClippedTri (v, cv,
                                        y2k::lab::makeColorVert (prev.x, prev.y, col),
                                        y2k::lab::makeColorVert (cur.x, cur.y, col), clip);
            prev = cur;
        }
    };

    // ------------------------------------------------------------------
    // 1. Airy Outer Dotted Halo Guide (only when roomy & guides enabled)
    // ------------------------------------------------------------------
    if (guides && R >= 46.0f)
    {
        constexpr int kGuideDots = 24;
        const float gR = R * 1.075f;
        const auto gCol = accentA.withAlpha (dark ? 0.24f : 0.22f);
        for (int i = 0; i < kGuideDots; ++i)
        {
            const float a = -frameRot * 0.5f + (float) i * (y2k::lab::kTwoPi / (float) kGuideDots);
            smoothDisc (cx + std::cos (a) * gR, cy + std::sin (a) * gR, juce::jmax (1.1f, 1.35f * u), gCol);
        }
    }

    // ------------------------------------------------------------------
    // 2. Hero Focal Silhouette: 12-Scallop Die-Cut Pastel Sticker Medallion
    // ------------------------------------------------------------------
    const float sealPulse = 1.0f + 0.018f * bassEnergy + 0.025f * kick;
    const float su = u * sealPulse;

    if (! bare)
        drawScallopSeal (cx + 2.0f * u, cy + 2.8f * u, 86.2f * su, 76.0f * su, 22.6f * su,
                         ink.withAlpha (0.12f));

    drawScallopSeal (cx, cy, 86.0f * su, 76.0f * su, 22.5f * su, outerContour);
    drawScallopSeal (cx, cy, 83.6f * su, 76.0f * su, 20.1f * su, stickerRim);
    drawScallopSeal (cx, cy, 79.4f * su, 76.0f * su, 15.9f * su, berryInk.withAlpha (0.88f));
    drawScallopSeal (cx, cy, 77.9f * su, 76.0f * su, 14.4f * su, pastelFrame);

    // 12 dainty scallop pearl beads gently twinkling with real 12-band audio energy
    const int nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
    for (int i = 0; i < kScallops; ++i)
    {
        const float a = frameRot - y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / (float) kScallops);
        const int bIdx = juce::jlimit (0, nBars - 1, (i * nBars) / kScallops);
        const float bandE = 0.5f * (barValL[(size_t) bIdx] + barValR[(size_t) bIdx]);
        const float px = cx + std::cos (a) * 79.0f * su;
        const float py = cy + std::sin (a) * 79.0f * su;
        const float pr = juce::jmax (1.4f, (2.5f + 1.15f * bandE) * su);
        smoothDisc (px, py, pr + juce::jmax (0.6f, 0.8f * su), stickerWhite.withAlpha (0.94f));
        const auto gemCol = (i % 2 == 0)
            ? accentA.interpolatedWith (stickerWhite, 0.45f * (1.0f - bandE))
            : accentB.interpolatedWith (stickerWhite, 0.45f * (1.0f - bandE));
        smoothDisc (px, py, pr * 0.72f, gemCol);
    }

    // ------------------------------------------------------------------
    // 3. Clean Glossy Circular Photo-Booth Window
    // ------------------------------------------------------------------
    const float winR = 64.5f * u;
    smoothDisc (cx, cy, winR + juce::jmax (1.4f, 2.2f * u), berryInk);
    smoothDisc (cx, cy, winR + juce::jmax (0.6f, 0.8f * u), stickerWhite);
    smoothDisc (cx, cy, winR - juce::jmax (0.5f, 0.8f * u), innerWindow);

    // Soft laminated inner sheen ring + glossy top-left crescent
    smoothRing (cx, cy, winR - 3.2f * u, juce::jmax (1.0f, 1.8f * u), pastelFrame.withAlpha (dark ? 0.20f : 0.34f));
    y2k::lab::appendClippedRingArc (v, cx, cy, winR * 0.84f, winR * 0.93f,
                                    -2.48f, -1.18f, 18,
                                    stickerWhite.withAlpha (dark ? 0.02f : 0.08f),
                                    stickerWhite.withAlpha (dark ? 0.16f : 0.74f), clip);

    // ------------------------------------------------------------------
    // 4. Clean Audio-Reactive Pastel Halo, Stereo Shimmer & Peak Pearls
    // ------------------------------------------------------------------
    // Bass-kick & Toybox pastel shockwave ripples cleanly bounded inside window
    for (const auto& sw : shockwaves)
    {
        if (sw.alpha > 0.02f)
        {
            const float sr = (23.0f + sw.radius01 * 37.0f) * u;
            if (sr < winR - 2.0f * u)
                smoothRing (cx, cy, sr, juce::jmax (1.0f, 1.8f * u),
                            accentB.withAlpha (sw.alpha * (1.0f - sw.radius01 * 0.65f) * 0.62f));
        }
    }

    // Smooth 48-point radial audio halo (mirrored L/R spectrum + gentle waveform breath)
    constexpr int kHaloPts = 48;
    std::array<juce::Point<float>, kHaloPts> haloPts {};
    std::array<juce::Point<float>, kHaloPts> mintPts {};
    const float baseHaloR = (35.5f + 2.6f * bassEnergy + 3.2f * kick) * u;
    const float mintSpin  = -wrappedPhase (phaseAngle, 0.24);
    const float panShiftX = juce::jlimit (-4.0f, 4.0f, stereoPan * 4.0f) * u;

    for (int i = 0; i < kHaloPts; ++i)
    {
        const float frac = (float) i / (float) kHaloPts;
        const float theta = -y2k::lab::kPi * 0.5f + frac * y2k::lab::kTwoPi;

        // Symmetrical left/right stereo spectrum lookup with smooth 3-tap filtering
        const bool rightSide = (i < kHaloPts / 2);
        const int halfIdx = rightSide ? i : (kHaloPts - 1 - i);
        const int bin = juce::jlimit (0, nBars - 1, (halfIdx * nBars) / (kHaloPts / 2));
        const int binM = juce::jmax (0, bin - 1);
        const int binP = juce::jmin (nBars - 1, bin + 1);
        const auto& src = rightSide ? barValR : barValL;
        const float spec = 0.25f * src[(size_t) binM] + 0.50f * src[(size_t) bin] + 0.25f * src[(size_t) binP];

        const size_t wi = (size_t) ((i * (int) waveSamples.size()) / kHaloPts);
        const float wMono = std::tanh (0.5f * (waveSamples[wi] + waveSamplesR[wi]));
        const float wSide = std::tanh (0.5f * (waveSamples[wi] - waveSamplesR[wi]));

        const float rPink = juce::jlimit (24.0f * u, winR - 5.5f * u,
                                          baseHaloR + spec * 17.0f * u + wMono * 2.6f * u);
        haloPts[(size_t) i] = { cx + std::cos (theta) * rPink, cy + std::sin (theta) * rPink };

        const float thetaM = theta + mintSpin;
        const float rMint = juce::jlimit (23.0f * u, winR - 6.5f * u,
                                          baseHaloR * (0.88f + 0.07f * juce::jmin (1.4f, stereoWidth))
                                          + spec * 9.5f * u + wSide * (4.2f + 2.8f * highEnergy) * u);
        mintPts[(size_t) i] = { cx + panShiftX + std::cos (thetaM) * rMint,
                                cy + std::sin (thetaM) * rMint };
    }

    // Soft pastel watercolor aura fill inside the primary berry halo
    const auto auraCenter = y2k::lab::makeColorVert (cx, cy, accentA.withAlpha (dark ? 0.14f : 0.08f));
    const auto auraEdgeCol = accentA.withAlpha (dark ? 0.30f : 0.22f);
    for (int i = 0; i < kHaloPts; ++i)
    {
        const auto& p0 = haloPts[(size_t) i];
        const auto& p1 = haloPts[(size_t) ((i + 1) % kHaloPts)];
        y2k::lab::appendClippedTri (v, auraCenter,
                                    y2k::lab::makeColorVert (p0.x, p0.y, auraEdgeCol),
                                    y2k::lab::makeColorVert (p1.x, p1.y, auraEdgeCol), clip);
    }

    // Secondary Harajuku-mint stereo shimmer ribbon
    const float mintHw = juce::jmax (0.65f, 1.10f * u);
    const auto mintCol = accentB.withAlpha (0.76f + 0.18f * highEnergy);
    for (int i = 0; i < kHaloPts; ++i)
    {
        const auto& a = mintPts[(size_t) i];
        const auto& b = mintPts[(size_t) ((i + 1) % kHaloPts)];
        y2k::lab::appendClippedLine (v, a.x, a.y, b.x, b.y, mintHw, mintCol, clip);
    }

    // Primary glossy berry-pink audio halo ribbon (crisp white sticker gleam + bold pink stroke)
    const float pinkHw = juce::jmax (0.90f, 1.55f * u);
    for (int i = 0; i < kHaloPts; ++i)
    {
        const auto& a = haloPts[(size_t) i];
        const auto& b = haloPts[(size_t) ((i + 1) % kHaloPts)];
        y2k::lab::appendClippedLine (v, a.x, a.y, b.x, b.y, pinkHw + juce::jmax (0.6f, 0.9f * u),
                                     stickerWhite.withAlpha (dark ? 0.22f : 0.88f), clip);
        if (gate > 0.05f)
        {
            const float gs = gate * 2.2f * u;
            y2k::lab::appendClippedLine (v, a.x + gs, a.y, b.x + gs, b.y,
                                         pinkHw * 0.72f, accentB.withAlpha (0.45f * gate), clip);
        }
        y2k::lab::appendClippedLine (v, a.x, a.y, b.x, b.y, pinkHw, accentA, clip);
    }

    // 12 dainty spectrum peak pearl beads floating cleanly outside the berry halo
    for (int i = 0; i < 12; ++i)
    {
        const int idx = i * (kHaloPts / 12);
        const bool rightSide = (idx < kHaloPts / 2);
        const int halfIdx = rightSide ? idx : (kHaloPts - 1 - idx);
        const int bin = juce::jlimit (0, nBars - 1, (halfIdx * nBars) / (kHaloPts / 2));
        const float pk = rightSide ? peakValR[(size_t) bin] : peakValL[(size_t) bin];
        if (pk < 0.06f) continue;

        const float theta = -y2k::lab::kPi * 0.5f + ((float) idx / (float) kHaloPts) * y2k::lab::kTwoPi;
        const float baseDist = haloPts[(size_t) idx].getDistanceFrom ({ cx, cy });
        const float beadR = juce::jmin (winR - 3.6f * u, baseDist + (3.2f + pk * 5.2f) * u);
        const float bx = cx + std::cos (theta) * beadR;
        const float by = cy + std::sin (theta) * beadR;
        const float dotRad = juce::jmax (1.2f, (1.55f + 1.05f * pk) * u);
        smoothDisc (bx, by, dotRad + juce::jmax (0.45f, 0.65f * u), stickerWhite.withAlpha (0.92f));
        smoothDisc (bx, by, dotRad, (i % 2 == 0) ? accentA : accentB);
    }

    // ------------------------------------------------------------------
    // 5. Iconic Adorable Glossy Center Heart Sticker (pumps with bass!)
    // ------------------------------------------------------------------
    const float heartSz   = (16.2f + 3.2f * bassEnergy + 3.8f * kick) * u;
    const float heartTilt = juce::jlimit (-0.18f, 0.18f,
                                          stereoPan * 0.16f + 0.03f * std::sin (wrappedPhase (simTime, 2.2)));

    if (! bare)
        drawPlumpHeart (cx + 1.0f * u, cy + 1.8f * u, heartSz + 3.0f * u, heartTilt,
                        ink.withAlpha (0.14f), true);

    drawPlumpHeart (cx, cy, heartSz + 3.2f * u, heartTilt, outerContour, true);
    drawPlumpHeart (cx, cy, heartSz + 1.85f * u, heartTilt, stickerRim, true);
    drawPlumpHeart (cx, cy, heartSz + 0.45f * u, heartTilt, berryInk.withAlpha (0.92f), false);
    drawPlumpHeart (cx, cy, heartSz - 0.55f * u, heartTilt, accentA, false);
    drawPlumpHeart (cx - 0.8f * u, cy - 1.3f * u, heartSz * 0.66f, heartTilt,
                    softBlush.withAlpha (0.52f), false);

    // Glossy white jelly-bean highlight on top-left lobe + twinkle on top-right lobe
    const float hct = std::cos (heartTilt);
    const float hst = std::sin (heartTilt);
    auto hLocal = [&] (float lx, float ly) noexcept -> juce::Point<float>
    {
        return { cx + (lx * hct - ly * hst) * heartSz, cy + (lx * hst + ly * hct) * heartSz };
    };
    const auto glA = hLocal (-0.42f, -0.34f);
    const auto glB = hLocal (-0.22f, -0.50f);
    y2k::lab::appendClippedLine (v, glA.x, glA.y, glB.x, glB.y, juce::jmax (0.9f, 0.115f * heartSz),
                                 stickerWhite.withAlpha (0.94f), clip);
    smoothDisc (glA.x, glA.y, juce::jmax (0.9f, 0.125f * heartSz), stickerWhite.withAlpha (0.95f));
    smoothDisc (glB.x, glB.y, juce::jmax (0.7f, 0.095f * heartSz), stickerWhite.withAlpha (0.92f));
    const auto glStar = hLocal (0.38f, -0.32f);
    drawSparkle4 (glStar.x, glStar.y, (0.20f + 0.14f * highEnergy + 0.10f * kick) * heartSz,
                  heartTilt, 0.28f, stickerWhite.withAlpha (0.94f));

    // ------------------------------------------------------------------
    // 6. Cute Compact Top Ribbon Bow Clasp (perks cleanly on bass pulse!)
    // ------------------------------------------------------------------
    {
        const float bowY = cy - (90.5f + 1.8f * kick) * su;
        const float bowW = 11.2f * su * (1.0f + 0.04f * kick);

        auto drawBowLayer = [&] (float expand, juce::Colour col, float ox = 0.0f, float oy = 0.0f)
        {
            for (float side : { -1.0f, 1.0f })
            {
                const float lx0 = cx + ox + side * 3.0f * su;
                const float ly0 = bowY + oy;
                const float lx1 = cx + ox + side * bowW;
                const float ly1 = bowY + oy - 2.6f * su;
                const float lx2 = cx + ox + side * (bowW * 0.90f);
                const float ly2 = bowY + oy + 2.6f * su;
                // Plump rounded bow loop using smooth overlapping discs + outer pillow edge
                smoothDisc (lx1, ly1, 4.3f * su + expand, col);
                smoothDisc (lx2, ly2, 3.8f * su + expand, col);
                y2k::lab::appendClippedLine (v, lx0, ly0, lx1, ly1, 3.2f * su + expand, col, clip);
                y2k::lab::appendClippedLine (v, lx0, ly0, lx2, ly2, 2.8f * su + expand, col, clip);
                y2k::lab::appendClippedLine (v, lx1, ly1, lx2, ly2, 3.6f * su + expand, col, clip);
                // Short dainty ribbon tail tucked beneath the knot
                const float tx = cx + ox + side * 4.8f * su;
                const float ty = bowY + oy + 6.4f * su;
                y2k::lab::appendClippedLine (v, cx + ox + side * 1.4f * su, bowY + oy + 2.0f * su,
                                             tx, ty, 2.1f * su + expand, col, clip);
                smoothDisc (tx, ty, 2.1f * su + expand, col);
            }
            smoothDisc (cx + ox, bowY + oy, 4.2f * su + expand, col);
        };

        if (! bare)
            drawBowLayer (2.4f * su, ink.withAlpha (0.13f), 1.0f * su, 1.6f * su);
        drawBowLayer (2.5f * su, outerContour);
        drawBowLayer (1.35f * su, stickerRim);
        drawBowLayer (0.35f * su, berryInk.withAlpha (0.90f));
        drawBowLayer (-0.45f * su, ribbonFill);
        // Cute center knot highlight & loop shine dots
        for (float side : { -1.0f, 1.0f })
            smoothDisc (cx + side * bowW * 0.90f, bowY - 2.4f * su, juce::jmax (0.8f, 1.5f * su),
                        stickerWhite.withAlpha (0.88f));
        smoothDisc (cx, bowY - 0.8f * su, juce::jmax (0.8f, 1.4f * su), stickerWhite.withAlpha (0.90f));
    }

    // ------------------------------------------------------------------
    // 7. Restrained, Airy Floating Purikura Deco Accents (zero clutter!)
    // ------------------------------------------------------------------
    const float maxAvailX = clip.getWidth() * 0.5f - 14.0f * u;
    const float maxAvailY = clip.getHeight() * 0.5f - 12.0f * u;
    const float xSpread   = juce::jlimit (R * 0.94f, R * 1.32f, juce::jmin (maxAvailX, R * 1.16f));
    const float ySpread   = juce::jlimit (R * 0.54f, R * 0.82f, juce::jmin (maxAvailY, R * 0.76f));
    const float tw1 = 0.5f + 0.5f * std::sin (wrappedPhase (simTime, 2.4));
    const float tw2 = 0.5f + 0.5f * std::cos (wrappedPhase (simTime, 2.1) + 1.1f);

    if (maxAvailX > R * 0.94f)
    {
        // Upper-Right: Crisp Die-Cut 4-Point Mint Sticker Sparkle
        const float urX = cx + xSpread;
        const float urY = cy - ySpread * 0.94f - 2.5f * highEnergy * u;
        const float urR = (9.5f + 3.2f * highEnergy + 2.4f * kick) * u;
        drawSparkle4 (urX, urY, urR + 2.8f * u, 0.0f, 0.36f, outerContour);
        drawSparkle4 (urX, urY, urR + 1.5f * u, 0.0f, 0.33f, stickerRim);
        drawSparkle4 (urX, urY, urR,            0.0f, 0.29f, accentB);
        smoothDisc (urX, urY, juce::jmax (0.9f, 1.8f * u), stickerWhite.withAlpha (0.92f));

        // Lower-Left: Mini Puffy Pastel Heart Sticker
        const float llX = cx - xSpread;
        const float llY = cy + ySpread * 0.90f - 3.0f * midEnergy * u;
        const float llSz = (7.2f + 2.2f * midEnergy + 1.6f * kick) * u;
        drawPlumpHeart (llX, llY, llSz + 2.4f * u, -0.18f, outerContour, true);
        drawPlumpHeart (llX, llY, llSz + 1.3f * u, -0.18f, stickerRim, true);
        drawPlumpHeart (llX, llY, llSz,            -0.18f, accentA, false);
        smoothDisc (llX - 2.2f * u, llY - 2.2f * u, juce::jmax (0.8f, 1.3f * u), stickerWhite.withAlpha (0.92f));

        // Upper-Left & Lower-Right: Delicate Airy Gel-Pen Twinkles
        if (R >= 36.0f)
        {
            const float ulX = cx - xSpread * 0.96f;
            const float ulY = cy - ySpread * 0.86f;
            const float ulR = (6.0f + 3.2f * tw1 * (0.4f + highEnergy)) * u;
            drawSparkle4 (ulX, ulY, ulR, 0.0f, 0.26f, accentA.withAlpha (0.85f));
            smoothDisc (ulX + 8.5f * u, ulY - 5.5f * u, juce::jmax (1.0f, 1.7f * u), accentB.withAlpha (0.82f));

            const float lrX = cx + xSpread * 0.96f;
            const float lrY = cy + ySpread * 0.86f;
            const float lrR = (5.6f + 3.0f * tw2 * (0.4f + highEnergy)) * u;
            drawSparkle4 (lrX, lrY, lrR, 0.0f, 0.26f, accentB.withAlpha (0.85f));
            smoothDisc (lrX - 8.5f * u, lrY + 5.0f * u, juce::jmax (1.0f, 1.6f * u), accentA.withAlpha (0.82f));
        }
    }
}

// The envelope belongs to the mechanism, never to the silhouette. A single
// uniform design scale keeps the object circular even in wide floating windows.
void VisualStageModule::buildResonator (std::vector<float>& v, juce::Rectangle<float> clip,
                                        float cx, float cy, float maxR) const
{
    const int style = y2k::exclusive::index();
    if (style == 12)
    {
        buildPurikuraExclusive (v, clip, cx, cy, maxR);
        return;
    }
    const float minDim = juce::jmin (clip.getWidth(), clip.getHeight());
    if (minDim < 18.0f)
        return;

    const float R = minDim * 0.415f;
    const float u = R / 100.0f;
    const auto  bg = PinkXP::content;
    const bool  dark = bg.getPerceivedBrightness() < 0.5f;
    const bool  bare = PinkXP::isChromaKeySkin();
    const bool  guides = showReticle && ! PinkXP::shouldHideModuleGuides() && ! bare;
    const auto  ink = PinkXP::readableInkOn (bg);

    auto readable = [this, bg] (float pos)
    {
        return PinkXP::Craft::readableAccentOn (sampleColor (pos), bg, 3.1f);
    };

    const bool isThemePalette = (polarColorAt (colorMode) == y2k::palette::PaletteId::theme);
    auto accentA   = readable (0.65f);
    auto accentB   = readable (0.10f);
    auto accentC   = readable (0.35f);
    auto selAccent = readable (0.88f);

    if (isThemePalette)
    {
        accentA = y2k::palette::meterPrimaryOn (bg, 3.2f);
        const auto fallbackB = readable (dark ? 0.90f : 0.28f);
        accentB = y2k::palette::meterSecondaryOn (bg, false, fallbackB, 3.1f);
        selAccent = PinkXP::Craft::readableAccentOn (PinkXP::sel, bg, 3.0f);

        auto hueDist = [] (juce::Colour c1, juce::Colour c2) noexcept -> float
        {
            const float dh = std::abs (c1.getHue() - c2.getHue());
            return dh > 0.5f ? (1.0f - dh) : dh;
        };
        const bool a2CloseToA = (! PinkXP::Craft::hasDistinctAccent2())
                             || (hueDist (accentA, accentB) < 0.07f && accentA.getSaturation() > 0.15f);
        const bool selDistinct = (selAccent.getSaturation() > 0.22f
                                  && (accentA.getSaturation() < 0.12f || hueDist (accentA, selAccent) > 0.055f));
        if (a2CloseToA && selDistinct)
            accentB = selAccent;

        accentC = readable (0.35f).interpolatedWith (accentA, 0.16f);
    }

    const float gate = glitchKick ? juce::jlimit (0.0f, 1.0f, glitchTimer / 0.15f) : 0.0f;
    const float kick = juce::jlimit (0.0f, 1.0f, bassPulse * 1.35f);
    const int   nBars = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];

    std::array<float, kMaxShockwaves> shR {};
    std::array<float, kMaxShockwaves> shA {};
    for (int i = 0; i < kMaxShockwaves; ++i)
    {
        shR[(size_t) i] = shockwaves[(size_t) i].radius01;
        shA[(size_t) i] = shockwaves[(size_t) i].alpha;
    }

    const y2k::polar_exclusive::Context ctx {
        v, clip, cx, cy, R, u,
        nBars, barCountIdx, dark, bare, guides, isThemePalette,
        barValL.data(), barValR.data(), peakValL.data(), peakValR.data(),
        waveSamples.data(), waveSamplesR.data(), (int) waveSamples.size(),
        shR.data(), shA.data(), kMaxShockwaves,
        bassEnergy, midEnergy, highEnergy, kick,
        stereoWidth, stereoPan, correlation, gate,
        phaseAngle, simTime,
        bg, ink, accentA, accentB, accentC, selAccent,
        PinkXP::face, PinkXP::hl, PinkXP::shdw
    };
    y2k::polar_exclusive::draw (style, ctx);
}

void VisualStageModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const float cx  = clip.getCentreX();
    const float cy  = clip.getCentreY();
    const float maxR = juce::jmax (1.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);

    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    // Pixel motifs are constructed on their own grid. Snapping both edges of a
    // rotating stroke separately in the shader can collapse it to zero width.
    stream.snapToPixels = false;
    stream.renderToLogical = true;
    stream.logicalW = canvas.getWidth();
    stream.logicalH = canvas.getHeight();
    if (stream.vertices.capacity() < 32768)
        stream.vertices.reserve (32768);

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    if (isThemeExclusive())
        buildResonator (stream.vertices,clip,cx,cy,maxR);
    else switch ((Mode) juce::jlimit (0, 7, mode))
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
    if (isThemeExclusive() || PinkXP::isChromaKeySkin() || ! showReticle || canvas.getWidth() < 80 || canvas.getHeight() < 80)
        return;

    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.0f).withAlpha (0.58f);
    const char* tag = "ORBITAL RING";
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


    PinkXP::drawCachedText (g, tag, juce::Rectangle<int> (canvas.getX() + 10, canvas.getY() + 8, 130, 13),
                            juce::Justification::centredLeft, 8.0f, juce::Font::bold, ink, true);

    const char* hint = nullptr;
    if (mode == (int) Mode::wireframe3D)         hint = "DRAG TO ORBIT";
    else if (mode == (int) Mode::lissajousRose)  hint = "DRAG TO WARP";
    else if (mode == (int) Mode::gravityNebula)  hint = "HOLD TO ATTRACT";

    if (hint != nullptr && ! isThemeExclusive())
        PinkXP::drawCachedText (g, hint, juce::Rectangle<int> (canvas.getRight() - 118, canvas.getBottom() - 21, 106, 13),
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
void VisualStageModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

void VisualStageModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;
    if (! e.mods.isLeftButtonDown()
        || getControlDrawerBounds().contains (e.getPosition()))
        return;
    const auto canvas = canvasBounds();
    if (! canvas.contains (e.getPosition()))
        return;

    if (interactionMode() == (int) Mode::wireframe3D || interactionMode() == (int) Mode::lissajousRose)
    {
        draggingInteractive = true;
        lastDragPos = e.getPosition();
    }
    else if (interactionMode() == (int) Mode::gravityNebula)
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
    if (isPanelChromePointerActive())
    {
        draggingInteractive = false;
        ModulePanel::mouseDrag (e);
        return;
    }
    if (draggingInteractive && interactionMode() == (int) Mode::wireframe3D)
    {
        const auto d = e.getPosition() - lastDragPos;
        lastDragPos = e.getPosition();
        rotY += (double) d.x * 0.015;
        rotX += (double) d.y * 0.015;
        velY  = juce::jlimit (-6.0f, 6.0f, (float) d.x * 0.14f);
        velX  = juce::jlimit (-6.0f, 6.0f, (float) d.y * 0.14f);
        return;
    }
    if (draggingInteractive && interactionMode() == (int) Mode::lissajousRose)
    {
        const auto d = e.getPosition() - lastDragPos;
        lastDragPos = e.getPosition();
        roseWarpX = juce::jlimit (-1.5f, 1.5f, roseWarpX + (float) d.x * 0.012f);
        roseWarpY = juce::jlimit (-1.5f, 1.5f, roseWarpY + (float) d.y * 0.012f);
        return;
    }
    if (draggingInteractive && interactionMode() == (int) Mode::gravityNebula)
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
// Toybox（v3.5）：8 模式自适应极坐标荧光矢量物理互动
//   · 完全取代通用默认 emoji 兜底，零遮挡块、跟随当前主题双强调色；
//   · 3D 线框 / 莉萨如玫瑰 / 引力星云在按住拖拽交互期间自动柔淡降速退让；
//   · 轻触瞬间对星环/声呐/隧道/星云注入轻度物理响应，点击与画面真正联动。
// ==========================================================
bool VisualStageModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    const auto canvas = canvasBounds();
    if (! canvas.contains (panelPos))
        return false;

    out.kind = 1 + juce::jlimit (0, 7, interactionMode());
    out.rect = canvas.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void VisualStageModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 12 || canvas.getHeight() < 12)
        return;

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (lastToyPokeTime_ >= 0.0 && (now - lastToyPokeTime_) < 0.11)
        return;
    lastToyPokeTime_ = now;

    int symmetryCount = 0;
    const int fIdx = juce::jlimit (0, 2, foldsIdx);
    if (interactionMode() == (int) Mode::lissajousRose)     symmetryCount = kRosePetalChoices[fIdx];
    else if (interactionMode() == (int) Mode::vortexTunnel) symmetryCount = kTunnelSideChoices[fIdx];
    else if (interactionMode() == (int) Mode::prismKaleido) symmetryCount = kKaleidoFoldChoices[fIdx];

    juce::Component::SafePointer<VisualStageModule> safe (this);
    auto isDragging = [safe]() -> bool
    {
        return safe != nullptr && safe->draggingInteractive;
    };

    ctx.addModuleActorCapped (
        makePolarRadarToyActor (hit.pos, canvas, interactionMode(), symmetryCount, std::move (isDragging)), 6);

    // Subtle real-time visual feedback coupled to the active visualizer
    const auto clip = canvas.toFloat();
    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR = juce::jmax (1.0f, juce::jmin (clip.getWidth(), clip.getHeight()) * 0.45f);
    const float dx = hit.pos.x - cx;
    const float dy = hit.pos.y - cy;
    const float clickR = std::hypot (dx, dy);
    bool touchedVisual = false;

    if (interactionMode() == (int) Mode::orbitalRing)
    {
        if (isThemeExclusive()) kickEnvelope = 1.f;
        const float baseR = maxR * 0.40f;
        const float rNorm = juce::jlimit (0.02f, 0.85f, (clickR - baseR) / juce::jmax (1.0f, maxR - baseR));
        shockwaves[(size_t) nextShockwave] = { rNorm, 0.68f };
        nextShockwave = (nextShockwave + 1) % kMaxShockwaves;
        touchedVisual = true;
    }
    else if (interactionMode() == (int) Mode::sonicSonar && ! sonarGrid.empty())
    {
        const float innerR = maxR * 0.12f;
        const float rNorm = juce::jlimit (0.0f, 0.999f, (clickR - innerR) / juce::jmax (1.0f, maxR - innerR));
        const int rIdx = juce::jlimit (0, kSonarRings - 1, (int) (rNorm * (float) kSonarRings));
        float ang = std::atan2 (dy, dx) + y2k::lab::kPi * 0.5f;
        while (ang < 0.0f) ang += y2k::lab::kTwoPi;
        while (ang >= y2k::lab::kTwoPi) ang -= y2k::lab::kTwoPi;
        const int slot = juce::jlimit (0, kSonarSlots - 1, (int) ((ang / y2k::lab::kTwoPi) * (float) kSonarSlots));
        auto boostCell = [this] (int s, int r, float v)
        {
            const int ws = ((s % kSonarSlots) + kSonarSlots) % kSonarSlots;
            const int wr = juce::jlimit (0, kSonarRings - 1, r);
            float& cell = sonarGrid[(size_t) (ws * kSonarRings + wr)];
            cell = juce::jmax (cell, v);
        };
        boostCell (slot, rIdx, 0.95f);
        boostCell (slot - 1, rIdx, 0.62f);
        boostCell (slot + 1, rIdx, 0.62f);
        if (rIdx > 0)               boostCell (slot, rIdx - 1, 0.50f);
        if (rIdx + 1 < kSonarRings) boostCell (slot, rIdx + 1, 0.50f);
        touchedVisual = true;
    }
    else if (interactionMode() == (int) Mode::vortexTunnel)
    {
        const int activeRings = tunnelActiveRingsFor (barCountIdx);
        int bestIdx = 0;
        float bestDiff = 1.0e9f;
        for (int i = 0; i < activeRings; ++i)
        {
            const float depth = 1.0f - juce::jlimit (0.0f, 1.0f, tunnelRings[(size_t) i].z);
            const float perspR = maxR * (0.06f + std::pow (depth, 2.05f) * 0.78f);
            const float diff = std::abs (perspR - clickR);
            if (diff < bestDiff) { bestDiff = diff; bestIdx = i; }
        }
        tunnelRings[(size_t) bestIdx].kick = juce::jmin (1.0f, tunnelRings[(size_t) bestIdx].kick + 0.60f);
        touchedVisual = true;
    }
    else if (interactionMode() == (int) Mode::gravityNebula)
    {
        const int nBars   = kPolarBarChoices[juce::jlimit (0, 3, barCountIdx)];
        const int activeN = juce::jlimit (36, kMaxParticles, nBars);
        const float splashR = maxR * 0.42f;
        for (int i = 0; i < activeN; ++i)
        {
            auto& p = particles[(size_t) i];
            const float px = cx + std::cos (p.angle) * p.radius01 * maxR;
            const float py = cy + std::sin (p.angle) * p.radius01 * maxR;
            const float d  = std::hypot (px - hit.pos.x, py - hit.pos.y);
            if (d < splashR)
            {
                const float falloff = 1.0f - d / splashR;
                p.radialVel += (0.28f + 0.52f * falloff);
                p.energy = juce::jmin (1.0f, p.energy + 0.35f * falloff);
            }
        }
        touchedVisual = true;
    }

    if (touchedVisual)
    {
        if (wantsGlSnapshot())
            buildGlSnapshot();
        if (! requestGlFrameOnly())
            repaintFrameContent();
    }
}

// ==========================================================
// Unified 2-Tab Gear Drawer (Visual | Tuning -- always 7..8 rows)
// ==========================================================
void VisualStageModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("polar_mode", "Visual mode",
                                     { "Orbital Ring", "Sonic Sonar", "Wireframe 3D", "Polar Wave",
                                       "Lissajous Rose", "Vortex Tunnel", "Gravity Nebula", "Prism Kaleido" },
                                     y2k::help::make ("Visual mode",
                                                      "Choose from 8 polar visualizers. Each adapts to your style and color palette."))
                       .in ("Visual"));

    out.push_back (ParamDef::choice ("polar_wireShape", "3D geometry",
                                     { "Icosahedron", "4D Hypercube", "Cyber Torus", "Octa-Core" },
                                     y2k::help::make ("3D geometry", "Select the 3D/4D wireframe polyhedron. Drag canvas to orbit!"))
                       .in ("Visual")
                       .when ([this] { return ! isThemeExclusive() && mode == (int) Mode::wireframe3D; }));

    out.push_back (ParamDef::choice ("polar_mirror", "Symmetry",
                                     { "Mirrored", "Full 360", "Stereo L|R" },
                                     y2k::help::make ("Symmetry", "How spectrum bars wrap around the orbital ring."))
                       .in ("Visual")
                       .when ([this] { return ! isThemeExclusive() && mode == (int) Mode::orbitalRing; }));

    out.push_back (ParamDef::choice ("polar_folds", "Symmetry folds",
                                     { "Low", "Medium", "High" },
                                     y2k::help::make ("Symmetry folds", "Sets petal count (Lissajous Rose), polygon sides (Vortex Tunnel), or kaleidoscope folds (Prism Kaleido)."))
                       .in ("Visual")
                       .when ([this]
                       {
                           if (isThemeExclusive()) return false;
                           return mode == (int) Mode::lissajousRose
                               || mode == (int) Mode::vortexTunnel
                               || mode == (int) Mode::prismKaleido;
                       }));

    out.push_back (ParamDef::choice ("polar_bars", "Density",
                                     { "32", "48", "64", "96" },
                                     y2k::help::make ("Density", "Controls spoke count, sonar resolution, tunnel rings, orbital particles, or prism tiers."))
                       .in ("Visual"));

    out.push_back (ParamDef::choice ("polar_fft", "FFT response",
                                     { "Multi-Res", "Beat 512", "Balanced 2K", "Harmonic 4K" },
                                     y2k::help::make ("FFT response",
                                                      "Multi-Res: tight sub-bass kick lock with crisp outer spokes. "
                                                      "Beat 512: ultra-fast transient club bounce. Balanced 2K: classic smooth radial motion. Harmonic 4K: sharp synth spokes."))
                       .in ("Visual"));

    out.push_back (ParamDef::choice ("polar_color", "Colour mode",
                                     y2k::palette::standardVizLabels ({ "Phosphor" }),
                                     y2k::help::make ("Colour mode", "Theme & Dual Accent follow your active Y2K Theme (Dual Accent auto-pairs contrasting hues even on Mono themes); or pick any unified studio palette."))
                       .in ("Visual"));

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
    if (id == "polar_fft")       return (double) fftMode;
    if (id == "polar_color")     return (double) colorMode;
    if (id == "polar_speed")     return (double) rotationSpeed;
    if (id == "polar_react")     return (double) reactivity;
    if (id == "polar_glitch")    return glitchKick ? 1.0 : 0.0;
    if (id == "polar_reticle")   return showReticle ? 1.0 : 0.0;
    return 0.0;
}

void VisualStageModule::setParamValue (const juce::String& id, double v)
{
    if (! std::isfinite (v)) return;
    if (id == "polar_mode")
    {
        mode                = juce::jlimit (0, 7, juce::roundToInt (v));
        draggingInteractive = false;
        attractorStrength   = 0.0f;
    }
    else if (id == "polar_wireShape") wireShape     = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_mirror")    mirrorMode    = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "polar_folds")     foldsIdx      = juce::jlimit (0, 2, juce::roundToInt (v));
    else if (id == "polar_bars")
    {
        barCountIdx = juce::jlimit (0, 3, juce::roundToInt (v));
        resetTunnelRings (tunnelActiveRingsFor (barCountIdx));
    }
    else if (id == "polar_fft")       fftMode       = juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "polar_color")     colorMode     = juce::jlimit (0, kPolarColorCount - 1, juce::roundToInt (v));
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
    st.setProperty ("polar_fft",       fftMode, nullptr);
    st.setProperty ("polar_color",     colorMode, nullptr);
    y2k::palette::savePaletteId (st, "paletteId", polarColorAt (colorMode));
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
    if (st.hasProperty ("polar_fft"))       fftMode       = juce::jlimit (0, 3, (int) st.getProperty ("polar_fft"));
    y2k::palette::PaletteId savedPid = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPaletteId (st, "paletteId", savedPid))
        colorMode = polarColorIndexFor (savedPid);
    else if (st.hasProperty ("polar_color"))
        colorMode = migrateLegacyPolarColor ((int) st.getProperty ("polar_color"));
    if (st.hasProperty ("polar_speed") && std::isfinite ((double) st.getProperty ("polar_speed")))     rotationSpeed = (float) juce::jlimit (0.0, 2.0, (double) st.getProperty ("polar_speed"));
    if (st.hasProperty ("polar_react") && std::isfinite ((double) st.getProperty ("polar_react")))     reactivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("polar_react"));
    if (st.hasProperty ("polar_glitch"))    glitchKick    = (bool) st.getProperty ("polar_glitch");
    if (st.hasProperty ("polar_reticle"))   showReticle   = (bool) st.getProperty ("polar_reticle");

    resetTunnelRings (tunnelActiveRingsFor (barCountIdx));
    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
