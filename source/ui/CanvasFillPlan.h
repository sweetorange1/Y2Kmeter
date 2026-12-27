#pragma once

#include "CanvasAddPlacement.h"
#include <cmath>

namespace y2k::canvas
{
// Return a partition, largest first. Assign instruments only after the final
// pixel extents are known. Adjacent cells must always share the same snapped
// edge, including odd host sizes and canvases with a nonzero origin.
inline Regions fillPlan (Rect canvas, juce::Random& dice)
{
    const int w = canvas.getWidth(), h = canvas.getHeight();
    if (w < 64 || h < 64) return {};
    int columns = 1, rows = 1;
    if (h < 256 || w < 368)
    {
        if (w > h) columns = juce::jlimit (1, 9, (w + 64) / (204 + dice.nextInt (70)));
        else       rows    = juce::jlimit (1, 9, (h + 42) / (140 + dice.nextInt (48)));
    }
    else
    {
        // Prefer landscape cells, but adapt the count to the available area.
        // The cell budget keeps high-DPI and ultra-wide screens bounded too.
        const double ideal = juce::jlimit (3., 15., (double) w * h / (76000 + dice.nextInt (36000)));
        double best = 1.e9;
        for (int x = 1; x <= 8 && x * 176 <= w; ++x)
            for (int y = 1; y <= 8 && y * 120 <= h && x * y <= 16; ++y)
            {
                const double shape = (double) w * y / ((double) h * x);
                const double score = std::abs (std::log (shape / 1.52))
                                   + .80 * std::abs (std::log (x * y / ideal))
                                   + dice.nextDouble() * .27;
                if (score < best) { best = score; columns = x; rows = y; }
            }
    }

    const auto cut = [] (int start, int size, int index, int count)
    {
        if (index == 0) return start;
        if (index == count) return start + size;
        return start + 8 * juce::roundToInt ((double) size * index / (count * 8));
    };
    const auto bounds = [&] (Rect cells)
    {
        return Rect::leftTopRightBottom (
            cut (canvas.getX(), w, cells.getX(), columns), cut (canvas.getY(), h, cells.getY(), rows),
            cut (canvas.getX(), w, cells.getRight(), columns), cut (canvas.getY(), h, cells.getBottom(), rows));
    };
    Regions result;
    Rect hero;
    if (columns * rows >= 6)
    {
        const int wide = columns >= 3 ? 2 : 1;
        const int high = rows >= 3 && (columns <= 2 || dice.nextInt (4) != 0) ? 2 : 1;
        hero = { dice.nextInt (columns - wide + 1), dice.nextBool() ? 0 : rows - high, wide, high };
        result.push_back (bounds (hero));
    }
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
            if (! hero.contains (x, y))
                result.push_back (bounds ({ x, y, 1, 1 }));
    return result;
}
}
