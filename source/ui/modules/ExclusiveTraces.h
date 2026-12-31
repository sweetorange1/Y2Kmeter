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

    // Draw complete, time-aligned stereo traces. No symbol is tied to the
    // current peak sample: adjacent cycles can trade that peak on every frame.
    inline void osc (std::vector<float>& v, Box b, const std::vector<float>& left,
                     const std::vector<float>& right, double offset, double span,
                     Ink l, Ink r, int channel, float gain, float lineWidth
                    #if defined(Y2K_PETJAM_INTEGRATED)
                     , std::array<std::vector<Pt>, 2>* contours = nullptr
                    #endif
                    )
    {
        const int n = (int) juce::jmin (left.size(), right.size());
        if (n < 2 || b.isEmpty() || span <= 0.0) return;
        Trace pen {v, b};
        const int skin = pen.skin;
        const bool stereo = channel == 2, bare = PinkXP::shouldHideModuleBackplate();
        const float w = b.getWidth(), h = b.getHeight();
        const float scale = juce::jlimit (.56f, 1.65f, juce::jmin (w / 384.f, h / 170.f));
        const float width = scale * lineWidth;
        const int count = juce::jlimit (32, 760, (int) (w * .84f));
        const auto paper = PinkXP::content;
        const auto ink = PinkXP::readableInkOn (paper);
        const bool step = skin == 0 || skin == 14;
        const float padX = juce::jmin (11.f * scale, w*.045f);

        for (int lane = 1; lane >= 0; --lane)
        {
            if (! stereo && channel != lane) continue;
            const auto& src = lane ? right : left;
            const auto dye = lane ? r : l;
            const auto col = pigment (dye, skin == 12 ? 2.65f : 3.f);
            const auto light = col.interpolatedWith (juce::Colours::white, .73f);
            const float sign = lane ? 1.f : -1.f;
            const float separation = ! stereo ? 0.f : skin == 17 ? .24f : skin == 12 ? .14f
                                          : skin == 3 || skin == 4 || skin == 9 ? .155f
                                          : skin == 11 ? .105f : skin == 5 ? .02f
                                          : skin == 13 || skin == 1 || skin == 16 ? .20f : .085f;
            const float amplitude = stereo ? juce::jmin (.355f,.46f-separation) : .45f;
            const float base = b.getCentreY() + sign*separation*h;
            if (! PinkXP::shouldHideModuleGuides() && ! bare
               #if defined(Y2K_PETJAM_INTEGRATED)
                && contours == nullptr
               #endif
               )
            {
                pen.line ({b.getX()+padX,base},{b.getRight()-padX,base},.74f,col.withAlpha (.22f));
                // A fixed channel mark, wholly outside the sampling path.
                const auto origin = Pt (b.getX()+padX,base);
                pen.line (origin-Pt(padX*.76f,0), origin-Pt(1,0), 2.6f*scale, col);
            }

            auto evaluate = [&] (float u)
            {
                const double x = juce::jlimit (0., (double) n-1., offset + u*span);
                const int j = (int) x;
                const float f = (float) (x-j);
                float val = src[(size_t) j] + f*(src[(size_t) juce::jmin(n-1,j+1)] - src[(size_t) j]);
                // Average within a single screen pixel instead of sampling an
                // arbitrary local maximum. This leaves stereo phase intact.
                const int radius = juce::jlimit (0, 7, (int) (.5*span/count));
                if (radius > 0)
                {
                    float sum = val*(radius+1);
                    for (int k=1; k<=radius; ++k)
                        sum += (radius+1-k)*(src[(size_t) juce::jmax(0,j-k)] + src[(size_t) juce::jmin(n-1,j+k)]);
                    val = sum/((radius+1)*(radius+1));
                }
                return juce::jlimit (-1.f,1.f, val*gain);
            };
            auto point = [&] (float u, float sample)
            {
                return Pt (b.getX()+padX+u*(w-2*padX),base - sample*h*amplitude);
            };

            const int segments = step ? juce::jmax (16,count/(skin == 14 ? 3 : 5)) : count;
           #if defined(Y2K_PETJAM_INTEGRATED)
            // Read just the displayed centreline, including stereo offsets,
            // the weighted sample window and the two staircase skins.
            if (contours != nullptr)
            {
                auto& path = (*contours)[(size_t) lane];
                path.reserve ((size_t) (1 + segments * (step ? 2 : 1)));
                for (int i = 0; i <= segments; ++i)
                {
                    const float u = (float) i / segments;
                    const auto p = point (u, evaluate (u));
                    if (step && i > 0) path.push_back ({ p.x, path.back().y });
                    path.push_back (p);
                }
                continue;
            }
           #endif
            if (step)
            {
                Pt prev = point (0.f, evaluate (0.f));
                const float sw = juce::jmax (1.2f, width*(skin == 0 ? 1.7f : 1.12f));
                for (int i=1; i<=segments; ++i)
                {
                    const float u = (float)i / segments;
                    const auto end = point (u,evaluate (u));
                    const Pt elbow (end.x, prev.y);
                    pen.line (prev-Pt(sw*.5f,0),elbow+Pt(sw*.5f,0),sw,col);
                    pen.line (elbow,end,sw,col);
                    prev = end;
                }
                continue;
            }

            // Share both edges across segment boundaries. Rendering whole
            // layers in order keeps the paper outline behind the coloured line.
            std::array<Pt, 761> points, normals;
            for (int i=0; i<=segments; ++i)
            {
                const float u = float(i) / segments;
                points[(size_t)i] = point (u, evaluate (u));
            }
            for (int i=0; i<=segments; ++i)
            {
                const auto delta = points[(size_t)juce::jmin (segments,i+1)] - points[(size_t)juce::jmax (0,i-1)];
                normals[(size_t)i] = Pt (-delta.y,delta.x) / juce::jmax (.001f, delta.getDistanceFromOrigin());
            }
            auto draw = [&] (float wt, Ink hue, float dx=0.f, float dy=0.f)
            {
                auto side = [&] (size_t i, float sign)
                {
                    const auto p = points[i] + Pt (dx*scale,dy*scale) + normals[i]*(sign*wt*width*.5f);
                    return lab::makeColorVert (p.x,p.y,hue);
                };
                auto p = side (0,1.f), q = side (0,-1.f);
                for (int i=1; i<=segments; ++i)
                {
                    const auto top = side ((size_t)i,1.f), bottom = side ((size_t)i,-1.f);
                    lab::appendClippedTri (v,p,top,bottom,b);
                    lab::appendClippedTri (v,p,bottom,q,b);
                    p = top;
                    q = bottom;
                }
            };
            switch (skin)
            {
                case 1: draw (2.4f,ink,.8f,1.2f);draw(1.7f,col);break;
                case 2: draw (4.8f,col.withAlpha(.26f));draw(2.9f,col);draw(.82f,light,0,-1);break;
                case 3: draw (2.8f,ink);draw(2.2f,light);draw(1.25f,col,0,.8f);break;
                case 4: draw (3.8f,col);draw(1.7f,light,0,-1);draw(.78f,col.darker(.28f),0,1.3f);break;
                case 5: draw (lane ? 1.9f : 1.15f,col);break;
                case 6: draw (5.6f,col.withAlpha(.19f));draw(2.85f,col);draw(1.5f,bare?light:paper);break;
                case 7: draw (8.f,col.withAlpha(.09f));draw(3.8f,col.withAlpha(.42f));draw(1.3f,light);break;
                case 8: draw (3.4f,col.withAlpha(.17f),-3.f,0);draw(1.25f,col);break;
                case 9: case 11:
                    draw (skin == 9 ? 4.f : 6.1f,col.withAlpha(.13f));
                    draw (2.f,col);draw(.62f,light);break;
                case 10: draw (3.f,ink);draw(1.65f,col);draw(.7f,light,0,-.65f);break;
                case 12:
                    if (! bare) draw (6.4f,ink.withAlpha(.18f),1.3f,2.5f);
                    draw (5.4f,ink);draw (4.f,juce::Colours::white);draw (2.25f,col);
                    break;
                case 13: draw (lane ? 1.3f : 3.2f, col);break;
                case 15: draw (5.f,col.withAlpha(.23f));draw(3.2f,col);draw(1.12f,light,0,-1.22f);break;
                case 16: draw (1.2f,col.withAlpha(.32f),2.6f,.2f);draw(1.2f,col);break;
                case 17:
                    draw (.66f,col.withAlpha(.6f),0,-3.5f);draw (.66f,col.withAlpha(.6f),0,3.5f);
                    draw (1.8f,col);draw (.6f,light);break;
                default: draw (1.f,col);break;
            }
        }
    }

    // Same materials on the phase envelope, energy fan and frequency map.
    // Use continuous strokes. Stamping a glyph at every nth sample makes it
    // jump when the buffer advances and hides the actual mid/side contour.
    inline void stereoEdge (const Trace& t, Pt a, Pt b, Ink col, float thickness)
    {
        const float w=juce::jlimit (.75f,4.5f,thickness);
        const Ink light=col.interpolatedWith (juce::Colours::white,.60f).withAlpha (col.getFloatAlpha());
        const Ink deep=col.darker (.45f);
        auto stroke = [&](float size, Ink colour, float dx=0, float dy=0)
        {
            const Pt off (dx*w,dy*w);
            t.line (a+off,b+off,size*w,colour);
        };
        switch (t.skin)
        {
            case 0: case 14:
            {
                const Pt elbow (b.x,a.y);
                t.line (a,elbow,w*(t.skin==0?1.52f:1.08f),col);
                t.line (elbow,b,w*(t.skin==0?1.52f:1.08f),col);
                break;
            }
            case 1: stroke(1.8f,deep,.8f,.8f);stroke(1.25f,col);break;
            case 2: stroke(2.6f,col);stroke(.64f,light,0,-.48f);break;
            case 3: stroke(2.35f,deep);stroke(1.6f,light);stroke(.78f,col,0,.42f);break;
            case 4: stroke(3.1f,col);stroke(1.f,light,0,-.77f);stroke(.5f,deep,0,.9f);break;
            case 5: stroke(.85f,col);break;
            case 6: stroke(4.5f,col.withMultipliedAlpha(.13f));stroke(2.3f,col);stroke(1.f,light);break;
            case 7: stroke(5.2f,col.withMultipliedAlpha(.13f));stroke(2.f,col);stroke(.64f,light);break;
            case 8: stroke(1.6f,col.withMultipliedAlpha(.24f),0,2.1f);stroke(.94f,col);break;
            case 9: stroke(.85f,col.withMultipliedAlpha(.57f),0,-2.f);stroke(1.05f,col);break;
            case 10: stroke(2.6f,deep);stroke(1.7f,col);stroke(.53f,light);break;
            case 11: stroke(4.4f,col.withMultipliedAlpha(.22f));stroke(1.67f,col);stroke(.57f,light);break;
            case 12: stroke(4.2f,deep);stroke(3.4f,light);stroke(1.55f,col);break;
            case 13: stroke(2.3f,col);break;
            case 15: stroke(4.2f,col.withMultipliedAlpha(.26f));stroke(2.4f,col);stroke(.66f,light,0,-.65f);break;
            case 16: stroke(.8f,col.withMultipliedAlpha(.4f),1.5f,0);stroke(.92f,col);break;
            default: stroke(.68f,col.withMultipliedAlpha(.55f),0,2.f);stroke(1.7f,col);stroke(.56f,light);break;
        }
    }

    inline void stereoWedge (const Trace& t, Pt pivot, Pt a, Pt b, Ink centre, Ink first, Ink second)
    {
        lab::appendClippedTri(t.v,lab::makeColorVert(pivot.x,pivot.y,centre),
            lab::makeColorVert(a.x,a.y,first),lab::makeColorVert(b.x,b.y,second),t.clip);
    }

    struct RadarFanOptions
    {
        int   pointerStyle   = 0;     // 0=Needle, 1=Arrow, 2=Beacon, 3=Bracket, 4=Minimal
        int   fillStyle      = 0;     // 0=Dual Layer, 1=Tri-Band, 2=Outline, 3=Ribbon
        bool  showPeakArc    = true;  // outer peak-hold rim & perimeter degree ticks
        float edgeWidth      = 1.6f;  // contour stroke weight
        float smoothedAngle  = -1.0f; // optional smoothed centroid angle in [0, pi]; <0 uses instantaneous
        float smoothedSpread = -1.0f; // optional smoothed angular spread in [0, pi*0.5]; <0 uses instantaneous
        const float* peakHoldBins = nullptr; // optional peak-hold radii [0..1] indexed 0..peakHoldBinCount-1
        int   peakHoldBinCount    = 0;
    };

    // Clean, neutral studio-grade polar dual-layer energy fan + stereo balance pointer.
    // Respects the active module palette / 3-band colours and supports configurable
    // layering (Dual Layer / Tri-Band / Outline / Ribbon), pointer styles (Needle /
    // Arrow / Beacon / Bracket / Minimal), and an optional decaying peak-hold rim.
    template <class Points>
    inline void radarFan (std::vector<float>& v, Box box, Pt origin, float radius,
                          const Points& points, const RadarFanOptions& opt)
    {
        if (radius <= 0.f || box.isEmpty()) return;
        Trace t { v, box };
        constexpr int maxBins = 73;
        const int last = 2 * juce::jlimit (9, 36, int (radius * .14f));
        struct Bin { float top = 0.f, power = 0.f, weight = 0.f; Ink ink; };
        Bin fan[3][maxBins] {};
        float sum = 0.f, moment = 0.f, radialMoment = 0.f;
        int layers = 1;

        for (const auto& p : points)
        {
            const float x = p.x - origin.x, y = juce::jmax (0.f, origin.y - p.y);
            const float r = unit (std::hypot (x, y) / radius);
            if (r < .001f) continue;
            const float angle = std::atan2 (y, -x); // 0 = left, pi/2 = center, pi = right
            const float pos = last * angle / pi;
            const int layer = juce::jlimit (0, 2, p.layer);
            layers = juce::jmax (layers, layer + 1);
            for (int i = juce::jmax (0, int (pos) - 1); i <= juce::jmin (last, int (pos) + 2); ++i)
            {
                const float delta = pos - i;
                const float weight = unit (1.f - delta * delta * .26f);
                auto& bin = fan[layer][i];
                bin.power += r * r * weight;
                bin.weight += weight;
                if (r * weight > bin.top) { bin.top = r * weight; bin.ink = p.col; }
            }
            const float w = r * r;
            moment += angle * w;
            radialMoment += r * w;
            sum += w;
        }

        const bool guides = ! PinkXP::shouldHideModuleGuides();
        const bool greenScreen = PinkXP::isGreenScreenBackdrop();
        const auto ink = PinkXP::readableInkOn (PinkXP::content);
        const auto pri = pigment (lab::primaryAccent(), 3.0f);
        const auto sec = pigment (lab::secondaryAccent (true), 2.8f);
        const float edgeW = juce::jlimit (.95f, 3.2f, opt.edgeWidth);

        // Optional perimeter degree ticks when peak-hold rim mode is enabled.
        if (opt.showPeakArc && guides && radius >= 24.f)
        {
            for (int deg = -75; deg <= 75; deg += 15)
            {
                const bool major = (deg % 30 == 0);
                const float a = pi * 0.5f + (float) deg * (pi / 180.f);
                const Pt ray (-std::cos (a), -std::sin (a));
                const float len = major ? 5.0f : 2.6f;
                t.line (origin + ray * (radius - len), origin + ray * (radius + 0.5f),
                        major ? 1.25f : 0.8f, ink.withAlpha (major ? .44f : .22f));
            }
        }

        // Render polar energy fan according to chosen fillStyle (0=Dual, 1=Tri-Band, 2=Outline, 3=Ribbon).
        const int fillMode = juce::jlimit (0, 3, opt.fillStyle);
        for (int layer = 0; layer < layers; ++layer)
        {
            Pt prev = origin, prevBody = origin;
            Ink previous;
            for (int i = 0; i <= last; ++i)
            {
                const auto& bin = fan[layer][i];
                const float angle = pi * (float) i / (float) last;
                const Pt ray (-std::cos (angle), -std::sin (angle));
                const float rms = std::sqrt (bin.power / juce::jmax (.0001f, bin.weight));
                const float bodyR = juce::jmin (bin.top, rms);
                const auto peak = origin + ray * (radius * bin.top);
                const auto body = origin + ray * (radius * bodyR);
                const auto col = bin.top > .001f ? pigment (bin.ink, 2.8f) : Ink();

                if (i > 0 && (bin.top > .001f || ! previous.isTransparent()))
                {
                    auto start = previous.isTransparent() ? col : previous;
                    auto end   = col.isTransparent() ? start : col;
                    const auto hiCol = end.interpolatedWith (juce::Colours::white, 0.35f);

                    if (fillMode == 0 || fillMode == 1)
                    {
                        // Dual Layer / Tri-Band: translucent peak cone + richer sustained RMS inner fan.
                        const float peakA = (layers > 1) ? .14f : .22f;
                        const float bodyA = (layers > 1) ? .21f : .27f;
                        stereoWedge (t, origin, prev, peak, end.withAlpha (.02f), start.withAlpha (peakA), end.withAlpha (peakA));
                        stereoWedge (t, origin, prevBody, body, end.withAlpha (.04f), start.withAlpha (bodyA), end.withAlpha (bodyA));
                        if (! greenScreen)
                            t.line (prev, peak, edgeW * 1.9f, end.withAlpha (.16f));
                        t.line (prev, peak, edgeW * (fillMode == 1 ? 1.08f : 1.0f), end.withAlpha (.94f));
                        t.line (prevBody, body, juce::jmax (.9f, edgeW * .64f), hiCol.withAlpha (.76f));
                    }
                    else if (fillMode == 2)
                    {
                        // Outline: surgical vector contour with whisper tint and radial energy ticks.
                        stereoWedge (t, origin, prev, peak, end.withAlpha (.005f), start.withAlpha (.045f), end.withAlpha (.045f));
                        if (! greenScreen)
                            t.line (prev, peak, edgeW * 2.1f, end.withAlpha (.18f));
                        t.line (prev, peak, edgeW * 1.15f, end.withAlpha (.96f));
                        t.line (prevBody, body, juce::jmax (.85f, edgeW * .58f), start.withAlpha (.64f));
                        if ((i % 4) == 0 && bin.top > bodyR + .02f)
                            t.line (body, peak, .85f, end.withAlpha (.42f));
                    }
                    else
                    {
                        // Ribbon: suspended energy band between RMS floor and Peak crest.
                        const auto loS = start.withAlpha (.14f), loE = end.withAlpha (.14f);
                        const auto hiS = start.withAlpha (.42f), hiE = end.withAlpha (.42f);
                        lab::appendClippedTri (t.v, lab::makeColorVert (prevBody.x, prevBody.y, loS),
                                               lab::makeColorVert (prev.x, prev.y, hiS),
                                               lab::makeColorVert (peak.x, peak.y, hiE), t.clip);
                        lab::appendClippedTri (t.v, lab::makeColorVert (prevBody.x, prevBody.y, loS),
                                               lab::makeColorVert (peak.x, peak.y, hiE),
                                               lab::makeColorVert (body.x, body.y, loE), t.clip);
                        if (! greenScreen)
                            t.line (prev, peak, edgeW * 2.0f, end.withAlpha (.20f));
                        t.line (prev, peak, edgeW * 1.15f, hiCol.withAlpha (.95f));
                        t.line (prevBody, body, juce::jmax (.95f, edgeW * .66f), start.withAlpha (.78f));
                    }
                }
                prev = peak;
                prevBody = body;
                previous = col;
            }
        }

        // Optional decaying peak-hold outer rim contour.
        if (opt.showPeakArc && opt.peakHoldBins != nullptr && opt.peakHoldBinCount >= 3)
        {
            const int pLast = opt.peakHoldBinCount - 1;
            const auto rimCol = pri.interpolatedWith (ink, 0.35f);
            Pt prevHold = origin;
            bool hasPrev = false;
            for (int i = 0; i <= pLast; ++i)
            {
                const float hr = unit (opt.peakHoldBins[i]);
                const float angle = pi * (float) i / (float) pLast;
                const Pt ray (-std::cos (angle), -std::sin (angle));
                const auto cur = origin + ray * (radius * hr);
                if (hasPrev && hr > .012f)
                {
                    if (! greenScreen)
                        t.line (prevHold, cur, 2.7f, rimCol.withAlpha (.18f));
                    t.line (prevHold, cur, 1.3f, rimCol.withAlpha (.78f));
                }
                prevHold = cur;
                hasPrev = (hr > .012f);
            }
        }

        // Energy-weighted stereo balance pointer (5 distinct studio styles).
        if (sum > .0001f && guides && radius > 22.f)
        {
            const float instAngle = moment / sum;
            const float angle = (opt.smoothedAngle >= 0.f) ? juce::jlimit (0.f, pi, opt.smoothedAngle) : instAngle;
            const float meanR = juce::jlimit (0.18f, 0.88f, radialMoment / sum);
            float spread = opt.smoothedSpread;
            if (spread < 0.f)
            {
                float var = 0.f;
                for (const auto& p : points)
                {
                    const float x = p.x - origin.x, y = juce::jmax (0.f, origin.y - p.y);
                    const float r = unit (std::hypot (x, y) / radius);
                    if (r < .001f) continue;
                    const float d = std::atan2 (y, -x) - instAngle;
                    var += d * d * r * r;
                }
                spread = std::sqrt (var / juce::jmax (.0001f, sum));
            }
            spread = juce::jlimit (0.11f, pi * 0.44f, spread);

            const Pt ray (-std::cos (angle), -std::sin (angle));
            const Pt perp (std::sin (angle), -std::cos (angle)); // perpendicular to ray
            const float sz = juce::jlimit (3.2f, 8.5f, radius * .062f);
            const int ptr = juce::jlimit (0, 4, opt.pointerStyle);

            switch (ptr)
            {
                case 0: // Needle: full tapered studio pointer + origin hub + bright tip pip
                {
                    const Pt tip = origin + ray * (radius * .94f);
                    const Pt bL  = origin + perp * 2.1f;
                    const Pt bR  = origin - perp * 2.1f;
                    const Pt tL  = tip + perp * 0.55f;
                    const Pt tR  = tip - perp * 0.55f;
                    if (! greenScreen)
                        t.line (origin, tip, 3.4f, pri.withAlpha (.22f));
                    lab::appendClippedTri (t.v, lab::makeColorVert (bL.x, bL.y, ink.withAlpha (.86f)),
                                           lab::makeColorVert (bR.x, bR.y, ink.withAlpha (.86f)),
                                           lab::makeColorVert (tR.x, tR.y, ink.withAlpha (.95f)), t.clip);
                    lab::appendClippedTri (t.v, lab::makeColorVert (bL.x, bL.y, ink.withAlpha (.86f)),
                                           lab::makeColorVert (tR.x, tR.y, ink.withAlpha (.95f)),
                                           lab::makeColorVert (tL.x, tL.y, ink.withAlpha (.95f)), t.clip);
                    t.line (origin + ray * (radius * .12f), tip, 1.0f, pri.withAlpha (.82f));
                    t.dot (tip, juce::jmax (1.9f, sz * .34f), pri);
                    t.dot (origin, juce::jmax (3.0f, sz * .62f), ink);
                    t.dot (origin, juce::jmax (1.3f, sz * .28f), PinkXP::content);
                    break;
                }
                case 1: // Arrow: crisp floating perimeter chevron pointing inward + subtle sight line
                {
                    const Pt tip   = origin + ray * (radius * .80f);
                    const Pt notch = origin + ray * (radius * .93f);
                    const Pt wingL = origin + ray * (radius * .99f) + perp * (sz * 1.15f);
                    const Pt wingR = origin + ray * (radius * .99f) - perp * (sz * 1.15f);
                    t.line (origin + ray * (radius * .14f), tip, .9f, ink.withAlpha (.30f));
                    lab::appendClippedTri (t.v, lab::makeColorVert (tip.x, tip.y, ink),
                                           lab::makeColorVert (wingL.x, wingL.y, ink),
                                           lab::makeColorVert (notch.x, notch.y, ink), t.clip);
                    lab::appendClippedTri (t.v, lab::makeColorVert (tip.x, tip.y, ink),
                                           lab::makeColorVert (notch.x, notch.y, ink),
                                           lab::makeColorVert (wingR.x, wingR.y, ink), t.clip);
                    const Pt iTip = origin + ray * (radius * .84f);
                    const Pt iWL  = origin + ray * (radius * .96f) + perp * (sz * .65f);
                    const Pt iWR  = origin + ray * (radius * .96f) - perp * (sz * .65f);
                    lab::appendClippedTri (t.v, lab::makeColorVert (iTip.x, iTip.y, pri),
                                           lab::makeColorVert (iWL.x, iWL.y, pri),
                                           lab::makeColorVert (iWR.x, iWR.y, pri), t.clip);
                    break;
                }
                case 2: // Beacon: polar centroid reticle target sitting at (angle, meanR)
                {
                    const Pt pos = origin + ray * (radius * meanR);
                    const Pt rim = origin + ray * (radius * .98f);
                    t.line (origin, rim, .85f, ink.withAlpha (.26f));
                    if (! greenScreen)
                        lab::appendClippedDisc (t.v, pos.x, pos.y, sz * 1.65f, pri.withAlpha (.20f), t.clip, 18);
                    lab::appendClippedCircleOutline (t.v, pos.x, pos.y, sz * 1.05f, 1.5f, ink.withAlpha (.92f), t.clip, 20);
                    lab::appendClippedCircleOutline (t.v, pos.x, pos.y, sz * 0.62f, 1.1f, pri.withAlpha (.92f), t.clip, 16);
                    for (float s : { -1.f, 1.f })
                    {
                        t.line (pos + ray * (s * sz * 1.15f),  pos + ray * (s * sz * 1.75f),  1.3f, ink);
                        t.line (pos + perp * (s * sz * 1.15f), pos + perp * (s * sz * 1.75f), 1.3f, ink);
                    }
                    t.dot (pos, juce::jmax (1.8f, sz * .30f), sec);
                    t.dot (rim, 2.0f, ink.withAlpha (.75f));
                    break;
                }
                case 3: // Bracket: curved perimeter spread bracket + center diamond pip
                {
                    const float a0 = juce::jlimit (0.03f, pi - 0.03f, angle - spread);
                    const float a1 = juce::jlimit (0.03f, pi - 0.03f, angle + spread);
                    // Convert stereo angle (0=left, pi/2=top, pi=right) to screen ring angle (-pi=left, -pi/2=top, 0=right)
                    const float sa0 = -pi + a0;
                    const float sa1 = -pi + a1;
                    if (sa1 > sa0 + 0.02f)
                    {
                        if (! greenScreen)
                            lab::appendClippedRingArc (t.v, origin.x, origin.y, radius * .935f, radius * 1.015f,
                                                       sa0, sa1, 20, pri.withAlpha (.18f), pri.withAlpha (.26f), t.clip);
                        lab::appendClippedRingArc (t.v, origin.x, origin.y, radius * .960f, radius * .995f,
                                                   sa0, sa1, 20, ink.withAlpha (.88f), pri.withAlpha (.92f), t.clip);
                        for (float endA : { a0, a1 })
                        {
                            const Pt er (-std::cos (endA), -std::sin (endA));
                            t.line (origin + er * (radius * .88f), origin + er * (radius * 1.02f), 1.8f, ink);
                        }
                    }
                    t.line (origin, origin + ray * (radius * .94f), .9f, ink.withAlpha (.34f));
                    const Pt midP = origin + ray * (radius * .975f);
                    const float d = juce::jmax (2.8f, sz * .55f);
                    lab::appendClippedTri (t.v, lab::makeColorVert ((midP + ray * d).x, (midP + ray * d).y, pri),
                                           lab::makeColorVert ((midP + perp * d).x, (midP + perp * d).y, pri),
                                           lab::makeColorVert ((midP - ray * d).x, (midP - ray * d).y, pri), t.clip);
                    lab::appendClippedTri (t.v, lab::makeColorVert ((midP + ray * d).x, (midP + ray * d).y, pri),
                                           lab::makeColorVert ((midP - ray * d).x, (midP - ray * d).y, pri),
                                           lab::makeColorVert ((midP - perp * d).x, (midP - perp * d).y, pri), t.clip);
                    break;
                }
                default: // 4 = Minimal: surgical perimeter notch tick + micro pip
                {
                    t.line (origin + ray * (radius * .78f), origin + ray * (radius * .90f), .85f, ink.withAlpha (.24f));
                    t.line (origin + ray * (radius * .90f), origin + ray * (radius * 1.03f), 2.1f, ink);
                    t.dot (origin + ray * (radius * .965f), 2.3f, pri);
                    break;
                }
            }
        }
    }

    // Soft, overlapping angular bins retain narrow sources (especially mono).
    // Low/mid/high keep independent ink and radii; an isolated transient can
    // light the outer rim without moving the centre of energy across the fan.
    template <class Points>
    inline void field (std::vector<float>& v, Box box, Pt origin, float radius, const Points& points, float dotSize)
    {
        RadarFanOptions opt;
        opt.edgeWidth = juce::jlimit (.9f, 2.7f, dotSize * .75f);
        radarFan (v, box, origin, radius, points, opt);
    }

    template <class Samples>
    inline void phase (std::vector<float>& v, Box box, float gain, const Samples& l,
                       const Samples& r, Ink ink, float corr, float stroke, bool guides)
    {
        if (box.isEmpty()) return;
        Trace t{v,box};
        const float radius=juce::jmin(box.getWidth(),box.getHeight())*.46f;
        const Pt c=box.getCentre();
        const int n=(int)juce::jmin(l.size(),r.size());
        auto sample=[&](int j)
        {
            if (!std::isfinite(l[j]) || !std::isfinite(r[j])) return Pt();
            auto s=Pt(l[j]-r[j],-l[j]-r[j])*(.70710678f*gain);
            return s/juce::jmax(1.f,s.getDistanceFromOrigin());
        };

        // The positive square root of the second-moment matrix maps a unit
        // circle to the RMS ellipse. No unstable principal-angle branch when
        // the two axes have equal power. Mono remains a straight stroke.
        float xx=0,xy=0,yy=0;
        for (int j=0;j<n;++j)
        {
            const auto p=sample(j);
            xx+=p.x*p.x; xy+=p.x*p.y; yy+=p.y*p.y;
        }
        if (n>1 && xx+yy>1.e-8f)
        {
            const float det=std::sqrt(juce::jmax(0.f,xx*yy-xy*xy));
            const float scale=radius*juce::jmin(1.88f/std::sqrt(float(n)),.93f/std::sqrt(xx+yy))
                             /std::sqrt(xx+yy+2*det);
            auto point=[&](float angle)
            {
                const float x=std::cos(angle), y=std::sin(angle);
                return c+Pt((xx+det)*x+xy*y,xy*x+(yy+det)*y)*scale;
            };
            const int segments=juce::jlimit(24,90,int(radius));
            Pt prev=point(0);
            for (int i=1;i<=segments;++i)
            {
                const auto next=point(2*pi*i/segments);
                stereoWedge(t,c,prev,next,ink.withAlpha(.03f),ink.withAlpha(.23f),ink.withAlpha(.23f));
                stereoEdge(t,prev,next,ink,stroke*.72f);
                prev=next;
            }
            // Most recent contiguous samples avoid aliasing across long buffers.
            const int begin=juce::jmax(0,n-juce::jlimit(160,540,int(radius*4.5f)));
            prev=c+sample(begin)*radius;
            for (int j=begin+1; j<n; ++j)
            {
                const auto next=c+sample(j)*radius;
                t.line(prev,next,juce::jmax(.74f,stroke*.61f),ink.withAlpha(.18f+.57f*(j-begin)/(n-begin)));
                prev=next;
            }
        }
        if (guides && !PinkXP::shouldHideModuleGuides() && radius>14)
        {
            const float reading=unit(.5f+.5f*corr);
            const int ticks=radius<48?8:16;
            for (int i=0;i<=ticks;++i)
            {
                const float a=pi*(float(i)/ticks-.5f);
                const Pt ray{std::sin(a),-std::cos(a)};
                t.line(c+ray*radius*(i%4?.92f:.86f),c+ray*radius, i%4?1.f:1.8f,
                       ink.withAlpha(unit(.25f+.73f*unit(1+reading*ticks-i))));
            }
            const float a=pi*(reading-.5f);
            const Pt mark=c+Pt(std::sin(a),-std::cos(a))*radius*.96f;
            t.joint(mark,juce::jlimit(2.f,5.f,radius*.066f),ink,1);
        }
    }

    // Keep each source band's individual noise gate and strength. Split at
    // every zero crossing so no inverted triangle bridges to the other side.
    inline void map (std::vector<float>& v, Box b, float base,
                     const std::vector<Pt>& pts,const std::vector<Ink>& colours)
    {
        if (pts.size()<2 || pts.size()!=colours.size() || b.isEmpty()) return;
        Trace t{v,b};
        const float weight=juce::jlimit(1.0f,2.2f,b.getHeight()*.009f);
        auto stripSide=[&](Pt a,Pt z,Ink left,Ink right)
        {
            const Pt p(a.x,base), q(z.x,base);
            const auto l=left.withMultipliedAlpha(.58f), r=right.withMultipliedAlpha(.58f);
            const auto low=left.withMultipliedAlpha(.075f), high=right.withMultipliedAlpha(.075f);
            stereoWedge(t,p,a,z,low,l,r);
            stereoWedge(t,p,z,q,low,r,high);
            if (t.skin==0 || t.skin==8 || t.skin==13 || t.skin==14)
            {
                const int pitch=t.skin==8 ? 4 : (t.skin==13?7:6);
                if (int((a.x-b.getX())/pitch)!=int((z.x-b.getX())/pitch))
                    t.line(p,a,t.skin==13?2.8f:1.25f,l);
            }
            if (t.skin==11 || t.skin==6 || t.skin==4 || t.skin==9)
                t.line(p+(a-p)*.62f,q+(z-q)*.62f,1.f,l);
        };
        for (size_t i=1; i<pts.size(); ++i)
        {
            const auto a=pts[i-1], z=pts[i];
            const auto l=colours[i-1], r=colours[i];
            if (l.isTransparent() && r.isTransparent()) continue;
            if ((a.y-base)*(z.y-base)<0)
            {
                const Pt zero(a.x+(z.x-a.x)*(base-a.y)/(z.y-a.y),base);
                stripSide(a,zero,l,l);
                stripSide(zero,z,r,r);
            }
            else stripSide(a,z,l,r);
            stereoEdge(t,a,z,l.interpolatedWith(r,.5f),weight);
        }
    }
}
