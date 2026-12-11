#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WinampSkin.h"

#include <array>
#include <cstdint>

namespace y2k::winamp
{

// ============================================================================
// Classic Winamp 2.x Magnetic Docking Constants (1x logical coordinates)
// ============================================================================
inline constexpr int kShadeHeight    = 14;
inline constexpr int kPlMinWidth     = kPlWidth;                               // 275
inline constexpr int kPlWidthStep    = 25;                                     // pledit.bmp horizontal tile width
inline constexpr int kPlHeightStep   = 29;                                     // pledit.bmp vertical tile height
inline constexpr int kPlMaxWidth     = kPlMinWidth  + kPlWidthStep  * 30;      // 1025
inline constexpr int kPlMaxHeight    = kPlMinHeight + kPlHeightStep * 30;      // 986
inline constexpr int kMinEdgeOverlap = 28;                                     // min shared edge contact (normal decks)
inline constexpr int kMagneticDetent = 15;                                     // Webamp SNAP_DISTANCE (logical px)

// ============================================================================
// Sub-deck identifiers & state
// ============================================================================
enum class DeckId : int
{
    none     = -1,
    main     = 0,
    eq       = 1,
    playlist = 2,
    cover    = 3
};

inline constexpr int kDeckCount = 4;

constexpr int deckIndex (DeckId id) noexcept
{
    return (id == DeckId::main || id == DeckId::eq || id == DeckId::playlist || id == DeckId::cover)
               ? static_cast<int> (id)
               : -1;
}

enum class DockSide : int
{
    none   = 0,
    bottom = 1,
    right  = 2,
    left   = 3,
    top    = 4
};

struct DeckState
{
    DeckId               id      = DeckId::main;
    bool                 visible = true;
    bool                 shaded  = false;
    juce::Rectangle<int> rect;   // Normalized logical bounds (cluster top-left == (0, 0))
};

// ============================================================================
// LayoutChange
//   Returned by every mutating layout call so WinampModule can resize/reposition
//   itself on ModuleWorkspace or FloatingModuleWindow with zero visual jump:
//     - Incremental: newTopLeft = oldTopLeft + round (originDelta * scale)
//     - Cumulative (during an active drag/resize session, zero rounding drift):
//       newTopLeft = dragStartTopLeft + round (cumulativeOriginDelta * scale)
// ============================================================================
struct LayoutChange
{
    bool             changed               = false;
    juce::Point<int> unionSize             { kMainWidth, kMainHeight + kEqHeight + kPlMinHeight };
    juce::Point<int> originDelta           { 0, 0 };
    juce::Point<int> cumulativeOriginDelta { 0, 0 };
};

// ============================================================================
// WinampDockLayout
//   Pure C++ Webamp-inspired magnetic docking & connected-graph layout engine
//   for the 3 Winamp sub-decks (Main, EQ, Playlist).
//
//   STRICT INVARIANT (maintained after EVERY operation):
//     1. Main is always visible (closing Main closes the WinampModule itself).
//     2. No two visible sub-decks ever overlap in interior area.
//     3. Visible sub-decks ALWAYS form ONE single edge-connected cluster:
//        every visible deck shares a flush edge with at least one other visible
//        deck with overlap >= min(kMinEdgeOverlap, min(lenA, lenB)) logical px
//        (28 px for normal decks; full 14 px when docked side-by-side with a
//        shaded deck).
//     4. Stored visible deck rects are always tightly normalized so the union
//        bounding box top-left is (0, 0).
// ============================================================================
class WinampDockLayout
{
public:
    WinampDockLayout() noexcept;

    // Reset to classic Winamp vertical stack: Main(0,0), EQ(0,116), Playlist(0,232)
    LayoutChange resetToDefaultLayout() noexcept;

    // ---- Queries ----
    const DeckState& getDeck (DeckId id) const noexcept;
    const std::array<DeckState, kDeckCount>& getDecks() const noexcept { return decks_; }

    // Returns empty rect if deck is hidden or DeckId::none
    juce::Rectangle<int> getDeckBounds (DeckId id) const noexcept;
    bool isDeckVisible (DeckId id) const noexcept;
    bool isDeckShaded  (DeckId id) const noexcept;
    int  getVisibleDeckCount() const noexcept;

    int getPlaylistNormalWidth()  const noexcept { return playlistNormalWidth_; }
    int getPlaylistNormalHeight() const noexcept { return playlistNormalHeight_; }
    int getPlaylistCols()         const noexcept { return (playlistNormalWidth_  - kPlMinWidth)  / kPlWidthStep; }
    int getPlaylistRows()         const noexcept { return (playlistNormalHeight_ - kPlMinHeight) / kPlHeightStep; }

    // ---- Union Bounds & Normalization ----
    // Normalizes visible cluster top-left to (0, 0) and returns tight union size
    // plus any origin shift delta (in logical 1x units).
    LayoutChange computeUnionBounds() noexcept;
    juce::Rectangle<int> getUnionBounds() const noexcept { return { 0, 0, unionSize_.x, unionSize_.y }; }
    juce::Point<int>     getUnionSize()   const noexcept { return unionSize_; }

    // ---- Hit-Testing (for exact L-shape transparent click-through) ----
    DeckId hitTestDeck (juce::Point<float> logicalPoint) const noexcept;
    DeckId hitTestDeck (juce::Point<int>   logicalPoint) const noexcept;
    bool   isPointInsideAnyDeck (juce::Point<float> logicalPoint) const noexcept;
    bool   isPointInsideAnyDeck (juce::Point<int>   logicalPoint) const noexcept;

    // ---- Interactive Deck Dragging ----
    // Dragging Main moves the entire connected cluster as one unit (returned in originDelta).
    // Dragging EQ or Playlist magnetically slides/snaps around the remaining connected cluster
    // while strictly preserving connectivity (including auto-collapsing/re-opening a bridge deck).
    // Pass totalLogicalDelta relative to the drag-start mouse position in workspace logical units.
    void         beginDeckDrag  (DeckId deck) noexcept;
    LayoutChange updateDeckDrag (juce::Point<int> totalLogicalDelta) noexcept;
    void         endDeckDrag() noexcept;

    bool   isDraggingDeck()  const noexcept { return draggingDeck_ != DeckId::none; }
    DeckId getDraggingDeck() const noexcept { return draggingDeck_; }

    // ---- Interactive & Programmatic Playlist Resizing ----
    // Bottom-right / right / bottom resize of Playlist; pushes or pulls adjacent
    // docked decks cleanly along the moving edge while keeping magnetic contact.
    void         beginPlaylistResize() noexcept;
    LayoutChange updatePlaylistResize (juce::Point<int> totalLogicalDelta,
                                       bool snapToClassicGrid = true) noexcept;
    void         endPlaylistResize() noexcept;
    bool         isResizingPlaylist() const noexcept { return resizingPlaylist_; }

    LayoutChange setPlaylistSize     (int desiredWidth, int desiredHeight,
                                      bool snapToClassicGrid = true) noexcept;
    LayoutChange setPlaylistGridSize (int cols, int rows) noexcept;

    // ---- Visibility & Shade Mode ----
    // Main cannot be hidden via setDeckVisible (returns changed = false).
    LayoutChange setDeckVisible    (DeckId deck, bool visible) noexcept;
    LayoutChange toggleDeckVisible (DeckId deck) noexcept;

    LayoutChange setDeckShaded     (DeckId deck, bool shaded) noexcept;
    LayoutChange toggleDeckShaded  (DeckId deck) noexcept;

    // ---- Fail-Safe Invariant Repair & Persistence ----
    LayoutChange    repairInvariant() noexcept;
    juce::ValueTree saveToValueTree() const;
    LayoutChange    restoreFromValueTree (const juce::ValueTree& state);

    // ---- Static Geometry & Invariant Helpers ----
    bool isValidConnectedCluster() const noexcept;

    static int  quantizePlaylistWidth   (int desiredW, bool snapToClassicGrid = true) noexcept;
    static int  quantizePlaylistHeight  (int desiredH, bool snapToClassicGrid = true) noexcept;
    static int  effectiveMinEdgeOverlap (int lengthA, int lengthB) noexcept;
    static bool rectsOverlap            (juce::Rectangle<int> a, juce::Rectangle<int> b) noexcept;
    static bool rectsShareEdge          (juce::Rectangle<int> a, juce::Rectangle<int> b) noexcept;

    // Seam-free integer pixel rect from shared logical edges (prevents 1px cracks at 125%/150% scale)
    static juce::Rectangle<int> toScaledPixelRect (juce::Rectangle<int> logicalRect,
                                                   float scale,
                                                   juce::Point<float> originPx = { 0.0f, 0.0f }) noexcept;

private:
    struct PreferredPlacement
    {
        bool             valid     = false;
        juce::Point<int> relToMain { 0, 0 };
        DockSide         side      = DockSide::none;
    };

    struct AutoCollapseEntry
    {
        DeckId           deck          = DeckId::none;
        juce::Point<int> prevRelToMain { 0, 0 };
    };

    struct AutoCollapseRecord
    {
        bool                                         active          = false;
        int                                          count           = 0;
        std::array<AutoCollapseEntry, kDeckCount>    collapsed       {};
        juce::Point<int>                             closedRelToMain { 0, 0 };
    };

    int deckNormalWidth   (DeckId id) const noexcept;
    int deckNormalHeight  (DeckId id) const noexcept;
    int deckCurrentWidth  (DeckId id) const noexcept;
    int deckCurrentHeight (DeckId id) const noexcept;

    void refreshDeckSizes() noexcept;
    void recordPreferredPlacement (DeckId deck) noexcept;
    void clearAutoCollapseRecords() noexcept;

    // Core geometric primitives on arbitrary rect snapshots
    static bool isClusterValid     (const std::array<DeckState, kDeckCount>& state) noexcept;
    static void enforceInvariantOn (std::array<DeckState, kDeckCount>& state,
                                    DeckId priorityAnchor) noexcept;

    // Apply playlist resize from an arbitrary base snapshot
    static void applyPlaylistResizeFrom (const std::array<DeckState, kDeckCount>& baseState,
                                         int newW, int newH,
                                         bool anchorMainIfOpposite,
                                         std::array<DeckState, kDeckCount>& outState) noexcept;

    // Normalize state in-place so visible union top-left == (0, 0).
    // Returns { minX, minY } of visible decks BEFORE normalization (i.e. origin shift).
    static juce::Point<int> normalizeState (std::array<DeckState, kDeckCount>& state,
                                            juce::Point<int>& outUnionSize) noexcept;

    LayoutChange commitState (const std::array<DeckState, kDeckCount>& unnormalizedNext,
                              bool useDragSessionAnchor) noexcept;

    std::array<DeckState, kDeckCount>          decks_ {};
    std::array<PreferredPlacement, kDeckCount> preferred_ {};
    std::array<AutoCollapseRecord, kDeckCount> autoCollapsedBy_ {};

    int              playlistNormalWidth_  = kPlMinWidth;
    int              playlistNormalHeight_ = kPlMinHeight;
    juce::Point<int> unionSize_            { kMainWidth, kMainHeight + kEqHeight + kPlMinHeight };

    // Active drag / resize session snapshot (all evaluations are stateless from start snapshot)
    DeckId                            draggingDeck_          = DeckId::none;
    bool                              resizingPlaylist_      = false;
    std::array<DeckState, kDeckCount> sessionStartDecks_     {};
    int                               sessionStartPlNormalW_ = kPlMinWidth;
    int                               sessionStartPlNormalH_ = kPlMinHeight;
    juce::Point<int>                  sessionPrevOrigin_     { 0, 0 };

    // Corner-jitter hysteresis during interactive deck drag
    DeckId   lastSnapAnchor_ = DeckId::none;
    DockSide lastSnapSide_   = DockSide::none;
};

} // namespace y2k::winamp
