#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <vector>

#include "source/ui/ThemeExclusive.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/ExclusiveInstruments.h"
#include "source/ui/modules/MillenniumDolphin.h"

// ============================================================================
// ExclusiveStereoField.h
//   18-Theme Creative Packaged StereoField Theme Exclusive Suite.
//
//   Every one of the 18 Y2Kmeter visual styles wraps the REAL live stereo
//   soundfield (L/R polar scatter cloud, dual-layer energy lobes, 3-band
//   separation, stereo centroid balance & spread telemetry) inside a bespoke,
//   theme-authentic hardware/subculture housing with smooth frame-rate-
//   independent audio-reactive animation.
//
//   Design invariants:
//     - Single vertex-stream renderer shared identically by OpenGL
//       (buildGlSnapshot) and CPU fallback (paintLegacyContent via cpu()).
//     - Zero per-frame heap allocations; all primitives clipped strictly
//       to canvas bounds (GL direct rendering uses no glScissor).
//     - Full dark & light theme contrast discipline via readableInkOn /
//       readableAccentOn; respects chroma-key, transparent backdrop,
//       shouldHideModuleGuides, and compact panel sizes.
//     - Pure ASCII header for cross-platform MSVC / macOS Clang safety.
// ============================================================================
namespace y2k::exclusive::stereofield
{
    using Box = juce::Rectangle<float>;
    using Pt  = juce::Point<float>;
    using Ink = juce::Colour;

    static constexpr int   kMaxBins = 49; // 0..48 spanning [-90 deg .. +90 deg]
    static constexpr float kPi      = 3.14159265358979323846f;
    static constexpr float kHalfPi  = 1.57079632679489661923f;
    static constexpr float kTwoPi   = 6.28318530717958647692f;

    inline float clamp01 (float v) noexcept
    {
        return std::isfinite (v) ? juce::jlimit (0.0f, 1.0f, v) : 0.0f;
    }

    inline float wrap01 (float v) noexcept
    {
        return v - std::floor (v);
    }

    // Normalized stereo polar sample (geometry-independent so any theme
    // housing can project the real live soundfield into its own viewport).
    struct PolarPoint
    {
        float angle01  = 0.0f; // [-1, +1]: -1 = pure L, 0 = C, +1 = pure R
        float radius01 = 0.0f; // [0, 1]
        Ink   col;
        int   layer    = 0;    // 0..2
    };

    // Frame-rate-independent audio-reactive animation & polar envelope state.
    // Updated strictly once per AnalyserHub frame inside onFrame(dt), never in paint().
    struct AnimState
    {
        double phaseSec       = 0.0;
        float  level          = 0.0f;
        float  levelL         = 0.0f;
        float  levelR         = 0.0f;
        float  balance        = 0.0f;  // [-1, +1]
        float  spread         = 0.25f; // [0, 1]
        float  attack         = 0.0f;  // transient pulse [0, 1]
        float  energyLow      = 0.0f;
        float  energyMid      = 0.0f;
        float  energyHigh     = 0.0f;
        float  autoGainFactor = 1.0f;
        int    activeLayers   = 1;

        std::array<float, kMaxBins> peakBins {};
        std::array<float, kMaxBins> rmsBins  {};
        std::array<float, kMaxBins> holdBins {};
        std::array<Ink,   kMaxBins> binCols  {};

        std::array<std::array<float, kMaxBins>, 3> layerPeak {};
        std::array<std::array<float, kMaxBins>, 3> layerRms  {};
        std::array<std::array<Ink,   kMaxBins>, 3> layerCol  {};

        void reset() noexcept
        {
            level = levelL = levelR = balance = attack = 0.0f;
            energyLow = energyMid = energyHigh = 0.0f;
            spread = 0.25f;
            activeLayers = 1;
            peakBins.fill (0.0f);
            rmsBins.fill (0.0f);
            holdBins.fill (0.0f);
            for (int l = 0; l < 3; ++l)
            {
                layerPeak[(size_t) l].fill (0.0f);
                layerRms[(size_t) l].fill (0.0f);
            }
        }

        void advance (float dtSec, const float* L, const float* R, int n,
                      float gainFactor, const std::vector<PolarPoint>& pts,
                      float fadeSpeed) noexcept
        {
            const float dt = juce::jlimit (0.0f, 0.10f, dtSec);
            autoGainFactor = juce::jlimit (0.1f, 10.0f, gainFactor);

            // 1. Compute real stereo L/R RMS & rough band energy proxies directly from buffer.
            float sumL2 = 0.0f, sumR2 = 0.0f, pk = 0.0f;
            float lowAcc = 0.0f, highAcc = 0.0f, lpState = 0.0f;
            float prevMono = 0.0f;
            const int stride = juce::jmax (1, n / 256);
            int samples = 0;
            if (L != nullptr && R != nullptr && n > 1)
            {
                for (int i = 0; i < n; i += stride)
                {
                    const float l = std::isfinite (L[i]) ? L[i] : 0.0f;
                    const float r = std::isfinite (R[i]) ? R[i] : 0.0f;
                    const float al = std::abs (l), ar = std::abs (r);
                    sumL2 += l * l;
                    sumR2 += r * r;
                    pk = juce::jmax (pk, juce::jmax (al, ar));
                    const float mono = 0.5f * (l + r);
                    lpState += 0.14f * (mono - lpState);
                    lowAcc += lpState * lpState;
                    const float diff = mono - prevMono;
                    highAcc += diff * diff;
                    prevMono = mono;
                    ++samples;
                }
            }

            const float invS  = (samples > 0) ? (1.0f / (float) samples) : 0.0f;
            const float rmsL  = clamp01 (std::sqrt (sumL2 * invS) * autoGainFactor * 1.45f);
            const float rmsR  = clamp01 (std::sqrt (sumR2 * invS) * autoGainFactor * 1.45f);
            const float lvlIn = clamp01 (juce::jmax (rmsL, rmsR) * 0.72f + clamp01 (pk * autoGainFactor) * 0.28f);
            const float loIn  = clamp01 (std::sqrt (lowAcc * invS) * autoGainFactor * 1.85f);
            const float hiIn  = clamp01 (std::sqrt (highAcc * invS) * autoGainFactor * 1.65f);
            const float midIn = clamp01 (lvlIn * 1.15f - 0.35f * loIn - 0.25f * hiIn);

            auto follow = [dt] (float cur, float target, float tauUp, float tauDown) noexcept -> float
            {
                if (dt <= 0.0f) return target;
                const float tau = (target > cur) ? tauUp : tauDown;
                return cur + (target - cur) * (1.0f - std::exp (-dt / juce::jmax (0.005f, tau)));
            };

            const float transient = clamp01 ((lvlIn - level) * 3.8f + (loIn - energyLow) * 2.2f);
            attack     = follow (attack,     transient, 0.030f, 0.24f);
            levelL     = follow (levelL,     rmsL,      0.045f, 0.22f);
            levelR     = follow (levelR,     rmsR,      0.045f, 0.22f);
            level      = follow (level,      lvlIn,     0.050f, 0.26f);
            energyLow  = follow (energyLow,  loIn,      0.070f, 0.28f);
            energyMid  = follow (energyMid,  midIn,     0.080f, 0.25f);
            energyHigh = follow (energyHigh, hiIn,      0.055f, 0.20f);

            // Advance animation clock smoothly (gentle idle motion + lively music reactivity).
            phaseSec += (double) dt * (0.28 + 1.38 * (double) level + 0.55 * (double) attack);
            if (phaseSec > 100000.0)
                phaseSec = std::fmod (phaseSec, 10000.0);

            // 2. Bin normalized polar points into 49 smooth angular buckets (0..48) + peak-hold decay.
            const float holdDecay = (dt > 0.0f) ? std::exp (-dt * (1.25f * juce::jmax (0.2f, fadeSpeed))) : 1.0f;
            float instPower[3][kMaxBins] {};
            float instWeight[3][kMaxBins] {};
            float instTop[3][kMaxBins] {};
            Ink   instCol[3][kMaxBins] {};

            float totPower[kMaxBins] {};
            float totWeight[kMaxBins] {};
            float totTop[kMaxBins] {};
            Ink   totCol[kMaxBins] {};

            int layersFound = 1;
            float sumW = 0.0f, momentA = 0.0f;

            for (const auto& p : pts)
            {
                const float r = clamp01 (p.radius01);
                if (r < 0.002f) continue;
                const float a01 = juce::jlimit (-1.0f, 1.0f, p.angle01);
                const float pos = (a01 * 0.5f + 0.5f) * (float) (kMaxBins - 1);
                const int ly = juce::jlimit (0, 2, p.layer);
                layersFound = juce::jmax (layersFound, ly + 1);

                const int i0 = juce::jmax (0, (int) pos - 1);
                const int i1 = juce::jmin (kMaxBins - 1, (int) pos + 2);
                for (int i = i0; i <= i1; ++i)
                {
                    const float d = pos - (float) i;
                    const float w = clamp01 (1.0f - d * d * 0.30f);
                    const float rw = r * w;
                    instPower[ly][i]  += r * r * w;
                    instWeight[ly][i] += w;
                    if (rw > instTop[ly][i]) { instTop[ly][i] = rw; instCol[ly][i] = p.col; }

                    totPower[i]  += r * r * w;
                    totWeight[i] += w;
                    if (rw > totTop[i]) { totTop[i] = rw; totCol[i] = p.col; }
                }

                const float w2 = r * r;
                momentA += a01 * w2;
                sumW    += w2;
            }

            activeLayers = layersFound;
            const float envBlend = (dt > 0.0f) ? (1.0f - std::exp (-dt / 0.055f)) : 1.0f;

            for (int i = 0; i < kMaxBins; ++i)
            {
                const float curPk  = clamp01 (totTop[i]);
                const float curRms = (totWeight[i] > 1e-4f) ? clamp01 (std::sqrt (totPower[i] / totWeight[i])) : 0.0f;
                peakBins[(size_t) i] += (curPk  - peakBins[(size_t) i]) * envBlend;
                rmsBins[(size_t) i]  += (curRms - rmsBins[(size_t) i])  * envBlend;
                holdBins[(size_t) i]  = juce::jmax (curPk, holdBins[(size_t) i] * holdDecay);
                if (! totCol[i].isTransparent())
                    binCols[(size_t) i] = totCol[i];

                for (int ly = 0; ly < 3; ++ly)
                {
                    const float lp  = clamp01 (instTop[ly][i]);
                    const float lr  = (instWeight[ly][i] > 1e-4f) ? clamp01 (std::sqrt (instPower[ly][i] / instWeight[ly][i])) : 0.0f;
                    layerPeak[(size_t) ly][(size_t) i] += (lp - layerPeak[(size_t) ly][(size_t) i]) * envBlend;
                    layerRms[(size_t) ly][(size_t) i]  += (lr - layerRms[(size_t) ly][(size_t) i])  * envBlend;
                    if (! instCol[ly][i].isTransparent())
                        layerCol[(size_t) ly][(size_t) i] = instCol[ly][i];
                }
            }

            if (sumW > 1e-4f)
            {
                const float instBal = juce::jlimit (-1.0f, 1.0f, momentA / sumW);
                float var = 0.0f;
                for (const auto& p : pts)
                {
                    const float r = clamp01 (p.radius01);
                    if (r < 0.002f) continue;
                    const float d = p.angle01 - instBal;
                    var += d * d * r * r;
                }
                const float instSpread = clamp01 (std::sqrt (var / sumW) * 1.45f);
                balance = follow (balance, instBal,    0.065f, 0.065f);
                spread  = follow (spread,  instSpread, 0.090f, 0.140f);
            }
            else
            {
                balance = follow (balance, 0.0f,  0.18f, 0.18f);
                spread  = follow (spread,  0.15f, 0.25f, 0.25f);
            }
        }

        // Refresh palette colours cleanly after a theme/palette change without
        // advancing animation time or decaying peak-hold bins.
        void refreshColours (const std::vector<PolarPoint>& pts) noexcept
        {
            if (pts.empty()) return;
            float bestTot[kMaxBins] {};
            float bestLy[3][kMaxBins] {};
            int layersFound = 1;
            for (const auto& p : pts)
            {
                const float r = clamp01 (p.radius01);
                if (r < 0.002f) continue;
                const float a01 = juce::jlimit (-1.0f, 1.0f, p.angle01);
                const float pos = (a01 * 0.5f + 0.5f) * (float) (kMaxBins - 1);
                const int ly = juce::jlimit (0, 2, p.layer);
                layersFound = juce::jmax (layersFound, ly + 1);
                const int idx = juce::jlimit (0, kMaxBins - 1, juce::roundToInt (pos));
                if (r >= bestTot[idx]) { bestTot[idx] = r; binCols[(size_t) idx] = p.col; }
                if (r >= bestLy[ly][idx]) { bestLy[ly][idx] = r; layerCol[(size_t) ly][(size_t) idx] = p.col; }
            }
            activeLayers = layersFound;
        }
    };

    // Styling descriptor for rendering the real live stereo soundfield inside
    // each theme's custom viewport (origin, R).
    struct SoundfieldStyle
    {
        enum class DotKind { square, circle, glowBead, hollowRing, diamond, starDot, streak };
        enum class PointerKind { needle, pixelCross, teardrop, tonearm, mercuryBead, compass, prismDiamond, cyberLock, crtSweep, laserBeam, sonarPing, ribbonCharm, raveLaser, lcdArrow, candyOrb, afBox, tachNeedle };

        DotKind     dotKind       = DotKind::circle;
        PointerKind pointerKind   = PointerKind::needle;
        float       fanPeakAlpha  = 0.22f;
        float       fanRmsAlpha   = 0.26f;
        float       edgeWidth     = 1.6f;
        bool        pixelSnap     = false;
        bool        showInnerGrid = true;
        bool        drawHoldRim   = false;
        Ink         gridTint;
        Ink         edgeOverride; // transparent = use live point/palette colour
        Ink         pointerCol;
        Ink         pointerAccent;
    };

    // ========================================================================
    // Unified Vertex-Stream Painter for all 18 Creative StereoField Packages
    // ========================================================================
    struct PackageRenderer
    {
        std::vector<float>&            v;
        Box                            canvas;
        const AnimState&               anim;
        const std::vector<PolarPoint>& pts;
        float                          dotSize;
        bool                           showRings;
        bool                           showLabels;

        // Cached palette & layout metrics
        const bool  dark    = lab::isDarkCanvas();
        const bool  bare    = PinkXP::shouldHideModuleBackplate();
        const bool  green   = PinkXP::isGreenScreenBackdrop();
        const bool  guides  = ! PinkXP::shouldHideModuleGuides();
        const Ink   bg      = PinkXP::content;
        const Ink   ink     = PinkXP::readableInkOn (PinkXP::content);
        const Ink   pri     = pigment (lab::primaryAccent(), 3.0f);
        const Ink   sec     = pigment (lab::secondaryAccent (true), 2.8f);
        const Ink   face    = PinkXP::face;
        const Ink   hl      = PinkXP::hl;
        const Ink   shdw    = PinkXP::shdw;
        const Ink   darkRim = PinkXP::dark;
        const Ink   okCol   = pigment (PinkXP::ok, 2.8f);
        const Ink   warnCol = pigment (PinkXP::warn, 2.8f);
        const Ink   hotCol  = pigment (PinkXP::danger, 3.0f);
        const Ink   hiWhite = juce::Colours::white;

        const float W       = canvas.getWidth();
        const float H       = canvas.getHeight();
        const float minDim  = juce::jmin (canvas.getWidth(), canvas.getHeight());
        const float sc      = juce::jlimit (0.48f, 1.85f, minDim / 180.0f);
        const bool  compact = minDim < 92.0f;
        const float t       = (float) std::fmod (anim.phaseSec, 200.0 * (double) kTwoPi);

        // ---- Geometry Primitives (all strictly clipped to canvas) ----
        static Pt polarRay (float stereoAngle) noexcept
        {
            // stereoAngle in [-pi/2, +pi/2]: -pi/2=left, 0=top(center), +pi/2=right
            return { std::sin (stereoAngle), -std::cos (stereoAngle) };
        }

        void quad (Box r, Ink c) const
        {
            lab::appendClippedQuad (v, r, canvas, c);
        }

        void gradV (Box r, Ink top, Ink bot) const
        {
            lab::appendClippedGradQuadV (v, r, canvas, top, bot);
        }

        void gradH (Box r, Ink left, Ink right) const
        {
            lab::appendClippedGradQuadH (v, r, canvas, left, right);
        }

        void border (Box r, float thick, Ink c) const
        {
            lab::appendClippedBorder (v, r, thick, c, canvas);
        }

        void line (Pt a, Pt b, float w, Ink c) const
        {
            lab::appendClippedLine (v, a.x, a.y, b.x, b.y, w * 0.5f, c, canvas);
        }

        void tri (Pt a, Pt b, Pt c, Ink col) const
        {
            lab::appendClippedTri (v, lab::makeColorVert (a.x, a.y, col),
                                   lab::makeColorVert (b.x, b.y, col),
                                   lab::makeColorVert (c.x, c.y, col), canvas);
        }

        void poly4 (Pt a, Pt b, Pt c, Pt d, Ink col) const
        {
            tri (a, b, c, col);
            tri (a, c, d, col);
        }

        void disc (Pt p, float r, Ink c, int segs = 16) const
        {
            lab::appendClippedDisc (v, p.x, p.y, r, c, canvas, segs);
        }

        void ring (Pt p, float r, float thick, Ink c, int segs = 28) const
        {
            lab::appendClippedCircleOutline (v, p.x, p.y, r, thick, c, canvas, segs);
        }

        // Semicircular arc using stereo angle convention: a0..a1 in [-pi/2, +pi/2]
        void stereoArc (Pt origin, float r, float a0, float a1, float thick, Ink c, int segs = 40) const
        {
            if (r <= 0.5f || c.getFloatAlpha() <= 0.002f) return;
            const float halfT = juce::jmax (0.4f, thick * 0.5f);
            // Convert stereo angle (0 = up) to screen ring angle (-pi/2 = up)
            lab::appendClippedRingArc (v, origin.x, origin.y,
                                       juce::jmax (0.0f, r - halfT), r + halfT,
                                       a0 - kHalfPi, a1 - kHalfPi, segs, c, c, canvas);
        }

        void stereoRingBand (Pt origin, float rIn, float rOut, float a0, float a1,
                             Ink cIn, Ink cOut, int segs = 36) const
        {
            lab::appendClippedRingArc (v, origin.x, origin.y, rIn, rOut,
                                       a0 - kHalfPi, a1 - kHalfPi, segs, cIn, cOut, canvas);
        }

        // Chamfered / rounded box using 12-vertex octagon-pill approximation (zero alloc, crisp GL/CPU)
        void chamferBox (Box r, float cut, Ink fillCol) const
        {
            if (r.isEmpty() || fillCol.getFloatAlpha() <= 0.002f) return;
            const float c = juce::jlimit (0.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.48f, cut);
            if (c < 0.8f) { quad (r, fillCol); return; }
            const float x0 = r.getX(), x1 = r.getRight(), y0 = r.getY(), y1 = r.getBottom();
            // Center rect + top/bottom strips + 4 corner triangles
            quad ({ x0, y0 + c, r.getWidth(), r.getHeight() - 2.0f * c }, fillCol);
            quad ({ x0 + c, y0, r.getWidth() - 2.0f * c, c }, fillCol);
            quad ({ x0 + c, y1 - c, r.getWidth() - 2.0f * c, c }, fillCol);
            tri ({ x0 + c, y0 }, { x0, y0 + c }, { x0 + c, y0 + c }, fillCol);
            tri ({ x1 - c, y0 }, { x1 - c, y0 + c }, { x1, y0 + c }, fillCol);
            tri ({ x0, y1 - c }, { x0 + c, y1 }, { x0 + c, y1 - c }, fillCol);
            tri ({ x1, y1 - c }, { x1 - c, y1 - c }, { x1 - c, y1 }, fillCol);
        }

        void chamferBorder (Box r, float cut, float thick, Ink col) const
        {
            if (r.isEmpty() || col.getFloatAlpha() <= 0.002f) return;
            const float c = juce::jlimit (0.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.48f, cut);
            if (c < 0.8f) { border (r, thick, col); return; }
            const float x0 = r.getX(), x1 = r.getRight(), y0 = r.getY(), y1 = r.getBottom();
            const Pt pts8[8] = {
                { x0 + c, y0 }, { x1 - c, y0 }, { x1, y0 + c }, { x1, y1 - c },
                { x1 - c, y1 }, { x0 + c, y1 }, { x0, y1 - c }, { x0, y0 + c }
            };
            for (int i = 0; i < 8; ++i)
                line (pts8[i], pts8[(i + 1) & 7], thick, col);
        }

        // Rounded corner pill box (4 corner quarter-discs + 3 rects)
        void pillBox (Box r, float rad, Ink col) const
        {
            if (r.isEmpty() || col.getFloatAlpha() <= 0.002f) return;
            const float cr = juce::jlimit (0.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.49f, rad);
            if (cr < 1.0f) { quad (r, col); return; }
            const float x0 = r.getX(), x1 = r.getRight(), y0 = r.getY(), y1 = r.getBottom();
            quad ({ x0 + cr, y0, r.getWidth() - 2.0f * cr, r.getHeight() }, col);
            quad ({ x0, y0 + cr, cr, r.getHeight() - 2.0f * cr }, col);
            quad ({ x1 - cr, y0 + cr, cr, r.getHeight() - 2.0f * cr }, col);
            disc ({ x0 + cr, y0 + cr }, cr, col, 12);
            disc ({ x1 - cr, y0 + cr }, cr, col, 12);
            disc ({ x0 + cr, y1 - cr }, cr, col, 12);
            disc ({ x1 - cr, y1 - cr }, cr, col, 12);
        }

        // Smooth rounded rectangle border matching pillBox geometry (zero alloc)
        void pillBorder (Box r, float rad, float thick, Ink col) const
        {
            if (r.isEmpty() || col.getFloatAlpha() <= 0.002f) return;
            const float cr = juce::jlimit (0.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.49f, rad);
            if (cr < 1.0f) { border (r, thick, col); return; }
            const float x0 = r.getX(), x1 = r.getRight(), y0 = r.getY(), y1 = r.getBottom();
            const float ht = juce::jmax (0.4f, thick * 0.5f);
            const float rIn = juce::jmax (0.0f, cr - ht), rOut = cr + ht;
            line ({ x0 + cr, y0 }, { x1 - cr, y0 }, thick, col);
            line ({ x0 + cr, y1 }, { x1 - cr, y1 }, thick, col);
            line ({ x0, y0 + cr }, { x0, y1 - cr }, thick, col);
            line ({ x1, y0 + cr }, { x1, y1 - cr }, thick, col);
            lab::appendClippedRingArc (v, x0 + cr, y0 + cr, rIn, rOut, kPi,       kPi * 1.5f, 8, col, col, canvas);
            lab::appendClippedRingArc (v, x1 - cr, y0 + cr, rIn, rOut, -kHalfPi,  0.0f,       8, col, col, canvas);
            lab::appendClippedRingArc (v, x1 - cr, y1 - cr, rIn, rOut, 0.0f,      kHalfPi,    8, col, col, canvas);
            lab::appendClippedRingArc (v, x0 + cr, y1 - cr, rIn, rOut, kHalfPi,   kPi,        8, col, col, canvas);
        }

        void star4 (Pt p, float r, Ink col) const
        {
            if (r < 1.0f) return;
            const float mid = r * 0.24f;
            for (float s : { -1.0f, 1.0f })
            {
                tri ({ p.x - mid, p.y }, { p.x + mid, p.y }, { p.x, p.y + s * r }, col);
                tri ({ p.x, p.y - mid }, { p.x, p.y + mid }, { p.x + s * r * 0.85f, p.y }, col);
            }
        }

        void diamond (Pt p, float r, Ink col) const
        {
            tri ({ p.x, p.y - r }, { p.x + r, p.y }, { p.x, p.y + r }, col);
            tri ({ p.x, p.y - r }, { p.x, p.y + r }, { p.x - r, p.y }, col);
        }

        void heart (Pt p, float r, Ink col) const
        {
            if (r < 1.2f) return;
            disc ({ p.x - r * 0.44f, p.y - r * 0.24f }, r * 0.54f, col, 12);
            disc ({ p.x + r * 0.44f, p.y - r * 0.24f }, r * 0.54f, col, 12);
            tri ({ p.x - r * 0.94f, p.y - r * 0.05f },
                 { p.x + r * 0.94f, p.y - r * 0.05f },
                 { p.x, p.y + r * 0.98f }, col);
        }

        // Handcrafted Purikura sticker ribbon bow (clean two-loop bow + fluttering tails + knot)
        void ribbonBow (Pt p, float r, Ink mainCol, Ink hiCol, Ink outCol, float bob) const
        {
            if (r < 3.0f) return;
            // Tails
            for (float s : { -1.0f, 1.0f })
            {
                const Pt t0 = p + Pt (s * r * 0.16f, r * 0.15f);
                const Pt t1 = p + Pt (s * r * 0.88f, r * 0.98f + bob * s);
                const Pt t2 = p + Pt (s * r * 0.44f, r * 1.05f + bob * s);
                const Pt t3 = p + Pt (s * r * 0.02f, r * 0.35f);
                poly4 (t0 + Pt (0, -1), t1 + Pt (s * 1.2f, 1.2f), t2 + Pt (-s * 0.8f, 1.4f), t3, outCol);
                poly4 (t0, t1, t2, t3, mainCol);
            }
            // Loops (outline -> white sticker halo -> pastel fill -> top highlight)
            for (float s : { -1.0f, 1.0f })
            {
                const Pt topOuter = p + Pt (s * r * 1.25f, -r * 0.72f - bob * 0.5f);
                const Pt botOuter = p + Pt (s * r * 1.18f,  r * 0.52f + bob * 0.4f);
                const Pt midOuter = p + Pt (s * r * 1.42f, -r * 0.10f);
                tri (p, topOuter + Pt (s * 1.5f, -1.5f), midOuter + Pt (s * 1.8f, 0), outCol);
                tri (p, midOuter + Pt (s * 1.8f, 0), botOuter + Pt (s * 1.5f, 1.5f), outCol);
                tri (p, topOuter, midOuter, mainCol);
                tri (p, midOuter, botOuter, mainCol);
                tri (p + Pt (s * r * 0.25f, -r * 0.12f),
                     p + Pt (s * r * 0.95f, -r * 0.48f - bob * 0.3f),
                     p + Pt (s * r * 0.92f, -r * 0.05f), hiCol);
            }
            disc (p, r * 0.40f, outCol, 12);
            disc (p, r * 0.29f, mainCol, 12);
            disc (p - Pt (r * 0.08f, r * 0.08f), r * 0.11f, hiCol, 8);
        }

        // Crisp 5x7 pixel-font text renderer (works identically in GL and CPU!)
        void text5x7 (const char* str, float x, float y, float charW, float charH,
                      float gap, Ink col, int align = 0) const
        {
            if (str == nullptr || *str == '\0' || charW < 2.0f || charH < 3.0f) return;
            int len = 0;
            while (str[len] != '\0') ++len;
            const float totalW = (float) len * charW + (float) juce::jmax (0, len - 1) * gap;
            float cx = x;
            if (align == 1) cx = x - totalW * 0.5f;      // centred
            else if (align == 2) cx = x - totalW;        // right-aligned

            for (int i = 0; i < len; ++i)
            {
                const char ch = str[i];
                if (ch != ' ')
                {
                    if (ch == '-')
                        quad ({ cx + charW * 0.15f, y + charH * 0.45f, charW * 0.70f, juce::jmax (1.0f, charH / 7.0f) }, col);
                    else if (ch == '.')
                        quad ({ cx + charW * 0.35f, y + charH * 0.80f, juce::jmax (1.2f, charW * 0.28f), juce::jmax (1.2f, charH * 0.18f) }, col);
                    else if (ch == ':')
                    {
                        const float ps = juce::jmax (1.1f, charH / 7.0f);
                        quad ({ cx + charW * 0.38f, y + charH * 0.25f, ps, ps }, col);
                        quad ({ cx + charW * 0.38f, y + charH * 0.65f, ps, ps }, col);
                    }
                    else if (ch == '/')
                        line ({ cx + charW * 0.15f, y + charH }, { cx + charW * 0.85f, y }, juce::jmax (1.0f, charW * 0.22f), col);
                    else if (ch == '>')
                        lab::appendBitmapGlyph (v, 46, { cx, y, charW, charH }, col, canvas);
                    else
                        lab::appendBitmapGlyph (v, lab::glyphIndexForChar (ch), { cx, y, charW, charH }, col, canvas);
                }
                cx += charW + gap;
            }
        }

        // Compute semicircular radar geometry fitting cleanly inside an inner viewport box.
        void fitRadarInBox (Box inner, Pt& outOrigin, float& outR) const noexcept
        {
            const float padX = juce::jmax (4.0f, inner.getWidth() * 0.04f);
            const float maxR = juce::jmin ((inner.getWidth() - 2.0f * padX) * 0.5f,
                                           inner.getHeight() - 3.0f);
            outR = juce::jmax (10.0f, maxR);
            outOrigin = { inner.getCentreX(), inner.getBottom() - 2.0f };
        }

        // Render an inner L / C / R legend cleanly anchored to (origin, R)
        void drawLcrMarks (Pt origin, float R, Ink col, float sizeScale = 1.0f) const
        {
            if (! guides || ! showLabels || R < 28.0f) return;
            const float cw = juce::jlimit (3.5f, 6.2f, R * 0.055f * sizeScale);
            const float ch = cw * 1.38f;
            text5x7 ("L", origin.x - R + 2.0f, origin.y - ch - 2.0f, cw, ch, 1.0f, col, 0);
            text5x7 ("R", origin.x + R - 2.0f, origin.y - ch - 2.0f, cw, ch, 1.0f, col, 2);
            text5x7 ("C", origin.x, origin.y - R + 3.0f, cw, ch, 1.0f, col.withMultipliedAlpha (0.85f), 1);
        }

        // ====================================================================
        // Core Real Live Stereo Soundfield Renderer (shared by all 18 themes!)
        //   Projects the real live L/R energy fan, peak/RMS lobes, live stereo
        //   scatter points, inner rings, and theme-authentic balance indicator
        //   cleanly into ANY theme's custom (origin, R) viewport.
        // ====================================================================
        void drawLiveSoundfield (Pt origin, float R, const SoundfieldStyle& st) const
        {
            if (R <= 6.0f) return;
            const Ink gridC = st.gridTint.isTransparent() ? ink.withAlpha (0.24f) : st.gridTint;
            const Ink ptrC  = st.pointerCol.isTransparent() ? ink : st.pointerCol;
            const Ink ptrA  = st.pointerAccent.isTransparent() ? pri : st.pointerAccent;

            // 1. Optional interior polar grid rings & 45-degree guides
            if (st.showInnerGrid && showRings && guides)
            {
                for (float frac : { 0.33f, 0.66f })
                {
                    if (R * frac >= 8.0f)
                        stereoArc (origin, R * frac, -kHalfPi, kHalfPi, 0.85f, gridC, 32);
                }
                for (float deg : { -45.0f, 0.0f, 45.0f })
                {
                    const Pt ray = polarRay (deg * (kPi / 180.0f));
                    line (origin, origin + ray * R, (deg == 0.0f) ? 1.0f : 0.78f,
                          gridC.withMultipliedAlpha (deg == 0.0f ? 1.15f : 0.85f));
                }
            }

            // 2. Real dual-layer polar energy fan (respects 3-band or active palette!)
            const int layers = juce::jlimit (1, 3, anim.activeLayers);
            const float edgeW = juce::jlimit (0.95f, 3.0f, st.edgeWidth * juce::jlimit (0.75f, 1.55f, dotSize * 0.5f));
            for (int ly = 0; ly < layers; ++ly)
            {
                const auto& pkArr  = (layers > 1) ? anim.layerPeak[(size_t) ly] : anim.peakBins;
                const auto& rmsArr = (layers > 1) ? anim.layerRms[(size_t) ly]  : anim.rmsBins;
                const auto& colArr = (layers > 1) ? anim.layerCol[(size_t) ly]  : anim.binCols;

                Pt prevPk = origin, prevRms = origin;
                Ink prevCol;
                for (int i = 0; i < kMaxBins; ++i)
                {
                    const float u = (float) i / (float) (kMaxBins - 1);
                    const float stereoAng = (u * 2.0f - 1.0f) * kHalfPi;
                    const Pt ray = polarRay (stereoAng);
                    const float pkR  = clamp01 (pkArr[(size_t) i]);
                    const float rmsR = juce::jmin (pkR, clamp01 (rmsArr[(size_t) i]));
                    const Pt pPk  = origin + ray * (R * pkR);
                    const Pt pRms = origin + ray * (R * rmsR);

                    Ink curCol = ! st.edgeOverride.isTransparent()
                                     ? st.edgeOverride
                                     : (! colArr[(size_t) i].isTransparent() ? pigment (colArr[(size_t) i], 2.8f) : pri);

                    if (i > 0 && (pkR > 0.004f || ! prevCol.isTransparent()))
                    {
                        const Ink c0 = prevCol.isTransparent() ? curCol : prevCol;
                        const Ink c1 = curCol;
                        const float lMul = (layers > 1) ? 0.72f : 1.0f;

                        // Peak fan wedge
                        lab::appendClippedTri (v,
                            lab::makeColorVert (origin.x, origin.y, c1.withAlpha (0.02f)),
                            lab::makeColorVert (prevPk.x, prevPk.y, c0.withAlpha (st.fanPeakAlpha * lMul)),
                            lab::makeColorVert (pPk.x,    pPk.y,    c1.withAlpha (st.fanPeakAlpha * lMul)),
                            canvas);
                        // Sustained RMS body wedge
                        lab::appendClippedTri (v,
                            lab::makeColorVert (origin.x,  origin.y,  c1.withAlpha (0.05f)),
                            lab::makeColorVert (prevRms.x, prevRms.y, c0.withAlpha (st.fanRmsAlpha * lMul)),
                            lab::makeColorVert (pRms.x,    pRms.y,    c1.withAlpha (st.fanRmsAlpha * lMul)),
                            canvas);

                        if (st.pixelSnap)
                        {
                            const Pt elbow { pPk.x, prevPk.y };
                            line (prevPk, elbow, edgeW, c1.withAlpha (0.94f));
                            line (elbow,  pPk,   edgeW, c1.withAlpha (0.94f));
                        }
                        else
                        {
                            if (! green)
                                line (prevPk, pPk, edgeW * 2.1f, c1.withAlpha (0.18f));
                            line (prevPk,  pPk,  edgeW, c1.withAlpha (0.95f));
                            line (prevRms, pRms, juce::jmax (0.85f, edgeW * 0.56f),
                                  c0.interpolatedWith (hiWhite, 0.32f).withAlpha (0.72f));
                        }
                    }
                    prevPk  = pPk;
                    prevRms = pRms;
                    prevCol = curCol;
                }
            }

            // Optional peak-hold outer contour
            if (st.drawHoldRim)
            {
                Pt prevH = origin;
                bool hasH = false;
                const Ink hCol = ptrA.interpolatedWith (hiWhite, 0.25f).withAlpha (0.68f);
                for (int i = 0; i < kMaxBins; ++i)
                {
                    const float hr = clamp01 (anim.holdBins[(size_t) i]);
                    const float u = (float) i / (float) (kMaxBins - 1);
                    const Pt p = origin + polarRay ((u * 2.0f - 1.0f) * kHalfPi) * (R * hr);
                    if (hasH && hr > 0.015f)
                        line (prevH, p, 1.1f, hCol);
                    prevH = p;
                    hasH = (hr > 0.015f);
                }
            }

            // 3. Real live stereo scatter point cloud mapped inside (origin, R)
            if (! pts.empty())
            {
                const int maxDrawPts = 180;
                const int stride = juce::jmax (1, (int) pts.size() / maxDrawPts);
                const float ds = juce::jlimit (1.4f, 4.8f, dotSize * juce::jlimit (0.75f, 1.25f, R / 90.0f));
                const float hs = ds * 0.5f;

                for (size_t i = 0; i < pts.size(); i += (size_t) stride)
                {
                    const auto& p = pts[i];
                    const float r01 = clamp01 (p.radius01);
                    if (r01 < 0.01f) continue;
                    const float ang = juce::jlimit (-1.0f, 1.0f, p.angle01) * kHalfPi;
                    const Pt ray = polarRay (ang);
                    const Pt pos = origin + ray * (R * r01);
                    const Ink dc = ! st.edgeOverride.isTransparent()
                                       ? st.edgeOverride.interpolatedWith (p.col, 0.35f).withAlpha (0.90f)
                                       : pigment (p.col, 2.8f).withAlpha (0.90f);
                    const Ink gleam = dc.interpolatedWith (hiWhite, 0.68f);

                    switch (st.dotKind)
                    {
                        case SoundfieldStyle::DotKind::square:
                        {
                            const float qs = juce::jmax (1.5f, std::round (ds));
                            quad ({ std::floor (pos.x - qs * 0.5f), std::floor (pos.y - qs * 0.5f), qs, qs }, dc);
                            break;
                        }
                        case SoundfieldStyle::DotKind::circle:
                        {
                            disc (pos, hs, dc, 8);
                            break;
                        }
                        case SoundfieldStyle::DotKind::glowBead:
                        {
                            if (! green)
                                disc (pos, hs * 1.9f, dc.withMultipliedAlpha (0.24f), 8);
                            disc (pos, hs * 1.1f, dc, 8);
                            disc (pos - Pt (hs * 0.25f, hs * 0.30f), hs * 0.42f, gleam, 6);
                            break;
                        }
                        case SoundfieldStyle::DotKind::hollowRing:
                        {
                            disc (pos, hs * 1.25f, dc.withMultipliedAlpha (0.28f), 8);
                            ring (pos, hs * 1.15f, juce::jmax (0.85f, hs * 0.48f), dc, 10);
                            disc (pos - Pt (hs * 0.3f, hs * 0.3f), hs * 0.32f, hiWhite.withAlpha (0.82f), 6);
                            break;
                        }
                        case SoundfieldStyle::DotKind::diamond:
                        {
                            if (! green)
                                diamond (pos, hs * 1.8f, dc.withMultipliedAlpha (0.22f));
                            diamond (pos, hs * 1.15f, dc);
                            diamond (pos, hs * 0.45f, gleam);
                            break;
                        }
                        case SoundfieldStyle::DotKind::starDot:
                        {
                            if ((i / (size_t) stride) % 6 == 0)
                                star4 (pos, hs * 2.1f, gleam);
                            else
                            {
                                disc (pos, hs * 1.05f, dc, 8);
                                disc (pos - Pt (hs * 0.2f, hs * 0.25f), hs * 0.38f, hiWhite.withAlpha (0.85f), 6);
                            }
                            break;
                        }
                        case SoundfieldStyle::DotKind::streak:
                        {
                            const Pt tail = pos - ray * (ds * 1.8f);
                            line (tail, pos, juce::jmax (1.1f, hs * 0.9f), dc.withMultipliedAlpha (0.45f));
                            disc (pos, hs * 0.95f, gleam, 8);
                            break;
                        }
                    }
                }
            }

            // 4. Theme-authentic Stereo Balance Indicator
            if (guides && R > 18.0f)
            {
                const float balAng = juce::jlimit (-1.0f, 1.0f, anim.balance) * kHalfPi;
                const Pt ray  = polarRay (balAng);
                const Pt perp { std::cos (balAng), std::sin (balAng) };
                const float sz = juce::jlimit (3.0f, 8.5f, R * 0.068f);

                switch (st.pointerKind)
                {
                    case SoundfieldStyle::PointerKind::pixelCross:
                    {
                        const Pt tip = origin + ray * (R * 0.88f);
                        line (origin, tip, 1.4f, ptrC.withAlpha (0.55f));
                        const float px = juce::jmax (2.0f, std::round (sz * 0.85f));
                        quad ({ std::floor (tip.x - px), std::floor (tip.y - 1.5f), px * 2.0f, 3.0f }, ptrA);
                        quad ({ std::floor (tip.x - 1.5f), std::floor (tip.y - px), 3.0f, px * 2.0f }, ptrA);
                        quad ({ std::floor (tip.x - 1.5f), std::floor (tip.y - 1.5f), 3.0f, 3.0f }, hiWhite);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::teardrop:
                    {
                        const Pt tip = origin + ray * (R * 0.90f);
                        line (origin, tip, 1.1f, ptrA.withAlpha (0.40f));
                        disc (tip, sz * 0.85f, ptrA.withAlpha (0.28f), 14);
                        disc (tip, sz * 0.58f, ptrA, 12);
                        disc (tip - Pt (sz * 0.16f, sz * 0.20f), sz * 0.22f, hiWhite.withAlpha (0.90f), 8);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::tonearm:
                    {
                        const Pt tip = origin + ray * (R * 0.94f);
                        line (origin + perp * 1.4f, tip, 1.4f, darkRim.withAlpha (0.55f));
                        line (origin, tip, 2.0f, ptrC);
                        line (origin, tip, 0.8f, hiWhite.withAlpha (0.78f));
                        // Counterweight & cartridge head
                        poly4 (tip - ray * sz - perp * (sz * 0.45f), tip - ray * sz + perp * (sz * 0.45f),
                               tip + perp * (sz * 0.25f), tip - perp * (sz * 0.25f), ptrA);
                        disc (origin, sz * 0.9f, ptrC, 16);
                        disc (origin, sz * 0.42f, bg, 12);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::mercuryBead:
                    {
                        const Pt tip = origin + ray * (R * (0.45f + 0.46f * anim.level));
                        line (origin, tip, 1.4f, ptrC.withAlpha (0.42f));
                        disc (tip, sz * 0.95f, darkRim.withAlpha (0.65f), 16);
                        disc (tip, sz * 0.78f, ptrC, 16);
                        disc (tip - Pt (sz * 0.24f, sz * 0.28f), sz * 0.34f, hiWhite.withAlpha (0.92f), 10);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::compass:
                    {
                        const Pt tip = origin + ray * (R * 0.95f);
                        line (origin, tip, 1.15f, ptrC.withAlpha (0.85f));
                        ring (tip, sz * 0.55f, 1.25f, ptrA, 14);
                        // Spread arc between balance +/- spread
                        const float sp = juce::jlimit (0.08f, 0.75f, anim.spread * 0.85f);
                        stereoArc (origin, R * 0.95f,
                                   juce::jmax (-kHalfPi, balAng - sp),
                                   juce::jmin ( kHalfPi, balAng + sp),
                                   1.3f, ptrA.withAlpha (0.75f), 18);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::prismDiamond:
                    {
                        const Pt tip = origin + ray * (R * 0.91f);
                        line (origin, tip, 1.0f, ptrA.withAlpha (0.42f));
                        diamond (tip, sz * 1.15f, ptrA.withAlpha (0.28f));
                        diamond (tip, sz * 0.78f, ptrC);
                        diamond (tip, sz * 0.40f, hiWhite.withAlpha (0.88f));
                        break;
                    }
                    case SoundfieldStyle::PointerKind::cyberLock:
                    {
                        const Pt tip = origin + ray * (R * (0.35f + 0.52f * clamp01 (anim.level * 1.15f)));
                        line (origin, origin + ray * (R * 0.96f), 1.0f, ptrA.withAlpha (0.36f));
                        const float b = sz * 1.35f;
                        // Corner target lock brackets
                        for (float sx : { -1.0f, 1.0f })
                            for (float sy : { -1.0f, 1.0f })
                            {
                                const Pt c = tip + Pt (sx * b, sy * b);
                                line (c, c - Pt (sx * b * 0.48f, 0.0f), 1.5f, ptrA);
                                line (c, c - Pt (0.0f, sy * b * 0.48f), 1.5f, ptrA);
                            }
                        diamond (tip, sz * 0.45f, hiWhite);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::crtSweep:
                    {
                        // Sweeping phosphor beam + balance marker
                        const float sweepA = std::sin (t * 1.35f) * (kHalfPi * 0.94f);
                        const float sweepDir = (std::cos (t * 1.35f) >= 0.0f) ? 1.0f : -1.0f;
                        const float trailSpan = 0.42f;
                        const float aStart = juce::jlimit (-kHalfPi, kHalfPi, sweepA - sweepDir * trailSpan);
                        const float aEnd   = sweepA;
                        const int segs = 12;
                        for (int s = 0; s < segs; ++s)
                        {
                            const float f0 = (float) s / (float) segs;
                            const float f1 = (float) (s + 1) / (float) segs;
                            const float ag0 = aStart + (aEnd - aStart) * f0;
                            const float ag1 = aStart + (aEnd - aStart) * f1;
                            const float alpha = 0.24f * f1 * f1;
                            lab::appendClippedTri (v,
                                lab::makeColorVert (origin.x, origin.y, ptrA.withAlpha (alpha * 0.35f)),
                                lab::makeColorVert ((origin + polarRay (ag0) * R).x, (origin + polarRay (ag0) * R).y, ptrA.withAlpha (alpha * 0.6f)),
                                lab::makeColorVert ((origin + polarRay (ag1) * R).x, (origin + polarRay (ag1) * R).y, ptrA.withAlpha (alpha)),
                                canvas);
                        }
                        line (origin, origin + polarRay (sweepA) * R, 1.8f, ptrA.interpolatedWith (hiWhite, 0.45f));
                        // Balance blip on perimeter
                        const Pt bp = origin + ray * (R * 0.94f);
                        disc (bp, sz * 0.45f, ptrC, 10);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::laserBeam:
                    {
                        const Pt tip = origin + ray * (R * 0.94f);
                        if (! green)
                            line (origin, tip, 4.2f, ptrA.withAlpha (0.20f));
                        line (origin, tip, 1.5f, ptrA);
                        disc (tip, sz * 0.52f, hiWhite.withAlpha (0.90f), 10);
                        ring (tip, sz * 0.90f, 1.0f, ptrA.withAlpha (0.75f), 12);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::sonarPing:
                    {
                        const Pt tip = origin + ray * (R * 0.90f);
                        line (origin, tip, 1.0f, ptrA.withAlpha (0.45f));
                        const float pingP = wrap01 (t * 0.55f);
                        ring (tip, sz * (0.45f + 1.45f * pingP), 1.2f, ptrA.withAlpha ((1.0f - pingP) * 0.85f), 14);
                        disc (tip, sz * 0.42f, hiWhite, 10);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::ribbonCharm:
                    {
                        const Pt tip = origin + ray * (R * 0.94f);
                        line (origin + ray * (R * 0.22f), tip, 1.0f, ptrA.withAlpha (0.32f));
                        heart (tip, sz * 0.92f, hiWhite);
                        heart (tip, sz * 0.66f, ptrA);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::raveLaser:
                    {
                        const Pt tip = origin + ray * (R * (0.42f + 0.46f * anim.level));
                        diamond (tip, sz * 0.90f, ptrA);
                        diamond (tip, sz * 0.42f, hiWhite);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::lcdArrow:
                    {
                        const Pt tip = origin + ray * (R * 0.82f);
                        const Pt wL  = origin + ray * (R * 0.98f) + perp * (sz * 0.95f);
                        const Pt wR  = origin + ray * (R * 0.98f) - perp * (sz * 0.95f);
                        tri (tip, wL, wR, ptrC);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::candyOrb:
                    {
                        const Pt tip = origin + ray * (R * 0.90f);
                        line (origin, tip, 1.3f, ptrA.withAlpha (0.36f));
                        disc (tip, sz * 0.92f, ptrA, 14);
                        disc (tip, sz * 0.72f, ptrC, 14);
                        disc (tip - Pt (sz * 0.25f, sz * 0.28f), sz * 0.28f, hiWhite.withAlpha (0.92f), 8);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::afBox:
                    {
                        const Pt tip = origin + ray * (R * (0.36f + 0.48f * anim.level));
                        const float b = sz * (1.25f + 0.95f * anim.spread);
                        for (float sx : { -1.0f, 1.0f })
                            for (float sy : { -1.0f, 1.0f })
                            {
                                const Pt c = tip + Pt (sx * b, sy * b);
                                line (c, c - Pt (sx * b * 0.45f, 0.0f), 1.4f, ptrA);
                                line (c, c - Pt (0.0f, sy * b * 0.45f), 1.4f, ptrA);
                            }
                        line (tip - Pt (3.5f, 0.0f), tip + Pt (3.5f, 0.0f), 1.0f, ptrC);
                        line (tip - Pt (0.0f, 3.5f), tip + Pt (0.0f, 3.5f), 1.0f, ptrC);
                        break;
                    }
                    case SoundfieldStyle::PointerKind::tachNeedle:
                    {
                        const Pt tip = origin + ray * (R * 0.95f);
                        const Pt bL  = origin + perp * (2.6f * sc);
                        const Pt bR  = origin - perp * (2.6f * sc);
                        const Pt tL  = tip + perp * 0.6f;
                        const Pt tR  = tip - perp * 0.6f;
                        if (! green)
                            line (origin, tip, 4.4f, ptrA.withAlpha (0.28f));
                        poly4 (bL, bR, tR, tL, ptrA);
                        line (origin, tip, 1.0f, hiWhite.withAlpha (0.78f));
                        disc (origin, sz * 0.95f, darkRim, 16);
                        disc (origin, sz * 0.62f, ptrC, 14);
                        disc (origin, sz * 0.28f, ptrA, 10);
                        break;
                    }
                    default: // needle
                    {
                        const Pt tip = origin + ray * (R * 0.93f);
                        line (origin, tip, 1.8f, ptrC);
                        disc (tip, sz * 0.42f, ptrA, 10);
                        disc (origin, sz * 0.55f, ptrC, 12);
                        break;
                    }
                }
            }
        }

        // ====================================================================
        // 18 BESPOKE CREATIVE PACKAGED THEMES (0 .. 17)
        // ====================================================================

        // 0: Pixel Classic -- Retro Arcade Radar Cabinet Bezel + Corner Radar Blips
        void drawPixelClassic() const
        {
            const float pad = std::floor (juce::jmax (4.0f, 7.0f * sc));
            const Box cab = canvas.reduced (pad);
            const float hdrH = compact ? 0.0f : std::floor (14.0f * sc);
            const float ftrH = compact ? 0.0f : std::floor (13.0f * sc);

            if (! bare)
            {
                // Chunky pixel-bevel arcade housing
                quad (cab, face);
                border (cab, 2.0f, darkRim);
                quad ({ cab.getX() + 2.0f, cab.getY() + 2.0f, cab.getWidth() - 4.0f, 2.0f }, hl);
                quad ({ cab.getX() + 2.0f, cab.getY() + 2.0f, 2.0f, cab.getHeight() - 4.0f }, hl);
                quad ({ cab.getX() + 2.0f, cab.getBottom() - 4.0f, cab.getWidth() - 4.0f, 2.0f }, shdw);
                quad ({ cab.getRight() - 4.0f, cab.getY() + 2.0f, 2.0f, cab.getHeight() - 4.0f }, shdw);

                // Arcade marquee header bar
                if (hdrH > 0.0f)
                {
                    const Box hdr (cab.getX() + 5.0f, cab.getY() + 5.0f, cab.getWidth() - 10.0f, hdrH);
                    quad (hdr, dark ? bg.darker (0.25f) : darkRim.withAlpha (0.88f));
                    border (hdr, 1.0f, pri.withAlpha (0.65f));
                    if (guides)
                        text5x7 ("ARCADE RADAR", hdr.getCentreX(), hdr.getY() + hdrH * 0.22f,
                                 juce::jmin (4.6f, hdrH * 0.42f), hdrH * 0.56f, 1.4f, pri, 1);

                    // Blinking corner radar indicator LEDs
                    const bool blinkL = (std::sin (t * 4.5f) > 0.0f) || (anim.levelL > 0.35f);
                    const bool blinkR = (std::cos (t * 4.5f) > 0.0f) || (anim.levelR > 0.35f);
                    const float ls = juce::jmax (3.0f, std::floor (hdrH * 0.46f));
                    quad ({ hdr.getX() + 4.0f, hdr.getCentreY() - ls * 0.5f, ls, ls },
                          blinkL ? okCol : shdw);
                    quad ({ hdr.getRight() - 4.0f - ls, hdr.getCentreY() - ls * 0.5f, ls, ls },
                          blinkR ? sec : shdw);
                }
            }

            // Inner pixel radar CRT pit
            const Box screen (cab.getX() + 6.0f, cab.getY() + 6.0f + hdrH + (hdrH > 0 ? 3.0f : 0.0f),
                              cab.getWidth() - 12.0f,
                              juce::jmax (24.0f, cab.getHeight() - 12.0f - hdrH - ftrH - (hdrH > 0 ? 6.0f : 0.0f)));
            if (! bare)
            {
                quad (screen, dark ? bg.darker (0.18f) : bg);
                border (screen, 2.0f, darkRim);
                // 4 pixel cabinet bolts
                for (float bx : { cab.getX() + 2.0f, cab.getRight() - 5.0f })
                    for (float by : { cab.getY() + 2.0f, cab.getBottom() - 5.0f })
                        quad ({ bx, by, 3.0f, 3.0f }, ink.withAlpha (0.55f));
            }

            Pt origin; float R;
            fitRadarInBox (screen.reduced (4.0f), origin, R);

            // Stepped pixel outer radar dome + pixel sweep wedge
            const float sweepAng = std::sin (t * 1.6f) * (kHalfPi * 0.88f);
            if (! green)
            {
                const Pt swA = origin + polarRay (juce::jlimit (-kHalfPi, kHalfPi, sweepAng - 0.22f)) * R;
                const Pt swB = origin + polarRay (sweepAng) * R;
                tri (origin, swA, swB, pri.withAlpha (0.14f + 0.10f * anim.level));
                line (origin, swB, 1.5f, pri.withAlpha (0.65f));
            }
            // Stepped pixel arc perimeter
            constexpr int pSteps = 28;
            for (int i = 0; i < pSteps; ++i)
            {
                const float a0 = -kHalfPi + kPi * (float) i / (float) pSteps;
                const float a1 = -kHalfPi + kPi * (float) (i + 1) / (float) pSteps;
                const Pt p0 = origin + polarRay (a0) * R;
                const Pt p1 = origin + polarRay (a1) * R;
                const Pt elbow { std::floor (p1.x), std::floor (p0.y) };
                line ({ std::floor (p0.x), std::floor (p0.y) }, elbow, 1.8f, pri.withAlpha (0.78f));
                line (elbow, { std::floor (p1.x), std::floor (p1.y) }, 1.8f, pri.withAlpha (0.78f));
            }
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 1.8f, pri.withAlpha (0.65f));

            // Animated corner radar blips inside screen corners
            if (! compact)
            {
                for (int bi = 0; bi < 4; ++bi)
                {
                    const float pulse = 0.35f + 0.65f * clamp01 (std::sin (t * 3.4f + (float) bi * 1.57f));
                    const float bx = (bi & 1) ? (screen.getRight() - 10.0f) : (screen.getX() + 6.0f);
                    const float by = (bi < 2) ? (screen.getY() + 6.0f) : (screen.getY() + 14.0f);
                    quad ({ std::floor (bx), std::floor (by), 4.0f, 4.0f },
                          ((bi & 1) ? sec : pri).withAlpha (0.25f + 0.70f * pulse * (0.4f + 0.6f * anim.level)));
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::square;
            sf.pointerKind   = SoundfieldStyle::PointerKind::pixelCross;
            sf.pixelSnap     = true;
            sf.fanPeakAlpha  = 0.20f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.8f;
            sf.gridTint      = pri.withAlpha (0.24f);
            sf.pointerCol    = ink;
            sf.pointerAccent = sec;
            drawLiveSoundfield (origin, R, sf);
            drawLcrMarks (origin, R, ink.withAlpha (0.78f), 0.95f);

            // Bottom arcade twin L/R segmented pixel meters
            if (! bare && ftrH > 0.0f)
            {
                const float fy = cab.getBottom() - 4.0f - ftrH;
                const float halfW = (cab.getWidth() - 22.0f) * 0.5f;
                const int segs = juce::jlimit (4, 10, (int) (halfW / 7.0f));
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float bx = (ch == 0) ? (cab.getX() + 7.0f) : (cab.getCentreX() + 4.0f);
                    const float lvl = (ch == 0) ? anim.levelL : anim.levelR;
                    const float sw = halfW / (float) segs;
                    for (int s = 0; s < segs; ++s)
                    {
                        const float thr = ((float) s + 0.5f) / (float) segs;
                        const bool lit = (lvl >= thr);
                        const Ink c = (s >= segs - 2) ? hotCol : (ch == 0 ? pri : sec);
                        quad ({ std::floor (bx + (float) s * sw), std::floor (fy + 2.0f),
                                juce::jmax (2.0f, std::floor (sw - 2.0f)), juce::jmax (3.0f, ftrH - 4.0f) },
                              lit ? c : c.withAlpha (0.16f));
                    }
                }
            }
        }

        // 1: Classic Desktop (Win95) -- Sunken 3D Studio Scope Console + Animated L/R LEDs
        void drawClassicDesktop() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box chassis = canvas.reduced (pad);
            const float topH = compact ? 0.0f : juce::jmax (11.0f, 13.0f * sc);
            const float botH = compact ? 0.0f : juce::jmax (13.0f, 15.0f * sc);

            auto bevelRaised = [&] (Box r)
            {
                quad (r, face);
                quad ({ r.getX(), r.getY(), r.getWidth(), 1.0f }, hl);
                quad ({ r.getX(), r.getY(), 1.0f, r.getHeight() }, hl);
                quad ({ r.getX(), r.getBottom() - 1.0f, r.getWidth(), 1.0f }, darkRim);
                quad ({ r.getRight() - 1.0f, r.getY(), 1.0f, r.getHeight() }, darkRim);
                quad ({ r.getX() + 1.0f, r.getBottom() - 2.0f, r.getWidth() - 2.0f, 1.0f }, shdw);
                quad ({ r.getRight() - 2.0f, r.getY() + 1.0f, 1.0f, r.getHeight() - 2.0f }, shdw);
            };
            auto bevelSunken = [&] (Box r, Ink fill)
            {
                quad (r, fill);
                quad ({ r.getX(), r.getY(), r.getWidth(), 1.0f }, shdw);
                quad ({ r.getX(), r.getY(), 1.0f, r.getHeight() }, shdw);
                quad ({ r.getX() + 1.0f, r.getY() + 1.0f, r.getWidth() - 2.0f, 1.0f }, darkRim);
                quad ({ r.getX() + 1.0f, r.getY() + 1.0f, 1.0f, r.getHeight() - 2.0f }, darkRim);
                quad ({ r.getX(), r.getBottom() - 1.0f, r.getWidth(), 1.0f }, hl);
                quad ({ r.getRight() - 1.0f, r.getY(), 1.0f, r.getHeight() }, hl);
            };

            if (! bare)
            {
                bevelRaised (chassis);
                if (topH > 0.0f)
                {
                    // Classic Win95 mini toolbar strip with signal lock LEDs
                    const Box bar (chassis.getX() + 4.0f, chassis.getY() + 4.0f, chassis.getWidth() - 8.0f, topH);
                    gradH (bar, PinkXP::sel, PinkXP::sel.interpolatedWith (pri, 0.45f));
                    if (guides)
                        text5x7 ("SCOPE.EXE", bar.getX() + 5.0f, bar.getY() + topH * 0.22f,
                                 juce::jmin (4.2f, topH * 0.36f), topH * 0.56f, 1.2f, PinkXP::selInk, 0);
                    // Twin animated LED buttons on right
                    const float ledS = juce::jmax (4.0f, topH - 4.0f);
                    for (int li = 0; li < 3; ++li)
                    {
                        const float lx = bar.getRight() - 4.0f - (float) (3 - li) * (ledS + 2.0f);
                        const Box lb (lx, bar.getY() + 2.0f, ledS, ledS);
                        bevelRaised (lb);
                        const float val = (li == 0) ? anim.levelL : (li == 1 ? anim.levelR : anim.attack);
                        const Ink lc = (li == 2) ? hotCol : okCol;
                        quad (lb.reduced (1.5f), val > 0.22f ? lc : lc.withAlpha (0.24f));
                    }
                }
            }

            // Deep sunken 3D scope viewport
            const Box well (chassis.getX() + 5.0f, chassis.getY() + 5.0f + (topH > 0 ? topH + 3.0f : 0.0f),
                            chassis.getWidth() - 10.0f,
                            juce::jmax (24.0f, chassis.getHeight() - 10.0f - (topH > 0 ? topH + 3.0f : 0.0f) - (botH > 0 ? botH + 3.0f : 0.0f)));
            if (! bare)
                bevelSunken (well, bg);

            Pt origin; float R;
            fitRadarInBox (well.reduced (5.0f), origin, R);

            // Precision classic scope dial arc & baseline
            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.4f, ink.withAlpha (0.58f), 44);
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 1.2f, ink.withAlpha (0.52f));

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::square;
            sf.pointerKind   = SoundfieldStyle::PointerKind::needle;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.6f;
            sf.drawHoldRim   = true;
            sf.gridTint      = shdw.withAlpha (0.30f);
            sf.pointerCol    = ink;
            sf.pointerAccent = pri;
            drawLiveSoundfield (origin, R, sf);
            drawLcrMarks (origin, R, ink.withAlpha (0.75f), 0.90f);

            // Classic Win95 sunken 3-pane status bar (L LED bar | BAL indicator | R LED bar)
            if (! bare && botH > 0.0f)
            {
                const float sy = chassis.getBottom() - 4.0f - botH;
                const float totalW = chassis.getWidth() - 10.0f;
                const float paneW = (totalW - 6.0f) / 3.0f;
                for (int p = 0; p < 3; ++p)
                {
                    const Box pane (chassis.getX() + 5.0f + (float) p * (paneW + 3.0f), sy, paneW, botH);
                    bevelSunken (pane, bg.interpolatedWith (face, 0.45f));
                    const Box inner = pane.reduced (2.5f);
                    if (p == 0 || p == 2)
                    {
                        const float lv = (p == 0) ? anim.levelL : anim.levelR;
                        const int nSeg = juce::jlimit (4, 8, (int) (inner.getWidth() / 5.0f));
                        const float sw = inner.getWidth() / (float) nSeg;
                        for (int s = 0; s < nSeg; ++s)
                        {
                            const bool lit = lv >= ((float) s + 0.4f) / (float) nSeg;
                            const Ink c = (s == nSeg - 1) ? hotCol : (s >= nSeg - 2 ? warnCol : okCol);
                            quad ({ inner.getX() + (float) s * sw, inner.getY() + 1.0f,
                                    juce::jmax (1.5f, sw - 1.5f), inner.getHeight() - 2.0f },
                                  lit ? c : shdw.withAlpha (0.20f));
                        }
                    }
                    else
                    {
                        // Center stereo balance slider pip
                        const float midX = inner.getCentreX();
                        line ({ inner.getX() + 2.0f, inner.getCentreY() }, { inner.getRight() - 2.0f, inner.getCentreY() }, 1.2f, shdw.withAlpha (0.5f));
                        const float px = midX + anim.balance * (inner.getWidth() * 0.42f);
                        quad ({ px - 2.5f, inner.getY() + 1.0f, 5.0f, inner.getHeight() - 2.0f }, pri);
                    }
                }
            }
        }

        // 2: Luna Desktop -- Glossy Aqua Dome Lens & Floating Bubble Orbits
        void drawLunaDesktop() const
        {
            const float pad = juce::jmax (5.0f, 8.0f * sc);
            const Box frame = canvas.reduced (pad);
            Pt origin; float R;
            fitRadarInBox (frame.reduced (6.0f, compact ? 4.0f : 10.0f), origin, R);

            const Ink aquaA = pri.interpolatedWith (juce::Colour (0xff48b8ff), dark ? 0.35f : 0.42f);
            const Ink aquaB = sec.interpolatedWith (hiWhite, 0.25f);

            if (! bare)
            {
                // Soft pillow aqua bezel + sky dome chamber
                pillBox (frame, 14.0f * sc, face.interpolatedWith (aquaA, 0.16f));
                gradV (frame.reduced (3.0f),
                       aquaA.withAlpha (dark ? 0.22f : 0.20f),
                       bg.interpolatedWith (aquaA, 0.06f));
                // Translucent semicircular dome glass fill
                stereoRingBand (origin, 0.0f, R + 5.0f * sc, -kHalfPi, kHalfPi,
                                bg.withAlpha (0.72f), aquaA.withAlpha (dark ? 0.26f : 0.22f), 44);
                // Wide glossy top crescent specular reflection across upper dome
                const float glarePulse = 0.18f + 0.10f * anim.attack;
                stereoRingBand (origin, R * 0.72f, R * 0.96f, -1.05f, 1.05f,
                                hiWhite.withAlpha (0.02f), hiWhite.withAlpha (glarePulse + (dark ? 0.06f : 0.22f)), 28);
            }

            // Glossy curved aqua dome rim (thick outer halo + sharp rim + inner highlight)
            stereoArc (origin, R + 2.5f * sc, -kHalfPi, kHalfPi, 4.2f * sc, aquaA.withAlpha (0.30f), 44);
            stereoArc (origin, R + 1.0f,      -kHalfPi, kHalfPi, 2.0f,      aquaA.withAlpha (0.85f), 44);
            stereoArc (origin, R - 1.2f,      -kHalfPi, kHalfPi, 1.0f,      hiWhite.withAlpha (0.55f), 44);
            // Glossy base bar
            pillBox ({ origin.x - R - 4.0f, origin.y - 2.0f, (R + 4.0f) * 2.0f, 5.0f * sc },
                     2.5f * sc, aquaA.withAlpha (0.78f));

            // Floating glossy bubble orbits gliding gently around the outer dome track
            if (! compact)
            {
                for (int bi = 0; bi < 7; ++bi)
                {
                    const float phase = wrap01 ((float) bi * 0.143f + t * 0.09f);
                    const float ang = -kHalfPi + 0.14f + phase * (kPi - 0.28f);
                    const float orbitR = R + (7.5f + 5.0f * std::sin (t * 1.9f + (float) bi * 1.3f)) * sc;
                    const Pt bp = origin + polarRay (ang) * orbitR;
                    const float br = (2.8f + 2.4f * (float) (bi % 3) * 0.5f) * sc * (0.85f + 0.35f * anim.level);
                    const float fade = clamp01 (std::sin (phase * kPi) * 2.4f);
                    const Ink bc = (bi % 2 == 0) ? aquaA : aquaB;
                    disc (bp, br, bc.withAlpha (0.24f * fade), 12);
                    ring (bp, br, 1.05f, bc.withAlpha (0.82f * fade), 14);
                    disc (bp - Pt (br * 0.32f, br * 0.34f), br * 0.30f, hiWhite.withAlpha (0.90f * fade), 8);
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::glowBead;
            sf.pointerKind   = SoundfieldStyle::PointerKind::teardrop;
            sf.fanPeakAlpha  = 0.20f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.8f;
            sf.gridTint      = aquaA.withAlpha (0.26f);
            sf.pointerCol    = ink;
            sf.pointerAccent = aquaA;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Pill L / C / R aqua badges
            if (guides && showLabels && ! compact)
            {
                const float pw = 13.0f * sc, ph = 9.0f * sc;
                const Pt lPos (origin.x - R + pw * 0.5f, origin.y - ph - 3.0f);
                const Pt rPos (origin.x + R - pw * 0.5f, origin.y - ph - 3.0f);
                pillBox ({ lPos.x - pw * 0.5f, lPos.y, pw, ph }, ph * 0.45f, aquaA.withAlpha (0.26f));
                pillBox ({ rPos.x - pw * 0.5f, rPos.y, pw, ph }, ph * 0.45f, aquaA.withAlpha (0.26f));
                text5x7 ("L", lPos.x, lPos.y + ph * 0.20f, 3.8f * sc, ph * 0.58f, 1.0f, ink, 1);
                text5x7 ("R", rPos.x, rPos.y + ph * 0.20f, 3.8f * sc, ph * 0.58f, 1.0f, ink, 1);
            }
        }

        // 3: Mirror Silver -- Chrome Turntable Platter / Goniometer Housing + Rotating Specular Glare
        void drawMirrorSilver() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box plate = canvas.reduced (pad);
            const Ink chromeHi  = hl.interpolatedWith (hiWhite, 0.55f);
            const Ink chromeMid = face.interpolatedWith (ink, dark ? 0.20f : 0.14f);
            const Ink chromeLo  = darkRim.withAlpha (0.72f);

            if (! bare)
            {
                // Machined brushed-metal chassis plate
                chamferBox (plate, 8.0f * sc, chromeMid);
                gradV (plate.reduced (2.0f), chromeHi.withAlpha (dark ? 0.18f : 0.45f), chromeLo.withAlpha (0.20f));
                chamferBorder (plate, 8.0f * sc, 1.6f, chromeLo);
                chamferBorder (plate.reduced (1.8f), 6.5f * sc, 1.0f, chromeHi.withAlpha (0.62f));

                // 4 corner machined hex screws
                if (! compact)
                {
                    const float sr = 3.2f * sc;
                    for (float sx : { plate.getX() + 8.5f * sc, plate.getRight() - 8.5f * sc })
                        for (float sy : { plate.getY() + 8.5f * sc, plate.getBottom() - 8.5f * sc })
                        {
                            disc ({ sx, sy }, sr, chromeLo, 10);
                            disc ({ sx, sy }, sr * 0.72f, chromeHi.withAlpha (0.85f), 10);
                            line ({ sx - sr * 0.5f, sy - sr * 0.2f }, { sx + sr * 0.5f, sy + sr * 0.2f }, 1.0f, chromeLo);
                        }
                }
            }

            Pt origin; float R;
            fitRadarInBox (plate.reduced (10.0f * sc, 8.0f * sc), origin, R);

            if (! bare)
            {
                // Recessed chrome platter well + rotating diagonal metallic glare sweep
                stereoRingBand (origin, 0.0f, R + 5.0f * sc, -kHalfPi, kHalfPi,
                                bg.darker (dark ? 0.12f : 0.06f), bg, 44);
                const float glareA = std::sin (t * 0.85f) * 0.95f;
                stereoRingBand (origin, R * 0.12f, R + 4.0f * sc,
                                juce::jmax (-kHalfPi, glareA - 0.24f),
                                juce::jmin ( kHalfPi, glareA + 0.24f),
                                hiWhite.withAlpha (0.02f), hiWhite.withAlpha (dark ? 0.13f : 0.26f), 14);
            }

            // Machined chrome goniometer bezel ring
            stereoRingBand (origin, R, R + 5.5f * sc, -kHalfPi, kHalfPi, chromeLo, chromeHi.withAlpha (0.82f), 48);
            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.4f, chromeLo, 48);
            stereoArc (origin, R + 5.5f * sc, -kHalfPi, kHalfPi, 1.2f, chromeLo, 48);

            // Rotating turntable strobe dots along the chrome platter ring
            constexpr int strobeCount = 24;
            const float strobeShift = wrap01 (t * (0.22f + 0.35f * anim.level));
            for (int i = 0; i < strobeCount; ++i)
            {
                const float u = ((float) i + strobeShift) / (float) strobeCount;
                const float ang = -kHalfPi + u * kPi;
                const Pt sp = origin + polarRay (ang) * (R + 2.8f * sc);
                const bool big = (i % 3 == 0);
                disc (sp, (big ? 1.55f : 0.95f) * sc, big ? chromeHi : ink.withAlpha (0.55f), 8);
            }

            // Precision engraved degree ticks inside rim
            if (guides)
            {
                for (int deg = -75; deg <= 75; deg += 15)
                {
                    const bool maj = (deg % 45 == 0);
                    const Pt ray = polarRay ((float) deg * (kPi / 180.0f));
                    line (origin + ray * (R - (maj ? 5.5f : 2.8f) * sc), origin + ray * (R - 0.5f),
                          maj ? 1.3f : 0.85f, ink.withAlpha (maj ? 0.65f : 0.34f));
                }
            }
            line ({ origin.x - R - 5.0f * sc, origin.y }, { origin.x + R + 5.0f * sc, origin.y }, 1.6f, chromeLo);

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::glowBead;
            sf.pointerKind   = SoundfieldStyle::PointerKind::tonearm;
            sf.fanPeakAlpha  = 0.20f;
            sf.fanRmsAlpha   = 0.25f;
            sf.edgeWidth     = 1.6f;
            sf.drawHoldRim   = true;
            sf.gridTint      = ink.withAlpha (0.24f);
            sf.pointerCol    = chromeHi.interpolatedWith (ink, dark ? 0.25f : 0.55f);
            sf.pointerAccent = pri;
            drawLiveSoundfield (origin, R - 2.0f, sf);
            drawLcrMarks (origin, R - 3.0f, ink.withAlpha (0.72f), 0.88f);
        }

        // 4: Liquid Mercury -- Undulating Mercury Pool Bezel & Floating Droplet Satellites
        void drawLiquidMercury() const
        {
            Pt origin; float R;
            fitRadarInBox (canvas.reduced (12.0f * sc, 10.0f * sc), origin, R);

            const Ink mercLight = hl.interpolatedWith (hiWhite, 0.70f);
            const Ink mercBody  = pri.interpolatedWith (ink, dark ? 0.25f : 0.38f);
            const Ink mercDeep  = darkRim.interpolatedWith (pri, 0.22f);

            // Undulating organic liquid mercury pool rim (multi-harmonic waves driven by audio!)
            constexpr int wSegs = 56;
            const float waveAmp = (2.6f + 4.4f * anim.energyLow + 2.8f * anim.attack) * sc;
            auto poolRadius = [&] (float u) noexcept -> float
            {
                const float env = std::sin (u * kPi); // taper smoothly to 0 at left/right base anchors
                const float w1 = std::sin (u * 5.0f * kPi + t * 2.1f);
                const float w2 = 0.55f * std::cos (u * 9.0f * kPi - t * 3.0f);
                return R + 3.0f * sc + env * waveAmp * (w1 + w2) * 0.55f;
            };

            if (! bare)
            {
                // Dark reflective liquid basin fill + liquid silver meniscus rim
                Pt prevO = origin + polarRay (-kHalfPi) * poolRadius (0.0f);
                for (int i = 1; i <= wSegs; ++i)
                {
                    const float u = (float) i / (float) wSegs;
                    const float a = -kHalfPi + u * kPi;
                    const Pt curO = origin + polarRay (a) * poolRadius (u);
                    lab::appendClippedTri (v,
                        lab::makeColorVert (origin.x, origin.y, bg.darker (dark ? 0.10f : 0.04f)),
                        lab::makeColorVert (prevO.x, prevO.y, mercBody.withAlpha (0.20f)),
                        lab::makeColorVert (curO.x,  curO.y,  mercBody.withAlpha (0.20f)),
                        canvas);
                    prevO = curO;
                }
            }

            // Thick liquid chrome pool bezel (deep outline -> silver chrome -> bright liquid specular)
            Pt prev = origin + polarRay (-kHalfPi) * poolRadius (0.0f);
            for (int i = 1; i <= wSegs; ++i)
            {
                const float u = (float) i / (float) wSegs;
                const float a = -kHalfPi + u * kPi;
                const Pt cur = origin + polarRay (a) * poolRadius (u);
                line (prev, cur, 5.2f * sc, mercDeep.withAlpha (0.72f));
                line (prev, cur, 3.0f * sc, mercBody.withAlpha (0.90f));
                line (prev - Pt (0.0f, 1.0f), cur - Pt (0.0f, 1.0f), 1.3f * sc, mercLight.withAlpha (0.85f));
                prev = cur;
            }
            // Liquid pool flat mirror surface line
            line ({ origin.x - R - 4.0f * sc, origin.y }, { origin.x + R + 4.0f * sc, origin.y }, 3.2f * sc, mercDeep.withAlpha (0.75f));
            line ({ origin.x - R - 3.0f * sc, origin.y - 0.8f }, { origin.x + R + 3.0f * sc, origin.y - 0.8f }, 1.2f * sc, mercLight.withAlpha (0.85f));

            // 6 Floating liquid mercury satellite droplets wobbling around the corners
            if (! compact)
            {
                for (int di = 0; di < 6; ++di)
                {
                    const float side = (di < 3) ? -1.0f : 1.0f;
                    const int idx = di % 3;
                    const float baseAng = side * (0.68f + (float) idx * 0.34f);
                    const float ang = baseAng + 0.08f * std::sin (t * 1.4f + (float) di * 1.7f);
                    const float dist = R + (12.0f + (float) idx * 5.0f + 4.5f * std::cos (t * 2.0f + (float) di)) * sc;
                    const Pt dp = origin + polarRay (ang) * dist;
                    const float dr = (3.0f + (float) (2 - idx) * 1.4f) * sc * (0.85f + 0.40f * anim.energyMid + 0.30f * anim.attack);
                    disc (dp + Pt (0.8f, 1.0f), dr * 1.12f, mercDeep.withAlpha (0.55f), 14);
                    disc (dp, dr, mercBody, 14);
                    disc (dp - Pt (dr * 0.28f, dr * 0.32f), dr * 0.38f, mercLight.withAlpha (0.94f), 10);
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::glowBead;
            sf.pointerKind   = SoundfieldStyle::PointerKind::mercuryBead;
            sf.fanPeakAlpha  = 0.24f;
            sf.fanRmsAlpha   = 0.32f;
            sf.edgeWidth     = 2.1f;
            sf.gridTint      = mercBody.withAlpha (0.26f);
            sf.pointerCol    = mercBody;
            sf.pointerAccent = sec;
            drawLiveSoundfield (origin, R - 3.0f, sf);
        }

        // 5: Paper White -- Architectural Drafting Compass / Protractor Blueprint
        void drawPaperWhite() const
        {
            const float pad = juce::jmax (5.0f, 8.0f * sc);
            const Box sheet = canvas.reduced (pad);
            const Ink draftInk = ink.withAlpha (0.72f);
            const Ink draftFaint = ink.withAlpha (0.16f);

            if (! bare)
            {
                // Crisp architectural drafting sheet border + hairline double margin
                border (sheet, 1.0f, draftInk.withAlpha (0.55f));
                border (sheet.reduced (3.0f), 0.7f, draftFaint);

                // Subtle blueprint drafting grid
                if (guides && ! compact)
                {
                    const float step = juce::jmax (14.0f, 18.0f * sc);
                    for (float gx = sheet.getX() + step; gx < sheet.getRight() - 4.0f; gx += step)
                        line ({ gx, sheet.getY() + 3.0f }, { gx, sheet.getBottom() - 3.0f }, 0.6f, draftFaint.withAlpha (0.10f));
                    for (float gy = sheet.getY() + step; gy < sheet.getBottom() - 4.0f; gy += step)
                        line ({ sheet.getX() + 3.0f, gy }, { sheet.getRight() - 3.0f, gy }, 0.6f, draftFaint.withAlpha (0.10f));
                }

                // 4 Corner registration crop marks (+)
                const float cm = 6.0f * sc;
                for (float cx : { sheet.getX(), sheet.getRight() })
                    for (float cy : { sheet.getY(), sheet.getBottom() })
                    {
                        line ({ cx - cm * 0.5f, cy }, { cx + cm * 0.5f, cy }, 0.9f, draftInk);
                        line ({ cx, cy - cm * 0.5f }, { cx, cy + cm * 0.5f }, 0.9f, draftInk);
                    }

                // Top-right architectural title block & sliding vernier bar
                if (guides && ! compact)
                {
                    const Box tb (sheet.getRight() - 62.0f * sc, sheet.getY() + 6.0f, 56.0f * sc, 16.0f * sc);
                    border (tb, 0.8f, draftInk.withAlpha (0.55f));
                    text5x7 ("FLD 180", tb.getX() + 4.0f, tb.getY() + 3.0f * sc, 3.4f * sc, 5.0f * sc, 1.0f, draftInk, 0);
                    // Vernier stereo balance bar inside title block
                    const float vy = tb.getBottom() - 4.5f * sc;
                    line ({ tb.getX() + 4.0f, vy }, { tb.getRight() - 4.0f, vy }, 0.8f, draftInk.withAlpha (0.45f));
                    const float vx = tb.getCentreX() + anim.balance * (tb.getWidth() * 0.40f);
                    line ({ vx, vy - 2.5f * sc }, { vx, vy + 2.5f * sc }, 1.5f, pri);
                }
            }

            Pt origin; float R;
            fitRadarInBox (sheet.reduced (10.0f * sc, 8.0f * sc), origin, R);

            // Precision protractor dual concentric hairline arcs + 5-degree engraved ticks
            stereoArc (origin, R,           -kHalfPi, kHalfPi, 1.15f, draftInk, 56);
            stereoArc (origin, R + 4.5f * sc, -kHalfPi, kHalfPi, 0.75f, draftInk.withAlpha (0.40f), 56);
            line ({ origin.x - R - 6.0f * sc, origin.y }, { origin.x + R + 6.0f * sc, origin.y }, 1.0f, draftInk);

            if (guides)
            {
                for (int deg = -85; deg <= 85; deg += 5)
                {
                    const bool major30 = (deg % 30 == 0);
                    const bool med15   = (deg % 15 == 0);
                    const float len = major30 ? (6.5f * sc) : (med15 ? (4.0f * sc) : (2.0f * sc));
                    const Pt ray = polarRay ((float) deg * (kPi / 180.0f));
                    line (origin + ray * (R - len), origin + ray * R,
                          major30 ? 1.1f : 0.7f, draftInk.withAlpha (major30 ? 0.78f : (med15 ? 0.48f : 0.24f)));
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::circle;
            sf.pointerKind   = SoundfieldStyle::PointerKind::compass;
            sf.fanPeakAlpha  = 0.14f;
            sf.fanRmsAlpha   = 0.22f;
            sf.edgeWidth     = 1.25f;
            sf.drawHoldRim   = true;
            sf.gridTint      = draftInk.withAlpha (0.20f);
            sf.pointerCol    = ink;
            sf.pointerAccent = pri;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Drafting compass open pivot hinge at origin
            ring (origin, 3.6f * sc, 1.1f, draftInk, 16);
            drawLcrMarks (origin, R - 5.0f * sc, draftInk, 0.85f);
        }

        // 6: Liquid Glass -- Crystal Refraction Prism Chamber & Caustic Halo
        void drawLiquidGlass() const
        {
            const float pad = juce::jmax (5.0f, 7.0f * sc);
            const Box chamber = canvas.reduced (pad);
            const float cut = 14.0f * sc;

            if (! bare)
            {
                // Frosted octagonal crystal chamber with double white refractive rim
                chamferBox (chamber, cut, bg.interpolatedWith (hiWhite, dark ? 0.06f : 0.22f));
                gradV (chamber.reduced (2.0f), hiWhite.withAlpha (dark ? 0.10f : 0.30f), pri.withAlpha (0.06f));
                chamferBorder (chamber, cut, 2.0f, hiWhite.withAlpha (dark ? 0.42f : 0.78f));
                chamferBorder (chamber.reduced (2.5f), cut - 2.0f, 1.0f, pri.withAlpha (0.45f));

                // Refracting corner glass prism facets + shimmering caustic light shafts
                if (! compact)
                {
                    const float caust = 0.08f + 0.10f * anim.energyHigh;
                    const float shift = 14.0f * sc * std::sin (t * 0.95f);
                    // Left & right prism facet triangles splitting dual-accent caustic rays inward
                    const Pt lt (chamber.getX() + cut, chamber.getY());
                    const Pt lb (chamber.getX(), chamber.getY() + cut);
                    const Pt rt (chamber.getRight() - cut, chamber.getY());
                    const Pt rb (chamber.getRight(), chamber.getY() + cut);
                    tri (lt, lb, { chamber.getCentreX() - 20.0f * sc + shift, chamber.getBottom() }, pri.withAlpha (caust));
                    tri (rt, rb, { chamber.getCentreX() + 20.0f * sc - shift, chamber.getBottom() }, sec.withAlpha (caust));
                    tri (lt, lb, { chamber.getX() + cut * 1.4f, chamber.getY() + cut * 1.4f }, hiWhite.withAlpha (dark ? 0.18f : 0.36f));
                    tri (rt, rb, { chamber.getRight() - cut * 1.4f, chamber.getY() + cut * 1.4f }, hiWhite.withAlpha (dark ? 0.18f : 0.36f));
                }
            }

            Pt origin; float R;
            fitRadarInBox (chamber.reduced (8.0f * sc, 7.0f * sc), origin, R);

            // Prismatic split outer crystal dome halo (subtle pri / white / sec concentric refractive rims)
            stereoArc (origin, R + 3.2f * sc, -kHalfPi, kHalfPi, 1.6f, pri.withAlpha (0.42f), 44);
            stereoArc (origin, R + 1.5f * sc, -kHalfPi, kHalfPi, 1.8f, hiWhite.withAlpha (dark ? 0.58f : 0.85f), 44);
            stereoArc (origin, R - 0.5f,      -kHalfPi, kHalfPi, 1.2f, sec.withAlpha (0.42f), 44);
            line ({ origin.x - R - 3.0f, origin.y }, { origin.x + R + 3.0f, origin.y }, 1.6f, hiWhite.withAlpha (0.62f));

            // Orbiting prismatic crystal sparkles pulsing with treble
            if (! compact)
            {
                for (int si = 0; si < 5; ++si)
                {
                    const float a = -1.25f + (float) si * 0.625f + 0.10f * std::sin (t * 1.2f + (float) si);
                    const Pt sp = origin + polarRay (a) * (R + 7.5f * sc);
                    const float sr = (2.8f + 2.6f * anim.energyHigh) * sc * (0.6f + 0.4f * std::sin (t * 3.1f + (float) si * 1.9f));
                    star4 (sp, sr, (si % 2 == 0) ? hiWhite.withAlpha (0.85f) : sec.withAlpha (0.80f));
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::hollowRing;
            sf.pointerKind   = SoundfieldStyle::PointerKind::prismDiamond;
            sf.fanPeakAlpha  = 0.18f;
            sf.fanRmsAlpha   = 0.24f;
            sf.edgeWidth     = 1.75f;
            sf.drawHoldRim   = true;
            sf.gridTint      = hiWhite.withAlpha (dark ? 0.20f : 0.45f).interpolatedWith (pri, 0.35f);
            sf.pointerCol    = pri;
            sf.pointerAccent = sec;
            drawLiveSoundfield (origin, R - 2.0f, sf);
            drawLcrMarks (origin, R - 3.0f, ink.withAlpha (0.68f), 0.86f);
        }

        // 7: Neon Cyber -- Synthwave HUD Target Lock & Rotating Cyber-Reticle Arcs
        void drawNeonCyber() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box hud = canvas.reduced (pad);
            const float cut = 12.0f * sc;

            if (! bare)
            {
                // Glowing double-neon chamfered HUD frame
                if (! green)
                    chamferBorder (hud, cut, 4.5f, pri.withAlpha (0.20f));
                chamferBorder (hud, cut, 1.5f, pri.withAlpha (0.90f));
                chamferBorder (hud.reduced (3.0f), cut - 2.0f, 0.8f, sec.withAlpha (0.55f));

                // Corner tactical glow chevrons
                if (! compact)
                {
                    const float br = 12.0f * sc;
                    for (float sx : { -1.0f, 1.0f })
                    {
                        const float xEdge = (sx < 0) ? (hud.getX() + 5.0f) : (hud.getRight() - 5.0f);
                        line ({ xEdge, hud.getY() + 14.0f * sc }, { xEdge, hud.getY() + 14.0f * sc + br }, 2.2f, sec);
                        line ({ xEdge, hud.getBottom() - 10.0f * sc }, { xEdge - sx * br, hud.getBottom() - 10.0f * sc }, 1.8f, pri);
                    }
                    if (guides)
                    {
                        text5x7 ("HUD LOCK", hud.getX() + 14.0f * sc, hud.getY() + 5.0f, 3.6f * sc, 5.2f * sc, 1.2f, sec, 0);
                        text5x7 ("ST FIELD", hud.getRight() - 14.0f * sc, hud.getY() + 5.0f, 3.6f * sc, 5.2f * sc, 1.2f, pri, 2);
                    }
                }
            }

            const float ftrH = compact ? 0.0f : 12.0f * sc;
            Pt origin; float R;
            fitRadarInBox (Box (hud.getX() + 8.0f * sc, hud.getY() + (compact ? 4.0f : 13.0f * sc),
                                hud.getWidth() - 16.0f * sc,
                                juce::jmax (24.0f, hud.getHeight() - (compact ? 8.0f : 17.0f * sc) - ftrH)),
                           origin, R);

            // Counter-rotating segmented cyber-reticle arcs outside the radar dome!
            const float rotA = std::sin (t * 0.9f) * 0.35f;
            const float rotB = -std::sin (t * 1.35f) * 0.42f;
            for (int seg = 0; seg < 4; ++seg)
            {
                const float baseA = -kHalfPi + 0.14f + (float) seg * (kPi * 0.24f);
                const float a0 = juce::jlimit (-kHalfPi, kHalfPi, baseA + rotA);
                const float a1 = juce::jlimit (-kHalfPi, kHalfPi, baseA + 0.44f + rotA);
                if (a1 > a0 + 0.04f)
                {
                    if (! green)
                        stereoArc (origin, R + 5.5f * sc, a0, a1, 3.8f, sec.withAlpha (0.22f), 14);
                    stereoArc (origin, R + 5.5f * sc, a0, a1, 1.5f, sec.withAlpha (0.88f), 14);
                }
                const float b0 = juce::jlimit (-kHalfPi, kHalfPi, baseA + 0.10f + rotB);
                const float b1 = juce::jlimit (-kHalfPi, kHalfPi, baseA + 0.32f + rotB);
                if (b1 > b0 + 0.04f)
                    stereoArc (origin, R + 2.2f * sc, b0, b1, 1.2f, pri.withAlpha (0.78f), 12);
            }

            // Neon glow primary dome arc
            if (! green)
                stereoArc (origin, R, -kHalfPi, kHalfPi, 4.4f, pri.withAlpha (0.24f), 44);
            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.5f, pri.interpolatedWith (hiWhite, 0.35f), 44);
            line ({ origin.x - R - 4.0f, origin.y }, { origin.x + R + 4.0f, origin.y }, 1.6f, pri);

            // Bottom synthwave perspective horizon laser grid + L/R bars
            if (! bare && ftrH > 0.0f)
            {
                const float y0 = origin.y + 2.0f, y1 = hud.getBottom() - 3.0f;
                const float wL = (R * 0.86f) * anim.levelL;
                const float wR = (R * 0.86f) * anim.levelR;
                quad ({ origin.x - wL, y0 + 2.0f, wL, juce::jmax (2.5f, (y1 - y0) * 0.45f) }, pri.withAlpha (0.82f));
                quad ({ origin.x,      y0 + 2.0f, wR, juce::jmax (2.5f, (y1 - y0) * 0.45f) }, sec.withAlpha (0.82f));
                for (int gi = -4; gi <= 4; ++gi)
                {
                    const float topX = origin.x + (float) gi * (R * 0.22f);
                    const float botX = origin.x + (float) gi * (R * 0.32f);
                    line ({ topX, y0 }, { botX, y1 }, 0.75f, pri.withAlpha (0.34f));
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::diamond;
            sf.pointerKind   = SoundfieldStyle::PointerKind::cyberLock;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.30f;
            sf.edgeWidth     = 1.9f;
            sf.drawHoldRim   = true;
            sf.gridTint      = pri.withAlpha (0.28f);
            sf.pointerCol    = pri;
            sf.pointerAccent = sec;
            drawLiveSoundfield (origin, R - 2.0f, sf);
        }

        // 8: CRT Terminal -- Curved Phosphor Radar Tube + Sweeping Beam Line + Grid Burn-In
        void drawCrtTerminal() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box bezel = canvas.reduced (pad);
            const Box tube  = bezel.reduced (compact ? 4.0f : 7.0f * sc);
            const Ink phos  = pri;
            const Ink phosHot = pri.interpolatedWith (hiWhite, 0.55f);

            if (! bare)
            {
                // Thick recessed CRT monitor housing
                chamferBox (bezel, 10.0f * sc, dark ? bg.darker (0.28f) : darkRim.withAlpha (0.85f));
                chamferBorder (bezel, 10.0f * sc, 2.0f, shdw.withAlpha (0.75f));
                // Curved inner phosphor tube glass
                pillBox (tube, 12.0f * sc, bg.darker (dark ? 0.14f : 0.04f));
                pillBorder (tube, 12.0f * sc, 1.8f, phos.withAlpha (0.48f));
                // Curved CRT glass vignette rim
                pillBorder (tube.reduced (2.0f), 10.0f * sc, 1.0f, phos.withAlpha (0.18f));
            }

            Pt origin; float R;
            fitRadarInBox (tube.reduced (6.0f * sc, 5.0f * sc), origin, R);

            // Burned-in phosphor radar graticule (range rings + crosshairs + tick marks)
            if (! green)
                stereoArc (origin, R, -kHalfPi, kHalfPi, 3.6f, phos.withAlpha (0.22f), 44);
            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.4f, phos.withAlpha (0.88f), 44);
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 1.3f, phos.withAlpha (0.78f));

            if (guides)
            {
                for (int deg = -75; deg <= 75; deg += 15)
                {
                    const Pt ray = polarRay ((float) deg * (kPi / 180.0f));
                    const bool maj = (deg % 30 == 0);
                    line (origin + ray * (R - (maj ? 5.0f : 2.5f) * sc), origin + ray * R,
                          maj ? 1.2f : 0.8f, phos.withAlpha (maj ? 0.72f : 0.36f));
                }
            }

            // Live phosphor soundfield + sweeping radar beam!
            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::square;
            sf.pointerKind   = SoundfieldStyle::PointerKind::crtSweep;
            sf.fanPeakAlpha  = 0.18f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.6f;
            sf.drawHoldRim   = true;
            sf.gridTint      = phos.withAlpha (0.30f);
            sf.pointerCol    = phosHot;
            sf.pointerAccent = phos;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Authentic horizontal CRT scanlines across the tube
            if (! bare && ! green)
            {
                const float step = juce::jmax (3.0f, std::round (3.5f * sc));
                for (float sy = tube.getY() + 2.0f; sy < tube.getBottom() - 2.0f; sy += step)
                    quad ({ tube.getX() + 3.0f, sy, tube.getWidth() - 6.0f, 1.0f },
                          (dark ? juce::Colours::black : darkRim).withAlpha (dark ? 0.22f : 0.08f));
            }

            // Bottom-right CRT power LED & terminal label
            if (! bare && ! compact)
            {
                const float ledR = 2.6f * sc;
                const Pt ledP (bezel.getRight() - 9.0f * sc, bezel.getBottom() - 4.0f * sc);
                disc (ledP, ledR * 1.6f, okCol.withAlpha (0.22f + 0.25f * anim.level), 10);
                disc (ledP, ledR, okCol, 10);
                if (guides)
                    text5x7 ("CRT-08", tube.getX() + 8.0f, tube.getY() + 5.0f, 3.5f * sc, 5.0f * sc, 1.1f, phos.withAlpha (0.72f), 0);
            }
            drawLcrMarks (origin, R - 3.0f, phosHot.withAlpha (0.78f), 0.85f);
        }

        // 9: Blueberry MD -- Translucent MiniDisc Slot Window & Spinning Disc Hub Rings
        void drawBlueberryMD() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box cart = canvas.reduced (pad);
            const Ink mdShell = pri.interpolatedWith (face, 0.32f);
            const Ink mdMetal = hl.interpolatedWith (ink, dark ? 0.35f : 0.20f);
            const Ink mdLaser = sec;

            if (! bare)
            {
                // Translucent Blueberry MD cartridge shell (chamfered top-right notch like a real MiniDisc!)
                chamferBox (cart, 8.0f * sc, mdShell.withAlpha (dark ? 0.22f : 0.26f));
                chamferBorder (cart, 8.0f * sc, 1.8f, pri.withAlpha (0.78f));

                // Top metallic sliding shutter plate
                if (! compact)
                {
                    const Box shut (cart.getCentreX() - cart.getWidth() * 0.22f, cart.getY() + 1.5f,
                                    cart.getWidth() * 0.44f, 8.5f * sc);
                    gradH (shut, mdMetal.withAlpha (0.68f), hiWhite.withAlpha (0.75f));
                    border (shut, 1.0f, darkRim.withAlpha (0.55f));
                    // Left grip ribs on MD shell
                    for (int ri = 0; ri < 5; ++ri)
                    {
                        const float ry = cart.getY() + 16.0f * sc + (float) ri * 5.5f * sc;
                        if (ry < cart.getBottom() - 12.0f * sc)
                            quad ({ cart.getX() + 3.0f, ry, 5.5f * sc, 2.2f * sc }, pri.withAlpha (0.48f));
                    }
                    if (guides)
                        text5x7 ("MD", cart.getRight() - 8.0f * sc, cart.getY() + 5.0f, 4.2f * sc, 6.0f * sc, 1.4f, ink.withAlpha (0.78f), 2);
                }
            }

            Pt origin; float R;
            fitRadarInBox (cart.reduced (11.0f * sc, compact ? 5.0f : 12.0f * sc), origin, R);

            // Spinning optical MiniDisc platter behind the soundfield!
            if (! bare)
            {
                stereoRingBand (origin, R * 0.16f, R, -kHalfPi, kHalfPi,
                                bg.interpolatedWith (pri, 0.08f), bg.interpolatedWith (pri, 0.22f), 44);
                // Spinning iridescent optical specular wedges rotating with audio!
                for (int wi = 0; wi < 3; ++wi)
                {
                    const float aCenter = -kHalfPi + wrap01 (t * 0.30f + (float) wi * 0.333f) * kPi;
                    const float a0 = juce::jmax (-kHalfPi, aCenter - 0.14f);
                    const float a1 = juce::jmin ( kHalfPi, aCenter + 0.14f);
                    if (a1 > a0 + 0.02f)
                        stereoRingBand (origin, R * 0.20f, R * 0.97f, a0, a1,
                                        hiWhite.withAlpha (0.04f),
                                        (wi % 2 == 0 ? hiWhite : mdLaser).withAlpha (dark ? 0.15f : 0.22f), 10);
                }
                // Concentric optical MD track grooves
                for (float gr : { 0.38f, 0.54f, 0.70f, 0.86f })
                    stereoArc (origin, R * gr, -kHalfPi, kHalfPi, 0.75f, pri.withAlpha (0.28f), 36);
            }

            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.8f, pri.withAlpha (0.85f), 44);
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 1.4f, pri.withAlpha (0.68f));

            // Live stereo soundfield over the MiniDisc optical surface
            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::glowBead;
            sf.pointerKind   = SoundfieldStyle::PointerKind::laserBeam;
            sf.fanPeakAlpha  = 0.20f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.7f;
            sf.showInnerGrid = false;
            sf.pointerCol    = hiWhite;
            sf.pointerAccent = mdLaser;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Spinning central MD spindle hub ring at origin!
            const float hubR = juce::jlimit (6.0f, 15.0f, R * 0.16f);
            stereoRingBand (origin, 0.0f, hubR, -kHalfPi, kHalfPi, bg, mdMetal.withAlpha (0.88f), 20);
            stereoArc (origin, hubR, -kHalfPi, kHalfPi, 1.4f, darkRim.withAlpha (0.75f), 20);
            // Rotating spindle drive notches
            for (int ni = 0; ni < 3; ++ni)
            {
                const float na = -kHalfPi + wrap01 (t * 0.45f + (float) ni * 0.333f) * kPi;
                const Pt np = origin + polarRay (na) * (hubR * 0.62f);
                disc (np, juce::jmax (1.2f, hubR * 0.14f), darkRim, 8);
            }
            drawLcrMarks (origin, R - 2.0f, ink.withAlpha (0.74f), 0.85f);
        }

        // 10: Midnight VCD -- Retro VCD Laser-Lens Tray & Glowing Playback Telemetry Bars
        void drawMidnightVCD() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box deck = canvas.reduced (pad);
            const float barH = compact ? 0.0f : juce::jmax (15.0f, 18.0f * sc);
            const Ink vfdA = pri;
            const Ink vfdB = sec;

            if (! bare)
            {
                // Sleek dark midnight VCD player front panel
                chamferBox (deck, 6.0f * sc, dark ? bg.darker (0.20f) : bg.interpolatedWith (darkRim, 0.10f));
                chamferBorder (deck, 6.0f * sc, 1.6f, vfdA.withAlpha (0.55f));
                // Top-left VCD telemetry badge
                if (guides && ! compact)
                {
                    text5x7 ("VCD", deck.getX() + 7.0f, deck.getY() + 5.0f, 4.2f * sc, 6.0f * sc, 1.3f, vfdB, 0);
                    text5x7 ("STEREO", deck.getRight() - 7.0f, deck.getY() + 5.5f, 3.4f * sc, 5.0f * sc, 1.1f, vfdA.withAlpha (0.80f), 2);
                }
            }

            Pt origin; float R;
            fitRadarInBox (Box (deck.getX() + 6.0f, deck.getY() + (compact ? 4.0f : 14.0f * sc),
                                deck.getWidth() - 12.0f,
                                juce::jmax (24.0f, deck.getHeight() - (compact ? 8.0f : 18.0f * sc) - barH)),
                           origin, R);

            // Recessed VCD disc tray window arcs + laser lens focus rings
            if (! bare)
            {
                stereoRingBand (origin, 0.0f, R + 3.0f * sc, -kHalfPi, kHalfPi,
                                vfdA.withAlpha (0.14f + 0.12f * anim.level), bg.withAlpha (0.05f), 44);
            }
            stereoArc (origin, R + 2.5f * sc, -kHalfPi, kHalfPi, 2.0f, vfdA.withAlpha (0.35f), 44);
            stereoArc (origin, R,             -kHalfPi, kHalfPi, 1.5f, vfdB.withAlpha (0.82f), 44);
            line ({ origin.x - R - 4.0f, origin.y }, { origin.x + R + 4.0f, origin.y }, 1.4f, vfdA.withAlpha (0.72f));

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::circle;
            sf.pointerKind   = SoundfieldStyle::PointerKind::laserBeam;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.30f;
            sf.edgeWidth     = 1.75f;
            sf.drawHoldRim   = true;
            sf.gridTint      = vfdA.withAlpha (0.26f);
            sf.pointerCol    = vfdA;
            sf.pointerAccent = vfdB;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Glowing VCD optical laser pickup lens dome at bottom center
            const float lensR = juce::jlimit (4.5f, 11.0f, R * 0.11f) * (0.92f + 0.18f * anim.attack);
            if (! green)
                stereoRingBand (origin, 0.0f, lensR * 1.7f, -kHalfPi, kHalfPi, vfdB.withAlpha (0.35f), vfdB.withAlpha (0.0f), 18);
            stereoRingBand (origin, 0.0f, lensR, -kHalfPi, kHalfPi, hiWhite.withAlpha (0.85f), vfdB.withAlpha (0.85f), 16);

            // Bottom VCD Playback Transport + Glowing VFD Telemetry Bars
            if (! bare && barH > 0.0f)
            {
                const Box tray (deck.getX() + 6.0f, deck.getBottom() - barH - 4.0f, deck.getWidth() - 12.0f, barH);
                quad (tray, bg.darker (dark ? 0.28f : 0.08f));
                border (tray, 1.0f, vfdA.withAlpha (0.45f));

                // PLAY > glyph
                const float gy = tray.getY() + barH * 0.22f;
                const float gh = barH * 0.56f;
                text5x7 (">", tray.getX() + 4.0f, gy, gh * 0.72f, gh, 1.0f, vfdB, 0);

                // Animated playback progress rail + twin L/R VFD glow bars
                const float px0 = tray.getX() + 14.0f * sc;
                const float pw  = juce::jmax (24.0f, tray.getRight() - px0 - 6.0f);
                const float prog = wrap01 (t * 0.08f);
                const float railY = tray.getY() + 3.5f * sc;
                quad ({ px0, railY, pw, 2.5f * sc }, vfdA.withAlpha (0.20f));
                quad ({ px0, railY, pw * prog, 2.5f * sc }, vfdB.withAlpha (0.88f));
                disc ({ px0 + pw * prog, railY + 1.25f * sc }, 2.2f * sc, hiWhite, 8);

                // Twin glowing VFD L/R bars underneath progress rail
                const float meterY = railY + 5.0f * sc;
                const float meterH = juce::jmax (2.0f, (tray.getBottom() - meterY - 2.5f) * 0.44f);
                const int segs = juce::jlimit (6, 16, (int) (pw / 7.0f));
                const float sw = pw / (float) segs;
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float lv = (ch == 0) ? anim.levelL : anim.levelR;
                    const float my = meterY + (float) ch * (meterH + 1.5f);
                    for (int s = 0; s < segs; ++s)
                    {
                        const bool lit = lv >= ((float) s + 0.35f) / (float) segs;
                        const Ink c = (s >= segs - 2) ? hotCol : (ch == 0 ? vfdA : vfdB);
                        quad ({ px0 + (float) s * sw, my, juce::jmax (1.5f, sw - 1.5f), meterH },
                              lit ? c : c.withAlpha (0.14f));
                    }
                }
            }
        }

        // 11: Dolphin Deck -- Underwater Sonar Porthole + Swimming Pixel Dolphins & Bubble Stream
        void drawDolphinDeck() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box deck = canvas.reduced (pad);
            const Ink seaA = pri;
            const Ink seaB = sec;

            Pt origin; float R;
            fitRadarInBox (deck.reduced (8.0f * sc, 7.0f * sc), origin, R);

            if (! bare)
            {
                // Underwater sonar porthole oceanic gradient backdrop
                pillBox (deck, 14.0f * sc, bg.interpolatedWith (seaA, dark ? 0.14f : 0.12f));
                gradV (deck.reduced (3.0f), seaA.withAlpha (dark ? 0.24f : 0.18f), bg.darker (dark ? 0.15f : 0.03f));
                // Porthole metallic rim + 6 porthole rivets around outer arc
                stereoRingBand (origin, R + 1.0f, R + 6.5f * sc, -kHalfPi, kHalfPi,
                                seaA.withAlpha (0.55f), hiWhite.withAlpha (dark ? 0.32f : 0.65f), 44);
                for (int ri = 0; ri < 6; ++ri)
                {
                    const float ra = -kHalfPi + 0.18f + (float) ri * ((kPi - 0.36f) / 5.0f);
                    const Pt rp = origin + polarRay (ra) * (R + 3.8f * sc);
                    disc (rp, 1.8f * sc, ink.withAlpha (0.65f), 8);
                    disc (rp - Pt (0.4f, 0.4f), 0.7f * sc, hiWhite.withAlpha (0.85f), 6);
                }
            }

            // Expanding animated underwater sonar ping rings!
            for (int pi = 0; pi < 2; ++pi)
            {
                const float p = wrap01 (t * 0.38f + (float) pi * 0.5f);
                const float rr = R * (0.12f + 0.88f * p);
                stereoArc (origin, rr, -kHalfPi, kHalfPi, 1.35f, seaB.withAlpha ((1.0f - p) * 0.55f), 36);
            }

            // Gentle underwater sonar horizon wave line at base
            constexpr int waveSteps = 24;
            Pt prevW (origin.x - R, origin.y);
            for (int i = 1; i <= waveSteps; ++i)
            {
                const float u = (float) i / (float) waveSteps;
                const float wx = origin.x - R + 2.0f * R * u;
                const float wy = origin.y - (1.5f + 2.2f * anim.level) * std::sin (u * 4.0f * kPi + t * 2.6f);
                line (prevW, { wx, wy }, 1.5f, seaA.withAlpha (0.72f));
                prevW = { wx, wy };
            }
            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.6f, seaA.withAlpha (0.85f), 44);

            // Live underwater bioluminescent sonar soundfield!
            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::glowBead;
            sf.pointerKind   = SoundfieldStyle::PointerKind::sonarPing;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.75f;
            sf.gridTint      = seaA.withAlpha (0.28f);
            sf.pointerCol    = hiWhite;
            sf.pointerAccent = seaB;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Swimming pixel dolphin(s) arcing gracefully across the upper sonar waters!
            if (! compact && W >= 110.0f && H >= 72.0f)
            {
                const int pxUnit = juce::jlimit (1, 3, (int) std::floor (minDim / 96.0f));
                const int dw = 28 * pxUnit, dh = 16 * pxUnit;
                const float swimX = origin.x + std::sin (t * 0.85f) * (R * 0.52f);
                const float swimY = deck.getY() + 6.0f * sc + (1.0f - std::abs (std::sin (t * 0.85f))) * 7.0f * sc - 5.0f * anim.energyLow * sc;
                const juce::Rectangle<int> dBox ((int) std::round (swimX - (float) dw * 0.5f),
                                                 (int) std::round (juce::jmax (deck.getY() + 3.0f, swimY)),
                                                 dw, dh);
                auto emitDolphin = [&] (juce::Rectangle<int> r, Ink col)
                {
                    lab::appendClippedQuad (v, r.toFloat(), canvas, col);
                };
                // Crisp subtle halo outline + authentic dot-matrix dolphin sprite!
                y2k::millennium::dolphinRuns (dBox.translated (0, 1), bg.withAlpha (0.65f), bg.withAlpha (0.65f), emitDolphin);
                y2k::millennium::dolphinRuns (dBox, seaA, seaB.interpolatedWith (hiWhite, 0.45f), emitDolphin);

                // Rising underwater bubble streams on both flanks
                for (int bi = 0; bi < 8; ++bi)
                {
                    const float side = (bi < 4) ? -1.0f : 1.0f;
                    const float p = wrap01 (t * (0.26f + 0.05f * (float) (bi % 3)) + (float) bi * 0.23f);
                    const float bx = origin.x + side * (R * 0.88f + 5.0f * sc + 3.5f * std::sin (t * 2.2f + (float) bi));
                    const float by = origin.y - p * (R * 0.92f);
                    const float br = (1.6f + (float) (bi % 3) * 0.9f) * sc;
                    const float fa = clamp01 (std::sin (p * kPi) * 2.0f);
                    ring ({ bx, by }, br, 0.95f, seaB.withAlpha (0.78f * fa), 10);
                    disc ({ bx - br * 0.3f, by - br * 0.3f }, br * 0.28f, hiWhite.withAlpha (0.88f * fa), 6);
                }
            }
            drawLcrMarks (origin, R - 2.0f, ink.withAlpha (0.76f), 0.85f);
        }

        // 12: Purikura -- Handcrafted Die-Cut Pastel Sticker Frame + Twinkling Stars & Ribbon Bow
        void drawPurikura() const
        {
            const float pad = juce::jmax (4.0f, 6.5f * sc);
            const Box card = canvas.reduced (pad);
            const Ink stickerPaper = bg.interpolatedWith (hiWhite, dark ? 0.08f : 0.65f);
            const Ink pastelA = pri;
            const Ink pastelB = sec;
            const Ink outline = ink.withAlpha (dark ? 0.78f : 0.72f);

            if (! bare)
            {
                // Die-cut pastel sticker frame: dark crisp hand-inked outline -> thick white die-cut halo -> pastel mat
                pillBox (card.expanded (1.5f), 14.0f * sc, outline);
                pillBox (card, 13.0f * sc, stickerPaper.interpolatedWith (hiWhite, dark ? 0.80f : 0.92f));
                pillBox (card.reduced (4.0f * sc), 10.0f * sc, pastelA.withAlpha (dark ? 0.20f : 0.16f));
                pillBox (card.reduced (6.5f * sc), 8.0f * sc, bg);

                // Cute tiny polka dots along the left/right pastel sticker border margins (completely outside radar!)
                if (! compact)
                {
                    for (int pi = 0; pi < 5; ++pi)
                    {
                        const float py = card.getY() + 14.0f * sc + (float) pi * ((card.getHeight() - 28.0f * sc) * 0.25f);
                        const Ink dotC = (pi % 2 == 0) ? pastelA.withAlpha (0.55f) : pastelB.withAlpha (0.55f);
                        disc ({ card.getX() + 5.2f * sc, py }, 1.8f * sc, dotC, 8);
                        disc ({ card.getRight() - 5.2f * sc, py }, 1.8f * sc, dotC, 8);
                    }
                }
            }

            // Generous, completely uncluttered central pastel radar viewport
            const float bowMargin = compact ? 5.0f : 12.0f * sc;
            Pt origin; float R;
            fitRadarInBox (Box (card.getX() + 10.0f * sc, card.getY() + 8.0f * sc,
                                card.getWidth() - 20.0f * sc,
                                juce::jmax (24.0f, card.getHeight() - 12.0f * sc - bowMargin)),
                           origin, R);

            // Crisp sticker-outlined pastel semicircular radar frame
            stereoArc (origin, R + 2.2f, -kHalfPi, kHalfPi, 3.6f, hiWhite.withAlpha (dark ? 0.72f : 0.95f), 44);
            stereoArc (origin, R + 1.0f, -kHalfPi, kHalfPi, 1.8f, pastelA.withAlpha (0.85f), 44);
            line ({ origin.x - R - 2.0f, origin.y }, { origin.x + R + 2.0f, origin.y }, 2.0f, pastelA.withAlpha (0.72f));

            // Clean, vivid pastel live stereo soundfield inside!
            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::starDot;
            sf.pointerKind   = SoundfieldStyle::PointerKind::ribbonCharm;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.85f;
            sf.gridTint      = pastelA.withAlpha (0.24f);
            sf.pointerCol    = hiWhite;
            sf.pointerAccent = pastelB;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Handcrafted cute pastel ribbon bow anchored cleanly below the origin pivot!
            if (! compact)
            {
                const float bob = std::sin (t * 2.8f) * (1.2f + 1.8f * anim.energyLow) * sc;
                ribbonBow ({ origin.x, origin.y + 3.5f * sc }, 9.0f * sc,
                           pastelA, pastelA.interpolatedWith (hiWhite, 0.65f), outline, bob);

                // Twinkling 4-point sparkle stars & tiny pastel hearts in the open upper corners!
                const float tw0 = 0.70f + 0.38f * std::sin (t * 3.4f) + 0.30f * anim.energyHigh;
                const float tw1 = 0.70f + 0.38f * std::cos (t * 3.8f) + 0.30f * anim.energyHigh;
                const Pt tl (card.getX() + 18.0f * sc, card.getY() + 16.0f * sc);
                const Pt tr (card.getRight() - 18.0f * sc, card.getY() + 16.0f * sc);

                star4 (tl, 6.2f * sc * tw0, hiWhite);
                star4 (tl, 4.6f * sc * tw0, pastelB);
                star4 (tr, 6.2f * sc * tw1, hiWhite);
                star4 (tr, 4.6f * sc * tw1, pastelA);

                heart (tl + Pt (11.0f * sc, -4.0f * sc), 3.6f * sc, hiWhite);
                heart (tl + Pt (11.0f * sc, -4.0f * sc), 2.5f * sc, pastelA);
                heart (tr - Pt (11.0f * sc,  4.0f * sc), 3.6f * sc, hiWhite);
                heart (tr - Pt (11.0f * sc,  4.0f * sc), 2.5f * sc, pastelB);
            }
            drawLcrMarks (origin, R - 2.0f, outline.withAlpha (0.72f), 0.85f);
        }

        // 13: B1 Rave -- Underground Club Laser Truss & Pulsing Strobe Frame Bars
        void drawBasementRave() const
        {
            const float pad = juce::jmax (3.0f, 5.0f * sc);
            const Box rig = canvas.reduced (pad);
            const float trussH = compact ? 0.0f : 11.0f * sc;
            const float sideW  = compact ? 0.0f : 10.0f * sc;
            const float botH   = compact ? 0.0f : 11.0f * sc;
            const Ink steel    = ink.withAlpha (0.72f);

            if (! bare && ! compact)
            {
                // Top industrial X-braced steel laser truss gantry!
                const Box topBar (rig.getX(), rig.getY(), rig.getWidth(), trussH);
                line ({ topBar.getX(), topBar.getY() }, { topBar.getRight(), topBar.getY() }, 2.0f, steel);
                line ({ topBar.getX(), topBar.getBottom() }, { topBar.getRight(), topBar.getBottom() }, 2.0f, steel);
                const int bays = juce::jlimit (6, 16, (int) (topBar.getWidth() / (16.0f * sc)));
                const float bw = topBar.getWidth() / (float) bays;
                for (int i = 0; i < bays; ++i)
                {
                    const float x0 = topBar.getX() + (float) i * bw;
                    const float x1 = x0 + bw;
                    line ({ x0, topBar.getY() }, { x1, topBar.getBottom() }, 1.2f, steel.withAlpha (0.55f));
                    line ({ x0, topBar.getBottom() }, { x1, topBar.getY() }, 1.2f, steel.withAlpha (0.55f));
                }

                // Pulsing beat-triggered strobe frame bars on left & right flanks!
                const float strobe = clamp01 (0.18f + 0.62f * anim.attack + 0.25f * anim.energyLow);
                const int sCells = 6;
                const float sh = (rig.getHeight() - trussH - botH - 8.0f) / (float) sCells;
                for (int si = 0; si < sCells; ++si)
                {
                    const float sy = rig.getY() + trussH + 4.0f + (float) si * sh;
                    const bool beatAlt = ((int) std::floor (t * 6.0f) + si) % 2 == 0;
                    const Ink lc = (si % 2 == 0) ? pri : sec;
                    quad ({ rig.getX() + 1.0f, sy, sideW - 3.0f, juce::jmax (2.0f, sh - 2.5f) },
                          lc.withAlpha (beatAlt ? (0.30f + 0.65f * strobe) : 0.14f));
                    quad ({ rig.getRight() - sideW + 2.0f, sy, sideW - 3.0f, juce::jmax (2.0f, sh - 2.5f) },
                          lc.withAlpha (! beatAlt ? (0.30f + 0.65f * strobe) : 0.14f));
                }

                // Industrial underground barcode / hazard footer strip
                const float fy = rig.getBottom() - botH;
                quad ({ rig.getX(), fy, rig.getWidth(), 1.5f }, steel);
                for (int bi = 0; bi < 22; ++bi)
                {
                    const float bx = rig.getX() + 4.0f + (float) bi * ((rig.getWidth() - 8.0f) / 22.0f);
                    const float w = (bi % 3 == 0) ? 3.2f : ((bi % 2 == 0) ? 1.8f : 1.0f);
                    const bool hot = (bi == (int) std::floor (wrap01 (t * 1.4f) * 22.0f));
                    quad ({ bx, fy + 2.5f, w * sc, botH - 3.5f }, hot ? sec : steel.withAlpha (0.58f));
                }
            }

            Pt origin; float R;
            fitRadarInBox (Box (rig.getX() + sideW + 3.0f, rig.getY() + trussH + 4.0f,
                                rig.getWidth() - 2.0f * sideW - 6.0f,
                                juce::jmax (24.0f, rig.getHeight() - trussH - botH - 8.0f)),
                           origin, R);

            // Overhead twin club laser emitter heads sweeping beams toward the live stereo centroid!
            const float balAng = juce::jlimit (-1.0f, 1.0f, anim.balance) * kHalfPi;
            const Pt target = origin + polarRay (balAng) * (R * (0.42f + 0.46f * anim.level));
            if (! compact && ! green)
            {
                const Pt emitL (rig.getX() + sideW + 8.0f * sc, rig.getY() + trussH + 2.0f);
                const Pt emitR (rig.getRight() - sideW - 8.0f * sc, rig.getY() + trussH + 2.0f);
                const float coneSpread = (10.0f + 16.0f * anim.spread) * sc;
                const float coneAlpha  = 0.10f + 0.14f * anim.level;

                // Translucent laser fan cones
                tri (emitL, target - Pt (coneSpread, 0.0f), target + Pt (coneSpread, 0.0f), pri.withAlpha (coneAlpha));
                tri (emitR, target - Pt (coneSpread, 0.0f), target + Pt (coneSpread, 0.0f), sec.withAlpha (coneAlpha));
                // Core laser beams
                line (emitL, target, 1.6f, pri.withAlpha (0.85f));
                line (emitR, target, 1.6f, sec.withAlpha (0.85f));
                // Emitter housings
                quad ({ emitL.x - 4.0f * sc, emitL.y - 2.0f, 8.0f * sc, 4.5f * sc }, steel);
                quad ({ emitR.x - 4.0f * sc, emitR.y - 2.0f, 8.0f * sc, 4.5f * sc }, steel);
            }

            stereoArc (origin, R, -kHalfPi, kHalfPi, 2.2f, ink.withAlpha (0.82f), 40);
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 2.0f, ink.withAlpha (0.78f));

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::square;
            sf.pointerKind   = SoundfieldStyle::PointerKind::raveLaser;
            sf.fanPeakAlpha  = 0.25f;
            sf.fanRmsAlpha   = 0.34f;
            sf.edgeWidth     = 2.2f;
            sf.gridTint      = steel.withAlpha (0.28f);
            sf.pointerCol    = hiWhite;
            sf.pointerAccent = sec;
            drawLiveSoundfield (origin, R - 2.0f, sf);
        }

        // 14: Flip Phone -- Monochrome Nokia Flip-Phone LCD Shell + Signal & Battery Icons
        void drawFlipPhone() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box shell = canvas.reduced (pad);
            const float earH = compact ? 0.0f : 11.0f * sc;
            const Box lcd = Box (shell.getX() + 7.0f * sc, shell.getY() + earH + 5.0f * sc,
                                 shell.getWidth() - 14.0f * sc,
                                 juce::jmax (28.0f, shell.getHeight() - earH - 12.0f * sc));
            const Ink lcdInk = ink;
            const Ink lcdDim = ink.withAlpha (0.22f);

            if (! bare)
            {
                // Rounded flip-phone clamshell metallic outer body
                pillBox (shell, 12.0f * sc, face.interpolatedWith (ink, dark ? 0.14f : 0.18f));
                pillBorder (shell, 12.0f * sc, 2.0f, darkRim.withAlpha (0.80f));
                // Top speaker earpiece slit + 3 micro speaker dots
                if (earH > 0.0f)
                {
                    const float ey = shell.getY() + earH * 0.45f;
                    pillBox ({ shell.getCentreX() - 18.0f * sc, ey, 36.0f * sc, 3.6f * sc }, 1.8f * sc, darkRim.withAlpha (0.78f));
                }
                // Recessed dot-matrix LCD glass screen
                quad (lcd, bg);
                border (lcd, 2.0f, darkRim.withAlpha (0.85f));
                border (lcd.reduced (2.0f), 1.0f, lcdDim);
            }

            const float statH = compact ? 0.0f : 12.0f * sc;
            const float softH = compact ? 0.0f : 10.0f * sc;

            // Top Nokia LCD status bar: 5-bar signal strength (audio reactive!) + antenna + battery icon!
            if (guides && statH > 0.0f)
            {
                const float sy = lcd.getY() + 3.0f;
                // Left 5-bar signal strength meter reacting to stereo activity
                const int litBars = juce::jlimit (1, 5, 1 + (int) std::round (anim.level * 4.2f));
                for (int b = 0; b < 5; ++b)
                {
                    const float bh = (3.0f + (float) b * 1.45f) * sc;
                    const float bx = lcd.getX() + 5.0f + (float) b * 3.8f * sc;
                    quad ({ std::floor (bx), std::floor (sy + statH - 2.0f - bh),
                            juce::jmax (2.0f, std::floor (2.5f * sc)), std::floor (bh) },
                          b < litBars ? lcdInk : lcdDim);
                }
                // Center tiny transmission blink dot
                if (std::sin (t * 4.2f) > -0.2f)
                    text5x7 ("ST", lcd.getCentreX(), sy + 2.0f, 3.4f * sc, 5.2f * sc, 1.0f, lcdInk.withAlpha (0.75f), 1);

                // Right Nokia battery icon with live pulsing charge bars
                const float batW = 16.0f * sc, batH = 8.0f * sc;
                const Box bat (lcd.getRight() - batW - 7.0f, sy + 1.5f, batW, batH);
                border (bat, 1.2f, lcdInk);
                quad ({ bat.getRight(), bat.getCentreY() - batH * 0.25f, 2.2f * sc, batH * 0.5f }, lcdInk);
                const int charge = juce::jlimit (1, 4, 2 + (int) std::round (anim.energyMid * 2.2f));
                const float cw = (batW - 4.0f) / 4.0f;
                for (int ci = 0; ci < 4; ++ci)
                    quad ({ bat.getX() + 2.0f + (float) ci * cw, bat.getY() + 2.0f,
                            juce::jmax (1.2f, cw - 1.2f), batH - 4.0f },
                          ci < charge ? lcdInk : lcdDim);

                line ({ lcd.getX() + 3.0f, lcd.getY() + statH + 2.0f },
                      { lcd.getRight() - 3.0f, lcd.getY() + statH + 2.0f }, 1.0f, lcdDim);
            }

            // Dot-matrix LCD polar radar inside screen
            Pt origin; float R;
            fitRadarInBox (Box (lcd.getX() + 5.0f, lcd.getY() + statH + 4.0f,
                                lcd.getWidth() - 10.0f,
                                juce::jmax (20.0f, lcd.getHeight() - statH - softH - 8.0f)),
                           origin, R);

            // Pixelated dotted semicircular LCD scale
            constexpr int dotArcs = 32;
            for (int i = 0; i <= dotArcs; ++i)
            {
                const float a = -kHalfPi + kPi * (float) i / (float) dotArcs;
                const Pt p = origin + polarRay (a) * R;
                quad ({ std::floor (p.x - 1.0f), std::floor (p.y - 1.0f), 2.0f, 2.0f }, lcdInk.withAlpha (0.82f));
            }
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 1.4f, lcdInk.withAlpha (0.72f));

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::square;
            sf.pointerKind   = SoundfieldStyle::PointerKind::lcdArrow;
            sf.pixelSnap     = true;
            sf.fanPeakAlpha  = 0.16f;
            sf.fanRmsAlpha   = 0.28f;
            sf.edgeWidth     = 1.5f;
            sf.gridTint      = lcdDim;
            sf.edgeOverride  = pri;
            sf.pointerCol    = lcdInk;
            sf.pointerAccent = pri;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Bottom Nokia LCD soft-keys: [L] [PAN] [R]
            if (guides && softH > 0.0f)
            {
                const float ky = lcd.getBottom() - softH;
                line ({ lcd.getX() + 3.0f, ky }, { lcd.getRight() - 3.0f, ky }, 1.0f, lcdDim);
                const float cw = 3.4f * sc, ch = 5.2f * sc;
                text5x7 ("L",   lcd.getX() + 6.0f,     ky + 2.5f, cw, ch, 1.0f, lcdInk, 0);
                text5x7 ("PAN", lcd.getCentreX(),       ky + 2.5f, cw, ch, 1.0f, lcdInk, 1);
                text5x7 ("R",   lcd.getRight() - 6.0f, ky + 2.5f, cw, ch, 1.0f, lcdInk, 2);
            }
        }

        // 15: Air Pop -- Glossy Inflatable Bubble Frame & Bouncing Candy Orbs
        void drawAirPop() const
        {
            const float pad = juce::jmax (5.0f, 8.0f * sc);
            const Box inflat = canvas.reduced (pad);
            const Ink popA = pri;
            const Ink popB = sec;

            if (! bare)
            {
                // Chunky glossy inflatable vinyl cushion frame
                pillBox (inflat, 18.0f * sc, popA.withAlpha (dark ? 0.34f : 0.28f));
                pillBox (inflat.reduced (5.0f * sc), 14.0f * sc, bg);
                // Fat glossy vinyl top highlight strip along the inflatable tube
                pillBox ({ inflat.getX() + 14.0f * sc, inflat.getY() + 2.0f * sc,
                           inflat.getWidth() - 28.0f * sc, 3.2f * sc }, 1.6f * sc, hiWhite.withAlpha (dark ? 0.55f : 0.88f));
                pillBorder (inflat, 18.0f * sc, 2.2f, popA.withAlpha (0.85f));
                pillBorder (inflat.reduced (5.0f * sc), 14.0f * sc, 1.4f, popB.withAlpha (0.65f));
            }

            Pt origin; float R;
            fitRadarInBox (inflat.reduced (10.0f * sc, 9.0f * sc), origin, R);

            // Puffy inflatable dome arch with glossy white highlight
            stereoRingBand (origin, R, R + 5.5f * sc, -kHalfPi, kHalfPi, popA.withAlpha (0.36f), popB.withAlpha (0.28f), 44);
            stereoArc (origin, R + 1.5f * sc, -kHalfPi, kHalfPi, 2.2f, popA.withAlpha (0.85f), 44);
            stereoArc (origin, R + 3.5f * sc, -1.15f,   1.15f,   1.4f, hiWhite.withAlpha (dark ? 0.60f : 0.90f), 28);
            pillBox ({ origin.x - R - 3.0f, origin.y - 2.0f, (R + 3.0f) * 2.0f, 4.5f * sc }, 2.2f * sc, popB.withAlpha (0.78f));

            // Bouncing glossy candy orbs floating in the open corners (bobbing out-of-phase with bands!)
            if (! compact)
            {
                const float energies[4] = { anim.energyLow, anim.energyMid, anim.energyHigh, anim.level };
                for (int oi = 0; oi < 4; ++oi)
                {
                    const float side = (oi < 2) ? -1.0f : 1.0f;
                    const float baseX = inflat.getCentreX() + side * (inflat.getWidth() * (oi % 2 == 0 ? 0.39f : 0.31f));
                    const float bounce = std::abs (std::sin (t * (1.8f + 0.4f * (float) oi) + (float) oi * 1.1f))
                                         * (8.0f + 10.0f * energies[oi]) * sc;
                    const float baseY = inflat.getY() + (oi % 2 == 0 ? 22.0f : 34.0f) * sc - bounce * 0.45f;
                    const float r = (oi % 2 == 0 ? 6.5f : 4.5f) * sc * (0.90f + 0.22f * anim.attack);
                    const Ink oc = (oi % 2 == 0) ? popA : popB;
                    disc ({ baseX, baseY }, r * 1.25f, oc.withAlpha (0.20f), 14);
                    disc ({ baseX, baseY }, r, oc.withAlpha (0.88f), 14);
                    disc ({ baseX - r * 0.30f, baseY - r * 0.34f }, r * 0.34f, hiWhite.withAlpha (0.94f), 8);
                }
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::glowBead;
            sf.pointerKind   = SoundfieldStyle::PointerKind::candyOrb;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.30f;
            sf.edgeWidth     = 2.0f;
            sf.gridTint      = popA.withAlpha (0.24f);
            sf.pointerCol    = popB;
            sf.pointerAccent = popA;
            drawLiveSoundfield (origin, R - 2.0f, sf);
            drawLcrMarks (origin, R - 3.0f, ink.withAlpha (0.72f), 0.85f);
        }

        // 16: Mini DV -- Camcorder REC Viewfinder Brackets, Pulsing REC Dot & Crosshair
        void drawMiniDV() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box vf = canvas.reduced (pad);
            const Ink hudInk = ink.withAlpha (0.88f);
            const Ink recRed = hotCol;

            if (! bare)
            {
                // Subtle matte camcorder LCD border
                border (vf, 1.0f, hudInk.withAlpha (0.22f));
                // Crisp white/ink camcorder viewfinder corner L-brackets
                const float bl = juce::jmin (16.0f * sc, minDim * 0.16f);
                for (float sx : { -1.0f, 1.0f })
                    for (float sy : { -1.0f, 1.0f })
                    {
                        const float cx = (sx < 0) ? vf.getX() + 4.0f : vf.getRight() - 4.0f;
                        const float cy = (sy < 0) ? vf.getY() + 4.0f : vf.getBottom() - 4.0f;
                        line ({ cx, cy }, { cx - sx * bl, cy }, 2.0f, hudInk);
                        line ({ cx, cy }, { cx, cy - sy * bl }, 2.0f, hudInk);
                    }
            }

            const float topHud = compact ? 0.0f : 15.0f * sc;
            const float botHud = compact ? 0.0f : 13.0f * sc;

            // Top-left pulsing REC dot + "REC" + Top-right "SP" & camcorder battery!
            if (guides && ! compact)
            {
                const float ty = vf.getY() + 8.0f;
                const bool recOn = (std::sin (t * 3.8f) > -0.25f);
                const Pt recDot (vf.getX() + 14.0f * sc, ty + 3.2f * sc);
                if (recOn)
                {
                    if (! green)
                        disc (recDot, 5.2f * sc, recRed.withAlpha (0.28f), 12);
                    disc (recDot, 3.0f * sc, recRed, 12);
                }
                else
                {
                    ring (recDot, 3.0f * sc, 1.0f, recRed.withAlpha (0.55f), 12);
                }
                text5x7 ("REC", recDot.x + 6.0f * sc, ty, 4.2f * sc, 6.2f * sc, 1.3f, hudInk, 0);

                // Top-right SP + camcorder tape icon
                text5x7 ("SP DV", vf.getRight() - 10.0f * sc, ty, 3.8f * sc, 5.6f * sc, 1.2f, pri, 2);
            }

            Pt origin; float R;
            fitRadarInBox (Box (vf.getX() + 10.0f * sc, vf.getY() + topHud + 4.0f,
                                vf.getWidth() - 20.0f * sc,
                                juce::jmax (24.0f, vf.getHeight() - topHud - botHud - 8.0f)),
                           origin, R);

            // Broadcast-safe viewfinder radar arc + center optical crosshair
            stereoArc (origin, R, -kHalfPi, kHalfPi, 1.35f, hudInk.withAlpha (0.62f), 44);
            line ({ origin.x - R, origin.y }, { origin.x + R, origin.y }, 1.2f, hudInk.withAlpha (0.55f));
            if (guides)
            {
                // Center optical crosshair
                const Pt midC (origin.x, origin.y - R * 0.50f);
                line (midC - Pt (6.0f * sc, 0.0f), midC + Pt (6.0f * sc, 0.0f), 1.0f, hudInk.withAlpha (0.45f));
                line (midC - Pt (0.0f, 6.0f * sc), midC + Pt (0.0f, 6.0f * sc), 1.0f, hudInk.withAlpha (0.45f));
            }

            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::streak;
            sf.pointerKind   = SoundfieldStyle::PointerKind::afBox;
            sf.fanPeakAlpha  = 0.18f;
            sf.fanRmsAlpha   = 0.25f;
            sf.edgeWidth     = 1.55f;
            sf.drawHoldRim   = true;
            sf.gridTint      = hudInk.withAlpha (0.22f);
            sf.pointerCol    = hudInk;
            sf.pointerAccent = sec;
            drawLiveSoundfield (origin, R - 2.0f, sf);

            // Bottom MiniDV timecode + twin camcorder audio level bar meters
            if (guides && botHud > 0.0f)
            {
                const float by = vf.getBottom() - botHud - 3.0f;
                // Live stepping timecode string "00:00:XX" (zero alloc!)
                const int secs = (int) std::floor (anim.phaseSec * 1.5) % 3600;
                const int mins = (secs / 60) % 60;
                const int srem = secs % 60;
                const int frm  = (int) std::floor (wrap01 ((float) (anim.phaseSec * 1.5)) * 30.0f);
                char tc[10];
                tc[0] = (char) ('0' + (mins / 10));
                tc[1] = (char) ('0' + (mins % 10));
                tc[2] = ':';
                tc[3] = (char) ('0' + (srem / 10));
                tc[4] = (char) ('0' + (srem % 10));
                tc[5] = ':';
                tc[6] = (char) ('0' + (frm / 10));
                tc[7] = (char) ('0' + (frm % 10));
                tc[8] = '\0';
                text5x7 (tc, vf.getX() + 10.0f * sc, by + 2.0f, 3.4f * sc, 5.2f * sc, 1.0f, hudInk.withAlpha (0.82f), 0);

                // Right-side twin camcorder L/R audio bars
                const float mw = juce::jmin (84.0f * sc, vf.getWidth() * 0.36f);
                const float mx = vf.getRight() - mw - 10.0f * sc;
                const int segs = 10;
                const float sw = mw / (float) segs;
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float lv = (ch == 0) ? anim.levelL : anim.levelR;
                    const float ry = by + 1.5f + (float) ch * 4.2f * sc;
                    for (int s = 0; s < segs; ++s)
                    {
                        const bool lit = lv >= ((float) s + 0.3f) / (float) segs;
                        const Ink c = (s >= 8) ? recRed : pri;
                        quad ({ mx + (float) s * sw, ry, juce::jmax (1.5f, sw - 1.5f), 2.8f * sc },
                              lit ? c : hudInk.withAlpha (0.16f));
                    }
                }
            }
        }

        // 17: Redline 02 -- Racing Cockpit Tachometer / G-Force Meter Bezel & Shift Lights
        void drawRedline() const
        {
            const float pad = juce::jmax (4.0f, 6.0f * sc);
            const Box pod = canvas.reduced (pad);
            const float shiftH = compact ? 0.0f : 12.0f * sc;
            const float botH   = compact ? 0.0f : 11.0f * sc;
            const Ink redZone  = hotCol;
            const Ink tachInk  = ink;

            if (! bare)
            {
                // Heavy angled street-racing instrument pod housing
                chamferBox (pod, 11.0f * sc, bg.darker (dark ? 0.16f : 0.05f));
                chamferBorder (pod, 11.0f * sc, 2.0f, tachInk.withAlpha (0.65f));
                // Aggressive racing corner stripes
                if (! compact)
                {
                    for (int si = 0; si < 3; ++si)
                    {
                        const float ox = (float) si * 5.0f * sc;
                        line ({ pod.getX() + 12.0f * sc + ox, pod.getY() + 2.0f },
                              { pod.getX() + 6.0f * sc + ox,  pod.getY() + 10.0f * sc }, 2.0f, redZone.withAlpha (0.78f));
                        line ({ pod.getRight() - 12.0f * sc - ox, pod.getY() + 2.0f },
                              { pod.getRight() - 6.0f * sc - ox,  pod.getY() + 10.0f * sc }, 2.0f, redZone.withAlpha (0.78f));
                    }
                }
            }

            // Top 7-LED progressive RPM shift-light strip (green -> amber -> flashing REDLINE!)
            if (! compact)
            {
                constexpr int numLeds = 7;
                const float ledSpan = juce::jmin (116.0f * sc, pod.getWidth() * 0.56f);
                const float ledStep = ledSpan / (float) (numLeds - 1);
                const float startX  = pod.getCentreX() - ledSpan * 0.5f;
                const float ly      = pod.getY() + 6.5f * sc;
                const float rpm     = clamp01 (anim.level * 1.15f + anim.attack * 0.25f);
                const bool flashHot = (rpm > 0.86f) && (std::sin (t * 16.0f) > 0.0f);

                for (int li = 0; li < numLeds; ++li)
                {
                    const float thr = ((float) li + 0.5f) / (float) numLeds;
                    const bool lit = (rpm >= thr) || flashHot;
                    const Ink lc = (li < 3) ? okCol : (li < 5 ? warnCol : redZone);
                    const Pt lp (startX + (float) li * ledStep, ly);
                    if (lit && ! green)
                        disc (lp, 4.6f * sc, lc.withAlpha (0.28f), 10);
                    disc (lp, 2.7f * sc, lit ? lc : tachInk.withAlpha (0.20f), 10);
                    if (lit)
                        disc (lp - Pt (0.6f, 0.6f), 1.0f * sc, hiWhite.withAlpha (0.85f), 6);
                }
            }

            Pt origin; float R;
            fitRadarInBox (Box (pod.getX() + 8.0f * sc, pod.getY() + shiftH + 4.0f,
                                pod.getWidth() - 16.0f * sc,
                                juce::jmax (24.0f, pod.getHeight() - shiftH - botH - 8.0f)),
                           origin, R);

            // Bold tachometer dial arc + glowing REDLINE outer danger zones (far L & far R!)
            stereoRingBand (origin, R - 3.5f * sc, R + 2.5f * sc, -kHalfPi, -1.08f,
                            redZone.withAlpha (0.22f), redZone.withAlpha (0.78f + 0.20f * anim.attack), 14);
            stereoRingBand (origin, R - 3.5f * sc, R + 2.5f * sc,  1.08f,   kHalfPi,
                            redZone.withAlpha (0.22f), redZone.withAlpha (0.78f + 0.20f * anim.attack), 14);
            stereoArc (origin, R + 2.5f * sc, -kHalfPi, kHalfPi, 2.0f, tachInk.withAlpha (0.85f), 44);
            stereoArc (origin, R - 3.5f * sc, -1.08f,   1.08f,   1.0f, pri.withAlpha (0.48f), 28);

            // Slanted racing tachometer graduation ticks
            if (guides)
            {
                for (int i = 0; i <= 18; ++i)
                {
                    const float a = -kHalfPi + kPi * (float) i / 18.0f;
                    const bool maj = (i % 3 == 0);
                    const bool isRed = (i <= 2 || i >= 16);
                    const Pt ray = polarRay (a);
                    const float len = (maj ? 7.5f : 3.8f) * sc;
                    line (origin + ray * (R - len), origin + ray * (R + 1.5f),
                          maj ? 2.0f : 1.1f, isRed ? redZone : tachInk.withAlpha (maj ? 0.85f : 0.45f));
                }
            }
            line ({ origin.x - R - 4.0f, origin.y }, { origin.x + R + 4.0f, origin.y }, 2.0f, tachInk.withAlpha (0.82f));

            // Live racing G-force soundfield + illuminated tachometer balance needle!
            SoundfieldStyle sf;
            sf.dotKind       = SoundfieldStyle::DotKind::streak;
            sf.pointerKind   = SoundfieldStyle::PointerKind::tachNeedle;
            sf.fanPeakAlpha  = 0.22f;
            sf.fanRmsAlpha   = 0.30f;
            sf.edgeWidth     = 1.95f;
            sf.drawHoldRim   = true;
            sf.gridTint      = tachInk.withAlpha (0.24f);
            sf.pointerCol    = tachInk;
            sf.pointerAccent = redZone;
            drawLiveSoundfield (origin, R - 4.0f * sc, sf);

            // Bottom cockpit digital G-FORCE / L-R balance bar
            if (! bare && botH > 0.0f)
            {
                const float by = pod.getBottom() - botH - 2.0f;
                const Box gbar (pod.getX() + 14.0f * sc, by + 2.0f, pod.getWidth() - 28.0f * sc, botH - 4.0f);
                quad (gbar, tachInk.withAlpha (0.14f));
                const float cx = gbar.getCentreX();
                const float bx = cx + anim.balance * (gbar.getWidth() * 0.46f);
                const float xMin = juce::jmin (cx, bx);
                quad ({ xMin, gbar.getY() + 1.0f, std::abs (bx - cx), gbar.getHeight() - 2.0f },
                      std::abs (anim.balance) > 0.68f ? redZone : pri);
                quad ({ cx - 1.0f, gbar.getY(), 2.0f, gbar.getHeight() }, tachInk.withAlpha (0.75f));
                if (guides)
                {
                    text5x7 ("L", gbar.getX() - 7.0f * sc, by + 2.0f, 3.4f * sc, 5.2f * sc, 1.0f, tachInk, 0);
                    text5x7 ("R", gbar.getRight() + 3.0f * sc, by + 2.0f, 3.4f * sc, 5.2f * sc, 1.0f, tachInk, 0);
                }
            }
        }

        // Dispatch across all 18 Y2Kmeter visual styles!
        void draw (int skinIndex) const
        {
            switch (skinIndex)
            {
                case  0: drawPixelClassic();  break;
                case  1: drawClassicDesktop(); break;
                case  2: drawLunaDesktop();   break;
                case  3: drawMirrorSilver();  break;
                case  4: drawLiquidMercury(); break;
                case  5: drawPaperWhite();    break;
                case  6: drawLiquidGlass();   break;
                case  7: drawNeonCyber();     break;
                case  8: drawCrtTerminal();   break;
                case  9: drawBlueberryMD();   break;
                case 10: drawMidnightVCD();   break;
                case 11: drawDolphinDeck();   break;
                case 12: drawPurikura();      break;
                case 13: drawBasementRave();  break;
                case 14: drawFlipPhone();     break;
                case 15: drawAirPop();        break;
                case 16: drawMiniDV();        break;
                case 17: drawRedline();       break;
                default: drawPixelClassic();  break;
            }
        }
    };

    inline void render (std::vector<float>& v, Box canvas, const AnimState& anim,
                        const std::vector<PolarPoint>& pts, float dotSize,
                        bool showRings, bool showLabels, int skinOverride = -1)
    {
        if (canvas.getWidth() <= 8.0f || canvas.getHeight() <= 8.0f)
            return;
        const int skin = (skinOverride >= 0 && skinOverride < 18) ? skinOverride : y2k::exclusive::index();
        PackageRenderer r { v, canvas, anim, pts, dotSize, showRings, showLabels };
        r.draw (skin);
    }
} // namespace y2k::exclusive::stereofield
