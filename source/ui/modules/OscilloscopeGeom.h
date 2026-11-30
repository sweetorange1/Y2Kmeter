#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

// ==========================================================
// OscilloscopeGeom —— 纯 C++17 示波器波形几何优化原语（零 JUCE 依赖）
//
//   1) simplifyWavePointsPreservingPeaks：
//      O(N) 峰值严格保真 + 亚像素误差界（<= epsPx）斜率楔形抽稀：
//        · 严格保留首尾端点与所有可视局部极值（峰/谷与削波平台拐点），
//          慢放平移时每个波峰保持 0.00px 高度误差与刚体位置；
//        · 在相邻极值之间的单调段或平坦静音段内，以 O(1) 斜率楔形约束
//          保证任意被跳过样本距弦线的纵向/法向偏差均 <= epsPx。
//   2) buildBisectedArcNormals：
//      零三角函数（无 atan2 / cos / sin）单位法向中点二分圆弧采样，
//      精确给出急弯外侧圆角与 180° 折返发夹弯的单位圆弧法向序列。
// ==========================================================

namespace y2k::osc
{

struct Point2f
{
    float x = 0.0f;
    float y = 0.0f;
};

inline Point2f safeNormalize2f (Point2f v, Point2f fallback) noexcept
{
    const float lenSq = v.x * v.x + v.y * v.y;
    if (lenSq > 1.0e-10f)
    {
        const float inv = 1.0f / std::sqrt (lenSq);
        return { v.x * inv, v.y * inv };
    }
    const float fbSq = fallback.x * fallback.x + fallback.y * fallback.y;
    if (fbSq > 1.0e-10f)
    {
        const float inv = 1.0f / std::sqrt (fbSq);
        return { fallback.x * inv, fallback.y * inv };
    }
    return { 1.0f, 0.0f };
}

// 按相邻段切向点积与最大细分数选择圆弧分段数（1 / 2 / 4）
inline int chooseArcSteps (float tangentDot, int maxSteps = 4) noexcept
{
    if (maxSteps <= 1 || tangentDot >= 0.825f)
        return 1;
    if (maxSteps <= 2 || tangentDot >= -0.35f)
        return 2;
    return 4;
}

// 零三角函数单位圆弧法向二分采样：
//   · u0, u1 为起止单位外法向；fallbackMid 为 180° 折返时（u0 + u1 ≈ 0）的外侧中点方向（传入入段切向 t0）；
//   · steps 仅取 1 / 2 / 4（其他值向下或向上归一到最近有效档），写入 outDirs 的点数为 steps + 1（2 / 3 / 5）。
inline int buildBisectedArcNormals (Point2f u0,
                                    Point2f u1,
                                    Point2f fallbackMid,
                                    int steps,
                                    Point2f* outDirs) noexcept
{
    if (outDirs == nullptr)
        return 0;

    if (steps <= 1)
    {
        outDirs[0] = u0;
        outDirs[1] = u1;
        return 2;
    }

    const Point2f um = safeNormalize2f ({ u0.x + u1.x, u0.y + u1.y }, fallbackMid);
    if (steps <= 2)
    {
        outDirs[0] = u0;
        outDirs[1] = um;
        outDirs[2] = u1;
        return 3;
    }

    const Point2f u01 = safeNormalize2f ({ u0.x + um.x, u0.y + um.y }, fallbackMid);
    const Point2f u12 = safeNormalize2f ({ um.x + u1.x, um.y + u1.y }, fallbackMid);
    outDirs[0] = u0;
    outDirs[1] = u01;
    outDirs[2] = um;
    outDirs[3] = u12;
    outDirs[4] = u1;
    return 5;
}

// 峰值严格保真 + 亚像素误差界 O(N) 抽稀：
//   · 过滤非有限点（全有限输入零堆分配），保证 NaN/Inf 不污染输出或斜率楔形；
//   · 保留全部局部极值（峰/谷及平台拐角，跳过相对上一极值 <0.01px 的静音浮点抖动噪声）；
//   · 单调斜坡/静音段以 O(1) 斜率楔形 [mLow, mHigh] 确保所有被跳过点相对简化弦线的纵向与法向误差 <= epsPx。
inline void simplifyWavePointsPreservingPeaks (const std::vector<Point2f>& in,
                                               std::vector<Point2f>& out,
                                               float epsPx = 0.12f)
{
    bool hasNonFinite = false;
    for (const auto& p : in)
    {
        if (! std::isfinite (p.x) || ! std::isfinite (p.y))
        {
            hasNonFinite = true;
            break;
        }
    }

    std::vector<Point2f> cleanCopy;
    if (hasNonFinite || &in == &out)
    {
        cleanCopy.reserve (in.size());
        for (const auto& p : in)
            if (std::isfinite (p.x) && std::isfinite (p.y))
                cleanCopy.push_back (p);
    }

    const std::vector<Point2f>& pts = (hasNonFinite || &in == &out) ? cleanCopy : in;

    out.clear();
    const size_t n = pts.size();
    if (n <= 2 || epsPx <= 0.0f)
    {
        out.assign (pts.begin(), pts.end());
        return;
    }

    out.reserve (n);
    out.push_back (pts[0]);

    constexpr float kNoiseFloorPx = 0.01f;
    size_t anchorIdx    = 0;
    float  lastExtremeY = pts[0].y;
    float  mLow         = -std::numeric_limits<float>::infinity();
    float  mHigh        =  std::numeric_limits<float>::infinity();

    auto emitPoint = [&] (size_t idx)
    {
        if (idx > anchorIdx)
        {
            out.push_back (pts[idx]);
            anchorIdx = idx;
            mLow      = -std::numeric_limits<float>::infinity();
            mHigh     =  std::numeric_limits<float>::infinity();
        }
    };

    auto seedWedgeFrom = [&] (size_t idx)
    {
        const float newDx = pts[idx].x - pts[anchorIdx].x;
        const float newDy = pts[idx].y - pts[anchorIdx].y;
        if (newDx > 1.0e-6f)
        {
            const float invDx = 1.0f / newDx;
            mLow  = (newDy - epsPx) * invDx;
            mHigh = (newDy + epsPx) * invDx;
        }
        else if (std::abs (newDy) > epsPx)
        {
            emitPoint (idx);
        }
    };

    for (size_t i = 1; i + 1 < n; ++i)
    {
        const Point2f& prev = pts[i - 1];
        const Point2f& cur  = pts[i];
        const Point2f& next = pts[i + 1];

        const float dyPrev = cur.y  - prev.y;
        const float dyNext = next.y - cur.y;

        // 1) 严格保留局部 Y 极值（波峰/波谷）以及平台起止拐点
        //    使用 lastExtremeY（仅在极值落盘时更新）而非 in[anchorIdx].y，
        //    避免斜率楔形在平滑正弦峰前 1~4 点插入中间锚点后误把真实波峰当噪声跳过。
        const bool strictPeak    = (dyPrev > 0.0f && dyNext < 0.0f) || (dyPrev < 0.0f && dyNext > 0.0f);
        const bool plateauCorner = ((dyPrev == 0.0f) != (dyNext == 0.0f));
        const bool significant   = (std::abs (cur.y - lastExtremeY) > kNoiseFloorPx)
                                || (std::abs (dyPrev) > kNoiseFloorPx)
                                || (std::abs (dyNext) > kNoiseFloorPx);

        if ((strictPeak || plateauCorner) && significant)
        {
            // 若前一点到当前点已违背斜率楔形，先落盘 i - 1，保证单调段内被跳过的点同样满足 <= epsPx
            const float dxCur = cur.x - pts[anchorIdx].x;
            if (i > anchorIdx + 1)
            {
                if (dxCur <= 1.0e-6f)
                {
                    emitPoint (i - 1);
                }
                else
                {
                    const float mCur = (cur.y - pts[anchorIdx].y) / dxCur;
                    if (mCur < mLow || mCur > mHigh)
                        emitPoint (i - 1);
                }
            }
            emitPoint (i);
            lastExtremeY = cur.y;
            continue;
        }

        // 2) 非极值点：用 O(1) 斜率楔形检验以 anchorIdx -> cur 为弦是否覆盖全部中间点（误差 <= epsPx）
        const float dx = cur.x - pts[anchorIdx].x;
        if (dx <= 1.0e-6f)
        {
            if (std::abs (cur.y - pts[anchorIdx].y) > epsPx)
                emitPoint (i);
            continue;
        }

        const float dy = cur.y - pts[anchorIdx].y;
        const float m  = dy / dx;
        if (m < mLow || m > mHigh)
        {
            emitPoint (i - 1);
            seedWedgeFrom (i);
            continue;
        }

        const float invDx = 1.0f / dx;
        const float lo    = (dy - epsPx) * invDx;
        const float hi    = (dy + epsPx) * invDx;
        if (lo > mLow)  mLow  = lo;
        if (hi < mHigh) mHigh = hi;
        if (mLow > mHigh)
        {
            emitPoint (i - 1);
            seedWedgeFrom (i);
        }
    }

    // 末端收口：检查最后一点相对当前锚点是否越出楔形，若越出先补发 n - 2
    const size_t lastIdx = n - 1;
    if (lastIdx > anchorIdx + 1)
    {
        const float dxLast = pts[lastIdx].x - pts[anchorIdx].x;
        if (dxLast <= 1.0e-6f)
        {
            emitPoint (lastIdx - 1);
        }
        else
        {
            const float mLast = (pts[lastIdx].y - pts[anchorIdx].y) / dxLast;
            if (mLast < mLow || mLast > mHigh)
                emitPoint (lastIdx - 1);
        }
    }

    if (out.back().x != pts[lastIdx].x || out.back().y != pts[lastIdx].y)
        out.push_back (pts[lastIdx]);
}

} // namespace y2k::osc
