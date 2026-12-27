#pragma once

#include "Millennium.h"

namespace PinkXP::Millennium
{
    // Action semantics are independent of translated labels and button layout.
    enum class Glyph
    {
        appearance, backdrop, stick, wallpaper, focus, settings, view,
        close, undock, dock, pin, minimise, previous, next, down, up, tick,
        reset, shuffle, play, pause, stop, more, note, folder, workshop,
        share, speaker, gain, palette, expand
    };

    // Pass the actual ink area. Drawing is clipped to it, including the pressed
    // offset supplied by the caller. Edge follows WindowTools' dock convention.
    void drawGlyph (juce::Graphics&, Box, Glyph, juce::Colour ink, juce::Colour detail, int edge = -1);
    // Keep the action (not a baked colour or a translated name) through JUCE's
    // menu copies. The popup chooses the ink again for each highlighted row.
    struct MenuGlyph final : juce::Drawable
    {
        MenuGlyph (Glyph kind, int dock) : symbol (kind), edge (dock) { setSize (12,12); }
        std::unique_ptr<juce::Drawable> createCopy() const override { return std::make_unique<MenuGlyph> (symbol,edge); }
        juce::Rectangle<float> getDrawableBounds() const override { return getLocalBounds().toFloat(); }
        juce::Path getOutlineAsPath() const override
        {
            juce::Path p;
            p.addRectangle (getDrawableBounds());
            return p;
        }
        void paint (juce::Graphics& g) override
        {
            const auto c = readableInkOn (btnFace);
            drawGlyph (g, getLocalBounds(), symbol, c, c, edge);
        }
        const Glyph symbol;
        const int edge;
    };

    inline std::unique_ptr<juce::Drawable> menuGlyph (Glyph symbol, int edge = -1)
    {
        return std::make_unique<MenuGlyph> (symbol, edge);
    }

    void drawPeakCap (juce::Graphics&, Box, juce::Colour);
    void drawDivider (juce::Graphics&, Box, juce::Colour base);
    void drawGrip (juce::Graphics&, Box, juce::Colour base, bool vertical, bool down);
    void drawSwatchMark (juce::Graphics&, Box area, juce::Colour ink);
    void drawSwatch (juce::Graphics&, Box, juce::Colour, bool active, bool hover);
    void drawCursor (juce::Graphics&, Box canvas, int x, int y);
}
