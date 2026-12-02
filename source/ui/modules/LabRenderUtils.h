#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "source/ui/GlDirectModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

// ==========================================================
// LabRenderUtils -- Shared geometry, clipping, palettes, pixel glyphs,
// and CPU-fallback rasterizer for experimental Y2KMeter modules.
//
// Design invariants:
//   - GL direct rendering has no glScissor; every primitive helper here
//     clips strictly to `clip` so geometry never bleeds into neighbors.
//   - All color helpers respect PinkXP::getSkinTokens(), dark/light
//     canvas polarity, dual-accent vivid interpolation, and chroma-key
//     / transparent backdrop modes.
//   - Pure ASCII header for cross-platform MSVC / macOS Clang safety.
// ==========================================================
namespace y2k::lab
{
    constexpr float kPi    = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;

    inline void pushVertex (std::vector<float>& v, float x, float y, juce::Colour c)
    {
        v.push_back (x);
        v.push_back (y);
        v.push_back (c.getFloatRed());
        v.push_back (c.getFloatGreen());
        v.push_back (c.getFloatBlue());
        v.push_back (c.getFloatAlpha());
    }

    inline void pushVertexRgba (std::vector<float>& v, float x, float y,
                                float r, float g, float b, float a)
    {
        v.push_back (x);
        v.push_back (y);
        v.push_back (r);
        v.push_back (g);
        v.push_back (b);
        v.push_back (a);
    }

    // Liang-Barsky segment clipping against axis-aligned rectangle.
    inline bool clipSegmentToRect (float& x0, float& y0, float& x1, float& y1,
                                   juce::Rectangle<float> r) noexcept
    {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        float t0 = 0.0f;
        float t1 = 1.0f;

        auto clipTest = [&t0, &t1] (float p, float q) noexcept -> bool
        {
            if (std::abs (p) < 1e-7f)
                return q >= 0.0f;
            const float u = q / p;
            if (p < 0.0f)
            {
                if (u > t1) return false;
                if (u > t0) t0 = u;
            }
            else
            {
                if (u < t0) return false;
                if (u < t1) t1 = u;
            }
            return true;
        };

        if (! clipTest (-dx, x0 - r.getX()))      return false;
        if (! clipTest ( dx, r.getRight() - x0))  return false;
        if (! clipTest (-dy, y0 - r.getY()))      return false;
        if (! clipTest ( dy, r.getBottom() - y0)) return false;

        const float nx0 = x0 + t0 * dx;
        const float ny0 = y0 + t0 * dy;
        const float nx1 = x0 + t1 * dx;
        const float ny1 = y0 + t1 * dy;
        x0 = nx0; y0 = ny0;
        x1 = nx1; y1 = ny1;
        return true;
    }

    inline void appendClippedQuad (std::vector<float>& v,
                                   juce::Rectangle<float> rect,
                                   juce::Rectangle<float> clip,
                                   juce::Colour c)
    {
        if (c.getFloatAlpha() <= 0.002f)
            return;
        auto clipped = rect.getIntersection (clip);
        if (clipped.getWidth() <= 0.05f || clipped.getHeight() <= 0.05f)
            return;
        GlDirectModuleBase::appendQuad (v, clipped, c);
    }

    inline void appendClippedGradQuadV (std::vector<float>& v,
                                        juce::Rectangle<float> rect,
                                        juce::Rectangle<float> clip,
                                        juce::Colour topCol,
                                        juce::Colour botCol)
    {
        auto clipped = rect.getIntersection (clip);
        if (clipped.getWidth() <= 0.05f || clipped.getHeight() <= 0.05f)
            return;
        const float h = juce::jmax (1e-4f, rect.getHeight());
        const float tTop = juce::jlimit (0.0f, 1.0f, (clipped.getY() - rect.getY()) / h);
        const float tBot = juce::jlimit (0.0f, 1.0f, (clipped.getBottom() - rect.getY()) / h);
        const auto cT = topCol.interpolatedWith (botCol, tTop);
        const auto cB = topCol.interpolatedWith (botCol, tBot);
        const float x0 = clipped.getX(), x1 = clipped.getRight();
        const float y0 = clipped.getY(), y1 = clipped.getBottom();
        pushVertex (v, x0, y0, cT);
        pushVertex (v, x1, y0, cT);
        pushVertex (v, x1, y1, cB);
        pushVertex (v, x0, y0, cT);
        pushVertex (v, x1, y1, cB);
        pushVertex (v, x0, y1, cB);
    }

    inline void appendClippedGradQuadH (std::vector<float>& v,
                                        juce::Rectangle<float> rect,
                                        juce::Rectangle<float> clip,
                                        juce::Colour leftCol,
                                        juce::Colour rightCol)
    {
        auto clipped = rect.getIntersection (clip);
        if (clipped.getWidth() <= 0.05f || clipped.getHeight() <= 0.05f)
            return;
        const float w = juce::jmax (1e-4f, rect.getWidth());
        const float tL = juce::jlimit (0.0f, 1.0f, (clipped.getX() - rect.getX()) / w);
        const float tR = juce::jlimit (0.0f, 1.0f, (clipped.getRight() - rect.getX()) / w);
        const auto cL = leftCol.interpolatedWith (rightCol, tL);
        const auto cR = leftCol.interpolatedWith (rightCol, tR);
        const float x0 = clipped.getX(), x1 = clipped.getRight();
        const float y0 = clipped.getY(), y1 = clipped.getBottom();
        pushVertex (v, x0, y0, cL);
        pushVertex (v, x1, y0, cR);
        pushVertex (v, x1, y1, cR);
        pushVertex (v, x0, y0, cL);
        pushVertex (v, x1, y1, cR);
        pushVertex (v, x0, y1, cL);
    }

    // Sutherland-Hodgman clip of a per-vertex colored triangle against clip rect.
    struct ColorVert
    {
        float x, y, r, g, b, a;
    };

    inline ColorVert makeColorVert (float x, float y, juce::Colour c) noexcept
    {
        return { x, y, c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), c.getFloatAlpha() };
    }

    inline void appendClippedTri (std::vector<float>& v,
                                  const ColorVert& a,
                                  const ColorVert& b,
                                  const ColorVert& c,
                                  juce::Rectangle<float> clip)
    {
        const float minX = clip.getX(), maxX = clip.getRight();
        const float minY = clip.getY(), maxY = clip.getBottom();

        // Fast trivial reject
        if ((a.x < minX && b.x < minX && c.x < minX) || (a.x > maxX && b.x > maxX && c.x > maxX)
            || (a.y < minY && b.y < minY && c.y < minY) || (a.y > maxY && b.y > maxY && c.y > maxY))
            return;

        // Fast trivial accept
        if (a.x >= minX && a.x <= maxX && b.x >= minX && b.x <= maxX && c.x >= minX && c.x <= maxX
            && a.y >= minY && a.y <= maxY && b.y >= minY && b.y <= maxY && c.y >= minY && c.y <= maxY)
        {
            pushVertexRgba (v, a.x, a.y, a.r, a.g, a.b, a.a);
            pushVertexRgba (v, b.x, b.y, b.r, b.g, b.b, b.a);
            pushVertexRgba (v, c.x, c.y, c.r, c.g, c.b, c.a);
            return;
        }

        ColorVert bufA[10];
        ColorVert bufB[10];
        bufA[0] = a; bufA[1] = b; bufA[2] = c;
        int count = 3;

        auto clipPlane = [] (const ColorVert* in, int inCount, ColorVert* out,
                             auto insideFn, auto distFn) noexcept -> int
        {
            if (inCount <= 0) return 0;
            int outCount = 0;
            ColorVert prev = in[inCount - 1];
            bool prevIn = insideFn (prev);
            for (int i = 0; i < inCount; ++i)
            {
                const ColorVert cur = in[i];
                const bool curIn = insideFn (cur);
                if (curIn != prevIn)
                {
                    const float d0 = distFn (prev);
                    const float d1 = distFn (cur);
                    const float denom = d0 - d1;
                    const float t = (std::abs (denom) > 1e-7f) ? juce::jlimit (0.0f, 1.0f, d0 / denom) : 0.5f;
                    if (outCount < 10)
                    {
                        out[outCount++] = {
                            prev.x + (cur.x - prev.x) * t,
                            prev.y + (cur.y - prev.y) * t,
                            prev.r + (cur.r - prev.r) * t,
                            prev.g + (cur.g - prev.g) * t,
                            prev.b + (cur.b - prev.b) * t,
                            prev.a + (cur.a - prev.a) * t
                        };
                    }
                }
                if (curIn && outCount < 10)
                    out[outCount++] = cur;
                prev = cur;
                prevIn = curIn;
            }
            return outCount;
        };

        count = clipPlane (bufA, count, bufB,
                           [minX] (const ColorVert& p) noexcept { return p.x >= minX; },
                           [minX] (const ColorVert& p) noexcept { return p.x - minX; });
        count = clipPlane (bufB, count, bufA,
                           [maxX] (const ColorVert& p) noexcept { return p.x <= maxX; },
                           [maxX] (const ColorVert& p) noexcept { return maxX - p.x; });
        count = clipPlane (bufA, count, bufB,
                           [minY] (const ColorVert& p) noexcept { return p.y >= minY; },
                           [minY] (const ColorVert& p) noexcept { return p.y - minY; });
        count = clipPlane (bufB, count, bufA,
                           [maxY] (const ColorVert& p) noexcept { return p.y <= maxY; },
                           [maxY] (const ColorVert& p) noexcept { return maxY - p.y; });

        if (count < 3)
            return;

        for (int i = 1; i + 1 < count; ++i)
        {
            pushVertexRgba (v, bufA[0].x,   bufA[0].y,   bufA[0].r,   bufA[0].g,   bufA[0].b,   bufA[0].a);
            pushVertexRgba (v, bufA[i].x,   bufA[i].y,   bufA[i].r,   bufA[i].g,   bufA[i].b,   bufA[i].a);
            pushVertexRgba (v, bufA[i+1].x, bufA[i+1].y, bufA[i+1].r, bufA[i+1].g, bufA[i+1].b, bufA[i+1].a);
        }
    }

    inline void appendClippedLine (std::vector<float>& v,
                                   float x0, float y0, float x1, float y1,
                                   float halfWidth,
                                   juce::Colour c,
                                   juce::Rectangle<float> clip)
    {
        if (c.getFloatAlpha() <= 0.002f || halfWidth <= 0.01f)
            return;
        auto inner = clip.reduced (juce::jmin (halfWidth * 0.5f, 2.0f));
        if (inner.getWidth() <= 1.0f || inner.getHeight() <= 1.0f)
            inner = clip;
        if (! clipSegmentToRect (x0, y0, x1, y1, inner))
            return;
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len = std::hypot (dx, dy);
        if (len < 0.05f)
            return;
        const float nx = (-dy / len) * halfWidth;
        const float ny = ( dx / len) * halfWidth;
        const auto v0 = makeColorVert (x0 + nx, y0 + ny, c);
        const auto v1 = makeColorVert (x1 + nx, y1 + ny, c);
        const auto v2 = makeColorVert (x1 - nx, y1 - ny, c);
        const auto v3 = makeColorVert (x0 - nx, y0 - ny, c);
        appendClippedTri (v, v0, v1, v2, clip);
        appendClippedTri (v, v0, v2, v3, clip);
    }

    // Skin-aware line: emits outer glow in Neon/CRT, sharp clean stroke in Pixel XP/Modern.
    inline void appendSkinLine (std::vector<float>& v,
                                float x0, float y0, float x1, float y1,
                                float halfWidth,
                                juce::Colour c,
                                juce::Rectangle<float> clip,
                                bool allowGlow = true)
    {
        const auto& tokens = PinkXP::getSkinTokens();
        const float hw = halfWidth * tokens.strokeWidthScale;
        if (allowGlow && tokens.strokeGlowPass && ! PinkXP::isGreenScreenBackdrop() && tokens.strokeGlowAlpha > 0.0f)
        {
            appendClippedLine (v, x0, y0, x1, y1,
                               hw * juce::jmax (1.6f, tokens.strokeGlowWidthMul),
                               c.withMultipliedAlpha (tokens.strokeGlowAlpha * 0.72f), clip);
        }
        appendClippedLine (v, x0, y0, x1, y1, hw, c, clip);
    }

    inline void appendClippedBorder (std::vector<float>& v,
                                     juce::Rectangle<float> rect,
                                     float thickness,
                                     juce::Colour c,
                                     juce::Rectangle<float> clip)
    {
        const float t = juce::jmax (0.5f, thickness);
        appendClippedQuad (v, { rect.getX(), rect.getY(), rect.getWidth(), t }, clip, c);
        appendClippedQuad (v, { rect.getX(), rect.getBottom() - t, rect.getWidth(), t }, clip, c);
        appendClippedQuad (v, { rect.getX(), rect.getY() + t, t, juce::jmax (0.0f, rect.getHeight() - t * 2.0f) }, clip, c);
        appendClippedQuad (v, { rect.getRight() - t, rect.getY() + t, t, juce::jmax (0.0f, rect.getHeight() - t * 2.0f) }, clip, c);
    }

    inline void appendClippedDisc (std::vector<float>& v,
                                   float cx, float cy, float radius,
                                   juce::Colour c,
                                   juce::Rectangle<float> clip,
                                   int segments = 16)
    {
        if (radius <= 0.1f || c.getFloatAlpha() <= 0.002f)
            return;
        if (cx + radius < clip.getX() || cx - radius > clip.getRight()
            || cy + radius < clip.getY() || cy - radius > clip.getBottom())
            return;
        const int segs = juce::jlimit (6, 48, segments);
        const auto center = makeColorVert (cx, cy, c);
        const float step = kTwoPi / (float) segs;
        for (int i = 0; i < segs; ++i)
        {
            const float a0 = (float) i * step;
            const float a1 = (float) (i + 1) * step;
            const auto p0 = makeColorVert (cx + std::cos (a0) * radius, cy + std::sin (a0) * radius, c);
            const auto p1 = makeColorVert (cx + std::cos (a1) * radius, cy + std::sin (a1) * radius, c);
            appendClippedTri (v, center, p0, p1, clip);
        }
    }

    // Annular sector / ring arc (angles in radians, standard math: 0 = right, +CCW or screen +CW).
    inline void appendClippedRingArc (std::vector<float>& v,
                                      float cx, float cy,
                                      float rInner, float rOuter,
                                      float aStart, float aEnd,
                                      int segments,
                                      juce::Colour colInner,
                                      juce::Colour colOuter,
                                      juce::Rectangle<float> clip)
    {
        if (rOuter <= rInner + 0.05f || segments <= 0)
            return;
        if (cx + rOuter < clip.getX() || cx - rOuter > clip.getRight()
            || cy + rOuter < clip.getY() || cy - rOuter > clip.getBottom())
            return;
        const float da = (aEnd - aStart) / (float) segments;
        for (int i = 0; i < segments; ++i)
        {
            const float a0 = aStart + da * (float) i;
            const float a1 = aStart + da * (float) (i + 1);
            const float c0 = std::cos (a0), s0 = std::sin (a0);
            const float c1 = std::cos (a1), s1 = std::sin (a1);
            const auto in0  = makeColorVert (cx + c0 * rInner, cy + s0 * rInner, colInner);
            const auto out0 = makeColorVert (cx + c0 * rOuter, cy + s0 * rOuter, colOuter);
            const auto out1 = makeColorVert (cx + c1 * rOuter, cy + s1 * rOuter, colOuter);
            const auto in1  = makeColorVert (cx + c1 * rInner, cy + s1 * rInner, colInner);
            appendClippedTri (v, in0, out0, out1, clip);
            appendClippedTri (v, in0, out1, in1, clip);
        }
    }

    inline void appendClippedCircleOutline (std::vector<float>& v,
                                            float cx, float cy, float radius,
                                            float thickness,
                                            juce::Colour col,
                                            juce::Rectangle<float> clip,
                                            int segments = 48)
    {
        const float halfT = juce::jmax (0.4f, thickness * 0.5f);
        appendClippedRingArc (v, cx, cy, juce::jmax (0.0f, radius - halfT), radius + halfT,
                              0.0f, kTwoPi, segments, col, col, clip);
    }

    // ----------------------------------------------------------
    // Color & Palette Helpers
    // ----------------------------------------------------------
    inline bool isDarkCanvas() noexcept
    {
        return PinkXP::content.getPerceivedBrightness() < 0.5f;
    }

    inline juce::Colour primaryAccent() noexcept
    {
        const bool dark = isDarkCanvas();
        return PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, dark ? 3.2f : 2.6f);
    }

    inline juce::Colour secondaryAccent() noexcept
    {
        const bool dark = isDarkCanvas();
        return PinkXP::Craft::secondaryAccentOn (PinkXP::content,
                                                 PinkXP::chartRamp[dark ? 3 : 6],
                                                 dark ? 3.0f : 2.4f);
    }

    // 12-semitone chromatic pitch color (C=0 .. B=11), vibrant and readable on dark or light canvas.
    inline juce::Colour pitchClassColour (int pc, float intensity = 1.0f) noexcept
    {
        const int idx = ((pc % 12) + 12) % 12;
        static constexpr juce::uint32 kPitchRgb[12] = {
            0xFFFF3366u, // C  - Hot Rose
            0xFFFF6633u, // C# - Vermilion
            0xFFFFAA00u, // D  - Amber
            0xFFD4FF00u, // D# - Acid Lime
            0xFF28EE66u, // E  - Emerald
            0xFF00F0B8u, // F  - Mint Cyan
            0xFF00D4FFu, // F# - Electric Cyan
            0xFF3388FFu, // G  - Cobalt
            0xFF7755FFu, // G# - Electric Indigo
            0xFFBB44FFu, // A  - Cyber Violet
            0xFFFF33CCu, // A# - Neon Magenta
            0xFFFF2288u  // B  - Crimson Pink
        };
        auto c = juce::Colour (kPitchRgb[idx]);
        if (! isDarkCanvas())
            c = c.withMultipliedBrightness (0.76f).withMultipliedSaturation (1.05f);
        return c.withMultipliedAlpha (juce::jlimit (0.0f, 1.0f, intensity));
    }

    // Universal studio ramp:
    //   0 = Theme, 1 = Dual Accent, 2 = Magma/Heat, 3 = Ice/Cyber, 4 = Phosphor Green, 5 = Amber CRT, 6 = GameBoy
    inline juce::Colour sampleStudioColour (int mode, float t, float alpha = 1.0f) noexcept
    {
        const float u = juce::jlimit (0.0f, 1.0f, t);
        juce::Colour c;
        switch (mode)
        {
            case 0: // Theme
            {
                const bool dark = isDarkCanvas();
                const float mapped = dark ? (0.18f + u * 0.82f) : (0.85f - u * 0.65f);
                c = PinkXP::sampleChartRamp (juce::jlimit (0.0f, 1.0f, mapped));
                break;
            }
            case 1: // Dual Accent Vivid
            {
                const auto a = primaryAccent();
                const auto b = secondaryAccent();
                c = PinkXP::Craft::interpolateVivid (a, b, u);
                if (u > 0.78f && isDarkCanvas())
                    c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.78f) * 2.2f);
                break;
            }
            case 2: // Heat / Magma
            {
                static constexpr juce::uint32 kStops[5] = {
                    0xFF140826u, 0xFF7B1659u, 0xFFE63946u, 0xFFFF9F1Cu, 0xFFFFF6B3u
                };
                const float pos = u * 4.0f;
                const int i = juce::jlimit (0, 3, (int) pos);
                c = juce::Colour (kStops[i]).interpolatedWith (juce::Colour (kStops[i + 1]), pos - (float) i);
                break;
            }
            case 3: // Ice / Cyber
            {
                static constexpr juce::uint32 kStops[5] = {
                    0xFF0A1026u, 0xFF1F3B99u, 0xFF00B4D8u, 0xFF72EFDDu, 0xFFEFFFFFu
                };
                const float pos = u * 4.0f;
                const int i = juce::jlimit (0, 3, (int) pos);
                c = juce::Colour (kStops[i]).interpolatedWith (juce::Colour (kStops[i + 1]), pos - (float) i);
                break;
            }
            case 4: // Phosphor Green
            {
                c = juce::Colour (0xFF072410u).interpolatedWith (juce::Colour (0xFF39FF64u), u);
                if (u > 0.82f)
                    c = c.interpolatedWith (juce::Colour (0xFFD8FFE4u), (u - 0.82f) / 0.18f);
                break;
            }
            case 5: // Amber Terminal
            {
                c = juce::Colour (0xFF281203u).interpolatedWith (juce::Colour (0xFFFFA812u), u);
                if (u > 0.82f)
                    c = c.interpolatedWith (juce::Colour (0xFFFFF0C4u), (u - 0.82f) / 0.18f);
                break;
            }
            case 6: // GameBoy 4-Tone DMG
            {
                static constexpr juce::uint32 kGb[4] = { 0xFF0F380Fu, 0xFF306230u, 0xFF8BAC0Fu, 0xFF9BBC0Fu };
                const int i = juce::jlimit (0, 3, (int) std::floor (u * 3.999f));
                c = juce::Colour (kGb[i]);
                break;
            }
            default:
                c = primaryAccent();
                break;
        }
        return c.withMultipliedAlpha (juce::jlimit (0.0f, 1.0f, alpha));
    }

    // ----------------------------------------------------------
    // Compact 5x7 Pixel-Art Glyph Table (0-9, A-Z, cyber runes)
    // Each glyph is 7 rows of 5-bit patterns (bit 4 = leftmost pixel).
    // ----------------------------------------------------------
    inline const std::array<uint8_t, 7>& glyph5x7ForIndex (int idx) noexcept
    {
        static constexpr std::array<std::array<uint8_t, 7>, 48> kGlyphs = {{
            // 0..9
            { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, // 0
            { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, // 1
            { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F }, // 2
            { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E }, // 3
            { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, // 4
            { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E }, // 5
            { 0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E }, // 6
            { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, // 7
            { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, // 8
            { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C }, // 9
            // 10..35: A..Z
            { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, // A
            { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E }, // B
            { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E }, // C
            { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E }, // D
            { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F }, // E
            { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 }, // F
            { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F }, // G
            { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, // H
            { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, // I
            { 0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C }, // J
            { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 }, // K
            { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F }, // L
            { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 }, // M
            { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 }, // N
            { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, // O
            { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, // P
            { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D }, // Q
            { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 }, // R
            { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E }, // S
            { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, // T
            { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, // U
            { 0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04 }, // V
            { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 }, // W
            { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 }, // X
            { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 }, // Y
            { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F }, // Z
            // 36..47: Cyber / Katakana-inspired / Audio Runes
            { 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00, 0x1F }, // 36: +_
            { 0x1F, 0x01, 0x0E, 0x04, 0x04, 0x08, 0x10 }, // 37: rune 1
            { 0x1F, 0x02, 0x04, 0x1F, 0x04, 0x08, 0x10 }, // 38: rune 2
            { 0x04, 0x1F, 0x04, 0x0E, 0x15, 0x04, 0x04 }, // 39: rune 3
            { 0x15, 0x0A, 0x1F, 0x0A, 0x15, 0x0A, 0x15 }, // 40: mesh
            { 0x0E, 0x1F, 0x15, 0x1F, 0x0E, 0x04, 0x0E }, // 41: skull/eye
            { 0x04, 0x0E, 0x1F, 0x0E, 0x04, 0x00, 0x04 }, // 42: diamond
            { 0x00, 0x0A, 0x1F, 0x1F, 0x0E, 0x04, 0x00 }, // 43: heart
            { 0x1F, 0x15, 0x15, 0x1F, 0x00, 0x1F, 0x00 }, // 44: block rune
            { 0x01, 0x02, 0x04, 0x08, 0x10, 0x08, 0x04 }, // 45: chevron
            { 0x10, 0x18, 0x1C, 0x1E, 0x1C, 0x18, 0x10 }, // 46: play arrow
            { 0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00 }  // 47: sharp #
        }};
        const int safe = ((idx % 48) + 48) % 48;
        return kGlyphs[(size_t) safe];
    }

    inline int glyphIndexForChar (char ch) noexcept
    {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'A' && ch <= 'Z') return 10 + (ch - 'A');
        if (ch >= 'a' && ch <= 'z') return 10 + (ch - 'a');
        if (ch == '#') return 47;
        if (ch == '+') return 36;
        return 42;
    }

    inline void appendBitmapGlyph (std::vector<float>& v,
                                   int glyphIdx,
                                   juce::Rectangle<float> cell,
                                   juce::Colour col,
                                   juce::Rectangle<float> clip)
    {
        if (col.getFloatAlpha() <= 0.005f)
            return;
        const auto& rows = glyph5x7ForIndex (glyphIdx);
        const float pxW = cell.getWidth() / 5.0f;
        const float pxH = cell.getHeight() / 7.0f;
        if (pxW < 0.4f || pxH < 0.4f)
            return;
        for (int r = 0; r < 7; ++r)
        {
            const uint8_t bits = rows[(size_t) r];
            if (bits == 0) continue;
            // Merge horizontal runs for fewer vertices
            int c = 0;
            while (c < 5)
            {
                if ((bits & (1u << (4 - c))) == 0) { ++c; continue; }
                int cEnd = c + 1;
                while (cEnd < 5 && (bits & (1u << (4 - cEnd))) != 0)
                    ++cEnd;
                appendClippedQuad (v,
                                   { cell.getX() + (float) c * pxW,
                                     cell.getY() + (float) r * pxH,
                                     (float) (cEnd - c) * pxW,
                                     pxH },
                                   clip, col);
                c = cEnd;
            }
        }
    }

    // ----------------------------------------------------------
    // Shared CPU Fallback Rasterizer for VertexStream
    // Ensures 100% visual parity in hover previews & software fallback.
    // ----------------------------------------------------------
    inline void fillLegacyPanelCollar (juce::Graphics& g,
                                       const ModulePanel& panel,
                                       juce::Rectangle<int> contentBounds,
                                       juce::Rectangle<int> canvas)
    {
        if (PinkXP::isTransparentBackdrop())
        {
            if (PinkXP::isChromaRevealed (panel))
            {
                juce::Graphics::ScopedSaveState ss (g);
                g.excludeClipRegion (canvas);
                g.setColour (PinkXP::Craft::panelSurfaceColour());
                g.fillRect (contentBounds);
            }
        }
        else
        {
            const juce::Colour backdrop = PinkXP::isGreenScreenBackdrop()
                                              ? PinkXP::chromaKeyGreen()
                                              : PinkXP::Craft::panelSurfaceColour();
            g.setColour (backdrop);
            g.fillRect (contentBounds);
        }
    }

    inline void paintVertexStreamCpu (juce::Graphics& g,
                                      const GlDirectModuleBase::VertexStream& stream,
                                      juce::Rectangle<int> clip)
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (clip);

        const auto& verts = stream.vertices;
        const int totalVerts = (int) (verts.size() / 6);

        auto drawRange = [&] (int startVert, int countVert, GlDirectModuleBase::Primitive prim)
        {
            const int endVert = juce::jmin (totalVerts, startVert + countVert);
            if (prim == GlDirectModuleBase::Primitive::Lines)
            {
                for (int i = startVert; i + 1 < endVert; i += 2)
                {
                    const size_t b0 = (size_t) i * 6;
                    const size_t b1 = (size_t) (i + 1) * 6;
                    const auto col = juce::Colour::fromFloatRGBA (
                        verts[b0 + 2], verts[b0 + 3], verts[b0 + 4], verts[b0 + 5]);
                    g.setColour (col);
                    g.drawLine (verts[b0], verts[b0 + 1], verts[b1], verts[b1 + 1], 1.2f);
                }
                return;
            }

            // Triangles: coalesce axis-aligned rectangle pairs (6 verts = 2 tris) into fast fillRect
            int i = startVert;
            while (i + 2 < endVert)
            {
                const size_t b0 = (size_t) i * 6;
                const size_t b1 = (size_t) (i + 1) * 6;
                const size_t b2 = (size_t) (i + 2) * 6;

                // Fast check for standard appendQuad pair (v0=TL, v1=TR, v2=BR, v3=TL, v4=BR, v5=BL)
                if (i + 5 < endVert)
                {
                    const size_t b3 = (size_t) (i + 3) * 6;
                    const size_t b4 = (size_t) (i + 4) * 6;
                    const size_t b5 = (size_t) (i + 5) * 6;
                    if (std::abs (verts[b0] - verts[b3]) < 0.01f
                        && std::abs (verts[b0 + 1] - verts[b3 + 1]) < 0.01f
                        && std::abs (verts[b2] - verts[b4]) < 0.01f
                        && std::abs (verts[b2 + 1] - verts[b4 + 1]) < 0.01f
                        && std::abs (verts[b0 + 1] - verts[b1 + 1]) < 0.01f
                        && std::abs (verts[b0] - verts[b5]) < 0.01f
                        && std::abs (verts[b1] - verts[b2]) < 0.01f
                        && std::abs (verts[b2 + 1] - verts[b5 + 1]) < 0.01f)
                    {
                        const float rAvg = 0.5f * (verts[b0 + 2] + verts[b2 + 2]);
                        const float gAvg = 0.5f * (verts[b0 + 3] + verts[b2 + 3]);
                        const float bAvg = 0.5f * (verts[b0 + 4] + verts[b2 + 4]);
                        const float aAvg = 0.5f * (verts[b0 + 5] + verts[b2 + 5]);
                        if (aAvg > 0.002f)
                        {
                            const float xL = juce::jmin (verts[b0], verts[b1]);
                            const float xR = juce::jmax (verts[b0], verts[b1]);
                            const float yT = juce::jmin (verts[b0 + 1], verts[b2 + 1]);
                            const float yB = juce::jmax (verts[b0 + 1], verts[b2 + 1]);
                            g.setColour (juce::Colour::fromFloatRGBA (rAvg, gAvg, bAvg, aAvg));
                            g.fillRect (juce::Rectangle<float> (xL, yT, xR - xL, yB - yT));
                        }
                        i += 6;
                        continue;
                    }
                }

                const float rAvg = (verts[b0 + 2] + verts[b1 + 2] + verts[b2 + 2]) / 3.0f;
                const float gAvg = (verts[b0 + 3] + verts[b1 + 3] + verts[b2 + 3]) / 3.0f;
                const float bAvg = (verts[b0 + 4] + verts[b1 + 4] + verts[b2 + 4]) / 3.0f;
                const float aAvg = (verts[b0 + 5] + verts[b1 + 5] + verts[b2 + 5]) / 3.0f;
                if (aAvg > 0.002f)
                {
                    juce::Path p;
                    p.addTriangle (verts[b0], verts[b0 + 1],
                                   verts[b1], verts[b1 + 1],
                                   verts[b2], verts[b2 + 1]);
                    g.setColour (juce::Colour::fromFloatRGBA (rAvg, gAvg, bAvg, aAvg));
                    g.fillPath (p);
                }
                i += 3;
            }
        };

        if (stream.segments.empty())
        {
            drawRange (0, totalVerts, GlDirectModuleBase::Primitive::Triangles);
        }
        else
        {
            for (const auto& seg : stream.segments)
                drawRange (seg.offset, seg.count, seg.primitive);
        }
    }
} // namespace y2k::lab
