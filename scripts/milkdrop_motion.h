#pragma once

// Offline feature extraction only. The plugin reads the resulting two flags
// from its precomputed catalogue and never reads back a frame for filtering.
#include "source/ui/MilkdropPresetIndex.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace y2k::milkdrop::motion
{
constexpr int columns = 20, rows = 12;
struct Tile
{
    // Mean sRGB and fraction of near-white pixels within a tile (all 0..255).
    std::uint8_t red, green, blue, white;
};
using Frame = std::array<Tile, columns * rows>;
static_assert (sizeof (Frame) == 4 * columns * rows);

struct Signal
{
    explicit Signal (Tile tile)
    {
        const float r = tile.red / 255.f, g = tile.green / 255.f, b = tile.blue / 255.f;
        luma = .2126f * r + .7152f * g + .0722f * b;
        white = tile.white / 255.f;
        bright = luma >= .58f && (std::min ({ r, g, b }) >= .40f || white >= .28f);
        // Project RGB onto the plane perpendicular to grey. Intensity changes
        // alone leave the chromatic angle invariant.
        u = r - .5f * (g + b);
        v = .8660254f * (g - b);
        chroma = std::sqrt (u * u + v * v);
    }
    float luma, white, u, v, chroma;
    bool bright;
};

struct Change
{
    float up, down, hue, deltaWhite, deltaLuma, deltaColour;
};

inline Change compare (const Frame& first, const Frame& last)
{
    int up = 0, down = 0, hue = 0;
    float white = 0, luma = 0, u = 0, v = 0;
    for (size_t i = 0; i < first.size(); ++i)
    {
        const Signal a (first[i]), b (last[i]);
        const float dy = b.luma - a.luma, du = b.u - a.u, dv = b.v - a.v;
        up += dy >= .21f && b.bright;
        down += dy <= -.21f && a.bright;
        // Suppress grey noise, near-black flicker and brightness/saturation
        // changes within one hue. Require an angle of at least 60 degrees.
        hue += a.chroma >= .125f && b.chroma >= .125f
            && a.u * b.u + a.v * b.v <= .5f * a.chroma * b.chroma
            && du * du + dv * dv >= .24f * .24f;
        white += b.white - a.white;
        luma += dy;
        u += du;
        v += dv;
    }
    constexpr float scale = 1.f / (columns * rows);
    return { up * scale, down * scale, hue * scale, std::abs (white) * scale,
             std::abs (luma) * scale, std::sqrt (u * u + v * v) * scale };
}

struct Events
{
    // Count actual edges, not every overlapping comparison of the same
    // transition. Demand recurring events in a short window, not one cut.
    struct Edge { int frame, sign; };
    std::vector<Edge> edges;

    void add (int frame, int sign, int lag)
    {
        if (edges.empty() || edges.back().sign != sign || frame - edges.back().frame >= lag)
            edges.push_back ({ frame, sign });
    }

    bool repeated (int fps, bool flash) const
    {
        for (size_t i = 0; i < edges.size(); ++i)
        {
            int up = 0, down = 0, clusters = 0, previous = -fps;
            for (size_t j = i; j < edges.size(); ++j)
            {
                const int span = edges[j].frame - edges[i].frame;
                if (span > fps * 3 / 2) break;
                if (edges[j].frame - previous >= std::max (2, fps / 10))
                {
                    ++clusters;
                    previous = edges[j].frame;
                }
                if (edges[j].sign > 0) ++up;
                else ++down;
                if (span >= fps * 2 / 5 && clusters >= 3 && up + down >= 4
                    && (!flash || (up >= 2 && down >= 2)))
                    return true;
            }
        }
        return false;
    }
};

inline std::uint32_t classify (const std::vector<Frame>& frames, int fps)
{
    if (fps < 12 || frames.size() < (size_t) fps) return 0;
    Events flashes, colours;
    // Compare adjacent frames and changes spread across roughly 40/80 ms.
    // For wider intervals require more area and a stronger global shift.
    const int nearLag = std::max (1, int (std::round (fps / 24.)));
    const int farLag = std::max (1, int (std::round (fps / 12.)));
    const int rotationLag = std::max (2, int (std::round (fps / 7.)));
    for (int i = 1; i < (int) frames.size(); ++i)
    {
        bool bright = false, coloured = false;
        int previous = 0;
        for (int lag : { 1, nearLag, farLag })
        {
            if (lag == previous || i < lag) continue;
            previous = lag;
            const auto c = compare (frames[i - lag], frames[i]);
            const bool wide = lag == farLag;
            // A moving edge creates opposing changes in different tiles.
            // Require agreement in direction or very widespread modulation.
            const float area = std::max (c.up, c.down) + .25f * std::min (c.up, c.down);
            if (!bright && area >= (wide ? .17f : .10f)
                && (c.deltaLuma >= (wide ? .10f : .06f) || c.deltaWhite >= (wide ? .09f : .065f)
                    || area >= (wide ? .35f : .25f)))
            {
                flashes.add (i, c.up >= c.down ? 1 : -1, lag);
                bright = true;
            }
            if (!coloured && c.hue >= (wide ? .24f : .16f) && c.deltaColour >= (wide ? .12f : .065f))
            {
                colours.add (i, 1, lag);
                coloured = true;
            }
        }

        // A continuously rotating palette may not jump between individual
        // frames. Require coherent chromatic movement over ~140 ms and a
        // stable white area, so white-out / recovery is not counted twice.
        if (!coloured && i >= rotationLag)
        {
            const auto c = compare (frames[i - rotationLag], frames[i]);
            if (c.hue >= .10f && c.deltaColour >= .13f && c.deltaWhite < .04f)
                colours.add (i, 1, rotationLag);
        }
    }
    return (flashes.repeated (fps, true) ? kExcludeFlashes : 0u)
         | (colours.repeated (fps, false) ? kExcludeFastColours : 0u);
}
} // namespace y2k::milkdrop::motion
