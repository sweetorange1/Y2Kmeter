#pragma once

// ==========================================================
// ResponsiveLayoutSolver.h
//   跨平台（Win / Mac）窗口边界拖拽时的模块智能自适应布局引擎。
//
//   核心设计原则：
//     1) 无损参考快照（Reference-Anchored）：
//        连续拖动窗口边界期间始终从「用户定稿时的参考画布 + 参考模块矩形」
//        一步求解目标矩形，彻底消除增量缩放的累积取整漂移；把窗口缩到极小
//        再拉回原尺寸，所有模块 100% 精准归位。
//     2) 双向等比伸缩（Bidirectional）：
//        窗口拉大 → 所有模块与空隙按比例同步放大铺满；
//        窗口拉小 → 所有模块平滑等比缩小，绝不乱跳行、绝不乱飞、绝不翻转次序。
//     3) 2D 拓扑共缝焊接 + 最小尺寸智能让位（Seam-Graph DAG Solver）：
//        · 沿 X 与 Y 轴各自把共线且在垂直轴相接/重叠的模块边焊接为同一条「共缝变量」，
//          支持任意复杂非对称拼贴（T 字缝、L 型、多行异列、9:16 居中留空、画中画叠加），
//          缩放后相邻模块零 1px 裂隙、零重叠；
//        · 不相交行/列中的独立缝隙互不误锁；
//        · 缩小到某个窄模块触及最小尺寸时，同排/同列仍有余量的宽邻居自动平滑让出空间；
//        · 窗口极窄以致最小尺寸总和超过可用空间时，按统一松弛因子平滑压缩，绝不越界或换行乱飞。
//     4) 无框固定尺寸模块（Winamp / VirtuPet）：
//        保持原始像素宽高不变，仅按画布比例同步平移中心位置并夹紧在画布内。
// ==========================================================

#include <JuceHeader.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace y2k::layout
{

struct ResponsiveItem
{
    juce::Rectangle<int> refBounds;
    int                  minWidth  = 56;
    int                  minHeight = 48;
    bool                 fixedSize = false; // true = 保持像素宽高（如 Winamp / VirtuPet），仅等比迁移中心
};

namespace detail
{

struct AxisInput
{
    int r0    = 0; // 参考轴起点（已夹紧到 [refStart, refEnd]）
    int r1    = 1; // 参考轴终点（保证 r1 > r0）
    int perp0 = 0; // 垂直轴参考起点
    int perp1 = 1; // 垂直轴参考终点
    int minLen = 1;
};

struct AxisSpan
{
    int start = 0;
    int end   = 1;
};

struct DisjointSet
{
    std::vector<int> parent;

    explicit DisjointSet (int n) : parent ((size_t) n)
    {
        std::iota (parent.begin(), parent.end(), 0);
    }

    int find (int x) noexcept
    {
        while (parent[(size_t) x] != x)
        {
            parent[(size_t) x] = parent[(size_t) parent[(size_t) x]];
            x = parent[(size_t) x];
        }
        return x;
    }

    void unite (int a, int b) noexcept
    {
        a = find (a);
        b = find (b);
        if (a != b)
            parent[(size_t) b] = a;
    }
};

inline std::vector<AxisSpan> solveAxis (int refStart,
                                        int refEnd,
                                        int dstStart,
                                        int dstEnd,
                                        const std::vector<AxisInput>& items)
{
    const int M = (int) items.size();
    std::vector<AxisSpan> result ((size_t) M);
    if (M == 0)
        return result;

    const int refSpan = juce::jmax (1, refEnd - refStart);
    const int dstSpan = juce::jmax (1, dstEnd - dstStart);

    // 1) 规范化参考区间与有效最小长度（绝不因缩小窗口把原本更小的模块强行撑大）
    std::vector<int> r0 ((size_t) M), r1 ((size_t) M), effMin ((size_t) M);
    for (int i = 0; i < M; ++i)
    {
        int a = juce::jlimit (refStart, refEnd - 1, items[(size_t) i].r0);
        int b = juce::jlimit (a + 1,    refEnd,     items[(size_t) i].r1);
        r0[(size_t) i]     = a;
        r1[(size_t) i]     = b;
        effMin[(size_t) i] = juce::jlimit (1, b - a, items[(size_t) i].minLen);
    }

    // 精确归位快速路径：画布回到参考尺寸时 100% 比特级原样还原
    if (refStart == dstStart && refEnd == dstEnd)
    {
        for (int i = 0; i < M; ++i)
            result[(size_t) i] = { r0[(size_t) i], r1[(size_t) i] };
        return result;
    }

    // 2) 并查集焊接共缝：
    //    节点 0 = refStart（左/上边界），节点 1 = refEnd（右/下边界），
    //    节点 2 + 2*i = 模块 i 起点边，节点 2 + 2*i + 1 = 模块 i 终点边。
    const int totalNodes = 2 + 2 * M;
    DisjointSet dsu (totalNodes);

    auto nodeCoord = [&] (int node) noexcept -> int
    {
        if (node == 0) return refStart;
        if (node == 1) return refEnd;
        const int idx = (node - 2) / 2;
        return ((node - 2) % 2 == 0) ? r0[(size_t) idx] : r1[(size_t) idx];
    };

    for (int i = 0; i < M; ++i)
    {
        if (r0[(size_t) i] <= refStart)
            dsu.unite (0, 2 + 2 * i);
        if (r1[(size_t) i] >= refEnd)
            dsu.unite (1, 2 + 2 * i + 1);
    }

    // 仅把「精确共线（coord 相等）且在垂直轴相接或重叠（容差 1px）」的边焊为同一条共缝变量
    for (int i = 0; i < M; ++i)
    {
        for (int j = i + 1; j < M; ++j)
        {
            const int overlapPerp = juce::jmin (items[(size_t) i].perp1, items[(size_t) j].perp1)
                                  - juce::jmax (items[(size_t) i].perp0, items[(size_t) j].perp0);
            if (overlapPerp < -1)
                continue;

            const int ni[2] = { 2 + 2 * i, 2 + 2 * i + 1 };
            const int nj[2] = { 2 + 2 * j, 2 + 2 * j + 1 };
            for (int a = 0; a < 2; ++a)
                for (int b = 0; b < 2; ++b)
                    if (nodeCoord (ni[a]) == nodeCoord (nj[b]))
                        dsu.unite (ni[a], nj[b]);
        }
    }

    // 3) 压缩为拓扑有序顶点（按参考坐标 U 严格升序排列：0=边界起点，V-1=边界终点）
    const int rootStart = dsu.find (0);
    const int rootEnd   = dsu.find (1);

    struct VertexInfo
    {
        int root  = 0;
        int coord = 0;
    };
    std::vector<VertexInfo> verts;
    verts.reserve ((size_t) totalNodes);
    verts.push_back ({ rootStart, refStart });

    std::vector<int> seenRoots;
    seenRoots.reserve ((size_t) totalNodes);
    seenRoots.push_back (rootStart);
    if (rootEnd != rootStart)
        seenRoots.push_back (rootEnd);

    for (int node = 2; node < totalNodes; ++node)
    {
        const int rt = dsu.find (node);
        if (std::find (seenRoots.begin(), seenRoots.end(), rt) != seenRoots.end())
            continue;
        seenRoots.push_back (rt);
        const int c = juce::jlimit (refStart + 1, refEnd - 1, nodeCoord (node));
        verts.push_back ({ rt, c });
    }

    // 排序内部顶点（保持 verts[0] 为起点边界）
    std::sort (verts.begin() + 1, verts.end(), [] (const VertexInfo& a, const VertexInfo& b)
    {
        if (a.coord != b.coord)
            return a.coord < b.coord;
        return a.root < b.root;
    });
    verts.push_back ({ rootEnd, refEnd });

    const int V = (int) verts.size();
    std::vector<int> rootToVert ((size_t) totalNodes, -1);
    for (int v = 0; v < V; ++v)
        rootToVert[(size_t) verts[(size_t) v].root] = v;

    std::vector<int> uIdx ((size_t) M), vIdx ((size_t) M);
    for (int i = 0; i < M; ++i)
    {
        uIdx[(size_t) i] = rootToVert[(size_t) dsu.find (2 + 2 * i)];
        vIdx[(size_t) i] = rootToVert[(size_t) dsu.find (2 + 2 * i + 1)];
    }

    // 4) 构建有向无环约束图（所有边严格满足 u < v，零环路保证）
    struct DagEdge
    {
        int    u         = 0;
        int    v         = 0;
        double minDist   = 0.0;
        bool   isItemMin = false;
    };

    std::vector<DagEdge> edges;
    edges.reserve ((size_t) (2 * V + M * 2));

    for (int v = 1; v < V - 1; ++v)
    {
        edges.push_back ({ 0, v, 0.0, false });
        edges.push_back ({ v, V - 1, 0.0, false });
    }

    for (int i = 0; i < M; ++i)
    {
        const int u = uIdx[(size_t) i];
        const int v = vIdx[(size_t) i];
        if (u < v)
            edges.push_back ({ u, v, (double) effMin[(size_t) i], true });
    }

    // 同带非重叠保护：垂直轴严格重叠且参考布局中 i 严格在 j 左侧时，缩放后禁止重叠
    for (int i = 0; i < M; ++i)
    {
        for (int j = 0; j < M; ++j)
        {
            if (i == j)
                continue;
            const int strictPerpOverlap = juce::jmin (items[(size_t) i].perp1, items[(size_t) j].perp1)
                                        - juce::jmax (items[(size_t) i].perp0, items[(size_t) j].perp0);
            if (strictPerpOverlap <= 0)
                continue;
            if (r1[(size_t) i] < r0[(size_t) j])
            {
                const int u = vIdx[(size_t) i];
                const int v = uIdx[(size_t) j];
                if (u < v)
                    edges.push_back ({ u, v, 0.0, false });
            }
        }
    }

    // 按 (u, v) 排序，确保按索引遍历即为精确拓扑序，并合并重边取最大下界
    std::sort (edges.begin(), edges.end(), [] (const DagEdge& a, const DagEdge& b)
    {
        if (a.u != b.u) return a.u < b.u;
        if (a.v != b.v) return a.v < b.v;
        return a.minDist > b.minDist;
    });
    {
        std::vector<DagEdge> dedup;
        dedup.reserve (edges.size());
        for (const auto& e : edges)
        {
            if (! dedup.empty() && dedup.back().u == e.u && dedup.back().v == e.v)
            {
                dedup.back().minDist   = std::max (dedup.back().minDist, e.minDist);
                dedup.back().isItemMin = dedup.back().isItemMin || e.isItemMin;
            }
            else
            {
                dedup.push_back (e);
            }
        }
        edges.swap (dedup);
    }

    // 5) 前向最长路可行性检验；若窗口极端缩小到小于链路最小宽度之和，平滑按统一比例松弛最小尺寸
    std::vector<double> L ((size_t) V, 0.0);
    auto computeForwardL = [&]()
    {
        L.assign ((size_t) V, 0.0);
        for (const auto& e : edges)
            L[(size_t) e.v] = std::max (L[(size_t) e.v], L[(size_t) e.u] + e.minDist);
    };

    computeForwardL();
    const double reqSpan = L[(size_t) (V - 1)];
    if (reqSpan > (double) dstSpan && reqSpan > 1.0e-6)
    {
        const double relax = (double) dstSpan / reqSpan;
        for (auto& e : edges)
            if (e.isItemMin)
                e.minDist *= relax;
        computeForwardL();
    }

    // 后向最长路计算每个顶点的合法上界 H[v]
    std::vector<double> H ((size_t) V, (double) dstSpan);
    H[0] = 0.0;
    H[(size_t) (V - 1)] = (double) dstSpan;
    for (int ei = (int) edges.size() - 1; ei >= 0; --ei)
    {
        const auto& e = edges[(size_t) ei];
        H[(size_t) e.u] = std::min (H[(size_t) e.u], H[(size_t) e.v] - e.minDist);
    }
    for (int v = 0; v < V; ++v)
    {
        L[(size_t) v] = juce::jlimit (0.0, (double) dstSpan, L[(size_t) v]);
        H[(size_t) v] = juce::jlimit (L[(size_t) v], (double) dstSpan, H[(size_t) v]);
    }

    // 6) 理想等比坐标 + 对称余量加权投影（放大或未触及 minW 时 0 次迭代直接命中精确等比坐标！）
    const double scale = (double) dstSpan / (double) refSpan;
    std::vector<double> p ((size_t) V, 0.0);
    p[0] = 0.0;
    p[(size_t) (V - 1)] = (double) dstSpan;
    for (int v = 1; v < V - 1; ++v)
    {
        const double ideal = (double) (verts[(size_t) v].coord - refStart) * scale;
        p[(size_t) v] = juce::jlimit (L[(size_t) v], H[(size_t) v], ideal);
    }

    for (int iter = 0; iter < 32; ++iter)
    {
        double maxViol = 0.0;
        for (const auto& e : edges)
        {
            const double viol = e.minDist - (p[(size_t) e.v] - p[(size_t) e.u]);
            if (viol <= 1.0e-5)
                continue;

            maxViol = std::max (maxViol, viol);
            const double slackU = (e.u == 0)     ? 0.0 : std::max (0.0, p[(size_t) e.u] - L[(size_t) e.u]);
            const double slackV = (e.v == V - 1) ? 0.0 : std::max (0.0, H[(size_t) e.v] - p[(size_t) e.v]);
            const double sumSlack = slackU + slackV;
            if (sumSlack > 1.0e-6)
            {
                const double moveU = viol * (slackU / sumSlack);
                const double moveV = viol - moveU;
                p[(size_t) e.u] = juce::jlimit (L[(size_t) e.u], H[(size_t) e.u], p[(size_t) e.u] - moveU);
                p[(size_t) e.v] = juce::jlimit (L[(size_t) e.v], H[(size_t) e.v], p[(size_t) e.v] + moveV);
            }
        }
        if (maxViol < 0.05)
            break;
    }

    // 7) 整数化 + 整数约束前/后向单遍收口，保证零越界、零重叠、零 1px 裂隙
    std::vector<int> intD (edges.size(), 0);
    for (size_t ei = 0; ei < edges.size(); ++ei)
        intD[ei] = juce::jmax (0, (int) std::floor (edges[ei].minDist + 1.0e-4));

    std::vector<int> Li ((size_t) V, 0);
    for (size_t ei = 0; ei < edges.size(); ++ei)
        Li[(size_t) edges[ei].v] = juce::jmax (Li[(size_t) edges[ei].v], Li[(size_t) edges[ei].u] + intD[ei]);

    // 极小画布防极端取整溢出
    if (Li[(size_t) (V - 1)] > dstSpan)
    {
        for (size_t ei = 0; ei < edges.size(); ++ei)
            if (intD[ei] > 0)
                intD[ei] = juce::jmax (0, (int) std::floor ((double) intD[ei] * (double) dstSpan / (double) Li[(size_t) (V - 1)]));
        Li.assign ((size_t) V, 0);
        for (size_t ei = 0; ei < edges.size(); ++ei)
            Li[(size_t) edges[ei].v] = juce::jmax (Li[(size_t) edges[ei].v], Li[(size_t) edges[ei].u] + intD[ei]);
    }

    std::vector<int> Hi ((size_t) V, dstSpan);
    Hi[0] = 0;
    Hi[(size_t) (V - 1)] = dstSpan;
    for (int ei = (int) edges.size() - 1; ei >= 0; --ei)
        Hi[(size_t) edges[(size_t) ei].u] = juce::jmin (Hi[(size_t) edges[(size_t) ei].u],
                                                        Hi[(size_t) edges[(size_t) ei].v] - intD[(size_t) ei]);

    std::vector<int> P ((size_t) V, 0);
    P[0] = 0;
    P[(size_t) (V - 1)] = dstSpan;
    for (int v = 1; v < V - 1; ++v)
    {
        const int lo = juce::jlimit (0, dstSpan, Li[(size_t) v]);
        const int hi = juce::jlimit (lo, dstSpan, Hi[(size_t) v]);
        P[(size_t) v] = juce::jlimit (lo, hi, (int) std::llround (p[(size_t) v]));
    }

    for (size_t ei = 0; ei < edges.size(); ++ei)
    {
        const auto& e = edges[ei];
        if (P[(size_t) e.v] < P[(size_t) e.u] + intD[ei])
            P[(size_t) e.v] = juce::jmin (dstSpan, P[(size_t) e.u] + intD[ei]);
    }
    for (int ei = (int) edges.size() - 1; ei >= 0; --ei)
    {
        const auto& e = edges[(size_t) ei];
        if (P[(size_t) e.u] > P[(size_t) e.v] - intD[(size_t) ei])
            P[(size_t) e.u] = juce::jmax (0, P[(size_t) e.v] - intD[(size_t) ei]);
    }

    for (int i = 0; i < M; ++i)
    {
        const int s = dstStart + P[(size_t) uIdx[(size_t) i]];
        int       t = dstStart + P[(size_t) vIdx[(size_t) i]];
        if (t <= s)
            t = juce::jmin (dstEnd, s + 1);
        result[(size_t) i] = { s, t };
    }
    return result;
}

} // namespace detail

inline std::vector<juce::Rectangle<int>> solveResponsiveLayout (
    juce::Rectangle<int> refCanvas,
    juce::Rectangle<int> targetCanvas,
    const std::vector<ResponsiveItem>& items)
{
    std::vector<juce::Rectangle<int>> out (items.size());
    if (items.empty())
        return out;

    if (refCanvas.getWidth() <= 0 || refCanvas.getHeight() <= 0
        || targetCanvas.getWidth() <= 0 || targetCanvas.getHeight() <= 0)
    {
        for (size_t i = 0; i < items.size(); ++i)
            out[i] = items[i].refBounds;
        return out;
    }

    std::vector<size_t>           flexIndices;
    std::vector<detail::AxisInput> xInputs;
    std::vector<detail::AxisInput> yInputs;
    flexIndices.reserve (items.size());
    xInputs.reserve (items.size());
    yInputs.reserve (items.size());

    const double scaleX = (double) targetCanvas.getWidth()  / (double) refCanvas.getWidth();
    const double scaleY = (double) targetCanvas.getHeight() / (double) refCanvas.getHeight();

    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& it = items[i];
        if (it.fixedSize)
        {
            const int w = juce::jmin (targetCanvas.getWidth(),  juce::jmax (1, it.refBounds.getWidth()));
            const int h = juce::jmin (targetCanvas.getHeight(), juce::jmax (1, it.refBounds.getHeight()));
            const double relCx = ((double) it.refBounds.getX() + (double) it.refBounds.getWidth()  * 0.5 - (double) refCanvas.getX()) * scaleX;
            const double relCy = ((double) it.refBounds.getY() + (double) it.refBounds.getHeight() * 0.5 - (double) refCanvas.getY()) * scaleY;
            // Odd-sized decks have half-pixel centres. Round the origin only
            // once so restoring at the same size cannot drift on each launch.
            const int dstX  = targetCanvas.getX() + (int) std::llround (relCx - w * 0.5);
            const int dstY  = targetCanvas.getY() + (int) std::llround (relCy - h * 0.5);
            const int maxX  = juce::jmax (targetCanvas.getX(), targetCanvas.getRight()  - w);
            const int maxY  = juce::jmax (targetCanvas.getY(), targetCanvas.getBottom() - h);
            const int x     = juce::jlimit (targetCanvas.getX(), maxX, dstX);
            const int y     = juce::jlimit (targetCanvas.getY(), maxY, dstY);
            out[i] = { x, y, w, h };
        }
        else
        {
            flexIndices.push_back (i);
            xInputs.push_back ({ it.refBounds.getX(), it.refBounds.getRight(),
                                 it.refBounds.getY(), it.refBounds.getBottom(),
                                 juce::jmax (1, it.minWidth) });
            yInputs.push_back ({ it.refBounds.getY(), it.refBounds.getBottom(),
                                 it.refBounds.getX(), it.refBounds.getRight(),
                                 juce::jmax (1, it.minHeight) });
        }
    }

    if (! flexIndices.empty())
    {
        const auto xSolved = detail::solveAxis (refCanvas.getX(),    refCanvas.getRight(),
                                                targetCanvas.getX(), targetCanvas.getRight(),
                                                xInputs);
        const auto ySolved = detail::solveAxis (refCanvas.getY(),    refCanvas.getBottom(),
                                                targetCanvas.getY(), targetCanvas.getBottom(),
                                                yInputs);

        for (size_t k = 0; k < flexIndices.size(); ++k)
        {
            const size_t idx = flexIndices[k];
            const int x0 = xSolved[k].start;
            const int x1 = xSolved[k].end;
            const int y0 = ySolved[k].start;
            const int y1 = ySolved[k].end;
            out[idx] = { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
        }
    }

    return out;
}

} // namespace y2k::layout
