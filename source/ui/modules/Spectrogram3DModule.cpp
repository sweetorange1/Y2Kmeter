#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"
#include <juce_opengl/juce_opengl.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace
{
    inline y2k::palette::PaletteId spec3dToPaletteId (int mode) noexcept
    {
        switch (mode)
        {
            case 8:  return y2k::palette::PaletteId::dualAccent;
            case 9:  return y2k::palette::PaletteId::miniMeter;
            case 1:  return y2k::palette::PaletteId::heat;
            case 2:  return y2k::palette::PaletteId::mono;
            case 10:  return y2k::palette::PaletteId::rainbow;
            case 3:  return y2k::palette::PaletteId::ice;
            case 4:  return y2k::palette::PaletteId::magma;
            case 5:  return y2k::palette::PaletteId::inferno;
            case 6:  return y2k::palette::PaletteId::plasma;
            case 7:  return y2k::palette::PaletteId::viridis;
            case 0:
            default: return y2k::palette::PaletteId::theme;
        }
    }

    inline int spec3dFromPaletteId (y2k::palette::PaletteId p) noexcept
    {
        switch (p)
        {
            case y2k::palette::PaletteId::dualAccent: return 8;
            case y2k::palette::PaletteId::miniMeter:  return 9;
            case y2k::palette::PaletteId::heat:       return 1;
            case y2k::palette::PaletteId::mono:       return 2;
            case y2k::palette::PaletteId::rainbow:       return 10;
            case y2k::palette::PaletteId::ice:        return 3;
            case y2k::palette::PaletteId::magma:      return 4;
            case y2k::palette::PaletteId::inferno:    return 5;
            case y2k::palette::PaletteId::plasma:     return 6;
            case y2k::palette::PaletteId::viridis:    return 7;
            default:                                  return 0;
        }
    }

    struct RidgeStyle
    {
        juce::Colour colour;
        float        baseAlpha = 0.0f;
        float        cpuWidth  = 0.6f;
    };

    inline RidgeStyle resolveRidgeStyle (const PinkXP::SkinTokens& tokens,
                                         bool showRidges,
                                         bool darkScene,
                                         int colourMode = 0) noexcept
    {
        if (! showRidges)
            return { juce::Colours::white, 0.0f, 0.0f };

        const bool isDual = (colourMode == 8);
        const auto dualCrest = isDual
                                   ? (darkScene
                                          ? PinkXP::Craft::adaptiveNeonCore (
                                                y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.8f), 0.36f)
                                          : PinkXP::Craft::readableAccentOn (
                                                y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.8f),
                                                PinkXP::content, 3.2f))
                                   : juce::Colours::transparentBlack;

        const juce::Colour darkCrest   = isDual ? dualCrest : PinkXP::chartRamp[7].interpolatedWith (juce::Colours::white, 0.50f);
        const juce::Colour lightCrest  = isDual ? dualCrest : PinkXP::pink700.interpolatedWith (PinkXP::ink, 0.50f);
        const juce::Colour neonGlow    = isDual ? dualCrest : PinkXP::sel.interpolatedWith (juce::Colours::white, 0.42f);
        const juce::Colour crtPhosphor = isDual ? dualCrest : PinkXP::sel.interpolatedWith (juce::Colours::white, 0.34f);
        const juce::Colour glassCrest  = isDual ? dualCrest
                                                : (darkScene
                                                       ? PinkXP::chartRamp[7].interpolatedWith (juce::Colours::white, 0.58f)
                                                       : PinkXP::pink700.interpolatedWith (PinkXP::ink, 0.45f));
        const juce::Colour chromeCrest = isDual ? dualCrest
                                                : (darkScene
                                                       ? PinkXP::hl.interpolatedWith (juce::Colours::white, 0.62f)
                                                       : PinkXP::dark.interpolatedWith (PinkXP::ink, 0.55f));

        const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
        const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
        const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
        const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);

        if (tokens.isChromaKey)
        {
            const juce::Colour col = isNeon   ? neonGlow
                                   : isCrt    ? crtPhosphor
                                   : isGlass  ? glassCrest
                                   : isChrome ? chromeCrest
                                              : (darkScene ? darkCrest : lightCrest);
            return { col, 0.38f, 1.15f };
        }

        if (isNeon)   return { neonGlow,   0.68f, 1.35f * tokens.strokeWidthScale };
        if (isCrt)    return { crtPhosphor, 0.62f, 1.30f * tokens.strokeWidthScale };
        if (isGlass)  return { glassCrest, darkScene ? 0.52f : 0.48f, 1.20f * tokens.strokeWidthScale };
        if (isChrome) return { chromeCrest, darkScene ? 0.56f : 0.52f, 1.22f * tokens.strokeWidthScale };

        return { darkScene ? darkCrest : lightCrest, darkScene ? 0.58f : 0.54f, 1.25f };
    }

    struct RgbaF
    {
        float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;

        static inline RgbaF from (juce::Colour c) noexcept
        {
            return { c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), c.getFloatAlpha() };
        }

        static inline RgbaF from (juce::Colour c, float alphaOverride) noexcept
        {
            return { c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), juce::jlimit (0.0f, 1.0f, alphaOverride) };
        }

        inline RgbaF withAlpha (float na) const noexcept
        {
            return { r, g, b, juce::jlimit (0.0f, 1.0f, na) };
        }

        inline RgbaF mulAlpha (float k) const noexcept
        {
            return { r, g, b, juce::jlimit (0.0f, 1.0f, a * k) };
        }

        inline RgbaF mixWhite (float w) const noexcept
        {
            const float m = juce::jlimit (0.0f, 1.0f, w);
            return { r + (1.0f - r) * m, g + (1.0f - g) * m, b + (1.0f - b) * m, a };
        }

        inline RgbaF scaleRgb (float k) const noexcept
        {
            return { juce::jlimit (0.0f, 1.0f, r * k),
                     juce::jlimit (0.0f, 1.0f, g * k),
                     juce::jlimit (0.0f, 1.0f, b * k),
                     a };
        }

        inline RgbaF mixRgb (const RgbaF& target, float t) const noexcept
        {
            const float m = juce::jlimit (0.0f, 1.0f, t);
            return { r + (target.r - r) * m,
                     g + (target.g - g) * m,
                     b + (target.b - b) * m,
                     a };
        }

        inline RgbaF lerp (const RgbaF& target, float t) const noexcept
        {
            const float m = juce::jlimit (0.0f, 1.0f, t);
            return { r + (target.r - r) * m,
                     g + (target.g - g) * m,
                     b + (target.b - b) * m,
                     a + (target.a - a) * m };
        }
    };

    enum class CraftSkin : int
    {
        pinkXP = 0, // 像素复古：8-Bit / Win98 像素 CAD / 阶梯量化 / 像素十字星
        chrome = 1, // 千禧金属：液态水银 / 斜坡金属高光 / 镜面铆钉与倒角
        modern = 2, // 现代简约：演播室精密细线 / 极简建筑柱列
        glass  = 3, // 玻璃：磨砂折射雪纺 / 半透水晶山体 / 空心玻璃气泡 / 地面焦散
        neon   = 4, // 霓虹赛博：双通道激光灯管 / 赛博都市天际线 / 激光垂针与离子尾迹
        crt    = 5  // CRT 终端：矢量示波器磷光束 / 雷达等高线 / 镂空准星线框 / VFD 悬浮峰帽
    };

    inline CraftSkin resolveCraftSkin (const PinkXP::SkinTokens& tokens) noexcept
    {
        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome: return CraftSkin::chrome;
            case PinkXP::FrameStyle::modernStudio:   return CraftSkin::modern;
            case PinkXP::FrameStyle::frostedGlass:   return CraftSkin::glass;
            case PinkXP::FrameStyle::neonTube:       return CraftSkin::neon;
            case PinkXP::FrameStyle::crtPhosphor:    return CraftSkin::crt;
            case PinkXP::FrameStyle::pixelBevel:     return CraftSkin::pinkXP;
            case PinkXP::FrameStyle::chromaNone:
            default:
            {
                switch (PinkXP::skinFromInt ((int) PinkXP::getCurrentSkin()))
                {
                    case PinkXP::SkinId::chrome: return CraftSkin::chrome;
                    case PinkXP::SkinId::modern: return CraftSkin::modern;
                    case PinkXP::SkinId::glass:  return CraftSkin::glass;
                    case PinkXP::SkinId::neon:   return CraftSkin::neon;
                    case PinkXP::SkinId::crt:    return CraftSkin::crt;
                    default:                     return CraftSkin::pinkXP;
                }
            }
        }
    }

    struct SkinCraftProfile
    {
        CraftSkin    skin          = CraftSkin::pinkXP;
        bool         isChromaKey   = false;
        bool         greenBackdrop = false;
        bool         transBackdrop = false;
        bool         darkScene     = true;
        bool         canvasDark    = true;
        juce::Colour primaryAccent;
        juce::Colour secondaryAccent;
        RgbaF        priRgba;
        RgbaF        secRgba;
        RgbaF        inkRgba;
        RgbaF        specOnCanvas;
    };

    inline SkinCraftProfile resolveSkinCraftProfile (const PinkXP::SkinTokens& tokens,
                                                     bool darkScene,
                                                     int colourMode) noexcept
    {
        SkinCraftProfile p;
        p.skin          = resolveCraftSkin (tokens);
        p.isChromaKey   = tokens.isChromaKey;
        p.greenBackdrop = PinkXP::isGreenScreenBackdrop();
        p.transBackdrop = PinkXP::isTransparentBackdrop();
        p.darkScene     = darkScene;
        p.canvasDark    = (PinkXP::content.getPerceivedBrightness() <= 0.55f);

        const bool themeBased = (colourMode == 0 || colourMode == 8);
        const auto pid        = spec3dToPaletteId (colourMode);
        const juce::Colour rawPri = themeBased
                                        ? PinkXP::sel
                                        : y2k::palette::samplePalette (pid, 0.72f, ! p.canvasDark);
        const juce::Colour rawSec = themeBased
                                        ? y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.6f)
                                        : y2k::palette::samplePalette (pid, 0.92f, ! p.canvasDark);

        p.primaryAccent   = PinkXP::Craft::readableAccentOn (rawPri, PinkXP::content, p.canvasDark ? 2.5f : 3.0f);
        p.secondaryAccent = PinkXP::Craft::readableAccentOn (rawSec, PinkXP::content, p.canvasDark ? 2.5f : 3.0f);
        p.priRgba         = RgbaF::from (p.primaryAccent);
        p.secRgba         = RgbaF::from (p.secondaryAccent);
        p.inkRgba         = RgbaF::from (PinkXP::readableInkOn (PinkXP::content, 4.2f));
        p.specOnCanvas    = p.canvasDark
                                ? RgbaF::from (p.primaryAccent.interpolatedWith (juce::Colours::white, 0.78f))
                                : RgbaF::from (PinkXP::Craft::readableAccentOn (
                                      p.primaryAccent.interpolatedWith (PinkXP::ink, 0.30f),
                                      PinkXP::content, 3.8f));
        return p;
    }

    inline void pushTri (std::vector<float>& v,
                         float x0, float y0, const RgbaF& c0,
                         float x1, float y1, const RgbaF& c1,
                         float x2, float y2, const RgbaF& c2)
    {
        if (c0.a <= 0.001f && c1.a <= 0.001f && c2.a <= 0.001f)
            return;
        const float t[18] = {
            x0, y0, c0.r, c0.g, c0.b, c0.a,
            x1, y1, c1.r, c1.g, c1.b, c1.a,
            x2, y2, c2.r, c2.g, c2.b, c2.a
        };
        const size_t n = v.size();
        v.resize (n + 18);
        std::memcpy (v.data() + n, t, 18 * sizeof (float));
    }

    // Canonical shared-diagonal quad (A-B-C + A-C-D):
    //   Pairs seamlessly in the 4x RGSS software rasterizer with zero internal diagonal seam.
    inline void pushQuad (std::vector<float>& v,
                          float ax, float ay, const RgbaF& ca,
                          float bx, float by, const RgbaF& cb,
                          float cx, float cy, const RgbaF& cc,
                          float dx, float dy, const RgbaF& cd)
    {
        if (ca.a <= 0.001f && cb.a <= 0.001f && cc.a <= 0.001f && cd.a <= 0.001f)
            return;
        const float q[36] = {
            ax, ay, ca.r, ca.g, ca.b, ca.a,
            bx, by, cb.r, cb.g, cb.b, cb.a,
            cx, cy, cc.r, cc.g, cc.b, cc.a,
            ax, ay, ca.r, ca.g, ca.b, ca.a,
            cx, cy, cc.r, cc.g, cc.b, cc.a,
            dx, dy, cd.r, cd.g, cd.b, cd.a
        };
        const size_t n = v.size();
        v.resize (n + 36);
        std::memcpy (v.data() + n, q, 36 * sizeof (float));
    }

    // Analytical feathered AA line (core quad + 0.65px alpha-0 feather skirts -> smooth AA on both GL & scanline CPU!)
    inline void pushLine (std::vector<float>& v,
                          float x0, float y0, const RgbaF& c0,
                          float x1, float y1, const RgbaF& c1,
                          float halfW,
                          float pxUnit = 1.0f)
    {
        if ((c0.a <= 0.001f && c1.a <= 0.001f) || halfW <= 0.05f)
            return;
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len2 = dx * dx + dy * dy;
        if (len2 < 1.0e-5f)
            return;
        const float invL = 1.0f / std::sqrt (len2);
        const float ux = -dy * invL;
        const float uy =  dx * invL;

        const float coreHw = juce::jmax (0.42f, halfW - 0.14f) * pxUnit;
        const float outHw  = coreHw + 0.82f * pxUnit;
        const RgbaF z0 = c0.withAlpha (0.0f);
        const RgbaF z1 = c1.withAlpha (0.0f);

        const float cx0p = x0 + ux * coreHw, cy0p = y0 + uy * coreHw;
        const float cx1p = x1 + ux * coreHw, cy1p = y1 + uy * coreHw;
        const float cx0m = x0 - ux * coreHw, cy0m = y0 - uy * coreHw;
        const float cx1m = x1 - ux * coreHw, cy1m = y1 - uy * coreHw;

        pushQuad (v, x0 + ux * outHw, y0 + uy * outHw, z0, x1 + ux * outHw, y1 + uy * outHw, z1, cx1p, cy1p, c1, cx0p, cy0p, c0);
        pushQuad (v, cx0p, cy0p, c0, cx1p, cy1p, c1, cx1m, cy1m, c1, cx0m, cy0m, c0);
        pushQuad (v, cx0m, cy0m, c0, cx1m, cy1m, c1, x1 - ux * outHw, y1 - uy * outHw, z1, x0 - ux * outHw, y0 - uy * outHw, z0);
    }

    // Smooth mitered polyline ribbon with customizable feather/glow AA skirts (3 non-overlapping quads, zero self-overdraw)
    inline void pushRibbon (std::vector<float>& v,
                            const float* xs,
                            const float* ys,
                            const RgbaF* cols,
                            const float* halfWidths,
                            int count,
                            float featherExtraPx = 0.78f,
                            float pxUnit = 1.0f)
    {
        if (count < 2)
            return;

        float prevCx = 0.0f, prevCy = 0.0f, prevOx = 0.0f, prevOy = 0.0f;
        bool  hasPrev = false;

        for (int i = 0; i < count; ++i)
        {
            float n0x = 0.0f, n0y = 1.0f, n1x = 0.0f, n1y = 1.0f;
            bool h0 = false, h1 = false;
            if (i > 0)
            {
                const float dx = xs[i] - xs[i - 1];
                const float dy = ys[i] - ys[i - 1];
                const float l2 = dx * dx + dy * dy;
                if (l2 > 1.0e-6f) { const float inv = 1.0f / std::sqrt (l2); n0x = -dy * inv; n0y = dx * inv; h0 = true; }
            }
            if (i + 1 < count)
            {
                const float dx = xs[i + 1] - xs[i];
                const float dy = ys[i + 1] - ys[i];
                const float l2 = dx * dx + dy * dy;
                if (l2 > 1.0e-6f) { const float inv = 1.0f / std::sqrt (l2); n1x = -dy * inv; n1y = dx * inv; h1 = true; }
            }

            float ax = 0.0f, ay = 1.0f, miter = 1.0f;
            if (h0 && h1)
            {
                ax = n0x + n1x;
                ay = n0y + n1y;
                const float l2 = ax * ax + ay * ay;
                if (l2 > 1.0e-5f)
                {
                    const float inv = 1.0f / std::sqrt (l2);
                    ax *= inv;
                    ay *= inv;
                    miter = 1.0f / juce::jmax (0.55f, n0x * ax + n0y * ay);
                }
                else
                {
                    ax = n0x;
                    ay = n0y;
                }
            }
            else if (h0) { ax = n0x; ay = n0y; }
            else if (h1) { ax = n1x; ay = n1y; }

            const float baseCore = juce::jmax (0.42f, halfWidths[i] - 0.14f) * pxUnit;
            const float coreHw   = baseCore * miter;
            const float outHw    = (baseCore + juce::jmax (0.24f, featherExtraPx) * pxUnit) * miter;
            const float cx = ax * coreHw, cy = ay * coreHw;
            const float ox = ax * outHw,  oy = ay * outHw;

            if (hasPrev)
            {
                const RgbaF& c0 = cols[i - 1];
                const RgbaF& c1 = cols[i];
                if (c0.a > 0.001f || c1.a > 0.001f)
                {
                    const RgbaF z0 = c0.withAlpha (0.0f);
                    const RgbaF z1 = c1.withAlpha (0.0f);
                    pushQuad (v,
                              xs[i - 1] + prevOx, ys[i - 1] + prevOy, z0,
                              xs[i]     + ox,     ys[i]     + oy,     z1,
                              xs[i]     + cx,     ys[i]     + cy,     c1,
                              xs[i - 1] + prevCx, ys[i - 1] + prevCy, c0);
                    pushQuad (v,
                              xs[i - 1] + prevCx, ys[i - 1] + prevCy, c0,
                              xs[i]     + cx,     ys[i]     + cy,     c1,
                              xs[i]     - cx,     ys[i]     - cy,     c1,
                              xs[i - 1] - prevCx, ys[i - 1] - prevCy, c0);
                    pushQuad (v,
                              xs[i - 1] - prevCx, ys[i - 1] - prevCy, c0,
                              xs[i]     - cx,     ys[i]     - cy,     c1,
                              xs[i]     - ox,     ys[i]     - oy,     z1,
                              xs[i - 1] - prevOx, ys[i - 1] - prevOy, z0);
                }
            }

            prevCx  = cx; prevCy = cy;
            prevOx  = ox; prevOy = oy;
            hasPrev = true;
        }
    }

    // Unified 4-quad cylindrical satin silk ribbon:
    //   [+glow (alpha=0)] -> [+body (bodyCol)] -> [center (satinCoreCol)] -> [-body (bodyCol)] -> [-glow (alpha=0)]
    //   Replaces 3 separate overlapping ribbons (9 quads -> 4 quads) with ZERO self-overdraw and true satin sheen!
    inline void pushSilkThreadRibbon (std::vector<float>& v,
                                      const float* xs,
                                      const float* ys,
                                      const RgbaF* bodyCols,
                                      const RgbaF* centerCols,
                                      const float* bodyHalfWidths,
                                      const float* glowOutHalfWidths,
                                      int count,
                                      float pxUnit = 1.0f)
    {
        if (count < 2)
            return;

        float prevBx = 0.0f, prevBy = 0.0f, prevOx = 0.0f, prevOy = 0.0f;
        bool  hasPrev = false;

        for (int i = 0; i < count; ++i)
        {
            float n0x = 0.0f, n0y = 1.0f, n1x = 0.0f, n1y = 1.0f;
            bool h0 = false, h1 = false;
            if (i > 0)
            {
                const float dx = xs[i] - xs[i - 1];
                const float dy = ys[i] - ys[i - 1];
                const float l2 = dx * dx + dy * dy;
                if (l2 > 1.0e-6f) { const float inv = 1.0f / std::sqrt (l2); n0x = -dy * inv; n0y = dx * inv; h0 = true; }
            }
            if (i + 1 < count)
            {
                const float dx = xs[i + 1] - xs[i];
                const float dy = ys[i + 1] - ys[i];
                const float l2 = dx * dx + dy * dy;
                if (l2 > 1.0e-6f) { const float inv = 1.0f / std::sqrt (l2); n1x = -dy * inv; n1y = dx * inv; h1 = true; }
            }

            float ax = 0.0f, ay = 1.0f, miter = 1.0f;
            if (h0 && h1)
            {
                ax = n0x + n1x;
                ay = n0y + n1y;
                const float l2 = ax * ax + ay * ay;
                if (l2 > 1.0e-5f)
                {
                    const float inv = 1.0f / std::sqrt (l2);
                    ax *= inv;
                    ay *= inv;
                    miter = 1.0f / juce::jmax (0.55f, n0x * ax + n0y * ay);
                }
                else
                {
                    ax = n0x;
                    ay = n0y;
                }
            }
            else if (h0) { ax = n0x; ay = n0y; }
            else if (h1) { ax = n1x; ay = n1y; }

            const float bodyHw = juce::jmax (0.44f, bodyHalfWidths[i] * 0.86f) * pxUnit * miter;
            const float outHw  = juce::jmax (bodyHw + 0.82f * pxUnit * miter, glowOutHalfWidths[i] * pxUnit * miter);
            const float bx = ax * bodyHw, by = ay * bodyHw;
            const float ox = ax * outHw,  oy = ay * outHw;

            if (hasPrev)
            {
                const RgbaF& b0 = bodyCols[i - 1];
                const RgbaF& b1 = bodyCols[i];
                const RgbaF& m0 = centerCols[i - 1];
                const RgbaF& m1 = centerCols[i];
                if (b0.a > 0.001f || b1.a > 0.001f || m0.a > 0.001f || m1.a > 0.001f)
                {
                    const RgbaF z0 = b0.withAlpha (0.0f);
                    const RgbaF z1 = b1.withAlpha (0.0f);
                    pushQuad (v,
                              xs[i - 1] + prevOx, ys[i - 1] + prevOy, z0,
                              xs[i]     + ox,     ys[i]     + oy,     z1,
                              xs[i]     + bx,     ys[i]     + by,     b1,
                              xs[i - 1] + prevBx, ys[i - 1] + prevBy, b0);
                    pushQuad (v,
                              xs[i - 1] + prevBx, ys[i - 1] + prevBy, b0,
                              xs[i]     + bx,     ys[i]     + by,     b1,
                              xs[i],              ys[i],              m1,
                              xs[i - 1],          ys[i - 1],          m0);
                    pushQuad (v,
                              xs[i - 1],          ys[i - 1],          m0,
                              xs[i],              ys[i],              m1,
                              xs[i]     - bx,     ys[i]     - by,     b1,
                              xs[i - 1] - prevBx, ys[i - 1] - prevBy, b0);
                    pushQuad (v,
                              xs[i - 1] - prevBx, ys[i - 1] - prevBy, b0,
                              xs[i]     - bx,     ys[i]     - by,     b1,
                              xs[i]     - ox,     ys[i]     - oy,     z1,
                              xs[i - 1] - prevOx, ys[i - 1] - prevOy, z0);
                }
            }

            prevBx  = bx; prevBy = by;
            prevOx  = ox; prevOy = oy;
            hasPrev = true;
        }
    }

    inline void pushDiamondOrb (std::vector<float>& v,
                                float cx, float cy, float rx, float ry,
                                const RgbaF& coreCol,
                                bool pixelSquare,
                                float pxUnit = 1.0f)
    {
        if (coreCol.a <= 0.002f || rx <= 0.15f)
            return;
        rx *= pxUnit;
        ry *= pxUnit;
        if (pixelSquare)
        {
            const float hw = juce::jmax (0.75f * pxUnit, rx);
            const float hh = juce::jmax (0.75f * pxUnit, ry);
            pushQuad (v, cx - hw, cy - hh, coreCol, cx + hw, cy - hh, coreCol, cx + hw, cy + hh, coreCol, cx - hw, cy + hh, coreCol);
            return;
        }
        pushQuad (v,
                  cx,      cy - ry, coreCol,
                  cx + rx, cy,      coreCol,
                  cx,      cy + ry, coreCol,
                  cx - rx, cy,      coreCol);
    }

    // Crisp axis-aligned pixel rectangle (2 tris, smooth sub-pixel 3D conveyor glide without integer snap-jitter)
    inline void pushPixelRect (std::vector<float>& v,
                               float cx, float cy,
                               float rx, float ry,
                               const RgbaF& col,
                               float pxUnit = 1.0f)
    {
        if (col.a <= 0.002f || rx <= 0.10f || ry <= 0.10f)
            return;
        const float hw = juce::jmax (0.82f, rx) * pxUnit;
        const float hh = juce::jmax (0.82f, ry) * pxUnit;
        pushQuad (v, cx - hw, cy - hh, col, cx + hw, cy - hh, col, cx + hw, cy + hh, col, cx - hw, cy + hh, col);
    }

    // 16-bit 4-arm pixel cross-star (+ made of 2 snapped pixel rects + bright center gem)
    inline void pushPixelCrossStar (std::vector<float>& v,
                                    float cx, float cy,
                                    float armRx, float thickRy,
                                    const RgbaF& armCol,
                                    const RgbaF& coreCol,
                                    float pxUnit = 1.0f)
    {
        pushPixelRect (v, cx, cy, armRx,   thickRy, armCol,  pxUnit);
        pushPixelRect (v, cx, cy, thickRy, armRx,   armCol,  pxUnit);
        pushPixelRect (v, cx, cy, thickRy, thickRy, coreCol, pxUnit);
    }

    // Crisp unfeathered 1-quad pixel/CAD segment (hits fast flat-span path when c0 == c1)
    inline void pushCrispSegment (std::vector<float>& v,
                                  float x0, float y0, const RgbaF& c0,
                                  float x1, float y1, const RgbaF& c1,
                                  float halfW,
                                  float pxUnit = 1.0f)
    {
        if ((c0.a <= 0.001f && c1.a <= 0.001f) || halfW <= 0.05f)
            return;
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len2 = dx * dx + dy * dy;
        if (len2 < 1.0e-5f)
            return;
        const float invL = 1.0f / std::sqrt (len2);
        const float hw = juce::jmax (0.64f, halfW) * pxUnit;
        const float ux = -dy * invL * hw;
        const float uy =  dx * invL * hw;
        pushQuad (v, x0 + ux, y0 + uy, c0, x1 + ux, y1 + uy, c1, x1 - ux, y1 - uy, c1, x0 - ux, y0 - uy, c0);
    }

    // Lightweight 2-quad tent filament ([+out(a=0)] -> [center(c)] -> [-out(a=0)]): ideal for vector crosshairs, glass rims & neon skyline wireframes
    inline void pushGlowFilament (std::vector<float>& v,
                                  float x0, float y0, const RgbaF& c0,
                                  float x1, float y1, const RgbaF& c1,
                                  float outHalfW,
                                  float pxUnit = 1.0f)
    {
        if ((c0.a <= 0.001f && c1.a <= 0.001f) || outHalfW <= 0.05f)
            return;
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len2 = dx * dx + dy * dy;
        if (len2 < 1.0e-5f)
            return;
        const float invL = 1.0f / std::sqrt (len2);
        const float hw = juce::jmax (0.95f, outHalfW) * pxUnit;
        const float ux = -dy * invL * hw;
        const float uy =  dx * invL * hw;
        const RgbaF z0 = c0.withAlpha (0.0f);
        const RgbaF z1 = c1.withAlpha (0.0f);
        pushQuad (v, x0 + ux, y0 + uy, z0, x1 + ux, y1 + uy, z1, x1, y1, c1, x0, y0, c0);
        pushQuad (v, x0, y0, c0, x1, y1, c1, x1 - ux, y1 - uy, z1, x0 - ux, y0 - uy, z0);
    }

    // ==========================================================
    // Ultra-Fast Watertight Half-Integer Scanline Gouraud Rasterizer
    //   Uses exact half-integer top-left fill convention [ceil(x - 0.5) .. ceil(xR - 0.5) - 1]:
    //   - Zero double-blending or 1px cracks across shared quad diagonals
    //   - Visits ONLY interior span pixels (zero outer-bbox empty-pixel waste)
    //   - 25-60x faster than per-pixel edge-function + RGSS loops (<2 ms/frame @ 60 FPS!)
    // ==========================================================
    struct ScanVertFp
    {
        float   x, y;
        int32_t r, g, b, a; // 16.16 fixed-point [0 .. 255 << 16]
    };

    inline int32_t toFp255 (float c) noexcept
    {
        const float clamped = (c <= 0.0f) ? 0.0f : (c >= 1.0f ? 1.0f : c);
        return (int32_t) (clamped * (255.0f * 65536.0f) + 0.5f);
    }

    inline ScanVertFp lerpVertFp (const ScanVertFp& v0, const ScanVertFp& v1, float t) noexcept
    {
        return {
            v0.x + (v1.x - v0.x) * t,
            v0.y + (v1.y - v0.y) * t,
            v0.r + (int32_t) ((float) (v1.r - v0.r) * t),
            v0.g + (int32_t) ((float) (v1.g - v0.g) * t),
            v0.b + (int32_t) ((float) (v1.b - v0.b) * t),
            v0.a + (int32_t) ((float) (v1.a - v0.a) * t)
        };
    }

    inline void blendFpPixel (juce::PixelARGB* dst, int32_t cr, int32_t cg, int32_t cb, int32_t ca) noexcept
    {
        const int aInt = (ca + 32768) >> 16;
        if (aInt <= 0)
            return;
        const uint8_t r8 = (uint8_t) juce::jlimit (0, 255, (cr + 32768) >> 16);
        const uint8_t g8 = (uint8_t) juce::jlimit (0, 255, (cg + 32768) >> 16);
        const uint8_t b8 = (uint8_t) juce::jlimit (0, 255, (cb + 32768) >> 16);
        if (aInt >= 255)
        {
            dst->setARGB (255, r8, g8, b8);
            return;
        }
        const uint8_t a8 = (uint8_t) aInt;
        juce::PixelARGB src;
        src.setARGB (a8,
                     (uint8_t) ((r8 * a8 + 128) >> 8),
                     (uint8_t) ((g8 * a8 + 128) >> 8),
                     (uint8_t) ((b8 * a8 + 128) >> 8));
        uint32_t s32 = 0, d32 = 0;
        std::memcpy (&s32, &src, sizeof (uint32_t));
        std::memcpy (&d32, dst,  sizeof (uint32_t));
        const uint32_t invA = 256u - (uint32_t) a8;
        const uint32_t lo   = (s32 & 0x00FF00FFu) + ((((d32 & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu);
        const uint32_t hi   = (s32 & 0xFF00FF00u) + ((((d32 >> 8) & 0x00FF00FFu) * invA) & 0xFF00FF00u);
        const uint32_t out  = lo | hi;
        std::memcpy (dst, &out, sizeof (uint32_t));
    }

    void rasterizeSceneTriangles (const std::vector<float>& verts,
                                  juce::Image::BitmapData& bd,
                                  float scale,
                                  juce::Rectangle<int> clipPx)
    {
        const size_t nFloats = verts.size();
        const int clipX0 = juce::jmax (0, clipPx.getX());
        const int clipY0 = juce::jmax (0, clipPx.getY());
        const int clipX1 = juce::jmin (bd.width,  clipPx.getRight());
        const int clipY1 = juce::jmin (bd.height, clipPx.getBottom());
        if (clipX1 <= clipX0 || clipY1 <= clipY0)
            return;

        uint8_t* const baseData  = bd.data;
        const int      lineStep  = bd.lineStride;
        const int      pixStride = bd.pixelStride;
        constexpr int32_t kFlatThresh = 384 << 8; // ~1.5 / 255 in 16.16

        for (size_t idx = 0; idx + 18 <= nFloats; idx += 18)
        {
            const float* p = verts.data() + idx;
            if (p[5] <= 0.002f && p[11] <= 0.002f && p[17] <= 0.002f)
                continue;

            ScanVertFp v0 { p[0] * scale,  p[1] * scale,  toFp255 (p[2]),  toFp255 (p[3]),  toFp255 (p[4]),  toFp255 (p[5])  };
            ScanVertFp v1 { p[6] * scale,  p[7] * scale,  toFp255 (p[8]),  toFp255 (p[9]),  toFp255 (p[10]), toFp255 (p[11]) };
            ScanVertFp v2 { p[12] * scale, p[13] * scale, toFp255 (p[14]), toFp255 (p[15]), toFp255 (p[16]), toFp255 (p[17]) };

            // Sort by Y ascending (v0.y <= v1.y <= v2.y)
            if (v1.y < v0.y) std::swap (v0, v1);
            if (v2.y < v1.y) std::swap (v1, v2);
            if (v1.y < v0.y) std::swap (v0, v1);

            const float totalDy = v2.y - v0.y;
            if (! std::isfinite (totalDy) || totalDy < 1.0e-3f)
                continue;

            const int yStart = juce::jmax (clipY0, (int) std::ceil (v0.y - 0.5f));
            const int yEnd   = juce::jmin (clipY1 - 1, (int) std::ceil (v2.y - 0.5f) - 1);
            if (yEnd < yStart)
                continue;

            const float minX = juce::jmin (v0.x, juce::jmin (v1.x, v2.x));
            const float maxX = juce::jmax (v0.x, juce::jmax (v1.x, v2.x));
            if (maxX < (float) clipX0 + 0.5f || minX >= (float) clipX1 + 0.5f)
                continue;

            const float invTotalDy = 1.0f / totalDy;
            const float dy01 = v1.y - v0.y;
            const float dy12 = v2.y - v1.y;
            const float invDy01 = (dy01 > 1.0e-4f) ? (1.0f / dy01) : 0.0f;
            const float invDy12 = (dy12 > 1.0e-4f) ? (1.0f / dy12) : 0.0f;

            // Fast Path A: Flat-colour triangle (zero colour interpolation or float divisions per scanline!)
            const bool isFlat = (std::abs (v0.r - v1.r) <= kFlatThresh && std::abs (v0.r - v2.r) <= kFlatThresh
                              && std::abs (v0.g - v1.g) <= kFlatThresh && std::abs (v0.g - v2.g) <= kFlatThresh
                              && std::abs (v0.b - v1.b) <= kFlatThresh && std::abs (v0.b - v2.b) <= kFlatThresh
                              && std::abs (v0.a - v1.a) <= kFlatThresh && std::abs (v0.a - v2.a) <= kFlatThresh);

            if (isFlat)
            {
                const int aInt = ((v0.a + v1.a + v2.a) / 3 + 32768) >> 16;
                if (aInt <= 0)
                    continue;
                const uint8_t a8 = (uint8_t) juce::jmin (255, aInt);
                const uint8_t r8 = (uint8_t) juce::jlimit (0, 255, ((v0.r + v1.r + v2.r) / 3 + 32768) >> 16);
                const uint8_t g8 = (uint8_t) juce::jlimit (0, 255, ((v0.g + v1.g + v2.g) / 3 + 32768) >> 16);
                const uint8_t b8 = (uint8_t) juce::jlimit (0, 255, ((v0.b + v1.b + v2.b) / 3 + 32768) >> 16);

                juce::PixelARGB flatPx;
                if (a8 == 255)
                {
                    flatPx.setARGB (255, r8, g8, b8);
                }
                else
                {
                    flatPx.setARGB (a8,
                                    (uint8_t) ((r8 * a8 + 128) >> 8),
                                    (uint8_t) ((g8 * a8 + 128) >> 8),
                                    (uint8_t) ((b8 * a8 + 128) >> 8));
                }

                uint32_t raw32 = 0;
                std::memcpy (&raw32, &flatPx, sizeof (uint32_t));
                const uint32_t srcLo  = raw32 & 0x00FF00FFu;
                const uint32_t srcHi8 = raw32 & 0xFF00FF00u;
                const uint32_t invA   = 256u - (uint32_t) a8;

                const float dxLong = (v2.x - v0.x) * invTotalDy;
                const float dx01   = (v1.x - v0.x) * invDy01;
                const float dx12   = (v2.x - v1.x) * invDy12;

                for (int y = yStart; y <= yEnd; ++y)
                {
                    const float py = (float) y + 0.5f;
                    float xA = v0.x + (py - v0.y) * dxLong;
                    float xB = (py < v1.y && dy01 > 1.0e-4f)
                                   ? (v0.x + (py - v0.y) * dx01)
                                   : (v1.x + (py - v1.y) * dx12);
                    if (xA > xB) std::swap (xA, xB);

                    const int xStart = juce::jmax (clipX0, (int) std::ceil (xA - 0.5f));
                    const int xEnd   = juce::jmin (clipX1 - 1, (int) std::ceil (xB - 0.5f) - 1);
                    if (xEnd < xStart)
                        continue;

                    uint8_t* ptr = baseData + y * lineStep + xStart * pixStride;
                    if (a8 == 255)
                    {
                        if (pixStride == 4)
                        {
                            std::fill_n (reinterpret_cast<uint32_t*> (ptr), (size_t) (xEnd - xStart + 1), raw32);
                        }
                        else
                        {
                            for (int x = xStart; x <= xEnd; ++x, ptr += pixStride)
                                *reinterpret_cast<juce::PixelARGB*> (ptr) = flatPx;
                        }
                    }
                    else if (pixStride == 4)
                    {
                        uint32_t* p32 = reinterpret_cast<uint32_t*> (ptr);
                        uint32_t* const pEnd = p32 + (xEnd - xStart + 1);
                        for (; p32 != pEnd; ++p32)
                        {
                            const uint32_t d  = *p32;
                            const uint32_t lo = srcLo  + ((((d & 0x00FF00FFu) * invA) >> 8) & 0x00FF00FFu);
                            const uint32_t hi = srcHi8 + ((((d >> 8) & 0x00FF00FFu) * invA) & 0xFF00FF00u);
                            *p32 = lo | hi;
                        }
                    }
                    else
                    {
                        for (int x = xStart; x <= xEnd; ++x, ptr += pixStride)
                            reinterpret_cast<juce::PixelARGB*> (ptr)->blend (flatPx);
                    }
                }
                continue;
            }

            // Fast Path B: Fixed-point 16.16 Gouraud scanline with zero-division 1px span shortcut
            for (int y = yStart; y <= yEnd; ++y)
            {
                const float py = (float) y + 0.5f;
                const float tLong = (py - v0.y) * invTotalDy;
                ScanVertFp eA = lerpVertFp (v0, v2, tLong);
                ScanVertFp eB = (py < v1.y && dy01 > 1.0e-4f)
                                    ? lerpVertFp (v0, v1, (py - v0.y) * invDy01)
                                    : lerpVertFp (v1, v2, (py - v1.y) * invDy12);

                if (eA.x > eB.x)
                    std::swap (eA, eB);

                const int xStart = juce::jmax (clipX0, (int) std::ceil (eA.x - 0.5f));
                const int xEnd   = juce::jmin (clipX1 - 1, (int) std::ceil (eB.x - 0.5f) - 1);
                if (xEnd < xStart)
                    continue;

                uint8_t* linePtr = baseData + y * lineStep + xStart * pixStride;
                if (xStart == xEnd)
                {
                    blendFpPixel (reinterpret_cast<juce::PixelARGB*> (linePtr),
                                  (eA.r + eB.r) >> 1, (eA.g + eB.g) >> 1,
                                  (eA.b + eB.b) >> 1, (eA.a + eB.a) >> 1);
                    continue;
                }

                const float spanDx = eB.x - eA.x;
                const float invDx  = (spanDx > 1.0e-4f) ? (1.0f / spanDx) : 0.0f;
                const float stepT  = ((float) xStart + 0.5f - eA.x) * invDx;

                const int32_t dr = (int32_t) ((float) (eB.r - eA.r) * invDx);
                const int32_t dg = (int32_t) ((float) (eB.g - eA.g) * invDx);
                const int32_t db = (int32_t) ((float) (eB.b - eA.b) * invDx);
                const int32_t da = (int32_t) ((float) (eB.a - eA.a) * invDx);

                int32_t cr = eA.r + (int32_t) ((float) (eB.r - eA.r) * stepT);
                int32_t cg = eA.g + (int32_t) ((float) (eB.g - eA.g) * stepT);
                int32_t cb = eA.b + (int32_t) ((float) (eB.b - eA.b) * stepT);
                int32_t ca = eA.a + (int32_t) ((float) (eB.a - eA.a) * stepT);

                for (int x = xStart; x <= xEnd; ++x, linePtr += pixStride)
                {
                    if (ca > 256)
                        blendFpPixel (reinterpret_cast<juce::PixelARGB*> (linePtr), cr, cg, cb, ca);
                    cr += dr; cg += dg; cb += db; ca += da;
                }
            }
        }
    }

    inline float wrapDeg180 (float deg) noexcept
    {
        // Very large saved angles may have a float spacing greater than
        // 360 degrees, so repeated subtraction would never make progress.
        if (! std::isfinite (deg))
            return 0.0f;
        if (std::abs (deg) > 180.0f)
            deg = std::fmod (deg, 360.0f);
        if (deg >  180.0f) deg -= 360.0f;
        if (deg < -180.0f) deg += 360.0f;
        return deg;
    }

    // The unscaled stage is already wider than it is tall. Start expanding
    // vertically sooner than horizontally, with no switch at square aspect.
    struct AspectFit
    {
        explicit AspectFit (juce::Rectangle<int> bounds) noexcept
        {
            const float w = (float) juce::jmax (1, bounds.getWidth());
            const float h = (float) juce::jmax (1, bounds.getHeight());
            const auto ease = [] (float ratio)
            {
                const float t = juce::jlimit (0.f, 1.f, ratio);
                return t * t * (3.f - 2.f * t);
            };
            wide = ease ((w / h - 1.85f) / 1.40f);
            tall = ease ((h / w - 1.0f) / 0.80f);
            extension = juce::jmax (wide, tall);
            const float excess = juce::jmax (w / h - 1.85f, h / w - 1.0f);
            eyeOffset = extension * juce::jlimit (0.f, 18.f, 1.4f * excess);
        }
        float wide, tall, extension, eyeOffset;
    };

    inline float safeCameraPitch (float pitch) noexcept
    {
        return std::isfinite (pitch) ? juce::jlimit (8.0f, 78.0f, pitch) : 32.0f;
    }

    inline float safeCameraZoom (float zoom) noexcept
    {
        return std::isfinite (zoom) ? juce::jlimit (0.60f, 1.80f, zoom) : 1.0f;
    }
}

// ==========================================================
// Spectrogram3DModule
// ==========================================================

Spectrogram3DModule::Spectrogram3DModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::spectrogram3d), hub (h)
{
    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.addFrameListener (this);

    setMinSize     (128, 96);
    setDefaultSize (384, 256);
    setTitleText   ("Spectrogram 3D");
    setControlPanelEnabled (true);

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        const bool live = PinkXP::isThemeLivePreviewActive();
        if (! isThemeExclusive() && ! useThemeColours() && renderStyle != StyleMode::joyRidges)
        {
            imageCacheDirty = true;
            cachedAppearanceGen_ = 0;
            if (live && requestGlFrameOnly())
                return;
            buildGlSnapshot();
            repaint();
            return;
        }

        depthPalettesDirty   = true;
        imageCacheDirty      = true;
        if (! live)
            cached3DImage = juce::Image();
        cachedAppearanceGen_ = 0;
        cachedFontGen_       = 0;
        buildGlSnapshot();
        if (live && requestGlFrameOnly())
            return;
        repaint();
    });

    presetAnglesFor (cameraPreset, camYawDeg, camPitchDeg);
    targetYawDeg_   = camYawDeg;
    targetPitchDeg_ = camPitchDeg;

    buildMagLut();
    rebuildBinTiltGain();
    ensureHistory (defaultHistoryLen);
    depthPalettes.resize (visibleRows);
}

Spectrogram3DModule::~Spectrogram3DModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Spectrum);
}

void Spectrogram3DModule::presetAnglesFor (CameraPreset preset, float& outYaw, float& outPitch) noexcept
{
    switch (preset)
    {
        case CameraPreset::classicLeft:  outYaw =  28.0f; outPitch = 32.0f; break;
        case CameraPreset::frontStage:   outYaw =   0.0f; outPitch = 25.0f; break;
        case CameraPreset::lowCanyon:    outYaw = -22.0f; outPitch = 13.5f; break;
        case CameraPreset::highTopo:     outYaw = -35.0f; outPitch = 58.0f; break;
        case CameraPreset::autoOrbit:    outYaw = -28.0f; outPitch = 30.0f; break;
        case CameraPreset::classicRight:
        default:                         outYaw = -28.0f; outPitch = 32.0f; break;
    }
}

float Spectrogram3DModule::effectiveYawDeg() const noexcept
{
    if (cameraPreset == CameraPreset::autoOrbit)
        return wrapDeg180 (camYawDeg + 34.0f * (float) std::sin (orbitPhase_));
    return camYawDeg;
}

float Spectrogram3DModule::effectivePitchDeg() const noexcept
{
    if (cameraPreset == CameraPreset::autoOrbit)
        return juce::jlimit (8.0f, 78.0f, camPitchDeg + 7.5f * (float) std::cos (orbitPhase_ * 0.72));
    return camPitchDeg;
}

float Spectrogram3DModule::clampBasePitchDeg (float rawPitch) const noexcept
{
    if (cameraPreset == CameraPreset::autoOrbit)
    {
        const float pitchBias = 7.5f * (float) std::cos (orbitPhase_ * 0.72);
        return juce::jlimit (8.0f - pitchBias, 78.0f - pitchBias, rawPitch);
    }
    return juce::jlimit (8.0f, 78.0f, rawPitch);
}

void Spectrogram3DModule::setCameraAngles (float yawDeg, float pitchDeg, float zoom)
{
    camYawDeg   = wrapDeg180 (yawDeg);
    camPitchDeg = safeCameraPitch (pitchDeg);
    if (zoom > 0.0f)
        camZoom = safeCameraZoom (zoom);
    targetYawDeg_    = camYawDeg;
    targetPitchDeg_  = camPitchDeg;
    targetZoom_      = camZoom;
    glidingToPreset_ = false;
    velYawDeg_       = 0.0f;
    velPitchDeg_     = 0.0f;
    depthDir         = (camYawDeg > 4.0f) ? 1 : 0;

    imageCacheDirty = true;
    buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaint();
}

void Spectrogram3DModule::resetCameraToPreset (CameraPreset preset, bool animate)
{
    cameraPreset = preset;
    float py = -28.0f, pp = 32.0f;
    presetAnglesFor (preset, py, pp);
    targetYawDeg_   = py;
    targetPitchDeg_ = pp;
    targetZoom_     = 1.0f;
    velYawDeg_      = 0.0f;
    velPitchDeg_    = 0.0f;
    depthDir        = (py > 4.0f) ? 1 : 0;

    if (! animate || preset == CameraPreset::autoOrbit)
    {
        camYawDeg        = py;
        camPitchDeg      = pp;
        camZoom          = 1.0f;
        glidingToPreset_ = false;
    }
    else
    {
        glidingToPreset_ = true;
    }

    cameraHudAlpha_ = 1.0f;
    imageCacheDirty = true;
    buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaint();
}

// ----------------------------------------------------------
// 持久化 + 控制面板
// ----------------------------------------------------------
juce::ValueTree Spectrogram3DModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("useThemeColours", useThemeColours(), nullptr);
    s.setProperty ("colourMode",   colourMode, nullptr);
    y2k::palette::savePaletteId (s, "paletteId", spec3dToPaletteId (colourMode));
    s.setProperty ("renderStyle",  (int) renderStyle, nullptr);
    s.setProperty ("cameraPreset", (int) cameraPreset, nullptr);
    s.setProperty ("camYaw",       (double) camYawDeg, nullptr);
    s.setProperty ("camPitch",     (double) camPitchDeg, nullptr);
    s.setProperty ("camZoom",      (double) camZoom, nullptr);
    s.setProperty ("silkFlow",     (double) silkFlowPct, nullptr);
    s.setProperty ("depthDir",     depthDir, nullptr);
    s.setProperty ("speed",        (double) pixelsPerSecond, nullptr);
    s.setProperty ("floorDb",      (double) floorDb, nullptr);
    s.setProperty ("ceilDb",       (double) ceilDb, nullptr);
    s.setProperty ("slope",        (double) slopeDbPerOct, nullptr);
    s.setProperty ("depthFade",    (double) depthFadePct, nullptr);
    s.setProperty ("heightScale",  (double) heightScale, nullptr);
    s.setProperty ("showRidges",   showRidges, nullptr);
    s.setProperty ("showGrid",     showGrid, nullptr);
    s.setProperty ("fftScale",     (int) fftScale, nullptr);
    s.setProperty ("fftMode",      (int) fftMode, nullptr);
    s.setProperty ("freqRange",    freqRange, nullptr);
    s.setProperty ("freqOrder",    (int) reverseFrequency, nullptr);
    s.setProperty ("showLabels",   showLabels, nullptr);
    if (! viewDragEnabled_)
        s.setProperty ("viewDrag", false, nullptr);
    return s;
}

void Spectrogram3DModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    {
        y2k::palette::PaletteId pid = y2k::palette::PaletteId::theme;
        if (y2k::palette::loadPaletteId (state, "paletteId", pid))
            colourMode = spec3dFromPaletteId (pid);
        else if (state.hasProperty ("colourMode"))
            colourMode = juce::jlimit (0, 10, (int) state.getProperty ("colourMode"));
        else if (state.hasProperty ("useThemeColours"))
            colourMode = (bool) state.getProperty ("useThemeColours") ? 0 : 1;
    }

    if (state.hasProperty ("renderStyle"))
        renderStyle = (StyleMode) juce::jlimit (0, 5, (int) state.getProperty ("renderStyle"));
    else
        renderStyle = StyleMode::floatingSilk;

    if (state.hasProperty ("depthDir"))
        depthDir = juce::jlimit (0, 1, (int) state.getProperty ("depthDir"));

    if (state.hasProperty ("cameraPreset"))
        cameraPreset = (CameraPreset) juce::jlimit (0, 5, (int) state.getProperty ("cameraPreset"));
    else if (state.hasProperty ("depthDir"))
        cameraPreset = (depthDir == 1) ? CameraPreset::classicLeft : CameraPreset::classicRight;
    else
        cameraPreset = CameraPreset::autoOrbit;

    if (state.hasProperty ("camYaw") || state.hasProperty ("camPitch"))
    {
        camYawDeg   = wrapDeg180 ((float) (double) state.getProperty ("camYaw", (double) camYawDeg));
        camPitchDeg = safeCameraPitch ((float) (double) state.getProperty ("camPitch", (double) camPitchDeg));
    }
    else
    {
        presetAnglesFor (cameraPreset, camYawDeg, camPitchDeg);
    }

    if (state.hasProperty ("camZoom"))
        camZoom = safeCameraZoom ((float) (double) state.getProperty ("camZoom"));
    else
        camZoom = 1.0f;

    targetYawDeg_    = camYawDeg;
    targetPitchDeg_  = camPitchDeg;
    targetZoom_      = camZoom;
    glidingToPreset_ = false;
    velYawDeg_       = 0.0f;
    velPitchDeg_     = 0.0f;

    if (state.hasProperty ("silkFlow"))
        silkFlowPct = juce::jlimit (0.0f, 100.0f, (float) (double) state.getProperty ("silkFlow"));
    if (state.hasProperty ("speed"))
        pixelsPerSecond = juce::jlimit (10.0f, 200.0f, (float) (double) state.getProperty ("speed"));
    if (state.hasProperty ("floorDb"))     floorDb = juce::jlimit (-110.0f, -40.0f, (float) (double) state.getProperty ("floorDb"));
    if (state.hasProperty ("ceilDb"))      ceilDb  = juce::jlimit (-30.0f, 0.0f, (float) (double) state.getProperty ("ceilDb"));
    if (floorDb > ceilDb - 10.0f)          floorDb = ceilDb - 10.0f;
    if (state.hasProperty ("slope"))       slopeDbPerOct = juce::jlimit (0.0f, 9.0f, (float) (double) state.getProperty ("slope"));
    if (state.hasProperty ("depthFade"))   depthFadePct  = juce::jlimit (0.0f, 100.0f, (float) (double) state.getProperty ("depthFade"));
    if (state.hasProperty ("heightScale")) heightScale   = juce::jlimit (0.3f, 2.0f, (float) (double) state.getProperty ("heightScale"));
    if (state.hasProperty ("showRidges"))  showRidges    = (bool) state.getProperty ("showRidges");
    if (state.hasProperty ("showGrid"))    showGrid      = (bool) state.getProperty ("showGrid");
    if (state.hasProperty ("fftScale"))    fftScale      = y2k::fscale::fromIndex ((int) state.getProperty ("fftScale"));
    if (state.hasProperty ("fftMode"))     fftMode       = (FftMode) juce::jlimit (0, 3, (int) state.getProperty ("fftMode"));
    if (state.hasProperty ("freqRange"))   freqRange     = juce::jlimit (0, 3, (int) state.getProperty ("freqRange"));
    reverseFrequency = (int) state.getProperty ("freqOrder", 0) > 0;
    if (state.hasProperty ("showLabels"))  showLabels    = (bool) state.getProperty ("showLabels");
    viewDragEnabled_ = (bool) state.getProperty ("viewDrag", true);
    if (! viewDragEnabled_ && draggingCamera_)
    {
        draggingCamera_ = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    buildMagLut();
    rebuildBinTiltGain();
    depthPalettesDirty = true;
    imageCacheDirty    = true;
    lastCanvasW = -1;
    refreshControlPanel();
    buildGlSnapshot();
    repaint();
}

void Spectrogram3DModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // ---- 3D View（特效形态、交互相机与声学地形）----
    out.push_back (ParamDef::choice ("renderStyle", "3D style",
        { "Terrain", "Floating Silk", "Joy Ridges", "Cyber Grid", "Starlight Drift", "Voxel Pillars" },
        "Terrain: sculpted 3D mountain landscape. Floating Silk: weightless luminous threads & gossamer veil billowing in mid-air. "
        "Joy Ridges: subculture dark-occluded pulsar lines. Cyber Grid: 3D holographic wireframe lattice. "
        "Starlight Drift: floating 3D particle cloud. Voxel Pillars: retro 3-face lit 3D matrix towers.")
        .in ("3D View"));
    out.push_back (ParamDef::choice ("cameraPreset", "Camera view",
        { "Classic R", "Classic L", "Front Stage", "Low Canyon", "High Topo", "Auto Orbit" },
        "Drag directly on the 3D canvas to orbit freely in 360 degrees, scroll wheel to zoom, or double-click canvas to reset. "
        "Auto Orbit gently sweeps the 3D camera continuously.")
        .in ("3D View"));
    out.push_back (ParamDef::slider ("zoom", "Camera zoom", 0.60, 1.80, 0.05, " x",
        "3D camera magnification. You can also zoom directly with the mouse wheel inside the 3D canvas.")
        .in ("3D View"));
    out.push_back (ParamDef::slider ("silkFlow", "Wave flow", 0.0, 100.0, 5.0, " %",
        "Organic acoustic breeze undulation for Floating Silk and Starlight Drift. 0% locks strictly to raw spectral elevation.")
        .in ("3D View").when ([this]
        {
            if (isThemeExclusive()) return false;
            return renderStyle == StyleMode::floatingSilk
                || renderStyle == StyleMode::starlightDrift;
        }));
    out.push_back (ParamDef::choice ("fftMode", "FFT terrain",
        { "Multi-Res", "Ridges 1K", "Balanced 2K", "Peaks 8K" },
        "Multi-Res: sculpted bass mountains with crisp front-row drum ridges. "
        "Ridges 1K: fast rhythmic slices. Balanced 2K: classic 3D terrain. Peaks 8K: tall narrow harmonic spires.")
        .in ("3D View"));
    out.push_back (ParamDef::slider ("heightScale", "Peak height", 0.3, 2.0, 0.1, " x",
        "Vertical elevation multiplier for the 3D spectrum sculpture.")
        .in ("3D View"));
    out.push_back (ParamDef::toggle ("showRidges", "Ridge lines",
        "Draw crisp highlight outlines along crests in Terrain and Voxel Pillars modes.")
        .in ("3D View").when ([this]
        {
            if (isThemeExclusive()) return false;
            return renderStyle == StyleMode::terrain
                || renderStyle == StyleMode::voxelPillars;
        }));
    out.push_back (ParamDef::slider ("speed", "Speed", 10.0, 200.0, 1.0, " px/s",
        "How fast the 3D history flows back in time. Slower keeps a deeper landscape.").in ("3D View"));

    // ---- Colour ----
    out.push_back (ParamDef::choice ("colourMode", "Colours",
        y2k::palette::standardVizLabels(),
        "Theme adapts to the current skin; Dual Accent clashes Primary & Accent 2. "
        "MiniMeter, Heat, Magma, Inferno, Plasma, Ice, Viridis and Mono are unified studio colormaps.").in ("Colour"));
    out.push_back (ParamDef::slider ("floorDb", "Floor", -110.0, -40.0, 2.0, " dB",
        "Lowest level shown on the 3D stage. Raise it to quiet background haze; lower it to lift soft reverb tails.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("ceilDb", "Ceiling", -30.0, 0.0, 2.0, " dB",
        "Level that reaches full height and peak colour. Lowering Ceiling makes quieter mixes rise taller.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("slope", "Tilt", 0.0, 9.0, 0.5, " dB/oct",
        "Boosts higher frequencies around a 1 kHz pivot so hi-hats and upper harmonics rise evenly with bass.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("depthFade", "Depth fog", 0.0, 100.0, 5.0, " %",
        "How strongly distant slices fade into the horizon. 0% keeps far history bright and crisp.")
        .in ("Colour"));

    // ---- Axis ----
    out.push_back (ParamDef::choice ("freqOrder", "Frequency order",
        { "Low to high", "High to low" },
        "Choose whether frequencies rise or fall from left to right or bottom to top.").in ("Axis"));
    out.push_back (ParamDef::choice ("fftScale", "FFT scale",
        { "Log", "Mel", "Linear" },
        "How frequency is laid out along the 3D frequency axis. Log gives every octave equal room, "
        "Mel follows pitch perception, Linear gives equal Hz per unit.")
        .in ("Axis"));
    out.push_back (ParamDef::choice ("freqRange", "Freq range",
        { "Full", "Music", "Vocal", "Bass" },
        "Zooms the frequency view: Full (20-20k Hz), Music (30-12k Hz), Vocal (80-8k Hz), or Bass (20-1k Hz).")
        .in ("Axis"));
    out.push_back (ParamDef::toggle ("showGrid", "Stage grid",
        "Show perspective 3D stage rails beneath the floating spectrum.")
        .in ("Axis"));
    out.push_back (ParamDef::toggle ("showLabels", "Labels",
        "Show 3D perspective frequency ticks and camera hints. Turn OFF for a clean borderless sculpture.")
        .in ("Axis"));

    // ---- Interact（三维视角拖拽独立开关，与 Toybox 点击特效解耦）----
    out.push_back (ParamDef::toggle ("viewDrag", "View drag",
        "ON: drag inside the 3D canvas to orbit view angle, scroll wheel to zoom, double-click to reset. "
        "OFF: lock the 3D camera so mouse clicks pass through cleanly.")
        .in ("Interact"));
}

double Spectrogram3DModule::getParamValue (const juce::String& id) const
{
    if (id == "renderStyle")  return (double) (int) renderStyle;
    if (id == "cameraPreset") return (double) (int) cameraPreset;
    if (id == "zoom")         return (double) camZoom;
    if (id == "silkFlow")     return (double) silkFlowPct;
    if (id == "colourMode")   return (double) y2k::palette::indexInRoster (
        y2k::palette::standardVizRoster().data(), y2k::palette::kStandardVizCount, spec3dToPaletteId (colourMode), 0);
    if (id == "floorDb")      return (double) floorDb;
    if (id == "ceilDb")       return (double) ceilDb;
    if (id == "slope")        return (double) slopeDbPerOct;
    if (id == "depthFade")    return (double) depthFadePct;
    if (id == "fftMode")      return (double) (int) fftMode;
    if (id == "depthDir")     return (double) depthDir;
    if (id == "heightScale")  return (double) heightScale;
    if (id == "showRidges")   return showRidges ? 1.0 : 0.0;
    if (id == "showGrid")     return showGrid ? 1.0 : 0.0;
    if (id == "speed")        return (double) pixelsPerSecond;
    if (id == "fftScale")     return (double) (int) fftScale;
    if (id == "freqRange")    return (double) freqRange;
    if (id == "freqOrder")    return reverseFrequency ? 1.0 : 0.0;
    if (id == "showLabels")   return showLabels ? 1.0 : 0.0;
    if (id == "viewDrag")     return viewDragEnabled_ ? 1.0 : 0.0;
    return 0.0;
}

void Spectrogram3DModule::setParamValue (const juce::String& id, double v)
{
    if (id == "renderStyle")
    {
        const auto next = (StyleMode) juce::jlimit (0, 5, juce::roundToInt (v));
        if (renderStyle != next)
        {
            renderStyle = next;
            refreshControlPanel();
        }
    }
    else if (id == "cameraPreset")
    {
        resetCameraToPreset ((CameraPreset) juce::jlimit (0, 5, juce::roundToInt (v)), true);
        return;
    }
    else if (id == "zoom")
    {
        camZoom          = safeCameraZoom ((float) v);
        targetZoom_      = camZoom;
        glidingToPreset_ = false;
    }
    else if (id == "silkFlow")    { silkFlowPct = juce::jlimit (0.0f, 100.0f, (float) v); }
    else if (id == "colourMode")  { colourMode = spec3dFromPaletteId (y2k::palette::paletteAtRoster (
        y2k::palette::standardVizRoster().data(), y2k::palette::kStandardVizCount, juce::roundToInt (v))); depthPalettesDirty = true; }
    else if (id == "floorDb")     { floorDb = juce::jlimit (-110.0f, ceilDb - 10.0f, (float) v); buildMagLut(); }
    else if (id == "ceilDb")      { ceilDb  = juce::jlimit (floorDb + 10.0f, 0.0f, (float) v); buildMagLut(); }
    else if (id == "slope")       { slopeDbPerOct = juce::jlimit (0.0f, 9.0f, (float) v); rebuildBinTiltGain(); }
    else if (id == "depthFade")   { depthFadePct = juce::jlimit (0.0f, 100.0f, (float) v); depthPalettesDirty = true; }
    else if (id == "fftMode")
    {
        const auto nextMode = (FftMode) juce::jlimit (0, 3, juce::roundToInt (v));
        if (fftMode != nextMode)
        {
            fftMode = nextMode;
            columnAccumulator = 0.0f;
        }
    }
    else if (id == "depthDir")
    {
        depthDir = juce::jlimit (0, 1, juce::roundToInt (v));
        resetCameraToPreset (depthDir == 1 ? CameraPreset::classicLeft : CameraPreset::classicRight, false);
        return;
    }
    else if (id == "heightScale") { heightScale = juce::jlimit (0.3f, 2.0f, (float) v); }
    else if (id == "showRidges")  { showRidges = (v >= 0.5); }
    else if (id == "showGrid")    { showGrid = (v >= 0.5); }
    else if (id == "speed")       { pixelsPerSecond = juce::jlimit (10.0f, 200.0f, (float) v); return; }
    else if (id == "fftScale")    { fftScale = y2k::fscale::fromIndex (juce::roundToInt (v)); rebuildBinTiltGain(); }
    else if (id == "freqRange")   { freqRange = juce::jlimit (0, 3, juce::roundToInt (v)); rebuildBinTiltGain(); }
    else if (id == "freqOrder")   { reverseFrequency = v >= 0.5; }
    else if (id == "showLabels")  { showLabels = (v >= 0.5); }
    else if (id == "viewDrag")    { setViewDragEnabled (v >= 0.5); return; }
    else return;

    imageCacheDirty = true;
    buildGlSnapshot();
    repaint();
}

AnalyserHub::FftSpec Spectrogram3DModule::activeFftSpec() const noexcept
{
    switch (fftMode)
    {
        case FftMode::ridges1k:   return AnalyserHub::FftSpec::fixed (1024);
        case FftMode::balanced2k: return AnalyserHub::FftSpec::fixed (2048);
        case FftMode::peaks8k:    return AnalyserHub::FftSpec::fixed (8192);
        case FftMode::multiRes:
        default:                  return AnalyserHub::FftSpec::multiRes();
    }
}

float Spectrogram3DModule::activeMinFreqHz() const noexcept
{
    switch (freqRange)
    {
        case 1: return 30.0f;
        case 2: return 80.0f;
        case 3: return 20.0f;
        default: return minFreqHz;
    }
}

float Spectrogram3DModule::activeMaxFreqHz() const noexcept
{
    switch (freqRange)
    {
        case 1: return 12000.0f;
        case 2: return 8000.0f;
        case 3: return 1000.0f;
        default: return maxFreqHz;
    }
}

void Spectrogram3DModule::rebuildBinTiltGain()
{
    binTiltGain_.assign ((size_t) juce::jmax (1, numBins), 1.0f);
    const double sr = hub.getSampleRate();
    const double nyquist = (sr > 0.0) ? sr * 0.5 : 24000.0;
    tiltSampleRate_ = sr;
    if (slopeDbPerOct <= 1.0e-5f)
        return;

    const double fMin = (double) activeMinFreqHz();
    const double fMax = juce::jmin ((double) activeMaxFreqHz(), nyquist * 0.95);
    if (fMax <= fMin)
        return;

    const double denom = (double) juce::jmax (1, numBins - 1);
    for (int i = 0; i < numBins; ++i)
    {
        const double u = (double) i / denom;
        const double f = y2k::fscale::fromUnit (fftScale, u, fMin, fMax);
        const float tiltDb = slopeDbPerOct * (float) std::log2 (juce::jmax (20.0, f) / 1000.0);
        binTiltGain_[(size_t) i] = std::pow (10.0f, tiltDb * 0.05f);
    }
}

juce::Rectangle<int> Spectrogram3DModule::getCanvasBounds (juce::Rectangle<int> content) const
{
    return content.withTrimmedRight (sliderPanelW);
}

bool Spectrogram3DModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    const auto canvas = getToyCanvasBounds();
    if (! canvas.contains (panelPos))
        return false;
    out.kind = 1;
    out.rect = canvas.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void Spectrogram3DModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    // 拖拽旋转相机期间不刷出全屏玩具脉冲遮挡视线；仅轻点时触发三维深度脉冲
    if (draggingCamera_)
        return;
    const auto canvas = getToyCanvasBounds();
    juce::Point<float> depthVec { projSlantX, -projSlantY };
    if (std::hypot (depthVec.x, depthVec.y) < 1.0e-4f)
        depthVec = { 0.45f, -0.89f };
    ctx.addModuleActorCapped (makeSpec3DPulseActor (hit.pos, canvas, depthVec), 6);
}

void Spectrogram3DModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    if (glCanvasSizeChanged (getGlCanvasBounds (contentBounds)))
        buildGlSnapshot();
}

void Spectrogram3DModule::resized()
{
    ModulePanel::resized();
}

void Spectrogram3DModule::themeExclusiveChanged()
{
    imageCacheDirty = depthPalettesDirty = true;
    settledSilentKey_ = 0;
    buildGlSnapshot();
}

int Spectrogram3DModule::targetRowsForStyle() const noexcept
{
    if (isThemeExclusive()) return 28;
    switch (renderStyle)
    {
        case StyleMode::floatingSilk:   return 44;
        case StyleMode::joyRidges:      return 38;
        case StyleMode::cyberGrid:      return 32;
        case StyleMode::starlightDrift: return 34;
        case StyleMode::voxelPillars:   return 24;
        case StyleMode::terrain:
        default:                        return 46;
    }
}

void Spectrogram3DModule::ensureHistory (int newLength)
{
    if (newLength <= 0) newLength = defaultHistoryLen;
    if (newLength == historyLen && (int) historyRing.size() == newLength)
        return;

    historyRing.assign ((size_t) newLength, std::vector<float> ((size_t) numBins, 0.0f));
    rowSerial_.assign ((size_t) newLength, 0u);
    nextRowSerial_ = 0u;
    liveSmoothMag_.assign ((size_t) numBins, 0.0f);
    pendingEnergySum_.assign ((size_t) numBins, 0.0f);
    pendingPeakMag_.assign ((size_t) numBins, 0.0f);
    liveFrontRow_.assign ((size_t) numBins, 0.0f);
    commitScratchRow_.assign ((size_t) numBins, 0.0f);
    pendingSampleCount_ = 0;
    historyLen = newLength;
    writeIdx   = 0;
    frameCount = 0;
}

void Spectrogram3DModule::pushCommittedRow (const std::vector<float>& mags)
{
    if (historyLen <= 0 || historyRing.empty())
        ensureHistory (defaultHistoryLen);

    auto& dst = historyRing[(size_t) writeIdx];
    dst.resize ((size_t) numBins, 0.0f);

    const int n = juce::jmin (numBins, (int) mags.size());
    float eSum = 0.0f, bassSum = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float v = std::isfinite (mags[(size_t) i]) ? juce::jmax (0.0f, mags[(size_t) i]) : 0.0f;
        dst[(size_t) i] = v;
        eSum += v;
        if (i < n / 4)
            bassSum += v;
    }
    for (int i = n; i < numBins; ++i)
        dst[(size_t) i] = 0.0f;

    const float avgMag  = (n > 0) ? (eSum / (float) n) : 0.0f;
    const float bassMag = (n > 3) ? (bassSum / (float) (n / 4)) : 0.0f;
    const float eNorm   = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (juce::jmax (1.0e-5f, avgMag)) + 74.0f) / 48.0f);
    const float bNorm   = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (juce::jmax (1.0e-5f, bassMag)) + 68.0f) / 46.0f);
    liveAudioEnergy_ = liveAudioEnergy_ * 0.80f + eNorm * 0.20f;
    liveBassBreath_  = liveBassBreath_  * 0.76f + bNorm * 0.24f;

    if ((int) rowSerial_.size() != historyLen)
        rowSerial_.assign ((size_t) historyLen, 0u);
    rowSerial_[(size_t) writeIdx] = ++nextRowSerial_;

    writeIdx = (writeIdx + 1) % historyLen;
    if (frameCount < historyLen)
        ++frameCount;
}

void Spectrogram3DModule::pushFrame (const juce::Array<float>& mags)
{
    commitScratchRow_.assign ((size_t) numBins, 0.0f);
    const int n = juce::jmin (numBins, mags.size());
    for (int i = 0; i < n; ++i)
        commitScratchRow_[(size_t) i] = std::isfinite (mags[i]) ? juce::jmax (0.0f, mags[i]) : 0.0f;
    pushCommittedRow (commitScratchRow_);
}

// ----------------------------------------------------------
// 3D 透视相机自适应包围盒拟合（任意 Yaw / Pitch 始终完美居中不裁切）
// ----------------------------------------------------------
Spectrogram3DModule::CameraFit Spectrogram3DModule::computeCameraFit (juce::Rectangle<int> plot) const noexcept
{
    CameraFit cam;
    const float yawRad   = effectiveYawDeg()   * (juce::MathConstants<float>::pi / 180.0f);
    const float pitchRad = effectivePitchDeg() * (juce::MathConstants<float>::pi / 180.0f);
    cam.cosYaw   = std::cos (yawRad);
    cam.sinYaw   = std::sin (yawRad);
    cam.cosPitch = std::cos (pitchRad);
    cam.sinPitch = std::sin (pitchRad);
    const AspectFit aspect (plot);
    // Give extra height to the time axis so peaks don't turn into tall
    // spikes. Compensate yaw for the deeper stage to keep the frequency
    // rail readable. Leave the user's camera controls and history intact.
    if (aspect.tall > 0.f)
    {
        const float ratio = (float) plot.getHeight() / (float) juce::jmax (1, plot.getWidth());
        cam.depthScale = 1.f + aspect.tall * juce::jmin (2.5f, std::sqrt (ratio) - 1.f);
        cam.sinYaw /= cam.depthScale;
        const float norm = std::hypot (cam.cosYaw, cam.sinYaw);
        cam.cosYaw /= norm;
        cam.sinYaw /= norm;
    }
    // Move the eye back on long strips, reducing the horizontal lean of tall
    // peaks at the near corners. The mesh, voxel culling and labels share this eye.
    cam.camDist = 3.70f + aspect.eyeOffset;

    const float legacyH = juce::jlimit (0.40f, 1.15f, 0.62f * juce::jlimit (0.55f, 1.45f, heightScale));
    // The maximum silk lift includes the arch and the wave displacement.
    const float peakH = 0.78f * heightScale * 1.085f;
    const float hBox = legacyH + aspect.extension * juce::jmax (0.f, peakH - legacyH);
    cam.pivotY = hBox * 0.34f;
    // Exact world-space pinhole eye point E = (eyeX, eyeY, eyeZ) corresponding to E_cam = (0, 0, -camDist)
    cam.eyeX   = -cam.camDist * cam.cosPitch * cam.sinYaw;
    cam.eyeY   =  cam.pivotY  + cam.camDist * cam.sinPitch;
    cam.eyeZ   = -cam.camDist * cam.cosPitch * cam.cosYaw / cam.depthScale;

    float minX =  1.0e9f, maxX = -1.0e9f;
    float minY =  1.0e9f, maxY = -1.0e9f;

    // 评估三维舞台八顶点 [-1.18, +1.18] x [-0.03, hBox] x [-1.0, +1.0] 的精确正交透视投影框
    const float xs[2] = { -1.18f, 1.18f };
    const float ys[2] = { -0.03f, hBox };
    const float zs[2] = { -1.00f, 1.00f };
    for (float wx : xs)
    {
        for (float wy : ys)
        {
            for (float wz : zs)
            {
                float px, py;
                cam.project (wx, wy, wz, px, py);
                minX = juce::jmin (minX, px); maxX = juce::jmax (maxX, px);
                minY = juce::jmin (minY, py); maxY = juce::jmax (maxY, py);
            }
        }
    }

    const float spanX = juce::jmax (0.10f, maxX - minX);
    const float spanY = juce::jmax (0.10f, maxY - minY);
    const bool labels = showLabels && ! PinkXP::shouldHideModuleGuides();
    const float side = juce::jlimit (0.f, 1.f, (std::abs (cam.sinYaw) - .60f) / .24f);
    const float padX = 12.f + (labels ? 22.f * side * side * (3.f - 2.f * side) : 0.f);
    const float availW = juce::jmax (16.f, (float) plot.getWidth() - padX);
    const float labelPadB = labels ? 16.0f : 4.0f;
    const float availH = (float) juce::jmax (16, plot.getHeight() - (int) labelPadB - 6);

    const float baseFit = 0.98f * juce::jmin (availW / spanX, availH / spanY);
    // Fit the entire rotated volume along the long axis. Keep the shorter
    // axis, zoom and all screen-space text independent of that adjustment.
    const float zoom = juce::jlimit (0.60f, 1.80f, camZoom);
    cam.fitX = (baseFit + aspect.wide * juce::jmax (0.f, 0.95f * availW / spanX - baseFit)) * zoom;
    cam.fitY = (baseFit + aspect.tall * juce::jmax (0.f, 0.95f * availH / spanY - baseFit)) * zoom;

    // 缩放围绕三维舞台几何中心，不产生偏心漂移
    const float midRawX = 0.5f * (minX + maxX);
    const float midRawY = 0.5f * (minY + maxY);
    const float plotCx  = (float) plot.getX() + (float) plot.getWidth() * 0.5f;
    const float plotCy  = (float) plot.getY() + ((float) plot.getHeight() - labelPadB * 0.45f) * 0.5f + 2.0f;
    cam.centerX = plotCx - midRawX * cam.fitX;
    cam.centerY = plotCy - midRawY * cam.fitY;

    lastCamFit_ = cam;
    return cam;
}

juce::Colour Spectrogram3DModule::valueToColour (float t) const noexcept
{
    const auto pid = spec3dToPaletteId (colourMode);
    const bool lightScene = useThemeColours() && (PinkXP::content.getPerceivedBrightness() > 0.50f);
    return y2k::palette::samplePalette (pid, t, lightScene);
}

juce::Colour Spectrogram3DModule::heatValueToColour (float t) noexcept
{
    return y2k::palette::samplePalette (y2k::palette::PaletteId::heat, t, false);
}

juce::Colour Spectrogram3DModule::themeValueToColour (float t) noexcept
{
    const bool lightCanvas = (PinkXP::content.getPerceivedBrightness() > 0.50f);
    return y2k::palette::samplePalette (y2k::palette::PaletteId::theme, t, lightCanvas);
}

// ----------------------------------------------------------
// 交互事件：画布左键拖拽 360° 轨道旋转 + 滚轮缩放 + 双击复位（受 View drag 开关控制）
// ----------------------------------------------------------
void Spectrogram3DModule::setViewDragEnabled (bool enabled)
{
    if (viewDragEnabled_ == enabled)
        return;
    viewDragEnabled_ = enabled;
    if (! viewDragEnabled_)
    {
        velYawDeg_       = 0.0f;
        velPitchDeg_     = 0.0f;
        glidingToPreset_ = false;
        if (draggingCamera_)
        {
            draggingCamera_ = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
        }
    }
    refreshControlPanel();
}

void Spectrogram3DModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

void Spectrogram3DModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);

    if (! viewDragEnabled_)
        return;
    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;
    if (! e.mods.isLeftButtonDown() || e.mods.isAltDown() || e.mods.isPopupMenu())
        return;
    if (getControlDrawerBounds().contains (e.getPosition()))
        return;

    const auto canvas = getCanvasBounds (getContentBounds());
    if (! canvas.contains (e.getPosition()))
        return;

    draggingCamera_  = true;
    glidingToPreset_ = false;
    velYawDeg_       = 0.0f;
    velPitchDeg_     = 0.0f;
    lastDragPos_     = e.getPosition();
    cameraHudAlpha_  = 1.0f;
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void Spectrogram3DModule::mouseDrag (const juce::MouseEvent& e)
{
    if (! viewDragEnabled_ || isPanelChromePointerActive())
    {
        if (draggingCamera_)
        {
            draggingCamera_ = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
        }
        ModulePanel::mouseDrag (e);
        return;
    }

    if (draggingCamera_)
    {
        const auto cur = e.getPosition();
        const auto d   = cur - lastDragPos_;
        lastDragPos_   = cur;

        if (d.x != 0 || d.y != 0)
        {
            const float dYaw   = (float) d.x * 0.48f;
            const float dPitch = (float) d.y * 0.34f;
            camYawDeg   = wrapDeg180 (camYawDeg + dYaw);
            camPitchDeg = clampBasePitchDeg (camPitchDeg + dPitch);
            velYawDeg_   = juce::jlimit (-180.0f, 180.0f, dYaw * 24.0f);
            velPitchDeg_ = juce::jlimit (-120.0f, 120.0f, dPitch * 24.0f);
            depthDir     = (effectiveYawDeg() > 4.0f) ? 1 : 0;
            cameraHudAlpha_ = 1.0f;

            imageCacheDirty = true;
            buildGlSnapshot();
            if (hoverActive || ! requestGlFrameOnly())
                repaint();
        }
        return;
    }

    ModulePanel::mouseDrag (e);
}

void Spectrogram3DModule::mouseUp (const juce::MouseEvent& e)
{
    if (draggingCamera_)
    {
        draggingCamera_ = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }
    ModulePanel::mouseUp (e);
}

void Spectrogram3DModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    draggingCamera_ = false;
    ModulePanel::mouseDoubleClick (e);
}

void Spectrogram3DModule::onResetExtraDefaults()
{
    resetCameraToPreset (CameraPreset::autoOrbit, false);
}

void Spectrogram3DModule::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (! viewDragEnabled_
        || e.mods.isCtrlDown() || e.mods.isCommandDown()
        || getControlDrawerBounds().contains (e.getPosition()))
    {
        ModulePanel::mouseWheelMove (e, wheel);
        return;
    }

    const auto canvas = getCanvasBounds (getContentBounds());
    if (canvas.contains (e.getPosition()) && std::fabs (wheel.deltaY) > 1.0e-4f)
    {
        camZoom          = juce::jlimit (0.60f, 1.80f, camZoom + wheel.deltaY * 0.22f);
        targetZoom_      = camZoom;
        glidingToPreset_ = false;
        cameraHudAlpha_  = 1.0f;
        refreshControlPanel();

        imageCacheDirty = true;
        buildGlSnapshot();
        if (hoverActive || ! requestGlFrameOnly())
            repaint();
        return;
    }

    ModulePanel::mouseWheelMove (e, wheel);
}

void Spectrogram3DModule::stepCameraAnimation (float dtSec,
                                               bool* outCameraMoved,
                                               bool* outHudChanged) noexcept
{
    bool cameraMoved = false;
    bool hudChanged  = false;
    if (! draggingCamera_)
    {
        if (glidingToPreset_)
        {
            const float k = 1.0f - std::exp (-dtSec * 11.0f);
            const float dy = wrapDeg180 (targetYawDeg_ - camYawDeg);
            const float dp = targetPitchDeg_ - camPitchDeg;
            const float dz = targetZoom_ - camZoom;
            camYawDeg   = wrapDeg180 (camYawDeg + dy * k);
            camPitchDeg = juce::jlimit (8.0f, 78.0f, camPitchDeg + dp * k);
            camZoom     = juce::jlimit (0.60f, 1.80f, camZoom + dz * k);
            cameraMoved = true;
            if (std::fabs (dy) < 0.15f && std::fabs (dp) < 0.15f && std::fabs (dz) < 0.005f)
            {
                camYawDeg        = targetYawDeg_;
                camPitchDeg      = targetPitchDeg_;
                camZoom          = targetZoom_;
                glidingToPreset_ = false;
            }
        }
        else if (std::fabs (velYawDeg_) > 0.25f || std::fabs (velPitchDeg_) > 0.25f)
        {
            camYawDeg   = wrapDeg180 (camYawDeg + velYawDeg_ * dtSec);
            camPitchDeg = clampBasePitchDeg (camPitchDeg + velPitchDeg_ * dtSec);
            const float damp = std::exp (-dtSec * 7.5f);
            velYawDeg_   *= damp;
            velPitchDeg_ *= damp;
            depthDir    = (effectiveYawDeg() > 4.0f) ? 1 : 0;
            cameraMoved = true;
        }

        if (cameraPreset == CameraPreset::autoOrbit)
        {
            orbitPhase_ += (double) dtSec * 0.42;
            depthDir     = (effectiveYawDeg() > 4.0f) ? 1 : 0;
            cameraMoved  = true;
        }

        if (cameraHudAlpha_ > 0.0f)
        {
            cameraHudAlpha_ = juce::jmax (0.0f, cameraHudAlpha_ - dtSec * 0.85f);
            if (cameraHudAlpha_ <= 0.01f)
                cameraHudAlpha_ = 0.0f;
            hudChanged = true;
        }
    }

    if (outCameraMoved != nullptr) *outCameraMoved = cameraMoved;
    if (outHudChanged  != nullptr) *outHudChanged  = hudChanged;
}

void Spectrogram3DModule::stepCameraAnimationForTest (float dtSec) noexcept
{
    stepCameraAnimation (juce::jmax (0.001f, dtSec), nullptr, nullptr);
}

// ----------------------------------------------------------
// onFrame —— 推进声学时间切片 + 丝绸微风 / 相机惯性 / 自动环绕动画
// ----------------------------------------------------------
void Spectrogram3DModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    if (! frame.has (AnalyserHub::Kind::Spectrum)) return;

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto plot   = canvas.reduced (2);
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8) return;

    if (historyLen <= 0 || historyRing.empty() || (int) liveSmoothMag_.size() != numBins)
        ensureHistory (defaultHistoryLen);

    const double now = juce::Time::getMillisecondCounterHiRes();
    float dtMs = 0.0f;
    if (std::isfinite (frame.dtSec) && frame.dtSec > 0.0f)
        dtMs = frame.dtSec * 1000.0f;
    else if (lastFrameMs > 0.0)
        dtMs = (float) (now - lastFrameMs);
    lastFrameMs = now;
    dtMs = juce::jlimit (0.0f, 250.0f, dtMs);
    const float dtSec = juce::jmax (0.001f, dtMs * 0.001f);

    simTime_ += (double) dtSec;

    // 相机惯性滑行 / 双击预设归位 / Auto Orbit / HUD 渐隐
    bool cameraMoved = false;
    bool hudChanged  = false;
    stepCameraAnimation (dtSec, &cameraMoved, &hudChanged);

    // 每帧连续采样声学频谱 + 快速时间包络抑制单窗相位拍频抖动，并在切片区间内连续积分能量/保峰（满帧率无丢峰）
    const double sr      = hub.getSampleRate();
    const double nyquist = (sr > 0.0) ? sr * 0.5 : 24000.0;
    if (std::abs (sr - tiltSampleRate_) > 1.0)
        rebuildBinTiltGain();

    const float fMin = activeMinFreqHz();
    const float fMax = juce::jmin (activeMaxFreqHz(), (float) (nyquist * 0.95));
    if (fMax > fMin)
    {
        hub.getSpectrumMagnitudesBlended (rowMagBuf, numBins, fMin, fMax, false, fftScale, activeFftSpec());

        const float atk = 1.0f - std::exp (-dtSec * 68.0f);
        const float rel = 1.0f - std::exp (-dtSec * 30.0f);
        const int n = juce::jmin (numBins, rowMagBuf.size());
        float eSum = 0.0f, bassSum = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float raw  = std::isfinite (rowMagBuf[i]) ? juce::jmax (0.0f, rowMagBuf[i]) : 0.0f;
            const float prev = liveSmoothMag_[(size_t) i];
            const float sm   = prev + (raw - prev) * ((raw >= prev) ? atk : rel);
            liveSmoothMag_[(size_t) i]    = sm;
            pendingEnergySum_[(size_t) i] += sm * sm;
            pendingPeakMag_[(size_t) i]   = juce::jmax (pendingPeakMag_[(size_t) i], sm);
            eSum += sm;
            if (i < n / 4)
                bassSum += sm;
        }
        for (int i = n; i < numBins; ++i)
            liveSmoothMag_[(size_t) i] = 0.0f;

        ++pendingSampleCount_;

        const float avgMag  = (n > 0) ? (eSum / (float) n) : 0.0f;
        const float bassMag = (n > 3) ? (bassSum / (float) (n / 4)) : 0.0f;
        const float eNorm   = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (juce::jmax (1.0e-5f, avgMag)) + 74.0f) / 48.0f);
        const float bNorm   = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (juce::jmax (1.0e-5f, bassMag)) + 68.0f) / 46.0f);
        liveAudioEnergy_ = liveAudioEnergy_ * 0.85f + eNorm * 0.15f;
        liveBassBreath_  = liveBassBreath_  * 0.82f + bNorm * 0.18f;
    }

    // 连续三维时间轴传送带：按当前模式纵深行数映射统一物理流速，亚切片相位 columnAccumulator ∈ [0, 1) 驱动每帧平滑位移
    const int   targetRows   = targetRowsForStyle();
    const float slicesPerSec = pixelsPerSecond * ((float) targetRows / 120.0f);
    columnAccumulator += dtSec * slicesPerSec;

    if (columnAccumulator >= 1.0f)
    {
        int nCommits = (int) std::floor (columnAccumulator);
        columnAccumulator -= (float) nCommits;
        if (historyLen > 0 && nCommits > historyLen)
            nCommits = historyLen;

        const float invCnt = 1.0f / (float) juce::jmax (1, pendingSampleCount_);
        commitScratchRow_.resize ((size_t) numBins);
        float commitPeak = 0.0f;
        for (int i = 0; i < numBins; ++i)
        {
            const float rms = std::sqrt (juce::jmax (0.0f, pendingEnergySum_[(size_t) i] * invCnt));
            const float val = 0.65f * rms + 0.35f * pendingPeakMag_[(size_t) i];
            commitScratchRow_[(size_t) i] = val;
            if (val > commitPeak) commitPeak = val;
        }

        for (int k = 0; k < nCommits; ++k)
            pushCommittedRow (commitScratchRow_);

        if (commitPeak <= 1.0e-6f)
            silentCommitRun_ = juce::jmin (historyLen + 16, silentCommitRun_ + nCommits);
        else
            silentCommitRun_ = 0;

        // 以最新平滑谱无缝播种下一周期，保证 slicePhase 1.0 -> 0.0 跨界处 C0 位置与高度 100% 连续
        for (int i = 0; i < numBins; ++i)
        {
            const float sm = liveSmoothMag_[(size_t) i];
            pendingEnergySum_[(size_t) i] = sm * sm;
            pendingPeakMag_[(size_t) i]   = sm;
        }
        pendingSampleCount_ = 1;
    }

    const float phaseFrac = juce::jlimit (0.0f, 0.9999f, columnAccumulator);
    const float invCnt    = 1.0f / (float) juce::jmax (1, pendingSampleCount_);
    liveFrontRow_.resize ((size_t) numBins);
    float frontPeak = 0.0f;
    for (int i = 0; i < numBins; ++i)
    {
        const float rms     = std::sqrt (juce::jmax (0.0f, pendingEnergySum_[(size_t) i] * invCnt));
        const float pending = 0.65f * rms + 0.35f * pendingPeakMag_[(size_t) i];
        const float curSm   = liveSmoothMag_[(size_t) i];
        const float fv      = curSm + (pending - curSm) * phaseFrac;
        liveFrontRow_[(size_t) i] = fv;
        if (fv > frontPeak) frontPeak = fv;
    }
    if (frontPeak > 1.0e-6f)
        silentCommitRun_ = 0;

    const bool hasIdleBreeze = (silkFlowPct > 0.01f)
                            && (isThemeExclusive() || renderStyle == StyleMode::floatingSilk
                             || renderStyle == StyleMode::cyberGrid
                             || renderStyle == StyleMode::joyRidges)
                            && ! PinkXP::isChromaKeySkin();
    const bool flatAndStationary = ! hasIdleBreeze
                                && historyLen > 0
                                && silentCommitRun_ >= (historyLen + 2)
                                && frontPeak <= 1.0e-6f
                                && ! cameraMoved
                                && ! hudChanged
                                && cameraPreset != CameraPreset::autoOrbit
                                && ! draggingCamera_
                                && ! glidingToPreset_
                                && ! hoverActive;
    if (flatAndStationary)
    {
        juce::uint64 skey = 14695981039346656037ull;
        auto mixK = [&skey] (juce::uint64 v) noexcept { skey ^= v; skey *= 1099511628211ull; };
        mixK ((juce::uint64) (juce::uint32) canvas.getWidth() | ((juce::uint64) (juce::uint32) canvas.getHeight() << 32));
        mixK (PinkXP::getAppearanceGeneration());
        mixK ((juce::uint64) isThemeExclusive());
        mixK ((juce::uint64) renderStyle | ((juce::uint64) colourMode << 8) | ((juce::uint64) (showGrid ? 1u : 0u) << 16)
              | ((juce::uint64) (showLabels ? 2u : 0u) << 16) | ((juce::uint64) (showRidges ? 4u : 0u) << 16));
        mixK ((juce::uint64) juce::roundToInt (effectiveYawDeg() * 100.0f)
              ^ ((juce::uint64) juce::roundToInt (effectivePitchDeg() * 100.0f) << 20)
              ^ ((juce::uint64) juce::roundToInt (camZoom * 1000.0f) << 40));
        if (skey == 0) skey = 1;
        if (settledSilentKey_ == skey)
            return;
        settledSilentKey_ = skey;
    }
    else
    {
        settledSilentKey_ = 0;
    }

    imageCacheDirty = true;

    const bool glActive = glDirectActive.load (std::memory_order_acquire);
    if (glActive || wantsGlSnapshot())
        buildGlSnapshot();

    if (glActive)
    {
        const float curYaw   = effectiveYawDeg();
        const float curPitch = effectivePitchDeg();
        const bool  camLabelDirty = (std::fabs (curYaw - lastOverlayYaw_) > 0.25f)
                                 || (std::fabs (curPitch - lastOverlayPitch_) > 0.25f)
                                 || (std::fabs (camZoom - lastOverlayZoom_) > 0.005f);
        if (camLabelDirty)
        {
            lastOverlayYaw_   = curYaw;
            lastOverlayPitch_ = curPitch;
            lastOverlayZoom_  = camZoom;
        }

        const bool wokeGl = requestGlFrameOnly();
        if (! wokeGl || cameraMoved || hudChanged || camLabelDirty)
        {
            const auto area = getFrameRepaintBounds();
            if (area.isEmpty()) repaint(); else repaint (area);
        }
        return;
    }

    // 脱离态软件浮窗（如 Steam Overlay 单 GL 模式）：onFrame 已由主窗 VBlankPacer 锁帧分发，
    // 直接标脏画布交由 FloatingModuleWindow::flushPacedRepaint() 同拍冲刷，彻底杜绝 30Hz 节流掉帧。
    const auto area = getFrameRepaintBounds();
    if (area.isEmpty())
        repaint();
    else
        repaint (area);
}

// ----------------------------------------------------------
// 三维透视舞台底网（随相机旋转实时展现三维空间透视纵深）
// ----------------------------------------------------------
void Spectrogram3DModule::drawStageFloorGrid (std::vector<float>& verts,
                                              const CameraFit& cam,
                                              juce::Rectangle<float> clip,
                                              bool darkScene,
                                              float pxUnit) const
{
    juce::ignoreUnused (clip);
    if (! showGrid || PinkXP::isChromaKeySkin())
        return;

    const auto& tokens = PinkXP::getSkinTokens();
    const auto  craft  = resolveSkinCraftProfile (tokens, darkScene, colourMode);
    const float frontZ = cam.frontEdgeZ();
    const float farZ   = -frontZ;
    const float outDir = (frontZ < 0.0f) ? -1.0f : 1.0f;

    const juce::Colour baseInk = useThemeColours()
                                     ? PinkXP::readableInkOn (PinkXP::content, 3.6f)
                                     : (craft.canvasDark ? juce::Colour (150, 175, 235)
                                                         : PinkXP::readableInkOn (PinkXP::content, 3.6f));
    const RgbaF railBase = RgbaF::from (baseInk);

    const auto skin = PinkXP::getCurrentSkin();
    if (PinkXP::isMillenniumSkin (skin))
    {
        // Fit the print to the actual X/Z floor. It then follows camera rotation,
        // occlusion, the low-resolution preview and the offline software raster.
        using Id = PinkXP::SkinId;
        const int columns = skin == Id::basementRave ? 36 : skin == Id::flipPhone ? 16 : 8;
        const int rows = skin == Id::midnightVCD ? 2 : skin == Id::flipPhone ? 8 : 4;
        auto project = [&] (float u, float v)
        {
            juce::Point<float> point;
            cam.project (2.36f * u - 1.18f, 0.0f, frontZ + v * (farZ - frontZ), point.x, point.y);
            return point;
        };
        auto line = [&] (float u, float v, float u1, float v1, RgbaF ink, float w)
        {
            const auto a = project (u, v), b = project (u1, v1);
            pushCrispSegment (verts, a.x, a.y, ink, b.x, b.y, ink, w, pxUnit);
        };
        for (int row = 0; row <= rows; ++row)
        {
            const float v = (float) row / (float) rows;
            const auto rail = craft.priRgba.withAlpha (row == 0 ? 0.66f : 0.24f);
            if (skin == Id::miniDV)
            {
                for (int col = 0; col <= columns; ++col)
                {
                    const float u = (float) col / columns;
                    line (juce::jmax (0.f, u - .021f), v, juce::jmin (1.f, u + .021f), v, rail, .9f);
                    line (u, juce::jmax (0.f, v - .031f), u, juce::jmin (1.f, v + .031f), rail, .9f);
                }
                continue;
            }
            if (skin == Id::airPop)
            {
                // Small pressure rings, kept on the projected floor plane.
                for (int col = 0; col < columns; ++col)
                {
                    const float u = (col + .5f) / columns;
                    const float z = .05f + v * .90f;
                    const auto rim = (col + row) % 2 == 0 ? rail : craft.secRgba.withAlpha (.31f);
                    for (int i = 0; i < 8; ++i)
                    {
                        constexpr float da = juce::MathConstants<float>::pi * .25f;
                        line (u + .018f * std::cos (da * i), z + .020f * std::sin (da * i),
                              u + .018f * std::cos (da * (i + 1)), z + .020f * std::sin (da * (i + 1)), rim, .74f);
                    }
                }
                continue;
            }
            if (skin == Id::redline)
            {
                for (const float x : { .06f, .94f })
                    line (x, v, x, juce::jmin (1.f, v + .24f), rail, 1.f);
                for (int k = 0; k < 3; ++k)
                {
                    const float u = .435f + k * .043f;
                    line (u, .9f * v, u + .042f, .9f * v + .08f, rail, 2.f);
                }
                continue;
            }
            if (skin == Id::midnightVCD)
            {
                // Two-channel karaoke bars with an unfilled lead-in.
                line (0, v, 1, v, rail, 0.75f);
                if (row != rows)
                    for (int i = 0; i < 8; ++i)
                        line (i * 0.125f, v + 0.08f, i * 0.125f + 0.10f, v + 0.08f,
                              craft.secRgba.withAlpha (row == 0 ? 0.52f : 0.31f), 1.35f);
                continue;
            }
            if (skin != Id::flipPhone && skin != Id::dolphinDeck)
                line (0, v, 1, v, rail, row == 0 ? 0.85f : 0.46f);
            for (int k = 0; k <= columns; ++k)
            {
                const float u = (float) k / (float) columns;
                const auto pt = project (u, v);
                if (skin == Id::flipPhone)
                    pushPixelRect (verts, pt.x, pt.y, 1.5f, 1.05f, rail, pxUnit);
                else if (skin == Id::dolphinDeck && k < columns)
                {
                    const float wave = (k % 2 == 0) ? 0.055f : -0.055f;
                    const float base = 0.06f + 0.88f * v;
                    line (u, base + wave, u + 0.125f, base - wave, rail, 0.73f);
                }
                else if (skin == Id::purikura && (k + row) % 2 == 0)
                    pushPixelCrossStar (verts, pt.x, pt.y, 2.7f, 0.9f,
                                        craft.secRgba.withAlpha (0.60f), rail, pxUnit);
                else if (row == 0 && skin == Id::blueberryMD)
                    line (u * 0.94f, 0, u * 0.94f + 0.06f, 1, railBase.withAlpha (0.24f), 0.72f);
                else if (row == 0 && skin == Id::basementRave)
                    line (u, 0, u, 1, railBase.withAlpha (0.19f), (k % 5 == 0) ? 1.65f : 0.42f);
            }
        }
        return;
    }

    if (craft.skin == CraftSkin::pinkXP)
    {
        // Pixel XP: segmented retro pixel-CAD inner lines + front ruler ticks + 4 corner L-brackets
        const RgbaF railNear = railBase.withAlpha (craft.canvasDark ? 0.22f : 0.19f);
        const RgbaF railFar  = railBase.withAlpha (craft.canvasDark ? 0.09f : 0.08f);
        const RgbaF frontBar = craft.priRgba.withAlpha (craft.canvasDark ? 0.50f : 0.46f);

        for (int k = 0; k <= 6; ++k)
        {
            const float u    = (float) k / 6.0f;
            const float wx   = (2.0f * u - 1.0f) * 1.18f;
            const bool  edge = (k == 0 || k == 6);
            if (edge)
            {
                float x0, y0, x1, y1;
                cam.project (wx, 0.0f, frontZ, x0, y0);
                cam.project (wx, 0.0f, farZ,   x1, y1);
                pushCrispSegment (verts, x0, y0, frontBar, x1, y1, railFar, 0.72f, pxUnit);
            }
            else
            {
                constexpr int kSegs = 9;
                for (int s = 0; s < kSegs; s += 2)
                {
                    const float t0 = (float) s / (float) kSegs;
                    const float t1 = (float) (s + 1) / (float) kSegs;
                    const float z0 = frontZ + (farZ - frontZ) * t0;
                    const float z1 = frontZ + (farZ - frontZ) * t1;
                    float x0, y0, x1, y1;
                    cam.project (wx, 0.0f, z0, x0, y0);
                    cam.project (wx, 0.0f, z1, x1, y1);
                    pushCrispSegment (verts, x0, y0, railNear.lerp (railFar, t0),
                                      x1, y1, railNear.lerp (railFar, t1), 0.64f, pxUnit);
                }
            }

            // Stepped pixel front tick
            float tx0, ty0, tx1, ty1;
            cam.project (wx, 0.0f, frontZ,                  tx0, ty0);
            cam.project (wx, 0.0f, frontZ + outDir * 0.055f, tx1, ty1);
            pushCrispSegment (verts, tx0, ty0, frontBar, tx1, ty1, frontBar, 0.78f, pxUnit);
        }

        for (int d = 0; d <= 4; ++d)
        {
            const float v  = (float) d / 4.0f;
            const float wz = frontZ + (farZ - frontZ) * v;
            if (d == 0)
            {
                float x0, y0, x1, y1;
                cam.project (-1.18f, 0.0f, wz, x0, y0);
                cam.project ( 1.18f, 0.0f, wz, x1, y1);
                pushCrispSegment (verts, x0, y0, frontBar, x1, y1, frontBar, 0.86f, pxUnit);
            }
            else
            {
                const RgbaF c = railNear.mulAlpha (1.0f - 0.52f * v);
                constexpr int kSegs = 11;
                for (int s = 0; s < kSegs; s += 2)
                {
                    const float wx0 = -1.18f + 2.36f * ((float) s / (float) kSegs);
                    const float wx1 = -1.18f + 2.36f * ((float) (s + 1) / (float) kSegs);
                    float x0, y0, x1, y1;
                    cam.project (wx0, 0.0f, wz, x0, y0);
                    cam.project (wx1, 0.0f, wz, x1, y1);
                    pushCrispSegment (verts, x0, y0, c, x1, y1, c, 0.62f, pxUnit);
                }
            }
        }

        // 4 projected corner pixel-CAD L-brackets + snapped corner anchor dots
        const float sxSigns[2] = { -1.0f, 1.0f };
        const float szSigns[2] = { -1.0f, 1.0f };
        for (float sxS : sxSigns)
        {
            for (float szS : szSigns)
            {
                const float wxC = sxS * 1.18f;
                const float wzC = szS * 1.00f;
                const bool  isFrontCorner = (wzC * frontZ > 0.0f);
                const float brAlpha = isFrontCorner ? (craft.canvasDark ? 0.78f : 0.72f)
                                                    : (craft.canvasDark ? 0.44f : 0.40f);
                const RgbaF brCol  = craft.priRgba.withAlpha (brAlpha);
                const RgbaF dotCol = craft.specOnCanvas.withAlpha (juce::jmin (1.0f, brAlpha + 0.14f));
                float cx, cy, ax, ay, bx, by;
                cam.project (wxC,                0.0f, wzC,                cx, cy);
                cam.project (sxS * (1.18f - 0.18f), 0.0f, wzC,             ax, ay);
                cam.project (wxC,                0.0f, szS * (1.00f - 0.16f), bx, by);
                pushCrispSegment (verts, cx, cy, brCol, ax, ay, brCol, 1.08f, pxUnit);
                pushCrispSegment (verts, cx, cy, brCol, bx, by, brCol, 1.08f, pxUnit);
                pushPixelRect (verts, cx, cy, 1.5f, 1.5f, dotCol, pxUnit);
            }
        }
        return;
    }

    if (craft.skin == CraftSkin::chrome)
    {
        // Millennium Chrome: dual-bevel metallic stage frame + specular cross-glints at front tick intersections
        const RgbaF innerGrid = railBase.withAlpha (craft.canvasDark ? 0.14f : 0.12f);
        const RgbaF farGrid   = railBase.withAlpha (craft.canvasDark ? 0.06f : 0.05f);
        const RgbaF outerDark = RgbaF::from (PinkXP::dark, craft.canvasDark ? 0.68f : 0.52f);
        const RgbaF innerSpec = craft.canvasDark
                                    ? RgbaF { 0.92f, 0.95f, 1.0f, 0.54f }
                                    : RgbaF::from (PinkXP::shdw.interpolatedWith (PinkXP::ink, 0.35f), 0.42f);
        const RgbaF glintCol  = craft.canvasDark
                                    ? RgbaF { 1.0f, 1.0f, 1.0f, 0.80f }
                                    : craft.specOnCanvas.withAlpha (0.74f);

        // Outer gunmetal bevel frame
        {
            float flX, flY, frX, frY, brX, brY, blX, blY;
            cam.project (-1.206f, 0.0f, frontZ * 1.022f, flX, flY);
            cam.project ( 1.206f, 0.0f, frontZ * 1.022f, frX, frY);
            cam.project ( 1.206f, 0.0f, farZ   * 1.022f, brX, brY);
            cam.project (-1.206f, 0.0f, farZ   * 1.022f, blX, blY);
            pushLine (verts, flX, flY, outerDark, frX, frY, outerDark, 0.96f, pxUnit);
            pushLine (verts, flX, flY, outerDark, blX, blY, outerDark.mulAlpha (0.55f), 0.82f, pxUnit);
            pushLine (verts, frX, frY, outerDark, brX, brY, outerDark.mulAlpha (0.55f), 0.82f, pxUnit);
            pushLine (verts, blX, blY, outerDark.mulAlpha (0.45f), brX, brY, outerDark.mulAlpha (0.45f), 0.66f, pxUnit);
        }

        // Inner grid + specular highlight frame
        for (int k = 0; k <= 6; ++k)
        {
            const float u  = (float) k / 6.0f;
            const float wx = (2.0f * u - 1.0f) * 1.18f;
            float x0, y0, x1, y1;
            cam.project (wx, 0.0f, frontZ, x0, y0);
            cam.project (wx, 0.0f, farZ,   x1, y1);
            const bool edge = (k == 0 || k == 6);
            pushLine (verts, x0, y0, edge ? innerSpec : innerGrid,
                      x1, y1, edge ? innerSpec.mulAlpha (0.42f) : farGrid,
                      edge ? 0.84f : 0.48f, pxUnit);
        }

        for (int d = 0; d <= 4; ++d)
        {
            const float v  = (float) d / 4.0f;
            const float wz = frontZ + (farZ - frontZ) * v;
            float x0, y0, x1, y1;
            cam.project (-1.18f, 0.0f, wz, x0, y0);
            cam.project ( 1.18f, 0.0f, wz, x1, y1);
            const RgbaF c = (d == 0) ? innerSpec : innerGrid.mulAlpha (1.0f - 0.55f * v);
            pushLine (verts, x0, y0, c, x1, y1, c, (d == 0) ? 0.94f : 0.46f, pxUnit);
        }

        // Specular cross-glints at front tick intersections
        for (int k = 0; k <= 6; ++k)
        {
            const float wx = (2.0f * ((float) k / 6.0f) - 1.0f) * 1.18f;
            float tx, ty, tw = 1.0f;
            cam.project (wx, 0.0f, frontZ, tx, ty, &tw);
            const float arm = 3.4f * juce::jlimit (0.70f, 1.35f, tw) * pxUnit;
            pushGlowFilament (verts, tx - arm, ty, glintCol, tx + arm, ty, glintCol, 0.88f, pxUnit);
            pushGlowFilament (verts, tx, ty - arm, glintCol, tx, ty + arm, glintCol, 0.88f, pxUnit);
            pushDiamondOrb (verts, tx, ty, 1.35f, 1.35f,
                            craft.canvasDark ? RgbaF { 1.0f, 1.0f, 1.0f, 0.95f } : glintCol, false, pxUnit);
        }
        return;
    }

    if (craft.skin == CraftSkin::modern)
    {
        // Modern Minimal: subdued minimal inner grid + ultra-clean studio hairline front calibrated tick marks
        const RgbaF railCol  = railBase.withAlpha (craft.canvasDark ? 0.105f : 0.09f);
        const RgbaF farCol   = railBase.withAlpha (craft.canvasDark ? 0.045f : 0.04f);
        const RgbaF frontCol = railBase.withAlpha (craft.canvasDark ? 0.30f  : 0.26f);
        const RgbaF tickMaj  = craft.priRgba.withAlpha (craft.canvasDark ? 0.48f : 0.44f);
        const RgbaF tickMin  = railBase.withAlpha (craft.canvasDark ? 0.26f : 0.22f);

        for (int k = 0; k <= 6; ++k)
        {
            const float wx = (2.0f * ((float) k / 6.0f) - 1.0f) * 1.18f;
            float x0, y0, x1, y1;
            cam.project (wx, 0.0f, frontZ, x0, y0);
            cam.project (wx, 0.0f, farZ,   x1, y1);
            pushLine (verts, x0, y0, railCol, x1, y1, farCol, 0.45f, pxUnit);
        }
        for (int d = 0; d <= 4; ++d)
        {
            const float v  = (float) d / 4.0f;
            const float wz = frontZ + (farZ - frontZ) * v;
            float x0, y0, x1, y1;
            cam.project (-1.18f, 0.0f, wz, x0, y0);
            cam.project ( 1.18f, 0.0f, wz, x1, y1);
            const RgbaF c = (d == 0) ? frontCol : railCol.mulAlpha (1.0f - 0.58f * v);
            pushLine (verts, x0, y0, c, x1, y1, c, (d == 0) ? 0.68f : 0.44f, pxUnit);
        }
        for (int n = 0; n <= 18; ++n)
        {
            const bool  major = (n % 3 == 0);
            const float wx    = (2.0f * ((float) n / 18.0f) - 1.0f) * 1.18f;
            const float tLen  = major ? 0.062f : 0.032f;
            float x0, y0, x1, y1;
            cam.project (wx, 0.0f, frontZ,                 x0, y0);
            cam.project (wx, 0.0f, frontZ + outDir * tLen, x1, y1);
            pushLine (verts, x0, y0, major ? tickMaj : tickMin,
                      x1, y1, major ? tickMaj : tickMin, major ? 0.62f : 0.46f, pxUnit);
        }
        return;
    }

    if (craft.skin == CraftSkin::glass)
    {
        // Frosted Glass: soft translucent frosted-glass mirror plate quad + crisp refractive front glass bevel edge
        float flX, flY, frX, frY, brX, brY, blX, blY;
        cam.project (-1.18f, 0.0f, frontZ, flX, flY);
        cam.project ( 1.18f, 0.0f, frontZ, frX, frY);
        cam.project ( 1.18f, 0.0f, farZ,   brX, brY);
        cam.project (-1.18f, 0.0f, farZ,   blX, blY);

        const RgbaF plateBase = craft.canvasDark
                                    ? craft.priRgba.mixWhite (0.58f)
                                    : RgbaF::from (craft.primaryAccent.interpolatedWith (PinkXP::shdw, 0.35f));
        pushQuad (verts,
                  blX, blY, plateBase.withAlpha (craft.canvasDark ? 0.038f : 0.034f),
                  brX, brY, plateBase.withAlpha (craft.canvasDark ? 0.038f : 0.034f),
                  frX, frY, plateBase.withAlpha (craft.canvasDark ? 0.078f : 0.072f),
                  flX, flY, plateBase.withAlpha (craft.canvasDark ? 0.078f : 0.072f));

        const RgbaF glassGrid = (craft.canvasDark ? RgbaF { 0.88f, 0.94f, 1.0f, 0.14f } : railBase.withAlpha (0.11f));
        for (int k = 0; k <= 6; ++k)
        {
            const float wx = (2.0f * ((float) k / 6.0f) - 1.0f) * 1.18f;
            float x0, y0, x1, y1;
            cam.project (wx, 0.0f, frontZ, x0, y0);
            cam.project (wx, 0.0f, farZ,   x1, y1);
            const bool edge = (k == 0 || k == 6);
            pushLine (verts, x0, y0, edge ? glassGrid.mulAlpha (2.1f) : glassGrid,
                      x1, y1, glassGrid.mulAlpha (0.42f), edge ? 0.72f : 0.46f, pxUnit);
        }
        for (int d = 1; d <= 4; ++d)
        {
            const float v  = (float) d / 4.0f;
            const float wz = frontZ + (farZ - frontZ) * v;
            float x0, y0, x1, y1;
            cam.project (-1.18f, 0.0f, wz, x0, y0);
            cam.project ( 1.18f, 0.0f, wz, x1, y1);
            const RgbaF c = glassGrid.mulAlpha (1.0f - 0.55f * v);
            pushLine (verts, x0, y0, c, x1, y1, c, 0.46f, pxUnit);
        }

        // Refractive front glass bevel edge
        if (craft.canvasDark)
        {
            const RgbaF sheen = plateBase.withAlpha (0.24f);
            const RgbaF rim   = RgbaF { 0.96f, 0.98f, 1.0f, 0.68f };
            pushLine (verts, flX, flY, sheen, frX, frY, sheen, 2.05f, pxUnit);
            pushLine (verts, flX, flY, rim,   frX, frY, rim,   0.78f, pxUnit);
        }
        else
        {
            const RgbaF prismOuter = craft.priRgba.scaleRgb (0.76f).withAlpha (0.48f);
            const RgbaF whiteInner = RgbaF { 1.0f, 1.0f, 1.0f, 0.86f };
            float inL_x, inL_y, inR_x, inR_y;
            cam.project (-1.18f, 0.0f, frontZ - outDir * 0.016f, inL_x, inL_y);
            cam.project ( 1.18f, 0.0f, frontZ - outDir * 0.016f, inR_x, inR_y);
            pushLine (verts, flX,   flY,   prismOuter, frX,   frY,   prismOuter, 0.92f, pxUnit);
            pushLine (verts, inL_x, inL_y, whiteInner, inR_x, inR_y, whiteInner, 0.72f, pxUnit);
        }
        return;
    }

    if (craft.skin == CraftSkin::neon)
    {
        // Neon Cyber: glowing synthwave perspective rails + dual-pass laser threshold bar
        const RgbaF neonRailNear = craft.priRgba.withAlpha (craft.canvasDark ? 0.30f : 0.26f);
        const RgbaF neonRailFar  = craft.priRgba.withAlpha (craft.canvasDark ? 0.09f : 0.08f);
        const RgbaF sideGlow     = craft.priRgba.withAlpha (craft.canvasDark ? 0.22f : 0.20f);
        const RgbaF sideCore     = (craft.canvasDark ? craft.priRgba.mixWhite (0.48f) : craft.priRgba).withAlpha (0.64f);

        for (int k = 0; k <= 6; ++k)
        {
            const float wx = (2.0f * ((float) k / 6.0f) - 1.0f) * 1.18f;
            float x0, y0, x1, y1;
            cam.project (wx, 0.0f, frontZ, x0, y0);
            cam.project (wx, 0.0f, farZ,   x1, y1);
            if (k == 0 || k == 6)
            {
                pushLine (verts, x0, y0, sideGlow, x1, y1, sideGlow.mulAlpha (0.35f), 2.00f, pxUnit);
                pushLine (verts, x0, y0, sideCore, x1, y1, neonRailFar,               0.76f, pxUnit);
            }
            else
            {
                pushLine (verts, x0, y0, neonRailNear, x1, y1, neonRailFar, 0.54f, pxUnit);
            }
        }

        const RgbaF latBase = craft.secRgba.mixRgb (craft.priRgba, 0.45f);
        for (int d = 1; d <= 4; ++d)
        {
            const float v  = (float) d / 4.0f;
            const float wz = frontZ + (farZ - frontZ) * v;
            float x0, y0, x1, y1;
            cam.project (-1.18f, 0.0f, wz, x0, y0);
            cam.project ( 1.18f, 0.0f, wz, x1, y1);
            const RgbaF c = latBase.withAlpha ((craft.canvasDark ? 0.24f : 0.20f) * (1.0f - 0.55f * v));
            pushLine (verts, x0, y0, c, x1, y1, c, 0.52f, pxUnit);
        }

        float flX, flY, frX, frY;
        cam.project (-1.18f, 0.0f, frontZ, flX, flY);
        cam.project ( 1.18f, 0.0f, frontZ, frX, frY);
        const RgbaF outerBloom = craft.secRgba.withAlpha (craft.canvasDark ? 0.32f : 0.36f);
        const RgbaF innerTube  = craft.priRgba.withAlpha (0.68f);
        const RgbaF hotCore    = (craft.canvasDark ? craft.secRgba.mixWhite (0.82f) : craft.priRgba.scaleRgb (0.78f)).withAlpha (0.94f);
        pushLine (verts, flX, flY, outerBloom, frX, frY, outerBloom, 2.95f, pxUnit);
        pushLine (verts, flX, flY, innerTube,  frX, frY, innerTube,  1.35f, pxUnit);
        pushLine (verts, flX, flY, hotCore,    frX, frY, hotCore,    0.66f, pxUnit);
        return;
    }

    // CRT Terminal: oscilloscope phosphor graticule + crosshairs at intersections & calibrated front scope ticks
    const RgbaF phosBase = craft.canvasDark ? craft.priRgba.mixWhite (0.22f) : craft.priRgba.scaleRgb (0.76f);
    const RgbaF phosLine = phosBase.withAlpha (craft.canvasDark ? 0.13f : 0.11f);
    const RgbaF phosFar  = phosBase.withAlpha (craft.canvasDark ? 0.06f : 0.05f);
    const RgbaF phosBar  = phosBase.withAlpha (craft.canvasDark ? 0.44f : 0.40f);

    for (int k = 0; k <= 6; ++k)
    {
        const float wx = (2.0f * ((float) k / 6.0f) - 1.0f) * 1.18f;
        float x0, y0, x1, y1;
        cam.project (wx, 0.0f, frontZ, x0, y0);
        cam.project (wx, 0.0f, farZ,   x1, y1);
        pushLine (verts, x0, y0, phosLine, x1, y1, phosFar, (k == 3) ? 0.62f : 0.46f, pxUnit);
    }
    for (int d = 0; d <= 4; ++d)
    {
        const float v  = (float) d / 4.0f;
        const float wz = frontZ + (farZ - frontZ) * v;
        float x0, y0, x1, y1;
        cam.project (-1.18f, 0.0f, wz, x0, y0);
        cam.project ( 1.18f, 0.0f, wz, x1, y1);
        const RgbaF c = (d == 0) ? phosBar : phosLine.mulAlpha (1.0f - 0.50f * v);
        pushLine (verts, x0, y0, c, x1, y1, c, (d == 0) ? 0.78f : 0.46f, pxUnit);
    }

    // Oscilloscope '+' graticule crosshairs at all 7 x 5 intersections
    for (int d = 0; d <= 4; ++d)
    {
        const float v  = (float) d / 4.0f;
        const float wz = frontZ + (farZ - frontZ) * v;
        const RgbaF ch = phosBase.withAlpha ((craft.canvasDark ? 0.52f : 0.48f) * (1.0f - 0.45f * v));
        for (int k = 0; k <= 6; ++k)
        {
            const float wx = (2.0f * ((float) k / 6.0f) - 1.0f) * 1.18f;
            float ix, iy, iw = 1.0f;
            cam.project (wx, 0.0f, wz, ix, iy, &iw);
            const float arm = ((d == 0) ? 3.2f : 2.4f) * juce::jlimit (0.65f, 1.35f, iw) * pxUnit;
            pushGlowFilament (verts, ix - arm, iy, ch, ix + arm, iy, ch, 0.85f, pxUnit);
            pushGlowFilament (verts, ix, iy - arm, ch, ix, iy + arm, ch, 0.85f, pxUnit);
        }
    }

    // Calibrated front & side-rail horizontal oscilloscope subdivisions
    for (int n = 0; n <= 24; ++n)
    {
        const bool  major = (n % 4 == 0);
        const float wx    = (2.0f * ((float) n / 24.0f) - 1.0f) * 1.18f;
        const float tLen  = major ? 0.055f : 0.028f;
        float x0, y0, x1, y1;
        cam.project (wx, 0.0f, frontZ,                 x0, y0);
        cam.project (wx, 0.0f, frontZ + outDir * tLen, x1, y1);
        const RgbaF tc = phosBase.withAlpha (major ? 0.52f : 0.30f);
        pushGlowFilament (verts, x0, y0, tc, x1, y1, tc, major ? 0.90f : 0.72f, pxUnit);
    }
    for (int m = 1; m < 16; ++m)
    {
        const bool  major = (m % 4 == 0);
        const float v     = (float) m / 16.0f;
        const float wz    = frontZ + (farZ - frontZ) * v;
        const float hLen  = major ? 0.052f : 0.028f;
        const RgbaF tc    = phosBase.withAlpha ((major ? 0.44f : 0.24f) * (1.0f - 0.48f * v));
        for (float sideS : { -1.0f, 1.0f })
        {
            const float wxEdge = sideS * 1.18f;
            float x0, y0, x1, y1;
            cam.project (wxEdge,                 0.0f, wz, x0, y0);
            cam.project (wxEdge - sideS * hLen,  0.0f, wz, x1, y1);
            pushGlowFilament (verts, x0, y0, tc, x1, y1, tc, major ? 0.84f : 0.68f, pxUnit);
        }
    }
}

// ----------------------------------------------------------
// buildSceneVertices —— 六大 3D 模式 + 360° 透视相机统一几何生成
// ----------------------------------------------------------
void Spectrogram3DModule::buildSceneVertices (std::vector<float>& outVerts,
                                              juce::Rectangle<int> canvas,
                                              juce::Rectangle<int> plot,
                                              bool includeWellBackplate,
                                              float rasterScale)
{
    outVerts.clear();
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8)
        return;

    const float pxUnit = (rasterScale < 0.999f)
                             ? (0.88f / juce::jmax (0.08f, rasterScale))
                             : 1.0f;

    if (historyLen <= 0 || historyRing.empty())
        ensureHistory (defaultHistoryLen);

    const auto curAppGen = PinkXP::getAppearanceGeneration();
    if (curAppGen != paletteAppearanceGen_)
    {
        depthPalettesDirty    = true;
        paletteAppearanceGen_ = curAppGen;
    }

    const auto cam = computeCameraFit (plot);
    // 更新玩具脉冲方向向量（沿三维时间后退方向）
    {
        float fx0, fy0, fx1, fy1;
        cam.project (0.0f, 0.0f, -1.0f, fx0, fy0);
        cam.project (0.0f, 0.0f,  1.0f, fx1, fy1);
        const float dx = fx1 - fx0, dy = fy1 - fy0;
        const float l  = std::hypot (dx, dy);
        if (l > 1.0e-3f) { projSlantX = dx / l; projSlantY = -dy / l; }
    }

    const auto& tokens              = PinkXP::getSkinTokens();
    const bool  transparentBackdrop = PinkXP::isTransparentBackdrop();
    const bool  greenBackdrop       = PinkXP::isGreenScreenBackdrop();
    const bool  darkScene           = (! useThemeColours()) || (PinkXP::content.getPerceivedBrightness() <= 0.55f);
    const auto  craft               = resolveSkinCraftProfile (tokens, darkScene, colourMode);

    const bool camChanged = (! stageFloorCamValid_)
        || stageFloorCam_.cosYaw   != cam.cosYaw
        || stageFloorCam_.sinYaw   != cam.sinYaw
        || stageFloorCam_.cosPitch != cam.cosPitch
        || stageFloorCam_.sinPitch != cam.sinPitch
        || stageFloorCam_.fitX     != cam.fitX
        || stageFloorCam_.fitY     != cam.fitY
        || stageFloorCam_.depthScale != cam.depthScale
        || stageFloorCam_.centerX  != cam.centerX
        || stageFloorCam_.centerY  != cam.centerY
        || stageFloorCam_.camDist  != cam.camDist
        || stageFloorCam_.pivotY   != cam.pivotY;

    if (stageFloorCanvas_       != canvas
        || stageFloorPlot_      != plot
        || stageFloorAppGen_    != curAppGen
        || stageFloorColMode_   != colourMode
        || stageFloorShowGrid_  != showGrid
        || stageFloorBackplate_ != includeWellBackplate
        || stageFloorPxUnit_    != pxUnit
        || camChanged)
    {
        stageFloorVertsCache_.clear();
        if (includeWellBackplate)
            appendWellFrame (stageFloorVertsCache_, canvas, PinkXP::content);
        drawStageFloorGrid (stageFloorVertsCache_, cam, plot.toFloat(), darkScene, pxUnit);

        stageFloorCanvas_    = canvas;
        stageFloorPlot_      = plot;
        stageFloorAppGen_    = curAppGen;
        stageFloorColMode_   = colourMode;
        stageFloorShowGrid_  = showGrid;
        stageFloorBackplate_ = includeWellBackplate;
        stageFloorPxUnit_    = pxUnit;
        stageFloorCam_       = cam;
        stageFloorCamValid_  = true;
    }
    outVerts.assign (stageFloorVertsCache_.begin(), stageFloorVertsCache_.end());

    const int  targetRows = targetRowsForStyle();
    const int sculpture = isThemeExclusive() ? y2k::exclusive::index() : -1;
    const bool allowIdleMesh = (sculpture >= 0 || renderStyle == StyleMode::floatingSilk
                             || renderStyle == StyleMode::cyberGrid
                             || renderStyle == StyleMode::joyRidges)
                            && ! tokens.isChromaKey;
    if (frameCount <= 0 && ! allowIdleMesh)
        return;

    const int effCommitted = (frameCount > 0) ? juce::jmin (targetRows, frameCount) : targetRows;
    if (depthPalettesDirty || depthPalettesRows != targetRows || depthPalettesRgba_.empty())
        rebuildDepthPalettes (targetRows);

    const int lutMaxIdx = juce::jmax (0, (int) depthPalettesRgba_.size() - 1);
    auto lutRowAt = [&] (const std::vector<std::array<DepthRgba, kPaletteLevels>>& lut, float df) noexcept -> const DepthRgba*
    {
        const int di = (df <= 0.0f) ? 0 : (df >= 1.0f ? lutMaxIdx : (int) (df * (float) lutMaxIdx + 0.5f));
        return lut[(size_t) di].data();
    };
    auto rgbaFromLut = [] (const DepthRgba& d) noexcept -> RgbaF
    {
        return { d.r, d.g, d.b, d.a };
    };
    auto rgbaFromLutA = [] (const DepthRgba& d, float a) noexcept -> RgbaF
    {
        return { d.r, d.g, d.b, juce::jlimit (0.0f, 1.0f, a) };
    };

    const float slicePhase = (frameCount > 0) ? juce::jlimit (0.0f, 0.9999f, columnAccumulator) : 0.0f;
    const float hMaxWorld  = 0.78f * juce::jlimit (0.3f, 2.0f, heightScale);
    const float inv255     = 1.0f / 255.0f;
    const bool  hasLiveFront = ((int) liveFrontRow_.size() == numBins) && (frameCount > 0);

    // ----------------------------------------------------------
    // Mode 5: Voxel Pillars（三面立体受光三维像素晶柱 —— 连续传送带 + 针孔视点精确水平距离排序与面剔除）
    //   · 彻底取消跨步采样 (rowStride = 1)，每排晶柱一旦生成高度恒定不变，随 slicePhase 平滑向后滑行；
    //   · 按真实三维视点 (eyeX, eyeZ) 到柱底中心的精确水平欧氏距离平方降序排列，并用视点与六面平面的有向位置判定可见面，
    //     即使将视角拉平到时间轴侧面 (±90° / 低仰角 8°)，近排到远排透视遮挡依然 100% 物理精确。
    // ----------------------------------------------------------
    if (sculpture < 0 && renderStyle == StyleMode::voxelPillars)
    {
        // All distance keys are derived from this shared camera and scroll
        // phase. Reject an invalid frame before populating the sort buffer.
        if (! std::isfinite (cam.eyeX) || ! std::isfinite (cam.eyeZ) || ! std::isfinite (slicePhase))
            return;

        constexpr int kVoxCols = 30;
        const int voxRows = targetRows;
        const auto ridge = resolveRidgeStyle (tokens, showRidges, darkScene, colourMode);

        const float cellScale = (craft.skin == CraftSkin::pinkXP) ? 1.03f
                              : (craft.skin == CraftSkin::modern) ? 0.84f
                              : (craft.skin == CraftSkin::neon)   ? 0.92f
                              : (craft.skin == CraftSkin::crt)    ? 0.94f
                                                                  : 0.97f;
        const float stepZ     = 2.0f / (float) juce::jmax (1, voxRows);
        const float cellHalfW = (2.36f / (float) kVoxCols) * 0.37f * cellScale;
        const float cellHalfD = stepZ * 0.37f * cellScale;
        const int   floorCut  = tokens.isChromaKey ? 14 : 4;

        voxelItems_.clear();
        voxelItems_.reserve ((size_t) ((effCommitted + 1) * kVoxCols));

        const int firstSlot = hasLiveFront ? -1 : 0;
        for (int slot = firstSlot; slot < effCommitted; ++slot)
        {
            const std::vector<float>* rowPtr = nullptr;
            if (slot < 0)
            {
                rowPtr = &liveFrontRow_;
            }
            else
            {
                if (slot >= frameCount)
                    continue;
                const int readIdx = (writeIdx - 1 - slot + historyLen * 4) % historyLen;
                rowPtr = &historyRing[(size_t) readIdx];
            }

            const float centerWz = -1.0f + ((float) slot + 0.5f + slicePhase) * stepZ;
            const float z0 = juce::jmax (-1.0f, centerWz - cellHalfD);
            const float z1 = juce::jmin ( 1.0f, centerWz + cellHalfD);
            if (z1 - z0 < 0.004f)
                continue;

            const float midZ      = 0.5f * (z0 + z1);
            const float depthFrac = juce::jlimit (0.0f, 1.0f, (midZ + 1.0f) * 0.5f);
            const float exitFade  = (depthFrac > 0.88f)
                                        ? juce::jlimit (0.0f, 1.0f, (1.0f - depthFrac) / 0.12f)
                                        : 1.0f;
            if (exitFade <= 0.005f)
                continue;

            const auto& row = *rowPtr;
            for (int c = 0; c < kVoxCols; ++c)
            {
                // Mirror whole groups so a non-divisible bin count cannot shift peaks.
                const int sourceCol = reverseFrequency ? kVoxCols - 1 - c : c;
                const int b0 = (sourceCol * numBins) / kVoxCols;
                const int b1 = juce::jmax (b0 + 1, ((sourceCol + 1) * numBins) / kVoxCols);
                int maxIdx = 0;
                for (int b = b0; b < b1 && b < numBins; ++b)
                {
                    const float gain = (b < (int) binTiltGain_.size()) ? binTiltGain_[(size_t) b] : 1.0f;
                    const float mag  = juce::jlimit (0.0f, 1.0f, row[(size_t) b] * gain);
                    const int   idx  = (int) magToIdx[(size_t) juce::jlimit (0, 4095, (int) (mag * 4095.0f))];
                    if (idx > maxIdx) maxIdx = idx;
                }
                if (maxIdx <= floorCut)
                    continue;

                const float u  = ((float) c + 0.5f) / (float) kVoxCols;
                const float wx = (2.0f * u - 1.0f) * 1.18f;
                const float x0 = wx - cellHalfW;
                const float x1 = wx + cellHalfW;
                const float wh = juce::jmax (0.022f, (float) maxIdx * inv255 * hMaxWorld);

                // Vertical prisms on Y=0 have an exact separating-plane depth order determined solely by 2D (X, Z) distance to (eyeX, eyeZ)
                const float dxEye = wx   - cam.eyeX;
                const float dzEye = (midZ - cam.eyeZ) * cam.depthScale;
                const float dist2 = dxEye * dxEye + dzEye * dzEye;

                voxelItems_.push_back ({ wx, x0, x1, z0, z1, wh, depthFrac, exitFade, dist2, (uint8_t) maxIdx });
            }
        }

        std::sort (voxelItems_.begin(), voxelItems_.end(),
                   [] (const VoxelPillarItem& a, const VoxelPillarItem& b) noexcept
                   {
                       return a.dist2 > b.dist2;
                   });

        outVerts.reserve (outVerts.size() + voxelItems_.size() * 720);
        const RgbaF fadeBgRgba = RgbaF::from (depthFadeTarget_, depthTransparent_ ? 0.0f : 1.0f);
        const bool  translucentGlass = (craft.skin == CraftSkin::glass) && (! tokens.isChromaKey);

        auto emitBoxFaces = [&] (float x0, float x1, float yBot, float yTop, float z0, float z1,
                                 const RgbaF& fTop, const RgbaF& fFront, const RgbaF& fSide)
        {
            float tx0z0_x, tx0z0_y, tx1z0_x, tx1z0_y, tx1z1_x, tx1z1_y, tx0z1_x, tx0z1_y;
            float bx0z0_x, bx0z0_y, bx1z0_x, bx1z0_y, bx1z1_x, bx1z1_y, bx0z1_x, bx0z1_y;
            cam.project (x0, yTop, z0, tx0z0_x, tx0z0_y);
            cam.project (x1, yTop, z0, tx1z0_x, tx1z0_y);
            cam.project (x1, yTop, z1, tx1z1_x, tx1z1_y);
            cam.project (x0, yTop, z1, tx0z1_x, tx0z1_y);
            cam.project (x0, yBot, z0, bx0z0_x, bx0z0_y);
            cam.project (x1, yBot, z0, bx1z0_x, bx1z0_y);
            cam.project (x1, yBot, z1, bx1z1_x, bx1z1_y);
            cam.project (x0, yBot, z1, bx0z1_x, bx0z1_y);

            if (cam.eyeX < x0)
                pushQuad (outVerts, tx0z1_x, tx0z1_y, fSide, tx0z0_x, tx0z0_y, fSide, bx0z0_x, bx0z0_y, fSide, bx0z1_x, bx0z1_y, fSide);
            else if (cam.eyeX > x1)
                pushQuad (outVerts, tx1z0_x, tx1z0_y, fSide, tx1z1_x, tx1z1_y, fSide, bx1z1_x, bx1z1_y, fSide, bx1z0_x, bx1z0_y, fSide);

            if (cam.eyeZ < z0)
                pushQuad (outVerts, tx0z0_x, tx0z0_y, fFront, tx1z0_x, tx1z0_y, fFront, bx1z0_x, bx1z0_y, fFront, bx0z0_x, bx0z0_y, fFront);
            else if (cam.eyeZ > z1)
                pushQuad (outVerts, tx1z1_x, tx1z1_y, fFront, tx0z1_x, tx0z1_y, fFront, bx0z1_x, bx0z1_y, fFront, bx1z1_x, bx1z1_y, fFront);

            if (cam.eyeY > yTop)
                pushQuad (outVerts, tx0z1_x, tx0z1_y, fTop, tx1z1_x, tx1z1_y, fTop, tx1z0_x, tx1z0_y, fTop, tx0z0_x, tx0z0_y, fTop);
        };

        for (const auto& item : voxelItems_)
        {
            RgbaF cBase = rgbaFromLut (lutRowAt (depthPalettesRgba_, item.depthFrac)[item.maxIdx]);
            if (item.exitFade < 0.999f)
            {
                if (depthTransparent_)
                {
                    cBase = cBase.mulAlpha (item.exitFade);
                }
                else
                {
                    const float k = item.exitFade;
                    cBase = {
                        fadeBgRgba.r + (cBase.r - fadeBgRgba.r) * k,
                        fadeBgRgba.g + (cBase.g - fadeBgRgba.g) * k,
                        fadeBgRgba.b + (cBase.b - fadeBgRgba.b) * k,
                        cBase.a
                    };
                }
            }
            if (cBase.a <= 0.004f)
                continue;

            const float hNorm = (float) item.maxIdx * inv255;
            const float rimFade = (1.0f - 0.52f * item.depthFrac) * item.exitFade;

            // CRT VFD Phosphor Bar Matrix: darkened phosphor body + floating bright high-intensity VFD peak-cap wafer
            if (craft.skin == CraftSkin::crt)
            {
                const float capThick = juce::jlimit (0.014f, 0.022f, item.wh * 0.24f);
                const float gap      = juce::jlimit (0.0f, 0.009f, (item.wh - 0.032f) * 0.60f);
                const float bodyTop  = juce::jmax (0.0f, item.wh - capThick - gap);

                if (bodyTop > 0.006f)
                {
                    const RgbaF bFront = cBase.scaleRgb (darkScene ? 0.48f : 0.62f);
                    const RgbaF bTop   = cBase.scaleRgb (darkScene ? 0.58f : 0.72f);
                    const RgbaF bSide  = cBase.scaleRgb (darkScene ? 0.34f : 0.48f);
                    emitBoxFaces (item.x0, item.x1, 0.0f, bodyTop, item.z0, item.z1, bTop, bFront, bSide);
                }

                const float waferBot = juce::jmax (0.0f, item.wh - capThick);
                const RgbaF wTop   = cBase.mixWhite (darkScene ? 0.64f : 0.30f);
                const RgbaF wFront = cBase.mixWhite (darkScene ? 0.42f : 0.14f);
                const RgbaF wSide  = cBase.mixWhite (darkScene ? 0.18f : 0.04f);
                emitBoxFaces (item.x0, item.x1, waferBot, item.wh, item.z0, item.z1, wTop, wFront, wSide);

                if (showRidges && cam.eyeY > item.wh)
                {
                    float tx0z0_x, tx0z0_y, tx1z0_x, tx1z0_y, tx1z1_x, tx1z1_y, tx0z1_x, tx0z1_y;
                    cam.project (item.x0, item.wh, item.z0, tx0z0_x, tx0z0_y);
                    cam.project (item.x1, item.wh, item.z0, tx1z0_x, tx1z0_y);
                    cam.project (item.x1, item.wh, item.z1, tx1z1_x, tx1z1_y);
                    cam.project (item.x0, item.wh, item.z1, tx0z1_x, tx0z1_y);
                    const RgbaF pRim = (darkScene ? cBase.mixWhite (0.78f) : cBase.scaleRgb (0.65f)).withAlpha (0.72f * rimFade);
                    pushGlowFilament (outVerts, tx0z0_x, tx0z0_y, pRim, tx1z0_x, tx1z0_y, pRim, 0.96f, pxUnit);
                    pushGlowFilament (outVerts, tx1z0_x, tx1z0_y, pRim, tx1z1_x, tx1z1_y, pRim, 0.96f, pxUnit);
                    pushGlowFilament (outVerts, tx1z1_x, tx1z1_y, pRim, tx0z1_x, tx0z1_y, pRim, 0.96f, pxUnit);
                    pushGlowFilament (outVerts, tx0z1_x, tx0z1_y, pRim, tx0z0_x, tx0z0_y, pRim, 0.96f, pxUnit);
                }
                continue;
            }

            RgbaF cTop, cFront, cSide;
            if (craft.skin == CraftSkin::chrome)
            {
                // Polished Chrome Ingots: mirror-bright top cap + bright front + deep gunmetal side
                cTop   = cBase.mixWhite (darkScene ? 0.60f : 0.50f);
                cFront = darkScene ? cBase.mixWhite (0.14f) : cBase;
                cSide  = cBase.scaleRgb (0.44f);
            }
            else if (craft.skin == CraftSkin::modern)
            {
                // Architectural Studio Monoliths: sleek flat-shaded faces
                cTop   = cBase.mixWhite (darkScene ? 0.24f : 0.16f);
                cFront = cBase;
                cSide  = cBase.scaleRgb (darkScene ? 0.70f : 0.80f);
            }
            else if (craft.skin == CraftSkin::glass)
            {
                // Translucent Crystal Prisms: semi-translucent glass walls + crisp darkened prism facets on light canvases
                const float gAlpha = translucentGlass ? (0.64f + 0.16f * hNorm) : cBase.a;
                cTop   = (darkScene ? cBase.mixWhite (0.48f) : cBase.mixWhite (0.14f))
                             .withAlpha (translucentGlass ? juce::jmin (0.90f, gAlpha + 0.10f) : cBase.a);
                cFront = (darkScene ? cBase.mixWhite (0.14f) : cBase.scaleRgb (0.84f)).withAlpha (gAlpha);
                cSide  = cBase.scaleRgb (darkScene ? 0.74f : 0.66f)
                              .withAlpha (translucentGlass ? (gAlpha * 0.90f) : cBase.a);
            }
            else if (craft.skin == CraftSkin::neon)
            {
                // Holo-Neon Cyberpunk Skyline: dark obsidian skyscraper walls + blazing neon rooftop caps
                const float secShift = juce::jlimit (0.0f, 0.58f, (hNorm - 0.52f) * 1.25f);
                const RgbaF neonRoof = cBase.mixRgb (craft.secRgba, secShift);
                cTop   = neonRoof.mixWhite (darkScene ? 0.38f : 0.18f);
                cFront = cBase.scaleRgb (darkScene ? 0.25f : 0.34f);
                cSide  = cBase.scaleRgb (darkScene ? 0.17f : 0.24f);
            }
            else
            {
                // Win98 Isometric Pixel Blocks: high-contrast dual-tone bevel faces
                cTop   = cBase.mixWhite (darkScene ? 0.44f : 0.34f);
                cFront = cBase;
                cSide  = cBase.scaleRgb (darkScene ? 0.50f : 0.62f);
            }

            float tx0z0_x, tx0z0_y, tx1z0_x, tx1z0_y, tx1z1_x, tx1z1_y, tx0z1_x, tx0z1_y;
            float bx0z0_x, bx0z0_y, bx1z0_x, bx1z0_y, bx1z1_x, bx1z1_y, bx0z1_x, bx0z1_y;
            cam.project (item.x0, item.wh, item.z0, tx0z0_x, tx0z0_y);
            cam.project (item.x1, item.wh, item.z0, tx1z0_x, tx1z0_y);
            cam.project (item.x1, item.wh, item.z1, tx1z1_x, tx1z1_y);
            cam.project (item.x0, item.wh, item.z1, tx0z1_x, tx0z1_y);
            cam.project (item.x0, 0.0f,    item.z0, bx0z0_x, bx0z0_y);
            cam.project (item.x1, 0.0f,    item.z0, bx1z0_x, bx1z0_y);
            cam.project (item.x1, 0.0f,    item.z1, bx1z1_x, bx1z1_y);
            cam.project (item.x0, 0.0f,    item.z1, bx0z1_x, bx0z1_y);

            // Exact pinhole half-space face visibility: draw each box face iff camera eye lies strictly on its outward side
            if (cam.eyeX < item.x0)
                pushQuad (outVerts, tx0z1_x, tx0z1_y, cSide, tx0z0_x, tx0z0_y, cSide, bx0z0_x, bx0z0_y, cSide, bx0z1_x, bx0z1_y, cSide);
            else if (cam.eyeX > item.x1)
                pushQuad (outVerts, tx1z0_x, tx1z0_y, cSide, tx1z1_x, tx1z1_y, cSide, bx1z1_x, bx1z1_y, cSide, bx1z0_x, bx1z0_y, cSide);

            if (cam.eyeZ < item.z0)
                pushQuad (outVerts, tx0z0_x, tx0z0_y, cFront, tx1z0_x, tx1z0_y, cFront, bx1z0_x, bx1z0_y, cFront, bx0z0_x, bx0z0_y, cFront);
            else if (cam.eyeZ > item.z1)
                pushQuad (outVerts, tx1z1_x, tx1z1_y, cFront, tx0z1_x, tx0z1_y, cFront, bx0z1_x, bx0z1_y, cFront, bx1z1_x, bx1z1_y, cFront);

            if (cam.eyeY > item.wh)
                pushQuad (outVerts, tx0z1_x, tx0z1_y, cTop, tx1z1_x, tx1z1_y, cTop, tx1z0_x, tx1z0_y, cTop, tx0z0_x, tx0z0_y, cTop);

            // Skin-specific micro-edge craftsmanship
            if (craft.skin == CraftSkin::neon)
            {
                const float secShift = juce::jlimit (0.0f, 0.58f, (hNorm - 0.52f) * 1.25f);
                const RgbaF wireTop  = cBase.mixRgb (craft.secRgba, secShift).mixWhite (darkScene ? 0.56f : 0.25f)
                                            .withAlpha (juce::jmin (0.96f, (0.52f + 0.44f * hNorm) * rimFade));
                const RgbaF wireBot  = cBase.withAlpha (0.14f * rimFade);

                if (cam.eyeY > item.wh)
                {
                    pushGlowFilament (outVerts, tx0z0_x, tx0z0_y, wireTop, tx1z0_x, tx1z0_y, wireTop, 1.15f, pxUnit);
                    pushGlowFilament (outVerts, tx1z0_x, tx1z0_y, wireTop, tx1z1_x, tx1z1_y, wireTop, 1.15f, pxUnit);
                    pushGlowFilament (outVerts, tx1z1_x, tx1z1_y, wireTop, tx0z1_x, tx0z1_y, wireTop, 1.15f, pxUnit);
                    pushGlowFilament (outVerts, tx0z1_x, tx0z1_y, wireTop, tx0z0_x, tx0z0_y, wireTop, 1.15f, pxUnit);
                }
                if (item.maxIdx > 14)
                {
                    const float vRamp = juce::jlimit (0.0f, 1.0f, ((float) item.maxIdx - 14.0f) * (1.0f / 16.0f));
                    const RgbaF wTopV = wireTop.mulAlpha (vRamp);
                    const RgbaF wBotV = wireBot.mulAlpha (vRamp);
                    if (cam.eyeZ < item.z0 || cam.eyeX < item.x0)
                        pushGlowFilament (outVerts, tx0z0_x, tx0z0_y, wTopV, bx0z0_x, bx0z0_y, wBotV, 1.00f, pxUnit);
                    if (cam.eyeZ < item.z0 || cam.eyeX > item.x1)
                        pushGlowFilament (outVerts, tx1z0_x, tx1z0_y, wTopV, bx1z0_x, bx1z0_y, wBotV, 1.00f, pxUnit);
                    if (cam.eyeZ > item.z1 || cam.eyeX > item.x1)
                        pushGlowFilament (outVerts, tx1z1_x, tx1z1_y, wTopV, bx1z1_x, bx1z1_y, wBotV, 1.00f, pxUnit);
                    if (cam.eyeZ > item.z1 || cam.eyeX < item.x0)
                        pushGlowFilament (outVerts, tx0z1_x, tx0z1_y, wTopV, bx0z1_x, bx0z1_y, wBotV, 1.00f, pxUnit);
                }
            }
            else if (cam.eyeY > item.wh && (ridge.baseAlpha > 0.01f || craft.skin == CraftSkin::glass || craft.skin == CraftSkin::chrome))
            {
                if (craft.skin == CraftSkin::pinkXP)
                {
                    const RgbaF hiRim = (darkScene ? cBase.mixWhite (0.76f) : cBase.mixWhite (0.58f)).withAlpha (0.82f * rimFade);
                    const RgbaF loRim = cBase.scaleRgb (0.30f).withAlpha (0.78f * rimFade);
                    pushLine (outVerts, tx0z1_x, tx0z1_y, hiRim, tx1z1_x, tx1z1_y, hiRim, 0.72f, pxUnit);
                    pushLine (outVerts, tx0z1_x, tx0z1_y, hiRim, tx0z0_x, tx0z0_y, hiRim, 0.72f, pxUnit);
                    pushLine (outVerts, tx0z0_x, tx0z0_y, loRim, tx1z0_x, tx1z0_y, loRim, 0.72f, pxUnit);
                    pushLine (outVerts, tx1z0_x, tx1z0_y, loRim, tx1z1_x, tx1z1_y, loRim, 0.72f, pxUnit);
                }
                else if (craft.skin == CraftSkin::chrome)
                {
                    const RgbaF darkEdge = cBase.scaleRgb (0.32f).withAlpha (0.58f * rimFade);
                    const RgbaF specBev  = RgbaF { 1.0f, 1.0f, 1.0f, (darkScene ? 0.88f : 0.82f) * rimFade };
                    pushGlowFilament (outVerts, tx1z0_x, tx1z0_y, darkEdge, tx1z1_x, tx1z1_y, darkEdge, 0.85f, pxUnit);
                    pushGlowFilament (outVerts, tx1z1_x, tx1z1_y, darkEdge, tx0z1_x, tx0z1_y, darkEdge, 0.85f, pxUnit);
                    pushGlowFilament (outVerts, tx0z1_x, tx0z1_y, darkEdge, tx0z0_x, tx0z0_y, darkEdge, 0.85f, pxUnit);
                    // Bright specular front-top bevel edge facing the camera
                    if (cam.eyeZ <= item.z1)
                        pushLine (outVerts, tx0z0_x, tx0z0_y, specBev, tx1z0_x, tx1z0_y, specBev, 0.82f, pxUnit);
                    else
                        pushLine (outVerts, tx1z1_x, tx1z1_y, specBev, tx0z1_x, tx0z1_y, specBev, 0.82f, pxUnit);
                }
                else if (craft.skin == CraftSkin::glass)
                {
                    const RgbaF glassRim = (craft.canvasDark ? RgbaF { 0.96f, 0.99f, 1.0f, 0.78f }
                                                             : cBase.scaleRgb (0.48f).withAlpha (0.82f)).mulAlpha (rimFade);
                    pushGlowFilament (outVerts, tx0z0_x, tx0z0_y, glassRim, tx1z0_x, tx1z0_y, glassRim, 1.05f, pxUnit);
                    pushGlowFilament (outVerts, tx1z0_x, tx1z0_y, glassRim, tx1z1_x, tx1z1_y, glassRim, 1.05f, pxUnit);
                    pushGlowFilament (outVerts, tx1z1_x, tx1z1_y, glassRim, tx0z1_x, tx0z1_y, glassRim, 1.05f, pxUnit);
                    pushGlowFilament (outVerts, tx0z1_x, tx0z1_y, glassRim, tx0z0_x, tx0z0_y, glassRim, 1.05f, pxUnit);
                }
                else if (ridge.baseAlpha > 0.01f)
                {
                    const float modScale = (craft.skin == CraftSkin::modern) ? 0.65f : 1.0f;
                    const RgbaF rim = RgbaF::from (ridge.colour, ridge.baseAlpha * modScale * rimFade);
                    const float hw  = (craft.skin == CraftSkin::modern) ? 0.48f : 0.66f;
                    pushLine (outVerts, tx0z0_x, tx0z0_y, rim, tx1z0_x, tx1z0_y, rim, hw, pxUnit);
                    pushLine (outVerts, tx1z0_x, tx1z0_y, rim, tx1z1_x, tx1z1_y, rim, hw, pxUnit);
                    pushLine (outVerts, tx1z1_x, tx1z1_y, rim, tx0z1_x, tx0z1_y, rim, hw, pxUnit);
                    pushLine (outVerts, tx0z1_x, tx0z1_y, rim, tx0z0_x, tx0z0_y, rim, hw, pxUnit);
                }
            }
        }
        return;
    }

    // ----------------------------------------------------------
    // Modes 0..4 共用连续三维传送带网格（rowStride = 1 + 亚切片连续 Z 位移，彻底根治跨步跳变与慢速闪烁）
    // ----------------------------------------------------------
    const bool compactMesh = plot.getWidth() < 280 || plot.getHeight() < 130;
    const int gridCols = sculpture >= 0 ? (compactMesh ? 30 : (plot.getWidth() >= 640 ? 66 : 48))
                       : (renderStyle == StyleMode::cyberGrid)      ? 38
                       : (renderStyle == StyleMode::starlightDrift) ? 44
                       : (renderStyle == StyleMode::floatingSilk)   ? 72
                       : (renderStyle == StyleMode::joyRidges)      ? 72
                                                                    : 84;

    // slot 0 为锚定在 wz = -1.0 的实时生长前缘，slot 1..effCommitted 为平滑向后滑行的已提交切片 (v = (d + slicePhase) / targetRows)
    const int numGridRows = effCommitted + 1;
    const size_t totalGridPts = (size_t) numGridRows * (size_t) gridCols;
    gridSX_.resize (totalGridPts);
    gridSY_.resize (totalGridPts);
    gridFX_.resize (totalGridPts);
    gridFY_.resize (totalGridPts);
    gridW_.resize (totalGridPts);
    gridH01_.resize (totalGridPts);
    gridColIdx_.resize (totalGridPts);
    gridV_.resize ((size_t) numGridRows);
    gridSerial_.resize ((size_t) numGridRows);

    const bool smoothSilk = (sculpture >= 0 || renderStyle == StyleMode::floatingSilk
                          || renderStyle == StyleMode::joyRidges
                          || renderStyle == StyleMode::cyberGrid);
    const bool floatLift  = sculpture < 0 && (renderStyle == StyleMode::floatingSilk
                          || renderStyle == StyleMode::starlightDrift);
    const float flowAmt   = (silkFlowPct * 0.01f) * (floatLift ? 1.0f : 0.0f);
    const float phaseT    = (float) std::fmod (simTime_, 628.31853);

    std::array<float, 256> rawRow, smoothA, smoothB;
    std::array<int,   256> colB0, colB1, colSpanLo, colSpanHi;
    std::array<float, 256> colBFrac, colGain0, colGain1, colWx, colBaseFloat, colJoyShape;
    std::array<float, 256> colSinU1, colCosU1, colCosU2, colSinU2;

    const int   tiltSize    = (int) binTiltGain_.size();
    const bool  needMaxSpan = (gridCols < numBins);
    const float invColsM1   = (gridCols > 1) ? (1.0f / (float) (gridCols - 1)) : 0.0f;
    const float breezeAmp   = flowAmt * 0.075f * hMaxWorld * (0.26f + 0.74f * juce::jmax (liveAudioEnergy_, liveBassBreath_));

    for (int c = 0; c < gridCols; ++c)
    {
        const float u  = (float) c * invColsM1;
        const float bf = u * (float) (numBins - 1);
        const int   b0 = juce::jlimit (0, numBins - 1, (int) bf);
        const int   b1 = juce::jmin (numBins - 1, b0 + 1);
        colB0[(size_t) c]     = b0;
        colB1[(size_t) c]     = b1;
        colBFrac[(size_t) c]  = bf - (float) b0;
        colGain0[(size_t) c]  = (b0 < tiltSize) ? binTiltGain_[(size_t) b0] : 1.0f;
        colGain1[(size_t) c]  = (b1 < tiltSize) ? binTiltGain_[(size_t) b1] : 1.0f;
        colSpanLo[(size_t) c] = (c * numBins) / gridCols;
        colSpanHi[(size_t) c] = juce::jmin (numBins - 1, ((c + 1) * numBins) / gridCols);
        colWx[(size_t) c]     = (2.0f * u - 1.0f) * 1.18f;

        if (floatLift)
        {
            const float a1 = 5.4f * u - 2.35f * phaseT;
            const float a2 = 3.2f * u + 1.65f * phaseT;
            colSinU1[(size_t) c] = std::sin (a1);
            colCosU1[(size_t) c] = std::cos (a1);
            colCosU2[(size_t) c] = std::cos (a2);
            colSinU2[(size_t) c] = std::sin (a2);
            const float arch = (renderStyle == StyleMode::floatingSilk)
                                   ? (0.045f * hMaxWorld * std::sin (juce::MathConstants<float>::pi * u))
                                   : 0.0f;
            colBaseFloat[(size_t) c] = tokens.isChromaKey ? 0.02f : (0.085f * hMaxWorld + arch);
        }
        else if (sculpture < 0 && renderStyle == StyleMode::joyRidges)
        {
            const float edgeTaper = std::sin (juce::MathConstants<float>::pi * juce::jlimit (0.02f, 0.98f, u));
            colJoyShape[(size_t) c] = std::pow (edgeTaper, 0.28f);
        }
    }

    const float invTargetRows = 1.0f / (float) juce::jmax (1, targetRows);

    for (int slot = 0; slot < numGridRows; ++slot)
    {
        const std::vector<float>* srcPtr = nullptr;
        float    v           = 0.0f;
        uint32_t sliceSerial = 0u;

        if (slot == 0)
        {
            v           = 0.0f;
            sliceSerial = nextRowSerial_ + 1u;
            if (hasLiveFront)
                srcPtr = &liveFrontRow_;
        }
        else
        {
            const int d = slot - 1;
            v = juce::jlimit (0.0f, 1.0f, ((float) d + slicePhase) * invTargetRows);
            if (d < frameCount)
            {
                const int readIdx = (writeIdx - 1 - d + historyLen * 4) % historyLen;
                srcPtr      = &historyRing[(size_t) readIdx];
                sliceSerial = (readIdx >= 0 && readIdx < (int) rowSerial_.size())
                                  ? rowSerial_[(size_t) readIdx]
                                  : (nextRowSerial_ - (uint32_t) d);
            }
            else
            {
                sliceSerial = nextRowSerial_ - (uint32_t) d;
            }
        }
        gridV_[(size_t) slot]      = v;
        gridSerial_[(size_t) slot] = sliceSerial;

        if (srcPtr == nullptr)
        {
            std::fill_n (rawRow.data(), (size_t) gridCols, 0.0f);
        }
        else
        {
            const auto& srcRow = *srcPtr;
            for (int c = 0; c < gridCols; ++c)
            {
                const float mag0 = srcRow[(size_t) colB0[(size_t) c]] * colGain0[(size_t) c];
                const float mag1 = srcRow[(size_t) colB1[(size_t) c]] * colGain1[(size_t) c];
                float mag = mag0 + (mag1 - mag0) * colBFrac[(size_t) c];
                if (needMaxSpan)
                {
                    const int spanLo = colSpanLo[(size_t) c];
                    const int spanHi = colSpanHi[(size_t) c];
                    for (int k = spanLo; k <= spanHi; ++k)
                    {
                        const float g = (k < tiltSize) ? binTiltGain_[(size_t) k] : 1.0f;
                        mag = juce::jmax (mag, srcRow[(size_t) k] * g);
                    }
                }
                const int mi = juce::jlimit (0, 4095, (int) (juce::jlimit (0.0f, 1.0f, mag) * 4095.0f));
                rawRow[(size_t) c] = (float) magToIdx[(size_t) mi] * inv255;
            }
        }

        const float* activeH = rawRow.data();
        if (smoothSilk && gridCols >= 5)
        {
            for (int c = 0; c < gridCols; ++c)
            {
                const float l = rawRow[(size_t) juce::jmax (0, c - 1)];
                const float m = rawRow[(size_t) c];
                const float r = rawRow[(size_t) juce::jmin (gridCols - 1, c + 1)];
                smoothA[(size_t) c] = 0.23f * l + 0.54f * m + 0.23f * r;
            }
            if (sculpture < 0 && renderStyle == StyleMode::floatingSilk)
            {
                for (int c = 0; c < gridCols; ++c)
                {
                    const float l = smoothA[(size_t) juce::jmax (0, c - 1)];
                    const float m = smoothA[(size_t) c];
                    const float r = smoothA[(size_t) juce::jmin (gridCols - 1, c + 1)];
                    smoothB[(size_t) c] = 0.20f * l + 0.60f * m + 0.20f * r;
                }
                activeH = smoothB.data();
            }
            else
            {
                activeH = smoothA.data();
            }
        }

        const float wz = 2.0f * v - 1.0f;
        const size_t rowBase = (size_t) slot * (size_t) gridCols;
        const float sinV1 = floatLift ? std::sin (3.8f * v) : 0.0f;
        const float cosV1 = floatLift ? std::cos (3.8f * v) : 0.0f;
        const float sinV2 = floatLift ? std::sin (5.1f * v) : 0.0f;
        const float cosV2 = floatLift ? std::cos (5.1f * v) : 0.0f;

        for (int c = 0; c < gridCols; ++c)
        {
            const float wx    = colWx[(size_t) c];
            // Apply display order after gain, peak aggregation and smoothing. Live
            // and historical rows stay in ascending frequency order in memory.
            const float hNorm = juce::jlimit (0.0f, 1.0f, activeH[reverseFrequency ? gridCols - 1 - c : c]);

            float wy = hNorm * hMaxWorld;
            if (floatLift)
            {
                const float wave1  = colSinU1[(size_t) c] * cosV1 + colCosU1[(size_t) c] * sinV1;
                const float wave2  = colCosU2[(size_t) c] * cosV2 + colSinU2[(size_t) c] * sinV2;
                const float breeze = breezeAmp * (0.60f * wave1 + 0.40f * wave2);
                wy = colBaseFloat[(size_t) c] + hNorm * (hMaxWorld * 0.88f) + breeze;
            }
            else if (sculpture < 0 && renderStyle == StyleMode::joyRidges)
            {
                const float shaped = colJoyShape[(size_t) c];
                wy = (hNorm * hNorm * 0.35f + hNorm * 0.65f) * hMaxWorld * shaped;
            }

            float sx, sy, fx, fy, pw;
            cam.project (wx, wy,   wz, sx, sy, &pw);
            cam.project (wx, 0.0f, wz, fx, fy);

            const size_t gi = rowBase + (size_t) c;
            gridSX_[gi]     = sx;
            gridSY_[gi]     = sy;
            gridFX_[gi]     = fx;
            gridFY_[gi]     = fy;
            gridW_[gi]      = pw;
            gridH01_[gi]    = hNorm;
            gridColIdx_[gi] = (uint8_t) juce::jlimit (0, 255, (int) (hNorm * 255.0f + 0.5f));
        }
    }

    // 360° 双向精确前后画家序（Z 轴随 eyeZ/cosYaw 翻转，X 轴随 eyeX/sinYaw 翻转）
    const int dStart = (cam.cosYaw >= 0.0f) ? (numGridRows - 1) : 0;
    const int dEnd   = (cam.cosYaw >= 0.0f) ? -1                : numGridRows;
    const int dStep  = (cam.cosYaw >= 0.0f) ? -1                : 1;

    const int cCellStart = (cam.eyeX < 0.0f) ? (gridCols - 2) : 0;
    const int cCellEnd   = (cam.eyeX < 0.0f) ? -1             : (gridCols - 1);
    const int cCellStep  = (cam.eyeX < 0.0f) ? -1             : 1;
    const bool zPrimary  = (std::fabs (cam.cosYaw) >= std::fabs (cam.sinYaw));

    // slot == 0 处于生长前缘时线性淡入 (slicePhase)，远端 v -> 1.0 时平滑消融，确保首尾零闪烁交接
    auto slotRibbonWeight = [&] (int slot, float vDepth) noexcept -> float
    {
        const float emerge = (slot == 0 && frameCount > 0) ? slicePhase : 1.0f;
        const float exitW  = (vDepth > 0.88f) ? juce::jlimit (0.0f, 1.0f, (1.0f - vDepth) / 0.12f) : 1.0f;
        return emerge * exitW;
    };

    if (sculpture >= 0)
    {
        // Same projection, camera and calibrated elevation in the two render
        // paths. Change the construction of the mesh, not the source spectra.
        // Assign the pattern by stored row serial to avoid crawling or flicker.
        for (int slot=dStart;slot!=dEnd;slot+=dStep)
        {
            const auto serial = gridSerial_[(size_t)slot];
            const float depth = gridV_[(size_t)slot];
            const float fade = slotRibbonWeight (slot,depth)*(1.f-.68f*depth*depthFadePct*.01f);
            // A moving cross-section at the front is readable even in a
            // shallow window. Interpolate its strength across acquired rows.
            const float focus = juce::jmax (0.f,1.f-depth*(float)targetRows*.44f);
            const float key = (serial % (compactMesh ? 4u : 3u)) == 0 ? 1.f : 0.f;
            const float relief = juce::jmax (focus,key);
            if (fade < .01f) continue;
            const auto* pal = lutRowAt (depthPalettesRgba_,depth);
            const int prev = slot-dStep;
            const bool bridge = prev>=0 && prev<numGridRows;
            const auto prevRow = (size_t)juce::jmax (0,prev)*(size_t)gridCols;
            const auto row = (size_t)slot*(size_t)gridCols;
            for (int i=cCellStart;i!=cCellEnd;i+=cCellStep)
            {
                const size_t k=row+(size_t)i, l=k+1;
                const size_t j=prevRow+(size_t)i;
                const float h=gridH01_[k], hn=gridH01_[l];
                const float amount = juce::jmax (h,hn);
                if (tokens.isChromaKey && amount<.045f) continue;
                const float signal = juce::jmin (1.f,amount*1.55f);
                const float exposure = (.76f+.24f*relief) * (1.f-.22f*depth);
                const float opacity = fade*exposure*(tokens.isChromaKey ? juce::jmin(1.f,2.f*amount)
                                                                         : .22f+.78f*signal);
                const float tint = (.06f+.16f*signal+.13f*relief);
                auto pigment = [&] (size_t idx)
                {
                    auto col = rgbaFromLutA (pal[juce::jmax (88,(int)gridColIdx_[idx])],opacity);
                    return darkScene ? col.mixWhite (tint*.66f) : col.scaleRgb (1.f-tint);
                };
                const auto ink = pigment (k), next = pigment (l);
                const auto shine = darkScene ? ink.mixWhite(.44f) : ink.scaleRgb(.50f);
                const auto shadow = ink.mulAlpha(.12f+.17f*focus);
                const float x=gridSX_[k], y=gridSY_[k], xn=gridSX_[l], yn=gridSY_[l];
                const float fx=gridFX_[k], fy=gridFY_[k];
                const float scale=juce::jlimit (.58f,1.5f,gridW_[k]);
                auto link = [&](float w)
                {
                    pushCrispSegment(outVerts,x,y,ink,xn,yn,next,w*scale*(1.f+.32f*relief),pxUnit);
                };
                auto stitch = [&](bool diagonal, float w)
                {
                    if (!bridge) return;
                    const size_t p=j+(diagonal?1:0);
                    pushCrispSegment(outVerts,x,y,ink,gridSX_[p],gridSY_[p],next,w*scale,pxUnit);
                };
                auto post = [&](float w)
                {
                    pushCrispSegment(outVerts,fx,fy,shadow,x,y,ink,w*scale,pxUnit);
                };
                auto fold = [&](float strength)
                {
                    if (!bridge) return;
                    auto lit=ink.mulAlpha(strength);
                    auto dim=next.mulAlpha(.52f*strength);
                    pushTri(outVerts,x,y,lit,xn,yn,dim,gridSX_[j],gridSY_[j],dim);
                };
                // Thin fading skirts give the newest ridge a solid edge.
                // Do not brighten a quiet chroma-key canvas.
                if (focus > 0.f && amount > .012f && sculpture != 6 && sculpture != 15)
                {
                    const auto lit = ink.mulAlpha (.57f*focus), end = next.mulAlpha (.57f*focus);
                    const auto base = shadow.mulAlpha (.22f*focus);
                    pushQuad(outVerts,x,y,lit,xn,yn,end,gridFX_[l],gridFY_[l],base,fx,fy,base);
                }
                switch (sculpture)
                {
                    case 0: // Tile islands and floating pixel caps
                        if (key>0 && i%2==0) post(1.12f);
                        if (key>0 || focus>0)
                            pushPixelRect(outVerts,x,y,scale*(1.34f+h),scale*.91f,shine.mulAlpha(relief),pxUnit);
                        link(.42f*(1.f-.45f*relief));
                        break;
                    case 1: // Progress trains, thin legs under each join
                        if ((i%5)!=0) link(.92f+.42f*key);
                        else if (key>0) post(.66f);
                        if (i%5==1) stitch(false,.5f);
                        break;
                    case 2: // Gel ridges with rounded highlights
                        if (key>0) pushGlowFilament(outVerts,x,y,ink,xn,yn,next,2.5f*scale,pxUnit);
                        else link (.62f);
                        if (key>0 && h>hn && h>.38f) link(.62f);
                        break;
                    case 3: // Silver faceted triangular sail
                        fold(.7f+.3f*key);
                        if (key>0 && i%2==0) stitch(true,.74f);
                        if (hn>h || key>0) link(.73f);
                        break;
                    case 4: // Streamwise mercury veins
                        stitch(false,.95f);
                        if (h>.23f && h>=hn && key>0)
                            pushDiamondOrb(outVerts,x,y,1.36f,2.25f,shine,false,pxUnit);
                        if (key>0) link(.57f);
                        break;
                    case 5: // Paper folds
                        fold(.67f);
                        if (i%9==0) stitch(false,.45f);
                        if (key>0) link(.88f);
                        break;
                    case 6: // Perspex sheets with a narrow polished edge
                        if (relief>0.f)
                        {
                            const auto foot = shadow.mulAlpha(relief);
                            pushQuad(outVerts,x,y,ink.mulAlpha(.75f*relief),xn,yn,next.mulAlpha(.75f*relief),
                                     gridFX_[l],gridFY_[l],foot,fx,fy,foot);
                            pushCrispSegment(outVerts,x,y,shine.mulAlpha(relief),xn,yn,next.mulAlpha(relief),
                                             scale*.8f,pxUnit);
                        }
                        break;
                    case 7: // Diagonal laser lattice
                        if ((serial+i)%3==0) stitch(true,.55f);
                        if (key>0) pushGlowFilament(outVerts,x,y,shine,xn,yn,next,1.88f*scale,pxUnit);
                        break;
                    case 8: // Wire traces and bright phosphor ticks
                        link(.47f+.49f*key);
                        if (key>0 && i%5==0) pushPixelRect(outVerts,x,y,1.26f,.85f,shine,pxUnit);
                        break;
                    case 9: // Write heads riding optical tracks
                        if (i%3==0) stitch(false,.77f);
                        if (key>0) link(.94f);
                        if (h>.18f && i%6==1 && key>0)
                            pushPixelCrossStar(outVerts,x,y,2.05f,.59f,ink,shine,pxUnit);
                        break;
                    case 10: // Chapter strips, interlaced between beats
                        if (key>0) link(1.33f);
                        else if ((serial+i)%3==0) link(.59f);
                        if (i==0 || i==gridCols-2) post(.9f);
                        break;
                    case 11: // Wave train with a crest and breaking spray
                        if (key>0)
                        {
                            pushGlowFilament(outVerts,x,y,ink,xn,yn,next,1.86f*scale,pxUnit);
                            pushQuad(outVerts,x,y,ink.mulAlpha(.54f),xn,yn,next.mulAlpha(.54f),
                                     gridFX_[l],gridFY_[l],shadow,fx,fy,shadow);
                        }
                        else link(.48f);
                        if (h>hn+.05f && h>.31f) pushDiamondOrb(outVerts,x,y-2.f,1.48f,1.42f,shine,false,pxUnit);
                        if (key>0 && i%10==0) post(.42f);
                        break;
                    case 12: // Alternating stitch rows and sequins
                        if (key>0 || (serial+i)%3!=0) link(.54f+key*.52f);
                        if (i%10==0 && serial%5==0 && h>.08f)
                            pushPixelCrossStar(outVerts,x,y,scale*(1.7f+2.3f*h),.68f,ink,shine,pxUnit);
                        break;
                    case 13: // Perforated stubs, alternating blade widths
                        if (serial%5==0 && i%2==0)
                            post((i%6==0?1.43f:.76f));
                        else if (i%4!=0) link(.57f+.37f*key);
                        break;
                    case 14: // LCD dashes, backlit at high peaks
                        if (serial%2==0)
                            pushPixelRect(outVerts,x,y,scale*2.08f,scale*.95f,ink,pxUnit);
                        else if (h>.41f) pushPixelRect(outVerts,x,y,1.f,.64f,shine,pxUnit);
                        break;
                    case 15: // Beads, with moving pin highlights
                    {
                        if ((i+serial)%2!=0 || (serial&1)!=0)
                        {
                            if (key>0) link(.56f);
                            break;
                        }
                        const float r=scale*(1.02f+3.46f*h);
                        pushDiamondOrb(outVerts,x,y,r,r,ink,false,pxUnit);
                        if (h>.25f) pushPixelRect(outVerts,x-r*.25f,y-r*.4f,.6f,.56f,shine,pxUnit);
                        break;
                    }
                    case 16: // Focus slices with active zebra gates
                        if (h>.38f) { if ((serial+i)%2==0) stitch(true,1.f); }
                        else if (!(serial%2)) link(.85f);
                        if (i%12==0) stitch(false,.35f);
                        break;
                    case 17: // Raked shift fins
                        if (key>0)
                        {
                            pushTri(outVerts,x,y,ink,xn,yn,shine,fx,fy,shadow);
                            link(.65f);
                        }
                        else if ((i+serial)%3==0) stitch(true,.51f);
                        break;
                }
            }
        }
        return;
    }

    std::array<RgbaF, 256> lineCols, coreCols;
    std::array<float, 256> lineW, glowW;

    // ----------------------------------------------------------
    // Mode 1: Floating Silk（漂浮流光丝绸 —— 半透明轻纱织物 + 发光丝线 + 6 大皮肤专属工艺）
    // ----------------------------------------------------------
    if (renderStyle == StyleMode::floatingSilk)
    {
        outVerts.reserve (outVerts.size() + totalGridPts * 256);
        const float maxFog = juce::jlimit (0.0f, 1.0f, depthFadePct * 0.01f);

        // Glass pre-pass: subtle projected floor caustic glow ribbons on wy = 0 beneath loud floating silk crests
        if (craft.skin == CraftSkin::glass && ! tokens.isChromaKey)
        {
            for (int slot = dStart; slot != dEnd; slot += dStep)
            {
                const size_t r0 = (size_t) slot * (size_t) gridCols;
                const float depthFrac = gridV_[(size_t) slot];
                const float wgt = (1.0f - 0.76f * maxFog * depthFrac) * slotRibbonWeight (slot, depthFrac);
                if (wgt <= 0.01f)
                    continue;

                const DepthRgba* palRow = lutRowAt (craft.canvasDark ? depthPalettesRgba_ : depthPalettesSilkLightRgba_, depthFrac);
                bool anyCrest = false;
                for (int c = 0; c < gridCols; ++c)
                {
                    const float h = gridH01_[r0 + (size_t) c];
                    const float caust = juce::jlimit (0.0f, 1.0f, (h - 0.24f) * 1.45f);
                    if (caust > 0.01f)
                        anyCrest = true;
                    const uint8_t ci = (uint8_t) juce::jmax ((int) gridColIdx_[r0 + (size_t) c], 88);
                    const RgbaF cCol = craft.canvasDark
                                           ? rgbaFromLutA (palRow[ci], caust * 0.11f * wgt).mixWhite (0.42f)
                                           : rgbaFromLutA (palRow[ci], caust * 0.10f * wgt);
                    lineCols[(size_t) c] = cCol;
                    lineW[(size_t) c]    = (1.55f + 2.65f * h) * juce::jlimit (0.65f, 1.45f, gridW_[r0 + (size_t) c]);
                }
                if (anyCrest)
                    pushRibbon (outVerts, &gridFX_[r0], &gridFY_[r0], lineCols.data(), lineW.data(), gridCols, 2.45f, pxUnit);
            }
        }

        const float veilScale = (craft.skin == CraftSkin::crt)    ? 0.24f
                              : (craft.skin == CraftSkin::glass)  ? 1.48f
                              : (craft.skin == CraftSkin::modern) ? 0.76f
                              : (craft.skin == CraftSkin::neon)   ? 0.88f
                              : (craft.skin == CraftSkin::pinkXP) ? 0.92f
                                                                  : 1.05f;

        for (int slot = dStart; slot != dEnd; slot += dStep)
        {
            const size_t r0 = (size_t) slot * (size_t) gridCols;
            const float depthFrac = gridV_[(size_t) slot];
            const float fogKeep   = (1.0f - 0.72f * maxFog * depthFrac);
            const float exitW     = (depthFrac > 0.88f) ? juce::jlimit (0.0f, 1.0f, (1.0f - depthFrac) / 0.12f) : 1.0f;
            const DepthRgba* palNear = lutRowAt (depthPalettesRgba_, depthFrac);

            const int slotPrev = slot - dStep;
            if (slotPrev >= 0 && slotPrev < numGridRows)
            {
                const size_t rFar = (size_t) slotPrev * (size_t) gridCols;
                const float vFar  = gridV_[(size_t) slotPrev];
                const float fogFar  = (1.0f - 0.72f * maxFog * vFar)
                                    * ((vFar > 0.88f) ? juce::jlimit (0.0f, 1.0f, (1.0f - vFar) / 0.12f) : 1.0f);
                const float fogNear = fogKeep * exitW;
                const DepthRgba* palFar = lutRowAt (depthPalettesRgba_, vFar);

                auto veilColor = [&] (const DepthRgba* palRow, float fogRow, uint8_t ci, float hVal) noexcept -> RgbaF
                {
                    const uint8_t boosted = (uint8_t) juce::jmax ((int) ci, tokens.isChromaKey ? 0 : 36);
                    const float baseA = (tokens.isChromaKey ? (hVal * 0.24f) : (0.032f + hVal * 0.23f)) * veilScale;
                    RgbaF vc = rgbaFromLutA (palRow[boosted], baseA * fogRow);
                    if (craft.skin == CraftSkin::chrome)
                        vc = vc.scaleRgb (darkScene ? (0.42f + 0.52f * hVal) : (0.64f + 0.30f * hVal));
                    else if (craft.skin == CraftSkin::glass && darkScene)
                        vc = vc.mixWhite (0.24f * hVal);
                    else if (craft.skin == CraftSkin::neon)
                        vc = vc.scaleRgb (darkScene ? 0.68f : 0.85f);
                    return vc;
                };

                for (int c = cCellStart; c != cCellEnd; c += cCellStep)
                {
                    const float h00 = gridH01_[rFar + (size_t) c];
                    const float h10 = gridH01_[rFar + (size_t) (c + 1)];
                    const float h01 = gridH01_[r0   + (size_t) c];
                    const float h11 = gridH01_[r0   + (size_t) (c + 1)];
                    const float hMax = juce::jmax (juce::jmax (h00, h10), juce::jmax (h01, h11));
                    if (tokens.isChromaKey && hMax < 0.05f)
                        continue;

                    pushQuad (outVerts,
                              gridSX_[rFar + (size_t) c],       gridSY_[rFar + (size_t) c],       veilColor (palFar,  fogFar,  gridColIdx_[rFar + (size_t) c],       h00),
                              gridSX_[rFar + (size_t) (c + 1)], gridSY_[rFar + (size_t) (c + 1)], veilColor (palFar,  fogFar,  gridColIdx_[rFar + (size_t) (c + 1)], h10),
                              gridSX_[r0   + (size_t) (c + 1)], gridSY_[r0   + (size_t) (c + 1)], veilColor (palNear, fogNear, gridColIdx_[r0   + (size_t) (c + 1)], h11),
                              gridSX_[r0   + (size_t) c],       gridSY_[r0   + (size_t) c],       veilColor (palNear, fogNear, gridColIdx_[r0   + (size_t) c],       h01));
                }
            }

            const float threadFade = fogKeep * slotRibbonWeight (slot, depthFrac);
            if (threadFade <= 0.004f)
                continue;

            const DepthRgba* palThread = lutRowAt (darkScene ? depthPalettesRgba_ : depthPalettesSilkLightRgba_, depthFrac);

            for (int c = 0; c < gridCols; ++c)
            {
                const float h   = gridH01_[r0 + (size_t) c];
                const float pw  = juce::jlimit (0.65f, 1.45f, gridW_[r0 + (size_t) c]);
                const uint8_t ci = (uint8_t) juce::jmax ((int) gridColIdx_[r0 + (size_t) c], tokens.isChromaKey ? 0 : 62);

                const float hPrev = gridH01_[r0 + (size_t) juce::jmax (0, c - 1)];
                const float hNext = gridH01_[r0 + (size_t) juce::jmin (gridCols - 1, c + 1)];
                const float slope = std::fabs (hNext - hPrev) * 2.6f;

                const float hCurve = 0.35f * h + 0.65f * std::sqrt (h);
                float threadAlpha = tokens.isChromaKey
                                        ? (h <= 0.04f ? 0.0f : juce::jlimit (0.0f, 0.95f, h * 1.35f) * threadFade)
                                        : ((darkScene ? (0.26f + 0.72f * hCurve)
                                                      : (0.38f + 0.60f * hCurve)) * threadFade);

                if (craft.skin == CraftSkin::crt && ! tokens.isChromaKey)
                    threadAlpha = juce::jlimit (0.0f, 0.98f, threadAlpha * 1.08f);

                const RgbaF baseRgba = rgbaFromLutA (palThread[ci], threadAlpha);

                if (craft.skin == CraftSkin::chrome)
                {
                    // Liquid Mercury Satin: darkened gunmetal troughs + sharp mirror-silver anisotropic core on crests & steep slopes
                    const float aniso = juce::jlimit (0.0f, 1.0f, h * 0.82f + slope * 0.92f) * threadFade;
                    const RgbaF bodyCol = baseRgba.scaleRgb (darkScene ? (0.36f + 0.44f * h) : (0.42f + 0.34f * h))
                                                  .withAlpha (juce::jmin (0.98f, threadAlpha * 1.12f));
                    lineCols[(size_t) c] = bodyCol;
                    lineW[(size_t) c]    = (0.76f + 0.68f * h) * pw;
                    glowW[(size_t) c]    = greenBackdrop ? (lineW[(size_t) c] + 0.82f) : (lineW[(size_t) c] * 1.65f);

                    const RgbaF silverCore = bodyCol.mixWhite (darkScene ? 0.90f : 0.82f)
                                                    .withAlpha (juce::jmin (1.0f, bodyCol.a + 0.28f * aniso));
                    coreCols[(size_t) c] = bodyCol.lerp (silverCore, aniso);
                }
                else if (craft.skin == CraftSkin::neon)
                {
                    // Laser Plasma Silk: wide 2.75x electric neon bloom + accent2 chromatic crest shift + crisp plasma core
                    const float shift = juce::jlimit (0.0f, 0.62f, (h - 0.40f) * 1.15f);
                    const RgbaF bodyCol = baseRgba.mixRgb (craft.secRgba, shift);
                    lineCols[(size_t) c] = bodyCol;
                    lineW[(size_t) c]    = (0.74f + 0.72f * h) * pw;
                    glowW[(size_t) c]    = greenBackdrop ? (lineW[(size_t) c] + 0.88f) : (lineW[(size_t) c] * 2.75f);

                    const float plasma = juce::jlimit (0.0f, 1.0f, (h - 0.14f) * 1.45f) * threadFade;
                    const RgbaF hotCore = (darkScene ? bodyCol.mixWhite (0.90f) : bodyCol.scaleRgb (0.58f))
                                              .withAlpha (juce::jmin (1.0f, bodyCol.a + 0.32f * plasma));
                    coreCols[(size_t) c] = bodyCol.lerp (hotCore, plasma);
                }
                else if (craft.skin == CraftSkin::glass)
                {
                    // Iridescent Frosted Chiffon: bright refractive glass top-edge sheen framed by translucent prism body
                    const RgbaF bodyCol = darkScene ? baseRgba.mixWhite (0.20f * h) : baseRgba.scaleRgb (0.86f);
                    lineCols[(size_t) c] = bodyCol;
                    lineW[(size_t) c]    = (0.76f + 0.68f * h) * pw;
                    glowW[(size_t) c]    = greenBackdrop ? (lineW[(size_t) c] + 0.82f) : (lineW[(size_t) c] * 2.25f);

                    const float refract = juce::jlimit (0.0f, 1.0f, (h - 0.16f) * 1.40f) * threadFade;
                    const RgbaF iceCore = (darkScene ? bodyCol.mixWhite (0.86f) : bodyCol.scaleRgb (0.62f))
                                              .withAlpha (juce::jmin (1.0f, bodyCol.a + 0.28f * refract));
                    coreCols[(size_t) c] = bodyCol.lerp (iceCore, refract);
                }
                else if (craft.skin == CraftSkin::crt)
                {
                    // Vector Phosphor Oscillogram: raw tight vector-scope phosphor beam
                    const RgbaF bodyCol = darkScene ? baseRgba.mixWhite (0.12f * h) : baseRgba.scaleRgb (0.82f);
                    lineCols[(size_t) c] = bodyCol;
                    lineW[(size_t) c]    = (0.58f + 0.54f * h) * pw;
                    glowW[(size_t) c]    = greenBackdrop ? (lineW[(size_t) c] + 0.78f) : (lineW[(size_t) c] * 1.55f);

                    const float beam = juce::jlimit (0.0f, 1.0f, (h - 0.18f) * 1.45f) * threadFade;
                    const RgbaF beamCore = (darkScene ? bodyCol.mixWhite (0.74f) : bodyCol.scaleRgb (0.68f))
                                               .withAlpha (juce::jmin (1.0f, bodyCol.a + 0.24f * beam));
                    coreCols[(size_t) c] = bodyCol.lerp (beamCore, beam);
                }
                else if (craft.skin == CraftSkin::modern)
                {
                    // Studio Acoustic Ribbon: disciplined ultra-clean precision threads & crisp peak hairlines
                    const RgbaF bodyCol = darkScene ? baseRgba.mixWhite (0.12f * h) : baseRgba;
                    lineCols[(size_t) c] = bodyCol;
                    lineW[(size_t) c]    = (0.62f + 0.50f * h) * pw;
                    glowW[(size_t) c]    = lineW[(size_t) c] + (greenBackdrop ? 0.78f : 0.96f);

                    const float spec = juce::jlimit (0.0f, 1.0f, (h - 0.24f) * 1.35f) * threadFade;
                    const RgbaF cleanCore = (darkScene ? bodyCol.mixWhite (0.70f) : bodyCol.scaleRgb (0.70f))
                                                .withAlpha (juce::jmin (1.0f, bodyCol.a + 0.18f * spec));
                    coreCols[(size_t) c] = bodyCol.lerp (cleanCore, spec);
                }
                else
                {
                    // Pixel XP: Win98 dual-tone bevel silk threads + smooth-gliding crisp pixel-gem accents
                    const RgbaF bodyCol = darkScene
                                              ? baseRgba.scaleRgb (0.76f + 0.24f * h).mixWhite (0.14f * h)
                                              : baseRgba.scaleRgb (0.86f);
                    lineCols[(size_t) c] = bodyCol;
                    lineW[(size_t) c]    = (0.78f + 0.64f * h) * pw;
                    glowW[(size_t) c]    = lineW[(size_t) c] + (greenBackdrop ? 0.80f : 1.04f);

                    const float spec = juce::jlimit (0.0f, 1.0f, (h - 0.14f) * 1.45f + slope * 0.32f) * threadFade;
                    const RgbaF pixCore = (darkScene ? bodyCol.mixWhite (0.86f) : bodyCol.scaleRgb (0.58f))
                                              .withAlpha (juce::jmin (1.0f, bodyCol.a + 0.26f * spec));
                    coreCols[(size_t) c] = bodyCol.lerp (pixCore, spec);
                }
            }

            pushSilkThreadRibbon (outVerts, &gridSX_[r0], &gridSY_[r0],
                                  lineCols.data(), coreCols.data(),
                                  lineW.data(), glowW.data(), gridCols, pxUnit);

            // Pixel XP: smooth-gliding crisp pixel-gem / cross-star motes anchored to immutable sliceSerial
            if (craft.skin == CraftSkin::pinkXP && (gridSerial_[(size_t) slot] & 1u) == 0u)
            {
                for (int c = 2; c < gridCols - 2; c += 3)
                {
                    const float h = gridH01_[r0 + (size_t) c];
                    const float crestT = juce::jlimit (0.0f, 1.0f, (h - 0.52f) * 4.2f);
                    if (crestT > 0.004f)
                    {
                        const float pw     = juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                        const float liftPx = (3.6f + 4.8f * crestT) * pw * pxUnit;
                        const float spA    = juce::jlimit (0.0f, 0.96f, 0.92f * crestT * threadFade);
                        const RgbaF spCol  = (craft.canvasDark
                                                  ? lineCols[(size_t) c].mixWhite (0.84f)
                                                  : craft.specOnCanvas).withAlpha (spA);
                        const float mx = gridSX_[r0 + (size_t) c];
                        const float my = gridSY_[r0 + (size_t) c] - liftPx;
                        if (crestT > 0.55f)
                        {
                            const float starT = (crestT - 0.55f) * (1.0f / 0.45f);
                            const RgbaF coreC = craft.canvasDark ? RgbaF { 1.0f, 1.0f, 1.0f, spA } : spCol;
                            pushPixelCrossStar (outVerts, mx, my, (1.35f + 0.95f * starT) * pw, 0.85f * pw,
                                                spCol.mulAlpha (0.65f + 0.35f * starT), coreC, pxUnit);
                        }
                        else
                        {
                            pushPixelRect (outVerts, mx, my, 1.15f * pw, 1.15f * pw, spCol, pxUnit);
                        }
                    }
                }
            }
        }
        return;
    }

    // ----------------------------------------------------------
    // Mode 2: Joy Ridges（脉冲暗黑波脊 —— Unknown Pleasures 剪影遮挡 + 6 大皮肤专属脉冲工艺）
    // ----------------------------------------------------------
    if (renderStyle == StyleMode::joyRidges)
    {
        outVerts.reserve (outVerts.size() + totalGridPts * 256);
        const float maxFog = juce::jlimit (0.0f, 1.0f, depthFadePct * 0.01f);
        juce::Colour maskColour = greenBackdrop ? PinkXP::chromaKeyGreen()
                                : (useThemeColours() ? PinkXP::content : juce::Colour (10, 11, 18));
        if (craft.skin == CraftSkin::neon && ! greenBackdrop && craft.canvasDark)
            maskColour = maskColour.interpolatedWith (juce::Colour (5, 6, 14), 0.56f);

        const bool glassSlats = (craft.skin == CraftSkin::glass) && (! tokens.isChromaKey) && (! transparentBackdrop);
        const RgbaF maskBaseRgba = RgbaF::from (maskColour, 1.0f);

        for (int slot = dStart; slot != dEnd; slot += dStep)
        {
            const size_t r0 = (size_t) slot * (size_t) gridCols;
            const float depthFrac = gridV_[(size_t) slot];
            const float ribWeight = slotRibbonWeight (slot, depthFrac);
            if (ribWeight <= 0.004f)
                continue;
            const float fogKeep = (1.0f - 0.68f * maxFog * depthFrac) * ribWeight;
            const DepthRgba* palNear = lutRowAt (depthPalettesRgba_, depthFrac);

            // 1) 剪影遮挡幕帘（Glass 模式采用 ~0.82 半透明烟熏毛玻璃层，深层脉冲波柔和透射；其余模式 100% 不透明极速跨度填充）
            if (! transparentBackdrop)
            {
                const float emergeA = (slot == 0 && frameCount > 0) ? slicePhase : 1.0f;
                if (glassSlats)
                {
                    const RgbaF botMask = maskBaseRgba.withAlpha (0.84f * emergeA);
                    const RgbaF topBase = maskBaseRgba.withAlpha (0.80f * emergeA);
                    const float tintMix = craft.canvasDark ? 0.16f : 0.12f;
                    for (int c = cCellStart; c != cCellEnd; c += cCellStep)
                    {
                        const uint8_t ci0 = (uint8_t) juce::jmax (96, (int) gridColIdx_[r0 + (size_t) c]);
                        const uint8_t ci1 = (uint8_t) juce::jmax (96, (int) gridColIdx_[r0 + (size_t) (c + 1)]);
                        const RgbaF top0 = topBase.mixRgb (rgbaFromLut (palNear[ci0]), tintMix);
                        const RgbaF top1 = topBase.mixRgb (rgbaFromLut (palNear[ci1]), tintMix);
                        pushQuad (outVerts,
                                  gridSX_[r0 + (size_t) c],       gridSY_[r0 + (size_t) c],       top0,
                                  gridSX_[r0 + (size_t) (c + 1)], gridSY_[r0 + (size_t) (c + 1)], top1,
                                  gridFX_[r0 + (size_t) (c + 1)], gridFY_[r0 + (size_t) (c + 1)], botMask,
                                  gridFX_[r0 + (size_t) c],       gridFY_[r0 + (size_t) c],       botMask);
                    }
                }
                else
                {
                    const RgbaF maskRgba = maskBaseRgba.withAlpha (emergeA);
                    for (int c = cCellStart; c != cCellEnd; c += cCellStep)
                    {
                        if (greenBackdrop && gridH01_[r0 + (size_t) c] < 0.03f && gridH01_[r0 + (size_t) (c + 1)] < 0.03f)
                            continue;
                        pushQuad (outVerts,
                                  gridSX_[r0 + (size_t) c],       gridSY_[r0 + (size_t) c],       maskRgba,
                                  gridSX_[r0 + (size_t) (c + 1)], gridSY_[r0 + (size_t) (c + 1)], maskRgba,
                                  gridFX_[r0 + (size_t) (c + 1)], gridFY_[r0 + (size_t) (c + 1)], maskRgba,
                                  gridFX_[r0 + (size_t) c],       gridFY_[r0 + (size_t) c],       maskRgba);
                    }
                }
            }

            // 2) 高对比脉冲波脊线（按皮肤分化微材质）
            if (craft.skin == CraftSkin::chrome)
            {
                // Engraved Chrome Foil: subtle dark bevel under-lip + high-sheen silver-tipped metallic crest
                if (! greenBackdrop)
                {
                    const RgbaF lipBase = RgbaF::from (PinkXP::dark, (craft.canvasDark ? 0.62f : 0.44f) * fogKeep);
                    const float lipOffY = 1.45f * pxUnit;
                    for (int c = 0; c < gridCols; ++c)
                    {
                        const float h  = gridH01_[r0 + (size_t) c];
                        glowW[(size_t) c]    = gridSY_[r0 + (size_t) c] + lipOffY;
                        coreCols[(size_t) c] = lipBase.mulAlpha (0.35f + 0.65f * juce::jmin (1.0f, h * 1.6f));
                        lineW[(size_t) c]    = (0.72f + 0.56f * h) * juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    }
                    pushRibbon (outVerts, &gridSX_[r0], glowW.data(), coreCols.data(), lineW.data(), gridCols, 0.72f, pxUnit);
                }

                for (int c = 0; c < gridCols; ++c)
                {
                    const float h  = gridH01_[r0 + (size_t) c];
                    const float pw = juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    const uint8_t ci = (uint8_t) juce::jlimit (96, 255, 110 + (int) (h * 145.0f));
                    const float a = tokens.isChromaKey
                                        ? (h <= 0.03f ? 0.0f : juce::jlimit (0.0f, 0.96f, 0.25f + h * 1.1f) * fogKeep)
                                        : ((0.44f + 0.56f * juce::jmin (1.0f, h * 1.5f)) * fogKeep);
                    const RgbaF flank = rgbaFromLutA (palNear[ci], a).scaleRgb (darkScene ? (0.48f + 0.36f * h) : (0.52f + 0.32f * h));
                    const float sheen = juce::jlimit (0.0f, 1.0f, 0.24f + 0.95f * h);
                    lineCols[(size_t) c] = flank;
                    coreCols[(size_t) c] = flank.lerp (flank.mixWhite (darkScene ? 0.88f : 0.80f).withAlpha (juce::jmin (1.0f, a + 0.20f)), sheen);
                    lineW[(size_t) c]    = (0.80f + 0.68f * h) * pw;
                    glowW[(size_t) c]    = lineW[(size_t) c] + (greenBackdrop ? 0.80f : 1.10f);
                }
                pushSilkThreadRibbon (outVerts, &gridSX_[r0], &gridSY_[r0],
                                      lineCols.data(), coreCols.data(), lineW.data(), glowW.data(), gridCols, pxUnit);
            }
            else if (craft.skin == CraftSkin::neon)
            {
                // Cyberpunk Laser Pulsar: wide 2.4x+ electric neon tube halo + crisp inner core + peak crest spark glints
                for (int c = 0; c < gridCols; ++c)
                {
                    const float h  = gridH01_[r0 + (size_t) c];
                    const float pw = juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    const uint8_t ci = (uint8_t) juce::jlimit (104, 255, 116 + (int) (h * 139.0f));
                    const float a = tokens.isChromaKey
                                        ? (h <= 0.03f ? 0.0f : juce::jlimit (0.0f, 0.98f, 0.28f + h * 1.15f) * fogKeep)
                                        : ((0.44f + 0.56f * juce::jmin (1.0f, h * 1.5f)) * fogKeep);
                    const float shift = juce::jlimit (0.0f, 0.58f, (h - 0.38f) * 1.15f);
                    const RgbaF tubeCol = rgbaFromLutA (palNear[ci], a).mixRgb (craft.secRgba, shift);
                    lineCols[(size_t) c] = tubeCol;
                    coreCols[(size_t) c] = (darkScene ? tubeCol.mixWhite (0.55f + 0.40f * h) : tubeCol.scaleRgb (0.60f))
                                               .withAlpha (juce::jmin (1.0f, a + 0.24f * h));
                    lineW[(size_t) c]    = (0.78f + 0.72f * h) * pw;
                    glowW[(size_t) c]    = greenBackdrop ? (lineW[(size_t) c] + 0.85f) : (lineW[(size_t) c] * 2.55f);
                }
                pushSilkThreadRibbon (outVerts, &gridSX_[r0], &gridSY_[r0],
                                      lineCols.data(), coreCols.data(), lineW.data(), glowW.data(), gridCols, pxUnit);

                if ((gridSerial_[(size_t) slot] & 1u) == 0u)
                {
                    for (int c = 2; c < gridCols - 2; ++c)
                    {
                        const float h   = gridH01_[r0 + (size_t) c];
                        const float pkT = juce::jlimit (0.0f, 1.0f, (h - 0.50f) * 4.5f);
                        if (pkT > 0.004f && h >= gridH01_[r0 + (size_t) (c - 1)] && h >= gridH01_[r0 + (size_t) (c + 1)])
                        {
                            const float r = (1.5f + 1.9f * h) * juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                            if (! greenBackdrop)
                                pushDiamondOrb (outVerts, gridSX_[r0 + (size_t) c], gridSY_[r0 + (size_t) c],
                                                r * 2.1f, r * 2.1f, lineCols[(size_t) c].mulAlpha (0.34f * pkT), false, pxUnit);
                            const RgbaF sparkCore = (darkScene ? coreCols[(size_t) c].mixWhite (0.65f)
                                                               : coreCols[(size_t) c].scaleRgb (0.72f)).mulAlpha (pkT);
                            pushDiamondOrb (outVerts, gridSX_[r0 + (size_t) c], gridSY_[r0 + (size_t) c],
                                            r * 0.9f, r * 0.9f, sparkCore, false, pxUnit);
                        }
                    }
                }
            }
            else if (craft.skin == CraftSkin::crt)
            {
                // Analog Oscilloscope Phosphor Pulsar: rock-steady curves, rich outer phosphor persistence glow (~2.05f) + crisp luminous trace core
                for (int c = 0; c < gridCols; ++c)
                {
                    const float h  = gridH01_[r0 + (size_t) c];
                    const float pw = juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    const uint8_t ci = (uint8_t) juce::jlimit (96, 255, 110 + (int) (h * 145.0f));
                    const float a = tokens.isChromaKey
                                        ? (h <= 0.03f ? 0.0f : juce::jlimit (0.0f, 0.96f, 0.25f + h * 1.1f) * fogKeep)
                                        : ((0.42f + 0.58f * juce::jmin (1.0f, h * 1.45f)) * fogKeep);
                    const RgbaF phosBody = darkScene
                                               ? rgbaFromLutA (palNear[ci], a).mixWhite (0.14f + 0.24f * h)
                                               : rgbaFromLutA (palNear[ci], a).scaleRgb (0.78f);
                    lineCols[(size_t) c] = phosBody;
                    coreCols[(size_t) c] = (darkScene ? phosBody.mixWhite (0.52f + 0.42f * h) : phosBody.scaleRgb (0.60f))
                                               .withAlpha (juce::jmin (1.0f, a + (0.16f + 0.14f * h) * fogKeep));
                    lineW[(size_t) c]    = (0.66f + 0.66f * h) * pw;
                    glowW[(size_t) c]    = lineW[(size_t) c] + (greenBackdrop ? 0.82f : (2.05f * pw));
                }
                pushSilkThreadRibbon (outVerts, &gridSX_[r0], &gridSY_[r0],
                                      lineCols.data(), coreCols.data(), lineW.data(), glowW.data(), gridCols, pxUnit);
            }
            else
            {
                if (craft.skin == CraftSkin::pinkXP && ! greenBackdrop)
                {
                    // Win98 dual-tone bevel shadow lip beneath pulsar ridge
                    const RgbaF bevelLo = RgbaF::from (PinkXP::dark, (craft.canvasDark ? 0.56f : 0.38f) * fogKeep);
                    const float lipOffY = 1.25f * pxUnit;
                    for (int c = 0; c < gridCols; ++c)
                    {
                        const float h = gridH01_[r0 + (size_t) c];
                        glowW[(size_t) c]    = gridSY_[r0 + (size_t) c] + lipOffY;
                        coreCols[(size_t) c] = bevelLo.mulAlpha (0.32f + 0.68f * juce::jmin (1.0f, h * 1.5f));
                        lineW[(size_t) c]    = (0.74f + 0.52f * h) * juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    }
                    pushRibbon (outVerts, &gridSX_[r0], glowW.data(), coreCols.data(), lineW.data(), gridCols, 0.74f, pxUnit);
                }

                const float featherPx = (craft.skin == CraftSkin::pinkXP) ? 0.74f
                                      : (craft.skin == CraftSkin::modern) ? 0.78f
                                      : (craft.skin == CraftSkin::glass)  ? (greenBackdrop ? 0.80f : 1.48f)
                                                                          : (greenBackdrop ? 0.80f : 1.32f);

                for (int c = 0; c < gridCols; ++c)
                {
                    const float h  = gridH01_[r0 + (size_t) c];
                    const float pw = juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    const uint8_t ci = (uint8_t) juce::jlimit (96, 255, 110 + (int) (h * 145.0f));
                    const float a = tokens.isChromaKey
                                        ? (h <= 0.03f ? 0.0f : juce::jlimit (0.0f, 0.96f, 0.25f + h * 1.1f) * fogKeep)
                                        : ((0.40f + 0.60f * juce::jmin (1.0f, h * 1.4f)) * fogKeep);
                    RgbaF col = rgbaFromLutA (palNear[ci], a);
                    if (craft.skin == CraftSkin::glass)
                        col = darkScene ? col.mixWhite (0.38f + 0.44f * h) : col.scaleRgb (0.66f);
                    else if (craft.skin == CraftSkin::pinkXP)
                        col = darkScene ? col.mixWhite (0.28f + 0.42f * h) : col.scaleRgb (0.80f);
                    else
                        col = darkScene ? col.mixWhite (0.18f + 0.30f * h) : col.scaleRgb (0.88f);

                    lineCols[(size_t) c] = col;
                    lineW[(size_t) c]    = (craft.skin == CraftSkin::modern) ? ((0.70f + 0.24f * h) * pw)
                                         : (craft.skin == CraftSkin::pinkXP) ? ((0.84f + 0.58f * h) * pw)
                                                                             : ((0.74f + 0.64f * h) * pw);
                }
                pushRibbon (outVerts, &gridSX_[r0], &gridSY_[r0], lineCols.data(), lineW.data(), gridCols, featherPx, pxUnit);

                if (craft.skin == CraftSkin::glass && ! craft.canvasDark && ! greenBackdrop)
                {
                    for (int c = 0; c < gridCols; ++c)
                    {
                        coreCols[(size_t) c] = lineCols[(size_t) c].scaleRgb (0.68f)
                                                   .withAlpha (juce::jmin (0.96f, lineCols[(size_t) c].a + 0.18f * fogKeep));
                        glowW[(size_t) c]    = 0.44f * juce::jlimit (0.70f, 1.40f, gridW_[r0 + (size_t) c]);
                    }
                    pushRibbon (outVerts, &gridSX_[r0], &gridSY_[r0], coreCols.data(), glowW.data(), gridCols, 0.72f, pxUnit);
                }
            }
        }
        return;
    }

    // ----------------------------------------------------------
    // Mode 3: Cyber Grid（赛博全息三维双向线框网格 + 6 大皮肤专属线框/棱镜/全息工艺）
    // ----------------------------------------------------------
    if (renderStyle == StyleMode::cyberGrid)
    {
        outVerts.reserve (outVerts.size() + totalGridPts * 360);
        const float maxFog = juce::jlimit (0.0f, 1.0f, depthFadePct * 0.01f);
        const bool  hollowVectorCrt = (craft.skin == CraftSkin::crt);

        for (int slot = dStart; slot != dEnd; slot += dStep)
        {
            const size_t r0 = (size_t) slot * (size_t) gridCols;
            const float depthFrac = gridV_[(size_t) slot];
            const float exitCur   = (depthFrac > 0.88f) ? juce::jlimit (0.0f, 1.0f, (1.0f - depthFrac) / 0.12f) : 1.0f;
            const float fogCur    = (1.0f - 0.72f * maxFog * depthFrac) * exitCur;
            const DepthRgba* palNear = lutRowAt (depthPalettesRgba_, depthFrac);
            const int slotPrev    = slot - dStep;

            if (slotPrev >= 0 && slotPrev < numGridRows)
            {
                const size_t rFar = (size_t) slotPrev * (size_t) gridCols;
                const float vFar  = gridV_[(size_t) slotPrev];
                const float exitFar = (vFar > 0.88f) ? juce::jlimit (0.0f, 1.0f, (1.0f - vFar) / 0.12f) : 1.0f;
                const float fogFar  = (1.0f - 0.72f * maxFog * vFar) * exitFar;
                const DepthRgba* palFar = lutRowAt (depthPalettesRgba_, vFar);

                // CRT Battlezone Hollow Vector Terminal: 0 facet fill (pure hollow vector wireframe!)
                if (! hollowVectorCrt)
                {
                    const float facetMul = (craft.skin == CraftSkin::glass)  ? 2.15f
                                         : (craft.skin == CraftSkin::modern) ? 0.72f
                                         : (craft.skin == CraftSkin::pinkXP) ? 0.65f
                                         : (craft.skin == CraftSkin::neon)   ? 0.85f
                                                                             : 1.10f;

                    for (int c = cCellStart; c != cCellEnd; c += cCellStep)
                    {
                        const float hCur  = gridH01_[r0   + (size_t) c];
                        const float hFar  = gridH01_[rFar + (size_t) c];
                        const float hCurN = gridH01_[r0   + (size_t) (c + 1)];
                        const float hFarN = gridH01_[rFar + (size_t) (c + 1)];
                        const float cellH = 0.25f * (hCur + hFar + hCurN + hFarN);
                        if (! tokens.isChromaKey || cellH > 0.05f)
                        {
                            const uint8_t ciCur = (uint8_t) juce::jmax ((int) gridColIdx_[r0   + (size_t) c], 56);
                            const uint8_t ciFar = (uint8_t) juce::jmax ((int) gridColIdx_[rFar + (size_t) c], 56);
                            const float baseA = (tokens.isChromaKey ? (cellH * 0.22f) : (0.025f + cellH * 0.18f)) * facetMul;

                            RgbaF qF0 = rgbaFromLutA (palFar[ciFar],  baseA * fogFar);
                            RgbaF qF1 = qF0;
                            RgbaF qN1 = rgbaFromLutA (palNear[ciCur], baseA * fogCur);
                            RgbaF qN0 = qN1;

                            if (craft.skin == CraftSkin::glass && cellH > 0.26f)
                            {
                                // Prism Glass Facets: refractive specular glint on high-energy tilted facets
                                const float tilt = juce::jlimit (0.0f, 1.0f, std::fabs (hCur - hCurN) * 3.0f + (cellH - 0.24f) * 1.2f);
                                qN0 = (darkScene ? qN0.mixWhite (0.58f * tilt) : qN0.scaleRgb (1.0f - 0.24f * tilt))
                                          .withAlpha (juce::jmin (0.78f, qN0.a + 0.18f * tilt * fogCur));
                                qF1 = qF1.scaleRgb (darkScene ? 0.82f : 0.88f);
                            }
                            else if (craft.skin == CraftSkin::chrome)
                            {
                                const float slope = (hCurN - hCur) * 2.4f;
                                const float shade = juce::jlimit (0.45f, 1.45f, 0.92f - slope);
                                qN0 = (shade > 1.0f) ? qN0.mixWhite ((shade - 1.0f) * 0.75f) : qN0.scaleRgb (shade);
                                qN1 = qN0;
                            }

                            pushQuad (outVerts,
                                      gridSX_[rFar + (size_t) c],       gridSY_[rFar + (size_t) c],       qF0,
                                      gridSX_[rFar + (size_t) (c + 1)], gridSY_[rFar + (size_t) (c + 1)], qF1,
                                      gridSX_[r0   + (size_t) (c + 1)], gridSY_[r0   + (size_t) (c + 1)], qN1,
                                      gridSX_[r0   + (size_t) c],       gridSY_[r0   + (size_t) c],       qN0);
                        }
                    }
                }

                for (int c = 0; c < gridCols; c += 2)
                {
                    const float hCur = gridH01_[r0   + (size_t) c];
                    const float hFar = gridH01_[rFar + (size_t) c];
                    if (! tokens.isChromaKey || juce::jmax (hCur, hFar) > 0.04f)
                    {
                        const uint8_t ciCur = (uint8_t) juce::jmax ((int) gridColIdx_[r0   + (size_t) c], 56);
                        const uint8_t ciFar = (uint8_t) juce::jmax ((int) gridColIdx_[rFar + (size_t) c], 56);
                        RgbaF lFar = rgbaFromLutA (palFar[ciFar],  (0.18f + 0.72f * hFar) * fogFar);
                        RgbaF lCur = rgbaFromLutA (palNear[ciCur], (0.18f + 0.72f * hCur) * fogCur);

                        if (craft.skin == CraftSkin::chrome)
                        {
                            lFar = darkScene ? lFar.mixWhite (0.48f * hFar) : lFar.scaleRgb (0.68f);
                            lCur = darkScene ? lCur.mixWhite (0.56f * hCur) : lCur.scaleRgb (0.68f);
                        }
                        else if (craft.skin == CraftSkin::neon)
                        {
                            lCur = lCur.mixRgb (craft.secRgba, juce::jlimit (0.0f, 0.55f, (hCur - 0.42f) * 1.2f));
                            if (! darkScene)
                            {
                                lFar = lFar.scaleRgb (0.68f);
                                lCur = lCur.scaleRgb (0.65f);
                            }
                        }

                        const float ribW = (craft.skin == CraftSkin::modern) ? 0.50f
                                         : (craft.skin == CraftSkin::chrome) ? 0.74f
                                         : (craft.skin == CraftSkin::crt)    ? 0.56f
                                         : (craft.skin == CraftSkin::pinkXP) ? 0.68f
                                                                             : 0.64f;
                        pushLine (outVerts, gridSX_[rFar + (size_t) c], gridSY_[rFar + (size_t) c], lFar,
                                  gridSX_[r0 + (size_t) c], gridSY_[r0 + (size_t) c], lCur, ribW * gridW_[r0 + (size_t) c], pxUnit);
                    }
                }
            }

            const float latWeight = (1.0f - 0.72f * maxFog * depthFrac) * slotRibbonWeight (slot, depthFrac);
            if (latWeight <= 0.004f)
                continue;

            // Neon Tron Laser Matrix: vertical laser drop-pins down to gridFX/gridFY on high peaks (h > 0.48)
            if (craft.skin == CraftSkin::neon)
            {
                for (int c = 0; c < gridCols; c += 2)
                {
                    const float h    = gridH01_[r0 + (size_t) c];
                    const float pRmp = juce::jlimit (0.0f, 1.0f, (h - 0.48f) * 6.0f);
                    if (pRmp > 0.004f)
                    {
                        const uint8_t ci = (uint8_t) juce::jmax ((int) gridColIdx_[r0 + (size_t) c], 96);
                        RgbaF pinTop = rgbaFromLutA (palNear[ci], ((darkScene ? 0.48f : 0.62f) + 0.38f * h) * latWeight * pRmp)
                                           .mixRgb (craft.secRgba, 0.45f);
                        pinTop = darkScene ? pinTop.mixWhite (0.45f) : pinTop.scaleRgb (0.62f);
                        const RgbaF pinBot = rgbaFromLutA (palNear[ci], (darkScene ? 0.08f : 0.14f) * latWeight * pRmp);
                        pushGlowFilament (outVerts,
                                          gridSX_[r0 + (size_t) c], gridSY_[r0 + (size_t) c], pinTop,
                                          gridFX_[r0 + (size_t) c], gridFY_[r0 + (size_t) c], pinBot,
                                          1.05f * gridW_[r0 + (size_t) c], pxUnit);
                        if (! tokens.isChromaKey)
                            pushDiamondOrb (outVerts, gridFX_[r0 + (size_t) c], gridFY_[r0 + (size_t) c],
                                            1.6f * gridW_[r0 + (size_t) c], 0.9f * gridW_[r0 + (size_t) c],
                                            pinTop.withAlpha (0.36f * latWeight * pRmp), false, pxUnit);
                    }
                }
            }

            for (int c = 0; c < gridCols; ++c)
            {
                const float h = gridH01_[r0 + (size_t) c];
                const uint8_t ci = (uint8_t) juce::jmax ((int) gridColIdx_[r0 + (size_t) c], 64);
                const float a = (tokens.isChromaKey ? (h <= 0.04f ? 0.0f : h * 1.2f) : (0.24f + 0.74f * h)) * latWeight;
                RgbaF lc = rgbaFromLutA (palNear[ci], a);
                if (craft.skin == CraftSkin::chrome)
                    lc = darkScene ? lc.mixWhite (0.20f + 0.52f * h) : lc.scaleRgb (0.72f);
                else if (craft.skin == CraftSkin::glass)
                    lc = darkScene ? lc.mixWhite (0.30f + 0.42f * h) : lc.scaleRgb (0.76f);
                else if (craft.skin == CraftSkin::neon)
                {
                    lc = lc.mixRgb (craft.secRgba, juce::jlimit (0.0f, 0.55f, (h - 0.40f) * 1.15f));
                    lc = darkScene ? lc.mixWhite (0.32f * h)
                                   : lc.scaleRgb (0.65f).withAlpha (juce::jmin (0.96f, lc.a + 0.18f * latWeight));
                }
                else if (craft.skin == CraftSkin::crt)
                    lc = darkScene ? lc.mixWhite (0.24f * h) : lc.scaleRgb (0.78f);
                else
                    lc = darkScene ? lc.mixWhite (0.22f * h) : lc.scaleRgb (0.86f);

                lineCols[(size_t) c] = lc;
                lineW[(size_t) c]    = ((craft.skin == CraftSkin::modern) ? (0.52f + 0.30f * h)
                                      : (craft.skin == CraftSkin::chrome) ? (0.72f + 0.48f * h)
                                      : (craft.skin == CraftSkin::neon)   ? (0.68f + 0.54f * h)
                                                                          : (0.64f + 0.42f * h)) * gridW_[r0 + (size_t) c];
            }

            const float latFeather = (craft.skin == CraftSkin::pinkXP) ? 0.74f
                                   : (craft.skin == CraftSkin::neon)   ? (greenBackdrop ? 0.80f : 1.78f)
                                   : (craft.skin == CraftSkin::crt)    ? (greenBackdrop ? 0.75f : 1.15f)
                                                                       : 0.74f;
            pushRibbon (outVerts, &gridSX_[r0], &gridSY_[r0], lineCols.data(), lineW.data(), gridCols, latFeather, pxUnit);

            // Skin-specific intersection beacons / vertex handles / vector crosshairs (smooth fade-in ramps, zero threshold pop)
            for (int c = 0; c < gridCols; c += 2)
            {
                const float h  = gridH01_[r0 + (size_t) c];
                const float pw = juce::jlimit (0.65f, 1.45f, gridW_[r0 + (size_t) c]);
                const float sx = gridSX_[r0 + (size_t) c];
                const float sy = gridSY_[r0 + (size_t) c];

                if (craft.skin == CraftSkin::pinkXP)
                {
                    const float rmp = juce::jlimit (0.0f, 1.0f, (h - 0.12f) * 7.0f);
                    if (rmp > 0.004f)
                    {
                        const float r = (1.0f + 1.35f * h) * pw;
                        const RgbaF outerH = (darkScene ? lineCols[(size_t) c].mixWhite (0.35f) : lineCols[(size_t) c].scaleRgb (0.70f)).mulAlpha (rmp);
                        pushPixelRect (outVerts, sx, sy, r, r, outerH, pxUnit);
                        const float coreRmp = juce::jlimit (0.0f, 1.0f, (h - 0.38f) * 6.0f);
                        if (coreRmp > 0.004f)
                            pushPixelRect (outVerts, sx, sy, r * 0.52f, r * 0.52f,
                                           RgbaF { 1.0f, 1.0f, 1.0f, outerH.a * coreRmp }, pxUnit);
                    }
                }
                else if (craft.skin == CraftSkin::chrome)
                {
                    const float rmp = juce::jlimit (0.0f, 1.0f, (h - 0.20f) * 7.0f);
                    if (rmp > 0.004f)
                    {
                        const float r = (1.25f + 1.55f * h) * pw;
                        const RgbaF bezel = RgbaF::from (PinkXP::dark, juce::jmin (0.94f, lineCols[(size_t) c].a * 1.1f) * rmp);
                        pushDiamondOrb (outVerts, sx, sy, r * 1.22f, r * 1.22f, bezel, false, pxUnit);
                        pushDiamondOrb (outVerts, sx, sy, r * 0.86f, r * 0.86f,
                                        RgbaF { 0.96f, 0.98f, 1.0f, bezel.a }, false, pxUnit);
                    }
                }
                else if (craft.skin == CraftSkin::modern)
                {
                    const float rmp = juce::jlimit (0.0f, 1.0f, (h - 0.36f) * 6.5f);
                    if (rmp > 0.004f)
                    {
                        const float r = (0.85f + 1.05f * h) * pw;
                        pushDiamondOrb (outVerts, sx, sy, r, r,
                                        (darkScene ? lineCols[(size_t) c].mixWhite (0.42f) : lineCols[(size_t) c].scaleRgb (0.75f)).mulAlpha (rmp),
                                        false, pxUnit);
                    }
                }
                else if (craft.skin == CraftSkin::glass)
                {
                    const float rmp = juce::jlimit (0.0f, 1.0f, (h - 0.25f) * 6.5f);
                    if (rmp > 0.004f)
                    {
                        const float r = (1.15f + 1.55f * h) * pw;
                        const RgbaF glint = (craft.canvasDark
                                                 ? RgbaF { 0.96f, 0.99f, 1.0f, juce::jmin (0.95f, lineCols[(size_t) c].a * 1.05f) }
                                                 : lineCols[(size_t) c].scaleRgb (0.68f).withAlpha (juce::jmin (0.92f, lineCols[(size_t) c].a))).mulAlpha (rmp);
                        pushDiamondOrb (outVerts, sx, sy, r * 1.35f, r * 0.72f, glint, false, pxUnit);
                        if (! craft.canvasDark)
                            pushDiamondOrb (outVerts, sx, sy, r * 0.62f, r * 0.62f,
                                            RgbaF { 1.0f, 1.0f, 1.0f, glint.a }, false, pxUnit);
                    }
                }
                else if (craft.skin == CraftSkin::neon)
                {
                    const float rmp = juce::jlimit (0.0f, 1.0f, (h - 0.24f) * 6.5f);
                    if (rmp > 0.004f)
                    {
                        const float r = (1.15f + 1.65f * h) * pw;
                        if (! greenBackdrop)
                            pushDiamondOrb (outVerts, sx, sy, r * 2.35f, r * 2.35f,
                                            lineCols[(size_t) c].mulAlpha (0.32f * rmp), false, pxUnit);
                        const RgbaF beaconCore = (darkScene
                                                      ? lineCols[(size_t) c].mixWhite (0.78f)
                                                      : lineCols[(size_t) c].scaleRgb (0.58f)
                                                            .withAlpha (juce::jmax (0.82f * latWeight, lineCols[(size_t) c].a))).mulAlpha (rmp);
                        pushDiamondOrb (outVerts, sx, sy, r * 0.96f, r * 0.96f, beaconCore, false, pxUnit);
                    }
                }
                else
                {
                    const float rmp = juce::jlimit (0.0f, 1.0f, (h - 0.22f) * 6.5f);
                    if (rmp > 0.004f)
                    {
                        const float arm = (2.1f + 2.7f * h) * pw * pxUnit;
                        const RgbaF ch  = (darkScene
                                               ? lineCols[(size_t) c].mixWhite (0.55f).withAlpha (juce::jmin (0.96f, lineCols[(size_t) c].a + 0.16f))
                                               : lineCols[(size_t) c].scaleRgb (0.68f).withAlpha (juce::jmin (0.94f, lineCols[(size_t) c].a + 0.16f))).mulAlpha (rmp);
                        pushGlowFilament (outVerts, sx - arm, sy, ch, sx + arm, sy, ch, 0.88f, pxUnit);
                        pushGlowFilament (outVerts, sx, sy - arm, ch, sx, sy + arm, ch, 0.88f, pxUnit);
                    }
                }
            }
        }
        return;
    }

    // ----------------------------------------------------------
    // Mode 4: Starlight Drift（星尘悬浮粒子云 + 6 大皮肤专属星辰/水银滴/玻璃泡/等离子/雷达点工艺）
    // ----------------------------------------------------------
    if (renderStyle == StyleMode::starlightDrift)
    {
        outVerts.reserve (outVerts.size() + totalGridPts * 320);
        const float maxFog = juce::jlimit (0.0f, 1.0f, depthFadePct * 0.01f);
        const float linkGate  = (craft.skin == CraftSkin::neon)   ? 0.18f
                              : (craft.skin == CraftSkin::glass)  ? 0.20f
                              : (craft.skin == CraftSkin::modern) ? 0.26f
                              : (craft.skin == CraftSkin::pinkXP) ? 0.32f
                                                                  : 0.22f;
        const float linkScale = (craft.skin == CraftSkin::neon)   ? 0.56f
                              : (craft.skin == CraftSkin::glass)  ? 0.44f
                              : (craft.skin == CraftSkin::modern) ? 0.28f
                              : (craft.skin == CraftSkin::crt)    ? 0.24f
                                                                  : 0.36f;

        for (int slot = dStart; slot != dEnd; slot += dStep)
        {
            const size_t r0 = (size_t) slot * (size_t) gridCols;
            const float depthFrac = gridV_[(size_t) slot];
            const float fogKeep   = (1.0f - 0.74f * maxFog * depthFrac) * slotRibbonWeight (slot, depthFrac);
            if (fogKeep <= 0.004f)
                continue;
            const DepthRgba* palNear = lutRowAt (depthPalettesRgba_, depthFrac);

            for (int c = cCellStart; c != cCellEnd; c += cCellStep)
            {
                const float h0 = gridH01_[r0 + (size_t) c];
                const float h1 = gridH01_[r0 + (size_t) (c + 1)];
                const float lRmp = juce::jlimit (0.0f, 1.0f, (juce::jmin (h0, h1) - linkGate) * 7.0f);
                if (lRmp > 0.004f)
                {
                    RgbaF lc0 = rgbaFromLutA (palNear[gridColIdx_[r0 + (size_t) c]],       h0 * linkScale * fogKeep * lRmp);
                    RgbaF lc1 = rgbaFromLutA (palNear[gridColIdx_[r0 + (size_t) (c + 1)]], h1 * linkScale * fogKeep * lRmp);
                    if (craft.skin == CraftSkin::neon)
                    {
                        lc0 = lc0.mixRgb (craft.secRgba, juce::jlimit (0.0f, 0.5f, (h0 - 0.45f) * 1.1f));
                        lc1 = lc1.mixRgb (craft.secRgba, juce::jlimit (0.0f, 0.5f, (h1 - 0.45f) * 1.1f));
                        if (! darkScene)
                        {
                            lc0 = lc0.scaleRgb (0.68f);
                            lc1 = lc1.scaleRgb (0.68f);
                        }
                    }
                    else if (craft.skin == CraftSkin::glass)
                    {
                        lc0 = darkScene ? lc0.mixWhite (0.34f) : lc0.scaleRgb (0.68f);
                        lc1 = darkScene ? lc1.mixWhite (0.34f) : lc1.scaleRgb (0.68f);
                    }
                    const float lHalfW = ((craft.skin == CraftSkin::pinkXP) ? 0.62f
                                        : (craft.skin == CraftSkin::glass)  ? 0.66f
                                                                            : 0.56f) * gridW_[r0 + (size_t) c];
                    pushLine (outVerts,
                              gridSX_[r0 + (size_t) c],       gridSY_[r0 + (size_t) c],       lc0,
                              gridSX_[r0 + (size_t) (c + 1)], gridSY_[r0 + (size_t) (c + 1)], lc1,
                              lHalfW, pxUnit);
                }
            }

            const int pStart = (cam.eyeX < 0.0f) ? (gridCols - 1) : 0;
            const int pEnd   = (cam.eyeX < 0.0f) ? -1             : gridCols;
            const int pStep  = (cam.eyeX < 0.0f) ? -1             : 1;
            for (int c = pStart; c != pEnd; c += pStep)
            {
                const float hFloor = tokens.isChromaKey ? 0.06f : 0.025f;
                const float h = gridH01_[r0 + (size_t) c];
                if (h <= hFloor)
                    continue;
                const float pRmp = juce::jlimit (0.0f, 1.0f, (h - hFloor) * 18.0f);

                const float sx  = gridSX_[r0 + (size_t) c];
                const float sy  = gridSY_[r0 + (size_t) c];
                const float pw  = juce::jlimit (0.60f, 1.50f, gridW_[r0 + (size_t) c]);
                const uint8_t ci = (uint8_t) juce::jmax ((int) gridColIdx_[r0 + (size_t) c], 72);
                const DepthRgba& dCol = palNear[ci];
                const float hCurve = 0.40f * h + 0.60f * std::sqrt (h);
                const float alpha  = juce::jlimit (0.0f, 0.96f, (0.20f + 0.85f * hCurve) * fogKeep * pRmp);
                const RgbaF baseCol = rgbaFromLutA (dCol, alpha);
                const RgbaF core    = baseCol.mixWhite (darkScene ? (0.22f + 0.48f * h) : 0.08f);
                const float rad     = (0.95f + 2.35f * h) * pw;

                if (craft.skin == CraftSkin::pinkXP)
                {
                    // 16-Bit Pixel Stars: smooth-gliding crisp square pixel gems + smooth 4-arm cross-stars (+) on loud peaks
                    const RgbaF gemCol  = darkScene ? core : baseCol.scaleRgb (0.84f);
                    const float starRmp = juce::jlimit (0.0f, 1.0f, (h - 0.48f) * 5.0f);
                    const float gemR    = (rad * 0.92f) * (1.0f - 0.42f * starRmp);
                    pushPixelRect (outVerts, sx, sy, gemR, gemR, gemCol.mulAlpha (1.0f - 0.45f * starRmp), pxUnit);
                    if (starRmp > 0.004f)
                    {
                        const float arm   = juce::jmax (gemR * 1.85f, (2.5f + 3.0f * starRmp) * pw);
                        const float thick = juce::jmax (0.95f, 0.92f * pw);
                        const RgbaF starCore = (darkScene ? gemCol.mixWhite (0.84f) : RgbaF { 1.0f, 1.0f, 1.0f, alpha }).mulAlpha (starRmp);
                        pushPixelCrossStar (outVerts, sx, sy, arm, thick, gemCol.mulAlpha (starRmp), starCore, pxUnit);
                    }
                }
                else if (craft.skin == CraftSkin::chrome)
                {
                    // Liquid Chrome Droplets: gunmetal base + chrome body + tiny mirror-white upper-left specular pin-dot
                    const RgbaF gunmetal = baseCol.scaleRgb (0.38f);
                    const RgbaF body     = darkScene ? core.mixWhite (0.18f) : baseCol.scaleRgb (0.78f);
                    pushDiamondOrb (outVerts, sx, sy, rad * 1.16f, rad * 1.16f, gunmetal, false, pxUnit);
                    pushDiamondOrb (outVerts, sx + 0.14f * rad * pxUnit, sy + 0.14f * rad * pxUnit,
                                    rad * 0.88f, rad * 0.88f, body, false, pxUnit);
                    const float pinRmp = juce::jlimit (0.0f, 1.0f, (h - 0.12f) * 8.0f);
                    if (pinRmp > 0.004f)
                    {
                        const float pinOff = 0.34f * rad * pxUnit;
                        const float pinRad = juce::jmax (0.68f, rad * 0.36f);
                        pushDiamondOrb (outVerts, sx - pinOff, sy - pinOff, pinRad, pinRad,
                                        RgbaF { 1.0f, 1.0f, 1.0f, juce::jmin (1.0f, alpha * 1.05f) * pinRmp }, false, pxUnit);
                    }
                }
                else if (craft.skin == CraftSkin::glass)
                {
                    // Plump Frosted-Glass Pearls: soft refractive halo + bright legible glass body + crisp prism rim + upper-left specular glint
                    const float gRad   = juce::jmax (1.75f, (1.55f + 3.05f * h) * pw);
                    const float gAlpha = tokens.isChromaKey
                                             ? alpha
                                             : juce::jlimit (0.0f, 0.96f, (0.48f + 0.50f * std::sqrt (h)) * fogKeep * pRmp);

                    if (! greenBackdrop)
                    {
                        const RgbaF haloCol = darkScene
                                                  ? rgbaFromLutA (dCol, gAlpha * 0.30f).mixWhite (0.28f)
                                                  : rgbaFromLutA (dCol, gAlpha * 0.28f).scaleRgb (0.72f);
                        pushDiamondOrb (outVerts, sx, sy, gRad * 1.95f, gRad * 1.95f, haloCol, false, pxUnit);
                    }

                    const RgbaF fillCol = greenBackdrop
                                              ? rgbaFromLutA (dCol, gAlpha * 0.90f)
                                              : (darkScene
                                                     ? rgbaFromLutA (dCol, gAlpha * 0.78f).mixWhite (0.22f + 0.22f * h)
                                                     : rgbaFromLutA (dCol, gAlpha * 0.86f).scaleRgb (0.76f));
                    pushDiamondOrb (outVerts, sx, sy, gRad * 1.04f, gRad * 1.04f, fillCol, false, pxUnit);

                    const float Ri = gRad * 0.96f * pxUnit;
                    const float Ro = Ri + juce::jmax (0.94f, 0.36f * gRad) * pxUnit;
                    const RgbaF rimHi = darkScene
                                            ? rgbaFromLutA (dCol, juce::jmin (0.98f, gAlpha * 1.06f)).mixWhite (0.84f)
                                            : rgbaFromLutA (dCol, juce::jmin (0.98f, gAlpha * 1.06f)).scaleRgb (0.42f);
                    const RgbaF rimLo = darkScene
                                            ? rgbaFromLutA (dCol, gAlpha * 0.84f).mixWhite (0.36f)
                                            : rgbaFromLutA (dCol, gAlpha * 0.90f).scaleRgb (0.60f);
                    pushQuad (outVerts, sx,      sy - Ro, rimHi, sx + Ro, sy,      rimLo, sx + Ri, sy,      rimLo, sx,      sy - Ri, rimHi);
                    pushQuad (outVerts, sx + Ro, sy,      rimLo, sx,      sy + Ro, rimLo, sx,      sy + Ri, rimLo, sx + Ri, sy,      rimLo);
                    pushQuad (outVerts, sx,      sy + Ro, rimLo, sx - Ro, sy,      rimHi, sx - Ri, sy,      rimHi, sx,      sy + Ri, rimLo);
                    pushQuad (outVerts, sx - Ro, sy,      rimHi, sx,      sy - Ro, rimHi, sx,      sy - Ri, rimHi, sx - Ri, sy,      rimHi);

                    const float glintR = juce::jmax (0.72f, gRad * 0.32f);
                    pushDiamondOrb (outVerts, sx - 0.32f * Ro, sy - 0.32f * Ro,
                                    glintR, glintR,
                                    RgbaF { 1.0f, 1.0f, 1.0f, juce::jmin (0.98f, gAlpha * 0.95f) }, false, pxUnit);
                }
                else if (craft.skin == CraftSkin::neon)
                {
                    // Plasma Sparks & Ion Trails: vertical ion tail drop-lines + wide neon bloom halo + blazing spark core
                    const float shift = juce::jlimit (0.0f, 0.58f, (h - 0.42f) * 1.15f);
                    const RgbaF sparkBase = baseCol.mixRgb (craft.secRgba, shift);

                    const float ionRmp = juce::jlimit (0.0f, 1.0f, (h - 0.44f) * 6.5f);
                    if (ionRmp > 0.004f)
                    {
                        const float fx = gridFX_[r0 + (size_t) c];
                        const float fy = gridFY_[r0 + (size_t) c];
                        const float tFrac = juce::jlimit (0.28f, 0.76f, (h - 0.34f) * 1.05f);
                        const float tx = sx + (fx - sx) * tFrac;
                        const float ty = sy + (fy - sy) * tFrac;
                        pushGlowFilament (outVerts,
                                          sx, sy, (darkScene ? sparkBase : sparkBase.scaleRgb (0.72f)).withAlpha (alpha * 0.58f * ionRmp),
                                          tx, ty, sparkBase.withAlpha (0.0f),
                                          0.98f * pw, pxUnit);
                    }

                    const float haloRmp = juce::jlimit (0.0f, 1.0f, (h - 0.10f) * 8.0f);
                    if (! greenBackdrop && haloRmp > 0.004f)
                        pushDiamondOrb (outVerts, sx, sy, rad * 2.65f, rad * 2.65f,
                                        sparkBase.withAlpha (alpha * (darkScene ? 0.32f : 0.38f) * haloRmp), false, pxUnit);

                    const RgbaF sparkCore = darkScene
                                                ? sparkBase.mixWhite (0.45f + 0.48f * h)
                                                : sparkBase.scaleRgb (0.58f)
                                                      .withAlpha (juce::jmin (0.98f, juce::jmax (alpha, (0.55f + 0.42f * h) * fogKeep * pRmp)));
                    pushDiamondOrb (outVerts, sx, sy, rad, rad, sparkCore, false, pxUnit);
                }
                else if (craft.skin == CraftSkin::crt)
                {
                    // Radar Phosphor Blips: horizontal-scan stretched phosphor radar blips (rx = 1.85*rad, ry = 0.72*rad)
                    const RgbaF phosCore = darkScene ? core.mixWhite (0.22f * h) : baseCol.scaleRgb (0.76f);
                    const float haloRmp  = juce::jlimit (0.0f, 1.0f, (h - 0.10f) * 8.0f);
                    if (! greenBackdrop && haloRmp > 0.004f)
                        pushDiamondOrb (outVerts, sx, sy, rad * 2.85f, rad * 0.96f,
                                        rgbaFromLutA (dCol, alpha * 0.26f * haloRmp), false, pxUnit);
                    pushDiamondOrb (outVerts, sx, sy, rad * 1.85f, rad * 0.72f, phosCore, false, pxUnit);
                }
                else
                {
                    // Modern Minimal: Studio Bokeh Cloud
                    const float haloRmp = juce::jlimit (0.0f, 1.0f, (h - 0.14f) * 7.0f);
                    if (! greenBackdrop && haloRmp > 0.004f)
                        pushDiamondOrb (outVerts, sx, sy, rad * 1.72f, rad * 1.72f,
                                        rgbaFromLutA (dCol, alpha * 0.17f * haloRmp), false, pxUnit);
                    pushDiamondOrb (outVerts, sx, sy, rad * 0.92f, rad * 0.92f, core, false, pxUnit);
                }
            }
        }
        return;
    }

    // ----------------------------------------------------------
    // Mode 0: Terrain（真三维连接高度场山体曲面 + 前侧悬崖立面裙边 + 6 大皮肤专属地貌材质）
    // ----------------------------------------------------------
    const auto ridge = resolveRidgeStyle (tokens, showRidges, darkScene, colourMode);
    const bool drawRidges    = (ridge.baseAlpha > 0.001f);
    const int  ridgeFloorIdx = tokens.isChromaKey ? 15 : 3;
    const float ridgeRampInv = tokens.isChromaKey ? (1.0f / 14.0f) : (1.0f / 10.0f);
    const bool  translucentTerrain = (craft.skin == CraftSkin::glass) && (! tokens.isChromaKey);

    outVerts.reserve (outVerts.size() + totalGridPts * 192);
    const RgbaF terrainFadeBg = RgbaF::from (depthFadeTarget_, 1.0f);

    gridVertCol_.resize (totalGridPts);
    for (int slot = 0; slot < numGridRows; ++slot)
    {
        const float v   = gridV_[(size_t) slot];
        const DepthRgba* palRow = lutRowAt (depthPalettesRgba_, v);
        const size_t rowBase = (size_t) slot * (size_t) gridCols;
        const size_t rowPrev = (size_t) juce::jmax (0, slot - 1) * (size_t) gridCols;
        const size_t rowNext = (size_t) juce::jmin (numGridRows - 1, slot + 1) * (size_t) gridCols;

        for (int c = 0; c < gridCols; ++c)
        {
            const size_t gi = rowBase + (size_t) c;
            const float  h  = gridH01_[gi];
            const uint8_t ci = gridColIdx_[gi];

            RgbaF col = rgbaFromLut (palRow[ci]);

            if (craft.skin == CraftSkin::chrome)
            {
                // Machined Liquid-Metal Massif: 3D directional slope shading (dH/dx + dH/dz metallic reflection)
                const float hL = gridH01_[rowBase + (size_t) juce::jmax (0, c - 1)];
                const float hR = gridH01_[rowBase + (size_t) juce::jmin (gridCols - 1, c + 1)];
                const float hF = gridH01_[rowPrev + (size_t) c];
                const float hB = gridH01_[rowNext + (size_t) c];
                const float dhx = (hR - hL) * 3.4f;
                const float dhz = (hB - hF) * 2.8f;
                const float invN = 1.0f / std::sqrt (dhx * dhx + dhz * dhz + 1.0f);
                // Key light from upper-left-front (-0.60, +0.58, -0.55)
                const float ndotl = juce::jlimit (0.0f, 1.0f, (0.60f * dhx + 0.58f + 0.55f * dhz) * invN);
                const float s2 = ndotl * ndotl;
                const float spec = s2 * s2 * ndotl;
                col = col.scaleRgb (0.36f + 0.68f * ndotl)
                         .mixWhite ((darkScene ? 0.62f : 0.48f) * spec * juce::jlimit (0.15f, 1.0f, h * 2.2f));
            }
            else if (craft.skin == CraftSkin::glass)
            {
                // Crystal Ice-Glass Massif: semi-translucent crystal mountain surface (alpha ~0.80)
                if (translucentTerrain)
                    col = col.withAlpha (0.74f + 0.12f * h);
                if (darkScene)
                    col = col.mixWhite (0.18f * h);
            }
            else if (craft.skin == CraftSkin::neon)
            {
                // Synthwave Outrun Mountains: darkened midnight mountain faces contrasting blazing neon ridge & canyon veins
                col = col.scaleRgb (darkScene ? (0.34f + 0.14f * h) : (0.48f + 0.16f * h));
            }
            else if (craft.skin == CraftSkin::pinkXP)
            {
                // Win98 Dual-Tone Bevel Slope Shading: smooth directional highlight/shadow contrast without step chatter
                const float hL = gridH01_[rowBase + (size_t) juce::jmax (0, c - 1)];
                const float hR = gridH01_[rowBase + (size_t) juce::jmin (gridCols - 1, c + 1)];
                const float hF = gridH01_[rowPrev + (size_t) c];
                const float hB = gridH01_[rowNext + (size_t) c];
                const float bevel = juce::jlimit (-0.16f, 0.18f, 0.65f * (hL - hR) + 0.50f * (hB - hF));
                col = (bevel >= 0.0f) ? col.mixWhite (bevel) : col.scaleRgb (1.0f + bevel);
            }
            // Note: CraftSkin::crt & CraftSkin::modern preserve clean, natural, vibrant depthPalettesRgba_ Gouraud colors!

            if (v > 0.90f)
            {
                const float k = juce::jlimit (0.0f, 1.0f, (1.0f - v) * 10.0f);
                if (depthTransparent_ || translucentTerrain)
                {
                    col = col.mulAlpha (k);
                }
                else
                {
                    col = { terrainFadeBg.r + (col.r - terrainFadeBg.r) * k,
                            terrainFadeBg.g + (col.g - terrainFadeBg.g) * k,
                            terrainFadeBg.b + (col.b - terrainFadeBg.b) * k,
                            col.a };
                }
            }
            gridVertCol_[gi] = { col.r, col.g, col.b, col.a };
        }
    }

    auto emitTerrainCell = [&] (int slotNear, int slotFar, int c)
    {
        const size_t iF0 = (size_t) slotFar  * (size_t) gridCols + (size_t) c;
        const size_t iF1 = iF0 + 1;
        const size_t iN0 = (size_t) slotNear * (size_t) gridCols + (size_t) c;
        const size_t iN1 = iN0 + 1;

        const RgbaF cF0 = rgbaFromLut (gridVertCol_[iF0]);
        const RgbaF cF1 = rgbaFromLut (gridVertCol_[iF1]);
        const RgbaF cN1 = rgbaFromLut (gridVertCol_[iN1]);
        const RgbaF cN0 = rgbaFromLut (gridVertCol_[iN0]);
        if (cF0.a <= 0.001f && cF1.a <= 0.001f && cN0.a <= 0.001f && cN1.a <= 0.001f)
            return;

        pushQuad (outVerts,
                  gridSX_[iF0], gridSY_[iF0], cF0,
                  gridSX_[iF1], gridSY_[iF1], cF1,
                  gridSX_[iN1], gridSY_[iN1], cN1,
                  gridSX_[iN0], gridSY_[iN0], cN0);

        // Neon Synthwave Outrun Mountains: glowing longitudinal neon canyon veins every 4 columns
        if (craft.skin == CraftSkin::neon && (c % 4 == 0))
        {
            const float hN = gridH01_[iN0];
            const float hF = gridH01_[iF0];
            if (! tokens.isChromaKey || juce::jmax (hN, hF) > 0.05f)
            {
                const float vN  = gridV_[(size_t) slotNear];
                const float vF  = gridV_[(size_t) slotFar];
                const float wN  = slotRibbonWeight (slotNear, vN) * (1.0f - 0.65f * vN);
                const float wF  = slotRibbonWeight (slotFar,  vF) * (1.0f - 0.65f * vF);
                const RgbaF veinBase = craft.secRgba.mixRgb (RgbaF::from (ridge.colour), 0.38f);
                const RgbaF vColF = veinBase.withAlpha ((0.24f + 0.58f * hF) * wF);
                const RgbaF vColN = veinBase.mixWhite (darkScene ? (0.35f * hN) : 0.12f)
                                            .withAlpha ((0.24f + 0.58f * hN) * wN);
                pushGlowFilament (outVerts,
                                  gridSX_[iF0], gridSY_[iF0], vColF,
                                  gridSX_[iN0], gridSY_[iN0], vColN,
                                  1.02f * gridW_[iN0], pxUnit);
            }
        }
    };

    const float ridgeWidthMul = (craft.skin == CraftSkin::pinkXP) ? 1.24f
                              : (craft.skin == CraftSkin::modern) ? 0.78f
                              : (craft.skin == CraftSkin::neon)   ? 1.18f
                              : (craft.skin == CraftSkin::glass)  ? 1.10f
                              : (craft.skin == CraftSkin::crt)    ? 1.08f
                                                                  : 1.00f;
    const float ridgeAlphaMul = (craft.skin == CraftSkin::pinkXP) ? 1.22f
                              : (craft.skin == CraftSkin::modern) ? 0.80f
                              : (craft.skin == CraftSkin::neon)   ? 1.32f
                              : (craft.skin == CraftSkin::glass)  ? 1.30f
                              : (craft.skin == CraftSkin::chrome) ? 1.20f
                              : (craft.skin == CraftSkin::crt)    ? 1.18f
                                                                  : 1.12f;
    const float ridgeFeather  = (craft.skin == CraftSkin::pinkXP) ? 0.74f
                              : (craft.skin == CraftSkin::neon)   ? (greenBackdrop ? 0.82f : 2.15f)
                              : (craft.skin == CraftSkin::crt)    ? (greenBackdrop ? 0.80f : 1.46f)
                              : (craft.skin == CraftSkin::glass)  ? (greenBackdrop ? 0.75f : 1.12f)
                                                                  : 0.74f;

    auto resolveCrestRgba = [&] (float oa, float elev, float hVal) noexcept -> RgbaF
    {
        const float a = juce::jlimit (0.0f, 0.98f, oa * elev);
        if (craft.skin == CraftSkin::glass)
            return (craft.canvasDark ? RgbaF { 0.96f, 0.99f, 1.0f, a }
                                     : RgbaF::from (ridge.colour, a));
        if (craft.skin == CraftSkin::chrome)
            return (darkScene ? RgbaF::from (ridge.colour, a).mixWhite (0.45f * hVal)
                              : RgbaF::from (ridge.colour, a));
        if (craft.skin == CraftSkin::neon)
            return RgbaF::from (ridge.colour, a)
                       .mixRgb (craft.secRgba, juce::jlimit (0.0f, 0.45f, (hVal - 0.50f) * 1.1f))
                       .mixWhite (darkScene ? (0.42f * hVal) : 0.14f);
        if (craft.skin == CraftSkin::crt)
        {
            const RgbaF phosCrest = RgbaF::from (ridge.colour, a)
                                        .mixRgb (craft.priRgba, useThemeColours() ? 0.25f : 0.65f);
            return darkScene ? phosCrest.mixWhite (0.28f + 0.26f * hVal)
                             : phosCrest.scaleRgb (0.72f);
        }
        return RgbaF::from (ridge.colour, a);
    };

    auto emitTerrainRidgeRow = [&] (int slot)
    {
        if (! drawRidges)
            return;
        const float depthFrac = gridV_[(size_t) slot];
        const float wgt       = slotRibbonWeight (slot, depthFrac);
        if (wgt <= 0.004f)
            return;
        const float outlineAlpha = juce::jmin (0.98f, ridge.baseAlpha * ridgeAlphaMul) * (1.0f - 0.70f * depthFrac) * wgt;
        const float baseHalfW    = juce::jmax (0.56f, 0.54f * ridge.cpuWidth * ridgeWidthMul);
        const size_t r0          = (size_t) slot * (size_t) gridCols;

        for (int c = 0; c < gridCols; ++c)
        {
            const int ci = (int) gridColIdx_[r0 + (size_t) c];
            const float elev = (ci <= ridgeFloorIdx)
                                   ? 0.0f
                                   : juce::jlimit (0.0f, 1.0f, (float) (ci - ridgeFloorIdx) * ridgeRampInv);
            lineCols[(size_t) c] = resolveCrestRgba (outlineAlpha, elev, gridH01_[r0 + (size_t) c]);
            lineW[(size_t) c]    = baseHalfW * juce::jlimit (0.75f, 1.30f, gridW_[r0 + (size_t) c]);
        }
        pushRibbon (outVerts, &gridSX_[r0], &gridSY_[r0], lineCols.data(), lineW.data(), gridCols, ridgeFeather, pxUnit);
    };

    if (zPrimary)
    {
        for (int slot = dStart; slot != dEnd; slot += dStep)
        {
            const int slotFar = slot - dStep;
            if (slotFar >= 0 && slotFar < numGridRows)
            {
                for (int c = cCellStart; c != cCellEnd; c += cCellStep)
                    emitTerrainCell (slot, slotFar, c);
            }
            emitTerrainRidgeRow (slot);
        }
    }
    else
    {
        for (int c = cCellStart; c != cCellEnd; c += cCellStep)
        {
            for (int slot = dStart; slot != dEnd; slot += dStep)
            {
                const int slotFar = slot - dStep;
                if (slotFar >= 0 && slotFar < numGridRows)
                    emitTerrainCell (slot, slotFar, c);

                if (drawRidges)
                {
                    const float depthFrac = gridV_[(size_t) slot];
                    const float wgt       = slotRibbonWeight (slot, depthFrac);
                    if (wgt > 0.004f)
                    {
                        const size_t r0 = (size_t) slot * (size_t) gridCols;
                        const int ci0 = (int) gridColIdx_[r0 + (size_t) c];
                        const int ci1 = (int) gridColIdx_[r0 + (size_t) (c + 1)];
                        const float e0 = (ci0 <= ridgeFloorIdx) ? 0.0f : juce::jlimit (0.0f, 1.0f, (float) (ci0 - ridgeFloorIdx) * ridgeRampInv);
                        const float e1 = (ci1 <= ridgeFloorIdx) ? 0.0f : juce::jlimit (0.0f, 1.0f, (float) (ci1 - ridgeFloorIdx) * ridgeRampInv);
                        if (e0 > 0.005f || e1 > 0.005f)
                        {
                            const float oa = juce::jmin (0.98f, ridge.baseAlpha * ridgeAlphaMul) * (1.0f - 0.70f * depthFrac) * wgt;
                            pushLine (outVerts,
                                      gridSX_[r0 + (size_t) c],       gridSY_[r0 + (size_t) c],       resolveCrestRgba (oa, e0, gridH01_[r0 + (size_t) c]),
                                      gridSX_[r0 + (size_t) (c + 1)], gridSY_[r0 + (size_t) (c + 1)], resolveCrestRgba (oa, e1, gridH01_[r0 + (size_t) (c + 1)]),
                                      juce::jmax (0.56f, 0.54f * ridge.cpuWidth * ridgeWidthMul) * gridW_[r0 + (size_t) c], pxUnit);
                        }
                    }
                }
            }
        }
    }

    // 封闭三维山体面向镜头的侧边与前缘悬崖立面裙边（赋予雕塑实体厚度且仅绘制 1 道外立面，零内部过绘）
    if (! transparentBackdrop)
    {
        if (cam.eyeX < -1.18f || cam.eyeX > 1.18f)
        {
            const int sideC = (cam.eyeX < -1.18f) ? 0 : (gridCols - 1);
            for (int slot = dStart; slot != dEnd; slot += dStep)
            {
                const int slotFar = slot - dStep;
                if (slotFar < 0 || slotFar >= numGridRows)
                    continue;
                const size_t iFar  = (size_t) slotFar * (size_t) gridCols + (size_t) sideC;
                const size_t iNear = (size_t) slot    * (size_t) gridCols + (size_t) sideC;
                const RgbaF cFar  = rgbaFromLut (gridVertCol_[iFar]).scaleRgb (0.76f);
                const RgbaF cNear = rgbaFromLut (gridVertCol_[iNear]).scaleRgb (0.76f);
                if (cFar.a > 0.001f || cNear.a > 0.001f)
                    pushQuad (outVerts,
                              gridSX_[iFar],  gridSY_[iFar],  cFar,
                              gridSX_[iNear], gridSY_[iNear], cNear,
                              gridFX_[iNear], gridFY_[iNear], cNear,
                              gridFX_[iFar],  gridFY_[iFar],  cFar);
            }
        }

        const int frontSlot = (cam.cosYaw >= 0.0f) ? 0 : (numGridRows - 1);
        const float frontWz = 2.0f * gridV_[(size_t) frontSlot] - 1.0f;
        if ((cam.cosYaw >= 0.0f && cam.eyeZ < frontWz) || (cam.cosYaw < 0.0f && cam.eyeZ > frontWz))
        {
            const size_t rFront = (size_t) frontSlot * (size_t) gridCols;
            for (int c = cCellStart; c != cCellEnd; c += cCellStep)
            {
                const RgbaF c0 = rgbaFromLut (gridVertCol_[rFront + (size_t) c]).scaleRgb (0.88f);
                const RgbaF c1 = rgbaFromLut (gridVertCol_[rFront + (size_t) (c + 1)]).scaleRgb (0.88f);
                if (c0.a > 0.001f || c1.a > 0.001f)
                    pushQuad (outVerts,
                              gridSX_[rFront + (size_t) c],       gridSY_[rFront + (size_t) c],       c0,
                              gridSX_[rFront + (size_t) (c + 1)], gridSY_[rFront + (size_t) (c + 1)], c1,
                              gridFX_[rFront + (size_t) (c + 1)], gridFY_[rFront + (size_t) (c + 1)], c1,
                              gridFX_[rFront + (size_t) c],       gridFY_[rFront + (size_t) c],       c0);
            }
            if (zPrimary)
                emitTerrainRidgeRow (frontSlot);
        }
    }
}

// ----------------------------------------------------------
// OpenGL 直绘快照（零软件位图拷贝，单次 GL_TRIANGLES VBO 提交）
// ----------------------------------------------------------
void Spectrogram3DModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;

    static const bool glDisabled = juce::SystemStats::getEnvironmentVariable ("Y2K_NO_S3D_GL", "").isNotEmpty();
    if (glDisabled)
        return;

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto plot   = canvas.reduced (2);
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8)
        return;

    auto snap = beginGlSnapshot();
    snap->snapToPixels    = false;
    snap->renderToLogical = true;
    snap->logicalW        = canvas.getWidth();
    snap->logicalH        = canvas.getHeight();
    snap->canvasLocal     = canvas;
    snap->fxRect          = canvas;

    buildSceneVertices (snap->vertices, canvas, plot, /*includeWellBackplate=*/ true);

    const int totalVerts = (int) (snap->vertices.size() / 6);
    if (totalVerts > 0)
        snap->segments.push_back ({ 0, totalVerts, Primitive::Triangles });

    publishGlSnapshot (std::move (snap));
}

juce::Rectangle<int> Spectrogram3DModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return getCanvasBounds (contentBounds);
}

void Spectrogram3DModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    const auto plot = canvas.reduced (2);
    drawAxisLabels (g, plot);
    if (cameraHudAlpha_ > 0.01f)
        drawCameraHud (g, plot);
    if (hoverActive && ! draggingCamera_)
        drawHoverRuler (g, canvas);
}

// ----------------------------------------------------------
// 软件回退路径（Steam Overlay 单 GL 浮窗 / 离线导出 / 截图快照）
//   与 buildGlSnapshot 共用同一份 buildSceneVertices 顶点流 + 4x RGSS 抗锯齿光栅
// ----------------------------------------------------------
void Spectrogram3DModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = getCanvasBounds (contentBounds);
    const auto plot   = canvas.reduced (2);

    const bool chromaHidden = PinkXP::isChromaKeySkin() && ! PinkXP::isChromaRevealed (*this);
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8)
    {
        if (! (chromaHidden && PinkXP::isTransparentBackdrop()))
        {
            g.setColour (chromaHidden ? PinkXP::chromaKeyGreen() : PinkXP::content);
            g.fillRect (contentBounds);
        }
        return;
    }

    if (! (chromaHidden && PinkXP::isTransparentBackdrop()))
    {
        const bool skipFullCanvasFill = (! chromaHidden)
                                     && (! PinkXP::isTransparentBackdrop())
                                     && PinkXP::content.isOpaque();
        if (! skipFullCanvasFill)
        {
            g.setColour (chromaHidden ? PinkXP::chromaKeyGreen() : PinkXP::content);
            g.fillRect (contentBounds);
        }
        else if (canvas != contentBounds)
        {
            juce::RectangleList<int> outside (contentBounds);
            outside.subtract (canvas);
            if (! outside.isEmpty())
            {
                g.setColour (PinkXP::content);
                g.fillRectList (outside);
            }
        }
    }

    const auto curAppGen  = PinkXP::getAppearanceGeneration();
    const auto curFontGen = PinkXP::getFontGeneration();

    if (imageCacheDirty || cached3DImage.isNull()
        || cachedCanvasW != canvas.getWidth()
        || cachedCanvasH != canvas.getHeight()
        || cachedAppearanceGen_ != curAppGen
        || cachedFontGen_ != curFontGen)
    {
        if (cachedAppearanceGen_ != curAppGen)
            depthPalettesDirty = true;
        renderToImage (canvas);
        imageCacheDirty      = false;
        cachedAppearanceGen_ = curAppGen;
        cachedFontGen_       = curFontGen;
    }

    bool bakedGlassSheen = false;
    if (cached3DImage.isValid())
    {
        juce::Graphics::ScopedSaveState ss (g);
        const bool upscaling = (cached3DImage.getWidth() != canvas.getWidth())
                            || (cached3DImage.getHeight() != canvas.getHeight());
        const int64_t canvasPixels = (int64_t) canvas.getWidth() * (int64_t) canvas.getHeight();
        if (upscaling)
        {
            if (canvasPixels <= 360000 && ! isSoftwarePaintTarget())
                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            else
                g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        }

        g.setOpacity (1.0f);
        g.drawImage (cached3DImage,
                     canvas.getX(), canvas.getY(), canvas.getWidth(), canvas.getHeight(),
                     0, 0, cached3DImage.getWidth(), cached3DImage.getHeight());

        bakedGlassSheen = upscaling
                       && (canvasPixels > 800000)
                       && (! PinkXP::isChromaKeySkin())
                       && (! PinkXP::shouldHideModuleBackplate())
                       && (PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::frostedGlass);
    }

    if (bakedGlassSheen)
    {
        const float topLineA = juce::jmin (0.22f, PinkXP::getSkinTokens().surfaceSheenAlpha * 1.6f);
        if (topLineA > 0.0f)
        {
            g.setColour (juce::Colours::white.withAlpha (topLineA));
            g.fillRect (canvas.getX(), canvas.getY(), canvas.getWidth(), 1);
        }
    }
    else
    {
        PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    }
    drawAxisLabels (g, plot);
    if (cameraHudAlpha_ > 0.01f)
        drawCameraHud (g, plot);
    if (hoverActive && ! draggingCamera_)
        drawHoverRuler (g, canvas);
}

void Spectrogram3DModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto pos    = e.getPosition();
    const bool inside = canvas.contains (pos) && ! isResizeEdgePoint (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (canvas);
    }
}

void Spectrogram3DModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (hoverActive)
    {
        hoverActive = false;
        repaint (getCanvasBounds (getContentBounds()));
    }
}

float Spectrogram3DModule::frequencyAtProjection (const CameraFit& cam, juce::Point<float> pos) const noexcept
{
    const double sampleRate = hub.getSampleRate();
    const double nyquist    = (sampleRate > 0.0) ? sampleRate * 0.5 : 24000.0;
    const double fMin       = (double) activeMinFreqHz();
    const double fMax       = juce::jmin ((double) activeMaxFreqHz(), nyquist * 0.95);

    // 在三维前沿频率轴 (Z = frontZ) 上求离鼠标最近的参数点 u ∈ [0, 1]
    const float frontZ = cam.frontEdgeZ();
    float ax0, ay0, ax1, ay1, scale0, scale1;
    cam.project (-1.18f, 0.0f, frontZ, ax0, ay0, &scale0);
    cam.project ( 1.18f, 0.0f, frontZ, ax1, ay1, &scale1);
    const float dx = ax1 - ax0, dy = ay1 - ay0;
    const float len2 = dx * dx + dy * dy;
    float u = 0.5f;
    if (len2 > 4.0f)
    {
        // The projected axis is not linear under yaw. Recover stage position
        // using the same reciprocal depths that projected the label anchors.
        const float t = juce::jlimit (0.0f, 1.0f, ((pos.x - ax0) * dx + (pos.y - ay0) * dy) / len2);
        u = t * scale1 / ((1.0f - t) * scale0 + t * scale1);
    }
    return (float) y2k::fscale::fromUnit (fftScale, frequencyAxisUnit (u), fMin, fMax);
}

void Spectrogram3DModule::drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (! hoverActive || ! canvas.contains (hoverPos))
        return;

    const float freqHz = frequencyAtProjection (computeCameraFit (canvas.reduced (2)), hoverPos.toFloat());
    juce::String readout = PinkXP::formatFreqHz (freqHz);
    const juce::String note = PinkXP::noteNameForHz (freqHz);
    if (note.isNotEmpty())
        readout += "  " + note;
    PinkXP::drawHoverRuler (g, canvas, hoverPos, readout);
}

void Spectrogram3DModule::buildMagLut()
{
    const float span = juce::jmax (1.0f, ceilDb - floorDb);
    for (int i = 0; i < 4096; ++i)
    {
        const float mag = (float) i * (1.0f / 4095.0f);
        const float db  = juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, mag));
        const float t01 = juce::jlimit (0.0f, 1.0f, (db - floorDb) / span);
        magToIdx[(size_t) i] = (uint8_t) juce::jlimit (0, 255, (int) std::lround (t01 * 255.0f));
    }
}

juce::Colour Spectrogram3DModule::sampleDepthColour (uint8_t ci, float depthFrac) const noexcept
{
    const float maxFade = juce::jlimit (0.0f, 1.0f, depthFadePct * 0.01f);
    const float fadeAmt = juce::jlimit (0.0f, 1.0f, depthFrac) * maxFade;
    const juce::Colour base = basePalette_[(size_t) ci];
    return depthTransparent_
               ? base.withMultipliedAlpha (1.0f - fadeAmt)
               : base.interpolatedWith (depthFadeTarget_, fadeAmt);
}

void Spectrogram3DModule::rebuildDepthPalettes (int nRows)
{
    nRows = juce::jmax (1, juce::jmin (nRows, visibleRows));
    if (nRows == depthPalettesRows && ! depthPalettesDirty)
        return;

    if ((int) depthPalettes.size() < nRows)
        depthPalettes.resize ((size_t) nRows);

    const bool greenBackdrop       = PinkXP::isGreenScreenBackdrop();
    const bool transparentBackdrop = PinkXP::isTransparentBackdrop();
    const bool chromaKey           = PinkXP::isChromaKeySkin();
    depthTransparent_ = transparentBackdrop;
    depthFadeTarget_  = greenBackdrop ? PinkXP::chromaKeyGreen()
                      : useThemeColours() ? PinkXP::content : juce::Colour (8, 8, 24);

    for (int i = 0; i < 256; ++i)
    {
        const float t = (float) i * (1.0f / 255.0f);
        basePalette_[(size_t) i] = chromaKey ? PinkXP::chromaKeyFade (valueToColour (t), t)
                                             : valueToColour (t);
    }

    constexpr int kDepthLutSteps = 64;
    if ((int) depthPalettesRgba_.size() != kDepthLutSteps)
        depthPalettesRgba_.resize ((size_t) kDepthLutSteps);
    if ((int) depthPalettesSilkLightRgba_.size() != kDepthLutSteps)
        depthPalettesSilkLightRgba_.resize ((size_t) kDepthLutSteps);

    const float maxFade = juce::jlimit (0.0f, 1.0f, depthFadePct * 0.01f);
    for (int d = 0; d < nRows; ++d)
    {
        const float depthFade = (nRows > 1) ? (float) d / (float) (nRows - 1) : 0.0f;
        const float fadeAmt   = depthFade * maxFade;
        for (int i = 0; i < 256; ++i)
            depthPalettes[(size_t) d][(size_t) i] = transparentBackdrop
                ? basePalette_[(size_t) i].withMultipliedAlpha (1.0f - fadeAmt)
                : basePalette_[(size_t) i].interpolatedWith (depthFadeTarget_, fadeAmt);
    }

    for (int d = 0; d < kDepthLutSteps; ++d)
    {
        const float depthFade = (float) d * (1.0f / (float) (kDepthLutSteps - 1));
        const float fadeAmt   = depthFade * maxFade;
        auto& rgbaRow      = depthPalettesRgba_[(size_t) d];
        auto& silkLightRow = depthPalettesSilkLightRgba_[(size_t) d];
        for (int i = 0; i < 256; ++i)
        {
            const juce::Colour c = transparentBackdrop
                                       ? basePalette_[(size_t) i].withMultipliedAlpha (1.0f - fadeAmt)
                                       : basePalette_[(size_t) i].interpolatedWith (depthFadeTarget_, fadeAmt);
            rgbaRow[(size_t) i] = { c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), c.getFloatAlpha() };

            const juce::Colour lc = c.withMultipliedSaturation (1.22f).darker (0.14f);
            silkLightRow[(size_t) i] = { lc.getFloatRed(), lc.getFloatGreen(), lc.getFloatBlue(), lc.getFloatAlpha() };
        }
    }

    depthPalettesRows  = nRows;
    depthPalettesDirty = false;
}

void Spectrogram3DModule::renderToImage (juce::Rectangle<int> canvas)
{
    const int cw = canvas.getWidth();
    const int ch = canvas.getHeight();
    if (cw <= 0 || ch <= 0) return;

    const float areaF   = (float) cw * (float) ch;
    const float diag    = std::sqrt ((float) cw * (float) cw + (float) ch * (float) ch);
    const auto& tokens  = PinkXP::getSkinTokens();
    const bool  isGlass = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool  hasFx   = tokens.hasCanvasFx();
    const bool  offline = isSoftwarePaintTarget();
    const float diagRef = offline
                              ? 1800.0f
                              : ((areaF > 800000.0f) ? (isGlass ? 980.0f : 1120.0f)
                                                     : ((areaF > 500000.0f) ? 840.0f : 680.0f));
    // Long strips can have few pixels across their short axis. Keep those
    // pixels sharp while retaining the same area budget in either direction.
    const AspectFit aspect (canvas.reduced (2));
    const float regular = juce::jmin (1.0f, diagRef / juce::jmax (diagRef, diag));
    float scale         = regular + aspect.extension * (1.f - regular);
    const float maxRasterPixels = offline
                                      ? 1350000.0f
                                      : ((areaF > 800000.0f)
                                             ? (isGlass ? 420000.0f : (hasFx ? 480000.0f : 560000.0f))
                                             : ((areaF > 500000.0f) ? 340000.0f : 220000.0f));
    if (areaF * scale * scale > maxRasterPixels)
        scale = std::sqrt (maxRasterPixels / areaF);
    scale = juce::jlimit (0.08f, 1.0f, scale);
    cachedRenderScale = scale;
    cachedCanvasW     = cw;
    cachedCanvasH     = ch;

    const int rw = juce::jmax (8, (int) std::lround ((float) cw * scale));
    const int rh = juce::jmax (8, (int) std::lround ((float) ch * scale));

    glImageContext = nullptr;
    if (cached3DImage.isNull()
        || cachedGlImage
        || cached3DImage.getWidth()  != rw
        || cached3DImage.getHeight() != rh)
    {
        cached3DImage = juce::Image (juce::Image::ARGB, rw, rh, true, juce::SoftwareImageType());
        cachedGlImage = false;
    }

    const bool transparentBackdrop = PinkXP::isTransparentBackdrop();
    if (transparentBackdrop)
    {
        cached3DImage.clear (cached3DImage.getBounds(), juce::Colours::transparentBlack);
    }
    else
    {
        const auto curAppGen = PinkXP::getAppearanceGeneration();
        const bool isGreen   = PinkXP::isGreenScreenBackdrop();
        if (cachedWellBackplate_.isNull()
            || backplateW_ != rw
            || backplateH_ != rh
            || backplateAppGen_ != curAppGen
            || backplateGreen_ != isGreen)
        {
            cachedWellBackplate_ = juce::Image (juce::Image::ARGB, rw, rh, false, juce::SoftwareImageType());
            juce::Graphics bgG (cachedWellBackplate_);
            bgG.setColour (isGreen ? PinkXP::chromaKeyGreen() : PinkXP::content);
            bgG.fillRect (0, 0, rw, rh);
            bgG.addTransform (juce::AffineTransform::scale (
                (float) rw / (float) juce::jmax (1, cw),
                (float) rh / (float) juce::jmax (1, ch)));
            const juce::Rectangle<int> imgCanvas (0, 0, cw, ch);
            drawBackground (bgG, imgCanvas);
            backplateW_      = rw;
            backplateH_      = rh;
            backplateAppGen_ = curAppGen;
            backplateGreen_  = isGreen;
        }

        juce::Image::BitmapData srcBd (cachedWellBackplate_, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dstBd (cached3DImage, juce::Image::BitmapData::writeOnly);
        if (srcBd.lineStride == dstBd.lineStride && srcBd.lineStride > 0)
        {
            std::memcpy (dstBd.data, srcBd.data, (size_t) srcBd.lineStride * (size_t) rh);
        }
        else
        {
            const size_t rowBytes = (size_t) juce::jmin (std::abs (srcBd.lineStride), std::abs (dstBd.lineStride));
            for (int y = 0; y < rh; ++y)
                std::memcpy (dstBd.getLinePointer (y), srcBd.getLinePointer (y), rowBytes);
        }
    }

    const juce::Rectangle<int> imgCanvas (0, 0, cw, ch);
    const auto plot = imgCanvas.reduced (2);
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8)
        return;

    buildSceneVertices (softwareVerts_, imgCanvas, plot, /*includeWellBackplate=*/ false, scale);
    if (! softwareVerts_.empty())
    {
        juce::Image::BitmapData bd (cached3DImage, juce::Image::BitmapData::readWrite);
        const juce::Rectangle<int> clipPx (
            juce::roundToInt ((float) plot.getX() * scale),
            juce::roundToInt ((float) plot.getY() * scale),
            juce::roundToInt ((float) plot.getWidth() * scale),
            juce::roundToInt ((float) plot.getHeight() * scale));
        rasterizeSceneTriangles (softwareVerts_, bd, scale, clipPx);
    }

    if (areaF > 800000.0f
        && isGlass
        && ! PinkXP::isChromaKeySkin()
        && ! PinkXP::shouldHideModuleBackplate())
    {
        const float sAlpha = tokens.surfaceSheenAlpha;
        if (sAlpha > 0.0f)
        {
            juce::Graphics sg (cached3DImage);
            const float sheenH = juce::jmax (4.0f, (float) rh * 0.40f);
            juce::ColourGradient sheen (juce::Colours::white.withAlpha (sAlpha), 0.0f, 0.0f,
                                        juce::Colours::white.withAlpha (0.0f),   0.0f, sheenH, false);
            sheen.addColour (0.45, juce::Colours::white.withAlpha (sAlpha * 0.35f));
            sg.setGradientFill (sheen);
            sg.fillRect (0.0f, 0.0f, (float) rw, sheenH);
        }
    }

    // 同步恢复 panel 坐标系的 lastCamFit_ 供叠加层刻度与标尺使用
    computeCameraFit (canvas.reduced (2));
}

void Spectrogram3DModule::drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::shouldHideModuleBackplate())
    {
        if (PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (PinkXP::chromaKeyGreen());
            g.fillRect (canvas);
        }
        return;
    }
    PinkXP::Craft::drawPanelWell (g, canvas, PinkXP::content, PinkXP::WellKind::canvas);
}

void Spectrogram3DModule::drawCameraHud (juce::Graphics& g, juce::Rectangle<int> plot) const
{
    if (PinkXP::shouldHideModuleGuides() || cameraHudAlpha_ <= 0.01f || plot.getWidth() < 140)
        return;

    const juce::Colour effSceneBg = useThemeColours() ? PinkXP::content : juce::Colour (8, 8, 24);
    const auto badge = PinkXP::Craft::axisBadgeColours (effSceneBg);
    const float a = juce::jlimit (0.0f, 1.0f, cameraHudAlpha_);

    const juce::String deg = juce::String::charToString ((juce::juce_wchar) 0x00B0);
    const float rawYaw     = effectiveYawDeg();
    const float dispYaw    = (std::fabs (rawYaw) < 0.5f) ? 0.0f : rawYaw;
    const juce::String yawStr = (std::fabs (dispYaw) < 0.5f)
                                    ? juce::String ("0")
                                    : juce::String::formatted ("%+.0f", dispYaw);
    const juce::String hudText = "3D  "
                               + yawStr + deg
                               + " / "
                               + juce::String::formatted ("%.0f", effectivePitchDeg()) + deg
                               + juce::String::formatted ("  %.2fx", camZoom);
    g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::plain));
    const int tw = juce::jlimit (88, 156, g.getCurrentFont().getStringWidth (hudText) + 14);
    const juce::Rectangle<int> hudRect (plot.getRight() - tw - 3, plot.getY() + 3, tw, 14);

    PinkXP::Craft::drawBadgePill (g, hudRect, badge.fill.withMultipliedAlpha (a), badge.border.withMultipliedAlpha (a));
    g.setColour (badge.text.withMultipliedAlpha (a));
    g.drawFittedText (hudText, hudRect.reduced (4, 0), juce::Justification::centred, 1, 0.85f);
}

void Spectrogram3DModule::drawAxisLabels (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::shouldHideModuleGuides() || ! showLabels)
        return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool  isNeon = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool  isCrt  = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);

    const juce::Colour effSceneBg = useThemeColours() ? PinkXP::content : juce::Colour (8, 8, 24);
    const auto badge = PinkXP::Craft::axisBadgeColours (effSceneBg);
    const float labelPt = PinkXP::hasTrioDisplayRim (PinkXP::getCurrentSkin()) ? 11.5f
                        : isNeon ? 7.6f : (isCrt ? 8.5f : 9.0f);

    const auto cam = computeCameraFit (canvas);

    // 随三维透视前沿动态投射频率铭牌（相机左右旋转时频率刻度真实跟随舞台前缘透视移动）
    struct L { float hz; const char* label; };
    const L labels[] = {
        {    50.0f,  "50" },
        {   100.0f, "100" },
        {   250.0f, "250" },
        {   500.0f, "500" },
        {  1000.0f,  "1k" },
        {  4000.0f,  "4k" },
        { 10000.0f, "10k" },
    };

    const double sampleRate = hub.getSampleRate();
    const double nyquist    = (sampleRate > 0.0) ? sampleRate * 0.5 : 24000.0;
    const double fMin       = (double) activeMinFreqHz();
    const double fMax       = juce::jmin ((double) activeMaxFreqHz(), nyquist * 0.95);

    const float frontZ = cam.frontEdgeZ();
    const int minBw = (isCrt || isNeon) ? 30 : 25;
    const int bh    = 13;

    // 计算前沿频率轴在屏幕空间的朝外法向量（始终背离三维舞台几何中心，确保平视侧面时铭牌落于柱群外侧永不压柱）
    float ax0, ay0, ax1, ay1, cxStage, cyStage;
    cam.project (-1.18f, 0.0f, frontZ, ax0, ay0);
    cam.project ( 1.18f, 0.0f, frontZ, ax1, ay1);
    cam.project ( 0.0f,  0.12f, 0.0f,  cxStage, cyStage);
    float nx = -(ay1 - ay0);
    float ny =  (ax1 - ax0);
    const float nLen = std::hypot (nx, ny);
    if (nLen > 1.0e-3f) { nx /= nLen; ny /= nLen; }
    else                { nx = 0.0f;  ny = 1.0f; }
    const float midAx = 0.5f * (ax0 + ax1), midAy = 0.5f * (ay0 + ay1);
    if (nx * (midAx - cxStage) + ny * (midAy - cyStage) < 0.0f)
    {
        nx = -nx;
        ny = -ny;
    }

    std::vector<juce::Rectangle<int>> placedRects;
    placedRects.reserve (8);

    for (const auto& l : labels)
    {
        if ((double) l.hz < fMin || (double) l.hz > fMax) continue;

        const float u  = frequencyAxisUnit ((float) y2k::fscale::toUnit (fftScale, (double) l.hz, fMin, fMax));
        const float wx = (2.0f * u - 1.0f) * 1.18f;
        float sx, sy;
        cam.project (wx, 0.0f, frontZ, sx, sy);

        const auto img = PinkXP::cachedStaticText (
            g, l.label, labelPt, juce::Font::plain, badge.text,
            juce::Colours::transparentBlack, true);
        const int bw = juce::jlimit (minBw, 44, img.isValid() ? (img.getWidth() + 8) : minBw);
        const float offX = nx * ((float) bw * 0.50f + 4.0f);
        const float offY = ny * ((float) bh * 0.50f + 4.0f);
        const int bx = juce::jlimit (canvas.getX() + 1,
                                     juce::jmax (canvas.getX() + 1, canvas.getRight() - bw - 1),
                                     (int) std::lround (sx + offX) - bw / 2);
        const int by = juce::jlimit (canvas.getY() + 2,
                                     juce::jmax (canvas.getY() + 2, canvas.getBottom() - bh - 2),
                                     (int) std::lround (sy + offY) - bh / 2);

        const juce::Rectangle<int> tagRect (bx, by, bw, bh);
        bool overlaps = false;
        for (const auto& pr : placedRects)
        {
            if (pr.intersects (tagRect.expanded (2, 1)))
            {
                overlaps = true;
                break;
            }
        }
        if (overlaps)
            continue;
        placedRects.push_back (tagRect);

        PinkXP::Craft::drawBadgePill (g, tagRect, badge.fill, badge.border);
        if (img.isValid() && img.getWidth() <= bw - 4)
        {
            g.setOpacity (1.0f);
            img.drawAt (g, (float) (bx + (bw - img.getWidth()) / 2), (float) (by + (bh - img.getHeight()) / 2));
        }
        else
        {
            g.setColour (badge.text);
            g.setFont (PinkXP::getAxisFont (labelPt, juce::Font::plain));
            g.drawFittedText (y2k::tr (l.label), tagRect.reduced (2, 0), juce::Justification::centred, 1, 0.70f);
        }
    }
}
