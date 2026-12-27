#pragma once

#include "source/ui/MillenniumGlyphs.h"

namespace y2k::ui::paletteSelection
{
    using Rect = juce::Rectangle<int>;

    // The selected paint, not the panel behind it, determines contrast. A
    // second, opposite-colour rim keeps a mark legible on a rainbow or metal.
    inline void mark (juce::Graphics& g, Rect area, juce::Colour paint)
    {
        using Skin = PinkXP::SkinId;
        const auto skin = PinkXP::getCurrentSkin();
        if (area.isEmpty() || PinkXP::isMillenniumSkin (skin)) return;
        juce::Graphics::ScopedSaveState guard (g);
        if (!g.reduceClipRegion (area)) return;
        const auto fg = PinkXP::readableInkOn (paint, 6.f).withAlpha (1.f);
        const auto edge = PinkXP::readableInkOn (fg, 7.f).withAlpha (1.f);
        const int side = juce::jmin (area.getWidth(), area.getHeight(), PinkXP::ui (14));
        const auto box = area.withSizeKeepingCentre (side, side);
        if (side < 5)
        {
            g.setColour (fg);
            g.drawLine (box.getX() + .5f, box.getBottom() - .5f, box.getRight() - .5f, box.getY() + .5f, 1.5f);
            return;
        }
        const bool classic = skin == Skin::pinkXP && PinkXP::getSkinVariant (skin) == 0;
        const bool mirror = skin == Skin::chrome && PinkXP::getSkinVariant (skin) == 0;
        if (side < 7)
        {
            // At 75% UI scale the narrowest swatch has just five pixels.
            // Hand-hint the small versions instead of thinning a vector stroke.
            constexpr int tinyGlyphs[][5] {
                { 10,31,31,14, 4 }, // heart
                {  1, 3,22,28, 8 }, // desktop check
                { 14,17,21,17,14 }, // Luna badge
                {  4,10,17,10, 4 }, // diamond
                {  3,13,31,22,24 }, // orbit
                {  1, 2,20, 8, 0 }, // plain check
                { 14,25,17,17,14 }, // bubble
                {  6,12,31, 6,12 }, // lightning
                { 16, 8, 4, 8,23 }  // prompt
            };
            const int k = skin == Skin::pixelClassic ? 0 : classic ? 1 : skin == Skin::pinkXP ? 2
                        : mirror ? 3 : skin == Skin::chrome ? 4 : skin == Skin::glass ? 6
                        : skin == Skin::neon ? 7 : skin == Skin::crt ? 8 : 5;
            const auto grid = box.withSizeKeepingCentre (5, 5);
            g.setColour (fg);
            for (int j = 0; j < 5; ++j)
                for (int i = 0; i < 5; ++i)
                    if (tinyGlyphs[k][j] & (16 >> i))
                        g.fillRect (grid.getX()+i, grid.getY()+j, 1, 1);
            return;
        }
        juce::Path shape;
        if (skin == Skin::pixelClassic || classic || skin == Skin::crt)
        {
            // Snap each run separately: at 1x the smallest footer chip has
            // room for only seven pixels, including the terminal underscore.
            constexpr int heart[]  { 0x36, 0x7f, 0x7f, 0x7f, 0x3e, 0x1c, 0x08 };
            constexpr int check[]  { 0x01, 0x03, 0x07, 0x4e, 0x7c, 0x38, 0x10 };
            constexpr int prompt[] { 0x60, 0x30, 0x18, 0x0c, 0x18, 0x30, 0x67 };
            const auto* rows = classic ? check : skin == Skin::crt ? prompt : heart;
            const int n = juce::jmax (7, side - 3);
            const auto grid = box.withSizeKeepingCentre (n, n);
            const auto pos = [n] (int i) { return (i*n+3)/7; };
            g.setColour (fg);
            for (int j = 0; j < 7; ++j)
                for (int i = 0; i < 7; ++i)
                    if ((rows[j] & (64 >> i)) != 0)
                        g.fillRect (grid.getX() + pos (i), grid.getY() + pos (j),
                                    pos (i+1) - pos (i), pos (j+1) - pos (j));
            return;
        }

        const auto stroke = [] (juce::Path& p, float width)
        {
            juce::Path fill;
            juce::PathStrokeType (width, juce::PathStrokeType::curved,
                                  juce::PathStrokeType::rounded).createStrokedPath (fill, p);
            p.swapWithPath (fill);
        };
        if (skin == Skin::pinkXP || skin == Skin::modern || skin == Skin::fluent)
        {
            shape.startNewSubPath (2.f, 6.2f);
            shape.lineTo (4.8f, 9.f);
            shape.lineTo (10.f, 3.f);
            stroke (shape, skin == Skin::pinkXP ? 2.2f : 1.9f);
            if (skin == Skin::pinkXP)
            {
                shape.applyTransform (juce::AffineTransform::scale (.76f, .76f, 6.f, 6.f));
                shape.addEllipse (.55f, .55f, 10.9f, 10.9f);
                shape.setUsingNonZeroWinding (false);
            }
        }
        else if (mirror)
        {
            for (const float d : {5.7f, 2.5f})
            {
                shape.startNewSubPath (6.f, 6.f-d);
                shape.lineTo (6.f+d, 6.f);
                shape.lineTo (6.f, 6.f+d);
                shape.lineTo (6.f-d, 6.f);
                shape.closeSubPath();
            }
            shape.setUsingNonZeroWinding (false);
        }
        else if (skin == Skin::chrome)
        {
            shape.addEllipse (.7f, 4.2f, 10.6f, 3.6f);
            stroke (shape, 1.4f);
            shape.addEllipse (3.f, 3.f, 6.f, 6.f);
            shape.applyTransform (juce::AffineTransform::rotation (-.55f, 6.f, 6.f));
        }
        else if (skin == Skin::glass)
        {
            shape.addEllipse (1.f, 1.f, 10.f, 10.f);
            shape.addEllipse (2.9f, 2.9f, 6.2f, 6.2f);
            shape.addEllipse (3.8f, 3.6f, 2.7f, 2.7f);
            shape.setUsingNonZeroWinding (false);
        }
        else if (skin == Skin::neon)
        {
            shape.startNewSubPath (6.f, .5f);
            shape.lineTo (10.f, .5f);
            shape.lineTo (6.8f, 4.9f);
            shape.lineTo (10.5f, 4.9f);
            shape.lineTo (3.f, 11.8f);
            shape.lineTo (5.f, 7.f);
            shape.lineTo (1.5f, 7.f);
            shape.closeSubPath();
        }
        shape.applyTransform (juce::AffineTransform::scale (side / 12.f)
                                    .translated ((float) box.getX(), (float) box.getY()));
        g.setColour (edge.withAlpha (.72f));
        g.strokePath (shape, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
        g.setColour (fg);
        g.fillPath (shape);
    }

    // The two editors share the same discrete samples and pixel mapping.
    // Leave the centre column exposed and move only the end caps at 0/1.
    inline void hueStrip (juce::Graphics& g, Rect strip, float value)
    {
        if (strip.isEmpty()) return;
        juce::Graphics::ScopedSaveState guard (g);
        if (!g.reduceClipRegion (strip.expanded (2))) return;
        using Skin = PinkXP::SkinId;
        const auto id = PinkXP::getCurrentSkin();
        const int count = juce::jmin (36, strip.getWidth());
        for (int i = 0; i < count; ++i)
        {
            const int a = i * strip.getWidth() / count;
            const int b = (i + 1) * strip.getWidth() / count;
            g.setColour (juce::Colour::fromHSV ((float) i / (float) count, 1.f, 1.f, 1.f));
            g.fillRect (strip.getX() + a, strip.getY(), b - a, strip.getHeight());
        }
        const int x = strip.getX() + juce::roundToInt (juce::jlimit (0.f, 1.f, value) * (strip.getWidth() - 1));
        const int y = strip.getY(), h = strip.getHeight();
        const bool oval = id == Skin::glass || id == Skin::purikura || id == Skin::flipPhone || id == Skin::airPop
                       || (id == Skin::chrome && PinkXP::getSkinVariant (id) == 1);
        const bool wedge = id == Skin::neon || id == Skin::dolphinDeck || id == Skin::basementRave
                        || id == Skin::blueberryMD || id == Skin::redline;
        for (const int dx : {-1, 1})
        {
            g.setColour (juce::Colours::black);
            g.fillRect (x + dx * 2, y, 1, h);
            g.setColour (juce::Colours::white);
            g.fillRect (x + dx, y, 1, h);
        }
        for (const int end : {y, y + h - 1})
        {
            const int sign = end == y ? 1 : -1;
            g.setColour (juce::Colours::black);
            if (oval)
            {
                const auto cap = Rect (x-3, end-2, 7, 5).toFloat();
                g.fillEllipse (cap);
                g.setColour (juce::Colours::white);
                g.fillEllipse (cap.reduced (1.f));
            }
            else
            {
                g.fillRect (x-3, end-sign, 7, 1);
                g.fillRect (x-2, end, 5, 1);
                if (wedge) g.fillRect (x-1, end+sign, 3, 1);
                g.setColour (juce::Colours::white);
                g.fillRect (x-1, end, 3, 1);
                if (wedge) g.fillRect (x, end+sign, 1, 1);
            }
        }
    }

    // A preview is a colour sample, so keep the fill flat even on metal.
    inline void sample (juce::Graphics& g, Rect box, juce::Colour colour, bool selected)
    {
        if (box.isEmpty()) return;
        if (PinkXP::Millennium::enabled())
        {
            PinkXP::Millennium::drawSwatch (g, box, colour, selected, false);
            return;
        }
        using Skin = PinkXP::SkinId;
        const auto id = PinkXP::getCurrentSkin();
        const bool metal = id == Skin::chrome;
        const bool round = metal || id == Skin::glass || (id == Skin::pinkXP && PinkXP::getSkinVariant (id) == 1);
        const auto edge = PinkXP::readableInkOn (PinkXP::face).withAlpha (.68f);
        if (round)
        {
            const auto bead = box.toFloat().reduced (.55f);
            const float radius = metal ? 6.f : 3.f;
            g.setColour (colour);
            g.fillRoundedRectangle (bead, radius);
            g.setColour (edge);
            g.drawRoundedRectangle (bead, radius, 1.f);
        }
        else
        {
            g.setColour (colour);
            g.fillRect (box);
            g.setColour (edge);
            g.drawRect (box);
        }
        if (selected) mark (g, box.reduced (1), colour);
    }

    // A spectrum stays recognisable when the current palette is monochrome.
    // Use the same selection glyph as the single-colour samples.
    inline void themeChip (juce::Graphics& g, Rect r, bool selected, bool hover)
    {
        if (r.isEmpty()) return;
        using Skin = PinkXP::SkinId;
        const auto skin = PinkXP::getCurrentSkin();
        const bool rounded = skin == Skin::glass || skin == Skin::purikura || skin == Skin::flipPhone || skin == Skin::airPop
                          || (skin == Skin::chrome && PinkXP::getSkinVariant (skin) == 1);
        const float edge = (float) juce::jmin (r.getWidth(), r.getHeight());
        const auto box = r.toFloat();
        juce::Path shape;
        if (skin == Skin::redline) shape = PinkXP::Millennium::frameOutline (r, 0.f);
        else if (rounded) shape.addRoundedRectangle (box, juce::jmin (edge * .5f, (float) PinkXP::ui (6)));
        else shape.addRectangle (box);
        juce::Graphics::ScopedSaveState guard (g);
        if (! g.reduceClipRegion (shape)) return;
        juce::ColourGradient spectrum (juce::Colour (0xffff448c), box.getX(), box.getBottom(),
                                       juce::Colour (0xffa05fff), box.getRight(), box.getY(), false);
        spectrum.addColour (.18, juce::Colour (0xffff8066));
        spectrum.addColour (.36, juce::Colour (0xffffe165));
        spectrum.addColour (.54, juce::Colour (0xff68e9ae));
        spectrum.addColour (.72, juce::Colour (0xff47d2ff));
        spectrum.addColour (.88, juce::Colour (0xff6c77ff));
        g.setGradientFill (spectrum);
        g.fillRect (r);
        g.setColour (PinkXP::ink.withAlpha (selected || hover ? 1.f : .65f));
        g.strokePath (shape, juce::PathStrokeType (hover ? 4.f : 2.f));
        if (! selected) return;
        const int side = juce::jmin ((int) edge - 2, PinkXP::ui (16));
        if (side < 4) return;
        const auto badge = r.withSizeKeepingCentre (side, side);
        const juce::Colour field (0xff211830);
        g.setColour (field);
        if (skin == Skin::redline || skin == Skin::miniDV) g.fillRect (badge);
        else g.fillEllipse (badge.toFloat());
        if (PinkXP::hasTrioDisplayRim (skin))
            PinkXP::Millennium::drawSwatchMark (g, badge.reduced (1), juce::Colours::white);
        else if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawGlyph (g, badge.reduced (1), PinkXP::Millennium::Glyph::tick,
                                           juce::Colours::white, juce::Colour (0xff7bffff));
        else
            mark (g, badge, field);
    }

    // Keep the actual sample visible in the centre. Move the adjacent badge
    // inward at the grid edges, without moving the selected colour itself.
    inline void point (juce::Graphics& g, Rect canvas, int x, int y, juce::Colour colour)
    {
        if (canvas.isEmpty()) return;
        juce::Graphics::ScopedSaveState guard (g);
        // Both pickers reserve four pixels around the field. Let the precise
        // contact ring extend into that margin even for pure black and white.
        const bool edge = !canvas.reduced (6).contains (x, y);
        if (PinkXP::Millennium::enabled())
        {
            PinkXP::Millennium::drawCursor (g, canvas, x, y);
            if (!edge) return;
        }
        else
        {
            const int s = juce::jmin (PinkXP::ui (14), canvas.getWidth()/3, canvas.getHeight()/3);
            const int dx = x < canvas.getCentreX() ? 1 : -1;
            const int dy = y < canvas.getCentreY() ? 1 : -1;
            if (s >= 7)
            {
                const Rect badge (x + dx * 4 - (dx < 0 ? s : 0), y + dy * 4 - (dy < 0 ? s : 0), s, s);
                g.setColour (colour);
                g.fillEllipse (badge.toFloat());
                mark (g, badge, colour);
            }
        }
        if (!g.reduceClipRegion (canvas.expanded (4))) return;
        const int radius = edge ? 3 : 4;
        const auto ring = Rect (x-radius, y-radius, 2*radius+1, 2*radius+1).toFloat();
        g.setColour (juce::Colours::black);
        g.drawEllipse (ring, 3.f);
        g.setColour (juce::Colours::white);
        g.drawEllipse (ring, 1.3f);
    }
}
