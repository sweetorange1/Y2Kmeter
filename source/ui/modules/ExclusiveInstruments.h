#pragma once

#include "source/ui/ThemeExclusive.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/MillenniumDolphin.h"

// Physical display elements shared by the different instruments. Positions,
// lengths and angles are supplied by the meter, never by a decorative clock.
namespace y2k::exclusive
{
    using Box = juce::Rectangle<float>;
    using Pt = juce::Point<float>;
    using Ink = juce::Colour;
    using G = juce::Graphics;
    constexpr float pi = juce::MathConstants<float>::pi;
    inline float unit (float a) { return std::isfinite (a) ? juce::jlimit (0.f, 1.f, a) : 0.f; }
    inline Ink pigment (Ink c, float contrast = 3.f)
    {
        return PinkXP::Craft::readableAccentOn (c, PinkXP::content, contrast);
    }

    template <typename... Args>
    inline void wedge (G& g, Args... coordinates)
    {
        juce::Path triangle;
        triangle.addTriangle (coordinates...);
        g.fillPath (triangle);
    }

    inline void polygon (G& g, Pt centre, float r, int sides, float angle, float inner = 1.f)
    {
        juce::Path p;
        for (int i = 0; i < sides; ++i)
        {
            const float a = angle + i * 2.f * pi / sides;
            const auto q = centre + Pt (std::cos (a), std::sin (a)) * (r * (i % 2 ? inner : 1.f));
            if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
        }
        p.closeSubPath();
        g.fillPath (p);
    }

    // A moving play head, clock hand counterweight, reel hub or dial indicator.
    inline void head (G& g, Pt p, float r, Ink c, float phase = 0)
    {
        if (r <= 0) return;
        const int style = index();
        const auto paper = PinkXP::content;
        const auto light = c.interpolatedWith (juce::Colours::white, .77f);
        const float x = p.x, y = p.y;
        const Box disc (x-r,y-r,r+r,r+r);
        g.setColour (c);
        if (r < 2.5f) { g.fillEllipse (disc); return; }
        switch (style)
        {
            case 0: // pixel star
                g.fillRect (disc.reduced (r*.68f,0)); g.fillRect (disc.reduced (0,r*.68f));
                g.fillRect (disc.reduced (r*.4f)); break;
            case 1: // document, folded corner
                g.fillRect (disc.reduced (r*.25f,0));
                g.setColour (paper); wedge (g, x,y-r,x+r*.75f,y-r,x+r*.75f,y-r*.23f);
                g.fillRect (x-.42f*r,y+.22f*r,.84f*r,.19f*r); break;
            case 2: case 6: case 15:
            {
                if (style == 2) g.fillRoundedRectangle (disc,r*.42f);
                else
                {
                    g.setColour (c.withMultipliedAlpha (.28f)); g.fillEllipse (disc);
                    g.setColour (c); g.drawEllipse (disc.reduced (r*.08f),r*.16f);
                }
                g.setColour (light); g.fillEllipse (x-r*.65f,y-r*.72f,.68f*r,.36f*r);
                if (style == 15) { g.setColour (c); g.fillEllipse (x+.52f*r,y-.99f*r,.4f*r,.4f*r); }
                break;
            }
            case 3: case 4: case 9: case 10:
            {
                if (style == 3) polygon (g,p,r,8,phase);
                else g.fillEllipse (disc);
                g.setColour (light);
                for (int i=0; i<(style==4?1:2); ++i)
                {
                    const float a = phase + pi*i;
                    wedge (g, p, p+Pt(std::cos(a),std::sin(a))*(r*.89f),
                                     p+Pt(std::cos(a+.58f),std::sin(a+.58f))*(r*.89f));
                }
                g.setColour (paper);
                if (style==9 || style==10) g.fillEllipse (disc.reduced (r*.71f));
                if (style==3) g.drawLine (x-.55f*r,y,x+.55f*r,y,1.4f);
                break;
            }
            case 5: polygon (g,p,r,3,phase); break;
            case 7: polygon (g,p,r,6,phase); g.setColour(paper);polygon (g,p,.66f*r,6,phase);break;
            case 8: for(int i=-2;i<=2;++i) g.fillRect(x-r,y+r*.38f*i,2*r,.23f*r);break;
            case 11:
                millennium::drawDolphin (g,Box (x-1.42f*r,y-.81f*r,2.84f*r,1.62f*r).toNearestInt(),c,c.withRotatedHue (.1f)); break;
            case 12:
                for(int j=0;j<2;++j)
                {
                    float k = j ? r*.84f : r;
                    g.setColour (j ? c : juce::Colours::white);
                    for(int side : {-1,1})g.fillEllipse (x+side*.43f*k-.54f*k,y-.78f*k,1.08f*k,1.08f*k);
                    wedge (g, x-.88f*k,y+.04f*k,x+.88f*k,y+.04f*k,x-.08f*k,y+.94f*k);
                }
                break;
            case 13:
                for (int i=0;i<5;++i)g.fillRect(x-r+i*r*.4f,y-r,r*(i==2?.34f:.18f),r*2);
                break;
            case 14:
                for(int i=0;i<3;++i)g.fillRect(x-r+i*r*.7f,y+r-(i+1)*.65f*r,.45f*r,(i+1)*.65f*r);
                break;
            case 16:
                for (int i:{-1,1})for(int j:{-1,1})
                {
                    g.drawLine(x+i*r,y+j*r,x+i*.35f*r,y+j*r,1.5f);
                    g.drawLine(x+i*r,y+j*r,x+i*r,y+j*.35f*r,1.5f);
                }
                g.fillEllipse(disc.reduced(.8f*r));break;
            default: polygon (g,p,r,8,phase,.43f); break;
        }
    }

    // Continuous physical lengths, clipped at the exact reading, including
    // fractional cells. The slot pitch and its material belong to the skin.
    inline void strip (G& g, Box r, float level, Ink ink, bool cursor = true)
    {
        if (r.getWidth()<2 || r.getHeight()<2) return;
        G::ScopedSaveState ss (g);
        g.reduceClipRegion (r.getSmallestIntegerContainer());
        const int style=index();
        float l=unit(level), h=r.getHeight(), y=r.getY(), x=r.getX(), w=r.getWidth();
        const auto paper=PinkXP::content;
        const auto cap=ink.interpolatedWith(juce::Colours::white,.62f);
        const auto base=paper.interpolatedWith(ink,.14f);
        const bool bare=PinkXP::shouldHideModuleBackplate();
        static constexpr float pitches[] = {7,15,18,12,13,28,18,16,5,8,13,10,20,7,6,17,14,11};
        const int n=juce::jlimit(2,80,juce::roundToInt(w/pitches[style]));
        const float dx=w/n;
        if (!bare)
        {
            g.setColour(base.withAlpha(.65f));g.fillRect(r);
            g.setColour(ink.withAlpha(.28f));
            for(int i=0;i<n;++i)g.fillRect(x+i*dx,y+h*.42f,1.f,juce::jmax(1.f,h*.16f));
        }
        if (l<=0) return;
        {
            G::ScopedSaveState lit (g);
            if (!g.reduceClipRegion(r.withWidth(w*l).getSmallestIntegerContainer())) return;
            for(int i=0;i<n && i*dx<=w*l;++i)
            {
                const float a=x+i*dx, gap=juce::jmin(1.f,dx*.2f);
                const auto cell=Box(a,y,dx-gap,h);
                g.setColour(ink);
                switch (style)
                {
                    case 0: case 14: case 11: case 8:
                    {
                        int rows=style==8?juce::jmax(1,(int)h/3):style==11?4:style==0?juce::jmax(1,(int)h/7):3;
                        for(int j=0;j<rows;++j){
                            if(style==14 && j<(2-i%3))continue;
                            g.setColour(style==11 ? ink.withRotatedHue(.038f*j):ink);
                            g.fillRect(a,y+j*h/rows,dx-(style==8?0:gap),juce::jmax(1.f,h/rows-1));
                        }
                        break;
                    }
                    case 1:
                        g.fillRect(cell.reduced(.5f,1.f));g.setColour(cap);
                        g.drawLine(a+1,y+1,a+1,y+h-1,1); g.drawLine(a+1,y+1,a+dx-2,y+1,1);break;
                    case 2: case 4: case 6: case 15:
                    {
                        const float corner=juce::jmin(h*.5f,dx*(style==2?.24f:.49f));
                        auto bead=style==4?cell.expanded(1.7f,-h*.1f):cell;
                        if(style==15) bead=cell.withSizeKeepingCentre(dx-gap,juce::jmin(dx,h)*(.64f+.15f*(i%3)));
                        g.setColour(ink.withAlpha(style==6?.45f:1.f));g.fillRoundedRectangle(bead,corner);
                        g.setColour(ink);g.drawRoundedRectangle(bead.reduced(.5f),corner,1);
                        g.setColour(cap); g.fillRoundedRectangle(bead.reduced(dx*.17f,0).withHeight(bead.getHeight()*.21f).translated(0,bead.getHeight()*.12f),2.f);
                        break;
                    }
                    case 3: case 5: case 7: case 17:
                    {
                        float d=dx*(style==17?.48f:style==7?.35f:0);
                        juce::Path p;p.addQuadrilateral(a+d,y,a+dx-gap+d,y,a+dx-gap,y+h,a,y+h);
                        if(style==7){g.strokePath(p,juce::PathStrokeType(1.6f));break;}
                        g.fillPath(p);
                        g.setColour(style==5?ink.darker(.57f):cap);
                        wedge(g,a+d,y,a+dx-gap+d,y,a,y+h);break;
                    }
                    case 9: case 10:
                        g.fillRect(cell);g.setColour(paper.withAlpha(.5f));
                        for(int j=1;j<=3;++j)g.drawLine(a,y+j*h*.24f,a+dx,y+j*h*.24f-dx*.15f,1);
                        if(style==10){g.setColour(cap);g.fillRect(a+1,y,dx-2,2.f);} break;
                    case 12:
                        g.fillRect(a,y+.4f*h,dx,.2f*h);
                        if(i%2==0)polygon(g,cell.getCentre(),juce::jmin(h*.48f,dx*.48f),10,-1.42f,.54f);
                        break;
                    case 13:g.fillRect(cell.withWidth(dx*(i%4==0?.9f:i%3==0?.26f:.6f)));break;
                    case 16:
                        g.fillRect(cell);
                        g.setColour(paper.withAlpha(.53f));
                        for(float b=0;b<h;b+=5)g.drawLine(a,y+b,a+dx,y+b-5,1.6f);
                        break;
                }
            }
        }
        g.setColour(ink); g.fillRect(x+w*l-1.f,y,1.5f,h);
        if(cursor && h>=12 && w>=3*h)
            head(g,{juce::jlimit(x+h*.5f,x+w-h*.5f,x+w*l),r.getCentreY()},h*.42f,
                 pigment(PinkXP::accent2),pi*l);
    }

    // Sweep through a 270 degree scale. With a negative value only a dormant
    // track is drawn (for unavailable sensors and unresolved pitch).
    inline void dial (G& g, Box b, float value, Ink ink, float rotation = 0.f, bool hub = true)
    {
        if (b.getWidth()<8 || b.getHeight()<8) return;
        G::ScopedSaveState guard(g);
        g.reduceClipRegion(b.getSmallestIntegerContainer());
        const int skin=index();
        const auto c=b.getCentre();
        const float r=juce::jmin(b.getWidth(),b.getHeight())*.465f, t=unit(value);
        const float a0=pi*.75f+rotation, span=pi*1.5f;
        const auto pt=[&](float a,float k){return c+Pt(std::cos(a),std::sin(a))*(r*k);};
        static constexpr int ticks[]={28,15,22,30,38,12,18,24,48,36,20,22,12,48,16,18,24,30};
        const int n=juce::jmin(ticks[skin],juce::jmax(8,int(r*1.25f)));
        const auto dark=PinkXP::content.interpolatedWith(ink,.21f);
        for(int i=0;i<n;++i)
        {
            const float a=a0+(i+.5f)*span/n;
            const bool lit=i+.5f<t*n;
            if (!lit && PinkXP::shouldHideModuleBackplate()) continue;
            const auto color=lit?ink:dark;
            g.setColour(color);
            const float q=r*.92f*std::sin(span*.5f/n);
            if(skin==2||skin==4||skin==6||skin==12||skin==15){
                auto p=pt(a,.88f);float k=juce::jmax(1.f,q*(skin==4?1.31f:skin==15?.56f+.20f*(i%3):.86f));
                if(skin==12 && lit && i%3==0)polygon(g,p,k*1.25f,10,a,.5f);
                else if(skin==6 || skin==15)g.drawEllipse(p.x-k,p.y-k,k+k,k+k,juce::jmax(1.f,k*.36f));
                else g.fillEllipse(p.x-k,p.y-k,k+k,k+k);
                if(lit && k>=3){g.setColour(juce::Colours::white.withAlpha(.84f));g.fillEllipse(p.x-k*.56f,p.y-k*.68f,k*.74f,k*.52f);}
            }
            else if(skin==0||skin==14||skin==8||skin==1){
                auto p=pt(a,.89f);float k=juce::jmax(.9f,q*.81f);
                g.fillRect(p.x-k,p.y-k,2*k,2*k);
                if (skin==14||skin==8){p=pt(a,.73f);g.fillRect(p.x-k*.65f,p.y-k*.65f,1.3f*k,1.3f*k);}
            }
            else{
                const float skew=(skin==17||skin==7? .11f : 0.f);
                const auto p=pt(a-skew,skin==13?.61f:skin==5?.86f:skin==9?.8f:.72f),z=pt(a,.99f);
                g.drawLine(juce::Line<float>(p,z),juce::jmax(1.f,q*(skin==13?(i%3==0?1.45f:.54f):skin==5?.43f:1.41f)));
                if(skin==3||skin==9||skin==16||skin==10){
                    g.setColour(lit?ink.interpolatedWith(juce::Colours::white,.67f):dark);
                    g.drawLine(juce::Line<float>(pt(a,.76f),pt(a,.85f)),juce::jmax(1.f,q));
                }
            }
        }
        if(value>=0){
            const float a=a0+span*t;
            auto tip=pt(a,.8f);
            g.setColour(ink);
            auto stem=pt(a,.31f);
            g.drawLine(juce::Line<float>(stem,tip),juce::jmax(1.f,r*.045f));
            if(r>18)polygon(g,tip,r*.095f,3,a);
        }
        if(hub)head(g,c,r*.34f,value>=0?ink:dark,t*pi);
    }
}
