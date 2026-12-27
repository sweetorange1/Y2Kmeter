#pragma once
#include "source/ui/modules/LabRenderUtils.h"

// Shared triangle geometry for GL, the software compositor and offline export.
// The garment is defined in fixed coordinates; samples drive the thread INSIDE
// the cloth. Transient level changes cannot swap the crossing order.
namespace y2k::loom
{
using Pt = juce::Point<float>;
using Ink = juce::Colour;
using Box = juce::Rectangle<float>;
constexpr float pi = juce::MathConstants<float>::pi, tau = pi * 2.f;

struct Scene
{
    std::vector<float>& mesh;
    Box clip;
    Ink bg, ink, A, B, C;
    float time, low, mid, high, glow, width;
    bool bare;
    std::array<std::array<float,128>,2> inlay {};
    float sx = clip.getWidth()/410.f, sy = clip.getHeight()/196.f;
    float unit = juce::jmin(sx,sy);
    static constexpr int maxN = 180;

    struct Path
    {
        int n;
        std::array<Pt,maxN+1> p;
        Pt at (float f) const
        {
            const float u = juce::jlimit(0.f,1.f,f)*n;
            const auto i = juce::jmin(n-1,(int)u);
            return p[i]+(p[i+1]-p[i])*(u-i);
        }
    };

    template<class F>
    Path track (F fn, int n=84) const
    {
        Path v;
        v.n = juce::jlimit(2,maxN,n);
        for(int i=0;i<=v.n;i++) v.p[i]=fn((float)i/v.n);
        return v;
    }

    Path curve (std::initializer_list<Pt> knots, int pieces=25) const
    {
        const int count=(int)(knots.size()-1)/3;
        const auto* pts=knots.begin();
        return track([&](float f){
            int j=juce::jmin(count-1,(int)(f*count));
            const auto* p=pts+3*j;
            const float u=f*count-j, v=1-u;
            return p[0]*(v*v*v)+p[1]*(3*v*v*u)+p[2]*(3*v*u*u)+p[3]*(u*u*u);
        }, pieces*count);
    }

    static Pt ray (float a) { return { std::cos(a),std::sin(a) }; }
    static Ink mix (Ink a, Ink b, float s) { return a.interpolatedWith(b,s); }
    static float frac (float x) { return x-std::floor(x); }
    Pt pt (Pt v) const { return {clip.getX()+v.x*sx,clip.getY()+v.y*sy}; }
    Pt circle (Pt centre, float r, float angle) const
    {
        auto v=ray(angle)*(r*unit);
        return centre+Pt(v.x/sx,v.y/sy);
    }
    void tri (Pt a, Pt b, Pt c, Ink col)
    {
        lab::appendClippedTri(mesh,lab::makeColorVert(a.x,a.y,col),
                                   lab::makeColorVert(b.x,b.y,col),
                                   lab::makeColorVert(c.x,c.y,col),clip);
    }
    void face (Pt a, Pt b, Pt c, Ink col) { tri(pt(a),pt(b),pt(c),col); }
    void rect (float x, float y, float w, float h, Ink col)
    {
        lab::appendClippedQuad(mesh,{pt({x,y}).x,pt({x,y}).y,w*sx,h*sy},clip,col);
    }
    void dot (Pt pos, float r, Ink col, float stroke=0.f)
    {
        const auto q=pt(pos);
        if(stroke>0)
            lab::appendClippedCircleOutline(mesh,q.x,q.y,r*unit,juce::jmax(.65f,stroke*unit),col,clip,r>12?42:14);
        else lab::appendClippedDisc(mesh,q.x,q.y,r*unit,col,clip,r>12?40:14);
    }
    void line (Pt a, Pt b, float w, Ink col)
    {
        auto u=pt(a), v=pt(b);
        lab::appendClippedLine(mesh,u.x,u.y,v.x,v.y,juce::jmax(.32f,w*unit*.5f),col,clip);
    }
    void trace (const Path& r, Ink col, float w=1.5f, int step=1)
    {
        for(int i=0;i<r.n;i+=step)line(r.p[i],r.p[i+1],w,col);
    }
    void star (Pt at, float s, Ink col)
    {
        for(float side : {-1.f,1.f})for(float dir : {-1.f,1.f}){
            auto m=at+Pt(side,dir)*(.23f*s);
            face(at,m,at+Pt(side*s,0),col);
            face(at,m,at+Pt(0,dir*s*1.32f),col);
        }
    }

    // Geometry is offset along screen-space normals to preserve a consistent
    // physical strip width and prevent bevels from cracking at tight turns.
    enum class Finish { silk, satin, road, chrome, glass, beam, tape };
    void ribbon (const Path& r, Ink col, int lane, float radius,
                 Finish finish=Finish::silk, float speed=0.f, float ripple=.16f)
    {
        const auto white=juce::Colours::white;
        const auto light=mix(col,white,.70f);
        const auto trim=mix(col,ink,.42f);
        const bool bow=finish==Finish::satin, road=finish==Finish::road;
        const bool tape=finish==Finish::tape;
        const bool closed=r.p[0].getDistanceFrom(r.p[r.n])<.01f;
        const auto shell=bow?white:bare?mix(col,bg,.55f):bg;
        const auto ground=mix(col,bg,bow?.24f:road?.78f:tape?.68f:.48f);
        const float rim=juce::jmax(.55f,unit*1.24f);
        std::array<Pt,maxN+1> centre,normal;
        std::array<float,maxN+1> radii;
        for(int i=0;i<=r.n;i++){
            const float u=(float)i/r.n;
            centre[i]=pt(r.p[i]);
            const int left = i>0 ? i-1 : closed ? r.n-1 : 0;
            const int right = i<r.n ? i+1 : closed ? 1 : r.n;
            const Pt d=pt(r.p[right])-pt(r.p[left]);
            const float len=juce::jmax(.001f,std::sqrt(d.x*d.x+d.y*d.y));
            normal[i]={-d.y/len,d.x/len};
            const float gain=closed && finish==Finish::chrome
                                ? .47f+(.31f+.105f*std::sin(time*.82f+lane*2.f))*(1-std::cos(2*tau*u))
                                : road ? .1f+std::pow(u,1.35f)
                                : bow ? .79f+.32f*std::sin(pi*u)
                                : 1+ripple*std::sin(tau*1.6f*u+time*.82f+lane*2.f);
            radii[i]=juce::jmax(.62f,unit*radius*gain);
        }
        auto edge=[&](int i,float d,float plus=0.f){return centre[i]+normal[i]*(radii[i]*d+plus);};
        auto band=[&](float a,float b,Ink k,float expand=0.f,int step=1){
            for(int i=0;i<r.n;i+=step){
                const auto l=edge(i,a,-expand),m=edge(i,b,expand);
                const auto n=edge(i+1,b,expand),q=edge(i+1,a,-expand);
                tri(l,m,n,k);tri(l,n,q,k);
            }
        };
        if(glow>.02f)band(-1,1,col.withAlpha(.20f*glow),rim*(1.5f+2.5f*glow));
        band(-1,1,shell,rim);
        band(-1,1,ground);
        switch(finish)
        {
            case Finish::road:
                band(-1,-.76f,col);band(.76f,1,col);
                band(-.64f,-.59f,light);band(.59f,.64f,light);
                for(int j=0;j<10;j++){
                    const float f=frac(j*.10f+time*.14f),v=f*f;
                    line(r.at(v),r.at(v+.012f+.033f*v),1.1f+v,light.withAlpha(juce::jmin(.86f,v*12,(1-v)*10)));
                }
                break;
            case Finish::chrome:
                band(-1,-.48f,trim);band(-.92f,-.72f,white);band(-.66f,-.37f,col);
                band(.1f,.48f,mix(white,col,.4f));band(.48f,.84f,trim);band(.82f,.96f,light);
                break;
            case Finish::glass:
                band(-1,-.81f,light);band(-.70f,-.51f,col);band(.56f,.98f,col);
                band(.73f,.85f,white);
                break;
            case Finish::beam:
                band(-.72f,.72f,col);band(-.30f,.30f,light);break;
            case Finish::tape:
                band(-.98f,-.86f,col);band(.86f,.98f,col);
                band(-.76f,-.52f,light,0,3);band(.52f,.76f,light,0,3);
                break;
            default:
                band(-.93f,-.48f,col);band(-.90f,-.77f,light);band(.52f,.80f,col);
                if(bow){band(-.26f,.25f,light);band(.62f,.73f,white,0,2);}
                break;
        }
        const auto& wave=inlay[lane&1];
        Pt prev;
        for(int i=0;i<=r.n;i++)
        {
            float f=127.f*i/r.n;int idx=juce::jmin(126,(int)f);
            const float y=wave[idx]+(f-idx)*(wave[idx+1]-wave[idx]);
            const float wrap=closed ? juce::jmin(1.f,i*.25f,(r.n-i)*.25f) : 1.f;
            const Pt q=edge(i,y*wrap*(bow?.20f:.48f));
            if(i>0)lab::appendClippedLine(mesh,prev.x,prev.y,q.x,q.y,juce::jmax(.38f,.34f*width*unit),
                                          bow||finish==Finish::beam?mix(ink,col,.5f):light,clip);
            prev=q;
        }
        if(speed>0.f){
            const float f=frac(time*speed+.37f*lane);
            const auto c=white.withAlpha(juce::jmin(1.f,f*16,(1-f)*16));
            for(int j=0;j<6;j++)line(r.at(f-.008f*j),r.at(f-.008f*(j+1)),2.2f,c);
            dot(r.at(f),2.4f+high,c);
        }
    }

    void surf()
    {
        const float lift=8*low+4*std::sin(time*1.55f),flow=8*std::sin(.91f*time);
        const auto deep=mix(C,A,.20f);
        for(int j=0;j<3;j++)
            trace(track([&](float u){return Pt(410*u,137.f+j*14+(13+j*1.5f)*std::sin(u*9+time*.66f+j*.44f));}),
                  (j==1?A:deep).withAlpha(.48f),.95f);
        ribbon(curve({{-26,112},{44,192},{116,37-lift},{171,62-lift},{214,83-lift},{185,130},{156,114},
                      {114,88},{195,32-lift},{261,50-lift},{334,70},{375,153},{430,70-flow}}),
               deep,1,6+4*mid,Finish::silk,.145f,.31f);
        ribbon(curve({{-25,91},{39,71},{78,159},{152,149},{221,139},{230,76},{283,73-lift},
                      {347,68-lift},{338,141},{291,136},{248,132},{270,84},{305,95},{344,114},{360,175},{431,128+flow}}),
               A,0,8+3*low,Finish::silk,.162f,.31f);
        trace(curve({{-7,72},{30,66},{82,119},{116,124},{176,144},{191,119},{212,104}}),mix(A,ink,.34f),1.2f);
        trace(curve({{307,46-lift},{353,49-lift},{346,113},{423,48}}),A,1.55f);
        const auto glint=curve({{-14,146},{66,175},{169,14-lift},{261,27-lift},{332,38-lift},{341,112},{424,84}});
        trace(glint,B,1.3f);
        for(int j=0;j<4;j++){
            const auto q=glint.at(frac(j*.25f+time*.102f));
            dot(q,2.8f,B);dot(q-Pt(.6f,.8f),1.f,ink);
        }
        for(auto q : { Pt(54,66),Pt(71,53),Pt(195,50),Pt(370,139),Pt(361,156),Pt(93,156) })
            dot(q+Pt(3*std::cos(time*.78f+q.x),6*std::sin(time*.98f+q.y)),
                2.6f+(q.x==71?2.f:0.f)+high*.7f,mix(ink,A,.38f),1.1f);
    }

    void bow()
    {
        const float tilt=3.2f*std::sin(.95f*time),breathe=3*std::cos(1.29f*time)+6*low;
        const Pt at(205,95+tilt);
        const auto pink=mix(A,bg,.16f),teal=mix(B,bg,.11f);
        for(float s : {-1.f,1.f}){
            auto flip=[&](Path r){
                for(int i=0;i<=r.n;i++){
                    const auto q=r.p[i];
                    r.p[i]=at+Pt(q.x*s,q.y+q.x*s*.034f*std::sin(time*.93f));
                }
                return r;
            };
            ribbon(flip(curve({{3,7},{39,26},{60,81-breathe},{93,66-breathe},{121,53-breathe},{129,18},
                               {163,23},{192,28},{218,60+tilt},{245,26}})), s<0?teal:pink,s>0,8+2*mid,Finish::satin);
            ribbon(flip(curve({{0,-4},{53,-42-breathe},{111,-93-breathe},{124,-40-breathe},
                               {140,22-breathe},{57,19},{0,2}},38)),s<0?pink:teal,s<0,12+low,Finish::satin);
            trace(flip(curve({{4,0},{30,-10},{68,-36},{88,-29-breathe},{113,-21-breathe},{71,3},{35,-3}})),
                  (s<0?A:B).withAlpha(.61f),1.2f);
            star(at+Pt(s*158,-21+6*std::cos(time+s)),7.3f+high,s>0?A:B);
            star(at+Pt(s*59,34+2*std::sin(time*.72f)),4.7f,s>0?B:A);
            dot(at+Pt(s*169,-36),2.8f,s>0?A:B);
        }
        const float r=1+.067f*low;
        auto jewel=[&](Pt q){return at+Pt(q.x*unit/sx,q.y*unit/sy)*r;};
        auto heart=curve({{0,21},{-3,18},{-29,-2},{-18,-14},{-9,-23},{-2,-13},{0,-9},
                          {2,-13},{9,-23},{18,-14},{29,-2},{3,18},{0,21}},14);
        for(int i=0;i<=heart.n;i++)heart.p[i]=jewel(heart.p[i]);
        trace(heart,juce::Colours::white,10);trace(heart,ink,4);
        for(int i=0;i<heart.n;i++)face(at,heart.p[i],heart.p[i+1],A);
        line(jewel({-13,-7}),jewel({-9,-11}),2.8f,juce::Colours::white);
        star(jewel({9,1}),3.4f+high,juce::Colours::white);
    }

    void optical()
    {
        const Pt hub(205,98);
        for(int j=0;j<4;j++){
            const float r=40.f+j*j*11;
            trace(track([&](float u){return hub+Pt(r*1.4f*std::cos(tau*u),r*.9f*std::sin(tau*u));}),
                  C.withAlpha(.22f),1.f);
        }
        for(int i=0;i<5;i++){
            const float phi=i*tau/5+.15f*std::sin(time*.44f)-.19f;
            auto point=[&](float u){
                const float theta=phi+2.40f*u+.04f*mid*std::sin(pi*u),r=23+(224+11*low)*std::pow(u,1.55f);
                return Pt(4.4f*std::sin(time*.57f)*u+1.33f*r*std::cos(theta),.74f*r*std::sin(theta));
            };
            const auto strand=track([&](float u){return hub+point(u);},120);
            ribbon(strand,i==3?B:(i==0||i==2?C:A),i,6+mid,Finish::glass,.20f+i*.013f,.35f);
            trace(track([&](float u){return hub+point(u)*(1+.16f*u);}), (i==3?B:C).withAlpha(.72f),1);
        }
        dot(hub,31,bg);dot(hub,29,C,1.6f);dot(hub,25,mix(C,bg,.65f));
        for(int i=0;i<3;i++){
            const float ang=i*tau/3+time*.52f;
            trace(track([&](float u){return circle(hub,21,ang+u*1.7f);},19),i==0?A:i==1?B:C,5.4f);
        }
        dot(hub,14,bg);dot(hub,10.5f,B,1.6f);dot(hub,4+low,A);
    }

    void racing()
    {
        const float swing=(6+7*low)*std::sin(time*.77f);
        auto road=[&](float u,float s){
            return Pt(205+std::sin(1.68f*pi*u+.01f+s*.05f)*s*(29+u*177+swing),
                      24+197*std::pow(u,1.57f)+s*9*std::sin(pi*u)+3*(low-.5f)*u);
        };
        for(float s : {-1.f,1.f}){
            for(int i=0;i<3;i++)
                trace(track([&](float u){return road(u,s)+Pt(s*(22.f+i*11)*u,18*u);}),
                      (s>0?A:B).withAlpha(.22f),1);
            line({205+s*9,20},{205+s*85,20},1,A);
            line({205+s*85,20},{205+s*126,29},1,A);
            line({205+s*126,29},{205+s*210,29},1,A);
            for(int i=0;i<3;i++){
                const float x=205+s*(142+i*14),y=60+2*std::sin(time*.79f+i*.2f);
                const auto pen=(s>0?A:B).withAlpha(.9f-i*.23f);
                line({x+s*6,y-8},{x-s*3,y},3.4f,pen);line({x-s*3,y},{x+s*6,y+8},3.4f,pen);
            }
        }
        for(float s : {1.f,-1.f})
            ribbon(track([&](float u){return road(u,s);},140),s>0?A:B,s<0,21+3*mid,Finish::road);
    }

    void pixels()
    {
        // A soft voice moves the shuttle continuously between fixed pixels.
        for(int ch=0;ch<2;ch++){
            const float s=ch?1.f:-1.f;
            const Ink col=ch?A:B;
            const int cells=24;
            auto knot=[&](int i){
                const float u=(float)i/cells;
                return Pt(5+400*u,98+s*(49+10*low)*std::sin(3*pi*u)+6*std::sin(time+tau*u));
            };
            auto at=[&](float u){
                const int i=juce::jmin(cells-1,(int)(u*cells));
                const auto a=knot(i),b=knot(i+1);
                const float u3=(u*cells-i)*3.f;
                if(u3<1)return Pt(a.x+u3*(b.x-a.x)*.5f,a.y);
                if(u3<2)return Pt((a.x+b.x)*.5f,a.y+(b.y-a.y)*(u3-1));
                return Pt(b.x+(u3-3)*(b.x-a.x)*.5f,b.y);
            };
            auto tracePath=track(at,cells*3);
            trace(tracePath,bg,14.f);trace(tracePath,col,8.f);
            for (int i=0;i<3;i++) {
                const float x=71.f+i*134, y=ch?173.f:23.f;
                for (int k=-2;k<=2;k++) {
                    const float h=(5.f+12.f*mid)*(1-.32f*std::abs(k));
                    rect(x+7*k-2,y-h*.5f,4,h,col.withAlpha(.56f+.38f*high));
                }
            }
            for(int i=0;i<=cells;i+=3){
                const auto q=knot(i);rect(q.x-6,q.y-6,12,12,col);
                rect(q.x-3,q.y-3,6,6,bg);
            }
            trace(track([&](float u){return at(u)+Pt(0,2.6f*inlay[ch][(int)(u*127)]);},144),ink,1.f);
            const auto q=at(frac(time*.12f+.48f*ch));
            rect(q.x-11,q.y-4,22,8,ink);rect(q.x-4,q.y-11,8,22,ink);rect(q.x-3,q.y-3,6,6,col);
        }
    }

    void windows()
    {
        for(float s : {-1.f,1.f}){
            const auto col=s>0?A:B;
            const float lift=50.f+8*mid;
            const auto path=track([&](float u){
                return Pt(u*436-13,98+s*lift*std::sin(tau*u-.9f)+4*std::sin(time+u*pi));
            });
            ribbon(path,col,s>0,13,Finish::silk,.13f,0);
            const float f=.5f+s*.17f+.047f*std::sin(time*.84f+s);
            const auto q=path.at(f);
            rect(q.x-24,q.y-13,48,26,ink);
            rect(q.x-22,q.y-11,44,22,mix(bg,ink,.21f));
            rect(q.x-20,q.y-9,40,18,col);
            for(int j=0;j<3;j++){
                const auto x=q.x-17+12*j;
                rect(x,q.y-6,10,12,bg);rect(x+1,q.y-5,8,10,ink.withAlpha(.23f));
                line({x+2,q.y+2},{x+8,q.y+2},1.5f,ink);
                if(j>0)line({x+2,q.y-2},{x+8,q.y-2},1.5f,ink);
            }
        }
        for(float x : {105.f,305.f}){
            dot({x,98},17,bg);dot({x,98},16,ink,1.6f);dot({x,98},12,mix(bg,A,.55f));
            line(circle({x,98},10,time),circle({x,98},10,time+pi),2,ink);
        }
    }

    void luna()
    {
        for(int j=0;j<3;j++){
            const float a=tau*j/3;
            auto path=track([&](float u){return Pt(430*u-10,98+(50+6*low)*std::sin(a+tau*u+.13f*std::sin(time)));});
            ribbon(path,j==0?C:j==1?A:B,j,7+mid*3,Finish::glass,.124f+j*.02f);
            const auto centre=path.at(.20f+.30f*j+.065f*std::sin(time*.66f+a));
            const float r=14+4*mid;
            dot(centre,r+2,bg);dot(centre,r,j==0?B:A);dot(centre,r-3,mix(j==0?B:A,bg,.34f));
            dot(centre+Pt(-r*.26f,-r*.34f),r*.33f,mix(ink,juce::Colours::white,.80f));
            dot(centre+Pt(r*.37f,r*.36f),r*.11f,ink);
        }
    }

    void foil()
    {
        for(float s : {1.f,-1.f}){
            const float rise=56+6*mid;
            auto fold=curve({{-33,98+rise*s},{44,98+rise*s},{78,98-rise*s},{131,98-rise*s},
                             {192,98-rise*s},{218,98+rise*s},{276,98+rise*s},{334,98+rise*s},
                             {359,98-rise*s},{453,98-rise*s}});
            ribbon(fold,s>0?A:B,s<0,14+2*low,Finish::chrome,.159f,.53f);
            auto q=fold.at(.5f+.34f*std::sin(time*.72f+s*1.79f));
            star(q,5+5*high,ink);
        }
    }

    void mercury()
    {
        for(int j=0;j<2;j++){
            const float s=j?1.f:-1.f;
            auto pipe=track([&](float u){
                const float x=std::cos(tau*u), y=std::sin(tau*u);
                // Keep endpoint derivatives non-zero even as the two ellipses
                // tilt. The travelling ripple only bends their long sides.
                return Pt(205+164*x,98+(51+8*low)*y
                           +s*(17+4*mid)*x+10*y*y*std::sin(3*tau*u+time*.56f+s));
            },128);
            ribbon(pipe,j?A:B,j,12+3*mid,Finish::chrome,.124f+j*.028f,.67f);
            for(int i=0;i<3;i++){
                const auto q=pipe.at(frac(.16f*i+.5f*j+time*.067f));
                const float r=7+i*3+5*high;
                dot(q,r+1,bg);dot(q,r,j?A:B);dot(q,r*.74f,mix(C,bg,.41f));dot(q-Pt(2,3),r*.34f,juce::Colours::white);
            }
        }
    }

    void negativeSpace()
    {
        const float turn=.11f*std::sin(.58f*time);
        for(int j=0;j<2;j++){
            const auto arc=track([&](float u){
                const float v=(j+u)*pi, h=(52+9*low)*std::sin(v*2+turn);
                return Pt(205+155*std::cos(v),98+h);
            },112);
            if(j){
                trace(arc,ink,15);trace(arc,bg,12);
                for(int i=0;i<arc.n;i++){
                    const auto a=arc.p[i]+Pt(0,5*inlay[1][i]),b=arc.p[i+1]+Pt(0,5*inlay[1][i+1]);
                    line(a,b,1.35f,ink);
                }
            }else ribbon(arc,A,0,8+2*mid,Finish::beam,.0f,.15f);
            for (float side : {0.f,1.f}) {
                const auto end=arc.at(side);
                dot(end,11.6f,bg); dot(end,9.4f,ink); dot(end,7.f,bg); dot(end,3.f,A);
            }
            const auto q=arc.at(.50f+.40f*std::sin(time*.68f+pi*j));
            dot(q,6.5f,bg);dot(q,4.2f,A);
        }
    }

    void refraction()
    {
        for(float s : {1.f,-1.f}){
            const auto v=track([&](float u){return Pt(450*u-20,98+s*(42+8*low)*std::cos(tau*1.5f*u)
                       +6*std::sin(time*.72f+u*4));},132);
            ribbon(v,s>0?A:B,s>0,11+2*mid,Finish::glass,.120f);
        }
        for(int j=0;j<3;j++){
            const Pt q(55.f+150*j,98+6*std::sin(time*.72f+(j+.5f)*4/3));
            const float r=j==1?28+3*mid:17+2*high;
            dot(q,r,bg.withAlpha(.78f));
            dot(q,r,A,1.5f);
            for(float s : {-1.f,1.f}){
                const auto arc=track([&](float u){
                    return q+Pt((u*2-1)*r*.73f,s*(u-.5f)*r*1.28f+3*std::sin(pi*u));
                },32);
                ribbon(arc,s>0?A:B,s>0,3+low,Finish::glass);
            }
            trace(track([&](float u){return circle(q,r-3,pi+.28f+u);},12),juce::Colours::white,2.f);
        }
    }

    void neon()
    {
        for(int j=0;j<5;j++){
            const float u=frac(.12f*time+j*.2f),f=.12f+u*u;
            const auto gate=track([&](float v){return Pt(205+198*f*std::cos(tau*v),98+103*f*std::sin(tau*v));},8);
            trace(gate,C.withAlpha(.36f*std::sin(pi*u)),1.4f);
        }
        auto node=[&](float u,float s){return Pt(430*u-10,98+s*(52+8*mid)*std::sin(tau*u*2+time*.72f));};
        for(int i=1;i<16;i++){
            const float u=i/16.f;
            line(node(u,-1),node(u,1),1.4f,C.withAlpha(.44f));
        }
        for(float s : {-1.f,1.f}){
            ribbon(track([&](float u){return node(u,s);},144),s>0?A:B,s>0,4+low,Finish::beam,.19f);
            for(int i=1;i<10;i+=2)dot(node(i*.1f,s),3+high,ink);
        }
    }

    void crt()
    {
        for(float s : {-1.f,1.f}){
            const float x=205+s*180;
            for(int i=-2;i<=2;i++)rect(x+s*(i==0?4.f:0.f)-3,92.f+i*15,6,11,A);
            const auto arc=curve({{25,98},{91,98},{64,98+s*(77+9*low)},{139,98+s*48},
                                  {197,98+s*33},{212,98-s*53},{279,98-s*47},
                                  {338,98-s*45},{325,98},{385,98}});
            ribbon(arc,s<0?A:B,s>0,3+mid,Finish::beam,s>0?.15f:.17f);
        }
        const float u=frac(.24f*time),x=25+360*u;
        const auto tint=A.withAlpha(.70f*std::sin(pi*u));
        line({x,17},{x,179},1.3f,tint);
        rect(x-5,16,10,4,tint);rect(x-5,176,10,4,tint);
    }

    void tapeDeck()
    {
        for(float s : {1.f,-1.f}){
            const float rise=49+3*mid+7*s;
            auto tape=curve({{117,98+s*rise},{183,98+s*rise},{227,98-s*rise},{293,98-s*rise},
                              {355,98-s*rise},{360,98+s*rise},{293,98+s*rise},{229,98+s*rise},
                              {181,98-s*rise},{117,98-s*rise},{50,98-s*rise},{54,98+s*rise},{117,98+s*rise}});
            ribbon(tape,s>0?A:B,s>0,5+low,Finish::tape,.09f,0);
        }
        for(float s : {-1.f,1.f}){
            const Pt centre(205+s*88,98);
            const auto col=s>0?A:B;
            dot(centre,38,bg);dot(centre,37,col,2);dot(centre,32,mix(col,bg,.33f),1);
            for(int j=0;j<5;j++){
                const auto q=circle(centre,22,time*1.2f*s+tau*j/5);
                dot(q,7+2*low,col);dot(q,5,bg);
            }
            dot(centre,9,col);dot(centre,4,bg);
        }
    }

    void rave()
    {
        for(float s : {-1.f,1.f}){
            const auto col=s>0?A:B;
            for(int i=0;i<3;i++){
                const Pt q(205+166*s,43.f+55*i);
                rect(q.x-25,q.y-25,50,50,col);rect(q.x-23,q.y-23,46,46,bg);
                dot(q,19,col,2);dot(q,11+5*low,mix(bg,col,.53f));dot(q,6,col);
            }
            for(int i=0;i<3;i++){
                auto rayPath=track([&](float u){
                    return Pt(205+s*(141-282*u),43.f+55*i+u*(58-55*i+53*std::sin(time*1.4f+i+s)));
                },54);
                ribbon(rayPath,col,i%2,1.3f+mid,Finish::beam,.25f+i*.01f);
            }
        }
    }

    void hinge()
    {
        const float fold=18+8*low+6*std::sin(time);
        for(float s : {-1.f,1.f}){
            const auto col=s<0?A:B;
            for(float d : {-1.f,1.f}){
                line({205+s*10,98+d*77},{205+s*169,98+d*(77-fold)},3,col);
                line({205+s*169,98+d*(77-fold)},{205+s*169,98},3,col);
                auto r=track([&](float u){return Pt(205+s*(8+156*u),
                          98+d*(38+6*mid)*std::cos(u*tau+.16f*std::sin(time)));});
                ribbon(r,d<0?A:B,d>0,6+high,Finish::silk,.21f,0.f);
            }
        }
        rect(193,15,24,166,bg);
        for(int j=0;j<3;j++){
            rect(197,19.f+j*54,16,50,A);rect(200,19.f+j*54,4,50,ink);
        }
    }

    void soda()
    {
        for(int j=0;j<2;j++){
            const float side=j?1.f:-1.f;
            auto straw=track([&](float u){return Pt(470*u-30,98+side*(49+7*low)*
                std::sin(tau*u*1.42f+std::sin(time*.83f)*.18f));},130);
            const auto col=j?A:B;
            ribbon(straw,col,j,15+mid,Finish::glass,.0f,.03f);
            for(int i=0;i<7;i++){
                const float f=frac(time*.085f*side+i/7.f);
                const auto q=straw.at(f);
                const float r=4.f+4.f*(i%2)+high;
                dot(q,r,bg);dot(q,r-1,mix(col,bg,.72f));dot(q-Pt(r*.26f,r*.33f),r*.32f,juce::Colours::white);
            }
        }
    }

    void viewfinder()
    {
        for(float s : {-1.f,1.f}){
            for(float d : {-1.f,1.f}){
                const Pt q(205+s*174,98+d*72);
                line(q,q-Pt(s*28,0),2,ink);line(q,q-Pt(0,d*22),2,ink);
            }
            auto tape=curve({{-20,98+s*38},{59,98+s*38},{81,98-s*(44+6*low)},{155,98-s*30},
                             {221,98-s*24},{197,98+s*26},{273,98+s*36},
                             {338,98+s*47},{339,98-s*43},{439,98-s*43}});
            ribbon(tape,s>0?A:B,s>0,12+mid,Finish::tape,.134f,.25f);
            for(int j=0;j<2;j++){
                const auto q=tape.at(.27f+j*.46f+.082f*std::sin(time+s));
                dot(q,5,ink);dot(q,3,bg);
            }
        }
        for(float s : {-1.f,1.f}){
            line({205,98+s*6},{205,98+s*14},1.5f,ink);
            line({205+s*6,98},{205+s*14,98},1.5f,ink);
        }
        dot({333,34},4+2*high,B);
    }

    void draw (int id)
    {
        switch(id){
            case 0: pixels(); break;
            case 1: windows(); break;
            case 2: luna(); break;
            case 3: foil(); break;
            case 4: mercury(); break;
            case 5: negativeSpace(); break;
            case 6: refraction(); break;
            case 7: neon(); break;
            case 8: crt(); break;
            case 9: optical(); break;
            case 10: tapeDeck(); break;
            case 11: surf(); break;
            case 12: bow(); break;
            case 13: rave(); break;
            case 14: hinge(); break;
            case 15: soda(); break;
            case 16: viewfinder(); break;
            case 17: racing(); break;
            default: negativeSpace(); break;
        }
    }
};
}
