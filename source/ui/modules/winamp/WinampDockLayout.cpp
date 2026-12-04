#include "source/ui/modules/winamp/WinampDockLayout.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace y2k::winamp
{

namespace
{
    struct IntInterval
    {
        int lo = 0;
        int hi = -1;

        bool empty() const noexcept { return lo > hi; }
    };

    struct AnchorInfo
    {
        DeckId               id   = DeckId::none;
        juce::Rectangle<int> rect;
    };

    struct ProjectionResult
    {
        bool             found     = false;
        juce::Point<int> pos       { 0, 0 };
        double           rawDistSq = std::numeric_limits<double>::infinity();
        double           score     = std::numeric_limits<double>::infinity();
        DeckId           anchor    = DeckId::none;
        DockSide         side      = DockSide::none;
        bool             snapped   = false;
    };

    inline int overlap1D (int a0, int a1, int b0, int b1) noexcept
    {
        return juce::jmin (a1, b1) - juce::jmax (a0, b0);
    }

    inline int clampInt (int v, int lo, int hi) noexcept
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    // Subtract forbidden open interval (openLo, openHi) from closed segment [seg.lo, seg.hi].
    // Endpoints openLo and openHi remain VALID (flush contact without interior overlap).
    int subtractOpenInterval (IntInterval seg,
                              int openLo,
                              int openHi,
                              std::array<IntInterval, 2>& out) noexcept
    {
        if (seg.empty())
            return 0;

        if (openLo + 1 > openHi - 1 || seg.hi <= openLo || seg.lo >= openHi)
        {
            out[0] = seg;
            return 1;
        }

        int count = 0;
        const IntInterval left { seg.lo, juce::jmin (seg.hi, openLo) };
        if (! left.empty())
            out[(size_t) count++] = left;

        const IntInterval right { juce::jmax (seg.lo, openHi), seg.hi };
        if (! right.empty())
            out[(size_t) count++] = right;

        return count;
    }

    inline bool overlapsAny (juce::Rectangle<int> r,
                             const AnchorInfo* anchors,
                             int anchorCount) noexcept
    {
        for (int i = 0; i < anchorCount; ++i)
            if (WinampDockLayout::rectsOverlap (r, anchors[i].rect))
                return true;
        return false;
    }

    inline bool touchesAny (juce::Rectangle<int> r,
                            const AnchorInfo* anchors,
                            int anchorCount) noexcept
    {
        for (int i = 0; i < anchorCount; ++i)
            if (WinampDockLayout::rectsShareEdge (r, anchors[i].rect))
                return true;
        return false;
    }

    inline int countEdgeContacts (juce::Rectangle<int> r,
                                  const AnchorInfo* anchors,
                                  int anchorCount) noexcept
    {
        int n = 0;
        for (int i = 0; i < anchorCount; ++i)
            if (WinampDockLayout::rectsShareEdge (r, anchors[i].rect))
                ++n;
        return n;
    }

    inline bool isCornerAlignedWithAny (juce::Rectangle<int> r,
                                        bool horizontalEdge,
                                        const AnchorInfo* anchors,
                                        int anchorCount) noexcept
    {
        for (int i = 0; i < anchorCount; ++i)
        {
            const auto& a = anchors[i].rect;
            if (horizontalEdge)
            {
                if (r.getX() == a.getX() || r.getRight() == a.getRight()
                    || r.getX() == a.getRight() || r.getRight() == a.getX())
                    return true;
            }
            else
            {
                if (r.getY() == a.getY() || r.getBottom() == a.getBottom()
                    || r.getY() == a.getBottom() || r.getBottom() == a.getY())
                    return true;
            }
        }
        return false;
    }

    // Collect magnetic snap detents along the free axis from all static anchors
    int collectFreeDetents (int deckFreeLen,
                            bool horizontalEdge,
                            const AnchorInfo* anchors,
                            int anchorCount,
                            std::array<int, 12>& outDetents) noexcept
    {
        int count = 0;
        auto pushUnique = [&] (int v) noexcept
        {
            for (int k = 0; k < count; ++k)
                if (outDetents[(size_t) k] == v)
                    return;
            if (count < (int) outDetents.size())
                outDetents[(size_t) count++] = v;
        };

        for (int i = 0; i < anchorCount; ++i)
        {
            const auto& a = anchors[i].rect;
            const int aStart = horizontalEdge ? a.getX()     : a.getY();
            const int aEnd   = horizontalEdge ? a.getRight() : a.getBottom();
            pushUnique (aStart);
            pushUnique (aEnd - deckFreeLen);
            pushUnique (aStart - deckFreeLen);
            pushUnique (aEnd);
        }
        return count;
    }

    // Evaluate a single valid closed 1D segment along a fixed edge (either horizontal or vertical)
    void evaluateSegment (IntInterval seg,
                          int fixedCoord,
                          bool horizontalEdge,
                          juce::Point<int> deckSize,
                          juce::Point<int> desiredPos,
                          const AnchorInfo* anchors,
                          int anchorCount,
                          DeckId anchorId,
                          DockSide side,
                          bool preferFlush,
                          DeckId prevAnchor,
                          DockSide prevSide,
                          ProjectionResult& best) noexcept
    {
        if (seg.empty())
            return;

        const int deckFreeLen = horizontalEdge ? deckSize.x   : deckSize.y;
        const int desiredFree = horizontalEdge ? desiredPos.x : desiredPos.y;
        const int desiredFix  = horizontalEdge ? desiredPos.y : desiredPos.x;

        std::array<int, 12> detents {};
        const int detentCount = collectFreeDetents (deckFreeLen, horizontalEdge, anchors, anchorCount, detents);

        auto makeRect = [&] (int freeCoord) noexcept -> juce::Rectangle<int>
        {
            return horizontalEdge
                       ? juce::Rectangle<int> (freeCoord, fixedCoord, deckSize.x, deckSize.y)
                       : juce::Rectangle<int> (fixedCoord, freeCoord, deckSize.x, deckSize.y);
        };

        const int rawFree = clampInt (desiredFree, seg.lo, seg.hi);
        const double rawDx = (double) (rawFree - desiredFree);
        const double rawDy = (double) (fixedCoord - desiredFix);
        const double rawDistSq = rawDx * rawDx + rawDy * rawDy;

        if (! preferFlush)
        {
            // Interactive drag mode: clamp along segment, then snap to closest detent within kMagneticDetent
            int chosenFree = rawFree;
            bool didSnap = false;
            int bestDetentDist = kMagneticDetent + 1;
            int bestContacts = -1;

            for (int d = 0; d < detentCount; ++d)
            {
                const int cand = detents[(size_t) d];
                if (cand < seg.lo || cand > seg.hi)
                    continue;

                const int distFromRaw = std::abs (cand - rawFree);
                if (distFromRaw > kMagneticDetent)
                    continue;

                const auto candRect = makeRect (cand);
                if (overlapsAny (candRect, anchors, anchorCount)
                    || ! touchesAny (candRect, anchors, anchorCount))
                    continue;

                const int contacts = countEdgeContacts (candRect, anchors, anchorCount);
                if (distFromRaw < bestDetentDist
                    || (distFromRaw == bestDetentDist && contacts > bestContacts))
                {
                    bestDetentDist = distFromRaw;
                    bestContacts = contacts;
                    chosenFree = cand;
                    didSnap = true;
                }
            }

            const auto finalRect = makeRect (chosenFree);
            if (overlapsAny (finalRect, anchors, anchorCount)
                || ! touchesAny (finalRect, anchors, anchorCount))
                return;

            double score = rawDistSq;
            if (didSnap)
                score -= 4.0;
            if (countEdgeContacts (finalRect, anchors, anchorCount) >= 2)
                score -= 3.0;
            if (anchorId == prevAnchor && side == prevSide)
                score -= 9.0; // subtle corner-jitter hysteresis

            if (! best.found || score < best.score)
            {
                best.found     = true;
                best.pos       = finalRect.getPosition();
                best.rawDistSq = rawDistSq;
                best.score     = score;
                best.anchor    = anchorId;
                best.side      = side;
                best.snapped   = didSnap;
            }
            return;
        }

        // Auto-reattach / invariant-repair mode: strongly prefer clean flush edge alignment
        // over tiny 28px corner hangs, picking minimum travel distance among flush candidates.
        std::array<int, 16> candidates {};
        int candCount = 0;
        auto addCand = [&] (int v) noexcept
        {
            if (v < seg.lo || v > seg.hi)
                return;
            for (int k = 0; k < candCount; ++k)
                if (candidates[(size_t) k] == v)
                    return;
            if (candCount < (int) candidates.size())
                candidates[(size_t) candCount++] = v;
        };

        for (int d = 0; d < detentCount; ++d)
            addCand (detents[(size_t) d]);
        addCand (rawFree);
        addCand (seg.lo);
        addCand (seg.hi);

        for (int c = 0; c < candCount; ++c)
        {
            const int freeCoord = candidates[(size_t) c];
            const auto r = makeRect (freeCoord);
            if (overlapsAny (r, anchors, anchorCount) || ! touchesAny (r, anchors, anchorCount))
                continue;

            const double dx = (double) (r.getX() - desiredPos.x);
            const double dy = (double) (r.getY() - desiredPos.y);
            const double distSq = dx * dx + dy * dy;

            const bool flushAligned = isCornerAlignedWithAny (r, horizontalEdge, anchors, anchorCount);
            // Penalize non-flush corner hangs heavily when a flush slot exists nearby
            double score = distSq + (flushAligned ? 0.0 : 120000.0);

            if (! best.found || score < best.score)
            {
                best.found     = true;
                best.pos       = r.getPosition();
                best.rawDistSq = distSq;
                best.score     = score;
                best.anchor    = anchorId;
                best.side      = side;
                best.snapped   = flushAligned;
            }
        }
    }

    // Enumerate all 4 edges of each anchor in [0, anchorCount), subtract overlaps from the
    // other anchor (if any), and return the best valid docked position for a deck of size deckSize.
    ProjectionResult projectOntoAnchors (juce::Point<int> deckSize,
                                         juce::Point<int> desiredPos,
                                         const AnchorInfo* anchors,
                                         int anchorCount,
                                         bool preferFlush,
                                         DeckId prevAnchor = DeckId::none,
                                         DockSide prevSide = DockSide::none) noexcept
    {
        ProjectionResult best;

        for (int i = 0; i < anchorCount; ++i)
        {
            const auto& a = anchors[i].rect;
            const bool hasOther = (anchorCount == 2);
            const auto otherRect = hasOther ? anchors[1 - i].rect : juce::Rectangle<int>();

            const int minOvX = WinampDockLayout::effectiveMinEdgeOverlap (deckSize.x, a.getWidth());
            const int minOvY = WinampDockLayout::effectiveMinEdgeOverlap (deckSize.y, a.getHeight());

            // 1. Horizontal edges: Bottom and Top of anchor a
            const int hFixed[2]     = { a.getBottom(), a.getY() - deckSize.y };
            const DockSide hSide[2] = { DockSide::bottom, DockSide::top };
            const IntInterval hBase { a.getX() - deckSize.x + minOvX, a.getRight() - minOvX };

            for (int e = 0; e < 2; ++e)
            {
                std::array<IntInterval, 2> segs {};
                int segCount = 0;
                if (hasOther && overlap1D (hFixed[e], hFixed[e] + deckSize.y,
                                           otherRect.getY(), otherRect.getBottom()) > 0)
                {
                    segCount = subtractOpenInterval (hBase,
                                                     otherRect.getX() - deckSize.x,
                                                     otherRect.getRight(),
                                                     segs);
                }
                else if (! hBase.empty())
                {
                    segs[0] = hBase;
                    segCount = 1;
                }

                for (int s = 0; s < segCount; ++s)
                {
                    evaluateSegment (segs[(size_t) s], hFixed[e], true, deckSize, desiredPos,
                                     anchors, anchorCount, anchors[i].id, hSide[e],
                                     preferFlush, prevAnchor, prevSide, best);
                }
            }

            // 2. Vertical edges: Right and Left of anchor a
            const int vFixed[2]     = { a.getRight(), a.getX() - deckSize.x };
            const DockSide vSide[2] = { DockSide::right, DockSide::left };
            const IntInterval vBase { a.getY() - deckSize.y + minOvY, a.getBottom() - minOvY };

            for (int e = 0; e < 2; ++e)
            {
                std::array<IntInterval, 2> segs {};
                int segCount = 0;
                if (hasOther && overlap1D (vFixed[e], vFixed[e] + deckSize.x,
                                           otherRect.getX(), otherRect.getRight()) > 0)
                {
                    segCount = subtractOpenInterval (vBase,
                                                     otherRect.getY() - deckSize.y,
                                                     otherRect.getBottom(),
                                                     segs);
                }
                else if (! vBase.empty())
                {
                    segs[0] = vBase;
                    segCount = 1;
                }

                for (int s = 0; s < segCount; ++s)
                {
                    evaluateSegment (segs[(size_t) s], vFixed[e], false, deckSize, desiredPos,
                                     anchors, anchorCount, anchors[i].id, vSide[e],
                                     preferFlush, prevAnchor, prevSide, best);
                }
            }
        }

        return best;
    }

    // Find best position for a bridge deck D touching BOTH anchors[0] (Main) AND anchors[1] (Other)
    // simultaneously without overlapping either.
    ProjectionResult projectBridgeOntoTwoAnchors (juce::Point<int> deckSize,
                                                  juce::Point<int> desiredPos,
                                                  const AnchorInfo anchors[2],
                                                  DeckId prevAnchor,
                                                  DockSide prevSide) noexcept
    {
        ProjectionResult best;
        const auto& m = anchors[0].rect;
        const auto& o = anchors[1].rect;

        const int minOvXM = WinampDockLayout::effectiveMinEdgeOverlap (deckSize.x, m.getWidth());
        const int minOvYM = WinampDockLayout::effectiveMinEdgeOverlap (deckSize.y, m.getHeight());
        const int minOvXO = WinampDockLayout::effectiveMinEdgeOverlap (deckSize.x, o.getWidth());
        const int minOvYO = WinampDockLayout::effectiveMinEdgeOverlap (deckSize.y, o.getHeight());

        // Horizontal edges of Main (y = y0 fixed, x free)
        const int hFixed[2]     = { m.getBottom(), m.getY() - deckSize.y };
        const DockSide hSide[2] = { DockSide::bottom, DockSide::top };
        const IntInterval hBase { m.getX() - deckSize.x + minOvXM, m.getRight() - minOvXM };

        for (int e = 0; e < 2; ++e)
        {
            const int y0 = hFixed[e];
            std::array<IntInterval, 2> segs {};
            int segCount = 0;
            if (overlap1D (y0, y0 + deckSize.y, o.getY(), o.getBottom()) > 0)
                segCount = subtractOpenInterval (hBase, o.getX() - deckSize.x, o.getRight(), segs);
            else if (! hBase.empty())
            {
                segs[0] = hBase;
                segCount = 1;
            }

            for (int s = 0; s < segCount; ++s)
            {
                const auto seg = segs[(size_t) s];

                // Touch Other's Top or Bottom edge while sliding along Main's horizontal edge
                if (y0 + deckSize.y == o.getY() || y0 == o.getBottom())
                {
                    const IntInterval oRange { o.getX() - deckSize.x + minOvXO, o.getRight() - minOvXO };
                    const IntInterval inter  { juce::jmax (seg.lo, oRange.lo), juce::jmin (seg.hi, oRange.hi) };
                    evaluateSegment (inter, y0, true, deckSize, desiredPos,
                                     anchors, 2, anchors[0].id, hSide[e],
                                     false, prevAnchor, prevSide, best);
                }

                // Touch Other's Left or Right edge at discrete corner points
                if (overlap1D (y0, y0 + deckSize.y, o.getY(), o.getBottom()) >= minOvYO)
                {
                    const int pts[2] = { o.getX() - deckSize.x, o.getRight() };
                    for (int p : pts)
                    {
                        if (p >= seg.lo && p <= seg.hi)
                        {
                            evaluateSegment ({ p, p }, y0, true, deckSize, desiredPos,
                                             anchors, 2, anchors[0].id, hSide[e],
                                             false, prevAnchor, prevSide, best);
                        }
                    }
                }
            }
        }

        // Vertical edges of Main (x = x0 fixed, y free)
        const int vFixed[2]     = { m.getRight(), m.getX() - deckSize.x };
        const DockSide vSide[2] = { DockSide::right, DockSide::left };
        const IntInterval vBase { m.getY() - deckSize.y + minOvYM, m.getBottom() - minOvYM };

        for (int e = 0; e < 2; ++e)
        {
            const int x0 = vFixed[e];
            std::array<IntInterval, 2> segs {};
            int segCount = 0;
            if (overlap1D (x0, x0 + deckSize.x, o.getX(), o.getRight()) > 0)
                segCount = subtractOpenInterval (vBase, o.getY() - deckSize.y, o.getBottom(), segs);
            else if (! vBase.empty())
            {
                segs[0] = vBase;
                segCount = 1;
            }

            for (int s = 0; s < segCount; ++s)
            {
                const auto seg = segs[(size_t) s];

                // Touch Other's Left or Right edge while sliding along Main's vertical edge
                if (x0 + deckSize.x == o.getX() || x0 == o.getRight())
                {
                    const IntInterval oRange { o.getY() - deckSize.y + minOvYO, o.getBottom() - minOvYO };
                    const IntInterval inter  { juce::jmax (seg.lo, oRange.lo), juce::jmin (seg.hi, oRange.hi) };
                    evaluateSegment (inter, x0, false, deckSize, desiredPos,
                                     anchors, 2, anchors[0].id, vSide[e],
                                     false, prevAnchor, prevSide, best);
                }

                // Touch Other's Top or Bottom edge at discrete corner points
                if (overlap1D (x0, x0 + deckSize.x, o.getX(), o.getRight()) >= minOvXO)
                {
                    const int pts[2] = { o.getY() - deckSize.y, o.getBottom() };
                    for (int p : pts)
                    {
                        if (p >= seg.lo && p <= seg.hi)
                        {
                            evaluateSegment ({ p, p }, x0, false, deckSize, desiredPos,
                                             anchors, 2, anchors[0].id, vSide[e],
                                             false, prevAnchor, prevSide, best);
                        }
                    }
                }
            }
        }

        return best;
    }

    DockSide classifySideRelativeTo (juce::Rectangle<int> child,
                                     juce::Rectangle<int> anchor) noexcept
    {
        if (child.getY() == anchor.getBottom()
            && overlap1D (child.getX(), child.getRight(), anchor.getX(), anchor.getRight())
                   >= WinampDockLayout::effectiveMinEdgeOverlap (child.getWidth(), anchor.getWidth()))
            return DockSide::bottom;

        if (child.getX() == anchor.getRight()
            && overlap1D (child.getY(), child.getBottom(), anchor.getY(), anchor.getBottom())
                   >= WinampDockLayout::effectiveMinEdgeOverlap (child.getHeight(), anchor.getHeight()))
            return DockSide::right;

        if (child.getRight() == anchor.getX()
            && overlap1D (child.getY(), child.getBottom(), anchor.getY(), anchor.getBottom())
                   >= WinampDockLayout::effectiveMinEdgeOverlap (child.getHeight(), anchor.getHeight()))
            return DockSide::left;

        if (child.getBottom() == anchor.getY()
            && overlap1D (child.getX(), child.getRight(), anchor.getX(), anchor.getRight())
                   >= WinampDockLayout::effectiveMinEdgeOverlap (child.getWidth(), anchor.getWidth()))
            return DockSide::top;

        return DockSide::none;
    }

    // Collect downstream decks attached to edgeSide of sourceIdx in state (excluding sourceIdx
    // and excluding any deck directly anchored to sourceIdx on a different edge).
    void collectEdgeDownstream (const std::array<DeckState, kDeckCount>& state,
                                int sourceIdx,
                                DockSide edgeSide,
                                std::array<bool, kDeckCount>& outMask) noexcept
    {
        outMask.fill (false);
        const auto srcRect = state[(size_t) sourceIdx].rect;

        // Pass 1: direct neighbors on edgeSide
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (i == sourceIdx || ! state[(size_t) i].visible)
                continue;
            if (classifySideRelativeTo (state[(size_t) i].rect, srcRect) == edgeSide)
                outMask[(size_t) i] = true;
        }

        // Pass 2: transitive neighbor in G \ {sourceIdx} that does NOT touch sourceIdx on another edge
        bool changed = true;
        while (changed)
        {
            changed = false;
            for (int i = 0; i < kDeckCount; ++i)
            {
                if (i == sourceIdx || ! state[(size_t) i].visible || outMask[(size_t) i])
                    continue;

                // Do not drag a deck that is directly pinned to another edge of sourceIdx
                const auto directSide = classifySideRelativeTo (state[(size_t) i].rect, srcRect);
                if (directSide != DockSide::none && directSide != edgeSide)
                    continue;

                for (int j = 0; j < kDeckCount; ++j)
                {
                    if (outMask[(size_t) j]
                        && WinampDockLayout::rectsShareEdge (state[(size_t) i].rect, state[(size_t) j].rect))
                    {
                        outMask[(size_t) i] = true;
                        changed = true;
                        break;
                    }
                }
            }
        }
    }

    bool anyOverlapInState (const std::array<DeckState, kDeckCount>& state) noexcept
    {
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (! state[(size_t) i].visible)
                continue;
            for (int j = i + 1; j < kDeckCount; ++j)
            {
                if (! state[(size_t) j].visible)
                    continue;
                if (WinampDockLayout::rectsOverlap (state[(size_t) i].rect, state[(size_t) j].rect))
                    return true;
            }
        }
        return false;
    }

    bool statesEqual (const std::array<DeckState, kDeckCount>& a,
                      const std::array<DeckState, kDeckCount>& b) noexcept
    {
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (a[(size_t) i].visible != b[(size_t) i].visible
                || a[(size_t) i].shaded != b[(size_t) i].shaded
                || a[(size_t) i].rect != b[(size_t) i].rect)
                return false;
        }
        return true;
    }

} // namespace

// ============================================================================
// Construction & Reset
// ============================================================================
WinampDockLayout::WinampDockLayout() noexcept
{
    resetToDefaultLayout();
}

LayoutChange WinampDockLayout::resetToDefaultLayout() noexcept
{
    draggingDeck_     = DeckId::none;
    resizingPlaylist_ = false;
    lastSnapAnchor_   = DeckId::none;
    lastSnapSide_     = DockSide::none;
    clearAutoCollapseRecords();

    playlistNormalWidth_  = kPlMinWidth;
    playlistNormalHeight_ = kPlMinHeight;

    std::array<DeckState, kDeckCount> next {};
    next[0] = { DeckId::main,     true, false, { 0, 0,                             kMainWidth, kMainHeight } };
    next[1] = { DeckId::eq,       true, false, { 0, kMainHeight,                   kEqWidth,   kEqHeight } };
    next[2] = { DeckId::playlist, true, false, { 0, kMainHeight + kEqHeight,       kPlMinWidth, kPlMinHeight } };

    preferred_[0] = {};
    preferred_[1] = { true, { 0, kMainHeight },             DockSide::bottom };
    preferred_[2] = { true, { 0, kMainHeight + kEqHeight }, DockSide::bottom };

    const bool changed = ! statesEqual (decks_, next);
    decks_ = next;
    normalizeState (decks_, unionSize_);

    LayoutChange out;
    out.changed   = changed;
    out.unionSize = unionSize_;
    return out;
}

// ============================================================================
// Queries
// ============================================================================
const DeckState& WinampDockLayout::getDeck (DeckId id) const noexcept
{
    const int idx = deckIndex (id);
    return decks_[(size_t) (idx >= 0 ? idx : 0)];
}

juce::Rectangle<int> WinampDockLayout::getDeckBounds (DeckId id) const noexcept
{
    const int idx = deckIndex (id);
    if (idx < 0 || ! decks_[(size_t) idx].visible)
        return {};
    return decks_[(size_t) idx].rect;
}

bool WinampDockLayout::isDeckVisible (DeckId id) const noexcept
{
    const int idx = deckIndex (id);
    return idx >= 0 && decks_[(size_t) idx].visible;
}

bool WinampDockLayout::isDeckShaded (DeckId id) const noexcept
{
    const int idx = deckIndex (id);
    return idx >= 0 && decks_[(size_t) idx].shaded;
}

int WinampDockLayout::getVisibleDeckCount() const noexcept
{
    int count = 0;
    for (const auto& d : decks_)
        if (d.visible)
            ++count;
    return count;
}

// ============================================================================
// Union Bounds & Normalization
// ============================================================================
LayoutChange WinampDockLayout::computeUnionBounds() noexcept
{
    auto next = decks_;
    return commitState (next, false);
}

// ============================================================================
// Hit-Testing (Exact L-Shape Transparent Click-Through)
// ============================================================================
DeckId WinampDockLayout::hitTestDeck (juce::Point<float> logicalPoint) const noexcept
{
    if (! std::isfinite (logicalPoint.x) || ! std::isfinite (logicalPoint.y))
        return DeckId::none;

    for (const auto& d : decks_)
    {
        if (! d.visible)
            continue;
        const auto rf = d.rect.toFloat();
        if (logicalPoint.x >= rf.getX() && logicalPoint.x < rf.getRight()
            && logicalPoint.y >= rf.getY() && logicalPoint.y < rf.getBottom())
            return d.id;
    }
    return DeckId::none;
}

DeckId WinampDockLayout::hitTestDeck (juce::Point<int> logicalPoint) const noexcept
{
    for (const auto& d : decks_)
        if (d.visible && d.rect.contains (logicalPoint))
            return d.id;
    return DeckId::none;
}

bool WinampDockLayout::isPointInsideAnyDeck (juce::Point<float> logicalPoint) const noexcept
{
    return hitTestDeck (logicalPoint) != DeckId::none;
}

bool WinampDockLayout::isPointInsideAnyDeck (juce::Point<int> logicalPoint) const noexcept
{
    return hitTestDeck (logicalPoint) != DeckId::none;
}

// ============================================================================
// Interactive Deck Dragging
// ============================================================================
void WinampDockLayout::beginDeckDrag (DeckId deck) noexcept
{
    const int idx = deckIndex (deck);
    if (idx < 0 || ! decks_[(size_t) idx].visible)
    {
        draggingDeck_ = DeckId::none;
        return;
    }

    resizingPlaylist_      = false;
    draggingDeck_          = deck;
    sessionStartDecks_     = decks_;
    sessionStartPlNormalW_ = playlistNormalWidth_;
    sessionStartPlNormalH_ = playlistNormalHeight_;
    sessionPrevOrigin_     = { 0, 0 };
    lastSnapAnchor_        = DeckId::none;
    lastSnapSide_          = DockSide::none;
}

LayoutChange WinampDockLayout::updateDeckDrag (juce::Point<int> totalLogicalDelta) noexcept
{
    LayoutChange out;
    out.unionSize = unionSize_;

    const int dragIdx = deckIndex (draggingDeck_);
    if (dragIdx < 0 || ! sessionStartDecks_[(size_t) dragIdx].visible)
        return out;

    // Case 1: Dragging Main moves the entire connected cluster rigidly as one unit.
    if (draggingDeck_ == DeckId::main)
    {
        const auto nextOrigin = totalLogicalDelta;
        const auto stepDelta  = nextOrigin - sessionPrevOrigin_;
        sessionPrevOrigin_    = nextOrigin;

        out.changed               = (stepDelta.x != 0 || stepDelta.y != 0);
        out.unionSize             = unionSize_;
        out.originDelta           = stepDelta;
        out.cumulativeOriginDelta = nextOrigin;
        return out;
    }

    // Case 2: Dragging EQ or Playlist around the remaining visible deck(s).
    clearAutoCollapseRecords();

    const auto& startDragDeck = sessionStartDecks_[(size_t) dragIdx];
    const juce::Point<int> deckSize   { startDragDeck.rect.getWidth(), startDragDeck.rect.getHeight() };
    const juce::Point<int> desiredPos = startDragDeck.rect.getPosition() + totalLogicalDelta;

    const int otherIdx = (draggingDeck_ == DeckId::eq) ? deckIndex (DeckId::playlist)
                                                       : deckIndex (DeckId::eq);
    const bool otherVisible = sessionStartDecks_[(size_t) otherIdx].visible;

    auto next = sessionStartDecks_;

    if (! otherVisible)
    {
        // Only Main + dragged deck visible
        const AnchorInfo anchors[1] = { { DeckId::main, sessionStartDecks_[0].rect } };
        const auto proj = projectOntoAnchors (deckSize, desiredPos, anchors, 1, false,
                                              lastSnapAnchor_, lastSnapSide_);
        if (proj.found)
        {
            next[(size_t) dragIdx].rect.setPosition (proj.pos);
            lastSnapAnchor_ = proj.anchor;
            lastSnapSide_   = proj.side;
        }
    }
    else
    {
        const auto mainRect  = sessionStartDecks_[0].rect;
        const auto otherRect = sessionStartDecks_[(size_t) otherIdx].rect;
        const bool otherTouchesMain = rectsShareEdge (mainRect, otherRect);

        if (otherTouchesMain)
        {
            // Remaining subgraph { Main, Other } is already connected — orbit its outer perimeter!
            const AnchorInfo anchors[2] = {
                { DeckId::main, mainRect },
                { sessionStartDecks_[(size_t) otherIdx].id, otherRect }
            };
            const auto proj = projectOntoAnchors (deckSize, desiredPos, anchors, 2, false,
                                                  lastSnapAnchor_, lastSnapSide_);
            if (proj.found)
            {
                next[(size_t) dragIdx].rect.setPosition (proj.pos);
                lastSnapAnchor_ = proj.anchor;
                lastSnapSide_   = proj.side;
            }
        }
        else
        {
            // Bridge-peel case: dragged deck was bridging Main and Other (e.g. Main / EQ / Playlist).
            // Evaluate BOTH keeping Other stationary (dragged deck stays bridging both) AND
            // collapsing Other magnetically onto Main so dragged deck can orbit { Main, Other_closed }.
            const AnchorInfo bridgeAnchors[2] = {
                { DeckId::main, mainRect },
                { sessionStartDecks_[(size_t) otherIdx].id, otherRect }
            };
            const auto keepBridge = projectBridgeOntoTwoAnchors (deckSize, desiredPos,
                                                                 bridgeAnchors,
                                                                 lastSnapAnchor_, lastSnapSide_);

            // Collapse Other magnetically into flush contact with Main
            const AnchorInfo mainOnly[1] = { { DeckId::main, mainRect } };
            const auto otherCollapsed = projectOntoAnchors ({ otherRect.getWidth(), otherRect.getHeight() },
                                                            otherRect.getPosition(),
                                                            mainOnly, 1, true);

            auto collapsedOtherRect = otherRect;
            if (otherCollapsed.found)
                collapsedOtherRect.setPosition (otherCollapsed.pos);

            const AnchorInfo collapsedAnchors[2] = {
                { DeckId::main, mainRect },
                { sessionStartDecks_[(size_t) otherIdx].id, collapsedOtherRect }
            };
            const auto afterCollapse = projectOntoAnchors (deckSize, desiredPos,
                                                           collapsedAnchors, 2, false,
                                                           lastSnapAnchor_, lastSnapSide_);

            // 15px breakaway hysteresis prevents accidental bridge collapse on tiny jiggles
            constexpr double kBridgeBreakawaySq = (double) (kMagneticDetent * kMagneticDetent);
            const bool useKeepBridge = keepBridge.found
                                    && (! afterCollapse.found
                                        || keepBridge.rawDistSq <= afterCollapse.rawDistSq + kBridgeBreakawaySq);

            if (useKeepBridge)
            {
                next[(size_t) dragIdx].rect.setPosition (keepBridge.pos);
                lastSnapAnchor_ = keepBridge.anchor;
                lastSnapSide_   = keepBridge.side;
            }
            else if (afterCollapse.found)
            {
                next[(size_t) otherIdx].rect = collapsedOtherRect;
                next[(size_t) dragIdx].rect.setPosition (afterCollapse.pos);
                lastSnapAnchor_ = afterCollapse.anchor;
                lastSnapSide_   = afterCollapse.side;
            }
        }
    }

    enforceInvariantOn (next, DeckId::main);
    auto change = commitState (next, true);
    recordPreferredPlacement (draggingDeck_);
    if (otherVisible)
        recordPreferredPlacement (decks_[(size_t) otherIdx].id);
    return change;
}

void WinampDockLayout::endDeckDrag() noexcept
{
    if (draggingDeck_ != DeckId::none)
        recordPreferredPlacement (draggingDeck_);

    draggingDeck_      = DeckId::none;
    sessionPrevOrigin_ = { 0, 0 };
    lastSnapAnchor_    = DeckId::none;
    lastSnapSide_      = DockSide::none;
}

// ============================================================================
// Interactive & Programmatic Playlist Resizing
// ============================================================================
void WinampDockLayout::beginPlaylistResize() noexcept
{
    if (! decks_[2].visible)
    {
        resizingPlaylist_ = false;
        return;
    }

    draggingDeck_          = DeckId::none;
    resizingPlaylist_      = true;
    sessionStartDecks_     = decks_;
    sessionStartPlNormalW_ = playlistNormalWidth_;
    sessionStartPlNormalH_ = playlistNormalHeight_;
    sessionPrevOrigin_     = { 0, 0 };
}

LayoutChange WinampDockLayout::updatePlaylistResize (juce::Point<int> totalLogicalDelta,
                                                     bool snapToClassicGrid) noexcept
{
    LayoutChange out;
    out.unionSize = unionSize_;

    if (! resizingPlaylist_ || ! sessionStartDecks_[2].visible)
        return out;

    clearAutoCollapseRecords();

    const bool plShaded = sessionStartDecks_[2].shaded;
    const int newNormalW = quantizePlaylistWidth (sessionStartPlNormalW_ + totalLogicalDelta.x, snapToClassicGrid);
    const int newNormalH = plShaded
                               ? sessionStartPlNormalH_
                               : quantizePlaylistHeight (sessionStartPlNormalH_ + totalLogicalDelta.y, snapToClassicGrid);

    const int targetW = newNormalW;
    const int targetH = plShaded ? kShadeHeight : newNormalH;

    playlistNormalWidth_  = newNormalW;
    playlistNormalHeight_ = newNormalH;

    std::array<DeckState, kDeckCount> next {};
    // Interactive bottom-right drag keeps Playlist's top-left anchored so the corner
    // resize grip tracks the mouse cursor 1:1 while pushing adjacent decks smoothly.
    applyPlaylistResizeFrom (sessionStartDecks_, targetW, targetH, false, next);

    auto change = commitState (next, true);
    recordPreferredPlacement (DeckId::eq);
    recordPreferredPlacement (DeckId::playlist);
    return change;
}

void WinampDockLayout::endPlaylistResize() noexcept
{
    resizingPlaylist_  = false;
    sessionPrevOrigin_ = { 0, 0 };
}

LayoutChange WinampDockLayout::setPlaylistSize (int desiredWidth,
                                                int desiredHeight,
                                                bool snapToClassicGrid) noexcept
{
    const int newNormalW = quantizePlaylistWidth  (desiredWidth,  snapToClassicGrid);
    const int newNormalH = quantizePlaylistHeight (desiredHeight, snapToClassicGrid);

    const bool plShaded = decks_[2].shaded;
    const int targetW   = newNormalW;
    const int targetH   = plShaded ? kShadeHeight : newNormalH;

    const bool dimsChanged = (newNormalW != playlistNormalWidth_ || newNormalH != playlistNormalHeight_);
    playlistNormalWidth_  = newNormalW;
    playlistNormalHeight_ = newNormalH;

    if (! decks_[2].visible)
    {
        decks_[2].rect.setSize (targetW, targetH);
        LayoutChange out;
        out.changed   = dimsChanged;
        out.unionSize = unionSize_;
        return out;
    }

    clearAutoCollapseRecords();

    std::array<DeckState, kDeckCount> next {};
    // Programmatic resize preserves Main's screen anchor when Playlist sits Left or Above Main.
    applyPlaylistResizeFrom (decks_, targetW, targetH, true, next);

    auto change = commitState (next, false);
    if (dimsChanged)
        change.changed = true;
    recordPreferredPlacement (DeckId::eq);
    recordPreferredPlacement (DeckId::playlist);
    return change;
}

LayoutChange WinampDockLayout::setPlaylistGridSize (int cols, int rows) noexcept
{
    const int c = juce::jmax (0, cols);
    const int r = juce::jmax (0, rows);
    return setPlaylistSize (kPlMinWidth + c * kPlWidthStep,
                            kPlMinHeight + r * kPlHeightStep,
                            true);
}

void WinampDockLayout::applyPlaylistResizeFrom (const std::array<DeckState, kDeckCount>& baseState,
                                                int newW,
                                                int newH,
                                                bool anchorMainIfOpposite,
                                                std::array<DeckState, kDeckCount>& outState) noexcept
{
    outState = baseState;
    constexpr int kPlIdx = 2;
    const auto oldPl = baseState[kPlIdx].rect;
    const int dw = newW - oldPl.getWidth();
    const int dh = newH - oldPl.getHeight();

    if (dw == 0 && dh == 0)
        return;

    const auto mainRect = baseState[0].rect;
    const auto mainSideFromPl = classifySideRelativeTo (mainRect, oldPl);

    const bool growLeft = anchorMainIfOpposite && (mainSideFromPl == DockSide::right);
    const bool growUp   = anchorMainIfOpposite && (mainSideFromPl == DockSide::bottom);

    // 1. Resize Playlist rect
    auto newPl = oldPl;
    if (growLeft)
        newPl = juce::Rectangle<int> (oldPl.getRight() - newW, newPl.getY(), newW, newPl.getHeight());
    else
        newPl.setWidth (newW);

    if (growUp)
        newPl = juce::Rectangle<int> (newPl.getX(), oldPl.getBottom() - newH, newPl.getWidth(), newH);
    else
        newPl.setHeight (newH);

    outState[kPlIdx].rect = newPl;

    // 2. Propagate horizontal shift to decks docked on the moving X edge (and their downstream)
    if (dw != 0)
    {
        std::array<bool, kDeckCount> moveX {};
        collectEdgeDownstream (baseState, kPlIdx, growLeft ? DockSide::left : DockSide::right, moveX);
        const int shiftX = growLeft ? -dw : dw;
        for (int i = 0; i < kDeckCount; ++i)
            if (moveX[(size_t) i])
                outState[(size_t) i].rect.translate (shiftX, 0);
    }

    // 3. Propagate vertical shift to decks docked on the moving Y edge (and their downstream)
    if (dh != 0)
    {
        std::array<bool, kDeckCount> moveY {};
        collectEdgeDownstream (baseState, kPlIdx, growUp ? DockSide::top : DockSide::bottom, moveY);
        const int shiftY = growUp ? -dh : dh;
        for (int i = 0; i < kDeckCount; ++i)
            if (moveY[(size_t) i])
                outState[(size_t) i].rect.translate (0, shiftY);
    }

    // 4. Resolve any secondary collision when Playlist expands into a non-adjacent deck
    //    (e.g. a U-shaped cluster where a 3rd deck sat across a gap in the growth path).
    for (int i = 0; i < kDeckCount; ++i)
    {
        if (i == kPlIdx || ! outState[(size_t) i].visible)
            continue;

        auto& r = outState[(size_t) i].rect;
        if (! rectsOverlap (r, newPl))
            continue;

        const auto orig = baseState[(size_t) i].rect;
        if (dw > 0 && ! growLeft && orig.getX() >= oldPl.getRight())
            r.setX (newPl.getRight());
        else if (dw > 0 && growLeft && orig.getRight() <= oldPl.getX())
            r.setX (newPl.getX() - r.getWidth());
        else if (dh > 0 && ! growUp && orig.getY() >= oldPl.getBottom())
            r.setY (newPl.getBottom());
        else if (dh > 0 && growUp && orig.getBottom() <= oldPl.getY())
            r.setY (newPl.getY() - r.getHeight());
    }

    // 5. When shrinking, pull decks sliding along Playlist's perpendicular edges if they
    //    would otherwise drop below effectiveMinEdgeOverlap.
    if (dw < 0)
    {
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (i == kPlIdx || ! outState[(size_t) i].visible)
                continue;
            const auto side = classifySideRelativeTo (baseState[(size_t) i].rect, oldPl);
            if (side == DockSide::top || side == DockSide::bottom)
            {
                auto& r = outState[(size_t) i].rect;
                const int minOvX = effectiveMinEdgeOverlap (r.getWidth(), newPl.getWidth());
                const int loX    = newPl.getX() - r.getWidth() + minOvX;
                const int hiX    = newPl.getRight() - minOvX;
                if (loX <= hiX)
                    r.setX (clampInt (r.getX(), loX, hiX));
            }
        }
    }

    if (dh < 0)
    {
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (i == kPlIdx || ! outState[(size_t) i].visible)
                continue;
            const auto side = classifySideRelativeTo (baseState[(size_t) i].rect, oldPl);
            if (side == DockSide::left || side == DockSide::right)
            {
                auto& r = outState[(size_t) i].rect;
                const int minOvY = effectiveMinEdgeOverlap (r.getHeight(), newPl.getHeight());
                const int loY    = newPl.getY() - r.getHeight() + minOvY;
                const int hiY    = newPl.getBottom() - minOvY;
                if (loY <= hiY)
                    r.setY (clampInt (r.getY(), loY, hiY));
            }
        }
    }

    // 6. Fail-safe guarantee: zero overlaps and strict single connected component
    enforceInvariantOn (outState, DeckId::playlist);
}

// ============================================================================
// Visibility Toggles
// ============================================================================
LayoutChange WinampDockLayout::setDeckVisible (DeckId deck, bool visible) noexcept
{
    LayoutChange out;
    out.unionSize = unionSize_;

    const int idx = deckIndex (deck);
    if (idx < 0 || deck == DeckId::main)
        return out; // Main cannot be hidden independently

    if (decks_[(size_t) idx].visible == visible)
        return out;

    draggingDeck_     = DeckId::none;
    resizingPlaylist_ = false;

    const int otherIdx = (deck == DeckId::eq) ? deckIndex (DeckId::playlist)
                                              : deckIndex (DeckId::eq);

    auto next = decks_;

    if (! visible)
    {
        // Remember preferred placement relative to Main before hiding
        recordPreferredPlacement (deck);
        const auto mainRect   = decks_[0].rect;
        const auto closedRect = decks_[(size_t) idx].rect;
        const auto otherRect  = decks_[(size_t) otherIdx].rect;

        autoCollapsedBy_[(size_t) idx] = {};
        next[(size_t) idx].visible = false;

        // If hiding this bridge deck leaves the other deck disconnected from Main,
        // magnetically slide the orphaned deck into flush contact with Main.
        if (next[(size_t) otherIdx].visible && ! rectsShareEdge (mainRect, otherRect))
        {
            const AnchorInfo mainOnly[1] = { { DeckId::main, mainRect } };
            const auto reattach = projectOntoAnchors ({ otherRect.getWidth(), otherRect.getHeight() },
                                                      otherRect.getPosition(),
                                                      mainOnly, 1, true);
            if (reattach.found)
            {
                next[(size_t) otherIdx].rect.setPosition (reattach.pos);

                AutoCollapseRecord rec;
                rec.active                 = true;
                rec.collapsedDeck          = next[(size_t) otherIdx].id;
                rec.collapsedPrevRelToMain = otherRect.getPosition() - mainRect.getPosition();
                rec.closedRelToMain        = closedRect.getPosition() - mainRect.getPosition();
                autoCollapsedBy_[(size_t) idx] = rec;
            }
        }

        enforceInvariantOn (next, DeckId::main);
        return commitState (next, false);
    }

    // Re-opening hidden deck (EQ or Playlist)
    next[(size_t) idx].visible = true;
    next[(size_t) idx].rect.setSize (deckCurrentWidth (deck), deckCurrentHeight (deck));

    const auto mainRect = next[0].rect;
    const bool otherVis = next[(size_t) otherIdx].visible;
    const auto otherRect = next[(size_t) otherIdx].rect;
    const int w = next[(size_t) idx].rect.getWidth();
    const int h = next[(size_t) idx].rect.getHeight();

    bool placed = false;

    // 1. If closing this deck previously auto-collapsed the other deck (e.g. closing EQ in
    //    Main / EQ / Playlist slid Playlist up under Main) and nothing was dragged since,
    //    restore the exact pre-close bridged layout seamlessly!
    const auto& collapseRec = autoCollapsedBy_[(size_t) idx];
    if (collapseRec.active && otherVis && collapseRec.collapsedDeck == next[(size_t) otherIdx].id)
    {
        auto candidate = next;
        candidate[(size_t) idx].rect.setPosition (mainRect.getPosition() + collapseRec.closedRelToMain);
        candidate[(size_t) otherIdx].rect.setPosition (mainRect.getPosition() + collapseRec.collapsedPrevRelToMain);
        if (isClusterValid (candidate))
        {
            next = candidate;
            placed = true;
        }
    }
    autoCollapsedBy_[(size_t) idx] = {};

    auto tryPlaceAt = [&] (juce::Point<int> pos) noexcept -> bool
    {
        const juce::Rectangle<int> cand (pos.x, pos.y, w, h);
        if (rectsOverlap (cand, mainRect))
            return false;
        if (otherVis && rectsOverlap (cand, otherRect))
            return false;
        const bool touches = rectsShareEdge (cand, mainRect)
                          || (otherVis && rectsShareEdge (cand, otherRect));
        if (! touches)
            return false;
        next[(size_t) idx].rect = cand;
        return true;
    };

    // 2. Restore last preferred offset relative to Main if valid & overlap-free
    if (! placed && preferred_[(size_t) idx].valid)
        placed = tryPlaceAt (mainRect.getPosition() + preferred_[(size_t) idx].relToMain);

    // 3. Special classic UX for re-opening EQ when Playlist sits directly beneath Main:
    //    insert EQ cleanly between Main and Playlist (pushing Playlist down by EQ height)
    //    if EQ had no other preferred side (or preferred bottom of Main).
    if (! placed && deck == DeckId::eq && otherVis)
    {
        const bool wantsUnderMain = (! preferred_[(size_t) idx].valid
                                     || preferred_[(size_t) idx].side == DockSide::bottom);
        if (wantsUnderMain && classifySideRelativeTo (otherRect, mainRect) == DockSide::bottom)
        {
            auto candidate = next;
            candidate[(size_t) idx].rect = { mainRect.getX(), mainRect.getBottom(), w, h };
            candidate[(size_t) otherIdx].rect.translate (0, h);
            if (isClusterValid (candidate))
            {
                next = candidate;
                placed = true;
            }
        }
    }

    // 4. Cleanest flush docked fallback order:
    //    vertical stack below -> right of Main -> left of Main -> above Main -> perimeter of other deck
    if (! placed)
    {
        std::array<juce::Point<int>, 12> slots {};
        int slotCount = 0;
        auto pushSlot = [&] (int x, int y) noexcept
        {
            if (slotCount < (int) slots.size())
                slots[(size_t) slotCount++] = { x, y };
        };

        // Below Main directly
        pushSlot (mainRect.getX(), mainRect.getBottom());

        // Below bottom-most deck in Main's column (classic vertical stack below)
        if (otherVis && classifySideRelativeTo (otherRect, mainRect) == DockSide::bottom)
            pushSlot (mainRect.getX(), otherRect.getBottom());

        // Right, Left, Above Main
        pushSlot (mainRect.getRight(), mainRect.getY());
        pushSlot (mainRect.getX() - w, mainRect.getY());
        pushSlot (mainRect.getX(),     mainRect.getY() - h);

        // Clean flush slots around the other visible deck as final fallback
        if (otherVis)
        {
            pushSlot (otherRect.getX(),     otherRect.getBottom());
            pushSlot (otherRect.getRight(), otherRect.getY());
            pushSlot (otherRect.getX() - w, otherRect.getY());
            pushSlot (otherRect.getX(),     otherRect.getY() - h);
        }

        for (int s = 0; s < slotCount; ++s)
        {
            if (tryPlaceAt (slots[(size_t) s]))
            {
                placed = true;
                break;
            }
        }
    }

    if (! placed)
        enforceInvariantOn (next, DeckId::main);

    auto change = commitState (next, false);
    recordPreferredPlacement (deck);
    return change;
}

LayoutChange WinampDockLayout::toggleDeckVisible (DeckId deck) noexcept
{
    return setDeckVisible (deck, ! isDeckVisible (deck));
}

// ============================================================================
// Shade Mode Toggles (116 <-> 14, preserving connectivity & zero overlap)
// ============================================================================
LayoutChange WinampDockLayout::setDeckShaded (DeckId deck, bool shaded) noexcept
{
    LayoutChange out;
    out.unionSize = unionSize_;

    const int idx = deckIndex (deck);
    if (idx < 0 || decks_[(size_t) idx].shaded == shaded)
        return out;

    draggingDeck_     = DeckId::none;
    resizingPlaylist_ = false;
    clearAutoCollapseRecords();

    const int newH = shaded ? kShadeHeight : deckNormalHeight (deck);

    // If deck is currently hidden, just flip its shade flag & stored height.
    if (! decks_[(size_t) idx].visible)
    {
        decks_[(size_t) idx].shaded = shaded;
        decks_[(size_t) idx].rect.setHeight (newH);
        out.changed = true;
        return out;
    }

    const auto oldState = decks_;
    const auto oldD     = oldState[(size_t) idx].rect;
    const int  dh       = newH - oldD.getHeight();

    auto next = oldState;
    next[(size_t) idx].shaded = shaded;

    std::array<bool, kDeckCount> belowGroup {};
    std::array<bool, kDeckCount> aboveGroup {};
    collectEdgeDownstream (oldState, idx, DockSide::bottom, belowGroup);
    collectEdgeDownstream (oldState, idx, DockSide::top,    aboveGroup);

    // If a non-Main deck sits ABOVE Main, anchor its bottom edge so Main stays
    // completely stationary on screen while the deck collapses/expands upward.
    const bool anchorBottom = (deck != DeckId::main && belowGroup[0]);

    if (! anchorBottom)
    {
        // Keep deck's top (titlebar) anchored; bottom edge moves by dh
        const auto newD = oldD.withHeight (newH);
        next[(size_t) idx].rect = newD;

        if (dh < 0)
        {
            // Shading: try pulling bottom-attached subgraph upward to close the gap
            auto pulled = next;
            for (int i = 0; i < kDeckCount; ++i)
                if (belowGroup[(size_t) i])
                    pulled[(size_t) i].rect.translate (0, dh);

            if (! anyOverlapInState (pulled))
                next = pulled;
            // Otherwise if unpulled is already valid & connected (e.g. wide PL beneath both
            // shaded Main and normal EQ), keep unpulled; enforceInvariant handles the rest.
        }
        else if (dh > 0)
        {
            // Unshading: push bottom-attached subgraph downward by dh
            for (int i = 0; i < kDeckCount; ++i)
                if (belowGroup[(size_t) i])
                    next[(size_t) i].rect.translate (0, dh);

            // Also push any non-below deck that now overlaps expanded newD (e.g. deck under a gap)
            for (int pass = 0; pass < 2; ++pass)
            {
                for (int i = 0; i < kDeckCount; ++i)
                {
                    if (i == idx || ! next[(size_t) i].visible)
                        continue;
                    if (rectsOverlap (next[(size_t) i].rect, newD))
                    {
                        const int pushY = newD.getBottom() - next[(size_t) i].rect.getY();
                        if (pushY > 0)
                        {
                            next[(size_t) i].rect.translate (0, pushY);
                            // Cascade push to any third deck now overlapped by i
                            for (int j = 0; j < kDeckCount; ++j)
                            {
                                if (j == idx || j == i || ! next[(size_t) j].visible)
                                    continue;
                                if (rectsOverlap (next[(size_t) j].rect, next[(size_t) i].rect))
                                    next[(size_t) j].rect.translate (0, pushY);
                            }
                        }
                    }
                }
            }
        }
    }
    else
    {
        // Bottom-anchored (Main sits below this deck): keep bottom glued to Main, move top by -dh
        const auto newD = juce::Rectangle<int> (oldD.getX(), oldD.getBottom() - newH, oldD.getWidth(), newH);
        next[(size_t) idx].rect = newD;

        if (dh < 0)
        {
            auto pulled = next;
            for (int i = 0; i < kDeckCount; ++i)
                if (aboveGroup[(size_t) i])
                    pulled[(size_t) i].rect.translate (0, -dh);

            if (! anyOverlapInState (pulled))
                next = pulled;
        }
        else if (dh > 0)
        {
            for (int i = 0; i < kDeckCount; ++i)
                if (aboveGroup[(size_t) i])
                    next[(size_t) i].rect.translate (0, -dh);

            for (int pass = 0; pass < 2; ++pass)
            {
                for (int i = 0; i < kDeckCount; ++i)
                {
                    if (i == idx || ! next[(size_t) i].visible)
                        continue;
                    if (rectsOverlap (next[(size_t) i].rect, newD))
                    {
                        const int pushY = newD.getY() - next[(size_t) i].rect.getBottom();
                        if (pushY < 0)
                        {
                            next[(size_t) i].rect.translate (0, pushY);
                            for (int j = 0; j < kDeckCount; ++j)
                            {
                                if (j == idx || j == i || ! next[(size_t) j].visible)
                                    continue;
                                if (rectsOverlap (next[(size_t) j].rect, next[(size_t) i].rect))
                                    next[(size_t) j].rect.translate (0, pushY);
                            }
                        }
                    }
                }
            }
        }
    }

    // Ensure any side-attached deck (Left/Right) maintains >= effectiveMinEdgeOverlap after shading
    if (dh < 0)
    {
        auto& dRect = next[(size_t) idx].rect;
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (i == idx || ! next[(size_t) i].visible)
                continue;
            const auto origSide = classifySideRelativeTo (oldState[(size_t) i].rect, oldD);
            if (origSide != DockSide::left && origSide != DockSide::right)
                continue;

            auto& kRect = next[(size_t) i].rect;
            const int minOvY = effectiveMinEdgeOverlap (kRect.getHeight(), dRect.getHeight());
            const int curOvY = overlap1D (kRect.getY(), kRect.getBottom(), dRect.getY(), dRect.getBottom());
            if (curOvY < minOvY)
            {
                if (i == 0 && deck != DeckId::main)
                {
                    // Prefer nudging the shaded non-Main deck onto Main rather than moving Main
                    const int loY = kRect.getY() - dRect.getHeight() + minOvY;
                    const int hiY = kRect.getBottom() - minOvY;
                    if (loY <= hiY)
                    {
                        auto nudged = next;
                        nudged[(size_t) idx].rect.setY (clampInt (dRect.getY(), loY, hiY));
                        if (! anyOverlapInState (nudged))
                        {
                            next = nudged;
                            continue;
                        }
                    }
                }

                const int loY = dRect.getY() - kRect.getHeight() + minOvY;
                const int hiY = dRect.getBottom() - minOvY;
                if (loY <= hiY)
                {
                    auto nudged = next;
                    const int newY = clampInt (kRect.getY(), loY, hiY);
                    const int dy   = newY - kRect.getY();
                    nudged[(size_t) i].rect.setY (newY);
                    // Cascade same vertical nudge to a third deck chained horizontally to deck i
                    if (dy != 0)
                    {
                        for (int j = 0; j < kDeckCount; ++j)
                        {
                            if (j == idx || j == i || ! nudged[(size_t) j].visible)
                                continue;
                            if (! rectsShareEdge (oldState[(size_t) j].rect, oldD)
                                && rectsShareEdge (oldState[(size_t) j].rect, oldState[(size_t) i].rect))
                            {
                                nudged[(size_t) j].rect.translate (0, dy);
                            }
                        }
                    }
                    if (! anyOverlapInState (nudged))
                        next = nudged;
                }
            }
        }
    }

    enforceInvariantOn (next, deck);
    auto change = commitState (next, false);
    recordPreferredPlacement (DeckId::eq);
    recordPreferredPlacement (DeckId::playlist);
    return change;
}

LayoutChange WinampDockLayout::toggleDeckShaded (DeckId deck) noexcept
{
    return setDeckShaded (deck, ! isDeckShaded (deck));
}

// ============================================================================
// Fail-Safe Invariant Repair & Persistence
// ============================================================================
LayoutChange WinampDockLayout::repairInvariant() noexcept
{
    auto next = decks_;
    next[0].visible = true;
    for (int i = 0; i < kDeckCount; ++i)
    {
        const auto id = static_cast<DeckId> (i);
        next[(size_t) i].id = id;
        next[(size_t) i].rect.setSize (deckCurrentWidth (id), deckCurrentHeight (id));
    }

    enforceInvariantOn (next, DeckId::main);
    return commitState (next, false);
}

juce::ValueTree WinampDockLayout::saveToValueTree() const
{
    juce::ValueTree tree ("dockLayout");
    tree.setProperty ("version",   1, nullptr);
    tree.setProperty ("plNormalW", playlistNormalWidth_, nullptr);
    tree.setProperty ("plNormalH", playlistNormalHeight_, nullptr);
    tree.setProperty ("plCols",    getPlaylistCols(), nullptr);
    tree.setProperty ("plRows",    getPlaylistRows(), nullptr);

    tree.setProperty ("mainX",      decks_[0].rect.getX(), nullptr);
    tree.setProperty ("mainY",      decks_[0].rect.getY(), nullptr);
    tree.setProperty ("mainShaded", decks_[0].shaded, nullptr);

    tree.setProperty ("eqVisible",  decks_[1].visible, nullptr);
    tree.setProperty ("eqShaded",   decks_[1].shaded, nullptr);
    tree.setProperty ("eqX",        decks_[1].rect.getX(), nullptr);
    tree.setProperty ("eqY",        decks_[1].rect.getY(), nullptr);
    if (preferred_[1].valid)
    {
        tree.setProperty ("eqPrefDx",   preferred_[1].relToMain.x, nullptr);
        tree.setProperty ("eqPrefDy",   preferred_[1].relToMain.y, nullptr);
        tree.setProperty ("eqPrefSide", (int) preferred_[1].side, nullptr);
    }

    tree.setProperty ("plVisible",  decks_[2].visible, nullptr);
    tree.setProperty ("plShaded",   decks_[2].shaded, nullptr);
    tree.setProperty ("plX",        decks_[2].rect.getX(), nullptr);
    tree.setProperty ("plY",        decks_[2].rect.getY(), nullptr);
    if (preferred_[2].valid)
    {
        tree.setProperty ("plPrefDx",   preferred_[2].relToMain.x, nullptr);
        tree.setProperty ("plPrefDy",   preferred_[2].relToMain.y, nullptr);
        tree.setProperty ("plPrefSide", (int) preferred_[2].side, nullptr);
    }

    return tree;
}

LayoutChange WinampDockLayout::restoreFromValueTree (const juce::ValueTree& state)
{
    draggingDeck_     = DeckId::none;
    resizingPlaylist_ = false;
    clearAutoCollapseRecords();

    const auto prevDecks = decks_;

    // Start from clean classic vertical stack so any missing key falls back gracefully
    resetToDefaultLayout();

    if (! state.isValid())
    {
        LayoutChange out;
        out.changed   = ! statesEqual (prevDecks, decks_);
        out.unionSize = unionSize_;
        return out;
    }

    // Accept either a direct "dockLayout" ValueTree or a parent "state" ValueTree
    juce::ValueTree tree = state;
    if (! tree.hasType ("dockLayout"))
    {
        auto child = state.getChildWithName ("dockLayout");
        if (child.isValid())
        {
            tree = child;
        }
        else
        {
            // Legacy flat state fallback (only showEq / showPl present)
            if (state.hasProperty ("showEq"))
                decks_[1].visible = (bool) state.getProperty ("showEq");
            if (state.hasProperty ("showPl"))
                decks_[2].visible = (bool) state.getProperty ("showPl");

            auto next = decks_;
            enforceInvariantOn (next, DeckId::main);
            decks_ = next;
            normalizeState (decks_, unionSize_);

            LayoutChange out;
            out.changed   = ! statesEqual (prevDecks, decks_);
            out.unionSize = unionSize_;
            return out;
        }
    }

    // Playlist normal dimensions (accept either explicit px or cols/rows)
    if (tree.hasProperty ("plNormalW"))
        playlistNormalWidth_ = quantizePlaylistWidth ((int) tree.getProperty ("plNormalW"), true);
    else if (tree.hasProperty ("plCols"))
        playlistNormalWidth_ = quantizePlaylistWidth (kPlMinWidth + juce::jmax (0, (int) tree.getProperty ("plCols")) * kPlWidthStep, true);

    if (tree.hasProperty ("plNormalH"))
        playlistNormalHeight_ = quantizePlaylistHeight ((int) tree.getProperty ("plNormalH"), true);
    else if (tree.hasProperty ("plRows"))
        playlistNormalHeight_ = quantizePlaylistHeight (kPlMinHeight + juce::jmax (0, (int) tree.getProperty ("plRows")) * kPlHeightStep, true);

    decks_[0].visible = true;
    if (tree.hasProperty ("mainShaded")) decks_[0].shaded  = (bool) tree.getProperty ("mainShaded");
    if (tree.hasProperty ("eqVisible"))  decks_[1].visible = (bool) tree.getProperty ("eqVisible");
    if (tree.hasProperty ("eqShaded"))   decks_[1].shaded  = (bool) tree.getProperty ("eqShaded");
    if (tree.hasProperty ("plVisible"))  decks_[2].visible = (bool) tree.getProperty ("plVisible");
    if (tree.hasProperty ("plShaded"))   decks_[2].shaded  = (bool) tree.getProperty ("plShaded");

    refreshDeckSizes();

    const bool hasCoords = tree.hasProperty ("mainX") || tree.hasProperty ("mainY")
                        || tree.hasProperty ("eqX")   || tree.hasProperty ("eqY")
                        || tree.hasProperty ("plX")   || tree.hasProperty ("plY");

    if (hasCoords)
    {
        if (tree.hasProperty ("mainX")) decks_[0].rect.setX ((int) tree.getProperty ("mainX"));
        if (tree.hasProperty ("mainY")) decks_[0].rect.setY ((int) tree.getProperty ("mainY"));
        if (tree.hasProperty ("eqX"))   decks_[1].rect.setX ((int) tree.getProperty ("eqX"));
        if (tree.hasProperty ("eqY"))   decks_[1].rect.setY ((int) tree.getProperty ("eqY"));
        if (tree.hasProperty ("plX"))   decks_[2].rect.setX ((int) tree.getProperty ("plX"));
        if (tree.hasProperty ("plY"))   decks_[2].rect.setY ((int) tree.getProperty ("plY"));
    }
    else
    {
        // Re-stack cleanly using restored shade states & playlist size
        int y = 0;
        decks_[0].rect.setPosition (0, y);
        y += decks_[0].rect.getHeight();
        if (decks_[1].visible)
        {
            decks_[1].rect.setPosition (0, y);
            y += decks_[1].rect.getHeight();
        }
        decks_[2].rect.setPosition (0, y);
    }

    auto readPref = [&] (int i, const char* dxKey, const char* dyKey, const char* sideKey)
    {
        if (tree.hasProperty (dxKey) && tree.hasProperty (dyKey))
        {
            preferred_[(size_t) i].valid       = true;
            preferred_[(size_t) i].relToMain.x = (int) tree.getProperty (dxKey);
            preferred_[(size_t) i].relToMain.y = (int) tree.getProperty (dyKey);
            const int s = tree.hasProperty (sideKey) ? (int) tree.getProperty (sideKey) : 0;
            preferred_[(size_t) i].side = (s >= (int) DockSide::none && s <= (int) DockSide::top)
                                               ? static_cast<DockSide> (s)
                                               : DockSide::none;
        }
    };
    readPref (1, "eqPrefDx", "eqPrefDy", "eqPrefSide");
    readPref (2, "plPrefDx", "plPrefDy", "plPrefSide");

    enforceInvariantOn (decks_, DeckId::main);
    normalizeState (decks_, unionSize_);

    if (decks_[1].visible) recordPreferredPlacement (DeckId::eq);
    if (decks_[2].visible) recordPreferredPlacement (DeckId::playlist);

    LayoutChange out;
    out.changed   = ! statesEqual (prevDecks, decks_);
    out.unionSize = unionSize_;
    return out;
}

// ============================================================================
// Static Geometry & Invariant Helpers
// ============================================================================
bool WinampDockLayout::isValidConnectedCluster() const noexcept
{
    return isClusterValid (decks_);
}

int WinampDockLayout::quantizePlaylistWidth (int desiredW, bool snapToClassicGrid) noexcept
{
    const int clamped = clampInt (desiredW, kPlMinWidth, kPlMaxWidth);
    if (! snapToClassicGrid)
        return clamped;
    const int steps = (clamped - kPlMinWidth + kPlWidthStep / 2) / kPlWidthStep;
    return clampInt (kPlMinWidth + steps * kPlWidthStep, kPlMinWidth, kPlMaxWidth);
}

int WinampDockLayout::quantizePlaylistHeight (int desiredH, bool snapToClassicGrid) noexcept
{
    const int clamped = clampInt (desiredH, kPlMinHeight, kPlMaxHeight);
    if (! snapToClassicGrid)
        return clamped;
    const int steps = (clamped - kPlMinHeight + kPlHeightStep / 2) / kPlHeightStep;
    return clampInt (kPlMinHeight + steps * kPlHeightStep, kPlMinHeight, kPlMaxHeight);
}

int WinampDockLayout::effectiveMinEdgeOverlap (int lengthA, int lengthB) noexcept
{
    const int minLen = juce::jmin (lengthA, lengthB);
    return juce::jmax (1, juce::jmin (kMinEdgeOverlap, minLen));
}

bool WinampDockLayout::rectsOverlap (juce::Rectangle<int> a, juce::Rectangle<int> b) noexcept
{
    return a.getX() < b.getRight()  && b.getX() < a.getRight()
        && a.getY() < b.getBottom() && b.getY() < a.getBottom();
}

bool WinampDockLayout::rectsShareEdge (juce::Rectangle<int> a, juce::Rectangle<int> b) noexcept
{
    if (rectsOverlap (a, b))
        return false;

    const bool touchHorizontal = (a.getBottom() == b.getY() || b.getBottom() == a.getY());
    if (touchHorizontal)
    {
        const int ovX = overlap1D (a.getX(), a.getRight(), b.getX(), b.getRight());
        if (ovX >= effectiveMinEdgeOverlap (a.getWidth(), b.getWidth()))
            return true;
    }

    const bool touchVertical = (a.getRight() == b.getX() || b.getRight() == a.getX());
    if (touchVertical)
    {
        const int ovY = overlap1D (a.getY(), a.getBottom(), b.getY(), b.getBottom());
        if (ovY >= effectiveMinEdgeOverlap (a.getHeight(), b.getHeight()))
            return true;
    }

    return false;
}

juce::Rectangle<int> WinampDockLayout::toScaledPixelRect (juce::Rectangle<int> logicalRect,
                                                          float scale,
                                                          juce::Point<float> originPx) noexcept
{
    if (logicalRect.isEmpty() || scale <= 0.0f)
        return {};

    const int x0 = (int) std::lround (originPx.x + (float) logicalRect.getX()      * scale);
    const int y0 = (int) std::lround (originPx.y + (float) logicalRect.getY()      * scale);
    const int x1 = (int) std::lround (originPx.x + (float) logicalRect.getRight()  * scale);
    const int y1 = (int) std::lround (originPx.y + (float) logicalRect.getBottom() * scale);
    return { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
}

// ============================================================================
// Private Helpers
// ============================================================================
int WinampDockLayout::deckNormalWidth (DeckId id) const noexcept
{
    switch (id)
    {
        case DeckId::main:     return kMainWidth;
        case DeckId::eq:       return kEqWidth;
        case DeckId::playlist: return playlistNormalWidth_;
        case DeckId::none:
        default:               return 0;
    }
}

int WinampDockLayout::deckNormalHeight (DeckId id) const noexcept
{
    switch (id)
    {
        case DeckId::main:     return kMainHeight;
        case DeckId::eq:       return kEqHeight;
        case DeckId::playlist: return playlistNormalHeight_;
        case DeckId::none:
        default:               return 0;
    }
}

int WinampDockLayout::deckCurrentWidth (DeckId id) const noexcept
{
    return deckNormalWidth (id);
}

int WinampDockLayout::deckCurrentHeight (DeckId id) const noexcept
{
    const int idx = deckIndex (id);
    if (idx < 0)
        return 0;
    return decks_[(size_t) idx].shaded ? kShadeHeight : deckNormalHeight (id);
}

void WinampDockLayout::refreshDeckSizes() noexcept
{
    for (int i = 0; i < kDeckCount; ++i)
    {
        const auto id = static_cast<DeckId> (i);
        decks_[(size_t) i].id = id;
        decks_[(size_t) i].rect.setSize (deckCurrentWidth (id), deckCurrentHeight (id));
    }
}

void WinampDockLayout::recordPreferredPlacement (DeckId deck) noexcept
{
    const int idx = deckIndex (deck);
    if (idx <= 0 || ! decks_[(size_t) idx].visible)
        return;

    const auto mainRect = decks_[0].rect;
    const auto dRect    = decks_[(size_t) idx].rect;

    preferred_[(size_t) idx].valid     = true;
    preferred_[(size_t) idx].relToMain = dRect.getPosition() - mainRect.getPosition();
    preferred_[(size_t) idx].side      = classifySideRelativeTo (dRect, mainRect);
}

void WinampDockLayout::clearAutoCollapseRecords() noexcept
{
    for (auto& rec : autoCollapsedBy_)
        rec = {};
}

bool WinampDockLayout::isClusterValid (const std::array<DeckState, kDeckCount>& state) noexcept
{
    if (! state[0].visible)
        return false;

    // 1. Pairwise non-overlap & valid positive dimensions
    int visibleCount = 0;
    for (int i = 0; i < kDeckCount; ++i)
    {
        if (! state[(size_t) i].visible)
            continue;
        if (state[(size_t) i].rect.getWidth() <= 0 || state[(size_t) i].rect.getHeight() <= 0)
            return false;
        ++visibleCount;
        for (int j = i + 1; j < kDeckCount; ++j)
        {
            if (! state[(size_t) j].visible)
                continue;
            if (rectsOverlap (state[(size_t) i].rect, state[(size_t) j].rect))
                return false;
        }
    }

    if (visibleCount <= 1)
        return true;

    // 2. BFS from Main over edge-contact graph must reach every visible deck
    std::array<bool, kDeckCount> visited {};
    visited[0] = true;
    int visitedCount = 1;

    bool progressed = true;
    while (progressed)
    {
        progressed = false;
        for (int i = 0; i < kDeckCount; ++i)
        {
            if (! state[(size_t) i].visible || visited[(size_t) i])
                continue;
            for (int j = 0; j < kDeckCount; ++j)
            {
                if (visited[(size_t) j] && rectsShareEdge (state[(size_t) i].rect, state[(size_t) j].rect))
                {
                    visited[(size_t) i] = true;
                    ++visitedCount;
                    progressed = true;
                    break;
                }
            }
        }
    }

    return visitedCount == visibleCount;
}

void WinampDockLayout::enforceInvariantOn (std::array<DeckState, kDeckCount>& state,
                                           DeckId priorityAnchor) noexcept
{
    state[0].visible = true;
    if (isClusterValid (state))
        return;

    int anchorIdx = deckIndex (priorityAnchor);
    if (anchorIdx < 0 || ! state[(size_t) anchorIdx].visible)
        anchorIdx = 0;

    AnchorInfo placed[kDeckCount];
    int placedCount = 0;
    placed[placedCount++] = { state[(size_t) anchorIdx].id, state[(size_t) anchorIdx].rect };

    // Gather remaining visible deck indices
    int rem[2] = { -1, -1 };
    int remCount = 0;
    for (int i = 0; i < kDeckCount; ++i)
        if (i != anchorIdx && state[(size_t) i].visible)
            rem[remCount++] = i;

    // Order remaining decks: prefer placing a deck that is ALREADY validly docked to anchor first
    if (remCount == 2)
    {
        const auto aRect = placed[0].rect;
        const bool r0Valid = rectsShareEdge (state[(size_t) rem[0]].rect, aRect)
                          && ! rectsOverlap (state[(size_t) rem[0]].rect, aRect);
        const bool r1Valid = rectsShareEdge (state[(size_t) rem[1]].rect, aRect)
                          && ! rectsOverlap (state[(size_t) rem[1]].rect, aRect);

        if (! r0Valid && r1Valid)
        {
            std::swap (rem[0], rem[1]);
        }
        else if (! r0Valid && ! r1Valid)
        {
            // Prefer Main first if anchor wasn't Main, else closer deck to anchor
            if (rem[1] == 0)
            {
                std::swap (rem[0], rem[1]);
            }
            else if (rem[0] != 0)
            {
                const auto cA = aRect.getCentre();
                const auto d0 = state[(size_t) rem[0]].rect.getCentre().getDistanceSquaredFrom (cA);
                const auto d1 = state[(size_t) rem[1]].rect.getCentre().getDistanceSquaredFrom (cA);
                if (d1 < d0)
                    std::swap (rem[0], rem[1]);
            }
        }
    }

    for (int r = 0; r < remCount; ++r)
    {
        const int di = rem[r];
        auto& dRect = state[(size_t) di].rect;

        if (! overlapsAny (dRect, placed, placedCount) && touchesAny (dRect, placed, placedCount))
        {
            placed[placedCount++] = { state[(size_t) di].id, dRect };
            continue;
        }

        const auto proj = projectOntoAnchors ({ dRect.getWidth(), dRect.getHeight() },
                                              dRect.getPosition(),
                                              placed, placedCount, true);
        if (proj.found)
        {
            dRect.setPosition (proj.pos);
        }
        else
        {
            // Mathematically unreachable for 1-2 rects, but keep an absolute fail-safe:
            // stack directly beneath the bottom-most placed deck.
            int maxBottom = placed[0].rect.getBottom();
            int bottomX   = placed[0].rect.getX();
            for (int p = 1; p < placedCount; ++p)
            {
                if (placed[p].rect.getBottom() > maxBottom)
                {
                    maxBottom = placed[p].rect.getBottom();
                    bottomX   = placed[p].rect.getX();
                }
            }
            dRect.setPosition (bottomX, maxBottom);
        }

        placed[placedCount++] = { state[(size_t) di].id, dRect };
    }
}

juce::Point<int> WinampDockLayout::normalizeState (std::array<DeckState, kDeckCount>& state,
                                                   juce::Point<int>& outUnionSize) noexcept
{
    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();

    for (const auto& d : state)
    {
        if (! d.visible)
            continue;
        minX = juce::jmin (minX, d.rect.getX());
        minY = juce::jmin (minY, d.rect.getY());
        maxX = juce::jmax (maxX, d.rect.getRight());
        maxY = juce::jmax (maxY, d.rect.getBottom());
    }

    if (minX > maxX || minY > maxY)
    {
        outUnionSize = { kMainWidth, kMainHeight };
        return { 0, 0 };
    }

    if (minX != 0 || minY != 0)
    {
        for (auto& d : state)
            d.rect.translate (-minX, -minY);
    }

    outUnionSize = { maxX - minX, maxY - minY };
    return { minX, minY };
}

LayoutChange WinampDockLayout::commitState (const std::array<DeckState, kDeckCount>& unnormalizedNext,
                                            bool useDragSessionAnchor) noexcept
{
    auto normalized = unnormalizedNext;
    juce::Point<int> newUnionSize { kMainWidth, kMainHeight };
    const auto preNormMin = normalizeState (normalized, newUnionSize);

    LayoutChange out;
    out.unionSize = newUnionSize;

    if (useDragSessionAnchor)
    {
        out.cumulativeOriginDelta = preNormMin;
        out.originDelta           = preNormMin - sessionPrevOrigin_;
        sessionPrevOrigin_        = preNormMin;
    }
    else
    {
        out.originDelta           = preNormMin;
        out.cumulativeOriginDelta = preNormMin;
    }

    const bool decksChanged  = ! statesEqual (decks_, normalized);
    const bool unionChanged  = (unionSize_ != newUnionSize);
    const bool originChanged = (out.originDelta.x != 0 || out.originDelta.y != 0);
    out.changed = decksChanged || unionChanged || originChanged;

    decks_     = normalized;
    unionSize_ = newUnionSize;
    return out;
}

} // namespace y2k::winamp
