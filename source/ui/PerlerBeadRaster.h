#pragma once

// ==========================================================
// PerlerBeadRaster —— 纯 C++17 拼豆圆环离线光栅化器（零 JUCE 依赖）
//
//   用途：
//     · 替代旧版逐帧逐格创建 juce::Path 双椭圆的 drawPerlerImageAsBeads()
//       （原实现在 400×400 格贴画下每帧建 ~100,000 个 Path，持 MessageManager 锁
//        长达 0.5~4.8 秒，盖在高频刷新模块上会导致整个 UI 假死）。
//     · 仅用 1 份（或分数 DPI 下最多 4×4 份）4×4 超采样 SDF 空心圆环 alpha 掩模，
//       一次性烘焙到预乘 ARGB 缓冲（0xAARRGGBB，与 JUCE SoftwareImageType PixelARGB
//       字节序一致），绘制时单次 clipped blit (<0.1ms)。
//     · 保持纯标准库实现，供单元测试与基准直接包含验证。
// ==========================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace y2k::perler
{
    struct BeadRadii
    {
        float outerR = 0.0f;
        float innerR = 0.0f;
    };

    // 与旧版 ModuleWorkspace::drawPerlerImageAsBeads 逐像素一致的内外半径公式：
    //   outerR = cs * 0.5f
    //   innerR = (cs <= 2) ? 0.0f : max(cs * 0.20f, 1.0f)
    inline BeadRadii computeBeadRadii (int cellSize, float scale = 1.0f) noexcept
    {
        const int   cs = std::max (1, cellSize);
        const float s  = (scale > 0.0f && std::isfinite (scale)) ? scale : 1.0f;
        const float outerLogical = (float) cs * 0.5f;
        const float innerLogical = (cs <= 2) ? 0.0f : std::max ((float) cs * 0.20f, 1.0f);
        return { outerLogical * s, innerLogical * s };
    }

    // 单颗珠子的 4×4 超采样抗锯齿 alpha 掩模（0..255，行主序）
    struct BeadMask
    {
        int width  = 0;
        int height = 0;
        std::vector<std::uint8_t> alpha;

        std::uint8_t at (int x, int y) const noexcept
        {
            if (x < 0 || y < 0 || x >= width || y >= height)
                return 0u;
            return alpha[(size_t) y * (size_t) width + (size_t) x];
        }
    };

    // 构建确定性 4×4 超采样抗锯齿空心圆环掩模（innerR <= 0 时为实心圆点）
    inline BeadMask buildBeadMask (int width, int height,
                                   float centerX, float centerY,
                                   float outerR, float innerR)
    {
        BeadMask m;
        if (width <= 0 || height <= 0 || outerR <= 0.0f)
            return m;

        m.width  = width;
        m.height = height;
        m.alpha.assign ((size_t) width * (size_t) height, 0u);

        const float outerR2 = outerR * outerR;
        const bool  hollow  = (innerR > 0.0f && innerR < outerR);
        const float innerR2 = hollow ? (innerR * innerR) : -1.0f;

        static constexpr float kSub[4] = { 0.125f, 0.375f, 0.625f, 0.875f };

        for (int y = 0; y < height; ++y)
        {
            std::uint8_t* row = m.alpha.data() + (size_t) y * (size_t) width;
            for (int x = 0; x < width; ++x)
            {
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy)
                {
                    const float dy  = ((float) y + kSub[sy]) - centerY;
                    const float dy2 = dy * dy;
                    for (int sx = 0; sx < 4; ++sx)
                    {
                        const float dx = ((float) x + kSub[sx]) - centerX;
                        const float d2 = dx * dx + dy2;
                        if (d2 <= outerR2 && (! hollow || d2 >= innerR2))
                            ++hits;
                    }
                }
                row[x] = (std::uint8_t) ((hits * 255 + 8) / 16);
            }
        }
        return m;
    }

    // 便捷接口：按 (cellSize, scale) 构建居中单颗珠子掩模
    inline BeadMask buildCenteredBeadMask (int cellSize, float scale = 1.0f)
    {
        const int   cs       = std::max (1, cellSize);
        const float s        = (scale > 0.0f && std::isfinite (scale)) ? scale : 1.0f;
        const float cellPhys = (float) cs * s;
        const int   dim      = std::max (1, (int) std::ceil (cellPhys));
        const auto  radii    = computeBeadRadii (cs, s);
        return buildBeadMask (dim, dim, cellPhys * 0.5f, cellPhys * 0.5f, radii.outerR, radii.innerR);
    }

    // 小端预乘 ARGB 打包（0xAARRGGBB，与 JUCE SoftwareImageType PixelARGB 完全一致，
    //   数学保证 pr, pg, pb <= effectiveA）
    inline std::uint32_t packPremulARGB (std::uint8_t straightR,
                                         std::uint8_t straightG,
                                         std::uint8_t straightB,
                                         std::uint8_t effectiveA) noexcept
    {
        if (effectiveA == 0u)
            return 0u;
        const std::uint32_t a  = effectiveA;
        const std::uint32_t pr = (std::uint32_t (straightR) * a + 127u) / 255u;
        const std::uint32_t pg = (std::uint32_t (straightG) * a + 127u) / 255u;
        const std::uint32_t pb = (std::uint32_t (straightB) * a + 127u) / 255u;
        return (a << 24) | (pr << 16) | (pg << 8) | pb;
    }

    // 预乘 SrcOver 混合（用于分数 DPI 下相邻珠子共享边界像素时保持无硬切缝与 r,g,b <= a 不变量）
    inline std::uint32_t blendPremulOver (std::uint32_t dst, std::uint32_t src) noexcept
    {
        const std::uint32_t srcA = (src >> 24) & 0xffu;
        if (srcA == 0u)                return dst;
        if (dst == 0u || srcA == 255u) return src;

        const std::uint32_t dstA = (dst >> 24) & 0xffu;
        const std::uint32_t invA = 255u - srcA;

        const std::uint32_t outA = std::min<std::uint32_t> (255u, srcA + (dstA * invA + 127u) / 255u);
        const std::uint32_t outR = std::min<std::uint32_t> (outA, ((src >> 16) & 0xffu) + (((dst >> 16) & 0xffu) * invA + 127u) / 255u);
        const std::uint32_t outG = std::min<std::uint32_t> (outA, ((src >>  8) & 0xffu) + (((dst >>  8) & 0xffu) * invA + 127u) / 255u);
        const std::uint32_t outB = std::min<std::uint32_t> (outA, ( src        & 0xffu) + (( dst        & 0xffu) * invA + 127u) / 255u);
        return (outA << 24) | (outR << 16) | (outG << 8) | outB;
    }

    // 将 cellsW × cellsH 网格一次性光栅化到预乘 ARGB 像素缓冲（0xAARRGGBB）。
    //   · cellARGB[cy * cellsW + cx] 为未预乘直通 0xAARRGGBB（alpha == 0 的格子跳过，保持透明）。
    //   · dstPixels 至少需容纳 dstHeight 行，行步距 dstLineStrideBytes >= dstWidth * 4。
    inline void rasterizeBeadGrid (const std::uint32_t* cellARGB,
                                   int cellsW, int cellsH, int cellSize, float scale,
                                   std::uint8_t* dstPixels, int dstWidth, int dstHeight, int dstLineStrideBytes,
                                   bool clearFirst = true)
    {
        if (cellARGB == nullptr || dstPixels == nullptr
            || cellsW <= 0 || cellsH <= 0 || cellSize <= 0
            || dstWidth <= 0 || dstHeight <= 0 || dstLineStrideBytes < dstWidth * 4)
            return;

        if (clearFirst)
        {
            const size_t rowBytes = (size_t) dstWidth * 4u;
            for (int y = 0; y < dstHeight; ++y)
                std::memset (dstPixels + (size_t) y * (size_t) dstLineStrideBytes, 0, rowBytes);
        }

        const float s        = (scale > 0.0f && std::isfinite (scale)) ? scale : 1.0f;
        const float cellPhys = (float) cellSize * s;
        const auto  radii    = computeBeadRadii (cellSize, s);

        // 整数物理步长快路径（覆盖所有标准 DPI 下的偶数 cellSize 如默认 cs=4 @ 1.0/1.25/1.5/1.75/2.0，
        //   以及 1.0x/2.0x 下的任意 cellSize）：各格严格不重叠，只需 1 份掩模直写！
        const int  nearestStep      = std::max (1, (int) std::lround (cellPhys));
        const bool exactIntegerStep = (std::fabs (cellPhys - (float) nearestStep) < 1.0e-4f);

        if (exactIntegerStep)
        {
            const BeadMask mask = buildBeadMask (nearestStep, nearestStep,
                                                 (float) nearestStep * 0.5f,
                                                 (float) nearestStep * 0.5f,
                                                 radii.outerR, radii.innerR);
            const int mw = mask.width;
            const int mh = mask.height;

            for (int cy = 0; cy < cellsH; ++cy)
            {
                const int py0 = cy * mh;
                if (py0 >= dstHeight) break;
                const int maxMy = std::min (mh, dstHeight - py0);
                const std::uint32_t* cellRow = cellARGB + (size_t) cy * (size_t) cellsW;

                for (int cx = 0; cx < cellsW; ++cx)
                {
                    const std::uint32_t col = cellRow[cx];
                    const std::uint8_t  ca  = (std::uint8_t) ((col >> 24) & 0xffu);
                    if (ca == 0u) continue;

                    const int px0 = cx * mw;
                    if (px0 >= dstWidth) break;
                    const int maxMx = std::min (mw, dstWidth - px0);

                    const std::uint8_t cr = (std::uint8_t) ((col >> 16) & 0xffu);
                    const std::uint8_t cg = (std::uint8_t) ((col >>  8) & 0xffu);
                    const std::uint8_t cb = (std::uint8_t) ( col        & 0xffu);

                    for (int my = 0; my < maxMy; ++my)
                    {
                        const std::uint8_t* mRow = mask.alpha.data() + (size_t) my * (size_t) mw;
                        auto* dRow = reinterpret_cast<std::uint32_t*> (
                            dstPixels + (size_t) (py0 + my) * (size_t) dstLineStrideBytes) + px0;

                        if (ca == 255u)
                        {
                            for (int mx = 0; mx < maxMx; ++mx)
                            {
                                const std::uint8_t ma = mRow[mx];
                                if (ma != 0u)
                                    dRow[mx] = packPremulARGB (cr, cg, cb, ma);
                            }
                        }
                        else
                        {
                            for (int mx = 0; mx < maxMx; ++mx)
                            {
                                const std::uint8_t ma = mRow[mx];
                                if (ma != 0u)
                                {
                                    const std::uint8_t ea = (std::uint8_t) ((std::uint32_t (ca) * std::uint32_t (ma) + 127u) / 255u);
                                    if (ea != 0u)
                                        dRow[mx] = packPremulARGB (cr, cg, cb, ea);
                                }
                            }
                        }
                    }
                }
            }
            return;
        }

        // 通用分数 DPI 路径（如奇数 cellSize @ 1.25x/1.5x）：
        //   将子像素起点相位量化为 4×4 组（0, 0.25, 0.5, 0.75），每颗珠子按精确物理坐标盖印并混合。
        constexpr int kPhases = 4;
        BeadMask phaseMasks[kPhases][kPhases];
        for (int py = 0; py < kPhases; ++py)
        {
            const float fy = (float) py * (1.0f / (float) kPhases);
            const int   mh = std::max (1, (int) std::ceil (fy + cellPhys));
            for (int px = 0; px < kPhases; ++px)
            {
                const float fx = (float) px * (1.0f / (float) kPhases);
                const int   mw = std::max (1, (int) std::ceil (fx + cellPhys));
                phaseMasks[py][px] = buildBeadMask (mw, mh,
                                                    fx + cellPhys * 0.5f,
                                                    fy + cellPhys * 0.5f,
                                                    radii.outerR, radii.innerR);
            }
        }

        for (int cy = 0; cy < cellsH; ++cy)
        {
            const float fyExact = (float) cy * cellPhys;
            int         py0     = (int) std::floor (fyExact);
            int         phaseY  = (int) std::lround ((fyExact - (float) py0) * (float) kPhases);
            if (phaseY >= kPhases) { ++py0; phaseY = 0; }
            else if (phaseY < 0)   { phaseY = 0; }
            if (py0 >= dstHeight) break;

            const std::uint32_t* cellRow = cellARGB + (size_t) cy * (size_t) cellsW;

            for (int cx = 0; cx < cellsW; ++cx)
            {
                const std::uint32_t col = cellRow[cx];
                const std::uint8_t  ca  = (std::uint8_t) ((col >> 24) & 0xffu);
                if (ca == 0u) continue;

                const float fxExact = (float) cx * cellPhys;
                int         px0     = (int) std::floor (fxExact);
                int         phaseX  = (int) std::lround ((fxExact - (float) px0) * (float) kPhases);
                if (phaseX >= kPhases) { ++px0; phaseX = 0; }
                else if (phaseX < 0)   { phaseX = 0; }
                if (px0 >= dstWidth) break;

                const auto& mask  = phaseMasks[phaseY][phaseX];
                const int   mw    = mask.width;
                const int   mh    = mask.height;
                const int   maxMx = std::min (mw, dstWidth  - px0);
                const int   maxMy = std::min (mh, dstHeight - py0);

                const std::uint8_t cr = (std::uint8_t) ((col >> 16) & 0xffu);
                const std::uint8_t cg = (std::uint8_t) ((col >>  8) & 0xffu);
                const std::uint8_t cb = (std::uint8_t) ( col        & 0xffu);

                for (int my = 0; my < maxMy; ++my)
                {
                    const std::uint8_t* mRow = mask.alpha.data() + (size_t) my * (size_t) mw;
                    auto* dRow = reinterpret_cast<std::uint32_t*> (
                        dstPixels + (size_t) (py0 + my) * (size_t) dstLineStrideBytes) + px0;

                    for (int mx = 0; mx < maxMx; ++mx)
                    {
                        const std::uint8_t ma = mRow[mx];
                        if (ma == 0u) continue;
                        const std::uint8_t ea = (ca == 255u)
                            ? ma
                            : (std::uint8_t) ((std::uint32_t (ca) * std::uint32_t (ma) + 127u) / 255u);
                        if (ea == 0u) continue;
                        const std::uint32_t srcPx = packPremulARGB (cr, cg, cb, ea);
                        dRow[mx] = (dRow[mx] == 0u) ? srcPx : blendPremulOver (dRow[mx], srcPx);
                    }
                }
            }
        }
    }
}
