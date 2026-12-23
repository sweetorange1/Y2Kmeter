#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_Oscilloscope.cpp —— Oscilloscope × 6-Skin Click FX
//
//   1) Waveform Mode (makeOscWaveSurferActor):
//      - pinkXP : Full-60/240fps smooth 1px arcade wave carts + Bresenham octagon
//      - chrome : Liquid-mercury ball bearings + zero-line razor shear blades
//      - modern : Damped Vernier peak-to-peak envelope calipers + locus curve
//      - glass  : Prismatic RGB wave ribbon + rising buoyant crystal bubbles
//      - neon   : Tron lightcycle wave ribbons + bent neon tube + holo chevrons
//      - crt    : Tektronix triggered sweep beam + 2px scanline P31 persistence
//
//   2) X-Y / Lissajous Mode (makeOscOrbitElectronActor):
//      - pinkXP : Smooth 60/240fps 1px arcade vector orbiter + Bresenham octagon
//      - chrome : Counter-rotating CNC gyroscope bevels + chrome sphere glints
//      - modern : Damped 2:3 harmonic Lissajous compass + axis Vernier callouts
//      - glass  : Tilted refractive caustic vortex + spiraling buoyant bubbles
//      - neon   : Dual-arc bent neon glass ring + 3 Tron lightcycle orbit ribbons
//      - crt    : Military PPI vector-scope radar beam + Tektronix XY graticule
// ==========================================================

namespace
{
    using y2ktoy::ToySkin;
    using y2ktoy::SkinBoundsAccum;

    struct OscSpark
    {
        float x = 0.0f, y = 0.0f;
        float vx = 0.0f, vy = 0.0f;
        float life = 0.0f, maxLife = 0.35f;
        bool  alt = false;
    };

    // ------------------------------------------------------
    // 1) Oscilloscope Waveform Mode × 6 Skins
    // ------------------------------------------------------
    struct OscWaveSurferActor final : public ToyActor
    {
        static constexpr int kBins      = 128;
        static constexpr int kTrailLen  = 16;
        static constexpr int kMaxSparks = 14;

        struct Rider
        {
            float x = 0.0f, y = 0.0f;
            float vx = 0.0f, vy = 0.0f;
            float dir = 1.0f;
            bool  airborne = false;
            bool  finished = false;
            bool  alt = false;
            std::array<juce::Point<float>, kTrailLen> trail {};
            int   trailCount = 0;
        };

        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0x12345678u;
        juce::Point<float>     origin;
        juce::Rectangle<int>   canvas;
        juce::Rectangle<float> inner;
        std::array<float, kBins> waveY {};
        std::array<Rider, 2>   riders {};
        std::array<OscSpark, kMaxSparks> sparks {};
        int                    sparkCount = 0;
        std::function<bool()>  isSlowMo;
        float                  slowFade = 1.0f;

        OscWaveSurferActor (juce::Point<float> clickPos,
                            juce::Rectangle<int> canvasBounds,
                            const juce::Array<float>& samples,
                            std::function<bool()> slowMoQuery)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x05C11100u ^ (uint32_t) skin)),
              origin (clickPos),
              canvas (canvasBounds),
              inner (canvasBounds.reduced (4).toFloat()),
              isSlowMo (std::move (slowMoQuery))
        {
            ttl = (skin == ToySkin::crt) ? 1.80f : 1.55f;
            if (inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }

            const float cy    = inner.getCentreY();
            const float halfH = inner.getHeight() * 0.45f;
            const int   N     = samples.size();

            for (int i = 0; i < kBins; ++i)
            {
                float s = 0.0f;
                if (N > 1)
                {
                    const float fIdx = (float) i / (float) (kBins - 1) * (float) (N - 1);
                    const int   i0   = juce::jlimit (0, N - 1, (int) fIdx);
                    const int   i1   = juce::jmin (N - 1, i0 + 1);
                    const float frac = fIdx - (float) i0;
                    const float a = std::isfinite (samples.getUnchecked (i0))
                                        ? juce::jlimit (-1.0f, 1.0f, samples.getUnchecked (i0)) : 0.0f;
                    const float b = std::isfinite (samples.getUnchecked (i1))
                                        ? juce::jlimit (-1.0f, 1.0f, samples.getUnchecked (i1)) : 0.0f;
                    s = a + (b - a) * frac;
                }
                waveY[(size_t) i] = cy - s * halfH;
            }

            const float startX = y2ktoy::clampFinite (origin.x, inner.getX() + 2.0f, inner.getRight() - 2.0f, inner.getCentreX());
            const float startY = sampleWaveY (startX);
            origin = { startX, startY };

            const float speedMul = (skin == ToySkin::neon) ? 1.16f
                                 : (skin == ToySkin::glass) ? 0.72f
                                 : (skin == ToySkin::chrome) ? 1.05f : 0.90f;
            const float baseSpeed = juce::jlimit (135.0f, 460.0f, inner.getWidth() * speedMul);

            for (int r = 0; r < 2; ++r)
            {
                auto& rd = riders[(size_t) r];
                rd.dir   = (r == 0) ? -1.0f : 1.0f;
                rd.x     = startX;
                rd.y     = startY;
                rd.vx    = rd.dir * baseSpeed;
                rd.vy    = -32.0f;
                rd.alt   = (r == 1);
                rd.trail.fill ({ startX, startY });
                rd.trailCount = 1;
            }

            if (skin == ToySkin::glass)
            {
                for (int k = 0; k < 6 && sparkCount < kMaxSparks; ++k)
                {
                    auto& sp = sparks[(size_t) sparkCount++];
                    sp.x = startX + y2ktoy::nextRngSigned (rng) * 14.0f;
                    sp.y = startY;
                    sp.vx = y2ktoy::nextRngSigned (rng) * 38.0f;
                    sp.vy = -42.0f - y2ktoy::nextRngFloat01 (rng) * 58.0f;
                    sp.life = 0.0f;
                    sp.maxLife = 0.85f + y2ktoy::nextRngFloat01 (rng) * 0.45f;
                    sp.alt = ((k & 1) != 0);
                }
            }
        }

        float sampleWaveY (float px) const noexcept
        {
            if (inner.getWidth() <= 1.0f)
                return inner.getCentreY();
            const float u  = juce::jlimit (0.0f, 1.0f, (px - inner.getX()) / inner.getWidth());
            const float f  = u * (float) (kBins - 1);
            const int   i0 = juce::jlimit (0, kBins - 1, (int) f);
            const int   i1 = juce::jmin (kBins - 1, i0 + 1);
            return waveY[(size_t) i0] + (waveY[(size_t) i1] - waveY[(size_t) i0]) * (f - (float) i0);
        }

        void spawnSparks (float ex, float ey, float nx, bool alt)
        {
            const int burst = (skin == ToySkin::chrome) ? 5 : 4;
            for (int k = 0; k < burst && sparkCount < kMaxSparks; ++k)
            {
                auto& sp = sparks[(size_t) sparkCount++];
                sp.x = ex;
                sp.y = ey;
                const float spd = 48.0f + y2ktoy::nextRngFloat01 (rng) * 85.0f;
                const float ang = y2ktoy::nextRngSigned (rng) * 1.15f;
                sp.vx = nx * (0.45f + 0.55f * std::cos (ang)) * spd;
                sp.vy = (skin == ToySkin::glass) ? (-45.0f - y2ktoy::nextRngFloat01 (rng) * 55.0f)
                                                 : (std::sin (ang) * spd - 34.0f);
                sp.life = 0.0f;
                sp.maxLife = 0.32f + y2ktoy::nextRngFloat01 (rng) * 0.25f;
                sp.alt = alt;
            }
        }

        void advancePhysics (float stepDt, float energyBoost)
        {
            const float gravity = (skin == ToySkin::pinkXP) ? 840.0f : 720.0f;
            for (auto& rd : riders)
            {
                if (rd.finished)
                    continue;
                const float prevY = rd.y;
                rd.x += rd.vx * energyBoost * stepDt;

                if (rd.x <= inner.getX() + 1.5f || rd.x >= inner.getRight() - 1.5f)
                {
                    const float nx = (rd.x <= inner.getX() + 1.5f) ? 1.0f : -1.0f;
                    rd.x = juce::jlimit (inner.getX() + 1.5f, inner.getRight() - 1.5f, rd.x);
                    if (skin == ToySkin::chrome && std::abs (rd.vx) > 95.0f)
                    {
                        rd.vx  = -rd.vx * 0.62f;
                        rd.dir = -rd.dir;
                        spawnSparks (rd.x, rd.y, nx, rd.alt);
                    }
                    else
                    {
                        rd.finished = true;
                        spawnSparks (rd.x, rd.y, nx, rd.alt);
                    }
                }

                const float targetY = sampleWaveY (rd.x);
                if (rd.airborne)
                {
                    rd.vy += gravity * stepDt;
                    rd.y  += rd.vy * stepDt;
                    if (rd.y >= targetY)
                    {
                        rd.y = targetY;
                        rd.vy = 0.0f;
                        rd.airborne = false;
                    }
                }
                else
                {
                    const float slopeVy = (targetY - prevY) / juce::jmax (0.001f, stepDt);
                    rd.y = targetY;
                    if (skin != ToySkin::modern && skin != ToySkin::crt && slopeVy < -240.0f)
                    {
                        rd.airborne = true;
                        rd.vy = juce::jmax (-240.0f, slopeVy * 0.45f);
                    }
                    else if (skin == ToySkin::glass && sparkCount < kMaxSparks && y2ktoy::nextRngFloat01 (rng) < 0.22f)
                    {
                        auto& sp = sparks[(size_t) sparkCount++];
                        sp.x = rd.x;
                        sp.y = rd.y;
                        sp.vx = y2ktoy::nextRngSigned (rng) * 20.0f;
                        sp.vy = -52.0f - y2ktoy::nextRngFloat01 (rng) * 35.0f;
                        sp.life = 0.0f;
                        sp.maxLife = 0.65f;
                        sp.alt = rd.alt;
                    }
                }

                for (int t = kTrailLen - 1; t > 0; --t)
                    rd.trail[(size_t) t] = rd.trail[(size_t) (t - 1)];
                rd.trail[0] = { rd.x, rd.y };
                rd.trailCount = juce::jmin (kTrailLen, rd.trailCount + 1);
            }

            for (int i = 0; i < sparkCount;)
            {
                auto& sp = sparks[(size_t) i];
                sp.life += stepDt;
                if (sp.life >= sp.maxLife)
                {
                    sparks[(size_t) i] = sparks[(size_t) (--sparkCount)];
                    continue;
                }
                if (skin == ToySkin::glass)
                {
                    y2ktoy::stepBuoyantBubble (sp.x, sp.y, sp.vx, sp.vy, (float) i * 1.7f, age, stepDt, -110.0f, 22.0f);
                }
                else
                {
                    sp.vy += 460.0f * stepDt;
                    sp.x  += sp.vx * stepDt;
                    sp.y  += sp.vy * stepDt;
                }
                ++i;
            }
        }

        void step (float dt, ToyDirector& dir) override
        {
            const bool holding = (isSlowMo != nullptr) && isSlowMo();
            slowFade += ((holding ? 0.22f : 1.0f) - slowFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (holding ? 0.10f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }

            const float energyBoost = 1.0f + 0.32f * juce::jlimit (0.0f, 1.0f, dir.audioEnergy());
            advancePhysics (effDt, energyBoost);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float lifeAlpha = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl) * slowFade;
            if (lifeAlpha <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();
            const float cy  = inner.getCentreY();

            switch (skin)
            {
                case ToySkin::pinkXP:
                {
                    if (age < 0.42f)
                        y2ktoy::drawPixelBresenhamOctagon (g, origin.x, origin.y, 4.0f + age * 68.0f,
                                                           colA, (1.0f - age / 0.42f) * 0.82f * slowFade, 2);
                    for (const auto& rd : riders)
                    {
                        const auto c = rd.alt ? colB : colA;
                        for (int t = 0; t + 1 < rd.trailCount; ++t)
                            y2ktoy::drawPixelSpark (g, rd.trail[(size_t) t].x, rd.trail[(size_t) t].y,
                                                    c, (1.0f - (float) t / (float) rd.trailCount) * 0.72f * lifeAlpha, 2, false);
                        if (! rd.finished)
                            y2ktoy::drawPixelHudPip (g, rd.x, rd.y, c, PinkXP::ink, lifeAlpha, 3);
                    }
                    for (int i = 0; i < sparkCount; ++i)
                    {
                        const auto& sp = sparks[(size_t) i];
                        y2ktoy::drawPixelSpark (g, sp.x, sp.y, sp.alt ? colB : colA,
                                                (1.0f - sp.life / sp.maxLife) * lifeAlpha, 2, true);
                    }
                    break;
                }

                case ToySkin::chrome:
                {
                    if (age < 0.36f)
                        y2ktoy::drawChromeBevelShutter (g, { origin.x - age * 70.0f, origin.y - 14.0f, age * 140.0f, 28.0f },
                                                        5.0f, colA, (1.0f - age / 0.36f) * 0.75f * slowFade);
                    for (const auto& rd : riders)
                    {
                        const auto c = rd.alt ? colB : colA;
                        for (int t = 0; t + 2 < rd.trailCount; t += 2)
                        {
                            const float ta = (1.0f - (float) t / (float) rd.trailCount) * 0.68f * lifeAlpha;
                            y2ktoy::drawChromeBlade (g, rd.trail[(size_t) t], { rd.trail[(size_t) t].x, cy }, 1.6f, c, ta * 0.55f);
                            y2ktoy::drawChromeBlade (g, rd.trail[(size_t) t], rd.trail[(size_t) (t + 2)], 2.1f, c, ta);
                        }
                        if (! rd.finished)
                        {
                            y2ktoy::drawChromeBallBearing (g, rd.x, rd.y, 4.2f, c, lifeAlpha);
                            y2ktoy::drawChromeStarGlint (g, rd.x - 1.5f, rd.y - 1.5f, 6.5f, age * 7.0f, c, lifeAlpha * 0.9f);
                        }
                    }
                    for (int i = 0; i < sparkCount; ++i)
                    {
                        const auto& sp = sparks[(size_t) i];
                        y2ktoy::drawChromeBallBearing (g, sp.x, sp.y, 2.0f, sp.alt ? colB : colA,
                                                       (1.0f - sp.life / sp.maxLife) * lifeAlpha);
                    }
                    break;
                }

                case ToySkin::modern:
                {
                    const float xL = juce::jmin (riders[0].x, origin.x);
                    const float xR = juce::jmax (riders[1].x, origin.x);
                    float yMin = origin.y, yMax = origin.y;
                    for (int s = 0; s <= 16; ++s)
                    {
                        const float sx = xL + (xR - xL) * ((float) s / 16.0f);
                        const float sy = sampleWaveY (sx);
                        yMin = juce::jmin (yMin, sy);
                        yMax = juce::jmax (yMax, sy);
                    }
                    const float spring = 1.0f - 0.35f * y2ktoy::dampedSpringDisplacement (age, 20.0f, 0.58f);
                    const float halfSpanX = juce::jmax (6.0f, (xR - xL) * 0.5f * spring);
                    const float midX = (xL + xR) * 0.5f;
                    y2ktoy::drawModernVernierCaliper (g, midX, origin.y, halfSpanX, true, colA, lifeAlpha * 0.85f, 6);
                    y2ktoy::drawModernVernierCaliper (g, origin.x, (yMin + yMax) * 0.5f,
                                                      juce::jmax (5.0f, (yMax - yMin) * 0.5f + 4.0f), false, colB, lifeAlpha * 0.82f, 4);
                    y2ktoy::drawModernReticle (g, origin.x, origin.y, 5.5f, colA, lifeAlpha);
                    for (const auto& rd : riders)
                        if (! rd.finished)
                            y2ktoy::drawModernReticle (g, rd.x, rd.y, 3.8f, rd.alt ? colB : colA, lifeAlpha);
                    break;
                }

                case ToySkin::glass:
                {
                    y2ktoy::drawGlassCausticRing (g, origin.x, origin.y,
                                                  8.0f + age * 72.0f, 4.0f + age * 30.0f,
                                                  0.18f, colA, lifeAlpha * 0.82f);
                    for (const auto& rd : riders)
                    {
                        for (int t = 0; t + 1 < rd.trailCount; ++t)
                        {
                            const float ta = (1.0f - (float) t / (float) rd.trailCount) * 0.78f * lifeAlpha;
                            y2ktoy::drawGlassPrismEdge (g, rd.trail[(size_t) (t + 1)], rd.trail[(size_t) t],
                                                        colA, colB, ta, 1.45f);
                        }
                        if (! rd.finished)
                            y2ktoy::drawGlassBuoyantBubble (g, rd.x, rd.y, 4.6f, rd.alt ? colB : colA, lifeAlpha);
                    }
                    for (int i = 0; i < sparkCount; ++i)
                    {
                        const auto& sp = sparks[(size_t) i];
                        const float f = 1.0f - sp.life / sp.maxLife;
                        y2ktoy::drawGlassBuoyantBubble (g, sp.x, sp.y, 2.2f + 2.4f * (1.0f - f),
                                                        sp.alt ? colB : colA, f * lifeAlpha);
                    }
                    break;
                }

                case ToySkin::neon:
                {
                    // Synthwave bent neon glass wave sign tube + Tron lightcycle ribbons + « » laser chevrons
                    const float xL = juce::jmin (riders[0].x, origin.x);
                    const float xR = juce::jmax (riders[1].x, origin.x);
                    if (xR - xL > 4.0f && age < 0.90f)
                    {
                        juce::Path neonWave;
                        constexpr int kSegs = 22;
                        for (int s = 0; s <= kSegs; ++s)
                        {
                            const float sx = xL + (xR - xL) * ((float) s / (float) kSegs);
                            const float sy = sampleWaveY (sx);
                            if (s == 0) neonWave.startNewSubPath (sx, sy);
                            else        neonWave.lineTo (sx, sy);
                        }
                        y2ktoy::drawNeonTubePath (g, neonWave, colA, colB,
                                                  (1.0f - age / 0.90f) * 0.76f * lifeAlpha, 0.85f);
                    }

                    if (age < 0.55f)
                        y2ktoy::drawNeonChevronPair (g, origin.x, origin.y, 8.0f + age * 64.0f,
                                                     0.0f, colA, colB, (1.0f - age / 0.55f) * 0.85f * lifeAlpha);

                    for (const auto& rd : riders)
                    {
                        const auto cA = rd.alt ? colB : colA;
                        const auto cB = rd.alt ? colA : colB;
                        y2ktoy::drawNeonLightRibbon (g, rd.trail.data(), rd.trailCount, cA, cB, lifeAlpha, 4.0f);
                    }
                    break;
                }

                case ToySkin::crt:
                {
                    y2ktoy::drawCrtGraticule (g, origin.x, origin.y, 14.0f, colA, lifeAlpha * 0.88f, 4);
                    const int numCols = 24;
                    for (int c = 0; c < numCols; ++c)
                    {
                        const float cx = inner.getX() + inner.getWidth() * (((float) c + 0.5f) / (float) numCols);
                        const float dist = std::abs (cx - origin.x);
                        const float arrival = dist / juce::jmax (140.0f, inner.getWidth() * 0.92f);
                        if (age < arrival)
                            continue;
                        const float pDecay = y2ktoy::crtPhosphorDecay (age - arrival, 0.34f) * lifeAlpha;
                        if (pDecay <= 0.03f)
                            continue;
                        const float wy = sampleWaveY (cx);
                        const float y0 = juce::jmin (cy, wy) - 2.0f;
                        const float y1 = juce::jmax (cy, wy) + 2.0f;
                        const float colW = juce::jmax (2.0f, inner.getWidth() / (float) numCols - 2.0f);
                        y2ktoy::drawCrtScanlineBar (g, { cx - colW * 0.5f, y0, colW, juce::jmax (3.0f, y1 - y0) },
                                                    colA, pDecay * 0.78f, 2);
                    }
                    for (const auto& rd : riders)
                        if (! rd.finished)
                            y2ktoy::drawCrtGraticule (g, rd.x, rd.y, 6.5f, colA, lifeAlpha, 2);
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            if (skin == ToySkin::crt || skin == ToySkin::modern || skin == ToySkin::neon)
                return canvas.toFloat();
            SkinBoundsAccum acc;
            acc.includePoint (origin.x, origin.y, 84.0f);
            acc.includePoint (origin.x, inner.getCentreY(), 24.0f);
            for (const auto& rd : riders)
            {
                acc.includePoint (rd.x, rd.y, 14.0f);
                for (int t = 0; t < rd.trailCount; ++t)
                    acc.includePoint (rd.trail[(size_t) t].x, rd.trail[(size_t) t].y, 10.0f);
            }
            for (int i = 0; i < sparkCount; ++i)
                acc.includePoint (sparks[(size_t) i].x, sparks[(size_t) i].y, 10.0f);
            return acc.finish (canvas, 10.0f);
        }
    };

    // ------------------------------------------------------
    // 2) Oscilloscope X-Y / Lissajous Mode × 6 Skins
    // ------------------------------------------------------
    struct OscOrbitElectronActor final : public ToyActor
    {
        static constexpr int kTrail = 22;

        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0x87654321u;
        juce::Rectangle<int>   canvas;
        juce::Rectangle<float> inner;
        juce::Point<float>     center;
        juce::Point<float>     clickStart;
        juce::Point<float>     pos;
        juce::Point<float>     vel;
        float                  startAngle = 0.0f;
        float                  startRadius = 24.0f;
        std::array<juce::Point<float>, kTrail> trail {};
        int                    trailCount = 0;
        std::function<bool()>  isSlowMo;
        float                  slowFade = 1.0f;

        OscOrbitElectronActor (juce::Point<float> clickPos,
                               juce::Rectangle<int> canvasBounds,
                               std::function<bool()> slowMoQuery)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x05C22200u ^ (uint32_t) skin)),
              canvas (canvasBounds),
              inner (canvasBounds.reduced (4).toFloat()),
              center (inner.getCentre()),
              isSlowMo (std::move (slowMoQuery))
        {
            ttl = 1.85f;
            if (inner.getWidth() < 10.0f || inner.getHeight() < 10.0f)
            {
                alive = false;
                return;
            }
            clickStart.x = y2ktoy::clampFinite (clickPos.x, inner.getX() + 3.0f, inner.getRight() - 3.0f, center.x + 18.0f);
            clickStart.y = y2ktoy::clampFinite (clickPos.y, inner.getY() + 3.0f, inner.getBottom() - 3.0f, center.y);
            pos = clickStart;

            juce::Point<float> rel = pos - center;
            float dist = rel.getDistanceFromOrigin();
            if (dist < 6.0f)
            {
                rel = { juce::jmin (26.0f, inner.getWidth() * 0.24f), 0.0f };
                pos = center + rel;
                dist = rel.getDistanceFromOrigin();
            }
            startAngle  = std::atan2 (rel.y, rel.x);
            startRadius = juce::jlimit (10.0f, juce::jmin (inner.getWidth(), inner.getHeight()) * 0.44f, dist);

            const juce::Point<float> tang (-rel.y / dist, rel.x / dist);
            const float orbitSpeed = juce::jlimit (90.0f, 320.0f, 52.0f + dist * 2.5f);
            vel = tang * orbitSpeed - (rel / dist) * (orbitSpeed * 0.14f);
            trail.fill (pos);
            trailCount = 1;
        }

        void stepOrbit (float stepDt, float energy)
        {
            if (skin == ToySkin::modern)
            {
                const float decay = std::exp (-0.75f * age);
                const float rx = juce::jmin (inner.getWidth() * 0.42f, startRadius * 1.15f) * decay;
                const float ry = juce::jmin (inner.getHeight() * 0.42f, startRadius * 1.05f) * decay;
                pos.x = center.x + std::cos (startAngle + age * 6.4f) * rx;
                pos.y = center.y + std::sin (startAngle * 1.5f + age * 9.6f) * ry;
            }
            else if (skin == ToySkin::glass)
            {
                const float ang = startAngle + age * 4.6f;
                const float rad = startRadius * (1.0f - 0.35f * (age / ttl));
                pos.x = center.x + std::cos (ang) * rad;
                pos.y = juce::jmax (inner.getY() + 3.0f,
                                    center.y + std::sin (ang) * rad * 0.65f - age * 26.0f);
            }
            else
            {
                const juce::Point<float> r = pos - center;
                const float distSq = r.x * r.x + r.y * r.y + 180.0f;
                const float dist   = std::sqrt (distSq);
                const float kG     = (21000.0f + 13000.0f * energy);
                vel.x += (-r.x / dist) * (kG / distSq) * dist * 0.09f * stepDt - r.x * 8.2f * stepDt;
                vel.y += (-r.y / dist) * (kG / distSq) * dist * 0.09f * stepDt - r.y * 8.2f * stepDt;
                vel *= (1.0f - 0.36f * stepDt);
                pos += vel * stepDt;

                if (pos.x < inner.getX() + 2.0f)      { pos.x = inner.getX() + 2.0f;      vel.x =  std::abs (vel.x) * 0.86f; }
                if (pos.x > inner.getRight() - 2.0f)  { pos.x = inner.getRight() - 2.0f;  vel.x = -std::abs (vel.x) * 0.86f; }
                if (pos.y < inner.getY() + 2.0f)      { pos.y = inner.getY() + 2.0f;      vel.y =  std::abs (vel.y) * 0.86f; }
                if (pos.y > inner.getBottom() - 2.0f) { pos.y = inner.getBottom() - 2.0f; vel.y = -std::abs (vel.y) * 0.86f; }
            }

            for (int t = kTrail - 1; t > 0; --t)
                trail[(size_t) t] = trail[(size_t) (t - 1)];
            trail[0] = pos;
            trailCount = juce::jmin (kTrail, trailCount + 1);
        }

        void step (float dt, ToyDirector& dir) override
        {
            const bool holding = (isSlowMo != nullptr) && isSlowMo();
            slowFade += ((holding ? 0.22f : 1.0f) - slowFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (holding ? 0.10f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            const float energy = juce::jlimit (0.0f, 1.0f, dir.audioEnergy());
            stepOrbit (effDt, energy);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float lifeAlpha = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl) * slowFade;
            if (lifeAlpha <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();

            switch (skin)
            {
                case ToySkin::pinkXP:
                {
                    y2ktoy::drawPixelBresenhamOctagon (g, center.x, center.y, startRadius, colA, lifeAlpha * 0.42f, 2);
                    for (int t = 0; t < trailCount; ++t)
                        y2ktoy::drawPixelSpark (g, trail[(size_t) t].x, trail[(size_t) t].y,
                                                (t & 1) ? colB : colA,
                                                (1.0f - (float) t / (float) trailCount) * 0.78f * lifeAlpha, 2, false);
                    y2ktoy::drawPixelHudPip (g, pos.x, pos.y, colA, PinkXP::ink, lifeAlpha, 3);
                    break;
                }

                case ToySkin::chrome:
                {
                    y2ktoy::drawChromeBevelShutter (g, { center.x - startRadius, center.y - startRadius * 0.68f,
                                                         startRadius * 2.0f, startRadius * 1.36f },
                                                    startRadius * 0.28f, colA, lifeAlpha * 0.62f);
                    for (int t = 0; t + 2 < trailCount; t += 2)
                        y2ktoy::drawChromeBlade (g, trail[(size_t) t], trail[(size_t) (t + 2)], 2.0f, colA,
                                                 (1.0f - (float) t / (float) trailCount) * 0.70f * lifeAlpha);
                    y2ktoy::drawChromeBallBearing (g, pos.x, pos.y, 4.5f, colA, lifeAlpha);
                    y2ktoy::drawChromeStarGlint (g, pos.x - 1.5f, pos.y - 1.5f, 7.0f, age * 8.0f, colB, lifeAlpha);
                    break;
                }

                case ToySkin::modern:
                {
                    for (int t = 0; t + 1 < trailCount; ++t)
                    {
                        g.setColour (colA.withAlpha ((1.0f - (float) t / (float) trailCount) * 0.75f * lifeAlpha));
                        g.drawLine (trail[(size_t) (t + 1)].x, trail[(size_t) (t + 1)].y,
                                    trail[(size_t) t].x, trail[(size_t) t].y, 1.2f);
                    }
                    g.setColour (colB.withAlpha (0.42f * lifeAlpha));
                    g.drawLine (pos.x, center.y, pos.x, pos.y, 0.85f);
                    g.drawLine (center.x, pos.y, pos.x, pos.y, 0.85f);
                    y2ktoy::drawModernVernierCaliper (g, (center.x + pos.x) * 0.5f, center.y,
                                                      juce::jmax (4.0f, std::abs (pos.x - center.x) * 0.5f),
                                                      true, colA, lifeAlpha * 0.72f, 4);
                    y2ktoy::drawModernReticle (g, pos.x, pos.y, 4.5f, colA, lifeAlpha);
                    break;
                }

                case ToySkin::glass:
                {
                    y2ktoy::drawGlassCausticRing (g, center.x, center.y,
                                                  startRadius * 1.05f, startRadius * 0.72f,
                                                  age * 1.8f, colA, lifeAlpha * 0.72f);
                    for (int b = 0; b < 4; ++b)
                    {
                        const int idx = juce::jmin (trailCount - 1, b * 4);
                        if (idx >= 0)
                            y2ktoy::drawGlassBuoyantBubble (g, trail[(size_t) idx].x,
                                                            trail[(size_t) idx].y - (float) b * 5.0f,
                                                            4.4f - (float) b * 0.65f,
                                                            (b & 1) ? colB : colA,
                                                            lifeAlpha * (1.0f - (float) b * 0.18f));
                    }
                    y2ktoy::drawGlassPrismEdge (g, center, pos, colA, colB, lifeAlpha * 0.65f, 1.4f);
                    break;
                }

                case ToySkin::neon:
                {
                    // Dual-arc bent neon glass ring + 3 aerodynamic Tron lightcycle orbit ribbons + holo brackets
                    const float r = startRadius * (1.0f - 0.22f * (age / ttl));
                    y2ktoy::drawNeonTubeRing (g, center.x, center.y, r, r * 0.78f, age * 2.2f, colA, colB, lifeAlpha * 0.76f, 0.85f);
                    y2ktoy::drawNeonHoloBrackets (g, { center.x - r * 1.05f, center.y - r * 0.85f, r * 2.10f, r * 1.70f },
                                                  8.0f, colA, colB, lifeAlpha * 0.68f);

                    for (int k = 0; k < 3; ++k)
                    {
                        std::array<juce::Point<float>, 10> ribbon {};
                        for (int s = 0; s < 10; ++s)
                        {
                            const float tBack = age - (float) s * 0.022f;
                            const float a = startAngle + tBack * 5.4f + (float) k * (juce::MathConstants<float>::twoPi / 3.0f);
                            const float rs = startRadius * (1.0f - 0.22f * juce::jmax (0.0f, tBack / ttl));
                            ribbon[(size_t) s] = { center.x + std::cos (a) * rs, center.y + std::sin (a) * rs * 0.86f };
                        }
                        const auto cA = (k & 1) ? colB : colA;
                        const auto cB = (k & 1) ? colA : colB;
                        y2ktoy::drawNeonLightRibbon (g, ribbon.data(), 10, cA, cB, lifeAlpha, 3.6f);
                    }
                    break;
                }

                case ToySkin::crt:
                {
                    const float maxR = juce::jmin (inner.getWidth(), inner.getHeight()) * 0.44f;
                    y2ktoy::drawCrtGraticule (g, center.x, center.y, maxR, colA, lifeAlpha * 0.58f, 4);
                    const float beamAng  = startAngle + age * 6.8f;
                    const float trailAng = beamAng - 0.48f;
                    const juce::Point<float> tip (center.x + std::cos (beamAng) * maxR,
                                                  center.y + std::sin (beamAng) * maxR);
                    const juce::Point<float> lag (center.x + std::cos (trailAng) * maxR,
                                                  center.y + std::sin (trailAng) * maxR);
                    y2ktoy::drawCrtPhosphorSweep (g, center, tip, lag, colA, lifeAlpha);
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            return canvas.toFloat();
        }
    };
} // namespace

std::unique_ptr<ToyActor> makeOscWaveSurferActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> canvas,
                                                  const juce::Array<float>& waveSamples,
                                                  std::function<bool()> isSlowMo)
{
    return std::make_unique<OscWaveSurferActor> (clickPos, canvas, waveSamples, std::move (isSlowMo));
}

std::unique_ptr<ToyActor> makeOscOrbitElectronActor (juce::Point<float> clickPos,
                                                     juce::Rectangle<int> canvas,
                                                     std::function<bool()> isSlowMo)
{
    return std::make_unique<OscOrbitElectronActor> (clickPos, canvas, std::move (isSlowMo));
}
