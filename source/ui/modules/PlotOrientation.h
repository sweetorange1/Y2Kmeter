#pragma once

#include <juce_graphics/juce_graphics.h>
#include <vector>

namespace y2k
{
// Plots are built once with increasing frequency on +X and level on -Y.
// Keep the module origin and use the full axis length even in a tall window.
// The frequency order is independent of the level direction.
class PlotOrientation
{
public:
    enum Direction { up = 0, down, left, right };

    PlotOrientation (juce::Rectangle<int> screen, int direction, bool reverse) noexcept
        : bounds (screen), transpose (direction == left || direction == right),
          unchanged (direction == up && ! reverse)
    {
        const auto r = screen.toFloat();
        const float x = r.getX(), y = r.getY();
        const float order = reverse ? -1.0f : 1.0f;
        if (transpose)
        {
            const float sign = direction == left ? 1.0f : -1.0f;
            map = { 0, sign, (sign > 0 ? x : r.getRight()) - sign * y,
                    -order, 0, (reverse ? y : r.getBottom()) + order * x };
        }
        else
        {
            const bool flip = direction == down;
            map = { order, 0, reverse ? x + r.getRight() : 0.0f,
                    0, flip ? -1.0f : 1.0f, flip ? y + r.getBottom() : 0.0f };
        }
    }

    bool swapped() const noexcept { return transpose; }
    bool identity() const noexcept { return unchanged; }
    juce::Rectangle<int> logicalBounds() const noexcept
    {
        return transpose ? bounds.withSize (bounds.getHeight(), bounds.getWidth()) : bounds;
    }
    juce::AffineTransform transform() const noexcept { return map; }
    juce::Point<float> toScreen (juce::Point<float> p) const noexcept { return p.transformedBy (map); }
    juce::Point<float> toLogical (juce::Point<float> p) const noexcept { return p.transformedBy (map.inverted()); }

    // Interleaved GlDirectModuleBase::VertexStream [x, y, r, g, b, a].
    void orientVertices (std::vector<float>& vertices, size_t startFloat = 0) const noexcept
    {
        if (unchanged) return;
        for (auto i = startFloat; i + 1 < vertices.size(); i += 6)
            map.transformPoint (vertices[i], vertices[i + 1]);
    }

private:
    juce::Rectangle<int> bounds;
    bool transpose, unchanged;
    juce::AffineTransform map;
};
}
