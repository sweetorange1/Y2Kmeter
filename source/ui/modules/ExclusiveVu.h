#pragma once

#include "source/ui/PinkXPStyle.h"
#include "source/ui/ThemeExclusive.h"

// Custom faces for the original nine skins. The emitting end of the rail
// always sits on the calibrated dB axis, regardless of skin or channel.
namespace y2k::exclusive::vu
{
    inline const char* legend (int theme) noexcept
    {
        constexpr const char* names[] { "POWER UP", "COPYING", "LUNA LEVEL", "LINE FADER",
                                         "Hg / LEVEL", "LEVEL", "PRISM", "HYPERDRIVE", "SIG > RMS" };
        return names[theme];
    }

    template<class LevelInk>
    void rail (juce::Graphics& g, int theme, juce::Rectangle<int> box, int end,
               bool paper, bool live, bool blocks, int count, juce::Colour active,
               juce::Colour cap, juce::Colour ink, juce::Colour bg, const LevelInk& at)
    {
        using Box = juce::Rectangle<int>;
        using Colour = juce::Colour;
        const int x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
        const int mid = box.getCentreY(), bottom = box.getBottom(), on = end-x;
        const auto white = juce::Colours::white;
        const auto dim = bg.interpolatedWith (ink,.18f);
        const auto shadow = bg.interpolatedWith (ink,.50f);
        const auto fill = [&] (Box r, Colour c)
        {
            if (r.isEmpty()) return;
            g.setColour (c);
            g.fillRect (r);
        };
        const auto spot = [&] (float cx, float cy, float r, Colour c)
        {
            if (r < .5f) return;
            g.setColour (c);
            g.fillEllipse (cx-r,cy-r,r*2.f,r*2.f);
        };
        const auto glint = [&] (float px, float py, float r, Colour colour)
        {
            spot (px,py,r,colour.darker (.55f));
            spot (px-r*.08f,py-r*.15f,r*.79f,colour);
            spot (px-r*.28f,py-r*.42f,r*.29f,white.withAlpha (.86f));
        };
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (box);
        if (w < 26 || h < 7)
        {
            if (paper) fill (box,dim);
            if (live) fill (box.withWidth (on),active);
            return;
        }

        if (theme == 0 || theme == 1 || theme == 8 || blocks)
        {
            const int n = juce::jlimit (2, w/3, blocks ? count : theme == 0 ? 12 : theme == 1 ? 24 : 32);
            const int d = juce::jmax (2, w / n);
            const int gap = d < 7 ? 1 : theme == 0 ? 3 : 2;
            const int ht = juce::jlimit (5,h,theme == 0 ? 2*d : theme == 1 ? h*2/3 : h);
            const int ty = mid - ht/2;
            if (theme == 1 && paper)
            {
                fill (box.withHeight (1),ink);
                fill (box.withLeft (x+1).withTrimmedTop (h-1),shadow);
                fill (box.withWidth (1),ink);
                fill (box.withTrimmedLeft (w-1),shadow);
            }
            auto cells = [&] (bool lit)
            {
                juce::Graphics::ScopedSaveState state (g);
                if (lit) g.reduceClipRegion (box.withWidth (on));
                for (int i=0; i<n; ++i)
                {
                    int left=x+i*w/n;
                    if (lit && left>=end) break;
                    const int wid = x+(i+1)*w/n-left-gap;
                    const auto c = lit ? at ((i+.5f)/n) : dim;
                    const Box cell (left+gap/2,ty,wid,ht);
                    if (theme == 0)
                    {
                        const int cut = juce::jmin (h/6, wid/4, 3);
                        fill (cell.reduced (cut,0), c);
                        fill (cell.reduced (0,cut), c);
                        if (lit && cut>0)
                        {
                            fill (cell.reduced (cut).withHeight (cut),white.withAlpha (.6f));
                            fill (cell.reduced (cut).withTrimmedTop (ht-3*cut),c.darker (.55f));
                        }
                    }
                    else if (theme == 8)
                    {
                        for (int j = 0; j < ht; j+=4)
                            fill ({left,ty+j,wid,juce::jmin (ht-j,3)},c);
                    }
                    else if (theme == 7)
                    {
                        juce::Path path;
                        const auto a = cell.toFloat();
                        path.addQuadrilateral (a.getCentreX(),a.getY(),a.getRight(),a.getY(),
                                               a.getCentreX(),a.getBottom(),a.getX(),a.getBottom());
                        g.setColour (c);
                        g.fillPath (path);
                    }
                    else if (theme == 6 || theme == 4)
                    {
                        const auto r = .48f * juce::jmin (ht,wid);
                        const int nBubbles = juce::jlimit (1,6,ht/juce::jmax (2,wid));
                        for (int k=0;k<nBubbles;++k)
                            glint (left + wid*.5f,ty+(k+.5f)*ht/nBubbles,r,c);
                    }
                    else
                    {
                        fill (cell,c);
                        if (theme == 2 || theme == 3)
                        {
                            fill (cell.withHeight (ht/3),white.withAlpha (.52f));
                            fill (cell.withTrimmedTop (ht*3/4),c.darker (.31f));
                        }
                    }
                }
            };
            if (paper) cells (false);
            if (! live || on < 1) return;
            cells (true);
            const int unit = juce::jmin (w/16,h/10,w/96+1);
            if (theme == 0 && unit > 0)
            {
                // A little star coin rides on the last powered block.
                const int cx = juce::jlimit (x+5*unit,x+w-5*unit,end);
                const char* coin[] { "...##...", ".######.", ".##..##.", "###..###",
                                     "###..###",".##..##.",".######.","...##..." };
                fill ({cx-4*unit,mid-4*unit,8*unit,8*unit},ink);
                for (int j=0;j<8;++j)
                    for (int i=0;i<8;++i)
                        if (coin[j][i]=='#')
                            fill ({cx+(i-4)*unit,mid+(j-4)*unit,unit,unit},bg);
            }
            if (theme == 1 && unit>0)
            {
                // A folded document rides the progress edge, even when the
                // meter runs backwards. Clip it at either end of the track.
                const int f = juce::jlimit (x+4*unit,box.getRight()-4*unit,end);
                const Box page (f-3*unit,mid-4*unit,6*unit,8*unit);
                fill (page,ink); fill (page.reduced (1),bg);
                fill ({f+unit,mid-4*unit,2*unit,2*unit},ink);
                for (int j=0;j<3;++j) fill ({f-2*unit,mid+(2*j-1)*unit,4*unit,unit},active);
            }
            if (theme == 8)
            {
                const int chevron = juce::jmin (h/3, w/20);
                juce::Path cursor;
                cursor.addTriangle ((float)end,(float)mid,(float)end-chevron,(float)mid-chevron,
                                    (float)end-chevron,(float)mid+chevron);
                g.setColour (ink);
                g.fillPath (cursor);
                fill ({end-1,y,2,h},cap);
            }
            return;
        }

        if (theme == 2)
        {
            // Luna's glossy horizontal progress capsule with a moving lens.
            const float radius = juce::jmin (h * .5f, 14.f);
            const auto r = box.toFloat();
            if (paper)
            {
                g.setColour (dim);
                g.fillRoundedRectangle (r,radius);
                g.setColour (shadow);
                g.drawRoundedRectangle (r.reduced (.55f),radius-.55f,1.f);
            }
            if (!live || on < 1) return;
            g.reduceClipRegion (box.withWidth (on));
            juce::ColourGradient glass (white,(float)x,(float)y,active.darker (.45f),(float)x,(float)bottom,false);
            glass.addColour (.19,active.interpolatedWith (white,.72f));
            glass.addColour (.51,active);
            glass.addColour (.89,active.interpolatedWith (white,.34f));
            g.setGradientFill (glass);
            g.fillRoundedRectangle (r.reduced (1.f),radius-.5f);
            glint (end-radius,(float)mid,radius*.89f,active);
            return;
        }
        if (theme == 3)
        {
            // Brushed horizontal line fader and precision cursor.
            const int d = juce::jmin (w / 12, h * 2 / 3);
            if (paper)
            {
                fill ({x,mid-2,w,4},shadow);
                for (int j=0;j<41;++j)
                {
                    const int tick = j%5 == 0 ? h/3 : h/6;
                    fill ({x+j*(w-1)/40,mid-tick,1,2*tick},j%5 == 0 ? ink : dim);
                }
            }
            if (!live || on < 1) return;
            fill ({x,mid-1,on,3},active);
            const auto knob = Box (end-d/2,y,d,h);
            fill (knob,ink);
            juce::ColourGradient silver (white,(float)x,(float)y,shadow,(float)x,(float)bottom,false);
            silver.addColour (.14,dim);
            silver.addColour (.36,shadow);
            silver.addColour (.51,white);
            silver.addColour (.71,dim);
            g.setGradientFill (silver);g.fillRect (knob.reduced (1));
            fill ({end-1,y,2,h},active);
            for (int i:{-1,1})
                fill ({end+i*d/3,y+h/4,1,h/2},ink.withAlpha (.45f));
            return;
        }
        if (theme == 4 || theme == 6)
        {
            // Mercury pulls into one bead, glass resolves into separate lenses.
            const bool glass = theme == 6;
            const int d = juce::jmax (5,juce::jmin (h,w / 11));
            const int n = w/d;
            if (paper)
            {
                g.setColour (dim);
                if (glass)
                    for (int i=0;i<n;++i)
                        g.drawEllipse (x+i*(float)w/n,mid-.47f*d,d*.94f,d*.94f,1.5f);
                else
                    g.fillRoundedRectangle (x*1.f,mid-h*.145f,w*1.f,h*.29f,h*.13f);
            }
            if (! live || on<1) return;
            g.reduceClipRegion (box.withWidth (on));
            if (glass)
            {
                for (int i=0;i<n && i*w/n<on;++i)
                {
                    const float t = (i+.5f)/n;
                    const float focus = juce::jmax (0.f,1.f-std::abs (end-x-t*w)/(d*2.5f));
                    const float r = d*(.28f+.19f*focus);
                    const float px = x+t*w;
                    const auto col = at (t);
                    glint (px,mid,r,col);
                    spot (px,mid+r*.26f,r*.43f,bg.withAlpha (.72f));
                }
            }
            else
            {
                const float rad = juce::jmin (.46f*h,.49f*on);
                const Box band (x,mid-h/4,on,h/2);
                juce::ColourGradient liquid (active,0.f,(float)band.getY(),active.darker (.78f),0.f,(float)band.getBottom(),false);
                liquid.addColour (.24,white);
                liquid.addColour (.36,active);
                liquid.addColour (.68,ink);
                g.setGradientFill (liquid);
                g.fillRoundedRectangle (band.toFloat(),h*.23f);
                glint (end-rad,(float)mid,rad,active);
                if (on>4.f*rad) glint (end-2.5f*rad,mid-rad*.5f,rad*.37f,cap);
            }
            return;
        }
        if (theme == 5)
        {
            // Minimal, with an independent high-resolution vernier.
            if (paper) fill ({x,mid,w,1},shadow);
            if (live && on>0)
            {
                const int d = juce::jlimit (2,10,h/4);
                fill ({x,mid-1,on,3},active);
                fill ({end-1,y,2,h},ink);
                for (int i=-6;i<=6;++i)
                    if (i != 0) fill ({end+i*d,mid-(i%3 == 0 ? d : d/2),1,i%3 == 0 ? 2*d : d},active);
                spot (end,mid,d*.79f,active);
                spot (end,mid,d*.4f,bg);
            }
            return;
        }
        if (theme == 7)
        {
            if (paper)
                for (int i=-2;i<=2;++i)
                    fill ({x,mid+i*h/6,w,1},dim);
            if (!live || on < 1) return;
            for (int i=-2;i<=2;++i)
            {
                const int offset = std::abs (i)*h/6;
                const int line = mid+i*h/6;
                const int len = juce::jmax (0,on-offset);
                fill ({x,line-2,len,5},active.withAlpha (.27f));
                fill ({x,line,len,1},i==0 ? cap : active);
            }
            const float d = h*.42f;
            juce::Path pointer;
            pointer.addQuadrilateral (end-d,mid-d,(float)end,(float)mid,end-d,mid+d,end-d*.72f,(float)mid);
            g.setColour (active);
            g.fillPath (pointer);
            g.setColour (white);
            g.strokePath (pointer,juce::PathStrokeType (1.1f));
        }
    }
}
