#pragma once
#include "source/ui/LiquidGlass.h"

namespace PinkXP::ModuleGeometry
{
    using Rect = juce::Rectangle<int>;

    // Every framed meter owns the same pixels. Material, decoration and
    // breakpoints must never move the plot, the drag handle or its hit targets.
    constexpr int frame = 2;
    constexpr int divider = 1;

    inline Rect title (Rect b) noexcept
    {
        const auto inner = b.reduced (frame);
        return inner.withHeight (juce::jmin (inner.getHeight(), meterTitleHeight()));
    }

    inline Rect plot (Rect b) noexcept
    {
        return b.reduced (frame).withTrimmedTop (meterTitleHeight() + divider);
    }

    inline bool needsUnderlay() noexcept
    {
        return Liquid::enabled() || isMillenniumSkin (getCurrentSkin());
    }

    // New rounded shells belong here. Radii are fixed design dimensions at
    // each UI scale, independent of the module's width, height and aspect ratio.
    // Only constrain them when adjacent arcs would collide.
    inline int radius (SkinId skin, Rect b) noexcept
    {
        int r = 0;
        switch (skin)
        {
            case SkinId::glass:     r = ui (10); break;
            case SkinId::purikura:  r = ui (12); break;
            case SkinId::flipPhone: r = ui (14); break;
            case SkinId::airPop:    r = ui (13); break;
            default: return 0;
        }
        return juce::jlimit (0, r, juce::jmin (b.getWidth(), b.getHeight()) / 2);
    }

    // The arc through (2,2) has radius 6.83. Round to 7 so even the second
    // corner pixel exposes the parent, without losing a single plot sample.
    inline int footRadius (int r) noexcept { return juce::jmin (7, r); }

    inline juce::Path outline (Rect b, int radiusPx, float inset = 0.f)
    {
        const auto f = b.toFloat().reduced (inset);
        const auto x = f.getX(), y = f.getY(), right = f.getRight(), bottom = f.getBottom();
        const float r = juce::jmax (0.f, radiusPx - inset);
        const float a = juce::jmax (0.f, footRadius (radiusPx) - inset);
        constexpr float k = .55228475f;
        juce::Path p;
        p.startNewSubPath (x, y + r);
        p.cubicTo (x, y + r - k*r, x + r - k*r, y, x + r, y);
        p.lineTo (right - r, y);
        p.cubicTo (right - r + k*r, y, right, y + r - k*r, right, y + r);
        p.lineTo (right, bottom - a);
        p.cubicTo (right, bottom - a + k*a, right - a + k*a, bottom, right - a, bottom);
        p.lineTo (x + a, bottom);
        p.cubicTo (x + a - k*a, bottom, x, bottom - a + k*a, x, bottom - a);
        p.closeSubPath();
        return p;
    }

    inline void clipShell (juce::Graphics& g, Rect b)
    {
        const int r = radius (getCurrentSkin(), b);
        if (r < 1 || ! needsUnderlay()) return;
        // A live readout normally touches only the middle. Avoid creating a
        // path or GL stencil unless the damage can reach a corner.
        const auto clip = g.getClipBounds().getIntersection (b);
        if (clip.isEmpty()
            || (clip.getX() >= b.getX() + r && clip.getRight() <= b.getRight() - r)
            || (clip.getY() >= b.getY() + r && clip.getBottom() <= b.getBottom() - footRadius (r)))
            return;
        g.reduceClipRegion (outline (b, r));
    }
}
