#pragma once

#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/MillenniumDolphin.h"

namespace y2k::ui::styleThumbnailDetail
{
    // The device previews use the same 112 x 52 crop. They never change the
    // running skin, palette, signal buffers or animation state.
    inline void millenniumDetail (juce::Graphics& g, juce::Rectangle<int> r, PinkXP::SkinId skin)
    {
        using S = PinkXP::SkinId;
        using RGB = juce::uint32;
        const auto colour = [] (RGB rgb) { return juce::Colour (0xff000000u | rgb); };
        g.addTransform (juce::AffineTransform::scale (r.getWidth() / 112.f, r.getHeight() / 52.f)
                            .translated ((float) r.getX(), (float) r.getY()));
        auto box = [&] (int x, int y, int w, int h, RGB c)
        {
            g.setColour (colour (c));
            g.fillRect (x, y, w, h);
        };
        auto text = [&] (const char* value, int x, int y, int w, int h, RGB c)
        {
            g.setColour (colour (c));
            g.setFont (juce::Font (juce::FontOptions ((float) h, juce::Font::bold)));
            g.drawFittedText (value, x, y, w, h, juce::Justification::centred, 1, .55f);
        };
        constexpr RGB white = 0xffffff, black = 0x101008;
        constexpr int levels[] { 3, 4, 6, 5, 3, 2, 5, 8, 7, 5, 3, 4, 5, 3, 4, 8, 6, 5, 3, 2, 3, 5, 6, 4, 3, 2 };
        if (skin == S::blueberryMD)
        {
            // Injection-moulded shell, recessed screws, HOLD switch and angled cells.
            constexpr RGB shell = 0x623bc8, edge = 0xb89aff, lcd = 0x141b48, lime = 0xd7fc36;
            box (0, 0, 112, 52, shell);
            box (2, 2, 108, 2, edge);
            box (2, 48, 108, 2, edge);
            for (int x : { 4, 100 })
                for (int y : { 5, 39 })
                {
                    box (x, y, 8, 8, 0x301371);
                    box (x + 1, y + 1, 6, 6, edge);
                    g.setColour (colour (lcd));
                    g.drawLine (x + 2.f, y + 6.f, x + 6.f, y + 2.f, 1.5f);
                }
            box (15, 4, 82, 12, 0x301371);
            text ("MD", 17, 4, 23, 12, white);
            text ("HOLD", 48, 5, 29, 10, white);
            box (79, 7, 10, 6, lime);
            box (5, 17, 102, 20, lcd);
            for (int row : { 0, 1 })
                for (int i = 0; i < 19; ++i)
                {
                    const int x = 9 + 5 * i, y = 20 + row * 8, peak = 15 - row * 4;
                    const RGB cell = i > peak ? 0x3b4268 : i == peak ? white : i >= 12 ? lime : 0x57f0ff;
                    box (x + 1, y, 4, 3, cell);
                    box (x, y + 3, 4, 3, cell);
                }
            for (int i = 0; i < 16; ++i) box (17 + i * 5, 40, 3, 5, i > 12 ? 0x57f0ff : edge);
        }
        else if (skin == S::midnightVCD)
        {
            constexpr RGB green = 0x43ff9b, gold = 0xffeb00;
            box (0, 0, 112, 52, 0x0b19ce);
            for (int i = 0; i < 5; ++i) box (6 + i * 2, 4 + i, 2, 10 - 2 * i, green);
            text ("PLAY 02", 18, 3, 42, 12, green);
            text ("VCD", 79, 3, 26, 12, white);
            for (int row : { 0, 1 })
            {
                const auto* title = row ? "KARAOKE" : "Y2K METER";
                const int y = 16 + row * 17, span = row ? 39 : 65;
                text (title, 10, y + 2, 96, 14, black);
                text (title, 8, y, 96, 14, white);
                box (12, y + 14, span, 1, gold);
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (juce::Rectangle<int> (8, y, span + 4, 14));
                text (title, 8, y, 96, 14, gold);
            }
        }
        else if (skin == S::dolphinDeck)
        {
            constexpr RGB cyan = 0x5ef7fe, orange = 0xff751b;
            box (0, 0, 112, 52, 0x050d17);
            text ("EQ", 4, 4, 18, 12, cyan);
            text ("S-A", 84, 4, 22, 12, orange);
            y2k::millennium::drawDolphin (g, { 36, 2, 39, 22 }, colour (cyan), colour (0x388cff));
            for (int i = 0; i < 26; ++i)
            {
                const int x = 4 + i * 4, count = levels[i];
                for (int j = 0; j < 8; ++j)
                    box (x, 46 - j * 3, 3, 2, j >= count ? 0x142842 : j > 4 ? cyan : j > 1 ? 0x2182ff : 0x383dff);
                box (x, 45 - count * 3, 3, 2, orange);
            }
        }
        else if (skin == S::purikura)
        {
            constexpr RGB ink = 0x371233, pink = 0xff3993, aqua = 0x28d9df, lemon = 0xffeb41;
            box (0, 0, 112, 52, 0xff84c0);
            g.setColour (colour (ink));
            g.fillRoundedRectangle (6.f, 4.f, 103.f, 47.f, 7.f);
            g.setColour (colour (white));
            g.fillRoundedRectangle (7.f, 5.f, 99.f, 43.f, 6.f);
            g.setColour (colour (0xfff8e9));
            g.fillRoundedRectangle (9.f, 7.f, 95.f, 39.f, 4.f);
            {
                juce::Graphics::ScopedSaveState tilted (g);
                g.addTransform (juce::AffineTransform::rotation (-.055f, 44.f, 13.f));
                g.setColour (colour (ink));
                g.fillRoundedRectangle (13.f, 7.f, 55.f, 15.f, 7.f);
                g.setColour (colour (lemon));
                g.fillRoundedRectangle (13.f, 7.f, 53.f, 13.f, 6.f);
                text ("LOVE", 14, 7, 48, 13, ink);
            }
            g.setColour (colour (aqua));
            g.drawLine (74.f, 4.f, 99.f, 7.f, 5.f);
            for (int row : { 0, 1 })
            {
                const int end = 11 - 3 * row, y = 24 + 10 * row;
                for (int i = 0; i < 15; ++i)
                {
                    const int x = 11 + i * 6;
                    box (x, y, 5, 8, ink);
                    box (x + 1, y + 1, 3, 6, i >= end ? white : row ? aqua : pink);
                }
                const int x = 13 + end * 6;
                box (x - 2, y - 2, 5, 12, ink);
                box (x - 6, y + 2, 13, 4, ink);
                box (x - 1, y, 3, 8, lemon);
                box (x - 4, y + 3, 9, 2, lemon);
            }
        }
        else if (skin == S::basementRave)
        {
            constexpr RGB acid = 0xe1ff18, red = 0xff5121;
            box (0, 0, 112, 52, acid);
            box (3, 3, 31, 46, black);
            text ("B1", 4, 7, 29, 38, acid);
            box (37, 3, 59, 14, black);
            text ("RAVE ///", 39, 4, 54, 12, acid);
            for (int i = 0; i < 26; ++i)
            {
                const int x = 38 + i * 2, h = 3 * levels[i];
                box (x, 44 - h, i % 4 == 0 ? 2 : 1, h, black);
                box (x, 42 - h, 1, 2, red);
            }
            box (37, 45, 59, 4, black);
            for (int y = 0; y < 52; y += 6) box (99, y, 2, 4, black);
            for (int y = 5; y < 48; y += 7) box (104, y, 5, 3, black);
        }
        else if (skin == S::airPop)
        {
            constexpr RGB soda = 0x9fede6, pool = 0xe2ffff, rim = 0x063947, valve = 0xff418b;
            box (0, 0, 112, 52, soda);
            box (0, 2, 112, 2, white);
            text ("AIR POP", 28, 3, 56, 11, rim);
            g.setColour (colour (pool));
            g.fillRoundedRectangle (2.f, 14.f, 108.f, 36.f, 8.f);
            g.setColour (colour (rim));
            g.drawRoundedRectangle (2.f, 14.f, 108.f, 36.f, 8.f, 1.f);
            for (int i = 0; i < 16; ++i)
            {
                const float x = 8.f + 6.f*i;
                const float h = 2.f + 2.6f * levels[i];
                g.setColour (colour (0x05b9b6));
                g.fillRoundedRectangle (x, 46.f-h, 5.f, h, 2.5f);
                g.setColour (colour (valve));
                g.fillEllipse (x, 40.f-h, 5.f, 5.f);
                g.setColour (colour (white));
                g.fillEllipse (x+1.f, 41.f-h, 2.f, 1.4f);
                g.fillRoundedRectangle (x+1.f, 47.f-h, 3.f, 2.f, 1.f);
            }
            for (int x : { 10, 91 })
            {
                g.setColour (colour (rim));
                g.drawEllipse ((float) x, 5.f, 7.f, 7.f, 1.f);
                box (x+2, 8, 4, 1, rim); box (x+4, 7, 1, 3, rim);
            }
        }
        else if (skin == S::miniDV)
        {
            constexpr RGB lcd = 0x10171b, tape = 0x9edfe3, amber = 0xffb625;
            box (0, 0, 112, 52, 0x5a5c65);
            box (2, 2, 108, 48, lcd);
            for (int x : { 6, 106 })
                for (int y : { 6, 46 })
                {
                    box (x > 50 ? x-8 : x, y, 9, 1, tape);
                    box (x, y > 30 ? y-7 : y, 1, 8, tape);
                }
            text ("SP", 11, 8, 18, 10, tape);
            text ("DV", 41, 6, 30, 12, amber);
            box (84, 10, 13, 6, tape); box (97, 12, 2, 2, tape);
            for (int i = 0; i < 3; ++i) box (86+i*4, 11, 1, 4, lcd);
            for (int i = 0; i < 22; ++i)
                for (int n = 0; n < 5; ++n)
                    box (12 + 4*i, 40-4*n, 3, 3, n*2 >= levels[i] ? 0x2e383b : n == 3 ? amber : tape);
        }
        else if (skin == S::redline)
        {
            constexpr RGB hot = 0xff5024, cream = 0xf5e9cf, peak = 0xffcb42;
            box (0, 0, 112, 52, 0x1c1b20);
            box (0, 0, 112, 11, cream);
            text ("TYPE 02", 30, 0, 52, 11, black);
            for (int x : { 5, 11, 17, 90, 96, 102 })
            {
                g.setColour (colour (hot));
                g.drawLine ((float) x, 10.f, x+4.f, 1.f, 3.f);
            }
            // The surrounding plate can stretch with the tile. Keep both
            // tachometers circular in the wide setup strip and narrow grid.
            const float aspect = 52.f * r.getWidth() / (112.f * r.getHeight());
            const float sx = juce::jmin (1.2f, 1.f / aspect), sy = sx * aspect;
            for (int x : { 30, 82 })
            {
                juce::Graphics::ScopedSaveState dial (g);
                g.addTransform (juce::AffineTransform::scale (sx, sy, (float) x, 32.f));
                const juce::Point<float> centre ((float) x, 32.f);
                g.setColour (colour (peak));
                g.drawEllipse (x-18.f, 14.f, 36.f, 36.f, 1.f);
                for (int i = 0; i <= 14; ++i)
                {
                    const float angle = (i-7) * .34f;
                    g.setColour (colour (i > 11 ? hot : cream));
                    g.drawLine ({ centre.getPointOnCircumference (i%2 ? 13.f : 11.f, angle),
                                  centre.getPointOnCircumference (16.f, angle) }, 1.3f);
                }
                g.setColour (colour (hot));
                g.drawLine ({ centre, centre.getPointOnCircumference (15.f, x < 40 ? 1.5f : .55f) }, 2.f);
                g.fillEllipse (x-3.f, 29.f, 6.f, 6.f);
                text (x < 40 ? "L" : "R", x-7, 36, 14, 10, cream);
            }
        }
        else if (skin == S::flipPhone)
        {
            constexpr RGB screen = 0xd6e989, ink = 0x1e300c, idle = 0xa1b45c;
            box (0, 0, 112, 52, 0x536634);
            box (3, 3, 106, 46, screen);
            for (int i = 0; i < 4; ++i) box (8 + 4 * i, 13 - i * 3, 3, 3 + i * 3, ink);
            text ("23:59", 31, 5, 46, 13, ink);
            box (81, 6, 20, 10, ink);
            box (101, 8, 3, 6, ink);
            box (83, 8, 16, 6, screen);
            for (int x : { 83, 88, 93 }) box (x, 8, 4, 6, ink);
            box (8, 19, 96, 2, ink);
            for (int i = 0; i < 19; ++i)
                for (int y = 0; y < 6; ++y)
                    box (9 + 5 * i, 24 + 3 * y + (y > 2 ? 2 : 0), 4, 2, i < (y > 2 ? 11 : 15) ? ink : idle);
            box (35, 45, 42, 4, ink);
        }
    }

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
        if (PinkXP::isMillenniumSkin (skin))
            styleThumbnailDetail::millenniumDetail (g, rect, skin);
        else
            styleThumbnailDetail::detail (g, rect, styleThumbnailDetail::finishFor (skin, variant));
    }
}
