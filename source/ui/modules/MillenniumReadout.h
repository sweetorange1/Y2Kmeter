#pragma once
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/SkinCraft.h"

// Shared by the tool displays and hardware monitor. Keep the interior clear
// for values and graph data, including during partial or cached repaints.
namespace PinkXP::Millennium::Readout
{
    inline void panel (juce::Graphics& g, Box r, juce::Colour surface, WellKind kind = WellKind::card)
    {
        Craft::drawPanelWell (g, r, surface, kind);
        if (! enabled() || shouldHideModuleBackplate() || r.getWidth() < 48 || r.getHeight() < 20
            || ! g.clipRegionIntersects (r)) return;
        const auto colour = edgeInk (surface);
        const int x = r.getX(), y = r.getY(), right = r.getRight(), bottom = r.getBottom();
        g.setColour (colour.withAlpha (.84f));
        switch (getCurrentSkin())
        {
            case SkinId::blueberryMD:
                g.fillRect (x + 8, y + 1, juce::jmin (36, r.getWidth() / 4), 2);
                g.fillRect (right - 18, bottom - 3, 9, 2);
                g.setColour (juce::Colours::white.withAlpha (.65f));
                g.fillRect (x + 9, y + 1, 6, 1);
                break;
            case SkinId::midnightVCD:
                g.fillRect (x + 1, y + 1, 12, 2);
                g.fillRect (x + 1, y + 1, 2, 8);
                g.fillRect (right - 13, bottom - 3, 12, 2);
                g.fillRect (right - 3, bottom - 9, 2, 8);
                break;
            case SkinId::dolphinDeck:
                for (int n : { 8, 13, 18 })
                    g.drawLine (float (right - n), float (y + 1), float (right - n - 2), float (y + 3), 2.f);
                g.fillRect (x + 6, bottom - 3, juce::jmin (50, r.getWidth() / 3), 2);
                break;
            case SkinId::purikura:
                for (auto p : { juce::Point<int> (x + 4, bottom - 5), juce::Point<int> (right - 5, y + 4) })
                {
                    g.fillRect (p.x - 2, p.y, 5, 1);
                    g.fillRect (p.x, p.y - 2, 1, 5);
                }
                break;
            case SkinId::basementRave:
                for (int n : { 4, 7, 12, 15, 17, 22 })
                    g.fillRect (right - n - 2, y, n == 7 || n == 22 ? 3 : 1, 3);
                g.fillRect (x, bottom - 3, 12, 3);
                break;
            case SkinId::flipPhone:
                g.fillRoundedRectangle (float (r.getCentreX() - 10), y + 1.f, 20.f, 2.f, 1.f);
                for (int i : { -1, 0, 1 }) g.fillRect (r.getCentreX() + 5 * i - 1, bottom - 3, 3, 2);
                break;
            case SkinId::airPop:
                for (auto p : { juce::Point<int> (x + 8, y + 2), juce::Point<int> (right - 9, bottom - 3) })
                {
                    g.fillEllipse (p.x - 2.f, p.y - 2.f, 4.f, 4.f);
                    g.setColour (juce::Colours::white.withAlpha (.86f));
                    g.fillEllipse (p.x - 1.f, p.y - 1.f, 1.6f, 1.6f);
                    g.setColour (colour.withAlpha (.84f));
                }
                break;
            case SkinId::miniDV:
                for (const int dx : { 1, 3, 5, 9, 13 })
                {
                    g.fillRect (x + dx, y + 1, 1, 3);
                    g.fillRect (right - dx - 1, bottom - 4, 1, 3);
                }
                break;
            case SkinId::redline:
                for (int n : { 8, 12, 16 })
                    g.drawLine (float (x + n), y + 3.f, float (x + n + 1), y + 1.f, 2.f);
                g.fillRect (right - 19, bottom - 3, 12, 2);
                break;
            default: break;
        }
    }

    // An exact fill fraction across the physical strip, including the last
    // partial segment. Transparent output omits the idle positions.
    inline void strip (juce::Graphics& g, Box r, float fraction, juce::Colour colour, juce::Colour base)
    {
        if (r.isEmpty()) return;
        const auto id = getCurrentSkin();
        const int gap = id == SkinId::dolphinDeck || id == SkinId::basementRave ? 2 : 1;
        const int pitch = id == SkinId::flipPhone ? 6 : id == SkinId::dolphinDeck ? 9
                        : id == SkinId::blueberryMD ? 11 : id == SkinId::basementRave ? 16
                        : id == SkinId::purikura ? 8 : id == SkinId::airPop ? 10
                        : id == SkinId::miniDV ? 4 : id == SkinId::redline ? 7 : 13;
        const int n = juce::jlimit (1, 60, r.getWidth() / pitch);
        const int filled = juce::roundToInt (juce::jlimit (0.f, 1.f, fraction) * r.getWidth());
        const bool emptySlots = ! shouldHideModuleBackplate();
        const auto lit = Craft::readableAccentOn (colour, base, 3.3f);
        const auto dim = readableInkOn (base).withAlpha (.16f);
        for (int i = 0; i < n; ++i)
        {
            const int x = i * r.getWidth() / n;
            const int width = (i + 1) * r.getWidth() / n - x - (i + 1 < n ? gap : 0);
            const Box cell (r.getX() + x, r.getY(), width, r.getHeight());
            if (emptySlots && filled < x + width)
            {
                g.setColour (dim);
                if (id == SkinId::airPop || id == SkinId::miniDV || id == SkinId::redline)
                    drawCell (g, cell, readableInkOn (base), false);
                else
                    g.fillRect (cell);
            }
            if (filled > x)
                drawCell (g, cell.withWidth (juce::jmin (width, filled - x)), lit, true);
        }
    }

    // A local tangent and outward normal keep the very same index outlines on
    // a clock and a load meter. Append to one path per colour for batching.
    inline void indexMark (juce::Path& marks, SkinId id, juce::Point<float> centre,
                           float radius, float angle, float w, float h)
    {
        const float s = std::sin (angle), c = std::cos (angle);
        const auto at = [&] (float x, float y)
        {
            return centre + juce::Point<float> (s * (radius + y*h) + c*x*w, -c * (radius + y*h) + s*x*w);
        };
        const auto p = at (0,0);
        const auto bar = [&] (float low, float high, float skew)
        {
            marks.startNewSubPath (at (-1.f - skew, low));
            marks.lineTo (at (1.f - skew, low));
            marks.lineTo (at (1.f + skew, high));
            marks.lineTo (at (-1.f + skew, high));
            marks.closeSubPath();
        };
        switch (id)
        {
            case SkinId::blueberryMD:
                marks.startNewSubPath (at (-.95f,-.80f));
                marks.lineTo (at (.24f,-.80f)); marks.lineTo (at (.95f,-.35f));
                marks.lineTo (at (.95f,.80f)); marks.lineTo (at (-.27f,.80f));
                marks.lineTo (at (-.95f,.30f)); marks.closeSubPath();
                break;
            case SkinId::midnightVCD:
                if (h < 2.f) bar (-1.f, 1.f, 0);
                else { bar (-1.f, -.16f, 0); bar (.16f, 1.f, 0); }
                break;
            case SkinId::dolphinDeck: bar (-1.f, 1.f, .50f); break;
            case SkinId::miniDV:
                bar (-1.f, .26f, 0.f);
                if (h >= 2.f) bar (.56f, 1.f, 0.f);
                break;
            case SkinId::redline: bar (-1.15f, 1.15f, .32f); break;
            case SkinId::airPop:
                marks.addRoundedRectangle (p.x - w, p.y - h, 2*w, 2*h, juce::jmin (w, h));
                break;
            case SkinId::purikura:
            {
                const auto a = juce::jmin (w, h);
                marks.addEllipse (p.x - a, p.y - a, 2*a, 2*a);
                break;
            }
            case SkinId::basementRave:
                marks.startNewSubPath (at (-.65f,-1.f));
                marks.lineTo (at (.65f,-1.f)); marks.lineTo (at (1.18f,1.f));
                marks.lineTo (at (-1.18f,1.f)); marks.closeSubPath();
                break;
            case SkinId::flipPhone:
            {
                const auto side = juce::jmax (1, juce::roundToInt (1.75f * juce::jmin (w, h)));
                marks.addRectangle (Box (side, side).withCentre (p.roundToInt()).toFloat());
                break;
            }
            default: break;
        }
    }
}
