#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/MetronomeGeometry.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_MusicSysUtil.cpp —— 6-Skin Orthogonal Click Actors for:
//   - TempoKeyModule      (makeBpmMetronomePulseActor, makeKeyConstellationActor)
//   - SystemMonitorModule (makeSysCircuitPulseActor)
//   - VisualStageModule   (makePolarRadarToyActor — 8 Polar Radar modes)
//   - HarmonicRollModule  (makeHarmonicKeyWaveActor, makeHarmonicWheelPulseActor, makeHarmonicTunerForkActor)
//   - UtilityModule       (makeUtilityToyActor — 7 Tools)
//
//   Invariants:
//   - Full 60–240 FPS continuous float simulation across all 6 skins
//     (zero frame skipping; 1px pixel-lattice snapping at paint() time only for pinkXP).
//   - True Synthwave / Bent Neon Glass Tube / Outrun Horizon / Holo-HUD
//     aesthetics for ToySkin::neon (zero jagged electric lightning zigzags).
//   - Zero per-frame heap allocations; deterministic seeded micro-RNG.
// ==========================================================

namespace
{
    constexpr float kPi    = juce::MathConstants<float>::pi;
    constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

    // ==========================================================
    // 1) TempoKey BPM Metronome Pulse × 6 Skins
    // ==========================================================
    struct BpmMetronomePulseActor final : public ToyActor
    {
        juce::Rectangle<int> col;
        juce::Point<float>   clickPt;
        float                bpm  = 120.0f;
        y2ktoy::ToySkin      skin = y2ktoy::ToySkin::pinkXP;
        float                simT = 0.0f;

        BpmMetronomePulseActor (juce::Rectangle<int> cr, juce::Point<float> cp, float b)
            : col (cr),
              clickPt (cp),
              bpm (std::isfinite (b) && b > 20.0f ? juce::jlimit (30.0f, 300.0f, b) : 120.0f),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.55f;
            if (cr.getWidth() < 12 || cr.getHeight() < 12)
                alive = false;
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += dt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.72f) / (ttl * 0.28f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (col);

            const auto cf      = col.reduced (4).toFloat();
            const float beatHz = bpm / 60.0f;
            const float phase  = simT * beatHz * kTwoPi;
            const auto arm = y2ktoy::metronomeArm (cf, simT * beatHz);
            const auto pivot = arm.pivot;
            const auto pendX = arm.weight.x;
            const auto pendY = arm.weight.y;
            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const float beatFrac  = std::fmod (simT * beatHz, 1.0f);
            const float maxR      = juce::jmin (cf.getWidth(), cf.getHeight()) * 0.45f;

            if (skin == y2ktoy::ToySkin::neon)
            {
                // Synthwave Outrun receding beat-locked laser grid + neon tube pendulum
                const juce::Rectangle<float> gridArea (cf.getX(), cf.getCentreY(), cf.getWidth(), cf.getHeight() * 0.5f);
                y2ktoy::drawNeonSynthHorizonGrid (g, gridArea, { cf.getCentreX(), cf.getCentreY() + 2.0f },
                                                  simT * beatHz, c1, c2, fade * 0.75f);
                y2ktoy::drawNeonTubeRing (g, clickPt.x, clickPt.y, 4.0f + beatFrac * maxR, 4.0f + beatFrac * maxR,
                                          phase * 0.25f, c1, c2, fade * (1.0f - beatFrac * 0.65f), 0.85f);
                y2ktoy::drawNeonGlassTube (g, pivot, { pendX, pendY }, c1, c2, fade * 0.88f, 0.88f);
                y2ktoy::drawNeonCoreGlow (g, pendX, pendY, 3.8f, c2, fade);
            }
            else
            {
                y2ktoy::drawSkinShockRing (g, skin, clickPt.x, clickPt.y, 4.0f + beatFrac * maxR,
                                           c1, c2, fade * (1.0f - beatFrac * 0.65f), phase * 0.5f);
                y2ktoy::drawSkinSegment (g, skin, pivot, { pendX, pendY }, c1, c2, fade * 0.78f, 0xB9A1u);
                y2ktoy::drawSkinNode (g, skin, pendX, pendY, 4.0f, c2, fade, phase);
            }
            g.setColour (c1.withMultipliedAlpha (fade));
            g.fillRect (pivot.x - 6.f, pivot.y + 2.f, 12.f, 2.f);
            g.fillEllipse (pivot.x - 3.f, pivot.y - 3.f, 6.f, 6.f);
            g.setColour (c2.withMultipliedAlpha (fade));
            g.fillEllipse (pivot.x - 1.f, pivot.y - 1.f, 2.f, 2.f);
        }

        juce::Rectangle<float> getBounds() const override { return col.toFloat(); }
    };

    // ==========================================================
    // 2) TempoKey 12-Tone Key Constellation × 6 Skins
    // ==========================================================
    struct KeyConstellationActor final : public ToyActor
    {
        juce::Rectangle<int> col;
        juce::Point<float>   center;
        float                ringR      = 24.0f;
        int                  rootPc     = -1;
        std::array<int, 7>   scalePcs   {};
        int                  scaleCount = 0;
        y2ktoy::ToySkin      skin       = y2ktoy::ToySkin::pinkXP;
        float                simT       = 0.0f;
        juce::Path           starScratch;

        KeyConstellationActor (juce::Rectangle<int> cr, juce::Point<float>, int keyRoot, int keyMode)
            : col (cr),
              center (cr.reduced (4).toFloat().getCentre()),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.75f;
            const auto inner = cr.reduced (4).toFloat();
            if (inner.getWidth() < 16.0f || inner.getHeight() < 16.0f)
            {
                alive = false;
                return;
            }
            starScratch.preallocateSpace (48);

            ringR = juce::jmin (inner.getWidth(), inner.getHeight()) * 0.39f;
            if (keyRoot >= 0 && keyRoot < 12)
            {
                rootPc = keyRoot;
                static constexpr int kMajor[7]   = { 0, 2, 4, 5, 7, 9, 11 };
                static constexpr int kNatMin[7]  = { 0, 2, 3, 5, 7, 8, 10 };
                static constexpr int kHarmMin[7] = { 0, 2, 3, 5, 7, 8, 11 };
                static constexpr int kMelMin[7]  = { 0, 2, 3, 5, 7, 9, 11 };
                static constexpr int kMixo[7]    = { 0, 2, 4, 5, 7, 9, 10 };
                const int* steps = (keyMode == 1) ? kNatMin
                                 : (keyMode == 2) ? kHarmMin
                                 : (keyMode == 3) ? kMelMin
                                 : (keyMode == 4) ? kMixo
                                                  : kMajor;
                scaleCount = 7;
                for (int i = 0; i < 7; ++i)
                    scalePcs[(size_t) i] = (keyRoot + steps[i]) % 12;
            }
            else
            {
                scaleCount = 3;
                scalePcs[0] = 0; scalePcs[1] = 4; scalePcs[2] = 7;
            }
        }

        juce::Point<float> pcPoint (int pc, float rScale = 1.0f) const noexcept
        {
            const float ang = -kPi * 0.5f + (float) pc * (kTwoPi / 12.0f);
            return { center.x + std::cos (ang) * ringR * rScale,
                     center.y + std::sin (ang) * ringR * rScale };
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += dt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.72f) / (ttl * 0.28f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (col);

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const float expand = (skin == y2ktoy::ToySkin::modern)
                                     ? (1.0f - 0.18f * y2ktoy::dampedSpringDisplacement (simT, 15.0f, 0.65f))
                                     : juce::jmin (1.0f, 0.68f + simT * 1.1f);

            const int visEdges = juce::jlimit (1, scaleCount, 1 + (int) (simT * 16.0f));

            if (skin == y2ktoy::ToySkin::neon)
            {
                y2ktoy::drawNeonTubeRing (g, center.x, center.y, ringR * expand, ringR * expand,
                                          simT * 0.9f, c1, c2, fade * 0.52f, 0.80f);
                starScratch.clear();
                for (int i = 0; i <= visEdges; ++i)
                {
                    const auto pt = pcPoint (scalePcs[(size_t) ((i * 2) % scaleCount)], expand);
                    if (i == 0) starScratch.startNewSubPath (pt);
                    else        starScratch.lineTo (pt);
                }
                y2ktoy::drawNeonTubePath (g, starScratch, c1, c2, fade * 0.88f, 0.86f);
                const auto rootPt = pcPoint (scalePcs[0], expand);
                y2ktoy::drawNeonHoloBrackets (g, { rootPt.x - 7.5f, rootPt.y - 7.5f, 15.0f, 15.0f },
                                              4.2f, c1, c2, fade * 0.88f);
                for (int i = 0; i < visEdges; ++i)
                {
                    const auto p0 = pcPoint (scalePcs[(size_t) i], expand);
                    y2ktoy::drawNeonCoreGlow (g, p0.x, p0.y, (i == 0) ? 3.8f : 2.5f, (i == 0) ? c1 : c2, fade);
                }
            }
            else
            {
                y2ktoy::drawSkinShockRing (g, skin, center.x, center.y, ringR * expand, c1, c2, fade * 0.42f, simT * 1.8f);
                for (int i = 0; i < visEdges; ++i)
                {
                    const auto p0 = pcPoint (scalePcs[(size_t) i], expand);
                    const auto p1 = pcPoint (scalePcs[(size_t) ((i + 2) % scaleCount)], expand);
                    y2ktoy::drawSkinSegment (g, skin, p0, p1, (i == 0) ? c1 : c2, c1, fade * 0.75f, 0xCA00u + (uint32_t) i);
                    y2ktoy::drawSkinNode (g, skin, p0.x, p0.y, (i == 0) ? 4.2f : 2.8f, (i == 0) ? c1 : c2, fade, simT * 4.0f);
                }
            }
        }

        juce::Rectangle<float> getBounds() const override { return col.toFloat(); }
    };

    // ==========================================================
    // 3) SystemMonitor Hardware Tile PCB Circuit Pulse × 6 Skins
    // ==========================================================
    struct SysCircuitPulseActor final : public ToyActor
    {
        struct TracePath
        {
            juce::Point<float> p0, knee, p1;
        };

        juce::Rectangle<int>     tile;
        juce::Point<float>       origin;
        juce::Colour             accent;
        y2ktoy::ToySkin          skin = y2ktoy::ToySkin::pinkXP;
        float                    simT = 0.0f;
        std::array<TracePath, 4> traces {};
        juce::Path               tubeScratch;

        SysCircuitPulseActor (juce::Point<float> cp, juce::Rectangle<int> tr, juce::Colour col)
            : tile (tr),
              origin (cp),
              accent (col),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.20f;
            if (tr.getWidth() < 12 || tr.getHeight() < 10)
            {
                alive = false;
                return;
            }
            tubeScratch.preallocateSpace (24);

            const auto tf = tr.reduced (3).toFloat();
            origin = { juce::jlimit (tf.getX(), tf.getRight(), cp.x),
                       juce::jlimit (tf.getY(), tf.getBottom(), cp.y) };
            const float dx = juce::jmax (10.0f, tf.getWidth() * 0.34f);
            const float dy = juce::jmax (6.0f,  tf.getHeight() * 0.32f);
            static constexpr float sx[4] = {  1.0f, -1.0f,  1.0f, -1.0f };
            static constexpr float sy[4] = { -1.0f, -1.0f,  1.0f,  1.0f };
            for (int i = 0; i < 4; ++i)
            {
                const float kx = juce::jlimit (tf.getX(), tf.getRight(), origin.x + sx[i] * dx * 0.55f);
                const float ky = juce::jlimit (tf.getY(), tf.getBottom(), origin.y + sy[i] * dy);
                const float ex = juce::jlimit (tf.getX(), tf.getRight(), kx + sx[i] * dx * 0.45f);
                traces[(size_t) i] = { origin, { kx, ky }, { ex, ky } };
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
            simT += dt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.66f) / (ttl * 0.34f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (tile);

            const juce::Colour c2 = PinkXP::accent2;
            const float prog = juce::jlimit (0.0f, 1.0f, simT / (ttl * 0.55f));

            if (skin == y2ktoy::ToySkin::neon)
            {
                y2ktoy::drawNeonHoloBrackets (g, { origin.x - 7.5f, origin.y - 7.5f, 15.0f, 15.0f },
                                              4.2f, accent, c2, fade * 0.85f);
                for (int i = 0; i < 4; ++i)
                {
                    const auto& tr = traces[(size_t) i];
                    const juce::Colour tc = (i & 1) ? c2 : accent;
                    tubeScratch.clear();
                    tubeScratch.startNewSubPath (tr.p0);
                    if (prog <= 0.5f)
                    {
                        const juce::Point<float> cur = tr.p0 + (tr.knee - tr.p0) * (prog * 2.0f);
                        tubeScratch.lineTo (cur);
                        y2ktoy::drawNeonTubePath (g, tubeScratch, tc, c2, fade * 0.88f, 0.82f);
                        y2ktoy::drawNeonCoreGlow (g, cur.x, cur.y, 2.6f, tc, fade);
                    }
                    else
                    {
                        const juce::Point<float> cur = tr.knee + (tr.p1 - tr.knee) * ((prog - 0.5f) * 2.0f);
                        tubeScratch.lineTo (tr.knee);
                        tubeScratch.lineTo (cur);
                        y2ktoy::drawNeonTubePath (g, tubeScratch, tc, c2, fade * 0.90f, 0.82f);
                        y2ktoy::drawNeonCoreGlow (g, cur.x, cur.y, 2.9f, tc, fade);
                    }
                }
                y2ktoy::drawNeonCoreGlow (g, origin.x, origin.y, 3.3f, accent, fade);
                return;
            }

            y2ktoy::drawSkinNode (g, skin, origin.x, origin.y, 3.6f, accent, fade, simT * 5.0f);

            for (int i = 0; i < 4; ++i)
            {
                const auto& tr = traces[(size_t) i];
                const juce::Colour tc = (i & 1) ? c2 : accent;
                if (prog <= 0.5f)
                {
                    const float u = prog * 2.0f;
                    const juce::Point<float> cur = tr.p0 + (tr.knee - tr.p0) * u;
                    y2ktoy::drawSkinSegment (g, skin, tr.p0, cur, tc, c2, fade * 0.85f, 0x5150u + (uint32_t) i);
                    y2ktoy::drawSkinNode (g, skin, cur.x, cur.y, 2.6f, tc, fade, simT * 6.0f);
                }
                else
                {
                    const float u = (prog - 0.5f) * 2.0f;
                    const juce::Point<float> cur = tr.knee + (tr.p1 - tr.knee) * u;
                    y2ktoy::drawSkinSegment (g, skin, tr.p0, tr.knee, tc, c2, fade * 0.55f, 0x5150u + (uint32_t) i);
                    y2ktoy::drawSkinSegment (g, skin, tr.knee, cur, tc, c2, fade * 0.90f, 0x6260u + (uint32_t) i);
                    y2ktoy::drawSkinNode (g, skin, cur.x, cur.y, 3.0f, tc, fade, simT * 6.0f);
                }
            }
        }

        juce::Rectangle<float> getBounds() const override { return tile.toFloat(); }
    };

    // ==========================================================
    // 4) VisualStage (Polar Radar 8 Modes) × 6 Skins
    //    modes: 0=OrbitalRing, 1=SonicSonar, 2=Wireframe3D, 3=PolarWave,
    //           4=LissajousRose, 5=VortexTunnel, 6=GravityNebula, 7=PrismKaleido
    // ==========================================================
    struct PolarRadarToyActor final : public ToyActor
    {
        juce::Rectangle<int>  canvas;
        juce::Point<float>    center;
        juce::Point<float>    clickPt;
        int                   mode       = 0;
        int                   symCount   = 6;
        std::function<bool()> isDragging;
        float                 dragFade   = 1.0f;
        y2ktoy::ToySkin       skin       = y2ktoy::ToySkin::pinkXP;
        float                 simT       = 0.0f;
        uint32_t              rngState   = 0x504F4C52u;
        juce::Path            polyScratch;

        PolarRadarToyActor (juce::Point<float> cp, juce::Rectangle<int> cv,
                            int m, int sym, std::function<bool()> dragFn)
            : canvas (cv),
              center (cv.toFloat().getCentre()),
              clickPt (cp),
              mode (juce::jlimit (0, 7, m)),
              symCount (sym > 1 ? juce::jlimit (2, 16, sym) : 6),
              isDragging (std::move (dragFn)),
              skin (y2ktoy::resolveToySkin()),
              rngState (y2ktoy::seedRng (cp.x, cp.y, 0x504C5200u + (uint32_t) m))
        {
            ttl = 1.40f;
            if (cv.getWidth() < 12 || cv.getHeight() < 12)
                alive = false;
            else
                polyScratch.preallocateSpace (64);
        }

        void step (float dt, ToyDirector&) override
        {
            const bool dragging = (isDragging != nullptr) && isDragging();
            dragFade += ((dragging ? 0.24f : 1.0f) - dragFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (dragging ? 0.20f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += effDt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = (1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.70f) / (ttl * 0.30f))) * dragFade;
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (canvas);

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const float maxR   = juce::jmax (20.0f, juce::jmin ((float) canvas.getWidth(), (float) canvas.getHeight()) * 0.45f);
            const float clickR = juce::jlimit (8.0f, maxR, std::hypot (clickPt.x - center.x, clickPt.y - center.y));
            const float baseTh = std::atan2 (clickPt.y - center.y, clickPt.x - center.x);

            const int folds = (mode == 7 || mode == 5 || mode == 4)
                                  ? symCount
                                  : ((mode == 2) ? 4 : 3);
            const float rot = simT * ((mode == 1) ? 4.2f : 2.6f);

            if (skin == y2ktoy::ToySkin::neon)
            {
                // Continuous closed Synthwave bent neon polygon / rose / kaleidoscope tube
                const float haloR = juce::jmin (maxR, clickR * (0.65f + 0.55f * simT));
                y2ktoy::drawNeonTubeRing (g, center.x, center.y, haloR, haloR, rot, c1, c2, fade * 0.78f, 0.85f);

                polyScratch.clear();
                for (int k = 0; k < folds; ++k)
                {
                    const float a = baseTh + rot + (float) k * (kTwoPi / (float) folds);
                    const float rMod = (mode == 4)
                                           ? (clickR * (0.58f + 0.42f * std::cos ((float) symCount * a)))
                                           : clickR;
                    const juce::Point<float> pt (center.x + std::cos (a) * rMod,
                                                 center.y + std::sin (a) * rMod);
                    if (k == 0) polyScratch.startNewSubPath (pt);
                    else        polyScratch.lineTo (pt);
                }
                polyScratch.closeSubPath();
                y2ktoy::drawNeonTubePath (g, polyScratch, c1, c2, fade * 0.88f, 0.86f);

                for (int k = 0; k < folds; ++k)
                {
                    const float a = baseTh + rot + (float) k * (kTwoPi / (float) folds);
                    const float rMod = (mode == 4)
                                           ? (clickR * (0.58f + 0.42f * std::cos ((float) symCount * a)))
                                           : clickR;
                    y2ktoy::drawNeonCoreGlow (g, center.x + std::cos (a) * rMod,
                                              center.y + std::sin (a) * rMod, 3.2f, (k & 1) ? c2 : c1, fade);
                }
                y2ktoy::drawNeonHoloBrackets (g, { clickPt.x - 10.0f, clickPt.y - 10.0f, 20.0f, 20.0f },
                                              5.5f, c2, c1, fade * 0.85f);
                return;
            }

            y2ktoy::drawSkinShockRing (g, skin, center.x, center.y,
                                       juce::jmin (maxR, clickR * (0.65f + 0.55f * simT)),
                                       c1, c2, fade * 0.78f, rot);

            juce::Point<float> prevV {};
            for (int k = 0; k <= folds; ++k)
            {
                const int idx = k % folds;
                const float a = baseTh + rot + (float) idx * (kTwoPi / (float) folds);
                const float rMod = (mode == 4)
                                       ? (clickR * (0.58f + 0.42f * std::cos ((float) symCount * a)))
                                       : clickR;
                const juce::Point<float> pt (center.x + std::cos (a) * rMod,
                                             center.y + std::sin (a) * rMod);
                if (k > 0 && (mode == 2 || mode == 5 || mode == 7))
                    y2ktoy::drawSkinSegment (g, skin, prevV, pt, (idx & 1) ? c2 : c1, c2,
                                             fade * 0.75f, rngState ^ (uint32_t) idx);
                else if (k < folds)
                    y2ktoy::drawSkinSegment (g, skin, center, pt, (idx & 1) ? c2 : c1, c1,
                                             fade * 0.65f, rngState ^ (uint32_t) (idx + 31));
                if (k < folds)
                    y2ktoy::drawSkinNode (g, skin, pt.x, pt.y, 3.6f, (idx & 1) ? c2 : c1, fade, a);
                prevV = pt;
            }

            y2ktoy::drawSkinShockRing (g, skin, clickPt.x, clickPt.y, 5.0f + simT * 34.0f, c2, c1, fade * 0.85f, -rot);
        }

        juce::Rectangle<float> getBounds() const override { return canvas.toFloat(); }
    };

    // ==========================================================
    // 5) HarmonicRoll —— Piano Key Wave / 12-Tone Wheel / Tuner Fork × 6 Skins
    // ==========================================================
    struct HarmonicKeyWaveActor final : public ToyActor
    {
        juce::Point<float>    origin;
        juce::Rectangle<int>  roll;
        juce::Colour          noteCol;
        float                 freqHz   = 440.0f;
        juce::String          noteTag;
        bool                  fromKey  = true;
        std::function<bool()> isSlowMo;
        float                 slowFade = 1.0f;
        y2ktoy::ToySkin       skin     = y2ktoy::ToySkin::pinkXP;
        float                 simT     = 0.0f;
        juce::Path            waveScratch;

        HarmonicKeyWaveActor (juce::Point<float> orig, juce::Rectangle<int> rc, juce::Colour col,
                              float hz, const juce::String& tag, bool fk, std::function<bool()> slow)
            : origin (orig),
              roll (rc),
              noteCol (col),
              freqHz (std::isfinite (hz) && hz > 20.0f ? juce::jlimit (25.0f, 4200.0f, hz) : 440.0f),
              noteTag (tag),
              fromKey (fk),
              isSlowMo (std::move (slow)),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = fk ? 1.15f : 1.10f;
            if (rc.getWidth() < 12 || rc.getHeight() < 10)
                alive = false;
            else
                waveScratch.preallocateSpace (96);
        }

        void step (float dt, ToyDirector&) override
        {
            const bool holding = (! fromKey) && (isSlowMo != nullptr) && isSlowMo();
            slowFade += ((holding ? 0.25f : 1.0f) - slowFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (holding ? 0.14f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += effDt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = (1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f))) * slowFade;
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (roll);

            const auto rf      = roll.toFloat();
            const float cy     = juce::jlimit (rf.getY() + 4.0f, rf.getBottom() - 4.0f, origin.y);
            const float cycles = juce::jlimit (2.0f, 9.0f, std::log2 (freqHz / 55.0f) * 1.45f);
            const float amp    = juce::jmin (14.0f, rf.getHeight() * 0.12f) * std::exp (-1.6f * simT);
            const float reach  = juce::jmin (rf.getWidth(), 40.0f + simT * rf.getWidth() * 1.35f);
            const float x0     = fromKey ? rf.getX() : juce::jmax (rf.getX(), origin.x - reach * 0.5f);
            const float x1     = fromKey ? juce::jmin (rf.getRight(), rf.getX() + reach)
                                         : juce::jmin (rf.getRight(), origin.x + reach * 0.5f);
            const juce::Colour c2 = PinkXP::accent2;

            if (skin == y2ktoy::ToySkin::neon)
            {
                // Single smooth bent neon glass sine-wave tube + laser wavefront chevrons
                constexpr int kSmoothSegs = 28;
                waveScratch.clear();
                for (int i = 0; i <= kSmoothSegs; ++i)
                {
                    const float u   = (float) i / (float) kSmoothSegs;
                    const float x   = x0 + (x1 - x0) * u;
                    const float env = std::sin (u * kPi);
                    const float y   = cy + std::sin (u * cycles * kTwoPi - simT * 18.0f) * amp * env;
                    if (i == 0) waveScratch.startNewSubPath (x, y);
                    else        waveScratch.lineTo (x, y);
                }
                y2ktoy::drawNeonTubePath (g, waveScratch, noteCol, c2, fade * 0.94f, 0.88f);
                y2ktoy::drawNeonCoreGlow (g, x1, cy, 3.4f, noteCol, fade);
                if (! fromKey)
                    y2ktoy::drawNeonCoreGlow (g, x0, cy, 3.4f, c2, fade);
            }
            else
            {
                constexpr int kSegs = 20;
                juce::Point<float> prev (x0, cy);
                for (int i = 1; i <= kSegs; ++i)
                {
                    const float u   = (float) i / (float) kSegs;
                    const float x   = x0 + (x1 - x0) * u;
                    const float env = std::sin (u * kPi);
                    const float y   = cy + std::sin (u * cycles * kTwoPi - simT * 18.0f) * amp * env;
                    const juce::Point<float> cur (x, y);
                    y2ktoy::drawSkinSegment (g, skin, prev, cur, noteCol, c2, fade * 0.88f, 0x4B455900u + (uint32_t) i);
                    prev = cur;
                }
                y2ktoy::drawSkinNode (g, skin, x1, cy, 3.6f, noteCol, fade, simT * 6.0f);
            }

            if (noteTag.isNotEmpty() && rf.getWidth() > 80.0f)
            {
                const int lx = juce::jlimit (roll.getX() + 4, roll.getRight() - 84,
                                             juce::roundToInt (origin.x + (fromKey ? 8.0f : -40.0f)));
                const int ly = juce::jlimit (roll.getY() + 2, roll.getBottom() - 16, juce::roundToInt (cy) - 16);
                y2ktoy::drawInstrumentTag (g, skin, noteTag, { lx, ly, 80, 14 }, juce::Justification::centredLeft,
                                           noteCol.interpolatedWith (PinkXP::hl, 0.35f).withAlpha (0.92f * fade), fade);
            }
        }

        juce::Rectangle<float> getBounds() const override { return roll.toFloat(); }
    };

    struct HarmonicWheelPulseActor final : public ToyActor
    {
        juce::Rectangle<int>  canvas;
        juce::Point<float>    center;
        float                 radius   = 36.0f;
        int                   spokeIdx = 0;
        juce::Colour          noteCol;
        std::function<bool()> isSlowMo;
        float                 slowFade = 1.0f;
        y2ktoy::ToySkin       skin     = y2ktoy::ToySkin::pinkXP;
        float                 simT     = 0.0f;
        juce::Path            triadScratch;

        HarmonicWheelPulseActor (juce::Rectangle<int> wc, juce::Point<float>, int pitchClass,
                                 juce::Colour col, std::function<bool()> slow)
            : canvas (wc),
              center (wc.toFloat().getCentre()),
              radius (juce::jmax (14.0f, juce::jmin ((float) wc.getWidth(), (float) wc.getHeight()) * 0.36f)),
              noteCol (col),
              isSlowMo (std::move (slow)),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.15f;
            if (wc.getWidth() < 20 || wc.getHeight() < 20)
            {
                alive = false;
                return;
            }
            triadScratch.preallocateSpace (32);

            static constexpr int kFifths[12] = { 0, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10, 5 };
            const int pc = ((pitchClass % 12) + 12) % 12;
            for (int i = 0; i < 12; ++i)
                if (kFifths[i] == pc) { spokeIdx = i; break; }
        }

        juce::Point<float> spokePt (int idx, float rScale = 1.0f) const noexcept
        {
            const int m = ((idx % 12) + 12) % 12;
            const float a = -kPi * 0.5f + (float) m * (kTwoPi / 12.0f);
            return { center.x + std::cos (a) * radius * rScale,
                     center.y + std::sin (a) * radius * rScale };
        }

        void step (float dt, ToyDirector&) override
        {
            const bool holding = (isSlowMo != nullptr) && isSlowMo();
            slowFade += ((holding ? 0.25f : 1.0f) - slowFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (holding ? 0.14f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += effDt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = (1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f))) * slowFade;
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (canvas);

            const juce::Colour c2 = PinkXP::accent2;
            const auto pRoot  = spokePt (spokeIdx);
            const auto pFifth = spokePt (spokeIdx + 1);
            const auto pSub   = spokePt (spokeIdx - 1);
            const auto pThird = spokePt (spokeIdx + 4);

            if (skin == y2ktoy::ToySkin::neon)
            {
                triadScratch.clear();
                triadScratch.startNewSubPath (pSub);
                triadScratch.lineTo (pRoot);
                triadScratch.lineTo (pFifth);
                triadScratch.lineTo (pThird);
                triadScratch.closeSubPath();
                y2ktoy::drawNeonTubePath (g, triadScratch, noteCol, c2, fade * 0.90f, 0.86f);
                y2ktoy::drawNeonGlassTube (g, center, pRoot, noteCol, c2, fade, 0.92f);
                y2ktoy::drawNeonTubeRing (g, pRoot.x, pRoot.y, 4.0f + simT * 18.0f, 4.0f + simT * 18.0f,
                                          simT * 2.5f, noteCol, c2, fade * 0.82f, 0.80f);
                y2ktoy::drawNeonHoloBrackets (g, { pRoot.x - 8.0f, pRoot.y - 8.0f, 16.0f, 16.0f },
                                              4.5f, noteCol, c2, fade * 0.88f);
                y2ktoy::drawNeonCoreGlow (g, pRoot.x, pRoot.y, 3.8f, noteCol, fade);
                y2ktoy::drawNeonCoreGlow (g, pFifth.x, pFifth.y, 2.9f, c2, fade * 0.90f);
                return;
            }

            y2ktoy::drawSkinSegment (g, skin, center, pRoot, noteCol, c2, fade, 0x574801u);
            y2ktoy::drawSkinSegment (g, skin, pRoot, pFifth, noteCol, c2, fade * 0.86f, 0x574802u);
            y2ktoy::drawSkinSegment (g, skin, pRoot, pSub, c2, noteCol, fade * 0.82f, 0x574803u);
            y2ktoy::drawSkinSegment (g, skin, pFifth, pThird, noteCol, c2, fade * 0.76f, 0x574804u);

            y2ktoy::drawSkinShockRing (g, skin, pRoot.x, pRoot.y, 4.0f + simT * 18.0f, noteCol, c2, fade, simT * 3.5f);
            y2ktoy::drawSkinNode (g, skin, pRoot.x, pRoot.y, 4.4f, noteCol, fade, simT * 5.0f);
            y2ktoy::drawSkinNode (g, skin, pFifth.x, pFifth.y, 3.2f, c2, fade * 0.90f, -simT * 4.0f);
        }

        juce::Rectangle<float> getBounds() const override { return canvas.toFloat(); }
    };

    struct HarmonicTunerForkActor final : public ToyActor
    {
        juce::Rectangle<int>  tuner;
        juce::Point<float>    clickPt;
        juce::Colour          accent;
        std::function<bool()> isSlowMo;
        float                 slowFade = 1.0f;
        y2ktoy::ToySkin       skin     = y2ktoy::ToySkin::pinkXP;
        float                 simT     = 0.0f;
        juce::Path            prongA;
        juce::Path            prongB;

        HarmonicTunerForkActor (juce::Rectangle<int> tc, juce::Point<float> cp,
                                juce::Colour col, std::function<bool()> slow)
            : tuner (tc),
              clickPt (cp),
              accent (col),
              isSlowMo (std::move (slow)),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.20f;
            if (tc.getWidth() < 16 || tc.getHeight() < 10)
            {
                alive = false;
                return;
            }
            prongA.preallocateSpace (48);
            prongB.preallocateSpace (48);
        }

        void step (float dt, ToyDirector&) override
        {
            const bool holding = (isSlowMo != nullptr) && isSlowMo();
            slowFade += ((holding ? 0.25f : 1.0f) - slowFade) * juce::jlimit (0.0f, 1.0f, dt * 14.0f);
            const float effDt = dt * (holding ? 0.14f : 1.0f);
            age += effDt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += effDt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = (1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f))) * slowFade;
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (tuner);

            const auto tf     = tuner.reduced (4).toFloat();
            const float cy    = tf.getCentreY();
            const float cx    = tf.getCentreX();
            const float halfW = tf.getWidth() * 0.36f;
            const float vib   = std::sin (simT * 42.0f) * std::exp (-3.2f * simT) * juce::jmin (9.0f, tf.getHeight() * 0.28f);
            const juce::Colour c2 = PinkXP::accent2;

            if (skin == y2ktoy::ToySkin::neon)
            {
                prongA.clear();
                prongB.clear();
                prongA.startNewSubPath (cx - halfW, cy - vib);
                prongA.quadraticTo (cx, cy + vib * 0.6f, cx + halfW, cy - vib);
                prongB.startNewSubPath (cx - halfW, cy + vib);
                prongB.quadraticTo (cx, cy - vib * 0.6f, cx + halfW, cy + vib);
                y2ktoy::drawNeonTubePath (g, prongA, accent, c2, fade, 0.88f);
                y2ktoy::drawNeonTubePath (g, prongB, c2, accent, fade * 0.86f, 0.84f);
                y2ktoy::drawNeonHoloBrackets (g, { cx - 9.0f, cy - 8.0f, 18.0f, 16.0f },
                                              4.5f, accent, c2, fade * 0.88f);
                y2ktoy::drawNeonCoreGlow (g, cx, cy, 3.6f, accent, fade);
                return;
            }

            y2ktoy::drawSkinSegment (g, skin, { cx - halfW, cy - vib }, { cx + halfW, cy + vib }, accent, c2, fade, 0x75F1u);
            y2ktoy::drawSkinSegment (g, skin, { cx - halfW, cy + vib }, { cx + halfW, cy - vib }, c2, accent, fade * 0.85f, 0x75F2u);
            y2ktoy::drawSkinNode (g, skin, cx, cy, 4.0f, accent, fade, simT * 6.0f);
        }

        juce::Rectangle<float> getBounds() const override { return tuner.toFloat(); }
    };

    // ==========================================================
    // 6) UtilityModule (7 Tools: Calc / ColorPicker / Stopwatch / Countdown / AudioCalc / Clock / Notes) × 6 Skins
    // ==========================================================
    struct UtilityToyActor final : public ToyActor
    {
        juce::Rectangle<int> view;
        juce::Point<float>   clickPt;
        int                  toolKind = 0;
        juce::Colour         accent;
        y2ktoy::ToySkin      skin     = y2ktoy::ToySkin::pinkXP;
        float                simT     = 0.0f;
        uint32_t             rngState = 0x5554494Cu;

        UtilityToyActor (juce::Point<float> cp, juce::Rectangle<int> vr, int tk, juce::Colour col)
            : view (vr),
              clickPt (cp),
              toolKind (juce::jlimit (0, 6, tk)),
              accent (col),
              skin (y2ktoy::resolveToySkin()),
              rngState (y2ktoy::seedRng (cp.x, cp.y, 0x55544C00u + (uint32_t) tk))
        {
            ttl = 1.20f;
            if (vr.getWidth() < 12 || vr.getHeight() < 12)
                alive = false;
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            simT += dt;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (view);

            const juce::Colour c1 = accent;
            const juce::Colour c2 = PinkXP::accent2;
            const float r = 6.0f + simT * 36.0f;
            const int spokes = (toolKind == 1) ? 3 : ((toolKind == 2 || toolKind == 3 || toolKind == 5) ? 6 : 4);

            if (skin == y2ktoy::ToySkin::neon)
            {
                y2ktoy::drawNeonTubeRing (g, clickPt.x, clickPt.y, r, r, simT * 2.8f, c1, c2, fade, 0.86f);
                y2ktoy::drawNeonHoloBrackets (g, { clickPt.x - r * 0.72f, clickPt.y - r * 0.72f, r * 1.44f, r * 1.44f },
                                              juce::jmax (4.5f, r * 0.28f), c1, c2, fade * 0.82f);
                y2ktoy::drawNeonChevronPair (g, clickPt.x, clickPt.y, juce::jmax (6.0f, r * 0.65f),
                                             simT * 1.8f, c1, c2, fade * 0.78f);
                y2ktoy::drawNeonCoreGlow (g, clickPt.x, clickPt.y, 3.4f, c1, fade);
                return;
            }

            y2ktoy::drawSkinShockRing (g, skin, clickPt.x, clickPt.y, r, c1, c2, fade, simT * 3.6f);
            for (int i = 0; i < spokes; ++i)
            {
                const float a = simT * 2.8f + (float) i * (kTwoPi / (float) spokes);
                const juce::Point<float> p0 (clickPt.x + std::cos (a) * (r * 0.35f),
                                             clickPt.y + std::sin (a) * (r * 0.35f));
                const juce::Point<float> p1 (clickPt.x + std::cos (a) * (r * 0.95f),
                                             clickPt.y + std::sin (a) * (r * 0.95f));
                y2ktoy::drawSkinSegment (g, skin, p0, p1, (i & 1) ? c2 : c1, c2, fade * 0.80f, rngState ^ (uint32_t) i);
            }
            y2ktoy::drawSkinNode (g, skin, clickPt.x, clickPt.y, 3.8f, c1, fade, simT * 5.0f);
        }

        juce::Rectangle<float> getBounds() const override { return view.toFloat(); }
    };
} // namespace

std::unique_ptr<ToyActor> makeBpmMetronomePulseActor (juce::Rectangle<int> colRect,
                                                      juce::Point<float> clickPos,
                                                      float bpm)
{
    return std::make_unique<BpmMetronomePulseActor> (colRect, clickPos, bpm);
}

std::unique_ptr<ToyActor> makeKeyConstellationActor (juce::Rectangle<int> colRect,
                                                     juce::Point<float> clickPos,
                                                     int keyRoot,
                                                     int keyMode)
{
    return std::make_unique<KeyConstellationActor> (colRect, clickPos, keyRoot, keyMode);
}

std::unique_ptr<ToyActor> makeSysCircuitPulseActor (juce::Point<float> clickPos,
                                                    juce::Rectangle<int> tileRect,
                                                    juce::Colour accentColour)
{
    return std::make_unique<SysCircuitPulseActor> (clickPos, tileRect, accentColour);
}

std::unique_ptr<ToyActor> makePolarRadarToyActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> canvas,
                                                  int mode,
                                                  int symmetryCount,
                                                  std::function<bool()> isDragging)
{
    return std::make_unique<PolarRadarToyActor> (clickPos, canvas, mode, symmetryCount, std::move (isDragging));
}

std::unique_ptr<ToyActor> makeHarmonicKeyWaveActor (juce::Point<float> origin,
                                                    juce::Rectangle<int> rollCanvas,
                                                    juce::Colour noteColour,
                                                    float freqHz,
                                                    const juce::String& noteTag,
                                                    bool fromKey,
                                                    std::function<bool()> isSlowMo)
{
    return std::make_unique<HarmonicKeyWaveActor> (origin, rollCanvas, noteColour, freqHz, noteTag, fromKey, std::move (isSlowMo));
}

std::unique_ptr<ToyActor> makeHarmonicWheelPulseActor (juce::Rectangle<int> wheelCanvas,
                                                       juce::Point<float> clickPos,
                                                       int pitchClass,
                                                       juce::Colour noteColour,
                                                       std::function<bool()> isSlowMo)
{
    return std::make_unique<HarmonicWheelPulseActor> (wheelCanvas, clickPos, pitchClass, noteColour, std::move (isSlowMo));
}

std::unique_ptr<ToyActor> makeHarmonicTunerForkActor (juce::Rectangle<int> tunerCanvas,
                                                      juce::Point<float> clickPos,
                                                      juce::Colour accentColour,
                                                      std::function<bool()> isSlowMo)
{
    return std::make_unique<HarmonicTunerForkActor> (tunerCanvas, clickPos, accentColour, std::move (isSlowMo));
}

std::unique_ptr<ToyActor> makeUtilityToyActor (juce::Point<float> clickPos,
                                               juce::Rectangle<int> viewRect,
                                               int toolKind,
                                               juce::Colour accentColour)
{
    return std::make_unique<UtilityToyActor> (clickPos, viewRect, toolKind, accentColour);
}
