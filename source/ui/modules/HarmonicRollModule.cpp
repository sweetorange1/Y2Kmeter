#include "source/ui/modules/ExclusiveTraces.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumLab.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace
{
    constexpr int kHarmonicColorCount = HarmonicRollModule::kNumColorModes;
    constexpr HarmonicRollModule::ColorMode kHarmonicUiRoster[kHarmonicColorCount] = {
        HarmonicRollModule::ColorMode::theme,
        HarmonicRollModule::ColorMode::dual,
        HarmonicRollModule::ColorMode::miniMeter,
        HarmonicRollModule::ColorMode::heat,
        HarmonicRollModule::ColorMode::magma,
        HarmonicRollModule::ColorMode::inferno,
        HarmonicRollModule::ColorMode::plasma,
        HarmonicRollModule::ColorMode::ice,
        HarmonicRollModule::ColorMode::viridis,
        HarmonicRollModule::ColorMode::mono,
        HarmonicRollModule::ColorMode::rainbow,
        HarmonicRollModule::ColorMode::pitch
    };

    inline int harmonicColorToUiIndex (HarmonicRollModule::ColorMode m) noexcept
    {
        for (int i = 0; i < kHarmonicColorCount; ++i)
            if (kHarmonicUiRoster[i] == m)
                return i;
        return 0;
    }

    inline HarmonicRollModule::ColorMode harmonicColorFromUiIndex (int idx) noexcept
    {
        return kHarmonicUiRoster[juce::jlimit (0, kHarmonicColorCount - 1, idx)];
    }

    inline y2k::palette::PaletteId harmonicColorToPaletteId (HarmonicRollModule::ColorMode m) noexcept
    {
        using CM = HarmonicRollModule::ColorMode;
        using P  = y2k::palette::PaletteId;
        switch (m)
        {
            case CM::pitch:      return P::pitch;
            case CM::rainbow:    return P::rainbow;
            case CM::dual:      return P::dualAccent;
            case CM::miniMeter: return P::miniMeter;
            case CM::heat:      return P::heat;
            case CM::magma:     return P::magma;
            case CM::inferno:   return P::inferno;
            case CM::plasma:    return P::plasma;
            case CM::ice:       return P::ice;
            case CM::viridis:   return P::viridis;
            case CM::mono:      return P::mono;
            case CM::theme:
            default:            return P::theme;
        }
    }

    inline HarmonicRollModule::ColorMode paletteIdToHarmonicColor (y2k::palette::PaletteId id) noexcept
    {
        using CM = HarmonicRollModule::ColorMode;
        using P  = y2k::palette::PaletteId;
        switch (id)
        {
            case P::pitch:      return CM::pitch;
            case P::rainbow:    return CM::rainbow;
            case P::dualAccent: return CM::dual;
            case P::miniMeter:  return CM::miniMeter;
            case P::heat:       return CM::heat;
            case P::magma:      return CM::magma;
            case P::inferno:    return CM::inferno;
            case P::plasma:     return CM::plasma;
            case P::ice:        return CM::ice;
            case P::viridis:    return CM::viridis;
            case P::mono:       return CM::mono;
            case P::theme:
            default:            return CM::theme;
        }
    }
    constexpr const char* kNoteNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };

    // Circle of Fifths pitch-class ordering clockwise from 12 o'clock
    constexpr int kFifthsOrder[12] = { 0, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10, 5 };

    constexpr bool isBlackKey (int pc) noexcept
    {
        const int p = ((pc % 12) + 12) % 12;
        return p == 1 || p == 3 || p == 6 || p == 8 || p == 10;
    }

    inline int keyStripWidthFor (juce::Rectangle<int> pane) noexcept
    {
        return juce::jlimit (22, 42, pane.getWidth() / 8);
    }

    using y2k::lab::device::CraftSkin;
    using y2k::lab::device::activeCraftSkin;

    inline float quantizePx (float v, bool snap) noexcept
    {
        return snap ? std::floor (v) + 0.5f : v;
    }

    // Authentic symmetric 8-bit pixel disc for Pixel XP hub & markers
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
            int fillMax = -1;
            for (int gx = xMax; gx >= 0; --gx)
            {
                if (inside (gx + 1, gy) && inside (gx - 1, gy) && inside (gx, gy + 1) && inside (gx, gy - 1))
                {
                    fillMax = gx;
                    break;
                }
            }

            if (fillMax >= 0 && fillCol.getFloatAlpha() > 0.002f)
            {
                const float x0 = icx + ((float) (-fillMax) - 0.5f) * st;
                const float w  = (float) (fillMax * 2 + 1) * st;
                y2k::lab::appendClippedQuad (v, { x0, py, w, st }, clip, fillCol);
            }

            if (fillMax < 0)
            {
                const float x0 = icx + ((float) (-xMax) - 0.5f) * st;
                const float w  = (float) (xMax * 2 + 1) * st;
                y2k::lab::appendClippedQuad (v, { x0, py, w, st }, clip, rimCol);
            }
            else if (xMax > fillMax)
            {
                const float rw = (float) (xMax - fillMax) * st;
                const float lx = icx + ((float) (-xMax) - 0.5f) * st;
                const float rx = icx + ((float) (fillMax + 1) - 0.5f) * st;
                y2k::lab::appendClippedQuad (v, { lx, py, rw, st }, clip, rimCol);
                y2k::lab::appendClippedQuad (v, { rx, py, rw, st }, clip, rimCol);
            }
        }
    }

    // Orthogonal 6-skin stroke primitive (polarity-aware for dark & light themes)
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
                const float px0 = quantizePx (x0, true), py0 = quantizePx (y0, true);
                const float px1 = quantizePx (x1, true), py1 = quantizePx (y1, true);
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, px0 + 1.2f, py0 + 1.2f, px1 + 1.2f, py1 + 1.2f,
                                                 halfWidth * 0.85f,
                                                 (dark ? juce::Colours::black : PinkXP::dark).withAlpha (col.getFloatAlpha() * 0.28f), clip);
                y2k::lab::appendClippedLine (v, px0, py0, px1, py1, juce::jmax (0.85f, halfWidth), col, clip);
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
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.48f, halfWidth * 0.80f), col, clip);
                break;
            }
            case CraftSkin::glass:
            {
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 2.15f,
                                                 col.withMultipliedAlpha (dark ? 0.22f : 0.16f), clip);
                const auto rimCol = dark ? col.withMultipliedAlpha (0.88f)
                                         : col.darker (0.20f).withMultipliedAlpha (0.90f);
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.00f, rimCol, clip);
                if (dark)
                    y2k::lab::appendClippedLine (v, x0 - 0.5f, y0 - 0.5f, x1 - 0.5f, y1 - 0.5f,
                                                 juce::jmax (0.35f, halfWidth * 0.35f),
                                                 juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.46f), clip);
                break;
            }
            case CraftSkin::neon:
            {
                if (! chromaKey)
                {
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 2.90f, col.withMultipliedAlpha (dark ? 0.16f : 0.12f), clip);
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 1.70f, col.withMultipliedAlpha (dark ? 0.36f : 0.26f), clip);
                }
                y2k::lab::appendClippedLine (v, x0, y0, x1, y1, halfWidth * 0.92f, col, clip);
                if (dark)
                    y2k::lab::appendClippedLine (v, x0, y0, x1, y1, juce::jmax (0.35f, halfWidth * 0.42f),
                                                 PinkXP::Craft::adaptiveNeonCore (col, 0.70f), clip);
                break;
            }
            case CraftSkin::crt:
            {
                const float px0 = quantizePx (x0, true), py0 = quantizePx (y0, true);
                const float px1 = quantizePx (x1, true), py1 = quantizePx (y1, true);
                const auto beam = dark ? PinkXP::Craft::adaptiveNeonCore (col, 0.48f)
                                       : col.darker (0.26f);
                if (! chromaKey)
                    y2k::lab::appendClippedLine (v, px0, py0, px1, py1, halfWidth * 2.05f,
                                                 col.withMultipliedAlpha (dark ? 0.26f : 0.16f), clip);
                y2k::lab::appendClippedLine (v, px0, py0, px1, py1, juce::jmax (0.60f, halfWidth * 0.82f), beam, clip);
                break;
            }
        }
    }

    // Orthogonal 6-skin node primitive for Chroma Wheel notes
    inline void appendCraftNode (std::vector<float>& v,
                                 float x, float y, float radius,
                                 juce::Colour col,
                                 bool active,
                                 juce::Rectangle<float> clip,
                                 CraftSkin skin,
                                 bool chromaKey)
    {
        if (radius <= 0.4f || col.getFloatAlpha() <= 0.004f)
            return;

        const bool dark = y2k::lab::isDarkCanvas();

        switch (skin)
        {
            case CraftSkin::device:
                y2k::lab::device::marker (v, PinkXP::getCurrentSkin(), x, y,
                                          juce::jmin (5.5f, active ? radius * 1.20f : radius), col, clip);
                break;
            case CraftSkin::pixelXP:
            {
                const float px = std::floor (x);
                const float py = std::floor (y);
                const float r = juce::jlimit (1.5f, 5.5f, radius);
                if (active && r >= 2.8f)
                {
                    const float arm = std::floor (r * 1.25f);
                    y2k::lab::appendClippedQuad (v, { px - arm, py - 1.0f, arm * 2.0f, 2.0f }, clip, col);
                    y2k::lab::appendClippedQuad (v, { px - 1.0f, py - arm, 2.0f, arm * 2.0f }, clip, col);
                    y2k::lab::appendClippedQuad (v, { px - 1.0f, py - 1.0f, 2.0f, 2.0f }, clip,
                                                 (dark ? PinkXP::hl : juce::Colours::white).withAlpha (col.getFloatAlpha() * 0.92f));
                }
                else
                {
                    const float s = std::floor (juce::jmax (2.0f, r * 1.45f));
                    if (! chromaKey && active)
                        y2k::lab::appendClippedQuad (v, { px - s * 0.5f + 1.0f, py - s * 0.5f + 1.0f, s, s },
                                                     clip, PinkXP::dark.withAlpha (0.45f));
                    y2k::lab::appendClippedQuad (v, { px - s * 0.5f, py - s * 0.5f, s, s }, clip, col);
                    if (active)
                        y2k::lab::appendClippedQuad (v, { px - s * 0.5f, py - s * 0.5f, juce::jmax (1.0f, s * 0.4f), 1.0f },
                                                     clip, PinkXP::hl.withAlpha (0.85f));
                }
                break;
            }
            case CraftSkin::chrome:
            {
                const float r = juce::jmin (6.5f, radius);
                y2k::lab::appendClippedDisc (v, x, y, r * 1.12f, PinkXP::dark.withAlpha (col.getFloatAlpha() * 0.68f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, r * 0.90f, col, clip, 12);
                if (active)
                    y2k::lab::appendClippedDisc (v, x - r * 0.28f, y - r * 0.28f,
                                                 juce::jmax (0.8f, r * 0.34f),
                                                 PinkXP::hl.withAlpha (col.getFloatAlpha() * 0.94f), clip, 8);
                break;
            }
            case CraftSkin::modern:
            {
                y2k::lab::appendClippedDisc (v, x, y, juce::jmin (5.8f, radius * 0.88f), col, clip, 12);
                if (active)
                    y2k::lab::appendClippedDisc (v, x, y, juce::jmax (0.9f, radius * 0.36f),
                                                 PinkXP::Craft::adaptiveNeonCore (col, 0.45f), clip, 8);
                break;
            }
            case CraftSkin::glass:
            {
                const float r = juce::jmin (6.5f, radius);
                if (! chromaKey && active)
                    y2k::lab::appendClippedDisc (v, x, y, r * 1.55f, col.withMultipliedAlpha (dark ? 0.22f : 0.14f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, r, col.withMultipliedAlpha (active ? 0.74f : 0.48f), clip, 12);
                const auto rim = dark ? juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.62f)
                                      : col.darker (0.28f).withAlpha (col.getFloatAlpha() * 0.68f);
                y2k::lab::appendClippedCircleOutline (v, x, y, r, 0.85f, rim, clip, 12);
                if (active)
                    y2k::lab::appendClippedDisc (v, x - r * 0.28f, y - r * 0.28f,
                                                 juce::jmax (0.8f, r * 0.28f),
                                                 juce::Colours::white.withAlpha (col.getFloatAlpha() * 0.86f), clip, 8);
                break;
            }
            case CraftSkin::neon:
            {
                const float r = juce::jmin (6.5f, radius);
                if (! chromaKey && active)
                    y2k::lab::appendClippedDisc (v, x, y, r * 2.10f, col.withMultipliedAlpha (dark ? 0.24f : 0.16f), clip, 12);
                y2k::lab::appendClippedDisc (v, x, y, r * 1.02f, col, clip, 12);
                if (active)
                    y2k::lab::appendClippedDisc (v, x, y, juce::jmax (0.9f, r * 0.50f),
                                                 PinkXP::Craft::adaptiveNeonCore (col, 0.82f), clip, 8);
                break;
            }
            case CraftSkin::crt:
            {
                const float px = std::floor (x), py = std::floor (y);
                const float r = juce::jmin (5.8f, radius);
                const auto beam = dark ? PinkXP::Craft::adaptiveNeonCore (col, 0.55f) : col.darker (0.28f);
                if (! chromaKey && active)
                    y2k::lab::appendClippedDisc (v, px, py, r * 1.50f, col.withMultipliedAlpha (dark ? 0.28f : 0.16f), clip, 10);
                const float h = juce::jmax (1.4f, r * 0.95f);
                y2k::lab::appendClippedQuad (v, { px - h, py - 0.7f, h * 2.0f, 1.4f }, clip, beam);
                y2k::lab::appendClippedQuad (v, { px - 0.7f, py - h, 1.4f, h * 2.0f }, clip, beam);
                if (active)
                    y2k::lab::appendClippedQuad (v, { px - 1.5f, py - 1.5f, 3.0f, 3.0f }, clip, beam);
                break;
            }
        }
    }

    struct KeyPalette
    {
        juce::Colour whiteBody;
        juce::Colour whiteHi;
        juce::Colour whiteLo;
        juce::Colour blackBody;
        juce::Colour blackHi;
        juce::Colour divider;
        juce::Colour labelInk;
        bool         wireframeKeys = false;
    };

    inline KeyPalette computeKeyPalette (CraftSkin skin, bool dark, bool chromaKey) noexcept
    {
        KeyPalette kp;
        const float keyAlpha = chromaKey ? 0.72f : 0.96f;
        const auto accent = y2k::lab::primaryAccent();

        switch (skin)
        {
            case CraftSkin::device:
            {
                // Anchor the key strip to the selected materials. Keep the
                // darker key visually recessed even on near-black palettes.
                const auto face = PinkXP::face.interpolatedWith (juce::Colours::white, dark ? .53f : .08f);
                kp.whiteBody = face.withAlpha (keyAlpha);
                kp.whiteHi   = PinkXP::hl.withAlpha (keyAlpha);
                kp.whiteLo   = PinkXP::dark.withAlpha (keyAlpha);
                kp.blackBody = PinkXP::content.interpolatedWith (juce::Colours::black, dark ? .35f : .78f).withAlpha (keyAlpha);
                kp.blackHi   = PinkXP::readableInkOn (kp.blackBody).withAlpha (.58f);
                kp.divider   = PinkXP::dark.withAlpha (.68f);
                kp.labelInk  = PinkXP::readableInkOn (face);
                break;
            }
            case CraftSkin::pixelXP:
                kp.whiteBody = (dark ? PinkXP::face.interpolatedWith (PinkXP::hl, 0.36f)
                                     : PinkXP::hl.interpolatedWith (PinkXP::face, 0.12f)).withAlpha (keyAlpha);
                kp.whiteHi   = PinkXP::hl.withAlpha (keyAlpha);
                kp.whiteLo   = PinkXP::dark.withAlpha (keyAlpha * 0.85f);
                kp.blackBody = (dark ? PinkXP::content.darker (0.55f)
                                     : PinkXP::dark.darker (0.58f)).withAlpha (keyAlpha);
                kp.blackHi   = PinkXP::face.withAlpha (dark ? 0.45f : 0.35f);
                kp.divider   = PinkXP::dark.withAlpha (0.68f);
                kp.labelInk  = PinkXP::readableInkOn (kp.whiteBody);
                break;

            case CraftSkin::chrome:
                kp.whiteBody = (dark ? PinkXP::face.interpolatedWith (PinkXP::hl, 0.30f)
                                     : PinkXP::hl.interpolatedWith (PinkXP::face, 0.22f)).withAlpha (keyAlpha);
                kp.whiteHi   = PinkXP::hl.interpolatedWith (juce::Colours::white, 0.35f).withAlpha (keyAlpha);
                kp.whiteLo   = PinkXP::dark.interpolatedWith (PinkXP::face, 0.35f).withAlpha (keyAlpha);
                kp.blackBody = PinkXP::dark.darker (dark ? 0.45f : 0.52f).withAlpha (keyAlpha);
                kp.blackHi   = PinkXP::hl.withAlpha (0.38f);
                kp.divider   = PinkXP::dark.withAlpha (0.65f);
                kp.labelInk  = PinkXP::readableInkOn (kp.whiteBody);
                break;

            case CraftSkin::modern:
                kp.whiteBody = (dark ? PinkXP::face.interpolatedWith (PinkXP::ink, 0.14f)
                                     : PinkXP::content.interpolatedWith (juce::Colours::white, 0.35f)).withAlpha (keyAlpha);
                kp.whiteHi   = kp.whiteBody.brighter (0.08f);
                kp.whiteLo   = kp.whiteBody.darker (0.08f);
                kp.blackBody = (dark ? PinkXP::content.darker (0.45f)
                                     : PinkXP::ink.interpolatedWith (PinkXP::content, 0.20f)).withAlpha (keyAlpha);
                kp.blackHi   = PinkXP::ink.withAlpha (0.18f);
                kp.divider   = PinkXP::ink.withAlpha (dark ? 0.24f : 0.18f);
                kp.labelInk  = PinkXP::readableInkOn (kp.whiteBody);
                break;

            case CraftSkin::glass:
                kp.whiteBody = (dark ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.18f).withAlpha (chromaKey ? 0.56f : 0.72f)
                                     : juce::Colours::white.interpolatedWith (PinkXP::face, 0.18f).withAlpha (chromaKey ? 0.64f : 0.84f));
                kp.whiteHi   = juce::Colours::white.withAlpha (dark ? 0.42f : 0.72f);
                kp.whiteLo   = PinkXP::dark.withAlpha (dark ? 0.36f : 0.24f);
                kp.blackBody = (dark ? PinkXP::content.darker (0.42f).withAlpha (0.82f)
                                     : PinkXP::ink.interpolatedWith (PinkXP::face, 0.25f).withAlpha (0.76f));
                kp.blackHi   = juce::Colours::white.withAlpha (0.28f);
                kp.divider   = (dark ? juce::Colours::white : PinkXP::ink).withAlpha (0.24f);
                kp.labelInk  = PinkXP::readableInkOn (PinkXP::content.overlaidWith (kp.whiteBody));
                break;

            case CraftSkin::neon:
                kp.whiteBody = (dark ? PinkXP::content.interpolatedWith (accent, 0.12f)
                                     : PinkXP::face.interpolatedWith (accent, 0.10f)).withAlpha (chromaKey ? 0.62f : 0.90f);
                kp.whiteHi   = accent.withAlpha (dark ? 0.58f : 0.48f);
                kp.whiteLo   = accent.withAlpha (dark ? 0.34f : 0.28f);
                kp.blackBody = (dark ? juce::Colour (0xFF090B12u).interpolatedWith (accent, 0.08f)
                                     : PinkXP::dark.darker (0.48f)).withAlpha (chromaKey ? 0.72f : 0.94f);
                kp.blackHi   = y2k::lab::secondaryAccent().withAlpha (0.45f);
                kp.divider   = accent.withAlpha (dark ? 0.42f : 0.32f);
                kp.labelInk  = PinkXP::Craft::readableAccentOn (accent, kp.whiteBody, 3.8f);
                kp.wireframeKeys = true;
                break;

            case CraftSkin::crt:
                kp.whiteBody = PinkXP::content.interpolatedWith (accent, dark ? 0.14f : 0.10f).withAlpha (chromaKey ? 0.58f : 0.92f);
                kp.whiteHi   = accent.withAlpha (dark ? 0.62f : 0.50f);
                kp.whiteLo   = accent.withAlpha (dark ? 0.36f : 0.28f);
                kp.blackBody = PinkXP::content.darker (dark ? 0.45f : 0.22f).withAlpha (chromaKey ? 0.68f : 0.95f);
                kp.blackHi   = accent.withAlpha (0.34f);
                kp.divider   = accent.withAlpha (dark ? 0.46f : 0.34f);
                kp.labelInk  = PinkXP::Craft::readableAccentOn (accent, kp.whiteBody, 4.0f);
                kp.wireframeKeys = true;
                break;
        }
        return kp;
    }

    // Subtle 4-corner theme motif accents matching Polar Radar's theme identity
    inline void drawCornerThemeMotifs (std::vector<float>& v,
                                       juce::Rectangle<float> pane,
                                       juce::Colour col,
                                       juce::Rectangle<float> clip)
    {
        if (pane.getWidth() < 84.0f || pane.getHeight() < 84.0f)
            return;
        const auto pat = PinkXP::getCurrentTheme().desktopPattern;
        const float sz = 3.0f;
        const float off = 8.0f;
        const float xs[4] = { pane.getX() + off, pane.getRight() - off, pane.getX() + off, pane.getRight() - off };
        const float ys[4] = { pane.getY() + off, pane.getY() + off, pane.getBottom() - off, pane.getBottom() - off };

        for (int i = 0; i < 4; ++i)
        {
            const float mx = xs[i], my = ys[i];
            switch (pat)
            {
                case PinkXP::DesktopPattern::pixelStars:
                    y2k::lab::appendClippedQuad (v, { mx - sz, my - 0.7f, sz * 2.0f, 1.4f }, clip, col);
                    y2k::lab::appendClippedQuad (v, { mx - 0.7f, my - sz, 1.4f, sz * 2.0f }, clip, col);
                    break;
                case PinkXP::DesktopPattern::hearts:
                    y2k::lab::appendBitmapGlyph (v, 43, { mx - sz, my - sz, sz * 2.0f, sz * 2.0f }, col, clip);
                    break;
                case PinkXP::DesktopPattern::bubbles:
                    y2k::lab::appendClippedCircleOutline (v, mx, my, sz * 0.85f, 0.9f, col, clip, 10);
                    break;
                case PinkXP::DesktopPattern::checker:
                    y2k::lab::appendClippedQuad (v, { mx - 2.0f, my - 2.0f, 2.0f, 2.0f }, clip, col);
                    y2k::lab::appendClippedQuad (v, { mx, my, 2.0f, 2.0f }, clip, col);
                    break;
                default:
                    y2k::lab::appendClippedQuad (v, { mx - 1.5f, my - 1.5f, 3.0f, 3.0f }, clip, col);
                    break;
            }
        }
    }
}

// ==========================================================
// AsyncAnalysisWorker -- Offloads 16384-pt FFT + YIN + Klapuri
// off the JUCE UI/MessageManager thread during live onFrame()
// ==========================================================
struct HarmonicRollModule::AsyncAnalysisWorker
{
    std::mutex              mtx;
    std::condition_variable cv;
    std::vector<float>      stagedMono;
    double                  targetSampleRate = 48000.0;
    y2k::harmonic::AnalysisConfig pendingCfg;
    bool                    needReset        = false;
    bool                    jobQueued        = false;
    bool                    stopRequested    = false;

    y2k::harmonic::AnalysisOutput published;
    uint64_t                publishedGen     = 0;

    y2k::harmonic::HarmonicPitchEngine workerEngine;
    std::thread             workerThread;

    AsyncAnalysisWorker (double sr)
        : targetSampleRate (sr)
    {
        stagedMono.reserve (8192);
        workerThread = std::thread ([this]() { runLoop(); });
    }

    ~AsyncAnalysisWorker()
    {
        {
            std::lock_guard<std::mutex> lk (mtx);
            stopRequested = true;
        }
        cv.notify_one();
        if (workerThread.joinable())
            workerThread.join();
    }

    void pushStereoAsMono (const float* left, const float* right, int count)
    {
        if (left == nullptr || right == nullptr || count <= 0)
            return;
        std::lock_guard<std::mutex> lk (mtx);
        // Cap backlog to 16384 samples so worker never falls behind on long pause
        if ((int) stagedMono.size() + count > y2k::harmonic::kRingCapacity)
            stagedMono.clear();
        const size_t oldSz = stagedMono.size();
        stagedMono.resize (oldSz + (size_t) count);
        float* dst = stagedMono.data() + oldSz;
        for (int i = 0; i < count; ++i)
            dst[i] = 0.5f * (left[i] + right[i]);
    }

    void setSampleRate (double sr)
    {
        std::lock_guard<std::mutex> lk (mtx);
        targetSampleRate = sr;
        needReset = true;
        stagedMono.clear();
    }

    void triggerAnalyse (const y2k::harmonic::AnalysisConfig& cfg)
    {
        {
            std::lock_guard<std::mutex> lk (mtx);
            pendingCfg = cfg;
            jobQueued  = true;
        }
        cv.notify_one();
    }

    bool pollResult (uint64_t& lastConsumedGen, y2k::harmonic::AnalysisOutput& out)
    {
        std::lock_guard<std::mutex> lk (mtx);
        if (publishedGen == lastConsumedGen)
            return false;
        out = published;
        lastConsumedGen = publishedGen;
        return true;
    }

    void runLoop()
    {
        std::vector<float> localMono;
        localMono.reserve (8192);
        double preparedSr = 0.0;

        for (;;)
        {
            y2k::harmonic::AnalysisConfig cfg;
            double srNow = 48000.0;
            bool doReset = false;

            {
                std::unique_lock<std::mutex> lk (mtx);
                cv.wait (lk, [this]() { return stopRequested || jobQueued; });
                if (stopRequested)
                    break;
                localMono.swap (stagedMono);
                stagedMono.clear();
                cfg     = pendingCfg;
                srNow   = targetSampleRate;
                doReset = needReset;
                needReset = false;
                jobQueued = false;
            }

            if (doReset || std::abs (srNow - preparedSr) > 0.5)
            {
                preparedSr = srNow;
                workerEngine.prepare (preparedSr);
            }
            if (! localMono.empty())
                workerEngine.pushMono (localMono.data(), (int) localMono.size());

            auto res = workerEngine.analyse (cfg);
            {
                std::lock_guard<std::mutex> lk (mtx);
                published = std::move (res);
                ++publishedGen;
            }
        }
    }
};

HarmonicRollModule::HarmonicRollModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::harmonicRoll),
      hub (h)
{
    setTitleText ("Transcriber");
    setDefaultSize (600, 300);
    setControlPanelEnabled (true);

    rollCols.assign ((size_t) (kHistoryCols * kNumSemitones), 0);
    preparedSampleRate = hub.getSampleRate();
    if (preparedSampleRate < 8000.0)
        preparedSampleRate = 44100.0;

    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.addFrameListener (this);
}

HarmonicRollModule::~HarmonicRollModule()
{
    releasePianoKey();
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Oscilloscope);
    asyncWorker_.reset();
}

juce::Rectangle<int> HarmonicRollModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content;
}

juce::Rectangle<int> HarmonicRollModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> HarmonicRollModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

HarmonicRollModule::PaneRects HarmonicRollModule::computePaneRects (juce::Rectangle<int> canvas) const noexcept
{
    PaneRects p;
    const auto inner = canvas.reduced (2);
    if (inner.getWidth() < 16 || inner.getHeight() < 16)
        return p;

    const int activeCount = (showRoll ? 1 : 0) + (showWheel ? 1 : 0) + (showTuner ? 1 : 0);
    constexpr int kDiv = 3;

    if (activeCount <= 1)
    {
        if (showRoll)       p.roll  = inner;
        else if (showWheel) p.wheel = inner;
        else                p.tuner = inner;
        return p;
    }

    const bool wide = inner.getWidth() >= (int) ((float) inner.getHeight() * 1.05f);

    // On strips the secondary split would cut the wheel and tuner below
    // their drawing limits. Keep the wheel square and give the roll the rest.
    const int length = wide ? inner.getWidth() : inner.getHeight();
    const int breadth = wide ? inner.getHeight() : inner.getWidth();
    const int minRoll = showRoll ? (wide ? 34 : 24) : 0;
    const int minTuner = showTuner ? (wide ? 48 : 36) : 0;
    const int usable = length - kDiv * (activeCount - 1);
    if (showWheel && (length >= 3 * breadth || (activeCount == 3 && breadth < 96))
        && usable >= minRoll + minTuner + 32)
    {
        const int wheel = juce::jmin (breadth, usable - minRoll - minTuner);
        const int rest = usable - wheel;
        const int tuner = ! showTuner ? 0 : ! showRoll ? rest
            : juce::jlimit (minTuner, rest - minRoll, wide ? rest / 3 : juce::jmin (144, rest / 3));
        auto remaining = inner;
        auto take = [&] (int span, juce::Rectangle<int>& divider)
        {
            auto pane = wide ? remaining.removeFromLeft (span) : remaining.removeFromTop (span);
            auto gap = wide ? remaining.removeFromLeft (kDiv) : remaining.removeFromTop (kDiv);
            divider = wide ? gap.reduced (1, 2) : gap.reduced (2, 1);
            return pane;
        };
        if (showRoll) p.roll = take (rest - tuner, p.divPrimary);
        p.wheel = showTuner ? take (wheel, showRoll ? p.divSecondary : p.divPrimary) : remaining;
        if (showTuner) p.tuner = remaining;
        return p;
    }

    if (activeCount == 2)
    {
        if (wide)
        {
            const float split = showRoll ? (showWheel ? 0.58f : 0.62f) : 0.50f;
            const int leftW = juce::jlimit (20, juce::jmax (20, inner.getWidth() - kDiv - 20),
                                            juce::roundToInt ((float) (inner.getWidth() - kDiv) * split));
            const auto leftR  = inner.withWidth (leftW);
            p.divPrimary      = { inner.getX() + leftW + 1, inner.getY() + 2, 1, juce::jmax (0, inner.getHeight() - 4) };
            const auto rightR = inner.withTrimmedLeft (leftW + kDiv);

            if (showRoll && showWheel)      { p.roll = leftR;  p.wheel = rightR; }
            else if (showRoll && showTuner) { p.roll = leftR;  p.tuner = rightR; }
            else                            { p.wheel = leftR; p.tuner = rightR; }
        }
        else
        {
            const float split = showRoll ? 0.58f : 0.54f;
            const int topH = juce::jlimit (20, juce::jmax (20, inner.getHeight() - kDiv - 20),
                                           juce::roundToInt ((float) (inner.getHeight() - kDiv) * split));
            const auto topR = inner.withHeight (topH);
            p.divPrimary    = { inner.getX() + 2, inner.getY() + topH + 1, juce::jmax (0, inner.getWidth() - 4), 1 };
            const auto botR = inner.withTrimmedTop (topH + kDiv);

            if (showRoll && showWheel)      { p.roll = topR;  p.wheel = botR; }
            else if (showRoll && showTuner) { p.roll = topR;  p.tuner = botR; }
            else                            { p.wheel = topR; p.tuner = botR; }
        }
        return p;
    }

    // All 3 active (default!)
    if (wide)
    {
        // Left 56% = Piano Roll, Right 44% = Top Chroma Wheel (58%) + Bottom Tuner (42%)
        const int leftW = juce::jlimit (30, juce::jmax (30, inner.getWidth() - kDiv - 30),
                                        juce::roundToInt ((float) (inner.getWidth() - kDiv) * 0.56f));
        p.roll       = inner.withWidth (leftW);
        p.divPrimary = { inner.getX() + leftW + 1, inner.getY() + 2, 1, juce::jmax (0, inner.getHeight() - 4) };

        const auto rightArea = inner.withTrimmedLeft (leftW + kDiv);
        const int topH = juce::jlimit (24, juce::jmax (24, rightArea.getHeight() - kDiv - 24),
                                       juce::roundToInt ((float) (rightArea.getHeight() - kDiv) * 0.56f));
        p.wheel        = rightArea.withHeight (topH);
        p.divSecondary = { rightArea.getX() + 2, rightArea.getY() + topH + 1, juce::jmax (0, rightArea.getWidth() - 4), 1 };
        p.tuner        = rightArea.withTrimmedTop (topH + kDiv);
    }
    else
    {
        // Top 54% = Piano Roll, Bottom 46% = Left Chroma Wheel (50%) + Right Tuner (50%)
        const int topH = juce::jlimit (30, juce::jmax (30, inner.getHeight() - kDiv - 30),
                                       juce::roundToInt ((float) (inner.getHeight() - kDiv) * 0.54f));
        p.roll       = inner.withHeight (topH);
        p.divPrimary = { inner.getX() + 2, inner.getY() + topH + 1, juce::jmax (0, inner.getWidth() - 4), 1 };

        const auto botArea = inner.withTrimmedTop (topH + kDiv);
        const int leftW = juce::jlimit (24, juce::jmax (24, botArea.getWidth() - kDiv - 24),
                                        (botArea.getWidth() - kDiv) / 2);
        p.wheel        = botArea.withWidth (leftW);
        p.divSecondary = { botArea.getX() + leftW + 1, botArea.getY() + 2, 1, juce::jmax (0, botArea.getHeight() - 4) };
        p.tuner        = botArea.withTrimmedLeft (leftW + kDiv);
    }

    return p;
}

void HarmonicRollModule::getVisibleMidiBounds (int& loMidi, int& hiMidi) const noexcept
{
    switch (octaveRange)
    {
        case OctaveRange::bass:  loMidi = 21; hiMidi = 59; break; // A0..B3 (808 / bass)
        case OctaveRange::mid:   loMidi = 36; hiMidi = 83; break; // C2..B5 (chords / piano)
        case OctaveRange::vocal: loMidi = 48; hiMidi = 96; break; // C3..C7 (vocal / lead)
        case OctaveRange::full:
        default:                 loMidi = 21; hiMidi = 96; break; // A0..C7
    }
}

juce::String HarmonicRollModule::midiToName (int midi)
{
    const int pc  = ((midi % 12) + 12) % 12;
    const int oct = (midi / 12) - 1;
    return juce::String (kNoteNames[pc]) + juce::String (oct);
}

void HarmonicRollModule::ensureNoteColorLut() const noexcept
{
    const juce::uint32 gen  = PinkXP::getAppearanceGeneration();
    const auto         skin = activeCraftSkin();
    const bool         dark = y2k::lab::isDarkCanvas();
    const int          cm   = (int) colorMode;
    const int          sk   = (int) skin;

    if (noteLutValid_ && noteLutGen_ == gen && noteLutColorMode_ == cm
        && noteLutSkin_ == sk && noteLutDark_ == dark)
        return;

    const bool hasSec = PinkXP::Craft::hasDistinctAccent2();
    const auto palId  = harmonicColorToPaletteId (colorMode);

    for (int idx = 0; idx < kNumSemitones; ++idx)
    {
        const int midi = kMinMidi + idx;
        const float normNote = (float) idx / (float) (kNumSemitones - 1);
        const juce::Colour dualBase = (colorMode == ColorMode::dual)
                                          ? y2k::palette::sampleDualPole (normNote, PinkXP::content, true, dark ? 2.8f : 2.5f)
                                          : juce::Colour {};
        const juce::Colour pitchBase = (colorMode == ColorMode::pitch)
                                           ? y2k::palette::pitchClassColour (midi % 12, dark, 1.0f)
                                           : juce::Colour {};

        for (int ei = 0; ei < kEnergyLutSteps; ++ei)
        {
            const float e = (float) ei / (float) (kEnergyLutSteps - 1);
            juce::Colour c;
            switch (colorMode)
            {
                case ColorMode::pitch:
                    c = pitchBase;
                    break;
                case ColorMode::theme:
                {
                    const float u = juce::jlimit (0.0f, 1.0f, normNote * 0.72f + e * 0.28f);
                    const float mapped = dark ? (0.20f + u * 0.80f) : (0.24f + u * 0.72f);
                    const auto rampC = PinkXP::sampleChartRamp (juce::jlimit (0.0f, 1.0f, mapped));
                    if (hasSec && normNote > 0.45f)
                    {
                        const auto secC = y2k::palette::meterSecondaryOn (PinkXP::content, false, rampC, dark ? 2.8f : 2.4f);
                        const float secMix = ((normNote - 0.45f) / 0.55f) * 0.46f;
                        c = PinkXP::Craft::interpolateVivid (rampC, secC, secMix);
                    }
                    else
                    {
                        c = rampC;
                    }
                    if (! dark)
                        c = c.withMultipliedSaturation (1.06f);
                    break;
                }
                case ColorMode::dual:
                {
                    c = dualBase;
                    if (dark && e > 0.75f)
                        c = PinkXP::Craft::adaptiveNeonCore (c, (e - 0.75f) * 1.6f);
                    break;
                }
                default:
                    c = y2k::palette::samplePalette (palId, e, ! dark);
                    break;
            }

            switch (skin)
            {
                case CraftSkin::chrome:
                    if (dark && e > 0.62f)
                        c = c.interpolatedWith (PinkXP::hl, (e - 0.62f) / 0.38f * 0.38f);
                    else if (! dark && e < 0.45f)
                        c = c.darker (0.16f);
                    break;
                case CraftSkin::glass:
                    if (dark)
                        c = c.interpolatedWith (juce::Colours::white, 0.14f);
                    else
                        c = c.withMultipliedSaturation (1.10f).darker (0.08f);
                    break;
                case CraftSkin::neon:
                    c = c.withMultipliedSaturation (1.16f);
                    if (dark && e > 0.65f)
                        c = PinkXP::Craft::adaptiveNeonCore (c, (e - 0.65f) / 0.35f * 0.52f);
                    break;
                case CraftSkin::crt:
                    if (dark && e > 0.68f)
                        c = PinkXP::Craft::adaptiveNeonCore (c, (e - 0.68f) / 0.32f * 0.48f);
                    else if (! dark)
                        c = c.darker (0.20f);
                    break;
                case CraftSkin::pixelXP:
                case CraftSkin::modern:
                default:
                    break;
            }

            noteLut_[(size_t) idx][(size_t) ei] = c;
        }
    }

    noteLutGen_       = gen;
    noteLutColorMode_ = cm;
    noteLutSkin_      = sk;
    noteLutDark_      = dark;
    noteLutValid_     = true;
}

juce::Colour HarmonicRollModule::noteColour (int midi, float energy01) const noexcept
{
    ensureNoteColorLut();
    const float e   = juce::jlimit (0.0f, 1.0f, energy01);
    const int   idx = juce::jlimit (0, kNumSemitones - 1, midi - kMinMidi);
    const int   ei  = juce::jlimit (0, kEnergyLutSteps - 1, juce::roundToInt (e * (float) (kEnergyLutSteps - 1)));
    return noteLut_[(size_t) idx][(size_t) ei].withMultipliedAlpha (0.28f + 0.72f * e);
}

void HarmonicRollModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

void HarmonicRollModule::updateAnalysis (const AnalyserHub::FrameSnapshot& frame, bool useAsyncWorker)
{
    const float dtSec = frame.dtSec;

    const double srNow = hub.getSampleRate();
    if (srNow > 1000.0 && std::abs (srNow - preparedSampleRate) > 1.0)
    {
        preparedSampleRate = srNow;
        if (useAsyncWorker)
        {
            if (asyncWorker_ != nullptr)
                asyncWorker_->setSampleRate (preparedSampleRate);
        }
        else
        {
            engine.prepare (preparedSampleRate);
        }
        hasOscCursor = false;
    }

    if (useAsyncWorker && asyncWorker_ == nullptr)
        asyncWorker_ = std::make_unique<AsyncAnalysisWorker> (preparedSampleRate > 1000.0 ? preparedSampleRate : 48000.0);

    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        const int kBufN = (int) std::min<size_t> ((size_t) AnalyserHub::oscilloscopeBufferSize,
                                                  std::min (frame.oscL.size(), frame.oscR.size()));
        int toTake = 0;

        if (kBufN > 0)
        {
            if (! hasOscCursor || frame.oscTotalSamples < lastOscTotal)
            {
                toTake = kBufN;
                hasOscCursor = true;
            }
            else
            {
                const juce::uint64 delta = frame.oscTotalSamples - lastOscTotal;
                toTake = (int) juce::jmin<juce::uint64> (delta, (juce::uint64) kBufN);
            }
            lastOscTotal = frame.oscTotalSamples;
        }

        if (toTake > 0)
        {
            const int offset = kBufN - toTake;
            if (useAsyncWorker)
                asyncWorker_->pushStereoAsMono (frame.oscL.data() + offset,
                                                frame.oscR.data() + offset,
                                                toTake);
            else
            {
                engine.prepare (preparedSampleRate > 1000.0 ? preparedSampleRate : 44100.0);
                engine.pushStereoAsMono (frame.oscL.data() + offset,
                                         frame.oscR.data() + offset,
                                         toTake);
            }
        }
    }

    analysisTimerSec += dtSec;
    if (analysisTimerSec >= 0.025f)
    {
        analysisTimerSec -= 0.025f;
        if (analysisTimerSec > 0.025f)
            analysisTimerSec = 0.0f;

        y2k::harmonic::AnalysisConfig cfg;
        cfg.sensitivity    = sensitivity;
        cfg.harmonicReject = harmonicReject;
        cfg.polyphonic     = polyphonic && (showRoll || showWheel);
        cfg.fftWindow      = fftWindow;
        getVisibleMidiBounds (cfg.minMidi, cfg.maxMidi);

        if (useAsyncWorker)
            asyncWorker_->triggerAnalyse (cfg);
        else
            lastResult = engine.analyse (cfg);
    }

    if (useAsyncWorker && asyncWorker_ != nullptr)
        asyncWorker_->pollResult (consumedAsyncGen_, lastResult);

    // 带短暂 65ms 防抖保持的包络平滑：避免多音追踪在瞬态偶发掉 1 帧时把持续音符条撕出闪动暗缝
    const float atk     = 1.0f - std::exp (-dtSec * 28.0f);
    const float trackDn = 1.0f - std::exp (-dtSec * 9.5f);
    const float holdRel = 1.0f - std::exp (-dtSec * 2.5f);
    const float rel     = 1.0f - std::exp (-dtSec * 11.0f);
    for (int i = 0; i < kNumSemitones; ++i)
    {
        const float target = lastResult.noteEnergy[(size_t) i];
        float       cur    = noteSmooth[(size_t) i];
        if (target >= 0.14f)
        {
            noteHoldSec[(size_t) i] = 0.065f;
            cur += (target - cur) * (target > cur ? atk : trackDn);
        }
        else if (noteHoldSec[(size_t) i] > 0.0f)
        {
            noteHoldSec[(size_t) i] = juce::jmax (0.0f, noteHoldSec[(size_t) i] - dtSec);
            cur += (target - cur) * holdRel;
        }
        else
        {
            cur += (target - cur) * rel;
        }
        if (cur < 0.008f)
            cur = 0.0f;
        noteSmooth[(size_t) i] = cur;
    }

    const float cSmooth = 1.0f - std::exp (-dtSec * 16.0f);
    const float tDecay  = std::exp (-dtSec * 2.6f);
    for (int pc = 0; pc < 12; ++pc)
    {
        chroma[(size_t) pc] += (lastResult.chroma[(size_t) pc] - chroma[(size_t) pc]) * cSmooth;
        chromaTrail[(size_t) pc] = juce::jmax (chroma[(size_t) pc], chromaTrail[(size_t) pc] * tDecay);
    }

    if (lastResult.pitchValid)
    {
        const bool noteChanged = (! tunerValid || lastResult.dominantMidi != tunerMidi);
        tunerValid      = true;
        tunerMidi       = lastResult.dominantMidi;
        tunerFreqHz     = lastResult.dominantFreqHz;
        tunerCents      = lastResult.dominantCents;
        tunerConfidence = lastResult.pitchConfidence;
        if (noteChanged)
            tunerSmoothCent = tunerCents;
        else
            tunerSmoothCent += (tunerCents - tunerSmoothCent) * (1.0f - std::exp (-dtSec * 20.0f));
    }
    else
    {
        tunerConfidence *= std::exp (-dtSec * 8.0f);
        if (tunerConfidence < 0.08f)
            tunerValid = false;
    }

    if (lastResult.pitchValid && ! lastResult.chordName.empty())
    {
        const juce::String nextLbl (lastResult.chordName);
        if (nextLbl == candidateLabel)
        {
            candidateHoldSec += dtSec;
            if (candidateHoldSec >= 0.055f || displayedLabel.isEmpty())
            {
                displayedLabel  = nextLbl;
                detectedRootPc  = lastResult.chordRootPc;
                labelConfidence = juce::jmax (lastResult.chordConfidence, lastResult.pitchConfidence);

                if (lastResult.isSingleNote)
                {
                    const int cInt = juce::roundToInt (tunerSmoothCent);
                    displayedSubLabel = juce::String (tunerFreqHz, 1) + " Hz  "
                                        + (cInt >= 0 ? "+" : "") + juce::String (cInt) + "c";
                }
                else
                {
                    int mids[8] {};
                    int nMids = 0;
                    for (const auto& n : lastResult.activeNotes)
                        if (nMids < 8)
                            mids[nMids++] = n.midi;
                    std::sort (mids, mids + nMids);
                    juce::String notesStr;
                    for (int k = 0; k < nMids && k < 4; ++k)
                    {
                        if (k > 0) notesStr += " ";
                        notesStr += midiToName (mids[k]);
                    }
                    displayedSubLabel = notesStr;
                }
            }
        }
        else
        {
            candidateLabel   = nextLbl;
            candidateHoldSec = 0.0f;
        }
    }
    else
    {
        labelConfidence *= std::exp (-dtSec * 5.0f);
        if (labelConfidence < 0.08f)
        {
            displayedLabel.clear();
            displayedSubLabel.clear();
            detectedRootPc = -1;
        }
    }

    if (! holdFreeze.active)
    {
        const float colRate = juce::jlimit (10.0f, 160.0f, scrollSpeed * 0.45f);
        rollColAccum += dtSec * colRate;
        const int steps = juce::jmin (6, (int) std::floor (rollColAccum));
        rollColAccum = juce::jlimit (0.0f, 0.9999f, rollColAccum - (float) steps);

        for (int s = 0; s < steps; ++s)
        {
            uint8_t* dst = rollCols.data() + (size_t) rollWriteCol * kNumSemitones;
            for (int n = 0; n < kNumSemitones; ++n)
                dst[n] = (uint8_t) juce::jlimit (0, 255, juce::roundToInt (noteSmooth[(size_t) n] * 255.0f));
            rollWriteCol = (rollWriteCol + 1) % kHistoryCols;
        }

        tunerHistAccum += dtSec * 36.0f;
        const int tSteps = juce::jmin (4, (int) std::floor (tunerHistAccum));
        tunerHistAccum -= (float) tSteps;
        for (int s = 0; s < tSteps; ++s)
        {
            tunerCentHist[(size_t) tunerHistWrite]  = tunerSmoothCent;
            tunerValidHist[(size_t) tunerHistWrite] = tunerValid ? 1 : 0;
            tunerHistWrite = (tunerHistWrite + 1) % kTunerHistLen;
        }
    }

    // 钢琴键按下视觉反馈衰减（按住期间锁定 1.0，松手后平滑回落）
    const float keyFlashDecay = std::exp (-dtSec * 5.2f);
    for (int n = 0; n < kNumSemitones; ++n)
    {
        if (pressedKeyMidi == kMinMidi + n)
        {
            keyPressFlash[(size_t) n] = 1.0f;
        }
        else if (keyPressFlash[(size_t) n] > 0.0f)
        {
            keyPressFlash[(size_t) n] *= keyFlashDecay;
            if (keyPressFlash[(size_t) n] < 0.01f)
                keyPressFlash[(size_t) n] = 0.0f;
        }
    }

    if (pressedKeyMidi >= kMinMidi)
    {
        keyBadgeAlpha = 1.0f;
    }
    else if (keyBadgeAlpha > 0.0f)
    {
        keyBadgeAlpha *= std::exp (-dtSec * 2.4f);
        if (keyBadgeAlpha < 0.01f)
            keyBadgeAlpha = 0.0f;
    }
}

void HarmonicRollModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this))
        return;

    updateAnalysis (frame, true);

    const auto curAppGen = PinkXP::getAppearanceGeneration();
    const auto curCanvas = canvasBounds();
    const juce::uint64 silentStateKey =
        ((juce::uint64) (uint32_t) curCanvas.getX() << 48)
        ^ ((juce::uint64) (uint32_t) curCanvas.getY() << 36)
        ^ ((juce::uint64) (uint32_t) curCanvas.getWidth() << 24)
        ^ ((juce::uint64) (uint32_t) curCanvas.getHeight() << 12)
        ^ ((juce::uint64) curAppGen * 2654435761ull)
        ^ ((juce::uint64) ((showRoll ? 1u : 0u) | (showWheel ? 2u : 0u) | (showTuner ? 4u : 0u)
                         | (showChord ? 8u : 0u) | (showGrid ? 16u : 0u)
                         | (PinkXP::isChromaKeySkin() ? 32u : 0u)
                         | ((uint32_t) octaveRange << 6) | ((uint32_t) colorMode << 9)));

    bool visualFullySilent = (! holdFreeze.active)
                          && (! hoverActive)
                          && (pressedKeyMidi < 0)
                          && (hoveredKeyMidi < 0)
                          && (keyBadgeAlpha <= 0.0f)
                          && (! tunerValid)
                          && displayedLabel.isEmpty();
    if (visualFullySilent)
    {
        for (int n = 0; n < kNumSemitones; ++n)
            if (noteSmooth[(size_t) n] > 0.0f || keyPressFlash[(size_t) n] > 0.0f)
                { visualFullySilent = false; break; }
    }
    if (visualFullySilent && showWheel)
    {
        for (int pc = 0; pc < 12; ++pc)
            if (chroma[(size_t) pc] > 0.05f || chromaTrail[(size_t) pc] > 0.05f)
                { visualFullySilent = false; break; }
    }
    if (visualFullySilent && showTuner)
    {
        for (int k = 0; k < kTunerHistLen; ++k)
            if (tunerValidHist[(size_t) k] != 0)
                { visualFullySilent = false; break; }
    }
    if (visualFullySilent && showRoll && ! rollCols.empty())
    {
        for (uint8_t v : rollCols)
            if (v > 14u) // 14 / 255 = 0.0549 <= kVisMin (0.055)
                { visualFullySilent = false; break; }
    }

    if (visualFullySilent && settledSilentKey_ == silentStateKey && hasLastOverlaySig_)
        return;

    if (wantsGlSnapshot())
        buildGlSnapshot();

    settledSilentKey_ = visualFullySilent ? silentStateKey : 0;

    // Build compact overlay signature so software CachedImage repaints ONLY when
    // visible text/badge/tuner/wheel-label/hover overlay state actually changes,
    // routing all other 60-120Hz frames through zero-CPU requestGlFrameOnly().
    uint16_t wheelMask = 0;
    if (showWheel)
    {
        for (int pc = 0; pc < 12; ++pc)
            if (chroma[(size_t) pc] > 0.25f)
                wheelMask |= (uint16_t) (1u << pc);
    }

    OverlayStateSig sig;
    sig.appearanceGen  = PinkXP::getAppearanceGeneration();
    sig.label          = showChord ? displayedLabel : juce::String{};
    sig.subLabel       = showChord ? displayedSubLabel : juce::String{};
    sig.rootPc         = detectedRootPc;
    sig.tunerValid     = showTuner && tunerValid;
    sig.tunerMidi      = sig.tunerValid ? tunerMidi : -1;
    sig.tunerCentHalf  = sig.tunerValid ? juce::roundToInt (tunerSmoothCent * 2.0f) : 0;
    sig.tunerFreqFifth = sig.tunerValid ? juce::roundToInt (tunerFreqHz * 5.0f) : 0;
    sig.wheelMask      = wheelMask;
    sig.pressedKey     = pressedKeyMidi;
    sig.hoveredKey     = hoveredKeyMidi;
    sig.lastPlayedKey  = (keyBadgeAlpha > 0.08f) ? lastPlayedKeyMidi : -1;
    sig.keyBadgeQ      = juce::roundToInt (keyBadgeAlpha * 16.0f);
    sig.hoverActive    = hoverActive;
    sig.hoverX         = hoverActive ? hoverPos.x : 0;
    sig.hoverY         = hoverActive ? hoverPos.y : 0;
    sig.flags          = (uint8_t) ((showRoll ? 1 : 0) | (showWheel ? 2 : 0)
                                    | (showTuner ? 4 : 0) | (showChord ? 8 : 0)
                                    | (showGrid ? 64 : 0)
                                    | (((int) octaveRange & 3) << 4));
    sig.colorModeIdx   = (uint8_t) colorMode;

    const bool interactiveChanged = (! hasLastOverlaySig_)
                                    || (sig.appearanceGen != lastOverlaySig_.appearanceGen)
                                    || (sig.pressedKey    != lastOverlaySig_.pressedKey)
                                    || (sig.hoveredKey    != lastOverlaySig_.hoveredKey)
                                    || (sig.hoverActive   != lastOverlaySig_.hoverActive)
                                    || (sig.hoverX        != lastOverlaySig_.hoverX)
                                    || (sig.hoverY        != lastOverlaySig_.hoverY)
                                    || (sig.flags         != lastOverlaySig_.flags)
                                    || (sig.colorModeIdx  != lastOverlaySig_.colorModeIdx);

    bool needOverlayRepaint = interactiveChanged;
    if (! needOverlayRepaint && sig != lastOverlaySig_)
    {
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (nowMs - lastOverlayPaintMs_ >= 62.5) // ~16Hz cadence for numeric chord/tuner readout updates
            needOverlayRepaint = true;
    }

    if (needOverlayRepaint || ! requestGlFrameOnly())
    {
        lastOverlaySig_     = std::move (sig);
        hasLastOverlaySig_  = true;
        lastOverlayPaintMs_ = juce::Time::getMillisecondCounterHiRes();
        repaintFrameContent();
    }
}

void HarmonicRollModule::buildPianoRollVerts (std::vector<float>& v, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 30 || pane.getHeight() < 24)
        return;

    const auto clip      = pane.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark      = y2k::lab::isDarkCanvas();
    const auto skin      = activeCraftSkin();
    const auto& tokens   = PinkXP::getSkinTokens();
    const auto accentA   = y2k::lab::primaryAccent();

    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const int numVis = hiMidi - loMidi + 1;

    const int keyW = keyStripWidthFor (pane);
    const auto keyRect  = juce::Rectangle<float> ((float) pane.getX(),
                                                  (float) pane.getY(),
                                                  (float) keyW,
                                                  (float) pane.getHeight());
    const auto rollRect = juce::Rectangle<float> (keyRect.getRight() + 2.0f,
                                                  keyRect.getY(),
                                                  juce::jmax (10.0f, (float) pane.getRight() - (keyRect.getRight() + 2.0f)),
                                                  keyRect.getHeight());

    const float rowH = rollRect.getHeight() / (float) numVis;

    // 1) Reference grid & black-key lanes
    if (! chromaKey && showGrid)
    {
        juce::Colour laneShade;
        juce::Colour octBase = PinkXP::ink;
        switch (skin)
        {
            case CraftSkin::neon:
                laneShade = dark ? juce::Colour (0xFF060812u).withAlpha (0.34f)
                                 : PinkXP::ink.withAlpha (0.06f);
                octBase   = accentA;
                break;
            case CraftSkin::crt:
                laneShade = dark ? accentA.withAlpha (0.06f)
                                 : PinkXP::ink.withAlpha (0.07f);
                octBase   = accentA;
                break;
            case CraftSkin::glass:
                laneShade = dark ? juce::Colours::white.withAlpha (0.045f)
                                 : PinkXP::ink.withAlpha (0.045f);
                break;
            case CraftSkin::chrome:
                laneShade = dark ? juce::Colours::black.withAlpha (0.28f)
                                 : PinkXP::dark.withAlpha (0.07f);
                break;
            case CraftSkin::pixelXP:
            case CraftSkin::modern:
            default:
                laneShade = dark ? juce::Colours::black.withAlpha (0.22f)
                                 : PinkXP::ink.withAlpha (0.055f);
                break;
        }

        for (int i = 0; i < numVis; ++i)
        {
            const int midi = loMidi + i;
            const float yBottom = rollRect.getBottom() - (float) i * rowH;
            const float yTop    = yBottom - rowH;
            if (isBlackKey (midi))
                y2k::lab::appendClippedQuad (v, { rollRect.getX(), yTop, rollRect.getWidth(), rowH }, clip, laneShade);
            if ((midi % 12) == 0)
            {
                const float ly = tokens.pixelSnapped ? std::floor (yBottom) : yBottom;
                GlDirectModuleBase::appendGridLine (v, rollRect.getX(), ly, rollRect.getRight(), ly, true, octBase);
            }
        }
    }

    // 2) Scrolling note ribbons (sub-pixel continuous shift + zero-overlap run coalescing)
    //    · 使用 rollColAccum * colW 做连续亚像素右移，并用 c=0 实时生长列无缝填补琴键接缝；
    //    · 同音高连续列归并为共享精确浮点边界的水平条带，彻底消除旧版 floor/ceil + 0.45px
    //      半透明重叠造成的 1x/2x/3x 过绘明暗闪动与 CRT 奇偶列频闪。
    const auto  rollClip = rollRect.getIntersection (clip);
    const float colW     = rollRect.getWidth() / (float) kHistoryCols;
    const float subShift = juce::jlimit (0.0f, colW, rollColAccum * colW);
    const float gapY     = (rowH > 4.0f) ? ((skin == CraftSkin::pixelXP) ? 1.0f : 0.6f) : 0.0f;
    const float invRollW = 1.0f / juce::jmax (1.0f, rollRect.getWidth());

    static constexpr float kVisMin  = 0.055f;
    static constexpr float kVisFull = 0.140f;
    static constexpr int   kTotalSlots = kHistoryCols + 1; // slot 0 = live tip, 1..kHistoryCols = ring history

    auto xEdgeOf = [&] (int slot) noexcept -> float
    {
        if (slot <= 0)
            return rollRect.getX();
        return rollRect.getX() + subShift + (float) (slot - 1) * colW;
    };

    auto ageFadeAtX = [&] (float x) noexcept -> float
    {
        const float u = juce::jlimit (0.0f, 1.0f, (x - rollRect.getX()) * invRollW);
        return 1.0f - 0.50f * u;
    };

    auto visFadeOf = [] (float e) noexcept -> float
    {
        if (e <= kVisMin)  return 0.0f;
        if (e >= kVisFull) return 1.0f;
        return (e - kVisMin) / (kVisFull - kVisMin);
    };

    std::array<float, kHistoryCols + 1> rowEnergy {};

    if (! rollClip.isEmpty())
    {
        for (int i = 0; i < numVis; ++i)
        {
            const int midi    = loMidi + i;
            const int noteIdx = midi - kMinMidi;

            rowEnergy[0] = noteSmooth[(size_t) noteIdx];
            bool anyActive = (rowEnergy[0] > kVisMin);
            for (int c = 0; c < kHistoryCols; ++c)
            {
                const int ringIdx = (rollWriteCol - 1 - c + kHistoryCols) % kHistoryCols;
                const float e = (float) rollCols[(size_t) ringIdx * kNumSemitones + (size_t) noteIdx] * (1.0f / 255.0f);
                rowEnergy[(size_t) (c + 1)] = e;
                if (e > kVisMin)
                    anyActive = true;
            }
            if (! anyActive)
                continue;

            const float yBottom = rollRect.getBottom() - (float) i * rowH;
            const float yTop    = yBottom - rowH;
            float ry = yTop + gapY * 0.5f;
            float rh = juce::jmax (1.5f, rowH - gapY);
            if (skin == CraftSkin::pixelXP || skin == CraftSkin::crt)
            {
                ry = std::floor (ry);
                rh = juce::jmax (1.5f, std::floor (rh));
            }

            auto colourAt = [&] (float e, float x) noexcept -> juce::Colour
            {
                return noteColour (midi, e).withMultipliedAlpha (ageFadeAtX (x) * visFadeOf (e));
            };

            int slot = 0;
            while (slot < kTotalSlots)
            {
                if (rowEnergy[(size_t) slot] <= kVisMin)
                {
                    ++slot;
                    continue;
                }

                const int runStart = slot;
                while (slot < kTotalSlots && rowEnergy[(size_t) slot] > kVisMin)
                    ++slot;
                const int runEnd = slot;

                const float xRun0 = xEdgeOf (runStart);
                const float xRun1 = xEdgeOf (runEnd);
                const float wRun  = xRun1 - xRun0;
                if (wRun <= 0.05f || xRun1 <= rollClip.getX() || xRun0 >= rollClip.getRight())
                    continue;

                if (isThemeExclusive())
                {
                    // Draw a single ribbon per note. Sample the existing energy
                    // history in fixed slots, keeping their edges continuous
                    // through a scroll, rather than retessellating the entire
                    // note whenever it grows by a pixel.
                    y2k::exclusive::Trace track{v,rollClip};
                    const int step=juce::jmax(1,int(3.f/juce::jmax(.001f,colW)));
                    const float cy=ry+.5f*rh;
                    const float thick=juce::jmax(1.15f,rh*.85f);
                    const auto inkBase=y2k::exclusive::pigment(noteColour(midi,.9f),3.2f);
                    auto dye=[&](int j,float x)
                    {
                        const float energy=rowEnergy[(size_t)j];
                        const auto raw=colourAt(energy,x);
                        return inkBase.withAlpha(juce::jmin(1.f,raw.getFloatAlpha()*1.62f));
                    };
                    for (int j=runStart; j<runEnd; j+=step)
                    {
                        const int last=juce::jmin(runEnd,j+step);
                        const auto x=xEdgeOf(j), end=xEdgeOf(last);
                        const auto left=dye(j,x), right=dye(juce::jmin(last,runEnd-1),end);
                        y2k::lab::appendClippedGradQuadH(v,{x,cy-thick*.5f,end-x,thick},rollClip,left,right);
                    }
                    // Only one end cap at note-on. In miniature views the key
                    // remains legible, even with adjacent semitones sounding.
                    const auto ink=dye(runEnd-1,xRun1);
                    const float r=juce::jmin(5.f,thick*.46f,wRun*.46f);
                    if (r>=1.3f)
                        track.joint({xRun1-r,cy},r,ink.brighter(.42f),1);
                    if (runStart==0)
                        track.line({xRun0,cy},{juce::jmin(xRun1,xRun0+4),cy},thick,dye(0,xRun0).brighter(.5f));
                    if (thick>3.f && track.skin!=5 && wRun>6.f)
                    {
                        const auto gleam=dye(runStart,xRun0).interpolatedWith(juce::Colours::white,.48f)
                                                        .withMultipliedAlpha(.57f);
                        track.line({xRun0+1,ry+thick*.28f},{xRun1-1,ry+thick*.28f},.78f,gleam);
                    }
                    continue;
                }
                // 1) 整段底影 / 外发光（按连续音符条一次性绘制，绝无逐列重叠闪缝）
                if (! chromaKey)
                {
                    if (skin == CraftSkin::pixelXP && rh >= 3.0f)
                    {
                        const auto shL = PinkXP::dark.withAlpha (ageFadeAtX (xRun0) * 0.35f * visFadeOf (rowEnergy[(size_t) runStart]));
                        const auto shR = PinkXP::dark.withAlpha (ageFadeAtX (xRun1) * 0.35f * visFadeOf (rowEnergy[(size_t) (runEnd - 1)]));
                        y2k::lab::appendClippedGradQuadH (v, { xRun0, ry + rh, wRun, 1.0f }, rollClip, shL, shR);
                    }
                    else if (skin == CraftSkin::neon || skin == CraftSkin::crt)
                    {
                        const float padGlow = (skin == CraftSkin::neon) ? 1.4f : 0.8f;
                        const float aMul    = (skin == CraftSkin::neon) ? (dark ? 0.26f : 0.16f)
                                                                        : (dark ? 0.24f : 0.14f);
                        int g0 = runStart;
                        while (g0 < runEnd)
                        {
                            const float eBase = rowEnergy[(size_t) g0];
                            int g1 = g0 + 1;
                            while (g1 < runEnd && (g1 - g0) < 12 && std::abs (rowEnergy[(size_t) g1] - eBase) <= 0.08f)
                                ++g1;
                            const float gx0 = xEdgeOf (g0);
                            const float gx1 = xEdgeOf (g1);
                            const auto gcL = colourAt (rowEnergy[(size_t) g0], gx0).withMultipliedAlpha (aMul);
                            const auto gcR = colourAt (rowEnergy[(size_t) (g1 - 1)], gx1).withMultipliedAlpha (aMul);
                            y2k::lab::appendClippedGradQuadH (v, { gx0, ry - padGlow, gx1 - gx0, rh + padGlow * 2.0f },
                                                              rollClip, gcL, gcR);
                            g0 = g1;
                        }
                    }
                    else if (skin == CraftSkin::glass)
                    {
                        int g0 = runStart;
                        while (g0 < runEnd)
                        {
                            if (rowEnergy[(size_t) g0] <= 0.35f) { ++g0; continue; }
                            int g1 = g0 + 1;
                            while (g1 < runEnd && rowEnergy[(size_t) g1] > 0.35f && (g1 - g0) < 12)
                                ++g1;
                            const float gx0 = xEdgeOf (g0);
                            const float gx1 = xEdgeOf (g1);
                            const float aMul = dark ? 0.24f : 0.14f;
                            const auto gcL = colourAt (rowEnergy[(size_t) g0], gx0).withMultipliedAlpha (aMul);
                            const auto gcR = colourAt (rowEnergy[(size_t) (g1 - 1)], gx1).withMultipliedAlpha (aMul);
                            y2k::lab::appendClippedGradQuadH (v, { gx0, ry - 0.8f, gx1 - gx0, rh + 1.6f },
                                                              rollClip, gcL, gcR);
                            g0 = g1;
                        }
                    }
                }

                // 2) 主音符条带（相邻能量相近的列合并，共享精确浮点边界，零重叠）
                int s0 = runStart;
                while (s0 < runEnd)
                {
                    const float eBase = rowEnergy[(size_t) s0];
                    int s1 = s0 + 1;
                    while (s1 < runEnd && (s1 - s0) < 10 && std::abs (rowEnergy[(size_t) s1] - eBase) <= 0.055f)
                        ++s1;

                    const float sx0 = xEdgeOf (s0);
                    const float sx1 = xEdgeOf (s1);
                    const float sw  = sx1 - sx0;
                    if (sw > 0.01f)
                    {
                        const float eL = rowEnergy[(size_t) s0];
                        const float eR = rowEnergy[(size_t) (s1 - 1)];
                        const auto  cL = colourAt (eL, sx0);
                        const auto  cR = colourAt (eR, sx1);

                        if (skin == CraftSkin::chrome)
                        {
                            const float eMid = 0.5f * (eL + eR);
                            const auto cMid  = colourAt (eMid, 0.5f * (sx0 + sx1));
                            const auto hiC   = cMid.interpolatedWith (PinkXP::hl, dark ? 0.52f : 0.40f);
                            const auto loC   = cMid.darker (0.28f);
                            y2k::lab::appendClippedGradQuadV (v, { sx0, ry, sw, rh }, rollClip, hiC, loC);
                        }
                        else if (skin == CraftSkin::glass)
                        {
                            y2k::lab::appendClippedGradQuadH (v, { sx0, ry, sw, rh }, rollClip,
                                                              cL.withMultipliedAlpha (0.80f),
                                                              cR.withMultipliedAlpha (0.80f));
                        }
                        else
                        {
                            y2k::lab::appendClippedGradQuadH (v, { sx0, ry, sw, rh }, rollClip, cL, cR);
                        }
                    }
                    s0 = s1;
                }

                // 3) 整段顶沿高光 / 内芯辉光（零重叠绘制）
                if (skin == CraftSkin::device && rh >= 3.f && wRun >= 4.f)
                {
                    // One leading mark per continuous note, independent of how
                    // many spectral history segments were merged above.
                    const float r = juce::jmin (4.f, .45f * juce::jmin (rh, wRun));
                    const auto note = colourAt (rowEnergy[(size_t) runStart], xRun0);
                    y2k::lab::device::marker (v, PinkXP::getCurrentSkin(), xRun0 + r, ry + .5f * rh, r,
                                               PinkXP::readableInkOn (note).withAlpha (note.getFloatAlpha() * .78f), rollClip);
                }
                else if (skin == CraftSkin::pixelXP && rh >= 3.0f)
                {
                    int h0 = runStart;
                    while (h0 < runEnd)
                    {
                        if (rowEnergy[(size_t) h0] <= 0.36f) { ++h0; continue; }
                        int h1 = h0 + 1;
                        while (h1 < runEnd && rowEnergy[(size_t) h1] > 0.36f) ++h1;
                        const float hx0 = xEdgeOf (h0), hx1 = xEdgeOf (h1);
                        y2k::lab::appendClippedGradQuadH (v, { hx0, ry, hx1 - hx0, 1.0f }, rollClip,
                                                          PinkXP::hl.withAlpha (ageFadeAtX (hx0) * 0.58f),
                                                          PinkXP::hl.withAlpha (ageFadeAtX (hx1) * 0.58f));
                        h0 = h1;
                    }
                }
                else if (skin == CraftSkin::chrome && rh >= 3.0f)
                {
                    y2k::lab::appendClippedGradQuadH (v, { xRun0, ry, wRun, 0.9f }, rollClip,
                                                      PinkXP::hl.withAlpha (ageFadeAtX (xRun0) * 0.65f),
                                                      PinkXP::hl.withAlpha (ageFadeAtX (xRun1) * 0.65f));
                }
                else if (skin == CraftSkin::modern && rh >= 3.0f)
                {
                    int h0 = runStart;
                    while (h0 < runEnd)
                    {
                        if (rowEnergy[(size_t) h0] <= 0.55f) { ++h0; continue; }
                        int h1 = h0 + 1;
                        while (h1 < runEnd && rowEnergy[(size_t) h1] > 0.55f && (h1 - h0) < 12) ++h1;
                        const float hx0 = xEdgeOf (h0), hx1 = xEdgeOf (h1);
                        const auto hcL = PinkXP::Craft::adaptiveNeonCore (noteColour (midi, rowEnergy[(size_t) h0]), 0.32f)
                                             .withAlpha (ageFadeAtX (hx0) * 0.72f);
                        const auto hcR = PinkXP::Craft::adaptiveNeonCore (noteColour (midi, rowEnergy[(size_t) (h1 - 1)]), 0.32f)
                                             .withAlpha (ageFadeAtX (hx1) * 0.72f);
                        y2k::lab::appendClippedGradQuadH (v, { hx0, ry, hx1 - hx0, 1.0f }, rollClip, hcL, hcR);
                        h0 = h1;
                    }
                }
                else if (skin == CraftSkin::glass && rh >= 2.6f)
                {
                    const float aBase = dark ? 0.30f : 0.42f;
                    y2k::lab::appendClippedGradQuadH (v, { xRun0, ry, wRun, rh * 0.42f }, rollClip,
                                                      juce::Colours::white.withAlpha (ageFadeAtX (xRun0) * aBase),
                                                      juce::Colours::white.withAlpha (ageFadeAtX (xRun1) * aBase));
                }
                else if ((skin == CraftSkin::neon || skin == CraftSkin::crt) && rh >= 2.5f)
                {
                    const float thresh = (skin == CraftSkin::neon) ? 0.42f : 0.48f;
                    const float coreFrac = (skin == CraftSkin::neon) ? 0.38f : 0.30f;
                    const float whMix    = (skin == CraftSkin::neon) ? 0.72f : 0.58f;
                    const float coreA    = (skin == CraftSkin::neon) ? 0.94f : 0.90f;
                    const float ch       = juce::jmax (1.0f, rh * coreFrac);
                    const float cyTop    = ry + (rh - ch) * 0.5f;

                    int h0 = runStart;
                    while (h0 < runEnd)
                    {
                        if (rowEnergy[(size_t) h0] <= thresh) { ++h0; continue; }
                        int h1 = h0 + 1;
                        while (h1 < runEnd && rowEnergy[(size_t) h1] > thresh && (h1 - h0) < 12) ++h1;
                        const float hx0 = xEdgeOf (h0), hx1 = xEdgeOf (h1);
                        const auto hcL = PinkXP::Craft::adaptiveNeonCore (noteColour (midi, rowEnergy[(size_t) h0]), whMix)
                                             .withAlpha (ageFadeAtX (hx0) * coreA);
                        const auto hcR = PinkXP::Craft::adaptiveNeonCore (noteColour (midi, rowEnergy[(size_t) (h1 - 1)]), whMix)
                                             .withAlpha (ageFadeAtX (hx1) * coreA);
                        y2k::lab::appendClippedGradQuadH (v, { hx0, cyTop, hx1 - hx0, ch }, rollClip, hcL, hcR);
                        h0 = h1;
                    }
                }
            }
        }
    }

    // 2.5) Playable piano key lane feedback beam across the roll
    for (int i = 0; i < numVis; ++i)
    {
        const int midi = loMidi + i;
        const int noteIdx = midi - kMinMidi;
        const float press = keyPressFlash[(size_t) noteIdx];
        if (press <= 0.01f)
            continue;

        const float yBottom = rollRect.getBottom() - (float) i * rowH;
        const float yTop    = yBottom - rowH;
        const auto glowCol  = noteColour (midi, 1.0f);
        const float laneA   = press * (dark ? 0.34f : 0.24f);
        y2k::lab::appendClippedGradQuadH (v, { rollRect.getX(), yTop, rollRect.getWidth(), rowH }, clip,
                                          glowCol.withAlpha (laneA), glowCol.withAlpha (laneA * 0.08f));
        if (rowH >= 2.2f)
        {
            const float cy = yTop + rowH * 0.5f;
            const auto coreC = (skin == CraftSkin::pixelXP)
                                   ? PinkXP::hl.withAlpha (press * 0.72f)
                                   : PinkXP::Craft::adaptiveNeonCore (glowCol, 0.70f).withAlpha (press * 0.85f);
            y2k::lab::appendClippedGradQuadH (v, { rollRect.getX(), cy - 0.5f, rollRect.getWidth() * 0.65f, 1.0f },
                                              clip, coreC, coreC.withAlpha (0.0f));
        }
    }

    // 3) Piano keyboard strip
    const auto kp = computeKeyPalette (skin, dark, chromaKey);

    for (int i = 0; i < numVis; ++i)
    {
        const int midi    = loMidi + i;
        const int noteIdx = midi - kMinMidi;
        const float e     = noteSmooth[(size_t) noteIdx];
        const float press = keyPressFlash[(size_t) noteIdx];
        const bool isPressed = (midi == pressedKeyMidi);
        const bool isHovered = (midi == hoveredKeyMidi && ! isPressed);
        const bool blk    = isBlackKey (midi);

        const float yBottom = keyRect.getBottom() - (float) i * rowH;
        const float yTop    = yBottom - rowH;
        const float kw      = blk ? (keyRect.getWidth() * 0.66f) : keyRect.getWidth();

        if (! blk)
        {
            const juce::Rectangle<float> r { keyRect.getX(), yTop, keyRect.getWidth(), rowH };
            if (skin == CraftSkin::chrome)
            {
                y2k::lab::appendClippedGradQuadH (v, r, clip, kp.whiteHi, kp.whiteLo);
            }
            else if (skin == CraftSkin::glass)
            {
                y2k::lab::appendClippedGradQuadV (v, r, clip, kp.whiteHi, kp.whiteBody);
            }
            else if (skin == CraftSkin::pixelXP)
            {
                y2k::lab::appendClippedQuad (v, r, clip, kp.whiteBody);
                if (rowH >= 3.0f)
                {
                    y2k::lab::appendClippedQuad (v, { r.getX(), r.getY(), r.getWidth(), 1.0f }, clip, kp.whiteHi);
                    y2k::lab::appendClippedQuad (v, { r.getX(), r.getY(), 1.0f, r.getHeight() }, clip, kp.whiteHi);
                }
            }
            else
            {
                y2k::lab::appendClippedQuad (v, r, clip, kp.whiteBody);
                if (kp.wireframeKeys && rowH >= 3.0f)
                    y2k::lab::appendClippedQuad (v, { r.getX(), r.getY(), 1.5f, r.getHeight() }, clip, kp.whiteHi);
            }
        }
        else
        {
            const juce::Rectangle<float> bgR  { keyRect.getX() + kw, yTop, keyRect.getWidth() - kw, rowH };
            const juce::Rectangle<float> blkR { keyRect.getX(), yTop, kw, rowH };
            y2k::lab::appendClippedQuad (v, bgR, clip, kp.whiteBody.withMultipliedAlpha (0.82f));
            if (skin == CraftSkin::chrome)
                y2k::lab::appendClippedGradQuadH (v, blkR, clip, kp.blackBody.brighter (0.18f), kp.blackBody);
            else
                y2k::lab::appendClippedQuad (v, blkR, clip, kp.blackBody);

            if (rowH >= 3.0f)
            {
                if (skin == CraftSkin::pixelXP || skin == CraftSkin::chrome)
                    y2k::lab::appendClippedQuad (v, { blkR.getX() + 1.0f, blkR.getY() + 0.5f,
                                                      juce::jmax (1.0f, blkR.getWidth() - 2.0f), 1.0f }, clip, kp.blackHi);
                else if (kp.wireframeKeys)
                    y2k::lab::appendClippedBorder (v, blkR, 0.8f, kp.blackHi, clip);
            }
        }

        if (skin == CraftSkin::device && blk && rowH >= 2.5f && ! chromaKey)
        {
            const float r = juce::jmin (3.2f, rowH * .45f);
            y2k::lab::device::marker (v, PinkXP::getCurrentSkin(), keyRect.getX() + kw - r - 1.f,
                                       yTop + rowH * .5f, r, kp.blackHi, clip);
        }

        if (isHovered && press <= 0.05f)
        {
            const auto hoverTint = noteColour (midi, 0.85f).withAlpha (dark ? 0.36f : 0.28f);
            const juce::Rectangle<float> hovR { keyRect.getX(), yTop, kw, rowH };
            y2k::lab::appendClippedQuad (v, hovR, clip, hoverTint);
            y2k::lab::appendClippedQuad (v, { keyRect.getX() + kw - 2.0f, yTop, 2.0f, rowH }, clip,
                                         PinkXP::hl.withAlpha (0.72f));
        }

        const float litLevel = juce::jmax (e, press);
        if (litLevel > 0.08f)
        {
            const auto lit = noteColour (midi, juce::jmax (0.48f, litLevel))
                                 .withAlpha (juce::jlimit (0.0f, 1.0f, 0.45f + litLevel * 0.55f));
            const float indent = isPressed ? 2.0f : (press > 0.25f ? 1.0f : 0.0f);
            const juce::Rectangle<float> litR { keyRect.getX() + indent, yTop,
                                                juce::jmax (2.0f, kw - indent), rowH };
            if (skin == CraftSkin::neon && ! chromaKey)
                y2k::lab::appendClippedQuad (v, litR.expanded (0.0f, 1.2f + press * 0.8f), clip,
                                             lit.withMultipliedAlpha (0.28f + press * 0.16f));

            if (indent > 0.0f)
            {
                // 物理按下凹陷阴影（硬边像素/金属触感）
                y2k::lab::appendClippedQuad (v, { keyRect.getX(), yTop, indent, rowH }, clip,
                                             PinkXP::dark.withAlpha (0.85f));
                if (rowH >= 3.0f)
                    y2k::lab::appendClippedQuad (v, { litR.getX(), yTop, litR.getWidth(), 1.0f }, clip,
                                                 PinkXP::dark.withAlpha (0.65f));
            }

            if (skin == CraftSkin::chrome)
                y2k::lab::appendClippedGradQuadH (v, litR, clip, lit.interpolatedWith (PinkXP::hl, 0.35f), lit);
            else
                y2k::lab::appendClippedQuad (v, litR, clip, lit);

            if (skin == CraftSkin::glass && rowH >= 2.5f)
                y2k::lab::appendClippedQuad (v, { litR.getX(), litR.getY(), litR.getWidth(), rowH * 0.42f }, clip,
                                             juce::Colours::white.withAlpha (0.35f));

            const auto tipCol = (skin == CraftSkin::pixelXP)
                                    ? PinkXP::hl.withAlpha (0.95f)
                                    : PinkXP::Craft::adaptiveNeonCore (lit, 0.68f + press * 0.22f);
            const float tipW = (isPressed || press > 0.4f) ? 4.0f : 3.0f;
            y2k::lab::appendClippedQuad (v, { keyRect.getX() + kw - tipW, yTop, tipW, rowH }, clip, tipCol);
        }

        if (rowH >= 2.5f)
            y2k::lab::appendClippedQuad (v, { keyRect.getX(), yBottom - 0.7f, keyRect.getWidth(), 0.7f }, clip, kp.divider);
    }

    // 4) Keyboard / roll seam rail (skin-crafted)
    if (skin == CraftSkin::pixelXP || skin == CraftSkin::chrome)
    {
        y2k::lab::appendClippedQuad (v, { keyRect.getRight(), keyRect.getY(), 1.0f, keyRect.getHeight() }, clip,
                                     PinkXP::dark.withAlpha (chromaKey ? 0.55f : 0.85f));
        y2k::lab::appendClippedQuad (v, { keyRect.getRight() + 1.0f, keyRect.getY(), 1.0f, keyRect.getHeight() }, clip,
                                     PinkXP::hl.withAlpha (chromaKey ? 0.40f : 0.70f));
    }
    else if (skin == CraftSkin::neon || skin == CraftSkin::crt)
    {
        appendCraftStroke (v, keyRect.getRight() + 1.0f, keyRect.getY(),
                           keyRect.getRight() + 1.0f, keyRect.getBottom(),
                           0.95f, accentA.withAlpha (chromaKey ? 0.65f : 0.82f), clip, skin, chromaKey);
    }
    else
    {
        y2k::lab::appendClippedQuad (v, { keyRect.getRight(), keyRect.getY(), 1.5f, keyRect.getHeight() }, clip,
                                     PinkXP::ink.withAlpha (chromaKey ? 0.45f : 0.36f));
    }

    // 5) Hover crosshair
    if (hoverActive && rollRect.contains (hoverPos.toFloat()))
    {
        const auto hCol = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 3.0f).withAlpha (0.78f);
        appendCraftStroke (v, rollRect.getX(), (float) hoverPos.y, rollRect.getRight(), (float) hoverPos.y,
                           0.6f, hCol, clip, skin, chromaKey);
        appendCraftStroke (v, (float) hoverPos.x, rollRect.getY(), (float) hoverPos.x, rollRect.getBottom(),
                           0.5f, hCol.withMultipliedAlpha (0.55f), clip, skin, chromaKey);
    }
}

void HarmonicRollModule::buildChromaWheelVerts (std::vector<float>& v, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 24 || pane.getHeight() < 24)
        return;

    const auto clip      = pane.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark      = y2k::lab::isDarkCanvas();
    const auto skin      = activeCraftSkin();
    const auto accentA   = y2k::lab::primaryAccent();
    const auto accentB   = y2k::lab::secondaryAccent();

    const float cx = clip.getCentreX();
    const float cy = clip.getCentreY();
    const float maxR   = juce::jmin (clip.getWidth(), clip.getHeight()) * 0.44f;
    const float innerR = maxR * 0.30f;
    const float nodeR  = maxR * 0.74f;

    const auto gridCol = PinkXP::ink.withAlpha (dark ? 0.24f : 0.18f);

    // 1) Concentric reticle and twelve fifths spokes (cached across frames)
    const auto curAppGen = PinkXP::getAppearanceGeneration();
    const uint8_t retFlags = (uint8_t) ((showGrid ? 1u : 0u)
                                      | (chromaKey ? 2u : 0u)
                                      | (dark ? 4u : 0u)
                                      | (((uint8_t) PinkXP::getCurrentSkin() & 31u) << 3));
    if (wheelReticlePane_ != pane
        || wheelReticleAppGen_ != curAppGen
        || wheelReticleFlags_ != retFlags)
    {
        wheelReticleCache_.clear();
        auto& rv = wheelReticleCache_;
        if (! chromaKey && showGrid)
        {
            switch (skin)
            {
                case CraftSkin::device:
                    y2k::lab::device::dial (rv, cx, cy, maxR, innerR, accentA.withAlpha (.65f), gridCol, clip);
                    break;
                case CraftSkin::pixelXP:
                {
                    for (int i = 0; i < 48; ++i)
                    {
                        const float a = (float) i * (y2k::lab::kTwoPi / 48.0f);
                        const float s = (i % 4 == 0) ? 2.5f : 1.5f;
                        y2k::lab::appendClippedQuad (rv, { std::floor (cx + std::cos (a) * maxR),
                                                           std::floor (cy + std::sin (a) * maxR), s, s },
                                                     clip, (i % 4 == 0) ? accentA.withAlpha (0.50f) : gridCol);
                    }
                    for (int i = 0; i < 36; ++i)
                    {
                        const float a = (float) i * (y2k::lab::kTwoPi / 36.0f);
                        y2k::lab::appendClippedQuad (rv, { std::floor (cx + std::cos (a) * nodeR),
                                                           std::floor (cy + std::sin (a) * nodeR), 1.5f, 1.5f },
                                                     clip, gridCol.withMultipliedAlpha (0.85f));
                    }
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
                        const float ca = std::cos (a), sa = std::sin (a);
                        for (int step = 1; step <= 4; ++step)
                        {
                            const float rr = innerR + (maxR - innerR) * ((float) step / 5.0f);
                            y2k::lab::appendClippedQuad (rv, { std::floor (cx + ca * rr),
                                                               std::floor (cy + sa * rr), 1.5f, 1.5f },
                                                         clip, gridCol.withMultipliedAlpha (0.75f));
                        }
                    }
                    // Crisp Y2K corner brackets
                    const float arm = juce::jlimit (5.0f, 9.0f, maxR * 0.11f);
                    const auto bCol = accentA.withAlpha (0.42f);
                    const float xL = clip.getX() + 4.0f, xR = clip.getRight() - 4.0f;
                    const float yT = clip.getY() + 4.0f, yB = clip.getBottom() - 4.0f;
                    y2k::lab::appendClippedQuad (rv, { xL, yT, arm, 2.0f }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xL, yT, 2.0f, arm }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xR - arm, yT, arm, 2.0f }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xR - 2.0f, yT, 2.0f, arm }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xL, yB - 2.0f, arm, 2.0f }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xL, yB - arm, 2.0f, arm }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xR - arm, yB - 2.0f, arm, 2.0f }, clip, bCol);
                    y2k::lab::appendClippedQuad (rv, { xR - 2.0f, yB - arm, 2.0f, arm }, clip, bCol);
                    break;
                }
                case CraftSkin::chrome:
                {
                    const auto rimDark = (dark ? PinkXP::dark : PinkXP::ink).withAlpha (dark ? 0.44f : 0.26f);
                    const auto rimHi   = (dark ? PinkXP::hl : accentA).withAlpha (dark ? 0.50f : 0.34f);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,        2.0f, rimDark, clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR - 1.2f, 0.9f, rimHi,   clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, nodeR,       1.0f, rimHi.withMultipliedAlpha (0.65f), clip, 56);
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
                        const float ca = std::cos (a), sa = std::sin (a);
                        y2k::lab::appendClippedLine (rv, cx + ca * innerR, cy + sa * innerR,
                                                     cx + ca * maxR, cy + sa * maxR,
                                                     0.55f, rimDark.withMultipliedAlpha (0.75f), clip);
                        y2k::lab::appendClippedLine (rv, cx + ca * (maxR * 0.90f), cy + sa * (maxR * 0.90f),
                                                     cx + ca * maxR, cy + sa * maxR,
                                                     0.95f, rimHi, clip);
                    }
                    break;
                }
                case CraftSkin::modern:
                {
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,  0.85f, gridCol.withMultipliedAlpha (0.90f), clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, nodeR, 0.75f, gridCol.withMultipliedAlpha (0.65f), clip, 56);
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
                        const float ca = std::cos (a), sa = std::sin (a);
                        y2k::lab::appendClippedLine (rv, cx + ca * innerR, cy + sa * innerR,
                                                     cx + ca * maxR, cy + sa * maxR,
                                                     0.42f, gridCol.withMultipliedAlpha (0.48f), clip);
                    }
                    break;
                }
                case CraftSkin::glass:
                {
                    const auto frostRim = dark ? juce::Colours::white.withAlpha (0.28f) : PinkXP::ink.withAlpha (0.22f);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,  3.2f, accentA.withAlpha (dark ? 0.14f : 0.09f), clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,  1.1f, frostRim, clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, nodeR, 0.9f, frostRim.withMultipliedAlpha (0.68f), clip, 56);
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
                        const float ca = std::cos (a), sa = std::sin (a);
                        y2k::lab::appendClippedLine (rv, cx + ca * innerR, cy + sa * innerR,
                                                     cx + ca * maxR, cy + sa * maxR,
                                                     0.48f, frostRim.withMultipliedAlpha (0.55f), clip);
                    }
                    break;
                }
                case CraftSkin::neon:
                {
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,  3.8f, accentA.withAlpha (dark ? 0.16f : 0.10f), clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,  1.2f, accentA.withAlpha (dark ? 0.52f : 0.36f), clip, 56);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, nodeR, 1.0f, accentB.withAlpha (dark ? 0.34f : 0.24f), clip, 56);
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
                        const float ca = std::cos (a), sa = std::sin (a);
                        GlDirectModuleBase::appendGridLine (rv, cx + ca * innerR, cy + sa * innerR,
                                                            cx + ca * maxR, cy + sa * maxR,
                                                            false, accentA);
                    }
                    break;
                }
                case CraftSkin::crt:
                {
                    const auto phos = accentA.withAlpha (dark ? 0.38f : 0.28f);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, maxR,  1.2f, phos, clip, 48);
                    y2k::lab::appendClippedCircleOutline (rv, cx, cy, nodeR, 0.9f, phos.withMultipliedAlpha (0.72f), clip, 48);
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
                        const float ca = std::cos (a), sa = std::sin (a);
                        y2k::lab::appendClippedLine (rv, cx + ca * innerR, cy + sa * innerR,
                                                     cx + ca * maxR, cy + sa * maxR,
                                                     0.50f, phos.withMultipliedAlpha (0.60f), clip);
                    }
                    break;
                }
            }

            drawCornerThemeMotifs (rv, clip, accentA.withAlpha (dark ? 0.32f : 0.26f), clip);
        }
        wheelReticlePane_   = pane;
        wheelReticleAppGen_ = curAppGen;
        wheelReticleFlags_  = retFlags;
    }
    if (! wheelReticleCache_.empty())
        v.insert (v.end(), wheelReticleCache_.begin(), wheelReticleCache_.end());

    // 2) 12 Fifths sectors, radial energy bars & skin-crafted nodes (stack array, zero heap alloc)
    struct WheelPt { float x, y, e; int pc; juce::Colour col; };
    WheelPt activePts[12] {};
    int activePtCount = 0;

    const float sectorStep = y2k::lab::kTwoPi / 12.0f;
    for (int i = 0; i < 12; ++i)
    {
        const int pc = kFifthsOrder[i];
        const float a = -y2k::lab::kPi * 0.5f + (float) i * sectorStep;
        const float e = chroma[(size_t) pc];
        const float tr = chromaTrail[(size_t) pc];
        const auto col = noteColour (60 + pc, juce::jmax (0.38f, e));

        if (isThemeExclusive())
        {
            // Keep fifths, note labels and the interactive pitch sectors in
            // lockstep. The old second, chromatically ordered wheel placed
            // markers on the wrong notes and obscured small labels.
            y2k::exclusive::Trace track{v,clip};
            const juce::Point<float> ray(std::cos(a),std::sin(a));
            const juce::Point<float> centre(cx,cy);
            const auto tip=centre+ray*(maxR*.685f);
            const auto tint=y2k::exclusive::pigment(noteColour(60+pc,1.f),3.35f);
            const float power=y2k::exclusive::unit(e);
            const float trail=y2k::exclusive::unit(tr);
            const bool step=track.skin==0 || track.skin==8 || track.skin==14;
            if (trail>.01f)
            {
                const float angle=sectorStep*(step?.40f:.34f);
                const float extent=maxR*(.34f+.37f*trail);
                y2k::lab::appendClippedRingArc(v,cx,cy,innerR,extent,a-angle,a+angle,step?2:8,
                    tint.withAlpha(.06f*trail),tint.withAlpha(.35f*trail),clip);
            }
            const float glow=y2k::exclusive::unit((power-.03f)*2.3f);
            const float extent=maxR*(.35f+.33f*power);
            if (power>.015f)
            {
                const auto start=centre+ray*(maxR*.35f), end=centre+ray*extent;
                y2k::exclusive::stereoEdge(track,start,end,tint.withAlpha(glow),maxR*.034f);
            }
            const auto dot=gridCol.interpolatedWith(tint,glow);
            const float r=juce::jlimit(1.25f,6.f,maxR*(.032f+.046f*glow));
            if (power>.015f || showGrid)
                track.joint(tip,r,dot,1);
            if (e>.22f && activePtCount<12)
                activePts[activePtCount++]={tip.x,tip.y,e,pc,tint};
            continue;
        }
        if (tr > 0.05f)
        {
            const float rOut = innerR + (nodeR - innerR) * (0.15f + 0.85f * tr);
            const float trailAlpha = (skin == CraftSkin::modern) ? 0.28f
                                   : (skin == CraftSkin::neon ? 0.44f : 0.36f);
            y2k::lab::appendClippedRingArc (v, cx, cy, innerR + 1.2f, rOut,
                                            a - sectorStep * 0.34f, a + sectorStep * 0.34f,
                                            (skin == CraftSkin::pixelXP || skin == CraftSkin::crt) ? 2 : 5,
                                            col.withMultipliedAlpha (0.10f * tr),
                                            col.withMultipliedAlpha (trailAlpha * tr), clip);
        }

        if (e > 0.08f)
        {
            const float rSpan = maxR - nodeR;
            if (skin == CraftSkin::pixelXP || skin == CraftSkin::crt)
            {
                // Stepped discrete radial LED segments
                constexpr int kSegs = 4;
                const int litSegs = juce::jlimit (1, kSegs, (int) std::ceil (e * (float) kSegs));
                const float segStep = rSpan / (float) kSegs;
                for (int s = 0; s < litSegs; ++s)
                {
                    const float r0 = nodeR + (float) s * segStep + 0.8f;
                    const float r1 = r0 + juce::jmax (1.5f, segStep - 1.8f);
                    const auto sc = (s == litSegs - 1) ? PinkXP::Craft::adaptiveNeonCore (col, 0.42f) : col;
                    y2k::lab::appendClippedRingArc (v, cx, cy, r0, r1,
                                                    a - sectorStep * 0.28f, a + sectorStep * 0.28f,
                                                    2, sc, sc, clip);
                }
            }
            else
            {
                const float rBar = nodeR + rSpan * e;
                if (skin == CraftSkin::neon && ! chromaKey)
                    y2k::lab::appendClippedRingArc (v, cx, cy, nodeR, rBar + 2.0f,
                                                    a - sectorStep * 0.36f, a + sectorStep * 0.36f,
                                                    5, col.withMultipliedAlpha (0.20f),
                                                    col.withMultipliedAlpha (0.04f), clip);
                const auto tipCol = (skin == CraftSkin::chrome)
                                        ? col.interpolatedWith (PinkXP::hl, 0.55f)
                                        : PinkXP::Craft::adaptiveNeonCore (col, skin == CraftSkin::neon ? 0.62f : 0.35f);
                y2k::lab::appendClippedRingArc (v, cx, cy, nodeR, rBar,
                                                a - sectorStep * 0.30f, a + sectorStep * 0.30f,
                                                5, col.withMultipliedAlpha (0.72f), tipCol, clip);
            }
        }

        const float px = cx + std::cos (a) * nodeR;
        const float py = cy + std::sin (a) * nodeR;
        const bool isAct = e > 0.16f;
        const float orbR = juce::jlimit (2.0f, 6.5f, maxR * 0.036f + e * maxR * 0.045f);
        appendCraftNode (v, px, py, orbR,
                         isAct ? col : gridCol.withMultipliedAlpha (1.25f),
                         isAct, clip, skin, chromaKey);

        if (e > 0.22f && activePtCount < 12)
            activePts[activePtCount++] = { px, py, e, pc, col };
    }

    // 3) Chord constellation geometry (skin-crafted strokes)
    if (activePtCount == 1)
    {
        const auto& p = activePts[0];
        const float dx = p.x - cx, dy = p.y - cy;
        const float len = juce::jmax (1.0f, std::hypot (dx, dy));
        appendCraftStroke (v, cx + (dx / len) * innerR, cy + (dy / len) * innerR,
                           p.x, p.y, 1.55f, p.col.withAlpha (0.92f), clip, skin, chromaKey);
    }
    else if (activePtCount >= 2)
    {
        if (activePtCount >= 3)
        {
            float avgX = 0.0f, avgY = 0.0f;
            for (int i = 0; i < activePtCount; ++i) { avgX += activePts[i].x; avgY += activePts[i].y; }
            avgX /= (float) activePtCount;
            avgY /= (float) activePtCount;

            const auto coreCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 0.9f)
                                                      : accentA).withAlpha (skin == CraftSkin::glass ? 0.26f : 0.18f);
            const auto centerV = y2k::lab::makeColorVert (avgX, avgY, coreCol);
            for (int i = 0; i < activePtCount; ++i)
            {
                const auto& p0 = activePts[i];
                const auto& p1 = activePts[(i + 1) % activePtCount];
                y2k::lab::appendClippedTri (v, centerV,
                                            y2k::lab::makeColorVert (p0.x, p0.y, p0.col.withAlpha (0.28f)),
                                            y2k::lab::makeColorVert (p1.x, p1.y, p1.col.withAlpha (0.28f)),
                                            clip);
            }
        }
        for (int i = 0; i < activePtCount; ++i)
        {
            const auto& p0 = activePts[i];
            const auto& p1 = activePts[(i + 1) % activePtCount];
            appendCraftStroke (v, p0.x, p0.y, p1.x, p1.y, 1.25f,
                               p0.col.interpolatedWith (p1.col, 0.5f).withAlpha (0.90f),
                               clip, skin, chromaKey);
        }
    }

    // 4) Central chord hub (skin-crafted)
    const auto hubBg = chromaKey ? juce::Colours::transparentBlack
                                 : PinkXP::content.interpolatedWith (PinkXP::ink, dark ? 0.08f : 0.04f);
    const auto hubRing = (detectedRootPc >= 0 && labelConfidence > 0.15f)
                             ? noteColour (60 + detectedRootPc, 1.0f)
                             : accentA.withAlpha (0.62f);

    if (skin == CraftSkin::pixelXP)
    {
        appendSteppedPixelDisc (v, cx, cy, innerR, 2.0f, hubBg, hubRing, clip);
    }
    else
    {
        if (! chromaKey)
            y2k::lab::appendClippedDisc (v, cx, cy, innerR - 1.0f, hubBg, clip, 32);

        if (skin == CraftSkin::chrome)
        {
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR + 0.8f, 1.8f, PinkXP::dark.withAlpha (0.55f), clip, 36);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.4f, hubRing, clip, 36);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR - 1.2f, 0.8f, PinkXP::hl.withAlpha (0.65f), clip, 36);
        }
        else if (skin == CraftSkin::glass)
        {
            if (! chromaKey)
            {
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 3.6f, hubRing.withMultipliedAlpha (0.20f), clip, 36);
                y2k::lab::appendClippedRingArc (v, cx, cy, innerR * 0.20f, innerR * 0.85f,
                                                -y2k::lab::kPi * 0.88f, -y2k::lab::kPi * 0.15f, 12,
                                                juce::Colours::white.withAlpha (dark ? 0.18f : 0.30f),
                                                juce::Colours::white.withAlpha (0.0f), clip);
            }
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.3f, hubRing, clip, 36);
        }
        else if (skin == CraftSkin::neon)
        {
            if (! chromaKey)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 4.4f, hubRing.withMultipliedAlpha (0.24f), clip, 36);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.6f, hubRing, clip, 36);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 0.7f, PinkXP::Craft::adaptiveNeonCore (hubRing, 0.65f), clip, 36);
        }
        else if (skin == CraftSkin::crt)
        {
            if (! chromaKey)
                y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 3.0f, hubRing.withMultipliedAlpha (0.22f), clip, 32);
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.3f, hubRing, clip, 32);
        }
        else // modern
        {
            y2k::lab::appendClippedCircleOutline (v, cx, cy, innerR, 1.1f, hubRing, clip, 40);
        }
    }
}

void HarmonicRollModule::buildTunerVerts (std::vector<float>& v, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 40 || pane.getHeight() < 36)
        return;

    const auto clip      = pane.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark      = y2k::lab::isDarkCanvas();
    const auto skin      = activeCraftSkin();
    const auto accentA   = y2k::lab::primaryAccent();

    const float pad = juce::jlimit (4.0f, 10.0f, clip.getHeight() * 0.06f);
    const float w   = clip.getWidth() - pad * 2.0f;
    const float h   = clip.getHeight() - pad * 2.0f;
    if (w < 30.0f || h < 28.0f)
        return;

    const bool compact = (h < 140.0f);
    const float barY = clip.getY() + pad + h * (compact ? 0.34f : 0.40f);
    const float barH = juce::jlimit (10.0f, 24.0f, h * (compact ? 0.18f : 0.14f));
    const auto  barR = juce::Rectangle<float> (clip.getX() + pad, barY, w, barH);

    // 1) 21-LED Strobe Bar using the shared GlDirectModuleBase::appendStyledBarCell
    constexpr int kNumLeds = 21;
    const float gap = (w > 180.0f) ? 2.0f : 1.0f;
    const float cellW = (barR.getWidth() - (float) (kNumLeds - 1) * gap) / (float) kNumLeds;
    const int activeIdx = tunerValid ? juce::jlimit (0, kNumLeds - 1, juce::roundToInt ((tunerSmoothCent + 50.0f) / 5.0f)) : -1;
    const bool inTune = tunerValid && std::abs (tunerSmoothCent) <= 5.5f;

    for (int i = 0; i < kNumLeds; ++i)
    {
        const float x = barR.getX() + (float) i * (cellW + gap);
        const bool isCenter = (i == 10);
        const float distFromCenter = std::abs ((float) i - 10.0f) / 10.0f;
        const auto segBase = isCenter ? PinkXP::ok
                                      : (distFromCenter < 0.45f ? PinkXP::warn : PinkXP::danger);

        bool lit = false;
        if (activeIdx >= 0)
            lit = (i == activeIdx) || (activeIdx < 10 && i > activeIdx && i <= 10)
                  || (activeIdx > 10 && i < activeIdx && i >= 10);

        const float yOff = isCenter ? -2.0f : 0.0f;
        const float ch   = isCenter ? barH + 4.0f : barH;
        const auto cellRect = juce::Rectangle<float> (x, barR.getY() + yOff, juce::jmax (1.2f, cellW), ch)
                                  .getIntersection (clip);
        if (cellRect.getWidth() > 0.5f && cellRect.getHeight() > 0.5f)
            GlDirectModuleBase::appendStyledBarCell (v, cellRect, segBase, lit, (i == activeIdx) ? 0.85f : 0.0f);
    }

    // 2) Tuning needle (skin-crafted)
    if (tunerValid)
    {
        const float norm = (tunerSmoothCent + 50.0f) / 100.0f;
        const float nx = barR.getX() + norm * barR.getWidth();
        const auto needleCol = inTune ? PinkXP::ok : accentA;
        appendCraftStroke (v, nx, barR.getY() - 3.5f, nx, barR.getBottom() + 3.5f, 1.55f, needleCol, clip, skin, chromaKey);
        if (isThemeExclusive())
            y2k::exclusive::Trace{v,clip}.joint({nx,barR.getBottom()+2.5f},juce::jmin(3.2f,barH*.23f),needleCol,1);
        else if (skin == CraftSkin::device)
            y2k::lab::device::marker (v, PinkXP::getCurrentSkin(), nx, barR.getY() - 3.5f, 2.5f, needleCol, clip);
    }

    // 3) Pitch glide history well & trace (skin-crafted well + grid + stroke)
    const float traceTop = barR.getBottom() + (compact ? 7.0f : 13.0f);
    const float traceH   = clip.getBottom() - pad - traceTop;
    if (traceH < 12.0f)
        return;

    const auto traceR = juce::Rectangle<float> (clip.getX() + pad, traceTop, w, traceH);

    if (! chromaKey && showGrid)
    {
        const auto wellFill = PinkXP::content.interpolatedWith (PinkXP::dark, dark ? 0.16f : 0.04f);
        appendWellFrame (v, traceR.toNearestInt(), wellFill);
        GlDirectModuleBase::appendGridLine (v, traceR.getX() + 2.0f, traceR.getCentreY(),
                                            traceR.getRight() - 2.0f, traceR.getCentreY(),
                                            true, PinkXP::ok);
        if (traceH >= 28.0f)
        {
            const float dy25 = traceR.getHeight() * 0.22f;
            const auto minorCol = (skin == CraftSkin::neon || skin == CraftSkin::crt) ? accentA : PinkXP::ink;
            GlDirectModuleBase::appendGridLine (v, traceR.getX() + 2.0f, traceR.getCentreY() - dy25,
                                                traceR.getRight() - 2.0f, traceR.getCentreY() - dy25,
                                                false, minorCol);
            GlDirectModuleBase::appendGridLine (v, traceR.getX() + 2.0f, traceR.getCentreY() + dy25,
                                                traceR.getRight() - 2.0f, traceR.getCentreY() + dy25,
                                                false, minorCol);
        }
    }

    const float dx = traceR.getWidth() / (float) (kTunerHistLen - 1);
    bool havePrev = false;
    float prevX = 0.0f, prevY = 0.0f;
    for (int i = 0; i < kTunerHistLen; ++i)
    {
        const int idx = (tunerHistWrite + i) % kTunerHistLen;
        if (tunerValidHist[(size_t) idx] == 0)
        {
            havePrev = false;
            continue;
        }
        const float cent = tunerCentHist[(size_t) idx];
        const float x = traceR.getX() + (float) i * dx;
        const float y = traceR.getCentreY() - (cent / 50.0f) * (traceR.getHeight() * 0.44f);
        if (havePrev)
        {
            const float absC = std::abs (cent);
            const auto segCol = (absC <= 6.0f) ? PinkXP::ok
                                               : (absC <= 22.0f ? accentA : PinkXP::warn);
            appendCraftStroke (v, prevX, prevY, x, y, 1.25f, segCol, traceR.reduced (1.0f), skin, chromaKey);
        }
        prevX = x;
        prevY = y;
        havePrev = true;
    }
}

void HarmonicRollModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    const auto& tokens   = PinkXP::getSkinTokens();
    const auto  skin     = activeCraftSkin();
    const bool  chromaKey = PinkXP::isChromaKeySkin();

    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = false;
    if (stream.vertices.capacity() < 24576)
        stream.vertices.reserve (24576);

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    const auto panes = computePaneRects (canvas);
    const auto clip  = canvas.toFloat();

    if (showRoll  && ! panes.roll.isEmpty())  buildPianoRollVerts   (stream.vertices, panes.roll);
    if (showWheel && ! panes.wheel.isEmpty()) buildChromaWheelVerts (stream.vertices, panes.wheel);
    if (showTuner && ! panes.tuner.isEmpty()) buildTunerVerts       (stream.vertices, panes.tuner);

    // Skin-crafted dividers between active sub-panes
    if (! chromaKey)
    {
        auto drawDivider = [&] (juce::Rectangle<int> d)
        {
            if (d.isEmpty())
                return;
            const auto df = d.toFloat();
            const bool vertical = df.getHeight() > df.getWidth();
            if (skin == CraftSkin::pixelXP || skin == CraftSkin::chrome)
            {
                y2k::lab::appendClippedQuad (stream.vertices, df, clip, PinkXP::dark.withAlpha (0.65f));
                auto hiR = vertical ? df.translated (1.0f, 0.0f) : df.translated (0.0f, 1.0f);
                y2k::lab::appendClippedQuad (stream.vertices, hiR, clip, PinkXP::hl.withAlpha (0.55f));
            }
            else if (skin == CraftSkin::neon || skin == CraftSkin::crt)
            {
                const auto accent = y2k::lab::primaryAccent().withAlpha (0.48f);
                if (vertical)
                    GlDirectModuleBase::appendGridLine (stream.vertices, df.getCentreX(), df.getY(),
                                                        df.getCentreX(), df.getBottom(), true, accent);
                else
                    GlDirectModuleBase::appendGridLine (stream.vertices, df.getX(), df.getCentreY(),
                                                        df.getRight(), df.getCentreY(), true, accent);
            }
            else if (skin == CraftSkin::glass)
            {
                const auto col = (y2k::lab::isDarkCanvas() ? juce::Colours::white : PinkXP::ink).withAlpha (0.24f);
                y2k::lab::appendClippedQuad (stream.vertices, df, clip, col);
            }
            else
            {
                const auto col = PinkXP::ink.withAlpha (y2k::lab::isDarkCanvas() ? 0.24f : 0.18f);
                y2k::lab::appendClippedQuad (stream.vertices, df, clip, col);
            }
        };

        drawDivider (panes.divPrimary);
        drawDivider (panes.divSecondary);
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void HarmonicRollModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;
    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 32 || canvas.getHeight() < 28)
        return;

    auto snap = beginGlSnapshot();
    populateVertexStream (*snap, canvas);
    publishGlSnapshot (std::move (snap));
}

void HarmonicRollModule::paintRollOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const
{
    if (pane.getWidth() < 30 || pane.getHeight() < 24)
        return;

    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark      = y2k::lab::isDarkCanvas();
    const auto skin      = activeCraftSkin();
    const auto inkCol    = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);
    const auto badge     = PinkXP::Craft::axisBadgeColours (PinkXP::content);
    const auto kp        = computeKeyPalette (skin, dark, chromaKey);

    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const int numVis = hiMidi - loMidi + 1;
    const int keyW   = keyStripWidthFor (pane);
    const float rowH = (float) pane.getHeight() / (float) numVis;

    if (! chromaKey && rowH * 12.0f >= 11.0f)
    {
        for (int i = 0; i < numVis; ++i)
        {
            const int midi = loMidi + i;
            if ((midi % 12) == 0)
            {
                const float yBot = (float) pane.getBottom() - (float) i * rowH;
                const auto labelR = juce::Rectangle<int> (pane.getX() + 2,
                                                          juce::roundToInt (yBot - juce::jmax (10.0f, rowH)),
                                                          keyW - 3, 11);
                PinkXP::drawCachedText (g, midiToName (midi), labelR,
                                        juce::Justification::centredLeft, 7.5f, juce::Font::bold,
                                        kp.labelInk, true);
            }
        }
    }

    if (showChord && pane.getWidth() >= 110)
    {
        const juce::String mainTxt = displayedLabel.isNotEmpty() ? displayedLabel : "--";
        const bool showSub = displayedSubLabel.isNotEmpty() && pane.getWidth() >= 160 && pane.getHeight() >= 40;
        const int boxW = showSub ? juce::jmin (128, pane.getWidth() - keyW - 14) : 56;
        const int boxH = showSub ? 32 : 20;
        const auto pill = juce::Rectangle<int> (pane.getRight() - boxW - 4, pane.getY() + 4, boxW, boxH);
        if (! chromaKey)
            PinkXP::Craft::drawReadoutCard (g, pill, badge.fill);

        const auto accentCol = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 1.0f) : y2k::lab::primaryAccent());
        const auto chordInk  = PinkXP::Craft::readableAccentOn (accentCol, chromaKey ? PinkXP::content : badge.fill, 3.5f);
        g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
        g.setColour (displayedLabel.isNotEmpty() ? chordInk : inkCol.withAlpha (0.55f));
        g.drawText (mainTxt, pill.withHeight (showSub ? 17 : boxH).reduced (3, 0),
                    juce::Justification::centred, false);

        if (showSub)
        {
            g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::plain));
            g.setColour (badge.text.withAlpha (0.88f));
            g.drawText (displayedSubLabel, pill.withTrimmedTop (16).reduced (3, 0),
                        juce::Justification::centred, false);
        }
    }

    // 按下或悬停钢琴键时的音名 / 频率读数浮标（紧贴琴键右侧，不遮挡琴键本身）
    const int badgeMidi = (pressedKeyMidi >= loMidi && pressedKeyMidi <= hiMidi)
                              ? pressedKeyMidi
                              : ((keyBadgeAlpha > 0.08f && lastPlayedKeyMidi >= loMidi && lastPlayedKeyMidi <= hiMidi)
                                     ? lastPlayedKeyMidi
                                     : ((hoveredKeyMidi >= loMidi && hoveredKeyMidi <= hiMidi) ? hoveredKeyMidi : -1));
    if (badgeMidi >= 0 && pane.getWidth() > keyW + 70)
    {
        const bool isLivePress = (badgeMidi == pressedKeyMidi);
        const float badgeA     = isLivePress ? 1.0f : (badgeMidi == hoveredKeyMidi ? 0.92f : keyBadgeAlpha);
        const int rowIdx       = badgeMidi - loMidi;
        const float rowMidY    = (float) pane.getBottom() - ((float) rowIdx + 0.5f) * rowH;
        const float hz         = y2k::harmonic::midiToFreq ((float) badgeMidi);
        const juce::String txt = midiToName (badgeMidi) + "  " + juce::String (hz, 1) + " Hz";
        const int tw           = juce::jmin (98, pane.getWidth() - keyW - 10);
        const int tx           = juce::jmin (pane.getRight() - tw - 4, pane.getX() + keyW + 6);
        const int ty           = juce::jlimit (pane.getY() + 3, juce::jmax (pane.getY() + 3, pane.getBottom() - 19),
                                               juce::roundToInt (rowMidY - 8.0f));
        const auto r           = juce::Rectangle<int> (tx, ty, tw, 16);
        const auto nCol        = noteColour (badgeMidi, 1.0f);

        PinkXP::Craft::drawBadgePill (g, r, badge.fill.withMultipliedAlpha (badgeA),
                                      (isLivePress ? nCol : badge.border).withMultipliedAlpha (badgeA));
        g.setColour (nCol.withAlpha (badgeA));
        g.fillRect (r.getX() + 4, r.getCentreY() - 2, 4, 4);
        g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
        g.setColour (badge.text.withMultipliedAlpha (badgeA));
        g.drawText (txt, r.withTrimmedLeft (10), juce::Justification::centredLeft, false);
    }
    else if (hoverActive && pane.contains (hoverPos) && hoverPos.x > pane.getX() + keyW + 2)
    {
        const float normY = 1.0f - (float) (hoverPos.y - pane.getY()) / juce::jmax (1.0f, (float) pane.getHeight());
        const int hoveredMidi = juce::jlimit (loMidi, hiMidi, loMidi + (int) std::floor (normY * (float) numVis));
        const float hz = y2k::harmonic::midiToFreq ((float) hoveredMidi);
        const int tw = juce::jmin (92, pane.getWidth() - keyW - 8);
        if (tw < 12) return;
        const juce::String txt = tw < 58 ? midiToName (hoveredMidi)
                                         : midiToName (hoveredMidi) + "  " + juce::String (hz, 1) + " Hz";
        const int tx = juce::jlimit (pane.getX() + keyW + 4, juce::jmax (pane.getX() + keyW + 4, pane.getRight() - tw - 4), hoverPos.x + 10);
        const int ty = juce::jlimit (pane.getY() + 4, juce::jmax (pane.getY() + 4, pane.getBottom() - 20), hoverPos.y - 18);
        const auto r = juce::Rectangle<int> (tx, ty, tw, 16);
        PinkXP::Craft::drawBadgePill (g, r, badge.fill, badge.border);
        g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
        g.setColour (badge.text);
        g.drawFittedText (txt, r, juce::Justification::centred, 1);
    }
}

void HarmonicRollModule::paintWheelOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const
{
    if (isThemeExclusive() && showChord && pane.getWidth()>=32 && pane.getHeight()>=32 && pane.getHeight()<48)
    {
        const auto area=pane.withSizeKeepingCentre(juce::jmin(25,pane.getWidth()),11);
        g.setFont(PinkXP::getAxisFont(8.f,juce::Font::bold));
        g.setColour(PinkXP::readableInkOn(PinkXP::content));
        g.drawFittedText(displayedLabel.isNotEmpty() ? displayedLabel : juce::String("--"),area,juce::Justification::centred,1);
        return;
    }
    if (pane.getWidth() < 48 || pane.getHeight() < 48)
        return;

    const bool dark = y2k::lab::isDarkCanvas();
    const auto inkCol = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);

    const float cx = (float) pane.getCentreX();
    const float cy = (float) pane.getCentreY();
    const float maxR = juce::jmax (16.0f, juce::jmin ((float) pane.getWidth(), (float) pane.getHeight()) * 0.44f);
    const float labelR = maxR * 0.90f;

    if (maxR >= 32.0f)
    {
        const float fontSz = maxR >= 65.0f ? 8.5f : 7.5f;
        for (int i = 0; i < 12; ++i)
        {
            const int pc = kFifthsOrder[i];
            const float a = -y2k::lab::kPi * 0.5f + (float) i * (y2k::lab::kTwoPi / 12.0f);
            const float lx = cx + std::cos (a) * labelR;
            const float ly = cy + std::sin (a) * labelR;
            const bool active = chroma[(size_t) pc] > 0.25f;
            const auto rawCol = active ? noteColour (60 + pc, 1.0f) : inkCol.withAlpha (dark ? 0.68f : 0.62f);
            const auto col    = active ? PinkXP::Craft::readableAccentOn (rawCol, PinkXP::content, 3.5f) : rawCol;
            PinkXP::drawCachedText (g, kNoteNames[pc],
                                    juce::Rectangle<int> (juce::roundToInt (lx - 13.0f), juce::roundToInt (ly - 6.5f), 26, 13),
                                    juce::Justification::centred, active ? (fontSz + 0.8f) : fontSz,
                                    active ? juce::Font::bold : juce::Font::plain, col, true);
        }
    }

    if (showChord)
    {
        const juce::String txt = displayedLabel.isNotEmpty() ? displayedLabel : "--";
        const auto rawC = (detectedRootPc >= 0 ? noteColour (60 + detectedRootPc, 1.0f) : inkCol.withAlpha (0.55f));
        const auto cCol = (detectedRootPc >= 0) ? PinkXP::Craft::readableAccentOn (rawC, PinkXP::content, 3.8f) : rawC;
        const int boxS = juce::jmax (14, juce::roundToInt (maxR * 0.52f));
        g.setFont (PinkXP::getFont (juce::jlimit (8.0f, 15.0f, maxR * 0.16f), juce::Font::bold));
        g.setColour (cCol);
        g.drawText (txt, juce::Rectangle<int> (juce::roundToInt (cx) - boxS, juce::roundToInt (cy) - 12, boxS * 2, 24),
                    juce::Justification::centred, false);
    }
}

void HarmonicRollModule::paintTunerOverlay (juce::Graphics& g, juce::Rectangle<int> pane) const
{
    if (pane.getHeight()<61 && pane.getHeight()>=16 && pane.getWidth()>=34)
    {
        // Reserve a separate baseline for the pitch even at two-row height.
        auto row=pane.reduced(3,1);
        const auto ink=y2k::exclusive::pigment(tunerValid && std::abs(tunerSmoothCent)<=5.5f
                                               ? PinkXP::ok : y2k::lab::primaryAccent(),4.5f);
        const int cents=juce::roundToInt(tunerSmoothCent);
        const auto note=tunerValid ? midiToName(tunerMidi) : juce::String("--");
        const auto delta=(cents>=0?juce::String("+"):juce::String())+juce::String(cents)+"c";
        if (pane.getHeight()<36 || pane.getWidth()<40)
        {
            auto rail=row.removeFromBottom(4).toFloat();
            const float x=rail.getX()+rail.getWidth()*y2k::exclusive::unit(.5f+tunerSmoothCent*.01f);
            g.setColour(ink.withAlpha(.26f));
            g.fillRect(rail);
            if (tunerValid)
            {
                g.setColour(ink);
                g.fillRect(x-1.25f,rail.getY(),2.5f,rail.getHeight());
            }
        }
        else row=row.removeFromTop(juce::jmin(13,pane.getHeight()/3));
        g.setFont(PinkXP::fitFontToHeight(PinkXP::getAxisFont(10.f,juce::Font::bold),(float)row.getHeight()));
        g.setColour(ink);
        g.drawFittedText(tunerValid && row.getWidth()>=50 ? note+"  "+delta : note,row,juce::Justification::centred,1);
        return;
    }
    if (pane.getWidth() < 48 || pane.getHeight() < 36)
        return;

    const bool chromaKey = PinkXP::isChromaKeySkin();
    const auto inkCol    = PinkXP::Craft::readableAccentOn (PinkXP::ink, PinkXP::content, 4.5f);
    const auto okCol     = PinkXP::Craft::readableAccentOn (PinkXP::ok,  PinkXP::content, 3.5f);

    const int pad = juce::jlimit (4, 10, (int) ((float) pane.getHeight() * 0.06f));
    const int h   = pane.getHeight() - pad * 2;
    const bool compact = (h < 140);

    const juce::String noteTxt = tunerValid ? midiToName (tunerMidi) : "--";
    const int cInt = juce::roundToInt (tunerSmoothCent);
    const bool inTune = tunerValid && std::abs (tunerSmoothCent) <= 5.5f;
    const auto mainCol = tunerValid ? (inTune ? okCol : y2k::lab::primaryAccent())
                                    : inkCol.withAlpha (0.45f);

    const juce::String detail = tunerValid
                                    ? (juce::String (tunerFreqHz, 1) + " Hz  "
                                       + (cInt >= 0 ? "+" : "") + juce::String (cInt) + "c")
                                    : y2k::tr ("Listening for pitch...");

    const auto topArea = juce::Rectangle<int> (pane.getX() + pad, pane.getY() + pad,
                                               pane.getWidth() - pad * 2,
                                               juce::jmax (18, (int) ((float) h * (compact ? 0.30f : 0.36f))));

    if (pane.getWidth() < 100)
    {
        // The LED and trace still use the full width. Keep their compact
        // header readable without laying three 36px scale labels on top.
        auto header = topArea;
        g.setColour (mainCol);
        g.setFont (PinkXP::getFont (12.f, juce::Font::bold));
        const auto noteArea = header.removeFromTop (header.getHeight() * 3 / 5);
        g.drawFittedText (noteTxt, noteArea, juce::Justification::centred, 1);
        if (tunerValid)
        {
            g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::bold));
            g.drawFittedText ((cInt >= 0 ? "+" : "") + juce::String (cInt) + "c",
                              header, juce::Justification::centred, 1);
        }
    }
    else if (compact)
    {
        // Compact single-row header: Note on left, Hz + cents on right
        const int noteW = juce::jmin (62, topArea.getWidth() * 38 / 100);
        g.setFont (PinkXP::getFont (juce::jlimit (10.0f, 16.0f, (float) topArea.getHeight() * 0.52f), juce::Font::bold));
        g.setColour (mainCol);
        g.drawText (noteTxt, topArea.withWidth (noteW), juce::Justification::centredLeft, false);

        g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::bold));
        g.setColour (inkCol.withAlpha (tunerValid ? 0.85f : 0.48f));
        g.drawText (detail, topArea.withTrimmedLeft (noteW), juce::Justification::centredRight, false);
    }
    else
    {
        g.setFont (PinkXP::getFont (juce::jlimit (14.0f, 28.0f, (float) topArea.getHeight() * 0.42f), juce::Font::bold));
        g.setColour (mainCol);
        g.drawText (noteTxt, topArea.withHeight (topArea.getHeight() * 64 / 100), juce::Justification::centred, false);

        g.setFont (PinkXP::getAxisFont (9.5f, juce::Font::bold));
        g.setColour (inkCol.withAlpha (tunerValid ? 0.85f : 0.48f));
        g.drawText (detail, topArea.withTrimmedTop (topArea.getHeight() * 62 / 100), juce::Justification::centred, false);

        if (! chromaKey)
        {
            const int barY = pane.getY() + pad + (int) ((float) h * 0.40f) + juce::jlimit (10, 24, (int) ((float) h * 0.14f)) + 1;
            const auto mkCol = inkCol.withAlpha (0.55f);
            PinkXP::drawCachedText (g, "-50c", juce::Rectangle<int> (pane.getX() + pad, barY, 36, 12), juce::Justification::centredLeft, 8.0f, juce::Font::plain, mkCol, true);
            PinkXP::drawCachedText (g, "0c",   juce::Rectangle<int> (pane.getCentreX() - 18, barY, 36, 12), juce::Justification::centred, 8.0f, juce::Font::bold, PinkXP::ok.withAlpha (0.85f), true);
            PinkXP::drawCachedText (g, "+50c", juce::Rectangle<int> (pane.getRight() - pad - 36, barY, 36, 12), juce::Justification::centredRight, 8.0f, juce::Font::plain, mkCol, true);
        }
    }
}

void HarmonicRollModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (canvas.getWidth() < 32 || canvas.getHeight() < 28)
        return;

    const auto panes = computePaneRects (canvas);
    if (showRoll  && ! panes.roll.isEmpty())  paintRollOverlay  (g, panes.roll);
    if (showWheel && ! panes.wheel.isEmpty()) paintWheelOverlay (g, panes.wheel);
    if (showTuner && ! panes.tuner.isEmpty()) paintTunerOverlay (g, panes.tuner);
}

void HarmonicRollModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

int HarmonicRollModule::hitTestPianoKey (juce::Point<int> localPos,
                                         juce::Rectangle<float>* outKeyRect,
                                         juce::Rectangle<float>* outLaneRect) const noexcept
{
    if (! showRoll)
        return -1;
    const auto panes = computePaneRects (canvasBounds());
    if (panes.roll.getWidth() < 30 || panes.roll.getHeight() < 24)
        return -1;

    const int keyW = keyStripWidthFor (panes.roll);
    const auto strip = juce::Rectangle<int> (panes.roll.getX(), panes.roll.getY(),
                                             keyW, panes.roll.getHeight());
    if (! strip.contains (localPos))
        return -1;

    int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
    getVisibleMidiBounds (loMidi, hiMidi);
    const int numVis = hiMidi - loMidi + 1;
    const float rowH = (float) panes.roll.getHeight() / (float) juce::jmax (1, numVis);

    const float fromBottom = (float) panes.roll.getBottom() - (float) localPos.y;
    // On flat strips a semitone can occupy less than half a logical pixel.
    const int idx = juce::jlimit (0, numVis - 1, (int) std::floor (fromBottom / rowH));
    const int midi = loMidi + idx;

    const float yBottom = (float) panes.roll.getBottom() - (float) idx * rowH;
    const float yTop    = yBottom - rowH;

    if (outKeyRect != nullptr)
        *outKeyRect = { (float) strip.getX(), yTop, (float) keyW, rowH };
    if (outLaneRect != nullptr)
        *outLaneRect = { (float) (strip.getRight() + 2), yTop,
                         juce::jmax (10.0f, (float) panes.roll.getRight() - (float) (strip.getRight() + 2)),
                         rowH };
    return midi;
}

int HarmonicRollModule::hitTestWheelPitchClass (juce::Point<int> localPos) const noexcept
{
    if (! showWheel)
        return -1;
    const auto panes = computePaneRects (canvasBounds());
    if (panes.wheel.getWidth() < 24 || panes.wheel.getHeight() < 24 || ! panes.wheel.contains (localPos))
        return -1;

    const float dx = (float) localPos.x - (float) panes.wheel.getCentreX();
    const float dy = (float) localPos.y - (float) panes.wheel.getCentreY();
    float ang = std::atan2 (dy, dx) + y2k::lab::kPi * 0.5f;
    if (ang < 0.0f)
        ang += y2k::lab::kTwoPi;
    const int spoke = ((int) std::floor (ang / (y2k::lab::kTwoPi / 12.0f) + 0.5f)) % 12;
    return kFifthsOrder[juce::jlimit (0, 11, spoke)];
}

void HarmonicRollModule::pressPianoKey (int midi)
{
    if (midi < kMinMidi || midi >= kMinMidi + kNumSemitones)
        return;

    if (pressedKeyMidi == midi)
        return;

    if (pressedKeyMidi >= kMinMidi)
        hub.pianoPreviewNoteOff (pressedKeyMidi);

    pressedKeyMidi    = midi;
    lastPlayedKeyMidi = midi;
    keyBadgeAlpha     = 1.0f;
    keyPressFlash[(size_t) (midi - kMinMidi)] = 1.0f;

    const int timbre = isThemeExclusive() ? y2k::exclusive::index() : -1;
    hub.pianoPreviewNoteOn (midi, 1.0f, timbre);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaintFrameContent();
}

void HarmonicRollModule::releasePianoKey()
{
    if (pressedKeyMidi < kMinMidi)
        return;

    hub.pianoPreviewNoteOff (pressedKeyMidi);
    pressedKeyMidi = -1;

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaintFrameContent();
}

bool HarmonicRollModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    const auto canvas = canvasBounds();
    if (! canvas.contains (panelPos))
        return false;

    const auto panes = computePaneRects (canvas);

    // 1) 钢琴键条：最高优先级，精确命中对应 MIDI 键位
    juce::Rectangle<float> keyRect, laneRect;
    const int keyMidi = hitTestPianoKey (panelPos, &keyRect, &laneRect);
    if (keyMidi >= kMinMidi)
    {
        out.kind = (int) ToyZone::pianoKey;
        out.id   = keyMidi;
        out.rect = panes.roll.toFloat();
        out.pos  = { keyRect.getRight() + 2.0f, keyRect.getCentreY() };
        out.v[0] = y2k::harmonic::midiToFreq ((float) keyMidi);
        return true;
    }

    // 2) 钢琴卷帘画布
    if (showRoll && panes.roll.contains (panelPos))
    {
        int loMidi = kMinMidi, hiMidi = kMinMidi + kNumSemitones - 1;
        getVisibleMidiBounds (loMidi, hiMidi);
        const int numVis = hiMidi - loMidi + 1;
        const float normY = 1.0f - (float) (panelPos.y - panes.roll.getY())
                                       / juce::jmax (1.0f, (float) panes.roll.getHeight());
        const int midi = juce::jlimit (loMidi, hiMidi, loMidi + (int) std::floor (normY * (float) numVis));
        out.kind = (int) ToyZone::roll;
        out.id   = midi;
        out.rect = panes.roll.toFloat();
        out.pos  = panelPos.toFloat();
        out.v[0] = y2k::harmonic::midiToFreq ((float) midi);
        return true;
    }

    // 3) 十二音轮
    const int pc = hitTestWheelPitchClass (panelPos);
    if (pc >= 0)
    {
        out.kind = (int) ToyZone::wheel;
        out.id   = pc;
        out.rect = panes.wheel.toFloat();
        out.pos  = panelPos.toFloat();
        out.v[0] = y2k::harmonic::midiToFreq ((float) (60 + pc));
        return true;
    }

    // 4) 调音器
    if (showTuner && panes.tuner.contains (panelPos))
    {
        out.kind = (int) ToyZone::tuner;
        out.id   = tunerValid ? tunerMidi : 69;
        out.rect = panes.tuner.toFloat();
        out.pos  = panelPos.toFloat();
        out.v[0] = tunerValid ? tunerFreqHz : 440.0f;
        return true;
    }

    return false;
}

void HarmonicRollModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto zone = (ToyZone) hit.kind;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    // 钢琴键允许高速连弹不吞点击；其余区域轻度防抖
    if (zone != ToyZone::pianoKey && (now - lastToyPokeTime_) < 0.12)
        return;
    lastToyPokeTime_ = now;

    const auto panes = computePaneRects (canvasBounds());
    juce::Component::SafePointer<HarmonicRollModule> safeThis (this);
    auto isFrozen = [safeThis] () -> bool
    {
        return safeThis != nullptr && safeThis->holdFreeze.active;
    };

    if (zone == ToyZone::pianoKey)
    {
        const int midi = juce::jlimit (kMinMidi, kMinMidi + kNumSemitones - 1, hit.id);
        const float hz = (hit.v[0] > 20.0f) ? hit.v[0] : y2k::harmonic::midiToFreq ((float) midi);
        const auto col = noteColour (midi, 1.0f);
        const juce::String tag = midiToName (midi) + "  " + juce::String (juce::roundToInt (hz)) + "Hz";
        const int keyW = keyStripWidthFor (panes.roll);
        const auto waveArea = panes.roll.withTrimmedLeft (keyW);
        ctx.addModuleActorCapped (
            makeHarmonicKeyWaveActor (hit.pos, waveArea, col, hz, tag, true, {}),
            10);
        return;
    }

    if (zone == ToyZone::roll)
    {
        const int midi = juce::jlimit (kMinMidi, kMinMidi + kNumSemitones - 1, hit.id);
        const float hz = (hit.v[0] > 20.0f) ? hit.v[0] : y2k::harmonic::midiToFreq ((float) midi);
        const auto col = noteColour (midi, 1.0f);
        const juce::String tag = midiToName (midi) + "  " + juce::String (juce::roundToInt (hz)) + "Hz";
        const int keyW = keyStripWidthFor (panes.roll);
        const auto waveArea = panes.roll.withTrimmedLeft (keyW);
        ctx.addModuleActorCapped (
            makeHarmonicKeyWaveActor (hit.pos, waveArea, col, hz, tag, false, std::move (isFrozen)),
            8);
        return;
    }

    if (zone == ToyZone::wheel)
    {
        const int pc = ((hit.id % 12) + 12) % 12;
        const auto col = noteColour (60 + pc, 1.0f);
        ctx.addModuleActorCapped (
            makeHarmonicWheelPulseActor (panes.wheel, hit.pos, pc, col, std::move (isFrozen)),
            6);
        return;
    }

    if (zone == ToyZone::tuner)
    {
        const auto col = tunerValid ? noteColour (tunerMidi, 1.0f) : y2k::lab::primaryAccent();
        ctx.addModuleActorCapped (
            makeHarmonicTunerForkActor (panes.tuner, hit.pos, col, std::move (isFrozen)),
            6);
    }
}

void HarmonicRollModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

void HarmonicRollModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    hoverPos = e.getPosition();
    const bool blockedByChrome = isPanelChromePointerActive()
                              || isResizeEdgePoint (hoverPos)
                              || (e.mods.isAltDown() && ! isLayoutLockedInHost());
    const auto panes = computePaneRects (canvasBounds());
    const bool inside = ! blockedByChrome && showRoll && panes.roll.contains (hoverPos);
    const int nextHoveredKey = (! blockedByChrome) ? hitTestPianoKey (hoverPos) : -1;
    const bool keyChanged = (nextHoveredKey != hoveredKeyMidi);
    hoveredKeyMidi = nextHoveredKey;

    if (hoveredKeyMidi >= 0)
        setMouseCursor (juce::MouseCursor::PointingHandCursor);

    if (keyChanged && wantsGlSnapshot())
        buildGlSnapshot();

    if (keyChanged || inside != hoverActive || inside)
    {
        hoverActive = inside;
        repaintHover (canvasBounds());
    }
}

void HarmonicRollModule::mouseDrag (const juce::MouseEvent& e)
{
    ModulePanel::mouseDrag (e);
    if (isPanelChromePointerActive())
    {
        if (hoverActive)
        {
            hoverActive = false;
            repaintHover (canvasBounds());
        }
        return;
    }
    hoverPos = e.getPosition();
    const auto panes = computePaneRects (canvasBounds());
    hoverActive = showRoll && panes.roll.contains (hoverPos);

    if (pressedKeyMidi >= kMinMidi && showRoll && ! panes.roll.isEmpty())
    {
        // 在琴键区按住上下拖动时支持顺滑滑音（glissando），水平轻微偏移仍锁定在琴键条内
        const int keyW = keyStripWidthFor (panes.roll);
        const int clampedY = juce::jlimit (panes.roll.getY(), panes.roll.getBottom() - 1, hoverPos.y);
        juce::Rectangle<float> keyRect;
        const int nextMidi = hitTestPianoKey ({ panes.roll.getX() + keyW / 2, clampedY }, &keyRect);
        if (nextMidi >= kMinMidi && nextMidi != pressedKeyMidi)
        {
            hoveredKeyMidi = nextMidi;
            pressPianoKey (nextMidi);

            // 若 Toybox 互动开启且已在本面板活跃，滑音经过的每个新键同步发射正弦波脉冲
            if (isToyInteractionEnabled() && toyState != nullptr)
            {
                const float hz = y2k::harmonic::midiToFreq ((float) nextMidi);
                const auto col = noteColour (nextMidi, 1.0f);
                const juce::String tag = midiToName (nextMidi) + "  " + juce::String (juce::roundToInt (hz)) + "Hz";
                const auto waveArea = panes.roll.withTrimmedLeft (keyW);
                if (toyState->actors.size() >= 10)
                    toyState->actors.erase (toyState->actors.begin());
                toyState->actors.push_back (
                    makeHarmonicKeyWaveActor ({ keyRect.getRight() + 2.0f, keyRect.getCentreY() },
                                              waveArea, col, hz, tag, true, {}));
            }
        }
        return;
    }

    if (hoverActive)
        repaintHover (canvasBounds());
}

void HarmonicRollModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    const bool hadHoverKey = (hoveredKeyMidi >= 0);
    hoveredKeyMidi = -1;
    setMouseCursor (juce::MouseCursor::NormalCursor);
    if (hadHoverKey && wantsGlSnapshot())
        buildGlSnapshot();
    if (hoverActive || hadHoverKey)
    {
        hoverActive = false;
        repaintHover (canvasBounds());
    }
}

bool HarmonicRollModule::canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const
{
    return hitTestPianoKey (panelPos) < kMinMidi;
}

void HarmonicRollModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;
    if (! e.mods.isLeftButtonDown() || getControlDrawerBounds().contains (e.getPosition()))
        return;

    const int keyMidi = hitTestPianoKey (e.getPosition());
    if (keyMidi >= kMinMidi)
    {
        hoveredKeyMidi = keyMidi;
        pressPianoKey (keyMidi);
        return; // 按钢琴键发声与反馈，不冻结卷帘
    }

    if (canvasBounds().contains (e.getPosition()))
        holdFreeze.press();
}

void HarmonicRollModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);
    releasePianoKey();
    holdFreeze.release();
}

void HarmonicRollModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // Tab 1: Show (exact PhaseModule toggle pattern, default all 3 ON)
    out.push_back (ParamDef::toggle ("itemRoll", "Piano roll",
                                     y2k::help::make ("Piano roll", "Vertical A0-C7 keyboard with scrolling harmonic note ribbons and chord readout."))
                       .in ("Show"));
    out.push_back (ParamDef::toggle ("itemWheel", "Chroma wheel",
                                     y2k::help::make ("Chroma wheel", "12-tone Circle-of-Fifths radial mandala with live chord constellation geometry."))
                       .in ("Show"));
    out.push_back (ParamDef::toggle ("itemTuner", "Tuner",
                                     y2k::help::make ("Tuner", "Sub-cent chromatic LED tuning bar (-50c..+50c) with scrolling pitch glide trace."))
                       .in ("Show"));

    // Tab 2: Analysis
    out.push_back (ParamDef::choice ("polyMode", "Pitch mode",
                                     { "Polyphonic", "Mono / 808" },
                                     y2k::help::make ("Pitch mode",
                                                      "Polyphonic: tracks chords and up to 6 simultaneous notes with harmonic cancellation.\n"
                                                      "Mono / 808: strict single-fundamental tracking with YIN sub-cent lock."))
                       .in ("Analysis"));
    out.push_back (ParamDef::choice ("fftWindow", "FFT window",
                                     { "Multi-Res", "Fast 4K", "Balanced 8K", "Deep 16K" },
                                     y2k::help::make ("FFT window",
                                                      "Multi-Res: 8K bass chord resolution below C4 + agile 2K tracking for fast upper melodies.\n"
                                                      "Fast 4K: snappy solo/vocal tracking. Balanced 8K: classic studio chords. Deep 16K: dense low-register harmony."))
                       .in ("Analysis"));
    out.push_back (ParamDef::toggle ("harmonicReject", "Harmonic filter",
                                     y2k::help::make ("Harmonic filter",
                                                      "Uses iterative harmonic matching & overtone subtraction so single notes do not leak octave/fifth ghost keys."))
                       .in ("Analysis"));
    out.push_back (ParamDef::slider ("sensitivity", "Sensitivity", 0.4, 2.4, 0.05, "x",
                                     y2k::help::make ("Sensitivity", "Boosts quiet melodic harmonics or tightens gate for loud mixes."))
                       .in ("Analysis"));
    out.push_back (ParamDef::choice ("octaveRange", "Octave range",
                                     { "Full (A0-C7)", "Bass / 808 (A0-B3)", "Mid (C2-B5)", "Vocal (C3-C7)" },
                                     y2k::help::make ("Octave range", "Focus on sub-bass 808s, mid harmony, vocals, or full piano range."))
                       .in ("Analysis")
                       .when ([this] { return showRoll || showTuner; }));

    // Tab 3: Style
    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
                                     y2k::palette::standardVizLabels ({ "Pitch" }),
                                     y2k::help::make ("Colour mode", "Color notes by 12-tone pitch class, active theme, vivid dual accent, or unified studio colormaps."))
                       .in ("Style"));
    out.push_back (ParamDef::slider ("scrollSpeed", "Scroll speed", 20.0, 180.0, 5.0, " px/s",
                                     y2k::help::make ("Scroll speed", "Horizontal scrolling speed of the piano roll."))
                       .in ("Style")
                       .when ([this] { return showRoll; }));
    out.push_back (ParamDef::toggle ("showChord", "Chord readout",
                                     y2k::help::make ("Chord readout", "Shows real-time detected note or chord badge."))
                       .in ("Style")
                       .when ([this] { return showRoll || showWheel; }));
    out.push_back (ParamDef::toggle ("showGrid", "Reference grid",
                                     y2k::help::make ("Reference grid", "Shows octave lanes, fifths spokes, and tuner reference lines."))
                       .in ("Style"));
}

double HarmonicRollModule::getParamValue (const juce::String& id) const
{
    if (id == "itemRoll")       return showRoll ? 1.0 : 0.0;
    if (id == "itemWheel")      return showWheel ? 1.0 : 0.0;
    if (id == "itemTuner")      return showTuner ? 1.0 : 0.0;
    if (id == "octaveRange")    return (double) (int) octaveRange;
    if (id == "colorMode")      return (double) harmonicColorToUiIndex (colorMode);
    if (id == "polyMode")       return polyphonic ? 0.0 : 1.0;
    if (id == "fftWindow")      return (double) (int) fftWindow;
    if (id == "harmonicReject") return harmonicReject ? 1.0 : 0.0;
    if (id == "scrollSpeed")    return (double) scrollSpeed;
    if (id == "sensitivity")    return (double) sensitivity;
    if (id == "showChord")      return showChord ? 1.0 : 0.0;
    if (id == "showGrid")       return showGrid ? 1.0 : 0.0;
    return 0.0;
}

void HarmonicRollModule::setParamValue (const juce::String& id, double v)
{
    if (id == "itemRoll" || id == "itemWheel" || id == "itemTuner")
    {
        bool r = showRoll, w = showWheel, t = showTuner;
        const bool on = (v >= 0.5);
        if (id == "itemRoll")       r = on;
        else if (id == "itemWheel") w = on;
        else                        t = on;
        if (! r && ! w && ! t)
            return; // Keep at least one sub-module visible (matches PhaseModule)
        showRoll  = r;
        showWheel = w;
        showTuner = t;
    }
    else if (id == "octaveRange")    octaveRange    = (OctaveRange) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "colorMode")      colorMode      = harmonicColorFromUiIndex (juce::roundToInt (v));
    else if (id == "polyMode")       polyphonic     = (juce::roundToInt (v) == 0);
    else if (id == "fftWindow")      fftWindow      = (FftWindowMode) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "harmonicReject") harmonicReject = (v >= 0.5);
    else if (id == "scrollSpeed")    scrollSpeed    = (float) juce::jlimit (20.0, 180.0, v);
    else if (id == "sensitivity")    sensitivity    = (float) juce::jlimit (0.4, 2.4, v);
    else if (id == "showChord")      showChord      = (v >= 0.5);
    else if (id == "showGrid")       showGrid       = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree HarmonicRollModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("itemRoll",       showRoll, nullptr);
    st.setProperty ("itemWheel",      showWheel, nullptr);
    st.setProperty ("itemTuner",      showTuner, nullptr);
    st.setProperty ("octaveRange",    (int) octaveRange, nullptr);
    st.setProperty ("colorMode",      (int) colorMode, nullptr);
    y2k::palette::savePitchAwarePalette (st, harmonicColorToPaletteId (colorMode));
    st.setProperty ("polyMode",       polyphonic ? 0 : 1, nullptr);
    st.setProperty ("fftWindow",      (int) fftWindow, nullptr);
    st.setProperty ("harmonicReject", harmonicReject, nullptr);
    st.setProperty ("scrollSpeed",    (double) scrollSpeed, nullptr);
    st.setProperty ("sensitivity",    (double) sensitivity, nullptr);
    st.setProperty ("showChord",      showChord, nullptr);
    st.setProperty ("showGrid",       showGrid, nullptr);
    return st;
}

void HarmonicRollModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("itemRoll"))  showRoll  = (bool) st.getProperty ("itemRoll");
    if (st.hasProperty ("itemWheel")) showWheel = (bool) st.getProperty ("itemWheel");
    if (st.hasProperty ("itemTuner")) showTuner = (bool) st.getProperty ("itemTuner");
    if (! showRoll && ! showWheel && ! showTuner)
        showRoll = showWheel = showTuner = true;

    if (st.hasProperty ("octaveRange"))    octaveRange    = (OctaveRange) juce::jlimit (0, 3, (int) st.getProperty ("octaveRange"));
    y2k::palette::PaletteId savedPid = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPitchAwarePalette (st, savedPid))
        colorMode = paletteIdToHarmonicColor (savedPid);
    else if (st.hasProperty ("colorMode"))
        colorMode = (ColorMode) juce::jlimit (0, kNumColorModes - 1, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("polyMode"))       polyphonic     = ((int) st.getProperty ("polyMode") == 0);
    if (st.hasProperty ("fftWindow"))      fftWindow      = (FftWindowMode) juce::jlimit (0, 3, (int) st.getProperty ("fftWindow"));
    if (st.hasProperty ("harmonicReject")) harmonicReject = (bool) st.getProperty ("harmonicReject");
    if (st.hasProperty ("scrollSpeed"))    scrollSpeed    = (float) juce::jlimit (20.0, 180.0, (double) st.getProperty ("scrollSpeed"));
    if (st.hasProperty ("sensitivity"))    sensitivity    = (float) juce::jlimit (0.4, 2.4, (double) st.getProperty ("sensitivity"));
    if (st.hasProperty ("showChord"))      showChord      = (bool) st.getProperty ("showChord");
    if (st.hasProperty ("showGrid"))       showGrid       = (bool) st.getProperty ("showGrid");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
