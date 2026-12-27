#pragma once
#include <cstring>
#include <array>
#include <type_traits>

#include "source/ui/GlDirectModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/ThemeExclusive.h"

// CPU (including screenshots and floating windows) and GL record the same
// primitives. All coordinates below are in the real Hz/dB canvas. Artwork is
// painted before the secondary trace, peak markers and pointer readout.
namespace y2k::exclusive::fft
{
    using Colour = juce::Colour;
    using Rect = juce::Rectangle<int>;
    using Point = juce::Point<float>;

    template<class Surface>
    struct Plot
    {
        Surface& surface;
        Rect bounds;
        static constexpr bool cpu = std::is_same_v<Surface, juce::Graphics>;

        void block (Rect r, Colour c) const
        {
            r = r.getIntersection (bounds);
            if (r.isEmpty()) return;
            if constexpr (cpu)
            {
                surface.setColour (c);
                surface.fillRect (r);
            }
            else GlDirectModuleBase::appendQuad (surface, r.toFloat(), c);
        }
        void dot (float x, float y, float radius, Colour c) const
        {
            radius = juce::jmin (radius, x - bounds.getX(), bounds.getRight() - x);
            radius = juce::jmin (radius, y - bounds.getY(), bounds.getBottom() - y);
            if (radius < .45f) return;
            if constexpr (cpu)
            {
                surface.setColour (c);
                surface.fillEllipse (x - radius, y - radius, 2 * radius, 2 * radius);
            }
            else GlDirectModuleBase::appendDisc (surface, x, y, radius, c, radius > 5.f ? 22 : 10);
        }
        void line (Point a, Point b, float d, Colour c) const
        {
            if (a == b) return;
            if constexpr (cpu)
            {
                surface.setColour (c);
                surface.drawLine ({a, b}, d);
            }
            else GlDirectModuleBase::appendLineSegment (surface, a.x, a.y, b.x, b.y, d * .5f, c);
        }
        void quad (Point a, Point b, Point c, Point d, Colour colour) const
        {
            if constexpr (cpu)
            {
                juce::Path path;
                path.addQuadrilateral (a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y);
                surface.setColour (colour);
                surface.fillPath (path);
            }
            else for (auto p : { a,b,c,a,c,d }) y2k::lab::pushVertex (surface, p.x, p.y, colour);
        }
    };

    // Small pixel emblems use a few solid runs per row, rather than hundreds
    // of vertices on a high-DPI output. They are placed in free headroom.
    template<class Surface, size_t H>
    void pixelMark (Plot<Surface> plot, int cx, int cy, int unit, const char* const (&art)[H],
                    Colour ink, Colour glint, Colour edge)
    {
        for (int j = 0; j < (int) H; ++j)
        {
            const auto* row = art[j];
            const int w = (int) std::strlen (row);
            for (int i = 0; i < w;)
            {
                const int x = i;
                const auto ch = row[i++];
                while (i < w && ch == row[i]) ++i;
                if (ch == '.') continue;
                plot.block ({cx - w * unit / 2 + x * unit, cy - ((int) H * unit) / 2 + j * unit,
                             (i - x) * unit, unit}, ch == '#' ? ink : ch == '+' ? glint : edge);
            }
        }
    }

    template<class Surface, class ColourAt, class Level>
    void instruments (Surface& surface, Rect r, int n, Colour body, Colour cap, bool bare,
                      const std::vector<float>& bands, const std::vector<float>* peaks,
                      const ColourAt& colourAt, const Level& norm)
    {
        const int theme = y2k::exclusive::index();
        const Plot<Surface> plot {surface, r};
        const int w = r.getWidth(), h = r.getHeight(), y0 = r.getY(), b = r.getBottom();
        const auto bg = PinkXP::content;
        const auto ink = PinkXP::readableInkOn (bg);
        const auto shine = juce::Colours::white;
        const int count = juce::jmin (w, n);
        if (count < 1) return;
        // Preserve every requested band. Collapse only where two adjacent
        // columns would map to one physical pixel and keep their maximum.
        std::array<int, 128> top {}, held {};
        std::array<float, 128> levels {};
        int strongest = 0;
        const auto xAt = [=] (int i) {return r.getX() + i * w / count;};
        for (int i = 0; i < count; ++i)
        {
            float peak = 0;
            for (int j = i * n / count; j < (i + 1) * n / count; ++j)
            {
                levels[i] = juce::jmax (levels[i], norm (bands[(size_t) j]));
                if (peaks != nullptr) peak = juce::jmax (peak, norm ((*peaks)[(size_t) j]));
            }
            top[i] = b - juce::roundToInt (levels[i] * h);
            held[i] = b - juce::roundToInt (peak * h);
            if (levels[i] > levels[strongest]) strongest = i;
        }
        const auto centre = [&] (int i) {return (xAt (i) + xAt (i + 1)) * .5f;};
        const auto hot = levels[strongest];
        const bool guide = ! bare && ! PinkXP::shouldHideModuleGuides();
        const int u = juce::jlimit (1, 6, juce::jmin (w / 115, h / 44));
        if (guide && w >= 115 && h >= 53 && hot > .002f)
        {
            const int px = juce::jlimit (12 * u, w - 12 * u, (int) centre (strongest) - r.getX()) + r.getX();
            const int y = y0 + 8 * u + juce::roundToInt ((1 - hot) * .21f * h);
            const int x = r.getCentreX();
            switch (theme)
            {
                case 0: // stage clear
                {
                    static constexpr const char* art[] {
                        ".....#.....","....###....","....#+#....","...##+##...","...#+++#...",
                        "..#######..",".##++#++##.","###++#++###","#..#####..#","....+++....",".....+....." };
                    pixelMark (plot, px, y, u, art, body, cap, ink);
                    for (int sign : {-1,1})
                    {
                        plot.block ({px + sign * 8 * u - u, y, 3 * u, u}, cap);
                        plot.block ({px + sign * 8 * u, y - u, u, 3 * u}, cap);
                    }
                    break;
                }
                case 1: // folded file travelling above the active copy slot
                {
                    static constexpr const char* art[] {
                        "#######...", "#:::::##..", "#:::::#:#.", "#:::::####", "#::::::::#",
                        "#:++++++:#", "#::::::::#", "#:++++++:#", "#::::::::#", "##########" };
                    pixelMark (plot, px, y, u, art, ink, body, bg);
                    for (int j = 0; j < 3; ++j)
                        plot.block ({px - (8+j) * u, y + (2*j-2)*u, (2+j)*u, u}, body);
                    break;
                }
                case 9: // MD platter, spectral energy drives the radial reflection
                {
                    const float rad = u * 6.f;
                    plot.dot ((float)x, (float)y, rad, body);
                    plot.dot ((float)x, (float)y, rad * .91f, bg);
                    plot.dot ((float)x, (float)y, rad * .81f, cap);
                    plot.dot ((float)x, (float)y, rad * .75f, bg.interpolatedWith (body, .4f));
                    const auto normal = Point (std::cos (hot * 6.28f), std::sin (hot * 6.28f));
                    const Point mid ((float)x, (float)y);
                    plot.line (mid - normal * (.7f * rad), mid + normal * (.7f * rad), u * 1.3f, shine);
                    plot.dot ((float)x, (float)y, rad * .36f, body);
                    plot.dot ((float)x, (float)y, rad * .19f, bg);
                    break;
                }
                case 10: // fast-forward transport
                {
                    for (int k : {-1,0,1})
                        for (int j = -4; j <= 4; ++j)
                            plot.block ({x + (6*k - 2) * u, y + j*u, (5-std::abs (j))*u,u},
                                        k == 0 ? cap : body);
                    break;
                }
                case 12: // a single die-cut, jumping from the strongest peak
                {
                    static constexpr const char* art[] {
                        "..###...###..",".#:::#.#:::#.","#:+++:#:+++:#", "#:+++++++++:#",
                        "#:++::+++++:#", ".#:+++++++:#.", "..#:+++++:#..", "...#:+++:#...",
                        "....#:+:#....", ".....#:#.....", "......#......" };
                    pixelMark (plot, px, y, u, art, ink, body, shine);
                    for (int j : {-1,1})
                    {
                        plot.block ({px + j*9*u-u, y+j*2*u, 3*u, u}, cap);
                        plot.block ({px + j*9*u, y+j*2*u-u, u,3*u}, cap);
                    }
                    break;
                }
                case 14:
                {
                    // Handset battery and reception scale.
                    const int left = r.getRight() - 19*u;
                    plot.block ({left,y-4*u,14*u,8*u}, body);
                    plot.block ({left+u,y-3*u,12*u,6*u}, bg);
                    plot.block ({left+14*u,y-2*u,u,4*u}, body);
                    for (int j=0;j<4;++j)
                        if (hot*4 > j) plot.block ({left+(2+3*j)*u,y-2*u,2*u,4*u},body);
                    for (int j=0;j<4;++j)
                        plot.block ({left-(10-2*j)*u, y+(2-2*j)*u, u, (2+2*j)*u},body);
                    break;
                }
                default: break;
            }
        }

        for (int i = 0; i < count; ++i)
        {
            const float power = levels[i];
            const int x = xAt (i), step = xAt (i+1)-x, y = top[i], height = b-y;
            const int wid = step - (step >= 3 ? 1 : 0);
            const auto c = colourAt (power);
            const auto dark = c.interpolatedWith (bg,.45f);
            const auto light = c.interpolatedWith (shine,.64f);
            const auto tip = (i == strongest && hot > .01f) ? cap : c;
            const float cx = centre (i);
            if (height > 0)
            {
                switch (theme)
                {
                    case 0: // chunky two-tone cartridge tiles
                    case 1: // inset copy progress wells
                    case 8: // phosphor dash matrix
                    case 14: // slow-response LCD
                    {
                        const int unit = theme == 0 ? juce::jlimit (4,14,step)
                                       : theme == 8 ? 4 : theme == 1 ? 8 : 5;
                        const int lines = juce::jlimit (1,48,h/unit);
                        const int lit = juce::jlimit (1,lines,juce::roundToInt (power*lines));
                        if (theme == 1 && step >= 4 && ! bare)
                            plot.block ({x,y,wid,height}, ink.interpolatedWith (bg,.64f));
                        for (int j = 0; j < lit; ++j)
                        {
                            const int topY = juce::jmax (y,b-(j+1)*h/lines);
                            const int hh = juce::jmax (1,b-j*h/lines-topY-1);
                            if (theme == 1)
                            {
                                const int inset = wid >= 3 ? 1 : 0;
                                plot.block ({x+inset,topY,wid-inset*2,hh},j+1 == lit ? cap : c);
                            }
                            else if (theme == 8)
                            {
                                const float intensity = .25f+.75f*(j+1)/lit;
                                plot.block ({x,topY,wid,hh}, c.withMultipliedAlpha (intensity));
                                if (j+1 == lit) plot.block ({x,topY,step,1}, light);
                            }
                            else if (theme == 14)
                            {
                                const int gap = juce::jmin (wid/3,2);
                                plot.block ({x,topY,wid-gap,hh}, (j % 4 == 3 ? dark : c));
                                if (gap > 0) plot.block ({x+wid-gap,topY,gap,hh},dark);
                            }
                            else
                            {
                                const auto col = j == lit-1 ? cap : ((j+i)%5 == 2 ? dark : c);
                                plot.block ({x,topY,wid,hh},col);
                                if (wid >= 3 && hh >= 3) plot.block ({x+1,topY+1,wid-2,1},light);
                            }
                        }
                        break;
                    }
                    case 2: // Luna jelly button with a lens underneath the crown
                    case 6: // overlapping glass lenses
                    {
                        const bool glass = theme == 6;
                        const float radius = .5f * juce::jmin (wid,height);
                        const auto col = glass ? c.withMultipliedAlpha (.44f) : c;
                        const int off = (int) radius;
                        plot.block ({x, y+off, wid,height-off}, col);
                        plot.dot (x+.5f*wid,y+radius,radius,col);
                        if (wid >= 3)
                        {
                            plot.block ({x+1,y+off,1,height-off},light);
                            plot.block ({x+wid-1,y+off,1,height-off},dark);
                            if (glass)
                            {
                                for (int interval = 0;interval < 3;++interval)
                                {
                                    const float yy = y + radius + interval * (height-radius)*.33f;
                                    plot.dot (cx,yy,.94f*radius,c);
                                    plot.dot (cx,yy,.77f*radius,light);
                                    plot.dot (cx,yy,.44f*radius,cap);
                                }
                            }
                            else
                                plot.block ({x+1,y+off,wid-2,juce::jmin (height-off,juce::jmax (2,height/5))},light);
                        }
                        plot.block ({x,y,wid,1},tip);
                        break;
                    }
                    case 3: // silver blinds, alternating bevels
                    {
                        plot.block ({x,y,wid,height},dark);
                        const int seam = y + height * (i % 2 == 0 ? 2 : 3) / 5;
                        plot.block ({x,y,wid,seam-y},c);
                        plot.block ({x,seam,wid,juce::jmin (3,b-seam)},light);
                        if (wid >= 3) plot.block ({x,y,1,height},light);
                        plot.block ({x,y,wid,2},tip);
                        break;
                    }
                    case 4: // viscous bridge and detached droplet
                    case 5: // folded paper
                    case 7: // wireframe ridges
                    {
                        const bool paper = theme == 5, wire = theme == 7;
                        for (int side : {-1,1})
                        {
                            const float x2 = (float) (side == -1 ? x : x+step);
                            const float y2 = .5f * (y+top[juce::jlimit (0,count-1,i+side)]);
                            const auto a = Point (cx,(float)y), d = Point (x2,y2);
                            if (wire)
                            {
                                for (int j=0;j<5;++j)
                                {
                                    const float factor = 1.f-.2f*j;
                                    const auto tone = j == 0 ? c : cap.withMultipliedAlpha (factor * .81f);
                                    plot.line ({cx,b-height*factor},{x2,b-(b-y2)*factor},j==0 ? 2.f : 1.f,tone);
                                }
                                if (side == 1) plot.block ({x,y,1,height},c.withMultipliedAlpha (.48f));
                            }
                            else
                            {
                                plot.quad (a,d,{x2,(float)b},{cx,(float)b}, paper ? (y > y2 ? dark : c) : c);
                                plot.line (a,d,paper ? 1.1f : 2.7f,paper ? ink : light);
                                if (! paper && height > 8)
                                    plot.line ({a.x,a.y+5},{d.x,juce::jmin ((float)b,d.y+5)},2.f,dark);
                            }
                        }
                        if (!paper && !wire && i>0 && i+1<count && y+3 < juce::jmin (top[i-1],top[i+1]))
                        {
                            const float rad = juce::jlimit (1.f,5.f,step*.45f);
                            plot.dot (cx,y-1.8f*rad,rad,c);
                            plot.dot (cx-.28f*rad,y-2.1f*rad,.4f*rad,light);
                        }
                        break;
                    }
                    case 9: // MD staggered shutter
                    case 10: // VCD transport tracks
                    {
                        const int skew = theme == 9 ? wid/2 : 0;
                        const float x1 = (float)x, x2 = (float)(x+wid-skew);
                        plot.quad ({x1+skew,(float)y},{x2+skew,(float)y},{x2,(float)b},{x1,(float)b},c);
                        if (theme == 10)
                        {
                            const int lane = juce::jmax (6,h/10);
                            for (int j=1;j*lane < height;++j)
                                plot.block ({x,b-lane*j,wid,2},j%2 ? dark : cap);
                            plot.block ({x,y,wid,2},tip);
                        }
                        else if (height>=3)
                            plot.block ({x+skew,y,wid-skew,2},light);
                        break;
                    }
                    case 12: // washi strips, punched glints on alternate strips
                    {
                        plot.block ({x,y,wid,height},ink);
                        if (wid >=3 && height>=3)
                        {
                            plot.block ({x+1,y+1,wid-2,height-1},i%2==0 ? c : cap);
                            plot.block ({x+1,y+1,wid-2,juce::jmin (3,height-1)},shine);
                            const int spacing = juce::jmax (11,h/8);
                            for (int j=1;j*spacing+4<height;++j)
                                plot.dot (cx,y+j*spacing+(i%2)*3.f,1.f,shine);
                        }
                        else plot.block ({x,y,wid,height},c);
                        break;
                    }
                    default: break;
                }
            }
            if (peaks != nullptr && held[i] < b)
                plot.block ({x,juce::jmax(y0,held[i]-2),wid,2}, cap);
        }
    }
}
