#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_StereoPhase.cpp —— 6-Skin Orthogonal Click Actors for:
//   - StereoFieldModule (makeStereoRadarSweepActor)
//   - StereoMapModule   (makeStereoMapToyActor, makeStereoMapBeamActor)
//   - PhaseModule       (makePhaseGonioOrbiterActor, makeTrackOrbActor)
//   - Shared Needle     (makeGhostNeedleActor: Phase Corr & VuMeter Needle)
//
//   Invariants:
//   - Full 60–240 FPS continuous float simulation across all 6 skins
//     (zero frame skipping; 1px pixel-lattice snapping at paint() time only for pinkXP).
//   - True Synthwave / Bent Neon Glass Tube / Tron Lightcycle Ribbon / Holo-HUD
//     aesthetics for ToySkin::neon (zero jagged electric lightning zigzags).
//   - Meaningful L/C/R horizontal-midY stereo balance probe + live 96-bin curve runners
//     in StereoMap PAN mode, and 100%-MONO ceiling phase-retention probe in MONO mode.
//   - Zero per-frame heap allocations; 100% deterministic seeded micro-RNG.
// ==========================================================

namespace
{
    constexpr float kPi     = juce::MathConstants<float>::pi;
    constexpr float kHalfPi = juce::MathConstants<float>::halfPi;
    constexpr float kTwoPi  = juce::MathConstants<float>::twoPi;

    struct FixedSpark
    {
        float x = 0.0f, y = 0.0f;
        float vx = 0.0f, vy = 0.0f;
        float life = 0.0f, maxLife = 0.35f;
        float phase = 0.0f;
        bool  alt = false;
    };

    inline void stepFixedSpark (FixedSpark& sp, y2ktoy::ToySkin skin, float dt) noexcept
    {
        if (sp.life >= sp.maxLife)
            return;
        sp.life += dt;
        if (skin == y2ktoy::ToySkin::glass)
        {
            y2ktoy::stepBuoyantBubble (sp.x, sp.y, sp.vx, sp.vy, sp.phase, sp.life, dt, -135.0f, 22.0f);
        }
        else if (skin == y2ktoy::ToySkin::chrome)
        {
            sp.vy += 210.0f * dt;
            sp.vx *= std::exp (-1.1f * dt);
            sp.x  += sp.vx * dt;
            sp.y  += sp.vy * dt;
        }
        else
        {
            const float drag = (skin == y2ktoy::ToySkin::modern) ? 5.8f
                             : (skin == y2ktoy::ToySkin::neon)   ? 4.0f
                                                                 : 3.2f;
            const float damp = std::exp (-drag * dt);
            sp.vx *= damp;
            sp.vy *= damp;
            sp.x  += sp.vx * dt;
            sp.y  += sp.vy * dt;
        }
    }

    inline void drawFixedSpark (juce::Graphics& g, const FixedSpark& sp, y2ktoy::ToySkin skin,
                                juce::Colour c1, juce::Colour c2, float masterAlpha)
    {
        if (sp.life >= sp.maxLife || masterAlpha <= 0.01f)
            return;
        const float u = juce::jlimit (0.0f, 1.0f, 1.0f - sp.life / juce::jmax (0.01f, sp.maxLife));
        const float a = u * masterAlpha;
        const juce::Colour col = sp.alt ? c2 : c1;
        switch (skin)
        {
            case y2ktoy::ToySkin::pinkXP:
                y2ktoy::drawPixelSpark (g, sp.x, sp.y, col, a, 2, true);
                break;
            case y2ktoy::ToySkin::chrome:
                y2ktoy::drawChromeBallBearing (g, sp.x, sp.y, 1.8f + 1.4f * u, col, a);
                break;
            case y2ktoy::ToySkin::modern:
                g.setColour (col.withAlpha (0.88f * a));
                g.drawLine (sp.x - sp.vx * 0.028f, sp.y - sp.vy * 0.028f, sp.x, sp.y, 1.1f);
                break;
            case y2ktoy::ToySkin::glass:
                y2ktoy::drawGlassBuoyantBubble (g, sp.x, sp.y, 2.2f + 2.4f * (1.0f - u * 0.4f), col, a * 0.92f);
                break;
            case y2ktoy::ToySkin::neon:
                y2ktoy::drawNeonCoreGlow (g, sp.x, sp.y, 1.6f + 1.2f * u, col, a);
                break;
            case y2ktoy::ToySkin::crt:
                g.setColour (col.withAlpha (0.85f * a));
                g.fillRect ((int) std::lround (sp.x) - 1, (int) std::lround (sp.y), 3, 1);
                break;
        }
    }

    // ==========================================================
    // 1) StereoField —— Semicircle Polar Radar × 6 Skins
    // ==========================================================
    struct StereoRadarSweepActor final : public ToyActor
    {
        static constexpr int kMaxSparks = 10;

        juce::Rectangle<int> canvas;
        juce::Point<float>   origin;
        juce::Point<float>   clickPt;
        float                maxR     = 40.0f;
        float                clickR   = 24.0f;
        float                clickTh  = kHalfPi;
        float                beamTh   = kHalfPi;
        float                angVel   = 3.4f;
        y2ktoy::ToySkin      skin     = y2ktoy::ToySkin::pinkXP;
        uint32_t             rngState = 0x51A7F301u;
        std::array<FixedSpark, kMaxSparks> sparks {};
        int                  sparkCount = 0;
        juce::Path           arcScratch;

        StereoRadarSweepActor (juce::Point<float> cp, juce::Rectangle<int> cv,
                               juce::Point<float> orig, float rad)
            : canvas (cv),
              origin (orig),
              clickPt (cp),
              maxR (juce::jmax (16.0f, rad)),
              skin (y2ktoy::resolveToySkin()),
              rngState (y2ktoy::seedRng (cp.x, cp.y, 0x53544644u))
        {
            ttl = (skin == y2ktoy::ToySkin::crt) ? 1.55f : 1.35f;
            if (cv.getWidth() < 16 || cv.getHeight() < 12)
            {
                alive = false;
                return;
            }
            arcScratch.preallocateSpace (64);

            const float dx = cp.x - orig.x;
            const float dy = orig.y - cp.y;
            clickR  = y2ktoy::clampFinite (std::hypot (dx, dy), 8.0f, maxR * 0.98f, maxR * 0.62f);
            clickTh = y2ktoy::clampFinite (std::atan2 (juce::jmax (1.0f, dy), dx), 0.08f, kPi - 0.08f, kHalfPi);
            beamTh  = clickTh;
            angVel  = (clickTh >= kHalfPi ? -1.0f : 1.0f) * ((skin == y2ktoy::ToySkin::chrome) ? 4.8f : 3.6f);

            const int nSp = (skin == y2ktoy::ToySkin::pinkXP) ? 8 : 7;
            for (int i = 0; i < nSp && sparkCount < kMaxSparks; ++i)
            {
                auto& sp = sparks[(size_t) sparkCount++];
                sp.x = cp.x;
                sp.y = cp.y;
                const float a = (skin == y2ktoy::ToySkin::pinkXP)
                                    ? ((float) i * (kTwoPi / 8.0f))
                                    : (y2ktoy::nextRngFloat01 (rngState) * kTwoPi);
                const float spd = 34.0f + y2ktoy::nextRngFloat01 (rngState) * 62.0f;
                sp.vx = std::cos (a) * spd;
                sp.vy = std::sin (a) * spd;
                sp.maxLife = 0.34f + y2ktoy::nextRngFloat01 (rngState) * 0.28f;
                sp.phase = y2ktoy::nextRngFloat01 (rngState) * kTwoPi;
                sp.alt = ((i & 1) != 0);
            }
        }

        juce::Point<float> polarPt (float th, float r) const noexcept
        {
            return { origin.x + std::cos (th) * r, origin.y - std::sin (th) * r };
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }

            if (skin == y2ktoy::ToySkin::modern)
            {
                const float disp = y2ktoy::dampedSpringDisplacement (age, 14.5f, 0.58f);
                beamTh = juce::jlimit (0.06f, kPi - 0.06f, kHalfPi + (clickTh - kHalfPi) * disp);
            }
            else
            {
                beamTh += angVel * dt;
                if (beamTh < 0.06f)       { beamTh = 0.06f;       angVel =  std::abs (angVel) * 0.90f; }
                if (beamTh > kPi - 0.06f) { beamTh = kPi - 0.06f; angVel = -std::abs (angVel) * 0.90f; }
                if (skin != y2ktoy::ToySkin::crt)
                    angVel *= std::exp (-0.85f * dt);
            }

            for (int i = 0; i < sparkCount; ++i)
                stepFixedSpark (sparks[(size_t) i], skin, dt);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (canvas);

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const auto tip  = polarPt (beamTh, maxR * 0.96f);
            const auto bead = polarPt (beamTh, clickR);

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                {
                    y2ktoy::drawPixelBresenhamLine (g, origin, tip, c1, fade * 0.92f, 2, 120);
                    const float smoothR = clickR * (0.45f + 0.55f * juce::jmin (1.0f, age * 2.4f));
                    for (int s = 0; s < 10; ++s)
                    {
                        const float a0 = 0.12f + (float) s * ((kPi - 0.24f) / 10.0f);
                        const float a1 = a0 + ((kPi - 0.24f) / 14.0f);
                        y2ktoy::drawPixelBresenhamLine (g, polarPt (a0, smoothR), polarPt (a1, smoothR), c2, fade * 0.80f, 2, 24);
                    }
                    y2ktoy::drawPixelHudPip (g, bead.x, bead.y, c2, PinkXP::ink, fade, 3);
                    break;
                }
                case y2ktoy::ToySkin::chrome:
                {
                    y2ktoy::drawChromeBlade (g, origin, tip, 3.2f, c1, fade);
                    y2ktoy::drawChromeBallBearing (g, bead.x, bead.y, 4.4f, c2, fade);
                    y2ktoy::drawChromeStarGlint (g, clickPt.x, clickPt.y, 7.5f * fade, age * 3.8f, c1, fade * 0.85f);
                    break;
                }
                case y2ktoy::ToySkin::modern:
                {
                    const float aLo = juce::jmin (beamTh, kHalfPi);
                    const float aHi = juce::jmax (beamTh, kHalfPi);
                    y2ktoy::drawModernDampedArc (g, origin.x, origin.y, clickR,
                                                 kHalfPi - aHi, kHalfPi - aLo, c1, fade * 0.92f, 1.35f);
                    g.setColour (c1.withAlpha (0.72f * fade));
                    g.drawLine (origin.x, origin.y, tip.x, tip.y, 1.05f);
                    y2ktoy::drawModernReticle (g, bead.x, bead.y, 5.2f, c2, fade);
                    break;
                }
                case y2ktoy::ToySkin::glass:
                {
                    const float rWave = juce::jmin (maxR, clickR * 0.35f + age * maxR * 0.65f);
                    y2ktoy::drawGlassCausticRing (g, clickPt.x, clickPt.y - age * 14.0f,
                                                  10.0f + age * 28.0f, 7.0f + age * 19.0f, beamTh * 0.5f, c1, fade);
                    y2ktoy::drawGlassPrismEdge (g, origin, polarPt (beamTh, rWave), c1, c2, fade * 0.82f, 1.45f);
                    y2ktoy::drawGlassBuoyantBubble (g, bead.x, bead.y - age * 10.0f, 5.0f, c2, fade);
                    break;
                }
                case y2ktoy::ToySkin::neon:
                {
                    // Synthwave bent neon polar arc + smooth laser sweep tube + holo target lock
                    arcScratch.clear();
                    const float a0 = juce::jlimit (0.08f, kPi - 0.08f, beamTh - 0.52f);
                    const float a1 = juce::jlimit (0.08f, kPi - 0.08f, beamTh + 0.52f);
                    arcScratch.addCentredArc (origin.x, origin.y, clickR, clickR, 0.0f,
                                              kHalfPi - a1, kHalfPi - a0, true);
                    y2ktoy::drawNeonTubePath (g, arcScratch, c2, c1, fade * 0.86f, 0.88f);
                    y2ktoy::drawNeonGlassTube (g, origin, tip, c1, c2, fade * 0.94f, 0.92f);
                    y2ktoy::drawNeonHoloBrackets (g, { bead.x - 9.5f, bead.y - 9.5f, 19.0f, 19.0f },
                                                  5.5f, c1, c2, fade * 0.85f);
                    y2ktoy::drawNeonCoreGlow (g, bead.x, bead.y, 3.8f, c1, fade);
                    break;
                }
                case y2ktoy::ToySkin::crt:
                {
                    const float trailLag = (angVel >= 0.0f) ? -0.26f : 0.26f;
                    const auto trailTip = polarPt (juce::jlimit (0.04f, kPi - 0.04f, beamTh + trailLag), maxR * 0.96f);
                    const float pFade = y2ktoy::crtPhosphorDecay (age, 0.62f) * fade;
                    y2ktoy::drawCrtPhosphorSweep (g, origin, tip, trailTip, c1, juce::jmax (0.28f, pFade));
                    y2ktoy::drawCrtGraticule (g, clickPt.x, clickPt.y, 8.5f, c2, fade * 0.86f, 3);
                    break;
                }
            }

            for (int i = 0; i < sparkCount; ++i)
                drawFixedSpark (g, sparks[(size_t) i], skin, c1, c2, fade);
        }

        juce::Rectangle<float> getBounds() const override
        {
            return canvas.toFloat();
        }
    };

    // ==========================================================
    // 2) StereoMap —— L/C/R Horizontal-MidY Stereo Balance Probe &
    //                 Live 96-Bin Curve Wave Runners × 6 Skins
    //    PAN mode (!monoMode):
    //      X = Frequency (left 20 Hz -> right 20 kHz)
    //      Y = Stereo Pan (Top = L / leftCol, Horizontal midY = C, Bottom = R / rightCol)
    //    MONO mode (monoMode):
    //      X = Frequency, Y = Phase-Retention (Top ceilY = 100% MONO -> Bottom = Cancellation)
    // ==========================================================
    struct StereoMapToyActor final : public ToyActor
    {
        static constexpr int kBins = 96;

        juce::Rectangle<int>     plot;
        juce::Rectangle<float>   pf;
        juce::AffineTransform    plotTransform;
        juce::Point<float>       clickPt;
        bool                     monoMode = false;
        std::array<float, kBins> curveY {};
        juce::Colour             leftCol;
        juce::Colour             rightCol;
        juce::String             freqPanTag;
        std::function<bool()>    isSlowMo;
        float                    slowFade   = 1.0f;
        y2ktoy::ToySkin          skin       = y2ktoy::ToySkin::pinkXP;
        float                    simT       = 0.0f;
        float                    clickX     = 0.0f;
        float                    midY       = 0.0f;
        float                    liveY      = 0.0f;
        float                    pluckDelta = 0.0f;
        float                    runnerXL   = 0.0f;
        float                    runnerXR   = 0.0f;
        float                    waveSpeed  = 210.0f;
        uint32_t                 rngState   = 0x7711C309u;
        std::array<FixedSpark, 8> sparks {};
        int                      sparkCount = 0;
        juce::Path               pathScratchA;
        juce::Path               pathScratchB;

        StereoMapToyActor (juce::Point<float> cp,
                           juce::Rectangle<int> pr,
                           bool mono,
                           const std::vector<float>& srcCurveY,
                           juce::Colour colL,
                           juce::Colour colR,
                           const juce::String& tagText,
                           std::function<bool()> slow,
                           juce::AffineTransform transform)
            : plot (pr),
              pf (pr.toFloat()),
              plotTransform (transform),
              clickPt (cp),
              monoMode (mono),
              leftCol (colL),
              rightCol (colR),
              freqPanTag (tagText),
              isSlowMo (std::move (slow)),
              skin (y2ktoy::resolveToySkin()),
              rngState (y2ktoy::seedRng (cp.x, cp.y, mono ? 0x4D4F4E4Fu : 0x50414E30u))
        {
            ttl = 1.40f;
            if (pr.getWidth() < 14 || pr.getHeight() < 14)
            {
                alive = false;
                return;
            }
            pathScratchA.preallocateSpace (128);
            pathScratchB.preallocateSpace (128);

            midY = pf.getCentreY();
            const float defaultY = mono ? (pf.getY() + 3.0f) : midY;
            const int srcN = (int) srcCurveY.size();
            for (int i = 0; i < kBins; ++i)
            {
                float y = defaultY;
                if (srcN > 1)
                {
                    const float f  = ((float) i / (float) (kBins - 1)) * (float) (srcN - 1);
                    const int   i0 = juce::jlimit (0, srcN - 1, (int) f);
                    const int   i1 = juce::jmin (srcN - 1, i0 + 1);
                    const float a  = y2ktoy::clampFinite (srcCurveY[(size_t) i0], pf.getY() + 1.0f, pf.getBottom() - 1.0f, defaultY);
                    const float b  = y2ktoy::clampFinite (srcCurveY[(size_t) i1], pf.getY() + 1.0f, pf.getBottom() - 1.0f, defaultY);
                    y = a + (b - a) * (f - (float) i0);
                }
                else if (srcN == 1)
                {
                    y = y2ktoy::clampFinite (srcCurveY[0], pf.getY() + 1.0f, pf.getBottom() - 1.0f, defaultY);
                }
                curveY[(size_t) i] = y;
            }

            clickX   = y2ktoy::clampFinite (cp.x, pf.getX() + 4.0f, pf.getRight() - 4.0f, pf.getCentreX());
            runnerXL = clickX;
            runnerXR = clickX;
            waveSpeed = juce::jlimit (145.0f, 380.0f, pf.getWidth() * 0.88f);

            liveY = sampleCurveY (clickX);
            const float clampedClickY = y2ktoy::clampFinite (cp.y, pf.getY() + 3.0f, pf.getBottom() - 3.0f, midY);
            pluckDelta = clampedClickY - liveY;
            const float minDeflect = juce::jmax (14.0f, pf.getHeight() * 0.17f);
            if (std::abs (pluckDelta) < minDeflect)
            {
                if (! monoMode)
                    pluckDelta = ((clampedClickY <= midY) ? -1.0f : 1.0f) * minDeflect;
                else
                    pluckDelta = minDeflect;
            }

            for (int i = 0; i < 6; ++i)
            {
                auto& sp = sparks[(size_t) sparkCount++];
                sp.x = clickX;
                sp.y = clampedClickY;
                const float a = (float) i * (kTwoPi / 6.0f) + 0.25f;
                const float spd = 30.0f + y2ktoy::nextRngFloat01 (rngState) * 52.0f;
                sp.vx = std::cos (a) * spd;
                sp.vy = std::sin (a) * spd;
                sp.maxLife = 0.36f + y2ktoy::nextRngFloat01 (rngState) * 0.24f;
                sp.phase = (float) i * 1.1f;
                sp.alt = (sp.vy > 0.0f);
            }
        }

        float sampleCurveY (float x) const noexcept
        {
            const float u = juce::jlimit (0.0f, 1.0f, (x - pf.getX()) / juce::jmax (1.0f, pf.getWidth()));
            const float f = u * (float) (kBins - 1);
            const int i0  = juce::jlimit (0, kBins - 1, (int) f);
            const int i1  = juce::jmin (kBins - 1, i0 + 1);
            return curveY[(size_t) i0] + (curveY[(size_t) i1] - curveY[(size_t) i0]) * (f - (float) i0);
        }

        juce::Colour stereoColourForY (float y) const noexcept
        {
            if (! monoMode)
            {
                // Top (y < midY) = L (leftCol), Center (midY) = vivid blend, Bottom (y > midY) = R (rightCol)
                const float halfH = juce::jmax (6.0f, pf.getHeight() * 0.5f);
                const float tRight = juce::jlimit (0.0f, 1.0f, 0.5f + ((y - midY) / (halfH * 0.55f)) * 0.5f);
                return leftCol.interpolatedWith (rightCol, tRight);
            }
            // MONO mode: Top (pf.getY()) = 100% MONO safe (leftCol) -> Bottom = heavy cancellation (rightCol)
            const float sev = juce::jlimit (0.0f, 1.0f, (y - pf.getY()) / juce::jmax (6.0f, pf.getHeight() * 0.85f));
            return leftCol.interpolatedWith (rightCol, sev);
        }

        void buildRunnerSubPath (juce::Path& dst, float xHead, float xTail, int segments) const
        {
            dst.clear();
            const int n = juce::jmax (2, segments);
            for (int i = 0; i <= n; ++i)
            {
                const float u = (float) i / (float) n;
                const float x = xTail + (xHead - xTail) * u;
                const float y = sampleCurveY (x);
                if (i == 0) dst.startNewSubPath (x, y);
                else        dst.lineTo (x, y);
            }
        }

        void step (float dt, ToyDirector&) override
        {
            const bool holding = (isSlowMo != nullptr) && isSlowMo();
            slowFade += ((holding ? 0.24f : 1.0f) - slowFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (holding ? 0.14f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }

            simT += effDt;
            runnerXL = juce::jmax (pf.getX() + 2.0f, clickX - waveSpeed * simT);
            runnerXR = juce::jmin (pf.getRight() - 2.0f, clickX + waveSpeed * simT);

            for (int i = 0; i < sparkCount; ++i)
                stepFixedSpark (sparks[(size_t) i], skin, effDt);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = (1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.70f) / (ttl * 0.30f))) * slowFade;
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            if (! plotTransform.isIdentity())
                g.addTransform (plotTransform);
            g.reduceClipRegion (plot);

            const float omega = (skin == y2ktoy::ToySkin::chrome) ? 21.5f
                              : (skin == y2ktoy::ToySkin::modern) ? 17.5f
                                                                  : 16.0f;
            const float zeta  = (skin == y2ktoy::ToySkin::modern) ? 0.68f
                              : (skin == y2ktoy::ToySkin::chrome) ? 0.26f
                                                                  : 0.36f;
            const float osc   = y2ktoy::dampedSpringDisplacement (simT, omega, zeta);

            // Anchor Y: horizontal C center axis in PAN mode; top 100% MONO ceiling in MONO mode
            const float anchorY = monoMode ? (pf.getY() + 2.0f) : midY;
            const float curY    = juce::jlimit (pf.getY() + 3.0f, pf.getBottom() - 3.0f, liveY + pluckDelta * osc);
            const float mirrorY = monoMode
                                      ? liveY
                                      : juce::jlimit (pf.getY() + 3.0f, pf.getBottom() - 3.0f, 2.0f * midY - curY);

            const float yRunnerL   = sampleCurveY (runnerXL);
            const float yRunnerR   = sampleCurveY (runnerXR);
            const float tailSpan   = juce::jmin (64.0f, juce::jmax (14.0f, pf.getWidth() * 0.17f));
            const float xTailL     = juce::jmin (clickX, runnerXL + tailSpan);
            const float xTailR     = juce::jmax (clickX, runnerXR - tailSpan);

            const juce::Colour probeCol  = stereoColourForY (curY);
            const juce::Colour mirrorCol = monoMode ? leftCol : stereoColourForY (mirrorY);
            const juce::Colour colRunL   = stereoColourForY (yRunnerL);
            const juce::Colour colRunR   = stereoColourForY (yRunnerR);
            const juce::Colour axisCol   = monoMode ? leftCol : PinkXP::ink.interpolatedWith (leftCol, 0.35f);

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                {
                    // 1) Crisp 1px horizontal C-axis (PAN) or 100%-MONO ceiling rail
                    y2ktoy::drawPixelBresenhamLine (g, { runnerXL, anchorY }, { runnerXR, anchorY },
                                                    axisCol, fade * 0.46f, 1, 96);

                    // 2) Vertical L <-> R stereo balance pixel ladder at clicked frequency
                    if (! monoMode)
                        y2ktoy::drawPixelBresenhamLine (g, { clickX, anchorY }, { clickX, mirrorY },
                                                        mirrorCol, fade * 0.45f, 2, 48);
                    y2ktoy::drawPixelBresenhamLine (g, { clickX, anchorY }, { clickX, curY },
                                                    probeCol, fade * 0.94f, 2, 64);

                    const float yLo = juce::jmin (anchorY, curY);
                    const float yHi = juce::jmax (anchorY, curY);
                    for (float ry = yLo + 4.0f; ry < yHi - 2.0f; ry += 5.0f)
                        y2ktoy::drawPixelBresenhamLine (g, { clickX - 4.0f, ry }, { clickX + 4.0f, ry },
                                                        probeCol, fade * 0.78f, 1, 12);

                    y2ktoy::drawPixelHudPip (g, clickX, anchorY, axisCol, PinkXP::ink, fade * 0.82f, 2);
                    if (! monoMode)
                        y2ktoy::drawPixelHudPip (g, clickX, mirrorY, mirrorCol, PinkXP::ink, fade * 0.76f, 2);
                    y2ktoy::drawPixelHudPip (g, clickX, curY, probeCol, PinkXP::ink, fade, 3);

                    // 3) Dual 60-240fps 1px arcade pips hugging live curveY(x) left (->20Hz) & right (->20kHz)
                    for (int s = 3; s >= 1; --s)
                    {
                        const float xl = juce::jmin (clickX, runnerXL + (float) s * 7.0f);
                        const float xr = juce::jmax (clickX, runnerXR - (float) s * 7.0f);
                        const float yl = sampleCurveY (xl);
                        const float yr = sampleCurveY (xr);
                        const float sa = fade * (1.0f - 0.22f * (float) s);
                        y2ktoy::drawPixelSpark (g, xl, yl, stereoColourForY (yl), sa, 2, true);
                        y2ktoy::drawPixelSpark (g, xr, yr, stereoColourForY (yr), sa, 2, true);
                    }
                    y2ktoy::drawPixelHudPip (g, runnerXL, yRunnerL, colRunL, PinkXP::ink, fade, 3);
                    y2ktoy::drawPixelHudPip (g, runnerXR, yRunnerR, colRunR, PinkXP::ink, fade, 3);
                    break;
                }

                case y2ktoy::ToySkin::chrome:
                {
                    // CNC machined horizontal C-axis fulcrum + L/R mercury counterweight spheres + curve blades
                    const float beamHalf = juce::jmin (26.0f, pf.getWidth() * 0.14f);
                    y2ktoy::drawChromeBlade (g, { clickX - beamHalf, anchorY }, { clickX + beamHalf, anchorY },
                                             2.0f, axisCol, fade * 0.72f);
                    if (! monoMode)
                        y2ktoy::drawChromeBlade (g, { clickX, anchorY }, { clickX, mirrorY }, 2.2f, mirrorCol, fade * 0.65f);
                    y2ktoy::drawChromeBlade (g, { clickX, anchorY }, { clickX, curY }, 2.8f, probeCol, fade);

                    y2ktoy::drawChromeStarGlint (g, clickX, anchorY, 6.2f, simT * 4.5f, probeCol, fade * 0.88f);
                    if (! monoMode)
                        y2ktoy::drawChromeBallBearing (g, clickX, mirrorY, 3.5f, mirrorCol, fade * 0.82f);
                    y2ktoy::drawChromeBallBearing (g, clickX, curY, 4.5f, probeCol, fade);

                    y2ktoy::drawChromeBlade (g, { xTailL, sampleCurveY (xTailL) }, { runnerXL, yRunnerL }, 2.1f, colRunL, fade * 0.86f);
                    y2ktoy::drawChromeBlade (g, { xTailR, sampleCurveY (xTailR) }, { runnerXR, yRunnerR }, 2.1f, colRunR, fade * 0.86f);
                    y2ktoy::drawChromeBallBearing (g, runnerXL, yRunnerL, 3.9f, colRunL, fade);
                    y2ktoy::drawChromeBallBearing (g, runnerXR, yRunnerR, 3.9f, colRunR, fade);
                    break;
                }

                case y2ktoy::ToySkin::modern:
                {
                    // Studio Vernier vertical L/C/R panner caliper + precision curve spline & reticles
                    g.setColour (axisCol.withAlpha (0.50f * fade));
                    g.drawLine (runnerXL, anchorY, runnerXR, anchorY, 0.95f);

                    const float calMidY  = (anchorY + curY) * 0.5f;
                    const float calHalfH = juce::jmax (4.0f, std::abs (curY - anchorY) * 0.5f);
                    y2ktoy::drawModernVernierCaliper (g, clickX, calMidY, calHalfH, /*horizontal=*/false, probeCol, fade, 6);

                    if (! monoMode)
                    {
                        g.setColour (mirrorCol.withAlpha (0.38f * fade));
                        g.drawLine (clickX, anchorY, clickX, mirrorY, 1.0f);
                        g.fillEllipse (clickX - 2.0f, mirrorY - 2.0f, 4.0f, 4.0f);
                    }
                    y2ktoy::drawModernReticle (g, clickX, curY, 4.6f, probeCol, fade);

                    buildRunnerSubPath (pathScratchA, runnerXL, xTailL, 12);
                    buildRunnerSubPath (pathScratchB, runnerXR, xTailR, 12);
                    g.setColour (colRunL.withAlpha (0.88f * fade));
                    g.strokePath (pathScratchA, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    g.setColour (colRunR.withAlpha (0.88f * fade));
                    g.strokePath (pathScratchB, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                    y2ktoy::drawModernReticle (g, runnerXL, yRunnerL, 3.8f, colRunL, fade);
                    y2ktoy::drawModernReticle (g, runnerXR, yRunnerR, 3.8f, colRunR, fade);
                    break;
                }

                case y2ktoy::ToySkin::glass:
                {
                    // Crystal midY water-plane phase-mirror reflection + caustic ring + L/R droplets
                    y2ktoy::drawGlassPrismEdge (g, { runnerXL, anchorY }, { runnerXR, anchorY },
                                                leftCol, rightCol, fade * 0.68f, 1.15f);
                    y2ktoy::drawGlassCausticRing (g, clickX, anchorY,
                                                  9.0f + simT * 28.0f, 4.0f + simT * 9.0f, 0.0f, probeCol, fade * 0.85f);

                    y2ktoy::drawGlassPrismEdge (g, { clickX, monoMode ? anchorY : mirrorY }, { clickX, curY },
                                                probeCol, mirrorCol, fade * 0.90f, 1.45f);
                    if (! monoMode)
                        y2ktoy::drawGlassBuoyantBubble (g, clickX, mirrorY, 3.8f, mirrorCol, fade * 0.72f);
                    y2ktoy::drawGlassBuoyantBubble (g, clickX, curY, 4.8f, probeCol, fade);

                    y2ktoy::drawGlassPrismEdge (g, { xTailL, sampleCurveY (xTailL) }, { runnerXL, yRunnerL },
                                                colRunL, leftCol, fade * 0.82f, 1.25f);
                    y2ktoy::drawGlassPrismEdge (g, { xTailR, sampleCurveY (xTailR) }, { runnerXR, yRunnerR },
                                                colRunR, rightCol, fade * 0.82f, 1.25f);
                    y2ktoy::drawGlassBuoyantBubble (g, runnerXL, yRunnerL, 4.0f, colRunL, fade);
                    y2ktoy::drawGlassBuoyantBubble (g, runnerXR, yRunnerR, 4.0f, colRunR, fade);
                    break;
                }

                case y2ktoy::ToySkin::neon:
                {
                    // Synthwave glowing midY stereo horizon + dual bent neon glass tubes hugging curveY(x)
                    // + vertical L/R balance tube + Cyberpunk holo-brackets & vertical laser chevrons
                    y2ktoy::drawNeonGlassTube (g, { runnerXL, anchorY }, { runnerXR, anchorY },
                                               leftCol, rightCol, fade * 0.62f, 0.72f);

                    if (! monoMode)
                        y2ktoy::drawNeonGlassTube (g, { clickX, anchorY }, { clickX, mirrorY },
                                                   mirrorCol, leftCol, fade * 0.52f, 0.70f);
                    y2ktoy::drawNeonGlassTube (g, { clickX, anchorY }, { clickX, curY },
                                               probeCol, rightCol, fade * 0.95f, 0.92f);

                    y2ktoy::drawNeonHoloBrackets (g, { clickX - 10.0f, curY - 8.0f, 20.0f, 16.0f },
                                                  5.0f, probeCol, mirrorCol, fade * 0.88f);
                    y2ktoy::drawNeonChevronPair (g, clickX, anchorY,
                                                 juce::jmax (6.0f, std::abs (curY - anchorY) * 0.55f),
                                                 kHalfPi, leftCol, rightCol, fade * 0.76f);

                    buildRunnerSubPath (pathScratchA, runnerXL, xTailL, 12);
                    buildRunnerSubPath (pathScratchB, runnerXR, xTailR, 12);
                    y2ktoy::drawNeonTubePath (g, pathScratchA, colRunL, leftCol, fade * 0.92f, 0.88f);
                    y2ktoy::drawNeonTubePath (g, pathScratchB, colRunR, rightCol, fade * 0.92f, 0.88f);

                    y2ktoy::drawNeonCoreGlow (g, clickX, curY, 3.6f, probeCol, fade);
                    y2ktoy::drawNeonCoreGlow (g, runnerXL, yRunnerL, 3.3f, colRunL, fade);
                    y2ktoy::drawNeonCoreGlow (g, runnerXR, yRunnerR, 3.3f, colRunR, fade);
                    break;
                }

                case y2ktoy::ToySkin::crt:
                {
                    // Tektronix midY center-pan graticule + P31 2px scanline deflection columns between anchorY & curveY(x)
                    g.setColour (axisCol.withAlpha (0.62f * fade));
                    g.drawLine (runnerXL, std::round (anchorY) + 0.5f, runnerXR, std::round (anchorY) + 0.5f, 1.0f);

                    const float pTop = juce::jmin (anchorY, curY);
                    const float pH   = juce::jmax (3.0f, std::abs (curY - anchorY));
                    y2ktoy::drawCrtScanlineBar (g, { clickX - 3.0f, pTop, 6.0f, pH }, probeCol, fade * 0.76f, 2);

                    for (int c = 0; c < 5; ++c)
                    {
                        const float u = (float) c / 4.0f;
                        const float xl = runnerXL + (xTailL - runnerXL) * u;
                        const float xr = runnerXR - (runnerXR - xTailR) * u;
                        const float yl = sampleCurveY (xl);
                        const float yr = sampleCurveY (xr);
                        const float ca = fade * (0.62f - 0.10f * (float) c);
                        y2ktoy::drawCrtScanlineBar (g, { xl - 1.5f, juce::jmin (anchorY, yl), 3.0f, juce::jmax (2.0f, std::abs (yl - anchorY)) },
                                                    stereoColourForY (yl), ca, 2);
                        y2ktoy::drawCrtScanlineBar (g, { xr - 1.5f, juce::jmin (anchorY, yr), 3.0f, juce::jmax (2.0f, std::abs (yr - anchorY)) },
                                                    stereoColourForY (yr), ca, 2);
                    }

                    if (! monoMode)
                        y2ktoy::drawCrtGraticule (g, clickX, mirrorY, 5.0f, mirrorCol, fade * 0.68f, 2);
                    y2ktoy::drawCrtGraticule (g, clickX, curY, 7.5f, probeCol, fade, 3);
                    y2ktoy::drawCrtGraticule (g, runnerXL, yRunnerL, 5.5f, colRunL, fade * 0.90f, 2);
                    y2ktoy::drawCrtGraticule (g, runnerXR, yRunnerR, 5.5f, colRunR, fade * 0.90f, 2);
                    break;
                }
            }

            // Compact, non-obstructive frequency + L/C/R pan (or % MONO) readout tag
            const auto screenPlot = getBounds().toNearestInt();
            if (freqPanTag.isNotEmpty() && screenPlot.getWidth() > 96 && screenPlot.getHeight() > 38)
            {
                juce::Graphics::ScopedSaveState upright (g);
                if (! plotTransform.isIdentity())
                    g.addTransform (plotTransform.inverted());
                const auto probe = juce::Point<float> (clickX, curY).transformedBy (plotTransform);
                const bool alignRight = probe.x > screenPlot.getCentreX();
                const int kTagW = juce::jmin (104, screenPlot.getWidth() - 8);
                constexpr int kTagH = 14;
                const int tx = juce::jlimit (screenPlot.getX() + 4, screenPlot.getRight() - kTagW - 4,
                                             juce::roundToInt (probe.x) + (alignRight ? -(kTagW + 8) : 10));
                const int rawTy = juce::roundToInt (probe.y) + (probe.y <= screenPlot.getCentreY() ? -kTagH - 6 : 6);
                const int ty = juce::jlimit (screenPlot.getY() + 3, screenPlot.getBottom() - kTagH - 3, rawTy);
                const juce::Rectangle<int> tagRc (tx, ty, kTagW, kTagH);
                const auto just = alignRight ? juce::Justification::centredRight : juce::Justification::centredLeft;
                const auto textCol = probeCol.interpolatedWith (PinkXP::readableInkOn (PinkXP::content), 0.32f)
                                         .withAlpha (0.94f * fade);
                y2ktoy::drawInstrumentTag (g, skin, freqPanTag, tagRc, just, textCol, fade);
            }

            for (int i = 0; i < sparkCount; ++i)
                drawFixedSpark (g, sparks[(size_t) i], skin, leftCol, rightCol, fade);
        }

        juce::Rectangle<float> getBounds() const override { return pf.transformedBy (plotTransform); }
    };

    // ==========================================================
    // 3) Phase Gonio —— M/S Diamond Bouncing Orbiter × 6 Skins
    // ==========================================================
    struct PhaseGonioOrbiterActor final : public ToyActor
    {
        static constexpr int kTrail = 14;

        juce::Rectangle<int> gonio;
        juce::Point<float>   center;
        float                rx = 32.0f, ry = 32.0f;
        juce::Point<float>   pos, vel;
        y2ktoy::ToySkin      skin     = y2ktoy::ToySkin::pinkXP;
        uint32_t             rngState = 0x9012AB34u;
        std::array<juce::Point<float>, kTrail> trail {};
        int                  trailCount = 0;
        std::array<FixedSpark, 8> sparks {};
        int                  sparkCount = 0;

        PhaseGonioOrbiterActor (juce::Point<float> cp, juce::Rectangle<int> area)
            : gonio (area),
              center (area.toFloat().getCentre()),
              rx (juce::jmax (12.0f, area.getWidth() * 0.46f)),
              ry (juce::jmax (12.0f, area.getHeight() * 0.46f)),
              pos (cp),
              skin (y2ktoy::resolveToySkin()),
              rngState (y2ktoy::seedRng (cp.x, cp.y, 0x474F4E49u))
        {
            ttl = 1.45f;
            if (area.getWidth() < 16 || area.getHeight() < 16)
            {
                alive = false;
                return;
            }
            float dx = cp.x - center.x;
            float dy = cp.y - center.y;
            const float l1 = std::abs (dx) / rx + std::abs (dy) / ry;
            if (l1 > 0.90f && l1 > 1.0e-4f)
            {
                const float s = 0.90f / l1;
                dx *= s;
                dy *= s;
            }
            pos = { center.x + dx, center.y + dy };
            const float spd = (skin == y2ktoy::ToySkin::chrome) ? 215.0f
                            : (skin == y2ktoy::ToySkin::neon)   ? 260.0f
                                                                : 180.0f;
            const float ang = 0.62f + y2ktoy::nextRngFloat01 (rngState) * 1.9f;
            vel = { std::cos (ang) * spd, std::sin (ang) * spd };
            trail.fill (pos);
            trailCount = 1;
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }

            if (skin == y2ktoy::ToySkin::modern)
            {
                const float env = std::exp (-1.35f * age);
                pos.x = center.x + std::sin (age * 9.5f + 0.5f) * rx * 0.62f * env;
                pos.y = center.y + std::cos (age * 14.2f) * ry * 0.34f * env;
            }
            else if (skin == y2ktoy::ToySkin::glass)
            {
                y2ktoy::stepBuoyantBubble (pos.x, pos.y, vel.x, vel.y, 0.8f, age, dt, -95.0f, 34.0f);
            }
            else
            {
                pos += vel * dt;
            }

            float dx = pos.x - center.x;
            float dy = pos.y - center.y;
            const float l1 = std::abs (dx) / rx + std::abs (dy) / ry;
            if (l1 > 0.95f)
            {
                float nx = (dx >= 0.0f ? 1.0f : -1.0f) / rx;
                float ny = (dy >= 0.0f ? 1.0f : -1.0f) / ry;
                const float nLen = std::hypot (nx, ny);
                if (nLen > 1.0e-5f) { nx /= nLen; ny /= nLen; }
                const float dot = vel.x * nx + vel.y * ny;
                if (dot > 0.0f)
                {
                    vel.x -= 2.0f * dot * nx;
                    vel.y -= 2.0f * dot * ny;
                }
                const float s = 0.94f / juce::jmax (0.95f, l1);
                pos = { center.x + dx * s, center.y + dy * s };

                for (int k = 0; k < 2; ++k)
                {
                    auto& sp = sparks[(size_t) (sparkCount % 8)];
                    ++sparkCount;
                    sp.x = pos.x;
                    sp.y = pos.y;
                    sp.vx = -nx * (35.0f + 35.0f * (float) k) + ny * ((k == 0) ? 26.0f : -26.0f);
                    sp.vy = -ny * (35.0f + 35.0f * (float) k) - nx * ((k == 0) ? 26.0f : -26.0f);
                    sp.life = 0.0f;
                    sp.maxLife = 0.28f;
                    sp.alt = ((sparkCount & 1) != 0);
                }
            }

            for (int i = kTrail - 1; i > 0; --i)
                trail[(size_t) i] = trail[(size_t) i - 1];
            trail[0] = pos;
            trailCount = juce::jmin (kTrail, trailCount + 1);

            const int nSp = juce::jmin (8, sparkCount);
            for (int i = 0; i < nSp; ++i)
                stepFixedSpark (sparks[(size_t) i], skin, dt);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.72f) / (ttl * 0.28f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (gonio);

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;

            if (skin == y2ktoy::ToySkin::neon)
            {
                // Aerodynamic Tron lightcycle ribbon bouncing inside the M/S diamond arena
                y2ktoy::drawNeonLightRibbon (g, trail.data(), trailCount, c1, c2, fade, 4.4f);
                y2ktoy::drawNeonHoloBrackets (g, { pos.x - 8.5f, pos.y - 8.5f, 17.0f, 17.0f },
                                              4.8f, c1, c2, fade * 0.80f);
            }
            else
            {
                for (int i = 0; i + 1 < trailCount; ++i)
                {
                    const float tf = fade * (1.0f - (float) i / (float) kTrail);
                    y2ktoy::drawSkinSegment (g, skin, trail[(size_t) i + 1], trail[(size_t) i],
                                             (i & 1) ? c2 : c1, c2, tf * 0.75f, rngState ^ (uint32_t) i);
                }
                y2ktoy::drawSkinNode (g, skin, pos.x, pos.y, 4.2f, c1, fade, age * 4.5f);
            }

            const int nSp = juce::jmin (8, sparkCount);
            for (int i = 0; i < nSp; ++i)
                drawFixedSpark (g, sparks[(size_t) i], skin, c1, c2, fade);
        }

        juce::Rectangle<float> getBounds() const override { return gonio.toFloat(); }
    };

    // ==========================================================
    // 4) Phase WIDTH / BAL Track —— Horizontal Rail Orb × 6 Skins
    // ==========================================================
    struct TrackOrbActor final : public ToyActor
    {
        static constexpr int kTrail = 10;

        juce::Rectangle<float> track;
        float                  x = 0.0f, vx = 0.0f, clickX = 0.0f;
        bool                   useAcc2 = false;
        y2ktoy::ToySkin        skin    = y2ktoy::ToySkin::pinkXP;
        std::array<float, kTrail> trailX {};

        TrackOrbActor (juce::Rectangle<float> tr, juce::Point<float> cp, bool acc2)
            : track (tr),
              useAcc2 (acc2),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.25f;
            if (tr.getWidth() < 10.0f || tr.getHeight() < 4.0f)
            {
                alive = false;
                return;
            }
            clickX = juce::jlimit (tr.getX() + 3.0f, tr.getRight() - 3.0f, cp.x);
            x = clickX;
            vx = ((clickX >= tr.getCentreX()) ? -1.0f : 1.0f)
                 * juce::jlimit (120.0f, 340.0f, tr.getWidth() * 1.45f);
            trailX.fill (x);
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }

            if (skin == y2ktoy::ToySkin::modern)
            {
                const float disp = y2ktoy::dampedSpringDisplacement (age, 17.0f, 0.62f);
                x = track.getCentreX() + (clickX - track.getCentreX()) * disp;
            }
            else
            {
                x += vx * dt;
                const float lo = track.getX() + 3.0f;
                const float hi = track.getRight() - 3.0f;
                if (x < lo) { x = lo; vx =  std::abs (vx) * 0.86f; }
                if (x > hi) { x = hi; vx = -std::abs (vx) * 0.86f; }
                vx *= std::exp (-1.35f * dt);
            }

            for (int i = kTrail - 1; i > 0; --i)
                trailX[(size_t) i] = trailX[(size_t) i - 1];
            trailX[0] = x;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.70f) / (ttl * 0.30f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (track.getSmallestIntegerContainer().expanded (2));

            const juce::Colour c1 = useAcc2 ? PinkXP::accent2 : PinkXP::sel;
            const juce::Colour c2 = useAcc2 ? PinkXP::sel : PinkXP::accent2;
            const float cy = track.getCentreY();
            const float r  = juce::jlimit (2.2f, 5.5f, track.getHeight() * 0.42f);

            if (skin == y2ktoy::ToySkin::neon)
            {
                std::array<juce::Point<float>, kTrail> pts {};
                for (int i = 0; i < kTrail; ++i)
                    pts[(size_t) i] = { trailX[(size_t) i], cy };
                y2ktoy::drawNeonLightRibbon (g, pts.data(), kTrail, c1, c2, fade, juce::jmax (2.5f, r * 0.85f));
                y2ktoy::drawNeonChevronPair (g, x, cy, juce::jmax (6.0f, r * 2.2f), 0.0f, c1, c2, fade * 0.80f);
            }
            else
            {
                y2ktoy::drawSkinSegment (g, skin, { trailX[kTrail - 1], cy }, { x, cy }, c1, c2, fade * 0.82f, 0x72A1u);
                y2ktoy::drawSkinNode (g, skin, x, cy, r, c1, fade, age * 5.0f);
            }
        }

        juce::Rectangle<float> getBounds() const override { return track.expanded (4.0f); }
    };

    // ==========================================================
    // 5) Shared Analog Needle Pluck (Phase Corr & VuMeter Needle) × 6 Skins
    //    Angle convention: theta in [0..pi], tip = (pivot.x - cos(th)*r, pivot.y - sin(th)*r)
    // ==========================================================
    struct GhostNeedleActor final : public ToyActor
    {
        static constexpr int kTrailLen = 8;

        juce::Point<float> pivot;
        float              radius     = 20.0f;
        float              restTheta  = kHalfPi;
        float              startTheta = kHalfPi;
        float              theta      = kHalfPi;
        float              angVel     = 0.0f;
        y2ktoy::ToySkin    skin       = y2ktoy::ToySkin::pinkXP;
        std::array<float, kTrailLen> trail {};
        int                trailCount = 1;
        juce::Path         arcScratch;

        GhostNeedleActor (juce::Point<float> p, float r, float restTh, float startTh)
            : pivot (p),
              radius (juce::jmax (6.0f, r)),
              restTheta (y2ktoy::clampFinite (restTh, 0.04f, kPi - 0.04f, kHalfPi)),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.35f;
            arcScratch.preallocateSpace (48);

            if (startTh >= 0.0f && std::isfinite (startTh))
                startTheta = juce::jlimit (0.04f, kPi - 0.04f, startTh);
            else
                startTheta = juce::jlimit (0.04f, kPi - 0.04f, restTheta + (restTheta > kHalfPi ? -0.35f : 0.35f));

            if (std::abs (startTheta - restTheta) < 0.16f)
                startTheta = juce::jlimit (0.04f, kPi - 0.04f, restTheta + (restTheta > kHalfPi ? -0.28f : 0.28f));

            theta = startTheta;
            trail.fill (theta);
        }

        juce::Point<float> tipAt (float th, float r) const noexcept
        {
            return { pivot.x - std::cos (th) * r, pivot.y - std::sin (th) * r };
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }

            if (skin == y2ktoy::ToySkin::chrome)
            {
                const float force = (restTheta - theta) * 185.0f - angVel * 6.8f;
                angVel += force * dt;
                theta  += angVel * dt;
            }
            else if (skin == y2ktoy::ToySkin::modern)
            {
                theta = restTheta + (startTheta - restTheta) * y2ktoy::dampedSpringDisplacement (age, 19.0f, 0.72f);
            }
            else
            {
                // Full 60-240fps smooth continuous harmonic decay (including pinkXP!)
                theta = restTheta + (startTheta - restTheta) * std::exp (-4.4f * age) * std::cos (16.0f * age);
            }
            theta = juce::jlimit (0.02f, kPi - 0.02f, theta);

            for (int i = kTrailLen - 1; i > 0; --i)
                trail[(size_t) i] = trail[(size_t) i - 1];
            trail[0] = theta;
            trailCount = juce::jmin (kTrailLen, trailCount + 1);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - (ttl - 0.35f)) / 0.35f);
            if (fade <= 0.01f)
                return;

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const auto mainTip = tipAt (theta, radius);

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                {
                    for (int i = trailCount - 1; i >= 1; i -= 2)
                        y2ktoy::drawPixelBresenhamLine (g, pivot, tipAt (trail[(size_t) i], radius * 0.94f),
                                                        c2, fade * 0.30f, 2, 72);
                    y2ktoy::drawPixelBresenhamLine (g, pivot, mainTip, c1, fade * 0.95f, 2, 88);
                    y2ktoy::drawPixelHudPip (g, mainTip.x, mainTip.y, c2, PinkXP::ink, fade, 2);
                    break;
                }
                case y2ktoy::ToySkin::chrome:
                {
                    y2ktoy::drawChromeBlade (g, pivot, mainTip, 2.8f, c1, fade);
                    y2ktoy::drawChromeBallBearing (g, pivot.x, pivot.y, 3.6f, c2, fade * 0.90f);
                    y2ktoy::drawChromeStarGlint (g, mainTip.x, mainTip.y, 6.2f, age * 5.0f, c1, fade * 0.88f);
                    break;
                }
                case y2ktoy::ToySkin::modern:
                {
                    const float a0 = kHalfPi - (kPi - juce::jmax (theta, restTheta));
                    const float a1 = kHalfPi - (kPi - juce::jmin (theta, restTheta));
                    y2ktoy::drawModernDampedArc (g, pivot.x, pivot.y, radius * 0.88f, a0, a1, c2, fade * 0.80f, 1.3f);
                    g.setColour (c1.withAlpha (0.94f * fade));
                    g.drawLine (pivot.x, pivot.y, mainTip.x, mainTip.y, 1.25f);
                    y2ktoy::drawModernReticle (g, mainTip.x, mainTip.y, 3.8f, c1, fade);
                    break;
                }
                case y2ktoy::ToySkin::glass:
                {
                    y2ktoy::drawGlassPrismEdge (g, pivot, mainTip, c1, c2, fade, 1.4f);
                    for (int i = 1; i < trailCount; i += 2)
                    {
                        const auto bp = tipAt (trail[(size_t) i], radius * (0.55f + 0.10f * (float) i) - age * 6.0f);
                        y2ktoy::drawGlassBuoyantBubble (g, bp.x, bp.y - age * 10.0f, 2.4f + 0.4f * (float) i, c2, fade * 0.65f);
                    }
                    break;
                }
                case y2ktoy::ToySkin::neon:
                {
                    // Architectural bent neon glass dial arc + smooth neon needle tube + diamond tip
                    const float a0 = kHalfPi - (kPi - juce::jmax (theta, restTheta));
                    const float a1 = kHalfPi - (kPi - juce::jmin (theta, restTheta));
                    if (std::abs (a1 - a0) > 0.03f)
                    {
                        arcScratch.clear();
                        arcScratch.addCentredArc (pivot.x, pivot.y, radius * 0.86f, radius * 0.86f, 0.0f, a0, a1, true);
                        y2ktoy::drawNeonTubePath (g, arcScratch, c2, c1, fade * 0.78f, 0.80f);
                    }
                    for (int i = trailCount - 1; i >= 2; i -= 2)
                        y2ktoy::drawNeonGlassTube (g, pivot, tipAt (trail[(size_t) i], radius), c2, c1,
                                                   fade * 0.20f * (1.0f - (float) i / (float) kTrailLen), 0.65f);
                    y2ktoy::drawNeonGlassTube (g, pivot, mainTip, c1, c2, fade, 0.94f);
                    y2ktoy::drawNeonCoreGlow (g, mainTip.x, mainTip.y, 3.3f, c1, fade);
                    break;
                }
                case y2ktoy::ToySkin::crt:
                {
                    const auto lagTip = tipAt (trail[(size_t) juce::jmin (trailCount - 1, 5)], radius);
                    y2ktoy::drawCrtPhosphorSweep (g, pivot, mainTip, lagTip, c1, fade);
                    y2ktoy::drawCrtGraticule (g, mainTip.x, mainTip.y, 5.5f, c2, fade * 0.80f, 2);
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            y2ktoy::SkinBoundsAccum b;
            b.includePoint (pivot.x, pivot.y, 8.0f);
            b.includePoint (pivot.x - radius, pivot.y - radius, 12.0f);
            b.includePoint (pivot.x + radius, pivot.y, 12.0f);
            return { b.minX, b.minY, b.maxX - b.minX, b.maxY - b.minY };
        }
    };
} // namespace

std::unique_ptr<ToyActor> makeStereoRadarSweepActor (juce::Point<float> clickPos,
                                                     juce::Rectangle<int> canvas,
                                                     juce::Point<float> origin,
                                                     float radarRadius)
{
    return std::make_unique<StereoRadarSweepActor> (clickPos, canvas, origin, radarRadius);
}

std::unique_ptr<ToyActor> makeStereoMapToyActor (juce::Point<float> clickPos,
                                                 juce::Rectangle<int> plot,
                                                 bool isMonoMode,
                                                 const std::vector<float>& curveY,
                                                 juce::Colour leftOrPrimaryCol,
                                                 juce::Colour rightOrDangerCol,
                                                 const juce::String& freqPanTag,
                                                 std::function<bool()> isSlowMo,
                                                 juce::AffineTransform plotTransform)
{
    return std::make_unique<StereoMapToyActor> (clickPos, plot, isMonoMode, curveY,
                                                leftOrPrimaryCol, rightOrDangerCol,
                                                freqPanTag, std::move (isSlowMo), plotTransform);
}

std::unique_ptr<ToyActor> makeStereoMapBeamActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> plot,
                                                  bool isMonoMode,
                                                  std::function<bool()> isSlowMo)
{
    return makeStereoMapToyActor (clickPos, plot, isMonoMode, {},
                                  PinkXP::sel, PinkXP::accent2, {},
                                  std::move (isSlowMo));
}

std::unique_ptr<ToyActor> makePhaseGonioOrbiterActor (juce::Point<float> clickPos,
                                                      juce::Rectangle<int> gonioArea)
{
    return std::make_unique<PhaseGonioOrbiterActor> (clickPos, gonioArea);
}

std::unique_ptr<ToyActor> makeTrackOrbActor (juce::Rectangle<float> track,
                                             juce::Point<float> clickPos,
                                             bool useAccent2)
{
    return std::make_unique<TrackOrbActor> (track, clickPos, useAccent2);
}

std::unique_ptr<ToyActor> makeGhostNeedleActor (juce::Point<float> pivot,
                                                float radius,
                                                float restThetaRad,
                                                float startThetaRad)
{
    return std::make_unique<GhostNeedleActor> (pivot, radius, restThetaRad, startThetaRad);
}
