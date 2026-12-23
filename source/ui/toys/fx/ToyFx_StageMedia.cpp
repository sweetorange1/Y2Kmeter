#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <array>
#include <cmath>

// ==========================================================
// ToyFx_StageMedia.cpp —— Milkdrop, TrackCard, Winamp & VirtuPet × 6 Skins
//
//   Full 60–240 FPS smooth physics across all 6 skins (1px crisp pixel craft
//   on pinkXP; authentic Synthwave Outrun sun/horizon grid, bent neon glass
//   jukebox tubes, neon equalizer capsules & holographic AR HUD on neon).
// ==========================================================

namespace
{
    using y2ktoy::ToySkin;
    using y2ktoy::SkinBoundsAccum;

    struct MediaMote
    {
        float x = 0.0f, y = 0.0f;
        float vx = 0.0f, vy = 0.0f;
        float phase = 0.0f;
        float life = 0.0f, maxLife = 0.9f;
        bool  alt = false;
    };

    // ------------------------------------------------------
    // 1) Milkdrop Stage × 6 Skins
    // ------------------------------------------------------
    struct MilkdropStageToyActor final : public ToyActor
    {
        static constexpr int kMotes = 12;

        ToySkin                skin = ToySkin::pinkXP;
        uint32_t               rng  = 0x4D494C4Bu;
        juce::Rectangle<int>   stage;
        juce::Point<float>     origin;
        float                  baseEnergy = 0.5f;
        std::array<MediaMote, kMotes> motes {};

        MilkdropStageToyActor (juce::Point<float> clickPos,
                               juce::Rectangle<int> stageRect,
                               float audioEnergy)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x4D494C4Bu ^ (uint32_t) skin)),
              stage (stageRect),
              baseEnergy (juce::jlimit (0.0f, 1.0f, std::isfinite (audioEnergy) ? audioEnergy : 0.5f))
        {
            ttl = 1.45f;
            if (stage.getWidth() < 12 || stage.getHeight() < 12)
            {
                alive = false;
                return;
            }
            origin.x = y2ktoy::clampFinite (clickPos.x, (float) stage.getX() + 4.0f, (float) stage.getRight() - 4.0f, (float) stage.getCentreX());
            origin.y = y2ktoy::clampFinite (clickPos.y, (float) stage.getY() + 4.0f, (float) stage.getBottom() - 4.0f, (float) stage.getCentreY());

            for (int i = 0; i < kMotes; ++i)
            {
                auto& m = motes[(size_t) i];
                float ang = ((float) i / (float) kMotes) * juce::MathConstants<float>::twoPi;
                if (skin == ToySkin::pinkXP)
                    ang = std::round (ang / (juce::MathConstants<float>::pi * 0.25f)) * (juce::MathConstants<float>::pi * 0.25f);
                const float spd = (80.0f + y2ktoy::nextRngFloat01 (rng) * 120.0f) * (0.85f + 0.45f * baseEnergy);
                m.x = origin.x;
                m.y = origin.y;
                m.vx = std::cos (ang) * spd;
                m.vy = (skin == ToySkin::glass) ? (-55.0f - y2ktoy::nextRngFloat01 (rng) * 75.0f) : std::sin (ang) * spd;
                m.phase = (float) i * 0.85f;
                m.life = 0.0f;
                m.maxLife = 0.95f + y2ktoy::nextRngFloat01 (rng) * 0.40f;
                m.alt = ((i & 1) != 0);
            }
        }

        void step (float dt, ToyDirector& dir) override
        {
            age += dt;
            if (age >= ttl)
            {
                alive = false;
                return;
            }
            const float boost = 1.0f + 0.35f * juce::jlimit (0.0f, 1.0f, dir.audioEnergy());
            for (auto& m : motes)
            {
                m.life += dt;
                if (skin == ToySkin::glass)
                {
                    y2ktoy::stepBuoyantBubble (m.x, m.y, m.vx, m.vy, m.phase, age, dt, -125.0f, 28.0f);
                }
                else if (skin == ToySkin::chrome || skin == ToySkin::modern)
                {
                    const float rot = 2.8f * dt;
                    const float nvx = m.vx * std::cos (rot) - m.vy * std::sin (rot);
                    const float nvy = m.vx * std::sin (rot) + m.vy * std::cos (rot);
                    m.vx = nvx * (1.0f - 1.1f * dt);
                    m.vy = nvy * (1.0f - 1.1f * dt);
                    m.x += m.vx * boost * dt;
                    m.y += m.vy * boost * dt;
                }
                else
                {
                    m.x += m.vx * boost * dt;
                    m.y += m.vy * boost * dt;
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
            const float r   = (10.0f + age * 92.0f) * (0.85f + 0.30f * baseEnergy);

            switch (skin)
            {
                case ToySkin::pinkXP:
                    y2ktoy::drawPixelBresenhamOctagon (g, origin.x, origin.y, r, colA, a * 0.88f, 2);
                    y2ktoy::drawPixelBresenhamOctagon (g, origin.x, origin.y, r * 0.56f, colB, a * 0.72f, 2);
                    for (const auto& m : motes)
                        if (m.life < m.maxLife)
                            y2ktoy::drawPixelHudPip (g, m.x, m.y, m.alt ? colB : colA, PinkXP::ink,
                                                     (1.0f - m.life / m.maxLife) * a, 2);
                    break;

                case ToySkin::chrome:
                    y2ktoy::drawChromeBevelShutter (g, { origin.x - r * 0.72f, origin.y - r * 0.72f, r * 1.44f, r * 1.44f },
                                                    r * 0.25f, colA, a * 0.75f);
                    for (int i = 0; i < 6; ++i)
                    {
                        const auto& m = motes[(size_t) (i * 2)];
                        y2ktoy::drawChromeBlade (g, origin, { m.x, m.y }, 2.2f, (i & 1) ? colB : colA, a * 0.76f);
                        y2ktoy::drawChromeBallBearing (g, m.x, m.y, 4.0f, (i & 1) ? colB : colA, a);
                    }
                    y2ktoy::drawChromeStarGlint (g, origin.x, origin.y, 11.0f, age * 8.0f, colA, a);
                    break;

                case ToySkin::modern:
                {
                    const float rot = age * 4.2f;
                    for (int k = 0; k < 3; ++k)
                    {
                        const float rk = r * (0.45f + 0.26f * (float) k);
                        const float dir = (k == 1) ? -1.0f : 1.0f;
                        y2ktoy::drawModernDampedArc (g, origin.x, origin.y, rk,
                                                     dir * rot + (float) k, dir * rot + (float) k + 2.1f,
                                                     (k & 1) ? colB : colA, a * 0.88f, 1.25f);
                    }
                    y2ktoy::drawModernVernierCaliper (g, origin.x, origin.y, r * 0.65f, true, colA, a * 0.72f, 6);
                    y2ktoy::drawModernReticle (g, origin.x, origin.y, 6.0f, colA, a);
                    break;
                }

                case ToySkin::glass:
                    for (int k = 0; k < 3; ++k)
                        y2ktoy::drawGlassCausticRing (g, origin.x, origin.y, r * 0.95f, r * 0.48f,
                                                      age * 1.8f + (float) k * 1.047f, (k & 1) ? colB : colA, a * 0.72f);
                    for (int i = 0; i < kMotes; ++i)
                    {
                        const auto& m = motes[(size_t) i];
                        if (m.life < m.maxLife)
                            y2ktoy::drawGlassBuoyantBubble (g, m.x, m.y, 3.8f, m.alt ? colB : colA,
                                                            (1.0f - m.life / m.maxLife) * a);
                    }
                    break;

                case ToySkin::neon:
                {
                    // Outrun / Synthwave sun & receding horizon grid + concentric bent neon glass portals
                    const float gridW = juce::jmin ((float) stage.getWidth() - 8.0f, 96.0f + r * 1.5f);
                    const float gridH = juce::jmin ((float) stage.getBottom() - origin.y, 68.0f + r * 0.5f);
                    if (gridH > 14.0f)
                        y2ktoy::drawNeonSynthHorizonGrid (g, { origin.x - gridW * 0.5f, origin.y, gridW, gridH },
                                                          origin, age * 2.4f, colA, colB, a * 0.78f);

                    y2ktoy::drawNeonTubeRing (g, origin.x, origin.y, r * 0.78f, r * 0.78f, age * 2.6f, colA, colB, a, 0.90f);
                    y2ktoy::drawNeonTubeRing (g, origin.x, origin.y, r * 0.44f, r * 0.44f, -age * 3.4f, colB, colA, a * 0.85f, 0.78f);
                    for (int i = 0; i < 6; ++i)
                    {
                        const auto& m = motes[(size_t) (i * 2)];
                        const juce::Point<float> rib[2] = { { m.x, m.y }, origin };
                        y2ktoy::drawNeonLightRibbon (g, rib, 2, (i & 1) ? colB : colA, colA, a * 0.82f, 3.2f);
                    }
                    break;
                }

                case ToySkin::crt:
                {
                    y2ktoy::drawCrtGraticule (g, origin.x, origin.y, juce::jmin (68.0f, r), colA, a * 0.80f, 4);
                    for (int b = 0; b < 2; ++b)
                    {
                        const float ang = age * 7.2f + (float) b * juce::MathConstants<float>::pi;
                        y2ktoy::drawCrtPhosphorSweep (g, origin,
                                                      { origin.x + std::cos (ang) * r, origin.y + std::sin (ang) * r },
                                                      { origin.x + std::cos (ang - 0.52f) * r, origin.y + std::sin (ang - 0.52f) * r },
                                                      colA, a);
                    }
                    break;
                }
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            SkinBoundsAccum acc;
            acc.includePoint (origin.x, origin.y, 20.0f + age * 116.0f);
            for (const auto& m : motes)
                acc.includePoint (m.x, m.y, 12.0f);
            return acc.finish (stage, 8.0f);
        }
    };

    // ------------------------------------------------------
    // 2) TrackCard × 6 Skins (Vinyl / CD / Cassette / Telemetry Card)
    // ------------------------------------------------------
    struct TrackCardToyActor final : public ToyActor
    {
        ToySkin              skin = ToySkin::pinkXP;
        uint32_t             rng  = 0x72AC4CA2u;
        juce::Rectangle<int> zone;
        juce::Point<float>   origin;
        int                  zoneKind   = 0;
        int                  coverStyle = 0;
        juce::Colour         accent;
        std::array<MediaMote, 8> motes {};

        TrackCardToyActor (juce::Point<float> clickPos,
                           juce::Rectangle<int> zoneRect,
                           int kind,
                           int covStyle,
                           juce::Colour accentCol)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x72AC1100u ^ (uint32_t) skin)),
              zone (zoneRect),
              zoneKind (kind),
              coverStyle (covStyle),
              accent (accentCol)
        {
            ttl = 1.35f;
            if (zone.getWidth() < 8 || zone.getHeight() < 8)
            {
                alive = false;
                return;
            }
            origin.x = y2ktoy::clampFinite (clickPos.x, (float) zone.getX() + 2.0f, (float) zone.getRight() - 2.0f, (float) zone.getCentreX());
            origin.y = y2ktoy::clampFinite (clickPos.y, (float) zone.getY() + 2.0f, (float) zone.getBottom() - 2.0f, (float) zone.getCentreY());

            const juce::Point<float> hub = (zoneKind == 0) ? zone.toFloat().getCentre() : origin;
            for (int i = 0; i < 8; ++i)
            {
                auto& m = motes[(size_t) i];
                const float ang = ((float) i / 8.0f) * juce::MathConstants<float>::twoPi;
                const float spd = 44.0f + y2ktoy::nextRngFloat01 (rng) * 68.0f;
                m.x = hub.x;
                m.y = hub.y;
                m.vx = std::cos (ang) * spd;
                m.vy = (skin == ToySkin::glass) ? (-44.0f - y2ktoy::nextRngFloat01 (rng) * 48.0f) : std::sin (ang) * spd;
                m.phase = (float) i;
                m.life = 0.0f;
                m.maxLife = 0.85f + y2ktoy::nextRngFloat01 (rng) * 0.35f;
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
            for (auto& m : motes)
            {
                m.life += dt;
                if (skin == ToySkin::glass)
                    y2ktoy::stepBuoyantBubble (m.x, m.y, m.vx, m.vy, m.phase, age, dt, -110.0f, 20.0f);
                else
                {
                    m.x += m.vx * dt;
                    m.y += m.vy * dt;
                    m.vx *= (1.0f - 1.8f * dt);
                    m.vy *= (1.0f - 1.8f * dt);
                }
            }
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            const float a = juce::jlimit (0.0f, 1.0f, 1.0f - age / ttl);
            if (a <= 0.01f)
                return;

            const auto colA = accent;
            const auto colB = ToyPalette::accent2();
            const auto zf   = zone.toFloat().reduced (2.0f);
            const auto c    = (zoneKind == 0) ? zf.getCentre() : origin;
            const float discR = juce::jmin (zf.getWidth(), zf.getHeight()) * 0.44f;

            if (zoneKind == 0)
            {
                const float spin = age * 8.5f + (float) coverStyle * 0.5f;
                switch (skin)
                {
                    case ToySkin::pinkXP:
                        y2ktoy::drawPixelBresenhamRect (g, zf, colA, a * 0.85f, 2, true);
                        y2ktoy::drawPixelBresenhamOctagon (g, c.x, c.y, discR * (0.45f + 0.5f * (age / ttl)), colB, a, 2);
                        break;
                    case ToySkin::chrome:
                        y2ktoy::drawChromeBevelShutter (g, zf, 5.0f, colA, a * 0.82f);
                        y2ktoy::drawChromeBlade (g, c, { c.x + std::cos (spin) * discR, c.y + std::sin (spin) * discR }, 2.4f, colA, a);
                        y2ktoy::drawChromeStarGlint (g, c.x + std::cos (spin) * discR * 0.7f,
                                                     c.y + std::sin (spin) * discR * 0.7f, 7.5f, spin, colB, a);
                        break;
                    case ToySkin::modern:
                        y2ktoy::drawModernDampedArc (g, c.x, c.y, discR * 0.82f, spin, spin + 2.2f, colA, a, 1.35f);
                        y2ktoy::drawModernDampedArc (g, c.x, c.y, discR * 0.56f, -spin, -spin + 1.8f, colB, a * 0.85f, 1.15f);
                        y2ktoy::drawModernReticle (g, c.x, c.y, 4.5f, colA, a);
                        break;
                    case ToySkin::glass:
                        y2ktoy::drawGlassCausticRing (g, c.x, c.y, discR * 0.92f, discR * 0.72f, spin * 0.5f, colA, a);
                        break;
                    case ToySkin::neon:
                        y2ktoy::drawNeonHoloBrackets (g, zf, 8.0f, colA, colB, a * 0.85f);
                        y2ktoy::drawNeonTubeRing (g, c.x, c.y, discR * 0.86f, discR * 0.86f, spin, colA, colB, a, 0.88f);
                        y2ktoy::drawNeonTubeRing (g, c.x, c.y, discR * 0.52f, discR * 0.52f, -spin * 1.2f, colB, colA, a * 0.85f, 0.76f);
                        break;
                    case ToySkin::crt:
                        y2ktoy::drawCrtGraticule (g, c.x, c.y, discR * 0.9f, colA, a * 0.75f, 3);
                        y2ktoy::drawCrtPhosphorSweep (g, c,
                                                      { c.x + std::cos (spin) * discR, c.y + std::sin (spin) * discR },
                                                      { c.x + std::cos (spin - 0.55f) * discR, c.y + std::sin (spin - 0.55f) * discR },
                                                      colA, a);
                        break;
                }
            }
            else
            {
                const float sweepW = juce::jmin (zf.getWidth() * 0.5f, 12.0f + age * 140.0f);
                if (skin == ToySkin::neon)
                {
                    y2ktoy::drawNeonChevronPair (g, origin.x, origin.y, sweepW * 0.85f, 0.0f, colA, colB, a * 0.90f);
                    y2ktoy::drawNeonGlassTube (g, { juce::jmax (zf.getX(), origin.x - sweepW), origin.y },
                                               { juce::jmin (zf.getRight(), origin.x + sweepW), origin.y },
                                               colA, colB, a * 0.82f, 0.82f);
                }
                else
                {
                    y2ktoy::drawSkinShockRing (g, skin, origin.x, origin.y, 6.0f + age * 38.0f, colA, colB, a * 0.85f, age * 4.5f);
                    y2ktoy::drawSkinSegment (g, skin,
                                             { juce::jmax (zf.getX(), origin.x - sweepW), origin.y },
                                             { juce::jmin (zf.getRight(), origin.x + sweepW), origin.y },
                                             colA, colB, a * 0.82f);
                }
            }

            for (const auto& m : motes)
                if (m.life < m.maxLife)
                    y2ktoy::drawSkinNode (g, skin, m.x, m.y, 2.5f, m.alt ? colB : colA,
                                          (1.0f - m.life / m.maxLife) * a, age * 5.0f);
        }

        juce::Rectangle<float> getBounds() const override
        {
            return zone.toFloat().expanded (6.0f);
        }
    };

    // ------------------------------------------------------
    // 3) Winamp Deck × 6 Skins (Mini-Vis / Marquee / Bezel / Cover)
    // ------------------------------------------------------
    struct WinampDeckToyActor final : public ToyActor
    {
        ToySkin              skin = ToySkin::pinkXP;
        uint32_t             rng  = 0x57494E41u;
        juce::Rectangle<int> zone;
        juce::Point<float>   origin;
        int                  zoneKind  = 0;
        bool                 isPlaying = false;
        std::array<float, 10> barH {};
        std::array<float, 10> capY {};
        std::array<float, 10> capVy {};

        WinampDeckToyActor (juce::Point<float> clickPos,
                            juce::Rectangle<int> zoneRect,
                            int kind,
                            bool playing)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x57494E41u ^ (uint32_t) skin ^ (uint32_t) kind)),
              zone (zoneRect),
              zoneKind (kind),
              isPlaying (playing)
        {
            ttl = 1.25f;
            if (zone.getWidth() < 6 || zone.getHeight() < 6)
            {
                alive = false;
                return;
            }
            origin.x = y2ktoy::clampFinite (clickPos.x, (float) zone.getX() + 2.0f, (float) zone.getRight() - 2.0f, (float) zone.getCentreX());
            origin.y = y2ktoy::clampFinite (clickPos.y, (float) zone.getY() + 2.0f, (float) zone.getBottom() - 2.0f, (float) zone.getCentreY());

            const float maxH = juce::jmax (8.0f, (float) zone.getHeight() * 0.78f);
            for (int i = 0; i < 10; ++i)
            {
                const float dist = std::abs ((float) i - 4.5f) / 5.0f;
                barH[(size_t) i]  = maxH * (1.0f - 0.55f * dist) * (0.70f + 0.30f * y2ktoy::nextRngFloat01 (rng));
                capY[(size_t) i]  = (float) zone.getBottom() - barH[(size_t) i];
                capVy[(size_t) i] = -36.0f - (isPlaying ? 42.0f : 18.0f) * y2ktoy::nextRngFloat01 (rng);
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
            for (int i = 0; i < 10; ++i)
            {
                if (skin == ToySkin::glass)
                {
                    capY[(size_t) i] -= (28.0f + (float) (i % 3) * 10.0f) * dt;
                }
                else
                {
                    capVy[(size_t) i] += 180.0f * dt;
                    capY[(size_t) i]  += capVy[(size_t) i] * dt;
                    capY[(size_t) i]   = juce::jmin ((float) zone.getBottom() - 2.0f, capY[(size_t) i]);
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
            const auto zf   = zone.toFloat().reduced (1.5f);

            switch (skin)
            {
                case ToySkin::pinkXP:
                {
                    const float bw = juce::jmax (2.0f, zf.getWidth() / 10.0f);
                    for (int i = 0; i < 10; ++i)
                    {
                        const float bx = zf.getX() + (float) i * bw;
                        const float bh = barH[(size_t) i] * a;
                        y2ktoy::drawPixelDitherBar (g, { bx, zf.getBottom() - bh, juce::jmax (2.0f, bw - 1.0f), bh },
                                                    (i & 1) ? colB : colA, a * 0.85f, 2);
                        g.setColour (PinkXP::hl.withAlpha (a));
                        g.fillRect ((int) std::lround (bx), (int) std::lround (capY[(size_t) i]),
                                    juce::jmax (2, (int) std::lround (bw) - 1), 2);
                    }
                    break;
                }

                case ToySkin::chrome:
                    y2ktoy::drawChromeBevelShutter (g, zf, 4.0f, colA, a * 0.88f);
                    y2ktoy::drawChromeBlade (g, { zf.getX(), origin.y }, { zf.getRight(), origin.y }, 2.2f, colA, a);
                    y2ktoy::drawChromeBallBearing (g, origin.x, origin.y, 4.0f, colA, a);
                    y2ktoy::drawChromeStarGlint (g, origin.x - 1.5f, origin.y - 1.5f, 7.5f, age * 8.0f, colB, a);
                    break;

                case ToySkin::modern:
                    y2ktoy::drawModernVernierCaliper (g, zf.getCentreX(), origin.y,
                                                      zf.getWidth() * 0.45f * (1.0f - 0.25f * y2ktoy::dampedSpringDisplacement (age, 20.0f, 0.6f)),
                                                      true, colA, a, 6);
                    y2ktoy::drawModernReticle (g, origin.x, origin.y, 4.5f, colB, a);
                    break;

                case ToySkin::glass:
                    y2ktoy::drawGlassCausticRing (g, origin.x, origin.y,
                                                  6.0f + age * 44.0f, 4.0f + age * 22.0f, 0.2f, colA, a * 0.85f);
                    for (int i = 0; i < 6; ++i)
                        y2ktoy::drawGlassBuoyantBubble (g, zf.getX() + zf.getWidth() * (((float) i + 0.5f) / 6.0f),
                                                        capY[(size_t) i], 3.2f, (i & 1) ? colB : colA, a * 0.85f);
                    break;

                case ToySkin::neon:
                {
                    // Synthwave vertical neon glass equalizer tubes + holographic AR LCD frame + « » laser chevrons
                    y2ktoy::drawNeonHoloBrackets (g, zf, 6.0f, colA, colB, a * 0.86f);
                    const float bw = zf.getWidth() / 8.0f;
                    for (int i = 0; i < 8; ++i)
                    {
                        const float cx = zf.getX() + ((float) i + 0.5f) * bw;
                        const float bh = barH[(size_t) i] * a * 0.85f;
                        const auto cA = (i & 1) ? colB : colA;
                        const auto cB = (i & 1) ? colA : colB;
                        y2ktoy::drawNeonGlassTube (g, { cx, zf.getBottom() - 2.0f },
                                                   { cx, juce::jmax (zf.getY() + 2.0f, zf.getBottom() - 2.0f - bh) },
                                                   cA, cB, a * 0.88f, 0.72f);
                    }
                    y2ktoy::drawNeonChevronPair (g, origin.x, origin.y, 8.0f + age * 28.0f, 0.0f, colA, colB, a * 0.85f);
                    break;
                }

                case ToySkin::crt:
                    y2ktoy::drawCrtScanlineBar (g, zf, colA, a * 0.45f, 2);
                    y2ktoy::drawCrtGraticule (g, origin.x, origin.y, juce::jmin (18.0f, zf.getHeight() * 0.65f), colA, a, 3);
                    break;
            }
        }

        juce::Rectangle<float> getBounds() const override
        {
            return zone.toFloat().expanded (6.0f);
        }
    };

    // ------------------------------------------------------
    // 4) VirtuPet × 6 Skins (Interactive Pet Telemetry / Aura Link)
    // ------------------------------------------------------
    struct VirtuPetToyActor final : public ToyActor
    {
        ToySkin              skin = ToySkin::pinkXP;
        uint32_t             rng  = 0x50455421u;
        juce::Point<float>   clickOrigin;
        juce::Point<float>   petPos;
        juce::Rectangle<int> area;
        int                  moodKind = 0;
        std::array<MediaMote, 8> motes {};

        VirtuPetToyActor (juce::Point<float> clickPos,
                          juce::Point<float> petCenter,
                          juce::Rectangle<int> playArea,
                          int petMood)
            : skin (y2ktoy::resolveToySkin()),
              rng (y2ktoy::seedRng (clickPos.x, clickPos.y, 0x50455421u ^ (uint32_t) skin ^ (uint32_t) petMood)),
              clickOrigin (clickPos),
              petPos (petCenter),
              area (playArea),
              moodKind (petMood)
        {
            ttl = 1.40f;
            if (area.getWidth() < 10 || area.getHeight() < 10)
            {
                alive = false;
                return;
            }
            for (int i = 0; i < 8; ++i)
            {
                auto& m = motes[(size_t) i];
                const float ang = ((float) i / 8.0f) * juce::MathConstants<float>::twoPi;
                const float spd = 42.0f + y2ktoy::nextRngFloat01 (rng) * 60.0f;
                m.x = petPos.x + std::cos (ang) * 10.0f;
                m.y = petPos.y + std::sin (ang) * 10.0f;
                m.vx = std::cos (ang) * spd;
                m.vy = (skin == ToySkin::glass) ? (-45.0f - y2ktoy::nextRngFloat01 (rng) * 45.0f)
                                                : (std::sin (ang) * spd - 24.0f);
                m.phase = (float) i * 0.9f;
                m.life = 0.0f;
                m.maxLife = 0.90f + y2ktoy::nextRngFloat01 (rng) * 0.35f;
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
            for (auto& m : motes)
            {
                m.life += dt;
                if (skin == ToySkin::glass)
                    y2ktoy::stepBuoyantBubble (m.x, m.y, m.vx, m.vy, m.phase, age, dt, -110.0f, 22.0f);
                else
                {
                    if (skin == ToySkin::pinkXP)
                        m.vy += 260.0f * dt;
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
            const float haloR = 14.0f + age * 28.0f + (float) (moodKind & 3) * 2.0f;

            if (skin == ToySkin::neon)
            {
                // Smooth curved bent neon glass ribbon tether + holographic AR pet scanner halo
                if (clickOrigin.getDistanceFrom (petPos) > 6.0f)
                {
                    juce::Path curve;
                    curve.startNewSubPath (clickOrigin);
                    curve.quadraticTo ((clickOrigin.x + petPos.x) * 0.5f,
                                       juce::jmin (clickOrigin.y, petPos.y) - 18.0f,
                                       petPos.x, petPos.y);
                    y2ktoy::drawNeonTubePath (g, curve, colA, colB, a * 0.78f, 0.80f);
                }
                y2ktoy::drawNeonTubeRing (g, petPos.x, petPos.y, haloR, haloR * 0.82f, age * 3.0f, colA, colB, a, 0.86f);
                y2ktoy::drawNeonHoloBrackets (g, { petPos.x - haloR * 0.9f, petPos.y - haloR * 0.9f, haloR * 1.8f, haloR * 1.8f },
                                              7.0f, colA, colB, a * 0.80f);
            }
            else
            {
                if (clickOrigin.getDistanceFrom (petPos) > 6.0f)
                    y2ktoy::drawSkinSegment (g, skin, clickOrigin, petPos, colA, colB, a * 0.72f);
                y2ktoy::drawSkinShockRing (g, skin, petPos.x, petPos.y, haloR, colA, colB, a * 0.88f, age * 4.2f);
            }

            for (const auto& m : motes)
                if (m.life < m.maxLife)
                    y2ktoy::drawSkinNode (g, skin, m.x, m.y, 2.8f, m.alt ? colB : colA,
                                          (1.0f - m.life / m.maxLife) * a, age * 6.0f);
        }

        juce::Rectangle<float> getBounds() const override
        {
            return area.toFloat();
        }
    };
} // namespace

std::unique_ptr<ToyActor> makeMilkdropStageToyActor (juce::Point<float> clickPos,
                                                     juce::Rectangle<int> stageRect,
                                                     float audioEnergy)
{
    return std::make_unique<MilkdropStageToyActor> (clickPos, stageRect, audioEnergy);
}

std::unique_ptr<ToyActor> makeTrackCardToyActor (juce::Point<float> clickPos,
                                                 juce::Rectangle<int> zoneRect,
                                                 int zoneKind,
                                                 int coverStyle,
                                                 juce::Colour accentColour)
{
    return std::make_unique<TrackCardToyActor> (clickPos, zoneRect, zoneKind, coverStyle, accentColour);
}

std::unique_ptr<ToyActor> makeWinampDeckToyActor (juce::Point<float> clickPos,
                                                  juce::Rectangle<int> zoneRect,
                                                  int zoneKind,
                                                  bool isPlaying)
{
    return std::make_unique<WinampDeckToyActor> (clickPos, zoneRect, zoneKind, isPlaying);
}

std::unique_ptr<ToyActor> makeVirtuPetToyActor (juce::Point<float> clickPos,
                                                juce::Point<float> petCenter,
                                                juce::Rectangle<int> playArea,
                                                int petMoodKind)
{
    return std::make_unique<VirtuPetToyActor> (clickPos, petCenter, playArea, petMoodKind);
}
