#pragma once

#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/ThemeExclusive.h"

namespace y2k::polar
{
// Each object has a rigid frame, optical axis and working parts. Everything is
// drawn into the same clipped stream for the GL host, CPU preview and export.
// Coordinates are design units about the object's centre, y positive down.
struct Scene
{
    using P = juce::Point<float>;
    using Col = juce::Colour;
    static constexpr float pi = juce::MathConstants<float>::pi, tau = pi * 2;
    std::vector<float>& v;
    juce::Rectangle<float> clip;
    P centre;
    float scale;
    int detail;
    bool guides;
    float t, transport, lo, mid, hi, hit, pan, wide, corr;
    Col bg, ink, a, b, c;

    static Col tint (Col x, Col y, float amount) { return x.interpolatedWith (y, amount); }
    static Col fade (Col col, float a) { return col.withMultipliedAlpha (juce::jlimit (0.f, 1.f, a)); }
    static float cycle (float v) { return v - std::floor (v); }
    static float osc (float v) { return .5f + .5f * std::sin (v); }
    static P ray (float angle, float r) { return {r*std::cos (angle), r*std::sin (angle)}; }
    static P oval (float angle, float x, float y) { return {x*std::cos (angle), y*std::sin (angle)}; }
    P screen (P x) const { return centre + x*scale; }

    void line (P x, P y, Col colour, float width = 1.f) const
    {
        x = screen (x); y = screen (y);
        lab::appendClippedLine (v,x.x,x.y,y.x,y.y,juce::jmax (.46f,scale*width*.5f),colour,clip);
    }
    void tri (P x, P y, P z, Col colour) const
    {
        auto vertex = [&] (P q) { q = screen(q); return lab::makeColorVert (q.x,q.y,colour); };
        lab::appendClippedTri (v,vertex(x),vertex(y),vertex(z),clip);
    }
    void quad (P a0, P a1, P a2, P a3, Col colour) const
    {
        tri (a0,a1,a2,colour); tri (a0,a2,a3,colour);
    }
    void box (float x, float y, float w, float h, Col colour) const
    {
        const auto top = screen ({x,y});
        lab::appendClippedQuad (v,{top.x,top.y,w*scale,h*scale},clip,colour);
    }
    void rim (float x, float y, float w, float h, Col colour, float z = 1) const
    {
        box(x,y,w,z,colour); box(x,y+h-z,w,z,colour); box(x,y,z,h,colour); box(x+w-z,y,z,h,colour);
    }
    void dot (P p, float r, Col colour) const
    {
        if (r <= 0 || colour.isTransparent()) return;
        const int count = juce::jlimit (10, 160, int (std::sqrt (r * scale) * 6.f) + 3);
        if (count <= 48)
        {
            const auto q = screen (p);
            lab::appendClippedDisc (v,q.x,q.y,r*scale,colour,clip,count);
            return;
        }
        // Sweep across the disc in parallel chords. A zero-inner-radius ring
        // emits one collapsed triangle per segment and hundreds of overlapping
        // scanline edges at the centre on the software path.
        const int steps = (count + 1) / 2;
        P top = p + P (r,0), bottom = top;
        for (int i = 1; i <= steps; ++i)
        {
            const P q = i == steps ? P (-r,0) : ray (pi * i / steps,r);
            const P nextTop = p + P (q.x, -q.y), nextBottom = p + q;
            if (i != 1) tri (top,bottom,nextBottom,colour);
            if (i != steps) tri (top,nextBottom,nextTop,colour);
            top = nextTop; bottom = nextBottom;
        }
    }
    void arc (P p, float r, float start, float end, Col colour, float width = 1) const
    {
        if (r <= 0 || end <= start) return;
        p = screen(p);
        const float radius = r*scale, w = juce::jmax (.46f,width*.5f*scale);
        const int n = juce::jlimit (2,240,(int)((end-start)*std::sqrt(radius+w)*1.35f)+2);
        lab::appendClippedRingArc (v,p.x,p.y,juce::jmax (0.f,radius-w),radius+w,start,end,n,colour,colour,clip);
    }
    void circle (P p, float r, Col colour, float width = 1) const { arc(p,r,0,tau,colour,width); }
    void stud (P p, Col top, Col edge) const
    {
        dot(p,3.6f,edge); dot(p,2.5f,top); line(p-P(1.6f,-1.6f),p+P(1.6f,-1.6f),edge);
    }
    void star (P p, float r, Col colour, int n = 4, float rot = 0, float depth = .33f) const
    {
        P last = p+ray(rot-pi*.5f,r);
        for (int i=1; i<=2*n; ++i)
        {
            const P q = p+ray(rot-pi*.5f+pi*i/n,(i&1)?r*depth:r);
            tri (p,last,q,colour); last=q;
        }
    }
    template <class Curve>
    void stroke (int n, Curve curve, Col colour, float z = 1) const
    {
        // Share the two vertices at each joint. Independent butt-ended lines
        // left open notches along the pull tab, glass rails and rotating blades.
        const float hw = juce::jmax (.46f / scale, z * .5f);
        const P start = curve (0.f), end = curve (1.f);
        const bool closed = start.getDistanceFrom (end) < .01f;
        auto normal = [] (P d) { return P (-d.y, d.x) / juce::jmax (.0001f, d.getDistanceFromOrigin()); };
        auto join = [hw] (P u, P w) {
            return (u + w) * (hw / juce::jmax (.75f, 1.f + u.x*w.x + u.y*w.y));
        };
        P last = start, next = curve (1.f/n), axis = normal (next - last);
        const P seam = closed ? join (normal (end - curve (1.f - 1.f/n)), axis) : axis * hw;
        P edge = seam;
        for (int i=1; i<=n; ++i)
        {
            const P following = i < n ? curve ((i+1.f)/n) : next;
            const P nextAxis = i < n ? normal (following - next) : axis;
            const P nextEdge = closed && i == n ? seam : join (axis, nextAxis);
            quad (last + edge, next + nextEdge, next - nextEdge, last - edge, colour);
            last = next; next = following; axis = nextAxis; edge = nextEdge;
        }
    }
    void ovalRim (P p, float x, float y, Col colour, float z = 1) const
    {
        stroke(52,[&](float f){ return p+oval(tau*f,x,y); },colour,z);
    }
    void label (P p, const char* text, Col colour, float height=8) const
    {
        if (!guides || scale*height < 5.8f) return;
        const float px = height/7.f;
        p.x -= px*(float(juce::CharPointer_ASCII(text).length())*6-1)*.5f;
        p.y -= height*.5f;
        for (const char* s=text; *s; ++s,p.x+=px*6)
        {
            if (*s==' ') continue;
            const P q=screen(p);
            lab::appendBitmapGlyph(v,lab::glyphIndexForChar(*s),{q.x,q.y,5*px*scale,height*scale},colour,clip);
        }
    }
    void digits (P p, int n, Col colour, float h = 12) const
    {
        n=juce::jlimit(0,99,n);
        const char s[]={char('0'+n/10),char('0'+n%10),0};
        label(p,s,colour,h);
    }
    void bevel (P p, float r, Col top, Col bottom, float z) const
    {
        circle(p,r,bottom,z); arc(p,r,pi*.89f,pi*1.85f,top,z);
        arc(p,r,pi*1.1f,pi*1.48f,tint(top,juce::Colours::white,.45f),z*.48f);
    }
    void tickRing (P p, float r, int n, float step, Col colour) const
    {
        if (!guides || scale*r < 14.f) return;
        while (n > 12 && tau*r*scale < n*3.6f) n /= 2;
        for (int i=0; i<n; ++i)
        {
            const float turn=tau*i/n;
            line(p+ray(turn,r),p+ray(turn,r+(i%4?step*.45f:step)),colour,i%4?1.f:1.7f);
        }
    }
    void deck() const
    {
        const Col sea=tint(bg,a,.15f), deep=tint(bg,ink,.025f);
        const float sweep=t*.85f-pi*.68f;
        for (float dir : {-1.f,1.f})
        {
            for (int j=0;j<3;++j)
                stroke (22,[&](float f){return P(dir*(79+108*f),20+14*j+16*std::cos(4*f+mid));},fade(a,.19f));
            const float from=dir<0?pi-.61f:-.61f, amp=dir<0?lo:hi;
            const auto col=dir<0?a:b;
            arc({},101,from,from+1.22f,fade(col,.32f),2);
            arc({},101,from,from+.02f+amp*1.18f,col,2.5f);
            dot(ray(from+amp*1.2f,101),3,ink);
            if(guides) for(int i=0;i<=10;++i)
            {
                const float q=from+i*.122f;
                line(ray(q,106),ray(q,i%5?108:112),col);
            }
            label({dir*147,-21},dir<0?"LOW":"HIGH",col);
            digits({dir*147,-4},juce::roundToInt(amp*99),ink,15);
            label({dir*144,73},dir<0?"DOLPHIN":"SONAR 01",col);
        }
        dot({},89,deep); circle({},89,a,1.6f); dot({},83,sea); circle({},83,c);
        tickRing({},85,32+8*detail,4,a);
        if (guides)
        {
            for (int i=1;i<=3;++i) circle({},i*21.f,fade(a,.35f));
            line({-82,0},{82,0},fade(a,.4f)); line({0,-82},{0,82},fade(a,.4f));
        }
        const P bed[]={{-78,25},{-65,34},{-53,32},{-39,53},{-24,45},{-4,56},{21,53},{40,37},{55,47},{78,23}};
        for (size_t i=1;i<std::size(bed);++i) line(bed[i-1],bed[i],c);
        for (int i=0;i<22;++i)
        {
            const float q=sweep-1+i/22.f;
            tri({},ray(q,82),ray(q+.046f,82),fade(a,.012f*i));
        }
        line({},ray(sweep,82),a,1.5f);
        circle({},23+47*(1-hit),fade(a,.6f*hit),1.6f);
        for (int i=0;i<3+detail;++i)
        {
            const float q=t*.55f+i*.7f, size=.36f+i*.047f;
            const P p{-24+32*std::sin(q)+i*4+pan*8,21+9*std::cos(q)+i%2*5.f};
            const auto col=i==3?b:a;
            quad(p+P(-10,0)*size,p+P(1,-5)*size,p+P(12,0)*size,p+P(1,5)*size,col);
            tri(p+P(-7,0)*size,p+P(-15,-5+std::sin(t*5))*size,p+P(-14,5+std::sin(t*5))*size,col);
            dot(p+P(5,0)*size,1,deep);
        }
        const P dolphin{3+15*std::sin(t*.65f),-20+4*std::sin(t*1.4f)-5*mid};
        auto d=[&](float x,float y){ return dolphin+P(x,y+.14f*x*std::cos(t*1.12f)); };
        for(int i=0;i<20;++i)
        {
            auto flank=[&](int j, bool top)
            {
                const float f=j*.05f;
                return d(-33+57*f,7-9*f-std::sin(pi*f)*(top?12.f:1.f)+(top?-1.5f:1.5f));
            };
            quad(flank(i,true),flank(i+1,true),flank(i+1,false),flank(i,false),a);
        }
        tri(d(-11,-7),d(-18,-16),d(3,-9),a);
        quad(d(18,-6),d(35,-1),d(34,2),d(20,1),a);
        tri(d(-4,11),d(3,0),d(13,-2),a);
        tri(d(-30,7),d(-44,18),d(-37,8),a);
        tri(d(-31,7),d(-46,5),d(-38,2),a);
        tri(d(-22,5),d(8,-2),d(20,0),ink); dot(d(17,-5),1.65f,deep);
        for(int i=0;i<4;++i)
        {
            const float q=cycle(i*.25f+transport*.18f);
            circle({48+4*std::cos(q*7),-15-q*47},1.7f+1.5f*q,fade(a,std::sin(q*pi)));
        }
        label({0,-69},"N",ink); label({0,69},"S",a);
    }

    void compact() const
    {
        const Col edge=tint(a,juce::Colours::black,.5f), paper=tint(bg,juce::Colours::white,.84f);
        const Col gold=tint(Col(0xffffb84d),b,.19f), pink=tint(a,paper,.5f);
        auto heart=[&](P p,float z,Col face,Col rimCol,float width)
        {
            for(float dir : {-1.f,1.f})
            {
                auto side=[&](float u)
                {
                    const float v0=1-u;
                    return p+P(dir*(3*v0*v0*u*53+3*v0*u*u*104),-39*v0*v0*v0-279*v0*v0*u-39*v0*u*u+54*u*u*u)*z;
                };
                P last=side(0);
                for(int i=1;i<=28;++i)
                {
                    const auto next=side(i/28.f);
                    tri(p,last,next,face); last=next;
                }
                stroke(28,side,rimCol,width);
            }
        };
        auto charm=[&](P start,float length,float phase)
        {
            const float q=pi*.5f+(.14f+.08f*lo)*std::sin(t*2.55f+phase);
            const P end=start+ray(q,length);
            line(start,end,edge,1.4f);
            for(float j=1;j<length-1 && scale>.45f;j+=6)
            {
                dot(start+ray(q,j),2.4f,edge); dot(start+ray(q,j),1.45f,paper);
            }
            dot(end,3,edge); dot(end,2,gold);
            const P p=end+ray(q,7);
            star(p,11,edge,5,q-1.57f,.57f); star(p,9,gold,5,q-1.57f,.57f);
            star(p-P(2,2),3,paper);
        };
        for(float dir : {-1.f,1.f})
        {
            auto wing=[&](float x,float y){return P(dir*(45+x),-13+y-x*(.07f+.105f*mid));};
            for(int i=0;i<3;++i)
            {
                const P base=wing(-7,6+i*5.f), tip=wing(65-i*7.f,-36+26.f*i);
                auto feather=[&](float f) {
                    return base*(1-f)+tip*f+P(dir*12,15-4.f*i)*std::sin(f*pi);
                };
                auto spine=[&](float f) {
                    return base*(1-f)+tip*f+P(0,i==0?9.f:-4.f)*std::sin(f*pi);
                };
                for(int j=0;j<18;++j)
                {
                    const float f=j/18.f,g=(j+1)/18.f;
                    quad(spine(f),spine(g),feather(g),feather(f),paper);
                }
                stroke(18,spine,i==0?edge:pink,1.9f); stroke(18,feather,edge,2);
            }
            charm({dir*60,6},dir<0?28.f:39.f,dir<0?0.f:1.9f);
            if(guides)
            {
                star({dir*139,-32},10+4*hi,a); star({dir*153,-45},4+2*hi,b);
                star({dir*108,35},7,edge,5); star({dir*108,35},5,pink,5); star({dir*121,48},5,b);
            }
        }
        heart({0,-3},1.09f,a,edge,3);
        heart({0,-8},1.09f,pink,edge,2.5f);
        heart({0,-10},.96f,paper,edge,1.3f);
        heart({0,-11},.85f,tint(a,paper,.69f),a,1.8f);
        for(float dir : {-1.f,1.f})
        {
            constexpr P stone[]={{19,-41},{35,-38},{40,-22},{33,-3}};
            for(int i=0;i<4;++i)
            {
                const P p{stone[i].x*dir,stone[i].y-8};
                dot(p,4,edge); dot(p,3,tint(paper,gold,juce::jlimit(0.f,1.f,mid*4.8f-i)));
            }
            const P side{dir*23,-75};
            quad({0,-54},{dir*17,-55},side,{dir*9,-65},edge);
            tri({0,-54},{0,-84},{dir*15,-56},edge);
            quad({0,-56},{dir*15,-57},side+P(-dir*2,3),{dir*9,-63},gold);
            tri({0,-56},{0,-81},{dir*13,-56},gold);
            dot(side,3.7f,edge); dot(side,2.4f,paper);
        }
        dot({0,-84},4,edge);dot({0,-84},2.6f,paper);dot({0,-64},4.5f,edge);dot({0,-64},3.3f,a);
        dot({0,-9},24,edge);dot({0,-9},22,gold);dot({0,-9},19,edge);dot({0,-9},18,paper);
        heart({0,-8},.247f,tint(b,paper,.29f*hit),edge,1.4f);
        star({-6,-15},4+3*hi,paper);
        dot({0,38},5,edge); dot({0,38},3.4f,gold);charm({0,40},29,.65f);
    }

    void miniDisc() const
    {
        const auto deep=tint(bg,ink,.06f), violet=tint(bg,c,.45f), metal=tint(ink,a,.22f);
        box(-148,-81,260,163,violet);
        quad({112,-81},{147,-46},{147,69},{112,69},violet);
        quad({112,69},{147,69},{134,82},{112,82},violet);
        line({-148,-81},{112,-81},metal,3);line({-148,-81},{-148,82},metal,2);
        line({112,-81},{147,-46},metal,3);line({147,-46},{147,69},c,2);
        line({147,69},{134,82},c,2);line({134,82},{-148,82},c,2);
        box(-139,-72,38,144,deep);rim(-139,-72,38,144,metal);
        for(int i=0;i<4;++i) stud({i<2?-137.f:132.f,i%2?69.f:i==2?-41.f:-69.f},metal,deep);
        for(int i=0;i<6;++i) box(-128,-47.f+i*5,16,2,i<2?a:violet);
        for(int i=0;i<8;++i) box(-128,51.f-i*7,16,4,tint(violet,i>5?b:a,juce::jlimit(0.f,1.f,lo*9-i)));
        const P p{-19,0};
        dot(p,78,deep); circle(p,78,c,2);
        dot(p,72,tint(deep,c,.55f)); circle(p,72,ink);
        for(int i=0;i<20;++i)
        {
            const float q=t*.8f+i*pi/10;
            const float shine=.45f+.4f*std::cos(i*pi*.2f);
            arc(p,46,q,q+.315f,tint(violet,a,shine),48);
        }
        const int grooves = juce::jlimit (0, 4 + detail, int (32.f * scale / 3.5f));
        for (int i=0; i<grooves; ++i) circle (p,34+i*(32.f/grooves),fade(ink,.23f));
        const Col glints[]={c,metal,ink,a,b};
        for(int j=0;j<2;++j)
            for(int i=0;i<5;++i)
            {
                const float q=j*pi+.085f*i+t*.8f;
                arc(p,46,q,q+.09f,fade(glints[i],.53f+.27f*hi),45);
            }
        for(int j=0;j<3;++j)arc(p,68,j*tau/3+t*.8f,j*tau/3+t*.8f+1.13f,a,1.8f);
        dot(p,29,deep);circle(p,29,metal);dot(p,23,violet);bevel(p,23,ink,c,1.6f);
        for(int i=0;i<3;++i)dot(p+ray(i*tau/3+t*.8f,17),3,deep);
        dot(p,12,deep);circle(p,12,ink,1.2f);dot(p,7,c);dot(p,3,deep);
        float z=13+26*osc(.85f*t)+6*mid;
        box(7,-6,73,12,deep);rim(7,-6,73,12,metal);box(12,-1,69,2,a);
        box(z-2,-10,13,20,violet);rim(z-2,-10,13,20,metal);
        dot({z,0},5,b);dot({z,0},4,deep);dot({z,0},2.3f,b);star({z,0},5+hi*4,ink);
        arc(p,75,-pi*.5f,-pi*.5f+5.8f*mid,b,2);
        box(82,-57,46,117,deep);rim(82,-57,46,117,metal);
        label({105,-35},"MD",metal,15);label({105,-17},"80 MIN",a);
        box(85,-3,40,24,violet);rim(85,-3,40,24,a);
        digits({105,9},1,b,15);label({105,36},"PLAY",metal);
        for(int j=0;j<4;++j)
        {
            float x=89.f+j*10;
            quad({x,47},{x+6,47},{x+2,54},{x-4,54},tint(violet,a,juce::jlimit(0.f,1.f,mid*5-j)));
        }
    }

    void turbo() const
    {
        const auto dark=tint(bg,juce::Colours::black,.1f), iron=tint(bg,ink,.25f), metal=tint(ink,c,.27f);
        const P fan{-68,0}, gauge{76,3};
        for(float y:{-52.f,25.f})
        {
            box(-179,y,60,27,iron);
            for(float x:{-175.f,-168.f,-161.f})box(x,y,2,27,metal);
        }
        dot(fan,83,iron); bevel(fan,80,metal,dark,5); dot(fan,65,dark);
        circle(fan,65,metal,1.4f); circle(fan,60,a,2);
        for(int i=0;i<8;++i) stud(fan+ray(i*tau/8,71),metal,dark);
        for(int i=0;i<9;++i)
        {
            const float q=i*tau/9+t*.84f;
            auto blade=[&](float f, float side){return fan+ray(q-f*.73f+side*(.57f-.29f*f),13+44*f);};
            for(int j=0;j<9;++j)
            {
                const float f=j/9.f,g=(j+1)/9.f;
                quad(blade(f,0),blade(f,1),blade(g,1),blade(g,0),tint(iron,metal,osc((f-.2f)*tau)));
            }
            stroke(12,[&](float f){return blade(f,1);},metal,1.4f);
            if (scale >= .57f) stroke(7,[&](float f){return blade(.45f+.55f*f,.11f);},a,1.8f);
        }
        dot(fan,18,metal);dot(fan,13,dark);star(fan,9,b,6,0,.87f);dot(fan,4,dark);
        circle(fan,56,fade(a,hit*.8f),2);
        dot(gauge,85,dark);bevel(gauge,82,metal,iron,5);dot(gauge,77,bg);circle(gauge,77,iron,1.5f);
        const float start=pi*.75f,span=pi*1.5f;
        arc(gauge,67,start,start+span*.75f,c,1.6f);arc(gauge,67,start+span*.75f,start+span,a,5);
        const int sub=scale<.55f ? 2 : 3+detail;
        for(int i=0;i<=8*sub;++i)
        {
            const float q=start+span*i/(8*sub);
            const auto col=i>6*sub?a:ink;
            line(gauge+ray(q,i%sub?61.f:56.f),gauge+ray(q,65),col,i%sub?.9f:2.f);
            if(i%sub==0)
            {
                const char digit[]={char('0'+i/sub),0};
                label(gauge+ray(q,47),digit,col,9);
            }
        }
        const float turn=start+span*(.03f+.92f*lo);
        arc(gauge,72,start,turn,a,3.2f);
        label(gauge+P(0,-24),"BOOST",ink);
        const P base=gauge-ray(turn,14),end=gauge+ray(turn,62),tangent=ray(turn+pi*.5f,4);
        tri(base-tangent,end,base+tangent,a); line(gauge,end,b,1.4f);
        dot(gauge,10,dark);circle(gauge,10,metal,1.6f);dot(gauge,6,metal);
        box(49,25,54,25,dark);rim(49,25,54,25,iron);digits({76,37},int(99*lo),ink,17);label({76,60},"LOW",metal);
    }

    void station() const
    {
        const Col shield=tint(a,b,hi);
        for(int i=0;i<13;++i)
        {
            const float p=cycle(transport*.04f+i*.377f);
            box(344*p-172,float((i*53)%153-76),3,3,fade(ink,.72f*std::sin(pi*p)));
        }
        // Stepped shield, rocket and solar wings all stay on a shared 4-unit grid.
        for(int i=-14;i<=14;++i)
        {
            const float x=5.f*i;
            const float y=5*std::round(std::sqrt(210.f-i*i));
            for(float sign:{-1.f,1.f})
                box(x-2,sign*y-2,4,4,fade(shield,.3f+.65f*lo));
        }
        for(float sign:{-1.f,1.f})
        {
            box(18*sign-10,-3,20,6,ink);
            box(sign*40-14,-16,28,32,a);rim(sign*40-14,-16,28,32,ink,2);
            for(int j=0;j<3;++j) box(sign*40-12,-11+9.f*j,24,4,tint(bg,ink,mid*.6f));
            const float x=sign*(120+36*std::cos(t*1.35f+(sign<0?pi:0)));
            float y=sign*(36-17*mid);
            box(x-5,y-5,10,10,b);box(x-8,y-2,16,5,b);box(x+6*sign-4,y-1,8,3,ink);
            box(x+13*sign-4,y-1,8,2,fade(a,.45f));
        }
        box(-14,-20,28,44,ink);box(-9,-29,18,9,a);box(-4,-37,8,8,a);
        box(-8,-10,16,14,bg);box(-4,-7,8,7,b);box(-8,18,16,8,c);
        box(-5,27,10,5+18*lo,b);box(-2,27,4,5+26*lo,ink);
        if (guides) label({-129,-48},"ORBIT",a);
    }

    void floppy() const
    {
        const auto lit=tint(bg,ink,.15f);
        box(-75,-74,150,145,c);rim(-75,-74,150,145,ink,2);
        box(-50,-74,100,49,lit);rim(-50,-74,100,49,ink,1.5f);
        box(11,-67,21,35,bg);rim(11,-67,21,35,ink);
        box(-58,-15,116,86,tint(bg,juce::Colours::white,.5f));rim(-58,-15,116,86,ink);
        box(-57,-14,114,14,a);label({0,-7},"COPY",bg);
        const P spindle{0,34};
        dot(spindle,28,ink);dot(spindle,24,bg);
        for(int i=0;i<6;++i)arc(spindle,18,i*tau/6+.55f*t,i*tau/6+.55f*t+.80f,c,7);
        dot(spindle,7,a);line({49,47},spindle+ray(-.92f+.74f*mid,21),b,6);stud({49,47},ink,bg);
        for(float x:{-68.f,68.f}) box(x-4,54,8,9,bg);
        for(int i=0;i<3;++i)
        {
            const float f=cycle(transport*.42f+i/3.f), x=-151+77*f;
            const float y=-11-26*std::sin(pi*f);
            box(x-8,y-10,16,21,ink);box(x-7,y-9,14,19,bg);
            for(int j=0;j<3;++j)box(x-4,y-5+j*5,8,2,a);
        }
        box(86,-13,67,26,lit);rim(86,-13,67,26,ink);
        for(int i=0;i<7;++i)box(91+i*8,-8,6,16,tint(bg,a,juce::jlimit(0.f,1.f,lo*8-i)));
        label({117,28},"WRITE",ink);
    }

    void lunar() const
    {
        const P p{pan*9,0};
        for(float dir:{-1.f,1.f})
        {
            stroke(60,[&](float f){P q=oval(tau*f,130,43);return P(q.x,q.y+dir*q.x*.28f);},fade(c,.56f),1.6f);
            const float q=t*.69f*dir+(dir<0?1.f:0.f);
            const P moon=oval(q,130,43);
            const P orb{moon.x,moon.y+dir*moon.x*.28f};
            dot(orb,12,dir<0?a:b);dot(orb-P(4,4),4,ink);
        }
        dot(p,54,c);bevel(p,52,ink,a,4);dot(p,48,a);
        dot(p+P(14,-8),39,tint(c,bg,.33f));dot(p+P(2,-18),8,c);dot(p+P(23,8),11,c);
        arc(p,58,pi,pi+pi*lo,b,3);arc(p,58,0,pi*hi,b,3);
        for(float sign:{-1.f,1.f})star({sign*95,-62},6+3*mid,b);
    }

    void iris (P p, float radius, float aperture, Col frame, Col edge) const
    {
        dot(p,radius,edge);
        constexpr int n=8;
        float inner=radius*(.18f+.54f*aperture);
        for(int i=0;i<n;++i)
        {
            float q=tau*i/n+.52f*aperture;
            const P x=p+ray(q,radius),y=p+ray(q+tau/n,radius);
            const P u=p+ray(q+.71f,inner),z=p+ray(q+.71f+tau/n,inner);
            quad(x,y,z,u,tint(frame,edge,.42f*osc(i*pi*.43f)));
            line(x,u,edge,1.5f);
        }
        dot(p,inner*.85f,bg);
        circle(p,radius,edge,radius*.17f);
        bevel(p,radius*.98f,ink,frame,radius*.09f);
    }
    void prism() const
    {
        for(float dir:{-1.f,1.f})
        {
            const P hinge{dir*67,0};
            line(hinge,{dir*158,0},ink,2.4f);
            for(int j=0;j<3;++j)
            {
                const P tip{dir*159,(j-1)*(29+22*hi)};
                const Col colour=j==0?a:j==1?c:b;
                tri(hinge,tip-P(0,6),tip+P(0,6),fade(colour,.34f));
                line(hinge,tip,colour,2.4f);
                star(tip,4+4*mid,colour);
            }
        }
        iris({},77,mid,c,tint(bg,ink,.3f));
        star({},12+14*mid,a);star({},7+10*mid,ink);
        tickRing({},84,32+8*detail,5,ink);
    }
    void quicksilver() const
    {
        const float tilt=.24f*std::sin(t*.7f);
        auto rail=[&](float q){return P(129*std::cos(q),69*std::sin(q*2)+tilt*38*std::cos(q));};
        stroke(108,[&](float f){return rail(f*tau);},fade(a,.35f),8);
        stroke(108,[&](float f){return rail(f*tau);},c,1.6f);
        for(int j=0;j<6;++j)
        {
            const float q=t*(j%2?-.55f:.55f)+j*pi/3;
            const float radius=j<2?14+9*lo:6+5*hi;
            const P p=rail(q);
            dot(p,radius,ink);dot(p+P(0,2),radius*.85f,c);
            arc(p,radius*.65f,.1f,pi*.83f,a,radius*.26f);
            dot(p-P(1,1)*radius*.35f,radius*.26f,ink);
        }
        dot({},16+8*hit,b);bevel({},16+8*hit,ink,c,3);
    }
    void balance() const
    {
        const Col grey=tint(bg,ink,.28f);
        line({-132,-67},{132,-67},ink,2.6f);
        for(float sign:{-1.f,1.f})
        {
            const P pivot{sign*58,-66};
            const float channel=juce::jlimit(0.f,1.f,(lo+mid+hi)/3+sign*pan*.55f);
            // Bob centres stay at least 66 design units apart at full swing.
            const float turn=pi/2-sign*channel*(.36f+.56f*std::sin(t*2.5f));
            const auto bob=pivot+ray(turn,108);
            arc(pivot,117,pi*.5f-(sign>0?.94f:.35f),pi*.5f+(sign>0?.35f:.94f),grey);
            line(pivot,bob,ink,2);dot(pivot,5,c);
            dot(bob,17,sign<0?a:b);dot(bob,4,bg);
            for(int j=-2;j<=6;++j)
            {
                const float angle=pi*.5f-sign*j*.15f;
                line(pivot+ray(angle,121),pivot+ray(angle,126),grey);
            }
            label({sign*59,73},sign<0?"L":"R",ink);
        }
        const P axle{0,-55};
        line(axle,{0,63},grey);
        dot({0,50-89*mid},5,ink);
    }
    void jellyfish() const
    {
        const P p{12*std::sin(t*.6f)+pan*12,-8+6*std::cos(t)};
        for(int i=0;i<4+detail;++i)
        {
            const float u=float(i)/(3+detail);
            auto trail=[&](float f){return p+P((u-.5f)*84+(5+7*mid)*std::sin(7*f+t*1.7f+i)*f,9+f*(63+15*std::sin(pi*u)));};
            stroke(24,trail,i%2?a:b,1.8f);dot(trail(1),2.5f,i%2?b:ink);
        }
        for(int j=0;j<20;++j)
        {
            float q=pi+j*pi/20.f;
            tri(p,p+ray(q,64),p+ray(q+pi/20,64),tint(bg,c,.36f+.38f*osc(q*3+t)));
        }
        arc(p,64,pi,tau,a,2.3f);arc(p,55,3.75f,4.5f,ink,4);
        for(int i=0;i<5;++i)arc(p+P(i*25.6f-51.2f,0),12.8f,0,pi,b,2.4f);
        for(int i=0;i<3;++i)dot(p+P(22.f*(i-1),-16),6+lo*5,i==1?b:a);
        for(int i=0;i<6;++i)
        {
            const float f=cycle(i/6.f+transport*.16f);
            const P q{(i%2?1.f:-1.f)*(98+15*std::sin(i+t)),84-166*f};
            circle(q,4+6*f,fade(a,std::sin(pi*f)),1.6f);
        }
    }

    void ice() const
    {
        for(float dir:{-1.f,1.f})
        {
            const auto col=dir<0?a:b;
            const float q=dir*t*.92f+(dir<0?1.3f:0);
            auto orbit=[&](float x){return P(128*std::cos(x),(46+8*wide)*std::sin(2*x+dir*.64f));};
            stroke(100,[&](float f){return orbit(f*tau);},fade(col,.24f),2);
            for(int i=0;i<32;++i)
            {
                const float u=dir*i*.056f;
                line(orbit(q-u),orbit(q-u-dir*.056f),fade(col,1-i/32.f),4-i*.09f);
            }
            const auto p=orbit(q);
            dot(p,13+lo*5,fade(col,.3f));circle(p,10,col,2.4f);dot(p,5,ink);
            arc({},79,dir<0?pi*.2f:pi*1.2f,(dir<0?pi*.2f:pi*1.2f)+1.8f*hi,col,3);
        }
        star({},19+4*mid,c,4,t*.8f);star({},10,ink,4,t*.8f);
    }

    void vectorscope (const std::array<float,128>& left, const std::array<float,128>& right) const
    {
        const Col grid=tint(bg,a,.32f);
        circle({},80,a,2);circle({},85,grid);tickRing({},86,32+8*detail,4,a);
        if(guides)
        {
            for(int i=1;i<=3;++i)circle({},20.f*i,grid);
            for(int j=0;j<8;++j)line({},ray(j*pi/4,79),grid);
            label({-123,-21},"XY",a);label({124,-21},"CORR",a);
            digits({124,0},std::abs(int(corr*99)),ink);
            box(99,-.6f,7,2,a);if(corr>=0)box(101.5f,-3,2,7,a);
            label({-123,0},"MS",ink);
        }
        auto point=[&](int i){
            const auto raw=P(left[i]-right[i],-left[i]-right[i]);
            return raw*juce::jmin(140.f,76.f/juce::jmax(.001f,raw.getDistanceFromOrigin()));
        };
        for(int j=0;j<2;++j)
            for(int i=1;i<128;++i)
                line(point(i-1),point(i),fade(j?ink:a,(j?.96f:.31f)*(.28f+.72f*i/128.f)),j?1.15f:4.2f);
        const auto q=ray(t,79);
        line({},q,fade(a,.28f));dot(q,2.8f,ink);
    }
    void changer() const
    {
        for(int side=0;side<2;++side)
        {
            const P p{side?-75.f:75.f,0};
            dot(p,70,c);bevel(p,69,ink,a,3.5f);
            for(int i=0;i<24;++i)
            {
                const float q=i*tau/24+t*(side?.87f:-.87f);
                arc(p,42,q,q+.268f,tint(a,b,.06f+.91f*osc(q*3-t*2)),46);
            }
            for(int i=0;i<4;++i)arc(p,43,t+i*pi*.5f,t+i*pi*.5f+.14f,fade(ink,.63f),44);
            dot(p,32,c);circle(p,31,ink);label(p+P(0,-20),side?"VCD A":"VCD B",bg);
            dot(p,13,bg);circle(p,13,ink,2);
            const float level=side?lo:hi;
            arc(p,76,pi*.5f,pi*.5f+tau*level,b,3);
            const auto seek=p+ray(.8f+side*1.54f,21+38*level);
            star(seek,8+4*mid,ink);
        }
        if (guides && scale*8 >= 5.8f)
        {
            box(-32,-9,64,18,bg);rim(-32,-9,64,18,ink);label({0,0},"CHANGE",ink);
        }
    }
    void vinyl() const
    {
        const P p{-26,0};
        const auto shell=tint(bg,ink,.36f);
        box(-135,-78,270,156,shell);rim(-135,-78,270,156,ink,2);box(-127,-70,254,140,bg);
        dot(p,86,ink);circle(p,86,b,2);
        const int grooves = juce::jlimit (0, 5 + detail, int (36.f * scale / 3.7f));
        for (int j=0; j<grooves; ++j) circle (p,39+j*(36.f/grooves),tint(ink,bg,.30f));
        const float platter = t * 1.15f - .095f * hit;
        const int marks = scale < .5f ? 12 : 25;
        for(int i=0;i<marks;++i)
        {
            const float f=platter+i*tau/marks;
            arc(p,80,f,f+pi/marks,bg,3);
        }
        dot(p,32,a);circle(p,32,bg,2);
        const auto q=ray(platter,20);
        dot(p+q,6,b);dot(p,4,bg);
        const auto needle=p+ray(.33f+.22f*mid,65-17*lo);
        line({93,-42},{79,0},ink,8);line({79,0},needle,ink,7);
        line({93,-42},{79,0},bg,2);line({79,0},needle,bg,2);
        dot({93,-42},14,ink);dot({93,-42},8,bg);
        box(needle.x-9,needle.y-5,20,10,b);
        rim(needle.x-9,needle.y-5,20,10,bg,1.5f);
        box(105,-12,4,68,ink);box(99,51-hi*56,16,7,a);
        label({84,55},"B1",ink);
    }
    void egg() const
    {
        const Col lcd=tint(bg,ink,.18f);
        box(-97,-72,194,144,lcd);rim(-97,-72,194,144,ink,3);rim(-92,-67,184,134,ink);
        const float lift=lo*12+2.5f*hit;
        for(int j=-6;j<=6;++j)
        {
            float h=6*std::round(std::sqrt(44.f-j*j));
            float x=j*6.f-3;
            box(x,16+(j%2?0:6),6,h,ink);
            box(x,-17-h*.86f-lift,6,h*.86f+(j%2?0:6),ink);
            if(j!=-6 && j!=6)
            {
                box(x,21+(j%2?0:6),6,h*.71f,lcd);
                box(x,-13-h*.75f-lift,6,h*.67f,lcd);
            }
        }
        box(-24,-16-lift*.5f,48,31,ink);box(-30,-11-lift*.5f,60,22,ink);
        box(-20,-24-lift*.5f,10,12,ink);box(10,-24-lift*.5f,10,12,ink);
        for(float x:{-12.f,12.f})box(x-3,-8-lift*.5f,6,7,bg);
        box(-5,2-lift*.5f,10,4,bg);
        for(int j=0;j<3;++j)
        {
            box(-77+j*10,-53-j*3,6,8+j*3,ink);
            box(53+j*9,-54,6,9,tint(lcd,ink,juce::jlimit(0.f,1.f,hi*4-j)));
        }
        for(float dir:{-1.f,1.f})lab::appendBitmapGlyph(v,43,
            {centre.x+(dir*131-12)*scale,centre.y-(16+mid*12)*scale,24*scale,28*scale},a,clip);
    }

    void soda() const
    {
        for(float dir:{-1.f,1.f})for(int i=0;i<4;++i)
        {
            const float u=cycle(transport*.22f+i*.25f+(dir<0?.15f:0));
            const P p{dir*(105+32*std::sin(2*u+i)),83-164*u};
            const float radius=6+3*hi+3*i;
            circle(p,radius,fade(a,std::sin(pi*u)),1.5f);
            arc(p,radius*.7f,pi,pi*1.57f,fade(b,std::sin(pi*u)),2);
        }
        dot({},81,c);bevel({},79,ink,a,4);dot({},72,tint(bg,c,.31f));circle({},69,a,2);
        arc({},62,pi*.49f,pi*1.88f,fade(ink,.32f),4);
        const auto inner=tint(a,bg,.6f);
        ovalRim({0,-27},35,25,inner,11);
        ovalRim({0,-27},35,25,ink,2);
        const float gap=lo*5;
        for(int i=0;i<28;++i)
        {
            const P p{0,-25};
            tri(p,p+oval(tau*i/28,29,15+gap),p+oval(tau*(i+1)/28,29,15+gap),tint(bg,ink,.65f+.26f*lo));
        }
        arc({0,-16},19,pi*1.17f,pi*1.76f,inner,2.3f);
        const float y=29-17*mid;
        quad({-20,-12},{20,-12},{29,y},{-29,y},c);
        line({-20,-12},{-29,y},ink,1.8f);line({20,-12},{29,y},ink,1.8f);
        line({-20,-12},{20,-12},ink,1.8f);
        ovalRim({0,y},25,20-4*mid,a,12);ovalRim({0,y},27,22-4*mid,ink,2);
        dot({},11,ink);dot({},7,bg);dot({-2,-2},3,a);
        star({39,-36},6+5*hit,b);
    }
    void camera() const
    {
        const Col metal=tint(ink,bg,.5f);
        iris({},73,1.f-mid,c,tint(bg,ink,.23f));
        dot({},11+4*lo,tint(bg,a,.44f));dot({-4,-5},4,ink);dot({4,7},2,b);
        tickRing({},81,32+8*detail,7,metal);
        if (guides)
        {
            for(float x:{-1.f,1.f})for(float y:{-1.f,1.f})
            {
                const P p{158*x,77*y};
                line(p,p-P(26*x,0),ink,2);
                line(p,p-P(0,17*y),ink,2);
                const P target{(39+18*hi)*x+14*pan,(31+16*hi)*y};
                line(target,target-P(12*x,0),b,2);
                line(target,target-P(0,12*y),b,2);
            }
            dot({-138,-58},5,b);label({-115,-58},"REC",ink);
            label({121,-58},"AF",a);
            digits({120,57},int(hi*99),ink,11);
        }
        for(int j=0;j<3;++j)
        {
            const float x=-142+j*11.f;
            box(x,32,8,25,tint(bg,a,.22f));
            box(x,57-25*(j==0?lo:j==1?mid:hi),8,25*(j==0?lo:j==1?mid:hi),a);
        }
    }
    void draw (int style, const std::array<float,128>& left, const std::array<float,128>& right) const
    {
        switch(style)
        {
            case 0: station(); break;
            case 1: floppy(); break;
            case 2: lunar(); break;
            case 3: prism(); break;
            case 4: quicksilver(); break;
            case 5: balance(); break;
            case 6: jellyfish(); break;
            case 7: ice(); break;
            case 8: vectorscope(left,right); break;
            case 9: miniDisc(); break;
            case 10: changer(); break;
            case 11: deck(); break;
            case 12: compact(); break;
            case 13: vinyl(); break;
            case 14: egg(); break;
            case 15: soda(); break;
            case 16: camera(); break;
            case 17: turbo(); break;
            default: jassertfalse; break;
        }
    }
};
}
