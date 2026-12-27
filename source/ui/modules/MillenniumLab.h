#pragma once

#include "source/ui/modules/LabRenderUtils.h"

// Harmonic Roll and Visual Stage share one set of clipped primitives. These
// vertices feed both their GL snapshots and the software/export rasteriser.
// Positions, scale, opacity and signal colours always come from the module.
namespace y2k::lab::device
{
    using Id = PinkXP::SkinId;
    using Clip = juce::Rectangle<float>;
    using Buffer = std::vector<float>;

    // Keep the old physics and renderer indices. The device family delegates
    // material selection to the actual skin, independent of frameStyle.
    enum class CraftSkin { pixelXP, chrome, modern, glass, neon, crt, device };

    inline CraftSkin activeCraftSkin() noexcept
    {
        if (PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin())) return CraftSkin::device;
        switch (PinkXP::getSkinTokens().frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome: return CraftSkin::chrome;
            case PinkXP::FrameStyle::modernStudio:   return CraftSkin::modern;
            case PinkXP::FrameStyle::frostedGlass:   return CraftSkin::glass;
            case PinkXP::FrameStyle::neonTube:       return CraftSkin::neon;
            case PinkXP::FrameStyle::crtPhosphor:    return CraftSkin::crt;
            default:                                 return CraftSkin::pixelXP;
        }
    }

    // Compact glyphs, at most four quads per marker. Reuse the active note
    // or spectrum colour even when the module has its own palette override.
    inline void marker (Buffer& v, Id skin, float x, float y, float radius, juce::Colour c, Clip clip)
    {
        const float r = juce::jmax (1.f, radius);
        const float d = 2.f * r;
        const auto rect = [&] (float dx, float dy, float w, float h)
        {
            appendClippedQuad (v, { x + dx, y + dy, w, h }, clip, c);
        };
        switch (skin)
        {
            case Id::blueberryMD: // two diagonal contacts
                appendClippedLine (v, x - .85f * r, y + r, x - .25f * r, y - r, .32f * r, c, clip);
                appendClippedLine (v, x + .25f * r, y + r, x + .85f * r, y - r, .32f * r, c, clip);
                break;
            case Id::midnightVCD:
                appendClippedTri (v, makeColorVert (x - r, y - r, c), makeColorVert (x + r, y, c),
                                  makeColorVert (x - r, y + r, c), clip);
                break;
            case Id::dolphinDeck:
                rect (-r, -.2f * r, d, 1.2f * r);
                rect (-r, -r, d, .42f * r);
                break;
            case Id::purikura:
                for (const float s : { -1.f, 1.f })
                {
                    appendClippedTri (v, makeColorVert (x, y + s * r, c), makeColorVert (x - .34f * r, y, c),
                                      makeColorVert (x + .34f * r, y, c), clip);
                    appendClippedTri (v, makeColorVert (x + s * r, y, c), makeColorVert (x, y - .34f * r, c),
                                      makeColorVert (x, y + .34f * r, c), clip);
                }
                break;
            case Id::basementRave:
                rect (-r, -r, .42f * r, d);
                rect (-.2f * r, -r, 1.2f * r, d);
                break;
            case Id::flipPhone:
                for (float dx : { -r, .14f * r }) for (float dy : { -r, .14f * r })
                    rect (dx, dy, .86f * r, .86f * r);
                break;
            case Id::airPop:
                appendClippedDisc (v, x, y, r, c, clip, 8);
                break;
            case Id::miniDV:
                rect (-r, -r, r, .42f * r); rect (-r, -r, .42f * r, r);
                rect (0, .58f * r, r, .42f * r); rect (.58f * r, 0, .42f * r, r);
                break;
            case Id::redline:
                appendClippedLine (v, x - .48f * r, y + r, x + .48f * r, y - r, .63f * r, c, clip);
                break;
            default: break;
        }
    }

    // No resampling of the contour. A second stroke is only used for the
    // shell, OSD and sticker edges, and never over transparent/keyed output.
    inline void stroke (Buffer& v, float x0, float y0, float x1, float y1,
                        float halfWidth, juce::Colour c, Clip clip, bool keyed)
    {
        const auto skin = PinkXP::getCurrentSkin();
        float weight = halfWidth;
        switch (skin)
        {
            case Id::blueberryMD:
                if (! keyed)
                    appendClippedLine (v, x0, y0, x1, y1, halfWidth + .8f, c.withMultipliedAlpha (.36f), clip);
                weight *= .74f;
                break;
            case Id::midnightVCD:
                if (! keyed)
                    appendClippedLine (v, x0 + 1.f, y0 + 1.f, x1 + 1.f, y1 + 1.f,
                                       halfWidth, PinkXP::dark.withAlpha (.85f * c.getFloatAlpha()), clip);
                weight *= 1.12f;
                break;
            case Id::dolphinDeck: weight *= .84f; break;
            case Id::purikura:
                if (! keyed)
                    appendClippedLine (v, x0, y0, x1, y1, halfWidth + .9f,
                                       PinkXP::ink.withAlpha (.46f * c.getFloatAlpha()), clip);
                break;
            case Id::basementRave: weight *= 1.36f; break;
            case Id::flipPhone: weight *= .70f; break;
            case Id::airPop:
                if (! keyed)
                    appendClippedLine (v, x0, y0, x1, y1, halfWidth + 1.3f, c.withMultipliedAlpha (.39f), clip);
                weight *= 1.08f;
                break;
            case Id::miniDV: weight *= .78f; break;
            case Id::redline: weight *= 1.14f; break;
            default: break;
        }
        appendClippedLine (v, x0, y0, x1, y1, juce::jmax (.55f, weight), c, clip);
    }

    // Twelve major ticks preserve the pitch wheel's fifths. Small panels
    // omit minor ticks to keep text and active markers legible.
    inline void dial (Buffer& v, float cx, float cy, float radius, float innerRadius,
                      juce::Colour major, juce::Colour minor, Clip clip)
    {
        const auto skin = PinkXP::getCurrentSkin();
        const int subdivisions = radius < 36.f ? 1 : (skin == Id::basementRave || skin == Id::redline ? 6 : 3);
        const int count = 12 * subdivisions;
        const float r = juce::jlimit (1.45f, 3.5f, radius * .045f);
        for (int i = 0; i < count; ++i)
        {
            const float a = kTwoPi * (float) i / (float) count;
            const float dx = std::cos (a), dy = std::sin (a);
            const float x = cx + dx * radius, y = cy + dy * radius;
            if (i % subdivisions == 0)
            {
                marker (v, skin, x, y, r, major, clip);
                if (innerRadius > 0.f && innerRadius + r * 3.f < radius)
                    appendClippedLine (v, cx + dx * innerRadius, cy + dy * innerRadius,
                                       x - dx * r * 2.f, y - dy * r * 2.f, .45f, minor, clip);
            }
            else
            {
                const float len = skin == Id::basementRave ? r * (float) (1 + i % 3) : r;
                appendClippedLine (v, x, y, x - dx * len, y - dy * len, .55f, minor, clip);
            }
        }
    }
}
