#pragma once

#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace y2k::appearance
{
enum class Arrangement { original, grid, left, top, right, rows, columns, hero, random };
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

// Partition in pixels so even a canvas between grid lines is filled exactly.
// Pin undersized slots to their minima, then round cumulative edges so
// sharing the remaining space by weight consumes every pixel.
inline Indices partition (int remaining, const Indices& minimum, int main = -1, int percent = 0)
{
    const int count = (int) minimum.size();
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

inline bool verticalBands (Arrangement kind)
{
    return kind == Arrangement::left || kind == Arrangement::right || kind == Arrangement::columns;
}

// Populate vertical bands row by row to preserve the visible reading order.
inline Bands distribute (const Indices& order, int count, Arrangement kind, int head = 0)
{
    const bool side = verticalBands (kind);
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

inline Layout fit (juce::Rectangle<int> area, const std::vector<ModuleBox>& boxes,
                   const Bands& bands, Arrangement kind)
{
    const bool side = verticalBands (kind);
    const int count = (int) bands.size();
    const bool equal = kind == Arrangement::grid || kind == Arrangement::rows || kind == Arrangement::columns;
    const int primary = equal ? -1 : kind == Arrangement::right ? count - 1 : 0;
    const int ratio = side ? (count == 2 ? 60 : 45) : kind == Arrangement::hero ? 50 : 56;
    Indices limits (count, 1);
    for (int band = 0; band < count; ++band)
        for (int item : bands[band])
        {
            const auto m = boxes[item].minimum;
            limits[band] = std::max (limits[band], side ? m.x : m.y);
        }
    auto spans = partition (side ? area.getWidth() : area.getHeight(), limits, primary, ratio);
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
            innerLimits.push_back (std::max (1, side ? m.y : m.x));
        }
        const int lead = side ? (kind == Arrangement::left ? 66 : 64) : 55;
        const auto sizes = partition (side ? area.getHeight() : area.getWidth(), innerLimits,
                                      band == primary ? 0 : -1, lead);
        if (sizes.empty()) return {};
        int inner = side ? area.getY() : area.getX();
        for (size_t i = 0; i < indices.size(); ++i)
        {
            const int x = side ? outer : inner, y = side ? inner : outer;
            const int w = side ? spans[band] : sizes[i], h = side ? sizes[i] : spans[band];
            result[indices[i]] = { x, y, w, h };
            inner += sizes[i];
        }
        outer += spans[band];
    }
    return result;
}

// Generate a slicing tree before assigning pixel bounds. Each cut inherits
// the exact space required by both subtrees, so the last meter always fits.
inline Layout randomCuts (juce::Rectangle<int> area, const std::vector<ModuleBox>& boxes,
                          Indices order, juce::Random& rng)
{
    struct Node
    {
        juce::Point<int> minimum;
        int item = -1, first = -1, second = -1;
        bool columns = false;
        double share = 0.0;
    };
    const int n = (int) order.size();
    std::vector<Node> nodes;
    nodes.reserve (2 * n - 1);
    for (int attempt = 0; attempt < 12; ++attempt)
    {
        nodes.clear();
        for (int i = n; i > 1; --i) std::swap (order[i - 1], order[rng.nextInt (i)]);
        const auto build = [&] (auto& self, int start, int count, double aspect) -> int
        {
            const int id = (int) nodes.size();
            auto& node = nodes.emplace_back();
            if (count == 1)
            {
                node.item = order[start];
                auto m = boxes[node.item].minimum;
                node.minimum = { std::max (1, m.x), std::max (1, m.y) };
                return id;
            }

            // Favour splitting the longer side. Vary both the number of
            // panels on each side and the share of space assigned to them.
            node.columns = aspect > 0.72 && (aspect > 2.25 || rng.nextDouble() < aspect / (aspect + 1.25));
            const int limit = std::max (1, count / 3);
            const int split = limit + rng.nextInt (count - 2 * limit + 1);
            node.share = (double) split / count + 0.26 * (rng.nextDouble() - 0.5);
            const auto ratio = [&] (double weight) { return node.columns ? aspect * weight : aspect / weight; };
            node.first = self (self, start, split, ratio (node.share));
            node.second = self (self, start + split, count - split, ratio (1.0 - node.share));
            const auto a = nodes[node.first].minimum, b = nodes[node.second].minimum;
            node.minimum = node.columns ? juce::Point<int> (a.x + b.x, std::max (a.y, b.y))
                                        : juce::Point<int> (std::max (a.x, b.x), a.y + b.y);
            return id;
        };
        const int root = build (build, 0, n, (double) area.getWidth() / area.getHeight());
        const auto need = nodes[root].minimum;
        if (need.x > area.getWidth() || need.y > area.getHeight()) continue;

        Layout result (n);
        const auto assign = [&] (auto& self, int id, juce::Rectangle<int> r) -> void
        {
            const auto& node = nodes[id];
            if (node.item >= 0) { result[node.item] = r; return; }
            const auto a = nodes[node.first].minimum, b = nodes[node.second].minimum;
            const int length = node.columns ? r.getWidth() : r.getHeight();
            const int cut = std::clamp (juce::roundToInt (length * node.share),
                                        node.columns ? a.x : a.y, length - (node.columns ? b.x : b.y));
            const auto first = node.columns ? r.removeFromLeft (cut) : r.removeFromTop (cut);
            self (self, node.first, first);
            self (self, node.second, r);
        };
        assign (assign, root, area);
        return result;
    }
    return {};
}
} // namespace detail

// Pure geometry, in workspace index order. No desktop access or panel creation.
inline Layout plan (juce::Rectangle<int> canvas, const std::vector<ModuleBox>& boxes, Arrangement kind, int seed = 0)
{
    const int n = (int) boxes.size();
    if (kind == Arrangement::original)
    {
        Layout result;
        for (auto& box : boxes) result.push_back (box.bounds);
        return result;
    }
    if (n == 0 || canvas.isEmpty() || (n == 1 && kind != Arrangement::grid)) return {};
    long long space = (long long) canvas.getWidth() * canvas.getHeight();
    for (const auto& box : boxes)
    {
        const int w = std::max (box.minimum.x, 1);
        const int h = std::max (box.minimum.y, 1);
        space -= (long long) w * h;
        if (space < 0 || w > canvas.getWidth() || h > canvas.getHeight()) return {};
    }
    const auto order = detail::readingOrder (boxes);
    const double aspect = (double) canvas.getWidth() / canvas.getHeight();
    const auto preferred = [] (double v) { return juce::roundToInt (std::sqrt (v)); };

    if (kind == Arrangement::random)
    {
        // The card, live preview and commit use the same seed. Reserve the
        // low bit for a guaranteed alternative even on a tightly packed desk.
        juce::Random rng (seed & ~1);
        auto result = detail::randomCuts (canvas, boxes, order, rng);
        if (result.empty())
        {
            // A narrow desk or a large minimum can rule out all sampled cuts.
            // Reuse a feasible template instead of shrinking or dropping a meter.
            for (auto fallback : { Arrangement::grid, Arrangement::columns, Arrangement::top,
                                   Arrangement::left, Arrangement::right, Arrangement::hero })
            {
                result = plan (canvas, boxes, fallback);
                if (! result.empty()) break;
            }
            // Even if only the evenly divided geometry fits, the modules can
            // still exchange positions as long as both sets of minima fit.
            const auto fits = [&] (int item, int slot)
            {
                return result[slot].getWidth() >= boxes[item].minimum.x
                    && result[slot].getHeight() >= boxes[item].minimum.y;
            };
            for (int i = (int) result.size() - 1; i > 0; --i)
            {
                const int j = rng.nextInt (i + 1);
                if (fits (i, j) && fits (j, i)) std::swap (result[i], result[j]);
            }
        }
        if ((seed & 1) != 0)
            for (auto& r : result)
                r.setPosition (canvas.getX() + canvas.getRight() - r.getRight(),
                               canvas.getY() + canvas.getBottom() - r.getBottom());
        return result;
    }

    const auto attempt = [&] (int bands, int head = 0)
    {
        return detail::fit (canvas, boxes, detail::distribute (order, bands, kind, head), kind);
    };
    if (kind == Arrangement::rows || kind == Arrangement::columns)
    {
        // Prefer uninterrupted strips. Fold only when a minimum requires it.
        for (int bands = n; bands > 0; --bands)
            if (auto result = attempt (bands); ! result.empty()) return result;
    }
    else if (kind == Arrangement::hero)
    {
        for (int rows : detail::nearFirst (preferred ((n - 1) * .66 / aspect), 1, n - 1))
            if (auto result = attempt (rows, 1); ! result.empty()) return result;
    }
    else if (kind == Arrangement::top)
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
    return {};
}

// In a live preview the original coordinates determine reading order for
// every successive choice. Minimum dimensions and safety checks stay live.
inline Layout plan (ModuleWorkspace& ws, Arrangement kind, Block* reasonOut = nullptr,
                    const Layout* baseline = nullptr, int seed = 0)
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
    auto result = plan (ws.getCanvasArea(), boxes, kind, seed);
    if (result.empty()) return blocked (Block::tooSmall);
    return result;
}

// Only explicit repeat clicks roll the dice. In the rare case of the same
// result, rotating the previous plan preserves every module's exact minimum.
inline int nextRandomSeed (ModuleWorkspace& ws, const Layout& baseline, int seed)
{
    const int next = juce::Random::getSystemRandom().nextInt();
    const auto candidate = plan (ws, Arrangement::random, nullptr, &baseline, next);
    if (! candidate.empty() && candidate != plan (ws, Arrangement::random, nullptr, &baseline, seed))
        return next;
    return seed ^ 1;
}

inline Block reason (ModuleWorkspace& ws, Arrangement kind, const Layout* baseline = nullptr, int seed = 0)
{
    Block why {};
    (void) plan (ws, kind, &why, baseline, seed);
    return why;
}

// Called on the message thread inside the editor's one Appearance transaction.
// Validate the entire preview again before the first mutation. No auto-docking,
// module creation/removal, z-order changes, parameter writes or history here.
inline bool apply (ModuleWorkspace& ws, Arrangement kind, const Layout& expected,
                   const Layout* baseline = nullptr, int seed = 0)
{
    if (kind == Arrangement::original || expected.empty() || plan (ws, kind, nullptr, baseline, seed) != expected)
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
