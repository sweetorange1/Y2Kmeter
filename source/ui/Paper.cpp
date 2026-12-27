#include "source/ui/Paper.h"
#include "source/ui/SkinCraft.h"
#include "source/i18n/Localisation.h"

namespace PinkXP::Paper
{
    using juce::Colour;
    using juce::Graphics;
    using juce::jmin;
    using juce::jmax;

    Colour paper()      { return face; }
    Colour textColour() { return readableInkOn (paper()); }
    Colour ruleColour() { return paper().interpolatedWith (textColour(), .21f); }

    Colour accent()
    {
        // Use the secondary pigment for markings; a monochrome palette keeps its primary ink.
        return Craft::readableAccentOn (Craft::hasDistinctAccent2() ? accent2 : sel, paper(), 2.35f);
    }

    void drawBar (Graphics& g, Rect r, bool toolbar, const ModuleType* module)
    {
        if (r.isEmpty()) return;
        const auto sheet = desktop.interpolatedWith (paper(), .16f);
        g.setColour (sheet);
        g.fillRect (r);
        const auto key = accent();
        if (toolbar)
        {
            g.setColour (ruleColour());
            g.fillRect (r.withHeight (1));
            return;
        }

        const int side = jmin (ui (18), r.getHeight() - 4);
        if (side < 6 || r.getWidth() < side + ui (8)) return;
        auto logo = r.withTrimmedLeft (ui (8)).withWidth (side).withSizeKeepingCentre (side, side);
        g.setColour (key);
        g.fillRect (logo);
        if (! followsThemeIcon())
        {
            drawSelectedTitleIcon (g, logo.reduced (1), readableInkOn (key));
            return;
        }
        if (module != nullptr)
        {
            Liquid::drawSignalMark (g, logo, *module, readableInkOn (key));
            return;
        }
        g.setColour (readableInkOn (key));
        const int heights[] { 2, 7, 11, 5, 7, 3 };
        for (int i = 0; i < 6; ++i)
        {
            const int h = jmax (1, side * heights[i] / 18);
            g.fillRect (logo.getX() + side * (3 + i * 2) / 18,
                        logo.getBottom() - side / 5 - h, jmax (1, side / 16), h);
        }
    }

    void drawControl (Graphics& g, Rect r, Colour base, bool down, bool hover, bool active)
    {
        if (r.isEmpty()) return;
        const auto ref = base.isTransparent() ? paper() : base;
        const auto pen = readableInkOn (ref);
        if (! base.isTransparent())
        {
            const auto tint = down ? .16f : hover ? .072f : 0.f;
            g.setColour (base.interpolatedWith (pen, tint).withAlpha (base.getFloatAlpha()));
            g.fillRect (r);
        }
        g.setColour (ref.interpolatedWith (pen, down ? .72f : hover ? .48f : .21f));
        g.drawRect (r);
        if (active && r.getHeight() >= 6)
        {
            g.setColour (Craft::readableAccentOn (accent(), ref, 2.4f));
            g.fillRect (r.reduced (1).removeFromBottom (ui (2)));
        }
    }

    void drawSwatch (Graphics& g, Rect r, Colour fill, bool current, bool hovered, bool cornerMark)
    {
        if (r.isEmpty()) return;
        if (hovered || current)
        {
            g.setColour (current ? textColour() : accent());
            g.drawRect (r);
            r = r.reduced (2);
        }
        g.setColour (fill);
        g.fillRect (r);
        g.setColour (readableInkOn (fill).withAlpha (.22f));
        g.drawRect (r);
        if (cornerMark)
        {
            g.setColour (readableInkOn (fill));
            g.fillRect (r.reduced (2).removeFromTop (ui (3)).removeFromRight (ui (3)));
        }
    }

    void drawAction (Graphics& g, Button b)
    {
        if (b.bounds.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        if (! g.reduceClipRegion (b.bounds)) return;
        const auto key = b.glyph == Glyph::close ? danger : accent();
        auto colour = textColour();
        if (b.active || b.down || b.hovered)
        {
            auto field = b.active ? key : paper().interpolatedWith (colour, b.down ? .2f : .1f);
            if (b.glyph == Glyph::close) field = key;
            if (b.active && (b.hovered || b.down))
                field = field.interpolatedWith (readableInkOn (key), b.down ? .23f : .11f);
            g.setColour (field);
            g.fillRect (b.bounds);
            colour = readableInkOn (field);
            if (b.down)
            {
                g.setColour (colour);
                g.drawRect (b.bounds);
            }
        }

        // Anchor every glyph to the same coordinates on press. In the VST title
        // bar there are no window buttons, but the module actions still use this set.
        if (b.glyph != Glyph::pin && b.glyph != Glyph::settings)
        {
            b.down = false;
            Liquid::drawGlyph (g, b, colour);
            return;
        }
        const float s = (float) jmin (b.bounds.getWidth(), b.bounds.getHeight()) / 18.f;
        g.addTransform (juce::AffineTransform::scale (s).translated ((float) b.bounds.getCentreX() + .5f,
                                                                     (float) b.bounds.getCentreY() + .5f));
        g.setColour (colour);
        if (b.glyph == Glyph::settings)
        {
            for (int i = -1; i <= 1; ++i)
            {
                const auto y = (float) (i * 3);
                g.drawLine (-5.5f, y, 5.5f, y, 1.05f);
                g.fillRect (i == 0 ? 1.f : -3.f, y - 1.5f, 2.f, 3.f);
            }
            return;
        }
        g.drawLine (-3.5f, -4.f, 3.5f, -4.f, 1.5f);
        g.drawLine (-2.f, -4.f, -2.f, 1.f, 1.25f);
        g.drawLine ( 2.f, -4.f,  2.f, 1.f, 1.25f);
        g.drawLine (-4.5f, 1.f, 4.5f, 1.f, 1.5f);
        g.drawLine (0.f, 1.f, 0.f, 5.f, 1.5f);
    }

    void drawPanel (Graphics& g, Rect bounds, Rect title, Rect plot, ModuleType type,
                    int position, const juce::String& titleText, Button settings, Button dock, Button close, bool dragging)
    {
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (bounds);
        g.excludeClipRegion (plot);
        if (g.isClipEmpty()) return;
        g.setColour (desktop);
        g.fillRect (bounds);
        g.setColour (paper());
        g.fillRect (title);
        g.setColour (dragging ? accent() : ruleColour());
        g.drawRect (bounds.reduced (1));
        g.fillRect (title.withTop (title.getBottom() - 1).translated (0, 1));
        if (! g.clipRegionIntersects (title)) return;

        auto area = title.reduced (ui (7), 0);
        const auto keys = settings.bounds.getUnion (dock.bounds).getUnion (close.bounds);
        if (! keys.isEmpty()) area.setRight (jmax (area.getX(), keys.getX() - ui (3)));
        if (position > 0 && area.getWidth() >= ui (116))
        {
            const int n = ui (position < 100 ? 24 : 32);
            auto index = area.removeFromLeft (n);
            if (g.clipRegionIntersects (index.expanded (4)))
            {
                g.setFont (numberFont (16.f));
                g.setColour (Craft::readableAccentOn (accent(), paper(), 4.5f));
                g.drawText (juce::String (position).paddedLeft ('0', 2), index, juce::Justification::centredLeft, false);
                g.setColour (ruleColour());
                g.fillRect (index.withWidth (1).withX (index.getRight() - 1).reduced (0, title.getHeight() / 4));
            }
            area.removeFromLeft (ui (7));
        }
        if (area.getWidth() >= ui (52))
        {
            const int side = jmin (ui (16), title.getHeight() - 2);
            const auto slot = area.removeFromLeft (side).withSizeKeepingCentre (side, side);
            if (g.clipRegionIntersects (slot.expanded (4)))
            {
                if (followsThemeIcon()) Liquid::drawSignalMark (g, slot, type, textColour());
                else                    drawSelectedTitleIcon (g, slot, textColour());
            }
            area.removeFromLeft (ui (6));
        }
        if (area.getWidth() >= ui (8) && g.clipRegionIntersects (area.expanded (4)))
        {
            const auto shown = y2k::tr (titleText);
            g.setColour (textColour());
            SymbolGlyphs::drawText (g, shown, area, juce::Justification::centredLeft, captionFont (shown, 11.f));
        }
        for (auto action : { settings, dock, close })
            Paper::drawAction (g, action);
    }
}
