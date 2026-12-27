#pragma once

#include "source/ui/modules/ExclusiveSpectrumMotion.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumDolphin.h"
#include "source/ui/ThemeExclusive.h"
#include <type_traits>

namespace y2k::exclusive::fft
{
    using P = juce::Point<float>;
    using Ink = juce::Colour;
    constexpr float pi = juce::MathConstants<float>::pi;
    inline float mix (float a, float b, float u) noexcept { return a+(b-a)*u; }
    inline float clamp (float v) noexcept { return juce::jlimit (0.f,1.f,v); }
    inline float cycle (float x) noexcept { return x-std::floor(x); }
    inline Ink tint (Ink c, float a) noexcept { return c.withMultipliedAlpha (clamp(a)); }

    // One set of shapes for live GL, detached panels and offline exports. Each
    // scene uses a 410 x 196 drawing space; details are sized in device pixels.
    template<class Surface>
    struct Scene
    {
        static constexpr bool cpu = std::is_same_v<Surface, juce::Graphics>;
        Surface& out;
        juce::Rectangle<float> box;
        const Motion& motion;
        Ink a, b, c, ink, bg;
        int n;
        Motion::Row signal {};
        const float sx=box.getWidth()/410.f, sy=box.getHeight()/196.f;
        const float scale=juce::jmin(sx,sy);
        const bool compactFit=scale<.48f;
        const float t=(float)std::fmod(motion.travel, 200.*juce::MathConstants<double>::twoPi);
        // Cycle rates are multiples of 0.001 turns per unit of travel. Wrapping
        // their input at the trigonometric period would teleport moving details.
        const float turns=(float)std::fmod(motion.travel,1000.);
        const float bass=motion.bass, mid=motion.middle, high=motion.treble;
        const float level=motion.activity, hit=motion.attack;
        float opacity=1.f;
        Ink visible (Ink colour) const noexcept
        {
            return opacity>=1.f ? colour : colour.withMultipliedAlpha(opacity);
        }
        P map(P p) const { return {box.getX()+p.x*sx, box.getY()+p.y*sy}; }

        float get (float u, int age=0) const
        {
            const auto& row = age>0 && motion.count==n ? motion.echo[(size_t)(age-1)] : signal;
            const float index=clamp(u)*n-.5f;
            const int i=juce::jlimit(0,n-1,(int)index);
            return mix(row[(size_t)i],row[(size_t)juce::jmin(n-1,i+1)],clamp(index-i));
        }
        float smooth (float u, int age=0) const
        {
            const float d=1.f/n;
            return get(u,age)*.56f+.22f*(get(u-d,age)+get(u+d,age));
        }
        void line (P from, P to, Ink colour, float width=1.f)
        {
            if (from==to || colour.isTransparent()) return;
            const float px=juce::jmax(.74f,width*scale);
            auto p=map(from), q=map(to);
            if constexpr(cpu)
            {
                out.setColour(visible(colour));
                out.drawLine({p,q},px);
            }
            else lab::appendClippedLine(out,p.x,p.y,q.x,q.y,.5f*px,visible(colour),box);
        }
        void rect (float x,float y,float width,float height, Ink colour)
        {
            if (width<=0 || height<=0 || colour.isTransparent()) return;
            const auto r=juce::Rectangle<float>(map({x,y}),map({x+width,y+height})).getIntersection(box);
            if (r.isEmpty()) return;
            if constexpr(cpu) {out.setColour(visible(colour));out.fillRect(r);}
            else GlDirectModuleBase::appendQuad(out,r,visible(colour));
        }
        void tri (P p,P q,P r,Ink colour)
        {
            colour=visible(colour);
            p=map(p); q=map(q); r=map(r);
            if constexpr(cpu)
            {
                juce::Path poly;
                poly.addTriangle(p,q,r);
                out.setColour(colour);out.fillPath(poly);
            }
            else lab::appendClippedTri(out,lab::makeColorVert(p.x,p.y,colour),lab::makeColorVert(q.x,q.y,colour),
                                       lab::makeColorVert(r.x,r.y,colour),box);
        }
        void quad (P p,P q,P r,P s,Ink colour)
        {
            if constexpr(cpu)
            {
                juce::Path poly;
                p=map(p);q=map(q);r=map(r);s=map(s);
                poly.addQuadrilateral(p.x,p.y,q.x,q.y,r.x,r.y,s.x,s.y);
                out.setColour(visible(colour));out.fillPath(poly);
            }
            else {tri(p,q,r,colour); tri(r,s,p,colour);}
        }
        template<class Points>
        void stroke (int steps, const Points& points, Ink colour, float width=1.f)
        {
            auto prev=points(0.f);
            if constexpr(cpu)
            {
                juce::Path path;
                path.preallocateSpace((steps+1)*3);
                path.startNewSubPath(map(prev));
                for (int i=1;i<=steps;++i) path.lineTo(map(points((float)i/steps)));
                out.setColour(visible(colour));
                out.strokePath(path,juce::PathStrokeType(juce::jmax(.74f,width*scale),juce::PathStrokeType::curved));
            }
            else for (int i=1;i<=steps;++i)
            {
                auto next=points((float)i/steps);
                line(prev,next,colour,width);
                prev=next;
            }
        }
        template<class Top,class Bottom>
        void ribbon (int steps, const Top& top, const Bottom& bottom, Ink colour)
        {
            if constexpr(cpu)
            {
                juce::Path path;
                path.preallocateSpace((steps+1)*6+1);
                path.startNewSubPath(map(top(0.f)));
                for (int i=1;i<=steps;++i) path.lineTo(map(top((float)i/steps)));
                for (int i=steps;i>=0;--i) path.lineTo(map(bottom((float)i/steps)));
                path.closeSubPath(); out.setColour(visible(colour));out.fillPath(path);
            }
            else
            {
                auto left=top(0.f),base=bottom(0.f);
                for (int i=1;i<=steps;++i)
                {
                    const float u=(float)i/steps;
                    auto p=top(u),q=bottom(u);
                    quad(left,p,q,base,colour);
                    left=p;base=q;
                }
            }
        }
        void oval (P centre,float rx,float ry,Ink colour,float width=0.f)
        {
            if constexpr(cpu)
            {
                const auto bounds=juce::Rectangle<float>(map(centre-P(rx,ry)),map(centre+P(rx,ry)));
                out.setColour(visible(colour));
                if(width>0) out.drawEllipse(bounds,juce::jmax(.75f,width*scale));
                else out.fillEllipse(bounds);
            }
            else
            {
                const int steps=juce::jlimit(9,96,(int)(8.f+std::sqrt(juce::jmax(rx*sx,ry*sy))*6.f));
                const float angle=2*pi/steps, cs=std::cos(angle), sn=std::sin(angle);
                P unit(1.f,0.f),prev=centre+P(rx,0.f);
                for (int i=0;i<steps;i++)
                {
                    unit={unit.x*cs-unit.y*sn,unit.y*cs+unit.x*sn};
                    const auto pt=centre+P(unit.x*rx,unit.y*ry);
                    if(width>0)line(prev,pt,colour,width);
                    else tri(centre,prev,pt,colour);
                    prev=pt;
                }
            }
        }
        void flare (P pt,float r,Ink colour)
        {
            for (float sign : {-1.f,1.f})
            {
                tri(pt-P(.20f*r,0),pt+P(.20f*r,0),pt+P(0,sign*r),colour);
                tri(pt-P(0,.22f*r),pt+P(0,.22f*r),pt+P(sign*r*.78f,0),colour);
            }
        }
        void corners (float l,float top,float r,float bot,float d,Ink colour)
        {
            for (float x:{l,r})for(float y:{top,bot})
            {
                line({x,y},{x+(x==l?d:-d),y},colour,1.5f);
                line({x,y},{x,y+(y==top?d:-d)},colour,1.5f);
            }
        }
        static P floor (float u) {return {410*u,196};}

        void pixelIslands()
        {
            const int tiles=juce::jmin(72,n);
            for(int i=0;i<tiles;++i)
            {
                const float u=(i+.5f)/tiles,x=410.f*i/tiles,w=410.f/tiles;
                const float y=192.f-6*std::round(29.f*smooth(u));
                rect(x,y,w+.1f,196-y,tint(a,.32f));
                rect(x,y,w+.1f,4.f,b);
                rect(x,y+4,w+.1f,5.f,a);
                if(i%4==0)rect(x+1,y+10,w*.5f,3,tint(a,.76f));
            }
            for (int i=0;i<4;++i)
            {
                const float x=51.f+103*i;
                const float y=juce::jmax(12.f,160-116*smooth(x/410,1)-9*std::sin(2*t+i)*level);
                rect(x-16,y,32,7,bg);rect(x-15,y+1,30,3,ink);rect(x-12,y+4,24,4,a);
                rect(x-9,y+8,18,3,tint(a,.62f));
            }
        }
        void desktop()
        {
            // Each staggered window frames its own frequency range.
            for (int j=0;j<6;j++)
            {
                const float x=j*67.f,y=134-111*smooth((x+37)/410,1);
                rect(x+3,y+4,76,158,tint(ink,.24f));
                rect(x,y,75,169,ink);rect(x+1,y+1,73,171,bg);
                rect(x+2,y+2,71,13,a.interpolatedWith(b,.5f+.47f*std::sin(.93f*t-j)));
                rect(x+4,y+4,9,9,bg);rect(x+56,y+4,8,9,bg);
                line({x+58,y+6},{x+62,y+11},ink);
                line({x+58,y+11},{x+62,y+6},ink);
                rect(x+16,y+8,21+17*smooth(x/410),1.5f,bg);
            }
            const auto trace=[&](float u){return P(410*u,190-98*smooth(u));};
            ribbon(2*n,trace,floor,tint(b,.32f));stroke(2*n,trace,b,2);
        }
        void hills()
        {
            for (int j=2;j>=0;--j)
            {
                auto ridge=[&](float u){
                    const float v=(smooth(u,j)+smooth(u-.046f,j)+smooth(u+.046f,j))/3;
                    return P(410*u,195-15*j-(117.f+9*j)*(j==0?.58f*smooth(u)+.42f*v:v));
                };
                const auto colour=j==0?b:a;
                ribbon(2*n,ridge,floor,bg.interpolatedWith(colour,.31f-.06f*j));
                stroke(2*n,ridge,colour,1.8f);
            }
            for(int i=0;i<2;++i)
            {
                const float x=cycle(.036f*turns+.24f+.47f*i)*550-70,y=36.f-15.f*high+12.f*i;
                // A coloured underside keeps the clouds visible even on white Luna.
                for(int layer=0;layer<2;++layer) {
                    const auto cloud=bg.interpolatedWith(a,layer==0?.36f:.075f);
                    const float dy=layer==0?1.7f:0.f;
                    for(int v:{-1,1,0})oval({x+v*20,y+dy-3.f*(v==0)},16.f+4.f*(v==0),7+6.f*(v==0),cloud);
                }
                line({x-9,y-9},{x+3,y-9},tint(ink,.32f),1.5f);
            }
        }
        void prism()
        {
            const P top(197,26),left(128,143),right(271,143),core(207,103);
            tri(top,left,right,tint(c,.21f));tri(left,core,top,tint(a,.34f));
            tri(right,core,top,tint(ink,.18f));
            for(P q:{left,right,top})line(core,q,ink,1.3f);
            line(top,left,ink,2);line(top,right,a,2);line(left,right,ink,2);
            auto ridge=[&](float u){return P(u*410,182-102*get(u));};
            ribbon(2*n,ridge,floor,tint(a,.15f));stroke(2*n,ridge,a,2.f);
            const P entry(160,87-bass*17);
            line({0,44-20*bass},entry,ink,2.3f);
            line(entry,core,bg,3);line(entry,core,b,1.3f);
            for(int i=0;i<4;++i)
            {
                auto ray=[&](float u){
                    const float x=207+u*203;
                    return P(x,mix(103,38+i*24.f,u)-40.f*smooth(x/410)*u);
                };
                stroke(n,ray,i%2?a:b,2.f);
                flare(ray(cycle(.40f*turns+i*.22f)),4.3f,ink);
            }
        }
        void mercury()
        {
            auto meniscus=[&](float u){return P(u*410,194-161*smooth(u));};
            ribbon(2*n,meniscus,floor,tint(a,.57f));
            auto shadow=[&](float u){auto p=meniscus(u);return P(p.x,mix(p.y,196,.42f));};
            ribbon(2*n,shadow,floor,tint(bg,.8f));
            stroke(2*n,meniscus,ink,2.7f);stroke(2*n,shadow,tint(b,.69f),2.f);
            for(int j=0;j<5;++j)
            {
                const float u=(j+.54f)/5+.017f*std::sin(t+j),v=smooth(u,1);
                const float r=3+14*v;
                const float height=.5f+.5f*std::sin(t*1.6f+j*4);
                const P pt(410*u,juce::jmax(r+2,184-150*v-r-(24+56*height)*level));
                oval(pt,r,r,b);oval(pt,r*.83f,r*.77f,bg);
                oval(pt-P(.32f*r,.31f*r),.44f*r,.33f*r,ink);
            }
        }
        void paper()
        {
            auto fold=[&](float u){return P(u*410,192-180*get(u));};
            auto hem=[&](float u){return P(u*410,195-94*smooth(u,1));};
            for(int j=0;j<8;++j)
            {
                const auto left=j/8.f,right=(j+1)/8.f;
                const float u=(j+.5f)/8;
                const P crest(410*u,151-121*smooth(u,2));
                const P crease(410*u,176-94*smooth(u,1));
                tri(hem(left),crest,crease,tint(b,.23f+.17f*smooth(u)));
                tri(hem(right),crest,crease,tint(a,.49f+.23f*smooth(u)));
                line(hem(left),crest,tint(a,.26f));
            }
            ribbon(2*n,hem,floor,tint(ink,.15f));
            stroke(2*n,hem,b,1.45f);stroke(2*n,fold,a,1.4f);
        }
        void glass()
        {
            const auto surface=[&](float u){return P(410*u,188-161*smooth(u));};
            ribbon(2*n,surface,floor,tint(a,.21f));
            for(int j=0;j<4;++j)
            {
                const float x=53+101*j;
                const float shift=(7+13*mid)*std::sin(t*.68f+j);
                const P pt=surface(x/410);
                line({x+shift,14},pt,tint(b,.62f),1.2f);
                tri(pt,{x-26-2*shift,196},{x+31-2*shift,196},tint(b,.18f));
                line(pt,{x-2*shift,196},b,1.5f);
                oval({pt.x,pt.y+19},11,4,tint(ink,.57f),1.5f);
            }
            stroke(2*n,surface,tint(a,.32f),8.f);stroke(2*n,surface,ink,2.f);
        }
        void tunnel()
        {
            const float horizon=93-22*mid;
            const P origin(205,horizon);
            for(int i=0;i<5;i++)
            {
                const auto r=cycle(turns*.23f+.2f*i);
                float w=16+223*r*r, h=w*.46f;
                for(float sign:{-1.f,1.f})
                {
                    const auto colour=tint(sign<0 ? a:b,.26f+.7f*r);
                    line({205,horizon-h},{205+sign*w*.72f,horizon-h},colour,1.4f);
                    line({205+sign*w*.72f,horizon-h},{205+sign*w,horizon},colour,1.8f);
                    line({205+sign*w,horizon},{205+sign*w*.63f,horizon+h},colour,1.4f);
                }
            }
            for(float sign:{-1.f,1.f})
            {
                auto rail=[&](float u){
                    const float f=(1+sign*u)*.5f;
                    return P(205+205*sign*u,horizon+100*u-(29+69*u)*smooth(f));
                };
                line(origin,{205+205*sign,195},sign<0?a:b,1.5f);
                stroke(n,rail,tint(sign<0?a:b,.23f),8.f);
                stroke(n,rail,sign<0?a:b,3.7f);stroke(n,rail,ink,1.f);
            }
        }
        void phosphor()
        {
            for(int age=3;age>=0;--age)
            {
                auto ridge=[&](float u){return P(205+(u-.5f)*(410-age*41),193-21*age-(158-17*age)*get(u,age));};
                ribbon(2*n,ridge,floor,tint(bg,.81f));
                stroke(2*n,ridge,tint(a,1.f-.21f*age),age==0?2.1f:1.35f);
                if(!age) {
                    const auto spot=ridge(cycle(turns*.39f));
                    line({spot.x,spot.y},{spot.x,195},tint(a,.61f));
                    rect(spot.x-2,spot.y-2,4,4,ink);
                }
            }
        }

        void minidisc()
        {
            const P centre(205,119);
            auto orbit=[&](float r,float angle){return centre+P(177*r*std::cos(angle),60*r*std::sin(angle));};
            oval({205,124},177,60,c);
            oval({205,122},177,60,bg);
            oval(centre,177,60,bg.interpolatedWith(c,.24f));
            oval(centre,170,57,bg);
            for(int j=0;j<4;j++)
            {
                const float angle=.83f*t+j*pi*.5f;
                constexpr float angles[]={-.31f,-.15f,-.12f,.04f,.29f};
                const Ink rays[]={tint(a,.34f),tint(ink,.8f),tint(c,.55f),tint(b,.25f)};
                for(int i=0;i<4;++i)
                    tri(centre,orbit(.965f,angle+angles[i]),orbit(.965f,angle+angles[i+1]),rays[i]);
            }
            for (float r:{.27f,.4f,.52f,.63f,.74f,.85f,.94f,1.f})
                oval(centre,r*177,r*60,tint(a,r==1.f?.84f:.34f),1.2f);
            oval(centre,45,15,bg);oval(centre,42,14,c,2);
            oval(centre,28,9,tint(a,.58f));oval(centre,17,6,bg);
            // Keep the frequency axis linear in screen space, even on the projected disc.
            const auto groove=[](float u){
                const float dx=(u-.5f)*2;
                return P(205+dx*171,119-58*std::sqrt(juce::jmax(0.f,1-dx*dx)));
            };
            auto curtain=[&](float u){return groove(u)-P(0,55*get(u));};
            ribbon(2*n,curtain,groove,tint(a,.19f));
            stroke(2*n,groove,a,1.8f);
            stroke(2*n,curtain,tint(c,.20f),6);stroke(2*n,curtain,a,1.85f);
            for (int j=0;j<=18;j++)line(groove(j/18.f),curtain(j/18.f),tint(c,.28f));
            const auto spot=.5f+.44f*std::sin(.92f*t);
            line(centre,groove(spot),tint(b,.19f),6);line(centre,groove(spot),b,1.6f);
            line(groove(spot),curtain(spot),b,1.6f);
            oval(groove(spot),4,1.6f,b);flare(curtain(spot),6+7*high,b);
            if (!compactFit) corners(12,11,398,180,14,tint(c,.77f));
        }
        void karaoke()
        {
            const float x=cycle(.24f*turns)*410;
            const auto track=[&](float u){return P(u*410,184-120*get(u));};
            auto second=[&](float u){return P(u*410,192-82*get(u,2));};
            stroke(2*n,second,tint(ink,.47f),2.f);
            stroke(2*n,track,tint(ink,.29f),8);stroke(2*n,track,ink,1.5f);
            stroke(n,[&](float u){return track(u*x/410);},b,4);
            // Original V C D transport glyphs with a moving karaoke fill.
            constexpr const char* glyphs[]={"#...#.####..####.","#...#.#.....#...#","#...#.#.....#...#",".#.#..#.....#...#","..#...####..####."};
            for(int i=0;i<17;++i)
            {
                const float tx=94.5f+13*i;
                const float ty=21-12*smooth((i/6+.5f)/3.f,2);
                for(int j=0;j<5;++j)if(glyphs[j][i]=='#')
                {
                    rect(tx,ty+j*8,13,8,ink);
                    rect(tx+1,ty+j*8+1,11,6,tx<x ? b:bg);
                }
            }
            line({x,13},track(x/410),tint(b,.52f));
            oval(track(x/410),4.f,4.f,b);
        }
        void dolphin (bool sockets)
        {
            const int w=(int)box.getWidth(),h=(int)box.getHeight();
            const int steps=juce::jlimit(2,22,h/5),count=juce::jmin(w,n);
            int waterline=h;
            const auto pixel=[&](juce::Rectangle<int> r,Ink colour)
            {
                const auto area=r.translated((int)box.getX(),(int)box.getY()).getIntersection(box.toNearestInt());
                if(area.isEmpty())return;
                if constexpr(cpu){out.setColour(visible(colour));out.fillRect(area);}
                else GlDirectModuleBase::appendQuad(out,area.toFloat(),visible(colour));
            };
            for(int i=0;i<count;++i)
            {
                float v=0;
                for (int j=i*n/count;j<(i+1)*n/count;++j) v=juce::jmax(v,signal[(size_t)j]);
                const int x=i*w/count,width=juce::jmax(1,(i+1)*w/count-x-(w>=2*count?1:0));
                const int lit=juce::roundToInt(v*steps);
                if(std::abs(i-count/2)<=count/10)waterline=juce::jmin(waterline,h-lit*h/steps);
                for (int j=0;j<juce::jmax(lit,sockets?steps/2:0);++j)
                {
                    const int y=h-(j+1)*h/steps;
                    const float u=(float)j/steps;
                    const Ink colour=j>=lit ? tint(c,.16f) : u<.18f ? c : u<.40f ? a.interpolatedWith(c,.55f) : a;
                    pixel({x,y,width,juce::jmax(1,h-j*h/steps-y-1)},colour);
                    if(j==lit-1)pixel({x,y,width,h>110?2:1},b);
                }
            }
            if (w<82 || h<36) return;
            const int unit=juce::jlimit(1,6,juce::jmin(w/126,h/42));
            const float jump=clamp((bass-.23f)*1.58f+.25f*hit);
            const int cx=juce::roundToInt((.5f+.042f*std::sin(t*1.45f)*level)*w);
            // Anticipate the water beneath the whole sprite, not a single central bin.
            float crest=0;
            for(int j=0;j<19;++j) crest=juce::jmax(crest,get(.36f+j*.28f/18,1));
            const float headroom=juce::jmax(0.f,h*(1.f-crest)-17.f*unit);
            const int y=juce::jlimit(1,juce::jmax(1,h-16*unit),juce::roundToInt(headroom*(1.f-.68f*jump)));
            const juce::Rectangle<int> sprite(cx-14*unit,y,28*unit,16*unit);
            for(auto delta:{juce::Point<int>(0,1),juce::Point<int>(0,-1),juce::Point<int>(1,0),juce::Point<int>(-1,0)})
                y2k::millennium::dolphinRuns(sprite.translated(delta.x,delta.y),bg,bg,pixel);
            y2k::millennium::dolphinRuns(sprite,a,a.interpolatedWith(c,.66f),pixel);
            for(int sign:{-1,1})
            {
                const int x=cx+19*unit*sign,sy0=y+(sign<0?9:5)*unit;
                pixel({x-unit,sy0,unit*2+1,1},a);pixel({x,sy0-unit,1,unit*2+1},a);
                for(int j=0;j<4;j++)
                {
                    const float q=cycle(.82f*turns+j*.25f);
                    const int py=waterline-juce::roundToInt(h*.55f*q*(1-q)*jump);
                    pixel({cx+sign*(int)(unit*(8+18*q)),py,2,2},tint(a,(1-q)*level));
                }
            }
        }
        void portrait (float x,float y,int id,float energy)
        {
            const float theta=(id%2==0?-.10f:.10f)+(.04f+.09f*energy)*std::sin(2.5f*t+id*1.1f);
            const float co=std::cos(theta),sn=std::sin(theta);
            // The image plane can be very wide in a dock. Keep faces square.
            const float q=juce::jmin(1.f,sy/sx),z=juce::jmin(1.f,sx/sy);
            auto point=[&](float u,float v){return P(x+(u*co-v*sn)*q,y+(u*sn+v*co)*z);};
            auto card=[&](float u,float v,float w,float h,Ink colour){
                quad(point(u,v),point(u+w,v),point(u+w,v+h),point(u,v+h),colour);
            };
            auto dot=[&](float u,float v,float rx,float ry,Ink colour){
                oval(point(u,v),rx*q,ry*z,colour);
            };
            const auto paper=bg.interpolatedWith(juce::Colours::white,.50f);
            const auto outline=PinkXP::readableInkOn(paper);
            const auto blush=id%2?b:a;
            card(-37,7,77,93,tint(ink,.15f));card(-38,4,76,93,outline);card(-36,6,72,89,paper);
            card(-31,11,62,62,tint(id%2?b:c,.34f));
            const float v=43-3*energy;
            if(id==0 || id==3)
            {
                const bool cat=id==3;
                for (float d:{-1.f,1.f})
                {
                    if(cat) {
                        tri(point(d*20,v+1),point(d*19,v-16),point(d*4,v-7),outline);
                        tri(point(d*18,v+2),point(d*17,v-12),point(d*7,v-6),paper);
                    } else {
                        dot(d*9,v-9,7,17,outline);dot(d*9,v-9,5.2f,15,paper);dot(d*9,v-11,2.4f,10,c);
                    }
                }
                dot(0,v+6,22,17,outline);dot(0,v+6,20,15,paper);
                for(float d:{-1.f,1.f}){
                    dot(d*8,v+4,2,2.7f,outline);dot(d*13,v+10,4,2.3f,tint(a,.56f));
                    if(cat)for(int j=0;j<2;j++)line(point(d*16,v+6+4*j),point(d*25,v+4+8*j),outline,1.2f);
                }
                dot(0,v+9,2,1.6f,a);
            }
            else if(id==1)
            {
                for(float r:{1.f,.88f,.75f}){
                    Ink tone=r==1?outline:r>.8f?paper:a;
                    for(float d:{-1.f,1.f})dot(d*10*r,v-4,13*r,13*r,tone);
                    tri(point(-21.2f*r,v+2*r),point(21.2f*r,v+2*r),point(0,v+23*r),tone);
                }
                dot(-8,v-6,3,2,paper);flare(point(16,v-15),7,paper);
            }
            else
            {
                card(-23,v-11,46,30,outline);card(-21,v-9,42,26,paper);
                card(-13,v-16,18,6,outline);card(-11,v-14,14,5,paper);card(-18,v-4,36,8,c);
                dot(1,v+4,13,13,outline);dot(1,v+4,11,11,paper);
                dot(1,v+4,8,8,b);dot(1,v+4,5,5,outline);dot(-1,v+2,2,2,paper);
                card(14,v-7,5,4,a);flare(point(17,v-17),6+3*energy,b);
            }
            card(-22,83,39,1,tint(outline,.48f));dot(24,83,3.4f,3.4f,blush);
            card(-5,-3,10,18,outline);card(-3.5f,-2,7,15,blush);card(-2,1,4,2,paper);
        }
        void purikura()
        {
            auto cord=[&](float u){return P(410*u,8+4*u*(1-u)*(32-12*mid)-7*smooth(u,1));};
            stroke(80,cord,tint(ink,.8f),1.5f);
            const float energies[]={bass,.5f*(bass+mid),mid,high};
            constexpr float pos[]={.15f,.38f,.63f,.865f};
            for(int i=0;i<4;++i){
                auto origin=cord(pos[i]);portrait(origin.x,origin.y,i,energies[i]);
            }
            if(!compactFit)for(float x:{12.f,204.f,395.f})flare({x,x==204.f?72.f:88.f},5+4*high,b);
            auto edge=[&](float u){return P(410*u,184-44*get(u));};
            ribbon(2*n,edge,floor,tint(c,.38f));
            stroke(2*n,[&](float u){return edge(u)+P(0,7);},b,1.66f);
            stroke(2*n,edge,juce::Colours::white,4.5f);stroke(2*n,edge,a,2.4f);
        }

        void ticket()
        {
            auto edge=[&](float u){
                const float tear=std::abs(2*cycle(u*23)-1)*6;
                return P(410*u,171-133*get(u)-tear);
            };
            auto notch=[&](float u){return edge(u)+P(0,3+13*bass+9*smooth(u,1));};
            ribbon(2*n,edge,notch,tint(b,.38f+.58f*high));
            ribbon(2*n,notch,floor,tint(ink,.9f));
            stroke(2*n,edge,ink,2.1f);
            for(int j=0;j<28;++j)
            {
                const float u=j/28.f;
                line(edge(u)-P(0,9),edge(u+.016f)-P(0,9),tint(ink,.65f),1.4f);
            }
            // Event stamp and barcode printed on the moving stub.
            const float v=17+7*bass;
            rect(26,v,5,24,ink);for(int j:{0,1,2})rect(30,v+j*10,11,4,ink);
            rect(40,v+3,5,8,ink);rect(40,v+13,5,8,ink);rect(53,v,5,24,ink);rect(49,v+4,4,4,ink);
            for (int i=0;i<15;i++){
                const float x=317+5*i;
                rect(x,14,1.5f+(i%3),14+9*smooth(x/410,2),ink);
            }
        }
        void flip()
        {
            int steps=juce::jmin(n,juce::jmax(16,(int)(box.getWidth()/4)));
            const float dx=410.f/steps;
            auto y=[&](int i){return 183-5*std::round(27*smooth((i+.5f)/steps));};
            for(int i=0;i<steps;++i){
                const float x=std::round(i*dx*sx)/sx, width=std::round((i+1)*dx*sx)/sx-x;
                const float top=y(i),edge=juce::jmax(1.f,std::round(2*sx))/sx;
                rect(x,top,width,194-top,tint(a,.23f));
                rect(x,top,width,3,a);
                if(i>0){
                    const float start=juce::jmin(top,y(i-1));
                    rect(x,start,edge,std::abs(top-y(i-1))+2,a);
                }
            }
            const int position=(int)(cycle(turns*.11f)*steps);
            const float x=dx*(position+.5f),top=y(position);
            rect(x-2,top-29,3,29,ink);rect(x,top-29,14,5,a);rect(x,top-24,10,5,b);
            for(int i=0;i<5;++i)rect(326+6*i,31-3*i,4,5+3*i,i<level*5?a:tint(a,.22f));
            rect(362,17,22,17,ink);rect(364,19,18,13,bg);rect(366,21,14*mid,9,a);rect(384,22,3,7,ink);
        }
        void soda()
        {
            auto surface=[&](float u){return P(410*u,191-161*smooth(u));};
            ribbon(2*n,surface,floor,tint(a,.22f));
            for(int i=0;i<14;++i){
                const float phase=cycle(i*.37f+turns*(.14f+.04f*(i%4)));
                const float u=(i+.5f)/14+.016f*std::sin(t*1.17f+i);
                const float y=mix(205,juce::jmax(8.f,172-139*smooth(u,2)-46*level),phase);
                const float r=(5+(i*7)%11)*(.58f+.7f*smooth(u,1));
                const float fade=clamp(9*std::sin(pi*phase));
                const P pt(410*u,y);
                oval(pt,r,r,tint(i%3?a:b,.22f*fade));
                oval(pt,r,r,tint(i%3?a:b,fade),1.55f);
                oval(pt-P(r*.28f,r*.33f),r*.26f,r*.19f,tint(juce::Colours::white,fade));
            }
            stroke(2*n,surface,tint(c,.65f),6);stroke(2*n,surface,a,2.f);
        }
        void viewfinder()
        {
            const float spot=.50f+.33f*std::sin(.73f*t);
            auto scan=[&](float u,int age){return P(410*u,190-170*get(u,age));};
            for(int age=3;age>=0;--age)
                stroke(2*n,[&](float u){return scan(u,age);},age==0?a:tint(c,.54f-.10f*age),age==0?1.9f:1.2f);
            const float size=19+12*(1-high);
            const float y=190-170*(.5f*smooth(spot,2)+.25f*(smooth(spot-.035f,2)+smooth(spot+.035f,2)));
            const P pt(410*spot,juce::jlimit(16+size,177-size,y));
            corners(pt.x-size,pt.y-size,pt.x+size,pt.y+size,9,b);
            line(pt-P(4,0),pt+P(4,0),ink);
            line(pt-P(0,4),pt+P(0,4),ink);
            if(!compactFit){
                corners(16,12,394,181,14,tint(ink,.62f));
                oval({368,28},4,4,b);
                for(int i=0;i<7;++i)line({29.f+i*5,31},{32.f+i*5,23},i<level*7?a:tint(a,.25f),2);
            }
        }
        void race()
        {
            const float x0=205+26*std::sin(.92f*t)*mid;
            auto crest=[&](float u){return P(u*410,93-82*get(u)-9*std::abs(u-.5f));};
            auto fold=[&](float u){return P(u*410,93-41*smooth(u)-7*std::abs(u-.5f));};
            const auto horizon=[](float u){return P(410*u,93);};
            ribbon(2*n,crest,horizon,tint(a,.16f));stroke(2*n,crest,a,2);
            ribbon(2*n,fold,horizon,tint(a,.22f));stroke(2*n,fold,b,1.35f);
            for(int j=0;j<=16;++j){
                const auto pt=crest(j/16.f);line(pt,{mix(x0,pt.x,.82f),93},tint(a,.29f));
            }
            rect(0,93,410,103,tint(ink,.04f));
            line({0,93},{410,93},tint(b,.65f),1.5f);
            auto coord=[&](float u,float d){return P(mix(x0,205,u)+d*(9+143*u),93+105*u);};
            auto stripe=[&](float l,float r,float u,float v,Ink colour){
                quad(coord(u,l),coord(u,r),coord(v,r),coord(v,l),colour);
            };
            stripe(-1,1,0,1,bg);
            for(float sign:{-1.f,1.f}){
                stripe(.96f*sign,1.10f*sign,0,1,tint(a,.38f));
                stripe(.91f*sign,.94f*sign,0,1,c);
                stripe(1.10f*sign,1.13f*sign,0,1,b);
                for(int i=0;i<9;++i){
                    const float q=(i+cycle(turns*1.65f))/9, u=q*q, v=clamp((q+.052f)*(q+.052f));
                    stripe(.96f*sign,1.1f*sign,u,v,sign>0?b:a);
                    stripe(.31f*sign,.34f*sign,u,v,tint(ink,.78f));
                }
                for(int i=0;i<4;++i){
                    const float q=cycle(i*.25f+.175f*turns),u=q*q,v=clamp((q+.22f)*(q+.22f)),d=1.3f+.22f*i;
                    const Ink lamp=i%2?b:a;
                    stripe(d*sign,(d+.043f)*sign,u,v,tint(lamp,.64f+.32f*bass));
                    line(coord(u,d*sign),coord(v,d*sign),tint(lamp,.22f),5);
                }
            }
            const auto car=coord(.32f,-.10f+.21f*std::sin(1.6f*t));
            const float x=car.x,y=car.y;
            rect(x-23,y-8,46,13,c);rect(x-21,y-6,42,8,bg);
            quad({x-14,y-8},{x-10,y-16},{x+10,y-16},{x+14,y-8},c);
            quad({x-11,y-8},{x-8,y-14},{x+8,y-14},{x+11,y-8},a.interpolatedWith(bg,.57f));
            rect(x-25,y-10,50,2,c);
            for(float sign:{-1.f,1.f}){
                const float tail=x+sign*14;
                rect(tail-5,y-4,10,3,a);rect(tail-3,y-3,6,1,b);
                line({tail,y},{x+43*sign,y+67},tint(a,.15f+.26f*level),6);
                line({tail,y},{x+43*sign,y+67},a,1.4f);
                rect(tail-3,y+2,6,2,tint(b,.45f+.54f*high));
            }
        }
        void draw (const std::vector<float>& db, const std::vector<float>* peaks, bool bare,
                   bool sockets, bool hover, float floorDb, float ceilDb)
        {
            auto norm=[&](float v){return clamp((v-floorDb)/juce::jmax(1.f,ceilDb-floorDb));};
            float peak=0;
            for(int i=0;i<n;i++){
                const auto value=norm(db[(size_t)i]);
                signal[(size_t)i]=value;
                peak=juce::jmax(value,peak);
            }
            // Avoid switching a whole backdrop on/off as a single band
            // crosses the display floor. Keep held peaks independent.
            const float fade=clamp(peak*juce::jmax(1.f,ceilDb-floorDb)/3.f);
            opacity=fade*fade*(3.f-2.f*fade);
            const int skin=y2k::exclusive::index();
            if (opacity>0.f)
            {
                switch(skin) {
                    case  0: pixelIslands(); break;
                    case  1: desktop(); break;
                    case  2: hills(); break;
                    case  3: prism(); break;
                    case  4: mercury(); break;
                    case  5: paper(); break;
                    case  6: glass(); break;
                    case  7: tunnel(); break;
                    case  8: phosphor(); break;
                    case  9: minidisc(); break;
                    case 10: karaoke(); break;
                    case 11: dolphin(sockets && !bare); break;
                    case 12: purikura(); break;
                    case 13: ticket(); break;
                    case 14: flip(); break;
                    case 15: soda(); break;
                    case 16: viewfinder(); break;
                    case 17: race(); break;
                }
            }
            // A true dB reference accompanies the hold markers, probe and
            // secondary channel even when the artwork uses perspective.
            if (peak>.00001f && (hover || peaks))
            {
                auto trace=[&](float u){return P(410*u,196-196*get(u));};
                if(!bare) stroke(2*n,trace,tint(bg,.71f),3.6f);
                stroke(2*n,trace,bare?a:ink,bare?2.1f:1.15f);
            }
            opacity=1.f;
            if(peaks){
                const float step=410.f/n;
                for(int i=0;i<n;++i){
                    const float v=norm((*peaks)[(size_t)i]);
                    if (v>0.f) rect((i+.04f)*step,juce::jmin(196.f-1.f/sy,196-196*v),.89f*step,juce::jmax(2.f,1.f/sy),b);
                }
            }
        }
    };
}
