#include "source/ui/PixelDesktop.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/i18n/Localisation.h"
#include <array>

namespace PinkXP::Desktop
{
    namespace
    {
        using juce::Colour;
        using juce::ColourGradient;
        using juce::Graphics;
        using juce::jmin;
        using juce::jmax;

        const Colour white { 0xffffffff }, black { 0xff0b0b10 }, paper { 0xffd4d0c8 };
        const Colour aqua { 0xff39f6fa }, lime { 0xff55ff69 }, lemon { 0xffffef54 }, rose { 0xffff7ba4 };
        const Colour screen { 0xff09102d };

        struct Swatches
        {
            Colour left, middle, right;   // Horizontal caption, 98/2000
            Colour edge, rim, crest, top, centre, base, low; // Vertical caption, Luna
        };

        Swatches colours()
        {
            const auto id = getCurrentThemeId();
            if (id == ThemeId::winXP || usesDesktopPair())
                return { Colour (0xff000080), Colour (0xff135294), Colour (0xff94c8f0),
                         Colour (0xff003cae), Colour (0xff3986f9), Colour (0xff74c0ff), Colour (0xff428ffd),
                         Colour (0xff1665eb), Colour (0xff0755df), Colour (0xff125cec) };
            if (id == ThemeId::bubblegum)
                return { Colour (0xff3d1b70), Colour (0xff803778), Colour (0xffeda2bc),
                         Colour (0xff942464), Colour (0xfffa74b6), Colour (0xffffb6df), Colour (0xffff8dcc),
                         Colour (0xffe44297), Colour (0xffd52a81), Colour (0xffe53588) };

            // Secondary palettes keep their own hue. Bound luminance separately
            // from saturation so that yellow, green and monochrome keep white type.
            const auto tone = [] (float brightness, float saturation)
            {
                const auto c = Colour::fromHSV (chartAnchor.getHue(), chartAnchor.getSaturation() * saturation,
                                                brightness, 1.f);
                const float maxLuma = brightness * .63f;
                return c.getPerceivedBrightness() > maxLuma
                     ? c.withBrightness (brightness * maxLuma / c.getPerceivedBrightness()) : c;
            };
            return { tone (.46f, 1.f), tone (.61f, .86f), chartAnchor.interpolatedWith (white, .53f),
                     tone (.55f, 1.f), chartAnchor.interpolatedWith (white, .24f),
                     chartAnchor.interpolatedWith (white, .55f), chartAnchor.interpolatedWith (white, .28f),
                     tone (.85f, .96f), tone (.72f, 1.f), tone (.8f, .95f) };
        }

        void fill (Graphics& g, Rect r, Colour c)
        {
            if (r.isEmpty()) return;
            g.setColour (c);
            g.fillRect (r);
        }

        void bevel (Graphics& g, Rect r, Colour light, Colour shadow)
        {
            if (r.isEmpty()) return;
            fill (g, r.withHeight (1), light);
            fill (g, r.withWidth (1), light);
            fill (g, r.removeFromBottom (1), shadow);
            fill (g, r.removeFromRight (1), shadow);
        }

        void key (Graphics& g, Rect r, Colour faceColour, bool down = false)
        {
            fill (g, r, faceColour);
            const bool pale = faceColour.getPerceivedBrightness() >= .5f;
            const auto top = faceColour.interpolatedWith (white, pale ? .93f : .37f);
            const auto base = faceColour.interpolatedWith (black, pale ? .74f : .85f);
            const auto mid = faceColour.interpolatedWith (black, .38f);
            bevel (g, r, down ? mid : top, down ? top : base);
            bevel (g, r.reduced (1), down ? base : faceColour, down ? faceColour : mid);
        }

        // Pixel stair steps keep the 1 px rim sharp without an anti-aliased path.
        void step (Graphics& g, Rect r, Colour c, int cap = 2)
        {
            fill (g, r.reduced (cap, 0), c);
            fill (g, r.reduced (1), c);
            fill (g, r.reduced (0, cap), c);
        }

        ColourGradient vertical (Rect r, Colour top, Colour bottom)
        {
            return { top, 0.f, (float) r.getY(), bottom, 0.f, (float) r.getBottom(), false };
        }

        void ramp (Graphics& g, Rect r, const ColourGradient& gradient)
        {
            if (r.isEmpty()) return;
            g.setGradientFill (gradient);
            g.fillRect (r);
        }

        void caption (Graphics& g, Rect r, const Swatches& p, bool xp)
        {
            if (r.isEmpty()) return;
            if (! xp)
            {
                ColourGradient grad (p.left, (float) r.getX(), 0.f, p.right, (float) r.getRight(), 0.f, false);
                grad.addColour (.54, p.middle);
                ramp (g, r, grad);
                return;
            }
            step (g, r, p.edge, 4);
            const auto inner = r.reduced (2, 0).withTrimmedTop (1);
            if (inner.isEmpty()) return;
            auto grad = vertical (inner, p.crest, p.edge);
            grad.addColour (.09, p.top);
            grad.addColour (.24, p.centre);
            grad.addColour (.66, p.base);
            grad.addColour (.85, p.low);
            ramp (g, inner, grad);
            fill (g, r.withTrimmedTop (4).withTrimmedLeft (1).withWidth (1), p.rim);
            fill (g, r.reduced (5, 0).withTrimmedTop (2).withHeight (1), white.withAlpha (.29f));
        }

        // Snap both edges of each run to integer coordinates at the current UI density.
        struct Sprite
        {
            Graphics& g;
            Rect bounds;
            int size;
            void operator() (int x, int y, int w, int h, Colour c) const
            {
                const auto sx = [this] (int n) { return (n * bounds.getWidth() + size / 2) / size; };
                const auto sy = [this] (int n) { return (n * bounds.getHeight() + size / 2) / size; };
                fill (g, { bounds.getX() + sx (x), bounds.getY() + sy (y),
                          jmax (1, sx (x + w) - sx (x)), jmax (1, sy (y + h) - sy (y)) }, c);
            }
        };

        void stamp (Graphics& g, Rect r, Glyph glyph, Colour colour)
        {
            using Bits = std::array<unsigned char, 8>;
            Bits rows {};
            switch (glyph)
            {
                case Glyph::close:    rows = { 0xc3, 0xe7, 0x7e, 0x3c, 0x3c, 0x7e, 0xe7, 0xc3 }; break;
                case Glyph::pin:      rows = { 0x7e, 0x3c, 0x3c, 0x3c, 0x7e, 0x18, 0x18, 0x10 }; break;
                case Glyph::settings: rows = { 0x18, 0x5a, 0x7e, 0xe7, 0xe7, 0x7e, 0x5a, 0x18 }; break;
                case Glyph::previous: rows = { 0x08, 0x18, 0x38, 0x7e, 0x7e, 0x38, 0x18, 0x08 }; break;
                case Glyph::next:     rows = { 0x10, 0x18, 0x1c, 0x7e, 0x7e, 0x1c, 0x18, 0x10 }; break;
                case Glyph::dock:     rows = { 0, 0, 0xff, 0xff, 0, 0xff, 0xff, 0 }; break;
                case Glyph::popOut:
                case Glyph::minimise: rows = { 0, 0, 0, 0, 0, 0, 0xfe, 0xfe }; break;
            }
            const Sprite dot { g, r, 8 };
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                {
                    const int bits = rows[(size_t) y];
                    if ((bits & (0x80 >> x)) == 0) continue;
                    const int begin = x;
                    while (x < 7 && (bits & (0x40 >> x)) != 0) ++x;
                    dot (begin, y, x - begin + 1, 1, colour);
                }
        }

        // Luna's white keyline and window glyphs use whole device pixels. Only
        // the curved corners, gear and diagonals need fractional coverage.
        void lunaGlyph (Graphics& g, Rect r, Button b, Colour ink)
        {
            const int side = r.getWidth();
            const auto px = [side] (float n) { return jmax (1, juce::roundToInt (n * side / 16.f)); };
            const float unit = (float) side / 16.f;
            g.setColour (ink);
            if (b.glyph == Glyph::settings)
            {
                static const auto gear = []
                {
                    juce::Path path;
                    path.setUsingNonZeroWinding (false);
                    for (int tooth = 0; tooth < 8; ++tooth)
                    {
                        const float angle = tooth * juce::MathConstants<float>::pi / 4.f;
                        const auto at = [angle] (float x, float y)
                        {
                            return juce::Point<float> (x, y).transformedBy (juce::AffineTransform::rotation (angle));
                        };
                        if (tooth == 0) path.startNewSubPath (at (-1.1f, -3.8f));
                        else            path.lineTo (at (-1.1f, -3.8f));
                        path.lineTo (at (-.88f, -5.3f));
                        path.lineTo (at ( .88f, -5.3f));
                        path.lineTo (at (1.1f, -3.8f));
                    }
                    path.closeSubPath();
                    path.addEllipse (-1.9f, -1.9f, 3.8f, 3.8f);
                    return path;
                }();
                const auto centre = r.toFloat().getCentre();
                g.fillPath (gear, juce::AffineTransform::scale (unit).translated (centre));
            }
            else if (b.glyph == Glyph::close)
            {
                const auto box = r.toFloat().reduced (3.65f * unit);
                const float weight = 2.05f * unit;
                g.drawLine ({ box.getTopLeft(), box.getBottomRight() }, weight);
                g.drawLine ({ box.getBottomLeft(), box.getTopRight() }, weight);
            }
            else if (b.glyph == Glyph::popOut || b.glyph == Glyph::dock)
            {
                const auto window = [&] (Rect frame)
                {
                    g.drawRect (frame, px (1));
                    g.fillRect (frame.withHeight (px (2)));
                };
                if (b.glyph == Glyph::popOut)
                    window (r.withSizeKeepingCentre (px (10), px (8)));
                else
                {
                    auto pair = r.withSizeKeepingCentre (px (10), px (10));
                    auto front = pair.withTrimmedTop (px (3)).withTrimmedRight (px (3));
                    window (front);
                    g.excludeClipRegion (front);
                    window (pair.withTrimmedLeft (px (3)).withTrimmedBottom (px (3)));
                }
            }
            else if (b.glyph == Glyph::minimise)
                g.fillRect (r.withSizeKeepingCentre (px (8), px (2)).translated (0, px (3)));
            else
                Liquid::drawGlyph (g, { r, b.glyph, b.hovered, false, b.active }, ink);
        }

        void lunaAction (Graphics& g, Rect bounds, Button b, const Swatches& p)
        {
            Graphics::ScopedSaveState state (g);
            const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
            if (scale <= 0.f) return;
            const int side = juce::roundToInt (bounds.getWidth() * scale);
            if (side < 5) return;
            const Rect r (juce::roundToInt (bounds.getX() * scale), juce::roundToInt (bounds.getY() * scale),
                          side, side);
            g.addTransform (juce::AffineTransform::scale (1.f / scale));

            const bool red = b.glyph == Glyph::close;
            const bool inset = b.down || b.active;
            const auto light = red ? Colour (0xffffa788) : p.crest.interpolatedWith (white, .21f);
            const auto base = red ? Colour (0xffed411a) : p.centre;
            const auto shade = red ? Colour (0xffb52406) : p.edge;
            const auto faceColour = b.down ? base.interpolatedWith (shade, .8f)
                                  : b.active ? base.interpolatedWith (shade, b.hovered ? .14f : .55f)
                                  : b.hovered ? base.interpolatedWith (light, .47f) : base;
            const auto rim = jmax (1, juce::roundToInt (scale * .88f));
            const auto radius = .205f * side;
            g.setColour (b.active ? lemon : white);
            g.fillRoundedRectangle (r.toFloat(), radius);

            const auto bevelBox = r.reduced (rim);
            auto border = vertical (bevelBox, inset ? shade : light, inset ? light : shade);
            border.addColour (.48, inset ? shade : faceColour);
            g.setGradientFill (border);
            g.fillRoundedRectangle (bevelBox.toFloat(), jmax (0.f, radius - rim));

            const auto inner = bevelBox.reduced (rim);
            if (! inner.isEmpty())
            {
                const auto f = inner.toFloat();
                ColourGradient sheen (inset ? shade : light.interpolatedWith (white, b.hovered ? .6f : .28f),
                                      f.getX(), f.getY(), inset ? base : faceColour, f.getRight(), f.getBottom(), true);
                sheen.addColour (.69, faceColour);
                g.setGradientFill (sheen);
                g.fillRoundedRectangle (f, jmax (0.f, radius - 2 * rim));
            }
            lunaGlyph (g, r, b, b.active ? lemon : white);
        }

        void action (Graphics& g, Button b, const Swatches& p, bool xp)
        {
            if (b.bounds.isEmpty() || ! g.clipRegionIntersects (b.bounds)) return;
            const bool red = b.glyph == Glyph::close;
            const bool browse = b.glyph == Glyph::previous || b.glyph == Glyph::next;
            const int side = jmin (b.bounds.getWidth(), b.bounds.getHeight(), ui (browse ? 27 : xp ? 20 : 16));
            if (side < 6) return;

            const auto r = b.bounds.withSizeKeepingCentre (side, xp ? side : side - 1);
            if (xp)
            {
                lunaAction (g, r, b, p);
                return;
            }

            const int sz = jmin (side - 4, ui (browse ? 16 : 8));
            const auto symbol = r.withSizeKeepingCentre (sz, sz).translated (b.down ? 1 : 0, b.down ? 1 : 0);
            const auto lit = b.active ? sel : btnFace;
            const auto base = b.hovered ? lit.interpolatedWith (red ? Colour (0xffff9075) : white, .21f) : lit;
            key (g, r, base, b.active || b.down);
            if (b.active)
                for (int y = 2; y < r.getHeight() - 2; ++y)
                    for (int x = 2 + (y & 1); x < side - 2; x += 2)
                        fill (g, { r.getX() + x, r.getY() + y, 1, 1 }, p.left.withAlpha (.22f));
            stamp (g, symbol, b.glyph, readableInkOn (base));
        }

        void icon (Graphics& g, Rect r, ModuleType type)
        {
            if (r.isEmpty()) return;
            const Sprite px { g, r, 16 };
            if (type == ModuleType::vuMeter)
            {
                px (0, 2, 16, 13, black);
                px (0, 2, 15, 12, paper);
                px (2, 4, 11, 8, Colour (0xffffffe0));
                for (int x : { 2, 3, 5, 8, 11, 12 })
                    px (x, x == 2 || x == 12 ? 8 : x == 3 || x == 11 ? 6 : 5, 1, 2, x > 9 ? Colour (0xffe42a27) : black);
                for (int n = 0; n < 6; ++n) px (7 + n / 2, 11 - n, 1, 1, Colour (0xffcb0011));
                px (6, 10, 3, 2, black);
                return;
            }
            if (type == ModuleType::stereoField)
            {
                for (int dx : { 0, 6 })
                {
                    const auto c = dx == 0 ? aqua : rose;
                    for (int offset : { 1, 0 })
                    {
                        const auto colour = offset == 0 ? c : screen;
                        for (int y : { 3, 11 }) px (dx + 3, y + offset, 4, 2, colour);
                        for (int x : { 0, 8 }) px (dx + x, 6 + offset, 2, 4, colour);
                        for (int x : { 1, 7 })
                            for (int y : { 4, 10 })
                                px (dx + x, y + offset, 2, 2, colour);
                    }
                }
                return;
            }
            px (0, 1, 16, 14, black);
            px (0, 1, 15, 13, white);
            px (1, 2, 14, 12, screen);

            // Keep the desktop CRT and its original bespoke traces. For the
            // other displays, fit the shared 9px symbol inside the phosphor
            // area and clip off the extra caption rim used by Luna.
            const auto display = [&] (Colour ink)
            {
                const int side = jmin (r.getWidth(), r.getHeight());
                const int size = jmin (side, juce::jlimit (12, 15, (side * 9 + 8) / 16 + 3));
                const auto slot = r.withSizeKeepingCentre (size, size);
                juce::Graphics::ScopedSaveState saved (g);
                if (g.reduceClipRegion (slot.reduced (1)))
                    Millennium::drawModuleMark (g, slot, type, ink, screen);
            };

            switch (type)
            {
                case ModuleType::loudness:         return display (lime);
                case ModuleType::phase:            return display (aqua);
                case ModuleType::dynamics:         return display (lemon);
                case ModuleType::spectrogram3d:    return display (aqua);
                case ModuleType::stereoMap:        return display (rose);
                case ModuleType::virtuPet:         return display (lemon);
                case ModuleType::milkdrop:         return display (aqua);
                case ModuleType::systemMonitor:    return display (lime);
                case ModuleType::utility:          return display (white);
                case ModuleType::wovenScope:       return display (lime);
                case ModuleType::harmonicRoll:     return display (white);
                case ModuleType::visualStage:      return display (rose);
                case ModuleType::winampPlayer:     return display (Colour (0xffffac20));
                case ModuleType::trackCard:        return display (aqua);
                case ModuleType::liquidChrome:     return display (white);
                case ModuleType::stereoSpeakers:   return display (lemon);

                case ModuleType::spectrogram:
                {
                    const Colour lines[] { aqua, lemon, rose, lime, aqua };
                    constexpr int offsets[] { 2, 0, 4, 1, 3 }, widths[] { 4, 10, 5, 3, 7 };
                    for (int i = 0; i < 5; ++i)
                    {
                        px (2, 3 + i * 2, 12, 1, Colour (0xff2d3686));
                        px (2 + offsets[i], 3 + i * 2, widths[i], 1, lines[i]);
                    }
                    break;
                }
                case ModuleType::waveform:
                case ModuleType::oscilloscope:
                {
                    constexpr int wave[] { 1, 3, 6, 2, 8, 4, 2, 9, 5, 3, 5, 1 };
                    constexpr int sinus[] { 1, 4, 7, 9, 8, 5, 3, 1, 0, 1, 4, 6 };
                    const bool history = type == ModuleType::waveform;
                    px (2, 8, 12, 1, Colour (0xff5a6684));
                    for (int i = 0; i < 12; ++i)
                        px (i + 2, history ? 8 - wave[i] / 2 : 12 - sinus[i], 1,
                            history ? wave[i] : 2, history ? aqua : lime);
                    break;
                }
                case ModuleType::recorder:
                    px (4, 6, 8, 4, Colour (0xffff4949));
                    px (6, 4, 4, 8, Colour (0xffff4949));
                    px (6, 5, 2, 1, white);
                    break;
                case ModuleType::tempoKey:
                    px (6, 4, 6, 2, aqua);
                    px (6, 4, 2, 7, aqua);
                    px (3, 9, 4, 3, aqua);
                    break;
                case ModuleType::spectrum:
                {
                    constexpr int heights[] { 4, 8, 5, 10 };
                    for (int i = 0; i < 4; ++i)
                        for (int j = 0; j < heights[i]; j += 2)
                            px (2 + i * 3, 12 - j, 2, 1, j > 7 ? rose : j > 4 ? lemon : lime);
                    break;
                }
                default: // Split meters restored from legacy layouts.
                    return display (aqua);
            }
        }

        void bar (Graphics& g, Rect r, const Swatches& p, bool xp)
        {
            if (xp)
                fill (g, r, p.edge);
            else
                key (g, r, face);
            caption (g, xp ? r : r.reduced (2), p, xp);
        }
    }

    juce::Colour textColour() { return white; }
    // Keep the window furniture period-specific. Panels and fields take their
    // live palette from the same roles as the palette studio, including overrides.
    juce::Colour dialogPaper()   { return face; }
    juce::Colour bodyInk()       { return readableInkOn (dialogPaper()); }
    juce::Colour menuPaper()     { return face.interpolatedWith (content, luna() ? .84f : .37f); }
    juce::Colour menuHighlight() { return sel; }

    void drawBar (Graphics& g, Rect r) { bar (g, r, colours(), luna()); }

    // The player chassis already owns its outer bevel. Match the module caption
    // inset here without drawing a second pair of raised edges inside the first.
    void drawDeckCaption (Graphics& g, Rect inset)
    {
        const bool xp = luna();
        const auto strip = xp ? inset.expanded (2).withBottom (inset.getBottom()) : inset.reduced (1);
        if (! xp) fill (g, inset, face);
        caption (g, strip, colours(), xp);
    }
    void drawAction (Graphics& g, Button b) { action (g, b, colours(), luna()); }

    void drawModuleMark (Graphics& g, Rect r, ModuleType type) { icon (g, r, type); }

    void drawMark (Graphics& g, Rect r)
    {
        if (! followsThemeIcon())
        {
            drawSelectedTitleIcon (g, r, white);
            return;
        }
        const int size = jmin (r.getWidth(), r.getHeight(), ui (16));
        if (size < 6) return;
        const Sprite px { g, r.withSizeKeepingCentre (size, size), 16 };
        px (4, 12, 8, 3, black);
        px (2, 14, 12, 2, black);
        px (3, 14, 10, 1, white);
        px (0, 0, 16, 13, black);
        px (0, 0, 15, 12, white);
        px (1, 1, 14, 11, paper);
        px (2, 2, 11, 8, screen);
        constexpr int heights[] { 3, 5, 2, 6, 4 };
        for (int i = 0; i < 5; ++i)
            px (3 + i * 2, 9 - heights[i], 1, heights[i], i == 3 ? rose : aqua);
        px (12, 10, 2, 1, lime);
    }

    void drawSample (Graphics& g, Rect r, int variant)
    {
        if (r.isEmpty()) return;
        const auto p = colours();
        const bool xp = variant == 1;
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (r);
        bar (g, r, p, xp);
        const int side = jmin (ui (xp ? 19 : 16), r.getHeight() - 4, (r.getWidth() - 6) / 4);
        if (side < 6) return;
        const int iconSize = jmin (side, ui (16));
        icon (g, r.withSizeKeepingCentre (iconSize, iconSize).withX (r.getX() + 4), ModuleType::spectrum);
        auto keyRect = r.withSizeKeepingCentre (side, side).withRightX (r.getRight() - 3);
        for (auto symbol : { Glyph::close, xp ? Glyph::popOut : Glyph::minimise, Glyph::settings })
        {
            action (g, { keyRect, symbol, false, false }, p, xp);
            keyRect.translate (-side - 1, 0);
        }
    }

    void drawPanel (Graphics& g, Rect bounds, Rect title, Rect plot, ModuleType type,
                    const juce::String& titleText, Button settings, Button dock, Button close, bool dragging)
    {
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (bounds);
        g.excludeClipRegion (plot);
        if (g.isClipEmpty()) return;
        const bool xp = luna();
        const auto p = colours();
        if (xp)
        {
            fill (g, bounds, p.edge);
            bevel (g, bounds.reduced (1), p.rim, p.rim);
            bevel (g, plot.expanded (1), Colour (0xff615663), Colour (0xfffff9ea));
        }
        else
        {
            key (g, bounds, face);
            if (plot.getX() - bounds.getX() >= 4)
                key (g, plot.expanded (2), white, true);
        }
        if (title.isEmpty()) return;
        const auto strip = xp ? bounds.withBottom (title.getBottom()) : title.reduced (1);
        if (! g.clipRegionIntersects (strip)) return;
        caption (g, strip, p, xp);
        if (dragging) fill (g, strip.withHeight (2), white.withAlpha (.35f));

        auto text = title.reduced (ui (5), 0);
        const auto keys = settings.bounds.getUnion (dock.bounds).getUnion (close.bounds);
        if (! keys.isEmpty()) text.setRight (jmax (text.getX(), keys.getX() - ui (3)));
        if (text.getWidth() >= ui (56))
        {
            const int side = jmin (ui (16), text.getHeight() - 2);
            if (side >= 6)
            {
                const auto slot = text.removeFromLeft (side).withSizeKeepingCentre (side, side);
                if (g.clipRegionIntersects (slot.expanded (4)))
                {
                    if (followsThemeIcon()) icon (g, slot, type);
                    else                    drawSelectedTitleIcon (g, slot, white);
                }
            }
            text.removeFromLeft (ui (4));
        }
        if (text.getWidth() > ui (7) && g.clipRegionIntersects (text.expanded (4)))
        {
            const auto shadow = xp ? p.edge.darker (.28f) : juce::Colours::black.withAlpha (.3f);
            const auto shown = y2k::tr (titleText);
            const auto font = captionFont (shown, xp ? 10.5f : 10.f);
            g.setColour (shadow);
            SymbolGlyphs::drawText (g, shown, text.translated (1, 1), juce::Justification::centredLeft, font);
            g.setColour (white);
            SymbolGlyphs::drawText (g, shown, text, juce::Justification::centredLeft, font);
        }
        for (auto b : { settings, dock, close })
            action (g, b, p, xp);
    }

    void dialogFrame (Graphics& g, Rect r)
    {
        if (! luna())
        {
            key (g, r, dialogPaper());
            return;
        }
        const auto p = colours();
        fill (g, r, p.edge);
        fill (g, r.reduced (1), p.rim);
        fill (g, r.reduced (3), dialogPaper());
    }

    void drawControl (Graphics& g, Rect r, Colour base, bool down, bool hover, bool active)
    {
        if (r.isEmpty()) return;
        const bool light = base.getPerceivedBrightness() >= .5f;
        const auto type = readableInkOn (base);
        if (! luna())
        {
            if (active)
            {
                fill (g, r, type);
                r = r.reduced (1);
            }
            key (g, r, hover ? base.interpolatedWith (white, light ? .32f : .08f) : base, down);
            if (active)
            {
                const auto focus = r.reduced (4);
                if (focus.isEmpty()) return;
                g.setColour (type);
                for (int x = focus.getX(); x < focus.getRight(); x += 2)
                {
                    g.fillRect (x, focus.getY(), 1, 1);
                    g.fillRect (x, focus.getBottom() - 1, 1, 1);
                }
                for (int y = focus.getY(); y < focus.getBottom(); y += 2)
                {
                    g.fillRect (focus.getX(), y, 1, 1);
                    g.fillRect (focus.getRight() - 1, y, 1, 1);
                }
            }
            return;
        }
        const auto inner = r.reduced (active || hover ? 3 : 2);
        const auto p = colours();
        const auto specular = base.interpolatedWith (white, light ? .92f : .33f);
        const auto shadow = base.interpolatedWith (black, light ? .20f : .48f);
        step (g, r, light ? p.edge.darker (.31f) : shadow, 3);
        step (g, r.reduced (1), down ? shadow : hover ? accent2 : active ? p.rim : specular);
        if (inner.isEmpty()) return;
        auto grad = vertical (inner, down ? shadow : specular, down ? specular : shadow);
        grad.addColour (.24, down ? base : base.interpolatedWith (specular, light ? .76f : .31f));
        grad.addColour (.61, down ? base.interpolatedWith (shadow, .24f) : base);
        grad.addColour (.89, base);
        ramp (g, inner, grad);
    }

    void drawCheck (Graphics& g, Rect r, bool checked, bool down, bool hover)
    {
        if (r.getWidth() < 5 || r.getHeight() < 5) return;
        const bool xp = luna();
        if (xp)
        {
            fill (g, r, hover ? accent2 : colours().edge);
            ramp (g, r.reduced (1), vertical (r, down ? btnFace : content, content.interpolatedWith (face, .25f)));
        }
        else key (g, r, down ? btnFace : content, true);
        if (! checked) return;
        const Sprite px { g, r, 14 };
        const auto tick = readableInkOn (content);
        for (int i = 0; i < 4; ++i) px (2 + i, 6 + i, 1, 3, tick);
        for (int i = 0; i < 6; ++i) px (5 + i, 9 - i, 1, 3, tick);
    }

    void drawNoticeSymbol (Graphics& g, Rect r)
    {
        if (r.isEmpty()) return;
        const Sprite px { g, r, 35 };
        const auto p = colours();
        for (const int d : { 9, 0 })
        {
            px (d, d, 26, 21, black);
            px (d, d, 25, 20, white);
            px (d + 1, d + 1, 24, 19, paper);
            px (d + 2, d + 2, 22, 5, d == 0 ? p.rim : p.edge);
            px (d + 20, d + 3, 3, 3, white);
            px (d + 3, d + 8, 20, 10, white.interpolatedWith (p.crest, d == 0 ? .33f : .05f));
            for (int i = 0; i < 5; ++i) px (d + 5 + 3 * i, d + 10, 2, 1, p.edge);
            px (d + 5, d + 13, 11, 1, Colour (0xff7f9db9));
        }
        for (int i = 0; i < 12; ++i)
        {
            px (18, 15 + i, i + 1, 1, black);
            if (i >= 2) px (19, 15 + i, i == 11 ? 5 : i - 1, 1, white);
        }
        for (int i = 0; i < 4; ++i)
        {
            px (18, 27 + i, 4 - i, 1, black);
            if (i < 2) px (19, 27 + i, 2 - i, 1, white);
        }
        for (int i = 0; i < 6; ++i)
        {
            px (21 + i / 2, 26 + i, 4, 1, black);
            px (22 + i / 2, 26 + i, 2, 1, white);
        }
        px (24, 32, 2, 1, black);
    }
}
