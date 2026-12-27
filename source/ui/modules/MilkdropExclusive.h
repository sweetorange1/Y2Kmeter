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
            if (size < 1 || !l || !r) return;
            float mean = 0;
            for (int i = 0; i < count; ++i)
            {
                float peak = 0;
                for (int j = size * i / count; j < size * (i + 1) / count; ++j)
                    peak = juce::jmax (peak, std::abs (l[j * stride]), std::abs (r[j * stride]));
                auto& v = crest[(size_t) i];
                v = juce::jmax (v - 2.7f * dt, juce::jmin (1.f, std::sqrt (peak)));
                mean += v;
            }
            drive = mean / (float) count;
            phase = std::fmod (phase + dt * drive * 2.5f, juce::MathConstants<float>::twoPi);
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
                const float d = .96f - .13f*ring + .26f*v;
                const auto polar = [] (float angle, float radius) { return P (std::sin(angle)*radius,-std::cos(angle)*radius); };
                switch (id)
                {
                    case 0: // stepped game-console star
                    {
                        auto z = polar (th, d*(.86f+.17f*std::cos(5*th)));
                        return {std::round(z.x*13)/13.f,std::round(z.y*13)/13.f};
                    }
                    case 1: // nested cascading window frames
                    {
                        const float scale = .79f * d / juce::jmax (std::abs(s),std::abs(c));
                        return {s*scale-.16f*ring, -c*scale+.16f*ring};
                    }
                    case 2: return {1.22f*s*d, (.58f*std::sin(2*th+p)+.17f*c)*d}; // glass ribbon
                    case 3: return polar (th+.10f*p, 1.25f*d/(std::abs(s)+std::abs(c))); // faceted silver
                    case 4: return polar (th, d*(.92f+.13f*std::sin(3*th+p)+.08f*std::sin(5*th-p)));
                    case 5: return {u*1.32f, (.76f-.18f*ring)*std::sin(3.14159f*u+p) - .4f*v + .18f*ring};
                    case 6: return {1.1f*s*d+.16f*std::cos(p), -.84f*c*d+.14f*std::sin(p)};
                    case 7: return {1.22f*std::sin(3*th+p)*d, .93f*std::sin(2*th)*d};
                    case 8: return {1.32f*u, .21f*ring+.08f*std::sin(12*th+p) - v*(.58f+.31f*std::sin(4*th))};
                    case 9: return polar (th*3+p, (.15f+.76f*t)*d); // MD groove
                    case 10:return {1.25f*s*d, -.39f*c*d+.25f*ring-.2f}; // VCD stack
                    case 11:return {1.38f*u, .42f+.15f*ring+.17f*std::sin(2*th+p)-.55f*v};
                    case 12:return {s*s*s*d, (-13.f*c+5.f*std::cos(2*th)+2.f*std::cos(3*th)+std::cos(4*th))/16.f*d-.13f};
                    case 13:return {1.32f*u, (ring==0?-1.f:1.f)*(.22f + .81f*v + .11f*std::sin(11*th))};
                    case 14:return {1.2f*u, .19f*ring+.70f-std::floor((.63f+.63f*u+.67f*v)*6.f)/6.f};
                    case 15:return {.67f*s*d+.62f*std::sin(p+ring*tau/3.f),-.67f*c*d+.49f*std::cos(p+ring*tau/3.f)};
                    case 16:return {1.39f*s*d, -.88f*c*d}; // DV iris
                    default: return polar ((t-.5f)*4.7f, d); // tachometer
                }
            };
            const int rings = id==1 || id==5 || id==8 || id==10 || id==11 || id==14 || id==15 ? 3 : 2;
            for (int ring = rings-1; ring>=0; --ring)
            {
                juce::Path shape, rays, dots;
                const auto col = ring==0 ? lit : rim;
                for (int i=0; i<=count; ++i)
                {
                    const float t=(float)i/count;
                    const float v = crest[(size_t)((i+ring*11)%count)];
                    const auto pos = xy(t,v,ring)*span;
                    if (i==0) shape.startNewSubPath(pos);
                    else shape.lineTo(pos);
                    if (i<count)
                    {
                        if ((ring==0 && (i%3==0 || id==17)) || id==13) {
                            if (id==13) rays.startNewSubPath(pos.x, (ring==0 ? -.1f : .1f)*span);
                            else rays.startNewSubPath(xy(t,-.27f,ring)*span);
                            rays.lineTo(pos);
                        }
                        if (knobs.usedots || i%8==0)
                        {
                            const float r = stroke*(knobs.usedots ? 1.f : 1.45f);
                            if (id==0 || id==1 || id==8 || id==14 || id==16) dots.addRectangle(pos.x-r,pos.y-r,2*r,2*r);
                            else dots.addEllipse(pos.x-r,pos.y-r,2*r,2*r);
                        }
                    }
                }
                g.setColour (rim.withAlpha(a*.49f));
                g.strokePath (rays,juce::PathStrokeType(stroke*.85f));
                if (!knobs.usedots) {
                    g.setColour ((knobs.additive ? col : juce::Colours::black).withAlpha(.4f*a));
                    g.strokePath(shape,juce::PathStrokeType(stroke*2.5f,juce::PathStrokeType::curved));
                    g.setColour(col.withAlpha(a*(ring==0 ? .96f : .62f)));
                    g.strokePath(shape,juce::PathStrokeType(stroke,juce::PathStrokeType::curved));
                }
                g.setColour((ring==0 ? rim : lit).withAlpha(a*.94f));
                g.fillPath(dots);
            }
            if (id==11)
            {
                const int px = juce::jlimit(1,12,(int)(unit/68.f));
                y2k::millennium::drawDolphin (g, {-14*px, -13*px-(int)(.31f*drive*span),28*px,16*px},
                                               lit.withAlpha(a),rim.withAlpha(a));
            }
            if (id==16)
            {
                g.setColour(rim.withAlpha(a));
                for (int x : {-1,1}) for (int y : {-1,1}) {
                    const float edge = (.44f+.19f*drive)*span;
                    g.drawLine(edge*x,edge*y,edge*x*.59f,edge*y,stroke);
                    g.drawLine(edge*x,edge*y,edge*x,edge*y*.59f,stroke);
                }
            }
            if (id==17)
            {
                const float angle = -2.35f + 4.7f*drive;
                g.setColour(rim.withAlpha(a));
                g.drawLine(0,0,std::sin(angle)*span,-std::cos(angle)*span,stroke*2.f);
                g.fillEllipse(-stroke*3,-stroke*3,stroke*6,stroke*6);
            }
        }
    };
}
