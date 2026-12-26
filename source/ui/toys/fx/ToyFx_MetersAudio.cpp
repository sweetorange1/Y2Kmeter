#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_MetersAudio.cpp —— 6-Skin Orthogonal Click Actors for:
//   - LoudnessModule (makeMeterBarLaunchActor, makePerimeterSweepActor)
//   - DynamicsModule (makeCompressorClampActor, makeCrestSurferActor, + makeMeterBarLaunchActor)
//   - VuMeterModule  (makeSliderFlickActor, makeLedChaseActor, makeMeasureTapeActor,
//                     makeMirrorRippleActor, makeDiscoLedActor)
//   - RecorderModule (makeRecorderToyActor)
//
//   Invariants:
//   - Full 60–240 FPS continuous float simulation across all 6 skins
//     (zero frame skipping; 1px pixel-lattice snapping at paint() time only for pinkXP).
//   - True Synthwave / Bent Neon Glass Tube / Tron Lightcycle Ribbon / Holo-HUD
//     aesthetics for ToySkin::neon (zero jagged electric lightning zigzags).
//   - Zero per-frame heap allocations; deterministic seeded micro-RNG.
// ==========================================================

namespace
{
    constexpr float kPi    = juce::MathConstants<float>::pi;
    constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

    // ==========================================================
    // 1) Vertical Meter Bar Launch (Loudness LED / Dynamics Peak-RMS) × 6 Skins
    // ==========================================================
    struct MeterBarLaunchActor final : public ToyActor
    {
        juce::Rectangle<float> bar;
        float                  targetY = 0.0f;
        float                  capY    = 0.0f;
        float                  capV    = 0.0f;
        juce::Colour           accent;
        y2ktoy::ToySkin        skin    = y2ktoy::ToySkin::pinkXP;

        MeterBarLaunchActor (juce::Rectangle<float> br, float clickY, juce::Colour col)
            : bar (br),
              accent (col),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.25f;
            if (br.getWidth() < 3.0f || br.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }
            targetY = juce::jlimit (br.getY() + 2.0f, br.getBottom() - 4.0f, clickY);
            capY    = br.getBottom();
            capV    = -juce::jlimit (220.0f, 620.0f, (br.getBottom() - targetY) * 3.4f + 120.0f);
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
                const float disp = y2ktoy::dampedSpringDisplacement (age, 18.0f, 0.64f);
                capY = targetY + (bar.getBottom() - targetY) * disp;
            }
            else if (skin == y2ktoy::ToySkin::glass)
            {
                capV -= 95.0f * dt;
                capV *= std::exp (-2.2f * dt);
                capY += capV * dt;
                if (capY < bar.getY() + 2.0f)
                {
                    capY = bar.getY() + 2.0f;
                    capV = std::abs (capV) * 0.35f;
                }
            }
            else
            {
                capV += 820.0f * dt;
                capY += capV * dt;
                if (capY < bar.getY() + 1.0f)
                {
                    capY = bar.getY() + 1.0f;
                    capV = std::abs (capV) * 0.52f;
                }
                if (capY > targetY && capV > 0.0f && age > 0.22f)
                {
                    capY = targetY;
                    capV = -capV * ((skin == y2ktoy::ToySkin::chrome) ? 0.56f : 0.36f);
                }
            }
            capY = juce::jlimit (bar.getY(), bar.getBottom(), capY);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (bar.getSmallestIntegerContainer().expanded (4));

            const float cy = (skin == y2ktoy::ToySkin::pinkXP) ? std::round (capY) : capY;
            const juce::Rectangle<float> colRc (bar.getX(), cy, bar.getWidth(), juce::jmax (2.0f, bar.getBottom() - cy));
            const juce::Colour c2 = PinkXP::accent2;

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                    y2ktoy::drawPixelDitherBar (g, colRc, accent, fade * 0.62f, 2);
                    y2ktoy::drawPixelBresenhamRect (g, { bar.getX(), cy - 2.0f, bar.getWidth(), 4.0f }, accent, fade, 2, true);
                    break;
                case y2ktoy::ToySkin::chrome:
                    y2ktoy::drawChromeBevelShutter (g, colRc.withHeight (juce::jmin (14.0f, colRc.getHeight())), 2.5f, accent, fade);
                    y2ktoy::drawChromeBallBearing (g, bar.getCentreX(), cy, juce::jmin (4.2f, bar.getWidth() * 0.42f), accent, fade);
                    break;
                case y2ktoy::ToySkin::modern:
                    g.setColour (accent.withAlpha (0.24f * fade));
                    g.fillRect (colRc);
                    g.setColour (accent.withAlpha (0.95f * fade));
                    g.drawHorizontalLine (juce::roundToInt (cy), bar.getX(), bar.getRight());
                    y2ktoy::drawModernVernierCaliper (g, bar.getCentreX(), (cy + targetY) * 0.5f,
                                                      juce::jmax (3.0f, std::abs (targetY - cy) * 0.5f + 3.0f), false, c2, fade, 4);
                    break;
                case y2ktoy::ToySkin::glass:
                    g.setColour (accent.withAlpha (0.18f * fade));
                    g.fillRect (colRc);
                    for (int b = 0; b < 3; ++b)
                    {
                        const float by = juce::jlimit (bar.getY() + 3.0f, bar.getBottom() - 3.0f,
                                                       cy + (float) b * 11.0f - age * 14.0f);
                        y2ktoy::drawGlassBuoyantBubble (g, bar.getCentreX() + std::sin (age * 7.0f + (float) b) * 2.0f,
                                                        by, juce::jmin (3.8f, bar.getWidth() * 0.36f), accent, fade * (1.0f - 0.22f * (float) b));
                    }
                    break;
                case y2ktoy::ToySkin::neon:
                {
                    // Synthwave Outrun equalizer column: dual side neon tubes + stepped laser rungs + peak holo-cap
                    y2ktoy::drawNeonGlassTube (g, { bar.getX() + 1.0f, bar.getBottom() }, { bar.getX() + 1.0f, cy },
                                               accent, c2, fade * 0.72f, 0.68f);
                    y2ktoy::drawNeonGlassTube (g, { bar.getRight() - 1.0f, bar.getBottom() }, { bar.getRight() - 1.0f, cy },
                                               c2, accent, fade * 0.72f, 0.68f);
                    for (float ry = bar.getBottom() - 6.0f; ry > cy + 3.0f; ry -= 7.0f)
                    {
                        g.setColour (accent.interpolatedWith (c2, (bar.getBottom() - ry) / juce::jmax (8.0f, bar.getHeight()))
                                         .withAlpha (0.52f * fade));
                        g.drawLine (bar.getX() + 2.0f, ry, bar.getRight() - 2.0f, ry, 1.1f);
                    }
                    y2ktoy::drawNeonGlassTube (g, { bar.getX(), cy }, { bar.getRight(), cy }, accent, c2, fade, 0.96f);
                    if (bar.getWidth() >= 8.0f)
                        y2ktoy::drawNeonHoloBrackets (g, { bar.getX() - 1.0f, cy - 5.0f, bar.getWidth() + 2.0f, 10.0f },
                                                      3.5f, accent, c2, fade * 0.85f);
                    break;
                }
                case y2ktoy::ToySkin::crt:
                    y2ktoy::drawCrtScanlineBar (g, colRc, accent, fade * 0.78f, 2);
                    y2ktoy::drawCrtGraticule (g, bar.getCentreX(), cy, juce::jmax (4.0f, bar.getWidth() * 0.45f), c2, fade, 2);
                    break;
            }
        }

        juce::Rectangle<float> getBounds() const override { return bar.expanded (5.0f); }
    };

    // ==========================================================
    // 2) Readout Card Perimeter Sweep (Loudness LUFS / TruePeak Cards) × 6 Skins
    // ==========================================================
    struct PerimeterSweepActor final : public ToyActor
    {
        juce::Rectangle<float> box;
        float                  perim  = 40.0f;
        float                  startS = 0.0f;
        juce::Colour           accent;
        y2ktoy::ToySkin        skin   = y2ktoy::ToySkin::pinkXP;
        float                  simT   = 0.0f;
        juce::Path             pathCW;
        juce::Path             pathCCW;

        PerimeterSweepActor (juce::Rectangle<float> br, juce::Point<float> cp, juce::Colour col)
            : box (br.reduced (1.0f)),
              accent (col),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.10f;
            if (box.getWidth() < 8.0f || box.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }
            pathCW.preallocateSpace (40);
            pathCCW.preallocateSpace (40);

            perim = 2.0f * (box.getWidth() + box.getHeight());
            const float dxL = std::abs (cp.x - box.getX());
            const float dxR = std::abs (cp.x - box.getRight());
            const float dyT = std::abs (cp.y - box.getY());
            const float dyB = std::abs (cp.y - box.getBottom());
            const float m = juce::jmin (juce::jmin (dxL, dxR), juce::jmin (dyT, dyB));
            if (m == dyT)      startS = juce::jlimit (0.0f, box.getWidth(), cp.x - box.getX());
            else if (m == dxR) startS = box.getWidth() + juce::jlimit (0.0f, box.getHeight(), cp.y - box.getY());
            else if (m == dyB) startS = box.getWidth() + box.getHeight() + juce::jlimit (0.0f, box.getWidth(), box.getRight() - cp.x);
            else               startS = 2.0f * box.getWidth() + box.getHeight() + juce::jlimit (0.0f, box.getHeight(), box.getBottom() - cp.y);
        }

        juce::Point<float> pointOnPerim (float s) const noexcept
        {
            float w = std::fmod (s, perim);
            if (w < 0.0f) w += perim;
            const float bw = box.getWidth();
            const float bh = box.getHeight();
            if (w <= bw)             return { box.getX() + w, box.getY() };
            w -= bw;
            if (w <= bh)             return { box.getRight(), box.getY() + w };
            w -= bh;
            if (w <= bw)             return { box.getRight() - w, box.getBottom() };
            w -= bw;
            return { box.getX(), box.getBottom() - w };
        }

        void buildPerimArc (juce::Path& dst, float sFrom, float sTo, int steps = 8) const
        {
            dst.clear();
            for (int i = 0; i <= steps; ++i)
            {
                const float u = (float) i / (float) steps;
                const auto pt = pointOnPerim (sFrom + (sTo - sFrom) * u);
                if (i == 0) dst.startNewSubPath (pt);
                else        dst.lineTo (pt);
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
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.65f) / (ttl * 0.35f));
            if (fade <= 0.01f)
                return;

            const float travel = (simT / ttl) * perim * 0.62f;
            const float tail   = juce::jmax (0.0f, travel - perim * 0.14f);
            const auto pCW  = pointOnPerim (startS + travel);
            const auto pCCW = pointOnPerim (startS - travel);
            const auto tCW  = pointOnPerim (startS + tail);
            const auto tCCW = pointOnPerim (startS - tail);
            const juce::Colour c2 = PinkXP::accent2;

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                    y2ktoy::drawPixelBresenhamRect (g, box, accent, fade * 0.45f, 2, false);
                    y2ktoy::drawPixelHudPip (g, pCW.x, pCW.y, accent, PinkXP::ink, fade, 3);
                    y2ktoy::drawPixelHudPip (g, pCCW.x, pCCW.y, c2, PinkXP::ink, fade, 3);
                    break;
                case y2ktoy::ToySkin::chrome:
                    y2ktoy::drawChromeBevelShutter (g, box, 4.0f, accent, fade * 0.80f);
                    y2ktoy::drawChromeStarGlint (g, pCW.x, pCW.y, 6.0f, simT * 6.0f, accent, fade);
                    y2ktoy::drawChromeBallBearing (g, pCCW.x, pCCW.y, 3.2f, c2, fade);
                    break;
                case y2ktoy::ToySkin::modern:
                    g.setColour (accent.withAlpha (0.85f * fade));
                    g.drawRect (box, 1.0f);
                    y2ktoy::drawModernReticle (g, pCW.x, pCW.y, 3.6f, accent, fade);
                    y2ktoy::drawModernReticle (g, pCCW.x, pCCW.y, 3.6f, c2, fade);
                    break;
                case y2ktoy::ToySkin::glass:
                    y2ktoy::drawGlassPrismEdge (g, tCW, pCW, accent, c2, fade, 1.3f);
                    y2ktoy::drawGlassPrismEdge (g, tCCW, pCCW, c2, accent, fade * 0.82f, 1.2f);
                    y2ktoy::drawGlassBuoyantBubble (g, pCW.x, pCW.y, 3.8f, accent, fade);
                    y2ktoy::drawGlassBuoyantBubble (g, pCCW.x, pCCW.y, 3.4f, c2, fade);
                    break;
                case y2ktoy::ToySkin::neon:
                {
                    // True corner-hugging bent neon border tubes + chamfered holo-brackets
                    buildPerimArc (pathCW,  startS + tail, startS + travel, 8);
                    buildPerimArc (pathCCW, startS - tail, startS - travel, 8);
                    y2ktoy::drawNeonHoloBrackets (g, box, 7.0f, accent, c2, fade * 0.72f);
                    y2ktoy::drawNeonTubePath (g, pathCW,  accent, c2, fade, 0.88f);
                    y2ktoy::drawNeonTubePath (g, pathCCW, c2, accent, fade, 0.88f);
                    y2ktoy::drawNeonCoreGlow (g, pCW.x, pCW.y, 3.1f, accent, fade);
                    y2ktoy::drawNeonCoreGlow (g, pCCW.x, pCCW.y, 3.1f, c2, fade);
                    break;
                }
                case y2ktoy::ToySkin::crt:
                    y2ktoy::drawCrtGraticule (g, pCW.x, pCW.y, 5.5f, accent, fade, 2);
                    y2ktoy::drawCrtGraticule (g, pCCW.x, pCCW.y, 5.5f, c2, fade, 2);
                    g.setColour (accent.withAlpha (0.55f * fade));
                    g.drawRect (box, 1.0f);
                    break;
            }
        }

        juce::Rectangle<float> getBounds() const override { return box.expanded (7.0f); }
    };

    // ==========================================================
    // 3) Dynamics DR Compressor Clamp [ ] × 6 Skins (Zero Center Text Occlusion)
    // ==========================================================
    struct CompressorClampActor final : public ToyActor
    {
        juce::Rectangle<float> cell;
        y2ktoy::ToySkin        skin = y2ktoy::ToySkin::pinkXP;
        float                  simT = 0.0f;

        CompressorClampActor (juce::Rectangle<float> cr, juce::Point<float>)
            : cell (cr.reduced (2.0f)),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.15f;
            if (cell.getWidth() < 12.0f || cell.getHeight() < 10.0f)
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

            const float squeeze = (skin == y2ktoy::ToySkin::modern)
                                      ? std::abs (y2ktoy::dampedSpringDisplacement (simT, 16.0f, 0.52f))
                                      : (std::sin (juce::jmin (1.0f, simT * 3.2f) * kPi) * std::exp (-2.2f * simT));
            if (PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin()))
            {
                // Squeeze from both ends of the side rails, clear of the live
                // reading, its unit and the label at every animation phase.
                const float dy = 1.f + cell.getHeight() * .28f * juce::jlimit (0.f, 1.f, squeeze);
                const float top = cell.getY() + dy, bottom = cell.getBottom() - dy;
                for (bool right : {false, true})
                {
                    const float x = right ? cell.getRight() + 1.f : cell.getX() - 2.f;
                    const auto c = right ? PinkXP::accent2 : PinkXP::sel;
                    y2ktoy::drawPixelBresenhamLine (g, {x,top}, {x,bottom}, c, fade, 2, 64);
                    g.setColour (c.withAlpha (fade));
                    for (auto y : {top,bottom})
                        g.fillRect (juce::roundToInt (x)-1, juce::roundToInt (y)-1, 3, 3);
                }
                return;
            }

            const float maxInset = juce::jmin (14.0f, cell.getWidth() * 0.20f);
            float inset = maxInset * juce::jlimit (0.0f, 1.0f, squeeze);
            if (skin == y2ktoy::ToySkin::pinkXP)
                inset = std::round (inset);

            const float xL  = cell.getX() + 2.0f + inset;
            const float xR  = cell.getRight() - 2.0f - inset;
            const float yT  = cell.getY() + 3.0f;
            const float yB  = cell.getBottom() - 3.0f;
            const float arm = juce::jmin (8.0f, cell.getWidth() * 0.14f);
            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                    y2ktoy::drawPixelBresenhamLine (g, { xL + arm, yT }, { xL, yT }, c1, fade, 2, 16);
                    y2ktoy::drawPixelBresenhamLine (g, { xL, yT },       { xL, yB }, c1, fade, 2, 48);
                    y2ktoy::drawPixelBresenhamLine (g, { xL, yB },       { xL + arm, yB }, c1, fade, 2, 16);
                    y2ktoy::drawPixelBresenhamLine (g, { xR - arm, yT }, { xR, yT }, c2, fade, 2, 16);
                    y2ktoy::drawPixelBresenhamLine (g, { xR, yT },       { xR, yB }, c2, fade, 2, 48);
                    y2ktoy::drawPixelBresenhamLine (g, { xR, yB },       { xR - arm, yB }, c2, fade, 2, 16);
                    break;
                case y2ktoy::ToySkin::chrome:
                    y2ktoy::drawChromeBlade (g, { xL, yT }, { xL, yB }, 2.4f, c1, fade);
                    y2ktoy::drawChromeBlade (g, { xR, yT }, { xR, yB }, 2.4f, c2, fade);
                    y2ktoy::drawChromeBallBearing (g, xL, (yT + yB) * 0.5f, 3.0f, c1, fade);
                    y2ktoy::drawChromeBallBearing (g, xR, (yT + yB) * 0.5f, 3.0f, c2, fade);
                    break;
                case y2ktoy::ToySkin::modern:
                    y2ktoy::drawModernVernierCaliper (g, cell.getCentreX(), yT + 2.0f,
                                                      juce::jmax (4.0f, (xR - xL) * 0.5f), true, c1, fade, 6);
                    g.setColour (c2.withAlpha (0.85f * fade));
                    g.drawLine (xL, yT, xL, yB, 1.25f);
                    g.drawLine (xR, yT, xR, yB, 1.25f);
                    break;
                case y2ktoy::ToySkin::glass:
                    y2ktoy::drawGlassPrismEdge (g, { xL, yT }, { xL, yB }, c1, c2, fade, 1.4f);
                    y2ktoy::drawGlassPrismEdge (g, { xR, yT }, { xR, yB }, c2, c1, fade, 1.4f);
                    y2ktoy::drawGlassBuoyantBubble (g, xL + 2.0f, (yT + yB) * 0.5f - simT * 10.0f, 3.2f, c1, fade);
                    y2ktoy::drawGlassBuoyantBubble (g, xR - 2.0f, (yT + yB) * 0.5f - simT * 10.0f, 3.2f, c2, fade);
                    break;
                case y2ktoy::ToySkin::neon:
                {
                    const juce::Rectangle<float> squeezeBox (xL, yT, juce::jmax (6.0f, xR - xL), juce::jmax (6.0f, yB - yT));
                    y2ktoy::drawNeonHoloBrackets (g, squeezeBox, arm * 1.25f, c1, c2, fade);
                    y2ktoy::drawNeonGlassTube (g, { xL, yT + 4.0f }, { xL, yB - 4.0f }, c1, c2, fade * 0.90f, 0.85f);
                    y2ktoy::drawNeonGlassTube (g, { xR, yT + 4.0f }, { xR, yB - 4.0f }, c2, c1, fade * 0.90f, 0.85f);
                    break;
                }
                case y2ktoy::ToySkin::crt:
                    y2ktoy::drawCrtScanlineBar (g, { xL - 1.0f, yT, 3.0f, juce::jmax (4.0f, yB - yT) }, c1, fade, 2);
                    y2ktoy::drawCrtScanlineBar (g, { xR - 2.0f, yT, 3.0f, juce::jmax (4.0f, yB - yT) }, c2, fade, 2);
                    break;
            }
        }

        juce::Rectangle<float> getBounds() const override { return cell.expanded (5.0f); }
    };

    // ==========================================================
    // 4) Dynamics Crest Curve Surfer × 6 Skins
    // ==========================================================
    struct CrestSurferActor final : public ToyActor
    {
        static constexpr int kBins = 96;

        juce::Rectangle<int>     plot;
        juce::Rectangle<float>   inner;
        std::array<float, kBins> curveY {};
        float                    xL = 0.0f, xR = 0.0f, originX = 0.0f, spd = 180.0f;
        y2ktoy::ToySkin          skin = y2ktoy::ToySkin::pinkXP;
        juce::Path               pathL;
        juce::Path               pathR;

        CrestSurferActor (juce::Point<float> cp, juce::Rectangle<int> pr, const std::vector<float>& prof)
            : plot (pr),
              inner (pr.reduced (2).toFloat()),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.35f;
            if (inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }
            pathL.preallocateSpace (64);
            pathR.preallocateSpace (64);

            const float cy = inner.getCentreY();
            const int srcN = (int) prof.size();
            for (int i = 0; i < kBins; ++i)
            {
                float y = cy;
                if (srcN > 1)
                {
                    const float f = (float) i / (float) (kBins - 1) * (float) (srcN - 1);
                    const int i0 = juce::jlimit (0, srcN - 1, (int) f);
                    const int i1 = juce::jmin (srcN - 1, i0 + 1);
                    const float a = y2ktoy::clampFinite (prof[(size_t) i0], inner.getY(), inner.getBottom(), cy);
                    const float b = y2ktoy::clampFinite (prof[(size_t) i1], inner.getY(), inner.getBottom(), cy);
                    y = a + (b - a) * (f - (float) i0);
                }
                curveY[(size_t) i] = y;
            }
            originX = y2ktoy::clampFinite (cp.x, inner.getX() + 2.0f, inner.getRight() - 2.0f, inner.getCentreX());
            xL = originX;
            xR = originX;
            spd = juce::jlimit (130.0f, 360.0f, inner.getWidth() * 0.90f);
        }

        float sampleY (float x) const noexcept
        {
            const float u = juce::jlimit (0.0f, 1.0f, (x - inner.getX()) / juce::jmax (1.0f, inner.getWidth()));
            const float f = u * (float) (kBins - 1);
            const int i0 = juce::jlimit (0, kBins - 1, (int) f);
            const int i1 = juce::jmin (kBins - 1, i0 + 1);
            return curveY[(size_t) i0] + (curveY[(size_t) i1] - curveY[(size_t) i0]) * (f - (float) i0);
        }

        void buildCurveTrail (juce::Path& dst, float xHead, float xTail, int segs = 10) const
        {
            dst.clear();
            for (int i = 0; i <= segs; ++i)
            {
                const float u = (float) i / (float) segs;
                const float x = xTail + (xHead - xTail) * u;
                const float y = sampleY (x);
                if (i == 0) dst.startNewSubPath (x, y);
                else        dst.lineTo (x, y);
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
            xL = juce::jmax (inner.getX(), xL - spd * dt);
            xR = juce::jmin (inner.getRight(), xR + spd * dt);
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f));
            if (fade <= 0.01f)
                return;

            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (plot);

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const juce::Point<float> pL (xL, sampleY (xL));
            const juce::Point<float> pR (xR, sampleY (xR));
            const float tailL = juce::jmin (originX, xL + 36.0f);
            const float tailR = juce::jmax (originX, xR - 36.0f);

            if (skin == y2ktoy::ToySkin::neon)
            {
                buildCurveTrail (pathL, xL, tailL, 10);
                buildCurveTrail (pathR, xR, tailR, 10);
                y2ktoy::drawNeonTubePath (g, pathL, c1, c2, fade * 0.92f, 0.88f);
                y2ktoy::drawNeonTubePath (g, pathR, c2, c1, fade * 0.92f, 0.88f);
                y2ktoy::drawNeonCoreGlow (g, pL.x, pL.y, 3.4f, c1, fade);
                y2ktoy::drawNeonCoreGlow (g, pR.x, pR.y, 3.4f, c2, fade);
            }
            else
            {
                const juce::Point<float> pLPrev (tailL, sampleY (tailL));
                const juce::Point<float> pRPrev (tailR, sampleY (tailR));
                y2ktoy::drawSkinSegment (g, skin, pLPrev, pL, c1, c2, fade * 0.85f, 0x11A3u);
                y2ktoy::drawSkinSegment (g, skin, pRPrev, pR, c2, c1, fade * 0.85f, 0x22B4u);
                y2ktoy::drawSkinNode (g, skin, pL.x, pL.y, 3.8f, c1, fade, age * 4.5f);
                y2ktoy::drawSkinNode (g, skin, pR.x, pR.y, 3.8f, c2, fade, -age * 4.5f);
            }
        }

        juce::Rectangle<float> getBounds() const override { return plot.toFloat(); }
    };

    // ==========================================================
    // 5) VU Horizontal Studio Bar Flick / Minimal Tape / Mirror Ripple / LED Chase / Clip LED × 6 Skins
    // ==========================================================
    struct SliderFlickActor final : public ToyActor
    {
        float           top = 0.0f, bottom = 20.0f, startX = 0.0f, restX = 0.0f, curX = 0.0f, velX = 0.0f;
        y2ktoy::ToySkin skin = y2ktoy::ToySkin::pinkXP;

        SliderFlickActor (float t, float b, float cx, float rx)
            : top (t), bottom (juce::jmax (t + 4.0f, b)), startX (cx), restX (rx), curX (cx),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.25f;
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
                velX += ((restX - curX) * 190.0f - velX * 6.5f) * dt;
                curX += velX * dt;
            }
            else
            {
                const float z = (skin == y2ktoy::ToySkin::modern) ? 0.72f : 0.36f;
                curX = restX + (startX - restX) * y2ktoy::dampedSpringDisplacement (age, 17.5f, z);
            }
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.68f) / (ttl * 0.32f));
            if (fade <= 0.01f)
                return;
            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const float cy = (top + bottom) * 0.5f;

            if (skin == y2ktoy::ToySkin::neon)
            {
                y2ktoy::drawNeonGlassTube (g, { restX, cy }, { curX, cy }, c2, c1, fade * 0.75f, 0.80f);
                y2ktoy::drawNeonGlassTube (g, { curX, top }, { curX, bottom }, c1, c2, fade, 0.94f);
                y2ktoy::drawNeonChevronPair (g, curX, cy, 7.0f, 0.0f, c1, c2, fade * 0.82f);
                y2ktoy::drawNeonCoreGlow (g, curX, cy, 3.2f, c1, fade);
            }
            else
            {
                y2ktoy::drawSkinSegment (g, skin, { restX, cy }, { curX, cy }, c2, c1, fade * 0.72f, 0x55F1u);
                y2ktoy::drawSkinSegment (g, skin, { curX, top }, { curX, bottom }, c1, c2, fade, 0x66F2u);
                y2ktoy::drawSkinNode (g, skin, curX, cy, 3.6f, c1, fade, age * 4.0f);
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            const float lo = juce::jmin (startX, juce::jmin (restX, curX)) - 18.0f;
            const float hi = juce::jmax (startX, juce::jmax (restX, curX)) + 18.0f;
            return { lo, top - 8.0f, juce::jmax (8.0f, hi - lo), (bottom - top) + 16.0f };
        }
    };

    struct LedChaseActor final : public ToyActor
    {
        static constexpr int kMaxCols = 64;

        std::array<juce::Rectangle<float>, kMaxCols> cols {};
        std::array<juce::Colour, kMaxCols>           colours {};
        int             count    = 0;
        float           capDir   = -1.0f;
        float           capY     = 0.0f, capV = 0.0f, capRest = 0.0f;
        bool            launched = false;
        y2ktoy::ToySkin skin     = y2ktoy::ToySkin::pinkXP;
        juce::Rectangle<float> unionBounds {};

        LedChaseActor (std::vector<juce::Rectangle<float>> c, std::vector<juce::Colour> col, float d)
            : capDir (d < 0.0f ? -1.0f : 1.0f),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.45f;
            count = juce::jmin ((int) c.size(), kMaxCols);
            if (count <= 0)
            {
                alive = false;
                return;
            }
            y2ktoy::SkinBoundsAccum b;
            for (int i = 0; i < count; ++i)
            {
                cols[(size_t) i]    = c[(size_t) i];
                colours[(size_t) i] = (i < (int) col.size()) ? col[(size_t) i] : PinkXP::sel;
                b.includeRect (cols[(size_t) i], 28.0f);
            }
            unionBounds = { b.minX, b.minY, b.maxX - b.minX, b.maxY - b.minY };
            const auto& topRc = cols[(size_t) (count - 1)];
            capRest = (capDir < 0.0f) ? (topRc.getY() - 4.0f) : (topRc.getBottom() + 2.0f);
            capY    = capRest;
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            if (! launched && age >= 0.24f)
            {
                launched = true;
                capV = capDir * 210.0f;
            }
            if (launched)
            {
                capV -= capDir * 780.0f * dt;
                capY += capV * dt;
                const bool hitBack = (capDir < 0.0f) ? (capY >= capRest) : (capY <= capRest);
                if (hitBack)
                {
                    capY = capRest;
                    capV = -capV * 0.36f;
                }
            }
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, (age - ttl * 0.70f) / (ttl * 0.30f));
            if (fade <= 0.01f || count <= 0)
                return;

            const int lit = juce::jlimit (1, count, 1 + (int) ((age / 0.24f) * (float) count));
            for (int i = 0; i < lit; ++i)
            {
                const auto& rc = cols[(size_t) i];
                const auto col = colours[(size_t) i];
                const float cellFade = fade * (0.45f + 0.55f * ((float) (i + 1) / (float) lit));
                switch (skin)
                {
                    case y2ktoy::ToySkin::pinkXP:
                        y2ktoy::drawPixelBresenhamRect (g, rc, col, cellFade, 1, false);
                        break;
                    case y2ktoy::ToySkin::chrome:
                        g.setColour (col.interpolatedWith (PinkXP::hl, 0.45f).withAlpha (0.72f * cellFade));
                        g.fillRect (rc);
                        break;
                    case y2ktoy::ToySkin::modern:
                        g.setColour (col.withAlpha (0.85f * cellFade));
                        g.drawRect (rc, 1.0f);
                        break;
                    case y2ktoy::ToySkin::glass:
                        y2ktoy::drawGlassBuoyantBubble (g, rc.getCentreX(), rc.getCentreY(),
                                                        juce::jmin (rc.getWidth(), rc.getHeight()) * 0.48f, col, cellFade);
                        break;
                    case y2ktoy::ToySkin::neon:
                        g.setColour (col.withAlpha (0.30f * cellFade));
                        g.fillRect (rc.expanded (1.4f));
                        g.setColour (col.withAlpha (0.88f * cellFade));
                        g.drawRect (rc, 1.0f);
                        g.setColour (juce::Colours::white.withAlpha (0.90f * cellFade));
                        g.fillRect (rc.reduced (juce::jmin (1.2f, rc.getWidth() * 0.25f),
                                                juce::jmin (1.2f, rc.getHeight() * 0.25f)));
                        break;
                    case y2ktoy::ToySkin::crt:
                        y2ktoy::drawCrtScanlineBar (g, rc, col, cellFade, 2);
                        break;
                }
            }

            const auto& topRc = cols[(size_t) (count - 1)];
            const auto  topCol = colours[(size_t) (count - 1)];
            if (skin == y2ktoy::ToySkin::neon)
            {
                y2ktoy::drawNeonHoloBrackets (g, { topRc.getCentreX() - 7.0f, capY - 6.0f, 14.0f, 12.0f },
                                              4.0f, topCol, PinkXP::accent2, fade * 0.85f);
                y2ktoy::drawNeonCoreGlow (g, topRc.getCentreX(), capY, 3.3f, topCol, fade);
            }
            else
            {
                y2ktoy::drawSkinNode (g, skin, topRc.getCentreX(), capY, 3.5f, topCol, fade, age * 5.0f);
            }
        }

        juce::Rectangle<float> getBounds() const override { return unionBounds; }
    };

    struct MeasureTapeActor final : public ToyActor
    {
        float           lineY = 0.0f, fromX = 0.0f, toX = 0.0f;
        juce::String    label;
        y2ktoy::ToySkin skin = y2ktoy::ToySkin::pinkXP;
        float           simT = 0.0f;

        MeasureTapeActor (float ly, float fx, float tx, const juce::String& lbl)
            : lineY (ly), fromX (fx), toX (tx), label (lbl),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.30f;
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

            const float retract = (simT < 0.72f) ? 1.0f : juce::jlimit (0.0f, 1.0f, 1.0f - (simT - 0.72f) / (ttl - 0.72f));
            const float curToX  = fromX + (toX - fromX) * retract;
            const float midX    = (fromX + curToX) * 0.5f;
            const float halfSp  = juce::jmax (3.0f, std::abs (curToX - fromX) * 0.5f);
            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;

            if (skin == y2ktoy::ToySkin::modern)
            {
                y2ktoy::drawModernVernierCaliper (g, midX, lineY, halfSp, true, c1, fade, 6);
                y2ktoy::drawModernReticle (g, curToX, lineY, 3.4f, c2, fade);
            }
            else if (skin == y2ktoy::ToySkin::neon)
            {
                y2ktoy::drawNeonGlassTube (g, { fromX, lineY }, { curToX, lineY }, c1, c2, fade, 0.88f);
                y2ktoy::drawNeonChevronPair (g, midX, lineY, juce::jmax (4.0f, halfSp * 0.75f), 0.0f, c1, c2, fade * 0.82f);
                y2ktoy::drawNeonCoreGlow (g, curToX, lineY, 3.1f, c2, fade);
            }
            else
            {
                y2ktoy::drawSkinSegment (g, skin, { fromX, lineY }, { curToX, lineY }, c1, c2, fade, 0x88C1u);
                y2ktoy::drawSkinNode (g, skin, curToX, lineY, 3.2f, c2, fade, simT * 4.0f);
            }

            if (label.isNotEmpty() && halfSp >= 8.0f)
            {
                const juce::Rectangle<int> lblRc (juce::roundToInt (midX) - 36, juce::roundToInt (lineY) - 18, 72, 13);
                y2ktoy::drawInstrumentTag (g, skin, label, lblRc, juce::Justification::centred,
                                           PinkXP::ink.withAlpha (0.90f * fade), fade);
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            const float lo = juce::jmin (fromX, toX) - 44.0f;
            const float hi = juce::jmax (fromX, toX) + 44.0f;
            return { lo, lineY - 24.0f, juce::jmax (16.0f, hi - lo), 42.0f };
        }
    };

    struct MirrorRippleActor final : public ToyActor
    {
        float           cx = 0.0f, spineY = 0.0f, top = 0.0f, bottom = 0.0f, xMin = 0.0f, xMax = 0.0f;
        y2ktoy::ToySkin skin = y2ktoy::ToySkin::pinkXP;
        float           simT = 0.0f;

        MirrorRippleActor (float x, float sy, float t, float b, float xmin, float xmax)
            : cx (x), spineY (sy), top (t), bottom (b), xMin (xmin), xMax (xmax),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.25f;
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

            const juce::Rectangle<int> clip ((int) std::floor (xMin), (int) std::floor (top),
                                             juce::jmax (4, (int) std::ceil (xMax - xMin)),
                                             juce::jmax (4, (int) std::ceil (bottom - top)));
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (clip);

            const juce::Colour c1 = PinkXP::sel;
            const juce::Colour c2 = PinkXP::accent2;
            const float maxV = juce::jmax (6.0f, (bottom - top) * 0.48f);
            for (int r = 0; r < 3; ++r)
            {
                const float rad = juce::jmin (maxV, 5.0f + simT * 78.0f + (float) r * 11.0f);
                const float rf  = fade * (1.0f - (float) r * 0.28f);
                y2ktoy::drawSkinShockRing (g, skin, cx, spineY, rad, (r & 1) ? c2 : c1, c2, rf, simT * 2.5f);
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            return { xMin, top, juce::jmax (4.0f, xMax - xMin), juce::jmax (4.0f, bottom - top) };
        }
    };

    struct DiscoLedActor final : public ToyActor
    {
        juce::Rectangle<float> led;
        y2ktoy::ToySkin        skin = y2ktoy::ToySkin::pinkXP;
        float                  simT = 0.0f;

        explicit DiscoLedActor (juce::Rectangle<float> area)
            : led (area),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.05f;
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
            const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, age / ttl);
            if (fade <= 0.01f)
                return;
            const auto c = led.getCentre();
            const float r0 = juce::jmax (3.0f, led.getWidth() * 0.5f);
            y2ktoy::drawSkinShockRing (g, skin, c.x, c.y, r0 + simT * 22.0f, PinkXP::sel, PinkXP::accent2, fade, simT * 4.5f);
            y2ktoy::drawSkinNode (g, skin, c.x, c.y, r0 * 0.85f, PinkXP::accent2, fade, simT * 6.0f);
        }

        juce::Rectangle<float> getBounds() const override { return led.expanded (26.0f); }
    };

    // ==========================================================
    // 6) RecorderModule —— Tape-Reel & Signal Capture Deck × 6 Skins
    // ==========================================================
    struct RecorderToyActor final : public ToyActor
    {
        juce::Rectangle<int> deck;
        juce::Point<float>   clickPt;
        int                  zoneKind    = 1;
        bool                 isRecording = false;
        y2ktoy::ToySkin      skin        = y2ktoy::ToySkin::pinkXP;
        float                simT        = 0.0f;

        RecorderToyActor (juce::Point<float> cp, juce::Rectangle<int> dr, int zk, bool rec)
            : deck (dr),
              clickPt (cp),
              zoneKind (zk),
              isRecording (rec),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.25f;
            if (dr.getWidth() < 12 || dr.getHeight() < 12)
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
            g.reduceClipRegion (deck);

            const juce::Colour recCol = isRecording ? juce::Colour (0xffe8403c) : PinkXP::sel;
            const juce::Colour c2     = PinkXP::accent2;
            const float reelSpan      = juce::jmin (26.0f, deck.getWidth() * 0.18f);
            const float reelR         = juce::jlimit (6.0f, 16.0f, reelSpan * 0.55f);
            const float rot           = simT * (isRecording ? 7.5f : 4.2f);
            const juce::Point<float> rL (clickPt.x - reelSpan, clickPt.y);
            const juce::Point<float> rR (clickPt.x + reelSpan, clickPt.y);

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                {
                    y2ktoy::drawPixelBresenhamOctagon (g, rL.x, rL.y, reelR, recCol, fade, 2);
                    y2ktoy::drawPixelBresenhamOctagon (g, rR.x, rR.y, reelR, c2, fade, 2);
                    y2ktoy::drawPixelBresenhamLine (g, { rL.x, rL.y - reelR }, { rR.x, rR.y - reelR }, recCol, fade * 0.90f, 2, 44);
                    y2ktoy::drawPixelHudPip (g, rL.x + std::cos (rot) * reelR * 0.55f,
                                             rL.y + std::sin (rot) * reelR * 0.55f, recCol, PinkXP::ink, fade, 2);
                    y2ktoy::drawPixelHudPip (g, rR.x + std::cos (rot) * reelR * 0.55f,
                                             rR.y + std::sin (rot) * reelR * 0.55f, c2, PinkXP::ink, fade, 2);
                    break;
                }
                case y2ktoy::ToySkin::chrome:
                {
                    y2ktoy::drawChromeBallBearing (g, rL.x, rL.y, reelR * 0.58f, recCol, fade);
                    y2ktoy::drawChromeBallBearing (g, rR.x, rR.y, reelR * 0.58f, c2, fade);
                    for (int sp = 0; sp < 3; ++sp)
                    {
                        const float a = rot + (float) sp * (kTwoPi / 3.0f);
                        y2ktoy::drawChromeBlade (g, rL, { rL.x + std::cos (a) * reelR, rL.y + std::sin (a) * reelR }, 1.8f, recCol, fade);
                        y2ktoy::drawChromeBlade (g, rR, { rR.x + std::cos (a) * reelR, rR.y + std::sin (a) * reelR }, 1.8f, c2, fade);
                    }
                    break;
                }
                case y2ktoy::ToySkin::modern:
                {
                    const float span = reelSpan + simT * 24.0f;
                    y2ktoy::drawModernVernierCaliper (g, clickPt.x, clickPt.y, span, true, recCol, fade, 6);
                    y2ktoy::drawModernDampedArc (g, clickPt.x, clickPt.y, reelR * 1.15f, rot, rot + 2.2f, c2, fade, 1.25f);
                    break;
                }
                case y2ktoy::ToySkin::glass:
                {
                    y2ktoy::drawGlassCausticRing (g, clickPt.x, clickPt.y, reelR + simT * 22.0f,
                                                  (reelR + simT * 22.0f) * 0.68f, rot * 0.35f, recCol, fade);
                    y2ktoy::drawGlassBuoyantBubble (g, rL.x, rL.y - simT * 16.0f, reelR * 0.52f, recCol, fade);
                    y2ktoy::drawGlassBuoyantBubble (g, rR.x, rR.y - simT * 20.0f, reelR * 0.45f, c2, fade);
                    break;
                }
                case y2ktoy::ToySkin::neon:
                {
                    // Synthwave cyber-deck dual bent neon glass tape reels + tensioned neon tape ribbon + holo tape-head
                    y2ktoy::drawNeonTubeRing (g, rL.x, rL.y, reelR, reelR, rot, recCol, c2, fade, 0.85f);
                    y2ktoy::drawNeonTubeRing (g, rR.x, rR.y, reelR, reelR, -rot, c2, recCol, fade, 0.85f);
                    y2ktoy::drawNeonGlassTube (g, { rL.x, rL.y - reelR }, { rR.x, rR.y - reelR }, recCol, c2, fade * 0.90f, 0.80f);
                    y2ktoy::drawNeonHoloBrackets (g, { clickPt.x - 8.0f, clickPt.y - reelR - 4.0f, 16.0f, reelR * 2.0f + 8.0f },
                                                  4.5f, recCol, c2, fade * 0.82f);
                    y2ktoy::drawNeonCoreGlow (g, rL.x, rL.y, 2.8f, recCol, fade);
                    y2ktoy::drawNeonCoreGlow (g, rR.x, rR.y, 2.8f, c2, fade);
                    break;
                }
                case y2ktoy::ToySkin::crt:
                {
                    const juce::Point<float> tip (clickPt.x + std::cos (rot) * reelR * 1.4f,
                                                  clickPt.y + std::sin (rot) * reelR * 1.4f);
                    const juce::Point<float> lag (clickPt.x + std::cos (rot - 0.45f) * reelR * 1.4f,
                                                  clickPt.y + std::sin (rot - 0.45f) * reelR * 1.4f);
                    y2ktoy::drawCrtPhosphorSweep (g, clickPt, tip, lag, recCol, fade);
                    y2ktoy::drawCrtGraticule (g, clickPt.x, clickPt.y, reelR * 1.5f, c2, fade * 0.85f, 3);
                    break;
                }
            }
            juce::ignoreUnused (zoneKind);
        }

        juce::Rectangle<float> getBounds() const override { return deck.toFloat(); }
    };
} // namespace

std::unique_ptr<ToyActor> makeMeterBarLaunchActor (juce::Rectangle<float> barRect,
                                                   float clickY,
                                                   juce::Colour accentColour)
{
    return std::make_unique<MeterBarLaunchActor> (barRect, clickY, accentColour);
}

std::unique_ptr<ToyActor> makePerimeterSweepActor (juce::Rectangle<float> boxRect,
                                                   juce::Point<float> clickPos,
                                                   juce::Colour accentColour)
{
    return std::make_unique<PerimeterSweepActor> (boxRect, clickPos, accentColour);
}

std::unique_ptr<ToyActor> makeCompressorClampActor (juce::Rectangle<float> cellRect,
                                                    juce::Point<float> clickPos)
{
    return std::make_unique<CompressorClampActor> (cellRect, clickPos);
}

std::unique_ptr<ToyActor> makeCrestSurferActor (juce::Point<float> clickPos,
                                                juce::Rectangle<int> plotRect,
                                                const std::vector<float>& curveY)
{
    return std::make_unique<CrestSurferActor> (clickPos, plotRect, curveY);
}

std::unique_ptr<ToyActor> makeSliderFlickActor (float top, float bottom, float clickX, float restX)
{
    return std::make_unique<SliderFlickActor> (top, bottom, clickX, restX);
}

std::unique_ptr<ToyActor> makeLedChaseActor (std::vector<juce::Rectangle<float>> cols,
                                             std::vector<juce::Colour> colours,
                                             float capDir)
{
    return std::make_unique<LedChaseActor> (std::move (cols), std::move (colours), capDir);
}

std::unique_ptr<ToyActor> makeMeasureTapeActor (float lineY, float fromX, float toX, const juce::String& label)
{
    return std::make_unique<MeasureTapeActor> (lineY, fromX, toX, label);
}

std::unique_ptr<ToyActor> makeMirrorRippleActor (float x, float spineY, float top, float bottom,
                                                 float xMin, float xMax)
{
    return std::make_unique<MirrorRippleActor> (x, spineY, top, bottom, xMin, xMax);
}

std::unique_ptr<ToyActor> makeDiscoLedActor (juce::Rectangle<float> ledArea)
{
    return std::make_unique<DiscoLedActor> (ledArea);
}

std::unique_ptr<ToyActor> makeRecorderToyActor (juce::Point<float> clickPos,
                                                juce::Rectangle<int> deckRect,
                                                int zoneKind,
                                                bool isRecording)
{
    return std::make_unique<RecorderToyActor> (clickPos, deckRect, zoneKind, isRecording);
}
