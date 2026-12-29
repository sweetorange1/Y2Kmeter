#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_WaveOsc.cpp —— WovenScope & Waveform × 6-Skin Click FX
//
//   1) WovenScope (makeWovenScopeToyActor):
//      zoneKind 0 = Left Solid Waveform History Envelope [topY, botY]
//      zoneKind 1 = Right 3D Woven Harmonic Braid [strandY]
//      - pinkXP : Full-60/240fps smooth 1px pixel loom shuttle + dither bars
//      - chrome : Dual CNC metallic shear blades + orbiting chrome spheres
//      - modern : Damped Vernier dynamic-range brackets + harmonic reticles
//      - glass  : Prismatic acoustic meniscus + buoyant crystal bubbles
//      - neon   : Bent neon glass envelope tubes + holo AR brackets & chevrons
//      - crt    : Tektronix storage-tube scanline curtain + Z-beam sweep
//
//   2) Waveform (makeWaveformShockActor):
//      - pinkXP : Full-60/240fps smooth 1px arcade envelope runners + dither
//      - chrome : Brushed chrome bevel jaws gliding along upper/lower peaks
//      - modern : Graduated Vernier transient calipers + spring spine
//      - glass  : Refractive RGB prism crests + rising buoyant bubbles
//      - neon   : Bent neon glass crest sign tubes + Tron lightcycle runners
//      - crt    : 2px-scanline P31 phosphor persistence wave + graticule
// ==========================================================

namespace
{
    using y2ktoy::ToySkin;
    using y2ktoy::SkinBoundsAccum;

    struct WaveBubble
    {
        float x = 0.0f, y = 0.0f;
        float vx = 0.0f, vy = 0.0f;
        float life = 0.0f, maxLife = 0.7f;
        bool  alt = false;
    };

    template <size_t N>
    void resampleProfile (const std::vector<float>& src, std::array<float, N>& dst,
                          float lo, float hi, float fallback) noexcept
    {
        const int srcN = (int) src.size();
        for (size_t i = 0; i < N; ++i)
        {
            float v = fallback;
            if (srcN > 1)
            {
                const float f  = (float) i / (float) (N - 1) * (float) (srcN - 1);
                const int   i0 = juce::jlimit (0, srcN - 1, (int) f);
                const int   i1 = juce::jmin (srcN - 1, i0 + 1);
                const float a  = y2ktoy::clampFinite (src[(size_t) i0], lo, hi, fallback);
                const float b  = y2ktoy::clampFinite (src[(size_t) i1], lo, hi, fallback);
                v = a + (b - a) * (f - (float) i0);
            }
            else if (srcN == 1)
            {
                v = y2ktoy::clampFinite (src[0], lo, hi, fallback);
            }
            dst[i] = v;
        }
    }

    // ------------------------------------------------------
    // 1) WovenScope × 6 Skins (History Envelope + 3D Woven Braid)
    // ------------------------------------------------------
    struct WovenScopeToyActor final : public ToyActor
    {
        static constexpr size_t kBins    = 96;
        static constexpr int    kBubbles = 10;

        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0x2468ACE1u;
        juce::Rectangle<int>   zone;
        juce::Rectangle<float> inner;
        int                    zoneKind = 0;
        juce::Point<float>     origin;
        float                  frontL = 0.0f, frontR = 0.0f;
        float                  waveSpeed = 240.0f;
        std::array<float, kBins> topY {};
        std::array<float, kBins> botY {};
        std::array<WaveBubble, kBubbles> particles {};
        int                    particleCount = 0;
        std::function<bool()>  isSlowMo;
        float                  slowFade = 1.0f;

        WovenScopeToyActor (juce::Point<float> clickPos,
                            juce::Rectangle<int> zoneRect,
                            int kind,
                            const std::vector<float>& topOrStrand,
                            const std::vector<float>& botProfile,
                            std::function<bool()> slowMoQuery)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x770E1500u ^ (uint32_t) skin ^ (uint32_t) kind)),
              zone (zoneRect),
              inner (zoneRect.reduced (2).toFloat()),
              zoneKind (kind),
              isSlowMo (std::move (slowMoQuery))
        {
            ttl = 1.50f;
            if (inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }

            origin.x = y2ktoy::clampFinite (clickPos.x, inner.getX() + 2.0f, inner.getRight() - 2.0f, inner.getCentreX());
            origin.y = y2ktoy::clampFinite (clickPos.y, inner.getY() + 2.0f, inner.getBottom() - 2.0f, inner.getCentreY());
            frontL   = origin.x;
            frontR   = origin.x;
            waveSpeed = juce::jlimit (140.0f, 440.0f, inner.getWidth() * (skin == ToySkin::neon ? 1.15f : 0.88f));

            const float cy   = inner.getCentreY();
            const float defH = juce::jmax (4.0f, inner.getHeight() * 0.22f);

            if (! topOrStrand.empty() && ! botProfile.empty())
            {
                resampleProfile (topOrStrand, topY, inner.getY(), inner.getBottom(), cy - defH);
                resampleProfile (botProfile,  botY, inner.getY(), inner.getBottom(), cy + defH);
            }
            else if (! topOrStrand.empty())
            {
                resampleProfile (topOrStrand, topY, inner.getY(), inner.getBottom(), cy - defH * 0.5f);
                for (size_t i = 0; i < kBins; ++i)
                {
                    const float ph = (float) i * 0.26f;
                    botY[i] = juce::jlimit (inner.getY(), inner.getBottom(),
                                            cy + (cy - topY[i]) * 0.85f + std::sin (ph) * defH * 0.45f);
                }
            }
            else
            {
                for (size_t i = 0; i < kBins; ++i)
                {
                    const float u = (float) i / (float) (kBins - 1);
                    const float env = (0.45f + 0.45f * std::sin (u * 9.42f)) * defH;
                    topY[i] = cy - env;
                    botY[i] = cy + env;
                }
            }
            for (size_t i = 0; i < kBins; ++i)
                if (topY[i] > botY[i])
                    std::swap (topY[i], botY[i]);

            for (int i = 0; i < 8; ++i)
            {
                auto& p = particles[(size_t) particleCount++];
                p.x = origin.x + y2ktoy::nextRngSigned (rng) * 10.0f;
                p.y = origin.y + y2ktoy::nextRngSigned (rng) * 10.0f;
                const float ang = ((float) i / 8.0f) * juce::MathConstants<float>::twoPi;
                const float spd = 48.0f + y2ktoy::nextRngFloat01 (rng) * 72.0f;
                p.vx = std::cos (ang) * spd;
                p.vy = (skin == ToySkin::glass) ? (-40.0f - y2ktoy::nextRngFloat01 (rng) * 52.0f) : std::sin (ang) * spd;
                p.life = 0.0f;
                p.maxLife = 0.72f + y2ktoy::nextRngFloat01 (rng) * 0.45f;
                p.alt = ((i & 1) != 0);
            }
        }

        void samplePair (float px, float& outTop, float& outBot) const noexcept
        {
            const float u   = juce::jlimit (0.0f, 1.0f, (px - inner.getX()) / juce::jmax (1.0f, inner.getWidth()));
            const float f   = u * (float) (kBins - 1);
            const size_t i0 = (size_t) juce::jlimit (0, (int) kBins - 1, (int) f);
            const size_t i1 = (size_t) juce::jmin ((int) kBins - 1, (int) i0 + 1);
            const float t   = f - (float) i0;
            outTop = topY[i0] + (topY[i1] - topY[i0]) * t;
            outBot = botY[i0] + (botY[i1] - botY[i0]) * t;
        }

        void advance (float stepDt, float energy)
        {
            const float spd = waveSpeed * (1.0f + 0.28f * energy);
            frontL = juce::jmax (inner.getX(),     frontL - spd * stepDt);
            frontR = juce::jmin (inner.getRight(), frontR + spd * stepDt);

            for (int i = 0; i < particleCount;)
            {
                auto& p = particles[(size_t) i];
                p.life += stepDt;
                if (p.life >= p.maxLife)
                {
                    particles[(size_t) i] = particles[(size_t) (--particleCount)];
                    continue;
                }
                if (skin == ToySkin::glass)
                    y2ktoy::stepBuoyantBubble (p.x, p.y, p.vx, p.vy, (float) i * 1.4f, age, stepDt, -118.0f, 22.0f);
                else
                {
                    if (skin == ToySkin::pinkXP || skin == ToySkin::chrome)
                        p.vy += 320.0f * stepDt;
                    else
                        p.vx *= (1.0f - 2.4f * stepDt), p.vy *= (1.0f - 2.4f * stepDt);
                    p.x += p.vx * stepDt;
                    p.y += p.vy * stepDt;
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
            advance (effDt, juce::jlimit (0.0f, 1.0f, dir.audioEnergy()));
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float a = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl) * slowFade;
            if (a <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();

            if (zoneKind == 1)
            {
                // Right 3D Woven Harmonic Braid Zone
                if (skin == ToySkin::neon)
                {
                    const float spanX = juce::jmin (48.0f, inner.getWidth() * 0.36f) * (0.4f + 0.6f * (age / ttl));
                    const float spanY = juce::jmax (12.0f, inner.getHeight() * 0.36f);
                    juce::Path helixA, helixB;
                    for (int s = 0; s <= 24; ++s)
                    {
                        const float u = (float) s / 24.0f;
                        const float x = origin.x + (u * 2.0f - 1.0f) * spanX;
                        const float ph = age * 6.4f + u * juce::MathConstants<float>::twoPi;
                        const float yA = inner.getCentreY() + std::sin (ph) * spanY * 0.70f;
                        const float yB = inner.getCentreY() - std::sin (ph) * spanY * 0.70f;
                        if (s == 0) { helixA.startNewSubPath (x, yA); helixB.startNewSubPath (x, yB); }
                        else        { helixA.lineTo (x, yA);          helixB.lineTo (x, yB); }
                    }
                    y2ktoy::drawNeonTubePath (g, helixA, colA, colB, a * 0.88f, 0.85f);
                    y2ktoy::drawNeonTubePath (g, helixB, colB, colA, a * 0.85f, 0.85f);
                    y2ktoy::drawNeonTubeRing (g, origin.x, origin.y, 8.0f + age * 38.0f, 6.0f + age * 26.0f,
                                              age * 3.2f, colA, colB, a * 0.78f, 0.82f);
                    return;
                }

                const int strands = 5;
                const float spanY = juce::jmax (12.0f, inner.getHeight() * 0.36f);
                for (int k = 0; k < strands; ++k)
                {
                    const float ph = age * 6.2f + (float) k * (juce::MathConstants<float>::twoPi / (float) strands);
                    const float sx = origin.x + std::cos (ph) * juce::jmin (44.0f, inner.getWidth() * 0.34f) * (0.4f + 0.6f * (age / ttl));
                    const float sy = inner.getCentreY() + std::sin (ph * 1.5f) * spanY * 0.72f;
                    const auto c   = (k & 1) ? colB : colA;
                    y2ktoy::drawSkinSegment (g, skin, origin, { sx, sy }, c, colB, a * 0.78f);
                    y2ktoy::drawSkinNode (g, skin, sx, sy, 3.4f, c, a, ph);
                }
                y2ktoy::drawSkinShockRing (g, skin, origin.x, origin.y, 6.0f + age * 46.0f, colA, colB, a * 0.82f, age * 3.8f);
                return;
            }

            // Left Solid Waveform History Envelope Zone
            float tL = 0.0f, bL = 0.0f, tR = 0.0f, bR = 0.0f;
            samplePair (frontL, tL, bL);
            samplePair (frontR, tR, bR);

            switch (skin)
            {
                case ToySkin::pinkXP:
                {
                    y2ktoy::drawPixelDitherBar (g, { frontL - 4.0f, tL, 8.0f, juce::jmax (4.0f, bL - tL) }, colA, a * 0.85f, 2);
                    y2ktoy::drawPixelDitherBar (g, { frontR - 4.0f, tR, 8.0f, juce::jmax (4.0f, bR - tR) }, colB, a * 0.85f, 2);
                    y2ktoy::drawPixelBresenhamOctagon (g, origin.x, origin.y, 4.0f + age * 52.0f, colA, a * 0.72f, 2);
                    for (int i = 0; i < particleCount; ++i)
                        y2ktoy::drawPixelSpark (g, particles[(size_t) i].x, particles[(size_t) i].y,
                                                particles[(size_t) i].alt ? colB : colA,
                                                (1.0f - particles[(size_t) i].life / particles[(size_t) i].maxLife) * a, 2, true);
                    break;
                }

                case ToySkin::chrome:
                {
                    y2ktoy::drawChromeBlade (g, { frontL, tL - 3.0f }, { frontL, bL + 3.0f }, 2.6f, colA, a);
                    y2ktoy::drawChromeBlade (g, { frontR, tR - 3.0f }, { frontR, bR + 3.0f }, 2.6f, colB, a);
                    y2ktoy::drawChromeBallBearing (g, frontL, tL, 3.4f, colA, a);
                    y2ktoy::drawChromeBallBearing (g, frontL, bL, 3.4f, colA, a);
                    y2ktoy::drawChromeBallBearing (g, frontR, tR, 3.4f, colB, a);
                    y2ktoy::drawChromeBallBearing (g, frontR, bR, 3.4f, colB, a);
                    y2ktoy::drawChromeStarGlint (g, origin.x, origin.y, 8.0f * a + 3.0f, age * 6.0f, colA, a * 0.85f);
                    break;
                }

                case ToySkin::modern:
                {
                    const float spring = 1.0f - 0.30f * y2ktoy::dampedSpringDisplacement (age, 19.0f, 0.62f);
                    y2ktoy::drawModernVernierCaliper (g, frontL, (tL + bL) * 0.5f,
                                                      juce::jmax (5.0f, (bL - tL) * 0.5f * spring + 3.0f),
                                                      false, colA, a, 4);
                    y2ktoy::drawModernVernierCaliper (g, frontR, (tR + bR) * 0.5f,
                                                      juce::jmax (5.0f, (bR - tR) * 0.5f * spring + 3.0f),
                                                      false, colB, a, 4);
                    y2ktoy::drawModernReticle (g, origin.x, origin.y, 5.0f, colA, a * 0.85f);
                    break;
                }

                case ToySkin::glass:
                {
                    const float prevL = juce::jmin (origin.x, frontL + 22.0f);
                    const float prevR = juce::jmax (origin.x, frontR - 22.0f);
                    float ptL = 0.0f, pbL = 0.0f, ptR = 0.0f, pbR = 0.0f;
                    samplePair (prevL, ptL, pbL);
                    samplePair (prevR, ptR, pbR);
                    y2ktoy::drawGlassPrismEdge (g, { prevL, ptL }, { frontL, tL }, colA, colB, a, 1.4f);
                    y2ktoy::drawGlassPrismEdge (g, { prevL, pbL }, { frontL, bL }, colB, colA, a, 1.4f);
                    y2ktoy::drawGlassPrismEdge (g, { prevR, ptR }, { frontR, tR }, colA, colB, a, 1.4f);
                    y2ktoy::drawGlassPrismEdge (g, { prevR, pbR }, { frontR, bR }, colB, colA, a, 1.4f);
                    for (int i = 0; i < particleCount; ++i)
                    {
                        const auto& p = particles[(size_t) i];
                        y2ktoy::drawGlassBuoyantBubble (g, p.x, p.y, 3.6f, p.alt ? colB : colA,
                                                        (1.0f - p.life / p.maxLife) * a);
                    }
                    break;
                }

                case ToySkin::neon:
                {
                    // Smooth bent neon glass envelope tubes + holographic AR brackets + « » laser chevrons
                    if (frontR - frontL > 4.0f)
                    {
                        juce::Path tubeTop, tubeBot;
                        constexpr int kSegs = 18;
                        for (int s = 0; s <= kSegs; ++s)
                        {
                            const float sx = frontL + (frontR - frontL) * ((float) s / (float) kSegs);
                            float st = 0.0f, sb = 0.0f;
                            samplePair (sx, st, sb);
                            if (s == 0) { tubeTop.startNewSubPath (sx, st); tubeBot.startNewSubPath (sx, sb); }
                            else        { tubeTop.lineTo (sx, st);          tubeBot.lineTo (sx, sb); }
                        }
                        y2ktoy::drawNeonTubePath (g, tubeTop, colA, colB, a * 0.82f, 0.85f);
                        y2ktoy::drawNeonTubePath (g, tubeBot, colB, colA, a * 0.82f, 0.85f);
                    }
                    y2ktoy::drawNeonGlassTube (g, { frontL, tL }, { frontL, bL }, colA, colB, a, 0.88f);
                    y2ktoy::drawNeonGlassTube (g, { frontR, tR }, { frontR, bR }, colB, colA, a, 0.88f);
                    y2ktoy::drawNeonHoloBrackets (g, { frontL - 5.0f, juce::jmin (tL, tR) - 4.0f,
                                                       juce::jmax (10.0f, frontR - frontL + 10.0f),
                                                       juce::jmax (12.0f, juce::jmax (bL, bR) - juce::jmin (tL, tR) + 8.0f) },
                                                  7.0f, colA, colB, a * 0.72f);
                    break;
                }

                case ToySkin::crt:
                {
                    y2ktoy::drawCrtGraticule (g, origin.x, origin.y, 12.0f, colA, a * 0.85f, 3);
                    y2ktoy::drawCrtScanlineBar (g, { frontL - 5.0f, tL, 10.0f, juce::jmax (3.0f, bL - tL) }, colA, a * 0.84f, 2);
                    y2ktoy::drawCrtScanlineBar (g, { frontR - 5.0f, tR, 10.0f, juce::jmax (3.0f, bR - tR) }, colA, a * 0.84f, 2);
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            return zone.toFloat();
        }
    };

    // ------------------------------------------------------
    // 2) Waveform × 6 Skins (Scrolling Upper/Lower Peak Envelope)
    // ------------------------------------------------------
    struct WaveformShockActor final : public ToyActor
    {
        static constexpr size_t kBins    = 112;
        static constexpr int    kSparks  = 12;

        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0xCAFEBABEu;
        juce::Rectangle<int>   lane;
        juce::AffineTransform  toScreen;
        juce::Rectangle<float> inner;
        juce::Point<float>     origin;
        float                  frontL = 0.0f, frontR = 0.0f;
        float                  speed  = 260.0f;
        bool                   hitL   = false, hitR = false;
        std::array<float, kBins> envTop {};
        std::array<float, kBins> envBot {};
        std::array<WaveBubble, kSparks> sparks {};
        int                    sparkCount = 0;
        std::function<bool()>  isSlowMo;
        float                  slowFade = 1.0f;

        WaveformShockActor (juce::Point<float> clickPos,
                            juce::Rectangle<int> laneRect,
                            const std::vector<float>& topVec,
                            const std::vector<float>& botVec,
                            std::function<bool()> slowMoQuery,
                            juce::AffineTransform transform)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0xAAFE4400u ^ (uint32_t) skin)),
              lane (laneRect),
              toScreen (transform),
              inner (laneRect.reduced (2).toFloat()),
              isSlowMo (std::move (slowMoQuery))
        {
            ttl = 1.55f;
            if (inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
            {
                alive = false;
                return;
            }

            origin.x = y2ktoy::clampFinite (clickPos.x, inner.getX() + 2.0f, inner.getRight() - 2.0f, inner.getCentreX());
            origin.y = y2ktoy::clampFinite (clickPos.y, inner.getY() + 2.0f, inner.getBottom() - 2.0f, inner.getCentreY());
            frontL   = origin.x;
            frontR   = origin.x;
            speed    = juce::jlimit (155.0f, 480.0f, inner.getWidth() * (skin == ToySkin::neon ? 1.12f : 0.88f));

            const float cy   = inner.getCentreY();
            const float defH = juce::jmax (3.0f, inner.getHeight() * 0.20f);
            resampleProfile (topVec, envTop, inner.getY(), inner.getBottom(), cy - defH);
            resampleProfile (botVec, envBot, inner.getY(), inner.getBottom(), cy + defH);
            for (size_t i = 0; i < kBins; ++i)
                if (envTop[i] > envBot[i])
                    std::swap (envTop[i], envBot[i]);
        }

        void sampleEnv (float px, float& outT, float& outB) const noexcept
        {
            const float u   = juce::jlimit (0.0f, 1.0f, (px - inner.getX()) / juce::jmax (1.0f, inner.getWidth()));
            const float f   = u * (float) (kBins - 1);
            const size_t i0 = (size_t) juce::jlimit (0, (int) kBins - 1, (int) f);
            const size_t i1 = (size_t) juce::jmin ((int) kBins - 1, (int) i0 + 1);
            const float t   = f - (float) i0;
            outT = envTop[i0] + (envTop[i1] - envTop[i0]) * t;
            outB = envBot[i0] + (envBot[i1] - envBot[i0]) * t;
        }

        void emitEdgeBurst (float ex, float ey, float nx, bool alt)
        {
            for (int k = 0; k < 4 && sparkCount < kSparks; ++k)
            {
                auto& s = sparks[(size_t) sparkCount++];
                s.x = ex;
                s.y = ey;
                const float spd = 45.0f + y2ktoy::nextRngFloat01 (rng) * 80.0f;
                const float ang = y2ktoy::nextRngSigned (rng) * 1.1f;
                s.vx = nx * std::cos (ang) * spd;
                s.vy = (skin == ToySkin::glass) ? (-48.0f - y2ktoy::nextRngFloat01 (rng) * 44.0f)
                                                 : (std::sin (ang) * spd - 26.0f);
                s.life = 0.0f;
                s.maxLife = 0.45f + y2ktoy::nextRngFloat01 (rng) * 0.25f;
                s.alt = alt;
            }
        }

        void advance (float stepDt, float energy)
        {
            const float v = speed * (1.0f + 0.30f * energy);
            if (! hitL)
            {
                frontL -= v * stepDt;
                if (frontL <= inner.getX() + 1.0f)
                {
                    frontL = inner.getX() + 1.0f;
                    hitL = true;
                    float tY = 0.0f, bY = 0.0f;
                    sampleEnv (frontL, tY, bY);
                    emitEdgeBurst (frontL, (tY + bY) * 0.5f, 1.0f, false);
                }
            }
            if (! hitR)
            {
                frontR += v * stepDt;
                if (frontR >= inner.getRight() - 1.0f)
                {
                    frontR = inner.getRight() - 1.0f;
                    hitR = true;
                    float tY = 0.0f, bY = 0.0f;
                    sampleEnv (frontR, tY, bY);
                    emitEdgeBurst (frontR, (tY + bY) * 0.5f, -1.0f, true);
                }
            }

            if (skin == ToySkin::glass && sparkCount < kSparks && (! hitL || ! hitR) && y2ktoy::nextRngFloat01 (rng) < 0.28f)
            {
                const float bx = (y2ktoy::nextRng (rng) & 1u) ? frontL : frontR;
                float tY = 0.0f, bY = 0.0f;
                sampleEnv (bx, tY, bY);
                auto& s = sparks[(size_t) sparkCount++];
                s.x = bx;
                s.y = tY;
                s.vx = y2ktoy::nextRngSigned (rng) * 18.0f;
                s.vy = -44.0f - y2ktoy::nextRngFloat01 (rng) * 36.0f;
                s.life = 0.0f;
                s.maxLife = 0.70f;
                s.alt = (bx == frontR);
            }

            for (int i = 0; i < sparkCount;)
            {
                auto& s = sparks[(size_t) i];
                s.life += stepDt;
                if (s.life >= s.maxLife)
                {
                    sparks[(size_t) i] = sparks[(size_t) (--sparkCount)];
                    continue;
                }
                if (skin == ToySkin::glass)
                    y2ktoy::stepBuoyantBubble (s.x, s.y, s.vx, s.vy, (float) i * 1.9f, age, stepDt, -115.0f, 20.0f);
                else
                {
                    s.vy += 420.0f * stepDt;
                    s.x  += s.vx * stepDt;
                    s.y  += s.vy * stepDt;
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
            advance (effDt, juce::jlimit (0.0f, 1.0f, dir.audioEnergy()));
        }

        void paintWaveSide (juce::Graphics& g, float frontX, float dirSign, juce::Colour col, juce::Colour altCol, float a) const
        {
            const float tailSpan = juce::jmin (52.0f, std::abs (frontX - origin.x));
            float t0 = 0.0f, b0 = 0.0f;
            sampleEnv (frontX, t0, b0);

            switch (skin)
            {
                case ToySkin::pinkXP:
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        const float xk = frontX - dirSign * (float) (k * 8);
                        if ((dirSign < 0.0f && xk > origin.x) || (dirSign > 0.0f && xk < origin.x))
                            break;
                        float tk = 0.0f, bk = 0.0f;
                        sampleEnv (xk, tk, bk);
                        const float ka = a * (1.0f - (float) k * 0.22f);
                        y2ktoy::drawPixelDitherBar (g, { xk - 3.0f, tk, 6.0f, juce::jmax (4.0f, bk - tk) }, col, ka, 2);
                        y2ktoy::drawPixelHudPip (g, xk, tk, col, PinkXP::ink, ka, 2);
                        y2ktoy::drawPixelHudPip (g, xk, bk, col, PinkXP::ink, ka, 2);
                    }
                    break;
                }

                case ToySkin::chrome:
                {
                    const float backX = frontX - dirSign * tailSpan;
                    float tb = 0.0f, bb = 0.0f;
                    sampleEnv (backX, tb, bb);
                    y2ktoy::drawChromeBlade (g, { backX, tb }, { frontX, t0 }, 2.2f, col, a * 0.85f);
                    y2ktoy::drawChromeBlade (g, { backX, bb }, { frontX, b0 }, 2.2f, col, a * 0.85f);
                    y2ktoy::drawChromeBlade (g, { frontX, t0 - 3.0f }, { frontX, b0 + 3.0f }, 2.4f, col, a);
                    y2ktoy::drawChromeBallBearing (g, frontX, t0, 3.3f, col, a);
                    y2ktoy::drawChromeBallBearing (g, frontX, b0, 3.3f, col, a);
                    break;
                }

                case ToySkin::modern:
                {
                    y2ktoy::drawModernVernierCaliper (g, frontX, (t0 + b0) * 0.5f,
                                                      juce::jmax (5.0f, (b0 - t0) * 0.5f + 3.5f),
                                                      false, col, a, 5);
                    const int segs = 8;
                    for (int s = 0; s < segs; ++s)
                    {
                        const float xA = frontX - dirSign * tailSpan * ((float) s / (float) segs);
                        const float xB = frontX - dirSign * tailSpan * ((float) (s + 1) / (float) segs);
                        float tA = 0.0f, bA = 0.0f, tB = 0.0f, bB = 0.0f;
                        sampleEnv (xA, tA, bA);
                        sampleEnv (xB, tB, bB);
                        const float sa = (1.0f - (float) s / (float) segs) * 0.72f * a;
                        g.setColour (col.withAlpha (sa));
                        g.drawLine (xA, tA, xB, tB, 1.15f);
                        g.drawLine (xA, bA, xB, bB, 1.15f);
                    }
                    break;
                }

                case ToySkin::glass:
                {
                    const float backX = frontX - dirSign * juce::jmax (8.0f, tailSpan * 0.75f);
                    float tb = 0.0f, bb = 0.0f;
                    sampleEnv (backX, tb, bb);
                    y2ktoy::drawGlassPrismEdge (g, { backX, tb }, { frontX, t0 }, col, altCol, a, 1.4f);
                    y2ktoy::drawGlassPrismEdge (g, { backX, bb }, { frontX, b0 }, altCol, col, a, 1.4f);
                    y2ktoy::drawGlassCausticRing (g, frontX, (t0 + b0) * 0.5f, 5.0f,
                                                  juce::jmax (4.0f, (b0 - t0) * 0.52f), 0.0f, col, a * 0.85f);
                    break;
                }

                case ToySkin::neon:
                {
                    // Smooth bent neon glass crest sign tubes + Tron lightcycle runners + « » chevron
                    std::array<juce::Point<float>, 10> topRibbon {}, botRibbon {};
                    for (int s = 0; s < 10; ++s)
                    {
                        const float sx = frontX - dirSign * tailSpan * ((float) s / 9.0f);
                        float st = 0.0f, sb = 0.0f;
                        sampleEnv (sx, st, sb);
                        topRibbon[(size_t) s] = { sx, st };
                        botRibbon[(size_t) s] = { sx, sb };
                    }
                    y2ktoy::drawNeonLightRibbon (g, topRibbon.data(), 10, col, altCol, a, 3.6f);
                    y2ktoy::drawNeonLightRibbon (g, botRibbon.data(), 10, altCol, col, a, 3.6f);
                    y2ktoy::drawNeonGlassTube (g, { frontX, t0 }, { frontX, b0 }, col, altCol, a * 0.90f, 0.85f);
                    break;
                }

                case ToySkin::crt:
                {
                    const int bars = 6;
                    for (int k = 0; k < bars; ++k)
                    {
                        const float bx = frontX - dirSign * ((float) k * 7.0f);
                        if ((dirSign < 0.0f && bx > origin.x) || (dirSign > 0.0f && bx < origin.x))
                            break;
                        float tk = 0.0f, bk = 0.0f;
                        sampleEnv (bx, tk, bk);
                        const float ka = a * y2ktoy::crtPhosphorDecay ((float) k * 0.09f, 0.22f);
                        y2ktoy::drawCrtScanlineBar (g, { bx - 2.5f, tk, 5.0f, juce::jmax (3.0f, bk - tk) }, col, ka, 2);
                    }
                    break;
                }
            }
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float a = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl) * slowFade;
            if (a <= 0.01f)
                return;

            const auto colA = ToyPalette::accent();
            const auto colB = ToyPalette::accent2();

            juce::Graphics::ScopedSaveState save (g);
            if (! toScreen.isIdentity()) g.addTransform (toScreen);

            if (age < 0.40f)
                y2ktoy::drawSkinShockRing (g, skin, origin.x, origin.y, 5.0f + age * 48.0f,
                                           colA, colB, (1.0f - age / 0.40f) * 0.76f * slowFade, age * 4.0f);

            paintWaveSide (g, frontL, -1.0f, colA, colB, a);
            paintWaveSide (g, frontR, +1.0f, colB, colA, a);

            for (int i = 0; i < sparkCount; ++i)
            {
                const auto& s = sparks[(size_t) i];
                const float f = (1.0f - s.life / s.maxLife) * a;
                y2ktoy::drawSkinNode (g, skin, s.x, s.y, 2.5f, s.alt ? colB : colA, f, age * 5.0f);
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            SkinBoundsAccum acc;
            acc.includeRect (juce::jmin (frontL, origin.x) - 60.0f, inner.getY(),
                             juce::jmax (frontR, origin.x) + 60.0f, inner.getBottom(), 6.0f);
            for (int i = 0; i < sparkCount; ++i)
                acc.includePoint (sparks[(size_t) i].x, sparks[(size_t) i].y, 10.0f);
            return acc.finish (lane, 8.0f).transformedBy (toScreen);
        }
    };
} // namespace

std::unique_ptr<ToyActor> makeWovenScopeToyActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> zoneRect,
                                                  int zoneKind,
                                                  const std::vector<float>& topOrStrandY,
                                                  const std::vector<float>& botY,
                                                  std::function<bool()> isSlowMo)
{
    return std::make_unique<WovenScopeToyActor> (clickPos, zoneRect, zoneKind, topOrStrandY, botY, std::move (isSlowMo));
}

std::unique_ptr<ToyActor> makeWaveformShockActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> laneRect,
                                                  const std::vector<float>& envTopY,
                                                  const std::vector<float>& envBotY,
                                                  std::function<bool()> isSlowMo,
                                                  juce::AffineTransform toScreen)
{
    return std::make_unique<WaveformShockActor> (clickPos, laneRect, envTopY, envBotY, std::move (isSlowMo), toScreen);
}
