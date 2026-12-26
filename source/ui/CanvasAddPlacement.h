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

// Use the same origin/size for the preview and commit. Never round a rectangle
// outwards across a neighbour. Pet stages have fixed pixel dimensions.
inline Placement place (Rect canvas, const Regions& available, Point point,
                        Point ideal, Point minimum, int grid, bool fixed = false)
{
    const auto up = [grid] (int x) { return (x + grid - 1) / grid * grid; };
    const auto down = [grid] (int x) { return x / grid * grid; };
    const auto size = [&] (int preferred, int smallest, int limit)
    {
        return fixed ? preferred : juce::jmin (down (limit), juce::jmax (up (smallest), down (preferred + grid / 2)));
    };
    const auto candidate = [&] (Rect r)
    {
        const int x = up (r.getX()), y = up (r.getY());
        const int w = size (ideal.x, minimum.x, r.getRight() - x);
        const int h = size (ideal.y, minimum.y, r.getBottom() - y);
        if (w < minimum.x || h < minimum.y || x + w > r.getRight() || y + h > r.getBottom())
            return Rect {};
        const int cx = juce::jlimit (x, down (r.getRight() - w), down (point.x - w / 2 + grid / 2));
        const int cy = juce::jlimit (y, down (r.getBottom() - h), down (point.y - h / 2 + grid / 2));
        return Rect (cx, cy, w, h);
    };

    Rect best;
    bool hasAnchor = false;
    for (const auto& region : available)
    {
        const auto r = candidate (region);
        if (r.isEmpty()) continue;
        const bool atAnchor = region.contains (point);
        if (best.isEmpty() || (atAnchor && ! hasAnchor)
            || (atAnchor == hasAnchor && (r.getWidth() * r.getHeight() > best.getWidth() * best.getHeight()
                || (r.getWidth() * r.getHeight() == best.getWidth() * best.getHeight()
                    && r.getCentre().getDistanceSquaredFrom (point) < best.getCentre().getDistanceSquaredFrom (point)))))
        {
            best = r;
            hasAnchor = atAnchor;
        }
    }
    if (! best.isEmpty()) return { best, false };
    return { candidate (canvas), true };
}
} // namespace y2k::canvas
