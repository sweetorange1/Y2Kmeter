#pragma once
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumDolphin.h"

#include <array>
#include <cmath>
#include <vector>

// Unified full-canvas theme-exclusive visuals for WovenScopeModule.
// Shared triangle geometry drives OpenGL (2x SSAA), CPU fallback, and offline export.
// Every one of the 18 themes blends seamlessly across the entire canvas with the real
// WovenScope (scrolling history + draggable splitX seam + braided live strands),
// directly driven by live stereo waveform, scrolling history peaks, 3-band RMS,
// and punchy transient beat impulses.
namespace y2k::loom
{
using Pt  = juce::Point<float>;
using Ink = juce::Colour;
using Box = juce::Rectangle<float>;

constexpr float pi  = juce::MathConstants<float>::pi;
constexpr float tau = pi * 2.0f;

struct Scene
{
    std::vector<float>& mesh;
    Box   clip;
    Ink   bg, ink, A, B, C;
    float time       = 0.0f;
    float low        = 0.0f;
    float mid        = 0.0f;
    float high       = 0.0f;
    float lowHit     = 0.0f;
    float midHit     = 0.0f;
    float highHit    = 0.0f;
    float envL       = 0.0f;
    float envR       = 0.0f;
    float stereoW    = 0.0f;
    float activity   = 0.0f;
    float pitchNorm  = 0.5f;
    float pitchConf  = 0.0f;
    float glow       = 0.0f;
    float width      = 1.8f;
    float splitU     = 0.5f;
    float horizonV   = 0.58f;
    float scopeMidV  = 0.79f;
    bool  mirror     = false;
    bool  bare       = false;

    std::array<float, 128> waveL    {};
    std::array<float, 128> waveR    {};
    std::array<float, 64>  histPeak {};
    std::array<float, 64>  histRms  {};

    // Logical 410 x 196 scene space mapped to full canvas clip.
    float sx       = juce::jmax (1.0e-4f, clip.getWidth()  / 410.0f);
    float sy       = juce::jmax (1.0e-4f, clip.getHeight() / 196.0f);
    float unit     = juce::jmin (sx, sy);
    float seamX    = juce::jlimit (40.0f, 370.0f, splitU * 410.0f);
    float horizonY = juce::jlimit (56.0f, 148.0f, horizonV * 196.0f);
    float scopeY   = juce::jlimit (80.0f, 184.0f, scopeMidV * 196.0f);

    static float clamp01 (float v) noexcept { return juce::jlimit (0.0f, 1.0f, v); }
    static float lerp    (float a, float b, float t) noexcept { return a + (b - a) * t; }
    static float frac    (float x) noexcept { return x - std::floor (x); }
    static Ink   mix     (Ink a, Ink b, float s) noexcept { return a.interpolatedWith (b, clamp01 (s)); }
    static Pt    ray     (float a) noexcept { return { std::cos (a), std::sin (a) }; }

    // Screen mapping helpers.
    Pt pt (Pt v) const noexcept { return { clip.getX() + v.x * sx, clip.getY() + v.y * sy }; }

    // Aspect-preserving offset around `centre` so circular/emblematic heroes never stretch.
    Pt iso (Pt centre, float dx, float dy) const noexcept
    {
        return centre + Pt (dx * unit / sx, dy * unit / sy);
    }

    Pt circle (Pt centre, float r, float angle) const noexcept
    {
        return iso (centre, std::cos (angle) * r, std::sin (angle) * r);
    }

    // Real-time audio samplers (0..1 across x).
    float sampleWaveL (float u) const noexcept
    {
        const float f = clamp01 (u) * 127.0f;
        const int   i = juce::jmin (126, (int) f);
        return lerp (waveL[(size_t) i], waveL[(size_t) (i + 1)], f - (float) i);
    }

    float sampleWaveR (float u) const noexcept
    {
        const float f = clamp01 (u) * 127.0f;
        const int   i = juce::jmin (126, (int) f);
        return lerp (waveR[(size_t) i], waveR[(size_t) (i + 1)], f - (float) i);
    }

    float sampleWaveMono (float u) const noexcept
    {
        return 0.5f * (sampleWaveL (u) + sampleWaveR (u));
    }

    float sampleWaveAbsDynamic (float u) const noexcept
    {
        // Preserve authentic waveform peaks & troughs (avoid washing out into a flat bar).
        const float wL = std::abs (sampleWaveL (u));
        const float wR = std::abs (sampleWaveR (u));
        const float raw = juce::jmax (wL, wR);
        const float n1  = std::abs (sampleWaveMono (u - 0.008f));
        const float n2  = std::abs (sampleWaveMono (u + 0.008f));
        const float env = clamp01 (0.64f * raw + 0.18f * (n1 + n2));
        return std::pow (env, 1.18f);
    }

    float sampleHistPeak (float u) const noexcept
    {
        const float f = clamp01 (u) * 63.0f;
        const int   i = juce::jmin (62, (int) f);
        return lerp (histPeak[(size_t) i], histPeak[(size_t) (i + 1)], f - (float) i);
    }

    float sampleHistRms (float u) const noexcept
    {
        const float f = clamp01 (u) * 63.0f;
        const int   i = juce::jmin (62, (int) f);
        return lerp (histRms[(size_t) i], histRms[(size_t) (i + 1)], f - (float) i);
    }

    // Dynamic left-to-right horizon heightfield driven by real History on the history side
    // and dynamic live waveform peaks on the scope side (with natural edge taper and seam energy).
    float sampleHorizonAmp (float u) const noexcept
    {
        const float sU = juce::jlimit (0.18f, 0.82f, splitU);
        const bool inHist = (! mirror) ? (u <= sU) : (u >= sU);
        if (inHist)
        {
            const float hu = (! mirror) ? (u / sU) : ((u - sU) / juce::jmax (0.05f, 1.0f - sU));
            return clamp01 (0.76f * sampleHistPeak (hu) + 0.24f * sampleHistRms (hu));
        }
        const float su = (! mirror) ? ((u - sU) / juce::jmax (0.05f, 1.0f - sU)) : (1.0f - u / sU);
        const float wv = sampleWaveAbsDynamic (su);
        // Sculpt gentle musical arch from seam (bass-weighted) toward outer edge (treble-weighted)
        const float arch = lerp (0.95f + 0.20f * low, 0.42f + 0.55f * high, su);
        return clamp01 (wv * arch + 0.14f * lowHit * (1.0f - su));
    }

    // ---- Low-level clipped primitives ----
    void tri (Pt a, Pt b, Pt c, Ink col)
    {
        if (col.getFloatAlpha() <= 0.002f) return;
        lab::appendClippedTri (mesh, lab::makeColorVert (a.x, a.y, col),
                                     lab::makeColorVert (b.x, b.y, col),
                                     lab::makeColorVert (c.x, c.y, col), clip);
    }

    void face (Pt a, Pt b, Pt c, Ink col) { tri (pt (a), pt (b), pt (c), col); }

    void quad (Pt a, Pt b, Pt c, Pt d, Ink col)
    {
        if (col.getFloatAlpha() <= 0.002f) return;
        const auto pa = pt (a), pb = pt (b), pc = pt (c), pd = pt (d);
        tri (pa, pb, pc, col);
        tri (pa, pc, pd, col);
    }

    void gradQuadV (Pt tl, Pt tr, Pt br, Pt bl, Ink topCol, Ink botCol)
    {
        if (topCol.getFloatAlpha() <= 0.002f && botCol.getFloatAlpha() <= 0.002f) return;
        const auto p0 = pt (tl), p1 = pt (tr), p2 = pt (br), p3 = pt (bl);
        const auto v0 = lab::makeColorVert (p0.x, p0.y, topCol);
        const auto v1 = lab::makeColorVert (p1.x, p1.y, topCol);
        const auto v2 = lab::makeColorVert (p2.x, p2.y, botCol);
        const auto v3 = lab::makeColorVert (p3.x, p3.y, botCol);
        lab::appendClippedTri (mesh, v0, v1, v2, clip);
        lab::appendClippedTri (mesh, v0, v2, v3, clip);
    }

    void rect (float x, float y, float w, float h, Ink col)
    {
        if (w <= 0.0f || h <= 0.0f || col.getFloatAlpha() <= 0.002f) return;
        const auto p = pt ({ x, y });
        lab::appendClippedQuad (mesh, { p.x, p.y, w * sx, h * sy }, clip, col);
    }

    void gradRectV (float x, float y, float w, float h, Ink topCol, Ink botCol)
    {
        if (w <= 0.0f || h <= 0.0f) return;
        const auto p = pt ({ x, y });
        lab::appendClippedGradQuadV (mesh, { p.x, p.y, w * sx, h * sy }, clip, topCol, botCol);
    }

    void isoRect (Pt centre, float dx, float dy, float w, float h, Ink col)
    {
        if (w <= 0.0f || h <= 0.0f || col.getFloatAlpha() <= 0.002f) return;
        const auto p0 = pt (iso (centre, dx, dy));
        lab::appendClippedQuad (mesh, { p0.x, p0.y, w * unit, h * unit }, clip, col);
    }

    void line (Pt a, Pt b, float w, Ink col)
    {
        if (col.getFloatAlpha() <= 0.002f) return;
        const auto u = pt (a), v = pt (b);
        lab::appendClippedLine (mesh, u.x, u.y, v.x, v.y, juce::jmax (0.35f, w * unit * 0.5f), col, clip);
    }

    void dot (Pt pos, float r, Ink col, float stroke = 0.0f, int segs = 0)
    {
        if (r <= 0.1f || col.getFloatAlpha() <= 0.002f) return;
        const auto q = pt (pos);
        const int n = segs > 0 ? segs : (r > 24.0f ? 42 : (r > 10.0f ? 28 : 16));
        if (stroke > 0.0f)
            lab::appendClippedCircleOutline (mesh, q.x, q.y, r * unit, juce::jmax (0.65f, stroke * unit), col, clip, n);
        else
            lab::appendClippedDisc (mesh, q.x, q.y, r * unit, col, clip, n);
    }

    void arc (Pt pos, float rInner, float rOuter, float a0, float a1, int segs, Ink colIn, Ink colOut)
    {
        if (rOuter <= rInner + 0.1f) return;
        const auto q = pt (pos);
        lab::appendClippedRingArc (mesh, q.x, q.y, rInner * unit, rOuter * unit, a0, a1, segs, colIn, colOut, clip);
    }

    void star4 (Pt at, float s, Ink col)
    {
        if (s <= 0.3f || col.getFloatAlpha() <= 0.002f) return;
        for (float side : { -1.0f, 1.0f })
            for (float dir : { -1.0f, 1.0f })
            {
                const auto m = iso (at, side * 0.22f * s, dir * 0.22f * s);
                face (at, m, iso (at, side * s, 0.0f), col);
                face (at, m, iso (at, 0.0f, dir * s * 1.28f), col);
            }
    }

    void corners (float x0, float y0, float x1, float y1, float arm, float strokeW, Ink col)
    {
        for (float x : { x0, x1 })
            for (float y : { y0, y1 })
            {
                const float dx = (x == x0) ? arm : -arm;
                const float dy = (y == y0) ? arm : -arm;
                line ({ x, y }, { x + dx, y }, strokeW, col);
                line ({ x, y }, { x, y + dy }, strokeW, col);
            }
    }

    template <class Fn>
    void fillRibbon (int steps, Fn topFn, float baseY, Ink topCol, Ink botCol)
    {
        if (steps < 2) return;
        auto prevTop = pt (topFn (0.0f));
        auto prevBot = pt ({ topFn (0.0f).x, baseY });
        for (int i = 1; i <= steps; ++i)
        {
            const float u = (float) i / (float) steps;
            const auto tPt = topFn (u);
            const auto curTop = pt (tPt);
            const auto curBot = pt ({ tPt.x, baseY });
            const auto v0 = lab::makeColorVert (prevTop.x, prevTop.y, topCol);
            const auto v1 = lab::makeColorVert (curTop.x,  curTop.y,  topCol);
            const auto v2 = lab::makeColorVert (curBot.x,  curBot.y,  botCol);
            const auto v3 = lab::makeColorVert (prevBot.x, prevBot.y, botCol);
            lab::appendClippedTri (mesh, v0, v1, v2, clip);
            lab::appendClippedTri (mesh, v0, v2, v3, clip);
            prevTop = curTop;
            prevBot = curBot;
        }
    }

    template <class Fn>
    void strokeCurve (int steps, Fn fn, float w, Ink col)
    {
        if (steps < 1 || col.getFloatAlpha() <= 0.002f) return;
        Pt prev = fn (0.0f);
        for (int i = 1; i <= steps; ++i)
        {
            const Pt cur = fn ((float) i / (float) steps);
            line (prev, cur, w, col);
            prev = cur;
        }
    }

    // Seamless full-canvas vertical glow/reflection transition into the WovenScope bed.
    void softScopeBed (Ink tintCol, float topAlpha, float botAlpha)
    {
        if (bare) return;
        gradRectV (0.0f, horizonY - 12.0f, 410.0f, 196.0f - (horizonY - 12.0f),
                   tintCol.withAlpha (topAlpha), tintCol.withAlpha (botAlpha));
    }

    // Soft glowing seam energy column linking hero centerpiece seamlessly down to scopeY.
    void seamGlowBridge (float topY, Ink col, float halfW = 14.0f)
    {
        if (bare) return;
        const float a = (0.10f + 0.16f * activity + 0.14f * lowHit);
        gradQuadV ({ seamX - halfW * 0.45f, topY }, { seamX + halfW * 0.45f, topY },
                   { seamX + halfW, scopeY }, { seamX - halfW, scopeY },
                   col.withAlpha (a), col.withAlpha (0.0f));
    }

    // =========================================================================
    // 0: PIXEL CLASSIC -- 8-Bit Arcade Equalizer Skyline + Pulsing Pixel Heart
    // =========================================================================
    void drawPixelClassic()
    {
        softScopeBed (A, 0.08f, 0.02f);

        // Full-canvas faint arcade dot matrix so top & bottom feel like one CRT cabinet
        if (! bare)
        {
            const Ink dotCol = ink.withAlpha (0.07f);
            for (int gx = 12; gx < 404; gx += 20)
                for (int gy = 12; gy < 188; gy += 18)
                    rect ((float) gx, (float) gy, 2.0f, 2.0f, dotCol);
        }

        // Stepped 8-bit equalizer skyline rising smoothly from horizonY (with mirror reflection below!)
        constexpr int cols = 44;
        const float colW = 410.0f / (float) cols;
        const float maxH = juce::jmax (28.0f, horizonY - 22.0f);
        for (int i = 0; i < cols; ++i)
        {
            const float u = ((float) i + 0.5f) / (float) cols;
            const float amp = sampleHorizonAmp (u);
            const float stepH = 4.5f * std::round ((amp * maxH) / 4.5f);
            if (stepH < 2.0f) continue;
            const bool isHistSide = (! mirror) ? (u <= splitU) : (u >= splitU);
            const Ink col = isHistSide ? A : B;
            const float x = (float) i * colW + 1.0f;
            const float w = juce::jmax (2.0f, colW - 2.0f);
            const float y = horizonY - stepH;
            rect (x, y, w, stepH, col.withAlpha (0.20f));
            for (float by = y; by < horizonY - 1.5f; by += 5.0f)
                rect (x, by, w, 3.0f, col.withAlpha (by < y + 6.0f ? 0.90f : 0.44f));
            rect (x, y - 2.5f, w, 2.5f, mix (col, juce::Colours::white, 0.60f));
            // Faint mirrored pixel reflection fading into the WovenScope bed
            if (! bare)
                rect (x, horizonY + 2.0f, w, juce::jmin (22.0f, stepH * 0.34f), col.withAlpha (0.08f));
        }

        // Flank L/R stereo pixel mini-towers
        for (int side = 0; side < 2; ++side)
        {
            const float lvl = side == 0 ? envL : envR;
            const float bx  = side == 0 ? 7.0f : 393.0f;
            const Ink   c   = side == 0 ? A : B;
            for (int seg = 0; seg < 7; ++seg)
            {
                const float sy0 = horizonY - 11.0f - (float) seg * 8.0f;
                const bool lit = lvl * 7.0f > (float) seg;
                if (! lit && bare) continue;
                rect (bx, sy0, 10.0f, 5.0f, lit ? (seg >= 5 ? B : c) : ink.withAlpha (0.12f));
            }
        }

        // Dashed pixel horizon ticks (integrates without a heavy solid wall)
        for (float hx = 6.0f; hx < 404.0f; hx += 9.0f)
            rect (hx, horizonY - 1.0f, 5.0f, 1.5f, A.withAlpha (0.45f));

        // Hero pixel heart turret floating over seamX, pumping boldly on lowHit
        const Pt heartC (seamX, juce::jmax (32.0f, horizonY * 0.38f - 8.0f * lowHit));
        seamGlowBridge (heartC.y + 10.0f, A, 16.0f);
        const float px = 3.2f + 1.05f * lowHit + 0.42f * low;
        static constexpr const char* kHeart[7] = {
            ".11.11.",
            "1111111",
            "1221111",
            "1211111",
            ".11111.",
            "..111..",
            "...1..."
        };
        const Ink hiC = mix (A, juce::Colours::white, 0.78f);
        for (int r = 0; r < 7; ++r)
            for (int c = 0; c < 7; ++c)
                if (kHeart[r][c] != '.')
                    isoRect (heartC, ((float) c - 3.5f) * px - 1.2f, ((float) r - 3.5f) * px - 1.2f,
                             px + 2.4f, px + 2.4f, bare ? bg.withAlpha (0.85f) : ink);
        for (int r = 0; r < 7; ++r)
            for (int c = 0; c < 7; ++c)
                if (kHeart[r][c] != '.')
                    isoRect (heartC, ((float) c - 3.5f) * px, ((float) r - 3.5f) * px,
                             px, px, kHeart[r][c] == '2' ? hiC : A);

        // Twin pixel equalizer sparkles flanking the heart (burst on highHit!)
        const float sp = 2.6f + 3.2f * highHit + 1.4f * high;
        for (float s : { -1.0f, 1.0f })
        {
            const Pt spPt = iso (heartC, s * (22.0f + 12.0f * mid), -5.0f + 4.0f * std::sin (time * 2.4f + s));
            isoRect (spPt, -sp, -1.1f, sp * 2.0f, 2.2f, B.withAlpha (0.60f + 0.40f * highHit));
            isoRect (spPt, -1.1f, -sp, 2.2f, sp * 2.0f, B.withAlpha (0.60f + 0.40f * highHit));
        }

        corners (5.0f, 5.0f, 405.0f, 191.0f, 8.0f, 1.6f, A.withAlpha (0.50f));
    }

    // =========================================================================
    // 1: CLASSIC DESKTOP -- Win95/98 Dual Inspector Windows + Audio Bus Bridge
    // =========================================================================
    void drawClassicDesktop()
    {
        softScopeBed (ink, 0.04f, 0.015f);

        const float padX   = 12.0f;
        const float gap    = 14.0f;
        const float winTop = 8.0f;
        const float winBot = horizonY - 8.0f;
        const float winH   = juce::jmax (36.0f, winBot - winTop);
        const float leftW  = juce::jmax (70.0f, seamX - padX - gap * 0.5f);
        const float rightX = seamX + gap * 0.5f;
        const float rightW = juce::jmax (70.0f, 410.0f - padX - rightX);

        auto drawWin95Box = [&] (float x, float y, float w, float h, Ink titleCol, float bob, bool isScopeWin)
        {
            const float wy = y - bob;
            const Ink face = bare ? bg.withAlpha (0.78f) : mix (bg, ink, 0.08f);
            const Ink hi   = mix (bg, juce::Colours::white, 0.75f);
            const Ink sh   = ink.withAlpha (0.74f);

            if (! bare)
                rect (x + 3.0f, wy + 3.0f, w, h, ink.withAlpha (0.26f));

            rect (x, wy, w, h, sh);
            rect (x, wy, w - 1.5f, h - 1.5f, hi);
            rect (x + 1.5f, wy + 1.5f, w - 3.0f, h - 3.0f, face);

            const float tbH = juce::jmin (14.0f, h * 0.24f);
            rect (x + 3.0f, wy + 3.0f, w - 6.0f, tbH, titleCol);
            const float btnS = juce::jmax (5.0f, tbH - 4.0f);
            const float bx1  = x + w - 5.0f - btnS;
            const float bx0  = bx1 - btnS - 2.0f;
            const float by0  = wy + 3.0f + (tbH - btnS) * 0.5f;
            for (float bx : { bx0, bx1 })
            {
                rect (bx, by0, btnS, btnS, sh);
                rect (bx, by0, btnS - 1.0f, btnS - 1.0f, hi);
                rect (bx + 1.0f, by0 + 1.0f, btnS - 2.0f, btnS - 2.0f, face);
            }
            rect (x + 7.0f, wy + 3.0f + tbH * 0.42f,
                  juce::jmin (w * 0.45f, 24.0f + 26.0f * (isScopeWin ? envR : envL)),
                  2.2f, mix (titleCol, juce::Colours::white, 0.85f));

            const float cx = x + 4.0f;
            const float cy = wy + 5.0f + tbH;
            const float cw = w - 8.0f;
            const float ch = h - tbH - 9.0f;
            if (cw < 10.0f || ch < 10.0f) return;

            rect (cx, cy, cw, ch, hi);
            rect (cx, cy, cw - 1.0f, ch - 1.0f, sh);
            rect (cx + 1.0f, cy + 1.0f, cw - 2.0f, ch - 2.0f, bg.withAlpha (bare ? 0.55f : 0.96f));

            if (! isScopeWin)
            {
                constexpr int bars = 18;
                const float bw = (cw - 6.0f) / (float) bars;
                for (int i = 0; i < bars; ++i)
                {
                    const float u  = ((float) i + 0.5f) / (float) bars;
                    const float pk = sampleHistPeak (u);
                    const float rm = sampleHistRms (u);
                    const float bh = pk * (ch - 6.0f);
                    const float rh = rm * (ch - 6.0f);
                    const float bx = cx + 3.0f + (float) i * bw;
                    const float bwDraw = juce::jmax (1.5f, bw - 1.5f);
                    if (bh > 0.8f)
                        rect (bx, cy + ch - 3.0f - bh, bwDraw, bh, titleCol.withAlpha (0.86f));
                    if (rh > 0.8f)
                        rect (bx, cy + ch - 3.0f - rh, bwDraw, rh, B.withAlpha (0.72f));
                }
            }
            else
            {
                const float midY = cy + ch * 0.5f;
                line ({ cx + 2.0f, midY }, { cx + cw - 2.0f, midY }, 0.8f, ink.withAlpha (0.18f));
                strokeCurve (48, [&] (float u)
                {
                    return Pt (cx + 3.0f + u * (cw - 6.0f), midY - sampleWaveR (u) * (ch * 0.43f));
                }, 1.3f, A.withAlpha (0.62f));
                strokeCurve (48, [&] (float u)
                {
                    return Pt (cx + 3.0f + u * (cw - 6.0f), midY - sampleWaveL (u) * (ch * 0.43f));
                }, 1.7f, titleCol);
            }
        };

        const float bobL = 3.5f * lowHit * (0.5f + 0.5f * envL);
        const float bobR = 3.5f * lowHit * (0.5f + 0.5f * envR);
        drawWin95Box (padX,   winTop, leftW,  winH, A, bobL, mirror);
        drawWin95Box (rightX, winTop, rightW, winH, B, bobR, ! mirror);

        // Animated pixel data-bus connecting both windows straight down into the WovenScope seam!
        const float busY = winTop + winH * 0.52f;
        line ({ padX + leftW, busY }, { rightX, busY }, 2.0f, ink.withAlpha (0.68f));
        line ({ seamX, busY }, { seamX, scopeY - 6.0f }, 1.6f, A.withAlpha (0.58f));
        const float pkt = frac (time * 0.85f);
        const Pt pktPt (seamX, lerp (busY, scopeY - 8.0f, pkt));
        rect (pktPt.x - 3.0f, pktPt.y - 3.0f, 6.0f, 6.0f, ink);
        rect (pktPt.x - 2.0f, pktPt.y - 2.0f, 4.0f, 4.0f, highHit > 0.22f ? B : A);

        // Recessed Win95 pane frame wrapping the lower WovenScope cleanly (no awkward gap)
        if (! bare)
        {
            const float px = padX, py = horizonY - 2.0f, pw = 410.0f - padX * 2.0f, ph = 196.0f - py - 4.0f;
            rect (px, py, pw, 1.2f, ink.withAlpha (0.38f));
            rect (px, py, 1.2f, ph, ink.withAlpha (0.38f));
            rect (px, py + ph - 1.2f, pw, 1.2f, mix (bg, juce::Colours::white, 0.72f));
            rect (px + pw - 1.2f, py, 1.2f, ph, mix (bg, juce::Colours::white, 0.72f));
        }
    }

    // =========================================================================
    // 2: LUNA DESKTOP -- WinXP Bliss Rolling Audio Hills + Radiant Beat Sun
    // =========================================================================
    void drawLunaDesktop()
    {
        // Continuous sky-to-meadow atmospheric wash across the full canvas
        if (! bare)
            gradRectV (0.0f, 0.0f, 410.0f, horizonY + 12.0f,
                       A.withAlpha (0.18f), bg.withAlpha (0.0f));
        softScopeBed (B, 0.14f, 0.02f);

        // Radiant Luna Sun positioned cleanly inside upper sky with beat halo rings
        const Pt sunC (seamX < 205.0f ? 324.0f : 86.0f, juce::jmax (33.0f, horizonY * 0.36f));
        const float sunR = 10.5f + 4.0f * low + 4.5f * lowHit;
        dot (sunC, sunR + 13.0f * (0.4f + lowHit), A.withAlpha (0.12f + 0.15f * lowHit));
        dot (sunC, sunR + 5.0f, B.withAlpha (0.28f + 0.22f * lowHit), 1.5f);
        dot (sunC, sunR, mix (A, juce::Colours::white, 0.35f));
        dot (iso (sunC, -sunR * 0.26f, -sunR * 0.28f), sunR * 0.38f, juce::Colours::white.withAlpha (0.90f));

        // Fluffy drifting Bliss clouds reacting to treble
        for (int ci = 0; ci < 2; ++ci)
        {
            const float cx = frac (time * (0.032f + 0.014f * ci) + 0.28f + 0.46f * ci) * 480.0f - 35.0f;
            const float cy = 24.0f + 15.0f * ci - 5.5f * high;
            const Ink cloudShadow = mix (A, bg, 0.42f).withAlpha (0.44f);
            const Ink cloudTop    = mix (juce::Colours::white, bg, 0.08f).withAlpha (0.92f);
            for (int v : { -1, 1, 0 })
            {
                const float r = (v == 0 ? 13.5f : 9.5f) + 2.2f * highHit;
                dot ({ cx + (float) v * 13.0f, cy + 2.0f }, r, cloudShadow);
                dot ({ cx + (float) v * 13.0f, cy - (v == 0 ? 2.5f : 0.0f) }, r * 0.92f, cloudTop);
            }
        }

        // Back rolling audio hill fading softly into meadow below
        auto backHill = [&] (float u) -> Pt
        {
            const float h = 14.0f + 22.0f * std::sin (pi * u) + (28.0f + 16.0f * low) * sampleHorizonAmp (u);
            return { 410.0f * u, juce::jmax (16.0f, horizonY - h) };
        };
        fillRibbon (68, backHill, horizonY + 18.0f, A.withAlpha (0.34f), A.withAlpha (0.0f));
        strokeCurve (68, backHill, 1.8f, A.withAlpha (0.85f));

        // Front lush Bliss meadow hill seamlessly merging down into the WovenScope bed (NO hard cut!)
        auto frontHill = [&] (float u) -> Pt
        {
            const float swell = 10.0f + 15.0f * std::sin (pi * u * 1.15f + 0.4f)
                              + (24.0f + 14.0f * mid) * sampleWaveAbsDynamic (u);
            return { 410.0f * u, juce::jmax (24.0f, horizonY - swell) };
        };
        fillRibbon (68, frontHill, horizonY + 32.0f, B.withAlpha (0.42f), B.withAlpha (0.0f));
        strokeCurve (68, frontHill, 2.2f, B);
        strokeCurve (68, [&] (float u) { return frontHill (u) - Pt (0.0f, 1.5f); },
                     1.1f, juce::Colours::white.withAlpha (0.65f));

        // Glossy Luna orb riding right on the hill crest at seamX + soft glow into seam
        const Pt bead = frontHill (splitU);
        seamGlowBridge (bead.y, B, 14.0f);
        const float br = 6.0f + 3.2f * lowHit;
        dot (bead, br + 1.8f, juce::Colours::white.withAlpha (0.88f));
        dot (bead, br, A);
        dot (iso (bead, -br * 0.28f, -br * 0.30f), br * 0.34f, juce::Colours::white);
    }

    // =========================================================================
    // 3: MIRROR SILVER -- Y2K Chrome Optical Prism + Refracted Soundwave Beams
    // =========================================================================
    void drawMirrorSilver()
    {
        softScopeBed (C, 0.09f, 0.01f);

        // Subtle full-canvas brushed aluminum sheen lines
        if (! bare)
            for (int i = 0; i < 8; ++i)
            {
                const float y = 14.0f + (float) i * 22.0f;
                line ({ 0.0f, y }, { 410.0f, y }, 0.65f, ink.withAlpha (0.055f));
            }

        const Pt prismC (seamX, horizonY * 0.56f);
        const float pr = juce::jmin (42.0f, horizonY * 0.42f) * (1.0f + 0.09f * lowHit);
        const Pt top   = iso (prismC, 0.0f, -pr);
        const Pt left  = iso (prismC, -pr * 0.94f, pr * 0.68f);
        const Pt right = iso (prismC,  pr * 0.94f, pr * 0.68f);
        const Pt entry = (top + left) * 0.5f + Pt (0.0f, -4.0f * (pitchNorm - 0.5f));
        const Pt exitP = (top + right) * 0.5f;

        // Soft luminous prism reflection cone pouring down into the WovenScope seam (NO lollipop stick!)
        seamGlowBridge (right.y, A, 28.0f);
        if (! bare)
            gradQuadV (left, right, { seamX + 44.0f, scopeY + 10.0f }, { seamX - 44.0f, scopeY + 10.0f },
                       B.withAlpha (0.14f + 0.14f * midHit), B.withAlpha (0.0f));

        // Incoming focused silver beam from history side
        const float inStartX = mirror ? 410.0f : 0.0f;
        const Pt inSrc (inStartX, entry.y + 12.0f * std::sin (time * 0.6f) * mid);
        const Pt inHit  = mirror ? exitP : entry;
        const Pt outHit = mirror ? entry : exitP;
        const float beamW = 2.2f + 3.6f * activity + 2.8f * lowHit;
        line (inSrc, inHit, beamW + 3.5f, A.withAlpha (0.20f + 0.25f * glow));
        line (inSrc, inHit, beamW, mix (A, juce::Colours::white, 0.68f));
        line (inSrc, inHit, 1.2f, juce::Colours::white);

        // Refracted 3-band spectral chrome beams fanning across the live scope side
        const float outEndX = mirror ? 0.0f : 410.0f;
        const Ink rayCols[3] = { A, B, C };
        const float bandAmps[3] = { low, mid, high };
        for (int b = 0; b < 3; ++b)
        {
            const float spread = ((float) b - 1.0f) * (22.0f + 16.0f * (0.4f + mid));
            auto rayFn = [&] (float u) -> Pt
            {
                const float x = lerp (outHit.x, outEndX, u);
                const float wv = (b == 0 ? sampleWaveL (u) : b == 1 ? sampleWaveMono (u) : sampleWaveR (u));
                const float y = lerp (outHit.y, juce::jlimit (14.0f, horizonY - 8.0f, prismC.y + spread), u)
                              - wv * (12.0f + 18.0f * bandAmps[b]) * u;
                return { x, juce::jlimit (8.0f, horizonY + 4.0f, y) };
            };
            strokeCurve (40, rayFn, 4.0f + 2.5f * bandAmps[b], rayCols[b].withAlpha (0.24f));
            strokeCurve (40, rayFn, 1.8f + 1.2f * bandAmps[b], rayCols[b]);
            if (b == 1)
                strokeCurve (40, rayFn, 0.85f, juce::Colours::white.withAlpha (0.82f));

            const float fu = frac (time * (0.28f + 0.06f * b) + 0.31f * b);
            star4 (rayFn (fu), 3.6f + 4.8f * highHit + 2.0f * bandAmps[b],
                   mix (rayCols[b], juce::Colours::white, 0.72f));
        }

        // Crisp faceted Chrome Prism body at seamX
        face (top, left, right, mix (bg, C, 0.22f).withAlpha (bare ? 0.65f : 0.94f));
        face (top, left, prismC, mix (A, juce::Colours::white, 0.48f).withAlpha (0.50f));
        face (top, prismC, right, ink.withAlpha (0.16f));
        face (left, prismC, right, B.withAlpha (0.26f + 0.24f * midHit));
        line (entry, exitP, 2.5f + 1.5f * mid, mix (B, juce::Colours::white, 0.68f));
        line (top, left, 2.0f, ink);
        line (top, right, 2.0f, A);
        line (left, right, 2.0f, ink);
        line (prismC, top, 1.15f, juce::Colours::white.withAlpha (0.82f));
        line (prismC, left, 1.0f, ink.withAlpha (0.45f));
        line (prismC, right, 1.0f, ink.withAlpha (0.45f));
        star4 (top, 5.2f + 5.2f * highHit, juce::Colours::white);
        star4 (iso (prismC, -pr * 1.65f, -pr * 0.45f), 3.8f + 3.5f * highHit, A);
    }

    // =========================================================================
    // 4: LIQUID MERCURY -- Molten Ferrofluid Meniscus + Levitating Chrome Orbs
    // =========================================================================
    void drawLiquidMercury()
    {
        softScopeBed (A, 0.12f, 0.02f);

        // Sculpted molten quicksilver surface smoothly fading down behind the WovenScope!
        auto meniscus = [&] (float u) -> Pt
        {
            const float baseAmp = sampleHorizonAmp (u);
            const float wv = sampleWaveAbsDynamic (u);
            const float ferro = lowHit * (12.0f + 20.0f * baseAmp)
                              * std::pow (0.5f + 0.5f * std::sin (u * tau * 5.0f + time * 1.4f), 3.0f);
            const float h = 8.0f + (26.0f + 18.0f * low) * (0.52f * baseAmp + 0.48f * wv) + ferro;
            return { 410.0f * u, juce::jmax (18.0f, horizonY - h) };
        };

        // Liquid chrome pool melts smoothly down behind the WovenScope (ZERO hard horizontal edge!)
        fillRibbon (84, meniscus, horizonY + 38.0f, mix (A, bg, 0.25f).withAlpha (0.68f), bg.withAlpha (0.0f));
        strokeCurve (84, meniscus, 5.0f, A.withAlpha (0.34f));
        strokeCurve (84, meniscus, 2.5f, ink);
        strokeCurve (84, [&] (float u) { return meniscus (u) + Pt (0.0f, 2.5f); },
                     1.35f, mix (B, juce::Colours::white, 0.58f));

        // 5 Levitating specular mercury orbs reacting to stereo L/R & 3-band energy
        const float orbUs[5]   = { 0.13f, 0.31f, splitU, 0.69f, 0.87f };
        const float orbAmps[5] = { envL, low, juce::jmax (low, mid) + 0.65f * lowHit, high, envR };
        for (int i = 0; i < 5; ++i)
        {
            const float u = orbUs[i];
            const float amp = clamp01 (orbAmps[i]);
            const auto surfPt = meniscus (u);
            const bool isCenter = (i == 2);
            const float r = (isCenter ? 14.5f : (7.5f + 2.8f * (i % 2))) + (isCenter ? 6.5f : 4.5f) * amp;
            const float lift = (isCenter ? 24.0f : 18.0f) + (18.0f + 18.0f * amp) * (0.45f + 0.55f * std::sin (time * 1.6f + (float) i * 1.3f));
            const Pt c (surfPt.x, juce::jmax (r + 4.0f, surfPt.y - lift));

            // Organic tapered molten mercury neck (not a thin straight stick!)
            if (isCenter)
            {
                const float neckTopW = r * 0.24f * (unit / sx);
                const float neckBotW = (r * 0.72f + 6.0f * lowHit) * (unit / sx);
                const Ink neckCol = mix (A, bg, 0.35f).withAlpha (0.72f);
                quad ({ c.x - neckTopW, c.y + r * 0.6f * unit / sy },
                      { c.x + neckTopW, c.y + r * 0.6f * unit / sy },
                      { surfPt.x + neckBotW, surfPt.y + 3.0f },
                      { surfPt.x - neckBotW, surfPt.y + 3.0f }, neckCol);
                line ({ c.x - neckTopW * 0.3f, c.y + r * 0.6f * unit / sy },
                      { surfPt.x - neckBotW * 0.25f, surfPt.y + 1.0f }, 1.2f, juce::Colours::white.withAlpha (0.65f));
            }

            dot (c, r + 1.3f, B.withAlpha (0.55f + 0.42f * highHit));
            dot (c, r, mix (A, bg, 0.42f));
            dot (iso (c, -r * 0.14f, -r * 0.18f), r * 0.68f, mix (A, juce::Colours::white, 0.52f));
            dot (iso (c, -r * 0.30f, -r * 0.34f), r * 0.28f, juce::Colours::white);
            dot (iso (c,  r * 0.30f,  r * 0.30f), r * 0.16f, B.withAlpha (0.88f));
        }

        seamGlowBridge (meniscus (splitU).y, B, 14.0f);
    }

    // =========================================================================
    // 5: PAPER WHITE -- Swiss Architectural Precision Origami + Drafting Sheet
    // =========================================================================
    void drawPaperWhite()
    {
        softScopeBed (ink, 0.03f, 0.01f);

        // Full-canvas Swiss architectural drafting hairlines (unifies top origami & bottom scope!)
        if (! bare)
        {
            const Ink hair = ink.withAlpha (0.085f);
            for (int gx = 41; gx < 410; gx += 41)
                line ({ (float) gx, 6.0f }, { (float) gx, 190.0f }, 0.65f, hair);
            line ({ 8.0f, horizonY * 0.5f }, { 402.0f, horizonY * 0.5f }, 0.65f, hair);
        }

        // Crisp folded architectural origami ridge (every facet driven by real audio!)
        constexpr int folds = 12;
        const float maxH = juce::jmax (26.0f, horizonY - 16.0f);
        for (int j = 0; j < folds; ++j)
        {
            const float u0 = (float) j / (float) folds;
            const float u1 = (float) (j + 1) / (float) folds;
            const float um = 0.5f * (u0 + u1);
            const float a0 = sampleHorizonAmp (u0);
            const float a1 = sampleHorizonAmp (u1);
            const float am = juce::jmax (sampleHorizonAmp (um), 0.5f * (a0 + a1) + 0.10f * mid);
            const Pt p0 (410.0f * u0, horizonY - 3.0f - a0 * maxH * 0.48f);
            const Pt p1 (410.0f * u1, horizonY - 3.0f - a1 * maxH * 0.48f);
            const Pt apex (410.0f * um, juce::jmax (12.0f, horizonY - 10.0f - am * maxH));
            const Pt baseM (410.0f * um, horizonY);

            face ({ 410.0f * u0, horizonY }, apex, baseM, ink.withAlpha (0.075f + 0.10f * am));
            face (baseM, apex, { 410.0f * u1, horizonY }, A.withAlpha (0.14f + 0.16f * am));
            line (p0, apex, 1.15f, ink.withAlpha (0.72f));
            line (apex, p1, 1.15f, ink.withAlpha (0.42f));
            line (apex, baseM, 0.85f, ink.withAlpha (0.26f));

            if (am > 0.28f)
                dot (apex, 2.2f + 1.8f * highHit, B);
        }

        // Precision millimeter ruler ticks along horizonY
        line ({ 8.0f, horizonY }, { 402.0f, horizonY }, 1.1f, ink.withAlpha (0.55f));
        for (int tx = 10; tx <= 400; tx += 10)
        {
            const bool major = (tx % 50 == 0);
            line ({ (float) tx, horizonY - (major ? 6.0f : 3.0f) }, { (float) tx, horizonY + (major ? 3.0f : 0.0f) },
                  major ? 1.1f : 0.7f, ink.withAlpha (major ? 0.65f : 0.30f));
        }

        // Precision Swiss vermilion vernier axis extending straight down to scopeY!
        line ({ seamX, 8.0f }, { seamX, scopeY }, 1.2f, B.withAlpha (0.88f));
        const float markerY = juce::jlimit (14.0f, horizonY - 14.0f,
                                            horizonY - 14.0f - clamp01 (0.55f * low + 0.45f * mid + 0.35f * lowHit) * (horizonY - 28.0f));
        face ({ seamX, markerY }, iso ({ seamX, markerY }, -7.5f, -4.5f), iso ({ seamX, markerY }, -7.5f, 4.5f), B);
        face ({ seamX, markerY }, iso ({ seamX, markerY },  7.5f, -4.5f), iso ({ seamX, markerY },  7.5f, 4.5f), ink);
        dot ({ seamX, horizonY }, 4.0f + 1.5f * lowHit, bg);
        dot ({ seamX, horizonY }, 4.0f + 1.5f * lowHit, B, 1.45f);
    }

    // =========================================================================
    // 6: LIQUID GLASS -- Soft Caustic Aurora Shafts + Refractive Glass Lenses
    // =========================================================================
    void drawLiquidGlass()
    {
        softScopeBed (A, 0.11f, 0.02f);

        // Soft vertical-gradient aurora caustic curtains flowing seamlessly past horizonY!
        for (int j = 0; j < 5; ++j)
        {
            const float bx = 36.0f + (float) j * 84.0f;
            const float drift = (12.0f + 16.0f * mid) * std::sin (time * 0.68f + (float) j * 1.1f);
            const float w = 18.0f + 18.0f * (j % 2 ? high : low);
            const Ink shaftCol = (j % 2 ? B : A);
            const float a = (0.14f + 0.12f * activity) * (bare ? 0.55f : 1.0f);
            gradQuadV ({ bx + drift - w * 0.4f, 0.0f }, { bx + drift + w * 0.4f, 0.0f },
                       { bx - drift + w * 1.2f, 186.0f }, { bx - drift - w * 1.2f, 186.0f },
                       shaftCol.withAlpha (a), shaftCol.withAlpha (0.0f));
        }

        // Shimmering caustic water-ribbon waving across horizonY (NO rigid straight bar!)
        auto causticLine = [&] (float u) -> Pt
        {
            const float ripple = 4.0f * std::sin (u * tau * 2.5f + time * 1.2f)
                               + (10.0f + 8.0f * mid) * sampleWaveMono (u);
            return { 410.0f * u, horizonY - 2.0f + ripple * 0.45f };
        };
        strokeCurve (64, causticLine, 5.0f, A.withAlpha (0.20f));
        strokeCurve (64, causticLine, 1.6f, mix (B, juce::Colours::white, 0.62f).withAlpha (0.68f));

        // Three floating frosted-crystal refractive spheres magnifying live L / Mono / R waveforms!
        const float lensX[3] = { juce::jmax (52.0f, seamX * 0.46f), seamX, juce::jmin (358.0f, seamX + (410.0f - seamX) * 0.54f) };
        const float lensE[3] = { envL, 0.5f * (low + mid) + 0.55f * lowHit, envR };
        for (int i = 0; i < 3; ++i)
        {
            const bool center = (i == 1);
            const float r = (center ? 29.0f : 20.5f) + (center ? 6.5f : 4.5f) * lensE[i];
            const float cy = horizonY * (center ? 0.48f : 0.46f)
                           + 5.0f * std::sin (time * 0.88f + (float) i * 2.1f) - 6.0f * lensE[i];
            const Pt c (lensX[i], juce::jlimit (r + 5.0f, horizonY - r * 0.72f, cy));
            const Ink rimCol = center ? A : (i == 0 ? B : C);

            if (glow > 0.04f && ! bare)
                dot (c, r + 6.0f, rimCol.withAlpha (0.14f * glow));
            dot (c, r, bg.withAlpha (bare ? 0.36f : 0.68f));
            dot (c, r, rimCol.withAlpha (0.18f + 0.16f * lensE[i]));

            // Live refracted audio waveform glowing inside the glass sphere
            strokeCurve (26, [&] (float u)
            {
                const float lx = (u * 2.0f - 1.0f) * r * 0.82f;
                const float dome = std::sqrt (juce::jmax (0.0f, 1.0f - (u * 2.0f - 1.0f) * (u * 2.0f - 1.0f)));
                const float wv = (i == 0 ? sampleWaveL (u) : i == 2 ? sampleWaveR (u) : sampleWaveMono (u));
                return iso (c, lx, -wv * r * 0.60f * dome);
            }, center ? 2.2f : 1.6f, center ? B : A);

            // Outer crystal rim + bright specular crescent + floating satellite micro-bead
            dot (c, r, mix (rimCol, juce::Colours::white, 0.25f).withAlpha (0.88f), 1.7f);
            arc (c, r - 3.6f, r - 1.4f, pi * 1.06f, pi * 1.50f, 14,
                 juce::Colours::white.withAlpha (0.90f), juce::Colours::white.withAlpha (0.28f));
            dot (iso (c, r * 0.34f, r * 0.34f), r * 0.13f, mix (B, juce::Colours::white, 0.78f).withAlpha (0.82f));
            if (center)
                seamGlowBridge (c.y + r * 0.5f * unit / sy, A, 18.0f);
        }
    }

    // =========================================================================
    // 7: NEON CYBER -- Synthwave Sliced Sun + Waveform Mountains + Laser Grid
    // =========================================================================
    void drawNeonCyber()
    {
        // Full perspective Synthwave laser floor grid rushing right behind the WovenScope!
        if (! bare)
            gradRectV (0.0f, horizonY, 410.0f, 196.0f - horizonY,
                       A.withAlpha (0.16f), bg.withAlpha (0.0f));
        const Pt vanish (seamX, horizonY);
        for (int k = -7; k <= 7; ++k)
        {
            const float bx = seamX + (float) k * 52.0f;
            line (vanish, { bx, 196.0f }, 0.95f, C.withAlpha (0.26f + 0.16f * low));
        }
        for (int r = 0; r < 6; ++r)
        {
            const float f = frac (time * 0.36f + (float) r * (1.0f / 6.0f));
            const float gy = lerp (horizonY, 196.0f, f * f);
            line ({ 0.0f, gy }, { 410.0f, gy }, 0.85f + 0.85f * f, A.withAlpha ((0.20f + 0.28f * lowHit) * f));
        }

        // Iconic Sliced Synthwave Sun centered above horizon at seamX!
        const float sunR = juce::jmin (48.0f, horizonY * 0.46f) * (1.0f + 0.14f * low + 0.16f * lowHit);
        const Pt sunC (seamX, horizonY - sunR * 0.34f);
        constexpr int slices = 9;
        for (int s = 0; s < slices; ++s)
        {
            const float f0 = (float) s / (float) slices;
            const float f1 = (float) (s + 1) / (float) slices;
            const float yTop = sunC.y - sunR * (1.0f - f0 * 1.44f);
            const float gap  = (s < 3) ? 0.4f : (1.2f + (float) (s - 2) * 0.85f);
            const float yBot = juce::jmin (horizonY, sunC.y - sunR * (1.0f - f1 * 1.44f) - gap);
            if (yBot <= yTop + 0.4f) continue;
            const float dy = ((yTop + yBot) * 0.5f - sunC.y) / juce::jmax (1.0f, sunR);
            if (std::abs (dy) >= 0.99f) continue;
            const float halfW = std::sqrt (1.0f - dy * dy) * sunR * (unit / sx) * (1.0f + 0.08f * mid);
            const Ink col = mix (B, A, f0);
            if (glow > 0.04f && ! bare)
                rect (sunC.x - halfW - 3.5f, yTop - 1.0f, halfW * 2.0f + 7.0f, (yBot - yTop) + 2.0f,
                      col.withAlpha (0.24f * glow));
            rect (sunC.x - halfW, yTop, halfW * 2.0f, yBot - yTop, col.withAlpha (0.94f));
        }

        // Flanking neon wireframe synthwave mountains sculpted by real audio!
        auto mountain = [&] (float u) -> Pt
        {
            const float distFromSun = std::abs (u - splitU);
            const float valley = clamp01 (distFromSun * 3.0f);
            const float amp = sampleHorizonAmp (u);
            const float h = valley * (10.0f + (48.0f + 18.0f * mid) * amp);
            return { 410.0f * u, juce::jmax (10.0f, horizonY - h) };
        };
        fillRibbon (64, mountain, horizonY, bg.withAlpha (bare ? 0.50f : 0.88f), bg.withAlpha (bare ? 0.40f : 0.92f));
        // Wireframe ridge ribs descending into the horizon
        for (int j = 2; j < 18; ++j)
        {
            const float u = (float) j / 19.0f;
            if (std::abs (u - splitU) < 0.14f) continue;
            const Pt mp = mountain (u);
            line (mp, { lerp (seamX, mp.x, 0.86f), horizonY }, 0.8f, B.withAlpha (0.28f));
        }
        if (glow > 0.04f && ! bare)
            strokeCurve (64, mountain, 6.0f, B.withAlpha (0.24f * glow));
        strokeCurve (64, mountain, 2.1f, B);
        strokeCurve (64, mountain, 0.9f, juce::Colours::white.withAlpha (0.76f));

        // Glowing horizon laser
        if (glow > 0.04f && ! bare)
            line ({ 0.0f, horizonY }, { 410.0f, horizonY }, 6.5f, A.withAlpha (0.26f * glow));
        line ({ 0.0f, horizonY }, { 410.0f, horizonY }, 1.8f, A);
        line ({ 0.0f, horizonY }, { 410.0f, horizonY }, 0.8f, juce::Colours::white.withAlpha (0.86f));
    }

    // =========================================================================
    // 8: CRT TERMINAL -- Full-Canvas Phosphor Graticule + REAL X-Y Lissajous
    // =========================================================================
    void drawCrtTerminal()
    {
        // Full-canvas green-phosphor CRT scanlines & calibration graticule (0..196 unified!)
        if (! bare)
        {
            for (int y = 3; y < 196; y += 4)
                rect (0.0f, (float) y, 410.0f, 1.0f, juce::Colours::black.withAlpha (0.14f));
        }
        const Ink grat = A.withAlpha (0.18f);
        for (int i = 1; i < 10; ++i)
            line ({ 41.0f * (float) i, 6.0f }, { 41.0f * (float) i, 190.0f }, 0.7f, grat);
        line ({ 6.0f, horizonY * 0.5f }, { 404.0f, horizonY * 0.5f }, 0.85f, A.withAlpha (0.26f));
        for (int tx = 14; tx < 400; tx += 10)
            line ({ (float) tx, horizonY * 0.5f - 2.5f }, { (float) tx, horizonY * 0.5f + 2.5f }, 0.7f, A.withAlpha (0.34f));

        // REAL LIVE STEREO X-Y LISSAJOUS VECTOR SCOPE (larger, crisp circular phosphor reticle)
        const float lissR = juce::jmin (42.0f, horizonY * 0.43f);
        const Pt lissC (seamX > 205.0f ? 82.0f : 328.0f, horizonY * 0.50f);
        dot (lissC, lissR, bg.withAlpha (bare ? 0.52f : 0.88f));
        dot (lissC, lissR, A.withAlpha (0.62f), 1.5f);
        dot (lissC, lissR * 0.56f, A.withAlpha (0.24f), 0.8f);
        line (iso (lissC, -lissR, 0.0f), iso (lissC, lissR, 0.0f), 0.75f, A.withAlpha (0.26f));
        line (iso (lissC, 0.0f, -lissR), iso (lissC, 0.0f, lissR), 0.75f, A.withAlpha (0.26f));

        // Real stereo (L, R) rotated 45 deg (Mid vertical, Side horizontal)
        Pt prevP;
        for (int i = 0; i < 64; ++i)
        {
            const float l = waveL[(size_t) (i * 2)];
            const float r = waveR[(size_t) (i * 2)];
            const float side = (l - r) * 0.68f;
            const float midS = (l + r) * 0.68f;
            const Pt cur = iso (lissC, juce::jlimit (-0.92f, 0.92f, side) * lissR,
                                       juce::jlimit (-0.92f, 0.92f, -midS) * lissR);
            if (i > 0)
            {
                if (glow > 0.05f && ! bare)
                    line (prevP, cur, 3.8f, A.withAlpha (0.20f * glow));
                line (prevP, cur, 1.45f, mix (A, juce::Colours::white, 0.38f));
            }
            prevP = cur;
        }

        // Opposite side: Dual-beam phosphor persistence trace
        const float trX0 = (lissC.x < 205.0f) ? 148.0f : 14.0f;
        const float trX1 = (lissC.x < 205.0f) ? 398.0f : 262.0f;
        const float trMidY = horizonY * 0.50f;
        const float trAmp  = horizonY * 0.36f;
        strokeCurve (60, [&] (float u) { return Pt (lerp (trX0, trX1, u), trMidY - sampleWaveR (u) * trAmp); },
                     1.4f, B.withAlpha (0.55f));
        if (glow > 0.05f && ! bare)
            strokeCurve (60, [&] (float u) { return Pt (lerp (trX0, trX1, u), trMidY - sampleWaveL (u) * trAmp); },
                         4.5f, A.withAlpha (0.22f * glow));
        strokeCurve (60, [&] (float u) { return Pt (lerp (trX0, trX1, u), trMidY - sampleWaveL (u) * trAmp); },
                     1.7f, A);

        // Electron-beam calibration cursor running smoothly down into the WovenScope seam!
        line ({ seamX, 6.0f }, { seamX, scopeY }, 1.15f, A.withAlpha (0.58f));
        const float beamY = trMidY - sampleWaveMono (splitU) * trAmp;
        dot ({ seamX, beamY }, 3.4f + 2.6f * highHit, juce::Colours::white);
        if (glow > 0.04f && ! bare)
            dot ({ seamX, beamY }, 9.0f + 5.5f * lowHit, A.withAlpha (0.26f * glow));
        // Broken graticule ticks at horizonY (instead of solid cut line)
        for (int tx = 14; tx < 400; tx += 12)
            line ({ (float) tx, horizonY - 2.0f }, { (float) tx, horizonY + 2.0f }, 0.8f, A.withAlpha (0.45f));
    }

    // =========================================================================
    // 9: BLUEBERRY MD -- Translucent MiniDisc Cartridge + Optical Laser Beam
    // =========================================================================
    void drawBlueberryMd()
    {
        softScopeBed (A, 0.12f, 0.03f);

        // Full-canvas translucent MD cartridge chamfered corner brackets
        corners (8.0f, 6.0f, 402.0f, 190.0f, 12.0f, 1.6f, C.withAlpha (0.60f));

        // Centered large spinning MiniDisc platter
        const Pt discC (205.0f, horizonY * 0.50f);
        const float discR = juce::jmin (49.0f, horizonY * 0.46f);

        // Translucent cartridge shell outline behind disc (unmistakable MiniDisc cartridge!)
        if (! bare)
        {
            const float shW = discR * 2.55f * (unit / sx);
            const float shH = discR * 1.88f * (unit / sy);
            rect (discC.x - shW * 0.5f, discC.y - shH * 0.5f, shW, shH, A.withAlpha (0.12f));
            // Left metallic MD shutter door strip
            const float doorW = shW * 0.22f;
            rect (discC.x - shW * 0.5f, discC.y - shH * 0.5f, doorW, shH, C.withAlpha (0.16f));
            line ({ discC.x - shW * 0.5f + doorW, discC.y - shH * 0.5f },
                  { discC.x - shW * 0.5f + doorW, discC.y + shH * 0.5f }, 1.2f, C.withAlpha (0.55f));
        }

        // Outer disc rim & translucent body
        dot (discC, discR + 2.0f, C.withAlpha (0.80f), 1.8f);
        dot (discC, discR, mix (A, bg, 0.66f).withAlpha (bare ? 0.65f : 0.94f));

        // 4 Rotating iridescent optical sheen wedges driven by audio momentum
        const float spin = time * 1.25f;
        for (int j = 0; j < 4; ++j)
        {
            const float a0 = spin + (float) j * (pi * 0.5f);
            const Ink col = (j % 2 == 0) ? C.withAlpha (0.30f + 0.18f * high) : A.withAlpha (0.32f + 0.18f * mid);
            arc (discC, discR * 0.30f, discR * 0.96f, a0, a0 + 0.46f, 8, col, col.withAlpha (0.06f));
            arc (discC, discR * 0.30f, discR * 0.96f, a0 + 0.15f, a0 + 0.24f, 4,
                 juce::Colours::white.withAlpha (0.48f + 0.28f * highHit), juce::Colours::white.withAlpha (0.12f));
        }

        for (float rf : { 0.42f, 0.58f, 0.74f, 0.88f })
            dot (discC, discR * rf * (1.0f + 0.03f * lowHit), A.withAlpha (0.40f), 0.95f);

        // Metallic center hub & spindle
        dot (discC, discR * 0.30f, bg);
        dot (discC, discR * 0.28f, C, 1.6f);
        dot (discC, discR * 0.17f, mix (A, juce::Colours::white, 0.48f));
        dot (discC, discR * 0.08f, bg);

        // Flanking radial L/R optical level arcs + side telemetry readouts
        for (int s = 0; s < 2; ++s)
        {
            const float lvl = s == 0 ? envL : envR;
            const float aStart = s == 0 ? (pi * 0.72f) : (-pi * 0.28f);
            const float span   = pi * 0.56f * clamp01 (0.16f + 0.84f * lvl);
            arc (discC, discR + 6.0f, discR + 11.0f, aStart, aStart + span, 14,
                 (s == 0 ? C : B).withAlpha (0.86f), (s == 0 ? C : B).withAlpha (0.86f));

            const float rx = s == 0 ? 18.0f : 326.0f;
            for (int k = 0; k < 6; ++k)
            {
                const float by = 18.0f + (float) k * ((horizonY - 30.0f) / 6.0f);
                const float w  = 14.0f + 48.0f * clamp01 (0.20f + 0.80f * (k % 2 ? lvl : sampleHorizonAmp (s == 0 ? 0.14f : 0.86f)));
                rect (s == 0 ? rx : rx + 66.0f - w, by, w, 3.5f,
                      (k == 0 ? B : C).withAlpha (0.45f + 0.48f * activity));
            }
        }

        // Optical laser beam firing directly from the spinning MiniDisc groove straight into the WovenScope seam!
        const Pt seamTarget (seamX, scopeY - 4.0f);
        const Pt laserOrigin = circle (discC, discR * (0.48f + 0.36f * mid),
                                       std::atan2 ((seamTarget.y - discC.y) * sy, (seamTarget.x - discC.x) * sx));
        seamGlowBridge (laserOrigin.y, C, 18.0f);
        if (glow > 0.04f && ! bare)
            line (laserOrigin, seamTarget, 6.0f, B.withAlpha (0.26f * glow));
        line (laserOrigin, seamTarget, 2.0f, B);
        line (laserOrigin, seamTarget, 0.85f, juce::Colours::white);
        star4 (laserOrigin, 4.8f + 5.5f * highHit, juce::Colours::white);
    }

    // =========================================================================
    // 10: MIDNIGHT VCD -- Twin Spinning VCD 2.0 Discs + Bold Karaoke OSD
    // =========================================================================
    void drawMidnightVcd()
    {
        softScopeBed (A, 0.11f, 0.02f);

        // Subtle VCD blue-screen OSD scanlines across full canvas
        if (! bare)
            for (int y = 6; y < 192; y += 8)
                rect (0.0f, (float) y, 410.0f, 1.0f, juce::Colours::white.withAlpha (0.035f));

        // Larger twin spinning optical VCD discs (Left = L, Right = R)
        const float discRad = juce::jmin (44.0f, horizonY * 0.42f);
        const Pt discL (94.0f,  horizonY * 0.50f);
        const Pt discR (316.0f, horizonY * 0.50f);

        auto drawVcdDisc = [&] (Pt c, float chEnv, float dir, Ink accent)
        {
            const float r = discRad * (1.0f + 0.06f * chEnv + 0.07f * lowHit);
            dot (c, r + 1.8f, ink.withAlpha (0.78f), 1.6f);
            dot (c, r, mix (accent, bg, 0.58f).withAlpha (bare ? 0.65f : 0.94f));
            const float ang = time * 1.45f * dir;
            for (int w = 0; w < 2; ++w)
            {
                const float a0 = ang + (float) w * pi;
                arc (c, r * 0.28f, r * 0.96f, a0, a0 + 0.62f, 10,
                     B.withAlpha (0.50f + 0.30f * chEnv), A.withAlpha (0.16f));
                arc (c, r * 0.28f, r * 0.96f, a0 + 0.24f, a0 + 0.34f, 5,
                     juce::Colours::white.withAlpha (0.72f), juce::Colours::white.withAlpha (0.20f));
            }
            dot (c, r * 0.68f, accent.withAlpha (0.48f), 1.0f);
            dot (c, r * 0.27f, bg);
            dot (c, r * 0.25f, B, 1.6f);
            dot (c, r * 0.11f, ink.withAlpha (0.88f));
        };

        drawVcdDisc (discL, envL,  1.0f, A);
        drawVcdDisc (discR, envR, -1.0f, B);

        // Bold classic blocky pixel "VCD" OSD emblem (with crisp drop shadow!)
        static constexpr const char* kVcd[5] = {
            "#...#.####..####.",
            "#...#.#.....#...#",
            "#...#.#.....#...#",
            ".#.#..#.....#...#",
            "..#...####..####."
        };
        const float px = 4.2f;
        const Pt badgeC (205.0f, horizonY * 0.32f - 4.5f * lowHit);
        const float sweepU = clamp01 (splitU);
        for (int r = 0; r < 5; ++r)
            for (int c = 0; c < 17; ++c)
                if (kVcd[r][c] == '#')
                {
                    const bool swept = ((float) c / 17.0f) <= sweepU;
                    isoRect (badgeC, ((float) c - 8.5f) * px + 1.2f, ((float) r - 2.5f) * px + 1.2f,
                             px, px, juce::Colours::black.withAlpha (0.45f));
                    isoRect (badgeC, ((float) c - 8.5f) * px, ((float) r - 2.5f) * px,
                             px - 0.2f, px - 0.2f, swept ? B : A);
                }

        // Twin glowing OSD stereo level bars below VCD badge
        for (int ch = 0; ch < 2; ++ch)
        {
            const float lvl = ch == 0 ? envL : envR;
            const float by  = horizonY * 0.64f + (float) ch * 12.0f;
            for (int seg = 0; seg < 12; ++seg)
            {
                const float sx0 = 158.0f + (float) seg * 7.8f;
                const bool lit = lvl * 12.0f > (float) seg;
                if (! lit && bare) continue;
                rect (sx0, by, 6.2f, 7.0f, lit ? (seg >= 8 ? B : A) : ink.withAlpha (0.14f));
            }
        }

        // Karaoke sweep beam linking seamlessly into WovenScope seam (NO full hard wall!)
        seamGlowBridge (horizonY * 0.82f, B, 14.0f);
        rect (14.0f, horizonY - 2.5f, juce::jmax (0.0f, seamX - 14.0f), 2.5f, B.withAlpha (0.85f));
        rect (seamX, horizonY - 2.5f, juce::jmax (0.0f, 396.0f - seamX), 2.5f, ink.withAlpha (0.20f));
        rect (seamX - 2.0f, horizonY - 6.0f, 4.0f, 9.5f, juce::Colours::white);
    }

    // =========================================================================
    // 11: DOLPHIN DECK -- 2000s Car Audio OEL Ocean + Leaping Pixel Dolphin!
    // =========================================================================
    void drawDolphinDeck()
    {
        softScopeBed (A, 0.14f, 0.03f);

        // Glowing sunset-orange & cyan OEL sonar rings radiating from behind the leaping dolphin
        const Pt sonarC (seamX, horizonY + 6.0f);
        for (int rIdx = 1; rIdx <= 3; ++rIdx)
        {
            const float rad = (float) rIdx * (24.0f + 8.0f * mid) + 8.0f * frac (time * 0.45f);
            const Ink rc = (rIdx == 1) ? B : A;
            arc (sonarC, rad - 1.2f, rad, pi * 1.04f, pi * 1.96f, 28,
                 rc.withAlpha (0.34f / (float) rIdx + 0.18f * highHit),
                 rc.withAlpha (0.34f / (float) rIdx + 0.18f * highHit));
        }

        // Iconic car-audio dot-matrix cyan ocean waves with dynamic swells + underwater reflection!
        constexpr int waveCols = 48;
        const float cw = 410.0f / (float) waveCols;
        const float maxWaveH = juce::jmax (20.0f, horizonY * 0.40f);
        auto waveCrestY = [&] (float u) -> float
        {
            const float swell = 0.5f + 0.5f * std::sin (u * tau * 2.2f - time * 1.55f);
            const float amp   = sampleHorizonAmp (u);
            return horizonY - 2.0f - maxWaveH * (0.22f * swell + 0.78f * amp);
        };

        for (int i = 0; i < waveCols; ++i)
        {
            const float u = ((float) i + 0.5f) / (float) waveCols;
            const float topY = waveCrestY (u);
            const float x = (float) i * cw + 0.8f;
            const float w = juce::jmax (1.5f, cw - 1.6f);
            for (float y = horizonY - 2.0f; y >= topY; y -= 4.0f)
            {
                const float depth = clamp01 ((horizonY - y) / maxWaveH);
                const Ink col = (y <= topY + 3.8f) ? B : mix (C, A, depth);
                rect (x, y, w, 2.8f, col.withAlpha (y <= topY + 3.8f ? 0.96f : 0.62f));
            }
            // Underwater dot-matrix shimmer seamlessly fading into the WovenScope bed (NO hard bar!)
            if (! bare)
            {
                const float refH = juce::jmin (20.0f, (horizonY - topY) * 0.45f);
                for (float ry = horizonY + 2.5f; ry < horizonY + 2.5f + refH; ry += 4.5f)
                    rect (x, ry, w, 2.2f, A.withAlpha (0.14f * (1.0f - (ry - horizonY) / 22.0f)));
            }
        }

        // LARGER ICONIC PIXEL DOLPHIN leaping heroically over the seamX wave crest on bass kicks!
        const float jump = clamp01 (0.42f * low + 0.88f * lowHit + 0.22f * mid);
        const float dUnit = juce::jlimit (1.5f, 4.0f, juce::jmin (clip.getWidth() / 118.0f, (horizonY * sy) / 28.0f));
        const float dW = 28.0f * dUnit;
        const float dH = 16.0f * dUnit;
        const float crestAtSeam = waveCrestY (splitU);
        const float dxCenter = clip.getX() + seamX * sx + std::sin (time * 1.3f) * 8.0f * unit * activity;
        const float dyTop = juce::jlimit (
            clip.getY() + 3.0f,
            clip.getY() + crestAtSeam * sy - dH * 0.40f,
            clip.getY() + crestAtSeam * sy - dH * (0.78f + 0.92f * jump));
        const juce::Rectangle<int> sprite (
            juce::roundToInt (dxCenter - dW * 0.5f),
            juce::roundToInt (dyTop),
            juce::roundToInt (dW),
            juce::roundToInt (dH));

        auto emitPx = [&] (juce::Rectangle<int> r, Ink col)
        {
            lab::appendClippedQuad (mesh, r.toFloat(), clip, col);
        };
        for (auto off : { juce::Point<int> (1, 0), juce::Point<int> (-1, 0),
                          juce::Point<int> (0, 1), juce::Point<int> (0, -1) })
            y2k::millennium::dolphinRuns (sprite.translated (off.x, off.y), bg, bg, emitPx);
        y2k::millennium::dolphinRuns (sprite, A, mix (A, B, 0.58f), emitPx);

        // Pixel splash droplets spraying from the wave crest on beats!
        for (int s : { -1, 1 })
            for (int k = 0; k < 5; ++k)
            {
                const float p = frac (time * 0.72f + (float) k * 0.20f);
                const float px = seamX + (float) s * (14.0f + 32.0f * p);
                const float py = crestAtSeam - (14.0f + 30.0f * jump) * 4.0f * p * (1.0f - p);
                rect (px - 1.6f, py - 1.6f, 3.2f, 3.2f,
                      (k % 2 ? B : A).withAlpha ((1.0f - p) * (0.40f + 0.60f * activity)));
            }

        // Car-deck flank stereo OEL micro-bars
        for (int s = 0; s < 2; ++s)
        {
            const float lvl = s == 0 ? envL : envR;
            const float bx = s == 0 ? 10.0f : 374.0f;
            for (int b = 0; b < 5; ++b)
            {
                const bool lit = lvl * 5.0f > (float) b;
                if (! lit && bare) continue;
                rect (bx + (float) b * 5.0f, 10.0f, 3.6f, 7.5f, lit ? (b >= 4 ? B : A) : A.withAlpha (0.16f));
            }
        }
    }

    // =========================================================================
    // 12: SHIBUYA PURIKURA -- Handcrafted Die-Cut Winged Heart Sticker & Lace
    // =========================================================================
    void drawShibuyaPurikura()
    {
        softScopeBed (A, 0.08f, 0.02f);

        const bool darkBg = bg.getPerceivedBrightness() < 0.5f;
        const Ink berryInk     = darkBg ? mix (juce::Colour (0xff2b0d35), A, 0.18f)
                                        : mix (ink, A, 0.18f);
        const Ink stickerWhite = juce::Colours::white;
        const Ink outerContour = darkBg ? stickerWhite : berryInk;
        const Ink stickerRim   = stickerWhite;
        const Ink wingCream    = mix (stickerWhite, A, 0.07f);
        const Ink wingBlush    = mix (stickerWhite, A, 0.28f);
        const Ink wingTipRose  = mix (stickerWhite, A, 0.42f);
        const Ink covertPink   = mix (stickerWhite, A, 0.19f);
        const Ink stitchInk    = mix (A, berryInk, 0.16f).withAlpha (0.76f);
        const Ink stitchMint   = B.withAlpha (0.82f);

        // Scalloped Purikura sticker-lace audio wave gently framing the WovenScope
        auto laceY = [&] (float u) -> Pt
        {
            const float scallop = std::abs (std::sin (u * pi * 18.0f)) * 5.2f;
            const float h = 3.0f + scallop + (15.5f + 11.5f * mid) * sampleHorizonAmp (u);
            return { 410.0f * u, horizonY - h };
        };
        strokeCurve (72, laceY, 4.4f, stickerWhite);
        strokeCurve (72, laceY, 2.0f, B);
        for (int i = 1; i < 18; i += 2)
        {
            const Pt p = laceY ((float) i / 18.0f);
            dot (p, 2.8f + 1.4f * highHit, stickerWhite);
            dot (p, 1.7f + 0.9f * highHit, i % 4 == 1 ? A : B);
        }

        // LUSH CENTERED WINGED HEART MEDALLION (hand-cut Purikura deco sticker)
        const Pt heartC (seamX, juce::jmax (38.0f, horizonY * 0.49f - 4.8f * lowHit));
        const float heartS = 1.22f + 0.17f * low + 0.22f * lowHit;
        seamGlowBridge (heartC.y + 12.0f, A, 22.0f);

        // Smooth curved organic feather lobe in isotropic coords around heartC
        auto drawPlumpLobe = [&] (Pt p0, Pt p1, Pt p2, float r0, float rMid, float rTip,
                                  float pad, Ink col, float uStart = 0.0f, float uEnd = 1.0f)
        {
            if (col.getFloatAlpha() <= 0.002f) return;
            constexpr int segs = 12;
            auto evalPos = [&] (float u) noexcept -> Pt
            {
                const float v = 1.0f - u;
                return p0 * (v * v) + p1 * (2.0f * v * u) + p2 * (u * u);
            };
            auto evalTan = [&] (float u) noexcept -> Pt
            {
                const Pt d = (p1 - p0) * (2.0f * (1.0f - u)) + (p2 - p1) * (2.0f * u);
                const float len = std::hypot (d.x, d.y);
                return len > 1.0e-4f ? Pt (d.x / len, d.y / len) : Pt (1.0f, 0.0f);
            };
            auto evalRad = [&] (float u) noexcept -> float
            {
                const float swell = 4.0f * u * (1.0f - u) * (rMid - 0.5f * (r0 + rTip));
                return juce::jmax (0.35f, lerp (r0, rTip, u) + swell + pad);
            };

            Pt prevA, prevB;
            for (int i = 0; i <= segs; ++i)
            {
                const float u = lerp (uStart, uEnd, (float) i / (float) segs);
                const Pt q = evalPos (u);
                const Pt t = evalTan (u);
                const Pt n (-t.y, t.x);
                const float r = evalRad (u);
                const Pt a = iso (heartC, q.x + n.x * r, q.y + n.y * r);
                const Pt b = iso (heartC, q.x - n.x * r, q.y - n.y * r);
                if (i > 0)
                    quad (prevA, a, b, prevB, col);
                prevA = a;
                prevB = b;
            }
            const Pt q0 = evalPos (uStart);
            const Pt q1 = evalPos (uEnd);
            dot (iso (heartC, q0.x, q0.y), evalRad (uStart), col, 0.0f, 16);
            dot (iso (heartC, q1.x, q1.y), evalRad (uEnd),   col, 0.0f, 20);
        };

        // Handcrafted Y2K Purikura die-cut angel wings (Left reacts to envL, Right to envR)
        struct FeatherDef
        {
            Pt p0, p1, p2;
            float r0, rMid, rTip;
        };

        for (float side : { -1.0f, 1.0f })
        {
            const float ch = side < 0.0f ? envL : envR;
            const float breath = 0.042f * std::sin (time * 2.35f + (side < 0.0f ? 0.0f : 0.75f));
            const float flap   = 0.19f * ch + 0.15f * lowHit + breath;
            const float wScale = (0.94f + 0.11f * ch + 0.07f * lowHit)
                               * juce::jlimit (0.86f, 1.14f, heartS * 0.78f);
            const float pivotX = side * 10.5f * heartS;
            const float pivotY = 0.5f * heartS;
            const float cF = std::cos (-flap);
            const float sF = std::sin (-flap);

            auto wPt = [&] (float lx, float ly, Pt shift = {}) noexcept -> Pt
            {
                const float sx0 = lx * wScale;
                const float sy0 = ly * wScale;
                const float rx  = sx0 * cF - sy0 * sF;
                const float ry  = sx0 * sF + sy0 * cF;
                return { pivotX + side * rx + shift.x, pivotY + ry + shift.y };
            };

            const float wWave0 = (1.2f + 1.4f * midHit) * std::sin (time * 3.1f + side * 0.5f);
            const float wWave1 = (1.0f + 1.1f * midHit) * std::sin (time * 3.1f - 0.7f + side * 0.5f);
            const float wWave2 = (0.8f + 0.8f * midHit) * std::sin (time * 3.1f - 1.4f + side * 0.5f);

            // Plump shoulder bridge + 4 soft scalloped cloud-feather tiers
            const FeatherDef feathers[5] = {
                { { 0.0f, -2.5f }, {  9.5f,  -7.0f }, { 18.0f,  -5.5f },         8.0f, 8.8f, 8.0f }, // shoulder pad
                { { 4.0f, -4.8f }, { 24.5f, -14.2f }, { 43.0f,  -8.0f + wWave0 }, 7.3f, 8.2f, 6.9f }, // top primary plume
                { { 4.8f, -0.4f }, { 21.5f,  -4.8f }, { 37.5f,   2.8f + wWave1 }, 7.0f, 7.6f, 6.5f }, // upper-mid plume
                { { 4.4f,  3.8f }, { 17.2f,   5.2f }, { 29.8f,  11.8f + wWave2 }, 6.4f, 6.8f, 5.9f }, // lower-mid plume
                { { 3.0f,  7.0f }, { 11.8f,  11.8f }, { 20.4f,  16.6f },          5.5f, 5.8f, 5.2f }  // bottom baby puff
            };

            auto drawWingSilhouette = [&] (float padUnits, Ink col, Pt shift = {})
            {
                for (int k = 0; k < 5; ++k)
                {
                    const auto& f = feathers[k];
                    drawPlumpLobe (wPt (f.p0.x, f.p0.y, shift),
                                   wPt (f.p1.x, f.p1.y, shift),
                                   wPt (f.p2.x, f.p2.y, shift),
                                   f.r0 * wScale, f.rMid * wScale, f.rTip * wScale,
                                   padUnits * wScale, col);
                }
            };

            // Pass 1: Warm craft paper drop shadow (subtle tactile lift)
            if (! bare)
                drawWingSilhouette (3.15f, ink.withAlpha (0.14f), { 1.5f, 2.1f });

            // Pass 2: Bold outer die-cut contour (berry-chocolate ink on light, white on dark)
            drawWingSilhouette (3.35f, outerContour);

            // Pass 3: Crisp white die-cut sticker rim wrapping all scalloped tiers cleanly
            drawWingSilhouette (1.85f, stickerRim);

            // Pass 4: Inner hand-inked marker contour inside the white sticker margin
            drawWingSilhouette (0.55f, berryInk.withAlpha (0.90f));

            // Pass 5: Creamy marshmallow pastel paper base fill
            drawWingSilhouette (-0.50f, wingCream);

            // Pass 6: Soft layered pastel blush shading inside outer feather tips
            for (int k = 1; k < 5; ++k)
            {
                const auto& f = feathers[k];
                const Ink tipCol = (k <= 2) ? wingBlush : mix (wingBlush, B, 0.14f);
                drawPlumpLobe (wPt (f.p0.x, f.p0.y), wPt (f.p1.x, f.p1.y), wPt (f.p2.x, f.p2.y),
                               f.r0 * wScale, f.rMid * wScale, f.rTip * wScale,
                               -1.55f * wScale, tipCol, 0.38f, 0.96f);
                drawPlumpLobe (wPt (f.p0.x, f.p0.y), wPt (f.p1.x, f.p1.y), wPt (f.p2.x, f.p2.y),
                               f.r0 * wScale, f.rMid * wScale, f.rTip * wScale,
                               -2.55f * wScale, wingTipRose.withAlpha (0.62f), 0.66f, 0.96f);
            }

            // Pass 7: Delicate hand-inked feather tuck creases (short curved notches between scallops)
            const Pt creaseDefs[3][3] = {
                { { 30.8f, -1.6f + wWave0 * 0.4f }, { 24.5f, -3.5f }, { 18.2f, -3.2f } },
                { { 24.8f,  7.4f + wWave1 * 0.4f }, { 19.6f,  5.6f }, { 14.4f,  4.2f } },
                { { 17.5f, 13.4f + wWave2 * 0.4f }, { 13.5f, 11.4f }, {  9.6f,  9.2f } }
            };
            for (int c = 0; c < 3; ++c)
            {
                const Pt c0 = wPt (creaseDefs[c][0].x, creaseDefs[c][0].y);
                const Pt c1 = wPt (creaseDefs[c][1].x, creaseDefs[c][1].y);
                const Pt c2 = wPt (creaseDefs[c][2].x, creaseDefs[c][2].y);
                auto evalC = [&] (float u) noexcept -> Pt
                {
                    const float v = 1.0f - u;
                    const Pt p = c0 * (v * v) + c1 * (2.0f * v * u) + c2 * (u * u);
                    return iso (heartC, p.x, p.y);
                };
                strokeCurve (6, evalC, 1.15f * wScale, berryInk.withAlpha (0.72f));
                dot (evalC (0.0f), 0.62f * wScale, berryInk.withAlpha (0.72f), 0.0f, 8);
                dot (evalC (1.0f), 0.52f * wScale, berryInk.withAlpha (0.60f), 0.0f, 8);
            }

            // Pass 8: Plump inner covert-feather scallop tier (2-layer cut craft paper feel!)
            const Pt covertPos[3] = { { 14.5f, -5.8f }, { 15.2f, 0.6f }, { 12.2f, 6.5f } };
            const float covertRad[3] = { 5.4f, 4.9f, 4.3f };
            for (int m = 0; m < 3; ++m)
            {
                const Pt rimP = wPt (covertPos[m].x + 0.9f, covertPos[m].y + 0.55f);
                dot (iso (heartC, rimP.x, rimP.y), (covertRad[m] + 0.75f) * wScale,
                     berryInk.withAlpha (0.50f), 0.0f, 16);
            }
            for (int m = 0; m < 3; ++m)
            {
                const Pt fillP = wPt (covertPos[m].x, covertPos[m].y);
                dot (iso (heartC, fillP.x, fillP.y), covertRad[m] * wScale, covertPink, 0.0f, 16);
            }
            // Soft shoulder cream highlight blending coverts seamlessly into the wing root
            const Pt shHi = wPt (8.5f, -3.8f);
            dot (iso (heartC, shHi.x, shHi.y), 5.0f * wScale, wingCream.withAlpha (0.85f), 0.0f, 14);

            // Pass 9: Tiny hand-stitched craft dashes & glossy gel-pen pearl accents
            const Pt& topF0 = feathers[1].p0;
            const Pt& topF1 = feathers[1].p1;
            const Pt& topF2 = feathers[1].p2;
            auto evalTopArch = [&] (float u) noexcept -> Pt
            {
                const float v = 1.0f - u;
                const Pt q = topF0 * (v * v) + topF1 * (2.0f * v * u) + topF2 * (u * u);
                return { q.x, q.y - 3.6f };
            };
            for (int st = 0; st < 4; ++st)
            {
                const float u0 = 0.22f + (float) st * 0.18f;
                const float u1 = u0 + 0.09f;
                const Pt a = evalTopArch (u0);
                const Pt b = evalTopArch (u1);
                const Pt pa = wPt (a.x, a.y);
                const Pt pb = wPt (b.x, b.y);
                const Ink sCol = (st % 2 == 0) ? stitchInk : stitchMint;
                line (iso (heartC, pa.x, pa.y), iso (heartC, pb.x, pb.y), 1.05f * wScale, sCol);
            }

            // Glossy white gel-pen highlight pills on upper feather crests + audio twinkle
            const Pt gl0 = wPt (37.5f, -11.6f + wWave0 * 0.7f);
            const Pt gl1 = wPt (33.5f, -1.6f + wWave1 * 0.7f);
            const Pt gl2 = wPt (13.8f, -7.2f);
            dot (iso (heartC, gl0.x, gl0.y), 2.15f * wScale, stickerWhite.withAlpha (0.94f), 0.0f, 12);
            dot (iso (heartC, gl1.x, gl1.y), 1.65f * wScale, stickerWhite.withAlpha (0.88f), 0.0f, 10);
            dot (iso (heartC, gl2.x, gl2.y), 1.35f * wScale, stickerWhite.withAlpha (0.90f), 0.0f, 10);

            if (highHit > 0.14f || ch > 0.45f)
            {
                const Pt tipSpark = wPt (47.5f, -15.5f + wWave0);
                star4 (iso (heartC, tipSpark.x, tipSpark.y),
                       (2.4f + 3.4f * highHit + 1.2f * ch) * wScale,
                       stickerWhite.withAlpha (0.78f + 0.22f * highHit));
            }
        }

        // Hero Center Heart Medallion (pasted cleanly over the wing roots with matching die-cut craft)
        auto drawHeart = [&] (Pt hc, float scaleMul, Ink fillCol, Pt shift = {})
        {
            const Pt c = iso (hc, shift.x, shift.y);
            const Pt lLobe = iso (c, -7.8f * scaleMul, -4.6f * scaleMul);
            const Pt rLobe = iso (c,  7.8f * scaleMul, -4.6f * scaleMul);
            const Pt tip   = iso (c,  0.0f,             16.0f * scaleMul);
            dot (lLobe, 9.5f * scaleMul, fillCol);
            dot (rLobe, 9.5f * scaleMul, fillCol);
            face (iso (c, -16.2f * scaleMul, -1.5f * scaleMul),
                  iso (c,  16.2f * scaleMul, -1.5f * scaleMul), tip, fillCol);
        };
        if (! bare)
            drawHeart (heartC, 1.24f * heartS, ink.withAlpha (0.16f), { 1.4f, 2.0f });
        drawHeart (heartC, 1.26f * heartS, outerContour);
        drawHeart (heartC, 1.14f * heartS, stickerRim);
        drawHeart (heartC, 1.03f * heartS, berryInk.withAlpha (0.90f));
        drawHeart (heartC, 0.96f * heartS, A);
        drawHeart (heartC, 0.66f * heartS, mix (A, stickerWhite, 0.34f));
        dot (iso (heartC, -6.4f * heartS, -5.8f * heartS), 3.1f * heartS, stickerWhite);
        dot (iso (heartC, -3.2f * heartS, -8.0f * heartS), 1.4f * heartS, stickerWhite.withAlpha (0.92f));
        star4 (iso (heartC, 7.2f * heartS, -5.2f * heartS), 4.2f + 3.6f * highHit, stickerWhite);

        // Mini Purikura charm heart stickers & sparkles flanking left & right (reacting to L/R stereo!)
        for (float s : { -1.0f, 1.0f })
        {
            const float ch = s < 0.0f ? envL : envR;
            const Pt miniH (juce::jlimit (30.0f, 380.0f, seamX + s * 138.0f),
                            horizonY * 0.44f - 7.5f * ch + 3.8f * std::sin (time * 1.4f + s));
            const float ms = 0.48f + 0.15f * ch + 0.13f * midHit;
            drawHeart (miniH, 1.26f * ms, outerContour);
            drawHeart (miniH, 1.12f * ms, stickerRim);
            drawHeart (miniH, 0.94f * ms, s < 0.0f ? B : A);

            const Pt st1 (juce::jlimit (22.0f, 388.0f, seamX + s * 98.0f), 20.0f + 4.5f * std::sin (time * 1.6f + s));
            const Pt st2 (juce::jlimit (18.0f, 392.0f, seamX + s * 174.0f), 32.0f - 5.5f * high);
            star4 (st1, 6.2f + 5.2f * highHit, s > 0 ? B : A);
            star4 (st2, 4.6f + 4.0f * midHit,  s > 0 ? A : B);
            dot (st1 + Pt (s * 14.0f, 12.0f), 2.7f, outerContour);
            dot (st1 + Pt (s * 14.0f, 12.0f), 1.7f, stickerWhite);
        }
    }

    // =========================================================================
    // 13: B1 RAVE -- Acid-Lime Vinyl Deck + Twin Subwoofers + Full-Canvas Lasers
    // =========================================================================
    void drawBasementRave()
    {
        softScopeBed (ink, 0.06f, 0.02f);

        // Full-canvas club strobe laser truss shooting straight through to the floor!
        const float beamA = 0.22f + 0.54f * clamp01 (mid + highHit);
        for (int i = 0; i < 4; ++i)
        {
            const float ox = 66.0f + (float) i * 92.0f;
            const float sweep = std::sin (time * (1.3f + 0.25f * (float) i) + (float) i * 1.4f) * (76.0f + 48.0f * mid);
            const Ink lCol = (i % 2 == 0) ? B : ink;
            gradQuadV ({ ox - 2.0f, 0.0f }, { ox + 2.0f, 0.0f },
                       { ox + sweep + 22.0f, 192.0f }, { ox + sweep - 22.0f, 192.0f },
                       lCol.withAlpha (beamA * 0.30f), lCol.withAlpha (0.0f));
            line ({ ox, 0.0f }, { ox + sweep, horizonY + 26.0f }, 1.25f + 1.1f * highHit, lCol.withAlpha (beamA));
        }

        // Center top-down Spinning Vinyl Turntable Platter
        const Pt deckC (seamX, horizonY * 0.50f);
        const float deckR = juce::jmin (44.0f, horizonY * 0.44f);
        dot (deckC, deckR + 2.2f, ink);
        dot (deckC, deckR, juce::Colour (0xff10100a));
        for (float rf : { 0.52f, 0.68f, 0.84f })
            dot (deckC, deckR * rf, mix (A, juce::Colours::white, 0.35f).withAlpha (0.30f), 0.85f);
        for (int k = 0; k < 14; ++k)
        {
            const float a = time * 1.65f + (float) k * (tau / 14.0f);
            dot (circle (deckC, deckR * 0.92f, a), 1.45f, (k % 3 == 0 ? B : A).withAlpha (0.88f));
        }
        const float lblR = deckR * (0.35f + 0.06f * lowHit);
        dot (deckC, lblR, B);
        line (circle (deckC, lblR * 0.85f, time * 1.65f), deckC, 2.2f, juce::Colour (0xff10100a));
        dot (deckC, deckR * 0.075f, bg);
        const Pt armPivot = iso (deckC, deckR * 1.22f, -deckR * 0.72f);
        const Pt armHead  = circle (deckC, deckR * (0.58f + 0.22f * mid), 0.42f + 0.16f * std::sin (time));
        dot (armPivot, 4.8f, ink);
        line (armPivot, armHead, 2.3f, ink);
        rect (armHead.x - 3.8f, armHead.y - 2.2f, 7.6f, 4.4f, B);

        // Left & Right bold B1 club subwoofer cabinets slamming outward on L/R bass kicks!
        for (int s = 0; s < 2; ++s)
        {
            const float ch = s == 0 ? envL : envR;
            const float slam = 1.0f + 0.28f * lowHit + 0.20f * ch;
            const float cx = s == 0 ? 46.0f : 364.0f;
            const Pt spC (cx, horizonY * 0.50f);
            const float boxS = juce::jmin (35.0f, horizonY * 0.38f);
            isoRect (spC, -boxS, -boxS, boxS * 2.0f, boxS * 2.0f, ink);
            isoRect (spC, -boxS + 2.2f, -boxS + 2.2f, boxS * 2.0f - 4.4f, boxS * 2.0f - 4.4f, bg);
            dot (spC, boxS * 0.80f, ink, 2.2f);
            dot (spC, boxS * 0.58f * slam, mix (B, ink, 0.30f));
            dot (spC, boxS * 0.29f * slam, B);
            dot (spC, boxS * 0.12f, ink);
        }

        // Bold industrial B1 hazard-stripe rail
        rect (0.0f, horizonY - 4.0f, 410.0f, 4.0f, ink);
        for (float hx = -10.0f; hx < 420.0f; hx += 16.0f)
        {
            const float shift = frac (time * 0.45f) * 16.0f;
            quad ({ hx + shift, horizonY - 4.0f }, { hx + shift + 7.0f, horizonY - 4.0f },
                  { hx + shift + 4.0f, horizonY }, { hx + shift - 3.0f, horizonY }, B);
        }
    }

    // =========================================================================
    // 14: FLIP PHONE -- Full-Canvas Nokia Dot-Matrix LCD + Big Hopping Pixel Pet
    // =========================================================================
    void drawFlipPhone()
    {
        const Ink lcdDark = ink;
        const Ink lcdMid  = ink.withAlpha (0.36f);
        const Ink lcdSoft = ink.withAlpha (0.14f);

        // Full-canvas dot-matrix LCD grid (0..196 unified monochrome screen!)
        if (! bare)
        {
            for (int gx = 0; gx < 410; gx += 6)
                rect ((float) gx, 0.0f, 0.6f, 196.0f, lcdSoft);
            for (int gy = 0; gy < 196; gy += 6)
                rect (0.0f, (float) gy, 410.0f, 0.6f, lcdSoft);
        }

        // Top Nokia/Docomo LCD Status Bar: 5-bar Signal Strength (L) + Loudness Battery (R)
        for (int i = 0; i < 5; ++i)
        {
            const float bh = 4.5f + (float) i * 2.8f;
            const bool lit = (activity * 0.45f + 0.55f * juce::jmax (low, mid)) * 5.0f > (float) i;
            rect (12.0f + (float) i * 6.2f, 22.0f - bh, 4.2f, bh, lit ? lcdDark : lcdSoft);
        }
        for (int d = 0; d < 7; ++d)
            rect (172.0f + (float) d * 10.0f, 12.0f, 3.0f, 3.0f, d == 3 ? lcdDark : lcdMid);
        rect (366.0f, 8.0f, 28.0f, 13.0f, lcdDark);
        rect (368.0f, 10.0f, 24.0f, 9.0f, bg);
        rect (394.0f, 11.5f, 3.5f, 6.0f, lcdDark);
        const int battBars = juce::jlimit (1, 4, 1 + (int) std::round (clamp01 (0.5f * low + 0.5f * mid) * 3.0f));
        for (int b = 0; b < battBars; ++b)
            rect (370.0f + (float) b * 5.4f, 11.5f, 4.0f, 6.0f, lcdDark);

        // Quantized LCD stepped waveform terrain along horizonY
        constexpr int steps = 44;
        const float sw = 410.0f / (float) steps;
        const float maxH = juce::jmax (18.0f, horizonY * 0.36f);
        auto lcdTerrainY = [&] (float u) -> float
        {
            return horizonY - 4.5f * std::round ((sampleHorizonAmp (u) * maxH) / 4.5f);
        };
        for (int i = 0; i < steps; ++i)
        {
            const float u = ((float) i + 0.5f) / (float) steps;
            const float ty = lcdTerrainY (u);
            rect ((float) i * sw, ty, sw + 0.4f, horizonY - ty, lcdSoft);
            rect ((float) i * sw, ty, sw + 0.4f, 2.8f, lcdDark);
        }

        // CHUNKY, EXPRESSIVE DOT-MATRIX PIXEL PET hopping on the waveform crest near seamX!
        const bool happyJump = (lowHit > 0.20f || midHit > 0.26f);
        const float hopY = (16.0f * lowHit + 7.0f * low);
        const float groundY = lcdTerrainY (splitU);
        const Pt petC (seamX, juce::jmax (38.0f, groundY - 22.0f - hopY));
        const float pSz = 4.6f;
        static constexpr const char* kPetIdle[8] = {
            ".11...11.",
            "111111111",
            "11.111.11",
            "111111111",
            "111.1.111",
            ".1111111.",
            "..11.11..",
            "..11.11.."
        };
        static constexpr const char* kPetHop[8] = {
            "11.....11",
            "111111111",
            "1.11111.1",
            "111111111",
            "11.111.11",
            "1.11111.1",
            "..1...1..",
            ".1.....1."
        };
        const auto* sprite = happyJump ? kPetHop : kPetIdle;
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 9; ++c)
                if (sprite[r][c] == '1')
                    isoRect (petC, ((float) c - 4.5f) * pSz, ((float) r - 4.0f) * pSz,
                             pSz - 0.55f, pSz - 0.55f, lcdDark);

        // Crisp floating pixel music notes popping on high frequencies!
        for (int n = 0; n < 2; ++n)
        {
            const float ph = frac (time * 0.55f + 0.5f * (float) n);
            const float side = n == 0 ? -1.0f : 1.0f;
            const Pt noteP = iso (petC, side * (28.0f + 10.0f * ph), -8.0f - 20.0f * ph);
            if (activity > 0.08f)
            {
                const float na = (1.0f - ph) * clamp01 (0.50f + 0.50f * highHit + 0.4f * high);
                const Ink nc = lcdDark.withAlpha (na);
                isoRect (noteP, -3.2f, 2.4f, 5.5f, 4.2f, nc);
                isoRect (noteP,  1.2f, -6.5f, 2.2f, 10.5f, nc);
                isoRect (noteP,  1.2f, -6.5f, 6.2f, 2.4f, nc);
            }
        }

        // Subtle dotted LCD separator ticks
        for (float x = 4.0f; x < 406.0f; x += 8.0f)
            rect (x, horizonY - 1.5f, 4.0f, 1.5f, lcdMid);
    }

    // =========================================================================
    // 15: AIR POP -- Glossy Inflatable Soda Ring + Bubbles Rising From Scope!
    // =========================================================================
    void drawAirPop()
    {
        softScopeBed (B, 0.14f, 0.02f);

        // Undulating glossy translucent soda meniscus melting smoothly down into the WovenScope bed!
        auto sodaTop = [&] (float u) -> Pt
        {
            const float wv = sampleWaveMono (u);
            const float amp = sampleHorizonAmp (u);
            const float y = horizonY - 6.0f - (24.0f + 16.0f * low) * amp - wv * (8.0f + 8.0f * mid);
            return { 410.0f * u, juce::jlimit (22.0f, horizonY + 2.0f, y) };
        };

        fillRibbon (68, sodaTop, horizonY + 34.0f, B.withAlpha (0.28f), B.withAlpha (0.0f));
        strokeCurve (68, sodaTop, 5.4f, B.withAlpha (0.34f));
        strokeCurve (68, sodaTop, 2.2f, B);
        strokeCurve (68, [&] (float u) { return sodaTop (u) - Pt (0.0f, 1.6f); },
                     1.2f, juce::Colours::white.withAlpha (0.90f));

        // JUICY INFLATABLE GLOSSY SODA RING buoying right on the seamX wave crest (NO lollipop stick!)
        const Pt crest = sodaTop (splitU);
        const Pt ringC (seamX, juce::jmax (32.0f, crest.y - 16.0f - 10.0f * lowHit));
        const float ringR = juce::jmin (33.0f, horizonY * 0.34f) * (1.0f + 0.14f * low + 0.18f * lowHit);
        seamGlowBridge (ringC.y + ringR * 0.5f * unit / sy, A, 22.0f);
        dot (ringC, ringR, A.withAlpha (0.20f));
        arc (ringC, ringR * 0.45f, ringR, 0.0f, tau, 36, A.withAlpha (0.86f), A.withAlpha (0.95f));
        dot (ringC, ringR * 0.45f, bg.withAlpha (bare ? 0.30f : 0.65f));
        dot (ringC, ringR, ink.withAlpha (0.42f), 1.4f);
        // Glossy plastic highlights
        arc (ringC, ringR * 0.62f, ringR * 0.86f, pi * 1.10f, pi * 1.58f, 16,
             juce::Colours::white.withAlpha (0.94f), juce::Colours::white.withAlpha (0.42f));
        dot (iso (ringC, ringR * 0.56f, ringR * 0.42f), ringR * 0.15f, juce::Colours::white.withAlpha (0.88f));

        // Buoyant translucent soda bubbles rising ALL THE WAY OUT OF THE WOVENSCOPE upward!
        for (int i = 0; i < 16; ++i)
        {
            const float u = ((float) i + 0.5f) / 16.0f + 0.018f * std::sin (time * 1.4f + (float) i);
            const float phase = frac (time * (0.20f + 0.045f * (float) (i % 4) + 0.15f * high) + (float) i * 0.37f);
            const float y = lerp (scopeY + 14.0f, 8.0f, phase);
            const float r = (4.2f + (float) ((i * 5) % 8)) * (0.68f + 0.55f * sampleHorizonAmp (u) + 0.35f * highHit);
            const float fade = clamp01 (std::sin (pi * phase) * 3.0f) * (0.38f + 0.62f * activity)
                             * (y > horizonY ? 0.45f : 1.0f);
            const Pt bp (410.0f * u, y);
            const Ink col = (i % 3 == 0) ? A : B;
            dot (bp, r, col.withAlpha (0.24f * fade));
            dot (bp, r, col.withAlpha (0.92f * fade), 1.4f);
            dot (iso (bp, -r * 0.30f, -r * 0.32f), r * 0.30f, juce::Colours::white.withAlpha (0.94f * fade));
        }
    }

    // =========================================================================
    // 16: MINI DV -- Full-Canvas Handycam Viewfinder + Large 6-Blade Iris
    // =========================================================================
    void drawMiniDv()
    {
        softScopeBed (ink, 0.05f, 0.02f);

        // Full-canvas Handycam viewfinder corner brackets (0..196 unified viewfinder!)
        corners (9.0f, 7.0f, 401.0f, 189.0f, 15.0f, 1.8f, ink.withAlpha (0.64f));

        // Top-left blinking REC indicator + crisp pixel "REC" glyph
        const float recPulse = clamp01 (0.42f + 0.58f * (0.5f + 0.5f * std::sin (time * 3.0f)) + 0.55f * lowHit);
        dot ({ 24.0f, 20.0f }, 5.0f + 1.6f * lowHit, A.withAlpha (recPulse));
        static constexpr const char* kRec[5] = {
            "###..###..###",
            "#..#.#...#...",
            "###..##..#...",
            "#.#..#...#...",
            "#..#.###..###"
        };
        const Pt recC (54.0f, 20.0f);
        for (int r = 0; r < 5; ++r)
            for (int c = 0; c < 13; ++c)
                if (kRec[r][c] == '#')
                    isoRect (recC, ((float) c - 6.5f) * 2.1f, ((float) r - 2.5f) * 2.1f,
                             2.0f, 2.0f, ink.withAlpha (0.82f));

        // Top-right L/R camcorder stereo audio monitor bars
        for (int ch = 0; ch < 2; ++ch)
        {
            const float lvl = ch == 0 ? envL : envR;
            const float by  = 14.0f + (float) ch * 7.2f;
            for (int seg = 0; seg < 10; ++seg)
            {
                const bool lit = lvl * 10.0f > (float) seg;
                if (! lit && bare) continue;
                rect (314.0f + (float) seg * 7.4f, by, 5.4f, 4.8f,
                      lit ? (seg >= 8 ? A : B) : ink.withAlpha (0.16f));
            }
        }

        // Larger Centerpiece at seamX: 6-Blade Mechanical Camera Aperture Iris (NO lollipop stick!)
        const Pt irisC (seamX, horizonY * 0.52f);
        const float outerR = juce::jmin (44.0f, horizonY * 0.44f);
        const float openF  = clamp01 (0.28f + 0.42f * low + 0.40f * lowHit);
        const float innerR = outerR * lerp (0.24f, 0.74f, openF);
        const float twist  = 0.35f + 0.46f * openF;

        dot (irisC, outerR + 2.5f, ink.withAlpha (0.72f), 1.8f);
        dot (irisC, outerR, bg.withAlpha (bare ? 0.52f : 0.90f));

        for (int b = 0; b < 6; ++b)
        {
            const float a0 = twist + (float) b * (tau / 6.0f);
            const float a1 = a0 + (tau / 6.0f);
            const Pt o0 = circle (irisC, outerR, a0);
            const Pt o1 = circle (irisC, outerR, a1);
            const Pt i0 = circle (irisC, innerR, a0 + 0.36f);
            const Pt i1 = circle (irisC, innerR, a1 + 0.36f);
            const Ink bladeCol = (b % 2 == 0) ? mix (ink, bg, 0.60f) : mix (B, bg, 0.66f);
            face (o0, o1, i1, bladeCol);
            face (o0, i1, i0, bladeCol);
            line (o0, i0, 1.35f, ink.withAlpha (0.86f));
            line (i0, i1, 1.25f, B.withAlpha (0.84f));
        }

        dot (irisC, innerR * 0.94f, bg.withAlpha (0.88f));
        dot (irisC, innerR * 0.56f, B.withAlpha (0.22f + 0.26f * highHit));
        dot (iso (irisC, -innerR * 0.25f, -innerR * 0.25f), juce::jmax (2.0f, innerR * 0.18f),
             juce::Colours::white.withAlpha (0.88f));

        // Auto-focus tracking brackets tightening sharply on highHit!
        const float afBox  = outerR * (1.26f - 0.18f * highHit) * (unit / sx);
        const float afBoxY = outerR * (1.26f - 0.18f * highHit) * (unit / sy);
        corners (irisC.x - afBox, irisC.y - afBoxY, irisC.x + afBox, irisC.y + afBoxY,
                 9.0f, 1.7f, highHit > 0.24f ? A : B.withAlpha (0.86f));

        // Sleek broken viewfinder exposure ticks along horizonY (NO solid cut bar!)
        for (int tx = 20; tx <= 390; tx += 15)
        {
            if (std::abs ((float) tx - seamX) < 16.0f) continue;
            const bool major = (tx % 45 == 0);
            line ({ (float) tx, horizonY - (major ? 5.0f : 2.5f) }, { (float) tx, horizonY + (major ? 2.5f : 0.0f) },
                  major ? 1.3f : 0.8f, major ? A : ink.withAlpha (0.38f));
        }
        seamGlowBridge (irisC.y + outerR * 0.7f * unit / sy, B, 14.0f);
    }

    // =========================================================================
    // 17: REDLINE 02 -- JDM Twin Tachometer & Boost HUD + Midnight Speed Track
    // =========================================================================
    void drawRedline()
    {
        softScopeBed (A, 0.09f, 0.02f);

        // Full-depth midnight asphalt perspective road stripes running THROUGH the WovenScope!
        const Pt vp (seamX, horizonY * 0.84f);
        for (float s : { -1.0f, 1.0f })
        {
            line ({ seamX + s * 22.0f, horizonY - 2.0f }, { seamX + s * 170.0f, 196.0f },
                  1.4f, A.withAlpha (0.34f));
            line ({ seamX + s * 28.0f, horizonY - 2.0f }, { seamX + s * 192.0f, 196.0f },
                  0.85f, B.withAlpha (0.24f));
        }
        for (int k = 0; k < 4; ++k)
        {
            const float f = frac (time * 0.70f + (float) k * 0.25f);
            const float y0 = lerp (horizonY + 2.0f, 192.0f, f * f);
            const float y1 = lerp (horizonY + 2.0f, 192.0f, clamp01 ((f + 0.09f) * (f + 0.09f)));
            line ({ seamX, y0 }, { seamX, y1 }, 1.2f + 1.8f * f, B.withAlpha (0.26f * f));
        }

        // Top brow: 10-LED JDM Sequential Shift-Light Bar
        const float shiftLvl = clamp01 (0.50f * low + 0.30f * mid + 0.48f * lowHit);
        for (int i = 0; i < 10; ++i)
        {
            const float lx = 112.0f + (float) i * 19.0f;
            const bool lit = shiftLvl * 10.0f > (float) i;
            if (! lit && bare) continue;
            const Ink col = (i >= 7) ? A : (i >= 4 ? B : mix (B, juce::Colours::white, 0.35f));
            rect (lx, 7.0f, 14.5f, 6.0f, lit ? col : ink.withAlpha (0.14f));
        }

        // Larger Twin JDM Circular Gauges flanking seamX
        const float gaugeR = juce::jmin (44.0f, horizonY * 0.42f);
        const Pt tachC  (juce::jlimit (54.0f, seamX - 48.0f, seamX * 0.48f), horizonY * 0.56f);
        const Pt boostC (juce::jlimit (seamX + 48.0f, 356.0f, seamX + (410.0f - seamX) * 0.52f), horizonY * 0.56f);

        auto drawGauge = [&] (Pt c, float val, float peakFlash, Ink mainCol, Ink hiCol)
        {
            const float aStart = pi * 0.78f;
            const float aSpan  = pi * 1.44f;
            dot (c, gaugeR + 2.2f, ink.withAlpha (0.48f), 1.8f);
            dot (c, gaugeR, bg.withAlpha (bare ? 0.55f : 0.92f));
            arc (c, gaugeR * 0.76f, gaugeR * 0.94f, aStart + aSpan * 0.72f, aStart + aSpan, 12,
                 mainCol.withAlpha (0.38f + 0.58f * peakFlash), mainCol.withAlpha (0.60f + 0.40f * peakFlash));
            constexpr int ticks = 15;
            for (int t = 0; t <= ticks; ++t)
            {
                const float f = (float) t / (float) ticks;
                const float a = aStart + f * aSpan;
                const bool lit = f <= val;
                const float rIn = (t % 3 == 0) ? gaugeR * 0.70f : gaugeR * 0.82f;
                const Ink tc = (f >= 0.72f) ? mainCol : (lit ? hiCol : ink.withAlpha (0.30f));
                line (circle (c, rIn, a), circle (c, gaugeR * 0.95f, a), t % 3 == 0 ? 1.9f : 1.0f, tc);
            }
            if (val > 0.02f)
                arc (c, gaugeR * 0.60f, gaugeR * 0.70f, aStart, aStart + aSpan * val, 18,
                     hiCol.withAlpha (0.24f), mainCol.withAlpha (0.82f));
            const float needleA = aStart + aSpan * clamp01 (val);
            const Pt tip  = circle (c, gaugeR * 0.89f, needleA);
            const Pt tail = circle (c, gaugeR * 0.22f, needleA + pi);
            if (glow > 0.04f && ! bare)
                line (tail, tip, 4.8f, mainCol.withAlpha (0.28f * glow));
            line (tail, tip, 2.3f, mainCol);
            line (c, tip, 0.95f, juce::Colours::white);
            dot (c, gaugeR * 0.16f, ink);
            dot (c, gaugeR * 0.08f, mainCol);
        };

        const float rpmVal   = clamp01 (0.14f + 0.58f * low + 0.34f * mid + 0.34f * lowHit);
        const float boostVal = clamp01 (0.10f + 0.54f * envR + 0.42f * high + 0.38f * highHit);
        drawGauge (tachC,  rpmVal,   lowHit,  A, B);
        drawGauge (boostC, boostVal, highHit, B, A);

        // Center speed-tunnel chevrons rushing straight toward the WovenScope seam!
        for (int k = 0; k < 4; ++k)
        {
            const float f = frac (time * 0.68f + (float) k * 0.25f);
            const float y = lerp (22.0f, horizonY - 2.0f, f * f);
            const float w = 4.0f + 18.0f * f;
            const Ink col = (k % 2 == 0) ? A : B;
            line ({ seamX - w, y - 4.0f }, { seamX, y + 3.5f }, 1.7f + f, col.withAlpha (0.38f + 0.60f * f));
            line ({ seamX + w, y - 4.0f }, { seamX, y + 3.5f }, 1.7f + f, col.withAlpha (0.38f + 0.60f * f));
        }

        // Tapered redline taillight horizon streaks flanking the open center road
        line ({ 8.0f, horizonY - 1.5f }, { seamX - 24.0f, horizonY - 1.5f }, 1.8f, A.withAlpha (0.70f));
        line ({ seamX + 24.0f, horizonY - 1.5f }, { 402.0f, horizonY - 1.5f }, 1.8f, A.withAlpha (0.70f));
    }

    // =========================================================================
    // Dispatch across all 18 visual themes (matches y2k::exclusive::index())
    // =========================================================================
    void draw (int id)
    {
        switch (id)
        {
            case 0:  drawPixelClassic();    break;
            case 1:  drawClassicDesktop();  break;
            case 2:  drawLunaDesktop();     break;
            case 3:  drawMirrorSilver();    break;
            case 4:  drawLiquidMercury();   break;
            case 5:  drawPaperWhite();      break;
            case 6:  drawLiquidGlass();     break;
            case 7:  drawNeonCyber();       break;
            case 8:  drawCrtTerminal();     break;
            case 9:  drawBlueberryMd();     break;
            case 10: drawMidnightVcd();     break;
            case 11: drawDolphinDeck();     break;
            case 12: drawShibuyaPurikura(); break;
            case 13: drawBasementRave();    break;
            case 14: drawFlipPhone();       break;
            case 15: drawAirPop();          break;
            case 16: drawMiniDv();          break;
            case 17: drawRedline();         break;
            default: drawPaperWhite();      break;
        }
    }
};
} // namespace y2k::loom
