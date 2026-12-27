#pragma once

// ==========================================================
// source/ui/PresetAccordionPopup.h
//   Single-Expand Accordion Preset Popup
//   - Shared geometry across glass, metal, desktop and the original flat skins
//   - Top utility strip (Quick Setup Wizard, OBS Capture Help, Local Save/Load,
//     Steam Workshop Share/Download)
//   - Below separator: ALL preset groups collapsed (▸) by default
//   - Strict Single-Expand Rule: at most 1 group open (▾) at a time; clicking
//     another group collapses the previous one and opens the new one; clicking
//     an open group collapses it.
//   - Full mouse + keyboard navigation (Up / Down / Enter / Space / Esc)
//   - Pure C++ PresetAccordionState unit-testable without OS peers
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/SingleMonitorPopupGuard.h"

#include <functional>
#include <vector>

namespace y2k::ui
{

namespace preset_popup
{
    using popup_guard::toLogical;

    struct Slot
    {
        juce::Rectangle<int> bounds;
        bool opensUp = false;

        juce::Rectangle<int> forHeight (int height) const noexcept
        {
            // Keep the upper edge stationary while the user clicks through groups.
            return opensUp ? bounds : bounds.withHeight (juce::jmin (height, bounds.getHeight()));
        }
    };

    Slot chooseSlot (juce::Rectangle<int> anchor, juce::Rectangle<int> workArea,
                     int width, int desiredHeight) noexcept;
}

enum class PresetAccordionIcon : int
{
    none = 0,
    restorePrevious,
    shareCard,
    exportVideo,
    quickWizard,
    obsGuide,
    saveLocal,
    loadLocal,
    workshopShare,
    workshopDownload,
    copyCode,
    pasteCode,
    grpEveryday,
    grpMixing,
    grpVertical,
    grpVisuals,
    grpFullscreen,
    grpStick,
    backdropMode,
    backdropNormal,
    backdropGreen,
    backdropTransparent,
    backdropClickThrough,
    backdropWallpaper,
    backdropOptions,
    addModule,
    fillCanvas,
    clearCanvas
};

struct PresetWireframeTile
{
    float        x0 = 0.0f;
    float        y0 = 0.0f;
    float        x1 = 1.0f;
    float        y1 = 1.0f;
    juce::String shortTag;
    bool         isPrimary = false;
};

struct PresetAccordionItem
{
    int                              id            = 0;
    juce::String                     label;
    bool                             active        = false;
    bool                             enabled       = true;
    PresetAccordionIcon              icon          = PresetAccordionIcon::none;
    juce::String                     searchKeywords;
    juce::String                     moduleSummary;
    juce::String                     formFactorTag;
    float                            previewAspect = 1.65f;
    std::vector<PresetWireframeTile> wireframeTiles;
};

void populateBuiltInPresetAccordionMetadata (int presetId, PresetAccordionItem& outItem);

struct PresetAccordionGroup
{
    juce::String                     title;
    std::vector<PresetAccordionItem> items;
    PresetAccordionIcon              icon = PresetAccordionIcon::none;
};

struct PresetAccordionVisibleRow
{
    enum class Kind
    {
        utilityItem = 0,
        backdropHeader,
        backdropItem,
        groupHeader,
        presetItem
    };

    Kind                kind           = Kind::utilityItem;
    int                 groupIndex     = -1;
    int                 itemIndex      = -1;
    int                 actionId       = 0;
    juce::String        label;
    juce::String        badgeTag;
    int                 childCount     = 0;
    bool                expanded       = false;
    bool                active         = false;
    bool                hasActiveChild = false;
    bool                enabled        = true;
    PresetAccordionIcon icon           = PresetAccordionIcon::none;
};

// ==========================================================
// Pure C++ Single-Expand Accordion State Machine (100% unit-testable)
// ==========================================================
struct PresetAccordionState
{
    std::vector<PresetAccordionItem>  utilityItems;
    juce::String                      backdropGroupTitle;
    std::vector<PresetAccordionItem>  backdropItems;
    PresetAccordionItem               backdropSearchLink; // standalone title-bar shortcut, search only
    bool                              backdropExpanded   = false;
    std::vector<PresetAccordionGroup> groups;
    int                               expandedGroupIndex = -1; // -1 == all collapsed (default)
    int                               focusedRowIndex    = -1;
    juce::String                      searchQuery;
    int                               repeatActionId     = 0;

    void toggleBackdrop() noexcept
    {
        if (! backdropItems.empty())
            backdropExpanded = ! backdropExpanded;
    }

    void setSearchQuery (const juce::String& q)
    {
        const auto trimmed = q.trim();
        if (searchQuery == trimmed)
            return;
        searchQuery = trimmed;
        if (searchQuery.isNotEmpty())
        {
            focusedRowIndex = -1;
            const auto rows = buildVisibleRows();
            for (int i = 0; i < (int) rows.size(); ++i)
            {
                if (rows[(size_t) i].enabled && rows[(size_t) i].actionId > 0)
                {
                    focusedRowIndex = i;
                    break;
                }
            }
        }
        else
        {
            focusedRowIndex = -1;
        }
    }

    static bool itemMatchesQueryTokens (const PresetAccordionItem& it,
                                        const juce::String& groupTitle,
                                        const juce::StringArray& tokens)
    {
        if (tokens.isEmpty())
            return true;
        const juce::String haystack = (it.label + " " + groupTitle + " "
                                       + it.searchKeywords + " " + it.moduleSummary + " "
                                       + it.formFactorTag).toLowerCase();
        for (const auto& tok : tokens)
        {
            if (tok.isNotEmpty() && ! haystack.contains (tok))
                return false;
        }
        return true;
    }

    // Strict Single-Expand invariant: at most 1 group open at any time.
    void toggleGroup (int groupIndex) noexcept
    {
        if (groupIndex < 0 || groupIndex >= (int) groups.size())
            return;
        if (expandedGroupIndex == groupIndex)
            expandedGroupIndex = -1;
        else
            expandedGroupIndex = groupIndex;
    }

    void collapseAll() noexcept
    {
        expandedGroupIndex = -1;
    }

    int getOpenGroupCount() const noexcept
    {
        return (expandedGroupIndex >= 0 && expandedGroupIndex < (int) groups.size()) ? 1 : 0;
    }

    bool isGroupExpanded (int groupIndex) const noexcept
    {
        return groupIndex >= 0 && groupIndex == expandedGroupIndex
            && groupIndex < (int) groups.size();
    }

    std::vector<PresetAccordionVisibleRow> buildVisibleRows() const
    {
        std::vector<PresetAccordionVisibleRow> rows;
        const auto trimmedQuery = searchQuery.trim();
        if (trimmedQuery.isNotEmpty())
        {
            juce::StringArray tokens;
            tokens.addTokens (trimmedQuery.toLowerCase(), " \t,+/", "");
            tokens.removeEmptyStrings (true);

            if (backdropSearchLink.id > 0 && itemMatchesQueryTokens (backdropSearchLink, {}, tokens))
            {
                PresetAccordionVisibleRow link;
                link.kind = PresetAccordionVisibleRow::Kind::presetItem;
                link.actionId = backdropSearchLink.id;
                link.label = backdropSearchLink.label;
                link.icon = backdropSearchLink.icon;
                link.enabled = backdropSearchLink.enabled;
                rows.push_back (std::move (link));
            }
            for (int i = 0; i < (int) backdropItems.size(); ++i)
            {
                const auto& it = backdropItems[(size_t) i];
                if (! itemMatchesQueryTokens (it, backdropGroupTitle, tokens))
                    continue;

                PresetAccordionVisibleRow br;
                br.kind      = PresetAccordionVisibleRow::Kind::presetItem;
                br.itemIndex = i;
                br.actionId  = it.id;
                br.label     = it.label;
                br.badgeTag  = backdropGroupTitle;
                br.active    = it.active;
                br.enabled   = it.enabled;
                br.icon      = (it.icon != PresetAccordionIcon::none) ? it.icon : PresetAccordionIcon::backdropMode;
                rows.push_back (std::move (br));
            }

            for (int g = 0; g < (int) groups.size(); ++g)
            {
                const auto& grp = groups[(size_t) g];
                for (int i = 0; i < (int) grp.items.size(); ++i)
                {
                    const auto& it = grp.items[(size_t) i];
                    if (! itemMatchesQueryTokens (it, grp.title, tokens))
                        continue;

                    PresetAccordionVisibleRow pr;
                    pr.kind       = PresetAccordionVisibleRow::Kind::presetItem;
                    pr.groupIndex = g;
                    pr.itemIndex  = i;
                    pr.actionId   = it.id;
                    pr.label      = it.label;
                    pr.badgeTag   = it.formFactorTag;
                    pr.active     = it.active;
                    pr.enabled    = it.enabled;
                    pr.icon       = (it.icon != PresetAccordionIcon::none) ? it.icon : grp.icon;
                    rows.push_back (std::move (pr));
                }
            }

            if (rows.empty())
            {
                PresetAccordionVisibleRow emptyRow;
                emptyRow.kind     = PresetAccordionVisibleRow::Kind::presetItem;
                emptyRow.actionId = 0;
                emptyRow.label    = ""; // filled with localized hint by popup painter
                emptyRow.enabled  = false;
                rows.push_back (std::move (emptyRow));
            }
            return rows;
        }

        rows.reserve (utilityItems.size() + groups.size() + 8);

        for (int i = 0; i < (int) utilityItems.size(); ++i)
        {
            const auto& u = utilityItems[(size_t) i];
            PresetAccordionVisibleRow r;
            r.kind      = PresetAccordionVisibleRow::Kind::utilityItem;
            r.itemIndex = i;
            r.actionId  = u.id;
            r.label     = u.label;
            r.active    = u.active;
            r.enabled   = u.enabled;
            r.icon      = u.icon;
            rows.push_back (std::move (r));
        }

        if (! backdropItems.empty())
        {
            juce::String activeBackdropLabel;
            bool nonDefaultBackdrop = false;
            for (int i = 0; i < (int) backdropItems.size(); ++i)
            {
                if (backdropItems[(size_t) i].active)
                {
                    activeBackdropLabel = backdropItems[(size_t) i].label;
                    nonDefaultBackdrop  = (i > 0);
                    break;
                }
            }

            PresetAccordionVisibleRow bh;
            bh.kind           = PresetAccordionVisibleRow::Kind::backdropHeader;
            bh.label          = backdropGroupTitle;
            bh.badgeTag       = activeBackdropLabel;
            bh.childCount     = (int) backdropItems.size();
            bh.expanded       = backdropExpanded;
            bh.hasActiveChild = nonDefaultBackdrop;
            bh.enabled        = true;
            bh.icon           = PresetAccordionIcon::backdropMode;
            rows.push_back (std::move (bh));

            if (backdropExpanded)
            {
                for (int i = 0; i < (int) backdropItems.size(); ++i)
                {
                    const auto& it = backdropItems[(size_t) i];
                    PresetAccordionVisibleRow bi;
                    bi.kind      = PresetAccordionVisibleRow::Kind::backdropItem;
                    bi.itemIndex = i;
                    bi.actionId  = it.id;
                    bi.label     = it.label;
                    bi.badgeTag  = it.formFactorTag;
                    bi.active    = it.active;
                    bi.enabled   = it.enabled;
                    bi.icon      = it.icon;
                    rows.push_back (std::move (bi));
                }
            }
        }

        for (int g = 0; g < (int) groups.size(); ++g)
        {
            const auto& grp = groups[(size_t) g];
            const bool open = (g == expandedGroupIndex);
            bool anyActiveChild = false;
            for (const auto& it : grp.items)
            {
                if (it.active)
                {
                    anyActiveChild = true;
                    break;
                }
            }

            PresetAccordionVisibleRow hdr;
            hdr.kind           = PresetAccordionVisibleRow::Kind::groupHeader;
            hdr.groupIndex     = g;
            hdr.label          = grp.title;
            hdr.childCount     = (int) grp.items.size();
            hdr.expanded       = open;
            hdr.hasActiveChild = anyActiveChild;
            hdr.enabled        = ! grp.items.empty();
            hdr.icon           = grp.icon;
            rows.push_back (std::move (hdr));

            if (open)
            {
                for (int i = 0; i < (int) grp.items.size(); ++i)
                {
                    const auto& it = grp.items[(size_t) i];
                    PresetAccordionVisibleRow pr;
                    pr.kind       = PresetAccordionVisibleRow::Kind::presetItem;
                    pr.groupIndex = g;
                    pr.itemIndex  = i;
                    pr.actionId   = it.id;
                    pr.label      = it.label;
                    pr.badgeTag   = it.formFactorTag;
                    pr.active     = it.active;
                    pr.enabled    = it.enabled;
                    pr.icon       = it.icon;
                    rows.push_back (std::move (pr));
                }
            }
        }
        return rows;
    }

    // Moves keyboard focus vertically over visible rows (skipping disabled rows).
    void moveFocus (int delta)
    {
        const auto rows = buildVisibleRows();
        const int n = (int) rows.size();
        if (n <= 0)
        {
            focusedRowIndex = -1;
            return;
        }

        int cur = focusedRowIndex;
        if (cur < 0 || cur >= n)
            cur = (delta >= 0) ? -1 : n;

        for (int step = 0; step < n; ++step)
        {
            cur = (cur + (delta >= 0 ? 1 : -1) + n) % n;
            if (rows[(size_t) cur].enabled)
            {
                focusedRowIndex = cur;
                return;
            }
        }
    }

    // Activates focused row: returns chosen actionId (>0) if a utility/preset item was triggered,
    // or 0 if a group header was toggled (or nothing focused).
    int activateFocusedRow()
    {
        const auto rows = buildVisibleRows();
        if (focusedRowIndex < 0 || focusedRowIndex >= (int) rows.size())
            return 0;

        const auto& r = rows[(size_t) focusedRowIndex];
        if (! r.enabled)
            return 0;

        if (r.kind == PresetAccordionVisibleRow::Kind::backdropHeader)
        {
            toggleBackdrop();
            const auto after = buildVisibleRows();
            for (int i = 0; i < (int) after.size(); ++i)
            {
                if (after[(size_t) i].kind == PresetAccordionVisibleRow::Kind::backdropHeader)
                {
                    focusedRowIndex = i;
                    break;
                }
            }
            return 0;
        }

        if (r.kind == PresetAccordionVisibleRow::Kind::groupHeader)
        {
            const int gIdx = r.groupIndex;
            toggleGroup (gIdx);
            // Keep focus cleanly anchored on the toggled group header
            const auto after = buildVisibleRows();
            for (int i = 0; i < (int) after.size(); ++i)
            {
                if (after[(size_t) i].kind == PresetAccordionVisibleRow::Kind::groupHeader
                    && after[(size_t) i].groupIndex == gIdx)
                {
                    focusedRowIndex = i;
                    break;
                }
            }
            return 0;
        }

        return r.actionId;
    }
};

// ==========================================================
// PresetAccordionPopup Component (Desktop Popup OR Embedded Test/Snapshot View)
// ==========================================================
class PresetAccordionPopup final : public juce::Component
{
public:
    PresetAccordionPopup (PresetAccordionState initialState,
                          std::function<void (int actionId)> onActionSelected,
                          std::function<void()> onDismissed = nullptr);
    ~PresetAccordionPopup() override;

    // Show as a crisp frameless top-level desktop popup anchored to anchorScreenRect
    void showAtScreenAnchor (juce::Rectangle<int> anchorScreenRect,
                             juce::Component* referenceComponent = nullptr);

    void dismiss();
    bool isDismissed() const noexcept     { return dismissed_; }
    bool isDesktopPopup() const noexcept  { return desktopPopup_; }

    // Direct state & geometry access (for deterministic screenshots & unit tests)
    PresetAccordionState&       getState() noexcept       { return state_; }
    const PresetAccordionState& getState() const noexcept { return state_; }
    void                        toggleGroupAt (int groupIndex);
    void                        toggleBackdropSection();
    void                        setSearchQueryText (const juce::String& query);
    void                        reflectRandomFill (int undoId, const juce::String& undoLabel);
    juce::Rectangle<int>        getUtilityBoundsForTest (PresetAccordionIcon icon) const noexcept;
    juce::Rectangle<int>        getSearchBoxBoundsForTest() const noexcept { return searchBarBounds_; }
    juce::Point<int>            computeIdealSize() const noexcept;

    // Test seams: local row bounds (scroll-adjusted) + the dedicated outside-click Desktop listener
    juce::Rectangle<int> getGroupHeaderBoundsForTest (int groupIndex) const noexcept;
    juce::Rectangle<int> getPresetItemBoundsForTest (int groupIndex, int itemIndex) const noexcept;
    juce::Rectangle<int> getBackdropHeaderBoundsForTest() const noexcept;
    juce::Rectangle<int> getBackdropOptionsRowBoundsForTest() const noexcept;
    bool                 isBackdropOptionsFlyoutVisibleForTest() const noexcept;
    juce::Component*     getBackdropOptionsFlyoutComponentForTest() const noexcept;
    void                 simulateHoverAtPopupPointForTest (juce::Point<int> popupPt);
    juce::Image          renderWireframePreviewForTest (const PresetAccordionItem& item) const;
    juce::MouseListener& getOutsideClickListenerForTest() noexcept { return outsideClickListener_; }
    bool                 hasSearchEditorFocusForTest() const noexcept;
    juce::String         getSearchEditorTextForTest() const;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed (const juce::KeyPress& key) override;
    void focusLost (FocusChangeType cause) override;

private:
    struct RowLayout
    {
        PresetAccordionVisibleRow row;
        juce::Rectangle<int>      bounds;
        bool                      inStickyHeader = false;
    };

    struct HeaderUtilCell
    {
        PresetAccordionItem  item;
        int                  utilIndex = -1;
        juce::Rectangle<int> bounds;
        bool                 paired    = false;
    };

    // Dedicated Desktop-wide outside-click listener.
    //   NEVER register the popup itself via Desktop::addGlobalMouseListener (this): JUCE's
    //   Component::internalMouseUp() calls this->mouseUp() AND then every global listener's
    //   mouseUp() with the SAME event, which double-toggled the clicked group (expand -> collapse).
    //   This listener only reacts to mouseDown OUTSIDE the popup and never handles mouseUp.
    class OutsideClickDismissListener final : public juce::MouseListener
    {
    public:
        explicit OutsideClickDismissListener (PresetAccordionPopup& owner) noexcept : owner_ (owner) {}
        void mouseDown (const juce::MouseEvent& e) override;

    private:
        PresetAccordionPopup& owner_;
    };

    int  layoutTools (int innerX, int y, int innerW);
    void paintTools (juce::Graphics&);
    void rebuildRowLayouts();
    void updatePopupDesktopBounds();
    bool rowInView (int rowIndex) const noexcept;
    void listScrolled();
    void updateHoverWireframePreview();
    void hideHoverWireframePreview();
    void updateHoverBackdropOptionsFlyout (bool forceImmediateShow = false);
    void hideHoverBackdropOptionsFlyout();
    bool isRowBackdropOptions (int rowIdx) const noexcept;
    bool isEventInsideBackdropFlyout (const juce::MouseEvent& e) const noexcept;
    void handleBackdropFlyoutGraceTick();
    const PresetAccordionItem* resolvePresetItemForRow (int rowIdx) const noexcept;
    juce::Rectangle<int> popupLocalRowBounds (int rowIdx) const noexcept;
    int  currentScrollY() const noexcept;
    void ensureRowVisible (int rowIdx);
    int  rowIndexAt (juce::Point<int> pt) const noexcept;
    int  headerUtilIndexAt (juce::Point<int> pt) const noexcept;
    void handlePointerMove (juce::Point<int> popupPt);
    void handlePointerExit();
    void handlePointerUp   (juce::Point<int> popupPt);
    void repaintInteractiveSlot (int rowIdx, int utilIdx);
    void paintListRows (juce::Graphics& g, juce::Rectangle<int> clipArea);
    void triggerAction (int actionId);
    void revealGroup (int groupIndex);
    void revealBackdrop();
    bool isPointerInteractingInside() const noexcept;

    class SearchInputEditor;
    class WireframePreviewWindow;
    class BackdropOptionsFlyoutWindow;
    class FlyoutHoverGraceTimer;
    class PresetListContent;
    class PresetListViewport;

    PresetAccordionState                        state_;
    std::function<void (int)>                   onActionSelected_;
    std::function<void()>                       onDismissed_;
    std::unique_ptr<SearchInputEditor>          searchEditor_;
    std::unique_ptr<PresetListViewport>         listViewport_;
    std::unique_ptr<PresetListContent>          listContent_;
    std::unique_ptr<WireframePreviewWindow>     previewWindow_;
    std::unique_ptr<BackdropOptionsFlyoutWindow> backdropFlyout_;
    std::unique_ptr<FlyoutHoverGraceTimer>      flyoutGraceTimer_;
    juce::Rectangle<int>                searchBarBounds_;
    juce::Rectangle<int>                searchClearBtnBounds_;
    bool                                searchClearHovered_ = false;
    juce::Rectangle<int>                backdropHeaderBounds_;
    std::vector<juce::Rectangle<int>>   backdropItemBounds_;
    std::vector<HeaderUtilCell>         utilCells_;
    std::vector<RowLayout>              rowLayouts_;
    int                                 separatorY_           = -1;
    int                                 stickyHeaderBottomY_  = 0;
    bool                                scrollTools_          = false;
    int                                 hoveredRow_           = -1;
    int                                 hoveredHeaderUtilIdx_ = -1;
    bool                                desktopPopup_         = false;
    bool                                dismissed_            = false;
    bool                                updatingBounds_       = false;
    bool                                globalListenerAdded_  = false;
    juce::Rectangle<int>                        anchorScreenRc_;
    preset_popup::Slot                          popupSlot_;
    juce::Rectangle<int>                        displayAreaRc_;
    y2k::ui::popup_guard::ResolvedSingleMonitor targetMonitor_;
    OutsideClickDismissListener                 outsideClickListener_ { *this };
    mutable uint64_t                            cachedIdealContentHash_ = 0;
    mutable juce::uint32                        cachedIdealAppGen_      = 0;
    mutable juce::uint32                        cachedIdealFontGen_     = 0;
    mutable juce::uint32                        cachedIdealLangGen_     = 0;
    mutable float                               cachedIdealUiScale_     = 0.0f;
    mutable int                                 cachedIdealWidth_       = 0;
    mutable int                                 cachedIdealUtilBlockH_  = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetAccordionPopup)
};

} // namespace y2k::ui
