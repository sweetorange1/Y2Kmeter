#include "source/ui/SignalChrome.h"
#include "source/i18n/Localisation.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/SkinCraft.h"
#include <array>
#include <cmath>

namespace PinkXP::SignalChrome
{
    using juce::ColourGradient;
    using juce::Graphics;
    using juce::Path;
    using juce::PathStrokeType;
    using Ink = juce::Colour;
    using Glyph = Liquid::Glyph;

    namespace
    {
        const auto white = juce::Colours::white;
        bool terminal () noexcept
        {
            return getCurrentSkin () == SkinId::crt;
        }
        Ink blend (Ink a, Ink b, float amount)
        {
            return a.interpolatedWith (b, amount);
        }
        void rect (Graphics &g, Rect r, Ink c)
        {
            g.setColour (c);
            g.fillRect (r);
        }

        // Keep title contrast even for opposing user-selected accents.
        Ink tint (Ink c)
        {
            return readableInkOn (c) == readableInkOn (sel) ? c : sel;
        }

        struct Marks
        {
            Graphics &g;
            bool pixel;
            Ink main, sub;
            void paint (ModuleType id)
            {
                auto line = [&] (int a, int b, int c, int d, bool alt = false, float w = 1.38f)
                {
                    g.setColour (alt ? sub : main);
                    if (!pixel)
                    {
                        g.drawLine (a + .5f, b + .5f, c + .5f, d + .5f, w);
                        return;
                    }
                    int n = juce::jmax (std::abs (a - c), std::abs (b - d), 1);
                    for (int i = 0; i <= n; ++i)
                        g.fillRect (a + juce::roundToInt ((c - a) * i / float (n)),
                                    b + juce::roundToInt ((d - b) * i / float (n)), 1, 1);
                };
                auto path = [&] (std::initializer_list<int> xy, bool alt = false)
                {
                    auto p = xy.begin ();
                    int a = *p++, b = *p++;
                    if (pixel)
                    {
                        while (p != xy.end ())
                        {
                            int c = *p++, d = *p++;
                            line (a, b, c, d, alt);
                            a = c;
                            b = d;
                        }
                    }
                    else
                    {
                        Path shape;
                        shape.startNewSubPath (a + .5f, b + .5f);
                        while (p != xy.end ())
                        {
                            a = *p++;
                            b = *p++;
                            shape.lineTo (a + .5f, b + .5f);
                        }
                        g.setColour (alt ? sub : main);
                        g.strokePath (shape, PathStrokeType (1.38f, PathStrokeType::curved, PathStrokeType::rounded));
                    }
                };
                auto box = [&] (int x, int y, int dx, int dy, bool alt = false)
                {
                    g.setColour (alt ? sub : main);
                    g.fillRect (x, y, dx, dy);
                };
                auto circle = [&] (int x, int y, int r, bool alt = false, bool fill = false)
                {
                    g.setColour (alt ? sub : main);
                    if (!pixel)
                    {
                        if (fill)
                            g.fillEllipse (float (x - r), float (y - r), 2.f * r + 1, 2.f * r + 1);
                        else
                            g.drawEllipse (x - r + .5f, y - r + .5f, 2.f * r, 2.f * r, 1.34f);
                    }
                    else
                        for (int a = -r; a <= r; a++)
                            for (int b = -r; b <= r; b++)
                            {
                                float d = std::sqrt (float (a * a + b * b));
                                if (d < r + .42f && (fill || d > r - .68f))
                                    g.fillRect (x + a, y + b, 1, 1);
                            }
                };
                // 13 by 11 logical units. The two skins share a silhouette, not a font.
                switch (id)
                {
                default:
                    if (pixel)
                    {
                        path ({1, 2, 4, 5, 1, 8});
                        path ({2, 2, 5, 5, 2, 8});
                        box (6, 8, 6, 2);
                    }
                    else
                    {
                        box (0, 4, 2, 5);
                        box (3, 1, 2, 9, true);
                        box (6, 3, 2, 5);
                        box (9, 0, 2, 7, true);
                        box (12, 3, 1, 3);
                    }
                    break;
                case ModuleType::loudness:
                    for (int i = 0; i < 4; ++i)
                    {
                        for (int y : {9, 7, 5, 3, 1})
                            if (y >= std::array<int, 4>{5, 1, 3, 7}[i])
                                box (1 + 3 * i, y, 2, 1, y < 4 || i == 1);
                    }
                    break;
                case ModuleType::oscilloscope:
                    if (pixel)
                        path ({0, 5, 1, 5, 3, 1, 4, 1, 8, 9, 9, 9, 11, 5, 12, 5});
                    else
                    {
                        Path p;
                        p.startNewSubPath (.3f, 5.5f);
                        p.cubicTo (3.2f, -9, 8.6f, 20, 12.7f, 5.5f);
                        g.setColour (main);
                        g.strokePath (p, PathStrokeType (1.62f));
                    }
                    break;
                case ModuleType::spectrum:
                {
                    int h[] = {4, 8, 5, 10, 3};
                    for (int i = 0; i < 5; i++)
                        box (i * 3, 10 - h[i], i == 4 ? 1 : 2, h[i], i % 2 == 1);
                    break;
                }
                case ModuleType::phase:
                    circle (6, 5, 4);
                    path ({1, 10, 11, 0}, true);
                    break;
                case ModuleType::dynamics:
                    path ({0, 9, 4, 5, 7, 5, 12, 1});
                    path ({1, 2, 4, 2, 4, 4}, true);
                    path ({8, 6, 8, 9, 11, 9}, true);
                    break;
                case ModuleType::lufsRealtime:
                    for (int i = 0; i < 3; i++)
                    {
                        box (0, 1 + i * 4, i == 0 ? 9 : i == 1 ? 6 : 11, 2);
                        box (i == 0 ? 10 : i == 1 ? 8 : 12, 1 + i * 4, 1, 2, true);
                    }
                    break;
                case ModuleType::truePeak:
                    path ({0, 9, 4, 3, 8, 9, 10, 6, 12, 9});
                    box (2, 0, 5, 1, true);
                    break;
                case ModuleType::oscilloscopeWave:
                    path ({0, 6, 2, 6, 2, 1, 6, 1, 6, 9, 10, 9, 10, 5, 12, 5});
                    break;
                case ModuleType::phaseCorrelation:
                    circle (4, 5, 4);
                    circle (8, 5, 4, true);
                    break;
                case ModuleType::phaseBalance:
                    box (0, 4, 13, 1);
                    box (0, 2, 1, 5);
                    box (12, 2, 1, 5);
                    box (5, 1, 3, 7, true);
                    box (4, 9, 5, 1);
                    break;
                case ModuleType::dynamicsMeters:
                    box (0, 1, 3, 9);
                    box (5, 3, 3, 7, true);
                    box (10, 6, 3, 4);
                    box (5, 0, 3, 1);
                    box (10, 3, 3, 1, true);
                    break;
                case ModuleType::dynamicsDr:
                    box (1, 0, 11, 1);
                    box (1, 10, 11, 1);
                    path ({4, 4, 6, 2, 8, 4}, true);
                    path ({4, 6, 6, 8, 8, 6}, true);
                    box (6, 2, 1, 6, true);
                    break;
                case ModuleType::dynamicsCrest:
                    path ({0, 8, 3, 8, 5, 1, 8, 9, 10, 5, 12, 7});
                    box (0, 4, 2, 1, true);
                    box (9, 1, 4, 1, true);
                    break;
                case ModuleType::waveform:
                {
                    int h[] = {1, 3, 2, 5, 1, 3, 1};
                    for (int i = 0; i < 7; i++)
                        box (i * 2, 5 - h[i], 1, h[i] * 2 + 1, i % 2 == 1);
                    break;
                }
                case ModuleType::vuMeter:
                    path ({0, 6, 1, 4, 3, 2, 5, 1, 7, 1, 9, 2, 11, 4, 12, 6});
                    box (5, 8, 3, 2);
                    path ({6, 8, 10, 1}, true);
                    break;
                case ModuleType::spectrogram:
                    box (0, 0, 6, 2);
                    box (8, 0, 5, 2, true);
                    box (2, 3, 7, 2, true);
                    box (0, 6, 4, 2, true);
                    box (6, 6, 7, 2);
                    box (0, 9, 9, 2);
                    box (11, 9, 2, 2, true);
                    break;
                case ModuleType::spectrogram3d:
                    path ({0, 4, 6, 0, 12, 4, 6, 7, 0, 4});
                    path ({0, 7, 6, 10, 12, 7}, true);
                    break;
                case ModuleType::stereoField:
                    path ({0, 9, 1, 5, 3, 3, 6, 2, 9, 3, 11, 5, 12, 9, 0, 9});
                    path ({3, 5, 6, 9, 9, 5}, true);
                    box (6, 0, 1, 2);
                    break;
                case ModuleType::stereoMap:
                    for (int i = 0; i < 5; i++)
                    {
                        box (6, 2 * i, 1, 1);
                        box (6 - std::array<int, 5>{2, 5, 3, 6, 4}[i], 2 * i + 1, 2, 1);
                        box (5 + std::array<int, 5>{4, 2, 5, 7, 3}[i], 2 * i + 1, 2, 1, true);
                    }
                    break;
                case ModuleType::virtuPet:
                    path ({1, 7, 1, 1, 4, 4, 8, 4, 11, 1, 11, 7, 9, 9, 3, 9, 1, 7});
                    box (4, 5, 1, 2, true);
                    box (8, 5, 1, 2, true);
                    break;
                case ModuleType::milkdrop:
                    path ({6, 0, 10, 5, 10, 8, 8, 10, 4, 10, 2, 8, 2, 5, 6, 0});
                    path ({4, 6, 4, 7, 6, 8}, true);
                    break;
                case ModuleType::tempoKey:
                    path ({2, 10, 5, 0, 7, 0, 10, 10, 2, 10});
                    path ({6, 7, 11, 2}, true);
                    box (8, 3, 2, 2, true);
                    break;
                case ModuleType::recorder:
                    circle (6, 5, 5);
                    circle (6, 5, 2, true, true);
                    break;
                case ModuleType::systemMonitor:
                    path ({0, 8, 0, 1, 12, 1, 12, 8, 0, 8});
                    path ({2, 5, 4, 5, 5, 3, 7, 6, 8, 4, 10, 4}, true);
                    box (4, 10, 5, 1);
                    break;
                case ModuleType::utility:
                    box (1, 0, 4, 4);
                    box (7, 0, 5, 4, true);
                    box (1, 6, 4, 5, true);
                    box (7, 6, 5, 5);
                    break;
                case ModuleType::wovenScope:
                    path ({0, 5, 3, 1, 9, 9, 12, 5});
                    path ({0, 5, 3, 9, 9, 1, 12, 5}, true);
                    break;
                case ModuleType::harmonicRoll:
                    path ({3, 8, 3, 2, 10, 0, 10, 6});
                    circle (1, 8, 1, true, true);
                    circle (8, 6, 1, true, true);
                    line (3, 4, 10, 2);
                    break;
                case ModuleType::visualStage:
                    circle (6, 5, 5);
                    circle (6, 5, 2, true);
                    path ({6, 5, 11, 0}, true);
                    break;
                case ModuleType::liquidChrome:
                    circle (5, 6, 4);
                    circle (10, 2, 2, true);
                    line (3, 5, 4, 4, true);
                    break;
                case ModuleType::stereoSpeakers:
                    for (int x : { 0, 7 })
                    {
                        path ({ x, 0, x + 5, 0, x + 5, 10, x, 10, x, 0 });
                        circle (x + 2, 7, 1, true);
                        line (x + 2, 2, x + 3, 2);
                    }
                    break;
                case ModuleType::winampPlayer:
                    path ({7, 0, 1, 6, 6, 6, 4, 10, 11, 4, 6, 4, 7, 0});
                    break;
                case ModuleType::trackCard:
                    path ({0, 9, 0, 1, 12, 1, 12, 9, 0, 9});
                    box (2, 3, 3, 5, true);
                    box (7, 3, 4, 1);
                    box (7, 6, 3, 1);
                    break;
                }
            }
        };

        void keyGlyph (Graphics &g, Glyph glyph, Ink colour, bool active)
        {
            g.setColour (colour);
            auto bar = [&] (int x, int y, int w, int h) { g.fillRect (x, y, w, h); };
            auto line = [&] (int x, int y, int u, int v)
            {
                if (!terminal ())
                    g.drawLine (x + .5f, y + .5f, u + .5f, v + .5f, 1.38f);
                else
                {
                    const int n = juce::jmax (1, std::abs (u - x), std::abs (v - y));
                    for (int i = 0; i <= n; ++i)
                        bar (x + (u - x) * i / n, y + (v - y) * i / n, 1, 1);
                }
            };
            switch (glyph)
            {
            case Glyph::settings:
                for (int i = -1; i <= 1; ++i)
                {
                    bar (-4, 3 * i, 9, 1);
                    bar (i == 0 ? 1 : -3, 3 * i - 1, 2, 3);
                }
                break;
            case Glyph::popOut:
                bar (-4, -3, 1, 8);
                bar (-4, 4, 8, 1);
                bar (-4, -3, 4, 1);
                bar (3, 1, 1, 4);
                bar (0, -4, 5, 1);
                bar (4, -4, 1, 5);
                line (-1, 1, 4, -4);
                break;
            case Glyph::close:
                line (-3, -3, 3, 3);
                line (-3, 3, 3, -3);
                break;
            case Glyph::minimise:
                bar (-4, 2, 9, terminal () ? 2 : 1);
                break;
            case Glyph::dock:
                bar (-4, -2, 9, 1);
                bar (-4, 2, 9, 1);
                break;
            case Glyph::pin:
                bar (-3, -5, 7, 1);
                bar (-2, -4, 1, 4);
                bar (2, -4, 1, 4);
                bar (-3, 0, 1, 1);
                bar (3, 0, 1, 1);
                bar (-4, 1, 9, 1);
                bar (0, 2, 1, 4);
                if (active)
                {
                    bar (-2, -4, 5, 5);
                    bar (-3, 0, 7, 1);
                }
                break;
            case Glyph::next:
            case Glyph::previous:
            {
                const int dx = glyph == Glyph::previous ? -2 : 2;
                line (-dx, -4, dx, 0);
                line (dx, 0, -dx, 4);
                break;
            }
            }
        }
    } // namespace

    Ink titleInk ()
    {
        return readableInkOn (sel);
    }

    void drawBand (Graphics &g, Rect r, bool main)
    {
        if (r.isEmpty ())
            return;
        const bool crt = terminal ();
        const auto ink = titleInk (), key = sel, graph = tint (chartAnchor), second = tint (accent2);
        if (crt)
        {
            auto p = key.interpolatedWith (ink, main ? .02f : .115f);
            rect (g, r, p);
            for (int y = r.getY () + 1; y < r.getBottom (); y += 2)
                rect (g, {r.getX (), y, r.getWidth (), 1}, ink.withAlpha (.095f));
            rect (g, r.withHeight (1), blend (p, white, .29f));
            rect (g, r.withTop (r.getBottom () - 1), blend (p, ink, .49f));
        }
        else
        {
            float x = float (r.getX ()), y = float (r.getY ()), w = float (r.getWidth ()), h = float (r.getHeight ());
            const Ink violet = blend (graph, key, .57f);
            ColourGradient bg (blend (key, white, .13f), x, y, blend (key, graph, main ? .57f : .41f), x + w, y, false);
            bg.addColour (.32, key);
            bg.addColour (.69, violet);
            g.setGradientFill (bg);
            g.fillRect (r);
            ColourGradient glass (white.withAlpha (.23f), x, y, second.withAlpha (.37f), x, y + h, false);
            glass.addColour (.34, white.withAlpha (.01f));
            glass.addColour (.55, white.withAlpha (.015f));
            glass.addColour (.84, second.withAlpha (.27f));
            g.setGradientFill (glass);
            g.fillRect (r);
            rect (g, r.withHeight (1), blend (key, white, .64f));
            rect (g, r.withTop (r.getBottom () - 3), white.withAlpha (.20f));
            g.setGradientFill (
                ColourGradient (blend (key, white, .68f), x, y, blend (second, white, .4f), x + w, y, false));
            g.fillRect (r.withTop (r.getBottom () - 2));
            rect (g, r.withTop (r.getBottom () - 1), white.withAlpha (.38f));
        }
    }

    void drawMark (Graphics &g, Rect slot, ModuleType type)
    {
        if (slot.getWidth () < 9 || slot.getHeight () < 8)
            return;
        Graphics::ScopedSaveState save (g);
        if (!g.reduceClipRegion (slot))
            return;
        const bool crt = terminal ();
        const float scale = juce::jmin (slot.getWidth () / 19.f, slot.getHeight () / 16.f);
        const auto r = slot.withSizeKeepingCentre (juce::roundToInt (19.f * scale), juce::roundToInt (16.f * scale));
        const auto base = crt ? titleInk () : blend (face, content, .52f);
        if (crt)
            rect (g, r, base);
        else
        {
            g.setColour (base);
            g.fillRoundedRectangle (r.toFloat (), 3.f * scale);
            g.setColour (chartAnchor.withAlpha (.42f));
            g.drawRoundedRectangle (r.toFloat ().reduced (.5f), 3.f * scale, 1.f);
        }
        const auto a = Craft::readableAccentOn (crt ? sel : accent2, base, 3.6f);
        if (!followsThemeIcon ())
        {
            drawSelectedTitleIcon (g, r, a);
            return;
        }
        const auto b = crt ? a : Craft::readableAccentOn (sel, base, 3.6f);
        g.addTransform (
            juce::AffineTransform::scale (scale).translated (r.getX () + 3.f * scale, r.getY () + 2.f * scale));
        Marks{g, crt, a, b}.paint (type);
    }

    void drawAction (Graphics &g, Button button)
    {
        const auto r = button.bounds;
        Graphics::ScopedSaveState save (g);
        if (r.isEmpty () || !g.reduceClipRegion (r))
            return;
        const bool crt = terminal ();
        const auto core = crt ? sel : accent2;
        const auto well = blend (face, content, .55f);
        const auto edge = Craft::readableAccentOn (core, well, 3.4f);
        const auto base = button.active ? edge : blend (well, core, button.hovered ? .14f : .0f);
        const auto fill = button.down ? blend (base, readableInkOn (base), .21f) : base;
        const auto glyphInk = button.hovered && !button.active ? Craft::readableAccentOn (edge, fill, 4.5f)
                              : button.active
                                  ? readableInkOn (fill)
                                  : Craft::readableAccentOn (crt ? blend (sel, white, .32f) : ink, fill, 4.5f);
        const auto rim = button.hovered && !button.active ? edge : titleInk ();
        if (crt)
        {
            rect (g, r, titleInk ());
            rect (g, r.reduced (1), fill);
            if (button.hovered)
            {
                g.setColour (rim);
                g.drawRect (r.reduced (1));
            }
        }
        else
        {
            const auto rad = 2.6f * uiScale ();
            g.setColour (fill);
            g.fillRoundedRectangle (r.toFloat (), rad);
            g.setColour (rim);
            g.drawRoundedRectangle (r.toFloat ().reduced (.5f), rad, button.hovered ? 1.7f : 1.f);
        }
        const auto scale = juce::jmin (uiScale (), juce::jmin (r.getWidth (), r.getHeight ()) / 14.f);
        g.addTransform (
            juce::AffineTransform::scale (scale).translated ((float)r.getCentreX (), (float)r.getCentreY ()));
        keyGlyph (g, button.glyph, glyphInk, button.active);
    }

    static void label (Graphics &g, Rect r, const juce::String &text, float height)
    {
        if (r.isEmpty () || text.isEmpty ())
            return;
        Graphics::ScopedSaveState save (g);
        if (!g.reduceClipRegion (r))
            return;
        const auto name = y2k::tr (text);
        const auto font = captionFont (name, height);
        g.setColour (titleInk ());
        SymbolGlyphs::drawText (g, name, r, juce::Justification::centredLeft, font);
    }

    void drawTitle (Graphics &g, Rect r, const juce::String &text, float height, const ModuleType* module)
    {
        drawBand (g, r, true);
        auto area = r.reduced (ui (4), 0);
        if (area.getWidth () > ui (56))
        {
            drawMark (g, area.removeFromLeft (ui (19)), module != nullptr ? *module : static_cast<ModuleType> (0));
            area.removeFromLeft (ui (5));
        }
        label (g, area.withTrimmedRight (ui (26)), text, height);
    }

    void drawPanel (Graphics &g, Rect bounds, Rect title, Rect plot, ModuleType type, const juce::String &name,
                    Button settings, Button dock, Button close, bool dragging)
    {
        Graphics::ScopedSaveState save (g);
        g.excludeClipRegion (plot);
        if (g.isClipEmpty ())
            return;
        drawRaised (g, bounds, face);
        rect (g, title.withY (title.getBottom ()).withHeight (1), titleBarDividerColour ());
        if (!g.clipRegionIntersects (title))
            return;
        drawBand (g, title);
        auto area = title.reduced (ui (4), 0);
        const auto keys = settings.bounds.getUnion (dock.bounds).getUnion (close.bounds);
        if (!keys.isEmpty ())
            area.setRight (juce::jmax (area.getX (), keys.getX () - ui (3)));
        if (area.getWidth () >= ui (52))
        {
            drawMark (g, area.removeFromLeft (ui (19)), type);
            area.removeFromLeft (ui (5));
        }
        if (terminal () && area.getWidth () >= ui (148))
        {
            const auto dots = area.removeFromRight (ui (18));
            g.setColour (titleInk ().withAlpha (dragging ? .93f : .53f));
            for (int j = 0; j < 4; ++j)
                for (int i = -1; i <= 1; ++i)
                    g.fillRect (dots.getX () + ui (3 + 3 * j), dots.getCentreY () + i * ui (3), ui (1), ui (1));
        }
        label (g, area, name, 11.f);
        for (auto b : {settings, dock, close})
            SignalChrome::drawAction (g, b);
    }
} // namespace PinkXP::SignalChrome
