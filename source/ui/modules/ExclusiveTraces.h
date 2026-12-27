#pragma once

#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/ExclusiveInstruments.h"

namespace y2k::exclusive
{
    // Build one mesh from analyser samples. GPU, floating panels and export
    // share the mesh, including the independently lit joints and end caps.
    struct Trace
    {
        std::vector<float>& v;
        Box clip;
        int skin = index();

        void line (Pt a, Pt b, float w, Ink c) const
        {
            lab::appendClippedLine (v,a.x,a.y,b.x,b.y,w*.5f,c,clip);
        }
        void dot (Pt p, float r, Ink c) const
        {
            lab::appendClippedDisc (v,p.x,p.y,r,c,clip,8);
        }
        void joint (Pt p, float d, Ink c, int k) const
        {
            const auto z = c.interpolatedWith(juce::Colours::white,.69f);
            auto box=[&](float x,float y,float w,float h,Ink ink){
                lab::appendClippedQuad (v,{p.x+x*d,p.y+y*d,w*d,h*d},clip,ink);
            };
            switch(skin)
            {
                case 0:box(-1,-.33f,2,.66f,c);box(-.33f,-1,.66f,2,c);break;
                case 1:box(-1,-1,2,2,c);box(-.65f,-.65f,1.3f,.48f,z);break;
                case 2:case 4:case 6:case 15:
                    dot(p,skin==4?d*1.35f:d,c);
                    if(skin==6 || skin==15)dot(p,d*.68f,PinkXP::content);
                    dot(p-Pt(d*.21f,d*.41f),d*.28f,z);break;
                case 3:case 9:case 10:
                    dot(p,d,c);
                    dot(p,d*(skin==9?.62f:.39f),skin==3?z:PinkXP::content);
                    if (skin==10) box(-.18f,-1.7f,.36f,.72f,z);break;
                case 5:line(p-Pt(d*.5f,d),p+Pt(d*.5f,d),1.2f,c);break;
                case 7:
                    for (float s : {-1.f,1.f}){
                        Pt b=p+Pt(s*d,0);
                        line(p-Pt(0,d),b,1.5f,c);line(p+Pt(0,d),b,1.5f,c);
                    }break;
                case 8:case 14:
                    for (int i=0;i<3;++i)box(-1,-1+i*.72f,skin==8?2.f:.65f*(i+1),.49f,c);
                    break;
                case 11:
                    if(k%4==0 && d>=3)
                    {
                        const int q=juce::jlimit(1,3,int(d/3));
                        millennium::dolphinRuns({int(p.x)-14*q,int(p.y)-8*q,28*q,16*q},c,z,
                             [&](juce::Rectangle<int> r, Ink ink){lab::appendClippedQuad(v,r.toFloat(),clip,ink);});
                    }
                    else { box(-.22f,-1,.44f,2,c);box(-1,-.22f,2,.44f,c); }
                    break;
                case 12:
                    for(float s:{-1.f,1.f}){
                        auto b=p+Pt(s*d*.42f,-d*.34f);
                        dot(b,d*.57f,c);line(b,p+Pt(0,d*.62f),.84f*d,c);
                    }
                    break;
                case 13:box(-1,-1,.35f,2,c);box(-.30f,-1,.88f,2,c);box(.74f,-1,.22f,2,c);break;
                case 16:
                    for(float s:{-1.f,1.f}){
                        box(s-.12f,-1,.24f,2,c);
                        for(float t:{-1.f,1.f})box(s<0?-1.f:.34f,t-.10f,.66f,.22f,c);
                    }break;
                default:line(p+Pt(-d*.64f,d),p+Pt(d*.64f,-d),.86f*d,c);break;
            }
        }

        // The end point is always the real sample. A span connects a Pan band
        // to zero, an audio sample to its ring, or a note to the writing head.
        void span (Pt a, Pt b, Ink c, int i, float pitch) const
        {
            auto p=[&](float t){return a+(b-a)*t;};
            const float h=a.getDistanceFrom(b);
            if(h<.6f) return;
            const float w=juce::jlimit(1.f,12.f,pitch);
            const auto softly=c.withMultipliedAlpha(.35f);
            const auto top=c.interpolatedWith(juce::Colours::white,.42f);
            switch (skin)
            {
                case 0: case 1: case 8: case 11: case 14:
                {
                    const int m=juce::jlimit (1,16,int(h/(skin==8?3.f:skin==11?5.f:7.f)));
                    for(int j=0;j<m;++j)
                    {
                        auto ink = skin==11?c.withRotatedHue(.17f*(1.f-(float)j/m)):c;
                        if(skin==14 && j%3==2)ink=softly;
                        line(p(float(j)/m),p((j+.72f)/m),w*(skin==8?.35f:.79f),ink);
                        if(skin==1)line(p(float(j)/m),p((j+.16f)/m),w*.69f,top);
                    }
                    break;
                }
                case 2:case 4:case 15:
                {
                    line(a,b,skin==4?w:1.1f,softly);
                    const int n=juce::jlimit(1,8,int(h/juce::jmax(w,7.f)));
                    for(int j=1;j<=n;++j)
                    {
                        const float r=w*(skin==15?.16f+.13f*((j+i)%3):skin==4?.57f:.42f);
                        auto q=p((float)j/n);dot(q,r,c);
                        if(r>1.5f)dot(q-Pt(0,r*.4f),r*.31f,top);
                    }
                    break;
                }
                case 3:case 6:case 9:
                    line(a,b,.91f*w,softly);line(a,b,.32f*w,c);
                    if(skin==3)line(p(.43f),p(.57f),.84f*w,top);
                    if(skin==6)dot(b,w*.46f,c);
                    if(skin==9)for(float t:{.3f,.7f,1.f})dot(p(t),w*.38f,c);
                    break;
                case 5:line(a,b,1.1f,c);break;
                case 7:line(a,b,w*.88f,softly);line(a,b,1.55f,c);line(p(.86f),b,1.f,top);break;
                case 10:line(a,b,w*.75f,softly);line(p(.62f),b,w*.75f,c);line(p(.9f),b,w*.86f,top);break;
                case 12:line(a,b,w*.42f,softly);if (i%4==0)joint(b,w*.59f,c,i);break;
                case 13:line(a,b,w*(i%3==0?.25f:i%5==0?.7f:.92f),c);break;
                case 16:line(a,b,w*.78f,softly);if (i%2==0)line(p(.1f),b,1.f,c);break;
                default:
                    line(a+Pt(w*.42f,0),b,w*.72f,c);line(p(.83f),b,w*.64f,top);break;
            }
        }
    };

    template <class Draw>
    void cpu (G& g, juce::Rectangle<int> box, Draw draw)
    {
        GlDirectModuleBase::VertexStream mesh;
        draw (mesh.vertices);
        lab::paintVertexStreamCpu (g,mesh,box);
    }

    inline void osc (std::vector<float>& v, Box b, const juce::Array<float>& left, const juce::Array<float>& right,
                     Ink l, Ink r, int channel, float gain)
    {
        const int n=juce::jmin(left.size(),right.size());
        if(n<2 || b.isEmpty())return;
        Trace trace{v,b};
        const int skin=trace.skin;
        const float h=b.getHeight(), w=b.getWidth(), d=juce::jmin(w,h);
        const auto ctr=b.getCentre();
        const bool round=skin==3 || skin==4 || skin==6 || skin==7 || skin==9 || skin==10 || skin==15;
        const int count=juce::jmin(n,juce::jlimit(18,140,int((round?d*2.f:w)/(skin==13?4.f:7.f))));
        for(int lane=0;lane<2;++lane)
        {
            if(channel!=2 && channel!=lane)continue;
            const auto& samples=lane?right:left;
            const auto c=lane?r:l;
            Pt prev{};
            float best=.001f;Pt tip{};
            for(int i=0;i<count;++i)
            {
                const float t=(i+.5f)/count;
                float sample=0;
                for(int j=n*i/count;j<n*(i+1)/count;++j)
                    if(std::abs(samples[j])>std::abs(sample))sample=samples[j];
                sample=juce::jlimit(-1.f,1.f,sample*gain);
                const float a=t*2*pi-pi*.5f;
                const float x=b.getX()+t*w;
                const float sign=lane?-1.f:1.f;
                const Pt stem=round?ctr+Pt(std::cos(a),std::sin(a))*d*.29f:Pt(x,ctr.y);
                Pt crest=round?stem+Pt(std::cos(a),std::sin(a))*d*(.02f+.16f*std::abs(sample))*sign:
                                Pt(x,ctr.y-sign*(.12f+sample*.33f)*h);
                if(!round && (skin==0||skin==1||skin==11||skin==12||skin==13||skin==14||skin==17))
                    crest.y=ctr.y-sign*std::abs(sample)*.47f*h;
                if(!round && std::abs(sample)<.00001f)crest.y=ctr.y;
                if(std::abs(sample)>best){best=std::abs(sample);tip=crest;}
                if(i>0)trace.line(prev,crest,skin==5?2.1f:1.2f,c);
                if(std::abs(sample)>.00001f)trace.span(stem,crest,c.withAlpha(.75f),i,(round?d*1.71f:w)/count);
                prev=crest;
            }
            if(best>.001f) trace.joint(tip,juce::jlimit(2.f,7.f,d*.041f),c,lane==0?0:1);
        }
    }

    // Use the same auto-gain, channel angles, crossover and ink as the dot view.
    template <class Points>
    inline void field (std::vector<float>& v, Box box, Pt origin, float radius, const Points& points, float dotSize)
    {
        if (radius <= 0.f || box.isEmpty()) return;
        Trace t{v,box};
        const int count=juce::jlimit(15,65,(int)(radius*.47f));
        float tops[65]{};
        Ink inks[65]{};
        for (const auto& p : points)
        {
            const float x = origin.x - p.x, y = juce::jmax (0.f, origin.y - p.y);
            const auto lane = juce::jlimit (0, count-1, (int) (count*std::atan2(y,x)/pi));
            const auto level = unit (std::hypot(x,y) / radius);
            if (level > tops[lane])
            {
                tops[lane] = level;
                inks[lane] = p.col;
            }
        }
        Pt last{};
        for(int i=0;i<count;++i)
        {
            const float a=pi*(i+.5f)/count;
            const Pt u{-std::cos(a),-std::sin(a)};
            const Pt peak=origin+u*(radius*tops[i]);
            if (tops[i]>.001f)
            {
                const auto ink=pigment(inks[i]);
                t.span(origin,peak,ink.withAlpha(.68f),i,radius*2.f/count);
                if(i%4==0)t.joint(peak,juce::jlimit(1.4f,8.f,radius*.023f*dotSize),ink,i/4);
                if(i && tops[i-1]>.001f)t.line(last,peak,.65f*dotSize,ink);
            }
            last=peak;
        }
    }

    template <class Samples>
    inline void phase (std::vector<float>& v, Box box, float gain, const Samples& l,
                       const Samples& r, Ink ink, float corr, float stroke, bool guides)
    {
        if(box.isEmpty())return;
        Trace t{v,box};
        const float radius=juce::jmin(box.getWidth(),box.getHeight())*.46f;
        const Pt c=box.getCentre();
        const int n=(int) juce::jmin(l.size(),r.size());
        Pt prev{};
        const int step=juce::jmax(1,n/180);
        for(int j=0;j<n;j+=step)
        {
            const auto pt=c+Pt(l[j]-r[j],-l[j]-r[j])*(radius*.59f*gain);
            const auto col=ink.withRotatedHue(.1f*((float)j/juce::jmax(1,n)));
            if(j>0)t.line(prev,pt,stroke*.675f,col.withAlpha(.79f));
            if(j%(step*6)==0)t.span(c,pt,col.withAlpha(.36f),j/step,5.f);
            if(j%(step*21)==0 && c.getDistanceFrom(pt)>6)t.joint(pt,juce::jlimit(2.f,6.f,radius*.06f),col,j/step);
            prev=pt;
        }
        if(guides && !PinkXP::shouldHideModuleGuides()){
            for(int i=-8;i<=8;++i)
            {
                const float a=i*pi/16;
                const Pt ray{std::sin(a),-std::cos(a)};
                const auto col=ink.withAlpha(i<=corr*8?.92f:.20f);
                t.span(c+ray*radius*.87f,c+ray*radius*.99f,col,i+8,radius*.106f);
            }
        }
    }

    inline void map (std::vector<float>& v, Box b, float base,
                     const std::vector<Pt>& pts,const std::vector<Ink>& colours)
    {
        if(pts.size()<2 || pts.size()!=colours.size() || b.isEmpty())return;
        Trace trace{v,b};
        int n=juce::jmin((int)pts.size(),juce::jlimit(8,96,(int)(b.getWidth()/7)));
        Pt last{};
        for(int i=0;i<n;++i)
        {
            size_t k=pts.size()*i/n;
            for(size_t j=k+1;j<pts.size()*(i+1)/n;++j)
                if(std::abs(pts[j].y-base)>std::abs(pts[k].y-base))k=j;
            auto p=pts[k];
            auto c=colours[k];
            trace.span({p.x,base},p,c,i,b.getWidth()/n);
            if(i>0)trace.line(last,p,1.36f,c);
            if(i%5==0 && std::abs(p.y-base)>1)trace.joint(p,4.f,c,i/5);
            last=p;
        }
    }
}
