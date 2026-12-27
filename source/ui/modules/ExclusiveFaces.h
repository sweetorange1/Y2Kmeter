#pragma once

#include "source/ui/modules/ExclusiveInstruments.h"

namespace y2k::exclusive
{
    // Material cross-sections are painted at the full scale, then exposed up
    // to the actual dB position. Their highlights never chase local maxima.
    inline void levelTrack (G& g, Box slot, float ratio, Ink colour)
    {
        if (slot.isEmpty()) return;
        const int skin = index();
        const auto paper = PinkXP::content;
        const bool bare = PinkXP::shouldHideModuleBackplate();
        const auto shade = colour.interpolatedWith (paper, .58f);
        const auto light = colour.interpolatedWith (juce::Colours::white, .72f);
        const float x = slot.getX(), y = slot.getY(), w = slot.getWidth(), h = slot.getHeight();
        const float mid = slot.getCentreY(), end = x + w * unit (ratio);
        const float radius = juce::jmin (h * .48f, w * .18f);
        G::ScopedSaveState clip (g);
        if (! g.reduceClipRegion (slot.getSmallestIntegerContainer())) return;
        if (w < 18 || h < 5)
        {
            if (! bare) { g.setColour (colour.withAlpha (.14f)); g.fillRect (slot); }
            g.setColour (colour);
            g.fillRect (slot.withRight (end));
            return;
        }
        auto rect = [&] (float left, float top, float width, float height, Ink ink)
        {
            if (width <= 0 || height <= 0) return;
            g.setColour (ink);
            g.fillRect (left, top, width, height);
        };
        auto coat = [&] (Box area, float corner, bool chrome)
        {
            juce::ColourGradient grad (light, 0.f, area.getY(), shade, 0.f, area.getBottom(), false);
            grad.addColour (.16, chrome ? light : colour);
            grad.addColour (.49, colour);
            grad.addColour (.51, chrome ? colour.darker (.71f) : colour);
            grad.addColour (.84, chrome ? light : colour.darker (.29f));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (area, corner);
        };
        if (! bare)
        {
            g.setColour (colour.withAlpha (.12f));
            if (skin == 2 || skin == 4 || skin == 6 || skin == 15)
                g.fillRoundedRectangle (slot, radius);
            else if (skin == 1 || skin == 8 || skin == 14)
                g.fillRect (slot);
            else
                g.fillRect (slot.withSizeKeepingCentre (w, juce::jmax (1.f, h * .12f)));
        }
        if (end <= x) return;
        {
            G::ScopedSaveState exposed (g);
            g.reduceClipRegion (slot.withRight (end).getSmallestIntegerContainer());
            switch (skin)
            {
                case 0: case 1: case 14:
                {
                    // Power cells, bevelled progress window, monochrome LCD.
                    const int n = juce::jlimit (3, 32, int (w / (skin == 0 ? 15.f : 10.f)));
                    const float pitch = w / n;
                    for (int i = 0; i < n && x + i*pitch < end; ++i)
                    {
                        const float a = x + i*pitch;
                        const float margin = skin == 14 ? h * (.33f - .3f * i / n) : 1.f;
                        auto block = Box (a, y + margin, pitch - 1.f, h - 2*margin);
                        g.setColour (colour);
                        if (skin == 0)
                        {
                            g.fillRect (block.reduced (0.f, 1.f));
                            g.fillRect (block.reduced (1.f, 0.f));
                            rect (a + 2, y + 2, pitch - 5, 2, light);
                            rect (a + 1, block.getBottom() - 3, pitch - 3, 2, colour.darker (.45f));
                        }
                        else
                        {
                            g.fillRect (block);
                            if (skin == 1)
                            {
                                rect (a, y + 1, 1, h - 2, light);
                                rect (a, y + 1, pitch - 1, 1, light);
                            }
                        }
                    }
                    break;
                }
                case 2: case 4: case 6:
                {
                    auto capsule = slot.withRight (end).reduced (0.f, .7f);
                    auto r = juce::jmin (radius, capsule.getWidth() * .5f);
                    if (skin == 6)
                    {
                        g.setColour (colour.withAlpha (.24f));
                        g.fillRoundedRectangle (capsule, r);
                        g.setColour (colour);
                        g.drawRoundedRectangle (capsule.reduced (.65f), r, 1.2f);
                        rect (x+r*.6f, mid + h*.12f, end-x-r*1.2f, 1.5f, colour);
                    }
                    else coat (capsule, r, skin == 4);
                    if (capsule.getWidth() > 2*r)
                    {
                        g.setColour (light);
                        g.fillRoundedRectangle (x+r, y+h*.17f, end-x-2*r, h*.12f, h*.06f);
                    }
                    break;
                }
                case 3: case 9: case 10:
                {
                    const float thickness = skin == 3 ? .48f : .66f;
                    auto barrel = slot.withSizeKeepingCentre (w, h * thickness);
                    coat (barrel, 0.f, skin == 3);
                    if (skin == 9)
                    {
                        for (int i = 1; i < 5; ++i)
                            rect (x+w*i/5, barrel.getY(), 2.f, barrel.getHeight(), paper.withAlpha (.68f));
                        rect (x, y, w, 1, colour);
                    }
                    if (skin == 10)
                    {
                        rect (x, y+h-2, w, 2, colour);
                        rect (x, y, w, 1, shade);
                    }
                    break;
                }
                case 5: case 8: case 16:
                {
                    const float t = skin == 8 ? .22f : .12f;
                    rect (x, mid - h*t, w, h*t*2.f, colour);
                    if (skin == 8)
                        rect (x, mid-1, w, 2, light);
                    if (skin == 16)
                    {
                        rect (x, mid-h*.26f, w, 1.5f, colour);
                        rect (x, mid+h*.24f, w, 1.5f, colour);
                        for (int i = 0; i < 10; ++i)
                            rect (x+w*i*.1f, mid-h*.31f, 1, h*.62f, paper);
                    }
                    break;
                }
                case 7: case 13: case 17:
                {
                    const int n = juce::jlimit (3, 23, int (w / (skin == 13 ? 9.f : 16.f)));
                    const float p = w/n;
                    for (int i = -1; i < n && x + i*p < end; ++i)
                    {
                        const float a = x + i*p;
                        const float v = skin == 17 ? (1.f - juce::jmax (i, 0) / float(n)) * .64f : .08f;
                        if (skin == 13)
                        {
                            rect (a, y, p*(i%3 == 0 ? .42f : .79f), h*.75f, colour);
                            rect (a, y+h*.84f, p-1, h*.16f, shade);
                            continue;
                        }
                        juce::Path lightBar;
                        lightBar.addQuadrilateral (a+p*.55f,y+h*v,a+p*1.38f,y+h*v,a+p*.83f,y+h,a,y+h);
                        g.setColour (skin == 17 && i > n*.8f ? pigment (PinkXP::accent2) : colour);
                        if (skin == 17) g.fillPath (lightBar);
                        else
                        {
                            g.strokePath (lightBar, juce::PathStrokeType (1.3f));
                            g.setColour (colour.withAlpha (.23f));
                            g.fillPath (lightBar);
                        }
                    }
                    break;
                }
                case 11: case 12:
                {
                    // Sonar waterline and a single cut-paper ribbon. Fixed
                    // wavelengths prevent a flicker when a new crest arrives.
                    juce::Path line;
                    const int steps = juce::jlimit (16, 148, int(w / 2));
                    for (int i = 0; i <= steps; ++i)
                    {
                        const float t = i / float(steps);
                        const float height = mid + h * (.13f * std::sin (t * pi * 6) + .06f * std::sin (t * pi * 12));
                        if (i == 0) line.startNewSubPath (x, height);
                        else line.lineTo (x+t*w, height);
                    }
                    if (skin == 11)
                    {
                        auto fill = line;
                        fill.lineTo (x+w,y+h); fill.lineTo (x,y+h); fill.closeSubPath();
                        g.setColour (colour.withAlpha (.27f)); g.fillPath (fill);
                        g.setColour (colour);
                        g.strokePath (line, juce::PathStrokeType (2.f));
                        rect (x,y+h-2,w,2,colour);
                    }
                    else
                    {
                        for (auto t : { .57f, .44f, .09f })
                        {
                            g.setColour (t == .44f ? colour : t == .57f ? shade : light);
                            g.strokePath (line, juce::PathStrokeType (h*t, juce::PathStrokeType::curved));
                        }
                    }
                    break;
                }
                case 15:
                {
                    int n = juce::jlimit (2, 24, int (w / juce::jmax (9.f,h*.8f)));
                    float pitch = w / n;
                    for (int i = 0; i < n && x+i*pitch < end; ++i)
                    {
                        const float d = juce::jmin (pitch, h) * (i%3 == 1 ? .9f : .69f);
                        coat (Box (x+(i+.5f)*pitch-d*.5f, mid-d*.5f,d,d),d*.5f,false);
                    }
                    break;
                }
            }
        }
        const float span = skin == 5 || skin == 3 ? .88f : .65f;
        rect (end-1.f,mid-span*h*.5f,1.5f,h*span,colour);
    }

    // A compact physical dial, also used for the three movements of the clock.
    inline void movement (G& g, Box b, float ratio, Ink ink, bool clock)
    {
        const int skin = index();
        const auto c = b.getCentre();
        const float r = juce::jmin (b.getWidth(), b.getHeight())*.46f, t = unit (ratio);
        if (r < 6.f) return;
        const float arc = (clock ? 2.f : 1.5f)*pi, start = clock ? -pi*.5f : pi*.75f;
        const auto shadow = ink.withAlpha (.21f);
        auto point = [&] (float u, float size)
        {
            const auto a = start + arc*u;
            return c + Pt (std::cos (a), std::sin (a)) * (r*size);
        };
        auto circle = [&] (float scale, Ink colour, float width)
        {
            g.setColour (colour);
            g.drawEllipse (c.x-r*scale,c.y-r*scale,r*2*scale,r*2*scale,width);
        };
        auto ray = [&] (float u, float inner, float outer, float width, Ink colour)
        {
            g.setColour (colour);
            g.drawLine ({point (u,inner), point (u,outer)},width);
        };
        const bool bare = PinkXP::shouldHideModuleBackplate();
        if (! bare)
        {
            if (skin == 3 || skin == 9 || skin == 10 || skin == 17)
            {
                circle (.98f, ink, 1.3f);
                circle (.89f, shadow, r*.1f);
            }
            if (skin == 6 || skin == 2 || skin == 4 || skin == 15)
            {
                g.setColour (ink.withAlpha (.09f));
                g.fillEllipse (c.x-r,c.y-r,r+r,r+r);
                g.setColour (juce::Colours::white.withAlpha (.46f));
                g.fillEllipse (c.x-r*.48f,c.y-r*.65f,r*.66f,r*.19f);
            }
        }
        if (skin == 0 || skin == 1 || skin == 8 || skin == 13 || skin == 14 || skin == 16)
        {
            // Centre-out shutters leave a precise, continuous aperture between the leaves.
            const int n = skin == 13 ? 12 : skin == 0 ? 6 : skin == 1 ? 4 : 8;
            for (int i = 0; i < n; ++i)
            {
                const float v = float(i)/n;
                const float inner = .42f-.28f*t;
                juce::Path blade;
                blade.startNewSubPath (point (v,inner));
                blade.lineTo (point (v,.95f));
                blade.lineTo (point (v+.84f/n,skin == 14 ? .68f : .94f));
                blade.lineTo (point (v+.5f/n,inner));
                blade.closeSubPath();
                if (v >= t && bare) continue;
                g.setColour (v < t ? ink : shadow);
                g.fillPath (blade);
            }
            ray (t,.15f,1.f,1.6f,ink);
            return;
        }
        const int ticks = skin == 5 ? 4 : skin == 17 ? 24 : skin == 11 ? 16 : 12;
        for (int k = 0; k < ticks; ++k)
        {
            const float u = k/float(ticks);
            if (u >= t && bare) continue;
            const auto colour = u < t ? ink : shadow;
            if (skin == 12 || skin == 15 || skin == 4)
            {
                const auto p = point (u,.86f);
                float d = r * (k%3 == 0 ? .144f : .078f);
                g.setColour (colour);
                if (k%3 == 0 && skin == 12) polygon (g,p,d,10,-pi*.5f,.49f);
                else if (skin == 15) g.drawEllipse (p.x-d,p.y-d,d+d,d+d,r*.049f);
                else g.fillEllipse (p.x-d,p.y-d,d+d,d+d);
            }
            else ray (u,.64f,.92f,juce::jmax (1.f,r*(skin == 5 ? .06f : .095f)),colour);
        }
        if (skin != 5 && skin != 12)
        {
            juce::Path sweep;
            sweep.addCentredArc (c.x,c.y,r*.57f,r*.57f,0,start+pi*.5f,start+pi*.5f+t*arc,true);
            g.setColour (ink.withAlpha (.72f));
            g.strokePath (sweep, juce::PathStrokeType (r*(skin == 7 ? .12f : .057f)));
        }
        ray (t,0.f,.85f,juce::jmax (1.f,r*.066f),ink);
        g.setColour (ink);
        if (skin == 12 || skin == 11 || skin == 15) head (g,c,r*.32f,ink);
        else g.fillEllipse (c.x-r*.13f,c.y-r*.13f,r*.26f,r*.26f);
    }
}
