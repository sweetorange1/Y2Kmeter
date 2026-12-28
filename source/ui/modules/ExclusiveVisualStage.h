#pragma once

#include "source/ui/modules/LabRenderUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// ==========================================================
// ExclusiveVisualStage -- 17 Theme-Exclusive 360-deg Polar
// Sound Ring Scenes (styles 0..11 & 13..17).
//
// Style 12 (Shibuya Purikura) lives untouched in
// VisualStageModule::buildPurikuraExclusive() as the visual
// gold standard for clarity, circular medallion framing,
// generous breathing room, and true 360-deg live audio reactivity.
//
// Invariants:
//   - Zero per-frame heap allocations (stack arrays only).
//   - 100% GL & CPU fallback parity via y2k::lab::appendClipped*.
//   - Strict clipping to ctx.clip & finite vertex coordinates.
//   - Dark/light polarity & Normal/Transparent/GreenScreen safe.
//   - Pure ASCII for cross-platform MSVC / Clang safety.
// ==========================================================
namespace y2k::polar_exclusive
{
    struct Context
    {
        std::vector<float>&    v;
        juce::Rectangle<float> clip;
        float cx = 0.0f;
        float cy = 0.0f;
        float R  = 0.0f; // minDim * 0.415f
        float u  = 0.0f; // R / 100.0f
        int   nBars = 64;
        int   barCountIdx = 2;
        bool  dark = true;
        bool  bare = false;
        bool  guides = true;
        bool  themeColorMode = true;

        const float* barL = nullptr;
        const float* barR = nullptr;
        const float* peakL = nullptr;
        const float* peakR = nullptr;
        const float* waveL = nullptr;
        const float* waveR = nullptr;
        int          waveCount = 0;

        const float* shockR = nullptr;
        const float* shockAlpha = nullptr;
        int          shockCount = 0;

        float bass = 0.0f;
        float mid  = 0.0f;
        float high = 0.0f;
        float kick = 0.0f;
        float stereoWidth = 0.35f;
        float stereoPan   = 0.0f;
        float correlation = 0.5f;
        float gate        = 0.0f;
        double phaseAngle = 0.0;
        double simTime    = 0.0;

        juce::Colour bg;
        juce::Colour ink;
        juce::Colour accentA;
        juce::Colour accentB;
        juce::Colour accentC;
        juce::Colour selAccent;
        juce::Colour faceCol;
        juce::Colour hlCol;
        juce::Colour shdwCol;
    };

    namespace detail
    {
        constexpr float kPi    = y2k::lab::kPi;
        constexpr float kTwoPi = y2k::lab::kTwoPi;

        inline float wrapPhase (double p, double mul) noexcept
        {
            return (float) std::fmod (p * mul, (double) kTwoPi);
        }

        inline float clamp01 (float x) noexcept
        {
            return std::isfinite (x) ? juce::jlimit (0.0f, 1.0f, x) : 0.0f;
        }

        inline float fract01 (float x) noexcept
        {
            return x - std::floor (x);
        }

        inline juce::Colour blend (juce::Colour a, juce::Colour b, float t) noexcept
        {
            return a.interpolatedWith (b, clamp01 (t));
        }

        inline juce::Colour alphaMul (juce::Colour c, float a) noexcept
        {
            return c.withMultipliedAlpha (clamp01 (a));
        }

        struct BandSample
        {
            float val = 0.0f;
            float pk  = 0.0f;
            float normIdx = 0.0f;
            bool  rightHalf = true;
        };

        // Smooth 3-tap mirrored stereo FFT sampling around 360 deg (0 = top, CW)
        inline BandSample sampleSpecSym (const Context& ctx, int slot, int totalSlots) noexcept
        {
            BandSample out;
            if (ctx.barL == nullptr || ctx.barR == nullptr || ctx.nBars <= 0 || totalSlots <= 1)
                return out;

            const int half = juce::jmax (1, totalSlots / 2);
            const int s = ((slot % totalSlots) + totalSlots) % totalSlots;
            const bool rightHalf = (s < half);
            const int halfIdx = rightHalf ? s : (totalSlots - 1 - s);
            // Focus the 360-deg ring on the musical 28 Hz .. ~8.5 kHz spectrum so the
            // bottom arc stays lively on real lossy-encoded music and live mixes.
            const int usableBars = juce::jmax (1, (ctx.nBars * 86) / 100);
            const int bin = juce::jlimit (0, usableBars - 1, (halfIdx * usableBars) / half);
            const int binM = juce::jmax (0, bin - 1);
            const int binP = juce::jmin (usableBars - 1, bin + 1);
            const float* src = rightHalf ? ctx.barR : ctx.barL;
            const float* pks = rightHalf ? ctx.peakR : ctx.peakL;

            out.val = clamp01 (0.22f * src[binM] + 0.56f * src[bin] + 0.22f * src[binP]);
            out.pk  = (pks != nullptr) ? clamp01 (pks[bin]) : out.val;
            out.normIdx = (float) halfIdx / (float) juce::jmax (1, half - 1);
            out.rightHalf = rightHalf;
            return out;
        }

        // Full 360-deg monotonic frequency wrap (bass -> mid -> high -> bass seam softened)
        inline BandSample sampleSpecFull (const Context& ctx, int slot, int totalSlots) noexcept
        {
            BandSample out;
            if (ctx.barL == nullptr || ctx.barR == nullptr || ctx.nBars <= 0 || totalSlots <= 1)
                return out;

            const int s = ((slot % totalSlots) + totalSlots) % totalSlots;
            const int usableBars = juce::jmax (1, (ctx.nBars * 86) / 100);
            const int bin = juce::jlimit (0, usableBars - 1, (s * usableBars) / totalSlots);
            const int binM = (bin + usableBars - 1) % usableBars;
            const int binP = (bin + 1) % usableBars;
            const float v0 = 0.5f * (ctx.barL[binM] + ctx.barR[binM]);
            const float v1 = 0.5f * (ctx.barL[bin]  + ctx.barR[bin]);
            const float v2 = 0.5f * (ctx.barL[binP] + ctx.barR[binP]);
            out.val = clamp01 (0.20f * v0 + 0.60f * v1 + 0.20f * v2);
            if (ctx.peakL != nullptr && ctx.peakR != nullptr)
                out.pk = clamp01 (0.5f * (ctx.peakL[bin] + ctx.peakR[bin]));
            else
                out.pk = out.val;
            out.normIdx = (float) s / (float) juce::jmax (1, totalSlots - 1);
            out.rightHalf = (s < totalSlots / 2);
            return out;
        }

        struct WaveSample
        {
            float mono = 0.0f;
            float side = 0.0f;
            float left = 0.0f;
            float right = 0.0f;
        };

        inline WaveSample sampleWave (const Context& ctx, float frac01) noexcept
        {
            WaveSample out;
            if (ctx.waveL == nullptr || ctx.waveR == nullptr || ctx.waveCount <= 0)
                return out;
            const int idx = juce::jlimit (0, ctx.waveCount - 1,
                                          (int) (fract01 (frac01) * (float) ctx.waveCount));
            const float l = std::isfinite (ctx.waveL[idx]) ? std::tanh (ctx.waveL[idx]) : 0.0f;
            const float r = std::isfinite (ctx.waveR[idx]) ? std::tanh (ctx.waveR[idx]) : 0.0f;
            out.left  = l;
            out.right = r;
            out.mono  = 0.5f * (l + r);
            out.side  = 0.5f * (l - r);
            return out;
        }

        // ---- Fast Clipped Drawing Primitives (zero allocs) ----
        inline void disc (const Context& ctx, float x, float y, float rad, juce::Colour col)
        {
            if (rad <= 0.25f || col.getFloatAlpha() <= 0.002f) return;
            const int segs = juce::jlimit (12, 48, (int) (std::sqrt (rad) * 5.2f) + 6);
            y2k::lab::appendClippedDisc (ctx.v, x, y, rad, col, ctx.clip, segs);
        }

        inline void ring (const Context& ctx, float x, float y, float rad, float thickness, juce::Colour col)
        {
            if (rad <= 0.5f || col.getFloatAlpha() <= 0.002f) return;
            const int segs = juce::jlimit (18, 64, (int) (std::sqrt (rad) * 6.0f) + 8);
            y2k::lab::appendClippedCircleOutline (ctx.v, x, y, rad, juce::jmax (0.80f, thickness), col, ctx.clip, segs);
        }

        inline void arc (const Context& ctx, float x, float y, float rIn, float rOut,
                         float a0, float a1, juce::Colour cIn, juce::Colour cOut, int segs = 0)
        {
            if (rOut <= rIn + 0.08f || a1 <= a0 + 1e-4f) return;
            if (cIn.getFloatAlpha() <= 0.002f && cOut.getFloatAlpha() <= 0.002f) return;
            const int n = (segs > 0) ? segs
                                     : juce::jlimit (4, 64, (int) ((a1 - a0) * std::sqrt (rOut) * 1.45f) + 2);
            y2k::lab::appendClippedRingArc (ctx.v, x, y, rIn, rOut, a0, a1, n, cIn, cOut, ctx.clip);
        }

        inline void line (const Context& ctx, float x0, float y0, float x1, float y1,
                          float halfW, juce::Colour col)
        {
            if (col.getFloatAlpha() <= 0.002f) return;
            y2k::lab::appendClippedLine (ctx.v, x0, y0, x1, y1, juce::jmax (0.45f, halfW), col, ctx.clip);
        }

        inline void rect (const Context& ctx, float x, float y, float w, float h, juce::Colour col)
        {
            if (w <= 0.05f || h <= 0.05f || col.getFloatAlpha() <= 0.002f) return;
            y2k::lab::appendClippedQuad (ctx.v, { x, y, w, h }, ctx.clip, col);
        }

        inline void tri (const Context& ctx, juce::Point<float> a, juce::Point<float> b,
                         juce::Point<float> c, juce::Colour col)
        {
            if (col.getFloatAlpha() <= 0.002f) return;
            y2k::lab::appendClippedTri (ctx.v,
                                        y2k::lab::makeColorVert (a.x, a.y, col),
                                        y2k::lab::makeColorVert (b.x, b.y, col),
                                        y2k::lab::makeColorVert (c.x, c.y, col),
                                        ctx.clip);
        }

        inline void quad (const Context& ctx, juce::Point<float> a, juce::Point<float> b,
                          juce::Point<float> c, juce::Point<float> d, juce::Colour col)
        {
            tri (ctx, a, b, c, col);
            tri (ctx, a, c, d, col);
        }

        inline void polyFill (const Context& ctx, float x, float y, float r, int sides,
                              float rot, juce::Colour col)
        {
            if (r <= 0.4f || sides < 3 || col.getFloatAlpha() <= 0.002f) return;
            const auto cv = y2k::lab::makeColorVert (x, y, col);
            const float step = kTwoPi / (float) sides;
            float px = x + std::cos (rot) * r;
            float py = y + std::sin (rot) * r;
            for (int i = 1; i <= sides; ++i)
            {
                const float a = rot + (float) i * step;
                const float nx = x + std::cos (a) * r;
                const float ny = y + std::sin (a) * r;
                y2k::lab::appendClippedTri (ctx.v, cv,
                                            y2k::lab::makeColorVert (px, py, col),
                                            y2k::lab::makeColorVert (nx, ny, col), ctx.clip);
                px = nx;
                py = ny;
            }
        }

        inline void polyOutline (const Context& ctx, float x, float y, float r, int sides,
                                 float rot, float halfW, juce::Colour col)
        {
            if (r <= 0.4f || sides < 3 || col.getFloatAlpha() <= 0.002f) return;
            const float step = kTwoPi / (float) sides;
            float px = x + std::cos (rot) * r;
            float py = y + std::sin (rot) * r;
            for (int i = 1; i <= sides; ++i)
            {
                const float a = rot + (float) i * step;
                const float nx = x + std::cos (a) * r;
                const float ny = y + std::sin (a) * r;
                line (ctx, px, py, nx, ny, halfW, col);
                px = nx;
                py = ny;
            }
        }

        inline void star (const Context& ctx, float x, float y, float rad, int points,
                          float rot, float innerRatio, juce::Colour col)
        {
            if (rad <= 0.4f || points < 2 || col.getFloatAlpha() <= 0.002f) return;
            const auto cv = y2k::lab::makeColorVert (x, y, col);
            const int total = points * 2;
            const float step = kTwoPi / (float) total;
            auto pt = [&] (int k) noexcept -> juce::Point<float>
            {
                const float a = rot - kPi * 0.5f + (float) k * step;
                const float rr = (k & 1) ? (rad * innerRatio) : rad;
                return { x + std::cos (a) * rr, y + std::sin (a) * rr };
            };
            auto prev = pt (0);
            for (int k = 1; k <= total; ++k)
            {
                const auto cur = pt (k % total);
                y2k::lab::appendClippedTri (ctx.v, cv,
                                            y2k::lab::makeColorVert (prev.x, prev.y, col),
                                            y2k::lab::makeColorVert (cur.x, cur.y, col), ctx.clip);
                prev = cur;
            }
        }

        inline void drawText (const Context& ctx, float cx, float cy, const char* text,
                              float heightPx, juce::Colour col)
        {
            if (! ctx.guides || heightPx < 5.0f || col.getFloatAlpha() <= 0.005f || text == nullptr)
                return;
            int len = 0;
            for (const char* s = text; *s != '\0'; ++s) ++len;
            if (len <= 0) return;
            const float px = heightPx / 7.0f;
            float x = cx - px * (float) (len * 6 - 1) * 0.5f;
            const float y = cy - heightPx * 0.5f;
            for (const char* s = text; *s != '\0'; ++s, x += px * 6.0f)
            {
                if (*s == ' ') continue;
                y2k::lab::appendBitmapGlyph (ctx.v, y2k::lab::glyphIndexForChar (*s),
                                             { x, y, px * 5.0f, heightPx }, col, ctx.clip);
            }
        }

        inline void screw (const Context& ctx, float x, float y, float r,
                           juce::Colour rimCol, juce::Colour capCol, juce::Colour slotCol,
                           float slotAngle = -0.78f)
        {
            disc (ctx, x, y, r, rimCol);
            disc (ctx, x, y, r * 0.78f, capCol);
            const float dx = std::cos (slotAngle) * r * 0.56f;
            const float dy = std::sin (slotAngle) * r * 0.56f;
            line (ctx, x - dx, y - dy, x + dx, y + dy, juce::jmax (0.55f, r * 0.22f), slotCol);
        }

        inline void cornerBrackets (const Context& ctx, float insetX, float insetY,
                                    float arm, float thick, juce::Colour col)
        {
            const float xL = ctx.clip.getX() + insetX;
            const float xR = ctx.clip.getRight() - insetX;
            const float yT = ctx.clip.getY() + insetY;
            const float yB = ctx.clip.getBottom() - insetY;
            if (xR - xL < arm * 2.4f || yB - yT < arm * 2.4f)
                return;
            rect (ctx, xL, yT, arm, thick, col);
            rect (ctx, xL, yT, thick, arm, col);
            rect (ctx, xR - arm, yT, arm, thick, col);
            rect (ctx, xR - thick, yT, thick, arm, col);
            rect (ctx, xL, yB - thick, arm, thick, col);
            rect (ctx, xL, yB - arm, thick, arm, col);
            rect (ctx, xR - arm, yB - thick, arm, thick, col);
            rect (ctx, xR - thick, yB - arm, thick, arm, col);
        }

        inline void drawShockwaves (const Context& ctx, float innerR, float maxR,
                                    juce::Colour col, float thick)
        {
            if (ctx.shockR == nullptr || ctx.shockAlpha == nullptr) return;
            for (int i = 0; i < ctx.shockCount; ++i)
            {
                const float a = ctx.shockAlpha[i];
                const float r01 = ctx.shockR[i];
                if (a > 0.02f && std::isfinite (r01))
                {
                    const float sr = innerR + clamp01 (r01) * (maxR - innerR);
                    if (sr < maxR - 1.5f * ctx.u)
                        ring (ctx, ctx.cx, ctx.cy, sr, thick,
                              alphaMul (col, a * (1.0f - clamp01 (r01) * 0.65f) * 0.65f));
                }
            }
        }

        // Quantized pixel-art circular ring (authentic 8-bit / Nokia dot-matrix)
        inline void pixelDisc (const Context& ctx, float cx, float cy, float radius,
                               float stepPx, juce::Colour fillCol, juce::Colour rimCol)
        {
            if (radius < 1.5f) return;
            const float st = juce::jmax (1.5f, std::floor (stepPx));
            const int rCells = juce::jlimit (1, 22, juce::roundToInt (radius / st));
            const float rSq = ((float) rCells + 0.18f) * ((float) rCells + 0.18f);
            const float icx = std::floor (cx);
            const float icy = std::floor (cy);

            auto inside = [rSq] (int gx, int gy) noexcept -> bool
            {
                return (float) (gx * gx + gy * gy) <= rSq;
            };

            for (int gy = -rCells; gy <= rCells; ++gy)
            {
                int xMax = -1;
                for (int gx = rCells; gx >= 0; --gx)
                {
                    if (inside (gx, gy)) { xMax = gx; break; }
                }
                if (xMax < 0) continue;

                const float py = icy + ((float) gy - 0.5f) * st;
                int fillMax = -1;
                for (int gx = xMax; gx >= 0; --gx)
                {
                    if (inside (gx + 1, gy) && inside (gx - 1, gy)
                        && inside (gx, gy + 1) && inside (gx, gy - 1))
                    {
                        fillMax = gx;
                        break;
                    }
                }

                if (fillMax >= 0 && fillCol.getFloatAlpha() > 0.002f)
                {
                    const float x0 = icx + ((float) (-fillMax) - 0.5f) * st;
                    rect (ctx, x0, py, (float) (fillMax * 2 + 1) * st, st, fillCol);
                }

                if (rimCol.getFloatAlpha() > 0.002f)
                {
                    if (fillMax < 0)
                    {
                        const float x0 = icx + ((float) (-xMax) - 0.5f) * st;
                        rect (ctx, x0, py, (float) (xMax * 2 + 1) * st, st, rimCol);
                    }
                    else if (xMax > fillMax)
                    {
                        const float rw = (float) (xMax - fillMax) * st;
                        rect (ctx, icx + ((float) (-xMax) - 0.5f) * st, py, rw, st, rimCol);
                        rect (ctx, icx + ((float) (fillMax + 1) - 0.5f) * st, py, rw, st, rimCol);
                    }
                }
            }
        }

        // Fill a 48- or 64-point smooth audio-reactive polar ring into a stack buffer
        template <size_t N>
        inline void buildHaloPoints (const Context& ctx, std::array<juce::Point<float>, N>& pts,
                                     float baseR, float specGain, float waveGain,
                                     float minR, float maxR, float rotOffset,
                                     bool useSideWave, float centerOffX = 0.0f) noexcept
        {
            constexpr int kN = (int) N;
            for (int i = 0; i < kN; ++i)
            {
                const float frac = (float) i / (float) kN;
                const float theta = -kPi * 0.5f + frac * kTwoPi + rotOffset;
                const auto sp = sampleSpecSym (ctx, i, kN);
                const auto wv = sampleWave (ctx, frac);
                const float wVal = useSideWave ? wv.side : wv.mono;
                const float r = juce::jlimit (minR, maxR,
                                              baseR + sp.val * specGain + wVal * waveGain);
                pts[(size_t) i] = { ctx.cx + centerOffX + std::cos (theta) * r,
                                    ctx.cy + std::sin (theta) * r };
            }
        }

        template <size_t N>
        inline void fillRadialFan (const Context& ctx, const std::array<juce::Point<float>, N>& pts,
                                   juce::Colour centerCol, juce::Colour edgeCol)
        {
            const auto cVert = y2k::lab::makeColorVert (ctx.cx, ctx.cy, centerCol);
            for (size_t i = 0; i < N; ++i)
            {
                const auto& p0 = pts[i];
                const auto& p1 = pts[(i + 1) % N];
                y2k::lab::appendClippedTri (ctx.v, cVert,
                                            y2k::lab::makeColorVert (p0.x, p0.y, edgeCol),
                                            y2k::lab::makeColorVert (p1.x, p1.y, edgeCol),
                                            ctx.clip);
            }
        }

        template <size_t N>
        inline void strokeClosedLoop (const Context& ctx, const std::array<juce::Point<float>, N>& pts,
                                      float halfW, juce::Colour col)
        {
            for (size_t i = 0; i < N; ++i)
            {
                const auto& a = pts[i];
                const auto& b = pts[(i + 1) % N];
                line (ctx, a.x, a.y, b.x, b.y, halfW, col);
            }
        }

        // ==========================================================
        // 00 Pixel Classic
        // Chunky 8-bit stepped pixel octagonal arcade bezel + crisp
        // pixel-stepped 360-deg dual-tone polar sound ring + pulsing
        // pixel star/diamond core + corner arcade LED ticks.
        // ==========================================================
        inline void drawPixelClassic (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float px = juce::jmax (2.0f, std::floor (2.6f * u));
            const float pulse = 1.0f + 0.018f * ctx.bass + 0.025f * ctx.kick;
            const float su = u * pulse;

            const auto darkRim  = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.45f) : ctx.ink;
            const auto shellCol = ctx.dark ? blend (ctx.bg, ctx.accentA, 0.22f)
                                           : blend (ctx.faceCol, ctx.accentA, 0.16f);
            const auto wellCol  = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.22f)
                                           : blend (ctx.bg, juce::Colours::white, 0.55f);
            const auto brightB  = ctx.dark ? blend (ctx.accentB, juce::Colours::white, 0.35f)
                                           : ctx.accentB;
            const float octRot = kPi / 8.0f;

            // 1. Airy pixel corner brackets + 3-band arcade LED ticks
            if (ctx.guides)
            {
                const float arm = juce::jlimit (6.0f, 12.0f, 11.0f * u);
                cornerBrackets (ctx, 5.0f, 5.0f, arm, px, alphaMul (ctx.accentA, 0.72f));
                const float availX = ctx.clip.getWidth() * 0.5f - ctx.R;
                if (availX > 12.0f * u)
                {
                    const float e[3] = { ctx.bass, ctx.mid, ctx.high };
                    for (int k = 0; k < 3; ++k)
                    {
                        const bool lit = e[k] > 0.22f;
                        const auto lc = lit ? (k == 2 ? brightB : ctx.accentA)
                                            : alphaMul (ctx.ink, 0.22f);
                        const float lx = ctx.clip.getX() + 10.0f + (float) k * (px * 2.2f);
                        const float ly = ctx.clip.getBottom() - 10.0f - px;
                        rect (ctx, std::floor (lx), std::floor (ly), px * 1.6f, px * 1.6f, lc);
                        const float rx = ctx.clip.getRight() - 10.0f - (float) (k + 1) * (px * 2.2f);
                        const float ry = ctx.clip.getY() + 10.0f;
                        rect (ctx, std::floor (rx), std::floor (ry), px * 1.6f, px * 1.6f, lc);
                    }
                }
            }

            // 2. Stepped 8-bit octagonal arcade bezel
            if (! ctx.bare)
                polyFill (ctx, cx + 2.5f * u, cy + 3.0f * u, 92.0f * su, 8, octRot,
                          alphaMul (juce::Colours::black, ctx.dark ? 0.36f : 0.14f));
            polyFill (ctx, cx, cy, 92.0f * su, 8, octRot, darkRim);
            polyFill (ctx, cx, cy, 88.0f * su, 8, octRot, ctx.accentA);
            polyFill (ctx, cx, cy, 84.0f * su, 8, octRot, shellCol);
            // 8 chunky corner arcade LED studs on octagon vertices
            for (int i = 0; i < 8; ++i)
            {
                const float a = octRot + (float) i * (kTwoPi / 8.0f);
                const auto sp = sampleSpecSym (ctx, i, 8);
                const float sx = std::floor (cx + std::cos (a) * 78.5f * su);
                const float sy = std::floor (cy + std::sin (a) * 78.5f * su);
                const auto sc = sp.val > 0.35f ? brightB : alphaMul (ctx.accentA, 0.55f);
                rect (ctx, sx - px, sy - px, px * 2.0f, px * 2.0f, darkRim);
                rect (ctx, sx - px * 0.65f, sy - px * 0.65f, px * 1.3f, px * 1.3f, sc);
            }

            // 3. Recessed octagonal inner screen well
            const float winR = 69.0f * u;
            polyFill (ctx, cx, cy, winR + 2.2f * u, 8, octRot, darkRim);
            polyFill (ctx, cx, cy, winR, 8, octRot, wellCol);

            // Pixel-dotted reticle circle
            if (ctx.guides && ctx.R >= 36.0f)
            {
                for (int i = 0; i < 32; ++i)
                {
                    const float a = (float) i * (kTwoPi / 32.0f);
                    const float gx = std::floor (cx + std::cos (a) * 58.0f * u);
                    const float gy = std::floor (cy + std::sin (a) * 58.0f * u);
                    rect (ctx, gx, gy, px * 0.75f, px * 0.75f, alphaMul (ctx.ink, 0.20f));
                }
            }

            // Pixel shockwaves
            drawShockwaves (ctx, 24.0f * u, winR - 4.0f * u, brightB, px * 0.7f);

            // 4. TRUE 360-deg pixel-stepped dual-tone polar sound ring
            const int slots = (ctx.barCountIdx <= 0) ? 24 : 32;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (25.5f + 2.2f * ctx.bass + 2.4f * ctx.kick) * u;
            const float maxLen = 34.0f * u;
            constexpr int kCells = 6;
            const float cellPitch = maxLen / (float) kCells;
            const float cellGap = juce::jmax (1.2f, cellPitch * 0.24f);
            const float rot = wrapPhase (ctx.phaseAngle, 0.14);

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep + rot;
                const float halfArc = slotStep * 0.34f;
                const float c0 = std::cos (a - halfArc), s0 = std::sin (a - halfArc);
                const float c1 = std::cos (a + halfArc), s1 = std::sin (a + halfArc);

                // Always keep 1 subtle floor pixel cell alive so the 360-deg ring reads clearly
                const float level = juce::jlimit (0.08f, 1.0f, 0.12f + sp.val * 0.92f);
                const int lit = juce::jlimit (1, kCells, (int) std::ceil (level * (float) kCells));
                for (int k = 0; k < lit; ++k)
                {
                    const float r0 = baseR + (float) k * cellPitch;
                    const float r1 = r0 + cellPitch - cellGap;
                    const float kt = (float) k / (float) (kCells - 1);
                    const auto cc = (k >= kCells - 2)
                                        ? blend (ctx.accentA, brightB, 0.65f + 0.35f * kt)
                                        : blend (ctx.accentA, ctx.accentB, kt * 0.45f);
                    const float segAlpha = (k + 1 == lit)
                                               ? juce::jlimit (0.45f, 1.0f, level * (float) kCells - (float) k + 0.35f)
                                               : 0.95f;
                    y2k::lab::appendClippedRingSectorPrecomp (ctx.v, cx, cy, r0, r1, c0, s0, c1, s1,
                                                              alphaMul (cc, segAlpha), alphaMul (cc, segAlpha),
                                                              ctx.clip);
                }

                // Crisp pixel peak-hold square dot
                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 4.0f * u, baseR + 2.0f * u + sp.pk * maxLen);
                    const float pkX = std::floor (cx + std::cos (a) * pkR);
                    const float pkY = std::floor (cy + std::sin (a) * pkR);
                    rect (ctx, pkX - px * 0.6f, pkY - px * 0.6f, px * 1.2f, px * 1.2f, brightB);
                }
            }

            // 5. Pulsing 8-bit pixel star/diamond core
            const float coreR = (15.5f + 3.2f * ctx.bass + 3.6f * ctx.kick) * u;
            pixelDisc (ctx, cx, cy, coreR + px, px, darkRim, ctx.accentA);
            pixelDisc (ctx, cx, cy, coreR * 0.76f, px, ctx.accentA, brightB);
            // Crisp center 4-point pixel diamond glint
            const float arm = juce::jmax (px * 1.5f, coreR * 0.56f);
            rect (ctx, std::floor (cx - arm), std::floor (cy - px * 0.5f), arm * 2.0f, px, juce::Colours::white);
            rect (ctx, std::floor (cx - px * 0.5f), std::floor (cy - arm), px, arm * 2.0f, juce::Colours::white);
        }

        // ==========================================================
        // 01 Classic Desktop
        // Win95 3D sunken/raised octagonal bevel instrument housing +
        // clean classic teal/navy(or dual) stepped 360-deg polar ring +
        // glossy raised center hub dial + 4 Win95 corner screws.
        // ==========================================================
        inline void drawClassicDesktop (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.015f * ctx.bass + 0.020f * ctx.kick;
            const float su = u * pulse;
            const float octRot = kPi / 8.0f;

            const auto rawBezel  = ctx.dark ? blend (ctx.faceCol, ctx.bg, 0.30f) : ctx.faceCol;
            const auto bezelFace = (std::abs (rawBezel.getPerceivedBrightness() - ctx.bg.getPerceivedBrightness()) < 0.08f)
                                       ? blend (rawBezel, ctx.ink, 0.14f)
                                       : rawBezel;
            const auto hiBevel   = ctx.dark ? blend (ctx.hlCol, juce::Colours::white, 0.50f) : juce::Colours::white;
            const auto shBevel   = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.55f)
                                            : blend (ctx.shdwCol, juce::Colours::black, 0.25f);
            const auto deepEdge  = ctx.dark ? juce::Colours::black : ctx.ink;
            const auto wellCol   = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.18f)
                                            : blend (ctx.bg, juce::Colours::white, 0.45f);

            // Helper for authentic 3D Win95 raised/sunken octagonal bevel
            auto drawBevelOctagon = [&] (float r, float bw, bool raised)
            {
                const auto topLeft  = raised ? hiBevel : shBevel;
                const auto botRight = raised ? shBevel : hiBevel;
                const float step = kTwoPi / 8.0f;
                for (int i = 0; i < 8; ++i)
                {
                    const float a0 = octRot + (float) i * step;
                    const float a1 = a0 + step;
                    const float midA = 0.5f * (a0 + a1);
                    const bool isTopLeft = (std::cos (midA) + std::sin (midA)) < 0.05f;
                    const auto ec = isTopLeft ? topLeft : botRight;
                    const juce::Point<float> o0 { cx + std::cos (a0) * r, cy + std::sin (a0) * r };
                    const juce::Point<float> o1 { cx + std::cos (a1) * r, cy + std::sin (a1) * r };
                    const juce::Point<float> i0 { cx + std::cos (a0) * (r - bw), cy + std::sin (a0) * (r - bw) };
                    const juce::Point<float> i1 { cx + std::cos (a1) * (r - bw), cy + std::sin (a1) * (r - bw) };
                    quad (ctx, o0, o1, i1, i0, ec);
                }
            };

            // 1. Raised Win95 octagonal instrument housing
            if (! ctx.bare)
                polyFill (ctx, cx + 2.2f * u, cy + 2.8f * u, 92.0f * su, 8, octRot,
                          alphaMul (juce::Colours::black, ctx.dark ? 0.34f : 0.14f));
            polyFill (ctx, cx, cy, 92.0f * su, 8, octRot, deepEdge);
            polyFill (ctx, cx, cy, 90.0f * su, 8, octRot, bezelFace);
            drawBevelOctagon (90.0f * su, 3.8f * su, true);

            // 4 Win95 corner screws at diagonal flange positions
            for (int q = 0; q < 4; ++q)
            {
                const float a = kPi * 0.25f + (float) q * (kPi * 0.5f);
                screw (ctx, cx + std::cos (a) * 76.5f * su, cy + std::sin (a) * 76.5f * su,
                       4.6f * su, shBevel, hiBevel, deepEdge, a + 0.4f);
            }

            // 2. Sunken 3D circular/octagonal instrument well
            const float winR = 65.5f * u;
            polyFill (ctx, cx, cy, winR + 4.8f * u, 8, octRot, bezelFace);
            drawBevelOctagon (winR + 4.8f * u, 3.2f * u, false);
            disc (ctx, cx, cy, winR + 1.4f * u, shBevel);
            disc (ctx, cx, cy, winR, wellCol);
            // Crisp Win95 sunken circular lip (dark top-left, bright bottom-right)
            arc (ctx, cx, cy, winR - 1.5f * u, winR + 0.6f * u, kPi * 0.78f, kPi * 1.78f, shBevel, shBevel, 24);
            arc (ctx, cx, cy, winR - 1.5f * u, winR + 0.6f * u, -kPi * 0.22f, kPi * 0.78f, hiBevel, hiBevel, 24);

            // Classic dotted Win95 scale rings
            if (ctx.guides && ctx.R >= 36.0f)
            {
                for (float gr : { 41.0f, 56.0f })
                {
                    for (int i = 0; i < 36; ++i)
                    {
                        const float a = (float) i * (kTwoPi / 36.0f);
                        const float d = juce::jmax (1.2f, 1.4f * u);
                        rect (ctx, cx + std::cos (a) * gr * u - d * 0.5f,
                              cy + std::sin (a) * gr * u - d * 0.5f, d, d, alphaMul (ctx.ink, 0.24f));
                    }
                }
            }

            drawShockwaves (ctx, 25.0f * u, winR - 3.0f * u, ctx.accentB, 1.6f * u);

            // 3. Clean classic teal/dual-tone stepped 360-deg polar ring
            const int slots = (ctx.barCountIdx <= 0) ? 28 : 36;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (26.5f + 1.8f * ctx.bass + 2.0f * ctx.kick) * u;
            const float maxLen = 32.5f * u;
            constexpr int kSteps = 6;
            const float stepLen = maxLen / (float) kSteps;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float halfArc = slotStep * 0.35f;
                const float c0 = std::cos (a - halfArc), s0 = std::sin (a - halfArc);
                const float c1 = std::cos (a + halfArc), s1 = std::sin (a + halfArc);
                const float lvl = juce::jlimit (0.08f, 1.0f, 0.10f + sp.val * 0.92f);
                const int lit = juce::jlimit (1, kSteps, (int) std::ceil (lvl * (float) kSteps));

                for (int k = 0; k < lit; ++k)
                {
                    const float r0 = baseR + (float) k * stepLen;
                    const float r1 = r0 + stepLen - juce::jmax (1.1f, 1.3f * u);
                    const auto cc = (k >= 4) ? ctx.accentB : ctx.accentA;
                    y2k::lab::appendClippedRingSectorPrecomp (ctx.v, cx, cy, r0, r1, c0, s0, c1, s1,
                                                              cc, cc, ctx.clip);
                }

                if (sp.pk > 0.08f)
                {
                    const float rPk = juce::jmin (winR - 3.2f * u, baseR + 1.8f * u + sp.pk * maxLen);
                    y2k::lab::appendClippedRingSectorPrecomp (ctx.v, cx, cy, rPk, rPk + juce::jmax (1.6f, 2.2f * u),
                                                              c0, s0, c1, s1, ctx.accentB, ctx.accentB, ctx.clip);
                }
            }

            // 4. Glossy raised 3D Win95 center hub dial
            const float coreR = (17.5f + 2.2f * ctx.bass + 2.5f * ctx.kick) * u;
            disc (ctx, cx + 1.0f * u, cy + 1.4f * u, coreR + 1.2f * u, alphaMul (deepEdge, 0.25f));
            disc (ctx, cx, cy, coreR + 1.5f * u, deepEdge);
            disc (ctx, cx, cy, coreR, bezelFace);
            arc (ctx, cx, cy, coreR - 2.6f * u, coreR, kPi * 0.78f, kPi * 1.78f, hiBevel, hiBevel, 20);
            arc (ctx, cx, cy, coreR - 2.6f * u, coreR, -kPi * 0.22f, kPi * 0.78f, shBevel, shBevel, 20);
            disc (ctx, cx, cy, coreR * 0.56f, ctx.accentA);
            disc (ctx, cx - coreR * 0.16f, cy - coreR * 0.16f, coreR * 0.20f, alphaMul (juce::Colours::white, 0.80f));
            // Rotating dial marker dot
            const float dialA = wrapPhase (ctx.phaseAngle, 0.85) - kPi * 0.5f;
            disc (ctx, cx + std::cos (dialA) * coreR * 0.74f, cy + std::sin (dialA) * coreR * 0.74f,
                  juce::jmax (1.3f, 2.0f * u), ctx.accentB);

            // 5. Restrained Win95 corner bevel ticks when roomy
            if (ctx.guides && ctx.clip.getWidth() * 0.5f > ctx.R * 1.12f)
            {
                const float sx = ctx.R * 1.06f;
                const float sy = ctx.R * 0.72f;
                for (float dx : { -1.0f, 1.0f })
                {
                    for (float dy : { -1.0f, 1.0f })
                    {
                        const float bx = cx + dx * sx - 3.5f * u;
                        const float by = cy + dy * sy - 3.5f * u;
                        rect (ctx, bx, by, 7.0f * u, 7.0f * u, shBevel);
                        rect (ctx, bx + 1.0f, by + 1.0f, 5.0f * u, 5.0f * u, bezelFace);
                        rect (ctx, bx + 2.0f, by + 2.0f, 3.0f * u, 3.0f * u,
                              (dy < 0.0f) ? ctx.accentA : ctx.accentB);
                    }
                }
            }
        }

        // ==========================================================
        // 02 Luna Desktop
        // Glossy Frutiger Aero aqua glass ring bezel + translucent
        // luminous 360-deg double-wave aqua/lime polar ring + glossy
        // orb core + floating glassy micro-bubbles.
        // ==========================================================
        inline void drawLunaDesktop (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.018f * ctx.bass + 0.024f * ctx.kick;
            const float su = u * pulse;

            const auto aqua = ctx.accentA;
            const auto lime = ctx.accentB;
            const auto glassWhite = juce::Colours::white;
            const auto glassShell = ctx.dark ? blend (aqua, glassWhite, 0.22f)
                                             : blend (aqua, glassWhite, 0.56f);
            const auto innerGlass = ctx.dark ? blend (ctx.bg, aqua, 0.14f)
                                             : blend (ctx.bg, aqua, 0.08f);

            // 1. Glossy Frutiger Aero aqua glass ring bezel
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.8f * u, 88.0f * su, alphaMul (aqua, ctx.dark ? 0.22f : 0.14f));
            disc (ctx, cx, cy, 88.5f * su, alphaMul (aqua, 0.90f));
            disc (ctx, cx, cy, 85.5f * su, glassShell);
            // Rich Aero top-left glossy glass dome crescent on bezel
            arc (ctx, cx, cy, 70.0f * su, 84.5f * su, -2.55f, -0.58f,
                 alphaMul (glassWhite, 0.12f), alphaMul (glassWhite, ctx.dark ? 0.55f : 0.88f), 26);
            // Warm lime bottom-right bounce sheen
            arc (ctx, cx, cy, 72.0f * su, 83.5f * su, 0.35f, 1.95f,
                 alphaMul (lime, 0.06f), alphaMul (lime, 0.42f), 20);
            ring (ctx, cx, cy, 85.5f * su, 1.4f * u, alphaMul (glassWhite, 0.72f));

            // 2. Clean glossy circular aqua lens window
            const float winR = 67.5f * u;
            disc (ctx, cx, cy, winR + 1.6f * u, alphaMul (aqua, 0.65f));
            disc (ctx, cx, cy, winR, innerGlass);
            arc (ctx, cx, cy, winR * 0.78f, winR * 0.96f, -2.50f, -0.82f,
                 alphaMul (glassWhite, 0.02f), alphaMul (glassWhite, ctx.dark ? 0.22f : 0.72f), 22);
            ring (ctx, cx, cy, winR, 1.2f * u, alphaMul (glassWhite, 0.65f));

            drawShockwaves (ctx, 24.0f * u, winR - 3.0f * u, lime, 1.8f * u);

            // 3. Translucent luminous 360-deg double-wave aqua/lime polar ring
            constexpr size_t kPts = 48;
            std::array<juce::Point<float>, kPts> aquaPts {};
            std::array<juce::Point<float>, kPts> limePts {};
            const float baseR = (35.0f + 2.6f * ctx.bass + 3.2f * ctx.kick) * u;
            buildHaloPoints (ctx, aquaPts, baseR, 21.0f * u, 3.8f * u, 23.0f * u, winR - 4.5f * u,
                             wrapPhase (ctx.phaseAngle, 0.16), false);
            buildHaloPoints (ctx, limePts, baseR * 0.91f, 16.5f * u, 5.0f * u, 22.0f * u, winR - 5.5f * u,
                             -wrapPhase (ctx.phaseAngle, 0.22), true,
                             juce::jlimit (-3.5f, 3.5f, ctx.stereoPan * 3.5f) * u);

            fillRadialFan (ctx, aquaPts, alphaMul (aqua, ctx.dark ? 0.14f : 0.08f),
                           alphaMul (aqua, ctx.dark ? 0.34f : 0.26f));
            fillRadialFan (ctx, limePts, alphaMul (lime, 0.05f),
                           alphaMul (lime, ctx.dark ? 0.24f : 0.20f));

            // Glossy double wave strokes (soft outer glass glow + sharp jewel core)
            strokeClosedLoop (ctx, limePts, juce::jmax (1.3f, 2.2f * u), alphaMul (lime, 0.32f));
            strokeClosedLoop (ctx, limePts, juce::jmax (0.85f, 1.35f * u), lime);
            strokeClosedLoop (ctx, aquaPts, juce::jmax (1.6f, 2.6f * u), alphaMul (glassWhite, ctx.dark ? 0.25f : 0.85f));
            strokeClosedLoop (ctx, aquaPts, juce::jmax (1.0f, 1.65f * u), aqua);

            // 16 glossy peak droplets orbiting the ring
            for (int i = 0; i < 16; ++i)
            {
                const int idx = i * ((int) kPts / 16);
                const auto sp = sampleSpecSym (ctx, idx, (int) kPts);
                if (sp.pk < 0.07f) continue;
                const float a = -kPi * 0.5f + ((float) idx / (float) kPts) * kTwoPi + wrapPhase (ctx.phaseAngle, 0.16);
                const float d = juce::jmin (winR - 3.5f * u,
                                            aquaPts[(size_t) idx].getDistanceFrom ({ cx, cy }) + (3.0f + sp.pk * 5.0f) * u);
                const float bx = cx + std::cos (a) * d;
                const float by = cy + std::sin (a) * d;
                const float br = juce::jmax (1.3f, (1.7f + sp.pk * 1.3f) * u);
                disc (ctx, bx, by, br, (i % 2 == 0) ? aqua : lime);
                disc (ctx, bx - br * 0.32f, by - br * 0.32f, br * 0.34f, alphaMul (glassWhite, 0.92f));
            }

            // 4. Glossy Frutiger Aero orb core
            const float orbR = (16.5f + 2.8f * ctx.bass + 3.4f * ctx.kick) * u;
            disc (ctx, cx, cy, orbR + 2.0f * u, alphaMul (aqua, 0.28f));
            disc (ctx, cx, cy, orbR, aqua);
            disc (ctx, cx, cy + orbR * 0.16f, orbR * 0.78f, alphaMul (lime, 0.42f));
            // Classic glossy Aero upper-left highlight lens
            disc (ctx, cx - orbR * 0.22f, cy - orbR * 0.28f, orbR * 0.46f, alphaMul (glassWhite, 0.52f));
            disc (ctx, cx - orbR * 0.30f, cy - orbR * 0.34f, orbR * 0.22f, alphaMul (glassWhite, 0.94f));
            arc (ctx, cx, cy, orbR * 0.68f, orbR * 0.92f, 0.55f, 2.35f,
                 alphaMul (glassWhite, 0.02f), alphaMul (glassWhite, 0.48f), 14);
            ring (ctx, cx, cy, orbR, 1.2f * u, alphaMul (glassWhite, 0.78f));

            // 5. Floating glassy micro-bubbles around the medallion
            const float availX = ctx.clip.getWidth() * 0.5f - 10.0f * u;
            if (ctx.guides && availX > ctx.R * 0.95f)
            {
                const float xSp = juce::jmin (availX, ctx.R * 1.18f);
                const float ySp = juce::jmin (ctx.clip.getHeight() * 0.5f - 10.0f * u, ctx.R * 0.78f);
                const float bPos[6][3] = {
                    { -0.96f, -0.78f, 6.8f }, { -1.06f, -0.45f, 3.8f },
                    {  0.98f, -0.70f, 5.5f }, {  1.04f,  0.65f, 7.2f },
                    {  0.86f,  0.86f, 3.6f }, { -0.92f,  0.74f, 5.2f }
                };
                for (int i = 0; i < 6; ++i)
                {
                    const float bob = std::sin (wrapPhase (ctx.simTime, 1.8 + 0.35 * (double) i) + (float) i) * 3.5f * u;
                    const float bx = cx + bPos[i][0] * xSp;
                    const float by = cy + bPos[i][1] * ySp + bob;
                    const float br = (bPos[i][2] + 1.2f * ctx.high) * u;
                    const auto bc = (i % 2 == 0) ? aqua : lime;
                    disc (ctx, bx, by, br, alphaMul (bc, ctx.dark ? 0.24f : 0.16f));
                    ring (ctx, bx, by, br, juce::jmax (0.85f, 1.1f * u), alphaMul (bc, 0.78f));
                    disc (ctx, bx - br * 0.32f, by - br * 0.32f, juce::jmax (0.9f, br * 0.28f),
                          alphaMul (glassWhite, 0.92f));
                }
            }
        }

        // ==========================================================
        // 03 Mirror Silver
        // Machined brushed-chrome circular goniometer dial with fine
        // degree ticks + crisp specular silver-cyan 360-deg polar
        // sound ring + polished metallic compass hub.
        // ==========================================================
        inline void drawMirrorSilver (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.014f * ctx.bass + 0.020f * ctx.kick;
            const float su = u * pulse;

            const auto chromeDark  = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.45f)
                                              : blend (ctx.ink, ctx.faceCol, 0.35f);
            const auto chromeMid   = ctx.dark ? blend (ctx.faceCol, ctx.hlCol, 0.30f) : ctx.faceCol;
            const auto chromeHi    = juce::Colours::white;
            const auto wellCol     = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.14f)
                                              : blend (ctx.bg, chromeHi, 0.55f);

            // 1. Machined brushed-chrome circular goniometer dial housing
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.6f * u, 90.0f * su, alphaMul (juce::Colours::black, 0.14f));
            disc (ctx, cx, cy, 90.0f * su, chromeDark);
            disc (ctx, cx, cy, 87.5f * su, chromeMid);
            // Brushed chrome dual opposite specular sheen arcs (anisotropic CNC glint!)
            arc (ctx, cx, cy, 70.0f * su, 87.0f * su, -2.55f, -0.75f,
                 alphaMul (chromeHi, 0.10f), alphaMul (chromeHi, 0.82f), 22);
            arc (ctx, cx, cy, 70.0f * su, 87.0f * su, 0.60f, 2.20f,
                 alphaMul (chromeHi, 0.08f), alphaMul (chromeHi, 0.58f), 20);
            arc (ctx, cx, cy, 70.0f * su, 87.0f * su, -0.65f, 0.50f,
                 alphaMul (chromeDark, 0.16f), alphaMul (chromeDark, 0.34f), 12);
            ring (ctx, cx, cy, 87.5f * su, 1.0f * u, alphaMul (chromeHi, 0.72f));

            // 72 precision CNC degree ticks on chapter ring
            const int ticks = (ctx.R < 42.0f) ? 36 : 72;
            for (int i = 0; i < ticks; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / (float) ticks);
                const bool maj = (i % (ticks / 12) == 0);
                const bool med = (i % (ticks / 36) == 0);
                const float r0 = (maj ? 72.0f : (med ? 76.0f : 79.0f)) * su;
                const float r1 = 83.5f * su;
                line (ctx, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                      cx + std::cos (a) * r1, cy + std::sin (a) * r1,
                      maj ? juce::jmax (0.85f, 1.15f * u) : juce::jmax (0.45f, 0.55f * u),
                      maj ? ctx.accentA : alphaMul (chromeDark, 0.58f));
            }

            // 2. Inner precision dial well
            const float winR = 68.5f * u;
            disc (ctx, cx, cy, winR + 1.6f * u, chromeDark);
            disc (ctx, cx, cy, winR, wellCol);
            if (ctx.guides && ctx.R >= 36.0f)
            {
                ring (ctx, cx, cy, 45.0f * u, 0.8f * u, alphaMul (chromeDark, 0.22f));
                ring (ctx, cx, cy, 60.0f * u, 0.8f * u, alphaMul (chromeDark, 0.22f));
            }

            drawShockwaves (ctx, 25.0f * u, winR - 3.0f * u, ctx.accentB, 1.3f * u);

            // 3. Crisp specular silver-cyan 360-deg polar sound ring
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (26.0f + 1.8f * ctx.bass + 2.2f * ctx.kick) * u;
            const float maxLen = 35.0f * u;
            std::array<juce::Point<float>, 48> tips {};

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float halfArc = slotStep * 0.34f;
                const float rEnd = baseR + (2.5f + sp.val * 32.5f) * u;
                const auto cMain = blend (ctx.accentA, ctx.accentB, sp.normIdx * 0.55f + sp.val * 0.25f);
                const auto cLit  = blend (cMain, chromeHi, 0.45f);
                const auto cShd  = blend (cMain, chromeDark, 0.35f);

                // Machined 2-facet split metallic spoke
                arc (ctx, cx, cy, baseR, rEnd, a - halfArc, a, cLit, cLit, 1);
                arc (ctx, cx, cy, baseR, rEnd, a, a + halfArc, cShd, cMain, 1);

                tips[(size_t) s] = { cx + std::cos (a) * (rEnd + 1.6f * u),
                                     cy + std::sin (a) * (rEnd + 1.6f * u) };

                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 3.0f * u, baseR + 3.0f * u + sp.pk * maxLen);
                    disc (ctx, cx + std::cos (a) * pkR, cy + std::sin (a) * pkR,
                          juce::jmax (1.1f, 1.45f * u), ctx.accentB);
                }
            }

            // Razor-clean continuous specular envelope ring
            for (int s = 0; s < slots; ++s)
            {
                const auto& p0 = tips[(size_t) s];
                const auto& p1 = tips[(size_t) ((s + 1) % slots)];
                line (ctx, p0.x, p0.y, p1.x, p1.y, juce::jmax (0.65f, 0.95f * u), alphaMul (ctx.accentA, 0.85f));
            }

            // 4. Polished metallic compass hub
            const float hubR = (17.5f + 2.2f * ctx.bass + 2.5f * ctx.kick) * u;
            disc (ctx, cx, cy, hubR + 1.5f * u, chromeDark);
            disc (ctx, cx, cy, hubR, chromeMid);
            arc (ctx, cx, cy, hubR * 0.55f, hubR * 0.96f, -2.5f, -0.6f,
                 alphaMul (chromeHi, 0.10f), alphaMul (chromeHi, 0.88f), 14);
            const float compassRot = wrapPhase (ctx.phaseAngle, 0.45);
            star (ctx, cx, cy, hubR * 0.82f, 4, compassRot, 0.24f, ctx.accentA);
            star (ctx, cx, cy, hubR * 0.52f, 4, compassRot + kPi * 0.25f, 0.28f, ctx.accentB);
            disc (ctx, cx, cy, hubR * 0.24f, chromeDark);
            disc (ctx, cx, cy, hubR * 0.14f, chromeHi);

            // 5. Minimal machined corner index arcs
            if (ctx.guides && ctx.clip.getWidth() * 0.5f > ctx.R * 1.08f)
            {
                for (int q = 0; q < 4; ++q)
                {
                    const float a = kPi * 0.25f + (float) q * (kPi * 0.5f);
                    arc (ctx, cx, cy, 95.5f * u, 98.5f * u, a - 0.18f, a + 0.18f,
                         alphaMul (ctx.accentA, 0.55f), alphaMul (ctx.accentB, 0.55f), 6);
                }
            }
        }

        // ==========================================================
        // 04 Liquid Mercury
        // Undulating organic molten-mercury outer ring halo + thick
        // specular liquid-chrome 360-deg polar wave ring with
        // acid-lime core glow + floating mercury droplets.
        // ==========================================================
        inline void drawLiquidMercury (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const auto silver = ctx.accentA;
            const auto lime   = ctx.accentB;
            const auto specW  = juce::Colours::white;
            const auto darkM  = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.45f)
                                         : blend (ctx.ink, silver, 0.35f);
            const auto wellCol = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.22f)
                                          : blend (ctx.bg, silver, 0.12f);

            // 1. Undulating organic molten-mercury outer ring halo
            constexpr int kHaloSegs = 64;
            const float t1 = wrapPhase (ctx.phaseAngle, 0.55);
            const float t2 = wrapPhase (ctx.simTime, 1.35);
            std::array<juce::Point<float>, kHaloSegs> outerP {}, innerP {}, sheenP {};
            for (int i = 0; i < kHaloSegs; ++i)
            {
                const float a = -kPi * 0.5f + ((float) i / (float) kHaloSegs) * kTwoPi;
                const float organic = 4.2f * std::sin (5.0f * a + t1)
                                    + 2.4f * std::cos (3.0f * a - t2)
                                    + 2.5f * ctx.bass * std::sin (7.0f * a + t2);
                const float rOut = (86.0f + organic) * u;
                const float rIn  = (71.5f + organic * 0.65f) * u;
                const float rSh  = (79.0f + organic * 0.85f) * u;
                outerP[(size_t) i] = { cx + std::cos (a) * rOut, cy + std::sin (a) * rOut };
                innerP[(size_t) i] = { cx + std::cos (a) * rIn,  cy + std::sin (a) * rIn };
                sheenP[(size_t) i] = { cx + std::cos (a) * rSh - 1.2f * u, cy + std::sin (a) * rSh - 1.4f * u };
            }

            // Inner dark obsidian mercury pool
            fillRadialFan (ctx, innerP, wellCol, blend (wellCol, silver, 0.10f));

            // Thick molten-mercury outer ring band
            for (int i = 0; i < kHaloSegs; ++i)
            {
                const int ni = (i + 1) % kHaloSegs;
                const float a = -kPi * 0.5f + ((float) i / (float) kHaloSegs) * kTwoPi;
                const float gloss = 0.5f + 0.5f * std::cos (a * 2.0f + 1.1f);
                const auto bodyCol = blend (darkM, silver, 0.35f + 0.55f * gloss);
                quad (ctx, innerP[(size_t) i], outerP[(size_t) i],
                      outerP[(size_t) ni], innerP[(size_t) ni], bodyCol);
            }
            strokeClosedLoop (ctx, outerP, juce::jmax (1.0f, 1.4f * u), blend (silver, specW, 0.45f));
            strokeClosedLoop (ctx, sheenP, juce::jmax (0.9f, 1.5f * u), alphaMul (specW, 0.72f));
            strokeClosedLoop (ctx, innerP, juce::jmax (0.8f, 1.1f * u), alphaMul (lime, 0.42f));

            // 2. Acid-lime radial core glow + shockwaves
            const float winR = 66.0f * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, (36.0f + 10.0f * ctx.bass + 8.0f * ctx.kick) * u,
                      alphaMul (lime, ctx.dark ? 0.14f : 0.10f));
            drawShockwaves (ctx, 22.0f * u, winR - 3.0f * u, lime, 1.6f * u);

            // 3. Thick specular liquid-chrome 360-deg polar wave ring
            constexpr size_t kPts = 64;
            std::array<juce::Point<float>, kPts> outerWave {}, innerWave {}, crestWave {};
            const float baseR = (38.0f + 2.8f * ctx.bass + 3.4f * ctx.kick) * u;
            const float spin = wrapPhase (ctx.phaseAngle, 0.25);
            for (size_t i = 0; i < kPts; ++i)
            {
                const float frac = (float) i / (float) kPts;
                const float a = -kPi * 0.5f + frac * kTwoPi + spin;
                const auto sp = sampleSpecSym (ctx, (int) i, (int) kPts);
                const auto wv = sampleWave (ctx, frac);
                const float thickness = (5.5f + sp.val * 7.0f + ctx.bass * 2.5f) * u;
                const float rMid = juce::jlimit (26.0f * u, winR - 7.0f * u,
                                                 baseR + sp.val * 17.5f * u + wv.mono * 4.5f * u);
                const float rO = juce::jmin (winR - 2.5f * u, rMid + thickness * 0.55f);
                const float rI = juce::jmax (19.0f * u, rMid - thickness * 0.45f);
                outerWave[i] = { cx + std::cos (a) * rO, cy + std::sin (a) * rO };
                innerWave[i] = { cx + std::cos (a) * rI, cy + std::sin (a) * rI };
                crestWave[i] = { cx + std::cos (a) * (rMid + thickness * 0.14f) - 0.8f * u,
                                 cy + std::sin (a) * (rMid + thickness * 0.14f) - 1.0f * u };
            }

            // Fill thick liquid-metal ribbon band
            for (size_t i = 0; i < kPts; ++i)
            {
                const size_t ni = (i + 1) % kPts;
                const auto sp = sampleSpecSym (ctx, (int) i, (int) kPts);
                const auto cBand = blend (silver, specW, 0.22f + 0.42f * sp.val);
                quad (ctx, innerWave[i], outerWave[i], outerWave[ni], innerWave[ni], cBand);
            }
            // Razor liquid specular highlight & acid-lime underside reflection
            strokeClosedLoop (ctx, innerWave, juce::jmax (0.85f, 1.35f * u), alphaMul (lime, 0.88f));
            strokeClosedLoop (ctx, crestWave, juce::jmax (0.85f, 1.35f * u), alphaMul (specW, 0.90f));
            strokeClosedLoop (ctx, outerWave, juce::jmax (0.75f, 1.05f * u), silver);

            // 12 acid-lime high-energy peak beads
            for (int i = 0; i < 12; ++i)
            {
                const size_t idx = (size_t) (i * ((int) kPts / 12));
                const auto sp = sampleSpecSym (ctx, (int) idx, (int) kPts);
                if (sp.pk < 0.08f) continue;
                const float a = -kPi * 0.5f + ((float) idx / (float) kPts) * kTwoPi + spin;
                const float d = juce::jmin (winR - 2.0f * u,
                                            outerWave[idx].getDistanceFrom ({ cx, cy }) + (2.5f + sp.pk * 4.5f) * u);
                disc (ctx, cx + std::cos (a) * d, cy + std::sin (a) * d,
                      juce::jmax (1.3f, (1.6f + sp.pk * 1.4f) * u), lime);
            }

            // 4. Glowing acid-lime mercury core
            const float coreR = (14.5f + 3.0f * ctx.bass + 3.8f * ctx.kick) * u;
            disc (ctx, cx, cy, coreR + 2.8f * u, alphaMul (lime, 0.34f));
            disc (ctx, cx, cy, coreR, silver);
            disc (ctx, cx, cy, coreR * 0.72f, lime);
            disc (ctx, cx - coreR * 0.26f, cy - coreR * 0.28f, coreR * 0.26f, alphaMul (specW, 0.92f));

            // 5. Floating molten mercury droplets outside the halo
            const float availX = ctx.clip.getWidth() * 0.5f - 10.0f * u;
            if (ctx.guides && availX > ctx.R * 0.96f)
            {
                const float xSp = juce::jmin (availX, ctx.R * 1.18f);
                const float ySp = juce::jmin (ctx.clip.getHeight() * 0.5f - 10.0f * u, ctx.R * 0.78f);
                const float drops[5][3] = {
                    { -0.98f, -0.72f, 6.2f }, {  1.00f, -0.68f, 5.4f },
                    {  0.96f,  0.74f, 6.8f }, { -0.94f,  0.76f, 4.8f },
                    {  1.08f,  0.04f, 3.8f }
                };
                for (int i = 0; i < 5; ++i)
                {
                    const float drift = std::sin (t2 + (float) i * 1.5f) * 3.0f * u;
                    const float dx = cx + drops[i][0] * xSp;
                    const float dy = cy + drops[i][1] * ySp + drift;
                    const float dr = (drops[i][2] + 1.2f * ctx.high) * u;
                    disc (ctx, dx, dy, dr, darkM);
                    disc (ctx, dx, dy, dr * 0.86f, silver);
                    arc (ctx, dx, dy, dr * 0.50f, dr * 0.82f, 0.3f, 2.2f,
                         alphaMul (lime, 0.05f), alphaMul (lime, 0.72f), 10);
                    disc (ctx, dx - dr * 0.28f, dy - dr * 0.30f, juce::jmax (0.9f, dr * 0.30f), specW);
                }
            }
        }

        // ==========================================================
        // 05 Paper White
        // Minimalist Swiss/architectural fine hairline compass ring +
        // crisp vermilion/ink dual 360-deg polar telemetry wave ring +
        // drafting crosshair center + subtle radial tick marks.
        // ==========================================================
        inline void drawPaperWhite (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const auto draftInk  = ctx.accentA;
            const auto vermilion = ctx.accentB;
            const auto paperWell = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.08f)
                                            : blend (ctx.bg, juce::Colours::white, 0.35f);
            const auto fineLine  = alphaMul (ctx.ink, ctx.dark ? 0.32f : 0.22f);
            const float hairline = juce::jmax (0.50f, 0.65f * u);

            // 1. Minimalist Swiss/architectural fine hairline compass ring
            const float outerR = 86.0f * u;
            const float winR   = 68.0f * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, outerR, paperWell);
            ring (ctx, cx, cy, outerR, juce::jmax (1.0f, 1.35f * u), alphaMul (ctx.ink, 0.78f));
            ring (ctx, cx, cy, winR, juce::jmax (0.85f, 1.0f * u), fineLine);
            if (ctx.guides && ctx.R >= 36.0f)
            {
                ring (ctx, cx, cy, 48.0f * u, hairline * 1.4f, alphaMul (ctx.ink, 0.14f));
                ring (ctx, cx, cy, 30.0f * u, hairline * 1.4f, alphaMul (ctx.ink, 0.16f));
            }

            // 36 crisp architectural radial tick marks around compass perimeter
            for (int i = 0; i < 36; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / 36.0f);
                const bool card = (i % 9 == 0);
                const bool maj  = (i % 3 == 0);
                const float r0 = (card ? 73.5f : (maj ? 78.0f : 81.5f)) * u;
                const float r1 = outerR;
                line (ctx, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                      cx + std::cos (a) * r1, cy + std::sin (a) * r1,
                      card ? juce::jmax (0.85f, 1.1f * u) : hairline,
                      card ? vermilion : alphaMul (ctx.ink, maj ? 0.62f : 0.32f));
            }

            drawShockwaves (ctx, 24.0f * u, winR - 2.0f * u, vermilion, 1.1f * u);

            // 2. Crisp ink radial telemetry needles (360-deg FFT spokes)
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (26.5f + 1.5f * ctx.bass + 1.8f * ctx.kick) * u;
            const float maxLen = 35.5f * u;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float rEnd = baseR + (2.0f + sp.val * 32.0f) * u;
                line (ctx, cx + std::cos (a) * baseR, cy + std::sin (a) * baseR,
                      cx + std::cos (a) * rEnd, cy + std::sin (a) * rEnd,
                      juce::jmax (0.65f, 0.85f * u), alphaMul (draftInk, 0.52f + 0.44f * sp.val));
                // Tiny architectural caliper end-tick
                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 2.5f * u, baseR + 2.5f * u + sp.pk * maxLen);
                    const float px = cx + std::cos (a) * pkR;
                    const float py = cy + std::sin (a) * pkR;
                    const float dotS = juce::jmax (1.5f, 2.0f * u);
                    rect (ctx, px - dotS * 0.5f, py - dotS * 0.5f, dotS, dotS,
                          (sp.pk > 0.55f) ? vermilion : draftInk);
                }
            }

            // 3. Continuous Swiss vermilion 360-deg polar telemetry wave ring
            constexpr size_t kPts = 64;
            std::array<juce::Point<float>, kPts> vermPts {};
            std::array<juce::Point<float>, kPts> inkPts {};
            buildHaloPoints (ctx, vermPts, (33.5f + 2.2f * ctx.bass + 2.8f * ctx.kick) * u,
                             24.5f * u, 4.2f * u, 22.0f * u, winR - 3.5f * u,
                             wrapPhase (ctx.phaseAngle, 0.10), false);
            buildHaloPoints (ctx, inkPts, 30.0f * u, 16.0f * u, 5.2f * u, 21.0f * u, winR - 5.0f * u,
                             -wrapPhase (ctx.phaseAngle, 0.14), true);

            fillRadialFan (ctx, vermPts, alphaMul (vermilion, 0.02f), alphaMul (vermilion, 0.12f));
            strokeClosedLoop (ctx, inkPts, juce::jmax (0.65f, 0.90f * u), alphaMul (draftInk, 0.72f));
            strokeClosedLoop (ctx, vermPts, juce::jmax (1.0f, 1.55f * u), vermilion);

            // 4. Drafting crosshair center
            const float coreR = (16.5f + 1.8f * ctx.bass + 2.2f * ctx.kick) * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, coreR, paperWell);
            ring (ctx, cx, cy, coreR, juce::jmax (0.85f, 1.15f * u), draftInk);
            const float chLen = coreR * 0.78f;
            line (ctx, cx - chLen, cy, cx + chLen, cy, hairline, alphaMul (draftInk, 0.75f));
            line (ctx, cx, cy - chLen, cx, cy + chLen, hairline, alphaMul (draftInk, 0.75f));
            disc (ctx, cx, cy, (3.6f + 1.8f * ctx.bass + 2.0f * ctx.kick) * u, vermilion);

            // 5. Minimal Swiss corner registration crosshairs (+)
            const float availX = ctx.clip.getWidth() * 0.5f - 12.0f * u;
            if (ctx.guides && availX > ctx.R * 0.98f)
            {
                const float xSp = juce::jmin (availX, ctx.R * 1.15f);
                const float ySp = juce::jmin (ctx.clip.getHeight() * 0.5f - 12.0f * u, ctx.R * 0.76f);
                const float cr = 5.5f * u;
                for (float dx : { -1.0f, 1.0f })
                {
                    for (float dy : { -1.0f, 1.0f })
                    {
                        const float rx = cx + dx * xSp;
                        const float ry = cy + dy * ySp;
                        line (ctx, rx - cr, ry, rx + cr, ry, hairline, alphaMul (ctx.ink, 0.45f));
                        line (ctx, rx, ry - cr, rx, ry + cr, hairline, alphaMul (ctx.ink, 0.45f));
                    }
                }
            }
        }

        // ==========================================================
        // 06 Liquid Glass
        // Translucent refractive crystal lens bezel with soft prism
        // highlights + iridescent aqua/rose 360-deg caustic polar
        // sound ring + glowing glass core droplet.
        // ==========================================================
        inline void drawLiquidGlass (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.016f * ctx.bass + 0.022f * ctx.kick;
            const float su = u * pulse;

            const auto lav  = ctx.accentA;
            const auto aqua = ctx.accentB;
            const auto rose = ctx.selAccent;
            const auto spec = juce::Colours::white;
            const auto wellCol = ctx.dark ? blend (ctx.bg, lav, 0.08f)
                                          : blend (ctx.bg, spec, 0.48f);

            // 1. Translucent refractive crystal lens bezel
            if (! ctx.bare)
                disc (ctx, cx, cy, 92.0f * su, alphaMul (aqua, ctx.dark ? 0.10f : 0.08f));
            // Chromatic prism outer rim split (aqua top-left, rose bottom-right)
            arc (ctx, cx, cy, 84.5f * su, 88.5f * su, -2.85f, -0.35f,
                 alphaMul (aqua, 0.45f), alphaMul (aqua, 0.85f), 26);
            arc (ctx, cx, cy, 84.5f * su, 88.5f * su, 0.25f, 2.75f,
                 alphaMul (rose, 0.45f), alphaMul (rose, 0.85f), 26);
            // Frosted translucent crystal ring body
            arc (ctx, cx, cy, 67.5f * su, 85.5f * su, 0.0f, kTwoPi,
                 alphaMul (lav, ctx.dark ? 0.16f : 0.18f),
                 alphaMul (spec, ctx.dark ? 0.26f : 0.44f), 48);
            // Soft broad refractive lens crescent highlight
            arc (ctx, cx, cy, 70.0f * su, 84.5f * su, -2.45f, -0.78f,
                 alphaMul (spec, 0.04f), alphaMul (spec, ctx.dark ? 0.56f : 0.82f), 22);
            ring (ctx, cx, cy, 86.0f * su, 1.0f * u, alphaMul (spec, ctx.dark ? 0.50f : 0.72f));

            // 2. Clear frosted crystal inner lens well
            const float winR = 67.0f * u;
            disc (ctx, cx, cy, winR, wellCol);
            ring (ctx, cx, cy, winR, 1.15f * u, alphaMul (spec, ctx.dark ? 0.40f : 0.65f));
            arc (ctx, cx, cy, winR * 0.80f, winR * 0.96f, -2.40f, -0.95f,
                 alphaMul (spec, 0.02f), alphaMul (spec, ctx.dark ? 0.18f : 0.55f), 18);

            drawShockwaves (ctx, 24.0f * u, winR - 3.0f * u, aqua, 1.8f * u);

            // 3. Iridescent aqua/rose 360-deg caustic polar sound ring
            constexpr size_t kPts = 64;
            std::array<juce::Point<float>, kPts> aquaPts {};
            std::array<juce::Point<float>, kPts> rosePts {};
            const float baseR = (35.5f + 2.8f * ctx.bass + 3.2f * ctx.kick) * u;
            const float spinA = wrapPhase (ctx.phaseAngle, 0.18);
            const float spinR = -wrapPhase (ctx.phaseAngle, 0.22);
            buildHaloPoints (ctx, aquaPts, baseR, 21.0f * u, 4.2f * u, 22.0f * u, winR - 4.0f * u, spinA, false);
            buildHaloPoints (ctx, rosePts, baseR * 0.92f, 18.0f * u, 5.2f * u, 21.0f * u, winR - 5.0f * u, spinR, true);

            // Iridescent prismatic caustic fan fill (smoothly shifts aqua -> lav -> rose around 360 deg!)
            const auto cVert = y2k::lab::makeColorVert (ctx.cx, ctx.cy, alphaMul (lav, ctx.dark ? 0.12f : 0.08f));
            for (size_t i = 0; i < kPts; ++i)
            {
                const size_t ni = (i + 1) % kPts;
                const float t0 = 0.5f + 0.5f * std::sin (((float) i / (float) kPts) * kTwoPi + spinA);
                const float t1 = 0.5f + 0.5f * std::sin (((float) ni / (float) kPts) * kTwoPi + spinA);
                const auto ec0 = alphaMul (blend (aqua, rose, t0), ctx.dark ? 0.30f : 0.24f);
                const auto ec1 = alphaMul (blend (aqua, rose, t1), ctx.dark ? 0.30f : 0.24f);
                y2k::lab::appendClippedTri (ctx.v, cVert,
                                            y2k::lab::makeColorVert (aquaPts[i].x, aquaPts[i].y, ec0),
                                            y2k::lab::makeColorVert (aquaPts[ni].x, aquaPts[ni].y, ec1),
                                            ctx.clip);
            }

            // Translucent layered caustic ribbons + bright white refraction core
            if (! ctx.bare)
            {
                strokeClosedLoop (ctx, rosePts, juce::jmax (1.6f, 2.8f * u), alphaMul (rose, 0.24f));
                strokeClosedLoop (ctx, aquaPts, juce::jmax (1.8f, 3.0f * u), alphaMul (aqua, 0.26f));
            }
            strokeClosedLoop (ctx, rosePts, juce::jmax (0.9f, 1.45f * u), alphaMul (rose, 0.90f));
            strokeClosedLoop (ctx, aquaPts, juce::jmax (1.0f, 1.65f * u), alphaMul (aqua, 0.94f));
            // Specular caustic glint thread along aqua crest
            for (size_t i = 0; i < kPts; ++i)
            {
                const auto& a = aquaPts[i];
                const auto& b = aquaPts[(i + 1) % kPts];
                line (ctx, a.x - 0.6f * u, a.y - 0.6f * u, b.x - 0.6f * u, b.y - 0.6f * u,
                      juce::jmax (0.45f, 0.60f * u), alphaMul (spec, 0.62f));
            }

            // 12 prismatic crystal peak beads
            for (int i = 0; i < 12; ++i)
            {
                const size_t idx = (size_t) (i * ((int) kPts / 12));
                const auto sp = sampleSpecSym (ctx, (int) idx, (int) kPts);
                if (sp.pk < 0.08f) continue;
                const float a = -kPi * 0.5f + ((float) idx / (float) kPts) * kTwoPi + spinA;
                const float d = juce::jmin (winR - 3.0f * u,
                                            aquaPts[idx].getDistanceFrom ({ cx, cy }) + (3.2f + sp.pk * 4.8f) * u);
                const float bx = cx + std::cos (a) * d;
                const float by = cy + std::sin (a) * d;
                const float br = juce::jmax (1.3f, (1.6f + sp.pk * 1.3f) * u);
                disc (ctx, bx, by, br * 1.45f, alphaMul ((i & 1) ? rose : aqua, 0.28f));
                disc (ctx, bx, by, br, (i & 1) ? rose : aqua);
                disc (ctx, bx - br * 0.25f, by - br * 0.25f, br * 0.36f, spec);
            }

            // 4. Glowing glass core droplet
            const float dropR = (15.5f + 2.8f * ctx.bass + 3.4f * ctx.kick) * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, dropR * 1.45f, alphaMul (aqua, 0.16f));
            disc (ctx, cx, cy, dropR, alphaMul (lav, ctx.dark ? 0.55f : 0.42f));
            arc (ctx, cx, cy, dropR * 0.35f, dropR * 0.90f, 0.20f, 2.30f,
                 alphaMul (rose, 0.12f), alphaMul (rose, 0.72f), 14);
            arc (ctx, cx, cy, dropR * 0.35f, dropR * 0.90f, -2.55f, -0.55f,
                 alphaMul (aqua, 0.12f), alphaMul (aqua, 0.72f), 14);
            ring (ctx, cx, cy, dropR, 1.25f * u, alphaMul (spec, 0.78f));
            disc (ctx, cx - dropR * 0.28f, cy - dropR * 0.30f, dropR * 0.26f, alphaMul (spec, 0.92f));

            // 5. Delicate refractive prism glints in corners
            const float availX = ctx.clip.getWidth() * 0.5f - 10.0f * u;
            if (ctx.guides && availX > ctx.R * 0.96f)
            {
                const float xSp = juce::jmin (availX, ctx.R * 1.16f);
                const float ySp = juce::jmin (ctx.clip.getHeight() * 0.5f - 10.0f * u, ctx.R * 0.76f);
                const float tw = 0.5f + 0.5f * std::sin (wrapPhase (ctx.simTime, 2.2));
                star (ctx, cx + xSp, cy - ySp, (7.0f + 3.0f * ctx.high) * u, 4, 0.0f, 0.24f, alphaMul (aqua, 0.85f));
                star (ctx, cx - xSp, cy + ySp, (6.5f + 2.8f * ctx.mid) * u, 4, 0.0f, 0.24f, alphaMul (rose, 0.85f));
                disc (ctx, cx - xSp, cy - ySp, (3.2f + 1.5f * tw) * u, alphaMul (aqua, 0.32f));
                ring (ctx, cx - xSp, cy - ySp, (3.2f + 1.5f * tw) * u, 0.9f * u, alphaMul (spec, 0.70f));
                disc (ctx, cx + xSp, cy + ySp, (3.0f + 1.4f * (1.0f - tw)) * u, alphaMul (rose, 0.32f));
                ring (ctx, cx + xSp, cy + ySp, (3.0f + 1.4f * (1.0f - tw)) * u, 0.9f * u, alphaMul (spec, 0.70f));
            }
        }

        // ==========================================================
        // 07 Neon Cyber
        // Synthwave hexagonal/circular segmented HUD lock ring +
        // glowing neon cyan/magenta double 360-deg polar spectrum
        // halo + pulsing laser crosshair core + 4 HUD corner brackets.
        // ==========================================================
        inline void drawNeonCyber (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.018f * ctx.bass + 0.028f * ctx.kick;
            const float su = u * pulse;

            const auto neonA = ctx.accentA;
            const auto neonB = ctx.accentB;
            const auto coreA = ctx.dark ? PinkXP::Craft::adaptiveNeonCore (neonA, 0.65f) : neonA;
            const auto coreB = ctx.dark ? PinkXP::Craft::adaptiveNeonCore (neonB, 0.65f) : neonB;
            const auto wellCol = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.26f)
                                          : blend (ctx.bg, juce::Colours::white, 0.40f);

            // 1. 4 glowing HUD corner brackets
            if (ctx.guides)
            {
                const float arm = juce::jlimit (7.0f, 14.0f, 12.0f * u);
                const float th  = juce::jmax (1.4f, 1.9f * u);
                if (! ctx.bare)
                    cornerBrackets (ctx, 5.0f, 5.0f, arm, th * 2.2f, alphaMul (neonB, 0.24f));
                cornerBrackets (ctx, 5.0f, 5.0f, arm, th, neonB);
            }

            // 2. Synthwave hexagonal outer bezel + 12 rotating HUD lock arcs
            const float hexRot = kPi / 6.0f;
            if (! ctx.bare)
                polyOutline (ctx, cx, cy, 90.0f * su, 6, hexRot, 3.0f * u, alphaMul (neonA, 0.22f));
            polyOutline (ctx, cx, cy, 90.0f * su, 6, hexRot, juce::jmax (1.0f, 1.35f * u), alphaMul (neonA, 0.82f));

            const int segs = 12;
            const float segStep = kTwoPi / (float) segs;
            const float lockRot = wrapPhase (ctx.phaseAngle, 0.28);
            for (int i = 0; i < segs; ++i)
            {
                const float a0 = lockRot + (float) i * segStep + 0.05f;
                const float a1 = a0 + segStep * 0.62f;
                const auto sc = (i % 2 == 0) ? neonA : neonB;
                if (! ctx.bare)
                    arc (ctx, cx, cy, 71.0f * su, 78.0f * su, a0, a1, alphaMul (sc, 0.16f), alphaMul (sc, 0.30f), 4);
                arc (ctx, cx, cy, 73.0f * su, 76.2f * su, a0, a1, sc, sc, 4);
            }

            // 3. Inner tactical circular well + 4 cardinal HUD lock chevrons
            const float winR = 67.5f * u;
            disc (ctx, cx, cy, winR, wellCol);
            if (! ctx.bare)
                ring (ctx, cx, cy, winR, 3.2f * u, alphaMul (neonA, 0.22f));
            ring (ctx, cx, cy, winR, 1.15f * u, alphaMul (coreA, 0.78f));
            for (int c = 0; c < 4; ++c)
            {
                const float ca = -kPi * 0.5f + (float) c * (kPi * 0.5f);
                const float tipR = winR - 1.5f * u;
                const float baseC = winR + 5.0f * u;
                const juce::Point<float> tp { cx + std::cos (ca) * tipR, cy + std::sin (ca) * tipR };
                const juce::Point<float> pL { cx + std::cos (ca - 0.055f) * baseC, cy + std::sin (ca - 0.055f) * baseC };
                const juce::Point<float> pR { cx + std::cos (ca + 0.055f) * baseC, cy + std::sin (ca + 0.055f) * baseC };
                tri (ctx, tp, pL, pR, (c & 1) ? neonB : coreA);
            }

            drawShockwaves (ctx, 24.0f * u, winR - 3.0f * u, neonB, 2.0f * u);

            // 4. Glowing neon cyan/magenta double 360-deg polar spectrum halo
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (28.0f + 2.2f * ctx.bass + 2.8f * ctx.kick) * u;
            const float maxLen = 33.0f * u;
            const float rot = wrapPhase (ctx.phaseAngle, 0.12);

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep + rot;
                const float halfArc = slotStep * 0.30f;
                const float rEnd = baseR + (2.4f + sp.val * 30.6f) * u;
                const auto cBar = blend (neonA, neonB, sp.normIdx);
                const auto cHot = ctx.dark ? PinkXP::Craft::adaptiveNeonCore (cBar, 0.55f * sp.val) : cBar;

                if (! ctx.bare)
                    arc (ctx, cx, cy, baseR, rEnd + 2.0f * u, a - halfArc * 1.45f, a + halfArc * 1.45f,
                         alphaMul (cBar, 0.14f), alphaMul (cBar, 0.28f), 1);
                arc (ctx, cx, cy, baseR, rEnd, a - halfArc, a + halfArc, cBar, cHot, 1);

                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 3.0f * u, baseR + 2.8f * u + sp.pk * maxLen);
                    arc (ctx, cx, cy, pkR, pkR + juce::jmax (1.4f, 1.9f * u),
                         a - halfArc * 1.05f, a + halfArc * 1.05f, coreB, coreB, 1);
                }
            }

            // Secondary inner neon stereo halo ribbon
            constexpr size_t kPts = 48;
            std::array<juce::Point<float>, kPts> innerWave {};
            buildHaloPoints (ctx, innerWave, (24.5f + 1.8f * ctx.bass) * u, 13.5f * u, 4.5f * u,
                             19.0f * u, winR - 8.0f * u, -wrapPhase (ctx.phaseAngle, 0.30), true);
            if (! ctx.bare)
                strokeClosedLoop (ctx, innerWave, juce::jmax (1.6f, 2.6f * u), alphaMul (neonB, 0.24f));
            strokeClosedLoop (ctx, innerWave, juce::jmax (0.85f, 1.25f * u), coreB);

            if (ctx.gate > 0.05f)
            {
                const float gs = ctx.gate * 2.8f * u;
                ring (ctx, cx + gs, cy, baseR, 1.1f * u, alphaMul (neonA, 0.55f * ctx.gate));
                ring (ctx, cx - gs, cy, baseR, 1.1f * u, alphaMul (neonB, 0.55f * ctx.gate));
            }

            // 5. Pulsing laser crosshair core
            const float coreR = (14.5f + 2.5f * ctx.bass + 3.2f * ctx.kick) * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, coreR * 1.35f, alphaMul (neonA, 0.16f));
            polyOutline (ctx, cx, cy, coreR, 6, -lockRot * 1.5f, juce::jmax (0.9f, 1.25f * u), coreA);
            const float xArm = coreR * 1.18f;
            const float xGap = coreR * 0.42f;
            for (int d = 0; d < 4; ++d)
            {
                const float a = (float) d * (kPi * 0.5f);
                line (ctx, cx + std::cos (a) * xGap, cy + std::sin (a) * xGap,
                      cx + std::cos (a) * xArm, cy + std::sin (a) * xArm,
                      juce::jmax (0.75f, 1.0f * u), coreB);
            }
            star (ctx, cx, cy, coreR * 0.42f, 4, kPi * 0.25f, 0.45f, coreA);
            disc (ctx, cx, cy, coreR * 0.16f, juce::Colours::white);
        }

        // ==========================================================
        // 08 CRT Terminal
        // Curved green phosphor oscilloscope radar bezel with subtle
        // graticule crosshairs + glowing phosphor 360-deg polar
        // waveform ring + rotating faint sweep line + phosphor core.
        // ==========================================================
        inline void drawCrtTerminal (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const auto phos = ctx.accentA;
            const auto hot  = ctx.dark ? PinkXP::Craft::adaptiveNeonCore (phos, 0.62f)
                                       : blend (phos, ctx.ink, 0.25f);
            const auto dim  = alphaMul (phos, ctx.dark ? 0.26f : 0.22f);
            const auto tube = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.34f)
                                       : blend (ctx.bg, phos, 0.08f);
            const auto housing = ctx.dark ? blend (ctx.bg, phos, 0.12f)
                                          : blend (ctx.faceCol, phos, 0.12f);

            // 1. Curved CRT oscilloscope bezel
            if (! ctx.bare)
                disc (ctx, cx, cy, 90.0f * u, alphaMul (phos, 0.10f));
            disc (ctx, cx, cy, 88.0f * u, housing);
            ring (ctx, cx, cy, 88.0f * u, 2.2f * u, alphaMul (phos, 0.65f));
            ring (ctx, cx, cy, 78.0f * u, 1.0f * u, dim);

            // 2. Oscilloscope phosphor tube well + graticule crosshairs
            const float winR = 71.0f * u;
            disc (ctx, cx, cy, winR + 2.2f * u, alphaMul (phos, 0.22f));
            disc (ctx, cx, cy, winR, tube);
            ring (ctx, cx, cy, winR, 1.4f * u, alphaMul (phos, 0.80f));
            // Subtle curved CRT glass reflection crescent
            if (! ctx.bare && ctx.dark)
                arc (ctx, cx, cy, winR * 0.80f, winR * 0.96f, -2.42f, -0.85f,
                     alphaMul (juce::Colours::white, 0.01f), alphaMul (juce::Colours::white, 0.12f), 18);

            if (ctx.guides && ctx.R >= 34.0f)
            {
                ring (ctx, cx, cy, 28.0f * u, 0.75f * u, dim);
                ring (ctx, cx, cy, 50.0f * u, 0.75f * u, dim);
                line (ctx, cx - winR + 2.0f * u, cy, cx + winR - 2.0f * u, cy, 0.55f * u, dim);
                line (ctx, cx, cy - winR + 2.0f * u, cx, cy + winR - 2.0f * u, 0.55f * u, dim);
                for (int k = -4; k <= 4; ++k)
                {
                    if (k == 0) continue;
                    const float off = (float) k * 14.5f * u;
                    const float tk = 2.6f * u;
                    line (ctx, cx + off, cy - tk, cx + off, cy + tk, 0.55f * u, alphaMul (phos, 0.45f));
                    line (ctx, cx - tk, cy + off, cx + tk, cy + off, 0.55f * u, alphaMul (phos, 0.45f));
                }
            }

            // 3. Rotating faint phosphor radar sweep line + persistence wedge
            const float sweepA = -kPi * 0.5f + wrapPhase (ctx.phaseAngle, 0.95);
            if (! ctx.bare)
            {
                for (int i = 0; i < 10; ++i)
                {
                    const float f0 = (float) i / 10.0f;
                    const float f1 = (float) (i + 1) / 10.0f;
                    arc (ctx, cx, cy, 8.0f * u, winR - 1.5f * u,
                         sweepA - 0.72f * (1.0f - f0), sweepA - 0.72f * (1.0f - f1),
                         alphaMul (phos, 0.01f), alphaMul (phos, f1 * f1 * 0.22f), 2);
                }
            }
            line (ctx, cx, cy, cx + std::cos (sweepA) * (winR - 2.0f * u),
                  cy + std::sin (sweepA) * (winR - 2.0f * u),
                  juce::jmax (0.65f, 0.95f * u), alphaMul (hot, 0.62f));

            drawShockwaves (ctx, 18.0f * u, winR - 3.0f * u, phos, 1.4f * u);

            // 4. Glowing phosphor 360-deg polar waveform + FFT echo ring
            constexpr size_t kPts = 64;
            std::array<juce::Point<float>, kPts> wavePts {};
            std::array<juce::Point<float>, kPts> sidePts {};
            const float baseR = (34.0f + 2.5f * ctx.bass + 3.0f * ctx.kick) * u;
            buildHaloPoints (ctx, wavePts, baseR, 23.0f * u, 6.2f * u, 16.0f * u, winR - 4.0f * u,
                             wrapPhase (ctx.phaseAngle, 0.08), false);
            buildHaloPoints (ctx, sidePts, baseR * 0.78f, 15.0f * u, 6.5f * u, 15.0f * u, winR - 6.0f * u,
                             -wrapPhase (ctx.phaseAngle, 0.12), true);

            // Radial phosphor vector ticks (32 bands) connecting inner trace to outer beam
            for (int s = 0; s < 32; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, 32);
                const float a = -kPi * 0.5f + ((float) s / 32.0f) * kTwoPi + wrapPhase (ctx.phaseAngle, 0.08);
                const float r0 = 24.0f * u;
                const float r1 = juce::jmin (winR - 4.5f * u, r0 + (3.0f + sp.val * 30.0f) * u);
                line (ctx, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                      cx + std::cos (a) * r1, cy + std::sin (a) * r1,
                      juce::jmax (0.50f, 0.65f * u), alphaMul (phos, 0.28f + 0.35f * sp.val));
                if (sp.pk > 0.12f)
                {
                    const float pkR = juce::jmin (winR - 3.5f * u, r0 + 3.5f * u + sp.pk * 32.0f * u);
                    const float px = cx + std::cos (a) * pkR;
                    const float py = cy + std::sin (a) * pkR;
                    const float ps = juce::jmax (1.6f, 2.0f * u);
                    rect (ctx, px - ps * 0.5f, py - ps * 0.5f, ps, ps, hot);
                }
            }

            // Secondary fainter stereo phosphor trace
            strokeClosedLoop (ctx, sidePts, juce::jmax (0.65f, 0.90f * u), alphaMul (phos, 0.55f));
            // Primary multi-pass incandescent phosphor waveform beam
            if (! ctx.bare)
                strokeClosedLoop (ctx, wavePts, juce::jmax (2.0f, 3.2f * u), alphaMul (phos, 0.24f));
            strokeClosedLoop (ctx, wavePts, juce::jmax (1.1f, 1.65f * u), phos);
            strokeClosedLoop (ctx, wavePts, juce::jmax (0.55f, 0.78f * u), hot);

            // 5. Phosphor center dot
            const float cR = (6.8f + 2.0f * ctx.bass + 2.8f * ctx.kick) * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, cR * 1.9f, alphaMul (phos, 0.22f));
            ring (ctx, cx, cy, cR * 1.5f, 1.0f * u, alphaMul (phos, 0.65f));
            disc (ctx, cx, cy, cR * 0.75f, phos);
            disc (ctx, cx, cy, cR * 0.38f, hot);

            // 6. Subtle CRT corner tags
            if (ctx.guides && ctx.clip.getWidth() * 0.5f > ctx.R * 1.08f)
            {
                drawText (ctx, ctx.clip.getX() + 18.0f * u, ctx.clip.getY() + 11.0f * u, "CRT", 7.5f * u, alphaMul (phos, 0.72f));
                drawText (ctx, ctx.clip.getRight() - 16.0f * u, ctx.clip.getBottom() - 11.0f * u, "XY", 7.5f * u, alphaMul (phos, 0.72f));
            }
        }

        // ==========================================================
        // 09 Blueberry MD
        // Translucent Sony MiniDisc circular optical disc bezel with
        // metallic shutter accent + iridescent cyan/lime 360-deg
        // polar groove ring + spinning disc spindle hub in center.
        // ==========================================================
        inline void drawBlueberryMD (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.015f * ctx.bass + 0.020f * ctx.kick;
            const float su = u * pulse;

            const auto cyan   = ctx.accentA;
            const auto lime   = ctx.accentB;
            const auto metal  = ctx.dark ? blend (ctx.selAccent, juce::Colours::white, 0.35f)
                                         : blend (ctx.selAccent, ctx.ink, 0.25f);
            const auto berry  = ctx.dark ? blend (ctx.bg, ctx.faceCol, 0.52f)
                                         : blend (ctx.faceCol, ctx.bg, 0.25f);
            const auto deep   = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.22f)
                                         : blend (ctx.bg, berry, 0.18f);
            const float spin = wrapPhase (ctx.phaseAngle, 0.65);

            // 1. Translucent MiniDisc circular optical disc bezel
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.6f * u, 88.0f * su, alphaMul (juce::Colours::black, 0.28f));
            disc (ctx, cx, cy, 88.0f * su, metal);
            disc (ctx, cx, cy, 85.5f * su, berry);
            arc (ctx, cx, cy, 70.0f * su, 85.0f * su, -2.45f, -0.70f,
                 alphaMul (juce::Colours::white, 0.04f), alphaMul (juce::Colours::white, 0.34f), 20);

            // Signature metallic MiniDisc sliding shutter tab on right rim!
            {
                const float sx = cx + 70.5f * su;
                const float sw = 21.5f * su;
                const float sh = 38.0f * su;
                rect (ctx, sx, cy - sh * 0.5f, sw, sh, deep);
                rect (ctx, sx + 1.5f * su, cy - sh * 0.5f + 1.5f * su, sw - 3.0f * su, sh - 3.0f * su, metal);
                // Shutter grip grooves
                for (int g = -2; g <= 2; ++g)
                    line (ctx, sx + 12.5f * su, cy + (float) g * 4.8f * su,
                          sx + sw - 3.0f * su, cy + (float) g * 4.8f * su,
                          juce::jmax (0.6f, 0.85f * u), alphaMul (deep, 0.65f));
                // Tiny lime read-head indicator dot on shutter
                disc (ctx, sx + 6.5f * su, cy, juce::jmax (1.5f, 2.2f * u), lime);
            }

            // 2. Optical platter surface + subtle diffraction sheen wedges
            const float winR = 68.5f * u;
            disc (ctx, cx, cy, winR + 1.5f * u, deep);
            disc (ctx, cx, cy, winR, deep);
            // Rotating iridescent optical disc reflection wedges
            if (! ctx.bare)
            {
                for (int w = 0; w < 2; ++w)
                {
                    const float wa = spin + (float) w * kPi;
                    arc (ctx, cx, cy, 22.0f * u, winR - 1.0f * u, wa, wa + 0.42f,
                         alphaMul (cyan, 0.04f), alphaMul (cyan, 0.18f), 8);
                    arc (ctx, cx, cy, 22.0f * u, winR - 1.0f * u, wa + 0.42f, wa + 0.72f,
                         alphaMul (lime, 0.04f), alphaMul (lime, 0.16f), 6);
                }
            }
            for (float gr : { 34.0f, 46.0f, 58.0f })
                ring (ctx, cx, cy, gr * u, 0.65f * u, alphaMul (metal, 0.22f));
            ring (ctx, cx, cy, winR, 1.3f * u, alphaMul (cyan, 0.72f));

            drawShockwaves (ctx, 23.0f * u, winR - 3.0f * u, lime, 1.5f * u);

            // 3. Iridescent cyan/lime 360-deg polar groove ring
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (26.5f + 1.8f * ctx.bass + 2.2f * ctx.kick) * u;
            const float maxLen = 35.0f * u;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecFull (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep + spin * 0.35f;
                const float halfArc = slotStep * 0.34f;
                const float rEnd = baseR + (2.5f + sp.val * 32.0f) * u;
                const auto cIn  = cyan;
                const auto cOut = blend (cyan, lime, juce::jlimit (0.0f, 1.0f, sp.val * 1.15f));
                arc (ctx, cx, cy, baseR, rEnd, a - halfArc, a + halfArc, alphaMul (cIn, 0.78f), cOut, 1);

                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 3.0f * u, baseR + 2.8f * u + sp.pk * maxLen);
                    disc (ctx, cx + std::cos (a) * pkR, cy + std::sin (a) * pkR,
                          juce::jmax (1.1f, 1.45f * u), lime);
                }
            }

            // Smooth iridescent outer groove contour wave
            constexpr size_t kPts = 48;
            std::array<juce::Point<float>, kPts> groovePts {};
            buildHaloPoints (ctx, groovePts, (30.5f + 2.0f * ctx.bass) * u, 16.0f * u, 4.0f * u,
                             24.0f * u, winR - 5.0f * u, -spin * 0.25f, true);
            strokeClosedLoop (ctx, groovePts, juce::jmax (0.85f, 1.25f * u), alphaMul (lime, 0.85f));

            // 4. Spinning MiniDisc spindle hub in center
            const float hubR = (19.0f + 1.6f * ctx.bass + 2.0f * ctx.kick) * u;
            disc (ctx, cx, cy, hubR + 1.5f * u, deep);
            disc (ctx, cx, cy, hubR, metal);
            arc (ctx, cx, cy, hubR * 0.58f, hubR * 0.96f, -2.5f, -0.6f,
                 alphaMul (juce::Colours::white, 0.08f), alphaMul (juce::Colours::white, 0.72f), 14);
            // 3 rotating magnetic clamping slots
            for (int k = 0; k < 3; ++k)
            {
                const float ka = spin + (float) k * (kTwoPi / 3.0f);
                disc (ctx, cx + std::cos (ka) * hubR * 0.68f, cy + std::sin (ka) * hubR * 0.68f,
                      juce::jmax (1.4f, 2.3f * u), deep);
            }
            disc (ctx, cx, cy, hubR * 0.38f, deep);
            ring (ctx, cx, cy, hubR * 0.38f, 1.1f * u, cyan);
            disc (ctx, cx, cy, hubR * 0.16f, lime);

            // 5. Minimal MD corner mark when roomy
            if (ctx.guides && ctx.clip.getWidth() * 0.5f > ctx.R * 1.10f)
            {
                drawText (ctx, ctx.clip.getX() + 18.0f * u, ctx.clip.getY() + 12.0f * u, "MD", 8.5f * u, metal);
                drawText (ctx, ctx.clip.getX() + 18.0f * u, ctx.clip.getBottom() - 12.0f * u, "80", 7.5f * u, cyan);
            }
        }

        // ==========================================================
        // 10 Midnight VCD
        // Retro 90s VCD optical platter bezel with subtle cobalt/gold
        // track rings + glowing dual 360-deg karaoke-VCD polar sound
        // ring + shimmering optical laser hub core.
        // ==========================================================
        inline void drawMidnightVCD (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.016f * ctx.bass + 0.022f * ctx.kick;
            const float su = u * pulse;

            const auto gold   = ctx.accentA;
            const auto mint   = ctx.accentB;
            const auto cobalt = ctx.dark ? blend (ctx.bg, ctx.faceCol, 0.45f) : ctx.faceCol;
            const auto deep   = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.35f)
                                         : blend (ctx.bg, ctx.ink, 0.12f);
            const auto white  = juce::Colours::white;
            const float spin  = wrapPhase (ctx.phaseAngle, 0.72);

            // 1. Retro 90s VCD optical platter bezel
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.6f * u, 90.0f * su, alphaMul (juce::Colours::black, 0.30f));
            disc (ctx, cx, cy, 90.0f * su, alphaMul (white, 0.85f));
            disc (ctx, cx, cy, 88.0f * su, cobalt);
            // Subtle cobalt/gold track rings on outer platter collar
            ring (ctx, cx, cy, 83.5f * su, 1.3f * u, alphaMul (gold, 0.78f));
            ring (ctx, cx, cy, 76.5f * su, 0.9f * u, alphaMul (mint, 0.45f));
            // 12 karaoke track chapter pips around outer collar
            for (int i = 0; i < 12; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / 12.0f);
                const auto sp = sampleSpecSym (ctx, i, 12);
                disc (ctx, cx + std::cos (a) * 80.0f * su, cy + std::sin (a) * 80.0f * su,
                      juce::jmax (1.2f, (1.4f + 0.9f * sp.val) * u), (i % 2 == 0) ? gold : mint);
            }

            // 2. Platter well with shimmering 90s VCD optical diffraction wedges
            const float winR = 68.5f * u;
            disc (ctx, cx, cy, winR + 1.4f * u, white);
            disc (ctx, cx, cy, winR, deep);
            if (! ctx.bare)
            {
                for (int w = 0; w < 3; ++w)
                {
                    const float wa = spin + (float) w * (kTwoPi / 3.0f);
                    arc (ctx, cx, cy, 22.0f * u, winR - 1.0f * u, wa, wa + 0.34f,
                         alphaMul (gold, 0.03f), alphaMul (gold, 0.16f), 8);
                    arc (ctx, cx, cy, 22.0f * u, winR - 1.0f * u, wa + 0.34f, wa + 0.58f,
                         alphaMul (mint, 0.03f), alphaMul (mint, 0.14f), 6);
                }
            }
            ring (ctx, cx, cy, 44.0f * u, 0.75f * u, alphaMul (gold, 0.24f));

            drawShockwaves (ctx, 23.0f * u, winR - 3.0f * u, gold, 1.7f * u);

            // 3. Glowing dual 360-deg karaoke-VCD polar sound ring
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (27.0f + 2.0f * ctx.bass + 2.6f * ctx.kick) * u;
            const float maxLen = 34.5f * u;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float halfArc = slotStep * 0.35f;
                const float rEnd = baseR + (2.5f + sp.val * 32.0f) * u;
                const auto cCol = (sp.val > 0.68f) ? blend (gold, white, 0.35f) : gold;
                arc (ctx, cx, cy, baseR, rEnd, a - halfArc, a + halfArc,
                     alphaMul (gold, 0.72f), cCol, 1);

                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 3.0f * u, baseR + 2.5f * u + sp.pk * maxLen);
                    arc (ctx, cx, cy, pkR, pkR + juce::jmax (1.5f, 2.0f * u),
                         a - halfArc, a + halfArc, mint, mint, 1);
                }
            }

            // Counter-weaving mint karaoke stereo ribbon
            constexpr size_t kPts = 48;
            std::array<juce::Point<float>, kPts> vcdWave {};
            buildHaloPoints (ctx, vcdWave, (32.5f + 2.0f * ctx.bass) * u, 18.0f * u, 4.6f * u,
                             24.0f * u, winR - 5.0f * u, -spin * 0.30f, true);
            strokeClosedLoop (ctx, vcdWave, juce::jmax (0.95f, 1.45f * u), mint);

            // 4. Shimmering optical laser hub core
            const float hubR = (18.5f + 2.0f * ctx.bass + 2.6f * ctx.kick) * u;
            disc (ctx, cx, cy, hubR + 1.5f * u, gold);
            disc (ctx, cx, cy, hubR, alphaMul (white, 0.25f));
            ring (ctx, cx, cy, hubR * 0.72f, 1.3f * u, gold);
            disc (ctx, cx, cy, hubR * 0.44f, deep);
            ring (ctx, cx, cy, hubR * 0.44f, 1.2f * u, white);
            // Optical laser pickup twinkle star
            star (ctx, cx, cy, (5.5f + 4.0f * ctx.high + 3.0f * ctx.kick) * u,
                  4, spin * 0.8f, 0.28f, white);

            // 5. Retro 90s VCD OSD corner label & play arrow
            if (ctx.guides && ctx.clip.getWidth() * 0.5f > ctx.R * 1.12f)
            {
                drawText (ctx, ctx.clip.getX() + 20.0f * u, ctx.clip.getY() + 12.0f * u, "VCD", 8.0f * u, gold);
                const float px = ctx.clip.getRight() - 18.0f * u;
                const float py = ctx.clip.getY() + 12.0f * u;
                tri (ctx, { px - 4.0f * u, py - 4.0f * u }, { px + 4.5f * u, py },
                     { px - 4.0f * u, py + 4.0f * u }, mint);
            }
        }

        // ==========================================================
        // 11 Dolphin Deck
        // Frutiger Aero underwater sonar porthole frame with glass
        // rivets + bioluminescent aqua/coral 360-deg polar wave ring +
        // clean dolphin silhouette / oceanic pearl core + rising bubbles.
        // ==========================================================
        inline void drawDolphinDeck (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.016f * ctx.bass + 0.022f * ctx.kick;
            const float su = u * pulse;

            const auto aqua  = ctx.accentA;
            const auto coral = ctx.accentB;
            const auto hull  = ctx.dark ? blend (ctx.faceCol, aqua, 0.14f) : ctx.faceCol;
            const auto abyss = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.20f)
                                        : blend (ctx.bg, aqua, 0.10f);
            const auto spec  = juce::Colours::white;

            // 1. Underwater sonar porthole frame with 8 glass rivets
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.8f * u, 90.0f * su, alphaMul (juce::Colours::black, 0.28f));
            disc (ctx, cx, cy, 90.0f * su, alphaMul (aqua, 0.80f));
            disc (ctx, cx, cy, 87.5f * su, hull);
            arc (ctx, cx, cy, 70.0f * su, 87.0f * su, -2.50f, -0.65f,
                 alphaMul (spec, 0.04f), alphaMul (spec, 0.34f), 22);
            ring (ctx, cx, cy, 87.5f * su, 1.1f * u, alphaMul (aqua, 0.62f));

            // 8 glass-rimmed porthole rivets
            for (int i = 0; i < 8; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / 8.0f);
                const float rx = cx + std::cos (a) * 78.5f * su;
                const float ry = cy + std::sin (a) * 78.5f * su;
                disc (ctx, rx, ry, 4.2f * su, abyss);
                disc (ctx, rx, ry, 3.0f * su, blend (hull, aqua, 0.42f));
                disc (ctx, rx - 1.0f * su, ry - 1.0f * su, 1.1f * su, spec);
            }

            // 2. Deep ocean porthole window + sonar rings
            const float winR = 68.5f * u;
            disc (ctx, cx, cy, winR + 1.6f * u, aqua);
            disc (ctx, cx, cy, winR, abyss);
            arc (ctx, cx, cy, winR * 0.80f, winR * 0.96f, -2.45f, -0.82f,
                 alphaMul (spec, 0.02f), alphaMul (spec, ctx.dark ? 0.20f : 0.55f), 18);
            if (ctx.guides && ctx.R >= 36.0f)
            {
                ring (ctx, cx, cy, 34.0f * u, 0.75f * u, alphaMul (aqua, 0.20f));
                ring (ctx, cx, cy, 52.0f * u, 0.75f * u, alphaMul (aqua, 0.20f));
            }

            drawShockwaves (ctx, 25.0f * u, winR - 3.0f * u, aqua, 1.7f * u);

            // 3. Bioluminescent aqua/coral 360-deg polar wave ring
            constexpr size_t kPts = 64;
            std::array<juce::Point<float>, kPts> aquaPts {};
            std::array<juce::Point<float>, kPts> coralPts {};
            const float baseR = (36.5f + 2.5f * ctx.bass + 3.0f * ctx.kick) * u;
            const float spin = wrapPhase (ctx.phaseAngle, 0.20);
            buildHaloPoints (ctx, aquaPts, baseR, 20.5f * u, 4.5f * u, 25.0f * u, winR - 4.0f * u, spin, false);
            buildHaloPoints (ctx, coralPts, baseR * 0.91f, 16.0f * u, 5.4f * u, 24.0f * u, winR - 5.5f * u, -spin * 1.15f, true);

            fillRadialFan (ctx, aquaPts, alphaMul (aqua, 0.06f), alphaMul (aqua, 0.26f));
            if (! ctx.bare)
            {
                strokeClosedLoop (ctx, coralPts, juce::jmax (1.5f, 2.5f * u), alphaMul (coral, 0.22f));
                strokeClosedLoop (ctx, aquaPts, juce::jmax (1.8f, 3.0f * u), alphaMul (aqua, 0.26f));
            }
            strokeClosedLoop (ctx, coralPts, juce::jmax (0.95f, 1.45f * u), coral);
            strokeClosedLoop (ctx, aquaPts, juce::jmax (1.1f, 1.75f * u), aqua);

            // 16 bioluminescent plankton peak beads
            for (int i = 0; i < 16; ++i)
            {
                const size_t idx = (size_t) (i * ((int) kPts / 16));
                const auto sp = sampleSpecSym (ctx, (int) idx, (int) kPts);
                if (sp.pk < 0.08f) continue;
                const float a = -kPi * 0.5f + ((float) idx / (float) kPts) * kTwoPi + spin;
                const float d = juce::jmin (winR - 3.0f * u,
                                            aquaPts[idx].getDistanceFrom ({ cx, cy }) + (3.0f + sp.pk * 4.8f) * u);
                const float bx = cx + std::cos (a) * d;
                const float by = cy + std::sin (a) * d;
                disc (ctx, bx, by, juce::jmax (1.2f, (1.5f + sp.pk * 1.2f) * u),
                      (i % 3 == 0) ? coral : aqua);
            }

            // 4. Oceanic pearl core + clean leaping dolphin silhouette!
            const float pearlR = (19.5f + 2.2f * ctx.bass + 2.8f * ctx.kick) * u;
            disc (ctx, cx, cy, pearlR + 1.8f * u, alphaMul (aqua, 0.30f));
            disc (ctx, cx, cy, pearlR, blend (abyss, aqua, 0.22f));
            ring (ctx, cx, cy, pearlR, 1.4f * u, aqua);
            arc (ctx, cx, cy, pearlR * 0.68f, pearlR * 0.92f, -2.5f, -0.7f,
                 alphaMul (spec, 0.04f), alphaMul (spec, 0.52f), 14);

            // Clean stylized leaping dolphin inside the oceanic pearl core
            {
                const float dBob = std::sin (wrapPhase (ctx.simTime, 2.2)) * 1.4f * u;
                const float dSc  = pearlR / 19.5f;
                auto dp = [&] (float lx, float ly) noexcept -> juce::Point<float>
                {
                    return { cx + lx * dSc, cy + dBob + ly * dSc };
                };
                // Sleek arched body (4 tapered quad segments)
                quad (ctx, dp (-10.5f, 4.5f), dp (-4.5f, -4.0f), dp (-2.0f, 1.5f), dp (-8.5f, 6.2f), aqua);
                quad (ctx, dp (-4.5f, -4.0f), dp (3.5f, -5.2f), dp (4.0f, 0.5f), dp (-2.0f, 1.5f), aqua);
                quad (ctx, dp (3.5f, -5.2f), dp (10.5f, -1.2f), dp (8.8f, 2.0f), dp (4.0f, 0.5f), aqua);
                // Snout beak
                tri (ctx, dp (10.0f, -1.2f), dp (14.2f, 0.6f), dp (8.8f, 1.8f), aqua);
                // Dorsal fin
                tri (ctx, dp (-2.5f, -4.4f), dp (-6.0f, -9.8f), dp (1.5f, -4.8f), aqua);
                // Pectoral fin
                tri (ctx, dp (0.5f, 1.2f), dp (-2.0f, 6.5f), dp (4.5f, 1.0f), blend (aqua, spec, 0.30f));
                // Tail flukes
                tri (ctx, dp (-9.5f, 5.2f), dp (-14.5f, 3.0f), dp (-11.5f, 7.2f), aqua);
                tri (ctx, dp (-9.5f, 5.2f), dp (-13.5f, 10.0f), dp (-8.0f, 6.4f), aqua);
                // Bright belly highlight & coral eye glint
                tri (ctx, dp (-4.5f, 1.4f), dp (3.5f, -0.4f), dp (7.8f, 1.2f), alphaMul (spec, 0.65f));
                disc (ctx, dp (7.8f, -1.2f).x, dp (7.8f, -1.2f).y, juce::jmax (0.9f, 1.15f * dSc), abyss);
            }

            // 5. Rising underwater micro-bubbles outside porthole
            const float availX = ctx.clip.getWidth() * 0.5f - 10.0f * u;
            if (ctx.guides && availX > ctx.R * 0.96f)
            {
                const float xSp = juce::jmin (availX, ctx.R * 1.16f);
                const float yMax = ctx.clip.getHeight() * 0.44f;
                for (int i = 0; i < 6; ++i)
                {
                    const float side = (i % 2 == 0) ? -1.0f : 1.0f;
                    const float prog = fract01 ((float) (ctx.simTime * 0.22) + (float) i * 0.173f);
                    const float bx = cx + side * xSp * (0.94f + 0.08f * std::sin (prog * 6.0f + (float) i));
                    const float by = cy + yMax - prog * (yMax * 2.0f);
                    const float br = (2.2f + 2.8f * prog + 0.8f * ctx.high) * u;
                    const float ba = std::sin (prog * kPi) * 0.85f;
                    ring (ctx, bx, by, br, juce::jmax (0.8f, 1.0f * u), alphaMul ((i == 2) ? coral : aqua, ba));
                    disc (ctx, bx - br * 0.3f, by - br * 0.3f, juce::jmax (0.7f, br * 0.28f), alphaMul (spec, ba));
                }
            }
        }

        // ==========================================================
        // 13 B1 Rave
        // Brutalist high-contrast acid-yellow & black industrial club
        // speaker ring + punchy segmented strobe 360-deg polar bass
        // ring + bold geometric rave core + 4 diagonal hazard bars.
        // ==========================================================
        inline void drawBasementRave (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float slam = 1.0f + 0.025f * ctx.bass + 0.042f * ctx.kick;
            const float su = u * slam;

            const auto blk    = ctx.accentA; // brutalist black on B1 Rave (or primary ink/accent)
            const auto hazard = ctx.accentB; // fiery hazard orange-red
            const auto acid   = ctx.bg;      // iconic acid yellow #dcff21 (or active canvas)

            // 1. 4 bold diagonal hazard corner bars (//)
            if (ctx.guides)
            {
                const float availX = ctx.clip.getWidth() * 0.5f - ctx.R * 0.90f;
                if (availX > 8.0f * u)
                {
                    const float barW = juce::jmax (2.2f, 3.4f * u);
                    const float len  = juce::jlimit (8.0f, 16.0f, 13.5f * u);
                    const float pad  = 7.0f;
                    const float xL = ctx.clip.getX() + pad;
                    const float xR = ctx.clip.getRight() - pad;
                    const float yT = ctx.clip.getY() + pad;
                    const float yB = ctx.clip.getBottom() - pad;
                    for (int k = 0; k < 2; ++k)
                    {
                        const float off = (float) k * (barW * 2.2f);
                        const auto hc = (k == 0) ? blk : hazard;
                        line (ctx, xL + off, yT + len, xL + len + off, yT, barW * 0.5f, hc);
                        line (ctx, xR - len - off, yT, xR - off, yT + len, barW * 0.5f, hc);
                        line (ctx, xL + off, yB - len, xL + len + off, yB, barW * 0.5f, hc);
                        line (ctx, xR - len - off, yB, xR - off, yB - len, barW * 0.5f, hc);
                    }
                }
            }

            // 2. Brutalist industrial club speaker ring bezel
            const float octRot = kPi / 8.0f;
            polyFill (ctx, cx, cy, 92.0f * su, 8, octRot, blk);
            // High-contrast industrial caution teeth around speaker gasket
            for (int i = 0; i < 16; ++i)
            {
                const float a0 = (float) i * (kTwoPi / 16.0f);
                const float a1 = a0 + (kTwoPi / 32.0f);
                arc (ctx, cx, cy, 74.0f * su, 84.0f * su, a0, a1,
                     (i % 4 == 0) ? hazard : acid, (i % 4 == 0) ? hazard : acid, 2);
            }

            // 3. High-contrast speaker cone interior
            const float winR = 69.0f * u;
            disc (ctx, cx, cy, winR + 2.5f * u, blk);
            disc (ctx, cx, cy, winR, acid);
            ring (ctx, cx, cy, winR - 2.5f * u, 1.5f * u, blk);

            // Bold kick strobe shockwave
            drawShockwaves (ctx, 25.0f * u, winR - 3.5f * u, hazard, 2.4f * u);

            // 4. Punchy segmented strobe 360-deg polar bass ring
            const int slots = (ctx.barCountIdx <= 0) ? 24 : 32;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (26.5f + 2.6f * ctx.bass + 3.8f * ctx.kick) * u;
            const float maxLen = 35.5f * u;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float halfArc = slotStep * ((s % 2 == 0) ? 0.39f : 0.27f);
                const float rEnd = baseR + (3.5f + sp.val * 32.0f) * u;
                const bool strobeHit = (sp.val > 0.62f || (ctx.kick > 0.45f && (s % 4 == 0)));
                const auto barCol = strobeHit ? hazard : blk;

                // Two punchy brutalist radial segments per spoke
                const float rMid = baseR + (rEnd - baseR) * 0.58f;
                arc (ctx, cx, cy, baseR, rMid - 1.2f * u, a - halfArc, a + halfArc, blk, blk, 1);
                if (rEnd > rMid + 1.4f * u)
                    arc (ctx, cx, cy, rMid + 1.0f * u, rEnd, a - halfArc, a + halfArc, barCol, barCol, 1);

                // Sharp geometric peak slash
                if (sp.pk > 0.10f)
                {
                    const float pkR = juce::jmin (winR - 4.0f * u, baseR + 3.0f * u + sp.pk * maxLen);
                    arc (ctx, cx, cy, pkR, pkR + juce::jmax (1.8f, 2.5f * u),
                         a - halfArc * 1.1f, a + halfArc * 1.1f, hazard, hazard, 1);
                }
            }

            // 5. Bold geometric rave speaker dust-cap core (slams on kick!)
            const float coreR = (17.5f + 3.4f * ctx.bass + 4.4f * ctx.kick) * u;
            disc (ctx, cx, cy, coreR + 2.2f * u, hazard);
            disc (ctx, cx, cy, coreR, blk);
            // Brutalist geometric X emblem inside dust cap
            const float arm = coreR * 0.56f;
            const float xw  = juce::jmax (1.4f, 2.6f * u);
            const float xr  = wrapPhase (ctx.phaseAngle, 0.35);
            for (int d = 0; d < 2; ++d)
            {
                const float a = xr + kPi * 0.25f + (float) d * (kPi * 0.5f);
                line (ctx, cx - std::cos (a) * arm, cy - std::sin (a) * arm,
                      cx + std::cos (a) * arm, cy + std::sin (a) * arm, xw, acid);
            }
            disc (ctx, cx, cy, coreR * 0.20f, hazard);
        }

        // ==========================================================
        // 14 Flip Phone (Fixes Issue 5 directly!)
        // Iconic 2000s Nokia monochrome dot-matrix circular standby
        // dial -- a TRUE 360-deg pixel-stepped dot-matrix polar sound
        // ring + crisp retro circular dot bezel + signal/battery
        // micro-icons in upper corners + pulsing pixel ringtone
        // bell/antenna core!
        // ==========================================================
        inline void drawFlipPhone (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float px = juce::jmax (1.8f, std::floor (2.3f * u));
            const float pulse = 1.0f + 0.015f * ctx.bass + 0.022f * ctx.kick;
            const float su = u * pulse;

            const auto lcdInk   = ctx.accentA; // crisp Nokia dark pixel ink #162711
            const auto lcdMid   = blend (lcdInk, ctx.bg, 0.38f);
            const auto lcdGhost = alphaMul (lcdInk, 0.14f); // subtle unlit LCD dot-matrix ghost cells!
            const auto lcdWell  = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.10f)
                                           : blend (ctx.bg, juce::Colours::white, 0.14f);

            // Helper to draw a crisp square LCD dot-matrix cell centered at (x,y)
            auto lcdDot = [&] (float x, float y, float sz, juce::Colour col)
            {
                const float s = juce::jmax (1.5f, sz);
                rect (ctx, std::floor (x - s * 0.5f), std::floor (y - s * 0.5f), s, s, col);
            };

            // 1. Upper-corner Nokia standby micro-icons: Signal bars (top-left) & Battery (top-right)!
            if (ctx.guides && ctx.R >= 30.0f)
            {
                const float padX = juce::jmax (6.0f, 8.0f * u);
                const float padY = juce::jmax (5.0f, 7.0f * u);
                const float xL = ctx.clip.getX() + padX;
                const float yT = ctx.clip.getY() + padY;

                // Signal antenna + 4 ascending LCD signal bars (top-left)
                const float barW = juce::jmax (2.0f, 2.6f * u);
                const float barGap = juce::jmax (1.2f, 1.5f * u);
                // Tiny pixel antenna Y-mast
                rect (ctx, xL, yT, barW * 2.2f, barW * 0.65f, lcdInk);
                rect (ctx, xL + barW * 0.75f, yT, barW * 0.7f, barW * 3.8f, lcdInk);
                const int sigLit = 2 + (int) std::round (juce::jlimit (0.0f, 1.0f, ctx.bass + ctx.mid * 0.5f) * 2.0f);
                for (int b = 0; b < 4; ++b)
                {
                    const float bh = barW * (1.2f + (float) b * 0.95f);
                    const float bx = xL + barW * 2.8f + (float) b * (barW + barGap);
                    const float by = yT + barW * 4.2f - bh;
                    rect (ctx, std::floor (bx), std::floor (by), barW, bh, (b < sigLit) ? lcdInk : lcdGhost);
                }

                // Battery micro-icon with 4 live LCD charge blocks (top-right)
                const float batW = barW * 6.8f;
                const float batH = barW * 3.6f;
                const float bxR  = ctx.clip.getRight() - padX - batW;
                const float capW = barW * 0.9f;
                const float rimT = juce::jmax (1.4f, 1.5f * u);
                // Battery terminal nub on left
                rect (ctx, bxR - capW, yT + batH * 0.25f, capW, batH * 0.50f, lcdInk);
                // Battery shell frame
                rect (ctx, bxR, yT, batW, rimT, lcdInk);
                rect (ctx, bxR, yT + batH - rimT, batW, rimT, lcdInk);
                rect (ctx, bxR, yT, rimT, batH, lcdInk);
                rect (ctx, bxR + batW - rimT, yT, rimT, batH, lcdInk);
                const int batLit = 2 + (int) std::round (juce::jlimit (0.0f, 1.0f, ctx.high + ctx.mid * 0.6f) * 2.0f);
                const float cellW = (batW - rimT * 2.0f - barGap * 5.0f) / 4.0f;
                for (int c = 0; c < 4; ++c)
                {
                    const float cxCell = bxR + rimT + barGap + (float) (3 - c) * (cellW + barGap);
                    rect (ctx, cxCell, yT + rimT + 1.0f, juce::jmax (1.2f, cellW),
                          juce::jmax (1.5f, batH - rimT * 2.0f - 2.0f),
                          (c < batLit) ? lcdInk : lcdGhost);
                }

                // Bottom soft-key LCD dashes when roomy
                if (ctx.R >= 44.0f)
                {
                    const float yB = ctx.clip.getBottom() - padY - barW * 0.8f;
                    rect (ctx, xL, yB, barW * 5.5f, barW * 0.8f, lcdMid);
                    rect (ctx, ctx.clip.getRight() - padX - barW * 5.5f, yB, barW * 5.5f, barW * 0.8f, lcdMid);
                }
            }

            // 2. Crisp retro circular dot-matrix LCD bezel
            const float bezelOuterR = 88.0f * su;
            const float winR        = 71.5f * u;
            if (! ctx.bare)
                disc (ctx, cx, cy, bezelOuterR, lcdWell);
            // Outer stepped pixel-dot ring (48 crisp square LCD pixels around circumference)
            for (int i = 0; i < 48; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / 48.0f);
                const bool maj = (i % 4 == 0);
                lcdDot (cx + std::cos (a) * bezelOuterR, cy + std::sin (a) * bezelOuterR,
                        maj ? px * 1.65f : px * 1.15f, maj ? lcdInk : lcdMid);
            }
            // Inner crisp dot-matrix frame ring
            for (int i = 0; i < 36; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / 36.0f);
                lcdDot (cx + std::cos (a) * (winR + 5.5f * u), cy + std::sin (a) * (winR + 5.5f * u),
                        px * 1.05f, lcdInk);
            }

            // Pixel-dotted bass-kick ringtone shockwaves inside LCD dial
            if (ctx.shockR != nullptr && ctx.shockAlpha != nullptr)
            {
                for (int si = 0; si < ctx.shockCount; ++si)
                {
                    const float sa = ctx.shockAlpha[si];
                    if (sa > 0.05f && std::isfinite (ctx.shockR[si]))
                    {
                        const float sr = (24.0f + clamp01 (ctx.shockR[si]) * 43.0f) * u;
                        if (sr < winR - 2.0f * u)
                        {
                            for (int d = 0; d < 24; ++d)
                            {
                                const float da = (float) d * (kTwoPi / 24.0f);
                                lcdDot (cx + std::cos (da) * sr, cy + std::sin (da) * sr,
                                        px * 0.85f, alphaMul (lcdInk, sa * 0.55f));
                            }
                        }
                    }
                }
            }

            // 3. TRUE 360-DEG PIXEL-STEPPED DOT-MATRIX POLAR SOUND RING!
            const int slots = (ctx.R < 52.0f || ctx.barCountIdx <= 0) ? 24 : 32;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (25.5f + 1.8f * ctx.bass + 2.2f * ctx.kick) * u;
            const float maxLen = 40.5f * u;
            constexpr int kDotSteps = 7;
            const float stepPitch = maxLen / (float) kDotSteps;
            const float dotSize = juce::jmax (1.5f, juce::jmin (stepPitch * 0.64f,
                                                                juce::jmin (baseR * slotStep * 0.66f, px * 1.45f)));

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float cosA = std::cos (a);
                const float sinA = std::sin (a);
                const float level = juce::jlimit (0.07f, 1.0f, 0.09f + sp.val * 0.94f);
                const int litDots = juce::jlimit (1, kDotSteps, (int) std::ceil (level * (float) kDotSteps));
                const int pkDot   = juce::jlimit (0, kDotSteps - 1, (int) std::round (sp.pk * (float) (kDotSteps - 1)));

                for (int k = 0; k < kDotSteps; ++k)
                {
                    const float rr = baseR + ((float) k + 0.5f) * stepPitch;
                    const float dx = cx + cosA * rr;
                    const float dy = cy + sinA * rr;
                    if (k < litDots)
                    {
                        const bool isTop = (k + 1 == litDots);
                        lcdDot (dx, dy, isTop ? dotSize * 1.05f : dotSize, isTop ? lcdInk : lcdMid);
                    }
                    else if (sp.pk > 0.12f && k == pkDot)
                    {
                        lcdDot (dx, dy, dotSize * 0.95f, lcdInk);
                    }
                    else if (! ctx.bare)
                    {
                        // Authentic inactive LCD dot-matrix ghost cell
                        lcdDot (dx, dy, dotSize * 0.65f, lcdGhost);
                    }
                }
            }

            // 4. Pulsing Pixel Ringtone Bell / Antenna Core
            const float coreR = (19.0f + 1.8f * ctx.bass + 2.4f * ctx.kick) * u;
            pixelDisc (ctx, cx, cy, coreR, px, lcdWell, lcdInk);

            // Pixel-art Nokia ringtone bell inside core (tilts/vibrates on audio energy!)
            {
                const float cell = juce::jmax (1.6f, 2.25f * u);
                const float vib = (ctx.bass > 0.25f || ctx.kick > 0.20f)
                                      ? std::sin (wrapPhase (ctx.simTime, 28.0)) * 1.6f * u
                                      : 0.0f;
                const float bcx = std::floor (cx + vib);
                const float bcy = std::floor (cy);

                // 7-row classic 8-bit pixel bell glyph (symmetric, unmistakable!)
                static constexpr uint8_t kBellRows[7] = {
                    0x08, // ...#...  (top loop)
                    0x1C, // ..###..  (dome top)
                    0x3E, // .#####.  (dome mid)
                    0x3E, // .#####.  (dome body)
                    0x7F, // #######  (bell flare rim)
                    0x00, // .......
                    0x1C  // ..###..  (clapper)
                };
                for (int r = 0; r < 7; ++r)
                {
                    const uint8_t bits = kBellRows[r];
                    for (int c = 0; c < 7; ++c)
                    {
                        if ((bits & (1u << (6 - c))) != 0)
                        {
                            const float rx = bcx + ((float) (c - 3) - 0.5f) * cell;
                            const float ry = bcy + ((float) (r - 3) - 0.5f) * cell;
                            rect (ctx, rx, ry, cell, cell, lcdInk);
                        }
                    }
                }
                // Vibrating pixel ringtone sound-wave parentheses ( (  ) ) on left & right of bell
                const float waveOff = 4.6f * cell + ctx.kick * 1.8f * u;
                for (float side : { -1.0f, 1.0f })
                {
                    rect (ctx, bcx + side * waveOff - cell * 0.4f, bcy - cell * 1.6f, cell * 0.85f, cell * 3.2f, lcdInk);
                    rect (ctx, bcx + side * (waveOff - cell * 0.8f) - cell * 0.4f, bcy - cell * 2.4f, cell * 0.85f, cell * 0.85f, lcdInk);
                    rect (ctx, bcx + side * (waveOff - cell * 0.8f) - cell * 0.4f, bcy + cell * 1.6f, cell * 0.85f, cell * 0.85f, lcdInk);
                }
            }
        }

        // ==========================================================
        // 15 Air Pop
        // Glossy pastel inflatable candy-ring frame with specular
        // shine arcs + bouncy rounded-petal 360-deg dual-tone polar
        // sound ring + plump candy-gloss core + floating mini bubbles.
        // ==========================================================
        inline void drawAirPop (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float bounce = 1.0f + 0.022f * ctx.bass + 0.032f * ctx.kick;
            const float su = u * bounce;

            const auto aqua  = ctx.accentA;
            const auto candy = ctx.accentB;
            const auto white = juce::Colours::white;
            const auto outline = ctx.dark ? blend (ctx.ink, white, 0.25f) : ctx.ink;
            const auto tubeFill = ctx.dark ? blend (candy, white, 0.20f)
                                           : blend (candy, white, 0.58f);
            const auto wellCol = ctx.dark ? blend (ctx.bg, aqua, 0.10f)
                                          : blend (ctx.bg, white, 0.52f);

            // 1. Glossy pastel inflatable candy-ring frame
            if (! ctx.bare)
                disc (ctx, cx + 2.0f * u, cy + 3.0f * u, 90.0f * su, alphaMul (aqua, 0.18f));
            disc (ctx, cx, cy, 90.0f * su, outline);
            disc (ctx, cx, cy, 87.5f * su, tubeFill);
            // Soft aqua inner pillow shade on inflatable ring
            arc (ctx, cx, cy, 67.5f * su, 87.0f * su, 0.15f, 2.55f,
                 alphaMul (aqua, 0.06f), alphaMul (aqua, 0.36f), 22);
            // Big glossy white inflatable vinyl shine arcs!
            arc (ctx, cx, cy, 73.0f * su, 83.5f * su, -2.55f, -1.05f,
                 alphaMul (white, 0.20f), alphaMul (white, 0.92f), 22);
            arc (ctx, cx, cy, 76.0f * su, 81.5f * su, -0.78f, -0.52f,
                 alphaMul (white, 0.88f), alphaMul (white, 0.88f), 6);
            arc (ctx, cx, cy, 73.5f * su, 79.5f * su, 0.72f, 1.55f,
                 alphaMul (white, 0.12f), alphaMul (white, 0.58f), 14);

            // 2. Clean sky-mint inner acoustic window
            const float winR = 67.0f * u;
            disc (ctx, cx, cy, winR + 2.0f * u, outline);
            disc (ctx, cx, cy, winR, wellCol);
            arc (ctx, cx, cy, winR * 0.84f, winR * 0.95f, -2.45f, -0.95f,
                 alphaMul (white, 0.05f), alphaMul (white, ctx.dark ? 0.20f : 0.78f), 16);

            drawShockwaves (ctx, 24.0f * u, winR - 3.0f * u, candy, 2.0f * u);

            // 3. Bouncy rounded-petal 360-deg dual-tone polar sound ring
            const int petals = (ctx.barCountIdx <= 0) ? 20 : 28;
            const float pStep = kTwoPi / (float) petals;
            const float baseR = (26.5f + 2.4f * ctx.bass + 3.2f * ctx.kick) * u;
            const float maxLen = 32.5f * u;
            const float spin = wrapPhase (ctx.phaseAngle, 0.15);

            for (int i = 0; i < petals; ++i)
            {
                const auto sp = sampleSpecSym (ctx, i, petals);
                const float a = -kPi * 0.5f + ((float) i + 0.5f) * pStep + spin;
                const float len = (4.5f + sp.val * 28.0f) * u;
                const float rTip = juce::jmin (winR - 5.0f * u, baseR + len);
                const float tipRad = juce::jlimit (2.2f * u, 4.8f * u, pStep * rTip * 0.34f);
                const auto pCol = (i % 2 == 0) ? candy : aqua;
                const float cosA = std::cos (a), sinA = std::sin (a);
                const float x0 = cx + cosA * baseR, y0 = cy + sinA * baseR;
                const float x1 = cx + cosA * (rTip - tipRad * 0.3f);
                const float y1 = cy + sinA * (rTip - tipRad * 0.3f);

                // Plump glossy capsule petal stem + rounded bubble cap + white vinyl glint dot
                line (ctx, x0, y0, x1, y1, tipRad * 0.84f, pCol);
                disc (ctx, x1, y1, tipRad, pCol);
                disc (ctx, x1 - tipRad * 0.30f, y1 - tipRad * 0.30f,
                      juce::jmax (0.85f, tipRad * 0.34f), alphaMul (white, 0.90f));

                if (sp.pk > 0.10f)
                {
                    const float pkR = juce::jmin (winR - 3.2f * u, baseR + 4.5f * u + sp.pk * maxLen);
                    const float px = cx + cosA * pkR;
                    const float py = cy + sinA * pkR;
                    disc (ctx, px, py, juce::jmax (1.4f, 1.9f * u), (i % 2 == 0) ? aqua : candy);
                }
            }

            // 4. Plump candy-gloss core
            const float coreR = (17.5f + 3.0f * ctx.bass + 3.8f * ctx.kick) * u;
            disc (ctx, cx, cy, coreR + 2.0f * u, outline);
            disc (ctx, cx, cy, coreR, candy);
            disc (ctx, cx, cy + coreR * 0.12f, coreR * 0.78f, blend (candy, white, 0.32f));
            // Glossy vinyl jelly-bean shine on top-left
            const float gx0 = cx - coreR * 0.40f, gy0 = cy - coreR * 0.25f;
            const float gx1 = cx - coreR * 0.16f, gy1 = cy - coreR * 0.46f;
            line (ctx, gx0, gy0, gx1, gy1, coreR * 0.14f, alphaMul (white, 0.94f));
            disc (ctx, gx0, gy0, coreR * 0.14f, alphaMul (white, 0.94f));
            disc (ctx, gx1, gy1, coreR * 0.13f, alphaMul (white, 0.94f));
            disc (ctx, cx + coreR * 0.34f, cy - coreR * 0.30f, coreR * 0.10f, alphaMul (white, 0.90f));

            // 5. Floating mini pastel vinyl bubbles in corners
            const float availX = ctx.clip.getWidth() * 0.5f - 10.0f * u;
            if (ctx.guides && availX > ctx.R * 0.96f)
            {
                const float xSp = juce::jmin (availX, ctx.R * 1.16f);
                const float ySp = juce::jmin (ctx.clip.getHeight() * 0.5f - 10.0f * u, ctx.R * 0.76f);
                const float bubs[4][3] = {
                    { -0.98f, -0.74f, 7.0f }, {  1.00f, -0.68f, 5.5f },
                    { -0.94f,  0.76f, 5.2f }, {  0.98f,  0.74f, 6.6f }
                };
                for (int i = 0; i < 4; ++i)
                {
                    const float bob = std::sin (wrapPhase (ctx.simTime, 2.0 + 0.3 * (double) i) + (float) i) * 3.0f * u;
                    const float bx = cx + bubs[i][0] * xSp;
                    const float by = cy + bubs[i][1] * ySp + bob;
                    const float br = (bubs[i][2] + 1.2f * ctx.high) * u;
                    const auto bc = (i % 2 == 0) ? aqua : candy;
                    disc (ctx, bx, by, br + 1.1f * u, outline);
                    disc (ctx, bx, by, br, bc);
                    disc (ctx, bx - br * 0.32f, by - br * 0.32f, br * 0.30f, alphaMul (white, 0.92f));
                }
            }
        }

        // ==========================================================
        // 16 Mini DV
        // Camcorder circular optical lens barrel bezel with focus-ring
        // notches + crisp timecode/EVF 360-deg dual-channel polar
        // wave ring + lens aperture blades core + subtle REC dot &
        // corner viewfinder brackets.
        // ==========================================================
        inline void drawMiniDV (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.014f * ctx.bass + 0.020f * ctx.kick;
            const float su = u * pulse;

            const auto evfCyan = ctx.accentA;
            const auto recAmb  = ctx.accentB;
            const auto barrel  = ctx.dark ? blend (ctx.faceCol, ctx.bg, 0.42f) : ctx.faceCol;
            const auto darkM   = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.34f) : ctx.ink;
            const auto wellCol = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.24f)
                                          : blend (ctx.bg, juce::Colours::white, 0.35f);

            // 1. Camcorder viewfinder corner brackets + REC dot
            if (ctx.guides)
            {
                const float arm = juce::jlimit (7.0f, 15.0f, 13.0f * u);
                const float th  = juce::jmax (1.3f, 1.7f * u);
                cornerBrackets (ctx, 6.0f, 6.0f, arm, th, alphaMul (ctx.ink, 0.72f));
                if (ctx.clip.getWidth() * 0.5f > ctx.R * 1.06f)
                {
                    const float rx = ctx.clip.getX() + 16.0f * u;
                    const float ry = ctx.clip.getY() + 14.0f * u;
                    const float blink = (std::sin (wrapPhase (ctx.simTime, 4.2)) > -0.35f) ? 1.0f : 0.35f;
                    disc (ctx, rx, ry, juce::jmax (2.2f, 3.2f * u), alphaMul (recAmb, blink));
                    drawText (ctx, rx + 16.0f * u, ry, "REC", 7.5f * u, alphaMul (ctx.ink, 0.85f));
                    drawText (ctx, ctx.clip.getRight() - 18.0f * u, ry, "DV", 7.5f * u, alphaMul (evfCyan, 0.85f));
                }
            }

            // 2. Circular optical lens barrel bezel with 36 focus-ring notches
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.6f * u, 90.0f * su, alphaMul (juce::Colours::black, 0.26f));
            disc (ctx, cx, cy, 90.0f * su, darkM);
            disc (ctx, cx, cy, 88.0f * su, barrel);
            const float lensRot = wrapPhase (ctx.phaseAngle, 0.16);
            for (int i = 0; i < 36; ++i)
            {
                const float a = lensRot + (float) i * (kTwoPi / 36.0f);
                const bool maj = (i % 3 == 0);
                const float r0 = (maj ? 77.5f : 81.5f) * su;
                const float r1 = 87.5f * su;
                line (ctx, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                      cx + std::cos (a) * r1, cy + std::sin (a) * r1,
                      maj ? juce::jmax (1.0f, 1.4f * u) : juce::jmax (0.65f, 0.9f * u), darkM);
            }
            ring (ctx, cx, cy, 74.5f * su, 1.4f * u, alphaMul (evfCyan, 0.55f));

            // 3. Optical lens EVF well + multi-coating glint
            const float winR = 68.5f * u;
            disc (ctx, cx, cy, winR + 1.6f * u, darkM);
            disc (ctx, cx, cy, winR, wellCol);
            arc (ctx, cx, cy, winR * 0.86f, winR * 0.96f, -2.45f, -1.05f,
                 alphaMul (evfCyan, 0.04f), alphaMul (evfCyan, 0.34f), 16);
            arc (ctx, cx, cy, winR * 0.86f, winR * 0.96f, 0.55f, 1.65f,
                 alphaMul (recAmb, 0.04f), alphaMul (recAmb, 0.26f), 12);

            drawShockwaves (ctx, 25.0f * u, winR - 3.0f * u, recAmb, 1.5f * u);

            // 4. Crisp EVF 360-deg dual-channel polar wave + telemetry ring
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (27.5f + 1.8f * ctx.bass + 2.2f * ctx.kick) * u;
            const float maxLen = 33.5f * u;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float rEnd = baseR + (2.4f + sp.val * 31.0f) * u;
                line (ctx, cx + std::cos (a) * baseR, cy + std::sin (a) * baseR,
                      cx + std::cos (a) * rEnd, cy + std::sin (a) * rEnd,
                      juce::jmax (0.85f, 1.25f * u), alphaMul (evfCyan, 0.52f + 0.45f * sp.val));
                if (sp.pk > 0.10f)
                {
                    const float pkR = juce::jmin (winR - 3.0f * u, baseR + 2.6f * u + sp.pk * maxLen);
                    disc (ctx, cx + std::cos (a) * pkR, cy + std::sin (a) * pkR,
                          juce::jmax (1.1f, 1.45f * u), recAmb);
                }
            }

            // Dual-channel L/R continuous EVF polar oscilloscope traces
            constexpr size_t kPts = 64;
            std::array<juce::Point<float>, kPts> waveA {}, waveB {};
            buildHaloPoints (ctx, waveA, (35.5f + 2.0f * ctx.bass) * u, 19.0f * u, 5.2f * u,
                             24.0f * u, winR - 4.5f * u, wrapPhase (ctx.phaseAngle, 0.10), false);
            buildHaloPoints (ctx, waveB, (31.5f + 1.5f * ctx.mid) * u, 14.5f * u, 5.8f * u,
                             23.0f * u, winR - 6.0f * u, -wrapPhase (ctx.phaseAngle, 0.14), true);
            strokeClosedLoop (ctx, waveA, juce::jmax (1.0f, 1.45f * u), recAmb);
            strokeClosedLoop (ctx, waveB, juce::jmax (0.80f, 1.10f * u), alphaMul (evfCyan, 0.85f));

            // 5. Mechanical 8-blade camera lens aperture iris core!
            const float irisR = (19.5f + 1.6f * ctx.bass + 2.0f * ctx.kick) * u;
            disc (ctx, cx, cy, irisR + 1.5f * u, evfCyan);
            disc (ctx, cx, cy, irisR, darkM);
            const float aperture = juce::jlimit (0.24f, 0.68f, 0.28f + 0.26f * ctx.bass + 0.18f * ctx.mid);
            const float innerR = irisR * aperture;
            constexpr int kBlades = 8;
            for (int i = 0; i < kBlades; ++i)
            {
                const float q0 = (float) i * (kTwoPi / (float) kBlades) + 0.35f * aperture;
                const float q1 = q0 + (kTwoPi / (float) kBlades);
                const juce::Point<float> p0 { cx + std::cos (q0) * irisR, cy + std::sin (q0) * irisR };
                const juce::Point<float> p1 { cx + std::cos (q1) * irisR, cy + std::sin (q1) * irisR };
                const juce::Point<float> p2 { cx + std::cos (q1 + 0.65f) * innerR, cy + std::sin (q1 + 0.65f) * innerR };
                const juce::Point<float> p3 { cx + std::cos (q0 + 0.65f) * innerR, cy + std::sin (q0 + 0.65f) * innerR };
                const auto bCol = blend (barrel, darkM, (i & 1) ? 0.35f : 0.12f);
                quad (ctx, p0, p1, p2, p3, bCol);
                line (ctx, p0.x, p0.y, p3.x, p3.y, juce::jmax (0.6f, 0.85f * u), darkM);
            }
            disc (ctx, cx, cy, innerR * 0.86f, wellCol);
            disc (ctx, cx - innerR * 0.28f, cy - innerR * 0.28f, juce::jmax (1.2f, innerR * 0.28f),
                  alphaMul (evfCyan, 0.82f));
            disc (ctx, cx + innerR * 0.24f, cy + innerR * 0.24f, juce::jmax (0.8f, innerR * 0.14f),
                  alphaMul (recAmb, 0.80f));
        }

        // ==========================================================
        // 17 Redline 02
        // Automotive racing tachometer circular bezel with redline
        // warning arc & RPM ticks + aggressive glowing amber/crimson
        // 360-deg polar telemetry ring + turbine/tach center hub +
        // top shift-light dots.
        // ==========================================================
        inline void drawRedline02 (const Context& ctx)
        {
            const float u = ctx.u;
            const float cx = ctx.cx, cy = ctx.cy;
            const float pulse = 1.0f + 0.018f * ctx.bass + 0.028f * ctx.kick;
            const float su = u * pulse;

            const auto amber   = ctx.accentA;
            const auto crimson = ctx.accentB;
            const auto gunmet  = ctx.dark ? blend (ctx.faceCol, ctx.bg, 0.30f) : ctx.faceCol;
            const auto darkRim = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.42f) : ctx.ink;
            const auto wellCol = ctx.dark ? blend (ctx.bg, juce::Colours::black, 0.22f)
                                          : blend (ctx.bg, juce::Colours::white, 0.35f);
            const auto metalHi = ctx.dark ? blend (ctx.ink, juce::Colours::white, 0.35f) : juce::Colours::white;

            // 1. Racing tachometer circular bezel + 4 bezel bolts
            if (! ctx.bare)
                disc (ctx, cx + 1.8f * u, cy + 2.8f * u, 90.0f * su, alphaMul (juce::Colours::black, 0.32f));
            disc (ctx, cx, cy, 90.5f * su, darkRim);
            disc (ctx, cx, cy, 88.0f * su, gunmet);
            arc (ctx, cx, cy, 70.0f * su, 87.5f * su, -2.55f, -0.65f,
                 alphaMul (metalHi, 0.05f), alphaMul (metalHi, 0.36f), 20);
            for (int q = 0; q < 4; ++q)
            {
                const float a = kPi * 0.25f + (float) q * (kPi * 0.5f);
                screw (ctx, cx + std::cos (a) * 82.0f * su, cy + std::sin (a) * 82.0f * su,
                       3.5f * su, darkRim, metalHi, darkRim, a);
            }

            // Blazing crimson REDLINE warning arc on upper-right bezel!
            arc (ctx, cx, cy, 71.0f * su, 77.0f * su, -0.58f, 0.88f, crimson, crimson, 16);
            if (! ctx.bare)
                arc (ctx, cx, cy, 69.5f * su, 78.5f * su, -0.58f, 0.88f,
                     alphaMul (crimson, 0.26f), alphaMul (crimson, 0.26f), 16);

            // 36 crisp automotive RPM perimeter ticks
            for (int i = 0; i < 36; ++i)
            {
                const float a = -kPi * 0.5f + (float) i * (kTwoPi / 36.0f);
                const bool maj = (i % 3 == 0);
                const bool inRed = (a > -0.58f && a < 0.88f);
                const float r0 = (maj ? 71.5f : 74.5f) * su;
                const float r1 = 80.5f * su;
                line (ctx, cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                      cx + std::cos (a) * r1, cy + std::sin (a) * r1,
                      maj ? juce::jmax (0.95f, 1.35f * u) : juce::jmax (0.55f, 0.75f * u),
                      inRed ? crimson : (maj ? amber : alphaMul (metalHi, 0.55f)));
            }

            // 2. Cockpit instrument dial well
            const float winR = 68.0f * u;
            disc (ctx, cx, cy, winR + 1.5f * u, darkRim);
            disc (ctx, cx, cy, winR, wellCol);
            ring (ctx, cx, cy, winR, 1.25f * u, alphaMul (amber, 0.55f));

            drawShockwaves (ctx, 25.0f * u, winR - 3.0f * u, crimson, 1.8f * u);

            // 3. Aggressive glowing amber/crimson 360-deg polar telemetry ring
            const int slots = (ctx.barCountIdx <= 0) ? 36 : 48;
            const float slotStep = kTwoPi / (float) slots;
            const float baseR = (27.5f + 2.0f * ctx.bass + 3.0f * ctx.kick) * u;
            const float maxLen = 34.0f * u;

            for (int s = 0; s < slots; ++s)
            {
                const auto sp = sampleSpecSym (ctx, s, slots);
                const float a = -kPi * 0.5f + ((float) s + 0.5f) * slotStep;
                const float halfArc = slotStep * 0.34f;
                const float rEnd = baseR + (2.8f + sp.val * 31.2f) * u;
                const bool redZone = (sp.val > 0.62f || (a > -0.58f && a < 0.88f && sp.val > 0.35f));
                const auto cIn  = amber;
                const auto cOut = redZone ? crimson : blend (amber, crimson, sp.val * 0.55f);

                if (! ctx.bare)
                    arc (ctx, cx, cy, baseR, rEnd + 1.6f * u, a - halfArc * 1.25f, a + halfArc * 1.25f,
                         alphaMul (cIn, 0.14f), alphaMul (cOut, 0.24f), 1);
                arc (ctx, cx, cy, baseR, rEnd, a - halfArc, a + halfArc, cIn, cOut, 1);

                if (sp.pk > 0.08f)
                {
                    const float pkR = juce::jmin (winR - 3.0f * u, baseR + 2.8f * u + sp.pk * maxLen);
                    arc (ctx, cx, cy, pkR, pkR + juce::jmax (1.5f, 2.2f * u),
                         a - halfArc, a + halfArc, crimson, crimson, 1);
                }
            }

            // Inner glowing telemetry contour trace
            constexpr size_t kPts = 48;
            std::array<juce::Point<float>, kPts> rpmPts {};
            buildHaloPoints (ctx, rpmPts, (26.0f + 1.5f * ctx.bass) * u, 13.5f * u, 3.8f * u,
                             22.0f * u, winR - 8.0f * u, wrapPhase (ctx.phaseAngle, 0.18), true);
            strokeClosedLoop (ctx, rpmPts, juce::jmax (0.85f, 1.25f * u), alphaMul (amber, 0.82f));

            // 4. Machined 6-vane spinning turbine / tach center hub
            const float hubR = (19.0f + 2.0f * ctx.bass + 2.6f * ctx.kick) * u;
            disc (ctx, cx, cy, hubR + 1.6f * u, crimson);
            disc (ctx, cx, cy, hubR, darkRim);
            const float turbRot = wrapPhase (ctx.phaseAngle, 1.35);
            for (int v = 0; v < 6; ++v)
            {
                const float va = turbRot + (float) v * (kTwoPi / 6.0f);
                const float va2 = va + 0.45f;
                const juce::Point<float> p0 { cx + std::cos (va) * (hubR * 0.25f), cy + std::sin (va) * (hubR * 0.25f) };
                const juce::Point<float> p1 { cx + std::cos (va2) * (hubR * 0.90f), cy + std::sin (va2) * (hubR * 0.90f) };
                const juce::Point<float> p2 { cx + std::cos (va2 + 0.36f) * (hubR * 0.86f), cy + std::sin (va2 + 0.36f) * (hubR * 0.86f) };
                const juce::Point<float> p3 { cx + std::cos (va + 0.36f) * (hubR * 0.25f), cy + std::sin (va + 0.36f) * (hubR * 0.25f) };
                quad (ctx, p0, p1, p2, p3, blend (gunmet, metalHi, 0.48f));
                line (ctx, p0.x, p0.y, p1.x, p1.y, juce::jmax (0.6f, 0.85f * u), amber);
            }
            disc (ctx, cx, cy, hubR * 0.34f, crimson);
            disc (ctx, cx, cy, hubR * 0.18f, metalHi);

            // 5. Top 5 progressive shift-light LED pods cleanly above tach crown
            {
                const float topSpace = (cy - ctx.clip.getY()) - 93.0f * su;
                const float ledY = (topSpace >= 9.0f * u) ? (cy - 98.0f * su) : (cy - 84.0f * su);
                const float ledR = juce::jmax (1.8f, 3.2f * u);
                const float gap  = ledR * 2.8f;
                const float revDrive = juce::jlimit (0.0f, 1.0f, ctx.bass * 0.65f + ctx.mid * 0.45f + ctx.kick * 0.35f);
                const int litLeds = (int) std::round (revDrive * 5.0f);
                for (int i = 0; i < 5; ++i)
                {
                    const float lx = cx + ((float) (i - 2)) * gap;
                    const bool lit = (i < litLeds);
                    const auto lc = (i >= 3) ? crimson : amber;
                    disc (ctx, lx, ledY, ledR + 1.0f * u, darkRim);
                    if (lit && ! ctx.bare)
                        disc (ctx, lx, ledY, ledR * 1.55f, alphaMul (lc, 0.35f));
                    disc (ctx, lx, ledY, ledR, lit ? lc : alphaMul (gunmet, 0.85f));
                }
            }
        }
    } // namespace detail

    // Dispatch styles 0..11 & 13..17 (style 12 = untouched Purikura in VisualStageModule.cpp)
    inline void draw (int style, const Context& ctx)
    {
        if (ctx.R < 7.0f || ctx.u <= 0.0f)
            return;

        switch (style)
        {
            case 0:  detail::drawPixelClassic   (ctx); break;
            case 1:  detail::drawClassicDesktop (ctx); break;
            case 2:  detail::drawLunaDesktop    (ctx); break;
            case 3:  detail::drawMirrorSilver   (ctx); break;
            case 4:  detail::drawLiquidMercury  (ctx); break;
            case 5:  detail::drawPaperWhite     (ctx); break;
            case 6:  detail::drawLiquidGlass    (ctx); break;
            case 7:  detail::drawNeonCyber      (ctx); break;
            case 8:  detail::drawCrtTerminal    (ctx); break;
            case 9:  detail::drawBlueberryMD    (ctx); break;
            case 10: detail::drawMidnightVCD    (ctx); break;
            case 11: detail::drawDolphinDeck    (ctx); break;
            case 13: detail::drawBasementRave   (ctx); break;
            case 14: detail::drawFlipPhone      (ctx); break;
            case 15: detail::drawAirPop         (ctx); break;
            case 16: detail::drawMiniDV         (ctx); break;
            case 17: detail::drawRedline02      (ctx); break;
            default: detail::drawPixelClassic   (ctx); break;
        }
    }
} // namespace y2k::polar_exclusive
