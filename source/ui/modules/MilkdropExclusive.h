#pragma once

#include "source/ui/ThemeExclusive.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/MillenniumDolphin.h"
#include "source/ui/modules/MilkdropWaveState.h"

// The projectM preset keeps its native wave and its editable parameters.
// Shape 16 is local to this panel and never enters projectM's 0..15 enum.
namespace y2k::exclusive
{
    inline MilkdropWaveState waveKnobs (const juce::ValueTree& wt)
    {
        MilkdropWaveState w;
        w.enabled  = (bool) wt.getProperty("enabled", false);
        w.mode     = juce::jlimit(0, 15, (int) wt.getProperty("mode", 6));
        w.x        = (float) (double) wt.getProperty("x", 0.5);
        w.y        = (float) (double) wt.getProperty("y", 0.5);
        w.r        = (float) (double) wt.getProperty("r", 1.0);
        w.g        = (float) (double) wt.getProperty("g", 1.0);
        w.b        = (float) (double) wt.getProperty("b", 1.0);
        w.a        = (float) (double) wt.getProperty("a", 1.0);
        w.mystery  = (float) (double) wt.getProperty("mystery", 0.0);
        w.usedots  = (bool) wt.getProperty("usedots", false);
        w.thick    = (bool) wt.getProperty("thick", false);
        w.additive = (bool) wt.getProperty("additive", false);
        w.brighten = (bool) wt.getProperty("brighten", false);
        return w;
    }

    struct StageWave
    {
        static constexpr int count = 96;
        std::array<float, count> crest {};
        float phase = 0, drive = 0;

        void read (const float* l, const float* r, int size, int stride, float dt)
        {

            if (size < 1 || stride < 1 || !l || !r) return;
            dt = juce::jlimit (0.f, .12f, dt);
            std::array<float,count> input {};
            for (int i = 0; i < count; ++i)
            {
                float peak = 0;
                const int begin = size*i/count;
                const int end = juce::jmax (begin+1, size*(i+1)/count);
                for (int j = begin; j < end; ++j)
                    peak = juce::jmax (peak, std::abs (l[j * stride]), std::abs (r[j * stride]));
                input[(size_t)i] = juce::jmin (1.f, std::sqrt (peak));
            }

            // Smooth adjacent samples before applying independent envelopes. Changing the
            // playback or export FPS must not change the speed of the moving highlights.
            const float rise = 1.f - std::exp (-dt/.033f), fall = 1.f - std::exp (-dt/.134f);
            float mean = 0;
            for (int i=0; i<count; ++i)
            {
                const float x = .60f*input[(size_t)i] + .20f*(input[(size_t)juce::jmax(0,i-1)] +
                                                              input[(size_t)juce::jmin(count-1,i+1)]);
                auto& v = crest[(size_t)i];
                v += (x-v)*(v<x ? rise : fall);
                if (v < .0001f) v = 0;
                mean += v;
            }
            drive += (mean/count - drive) * (1.f - std::exp (-dt/.070f));
            if (drive < .0001f) drive = 0;
            phase = std::fmod (phase + dt * drive * 2.48f, juce::MathConstants<float>::twoPi);
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour ink,
                    juce::Colour accent, const MilkdropWaveState& knobs) const
        {
            using P = juce::Point<float>;
            constexpr float tau = juce::MathConstants<float>::twoPi;
            const int id = index();
            const float w = (float) area.getWidth(), h = (float) area.getHeight();
            const float unit = juce::jmin (w, h);
            if (unit < 8 || knobs.a <= 0.f) return;
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion (area);
            g.addTransform (juce::AffineTransform::translation (area.getX() + w * knobs.x, area.getY() + h * (1.f-knobs.y)));
            const float a = juce::jlimit (0.f, 1.f, knobs.a);
            const float span = .315f * unit * (1.f + .15f * knobs.mystery);
            const float stroke = juce::jlimit (1.4f, 4.f, unit / 128.f) * (knobs.thick ? 1.7f : 1.f);
            const auto tint = [&] (juce::Colour c)
            {
                const auto hot = PinkXP::Craft::readableAccentOn (c, juce::Colours::black, 7.f);
                const auto mapped = juce::Colour::fromFloatRGBA (hot.getFloatRed() * knobs.r, hot.getFloatGreen() * knobs.g,
                                                                  hot.getFloatBlue() * knobs.b, 1.f);
                return knobs.brighten ? mapped.brighter (.6f) : mapped;
            };
            const auto lit = tint (ink);
            const auto rim = tint (accent).interpolatedWith (juce::Colours::white, .38f);
            const auto xy = [&] (float t, float v, int ring) -> P
            {
                const float th = t*tau, u = 2.f*t-1.f;
                const float s = std::sin(th), c = std::cos(th), p = phase + .15f*(float)ring;
                const float d = .96f - .15f*ring + .15f*drive + .24f*(v-drive);
                const auto polar = [] (float angle, float radius) { return P (std::sin(angle)*radius,-std::cos(angle)*radius); };
                switch (id)
                {
                    case 0: // stepped game-console star
                    {
                        auto z = polar (th, (.96f-.15f*ring+.16f*drive)*(.86f+.19f*std::cos(5*th)));
                        return {std::round(z.x*13)/13.f,std::round(z.y*13)/13.f};
                    }
                    case 1: // nested cascading window frames
                    {
                        const float scale = .79f * (.96f-.11f*ring+.14f*drive) / juce::jmax (std::abs(s),std::abs(c));
                        return {s*scale-.16f*ring, -c*scale+.16f*ring};
                    }
                    case 2: return {1.22f*s*d, (.58f*std::sin(2*th+p)+.17f*c)*d}; // glass ribbon
                    case 3: return polar (th+.29f*std::sin(p), 1.19f*d/(std::abs(s)+std::abs(c))); // faceted silver
                    case 4: return polar (th, d*(.92f+.13f*std::sin(3*th+p)+.08f*std::sin(5*th-p)));
                    case 5: return {u*1.32f, (.76f-.18f*ring)*std::sin(3.14159f*u+p) - .4f*v + .18f*ring};
                    case 6: return {1.1f*s*d+.16f*std::cos(p), -.84f*c*d+.14f*std::sin(p)};
                    case 7: return {1.22f*std::sin(3*th+p)*d, .93f*std::sin(2*th)*d};
                    case 8: return {1.32f*u, .28f*ring+.125f*std::sin(4*th+p) - v*(.65f+.37f*std::sin(2*th))};
                    case 9: return polar (th*3+p, (.15f+.76f*t)*d); // MD groove
                    case 10:return {1.25f*s*d, -.39f*c*d+.33f*ring-.32f}; // VCD stack
                    case 11:return {1.38f*u, .48f+.20f*ring+.15f*std::sin(2*th-p)-.46f*v};
                    case 12:return {s*s*s*d, (-13.f*c+5.f*std::cos(2*th)+2.f*std::cos(3*th)+std::cos(4*th))/16.f*d-.13f};
                    case 13:return {1.32f*u, (ring==0?-1.f:1.f)*(.21f + .78f*v + .067f*std::sin(6*th+p))};
                    case 14:return {1.2f*u, .24f*ring+.62f-std::round((.56f+.56f*u+.45f*v)*6.f)/6.f};
                    case 15:return {.67f*s*d+.62f*std::sin(p+ring*tau/3.f),-.67f*c*d+.49f*std::cos(p+ring*tau/3.f)};
                    case 16:return {1.32f*s*d, -.88f*c*d}; // DV iris
                    default: return polar ((t-.5f)*4.7f, d); // tachometer
                }
            };
            const int rings = id==1 || id==5 || id==8 || id==10 || id==11 || id==14 || id==15 ? 3 : 2;
            const bool pixel = id==0 || id==1 || id==8 || id==14 || id==16;
            const auto point = [&](float t, int ring=0)
            {
                const float at = t*count+ring*11;
                const int left = (int)at%count;
                const float v = juce::jmap(at-std::floor(at),crest[(size_t)left],crest[(size_t)((left+1)%count)]);
                return xy(t,v,ring)*span;
            };
            for (int ring = rings-1; ring>=0; --ring)
            {
                juce::Path shape, rays, dots;
                const auto col = ring==0 ? lit : rim;
                P last;
                for (int i=0; i<=count; ++i)
                {
                    const float t=(float)i/count;
                    const auto pos = point(t, ring);
                    if (i==0) shape.startNewSubPath(pos);
                    else {
                        if (id==0 || id==14) shape.lineTo(pos.x,last.y);
                        shape.lineTo(pos);
                    }
                    last = pos;
                    if (i<count)
                    {
                        if (id==13 && i%3==0) {
                            rays.startNewSubPath(pos.x, (ring==0 ? -.10f : .10f)*span);
                            rays.lineTo(pos);
                        } else if (ring==0 && ((id==17 && i%4==0) ||
                                              ((id==3 || id==5 || id==7 || id==9) && i%8==0))) {
                            rays.startNewSubPath(point(t,1));
                            rays.lineTo(pos);
                        }
                        if (knobs.usedots || (i%16==0 && ring==0 && (id==0 || id==5 || id==7 || id==10 || id==17)))
                        {
                            const float r = stroke*(knobs.usedots ? 1.f : 1.25f);
                            if (pixel) dots.addRectangle(pos.x-r,pos.y-r,2*r,2*r);
                            else dots.addEllipse(pos.x-r,pos.y-r,2*r,2*r);
                        }
                    }
                }
                g.setColour (rim.withAlpha(a*.49f));
                g.strokePath (rays,juce::PathStrokeType(stroke*.85f));
                if (!knobs.usedots) {
                    g.setColour ((knobs.additive ? col : juce::Colours::black).withAlpha(.4f*a));
                    g.strokePath(shape,juce::PathStrokeType(stroke*2.5f,juce::PathStrokeType::curved));
                    g.setColour(col.withAlpha(a*(ring==0 ? .98f : .77f-.14f*ring)));
                    g.strokePath(shape,juce::PathStrokeType(stroke,juce::PathStrokeType::curved));
                }
                g.setColour((ring==0 ? rim : lit).withAlpha(a*.94f));
                g.fillPath(dots);
            }

            // Small secondary gestures stay anchored to the curve. No loudest-sample
            // picking, random positions or frame-count based sprites.
            const float turn = phase / tau, sweep = .5f-.5f*std::cos(phase);
            auto line = [&](P p,P q,juce::Colour c,float width=1.f){
                g.setColour(c.withAlpha(a));
                g.drawLine({p,q},stroke*width);
            };
            auto box = [&](P p,float width,float height,juce::Colour c) {
                g.setColour(c.withAlpha(a));
                g.fillRect(juce::Rectangle<float>(p.x,p.y,width,height));
            };
            auto shine = [&](P p,float radius) {
                const float r = stroke*radius;
                g.setColour(lit.withAlpha(.28f*a));
                g.fillEllipse(p.x-1.8f*r,p.y-1.8f*r,3.6f*r,3.6f*r);
                g.setColour(rim.withAlpha(a));
                if (pixel) g.fillRect(juce::Rectangle<float>(p.x-r,p.y-r,2*r,2*r));
                else g.fillEllipse(p.x-r,p.y-r,2*r,2*r);
            };
            auto glint = [&](P centre,float distance) {
                const P dx (distance,0), dy (0,1.3f*distance);
                line(centre-dx,centre+dx,rim);
                line(centre-dy,centre+dy,rim);
                shine(centre,1.55f);
            };
            switch (id)
            {
                case 0: // Travelling pixel token on the star
                    shine(point(turn),2.6f);
                    for(int j=0;j<5;j++) {
                        const float u = j*.2f;
                        line(point(u)*.75f,point(u)*(.76f+.16f*crest[(size_t)(j*18)]),rim);
                    }
                    break;
                case 1: // Cascading window captions with moving copy indicator
                    for (int j=2;j>=0;--j)
                    {
                        const P left=point(.875f,j),right=point(.125f,j);
                        const float width=right.x-left.x;
                        line(left+P(0,.16f*span),right+P(0,.16f*span),j==0?lit:rim);
                        box(left+P(.044f,.047f)*span,width*(.12f+.38f*sweep),.068f*span,lit);
                        box(right+P(-.11f,.045f)*span,.07f*span,.07f*span,rim);
                    }
                    break;
                case 2:
                    shine(point(turn),3.1f);shine(point(std::fmod(turn+.5f,1.f),1),1.8f);
                    break;
                case 3:
                    for(int i=0;i<4;++i) line(point(.25f*i),point(.25f*i)*.30f,rim,.80f);
                    glint(point(turn),.105f*span);
                    break;
                case 4:
                    for(int i=0;i<3;i++){
                        const auto p=point(std::fmod(turn+i/3.f,1.f))*1.18f;
                        shine(p,1.6f+1.9f*crest[(size_t)i*25]);
                    }
                    break;
                case 5:
                    for(int i=0;i<3;i++)shine(point(sweep,i),2.f-.35f*i);
                    break;
                case 6:
                    for(int i=0;i<11;++i)line(point(.76f+.01f*i)*.92f,point(.77f+.01f*i)*.92f,rim,1.9f);
                    glint(point(.845f),.12f*span);
                    break;
                case 7:
                    for(int i=0;i<6;++i)shine(point(std::fmod(1.f+turn-.011f*i,1.f)),2.5f-.34f*i);
                    break;
                case 8:
                {
                    const float x=point(sweep).x;
                    line({x,-.93f*span},{x,.97f*span},lit,.65f);
                    for(int j=0;j<3;++j) shine(point(sweep,j),1.6f);
                    break;
                }
                case 9:
                {
                    const auto spot=point(sweep);
                    line({1.32f*span,-1.00f*span},spot,rim,1.35f);
                    glint(spot,.10f*span);
                    break;
                }
                case 10:
                    for(int j=0;j<3;++j){
                        const auto spot=point(turn,j);
                        P hub(0,(.33f*j-.32f)*span);
                        line(hub+(spot-hub)*.25f,spot,rim,1.45f);
                        shine(spot,1.65f);
                    }
                    break;
                case 11:
                {
                    const int px = juce::jlimit(1,12,(int)(unit/68.f));
                    const auto sea=point(.50f+.12f*std::sin(phase));
                    const int x=juce::roundToInt(sea.x);
                    const int y=juce::roundToInt(juce::jmax(-unit*.48f+14*px,sea.y-(.18f+.52f*drive+.23f*sweep)*span));
                    y2k::millennium::drawDolphin(g,{x-14*px,y-14*px,28*px,16*px},lit.withAlpha(a),rim.withAlpha(a));
                    for(int sign:{-1,1}) shine(sea+P(.41f*sign,-.19f-.13f*sweep)*span,1.1f+drive);
                    break;
                }
                case 12:
                    glint(point(.15f),(.075f+.06f*drive)*span);
                    shine(point(turn,1),1.6f);
                    glint(point(.66f),.068f*span);
                    break;
                case 13:
                    for(int j=0;j<18;++j)box({(j-8.5f)*.15f*span,-stroke*.5f},stroke*2,stroke,j<drive*18?rim:lit);
                    break;
                case 14:
                    g.setColour(rim.withAlpha(a));g.drawRect(.48f*span,.49f*span,.57f*span,.26f*span,stroke);
                    box(P(1.05f,.55f)*span,.04f*span,.14f*span,rim);
                    box(P(.53f,.54f)*span,.47f*span*drive,.16f*span,lit);
                    break;
                case 15:
                    for(int j=0;j<3;++j)
                        for(int i=0;i<7;++i)line(point(.81f+.01f*i,j),point(.82f+.01f*i,j),rim,2.15f);
                    break;
                case 16:
                    for(int x : {-1,1}) for(int y : {-1,1}) {
                        const float edge = (.40f+.16f*drive)*span;
                        line({edge*x,edge*y},{edge*x*.59f,edge*y},rim);
                        line({edge*x,edge*y},{edge*x,edge*y*.59f},rim);
                    }
                    shine(point(.5f+.14f*std::sin(phase),1),1.55f);
                    break;
                case 17:
                {
                    const float angle = -2.35f + 4.7f*drive;
                    const auto needle = P(std::sin(angle),-std::cos(angle))*span;
                    line(needle*(-.18f), needle,rim,1.8f);shine({},3.f);
                    break;
                }
            }
        }
    };
}
