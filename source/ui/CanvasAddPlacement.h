#pragma once

#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <vector>

namespace y2k::canvas
{
using Rect = juce::Rectangle<int>;
using Point = juce::Point<int>;
using Regions = std::vector<Rect>;

// Keep maximal rectangles, including overlapping alternatives in L-shaped gaps.
// Splitting the canvas into disjoint tiles would lose valid placements at seams.
inline Regions spaces (Rect canvas, const Regions& blocked)
{
    Regions freeRects, next;
    if (! canvas.isEmpty()) freeRects.push_back (canvas);
    for (const auto& obstacle : blocked)
    {
        if (! obstacle.intersects (canvas)) continue;
        next.clear();
        auto keep = [&] (Rect part)
        {
            if (part.isEmpty()) return;
            for (const auto& r : next)
                if (r.contains (part)) return;
            next.erase (std::remove_if (next.begin(), next.end(),
                [&] (Rect r) { return part.contains (r); }), next.end());
            next.push_back (part);
        };
        for (auto r : freeRects)
        {
            const auto cross = r.getIntersection (obstacle);
            if (cross.isEmpty()) { keep (r); continue; }
            keep (r.withRight (cross.getX()));
            keep (r.withLeft (cross.getRight()));
            keep (r.withBottom (cross.getY()));
            keep (r.withTop (cross.getBottom()));
        }
        freeRects.swap (next);
        if (freeRects.empty()) break;
    }
    return freeRects;
}

inline Rect buttonRegion (const Regions& available, Point minimum, Point cursor, bool requireCursor)
{
    Rect best;
    for (auto r : available)
    {
        if (r.getWidth() < minimum.x || r.getHeight() < minimum.y
            || (requireCursor && ! r.contains (cursor))) continue;
        if (r.getWidth() * r.getHeight() > best.getWidth() * best.getHeight())
            best = r;
    }
    return best;
}

struct Placement
{
    Rect bounds;
    bool overlap = false;
};

// Use the same inward snap as a double-click on a module title. Obstacles
// need not be grid aligned. Never round outwards across a neighbour.
inline Rect snapInwards (Rect r, int grid)
{
    if (r.isEmpty() || grid <= 0) return {};
    const int x = (r.getX() + grid - 1) / grid * grid;
    const int y = (r.getY() + grid - 1) / grid * grid;
    const int right = r.getRight() / grid * grid;
    const int bottom = r.getBottom() / grid * grid;
    return right > x && bottom > y ? Rect (x, y, right - x, bottom - y) : Rect {};
}

// A context-menu click specifies the position. Never inspect neighbouring modules
// or use a free rectangle to decide where a direct insertion goes.
inline Rect placeAtPoint (Rect canvas, Point point, Point ideal, Point minimum, int grid, bool fixed = false)
{
    if (canvas.isEmpty() || grid <= 0) return {};
    const auto size = [fixed] (int preferred, int smallest, int limit)
    {
        return fixed ? preferred : juce::jmin (limit, juce::jmax (smallest, preferred));
    };
    const int w = size (ideal.x, minimum.x, canvas.getWidth());
    const int h = size (ideal.y, minimum.y, canvas.getHeight());
    if (w < minimum.x || h < minimum.y || w > canvas.getWidth() || h > canvas.getHeight()) return {};

    const auto origin = [grid] (int centre, int span, int start, int end)
    {
        const int lo = (start + grid - 1) / grid * grid, hi = (end - span) / grid * grid;
        const int snapped = juce::roundToInt ((centre - span / 2) / (double) grid) * grid;
        // Use the actual edge if a tight fit leaves no grid-aligned origin.
        return lo <= hi ? juce::jlimit (lo, hi, snapped) : start;
    };
    return { origin (point.x, w, canvas.getX(), canvas.getRight()),
             origin (point.y, h, canvas.getY(), canvas.getBottom()), w, h };
}

// The canvas Add button and Presets fill a free rectangle. If none fits, use the
// same ordinary stacked placement as a direct click. Stages stay fixed-size.
inline Placement place (Rect canvas, const Regions& available, Point point,
                        Point ideal, Point minimum, int grid, bool fixed = false)
{
    if (canvas.isEmpty() || grid <= 0) return {};
    const auto defaultBox = [&] (Rect room) { return placeAtPoint (room, point, ideal, minimum, grid, fixed); };

    Rect best;
    int bestRank = -1;
    for (const auto& region : available)
    {
        const auto room = region.getIntersection (canvas);
        const auto r = fixed ? defaultBox (room) : snapInwards (room, grid);
        if (r.isEmpty() || r.getWidth() < minimum.x || r.getHeight() < minimum.y) continue;

        // Prefer a placement containing the click. At an unaligned edge the
        // click can be in the sliver lost to snapping. Stay in that gap before
        // considering a larger empty rectangle elsewhere on the canvas.
        const int rank = r.contains (point) ? 2 : room.contains (point) ? 1 : 0;
        const auto area = r.getWidth() * r.getHeight();
        const auto bestArea = best.getWidth() * best.getHeight();
        if (rank > bestRank || (rank == bestRank && (area > bestArea
            || (area == bestArea && r.getCentre().getDistanceSquaredFrom (point)
                                 < best.getCentre().getDistanceSquaredFrom (point)))))
        {
            best = r;
            bestRank = rank;
        }
    }
    if (! best.isEmpty()) return { best, false };
    return { defaultBox (canvas), true };
}
} // namespace y2k::canvas
