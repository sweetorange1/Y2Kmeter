#pragma once

// ==========================================================
// ToySkinRig.h —— Toybox physics & rendering primitives
//
//   Zero-allocation, deterministic, full-framerate (60–240 FPS) header-only
//   Motion and artwork are separate. The hard-edged finishes keep the
//   original pixel physics, timing, collision bounds and trajectory units.
//     0. pinkXP : 1px pixel craft or classic desktop controls
//     1. chrome : Y2K CNC machined liquid-mercury spheres & specular bevel blades
//     2. modern : Precision mastering-studio damped springs & Vernier calipers
//     3. glass  : Buoyant refractive crystal bubbles, caustics & prism dispersion
//     4. neon   : Synthwave bent neon glass tubes, Tron lightcycle ribbons & holo-HUD
//     5. crt    : Vintage Tektronix P31 phosphor persistence sweeps & graticules
//
//   Zero OpenGL header dependency; pure JUCE Graphics + C++17 math.
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/i18n/Localisation.h"
#include "source/ui/Paper.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace y2ktoy
{
    enum class ToySkin : int
    {
        pinkXP = 0,
        chrome = 1,
        modern = 2,
        glass  = 3,
        neon   = 4,
        crt    = 5
    };

    inline ToySkin resolveToySkin() noexcept
    {
        switch (PinkXP::getCurrentSkin())
        {
            case PinkXP::SkinId::blueberryMD:
            case PinkXP::SkinId::midnightVCD:
            case PinkXP::SkinId::dolphinDeck:
            case PinkXP::SkinId::purikura:
            case PinkXP::SkinId::basementRave:
            case PinkXP::SkinId::flipPhone:
            case PinkXP::SkinId::airPop:
            case PinkXP::SkinId::miniDV:
            case PinkXP::SkinId::redline:
            case PinkXP::SkinId::pixelClassic:
            case PinkXP::SkinId::pinkXP: return ToySkin::pinkXP;
            case PinkXP::SkinId::chrome: return ToySkin::chrome;
            case PinkXP::SkinId::modern:
            case PinkXP::SkinId::fluent: return ToySkin::modern;
            case PinkXP::SkinId::glass:  return ToySkin::glass;
            case PinkXP::SkinId::neon:   return ToySkin::neon;
            case PinkXP::SkinId::crt:    return ToySkin::crt;
            case PinkXP::SkinId::greenScreen:
            default:                     return ToySkin::pinkXP;
        }
    }

    // Actors keep their motion model. Resolve the desktop finish at paint
    // time so an in-flight pixel actor also follows a live skin change.
    inline bool isWindowsDesktopToy() noexcept
    {
        return PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP;
    }

    // Both desktop finishes use a UI font that keeps the case of Hz and dB.
    inline juce::Font desktopReadoutFont()
    {
        return PinkXP::getNoteFont (juce::jlimit (12.f, 16.f, 14.f * PinkXP::uiScale()));
    }

    // Preserve each instrument's own text and movement. Compact tags fit
    // inside the existing actor damage margins, even near the canvas edge.
    inline void drawInstrumentTag (juce::Graphics& g, ToySkin skin, const juce::String& label,
                                   juce::Rectangle<int> area, juce::Justification alignment,
                                   juce::Colour ink, float fade)
    {
        using S = PinkXP::SkinId;
        const auto device = PinkXP::getCurrentSkin();
        if (skin == ToySkin::pinkXP && PinkXP::isMillenniumSkin (device))
        {
            if (fade <= .01f || area.isEmpty()) return;
            // The probe, note and stereo tags can cross a bright signal trace.
            // Provide a backing and keep every pixel of the original text box.
            const auto r = area.expanded (3, 1);
            const auto bg = device == S::basementRave || device == S::midnightVCD || device == S::redline
                          ? PinkXP::sel : PinkXP::content;
            const auto edge = PinkXP::readableInkOn (bg).withAlpha (fade);
            g.setColour (bg.withAlpha (.96f * fade));
            if (device == S::airPop)
            {
                g.fillRect (r.reduced (2,0));
                for (int col : {r.getX(),r.getRight()-2})
                    g.fillRect (col,r.getY()+2,2,juce::jmax (1,r.getHeight()-4));
            }
            else g.fillRect (r);
            g.setColour (edge);
            const int x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
            switch (device)
            {
                case S::blueberryMD:
                    g.drawRect (r);
                    g.fillRect (x + 4, y + h - 2, w / 4, 1);
                    g.fillRect (x + w - 10, y, 6, 2);
                    break;
                case S::midnightVCD:
                    for (int col : { x, x + w - 6 }) for (int row : { y, y + h - 1 })
                        g.fillRect (col, row, 6, 1);
                    for (int col : { x, x + w - 1 })
                        g.fillRect (col, y, 1, h);
                    break;
                case S::dolphinDeck:
                    g.fillRect (x, y, w, 1);
                    g.fillRect (x, y + h - 1, w, 1);
                    for (int col : { x, x + w - 2 })
                        for (int row = 2; row < h - 2; row += 3)
                            g.fillRect (col, y + row, 2, 2);
                    break;
                case S::purikura:
                    g.fillRect (x + 1, y + h - 1, w - 1, 1);
                    g.fillRect (x + w - 1, y + 1, 1, h - 1);
                    for (int col = 2; col < w - 2; col += 6)
                        g.fillRect (x + col, y, 3, 1);
                    break;
                case S::basementRave:
                    g.fillRect (x, y, 2, h);
                    for (int row = 1; row < h; row += 4)
                        g.fillRect (x + w - 2, y + row, 2, 2);
                    break;
                case S::flipPhone:
                    g.fillRect (x + 2, y, w - 4, 1);
                    g.fillRect (x + 2, y + h - 1, w - 4, 1);
                    for (int col : { x, x + w - 1 })
                        g.fillRect (col, y + 2, 1, h - 4);
                    g.fillRect (x + w / 2 - 5, y + h - 2, 10, 1);
                    break;
                case S::airPop:
                    for (int row : { y,y+h-1 }) g.fillRect (x+2,row,w-4,1);
                    for (int col : { x,x+w-1 }) g.fillRect (col,y+2,1,juce::jmax (1,h-4));
                    g.fillRect (x+1,y+1,2,1);
                    g.fillRect (x+w-3,y+h-2,2,1);
                    break;
                case S::miniDV:
                    for (int col : {x,x+w-3}) for (int row : {y,y+h-1})
                        g.fillRect (col,row,3,1);
                    for (int col : {x,x+w-1}) for (int row : {y,y+h-3})
                        g.fillRect (col,row,1,3);
                    break;
                case S::redline:
                    // Chequered ends in the reserved 3px gutters.
                    for (int col : {x,x+w-3})
                        for (int row=0; row<h; row+=2)
                            g.fillRect (col+((row/2)&1),y+row,2,juce::jmin (2,h-row));
                    break;
                default: break;
            }
            PinkXP::drawCachedText (g, label, area, alignment, 9.f, juce::Font::bold, edge);
            return;
        }
        if (skin == ToySkin::pinkXP && isWindowsDesktopToy())
        {
            const auto paper = area.expanded (3, 1);
            ink = juce::Colour (0xff201f18).withAlpha (fade);
            g.setColour (juce::Colour (0xffffffdf).withAlpha (fade));
            g.fillRect (paper);
            g.setColour (ink);
            g.drawRect (paper, 1);
            g.setFont (PinkXP::getNoteFont (juce::jmin (13.f, (float) area.getHeight())));
            g.drawFittedText (y2k::tr (label), area, alignment, 1, .8f);
            return;
        }
        PinkXP::drawCachedText (g, label, area, alignment, 9.f, juce::Font::bold, ink);
    }

    // ---- Deterministic Zero-Alloc Micro-RNG (xorshift32) ----
    inline uint32_t seedRng (float x, float y, uint32_t salt = 0x9E3779B9u) noexcept
    {
        const auto ix = static_cast<uint32_t> (static_cast<int32_t> (std::isfinite (x) ? x * 16.0f : 17.0f));
        const auto iy = static_cast<uint32_t> (static_cast<int32_t> (std::isfinite (y) ? y * 16.0f : 31.0f));
        uint32_t h = salt ^ (ix * 0x85EBCA6Bu) ^ (iy * 0xC2B2AE35u);
        h ^= (h >> 16);
        h *= 0x7FEB352Du;
        h ^= (h >> 15);
        return (h != 0u) ? h : 0x6D2B79F5u;
    }

    inline uint32_t nextRng (uint32_t& state) noexcept
    {
        uint32_t x = (state != 0u) ? state : 0x6D2B79F5u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }

    inline float nextRngFloat01 (uint32_t& state) noexcept
    {
        return static_cast<float> (nextRng (state) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    }

    inline float nextRngSigned (uint32_t& state) noexcept
    {
        return nextRngFloat01 (state) * 2.0f - 1.0f;
    }

    // ---- Safe Math & Tight Dirty-Bounds Accumulator ----
    inline float clampFinite (float v, float lo, float hi, float fallback) noexcept
    {
        if (! std::isfinite (v))
            return fallback;
        if (hi < lo)
            return lo;
        return juce::jlimit (lo, hi, v);
    }

    struct SkinBoundsAccum
    {
        float minX =  1.0e9f, minY =  1.0e9f;
        float maxX = -1.0e9f, maxY = -1.0e9f;
        bool  hasAny = false;

        void includePoint (float x, float y, float pad = 0.0f) noexcept
        {
            if (! std::isfinite (x) || ! std::isfinite (y))
                return;
            minX = juce::jmin (minX, x - pad);
            minY = juce::jmin (minY, y - pad);
            maxX = juce::jmax (maxX, x + pad);
            maxY = juce::jmax (maxY, y + pad);
            hasAny = true;
        }

        void includeRect (float x0, float y0, float x1, float y1, float pad = 0.0f) noexcept
        {
            includePoint (juce::jmin (x0, x1), juce::jmin (y0, y1), pad);
            includePoint (juce::jmax (x0, x1), juce::jmax (y0, y1), pad);
        }

        void includeRect (juce::Rectangle<float> r, float pad = 0.0f) noexcept
        {
            if (! r.isEmpty())
                includeRect (r.getX(), r.getY(), r.getRight(), r.getBottom(), pad);
        }

        juce::Rectangle<float> finish (juce::Rectangle<int> clipRect, float extraPad = 8.0f) const noexcept
        {
            if (! hasAny || clipRect.isEmpty())
                return {};
            const juce::Rectangle<float> raw (minX - extraPad, minY - extraPad,
                                              (maxX - minX) + extraPad * 2.0f,
                                              (maxY - minY) + extraPad * 2.0f);
            return raw.getIntersection (clipRect.toFloat());
        }
    };

    // ==========================================================
    // 0) Shared pixel motion, separate desktop and millennium finishes
    //    (Paint-time 1px integer lattice ONLY — NEVER quantize physics state
    //     and NEVER skip display frames!)
    // ==========================================================
    inline float quantizePixel (float v, float /*legacyGrid*/ = 1.0f) noexcept
    {
        return std::round (v);
    }

    inline juce::Point<float> quantizePoint (juce::Point<float> p, float /*legacyGrid*/ = 1.0f) noexcept
    {
        return { std::round (p.x), std::round (p.y) };
    }

    // 1px dotted marquee. Draw a light keyline under the dashes so it
    // stays visible over both a dark trace and a bright canvas.
    inline void drawDesktopSelection (juce::Graphics& g, juce::Rectangle<int> r,
                                      juce::Colour colour, float alpha, float tint = .10f)
    {
        if (r.isEmpty() || alpha <= .01f) return;
        const int l = r.getX(), t = r.getY(), w = r.getWidth(), h = r.getHeight();
        if (tint > 0.f)
        {
            g.setColour (colour.withAlpha (alpha * tint));
            g.fillRect (r);
        }
        g.setColour (juce::Colours::white.withAlpha (.72f * alpha));
        g.drawRect (r, 1);
        g.setColour (colour.interpolatedWith (juce::Colours::black, .27f).withAlpha (alpha));
        const int pitch = juce::jmax (4, (juce::jmax (w, h) + 71) / 72);
        for (int x = 0; x < w; x += pitch)
        {
            const int n = juce::jmin (pitch / 2, w - x);
            g.fillRect (l + x, t, n, 1);
            g.fillRect (l + x, t + h - 1, n, 1);
        }
        for (int y = 1; y < h - 1; y += pitch)
        {
            const int n = juce::jmin (pitch / 2, h - 1 - y);
            g.fillRect (l, t + y, 1, n);
            g.fillRect (l + w - 1, t + y, 1, n);
        }
    }

    inline void drawDesktopHandle (juce::Graphics& g, juce::Rectangle<int> r,
                                   juce::Colour colour, float a)
    {
        const int x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
        g.setColour (colour.interpolatedWith (juce::Colours::black, .48f).withAlpha (a));
        g.fillRect (r);
        if (w < 3 || h < 3) return;
        g.setColour (juce::Colours::white.withAlpha (a));
        g.fillRect (x, y, w - 1, 1);
        g.fillRect (x, y, 1, h - 1);
        g.setColour (colour.interpolatedWith (PinkXP::btnFace, .35f).withAlpha (a));
        g.fillRect (r.reduced (1));
    }

    // Paint the active hardware's tiny movable cursor at integer coordinates.
    // Also used by sparks and both ends of a travelling pulse. No image cache,
    // random state or extra actor: this follows palette changes mid-flight.
    inline void drawDeviceCursor (juce::Graphics& g, PinkXP::SkinId skin, int x, int y,
                                  int halfSize, juce::Colour colour, float alpha)
    {
        using S = PinkXP::SkinId;
        const int r = juce::jmax (2, halfSize), d = 2 * r + 1;
        const auto c = colour.withAlpha (alpha);
        const auto edge = PinkXP::readableInkOn (colour).withAlpha (alpha);
        const auto rect = [&] (int dx, int dy, int w, int h, juce::Colour paint)
        {
            g.setColour (paint);
            g.fillRect (x + dx, y + dy, w, h);
        };
        switch (skin)
        {
            case S::blueberryMD: // diagonal screw slot in the shell
                rect (-r + 1, -r, d - 2, d, c);
                rect (-r, -r + 1, d, d - 2, c);
                for (int i = 1 - r; i < r; ++i) rect (i, -i, 1, 1, edge);
                break;
            case S::midnightVCD: // OSD play triangle
                for (int i = -r; i <= r; ++i)
                    rect (-r, i, d - 2 * std::abs (i), 1, c);
                rect (-r, -r, 1, d, edge);
                break;
            case S::dolphinDeck: // three equaliser segments
                rect (-r, 0, r - 1, r + 1, c);
                rect (-1, -r, 2, d, c);
                rect (2, -1, r - 1, r + 2, c);
                rect (-1, -r, 2, 1, edge);
                break;
            case S::purikura: // die-cut four-point star
                rect (-r, -1, d, 3, c);
                rect (-1, -r, 3, d, c);
                rect (-r, 0, d, 1, edge);
                rect (0, -r, 1, d, edge);
                break;
            case S::basementRave: // ticket bars
                rect (-r, -r, 1, d, c);
                rect (2 - r, -r, d - 4, d, c);
                rect (r, -r, 1, d, c);
                rect (-r, r, d, 1, edge);
                break;
            case S::flipPhone: // four LCD pixels
                for (int dx : { -r, 1 }) for (int dy : { -r, 1 })
                    rect (dx, dy, r, r, c);
                break;
            case S::airPop: // soda bubble and a two-pixel glint
                rect (1-r,-r,d-2,1,c);
                rect (-r,1-r,d,d-2,c);
                rect (1-r,r,d-2,1,c);
                rect (1-r,1-r,2,1,edge);
                break;
            case S::miniDV: // AF brackets and a pinpoint target
                for (int dx : {-r,r}) rect (dx,-r,1,d,c);
                for (int dy : {-r,r}) for (int dx : {1-r,1}) rect (dx,dy,r-1,1,c);
                rect (0,0,1,1,c);
                break;
            case S::redline: // paired cut vinyl stripes
                for (int row=0; row<d; ++row)
                {
                    const int offset = (2*r-row)/2;
                    const int width = juce::jmax (1,r/2);
                    rect (offset-r,row-r,width,1,c);
                    rect (offset-width+1,row-r,width,1,c);
                }
                break;
            default: break;
        }
    }

    inline void drawPixelSpark (juce::Graphics& g, float x, float y,
                                juce::Colour col, float alpha, int pxSize = 2, bool hardShadow = true)
    {
        if (alpha <= 0.01f)
            return;
        const int sz = juce::jmax (1, pxSize);
        const int ix = static_cast<int> (std::lround (x)) - sz / 2;
        const int iy = static_cast<int> (std::lround (y)) - sz / 2;
        const auto skin = PinkXP::getCurrentSkin();
        if (PinkXP::isMillenniumSkin (skin))
        {
            drawDeviceCursor (g, skin, juce::roundToInt (x), juce::roundToInt (y), sz / 2, col, alpha);
            return;
        }
        if (isWindowsDesktopToy())
        {
            g.setColour (col.withAlpha (alpha));
            g.fillRect (ix, iy, sz + 1, 1);
            if (hardShadow)
                g.fillRect (ix, iy + 1, 1, sz);
            return;
        }
        if (hardShadow)
        {
            g.setColour (PinkXP::dark.withAlpha (0.82f * alpha));
            g.fillRect (ix + 1, iy + 1, sz, sz);
        }
        g.setColour (col.withAlpha (alpha));
        g.fillRect (ix, iy, sz, sz);
    }

    inline void drawPixelBresenhamLine (juce::Graphics& g, juce::Point<float> a, juce::Point<float> b,
                                        juce::Colour col, float alpha, int pxThickness = 2, int maxSteps = 220)
    {
        if (alpha <= 0.01f)
            return;
        using S = PinkXP::SkinId;
        const auto skin = PinkXP::getCurrentSkin();
        const bool desktop = isWindowsDesktopToy();
        const int sz = desktop ? 1 : juce::jlimit (1, 3, pxThickness);
        int x0 = static_cast<int> (std::lround (a.x));
        int y0 = static_cast<int> (std::lround (a.y));
        const int x1 = static_cast<int> (std::lround (b.x));
        const int y1 = static_cast<int> (std::lround (b.y));

        const int dx = std::abs (x1 - x0);
        const int sx = (x0 < x1) ? 1 : -1;
        const int dy = -std::abs (y1 - y0);
        const int sy = (y0 < y1) ? 1 : -1;
        const int stride = juce::jmax (1, (juce::jmax (dx, -dy) + maxSteps - 1) / juce::jmax (1, maxSteps));
        int err = dx + dy;

        // Keep the sampling lattice fixed. Only the trace material changes:
        // MD contact strips, video underline, VFD blocks, sticker stitching,
        // ticket perforations and the phone's small gaps between LCD cells.
        const auto stroke = col.withAlpha (alpha);
        const auto edge = PinkXP::accent2.withAlpha (alpha * .8f);
        g.setColour (stroke);
        for (int step = 0; step <= maxSteps * stride; ++step)
        {
            if ((step % stride) == 0 && (! desktop || ((step / stride) & 3) < 2))
            {
                const int n = step / stride;
                const bool gap = (skin == S::blueberryMD && n % 6 == 5)
                              || (skin == S::dolphinDeck && n % 5 >= 3)
                              || (skin == S::purikura && n % 8 >= 5)
                              || (skin == S::basementRave && n % 7 >= 4)
                              || (skin == S::flipPhone && n % 3 == 2)
                              || (skin == S::airPop && n % 9 >= 6)
                              || (skin == S::miniDV && n % 12 >= 9)
                              || (skin == S::redline && n % 8 >= 6);
                if (! gap)
                {
                    if (skin == S::midnightVCD)
                    {
                        g.setColour (edge);
                        g.fillRect (x0 + 1, y0 + 1, sz, sz);
                        g.setColour (stroke);
                    }
                    if (skin == S::airPop && n%9 == 2)
                    {
                        drawDeviceCursor (g,skin,x0,y0,2,col,alpha);
                        g.setColour (stroke);
                    }
                    else if (skin == S::miniDV && n%12 == 0)
                        g.fillRect (x0,y0-2,1,5);
                    else if (skin == S::redline)
                    {
                        g.fillRect (x0,y0-1,2,1);
                        g.fillRect (x0-1,y0,2,1);
                    }
                    else if (skin == S::flipPhone)
                        g.fillRect (x0, y0, 1, 1);
                    else if (skin == S::basementRave)
                        g.fillRect (x0 - 1, y0 - 1, 3, 3);
                    else
                        g.fillRect (x0 - sz / 2, y0 - sz / 2, sz, sz);
                }
            }
            if (x0 == x1 && y0 == y1)
                break;
            const int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    inline void drawPixelBresenhamRect (juce::Graphics& g, juce::Rectangle<float> r,
                                        juce::Colour col, float alpha, int borderPx = 2, bool hardShadow = true)
    {
        if (alpha <= 0.01f || r.isEmpty())
            return;
        const int sz = juce::jlimit (1, 3, borderPx);
        const int x  = static_cast<int> (std::lround (r.getX()));
        const int y  = static_cast<int> (std::lround (r.getY()));
        const int w  = juce::jmax (sz * 2, static_cast<int> (std::lround (r.getWidth())));
        const int h  = juce::jmax (sz * 2, static_cast<int> (std::lround (r.getHeight())));
        const auto skin = PinkXP::getCurrentSkin();
        if (PinkXP::isMillenniumSkin (skin))
        {
            g.setColour (col.withAlpha (alpha));
            g.drawRect (x, y, w, h, 1);
            drawDeviceCursor (g, skin, x + w / 2, y, 2, col, alpha);
            return;
        }
        if (isWindowsDesktopToy())
        {
            if (juce::jmin (w, h) < 9)
                drawDesktopHandle (g, { x, y, w, h }, col, alpha);
            else
                drawDesktopSelection (g, { x, y, w, h }, col, alpha);
            return;
        }

        if (hardShadow)
        {
            g.setColour (PinkXP::dark.withAlpha (0.75f * alpha));
            g.fillRect (x + 1, y + h, w, 1);
            g.fillRect (x + w, y + 1, 1, h);
        }
        g.setColour (col.withAlpha (alpha));
        g.fillRect (x, y, w, sz);
        g.fillRect (x, y + h - sz, w, sz);
        g.fillRect (x, y, sz, h);
        g.fillRect (x + w - sz, y, sz, h);
    }

    inline void drawPixelBresenhamOctagon (juce::Graphics& g, float cx, float cy, float radius,
                                           juce::Colour col, float alpha, int pxThickness = 2)
    {
        if (alpha <= 0.01f || radius < 1.5f)
            return;
        const int sz  = juce::jlimit (1, 2, pxThickness);
        const int icx = static_cast<int> (std::lround (cx));
        const int icy = static_cast<int> (std::lround (cy));
        const int rad = juce::jmax (2, static_cast<int> (std::lround (radius)));
        const auto skin = PinkXP::getCurrentSkin();
        if (PinkXP::isMillenniumSkin (skin))
        {
            using S = PinkXP::SkinId;
            const int sy = skin == S::dolphinDeck ? juce::jmax (2, rad / 2)
                         : skin == S::miniDV ? juce::jmax (2,rad*3/4) : rad;
            const int corner = skin == S::purikura ? rad
                             : skin == S::airPop ? juce::jmax (2,rad/2) : juce::jmax (2, rad / 3);
            g.setColour (col.withAlpha (alpha));
            for (int sign : { -1, 1 })
            {
                g.fillRect (icx - corner, icy + sign * sy, 2 * corner + 1, sz);
                g.fillRect (icx + sign * rad, icy - corner, sz, 2 * corner + 1);
                drawDeviceCursor (g, skin, icx + sign * rad, icy, 2, col, alpha);
            }
            return;
        }
        if (isWindowsDesktopToy())
        {
            const int halfHeight = juce::jmax (2, rad * 2 / 3);
            drawDesktopSelection (g, { icx - rad, icy - halfHeight, 2 * rad + 1, 2 * halfHeight + 1 },
                                  col, alpha, .04f);
            return;
        }
        const int cut = juce::jmax (1, rad * 3 / 10);
        const int spn = rad - cut;

        g.setColour (PinkXP::dark.withAlpha (0.55f * alpha));
        g.fillRect (icx - spn + 1, icy + rad + 1, spn * 2 + 1, 1);
        g.fillRect (icx + rad + 1, icy - spn + 1, 1, spn * 2 + 1);

        g.setColour (col.withAlpha (alpha));
        g.fillRect (icx - spn, icy - rad, spn * 2 + 1, sz);
        g.fillRect (icx - spn, icy + rad - sz + 1, spn * 2 + 1, sz);
        g.fillRect (icx - rad, icy - spn, sz, spn * 2 + 1);
        g.fillRect (icx + rad - sz + 1, icy - spn, sz, spn * 2 + 1);

        for (int d = 1; d <= cut; ++d)
        {
            const int ox = spn + d;
            const int oy = rad - d;
            g.fillRect (icx + ox - sz + 1, icy - oy, sz, sz);
            g.fillRect (icx - ox,          icy - oy, sz, sz);
            g.fillRect (icx + ox - sz + 1, icy + oy - sz + 1, sz, sz);
            g.fillRect (icx - ox,          icy + oy - sz + 1, sz, sz);
        }
    }

    inline void drawPixelDitherBar (juce::Graphics& g, juce::Rectangle<float> r,
                                    juce::Colour col, float alpha, int cellPx = 2)
    {
        if (alpha <= 0.01f || r.isEmpty())
            return;
        const int sz = juce::jmax (2, cellPx);
        const int x0 = static_cast<int> (std::lround (r.getX()));
        const int y0 = static_cast<int> (std::lround (r.getY()));
        const int x1 = juce::jmax (x0 + sz, static_cast<int> (std::lround (r.getRight())));
        const int y1 = juce::jmax (y0 + sz, static_cast<int> (std::lround (r.getBottom())));

        const auto skin = PinkXP::getCurrentSkin();
        if (PinkXP::isMillenniumSkin (skin))
        {
            using S = PinkXP::SkinId;
            const int pitch = juce::jmax (skin == S::airPop ? 6 : skin == S::miniDV ? 3 : 4, (y1 - y0 + 95) / 96);
            g.setColour (col.withAlpha (alpha));
            for (int y = y1; y > y0; y -= pitch)
            {
                const int h = juce::jmin (pitch - 1, y - y0);
                if (skin == S::airPop && x1-x0 >= 4 && h >= 3)
                {
                    g.fillRect (x0+1,y-h,x1-x0-2,1);
                    g.fillRect (x0,y-h+1,x1-x0,h-2);
                    g.fillRect (x0+1,y-1,x1-x0-2,1);
                }
                else if (skin == S::redline && x1-x0 >= 4 && h >= 2)
                {
                    g.fillRect (x0+1,y-h,x1-x0-1,h/2);
                    g.fillRect (x0,y-h+h/2,x1-x0-1,h-h/2);
                }
                else g.fillRect (x0, y - h, x1 - x0, h);
            }
            drawDeviceCursor (g, skin, (x0 + x1) / 2, y0, 2, col, alpha);
            return;
        }

        if (isWindowsDesktopToy())
        {
            // Short separated blocks, filled from the meter's base.
            const int pitch = juce::jmax (5, (y1 - y0 + 95) / 96);
            g.setColour (col.interpolatedWith (PinkXP::sel, .45f).withAlpha (alpha));
            for (int y = y1; y > y0; y -= pitch)
            {
                const int height = juce::jmin (pitch - 1, y - y0);
                g.fillRect (x0, y - height, x1 - x0, height);
            }
            return;
        }

        g.setColour (col.withAlpha (alpha));
        int rowIdx = 0;
        for (int y = y0; y < y1 && rowIdx < 96; y += sz, ++rowIdx)
        {
            const int colOffset = (rowIdx & 1) * sz;
            for (int x = x0 + colOffset; x < x1; x += sz * 2)
                g.fillRect (x, y, juce::jmin (sz, x1 - x), juce::jmin (sz, y1 - y));
        }
    }

    inline void drawPixelHudPip (juce::Graphics& g, float cx, float cy,
                                 juce::Colour fillCol, juce::Colour borderCol, float alpha, int halfSize = 3)
    {
        if (alpha <= 0.01f)
            return;
        const int ix = static_cast<int> (std::lround (cx));
        const int iy = static_cast<int> (std::lround (cy));
        const int hs = juce::jmax (2, halfSize);
        const auto skin = PinkXP::getCurrentSkin();
        if (PinkXP::isMillenniumSkin (skin))
        {
            drawDeviceCursor (g, skin, ix, iy, hs, fillCol, alpha);
            return;
        }
        if (isWindowsDesktopToy())
        {
            drawDesktopHandle (g, { ix - hs, iy - hs, hs * 2 + 1, hs * 2 + 1 }, fillCol, alpha);
            return;
        }
        g.setColour (PinkXP::dark.withAlpha (0.85f * alpha));
        g.fillRect (ix - hs + 1, iy - hs + 1, hs * 2 + 1, hs * 2 + 1);
        g.setColour (borderCol.withAlpha (alpha));
        g.fillRect (ix - hs, iy - hs, hs * 2 + 1, hs * 2 + 1);
        g.setColour (fillCol.withAlpha (alpha));
        g.fillRect (ix - hs + 1, iy - hs + 1, hs * 2 - 1, hs * 2 - 1);
        g.setColour (PinkXP::hl.withAlpha (0.95f * alpha));
        g.fillRect (ix - hs + 1, iy - hs + 1, 1, 1);
    }

    // ==========================================================
    // 1) SkinId::chrome —— Y2K CNC Machined Liquid-Mercury
    // ==========================================================
    inline void drawChromeBlade (juce::Graphics& g, juce::Point<float> p0, juce::Point<float> p1,
                                 float halfWidth, juce::Colour metalCol, float alpha)
    {
        if (alpha <= 0.01f)
            return;
        const float dx = p1.x - p0.x;
        const float dy = p1.y - p0.y;
        const float len = std::hypot (dx, dy);
        if (len < 1.0f)
            return;
        const float nx = -dy / len * halfWidth;
        const float ny =  dx / len * halfWidth;
        const juce::Point<float> mid ((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);

        juce::Path blade;
        blade.startNewSubPath (p0);
        blade.lineTo (mid.x + nx, mid.y + ny);
        blade.lineTo (p1);
        blade.lineTo (mid.x - nx, mid.y - ny);
        blade.closeSubPath();

        g.setColour (metalCol.interpolatedWith (PinkXP::hl, 0.38f).withAlpha (0.72f * alpha));
        g.fillPath (blade);
        g.setColour (PinkXP::dark.withAlpha (0.78f * alpha));
        g.strokePath (blade, juce::PathStrokeType (1.0f));
        g.setColour (PinkXP::hl.withAlpha (0.96f * alpha));
        g.drawLine (p0.x, p0.y, p1.x, p1.y, 1.15f);
    }

    inline void drawChromeBallBearing (juce::Graphics& g, float cx, float cy, float radius,
                                       juce::Colour tintCol, float alpha)
    {
        if (alpha <= 0.01f || radius <= 0.5f)
            return;
        const float r = juce::jmax (1.5f, radius);
        g.setColour (PinkXP::dark.withAlpha (0.82f * alpha));
        g.fillEllipse (cx - r - 0.8f, cy - r - 0.8f, (r + 0.8f) * 2.0f, (r + 0.8f) * 2.0f);

        g.setColour (tintCol.interpolatedWith (PinkXP::btnFace, 0.45f).withAlpha (0.94f * alpha));
        g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);

        g.setColour (tintCol.interpolatedWith (PinkXP::dark, 0.35f).withAlpha (0.65f * alpha));
        g.drawEllipse (cx - r * 0.72f, cy - r * 0.55f, r * 1.44f, r * 1.35f, 1.0f);

        const float specR = juce::jmax (1.1f, r * 0.38f);
        g.setColour (juce::Colours::white.withAlpha (0.96f * alpha));
        g.fillEllipse (cx - r * 0.36f - specR * 0.5f, cy - r * 0.36f - specR * 0.5f, specR, specR);
    }

    inline void drawChromeStarGlint (juce::Graphics& g, float cx, float cy, float outerR,
                                     float angleRad, juce::Colour col, float alpha)
    {
        if (alpha <= 0.01f || outerR <= 1.0f)
            return;
        const float innerR = outerR * 0.22f;
        juce::Path star;
        for (int i = 0; i < 8; ++i)
        {
            const float a = angleRad + (float) i * juce::MathConstants<float>::pi * 0.25f;
            const float rad = ((i & 1) == 0) ? outerR : innerR;
            const float px = cx + std::cos (a) * rad;
            const float py = cy + std::sin (a) * rad;
            if (i == 0) star.startNewSubPath (px, py);
            else        star.lineTo (px, py);
        }
        star.closeSubPath();
        g.setColour (col.interpolatedWith (PinkXP::hl, 0.50f).withAlpha (0.78f * alpha));
        g.fillPath (star);
        g.setColour (juce::Colours::white.withAlpha (0.95f * alpha));
        g.fillEllipse (cx - 1.3f, cy - 1.3f, 2.6f, 2.6f);
    }

    inline void drawChromeBevelShutter (juce::Graphics& g, juce::Rectangle<float> r, float chamfer,
                                        juce::Colour col, float alpha)
    {
        if (alpha <= 0.01f || r.getWidth() < 4.0f || r.getHeight() < 4.0f)
            return;
        const float c = juce::jlimit (1.5f, juce::jmin (r.getWidth(), r.getHeight()) * 0.35f, chamfer);
        juce::Path oct;
        oct.startNewSubPath (r.getX() + c, r.getY());
        oct.lineTo (r.getRight() - c, r.getY());
        oct.lineTo (r.getRight(), r.getY() + c);
        oct.lineTo (r.getRight(), r.getBottom() - c);
        oct.lineTo (r.getRight() - c, r.getBottom());
        oct.lineTo (r.getX() + c, r.getBottom());
        oct.lineTo (r.getX(), r.getBottom() - c);
        oct.lineTo (r.getX(), r.getY() + c);
        oct.closeSubPath();

        g.setColour (PinkXP::dark.withAlpha (0.75f * alpha));
        g.strokePath (oct, juce::PathStrokeType (2.0f));
        g.setColour (col.interpolatedWith (PinkXP::hl, 0.55f).withAlpha (0.92f * alpha));
        g.strokePath (oct, juce::PathStrokeType (1.0f));
    }

    // ==========================================================
    // 2) SkinId::modern —— Mastering-Studio Vector Mechanics
    // ==========================================================
    inline float dampedSpringDisplacement (float t, float omega = 18.0f, float zeta = 0.66f) noexcept
    {
        if (t <= 0.0f)
            return 1.0f;
        const float z = juce::jlimit (0.05f, 0.99f, zeta);
        const float wd = omega * std::sqrt (1.0f - z * z);
        const float env = std::exp (-z * omega * t);
        return env * (std::cos (wd * t) + (z / std::sqrt (1.0f - z * z)) * std::sin (wd * t));
    }

    inline void drawModernVernierCaliper (juce::Graphics& g, float cx, float cy, float halfSpan,
                                          bool horizontal, juce::Colour col, float alpha, int subTicks = 5)
    {
        if (alpha <= 0.01f || halfSpan < 2.0f)
            return;
        if (PinkXP::Paper::enabled())
        {
            // Short dashed baseline and a stationary registration mark. Draw
            // both orientations in screen space so small ticks stay one pixel.
            const auto tick = [&] (float offset, float size)
            {
                if (horizontal) g.drawLine (cx + offset, cy - size, cx + offset, cy + size, 1.f);
                else            g.drawLine (cx - size, cy + offset, cx + size, cy + offset, 1.f);
            };
            const auto axis = horizontal ? juce::Line<float> (cx - halfSpan, cy, cx + halfSpan, cy)
                                         : juce::Line<float> (cx, cy - halfSpan, cx, cy + halfSpan);
            const float dash[] { 3.f, 3.f };
            g.setColour (col.withAlpha (.63f * alpha));
            g.drawDashedLine (axis, dash, 2, 1.f);
            const auto n = juce::jlimit (2, juce::jmax (2, (int) (halfSpan * .5f)), subTicks);
            for (int i = 1; i < n; ++i)
                tick ((2.f * i / n - 1.f) * halfSpan, 1.75f);
            g.setColour (col.withAlpha (.92f * alpha));
            tick (-halfSpan, 5.f);
            tick (halfSpan, 5.f);
            g.setColour (PinkXP::Paper::accent().withAlpha (alpha));
            g.fillRect (cx - 1.75f, cy - 1.75f, 3.5f, 3.5f);
            return;
        }
        const float jaw = 5.5f;
        g.setColour (col.withAlpha (0.92f * alpha));
        if (horizontal)
        {
            const float xL = cx - halfSpan;
            const float xR = cx + halfSpan;
            g.drawLine (xL, cy - jaw, xL, cy + jaw, 1.25f);
            g.drawLine (xL, cy - jaw, xL + 3.5f, cy - jaw, 1.15f);
            g.drawLine (xL, cy + jaw, xL + 3.5f, cy + jaw, 1.15f);

            g.drawLine (xR, cy - jaw, xR, cy + jaw, 1.25f);
            g.drawLine (xR - 3.5f, cy - jaw, xR, cy - jaw, 1.15f);
            g.drawLine (xR - 3.5f, cy + jaw, xR, cy + jaw, 1.15f);

            g.setColour (col.withAlpha (0.48f * alpha));
            g.drawLine (xL + 2.0f, cy, xR - 2.0f, cy, 0.85f);
            const int n = juce::jmax (2, subTicks);
            for (int i = 1; i < n; ++i)
            {
                const float tx = xL + (xR - xL) * ((float) i / (float) n);
                const float th = ((i * 2 == n) ? 3.4f : 1.9f);
                g.drawLine (tx, cy - th, tx, cy + th, 0.85f);
            }
        }
        else
        {
            const float yT = cy - halfSpan;
            const float yB = cy + halfSpan;
            g.drawLine (cx - jaw, yT, cx + jaw, yT, 1.25f);
            g.drawLine (cx - jaw, yT, cx - jaw, yT + 3.5f, 1.15f);
            g.drawLine (cx + jaw, yT, cx + jaw, yT + 3.5f, 1.15f);

            g.drawLine (cx - jaw, yB, cx + jaw, yB, 1.25f);
            g.drawLine (cx - jaw, yB - 3.5f, cx - jaw, yB, 1.15f);
            g.drawLine (cx + jaw, yB - 3.5f, cx + jaw, yB, 1.15f);

            g.setColour (col.withAlpha (0.48f * alpha));
            g.drawLine (cx, yT + 2.0f, cx, yB - 2.0f, 0.85f);
            const int n = juce::jmax (2, subTicks);
            for (int i = 1; i < n; ++i)
            {
                const float ty = yT + (yB - yT) * ((float) i / (float) n);
                const float tw = ((i * 2 == n) ? 3.4f : 1.9f);
                g.drawLine (cx - tw, ty, cx + tw, ty, 0.85f);
            }
        }
    }

    inline void drawModernDampedArc (juce::Graphics& g, float cx, float cy, float radius,
                                     float startAngleRad, float endAngleRad,
                                     juce::Colour col, float alpha, float strokeW = 1.15f)
    {
        if (alpha <= 0.01f || radius <= 1.0f || std::abs (endAngleRad - startAngleRad) < 0.02f)
            return;
        juce::Path arc;
        arc.addCentredArc (cx, cy, radius, radius, 0.0f, startAngleRad, endAngleRad, true);
        g.setColour (col.withAlpha (alpha));
        g.strokePath (arc, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    inline void drawModernReticle (juce::Graphics& g, float cx, float cy, float radius,
                                   juce::Colour col, float alpha)
    {
        if (alpha <= 0.01f || radius <= 1.5f)
            return;
        if (PinkXP::Paper::enabled())
        {
            const float gap = juce::jmax (radius, 3.f);
            g.setColour (col.withAlpha (.8f * alpha));
            g.drawLine (cx - gap - 3.f, cy, cx - gap, cy);
            g.drawLine (cx + gap, cy, cx + gap + 3.f, cy);
            g.drawLine (cx, cy - gap - 3.f, cx, cy - gap);
            g.drawLine (cx, cy + gap, cx, cy + gap + 3.f);
            g.setColour (PinkXP::Paper::accent().withAlpha (alpha));
            g.fillEllipse (cx - 1.75f, cy - 1.75f, 3.5f, 3.5f);
            return;
        }
        g.setColour (col.withAlpha (0.85f * alpha));
        g.drawEllipse (cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, 1.1f);
        const float g0 = radius + 2.0f;
        const float g1 = radius + 6.0f;
        g.drawLine (cx - g1, cy, cx - g0, cy, 1.0f);
        g.drawLine (cx + g0, cy, cx + g1, cy, 1.0f);
        g.drawLine (cx, cy - g1, cx, cy - g0, 1.0f);
        g.drawLine (cx, cy + g0, cx, cy + g1, 1.0f);
        g.fillEllipse (cx - 1.4f, cy - 1.4f, 2.8f, 2.8f);
    }

    // ==========================================================
    // 3) SkinId::glass —— Refractive Crystal & Buoyant Bubbles
    // ==========================================================
    inline void stepBuoyantBubble (float& x, float& y, float& vx, float& vy,
                                   float phase, float age, float dt,
                                   float riseAccel = -140.0f, float swayAmp = 26.0f) noexcept
    {
        // Surface tension absorbs the initial impulse. Smaller beads then drift
        // to their terminal rise speed, without discontinuities at low frame rates.
        const float drift = std::sin (phase + age * 5.2f)
                          + .28f * std::sin (phase * 2.f - age * 8.3f);
        const float impulse = juce::jlimit (0.f, 1.f, age * 5.f);
        vy += riseAccel * (.68f + .32f * impulse) * dt;
        vx *= std::exp (-2.8f * dt);
        vy *= std::exp (-1.45f * dt);
        x += (vx + drift * swayAmp * (.46f + .54f * impulse)) * dt;
        y += vy * dt;
    }

    inline void drawGlassCausticRing (juce::Graphics& g, float cx, float cy,
                                      float rx, float ry, float angleRad,
                                      juce::Colour col, float alpha)
    {
        if (alpha <= .01f || rx <= 1.f || ry <= 1.f) return;
        const float a = juce::jmin (alpha, 1.f);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::rotation (angleRad).translated (cx, cy));
        const auto ice = col.interpolatedWith (juce::Colours::white, .74f);
        const auto blue = PinkXP::accent2.interpolatedWith (col, .32f);
        juce::ColourGradient rim (ice.withAlpha (a), -.78f * rx, -.72f * ry,
                                  blue.withAlpha (a * .88f), .78f * rx, .72f * ry, false);
        rim.addColour (.23, col.withAlpha (a * .68f));
        rim.addColour (.5, blue.withAlpha (a * .19f));
        rim.addColour (.81, juce::Colours::white.withAlpha (a * .93f));
        g.setGradientFill (rim);
        g.drawEllipse (-rx, -ry, rx * 2.f, ry * 2.f, 1.45f);
        if (juce::jmin (rx, ry) < 6.f) return;
        juce::Path arcs;
        arcs.addCentredArc (0.f, 0.f, rx - 2.45f, ry - 2.45f, 0.f, -1.66f, -.19f, true);
        arcs.addCentredArc (0.f, 0.f, rx - 1.75f, ry - 1.75f, 0.f, 1.8f, 3.25f, true);
        g.strokePath (arcs, juce::PathStrokeType (.84f, juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
    }

    inline void drawGlassBuoyantBubble (juce::Graphics& g, float cx, float cy, float radius,
                                        juce::Colour tintCol, float alpha)
    {
        if (alpha <= .01f || radius <= 1.f) return;
        const float a = juce::jmin (alpha, 1.f);
        const float r = juce::jmax (1.8f, radius);
        const auto orb = juce::Rectangle<float> (2.f * r, 2.f * r).withCentre ({ cx, cy });
        const auto ice = juce::Colours::white.interpolatedWith (tintCol, .19f);
        if (r < 3.f)
        {
            g.setColour (tintCol.withAlpha (.67f * a));
            g.fillEllipse (orb);
            g.setColour (ice.withAlpha (a));
            g.fillEllipse (cx - .64f * r, cy - .69f * r, 1.6f, 1.6f);
            return;
        }
        juce::ColourGradient body (ice.withAlpha (.07f * a), cx - r * .12f, cy - r * .12f,
                                   tintCol.withAlpha (.64f * a), cx + r, cy, true);
        body.addColour (.54, tintCol.withAlpha (.14f * a));
        body.addColour (.78, PinkXP::accent2.withAlpha (.46f * a));
        g.setGradientFill (body);
        g.fillEllipse (orb);
        g.setColour (ice.withAlpha (.59f * a));
        g.drawEllipse (orb.reduced (.32f), .85f);
        juce::Path crescent;
        crescent.addCentredArc (cx, cy, r * .72f, r * .72f, 0.f, -1.43f, -.21f, true);
        if (r > 4.f)
            crescent.addCentredArc (cx, cy, r * .74f, r * .74f, 0.f, 2.13f, 3.16f, true);
        g.setColour (juce::Colours::white.withAlpha (.93f * a));
        g.strokePath (crescent, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
    }

    inline void drawGlassPrismEdge (juce::Graphics& g, juce::Point<float> p0, juce::Point<float> p1,
                                    juce::Colour colA, juce::Colour colB, float alpha, float dispersionPx = 1.35f)
    {
        const auto delta = p1 - p0;
        const float len = delta.getDistanceFromOrigin();
        if (alpha <= .01f || len < .5f) return;
        const float a = juce::jmin (1.f, alpha);
        const auto offset = juce::Point<float> (-delta.y, delta.x) * (dispersionPx / len);
        if (len > 4.f)
        {
            g.setColour (colB.withAlpha (.32f * a));
            g.drawLine ({ p0 + offset, p1 + offset * .28f }, 1.2f);
        }
        juce::ColourGradient caustic (colA.withAlpha (.66f * a), p0.x, p0.y,
                                      colB.withAlpha (.45f * a), p1.x, p1.y, false);
        caustic.addColour (.33, juce::Colours::white.withAlpha (.97f * a));
        caustic.addColour (.76, colB.interpolatedWith (juce::Colours::white, .48f).withAlpha (.75f * a));
        g.setGradientFill (caustic);
        g.drawLine ({ p0 - offset * .36f, p1 }, 1.48f);
    }

    // ==========================================================
    // 4) SkinId::neon —— True Synthwave / Bent Neon Glass Tube /
    //                    Tron Lightcycle Ribbon / Cyberpunk Holo-HUD
    //    (Zero jagged electric lightning bolts or random zigzags!)
    // ==========================================================
    inline void drawNeonTubePath (juce::Graphics& g, const juce::Path& path,
                                  juce::Colour colA, juce::Colour colB,
                                  float alpha, float widthScale = 1.0f)
    {
        if (alpha <= 0.01f || path.isEmpty())
            return;
        const juce::PathStrokeType haloStroke (5.2f * widthScale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        const juce::PathStrokeType midStroke  (2.2f * widthScale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        const juce::PathStrokeType coreStroke (0.92f * widthScale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        g.setColour (colA.interpolatedWith (colB, 0.35f).withAlpha (0.24f * alpha));
        g.strokePath (path, haloStroke);
        g.setColour (colA.withAlpha (0.88f * alpha));
        g.strokePath (path, midStroke);
        g.setColour (juce::Colours::white.withAlpha (0.96f * alpha));
        g.strokePath (path, coreStroke);
    }

    inline void drawNeonGlassTube (juce::Graphics& g, juce::Point<float> p0, juce::Point<float> p1,
                                   juce::Colour colA, juce::Colour colB,
                                   float alpha, float widthScale = 1.0f)
    {
        if (alpha <= 0.01f)
            return;
        juce::Path tube;
        tube.startNewSubPath (p0);
        tube.lineTo (p1);
        drawNeonTubePath (g, tube, colA, colB, alpha, widthScale);
    }

    inline void drawNeonPlasmaRail (juce::Graphics& g, juce::Point<float> p0, juce::Point<float> p1,
                                    juce::Colour outerCol, float alpha, float widthScale = 1.0f)
    {
        drawNeonGlassTube (g, p0, p1, outerCol, outerCol, alpha, widthScale);
    }

    inline void drawNeonTubeRing (juce::Graphics& g, float cx, float cy, float rx, float ry,
                                  float rotRad, juce::Colour colA, juce::Colour colB,
                                  float alpha, float widthScale = 1.0f)
    {
        if (alpha <= 0.01f || rx <= 1.5f || ry <= 1.5f)
            return;
        // Dual opposing bent neon sign tubes with clean electrode end-gaps
        juce::Path arcA, arcB;
        arcA.addCentredArc (0.0f, 0.0f, rx, ry, 0.0f, 0.22f, juce::MathConstants<float>::pi - 0.22f, true);
        arcB.addCentredArc (0.0f, 0.0f, rx, ry, 0.0f, juce::MathConstants<float>::pi + 0.22f,
                            juce::MathConstants<float>::twoPi - 0.22f, true);
        const auto xf = juce::AffineTransform::rotation (rotRad).translated (cx, cy);
        arcA.applyTransform (xf);
        arcB.applyTransform (xf);

        drawNeonTubePath (g, arcA, colA, colB, alpha, widthScale);
        drawNeonTubePath (g, arcB, colB, colA, alpha, widthScale);
    }

    inline void drawNeonCoreGlow (juce::Graphics& g, float cx, float cy, float radius,
                                  juce::Colour col, float alpha)
    {
        if (alpha <= 0.01f || radius <= 0.5f)
            return;
        const float r = juce::jmax (1.6f, radius);
        juce::Path diamond;
        diamond.startNewSubPath (cx, cy - r * 1.35f);
        diamond.lineTo (cx + r * 1.35f, cy);
        diamond.lineTo (cx, cy + r * 1.35f);
        diamond.lineTo (cx - r * 1.35f, cy);
        diamond.closeSubPath();

        g.setColour (col.withAlpha (0.28f * alpha));
        g.fillEllipse (cx - r * 2.0f, cy - r * 2.0f, r * 4.0f, r * 4.0f);
        g.setColour (col.withAlpha (0.88f * alpha));
        g.fillPath (diamond);
        g.setColour (juce::Colours::white.withAlpha (0.98f * alpha));
        g.fillEllipse (cx - r * 0.46f, cy - r * 0.46f, r * 0.92f, r * 0.92f);
    }

    inline void drawNeonLightRibbon (juce::Graphics& g, const juce::Point<float>* pts, int count,
                                     juce::Colour colA, juce::Colour colB,
                                     float alpha, float maxHalfWidth = 4.2f)
    {
        if (alpha <= 0.01f || pts == nullptr || count < 2)
            return;
        // Sleek Tron lightcycle tapered ribbon + glowing spine + diamond runner head
        for (int i = 0; i + 1 < count; ++i)
        {
            const float u0 = 1.0f - (float) i / (float) juce::jmax (1, count - 1);
            const float u1 = 1.0f - (float) (i + 1) / (float) juce::jmax (1, count - 1);
            const auto& a = pts[i];
            const auto& b = pts[i + 1];
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float len = std::hypot (dx, dy);
            if (len < 0.35f)
                continue;
            const float nx = -dy / len;
            const float ny =  dx / len;
            const float w0 = maxHalfWidth * u0;
            const float w1 = maxHalfWidth * u1;

            juce::Path seg;
            seg.startNewSubPath (a.x + nx * w0, a.y + ny * w0);
            seg.lineTo (b.x + nx * w1, b.y + ny * w1);
            seg.lineTo (b.x - nx * w1, b.y - ny * w1);
            seg.lineTo (a.x - nx * w0, a.y - ny * w0);
            seg.closeSubPath();

            const auto segCol = colA.interpolatedWith (colB, 1.0f - u0);
            g.setColour (segCol.withAlpha (0.28f * u0 * alpha));
            g.fillPath (seg);
            g.setColour (segCol.withAlpha (0.86f * u0 * alpha));
            g.drawLine (a.x, a.y, b.x, b.y, 1.65f * u0 + 0.45f);
            g.setColour (juce::Colours::white.withAlpha (0.94f * u0 * alpha));
            g.drawLine (a.x, a.y, b.x, b.y, 0.78f);
        }
        drawNeonCoreGlow (g, pts[0].x, pts[0].y, 3.4f, colA, alpha);
    }

    inline void drawNeonChevronPair (juce::Graphics& g, float cx, float cy, float span,
                                     float dirAngleRad, juce::Colour colA, juce::Colour colB, float alpha)
    {
        if (alpha <= 0.01f || span < 2.0f)
            return;
        const float cs = std::cos (dirAngleRad);
        const float sn = std::sin (dirAngleRad);
        const float arm = juce::jlimit (3.5f, 10.0f, span * 0.34f);

        auto drawOne = [&] (float offset, float sign, juce::Colour col)
        {
            const float tipX = cx + cs * offset * sign;
            const float tipY = cy + sn * offset * sign;
            const float backX = tipX - cs * arm * sign;
            const float backY = tipY - sn * arm * sign;
            const float px = -sn * arm * 0.88f;
            const float py =  cs * arm * 0.88f;

            juce::Path chev;
            chev.startNewSubPath (backX + px, backY + py);
            chev.lineTo (tipX, tipY);
            chev.lineTo (backX - px, backY - py);
            drawNeonTubePath (g, chev, col, colB, alpha, 0.78f);
        };

        drawOne (span,  1.0f, colA);
        drawOne (span + arm * 0.9f, 1.0f, colB);
        drawOne (span, -1.0f, colA);
        drawOne (span + arm * 0.9f, -1.0f, colB);
    }

    inline void drawNeonHoloBrackets (juce::Graphics& g, juce::Rectangle<float> box, float cornerLen,
                                      juce::Colour colA, juce::Colour colB, float alpha)
    {
        if (alpha <= 0.01f || box.getWidth() < 6.0f || box.getHeight() < 6.0f)
            return;
        const float L = juce::jlimit (3.0f, juce::jmin (box.getWidth(), box.getHeight()) * 0.38f, cornerLen);
        const float ch = juce::jmin (4.5f, L * 0.42f);

        auto makeBracket = [&] (float x, float y, float sx, float sy)
        {
            juce::Path p;
            p.startNewSubPath (x, y + sy * L);
            p.lineTo (x, y + sy * ch);
            p.lineTo (x + sx * ch, y);
            p.lineTo (x + sx * L, y);
            return p;
        };

        drawNeonTubePath (g, makeBracket (box.getX(),     box.getY(),      1.0f,  1.0f), colA, colB, alpha, 0.75f);
        drawNeonTubePath (g, makeBracket (box.getRight(), box.getY(),     -1.0f,  1.0f), colB, colA, alpha, 0.75f);
        drawNeonTubePath (g, makeBracket (box.getX(),     box.getBottom(), 1.0f, -1.0f), colB, colA, alpha, 0.75f);
        drawNeonTubePath (g, makeBracket (box.getRight(), box.getBottom(),-1.0f, -1.0f), colA, colB, alpha, 0.75f);
    }

    inline void drawNeonSynthHorizonGrid (juce::Graphics& g, juce::Rectangle<float> area,
                                          juce::Point<float> vanishPt, float scrollPhase01,
                                          juce::Colour colA, juce::Colour colB, float alpha)
    {
        if (alpha <= 0.01f || area.getWidth() < 12.0f || area.getHeight() < 10.0f)
            return;
        const float hy = juce::jlimit (area.getY() + 3.0f, area.getBottom() - 4.0f, vanishPt.y);
        const float vx = juce::jlimit (area.getX() + 3.0f, area.getRight() - 3.0f, vanishPt.x);
        const float bot = area.getBottom();
        const float spanY = juce::jmax (4.0f, bot - hy);

        // Horizon neon glass bar
        drawNeonGlassTube (g, { area.getX(), hy }, { area.getRight(), hy }, colB, colA, alpha * 0.82f, 0.80f);

        // Outrun perspective radial lanes
        g.setColour (colA.withAlpha (0.46f * alpha));
        for (int i = -3; i <= 3; ++i)
        {
            const float bx = vx + (float) i * (area.getWidth() * 0.22f);
            const float cx = juce::jlimit (area.getX(), area.getRight(), bx);
            g.drawLine (vx, hy, cx, bot, 1.05f);
        }

        // Receding foreshortened horizontal scan rails
        const float ph = scrollPhase01 - std::floor (scrollPhase01);
        for (int r = 0; r < 4; ++r)
        {
            const float u = ((float) r + ph) * 0.25f;
            const float y = hy + spanY * (u * u);
            const float ra = alpha * (0.28f + 0.56f * u);
            g.setColour (((r & 1) ? colB : colA).withAlpha (ra));
            g.drawLine (area.getX(), y, area.getRight(), y, 1.0f + 0.6f * u);
        }
    }

    // ==========================================================
    // 5) SkinId::crt —— Vintage Tektronix Phosphor Vector Scope
    // ==========================================================
    inline float crtPhosphorDecay (float elapsed, float tau = 0.28f) noexcept
    {
        if (elapsed <= 0.0f)
            return 1.0f;
        return std::exp (-elapsed / juce::jmax (0.02f, tau));
    }

    inline void drawCrtPhosphorSweep (juce::Graphics& g, juce::Point<float> origin,
                                      juce::Point<float> tip, juce::Point<float> trailingTip,
                                      juce::Colour phosphorCol, float alpha)
    {
        if (alpha <= 0.01f)
            return;
        juce::Path wedge;
        wedge.startNewSubPath (origin);
        wedge.lineTo (trailingTip);
        wedge.lineTo (tip);
        wedge.closeSubPath();
        g.setColour (phosphorCol.withAlpha (0.18f * alpha));
        g.fillPath (wedge);

        g.setColour (phosphorCol.withAlpha (0.88f * alpha));
        g.drawLine (origin.x, origin.y, tip.x, tip.y, 1.3f);

        g.setColour (phosphorCol.withAlpha (0.40f * alpha));
        g.fillEllipse (tip.x - 4.0f, tip.y - 4.0f, 8.0f, 8.0f);
        g.setColour (PinkXP::hl.withAlpha (0.96f * alpha));
        g.fillRect (static_cast<int> (std::lround (tip.x)) - 1,
                    static_cast<int> (std::lround (tip.y)) - 1, 3, 3);
    }

    inline void drawCrtScanlineBar (juce::Graphics& g, juce::Rectangle<float> r,
                                    juce::Colour phosphorCol, float alpha, int pitchPx = 2)
    {
        if (alpha <= 0.01f || r.isEmpty())
            return;
        const int pitch = juce::jmax (2, pitchPx);
        const int x  = static_cast<int> (std::floor (r.getX()));
        const int w  = juce::jmax (1, static_cast<int> (std::ceil (r.getWidth())));
        const int y0 = static_cast<int> (std::floor (r.getY()));
        const int y1 = static_cast<int> (std::ceil (r.getBottom()));

        g.setColour (phosphorCol.withAlpha (0.18f * alpha));
        g.fillRect (x, y0, w, juce::jmax (1, y1 - y0));

        g.setColour (phosphorCol.withAlpha (0.88f * alpha));
        int count = 0;
        for (int y = y0; y < y1 && count < 180; y += pitch, ++count)
            g.fillRect (x, y, w, 1);
    }

    inline void drawCrtGraticule (juce::Graphics& g, float cx, float cy, float halfExtent,
                                  juce::Colour phosphorCol, float alpha, int subdivs = 4)
    {
        if (alpha <= 0.01f || halfExtent < 3.0f)
            return;
        const float ix = std::round (cx) + 0.5f;
        const float iy = std::round (cy) + 0.5f;
        g.setColour (phosphorCol.withAlpha (0.84f * alpha));
        g.drawLine (ix - halfExtent, iy, ix + halfExtent, iy, 1.0f);
        g.drawLine (ix, iy - halfExtent, ix, iy + halfExtent, 1.0f);

        const int n = juce::jmax (2, subdivs);
        for (int i = -n; i <= n; ++i)
        {
            if (i == 0)
                continue;
            const float off = halfExtent * ((float) i / (float) n);
            const float tick = ((i & 1) == 0) ? 3.2f : 1.8f;
            g.drawLine (ix + off, iy - tick, ix + off, iy + tick, 1.0f);
            g.drawLine (ix - tick, iy + off, ix + tick, iy + off, 1.0f);
        }
    }

    // ==========================================================
    // Skin-Polymorphic Convenience Dispatchers (Guaranteed 6-Way Geometry)
    // ==========================================================
    inline void drawSkinNode (juce::Graphics& g, ToySkin skin, float x, float y, float radius,
                              juce::Colour col, float alpha, float angleRad = 0.0f)
    {
        if (alpha <= 0.01f)
            return;
        switch (skin)
        {
            case ToySkin::pinkXP:
                drawPixelHudPip (g, x, y, col, PinkXP::ink, alpha, juce::jmax (2, juce::roundToInt (radius * 0.75f)));
                break;
            case ToySkin::chrome:
                drawChromeBallBearing (g, x, y, radius * 1.05f, col, alpha);
                drawChromeStarGlint (g, x - radius * 0.35f, y - radius * 0.35f, radius * 1.35f, angleRad, col, alpha * 0.85f);
                break;
            case ToySkin::modern:
                drawModernReticle (g, x, y, radius * 1.15f, col, alpha);
                break;
            case ToySkin::glass:
                drawGlassBuoyantBubble (g, x, y, radius * 1.25f, col, alpha);
                break;
            case ToySkin::neon:
                drawNeonCoreGlow (g, x, y, radius * 1.1f, col, alpha);
                break;
            case ToySkin::crt:
                drawCrtGraticule (g, x, y, radius * 2.2f, col, alpha, 3);
                break;
        }
    }

    inline void drawSkinShockRing (juce::Graphics& g, ToySkin skin, float cx, float cy, float radius,
                                   juce::Colour colA, juce::Colour colB, float alpha, float angleRad = 0.0f)
    {
        if (alpha <= 0.01f || radius <= 1.5f)
            return;
        switch (skin)
        {
            case ToySkin::pinkXP:
                drawPixelBresenhamOctagon (g, cx, cy, radius, colA, alpha, 2);
                break;
            case ToySkin::chrome:
                drawChromeBevelShutter (g, { cx - radius, cy - radius, radius * 2.0f, radius * 2.0f },
                                        radius * 0.36f, colA, alpha);
                break;
            case ToySkin::modern:
                if (PinkXP::Paper::enabled())
                {
                    drawModernVernierCaliper (g, cx, cy, radius, true, colA, alpha, 8);
                    break;
                }
                drawModernDampedArc (g, cx, cy, radius, angleRad, angleRad + 2.35f, colA, alpha, 1.25f);
                drawModernDampedArc (g, cx, cy, radius, angleRad + 3.14159f, angleRad + 5.49f, colB, alpha * 0.85f, 1.10f);
                break;
            case ToySkin::glass:
                drawGlassCausticRing (g, cx, cy, radius * 1.12f, radius * 0.78f, angleRad * 0.6f, colA, alpha);
                break;
            case ToySkin::neon:
                drawNeonTubeRing (g, cx, cy, radius, radius, angleRad, colA, colB, alpha, 0.88f);
                if (radius > 6.f)
                    drawNeonTubeRing (g, cx, cy, radius * .67f, radius * .67f, angleRad + 1.2f,
                                      colB, colA, alpha * .51f, .68f);
                break;
            case ToySkin::crt:
                g.setColour (colA.withAlpha (0.72f * alpha));
                g.drawEllipse (cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, 1.05f);
                drawCrtGraticule (g, cx, cy, radius, colA, alpha * 0.78f, 4);
                break;
        }
    }

    inline void drawSkinSegment (juce::Graphics& g, ToySkin skin,
                                 juce::Point<float> p0, juce::Point<float> p1,
                                 juce::Colour colA, juce::Colour colB, float alpha, uint32_t /*seed*/ = 0u)
    {
        if (alpha <= 0.01f)
            return;
        switch (skin)
        {
            case ToySkin::pinkXP:
                drawPixelBresenhamLine (g, p0, p1, colA, alpha, 2);
                break;
            case ToySkin::chrome:
                drawChromeBlade (g, p0, p1, 2.2f, colA, alpha);
                break;
            case ToySkin::modern:
                g.setColour (colA.withAlpha (0.92f * alpha));
                g.drawLine (p0.x, p0.y, p1.x, p1.y, 1.15f);
                break;
            case ToySkin::glass:
                drawGlassPrismEdge (g, p0, p1, colA, colB, alpha, 1.35f);
                break;
            case ToySkin::neon:
                drawNeonGlassTube (g, p0, p1, colA, colB, alpha, 0.86f);
                break;
            case ToySkin::crt:
                drawCrtPhosphorSweep (g, p0, p1,
                                      { p1.x - (p1.y - p0.y) * 0.16f, p1.y + (p1.x - p0.x) * 0.16f },
                                      colA, alpha);
                break;
        }
    }
} // namespace y2ktoy
