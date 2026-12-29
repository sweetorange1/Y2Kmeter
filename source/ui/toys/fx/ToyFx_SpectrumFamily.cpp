#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_SpectrumFamily.cpp —— Spectrum, Spectrogram & Spectrogram3D × 6 Skins
//
//   1) Spectrum (makeSpectrumPluckActor):
//      Full-60/240fps smooth physics across all 6 skins (1px crisp pixel craft
//      on pinkXP; bent neon glass harmonic arches + Tron light ribbons on neon).
//   2) Spectrogram (makeSpectrogramBuoyActor):
//      0.00px cumulative-slip closed-loop waterfall odometer lock via
//      liveDisplacementPxQuery, with all wake light dots stored in waterfall-local
//      relative coordinates (relOffset) so every dot locks onto the moving
//      spectrogram pixels at exact 1.000x waterfall speed across all 6 skins!
//   3) Spectrogram3D (makeSpec3DPulseActor):
//      Foreshortened 3D perspective depth corridor (Outrun Synthwave receding
//      laser grid & neon glass portals on neon; 60/240fps 1px voxels on pinkXP).
// ==========================================================

namespace
{
    using y2ktoy::ToySkin;
    using y2ktoy::SkinBoundsAccum;

    struct SpecParticle
    {
        float x = 0.0f, y = 0.0f;
        float vx = 0.0f, vy = 0.0f;
        float life = 0.0f, maxLife = 0.5f;
        bool  alt = false;
    };

    // ------------------------------------------------------
    // 1) Spectrum × 6 Skins
    // ------------------------------------------------------
    struct SpectrumPluckActor final : public ToyActor
    {
        static constexpr int kBins         = 96;
        static constexpr int kTrailLen     = 14;
        static constexpr int kMaxHarmonics = 3;
        static constexpr int kMaxSparks    = 12;

        struct Surfer
        {
            float x = 0.0f, y = 0.0f, vx = 0.0f;
            bool  finished = false;
            bool  alt = false;
            std::array<juce::Point<float>, kTrailLen> trail {};
            int   trailCount = 0;
        };

        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0x5EC70001u;
        juce::Rectangle<int>   canvas;
        juce::Rectangle<float> inner;
        float                  pluckX = 0.0f;
        juce::AffineTransform  plotTransform;
        float                  pluckCurveY = 0.0f;
        std::array<float, kBins> curveY {};
        std::array<juce::Point<float>, kMaxHarmonics> harmonics {};
        int                    harmonicCount = 0;
        std::array<Surfer, 2>  surfers {};
        std::array<SpecParticle, kMaxSparks> sparks {};
        int                    sparkCount = 0;
        std::function<bool()>  isSlowMo;
        float                  slowFade = 1.0f;

        SpectrumPluckActor (juce::Point<float> clickPos,
                            juce::Rectangle<int> canvasBounds,
                            const std::vector<float>& profileY,
                            const std::vector<juce::Point<float>>& harmPts,
                            std::function<bool()> slowMoQuery)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x5EC71234u ^ (uint32_t) skin)),
              canvas (canvasBounds),
              inner (canvasBounds.reduced (3).toFloat()),
              isSlowMo (std::move (slowMoQuery))
        {
            ttl = 1.58f;
            if (inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }

            const float fallbackY = inner.getCentreY();
            const int srcN = (int) profileY.size();
            for (int i = 0; i < kBins; ++i)
            {
                float y = fallbackY;
                if (srcN > 1)
                {
                    const float f  = (float) i / (float) (kBins - 1) * (float) (srcN - 1);
                    const int   i0 = juce::jlimit (0, srcN - 1, (int) f);
                    const int   i1 = juce::jmin (srcN - 1, i0 + 1);
                    const float a  = y2ktoy::clampFinite (profileY[(size_t) i0], inner.getY(), inner.getBottom(), fallbackY);
                    const float b  = y2ktoy::clampFinite (profileY[(size_t) i1], inner.getY(), inner.getBottom(), fallbackY);
                    y = a + (b - a) * (f - (float) i0);
                }
                else if (srcN == 1)
                {
                    y = y2ktoy::clampFinite (profileY[0], inner.getY(), inner.getBottom(), fallbackY);
                }
                curveY[(size_t) i] = y;
            }

            pluckX      = y2ktoy::clampFinite (clickPos.x, inner.getX() + 2.0f, inner.getRight() - 2.0f, inner.getCentreX());
            pluckCurveY = sampleCurveY (pluckX);

            harmonicCount = 0;
            for (const auto& hp : harmPts)
            {
                if (harmonicCount >= kMaxHarmonics)
                    break;
                if (hp.x > inner.getX() + 2.0f && hp.x < inner.getRight() - 2.0f)
                {
                    const float hy = y2ktoy::clampFinite (hp.y, inner.getY() + 2.0f, inner.getBottom() - 2.0f, sampleCurveY (hp.x));
                    harmonics[(size_t) harmonicCount++] = { hp.x, hy };
                }
            }

            const float spd = juce::jlimit (145.0f, 440.0f, inner.getWidth() * (skin == ToySkin::neon ? 1.12f : 0.88f));
            for (int i = 0; i < 2; ++i)
            {
                auto& s = surfers[(size_t) i];
                s.x   = pluckX;
                s.y   = pluckCurveY;
                s.vx  = (i == 0 ? -1.0f : 1.0f) * spd;
                s.alt = (i == 1);
                s.trail.fill ({ s.x, s.y });
                s.trailCount = 1;
            }

            const int emitNodes = 1 + harmonicCount;
            for (int n = 0; n < emitNodes && sparkCount < kMaxSparks; ++n)
            {
                const juce::Point<float> np = (n == 0) ? juce::Point<float> (pluckX, pluckCurveY)
                                                       : harmonics[(size_t) (n - 1)];
                for (int k = 0; k < 2 && sparkCount < kMaxSparks; ++k)
                {
                    auto& sp = sparks[(size_t) sparkCount++];
                    sp.x = np.x + y2ktoy::nextRngSigned (rng) * 4.0f;
                    sp.y = np.y;
                    sp.vx = y2ktoy::nextRngSigned (rng) * 34.0f;
                    sp.vy = -48.0f - y2ktoy::nextRngFloat01 (rng) * 56.0f;
                    sp.life = 0.0f;
                    sp.maxLife = 0.68f + y2ktoy::nextRngFloat01 (rng) * 0.35f;
                    sp.alt = ((n + k) & 1) != 0;
                }
            }
        }

        float sampleCurveY (float x) const noexcept
        {
            if (inner.getWidth() <= 1.0f)
                return inner.getCentreY();
            const float u  = juce::jlimit (0.0f, 1.0f, (x - inner.getX()) / inner.getWidth());
            const float f  = u * (float) (kBins - 1);
            const int   i0 = juce::jlimit (0, kBins - 1, (int) f);
            const int   i1 = juce::jmin (kBins - 1, i0 + 1);
            return curveY[(size_t) i0] + (curveY[(size_t) i1] - curveY[(size_t) i0]) * (f - (float) i0);
        }

        float pluckedOffsetAt (float x) const noexcept
        {
            const float halfSpan = juce::jmax (28.0f, inner.getWidth() * 0.20f);
            const float d = std::abs (x - pluckX);
            if (d >= halfSpan)
                return 0.0f;
            const float spatial = 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * d / halfSpan));
            const float osc = y2ktoy::dampedSpringDisplacement (age, 26.0f, 0.22f);
            return -18.0f * spatial * osc;
        }

        void advance (float stepDt, float energyBoost)
        {
            for (auto& s : surfers)
            {
                if (s.finished)
                    continue;
                s.x += s.vx * energyBoost * stepDt;
                if (s.x <= inner.getX() + 1.5f || s.x >= inner.getRight() - 1.5f)
                {
                    s.x = juce::jlimit (inner.getX() + 1.5f, inner.getRight() - 1.5f, s.x);
                    if (skin == ToySkin::chrome && std::abs (s.vx) > 90.0f)
                        s.vx = -s.vx * 0.58f;
                    else
                        s.finished = true;
                }
                s.y = juce::jlimit (inner.getY() + 1.0f, inner.getBottom() - 1.0f,
                                    sampleCurveY (s.x) + pluckedOffsetAt (s.x));
                for (int t = kTrailLen - 1; t > 0; --t)
                    s.trail[(size_t) t] = s.trail[(size_t) (t - 1)];
                s.trail[0] = { s.x, s.y };
                s.trailCount = juce::jmin (kTrailLen, s.trailCount + 1);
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
                    y2ktoy::stepBuoyantBubble (sp.x, sp.y, sp.vx, sp.vy, (float) i * 1.5f, age, stepDt, -110.0f, 20.0f);
                else
                {
                    sp.vy += 380.0f * stepDt;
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
            advance (effDt, 1.0f + 0.30f * juce::jlimit (0.0f, 1.0f, dir.audioEnergy()));
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            juce::Graphics::ScopedSaveState state (g);
            if (! plotTransform.isIdentity()) g.addTransform (plotTransform);
            const float a = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl) * slowFade;
            if (a <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();
            const float f0Y = juce::jlimit (inner.getY() + 2.0f, inner.getBottom() - 2.0f,
                                            pluckCurveY + pluckedOffsetAt (pluckX));

            switch (skin)
            {
                case ToySkin::pinkXP:
                {
                    y2ktoy::drawPixelDitherBar (g, { pluckX - 4.0f, f0Y, 8.0f, juce::jmax (4.0f, inner.getBottom() - f0Y) },
                                                colA, a * 0.72f, 2);
                    y2ktoy::drawPixelBresenhamOctagon (g, pluckX, f0Y, 5.0f + age * 44.0f, colA, a * 0.80f, 2);
                    for (int h = 0; h < harmonicCount; ++h)
                    {
                        const auto hp = harmonics[(size_t) h];
                        y2ktoy::drawPixelDitherBar (g, { hp.x - 3.0f, hp.y, 6.0f, juce::jmax (4.0f, inner.getBottom() - hp.y) },
                                                    colB, a * 0.58f, 2);
                        y2ktoy::drawPixelHudPip (g, hp.x, hp.y, colB, PinkXP::ink, a, 3);
                    }
                    for (const auto& s : surfers)
                    {
                        const auto c = s.alt ? colB : colA;
                        for (int t = 0; t + 1 < s.trailCount; ++t)
                            y2ktoy::drawPixelSpark (g, s.trail[(size_t) t].x, s.trail[(size_t) t].y,
                                                    c, (1.0f - (float) t / (float) s.trailCount) * 0.72f * a, 2, false);
                        if (! s.finished)
                            y2ktoy::drawPixelHudPip (g, s.x, s.y, c, PinkXP::ink, a, 3);
                    }
                    for (int i = 0; i < sparkCount; ++i)
                        y2ktoy::drawPixelSpark (g, sparks[(size_t) i].x, sparks[(size_t) i].y,
                                                sparks[(size_t) i].alt ? colB : colA,
                                                (1.0f - sparks[(size_t) i].life / sparks[(size_t) i].maxLife) * a, 2, true);
                    break;
                }

                case ToySkin::chrome:
                {
                    y2ktoy::drawChromeBlade (g, { pluckX, f0Y - 6.0f }, { pluckX, inner.getBottom() }, 2.6f, colA, a * 0.85f);
                    y2ktoy::drawChromeStarGlint (g, pluckX, f0Y, 8.5f, age * 6.5f, colA, a);
                    for (int h = 0; h < harmonicCount; ++h)
                    {
                        const auto hp = harmonics[(size_t) h];
                        y2ktoy::drawChromeBlade (g, { hp.x, hp.y - 4.0f }, { hp.x, inner.getBottom() }, 2.0f, colB, a * 0.68f);
                        y2ktoy::drawChromeBallBearing (g, hp.x, hp.y, 3.6f, colB, a);
                    }
                    for (const auto& s : surfers)
                    {
                        for (int t = 0; t + 2 < s.trailCount; t += 2)
                            y2ktoy::drawChromeBlade (g, s.trail[(size_t) t], s.trail[(size_t) (t + 2)], 1.9f,
                                                     s.alt ? colB : colA, (1.0f - (float) t / (float) s.trailCount) * 0.72f * a);
                        if (! s.finished)
                            y2ktoy::drawChromeBallBearing (g, s.x, s.y, 4.0f, s.alt ? colB : colA, a);
                    }
                    break;
                }

                case ToySkin::modern:
                {
                    const float span = juce::jmax (30.0f, inner.getWidth() * 0.22f);
                    juce::Path pluckWave;
                    const int segs = 28;
                    for (int i = 0; i <= segs; ++i)
                    {
                        const float px = juce::jlimit (inner.getX(), inner.getRight(),
                                                       pluckX - span + (2.0f * span) * ((float) i / (float) segs));
                        const float py = juce::jlimit (inner.getY(), inner.getBottom(),
                                                       sampleCurveY (px) + pluckedOffsetAt (px));
                        if (i == 0) pluckWave.startNewSubPath (px, py);
                        else        pluckWave.lineTo (px, py);
                    }
                    g.setColour (colA.withAlpha (0.86f * a));
                    g.strokePath (pluckWave, juce::PathStrokeType (1.25f));

                    y2ktoy::drawModernReticle (g, pluckX, f0Y, 5.2f, colA, a);
                    float prevX = pluckX;
                    for (int h = 0; h < harmonicCount; ++h)
                    {
                        const auto hp = harmonics[(size_t) h];
                        y2ktoy::drawModernVernierCaliper (g, (prevX + hp.x) * 0.5f, juce::jmin (f0Y, hp.y) - 6.0f,
                                                          std::abs (hp.x - prevX) * 0.5f, true, colB, a * 0.75f, 4);
                        y2ktoy::drawModernReticle (g, hp.x, hp.y, 4.0f, colB, a * 0.9f);
                        prevX = hp.x;
                    }
                    break;
                }

                case ToySkin::glass:
                {
                    const float span = juce::jmax (26.0f, inner.getWidth() * 0.18f);
                    juce::Point<float> prevPt (juce::jmax (inner.getX(), pluckX - span),
                                               sampleCurveY (pluckX - span));
                    for (int i = 1; i <= 14; ++i)
                    {
                        const float px = juce::jlimit (inner.getX(), inner.getRight(),
                                                       pluckX - span + (2.0f * span) * ((float) i / 14.0f));
                        const juce::Point<float> pt (px, sampleCurveY (px) + pluckedOffsetAt (px));
                        y2ktoy::drawGlassPrismEdge (g, prevPt, pt, colA, colB, a * 0.85f, 1.4f);
                        prevPt = pt;
                    }
                    y2ktoy::drawGlassCausticRing (g, pluckX, f0Y, 7.0f + age * 55.0f, 3.5f + age * 22.0f, 0.0f, colA, a * 0.8f);
                    for (int h = 0; h < harmonicCount; ++h)
                        y2ktoy::drawGlassBuoyantBubble (g, harmonics[(size_t) h].x, harmonics[(size_t) h].y - age * 24.0f,
                                                        4.2f, colB, a * 0.88f);
                    for (int i = 0; i < sparkCount; ++i)
                    {
                        const auto& sp = sparks[(size_t) i];
                        y2ktoy::drawGlassBuoyantBubble (g, sp.x, sp.y, 3.0f, sp.alt ? colB : colA,
                                                        (1.0f - sp.life / sp.maxLife) * a);
                    }
                    break;
                }

                case ToySkin::neon:
                {
                    // Smooth bent neon glass harmonic arches f0 -> 2f -> 3f -> 4f + Tron lightcycle curve ribbons
                    juce::Point<float> prevNode (pluckX, f0Y);
                    y2ktoy::drawNeonHoloBrackets (g, { pluckX - 10.0f, f0Y - 10.0f, 20.0f, 20.0f }, 5.5f, colA, colB, a * 0.86f);
                    y2ktoy::drawNeonCoreGlow (g, pluckX, f0Y, 4.2f, colA, a);
                    for (int h = 0; h < harmonicCount; ++h)
                    {
                        const auto hp = harmonics[(size_t) h];
                        const float archLift = juce::jlimit (12.0f, 46.0f, std::abs (hp.x - prevNode.x) * 0.28f);
                        const float ctrlY = juce::jmax (inner.getY() + 3.0f, juce::jmin (prevNode.y, hp.y) - archLift);
                        juce::Path arch;
                        arch.startNewSubPath (prevNode);
                        arch.quadraticTo ((prevNode.x + hp.x) * 0.5f, ctrlY, hp.x, hp.y);
                        y2ktoy::drawNeonTubePath (g, arch, (h & 1) ? colB : colA, colB, a * 0.86f, 0.82f);
                        y2ktoy::drawNeonCoreGlow (g, hp.x, hp.y, 3.6f, colB, a);
                        prevNode = hp;
                    }
                    for (const auto& s : surfers)
                    {
                        const auto cA = s.alt ? colB : colA;
                        const auto cB = s.alt ? colA : colB;
                        y2ktoy::drawNeonLightRibbon (g, s.trail.data(), s.trailCount, cA, cB, a, 3.8f);
                    }
                    break;
                }

                case ToySkin::crt:
                {
                    y2ktoy::drawCrtGraticule (g, pluckX, f0Y, 13.0f, colA, a, 4);
                    for (int h = 0; h < harmonicCount; ++h)
                        y2ktoy::drawCrtGraticule (g, harmonics[(size_t) h].x, harmonics[(size_t) h].y, 9.0f, colA, a * 0.85f, 3);

                    const int cols = 22;
                    for (int c = 0; c < cols; ++c)
                    {
                        const float cx = inner.getX() + inner.getWidth() * (((float) c + 0.5f) / (float) cols);
                        const float arr = std::abs (cx - pluckX) / juce::jmax (140.0f, inner.getWidth() * 0.9f);
                        if (age < arr)
                            continue;
                        const float pa = y2ktoy::crtPhosphorDecay (age - arr, 0.32f) * a;
                        if (pa <= 0.03f)
                            continue;
                        const float cy = sampleCurveY (cx) + pluckedOffsetAt (cx);
                        const float w  = juce::jmax (2.0f, inner.getWidth() / (float) cols - 2.0f);
                        y2ktoy::drawCrtScanlineBar (g, { cx - w * 0.5f, cy, w, juce::jmax (3.0f, inner.getBottom() - cy) },
                                                    colA, pa * 0.72f, 2);
                    }
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            return canvas.toFloat().transformedBy (plotTransform);
        }
    };

    // ------------------------------------------------------
    // 2) Spectrogram × 6 Skins (Closed-Loop Waterfall Odometer Lock)
    // ------------------------------------------------------
    struct SpectrogramBuoyActor final : public ToyActor
    {
        struct LockedDot
        {
            float relX = 0.0f, relY = 0.0f;
            float relVx = 0.0f, relVy = 0.0f;
            float life = 0.0f, maxLife = 1.25f;
            bool  alt = false;
        };

        ToySkin                             skin = ToySkin::pinkXP;
        uint32_t                            rng  = 0x5EC20002u;
        juce::Rectangle<int>                canvas;
        juce::Rectangle<float>              inner;
        juce::Point<float>                  startPos;
        juce::Point<float>                  pos;
        juce::Point<float>                  driftVel;
        juce::Point<float>                  spawnDisp;
        bool                                hasDispQuery = false;
        std::array<LockedDot, 8>            dots {};
        int                                 dotCount = 0;
        std::function<bool()>               isFrozen;
        std::function<juce::Point<float>()> dispQuery;
        float                               freezeFade = 1.0f;

        SpectrogramBuoyActor (juce::Point<float> clickPos,
                              juce::Rectangle<int> canvasBounds,
                              juce::Point<float> driftVelPxPerSec,
                              std::function<bool()> frozenQuery,
                              std::function<juce::Point<float>()> liveDispQuery)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0xBEEF2200u ^ (uint32_t) skin)),
              canvas (canvasBounds),
              inner (canvasBounds.reduced (2).toFloat()),
              driftVel (driftVelPxPerSec),
              isFrozen (std::move (frozenQuery)),
              dispQuery (std::move (liveDispQuery))
        {
            ttl = 1.75f;
            if (inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }
            pos.x = y2ktoy::clampFinite (clickPos.x, inner.getX() + 2.0f, inner.getRight() - 2.0f, inner.getCentreX());
            pos.y = y2ktoy::clampFinite (clickPos.y, inner.getY() + 2.0f, inner.getBottom() - 2.0f, inner.getCentreY());
            startPos = pos;

            if (dispQuery != nullptr)
            {
                spawnDisp = dispQuery();
                hasDispQuery = true;
            }

            // Emit 8 light dots in waterfall-local coordinates: pop out 10..22 px in ~0.25s,
            // then lock at 0.00 relative velocity so they ride 100.00% glued to the waterfall!
            for (int i = 0; i < 8; ++i)
            {
                auto& d = dots[(size_t) dotCount++];
                const float ang = ((float) i / 8.0f) * juce::MathConstants<float>::twoPi + 0.20f;
                const float popSpeed = 84.0f + y2ktoy::nextRngFloat01 (rng) * 68.0f;
                d.relX  = 0.0f;
                d.relY  = 0.0f;
                d.relVx = std::cos (ang) * popSpeed;
                d.relVy = std::sin (ang) * popSpeed;
                d.life  = 0.0f;
                d.maxLife = 1.35f + y2ktoy::nextRngFloat01 (rng) * 0.35f;
                d.alt   = ((i & 1) != 0);
            }
        }

        void step (float dt, ToyDirector&) override
        {
            const bool frozen = (isFrozen != nullptr) && isFrozen();
            freezeFade += ((frozen ? 0.22f : 1.0f) - freezeFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);

            // Always sync exact closed-loop odometer position even if frozen toggles
            if (hasDispQuery)
            {
                const auto curDisp = dispQuery();
                pos = startPos + (curDisp - spawnDisp);
            }
            else if (! frozen)
            {
                pos += driftVel * dt;
            }

            if (frozen)
                return;

            age += dt;
            if (age >= ttl || ! inner.expanded (24.0f).contains (pos))
            {
                alive = false;
                return;
            }

            const float damp = std::exp (-8.5f * dt);
            for (int i = 0; i < dotCount; ++i)
            {
                auto& d = dots[(size_t) i];
                d.life  += dt;
                d.relX  += d.relVx * dt;
                d.relY  += d.relVy * dt;
                d.relVx *= damp;
                d.relVy *= damp;
            }
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float a = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl) * freezeFade;
            if (a <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();
            const float r1  = 6.0f + age * 42.0f;
            const float flowAng = (std::hypot (driftVel.x, driftVel.y) > 0.5f)
                                      ? std::atan2 (driftVel.y, driftVel.x)
                                      : 0.0f;

            switch (skin)
            {
                case ToySkin::pinkXP:
                    y2ktoy::drawPixelBresenhamOctagon (g, pos.x, pos.y, r1, colA, a * 0.85f, 2);
                    y2ktoy::drawPixelBresenhamOctagon (g, pos.x, pos.y, r1 * 0.52f, colB, a * 0.72f, 2);
                    y2ktoy::drawPixelBresenhamLine (g, startPos, pos, colA, a * 0.55f, 2);
                    y2ktoy::drawPixelHudPip (g, pos.x, pos.y, colA, PinkXP::ink, a, 3);
                    for (int i = 0; i < dotCount; ++i)
                        if (dots[(size_t) i].life < dots[(size_t) i].maxLife)
                            y2ktoy::drawPixelSpark (g, pos.x + dots[(size_t) i].relX, pos.y + dots[(size_t) i].relY,
                                                    dots[(size_t) i].alt ? colB : colA,
                                                    (1.0f - dots[(size_t) i].life / dots[(size_t) i].maxLife) * a, 2, true);
                    break;

                case ToySkin::chrome:
                    y2ktoy::drawChromeBevelShutter (g, { pos.x - r1 * 0.75f, pos.y - r1 * 0.75f, r1 * 1.5f, r1 * 1.5f },
                                                    r1 * 0.25f, colA, a * 0.78f);
                    y2ktoy::drawChromeBlade (g, { pos.x - 15.0f, pos.y }, { pos.x + 15.0f, pos.y }, 2.0f, colA, a);
                    y2ktoy::drawChromeBlade (g, { pos.x, pos.y - 15.0f }, { pos.x, pos.y + 15.0f }, 2.0f, colB, a);
                    y2ktoy::drawChromeBallBearing (g, pos.x, pos.y, 4.6f, colA, a);
                    y2ktoy::drawChromeStarGlint (g, pos.x - 1.5f, pos.y - 1.5f, 7.5f, age * 7.0f, colB, a);
                    for (int i = 0; i < dotCount; ++i)
                        if (dots[(size_t) i].life < dots[(size_t) i].maxLife)
                            y2ktoy::drawChromeBallBearing (g, pos.x + dots[(size_t) i].relX, pos.y + dots[(size_t) i].relY,
                                                           2.3f, dots[(size_t) i].alt ? colB : colA,
                                                           (1.0f - dots[(size_t) i].life / dots[(size_t) i].maxLife) * a);
                    break;

                case ToySkin::modern:
                    y2ktoy::drawModernVernierCaliper (g, pos.x, pos.y, juce::jmin (44.0f, 10.0f + age * 34.0f), true, colA, a, 6);
                    y2ktoy::drawModernVernierCaliper (g, pos.x, pos.y, juce::jmin (32.0f, 8.0f + age * 24.0f), false, colB, a * 0.85f, 4);
                    y2ktoy::drawModernReticle (g, pos.x, pos.y, 5.5f, colA, a);
                    for (int i = 0; i < dotCount; ++i)
                        if (dots[(size_t) i].life < dots[(size_t) i].maxLife)
                        {
                            const float da = (1.0f - dots[(size_t) i].life / dots[(size_t) i].maxLife) * a;
                            g.setColour ((dots[(size_t) i].alt ? colB : colA).withAlpha (da));
                            g.fillEllipse (pos.x + dots[(size_t) i].relX - 1.8f, pos.y + dots[(size_t) i].relY - 1.8f, 3.6f, 3.6f);
                        }
                    break;

                case ToySkin::glass:
                    y2ktoy::drawGlassCausticRing (g, pos.x, pos.y, r1 * 1.05f, r1 * 0.72f, age * 1.6f, colA, a * 0.82f);
                    if (startPos.getDistanceFrom (pos) > 2.0f)
                        y2ktoy::drawGlassPrismEdge (g, startPos, pos, colA, colB, a * 0.72f, 1.4f);
                    y2ktoy::drawGlassBuoyantBubble (g, pos.x, pos.y, 5.0f, colA, a);
                    for (int i = 0; i < dotCount; ++i)
                        if (dots[(size_t) i].life < dots[(size_t) i].maxLife)
                            y2ktoy::drawGlassBuoyantBubble (g, pos.x + dots[(size_t) i].relX, pos.y + dots[(size_t) i].relY,
                                                            2.8f, dots[(size_t) i].alt ? colB : colA,
                                                            (1.0f - dots[(size_t) i].life / dots[(size_t) i].maxLife) * a);
                    break;

                case ToySkin::neon:
                {
                    // Synthwave dual bent neon glass rings + holographic AR brackets + « » flow chevrons
                    y2ktoy::drawNeonTubeRing (g, pos.x, pos.y, r1 * 0.82f, r1 * 0.82f, age * 2.8f, colA, colB, a, 0.85f);
                    y2ktoy::drawNeonHoloBrackets (g, { pos.x - 16.0f, pos.y - 16.0f, 32.0f, 32.0f }, 7.0f, colA, colB, a * 0.85f);
                    y2ktoy::drawNeonChevronPair (g, pos.x, pos.y, 12.0f + age * 22.0f, flowAng, colA, colB, a * 0.82f);
                    y2ktoy::drawNeonCoreGlow (g, pos.x, pos.y, 4.0f, colA, a);
                    for (int i = 0; i < dotCount; ++i)
                        if (dots[(size_t) i].life < dots[(size_t) i].maxLife)
                            y2ktoy::drawNeonCoreGlow (g, pos.x + dots[(size_t) i].relX, pos.y + dots[(size_t) i].relY,
                                                      2.2f, dots[(size_t) i].alt ? colB : colA,
                                                      (1.0f - dots[(size_t) i].life / dots[(size_t) i].maxLife) * a);
                    break;
                }

                case ToySkin::crt:
                {
                    y2ktoy::drawCrtGraticule (g, pos.x, pos.y, 18.0f, colA, a, 4);
                    const float beamA = age * 7.5f;
                    y2ktoy::drawCrtPhosphorSweep (g, pos,
                                                  { pos.x + std::cos (beamA) * r1, pos.y + std::sin (beamA) * r1 },
                                                  { pos.x + std::cos (beamA - 0.5f) * r1, pos.y + std::sin (beamA - 0.5f) * r1 },
                                                  colA, a);
                    if (startPos.getDistanceFrom (pos) > 2.0f)
                        y2ktoy::drawCrtScanlineBar (g, juce::Rectangle<float> (startPos, pos).expanded (3.5f, 3.5f),
                                                    colA, a * 0.52f, 2);
                    for (int i = 0; i < dotCount; ++i)
                        if (dots[(size_t) i].life < dots[(size_t) i].maxLife)
                            y2ktoy::drawCrtGraticule (g, pos.x + dots[(size_t) i].relX, pos.y + dots[(size_t) i].relY,
                                                      3.5f, colA,
                                                      (1.0f - dots[(size_t) i].life / dots[(size_t) i].maxLife) * a, 2);
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            SkinBoundsAccum acc;
            const float r = 22.0f + age * 54.0f;
            acc.includePoint (pos.x, pos.y, r);
            acc.includePoint (startPos.x, startPos.y, 16.0f);
            for (int i = 0; i < dotCount; ++i)
                acc.includePoint (pos.x + dots[(size_t) i].relX, pos.y + dots[(size_t) i].relY, 10.0f);
            return acc.finish (canvas, 8.0f);
        }
    };

    // ------------------------------------------------------
    // 3) Spectrogram3D × 6 Skins (3D Perspective Depth Corridor)
    // ------------------------------------------------------
    struct Spec3DPulseActor final : public ToyActor
    {
        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0x3D3D0003u;
        juce::Rectangle<int>   canvas;
        juce::Rectangle<float> inner;
        juce::Point<float>     origin;
        juce::Point<float>     depthDir;
        juce::Point<float>     ridgeDir;
        float                  travel = 0.0f;
        float                  maxTravel = 180.0f;
        std::array<SpecParticle, 10> motes {};
        int                    moteCount = 0;

        Spec3DPulseActor (juce::Point<float> clickPos,
                          juce::Rectangle<int> canvasBounds,
                          juce::Point<float> depthDirUnit)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x3D3D7788u ^ (uint32_t) skin)),
              canvas (canvasBounds),
              inner (canvasBounds.reduced (3).toFloat())
        {
            ttl = 1.55f;
            if (inner.getWidth() < 10.0f || inner.getHeight() < 10.0f)
            {
                alive = false;
                return;
            }
            origin.x = y2ktoy::clampFinite (clickPos.x, inner.getX() + 4.0f, inner.getRight() - 4.0f, inner.getCentreX());
            origin.y = y2ktoy::clampFinite (clickPos.y, inner.getY() + 4.0f, inner.getBottom() - 4.0f, inner.getCentreY());

            const float dLen = std::hypot (depthDirUnit.x, depthDirUnit.y);
            depthDir = (dLen > 0.05f) ? (depthDirUnit / dLen) : juce::Point<float> (0.58f, -0.81f);
            ridgeDir = { -depthDir.y, depthDir.x * 0.45f };
            const float rLen = std::hypot (ridgeDir.x, ridgeDir.y);
            if (rLen > 0.05f)
                ridgeDir /= rLen;

            maxTravel = juce::jlimit (70.0f, 360.0f, juce::jmin (inner.getWidth(), inner.getHeight()) * 0.78f);

            for (int i = 0; i < 10; ++i)
            {
                auto& m = motes[(size_t) moteCount++];
                const float lat = y2ktoy::nextRngSigned (rng) * 32.0f;
                m.x = origin.x + ridgeDir.x * lat;
                m.y = origin.y + ridgeDir.y * lat;
                const float spd = 65.0f + y2ktoy::nextRngFloat01 (rng) * 95.0f;
                m.vx = depthDir.x * spd + ridgeDir.x * y2ktoy::nextRngSigned (rng) * 24.0f;
                m.vy = (skin == ToySkin::glass) ? (-55.0f - y2ktoy::nextRngFloat01 (rng) * 55.0f)
                                                : (depthDir.y * spd - 18.0f);
                m.life = 0.0f;
                m.maxLife = 0.85f + y2ktoy::nextRngFloat01 (rng) * 0.50f;
                m.alt = ((i & 1) != 0);
            }
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            travel = juce::jmin (maxTravel, travel + (maxTravel / 1.15f) * dt);
            for (int i = 0; i < moteCount; ++i)
            {
                auto& m = motes[(size_t) i];
                m.life += dt;
                if (skin == ToySkin::glass)
                    y2ktoy::stepBuoyantBubble (m.x, m.y, m.vx, m.vy, (float) i * 1.2f, age, dt, -95.0f, 18.0f);
                else
                {
                    m.x += m.vx * dt;
                    m.y += m.vy * dt;
                }
            }
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float a = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl);
            if (a <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();
            const float baseHalfW = juce::jlimit (22.0f, 110.0f, inner.getWidth() * 0.16f);

            if (skin == ToySkin::neon)
            {
                // Outrun / Synthwave 3D perspective neon laser corridor + bent glass arch portals
                const juce::Point<float> farVanish = origin + depthDir * maxTravel;
                for (int rail = -2; rail <= 2; ++rail)
                {
                    const juce::Point<float> nearPt = origin + ridgeDir * (baseHalfW * ((float) rail * 0.5f));
                    const juce::Point<float> farPt  = farVanish + ridgeDir * (baseHalfW * 0.22f * ((float) rail * 0.5f));
                    g.setColour (((rail & 1) ? colB : colA).withAlpha (0.50f * a));
                    g.drawLine (nearPt.x, nearPt.y, farPt.x, farPt.y, 1.15f);
                }
            }

            for (int s = 0; s < 4; ++s)
            {
                const float d = juce::jmax (0.0f, travel - (float) s * 22.0f);
                const float persp = juce::jlimit (0.38f, 1.0f, 1.0f - (d / juce::jmax (1.0f, maxTravel)) * 0.52f);
                const float sa = a * (1.0f - (float) s * 0.22f);
                if (sa <= 0.02f)
                    continue;

                const juce::Point<float> c = origin + depthDir * d;
                const float hw = baseHalfW * persp;
                const float hh = juce::jmax (6.0f, 18.0f * persp * (0.65f + 0.35f * std::sin (age * 9.0f - (float) s)));
                const juce::Point<float> pL = c - ridgeDir * hw;
                const juce::Point<float> pR = c + ridgeDir * hw;
                const juce::Point<float> apex (c.x, c.y - hh);
                const auto col = (s & 1) ? colB : colA;

                switch (skin)
                {
                    case ToySkin::pinkXP:
                        y2ktoy::drawPixelBresenhamLine (g, pL, apex, col, sa, 2);
                        y2ktoy::drawPixelBresenhamLine (g, apex, pR, col, sa, 2);
                        y2ktoy::drawPixelHudPip (g, apex.x, apex.y, col, PinkXP::ink, sa, 2);
                        break;

                    case ToySkin::chrome:
                        y2ktoy::drawChromeBlade (g, pL, apex, 2.2f * persp, col, sa);
                        y2ktoy::drawChromeBlade (g, apex, pR, 2.2f * persp, col, sa);
                        if (s == 0)
                        {
                            y2ktoy::drawChromeBallBearing (g, apex.x, apex.y, 4.0f, colA, sa);
                            y2ktoy::drawChromeStarGlint (g, apex.x - 1.2f, apex.y - 1.2f, 7.0f, age * 7.0f, colB, sa);
                        }
                        break;

                    case ToySkin::modern:
                        g.setColour (col.withAlpha (0.85f * sa));
                        g.drawLine (pL.x, pL.y, apex.x, apex.y, 1.15f);
                        g.drawLine (apex.x, apex.y, pR.x, pR.y, 1.15f);
                        if (s == 0)
                            y2ktoy::drawModernVernierCaliper (g, c.x, c.y, hw, true, colA, sa * 0.85f, 5);
                        y2ktoy::drawModernReticle (g, apex.x, apex.y, 3.6f * persp, col, sa);
                        break;

                    case ToySkin::glass:
                        y2ktoy::drawGlassCausticRing (g, c.x, c.y, hw, hh * 0.65f,
                                                      std::atan2 (ridgeDir.y, ridgeDir.x), col, sa * 0.85f);
                        y2ktoy::drawGlassPrismEdge (g, pL, apex, colA, colB, sa * 0.78f, 1.35f);
                        y2ktoy::drawGlassPrismEdge (g, apex, pR, colB, colA, sa * 0.78f, 1.35f);
                        break;

                    case ToySkin::neon:
                    {
                        // Smooth bent neon glass arch gate marching into 3D perspective depth
                        juce::Path archGate;
                        archGate.startNewSubPath (pL);
                        archGate.quadraticTo (apex.x, apex.y - hh * 0.45f, pR.x, pR.y);
                        y2ktoy::drawNeonTubePath (g, archGate, col, colB, sa, 0.84f * persp);
                        y2ktoy::drawNeonCoreGlow (g, apex.x, apex.y, 3.4f * persp, col, sa);
                        break;
                    }

                    case ToySkin::crt:
                        y2ktoy::drawCrtScanlineBar (g, juce::Rectangle<float> (pL.x, apex.y,
                                                                               juce::jmax (4.0f, pR.x - pL.x),
                                                                               juce::jmax (4.0f, juce::jmax (pL.y, pR.y) - apex.y)),
                                                    colA, sa * 0.62f, 2);
                        if (s == 0)
                            y2ktoy::drawCrtGraticule (g, apex.x, apex.y, 12.0f, colA, sa, 3);
                        break;
                }
            }

            for (int i = 0; i < moteCount; ++i)
            {
                const auto& m = motes[(size_t) i];
                if (m.life >= m.maxLife)
                    continue;
                const float f = (1.0f - m.life / m.maxLife) * a;
                y2ktoy::drawSkinNode (g, skin, m.x, m.y, 2.4f, m.alt ? colB : colA, f, age * 5.0f);
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            return canvas.toFloat();
        }
    };
} // namespace

std::unique_ptr<ToyActor> makeSpectrumPluckActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> canvas,
                                                  const std::vector<float>& curveY,
                                                  const std::vector<juce::Point<float>>& harmonics,
                                                  std::function<bool()> isSlowMo,
                                                  juce::AffineTransform plotTransform)
{
    auto actor = std::make_unique<SpectrumPluckActor> (clickPos, canvas, curveY, harmonics, std::move (isSlowMo));
    actor->plotTransform = plotTransform;
    return actor;
}

std::unique_ptr<ToyActor> makeSpectrogramBuoyActor (juce::Point<float> clickPos,
                                                    juce::Rectangle<int> canvas,
                                                    juce::Point<float> driftVelPxPerSec,
                                                    std::function<bool()> isFrozen,
                                                    std::function<juce::Point<float>()> liveDisplacementPxQuery)
{
    return std::make_unique<SpectrogramBuoyActor> (clickPos, canvas, driftVelPxPerSec,
                                                   std::move (isFrozen), std::move (liveDisplacementPxQuery));
}

std::unique_ptr<ToyActor> makeSpec3DPulseActor (juce::Point<float> clickPos,
                                                juce::Rectangle<int> canvas,
                                                juce::Point<float> depthDirUnit)
{
    return std::make_unique<Spec3DPulseActor> (clickPos, canvas, depthDirUnit);
}
