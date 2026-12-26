#pragma once

#include "source/ui/PinkXPStyle.h"

namespace y2k::ui::styleThumbnailDetail
{
    enum class Finish { pixel, classic, luna, silver, mercury, paper, glass, neon, terminal };
    inline Finish finishFor (PinkXP::SkinId skin, int variant)
    {
        using S = PinkXP::SkinId;
        switch (skin)
        {
            case S::pinkXP: return variant == 1 ? Finish::luna : Finish::classic;
            case S::chrome: return variant == 1 ? Finish::mercury : Finish::silver;
            case S::modern:
            case S::fluent: return Finish::paper;
            case S::glass:  return Finish::glass;
            case S::neon:   return Finish::neon;
            case S::crt:    return Finish::terminal;
            default:        return Finish::pixel;
        }
    }

    // A single module at control size, without changing the running editor's
    // theme. Both pickers use the same crop, including at non-integer UI scales.
    struct Swatch { juce::uint32 body, cap, shade, ink, signal, peak; };
    inline constexpr Swatch samples[] {
        { 0x19151c, 0xec589a, 0x941953, 0x1c0b12, 0xfb72b4, 0x70ffdd },
        { 0xc0c0c0, 0x000080, 0x1877bc, 0xffffff, 0x008282, 0x000080 },
        { 0xece9d8, 0x2189ff, 0x0037b7, 0xffffff, 0x259346, 0xff951d },
        { 0xdce8f2, 0xf8fdff, 0x6083a0, 0x102632, 0x086999, 0x6537bc },
        { 0x131926, 0xe5eeff, 0x141c2f, 0xf1f6ff, 0x91b2ee, 0xc4fa42 },
        { 0xfbfaf6, 0xecece8, 0xe9e9e4, 0x171716, 0x343434, 0xf24718 },
        { 0x22223e, 0x7887b4, 0x292740, 0xffffff, 0xc2b0ff, 0x60f3dc },
        { 0x190d29, 0xff8ed6, 0xae6ce9, 0x180825, 0xf29aff, 0x73f3ff },
        { 0x020b04, 0x44ff13, 0x149400, 0x010c00, 0x4ef928, 0xb2ff5a }
    };

    inline void detail (juce::Graphics& g, juce::Rectangle<int> r, Finish f)
    {
        using C = juce::Colour;
        using R = juce::Rectangle<int>;
        const auto rgb = [] (juce::uint32 v) { return C (0xff000000u | v); };
        const auto& s = samples[static_cast<int> (f)];
        const auto body = rgb (s.body), cap = rgb (s.cap), shade = rgb (s.shade), ink = rgb (s.ink);
        const auto signal = rgb (s.signal), peak = rgb (s.peak);
        const auto white = juce::Colours::white, black = juce::Colours::black;
        const bool glass = f == Finish::glass, liquid = f == Finish::mercury;
        const bool silver = f == Finish::silver, xp = f == Finish::luna;
        const bool neon = f == Finish::neon, crt = f == Finish::terminal;
        const bool paper = f == Finish::paper, classic = f == Finish::classic;
        const auto fill = [&g] (R b, C c) { g.setColour (c); g.fillRect (b); };
        const auto rim = [&g] (R b, C c) { g.setColour (c); g.drawRect (b); };
        const auto facet = [] (R b, int d)
        {
            juce::Path p;
            p.startNewSubPath ((float) b.getX(), (float) b.getY() + d);
            p.lineTo ((float) b.getX() + d, (float) b.getY());
            p.lineTo ((float) b.getRight(), (float) b.getY());
            p.lineTo ((float) b.getRight(), (float) b.getBottom() - d);
            p.lineTo ((float) b.getRight() - d, (float) b.getBottom());
            p.lineTo ((float) b.getX(), (float) b.getBottom());
            p.closeSubPath();
            return p;
        };
        fill (r, body);
        const int h = juce::jmin (r.getWidth() / 3, (r.getHeight() * 3 + 2) / 5);
        auto title = r.removeFromTop (h);
        const int side = juce::jmin (h - 6, title.getWidth() / 5);
        if (side < 6) return;
        const int cy = title.getCentreY();
        if (silver || liquid || glass || xp || neon || classic)
        {
            auto grad = classic ? juce::ColourGradient::horizontal (cap, (float) title.getX(), shade, (float) title.getRight())
                                : juce::ColourGradient::vertical (cap, (float) title.getY(), shade, (float) title.getBottom());
            if (silver || liquid)
            {
                grad.addColour (.11, liquid ? rgb (0x545e7b) : white);
                grad.addColour (.43, liquid ? rgb (0x343c53) : rgb (0xcad7e4));
                grad.addColour (.49, liquid ? rgb (0x4a536b) : white);
                grad.addColour (.51, liquid ? rgb (0x0f1523) : rgb (0x94aabf));
                grad.addColour (.88, liquid ? rgb (0x30384e) : rgb (0xf5fbff));
            }
            if (xp) { grad.addColour (.10, rgb (0x6cacff)); grad.addColour (.2, rgb (0x1263ed)); }
            g.setGradientFill (grad);
            if (glass || xp)
            {
                const auto b = title.toFloat().reduced (0.5f);
                const float radius = (glass ? 0.42f : 0.23f) * h;
                g.fillRoundedRectangle (b, radius);
                g.setColour (white.withAlpha (0.55f));
                g.drawRoundedRectangle (b, radius, 1.f);
            }
            else if (neon) g.fillPath (facet (title, h / 4));
            else g.fillRect (title);
        }
        else fill (title, cap);

        // Same VU caption and actions, with the characteristic relief, keycap
        // silhouette, highlight and type of the corresponding frame.
        const int unit = juce::jmax (1, side / 7);
        int x = title.getX() + h / 4;
        if (paper) fill ({ x - 2, cy - side / 2, side, side }, peak);
        for (int n : { 2, 4, 6, 3 })
        {
            fill ({ x, cy + unit * (3 - n), unit, n * unit }, glass ? peak : ink);
            x += unit + 1;
        }
        if (paper) x = title.getX() + h / 4 + side - 2;
        int right = title.getRight() - (glass || neon ? h / 4 : 4);
        for (int i = 0; i < 2; ++i)
        {
            const R b (right - side, cy - side / 2, side, side);
            const auto bf = b.toFloat().reduced (.6f);
            auto fg = ink;
            if (glass || liquid || xp)
            {
                const auto base = xp ? (i == 0 ? rgb (0xc72908) : rgb (0x1359c2)) : shade;
                auto grad = juce::ColourGradient::vertical (white, bf.getY(), base, bf.getBottom());
                grad.addColour (.18, base.interpolatedWith (white, .43f));
                grad.addColour (.6, base);
                g.setGradientFill (grad);
                const auto radius = xp ? 3.f : bf.getHeight() * .5f;
                g.fillRoundedRectangle (bf, radius);
                g.setColour (white.withAlpha (.85f));
                g.drawRoundedRectangle (bf, radius, 1.f);
            }
            else if (classic || f == Finish::pixel)
            {
                fg = classic ? black : white;
                fill (b, black);
                fill (b.withTrimmedRight (2).withTrimmedBottom (2), classic ? white : rgb (0xffbadb));
                fill (b.reduced (2), classic ? body : rgb (0x332230));
            }
            else if (neon)
            {
                const auto p = facet (b, side / 4);
                g.setColour (body); g.fillPath (p);
                fg = peak;
                g.setColour (fg); g.strokePath (p, juce::PathStrokeType (1.3f));
            }
            else if (silver)
            {
                const auto p = facet (b, 3);
                g.setColour (white.withAlpha (.5f)); g.fillPath (p);
                g.setColour (ink); g.strokePath (p, juce::PathStrokeType (1.f));
            }
            else if (crt) { fill (b, black); fg = cap; }
            else if (i == 1) fill (b, peak);
            const auto a = b.reduced (juce::jmax (2, side / 4));
            g.setColour (fg);
            if (i == 0)
            {
                g.drawLine ((float) a.getX(), (float) a.getY(), (float) a.getRight(), (float) a.getBottom(), 1.8f);
                g.drawLine ((float) a.getRight(), (float) a.getY(), (float) a.getX(), (float) a.getBottom(), 1.8f);
            }
            else
            {
                rim (a, fg);
                fill (a.withHeight (2), fg);
            }
            right = b.getX() - 3;
        }
        x += h / 6;
        if (right - x >= 16)
        {
            g.setColour (ink);
            const auto size = juce::jmin (side * .87f, (right - x) * .70f);
            g.setFont (juce::Font (juce::FontOptions (size, glass ? juce::Font::plain : juce::Font::bold)));
            g.drawText ("VU", x, title.getY(), right - x, h, juce::Justification::centredLeft, false);
        }
        auto tracks = r.reduced (juce::jmax (3, h / 5), juce::jmax (2, r.getHeight() / 6));
        const int height = (tracks.getHeight() - 2) / 2;
        for (int i = 0; i < 2; ++i)
        {
            auto row = tracks.removeFromTop (height);
            tracks.removeFromTop (2);
            if (height <= 0) break;
            const int steps = crt ? 27 : 18;
            const int lit = i == 0 ? 15 : 11;
            const int level = row.getWidth() * lit / 18;
            if (glass || paper || liquid || silver)
            {
                const float radius = glass || liquid ? height * .5f : 0.f;
                g.setColour (signal.withAlpha (.15f)); g.fillRoundedRectangle (row.toFloat(), radius);
                g.setColour (signal); g.fillRoundedRectangle (row.withWidth (level).toFloat(), radius);
                fill ({ row.getX() + level + 3, row.getY(), 3, height }, peak);
                if (liquid || silver) fill (row.withWidth (level).withHeight (1), white.withAlpha (.6f));
            }
            else
                for (int n = 0; n < steps; ++n)
                {
                    auto b = row.withLeft (row.getX() + n * row.getWidth() / steps)
                                .withRight (row.getX() + (n + 1) * row.getWidth() / steps - 1);
                    const int k = n * 18 / steps;
                    fill (b, k >= lit ? signal.withAlpha (.19f) : k >= 12 ? peak : signal);
                }
        }
        if (crt)
            for (int y = title.getY(); y < r.getBottom(); y += 3)
                fill ({ title.getX(), y, title.getWidth(), 1 }, black.withAlpha (.36f));
    }
}

namespace y2k::ui
{
    inline void drawStyleThumbnail (juce::Graphics& g, juce::Rectangle<int> rect,
                                    PinkXP::SkinId skin, int variant)
    {
        if (rect.isEmpty() || ! g.clipRegionIntersects (rect)) return;
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (rect);
        styleThumbnailDetail::detail (g, rect, styleThumbnailDetail::finishFor (skin, variant));
    }
}
