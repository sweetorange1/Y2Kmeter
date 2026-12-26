#pragma once

#include <JuceHeader.h>

namespace y2k::millennium
{
    // Original 28 x 16 dot-matrix sprite from the deck study. Emit one box per
    // colour run so the picker, software renderer and GL capture share the pixels.
    template <class Fill>
    inline void dolphinRuns (juce::Rectangle<int> box, juce::Colour body,
                             juce::Colour belly, Fill&& fill)
    {
        static constexpr const char* rows[] {
            "..............11............",
            ".............111............",
            "...........11111............",
            "........1111111111..........",
            "......11111111111111........",
            "....11111111111111111.......",
            "...11111111111111111111.....",
            "..111.11111111111111111.....",
            "..1111112222211...111111....",
            "1111222222..111.....1111....",
            "1111.........111.....111....",
            "..............11......11....",
            "......................11....",
            "...................1111111..",
            "..................11....111.",
            "..........................11"
        };
        const auto xAt = [box] (int x) { return box.getX() + (x * box.getWidth() + 14) / 28; };
        const auto yAt = [box] (int y) { return box.getY() + (y * box.getHeight() + 8) / 16; };
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 28;)
            {
                const int start = x;
                const char dot = rows[y][x++];
                while (x < 28 && rows[y][x] == dot) ++x;
                if (dot != '.')
                    fill (juce::Rectangle<int>::leftTopRightBottom (xAt (start), yAt (y), xAt (x), yAt (y + 1)),
                          dot == '1' ? body : belly);
            }
    }

    inline void drawDolphin (juce::Graphics& g, juce::Rectangle<int> box,
                             juce::Colour body, juce::Colour belly)
    {
        dolphinRuns (box, body, belly, [&g] (juce::Rectangle<int> r, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillRect (r);
        });
    }
}
