#pragma once

#include "source/ui/modules/ExclusiveFaces.h"
#include "source/i18n/Localisation.h"
#include "source/ui/palette/ModulePalette.h"

namespace y2k::exclusive::loudness
{
using Rect = juce::Rectangle<int>;

// The first enabled metric drives the large face. Keep the entire face and
// readout in the same hit rectangle so the Toybox sweep follows the instrument.
inline Rect takeFace (Rect& area, int count)
{
    const int w = area.getWidth(), h = area.getHeight();
    if (count == 1 && w >= 88 && h >= 52) return area;
    if (w >= 178 && h >= 92 && h >= 19 * (count - 1))
    {
        auto face = area.removeFromLeft (juce::jmin (w - 103, w * 45 / 100));
        area.removeFromLeft (4);
        return face;
    }
    if (w >= 97 && h >= 100 + 27 * (count - 1))
    {
        auto face = area.removeFromTop (juce::jmin (h - 27 * (count - 1), h / 2 + 12));
        area.removeFromTop (3);
        return face;
    }
    return {};
}

struct Reading
{
    int id;
    float db, floor, target;
    palette::PaletteId paletteId;
    bool lufs() const { return id < 3; }
    bool over() const { return id == 3 && db >= 0.f; }
    bool guides() const { return ! PinkXP::shouldHideModuleGuides(); }
    bool showTarget() const { return lufs() && target >= floor && target <= 0 && guides(); }
    float norm (float x) const { return unit (1.f - x / floor); }
    float level() const { return norm (db); }
    Ink zone (float u) const
    {
        const float valueDb = floor*(1-u);
        if (paletteId == palette::PaletteId::theme)
        {
            const auto primary = palette::meterPrimaryOn (PinkXP::content, 4.f);
            if (valueDb <= (lufs() ? -14.f : -9.f)) return primary;
            const auto crest = accent();
            return valueDb > (lufs() ? -9.f : -3.f) ? crest : primary.interpolatedWith (crest,.43f);
        }
        return pigment (palette::levelMeterZoneColour (paletteId, valueDb, lufs()), 3.4f);
    }
    juce::String title() const
    {
        constexpr const char* names[] = { "Momentary", "Short-term", "Integrated", "True Peak", "RMS" };
        return y2k::tr (names[id]);
    }
    Ink accent() const { return pigment (palette::levelMeterAccentCap (paletteId, PinkXP::accent2)); }
    juce::String value() const
    {
        return std::isfinite (db) && db > -140 ? juce::String (db, 1) : juce::String ("--");
    }
    const char* name() const
    {
        constexpr const char* names[] = { "M", "S", "I", "TP", "RMS" };
        return names[id];
    }
    const char* units() const { return lufs() ? "LUFS" : id == 3 ? "dBTP" : "dBFS"; }
};

// Material, graduated scale and mechanism share a 120 x 100 design space.
// All pointers are absolute levels, with no decorative motion or extra lag.
struct Dial
{
    G& g;
    const Reading& m;
    float scale;
    const float u = m.level();
    const Ink bg = PinkXP::content, ink = PinkXP::readableInkOn (bg);
    const Ink a = m.zone (.33f), b = m.accent(), face = bg.interpolatedWith (a,.14f);
    const Ink rim = bg.interpolatedWith (ink,.48f);
    const Ink light = a.interpolatedWith (juce::Colours::white,.82f);
    const Ink dark = a.interpolatedWith (juce::Colours::black,.58f);
    const Ink hot = pigment (m.over() ? PinkXP::danger : a);
    static Pt ray (float angle, float r) { return {std::cos (angle)*r, std::sin (angle)*r}; }
    void rect (Box q, Ink c, float r = 0) const
    {
        if (q.isEmpty()) return;
        g.setColour (c);
        if (r > 0) g.fillRoundedRectangle (q,r); else g.fillRect (q);
    }
    void edge (Box q, Ink c, float w=1.5f, float r=0) const
    {
        g.setColour (c);
        if (r>0) g.drawRoundedRectangle (q,r,w); else g.drawRect (q,w);
    }
    void line (Pt p, Pt q, Ink c, float w=1.45f) const
    {
        g.setColour (c);
        g.drawLine ({p,q},juce::jmax (.8f/scale,w));
    }
    void dot (Pt p, float r, Ink c) const
    {
        g.setColour (c);
        g.fillEllipse (p.x-r,p.y-r,2*r,2*r);
    }
    void stroke (const juce::Path& p, Ink c, float w) const
    {
        g.setColour (c);
        g.strokePath (p,juce::PathStrokeType (w,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    }
    void fill (const juce::Path& p, Ink c) const { g.setColour (c); g.fillPath (p); }
    void arc (Pt p, float r, float from, float to, Ink c, float w) const
    {
        if (to <= from) return;
        juce::Path path;
        path.addCentredArc (p.x,p.y,r,r,0,from+pi*.5f,to+pi*.5f,true);
        stroke (path,c,w);
    }
    void star (Pt p, float r, Ink c, int n=4) const
    {
        g.setColour (c);
        polygon (g,p,r,2*n,-pi*.5f,n==4?.29f:.53f);
    }
    void type (Pt p, juce::String s, Ink c, float h=10.f) const
    {
        if (!m.guides() || scale*h<6.4f) return;
        g.setColour (c);
        g.setFont (PinkXP::instrumentFont (h));
        g.drawText (s,Box(p.x-18,p.y-h*.6f,36,h*1.2f),juce::Justification::centred,false);
    }
    void enamel (Box q, float radius, Ink base, bool vertical=false) const
    {
        const auto white = base.interpolatedWith (juce::Colours::white,.82f);
        juce::ColourGradient colour (base.darker(.55f),q.getX(),q.getY(),base.darker(.7f),
                                    vertical?q.getRight():q.getX(),vertical?q.getY():q.getBottom(),false);
        colour.addColour (.24,white);
        colour.addColour (.47,base);
        colour.addColour (.78,base.brighter(.23f));
        g.setGradientFill (colour);
        g.fillRoundedRectangle (q,radius);
    }
    void sphere (Pt p, float r, Ink c) const
    {
        juce::ColourGradient tint (light,p.x-r*.35f,p.y-r*.45f,c.darker(.58f),p.x+r*.68f,p.y+r*.56f,true);
        tint.addColour (.51,c);
        g.setGradientFill (tint);
        g.fillEllipse (p.x-r,p.y-r,2*r,2*r);
        dot (p-Pt(r*.32f,r*.42f),r*.14f,juce::Colours::white);
    }
    void notch (Pt p) const
    {
        g.setColour (ink);
        polygon (g,p,5.1f,4,0);
        g.setColour (bg);
        polygon (g,p,2.6f,4,0);
    }
    void ticks (Pt centre, float radius, float start, float span, int steps) const
    {
        if (!m.guides()) return;
        for (int i=0; i<=steps; ++i)
        {
            const float f=float(i)/steps, q=start+span*f;
            line (centre+ray(q,radius),centre+ray(q,radius-(i%3?3.f:6.f)),i%3?rim:ink,i%3?1.2f:2.f);
        }
        if (m.showTarget()) notch (centre+ray(start+span*m.norm(m.target),radius-1));
    }
    void verticalScale (float x, float top, float height, float sign=1) const
    {
        if (!m.guides()) return;
        for (int i=0; i<=10; ++i)
        {
            const float y=top+height*.1f*i;
            line ({x,y},{x+sign*(i%5?3.f:8.f),y},i%5?rim:ink);
        }
        if (m.showTarget()) notch ({x,top+height*(1-m.norm(m.target))});
    }
    void arcade() const
    {
        // Block tower with a little rocket travelling on the left rail.
        rect ({45,4,39,92},ink); rect ({47,6,35,88},bg);
        for (int i=0;i<10;++i)
        {
            const float y=85-8.5f*i;
            const auto c=face.interpolatedWith (m.zone ((i+.5f)*.1f),unit (10*u-i));
            rect ({50,y,29,7},c); rect ({51,y,26,1.5f},c.brighter(.6f));
            rect ({75,y+2,4,5},c.darker(.27f));
        }
        const float y=90-80*u;
        rect ({23,y-9,6,4},b); rect ({20,y-5,12,13},ink);
        rect ({16,y+1,4,8},a); rect ({32,y+1,4,8},a);
        rect ({24,y-3,4,4},dark); rect ({24,y+8,4,5},b);
        rect ({39,y-1,43,2},ink); rect ({11,32,2,4},a); rect ({34,65,3,3},ink);
        verticalScale (88,10,80);
        star ({104,28},6,b); star ({17,78},4,a);
    }
    void desktop() const
    {
        // Classic bevelled volume fader with a bank of indicator lamps.
        rect ({21,4,78,92},face);
        edge ({21,4,78,92},rim);
        line ({22,95},{22,5},ink,2); line ({22,5},{98,5},ink,2);
        rect ({46,12,8,76},rim); rect ({48,13,4,74},ink);
        verticalScale (34,16,68,-1);
        for (int i=0; i<12; ++i)
        {
            const auto c=bg.interpolatedWith (m.zone ((i+.5f)/12),unit(u*12-i));
            rect ({72,80-6.f*i,18,5},c);
            rect ({73,80-6.f*i,16,1},c.brighter(.65f));
        }
        const float y=84-68*u;
        rect ({36,y-8,29,19},ink); rect ({37,y-7,26,16},light); rect ({39,y-5,24,14},face);
        rect ({39,y-1,24,3},a);
    }
    void luna() const
    {
        const Pt p {60,53};
        constexpr float q=.74f*pi, d=1.52f*pi;
        arc (p,43,q,q+d,face,7); arc (p,43,q,q+u*d,a,7);
        ticks (p,44,q,d,24);
        dot (p,34,dark); sphere (p,32,a); dot (p,25,face); sphere (p,23,b);
        const auto tip=p+ray(q+d*u,29);
        line (p+ray(q+d*u,13),tip,dark,6); line (p+ray(q+d*u,13),tip,light,2.4f);
        dot (tip,4,dark); dot (tip,2.6f,light);
        type ({60,92},m.units(),ink,11);
    }
    void vernier() const
    {
        enamel ({51,6,18,87},2,rim,true);
        rect ({54,10,4,80},dark);
        rect ({54,82-u*64,4,64*u+6},b);
        enamel ({31,4,58,9},1,rim);
        enamel ({31,88,58,9},1,rim);
        for (float x : {36.f,84.f})
        {
            enamel ({x-3,12,6,77},1,rim,true);
            dot ({x,8},2,ink); dot ({x,92},2,ink);
        }
        const float y=82-64*u;
        enamel ({29,y-7,62,14},1,a); edge ({29,y-7,62,14},ink);
        line ({30,y},{90,y},ink,2); dot ({60,y},5,dark); dot ({60,y},3,b);
        line ({23,y},{29,y},b,3); line ({91,y},{96,y},b,3);
        verticalScale (20,18,64,-1);
        verticalScale (100,18,64);
    }
    void mercury() const
    {
        // An open manometer. The counter-column moves against the signal.
        juce::Path pipe;
        pipe.startNewSubPath (32,12); pipe.lineTo (32,64);
        pipe.cubicTo (32,96,82,96,82,64); pipe.lineTo (82,12);
        stroke (pipe,ink,21); stroke (pipe,a,18); stroke (pipe,face,13);
        const float y=70-56*u;
        juce::Path fluid;
        fluid.startNewSubPath (32,y); fluid.lineTo (32,67);
        fluid.cubicTo (32,94,82,94,82,67); fluid.lineTo (82,20+46*u);
        stroke (fluid,dark,13); stroke (fluid,b,10);
        sphere ({32,y},8,b); sphere ({82,20+46*u},7,a);
        verticalScale (17,14,56,-1);
        sphere ({57,42},7+u*5,a);
    }
    void balance() const
    {
        const Pt p {60,50};
        const float dial=pi*(.75f+1.5f*u);
        line ({60,6},{60,94},rim,1);
        arc (p,43,.75f*pi,2.25f*pi,rim,1.4f);
        ticks (p,43,.75f*pi,1.5f*pi,18);
        const auto q=ray(dial,43);
        line (p-q*.36f,p+q,ink,2.4f);
        dot (p-q*.36f,4,ink); dot (p+q,8,a); dot (p,6,ink); dot (p,3,bg);
        type ({35,90},juce::String ((int)m.floor),ink,12);
        type ({86,90},"0",ink,12);
    }
    void globe() const
    {
        const Pt p {60,50};
        sphere (p,43,a); dot (p,40,face);
        const float y=89-78*u;
        {
            G::ScopedSaveState mask (g);
            juce::Path bowl; bowl.addEllipse (21,11,78,78); g.reduceClipRegion (bowl);
            if (y < 89.f) enamel ({20,y,80,84},3,a,true);
            rect ({21,y,78,2},b);
            for (int i=0;i<3;++i)
                sphere ({44+17.f*i,y+9+12.f*i},3.5f+i,b);
        }
        arc (p,36,pi*1.14f,pi*1.53f,light,3);
        arc (p,36,pi*.14f,pi*.35f,light,1.4f);
        verticalScale (107,11,78);
    }
    void tunnel() const
    {
        for (int i=8;i>=0;--i)
        {
            const float z=1-i*.096f;
            const auto c=face.interpolatedWith (i%2?a:b,unit(9*u-i));
            juce::Path gate;
            gate.addPolygon ({60,50},6,z*50,pi*.5f);
            stroke (gate,c.withAlpha(.14f),6); stroke (gate,c,1.6f);
        }
        dot ({60,50},2+u*4,ink);
        if (m.showTarget()) notch ({10+43*m.norm(m.target),50});
    }
    void phosphor() const
    {
        const float x=12+u*96;
        if (m.guides())
            for (int i=0;i<9;++i)
            {
                const float t=12+12.f*i;
                line ({t,20},{t,81},a.withAlpha(.31f),1);
                line ({t,45},{t,55},a,1);
            }
        for (int j=0;j<2;++j)
        {
            juce::Path scan;
            scan.startNewSubPath (8,50); scan.lineTo (x-10,50);
            scan.lineTo (x-5,50+14*u); scan.lineTo (x,50-41*u);
            scan.lineTo (x+5,50+24*u); scan.lineTo (x+10,50); scan.lineTo (116,50);
            stroke (scan,j?ink:a.withAlpha(.28f),j?1.7f:6.f);
        }
        line ({x,9},{x,91},a,1.f); dot ({x,50-41*u},3,ink);
        if (m.showTarget()) notch ({12+96*m.norm(m.target),80});
    }
    void miniDisc() const
    {
        juce::Path casework;
        casework.startNewSubPath (10,8); casework.lineTo (92,8); casework.lineTo (110,26);
        casework.lineTo (110,92); casework.lineTo (10,92); casework.closeSubPath();
        fill (casework,face); stroke (casework,a,2);
        const Pt o {53,49};
        dot (o,38,bg); dot (o,34,face);
        arc (o,31,0,2*pi,rim,1);
        for (int j=0;j<3;++j)
        {
            arc (o,23,2*pi*j/3,2*pi*j/3+.34f,a.withAlpha(.6f),15);
        }
        for (int r : {15,19,25}) arc (o,(float)r,0,2*pi,rim,1);
        dot (o,12,ink); dot (o,9,a); dot (o,5,dark); dot (o,2,ink);
        rect ({65,44,39,11},dark); rect ({67,48,37,2},a);
        const float x=69+29*u;
        rect ({x-4,41,8,17},b); dot ({x,49},3,ink);
        arc (o,36,-pi*.5f,-pi*.5f+u*pi*1.88f,b,3.2f);
        if (m.showTarget()) notch (o+ray(-pi*.5f+m.norm(m.target)*pi*1.88f,36));
        type ({93,80},"MD",ink,12);
    }
    void videoCD() const
    {
        const Pt o {60,50};
        dot (o,42,b); dot (o,40,face);
        for (int i=0;i<12;++i)
        {
            const float t=pi/6*i;
            arc (o,27,t,t+.28f,face.interpolatedWith (b,.34f+.30f*std::sin(t*2)),12);
        }
        dot (o,17,b); dot (o,13,bg); dot (o,9,ink);
        for (int i=0;i<20;++i)
        {
            const float t=i*.1f*pi-pi*.5f;
            const auto c=rim.interpolatedWith (a,unit (u*20-i));
            line (o+ray(t,44),o+ray(t,48),c,4);
        }
        star (o+ray(u*2*pi-pi*.5f,37),9,ink);
        if (m.guides() && scale*14 >= 6.4f)
        {
            rect ({18,68,84,16},bg); edge ({18,68,84,16},ink);
            type ({60,76},"VCD",a,14);
        }
        if (m.showTarget()) notch (o+ray(m.norm(m.target)*2*pi-pi*.5f,45));
    }
    void sonar() const
    {
        // The float and the waterline share the same calibrated depth.
        rect ({9,6,86,88},face,6);
        edge ({9,6,86,88},a,1.6f,6);
        const float y=88-64*u;
        for (int j=0;j<2;++j)
        {
            const float surface=y+j*5;
            juce::Path wave;
            wave.startNewSubPath (13,surface);
            const float swell = juce::jmin (1.f, u*5.f);
            wave.cubicTo (31,surface-(13-u*9)*swell,35,surface+10*swell,53,surface);
            wave.cubicTo (67,surface-8*swell,81,surface+(8-u*8)*swell,91,surface);
            wave.lineTo (91,90); wave.lineTo (13,90); wave.closeSubPath();
            G::ScopedSaveState water (g); g.reduceClipRegion (juce::Rectangle<int> (13,10,78,80));
            fill (wave,a.withAlpha (j?.56f:.36f)); stroke (wave,j?b:a,1.6f);
        }
        y2k::millennium::drawDolphin (g,{29,juce::roundToInt(y-20),46,26},ink,a);
        dot ({79,y-17},2,a); dot ({85,y-21},1.7f,b);
        verticalScale (100,24,64); line ({92,y},{105,y},b,3);
    }
    void sticker() const
    {
        const auto paper=bg.interpolatedWith (juce::Colours::white,.89f);
        const auto outline=ink.interpolatedWith (juce::Colours::black,.38f);
        juce::Path heart;
        heart.startNewSubPath (59,28);
        heart.cubicTo (35,-4,0,31,30,60);
        heart.quadraticTo (45,75,59,84);
        heart.cubicTo (65,78,106,51,95,29);
        heart.cubicTo (88,11,71,12,59,28);
        stroke (heart,outline,11); stroke (heart,paper,9); fill (heart,face);
        const float y=84-68*u;
        {
            G::ScopedSaveState mask (g); g.reduceClipRegion (heart);
            rect ({15,y,83,70},a.interpolatedWith (paper,.35f));
            rect ({15,y,83,2.4f},b);
            for (int i=0;i<7;++i) line ({29+9.f*i,52},{34+9.f*i,52},paper,1.6f);
        }
        stroke (heart,outline,2);
        arc ({40,37},12,pi*1.08f,pi*1.51f,paper,4);
        dot ({45,41},2.7f,outline); dot ({71,41},2.7f,outline);
        arc ({58,41},4.5f,.18f,pi-.18f,outline,2.1f);
        for (float x : {40.f,76.f}) rect ({x-4,46,9,3},a,1.5f);
        auto charm=[&](Pt p,float r,int n)
        {
            star (p,r+5,outline,n); star (p,r+3,paper,n); star (p,r,b,n);
        };
        charm ({29,70},10,5); charm ({87,17},8,4);
        star ({12,26},5,b); star ({83,82},6,a);
        verticalScale (105,16,68);
        line ({101,y},{111,y},a,2.8f);
    }
    void booth() const
    {
        for (float sign : {-1.f,1.f})
        {
            const Pt hinge {60+sign*44,15};
            dot (hinge,9,ink); dot (hinge,5,bg); dot (hinge,3,b);
            const float x=60+sign*(43-42*u);
            juce::Path beam;
            beam.addTriangle (hinge,Pt(x-12,85),Pt(x+12,85));
            fill (beam,(sign<0?a:b).withAlpha (.39f));
            line (hinge,{x,85},sign<0?ink:b,1.6f);
            rect ({x-11,84,22,6},ink);
        }
        for (int i=0;i<6;++i)
        {
            const float w=18+4.f*i;
            rect ({60-w*.5f,18+i*9.f,w,6},face.interpolatedWith (a,unit(6*u-i)));
        }
        if (m.showTarget()) notch ({60,18+54*m.norm(m.target)});
        type ({60,74},"B1",ink,13);
    }
    void flip() const
    {
        rect ({13,8,94,84},face,9); edge ({13,8,94,84},ink,2.2f,9);
        rect ({41,15,38,4},ink,2);
        for (int i=0;i<7;++i)
        {
            const float h=6+i*6.f;
            rect ({24+10.f*i,66-h,8,h},rim.withAlpha(.31f));
            rect ({24+10.f*i,66-h,8*unit(u*7-i),h},a);
        }
        edge ({24,72,69,12},ink,2); rect ({93,75,3,6},ink);
        rect ({27,75,u*63,6},ink);
        if (m.showTarget()) notch ({27+63*m.norm(m.target),71});
    }
    void soda() const
    {
        juce::Path bottle;
        bottle.startNewSubPath (47,14); bottle.lineTo (47,25);
        bottle.cubicTo (47,35,31,31,31,50); bottle.lineTo (31,86);
        bottle.quadraticTo (31,96,42,94); bottle.lineTo (77,94);
        bottle.quadraticTo (89,96,89,86); bottle.lineTo (89,50);
        bottle.cubicTo (89,33,73,36,73,25); bottle.lineTo (73,14); bottle.closeSubPath();
        fill (bottle,face);
        const float y=93-76*u;
        {
            G::ScopedSaveState mask (g); g.reduceClipRegion (bottle);
            enamel ({30,y,60,86},2,a,true); rect ({30,y,60,2},ink);
            for (int i=0;i<4;++i) sphere ({45+10.f*((i*3)%4),y+i*13+7},3+i,b);
        }
        stroke (bottle,ink,2.2f);
        enamel ({42,6,36,12},4,b,true); edge ({42,6,36,12},ink,1.4f,4);
        rect ({35,51,6,34},light.withAlpha(.82f),3); sphere ({17,33},8,a); sphere ({24,15},4,b);
        verticalScale (96,17,76); line ({87,y},{101,y},b,3);
    }
    void finder() const
    {
        for (float dx:{-1.f,1.f}) for (float dy:{-1.f,1.f})
        {
            Pt p {60+52*dx,50+38*dy};
            line (p,p-Pt(dx*16,0),ink,2.6f); line (p,p-Pt(0,dy*12),ink,2.6f);
        }
        const Pt p {60,43};
        dot (p,29,ink); dot (p,27,face);
        for (int i=0;i<7;++i)
        {
            const float q=2*pi*i/7;
            const float opening=5+15*u;
            line (p+ray(q,27),p+ray(q+.83f,opening),a,2);
        }
        dot (p,6+15*u,ink); dot (p,4+15*u,dark); dot ({55,38},3+u*2,light);
        for (int i=0;i<15;++i)
        {
            const auto tone=face.interpolatedWith (m.zone ((i+.5f)/15),unit (15*u-i));
            line ({23+5.f*i,84},{26+5.f*i,76},tone,3);
        }
        if (m.showTarget()) notch ({24+75*m.norm(m.target),75});
    }
    void boost() const
    {
        const Pt p {60,51};
        const float start=pi*.72f, span=pi*1.56f;
        dot (p,47,rim); dot (p,45,bg);
        arc (p,42,start,start+span*.75f,a,2.2f);
        arc (p,42,start+span*.75f,start+span,b,5);
        ticks (p,38,start,span,24);
        for (int j=0;j<=4;++j)
            type (p+ray(start+span*j*.25f,26),juce::String (juce::roundToInt (m.floor*(1-j*.25f))),ink,9);
        const auto q=start+u*span;
        line (p-ray(q,11),p+ray(q,39),hot,2.8f);
        dot (p,7,ink); dot (p,4,bg); dot (p,2,b);
        type ({60,83},m.units(),ink,11);
    }
    void draw() const
    {
        switch (index())
        {
            case 0: arcade(); break;
            case 1: desktop(); break;
            case 2: luna(); break;
            case 3: vernier(); break;
            case 4: mercury(); break;
            case 5: balance(); break;
            case 6: globe(); break;
            case 7: tunnel(); break;
            case 8: phosphor(); break;
            case 9: miniDisc(); break;
            case 10: videoCD(); break;
            case 11: sonar(); break;
            case 12: sticker(); break;
            case 13: booth(); break;
            case 14: flip(); break;
            case 15: soda(); break;
            case 16: finder(); break;
            case 17: boost(); break;
            default: jassertfalse; break;
        }
    }
};

inline void text (G& g, Rect area, const juce::String& value, Ink c, float h,
                  juce::Justification where, bool numbers=false)
{
    if (area.isEmpty()) return;
    const float size = juce::jmin (h, (float) area.getHeight());
    g.setFont (numbers ? PinkXP::instrumentFont (size)
                       : PinkXP::fitFontToHeight (PinkXP::getAxisFont (size, juce::Font::bold), size));
    g.setColour (c);
    g.drawFittedText (value,area,where,1,.58f);
}

inline void rail (G& g, Rect strip, const Reading& m)
{
    if (strip.isEmpty()) return;
    const float x = (float) strip.getX(), w = (float) strip.getWidth(), y = (float) strip.getY();
    const float h = (float) strip.getHeight(), pos = x + m.level()*w;
    const auto ink = PinkXP::readableInkOn (PinkXP::content);
    if (! PinkXP::shouldHideModuleBackplate())
    {
        g.setColour (ink.withAlpha (.13f));
        g.fillRect (strip);
    }
    if (h >= 6)
    {
        // Clip each zone against one fixed material texture. A segment does
        // not stretch or move when a peak crosses its boundary.
        float start = 0.f;
        for (const float limit : {m.lufs() ? -14.f : -9.f, m.lufs() ? -9.f : -3.f, 0.f})
        {
            const float end = m.norm (limit);
            G::ScopedSaveState clip (g);
            const int l = juce::roundToInt (x + w*start), r = juce::roundToInt (x + w*end);
            if (g.reduceClipRegion (l,strip.getY(),r-l,strip.getHeight()))
                levelTrack (g, strip.toFloat(), m.level(), m.zone ((start+end)*.5f));
            if (end >= m.level()) break;
            start = end;
        }
    }
    else
    {
        g.setColour (m.zone (m.level()));
        g.fillRect (x,y,pos-x,h);
    }
    if (m.level() > 0)
    {
        g.setColour (m.over() ? pigment (PinkXP::danger) : ink);
        g.fillRect (juce::jmax(x,pos-1.6f),y,juce::jmin(1.6f,pos-x),h);
    }
    if (m.showTarget())
    {
        const float tx=x+w*m.norm (m.target);
        g.setColour (PinkXP::content); g.fillRect (tx-2,y-1,4.f,h+2);
        g.setColour (ink); g.fillRect (tx-.9f,y-2,1.8f,h+4);
    }
}

// At minimum tile height five rows leave only 6–7 pixels each. Ordinary
// typefaces lose their decimal points at that size. Use a fixed 5 px baseline.
inline void microText (G& g, int x, int y, const juce::String& text, Ink c)
{
    g.setColour (c);
    for (auto ch : text)
    {
        // Five octal digits encode the 3-bit rows, top to bottom.
        static constexpr int figures[] = {075557,026227,071747,071717,055711,
                                          074717,074757,071111,075757,075717};
        int mask = ch >= '0' && ch <= '9' ? figures[ch - '0'] : 0;
        switch (ch)
        {
            case '-': mask=000700; break;
            case '.': mask=000002; break;
            case 'I': mask=072227; break;
            case 'M': mask=057555; break;
            case 'S': mask=074717; break;
            case 'T': mask=072222; break;
            case 'P': mask=075744; break;
            case 'R': mask=075765; break;
            default: break;
        }
        for (int r=0; r<5; ++r)
            for (int k=0; k<3; ++k)
                if (mask & (1 << (14-3*r-k))) g.fillRect (x+k,y+r,1,1);
        x += 4;
    }
}

inline void readout (G& g, Rect row, const Reading& m, bool primary)
{
    G::ScopedSaveState clipped (g);
    if (row.isEmpty() || ! g.reduceClipRegion (row)) return;
    const auto bg = PinkXP::content, ink = PinkXP::readableInkOn (bg);
    const auto tone = m.over() ? pigment (PinkXP::danger,4.5f) : ink;
    const auto accent = m.over() ? tone : m.accent();
    const bool bare = PinkXP::shouldHideModuleBackplate();
    const int h = row.getHeight(), w = row.getWidth();
    using Align = juce::Justification;
    if (primary)
    {
        const bool landscape = w > h * 1.45f;
        auto art = landscape ? row.removeFromLeft (juce::jmin (w/2,h*6/5)) : row;
        if (landscape)
            row = row.withSizeKeepingCentre (row.getWidth(),juce::jmin (h, w/2));
        const int captionH = juce::jlimit (12,24,h/7);
        const int numberH = juce::jmin (juce::jlimit (19,60,h/4), row.getWidth()*2/5);
        auto caption = row.removeFromTop (captionH);
        auto number = row.removeFromBottom (numberH);
        if (!landscape) art = row;
        const auto title = caption.getWidth() >= 121 ? m.title() + "  " + m.units()
                                                     : juce::String (m.name()) + "  " + m.units();
        text (g,caption,title,ink,juce::jmin (captionH*.98f,19.f),Align::centred);
        text (g,number,m.value(),tone,juce::jmin (numberH*.95f,number.getWidth()*.33f),Align::centred,true);
        if (landscape)
        {
            const auto body = row.reduced (juce::jmax (3,w/25),0);
            rail (g,body.withSizeKeepingCentre (body.getWidth(),juce::jlimit (2,18,h/12)),m);
        }
        else if (art.getHeight() > art.getWidth()*.84f + 18 && m.guides())
        {
            // The same reference remains legible when a square tile leaves
            // room beneath the face. Floor and zero are always the endpoints.
            auto measure = art.removeFromBottom (17).reduced (3,0);
            auto left = measure.removeFromLeft (25);
            auto right = measure.removeFromRight (15);
            text (g,left,juce::String ((int)m.floor),ink,12.f,Align::centredLeft);
            text (g,right,"0",ink,12.f,Align::centredRight);
            rail (g,measure.withSizeKeepingCentre (measure.getWidth(),4),m);
        }
        art = art.reduced (2);
        if (art.isEmpty()) return;
        const float scale = juce::jmin (art.getWidth()/120.f,art.getHeight()/100.f);
        g.addTransform (juce::AffineTransform::scale (scale)
                            .translated (art.toFloat().getCentreX()-scale*60,art.toFloat().getCentreY()-scale*50));
        Dial {g,m,scale}.draw();
        return;
    }

    if (h < 10 && w >= 46)
    {
        const int top = row.getY() + (h-5)/2;
        const auto value = m.value();
        microText (g,row.getX()+2,top,m.name(),ink);
        microText (g,row.getRight()-2-4*value.length(),top,value,tone);
        rail (g,{row.getX()+16,top+2,w-44,1},m);
        return;
    }
    if (h < 27 || w < 94)
    {
        // A 64 px tile can fit five metric/value pairs only by dropping the
        // secondary units and graphics first, never an enabled metric.
        const bool inlineBar = w >= 88 && h < 19;
        auto progress = ! inlineBar && h >= 14 ? row.removeFromBottom (h>=19?3:1) : Rect();
        auto label = row.removeFromLeft (juce::jmin (23,w/3));
        const auto unitBox = w>=94 ? row.removeFromRight (juce::jlimit (25,49,w/4)) : Rect();
        if (inlineBar || h < 14)
        {
            const int span = juce::jmax (0, row.getWidth() - juce::jlimit (25,52,h*3) - 2);
            const auto lane = row.removeFromLeft (span);
            if (span > 6) progress = lane.withSizeKeepingCentre (span,h < 9 ? 1 : 3);
        }
        text (g,label,m.name(),ink,juce::jmin (12.f,h*.8f),Align::centredLeft);
        text (g,row,m.value(),tone,juce::jmin (19.f,h*.96f),Align::centredRight,true);
        text (g,unitBox,m.units(),ink,juce::jmin (11.f,h*.81f),Align::centredRight);
        rail (g,progress,m);
        return;
    }

    const int inset = juce::jlimit (2,10,w/30);
    auto body = row.reduced (inset,juce::jlimit (1,8,h/10));
    if (!bare)
    {
        g.setColour (ink.withAlpha (.065f));
        g.fillRect (row);
    }
    auto strip = body.removeFromBottom (juce::jlimit (3,16,h/5));
    body.removeFromBottom (juce::jmin (5,h/12));
    const int tag = juce::jlimit (20,36,w/5);
    auto label = body.removeFromLeft (tag);
    label = label.withSizeKeepingCentre (tag,juce::jmin (tag*3/4,body.getHeight()));
    auto unitBox = body.removeFromRight (juce::jlimit (25,48,w/4));
    body.reduce (juce::jmin (4,w/48),0);
    if (!bare)
    {
        g.setColour (accent);
        const int style = index();
        if (style==2 || style==4 || style==6 || style==12 || style==15)
            g.fillRoundedRectangle (label.toFloat(),label.getHeight()*.45f);
        else
            g.fillRect (label);
    }
    text (g,label.reduced (1,0),m.name(),bare?ink:PinkXP::readableInkOn (accent),
          juce::jmin (16.f,label.getHeight()*.89f),Align::centred);
    if (w >= 187 && m.id != 4 && body.getWidth() >= 92)
    {
        const auto title = body.removeFromLeft (juce::jmin (88,body.getWidth()-57));
        text (g,title,m.title(),ink,juce::jmin (15.f,title.getWidth()*.29f),Align::centredLeft);
    }
    text (g,body,m.value(),tone,juce::jmin (36.f,body.getHeight()*.93f,body.getWidth()*.38f),Align::centredRight,true);
    text (g,unitBox,m.units(),ink,juce::jmin (15.f,unitBox.getWidth()*.35f),Align::centredRight);
    rail (g,strip,m);
}
}
