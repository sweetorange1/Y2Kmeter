#pragma once

// ==========================================================
// source/ui/PresetAccordionPopup.h
//   Y2K Charter-Compliant Single-Expand Accordion Preset Popup
//   - Hard 2px borders, 0px sharp corners, zero gradients, PinkXP::getNoteFont()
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

#include <functional>
#include <vector>

namespace y2k::ui
{

enum class PresetAccordionIcon : int
{
    none = 0,
    shareCard,
    exportVideo,
    quickWizard,
    obsGuide,
    saveLocal,
    loadLocal,
    workshopShare,
    workshopDownload,
    grpEveryday,
    grpMixing,
    grpVertical,
    grpVisuals,
    grpFullscreen,
    grpStick
};

struct PresetAccordionItem
{
    int                 id      = 0;
    juce::String        label;
    bool                active  = false;
    bool                enabled = true;
    PresetAccordionIcon icon    = PresetAccordionIcon::none;
};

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
        groupHeader,
        presetItem
    };

    Kind                kind        = Kind::utilityItem;
    int                 groupIndex  = -1;
    int                 itemIndex   = -1;
    int                 actionId    = 0;
    juce::String        label;
    int                 childCount  = 0;
    bool                expanded    = false;
    bool                active      = false;
    bool                enabled     = true;
    PresetAccordionIcon icon        = PresetAccordionIcon::none;
};

// ==========================================================
// Pure C++ Single-Expand Accordion State Machine (100% unit-testable)
// ==========================================================
struct PresetAccordionState
{
    std::vector<PresetAccordionItem>  utilityItems;
    std::vector<PresetAccordionGroup> groups;
    int                               expandedGroupIndex = -1; // -1 == all collapsed (default)
    int                               focusedRowIndex    = -1;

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

        for (int g = 0; g < (int) groups.size(); ++g)
        {
            const auto& grp = groups[(size_t) g];
            const bool open = (g == expandedGroupIndex);

            PresetAccordionVisibleRow hdr;
            hdr.kind       = PresetAccordionVisibleRow::Kind::groupHeader;
            hdr.groupIndex = g;
            hdr.label      = grp.title;
            hdr.childCount = (int) grp.items.size();
            hdr.expanded   = open;
            hdr.enabled    = ! grp.items.empty();
            hdr.icon       = grp.icon;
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
    juce::Point<int>            computeIdealSize() const noexcept;

    // Test seams: local row bounds (scroll-adjusted) + the dedicated outside-click Desktop listener
    juce::Rectangle<int> getGroupHeaderBoundsForTest (int groupIndex) const noexcept;
    juce::Rectangle<int> getPresetItemBoundsForTest (int groupIndex, int itemIndex) const noexcept;
    juce::MouseListener& getOutsideClickListenerForTest() noexcept { return outsideClickListener_; }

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

    void rebuildRowLayouts();
    void updatePopupDesktopBounds();
    int  rowIndexAt (juce::Point<int> pt) const noexcept;
    void triggerActionAndDismiss (int actionId);
    bool isPointerInteractingInside() const noexcept;

    PresetAccordionState                state_;
    std::function<void (int)>           onActionSelected_;
    std::function<void()>               onDismissed_;
    std::vector<RowLayout>              rowLayouts_;
    int                                 separatorY_      = -1;
    int                                 contentHeight_   = 0;
    int                                 scrollOffsetY_   = 0;
    int                                 hoveredRow_      = -1;
    bool                                desktopPopup_    = false;
    bool                                dismissed_       = false;
    bool                                updatingBounds_  = false;
    bool                                globalListenerAdded_ = false;
    juce::Rectangle<int>                anchorScreenRc_;
    juce::Rectangle<int>                displayAreaRc_;
    OutsideClickDismissListener         outsideClickListener_ { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetAccordionPopup)
};

} // namespace y2k::ui
