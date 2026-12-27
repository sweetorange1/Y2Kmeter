#include "source/ui/ModuleGeometry.h"
#include "source/ui/AcidMetal.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/i18n/Localisation.h"

#include <cmath>

namespace PinkXP::Metal
{
    using namespace juce;

    namespace
    {
        using Box = juce::Rectangle<float>;
        const auto white = Colours::white;
        const Colour graphite (0xff10141c);
        bool mercury() { return getSkinVariant (SkinId::chrome) == 1; }
        Colour rgb (uint32 c) { return Colour (c | 0xff000000u); }

        // Recompute from the live palette. In particular, two palettes of equal
        // luminance still have different reflection, shadow and anodised layers.
        Colour pigment() { return chartAnchor.interpolatedWith (sel, .18f); }
        Colour shade()   { return graphite.interpolatedWith (pigment(), .32f); }
        Colour accent (bool liquid)
        {
            const auto c = liquid ? accent2.interpolatedWith (chartAnchor, .16f) : pigment();
            return c.interpolatedWith (white, .42f);
        }
        ColourGradient silver (Box b)
        {
            const auto t = pigment();
            auto grad = ColourGradient::vertical (white, b.getY(), shade(), b.getBottom());
            grad.addColour (.32, white.interpolatedWith (t, .40f));
            grad.addColour (.50, shade());
            grad.addColour (.66, t.interpolatedWith (white, .62f));
            grad.addColour (.88, white);
            return grad;
        }
        ColourGradient well (Box b)
        {
            const auto c = shade();
            auto grad = ColourGradient::vertical (c.darker (.55f), b.getY(), c, b.getBottom());
            grad.addColour (.20, c.interpolatedWith (white, .12f));
            grad.addColour (.70, c.darker (.40f));
            return grad;
        }

        bool bright()
        {
            const auto mode = getCurrentThemeSpec().brightness;
            return mode == y2kpal::Brightness::Light
                || (mode == y2kpal::Brightness::AutoMid && face.getPerceivedBrightness() >= .5f);
        }

        // A shared base alloy controls brightness and hue for both finishes.
        Colour alloy()
        {
            const auto substrate = face.interpolatedWith (content, .32f);
            const auto light = bright();
            const auto metal = light ? rgb (0xe8e9ef) : rgb (0x20232d);
            const auto weight = (substrate.getPerceivedBrightness() >= .5f) == light ? .38f : .79f;
            return substrate.interpolatedWith (metal, weight).interpolatedWith (pigment(), light ? .13f : .16f);
        }

        Path facets (Box r, float cut)
        {
            const auto x = r.getX(), y = r.getY(), w = r.getRight(), h = r.getBottom();
            const auto c = jmin (cut, r.getWidth() * .45f, r.getHeight() * .45f);
            Path p;
            p.startNewSubPath (x + c, y);
            p.lineTo (w, y);
            p.lineTo (w, h - c);
            p.lineTo (w - c, h);
            p.lineTo (x, h);
            p.lineTo (x, y + c);
            p.closeSubPath();
            return p;
        }

        // High-contrast sky, black horizon, ground bounce and a razor-thin rim.
        // A mirrored environment is always present even with an achromatic palette.
        ColourGradient chrome (Box b, bool roll = false)
        {
            const auto edge = graphite.interpolatedWith (pigment(), .12f);
            const auto air = rgb (0xe0e7f6).interpolatedWith (pigment(), .21f);
            const auto floor = rgb (0x657087).interpolatedWith (pigment(), .18f);
            auto c = ColourGradient::vertical (edge, b.getY(), edge, b.getBottom());
            c.addColour (.045, white);
            c.addColour (.115, air);
            c.addColour (roll ? .26 : .29, floor);
            c.addColour (roll ? .36 : .40, air);
            c.addColour (roll ? .40 : .455, white);
            c.addColour (roll ? .45 : .49, rgb (0x070813));
            c.addColour (.55, edge);
            c.addColour (.67, floor);
            c.addColour (roll ? .79 : .84, white);
            c.addColour (.89, air);
            c.addColour (.97, floor);
            return c;
        }

        // Custom-cut chrome insert, with a coloured enamel inset. The artist's
        // coordinate space is 200 x 24 and does not include the title or keys.
        void insert (Graphics& g, Rect r, bool liquid)
        {
            if (r.getWidth() < ui (72) || r.getHeight() < 9) return;
            Graphics::ScopedSaveState guard (g);
            g.reduceClipRegion (r);
            g.addTransform (AffineTransform::scale (r.getWidth()/200.f, r.getHeight()/24.f)
                             .translated ((float) r.getX(), (float) r.getY()));
            const auto chromeShape = [&] (const Path& p, Box b, float skew)
            {
                auto env = chrome (b, liquid);
                env.point1.y -= skew;
                env.point2.y -= skew;
                env.point2.x += b.getHeight() * skew / b.getWidth();
                g.setColour (rgb (0x11111b));
                g.strokePath (p, PathStrokeType (1.65f, PathStrokeType::curved));
                g.setGradientFill (env);
                g.fillPath (p);
                g.setGradientFill (ColourGradient::vertical (white, b.getY(), rgb (0x5c6272), b.getBottom()));
                g.strokePath (p, PathStrokeType (.55f));
            };
            const auto jewel = [&] (Box box)
            {
                g.setGradientFill (chrome (box,true));
                g.fillEllipse (box);
                const auto stone = box.reduced (1.6f);
                auto gem = ColourGradient::vertical (white, stone.getY(), shade(), stone.getBottom());
                gem.addColour (.26, accent2.interpolatedWith (white,.27f));
                gem.addColour (.57, accent2);
                g.setGradientFill (gem);
                g.fillEllipse (stone);
                g.setColour (white.withAlpha (.91f));
                g.fillEllipse (stone.getCentreX()-stone.getWidth()*.24f, stone.getY()+.5f,
                               stone.getWidth()*.46f, stone.getHeight()*.27f);
            };
            if (! liquid)
            {
                static const Path outer = []
                {
                    Path p;
                    p.startNewSubPath (1,12);
                    p.lineTo (47,9); p.lineTo (64,3); p.lineTo (160,3);
                    p.lineTo (147,9); p.lineTo (199,5); p.lineTo (169,15);
                    p.lineTo (122,15); p.lineTo (99,21); p.lineTo (36,21);
                    p.lineTo (54,14); p.closeSubPath();
                    return p;
                }();
                static const Box outerBounds = outer.getBounds();
                chromeShape (outer, outerBounds, 3.f);
                static const Path fin = []
                {
                    Path p;
                    p.startNewSubPath (38,18); p.lineTo (78,6); p.lineTo (130,6);
                    p.lineTo (148,1); p.lineTo (128,12); p.lineTo (72,12); p.closeSubPath();
                    return p;
                }();
                static const Box finBounds = fin.getBounds();
                chromeShape (fin, finBounds, -2.f);
                g.setColour (shade());
                g.drawLine (65,16,111,16,2.4f);
                g.setColour (accent2);
                g.drawLine (67,16,105,16,1.4f);
                for (int i=0;i<3;++i)
                {
                    const float x=154.f-9.f*i;
                    g.setColour (graphite);
                    g.drawLine (x,15.5f,x+7.f,8.5f,3.f);
                    g.setColour (white);
                    g.drawLine (x,15.5f,x+7.f,8.5f,1.f);
                }
            }
            else
            {
                static const Path outer = []
                {
                    Path p;
                    p.startNewSubPath (1,15);
                    p.cubicTo (62,7,80,2,111,2);
                    p.cubicTo (150,2,134,15,199,8);
                    p.cubicTo (134,23,155,5,114,19);
                    p.cubicTo (79,30,60,8,1,15);
                    p.closeSubPath();
                    return p;
                }();
                static const Box outerBounds = outer.getBounds();
                chromeShape (outer, outerBounds, 3.f);
                static const Path curve = []
                {
                    Path p;
                    p.startNewSubPath (42,21);
                    p.cubicTo (100,18,102,-4,163,4);
                    p.cubicTo (100,5,120,25,42,21);
                    p.closeSubPath();
                    return p;
                }();
                static const Box curveBounds = curve.getBounds();
                chromeShape (curve, curveBounds, -3.f);
                jewel ({88,4,23,16});
                jewel ({119,6,9,7});
            }
        }

        void deck (Graphics& g, Rect r, bool liquid, bool panel)
        {
            const auto a = alloy();
            const auto b = r.toFloat();
            const auto hi = a.interpolatedWith (white, bright() ? .90f : .34f);
            const auto lo = a.interpolatedWith (graphite, bright() ? .43f : .79f);
            const auto w = bright() ? white : rgb (0xc9d5ea);
            auto grad = ColourGradient::vertical (w, b.getY(), graphite, b.getBottom());
            grad.addColour (.04, graphite);
            grad.addColour (.08, w);
            grad.addColour (.125, a.interpolatedWith (hi,.62f));
            grad.addColour (liquid ? .27 : .38, a.interpolatedWith (hi,panel ? .11f : .43f));
            grad.addColour (liquid ? .51 : .415, a);
            grad.addColour (.69, a.interpolatedWith (lo, panel ? .21f : .35f));
            grad.addColour (.80, a);
            grad.addColour (.84, lo);
            grad.addColour (.89, w);
            grad.addColour (.94, rgb (0x596378));
            g.setGradientFill (grad);
            g.fillRect (r);
            // Full-width plates have square ends. Keep the flowing reflection
            // in the alloy itself and reserve curved rims for individual keys.
            if (liquid && r.getHeight() >= 10)
            {
                g.setGradientFill (chrome (b, true));
                g.fillRect (r.withHeight (1).translated (0, 1));
                g.fillRect (r.withTop (r.getBottom() - 2).withHeight (1));
            }
        }

        void rail (Graphics& g, Rect r, bool liquid, bool toolbar)
        {
            if (! toolbar) { deck (g,r,liquid,false); return; }
            g.setGradientFill (chrome (r.toFloat(), liquid));
            g.fillRect (r);
            auto inside = r.reduced (1,3).toFloat();
            auto a = alloy();
            auto rail = ColourGradient::vertical (a.interpolatedWith (graphite,.46f),inside.getY(),a,inside.getBottom());
            rail.addColour (.52, a);
            rail.addColour (.78, a.interpolatedWith (white,.24f));
            g.setGradientFill (rail);
            g.fillRect (inside);
        }

        // Only the icon rim and a reflection near the pointer react. The cursor and
        // the gesture progress are independent of the audio and of the host frame rate.
        struct Reflection
        {
            Reflection (float pointerX, float phase)
            {
                if (pointerX < 0.f || phase <= 0.f || phase >= 1.f) return;
                const float pulse = 4.f*phase*(1.f-phase);
                amount = pulse*pulse;
                progress = phase*phase*(3.f-2.f*phase);
                x = pointerX + (progress-.5f) * (float) ui (46);
            }
            ColourGradient glint (float centre, float width, bool liquid, float strength) const
            {
                auto c = ColourGradient::horizontal (accent (liquid).withAlpha (0.f), centre-width,
                                                       white.withAlpha (0.f), centre+width);
                const float alpha = amount * strength;
                c.addColour (.32, accent2.withAlpha (alpha * .7f));
                c.addColour (.46, chartAnchor.withAlpha (alpha));
                c.addColour (.54, white.withAlpha (alpha));
                c.addColour (.66, accent (liquid).withAlpha (alpha * .7f));
                return c;
            }
            void rim (Graphics& g, Rect b, bool liquid) const
            {
                if (amount <= 0) return;
                const float halfW = (float) ui (48);
                const auto span = b.getIntersection (Rect ((int) std::floor (x - halfW) - 2, b.getY(),
                                                           (int) std::ceil (halfW * 2.f) + 4, b.getHeight()));
                if (span.isEmpty()) return;
                g.setGradientFill (glint (x, halfW, liquid, .52f));
                g.fillRect (span.withHeight (ui (2)));
                g.fillRect (span.withTop (b.getBottom()-1));
            }
            float amount = 0, x = 0, progress = 0;
        };

        void emblem (Graphics& g, Rect band, ModuleType kind, bool liquid, const Reflection& light, bool sample)
        {
            const auto h = (float) band.getHeight();
            if (h < 4.f) return;
            const float x = (float) band.getX() + (liquid ? 1.f : 2.f), y = (float) band.getY();
            const auto slot = Box (x, y + 1.f, liquid ? h - 2.f : h + 2.f, h - 2.f);
            Path p;
            if (liquid) p.addEllipse (slot);
            else p = facets (slot, h*.26f);
            g.setGradientFill (well (slot));
            g.fillPath (p);
            g.setGradientFill (chrome (slot,liquid));
            g.strokePath (p, PathStrokeType (2.5f));
            if (light.amount > 0.f)
            {
                g.setGradientFill (light.glint (x + slot.getWidth()*light.progress, 12.f, liquid, .88f));
                g.strokePath (p, PathStrokeType (1.4f));
            }
            const int side = jmax (1, jmin (ui (15), band.getHeight()-4));
            const auto icon = slot.toNearestInt().withSizeKeepingCentre (side, side);
            const auto ink = accent (liquid).interpolatedWith (white,.34f);
            if (sample || followsThemeIcon())
                Liquid::drawSignalMark (g, icon, kind, ink);
            else
                drawSelectedTitleIcon (g, icon, ink);
        }

        void panelKeys (Graphics& g, Rect keys, Button settings, Button dock, Button close, bool liquid)
        {
            if (keys.isEmpty() || ! g.clipRegionIntersects (keys.expanded (3))) return;
            const auto a = alloy();
            const auto ink = readableInkOn (a);
            for (auto key : { settings, dock, close })
            {
                if (key.bounds.isEmpty() || ! g.clipRegionIntersects (key.bounds.expanded (3))) continue;
                const auto b = key.bounds.toFloat().reduced (.55f);
                const bool pressed = key.active || key.down;
                const auto tint = key.glyph == Glyph::close && (key.hovered || pressed) ? rgb (0xfa5875) : pigment();
                const auto fill = pressed ? tint : key.hovered ? a.interpolatedWith (tint, .39f) : a;
                if (liquid || pressed || key.hovered)
                {
                    Path p;
                    if (liquid) p.addEllipse (b);
                    else p = facets (b, 3.f);
                    const auto top = fill.interpolatedWith (white, bright() ? .8f : .36f);
                    const auto low = fill.interpolatedWith (graphite, bright() ? .25f : .50f);
                    auto grad = ColourGradient::vertical (key.down ? low : top, b.getY(), key.down ? top : low, b.getBottom());
                    grad.addColour (.37, fill);
                    g.setGradientFill (grad);
                    g.fillPath (p);
                    g.setColour (key.hovered ? tint : ink.withAlpha (.32f));
                    g.strokePath (p, PathStrokeType (.85f));
                }
                else if (key.bounds.getX() > keys.getX())
                {
                    g.setColour (ink.withAlpha (.21f));
                    g.fillRect (key.bounds.getX()-1, key.bounds.getY()+3, 1, jmax (1,key.bounds.getHeight()-6));
                }
                Liquid::drawGlyph (g, key, readableInkOn (fill));
            }
        }

        void header (Graphics& g, Rect band, Rect title, ModuleType kind, const String& label, bool liquid,
                     Button settings, Button dock, Button close, const Reflection& light)
        {
            if (band.isEmpty() || ! g.clipRegionIntersects (band)) return;
            Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (band);
            const bool lightPane = bright();
            const auto field = alloy();
            deck (g, band, liquid, true);
            const auto keys = settings.bounds.getUnion (dock.bounds).getUnion (close.bounds);
            auto text = title.withTrimmedLeft (ui (4));
            if (! keys.isEmpty()) text.setRight (jmax (text.getX(), keys.getX() - ui (6)));
            const bool sample = label.isEmpty();
            const int indent = title.getHeight() + ui (liquid ? 4 : 10);
            if (sample || text.getWidth() >= indent + ui (24))
            {
                Graphics::ScopedSaveState clip (g);
                if (g.reduceClipRegion (keys.isEmpty() ? title : title.withRight (keys.getX() - ui (2))))
                    emblem (g, title, kind, liquid, light, sample);
                text.setLeft (title.getX() + indent);
            }
            if (! sample && text.getWidth() > ui (7))
            {
                Graphics::ScopedSaveState clip (g);
                if (g.reduceClipRegion (text))
                {
                    const auto translated = y2k::tr (label);
                    const auto font = captionFont (translated, 11.5f);
                    const auto inkColour = readableInkOn (field);
                    g.setColour (inkColour);
                    SymbolGlyphs::drawText (g, translated, text, Justification::centredLeft, font);
                    if (! liquid)
                    {
                        const int x = text.getX() + roundToInt (SymbolGlyphs::getTextWidth (translated,font)) + ui (9);
                        if (const int w = text.getRight() - x - ui (5); w > ui (14))
                        {
                            g.setColour (shade().withAlpha (lightPane ? .18f : .54f));
                            g.fillRect (x,text.getCentreY()-1,w,1);
                            g.setColour (white.withAlpha (lightPane ? .5f : .13f));
                            g.fillRect (x,text.getCentreY(),w,1);
                        }
                    }
                }
            }
            g.setColour (white.withAlpha (lightPane ? .76f : .29f));
            g.fillRect (band.withHeight (1));
            g.setColour (shade().withAlpha (.72f));
            g.fillRect (band.withTop (band.getBottom() - 1));
            light.rim (g, title.getIntersection (band), liquid);
            panelKeys (g, keys, settings, dock, close, liquid);
        }
    }

    Rect titleBounds (Rect bounds) noexcept { return ModuleGeometry::title (bounds); }
    Rect plotBounds (Rect bounds) noexcept { return ModuleGeometry::plot (bounds); }

    void drawPanel (Graphics& g, Rect bounds, Rect title, Rect plot, ModuleType kind, const String& titleText,
                    Button settings, Button dock, Button close, bool dragging, float pointerX, float phase)
    {
        if (bounds.isEmpty() || title.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        if (! g.reduceClipRegion (bounds)) return;
        if (! plot.isEmpty()) g.excludeClipRegion (plot);
        if (g.isClipEmpty()) return;
        g.setColour (shade());
        g.fillRect (bounds);
        g.setColour (face.interpolatedWith (white, .28f));
        g.drawRect (bounds.reduced (1));
        const auto band = bounds.reduced (1).withBottom (plot.isEmpty() ? title.getBottom() : plot.getY());
        header (g, band, title, kind, titleText, mercury(), settings, dock, close, { pointerX, phase });
        if (dragging) fillRectOutline1Px (g, bounds, accent (mercury()).withAlpha (.77f));
    }

    void drawSample (Graphics& g, Rect b, int variant)
    {
        if (b.isEmpty()) return;
        const int size = jmin (b.getHeight()*2/3, b.getWidth()/5);
        const auto right = b.withSizeKeepingCentre (size,size).withRightX (b.getRight()-size/3);
        header (g, b, b, ModuleType::spectrum, {}, variant == 1, {},
                { right.translated (-size-2,0), Glyph::popOut, false, false },
                { right, Glyph::close, false, false }, { -1.f, 0.f });
    }

    void drawPlate (Graphics& g, Rect r)
    {
        if (r.isEmpty() || ! g.clipRegionIntersects (r)) return;
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (r);
        deck (g, r, mercury(), true);
    }

    Colour textColour() { return readableInkOn (alloy()); }

    void drawDeckCaption (Graphics& g, Rect inset)
    {
        if (inset.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        const auto band = inset.expanded (1).withBottom (inset.getBottom());
        g.setColour (shade());
        g.fillRect (inset.expanded (2).withHeight (1));
        drawPlate (g, band);
        // drawPanel runs the gradient from the inner frame edge through the
        // divider. Match its pitch at the lip only, leaving player zoom intact.
        const int lipHeight = ModuleGeometry::frame - 1;
        if (! g.reduceClipRegion (band.withHeight (lipHeight + 1))) return;
        const int panelHeight = lipHeight + meterTitleHeight() + ModuleGeometry::divider;
        deck (g, band.withHeight (panelHeight), mercury(), true);
        g.setColour (white.withAlpha (bright() ? .76f : .29f));
        g.fillRect (band.withHeight (1));
    }

    void drawMark (Graphics& g, Rect r)
    {
        if (r.isEmpty()) return;
        if (! followsThemeIcon())
        {
            drawSelectedTitleIcon (g, r, textColour());
            return;
        }
        if (mercury())
        {
            Liquid::drawSignalMark (g, r, ModuleType::spectrum, accent (true));
            return;
        }
        Graphics::ScopedSaveState state (g);
        const float scale = r.getWidth()/16.f;
        g.addTransform (AffineTransform::scale (scale).rotated (-.31f).translated ((float) r.getCentreX(),
                                                                                  (float) r.getCentreY()));
        g.setColour (shade());
        g.fillEllipse (-9.f,-5.f,18.f,10.f);
        g.setColour (pigment().darker (.24f));
        g.drawEllipse (-12.f,-2.9f,24.f,5.8f,1.45f);
        g.setGradientFill (silver ({-4.f,-4.f,8.f,8.f}));
        g.fillEllipse (-4.5f,-4.f,9.f,8.f);
    }

    void drawBar (Graphics& g, Rect r, bool toolbar, float pointerX, float phase, int textWidth, int decorationEnd,
                  const ModuleType* module)
    {
        if (r.isEmpty() || ! g.clipRegionIntersects (r)) return;
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (r);
        const bool liquid = mercury();
        rail (g, r, liquid, toolbar);
        const Reflection light (pointerX, phase);
        if (! toolbar)
        {
            const auto slot = r.withTrimmedLeft (ui (8)).withWidth (ui (16));
            if (module != nullptr && followsThemeIcon())
                Liquid::drawSignalMark (g, slot, *module, textColour());
            else
                drawMark (g, slot);
            // Keep the emblem at its natural width on wide windows. On small
            // setups it compresses, then drops out before it could reach text or keys.
            const int start = r.getX() + ui (46) + textWidth;
            const int end = decorationEnd >= 0 ? decorationEnd : r.getRight() - ui (95);
            if (textWidth > 0 && end - start >= ui (72))
            {
                const int span = jmin (end-start,ui (230));
                const int mid = r.getCentreY();
                if (end-span > start)
                {
                    g.setGradientFill (chrome (Box ((float) start, (float)mid-3, (float)(end-span-start), 6.f)));
                    g.fillRect (start,mid-3,end-span-start+ui (23),6);
                }
                insert (g,{end-span,r.getY(),span,r.getHeight()},liquid);
                if (light.amount > 0.f)
                {
                    g.setGradientFill (light.glint (light.x, (float) ui (55), liquid, .97f));
                    g.fillRect (start, mid-2, end-start, 5);
                }
            }
        }
        light.rim (g, r, liquid);
    }

    void drawAction (Graphics& g, Button key)
    {
        if (key.bounds.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        const bool liquid = mercury();
        const auto box = key.bounds.toFloat().reduced (.7f);
        const bool close = key.glyph == Glyph::close;
        const auto tint = close ? rgb (0xff6780) : accent (liquid);
        const bool lit = key.active || key.down || (close && key.hovered);
        const auto cap = lit ? (key.down ? tint.darker (.22f) : tint) : alloy();
        const auto high = cap.interpolatedWith (white, bright() ? .83f : .36f);
        const auto low = cap.interpolatedWith (graphite, bright() ? .31f : .51f);
        auto gloss = ColourGradient::vertical (key.down ? low : high, box.getY(), key.down ? high : low, box.getBottom());
        gloss.addColour (.45, cap.interpolatedWith (high, liquid ? .14f : .36f));
        gloss.addColour (liquid ? .80 : .52, cap);
        Path p;
        if (liquid) p.addEllipse (box);
        else p = facets (box, box.getHeight() * .24f);
        g.setGradientFill (gloss);
        g.fillPath (p);
        g.setColour (shade());
        g.strokePath (p, PathStrokeType (2.f));
        if (key.hovered || key.down) g.setColour (key.active ? graphite : tint);
        else g.setGradientFill (chrome (box, liquid));
        const auto rimWidth = jmin (key.hovered ? 1.55f : 2.3f, box.getHeight() * .125f);
        g.strokePath (p, PathStrokeType (rimWidth));
        Liquid::drawGlyph (g, key, readableInkOn (cap));
    }

    int readoutInset (int height) noexcept
    {
        return jmax (ui (6), int (std::ceil (.36f * height)));
    }

    Colour drawReadout (Graphics& g, Rect r)
    {
        if (r.isEmpty()) return white;
        const auto glass = r.toFloat().reduced (.5f);
        const float radius = jmin (glass.getWidth(), glass.getHeight()) * .5f;
        g.setGradientFill (well (glass));
        g.fillRoundedRectangle (glass, radius);
        g.setColour (pigment().interpolatedWith (white, .67f));
        g.drawRoundedRectangle (glass, radius, .9f);
        return accent (mercury());
    }

    void drawSwatch (Graphics& g, Rect r, Colour colour, bool selected, bool hover, bool custom)
    {
        const auto bead = r.toFloat().reduced (1.4f);
        g.setColour (graphite);
        g.fillEllipse (bead);
        g.setGradientFill (silver (bead));
        g.drawEllipse (bead.reduced (1.f), 1.1f);
        const auto core = bead.reduced (2.8f);
        g.setColour (colour);
        g.fillEllipse (core);
        g.setColour (white.withAlpha (.74f));
        g.fillEllipse (core.getCentreX() - core.getWidth() * .22f, core.getY() + 1.f,
                       core.getWidth() * .46f, core.getHeight() * .21f);
        if (custom)
        {
            g.setColour (readableInkOn (colour));
            g.fillEllipse (core.getCentreX() - 1.5f, core.getCentreY(), 3.f, 3.f);
        }
        if (selected || hover)
        {
            const auto edge = bead.expanded (.45f);
            g.setColour (graphite);
            g.drawEllipse (edge, 2.6f);
            g.setColour (selected ? accent (mercury()) : white);
            g.drawEllipse (edge, 1.3f);
        }
    }

    void drawControl (Graphics& g, Rect r, Colour base, bool down, bool hover, bool active)
    {
        if (r.getWidth() < 5 || r.getHeight() < 5)
        {
            g.setColour (base);
            g.fillRect (r);
            return;
        }
        Graphics::ScopedSaveState state (g);
        const bool liquid = mercury();
        const auto casing = r.toFloat().reduced (.5f);
        const float radius = r.getHeight() <= ui (34) ? (liquid ? jmin (casing.getWidth(),casing.getHeight())*.5f : 2.5f) : 3.f;
        const auto lip = jmin (2.3f, jmin (casing.getHeight(), casing.getWidth()) * .14f);
        const auto cap = casing.reduced (lip);
        const auto tint = accent (liquid);
        const bool pale = base.getPerceivedBrightness() >= .5f;
        const auto body = base.interpolatedWith (pale ? white : shade(), .29f);
        const auto lit = body.interpolatedWith (tint, pale ? .52f : .23f);
        const auto surface = active || down ? lit : hover ? body.interpolatedWith (tint, .13f) : body;
        g.setGradientFill (chrome (casing, liquid));
        g.fillRoundedRectangle (casing, radius);
        g.setColour (graphite);
        g.drawRoundedRectangle (casing, radius, .94f);
        const auto high = surface.interpolatedWith (white, pale ? .80f : .19f);
        const auto low = surface.interpolatedWith (graphite, pale ? .26f : .58f);
        auto reflection = ColourGradient::vertical (down ? low : high, cap.getY(), down ? high : surface, cap.getBottom());
        reflection.addColour (.20, surface);
        reflection.addColour (liquid ? .47 : .34, liquid && ! down ? high : surface);
        reflection.addColour (liquid ? .54 : .62, down ? surface : low);
        reflection.addColour (.91, surface);
        g.setGradientFill (reflection);
        const float innerRadius = jmax (.5f, radius-lip);
        g.fillRoundedRectangle (cap, innerRadius);
        g.setColour (hover || active || down ? tint : white.withAlpha (.72f));
        g.drawRoundedRectangle (cap, innerRadius, hover || down ? 1.35f : .62f);
    }
}
