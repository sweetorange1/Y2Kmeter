#pragma once

#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/SkinCraft.h"

// Small controls in the settings and popups live outside the meter canvas.
// Their chrome must remain visible even when the canvas uses a colour key.
namespace y2k::ui::devicePanel
{
    using namespace PinkXP::Millennium;
    using Ink = juce::Colour;
    using Graphics = juce::Graphics;

    inline Ink detail (Ink base)
    {
        return PinkXP::Craft::readableAccentOn (PinkXP::accent2, base, 3.5f);
    }

    inline void panel (Graphics& g, Box r, Ink base, Ink border, int thickness = 1,
                       Relief relief = Relief::recessed)
    {
        if (enabled())
            return drawKey (g, r, base, relief);
        g.setColour (base);
        g.fillRect (r);
        g.setColour (border);
        g.drawRect (r, thickness);
    }

    inline void status (Graphics& g, Box r, Ink fill, Ink border)
    {
        if (! enabled())
            return panel (g, r, fill, border);
        const auto bg = PinkXP::face.overlaidWith (fill);
        drawKey (g, r, bg, Relief::recessed);
        if (! fill.isOpaque() && r.getHeight() > 10)
            drawCell (g, {r.getX() + 4, r.getCentreY() - 3, 3, 6},
                      PinkXP::Craft::readableAccentOn (border, bg, 3.f), true);
    }

    inline void glyph (Graphics& g, Box slot, Glyph kind, Ink ink, Ink accent, int nominal = 12)
    {
        const int s = juce::jmin (slot.getWidth(), slot.getHeight(), PinkXP::ui (nominal));
        if (s > 0)
            drawGlyph (g, slot.withSizeKeepingCentre (s, s), kind, ink, accent);
    }

    inline void checkBox (Graphics& g, Box r, bool on, bool hot)
    {
        const auto base = on ? PinkXP::sel : PinkXP::content;
        auto field = hot ? base.interpolatedWith (PinkXP::readableInkOn (base), .12f) : base;
        drawKey (g, r, field, on ? Relief::pressed : Relief::recessed);
        if (on)
            glyph (g, r.reduced (2), Glyph::tick, PinkXP::readableInkOn (field), detail (field));
    }

    // Keep the field colour and caret metrics supplied by each editor.
    inline void editorRim (Graphics& g, Box r, Ink field, bool focused)
    {
        drawFrame (g, r, field, Relief::recessed);
        if (focused && r.getWidth() > 16 && r.getHeight() > 8)
        {
            g.setColour (detail (field));
            g.fillRect (r.reduced (6, 2).withTop (r.getBottom() - 4));
        }
    }

    // A short terminal at the end of a divider, sized to the actual line.
    inline void rule (Graphics& g, Box line, Ink field)
    {
        if (line.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        if (! g.reduceClipRegion (line)) return;
        auto ink = edgeInk (field);
        auto hi = detail (field);
        const int x = line.getRight(), y = line.getCentreY();
        drawDivider (g, line.withSizeKeepingCentre (line.getWidth(), 2), field);
        switch (PinkXP::getCurrentSkin())
        {
            case PinkXP::SkinId::blueberryMD:
                for (int i = 0; i < 3; ++i)
                    drawCell (g, { x - 7 - i * 7, y - 2, 6, 5 }, i ? ink : hi, true);
                break;
            case PinkXP::SkinId::midnightVCD:
                g.setColour (hi);
                g.fillRect (x - 18, y - 1, 12, 2);
                g.fillRect (x - 4, y - 2, 2, 5);
                break;
            case PinkXP::SkinId::dolphinDeck:
                for (int i = 0; i < 5; ++i)
                    drawCell (g, { x - 5 - i * 5, y - 1, 4, 3 }, i < 2 ? hi : ink, true);
                break;
            case PinkXP::SkinId::purikura:
                g.setColour (ink);
                g.fillRect (x - 6, y - 2, 1, 5);
                g.fillRect (x - 8, y, 5, 1);
                g.setColour (hi);
                g.fillRect (x - 14, y - 1, 3, 3);
                break;
            case PinkXP::SkinId::basementRave:
                for (int i = 0; i < 6; ++i)
                {
                    g.setColour (i == 0 ? hi : ink);
                    g.fillRect (x - 4 - i * 4, y - 2, i % 3 == 0 ? 3 : 1, 5);
                }
                break;
            case PinkXP::SkinId::flipPhone:
                g.setColour (ink);
                for (int i = 0; i < 4; ++i)
                    g.fillRect (x - 4 - i * 4, y - 2 + i, 2, 5 - i);
                break;
            default: break;
        }
    }
}
