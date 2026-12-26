#pragma once

#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace y2k::appearance
{
enum class Arrangement { original, grid, left, top, right };
enum class Block { none, empty, locked, unavailable, fixed, tooSmall };
using Layout = std::vector<juce::Rectangle<int>>;

struct ModuleBox
{
    juce::Rectangle<int> bounds;
    juce::Point<int> minimum;
};

namespace detail
{
using Indices = std::vector<int>;
using Bands = std::vector<Indices>;

// The workspace's array follows creation order. Group visually aligned panels
// into rows first, including the staggered lower row under a taller main meter.
inline Indices readingOrder (const std::vector<ModuleBox>& boxes)
{
    Indices order (boxes.size());
    std::iota (order.begin(), order.end(), 0);
    std::stable_sort (order.begin(), order.end(), [&] (int a, int b)
    {
        return boxes[a].bounds.getY() < boxes[b].bounds.getY();
    });
    for (auto begin = order.begin(); begin != order.end();)
    {
        auto end = begin + 1;
        int top = boxes[*begin].bounds.getY(), bottom = boxes[*begin].bounds.getBottom();
        for (; end != order.end(); ++end)
        {
            const auto r = boxes[*end].bounds;
            const int overlap = std::min (bottom, r.getBottom()) - r.getY();
            if (overlap <= 0 || overlap * 2 < std::min (bottom - top, r.getHeight())) break;
            top = r.getY();
            bottom = std::min (bottom, r.getBottom());
        }
        std::stable_sort (begin, end, [&] (int a, int b)
        {
            return boxes[a].bounds.getX() < boxes[b].bounds.getX();
        });
        begin = end;
    }
    return order;
}

// Partition a line in whole grid units. Clamp undersized slots to their
// individual minima and share the remaining space by weight. Rounding
// cumulative edges (rather than dimensions) consumes every available unit.
inline Indices partition (int span, const Indices& minimum, int gap, int main = -1, int percent = 0)
{
    const int count = (int) minimum.size();
    int remaining = span - gap * (count - 1);
    if (count <= 0 || remaining < std::accumulate (minimum.begin(), minimum.end(), 0)) return {};
    Indices weights (count, 1), sizes (count, 0);
    if (count > 1 && main >= 0)
    {
        std::fill (weights.begin(), weights.end(), 100 - percent);
        weights[main] = percent * (count - 1);
    }
    int sum = std::accumulate (weights.begin(), weights.end(), 0);
    bool pinned;
    do
    {
        pinned = false;
        for (int i = 0; i < count; ++i)
        {
            if (sizes[i] || (long long) remaining * weights[i] >= (long long) minimum[i] * sum) continue;
            sizes[i] = minimum[i];
            remaining -= sizes[i];
            sum -= weights[i];
            pinned = true;
        }
    } while (pinned);
    int prior = 0, cumulative = 0;
    for (int i = 0; i < count; ++i)
    {
        if (sizes[i]) continue;
        cumulative += weights[i];
        const int edge = (int) (((long long) remaining * cumulative + sum / 2) / sum);
        sizes[i] = edge - prior;
        prior = edge;
    }
    return sizes;
}

inline Indices nearFirst (int ideal, int lo, int hi)
{
    Indices values;
    if (lo > hi) return values;
    ideal = std::clamp (ideal, lo, hi);
    values.push_back (ideal);
    for (int d = 1; ideal - d >= lo || ideal + d <= hi; ++d)
    {
        if (ideal - d >= lo) values.push_back (ideal - d);
        if (ideal + d <= hi) values.push_back (ideal + d);
    }
    return values;
}

// Grid and top use horizontal bands. Left/right use vertical bands, populated
// row by row so the order seen by the user is preserved for uneven counts.
inline Bands distribute (const Indices& order, int count, Arrangement kind, int head = 0)
{
    const bool side = kind == Arrangement::left || kind == Arrangement::right;
    Bands bands;
    auto next = order.begin();
    if (head > 0)
    {
        bands.emplace_back (next, next + head);
        next += head;
    }
    const int left = (int) (order.end() - next);
    Indices lengths (count, left / count);
    for (int i = 0; i < left % count; ++i)
        ++lengths[i + (kind == Arrangement::left ? 1 : 0)];
    if (side)
    {
        bands.resize (count);
        for (int row = 0; next != order.end(); ++row)
            for (int col = 0; col < count; ++col)
                if (row < lengths[col]) bands[col].push_back (*next++);
    }
    else
        for (int size : lengths)
        {
            bands.emplace_back (next, next + size);
            next += size;
        }
    return bands;
}

inline Layout fit (juce::Rectangle<int> area, int gap, const std::vector<ModuleBox>& boxes,
                   const Bands& bands, Arrangement kind)
{
    constexpr int grid = ModuleWorkspace::getGridSize();
    const bool side = kind == Arrangement::left || kind == Arrangement::right;
    const int count = (int) bands.size();
    const int primary = kind == Arrangement::grid ? -1 : kind == Arrangement::right ? count - 1 : 0;
    const int ratio = side ? (count == 2 ? 60 : 45) : 56;
    const auto units = [grid] (int pixels) { return 1 + (std::max (pixels, 1) - 1) / grid; };
    Indices limits (count, 1);
    for (int band = 0; band < count; ++band)
        for (int item : bands[band])
        {
            const auto m = boxes[item].minimum;
            limits[band] = std::max (limits[band], units (side ? m.x : m.y));
        }
    auto spans = partition (side ? area.getWidth() : area.getHeight(), limits, gap, primary, ratio);
    if (spans.empty()) return {};

    Layout result (boxes.size());
    int outer = side ? area.getX() : area.getY();
    for (int band = 0; band < count; ++band)
    {
        const auto& indices = bands[band];
        Indices innerLimits;
        for (int item : indices)
        {
            const auto m = boxes[item].minimum;
            innerLimits.push_back (units (side ? m.y : m.x));
        }
        const int lead = side ? (kind == Arrangement::left ? 66 : 64) : 55;
        const auto sizes = partition (side ? area.getHeight() : area.getWidth(), innerLimits, gap,
                                      band == primary ? 0 : -1, lead);
        if (sizes.empty()) return {};
        int inner = side ? area.getY() : area.getX();
        for (size_t i = 0; i < indices.size(); ++i)
        {
            const int x = side ? outer : inner, y = side ? inner : outer;
            const int w = side ? spans[band] : sizes[i], h = side ? sizes[i] : spans[band];
            result[indices[i]] = { x * grid, y * grid, w * grid, h * grid };
            inner += sizes[i] + gap;
        }
        outer += spans[band] + gap;
    }
    return result;
}
} // namespace detail

// Pure geometry, in workspace index order. No desktop access or panel creation.
inline Layout plan (juce::Rectangle<int> canvas, const std::vector<ModuleBox>& boxes, Arrangement kind)
{
    const int n = (int) boxes.size();
    if (kind == Arrangement::original)
    {
        Layout result;
        for (auto& box : boxes) result.push_back (box.bounds);
        return result;
    }
    if (n == 0 || canvas.isEmpty() || (n == 1 && kind != Arrangement::grid)) return {};
    constexpr int grid = ModuleWorkspace::getGridSize();
    const int x = (canvas.getX() + grid - 1) / grid;
    const int y = (canvas.getY() + grid - 1) / grid;
    const juce::Rectangle<int> area (x, y, canvas.getRight() / grid - x, canvas.getBottom() / grid - y);
    if (area.isEmpty()) return {};
    long long space = (long long) area.getWidth() * area.getHeight();
    for (const auto& box : boxes)
    {
        const int w = 1 + (std::max (box.minimum.x, 1) - 1) / grid;
        const int h = 1 + (std::max (box.minimum.y, 1) - 1) / grid;
        space -= (long long) w * h;
        if (space < 0 || w > area.getWidth() || h > area.getHeight()) return {};
    }
    const auto order = detail::readingOrder (boxes);
    const double aspect = (double) area.getWidth() / area.getHeight();
    const auto preferred = [] (double v) { return juce::roundToInt (std::sqrt (v)); };

    // Try the closest aspect first. Preserve one grid gutter and an outside
    // margin where possible, then drop the margin, finally just the gutters.
    for (int pass = n == 1 ? 2 : 0; pass < 3; ++pass)
    {
        const auto inner = area.reduced (pass == 0 ? 1 : 0);
        if (inner.isEmpty()) continue;
        const int gap = pass < 2 ? 1 : 0;
        const auto attempt = [&] (int bands, int head = 0)
        {
            return detail::fit (inner, gap, boxes, detail::distribute (order, bands, kind, head), kind);
        };
        if (kind == Arrangement::top)
        {
            for (int head : detail::nearFirst (preferred (n * aspect / 2.6), 1, n - 1))
                for (int rows : detail::nearFirst (preferred ((n - head) * .57 / aspect), 1, n - head))
                    if (auto result = attempt (rows, head); ! result.empty()) return result;
        }
        else
        {
            const bool columns = kind == Arrangement::left || kind == Arrangement::right;
            const int ideal = preferred (columns ? n * aspect / 1.32 : n * 1.32 / aspect);
            for (int bands : detail::nearFirst (ideal, columns ? 2 : 1, n))
                if (auto result = attempt (bands); ! result.empty()) return result;
        }
    }
    return {};
}

// In a live preview the original coordinates determine reading order for
// every successive choice. Minimum dimensions and safety checks stay live.
inline Layout plan (ModuleWorkspace& ws, Arrangement kind, Block* reasonOut = nullptr,
                    const Layout* baseline = nullptr)
{
    auto blocked = [reasonOut] (Block why) -> Layout
    {
        if (reasonOut) *reasonOut = why;
        return {};
    };
    if (reasonOut) *reasonOut = Block::none;
    if (ws.getNumModules() == 0) return blocked (Block::empty);
    if (baseline && baseline->size() != (size_t) ws.getNumModules()) return blocked (Block::unavailable);
    const bool inspect = kind == Arrangement::original;
    if (! inspect)
    {
        if (ws.isLayoutLocked()) return blocked (Block::locked);
        if (ws.isArrangementBlocked() || ws.isPluginHostMode() || ws.isMinimalMode() || ! ws.isChromeVisible()
            || ws.isChromeTransitionActive() || ws.isStartupRestorePending() || ws.isExplicitSwResizeActive()
            || ws.hasActiveCanvasDragOrOverlay() || PinkXP::isInteractiveWindowResizeActive()
            || PinkXP::isWallpaperRuntimeActive() || (ws.isWallpaperModeActiveQuery && ws.isWallpaperModeActiveQuery()))
            return blocked (Block::unavailable);
        if (ws.getNumModules() == 1 && kind != Arrangement::grid) return blocked (Block::unavailable);
    }
    std::vector<ModuleBox> boxes;
    for (int i = 0; i < ws.getNumModules(); ++i)
    {
        auto* panel = ws.getModule (i);
        if (! panel) return blocked (Block::unavailable);
        if (! inspect && (panel->isFloatingLayoutLocked() || panel->isPanelChromePointerActive()
                         || panel->isFloating() || ! panel->isVisible() || ws.isModuleMaximized (*panel)
                         || panel->usesCustomFramelessChrome() || panel->requiresAlwaysFloating()
                         || moduleTypeRequiresAlwaysFloating (panel->getModuleType())))
            return blocked (Block::fixed);
        const auto bounds = baseline ? (*baseline)[(size_t) i] : panel->getBounds();
        boxes.push_back ({ bounds, { panel->getMinWidth(), panel->getMinHeight() } });
    }
    auto result = plan (ws.getCanvasArea(), boxes, kind);
    if (result.empty()) return blocked (Block::tooSmall);
    return result;
}

inline Block reason (ModuleWorkspace& ws, Arrangement kind, const Layout* baseline = nullptr)
{
    Block why {};
    (void) plan (ws, kind, &why, baseline);
    return why;
}

// Called on the message thread inside the editor's one Appearance transaction.
// Validate the entire preview again before the first mutation. No auto-docking,
// module creation/removal, z-order changes, parameter writes or history here.
inline bool apply (ModuleWorkspace& ws, Arrangement kind, const Layout& expected,
                   const Layout* baseline = nullptr)
{
    if (kind == Arrangement::original || expected.empty() || plan (ws, kind, nullptr, baseline) != expected)
        return false;
    bool changed = false;
    for (int i = 0; i < ws.getNumModules(); ++i)
        if (auto* m = ws.getModule (i); m->getBounds() != expected[(size_t) i])
        {
            m->setBounds (expected[(size_t) i]);
            changed = true;
        }
    if (changed) ws.finishArrangementChange();
    return true;
}
} // namespace y2k::appearance
