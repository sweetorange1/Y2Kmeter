#include "source/ui/PresetAccordionPopup.h"

#include "source/ui/PinkXPStyle.h"

namespace y2k::ui
{

namespace
{
    constexpr int kBorderPx        = 2;
    constexpr int kPadPx           = 5;
    constexpr int kUtilRowH        = 24;
    constexpr int kGroupRowH       = 26;
    constexpr int kPresetRowH      = 23;
    constexpr int kSepBandH        = 8;
    constexpr int kMinPopupW       = 270;
    constexpr int kMaxPopupW       = 336;
    constexpr int kMaxPopupH       = 560;
}

PresetAccordionPopup::PresetAccordionPopup (PresetAccordionState initialState,
                                            std::function<void (int actionId)> onActionSelected,
                                            std::function<void()> onDismissed)
    : state_ (std::move (initialState)),
      onActionSelected_ (std::move (onActionSelected)),
      onDismissed_ (std::move (onDismissed))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
    getProperties().set ("toy.optOut", true);
    rebuildRowLayouts();
}

PresetAccordionPopup::~PresetAccordionPopup()
{
    if (globalListenerAdded_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClickListener_);
        globalListenerAdded_ = false;
    }
    if (desktopPopup_)
        removeFromDesktop();
}

juce::Point<int> PresetAccordionPopup::computeIdealSize() const noexcept
{
    const auto font    = PinkXP::getNoteFont (10.5f, juce::Font::bold);
    const auto subFont = PinkXP::getNoteFont (10.0f, juce::Font::plain);

    int maxTextW = PinkXP::ui (210);
    for (const auto& u : state_.utilityItems)
    {
        const int w = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (u.label, font)) + PinkXP::ui (42);
        maxTextW = juce::jmax (maxTextW, w);
    }
    for (const auto& g : state_.groups)
    {
        const juce::String hdr = g.title + " (" + juce::String ((int) g.items.size()) + ")";
        const int gw = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (hdr, font)) + PinkXP::ui (48);
        maxTextW = juce::jmax (maxTextW, gw);
        for (const auto& it : g.items)
        {
            const int iw = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (it.label, subFont)) + PinkXP::ui (54);
            maxTextW = juce::jmax (maxTextW, iw);
        }
    }

    const int w = juce::jlimit (PinkXP::ui (kMinPopupW), PinkXP::ui (kMaxPopupW), maxTextW + kBorderPx * 2 + kPadPx * 2);

    const auto rows = state_.buildVisibleRows();
    int totalH = kBorderPx * 2 + kPadPx * 2;
    bool sawUtility = false;
    bool addedSep   = false;
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem)
        {
            sawUtility = true;
            totalH += PinkXP::ui (kUtilRowH);
        }
        else
        {
            if (sawUtility && ! addedSep)
            {
                totalH += PinkXP::ui (kSepBandH);
                addedSep = true;
            }
            totalH += PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
        }
    }

    const int maxH = ! displayAreaRc_.isEmpty()
                         ? juce::jmin (PinkXP::ui (kMaxPopupH), juce::jmax (PinkXP::ui (220), displayAreaRc_.getHeight() - 32))
                         : PinkXP::ui (kMaxPopupH);
    return { w, juce::jmin (totalH, maxH) };
}

void PresetAccordionPopup::showAtScreenAnchor (juce::Rectangle<int> anchorScreenRect,
                                               juce::Component* referenceComponent)
{
    anchorScreenRc_ = anchorScreenRect;

    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = displays.getDisplayForRect (anchorScreenRect);
    if (disp == nullptr && referenceComponent != nullptr)
        disp = displays.getDisplayForRect (referenceComponent->getScreenBounds());
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();

    displayAreaRc_ = (disp != nullptr) ? disp->userArea : juce::Rectangle<int> (0, 0, 1280, 720);

    desktopPopup_ = true;
    dismissed_    = false;

    setAlwaysOnTop (true);
    updatePopupDesktopBounds();

    const int flags = juce::ComponentPeer::windowIsTemporary
                    | juce::ComponentPeer::windowHasDropShadow;
    addToDesktop (flags);

   #if JUCE_WINDOWS
    // L0-01C: Force JUCE software renderer on Windows transient popup peers (avoid D2D teardown crashes)
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    juce::Desktop::getInstance().addGlobalMouseListener (&outsideClickListener_);
    globalListenerAdded_ = true;
    setVisible (true);
    toFront (true);
    grabKeyboardFocus();
    repaint();
}

void PresetAccordionPopup::updatePopupDesktopBounds()
{
    const auto sz = computeIdealSize();
    if (! desktopPopup_)
    {
        setSize (sz.x, sz.y);
        rebuildRowLayouts();
        return;
    }

    int x = anchorScreenRc_.getX();
    int y = anchorScreenRc_.getBottom() + 2;

    if (! displayAreaRc_.isEmpty())
    {
        // Flip above anchor button if opening downward would clip the taskbar / bottom edge
        if (y + sz.y > displayAreaRc_.getBottom() - 4
            && anchorScreenRc_.getY() - sz.y - 2 >= displayAreaRc_.getY() + 4)
        {
            y = anchorScreenRc_.getY() - sz.y - 2;
        }
        x = juce::jlimit (displayAreaRc_.getX() + 4,
                          juce::jmax (displayAreaRc_.getX() + 4, displayAreaRc_.getRight() - sz.x - 4),
                          x);
        y = juce::jlimit (displayAreaRc_.getY() + 4,
                          juce::jmax (displayAreaRc_.getY() + 4, displayAreaRc_.getBottom() - sz.y - 4),
                          y);
    }

    // Guard: resizing/moving the temporary desktop peer on group toggle must never be mistaken
    // for a focus loss / outside interaction that dismisses the popup.
    const bool wasUpdating = updatingBounds_;
    updatingBounds_ = true;
    setBounds (x, y, sz.x, sz.y);
    rebuildRowLayouts();
    updatingBounds_ = wasUpdating;
}

void PresetAccordionPopup::dismiss()
{
    if (dismissed_)
        return;
    dismissed_ = true;

    if (globalListenerAdded_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClickListener_);
        globalListenerAdded_ = false;
    }

    if (desktopPopup_)
    {
        setVisible (false);
        removeFromDesktop();
        desktopPopup_ = false;
    }

    auto cb = std::move (onDismissed_);
    onDismissed_ = nullptr;
    if (cb)
        cb();
}

void PresetAccordionPopup::toggleGroupAt (int groupIndex)
{
    state_.toggleGroup (groupIndex);
    scrollOffsetY_ = 0;
    if (desktopPopup_)
        updatePopupDesktopBounds();
    else
        rebuildRowLayouts();
    repaint();
}

void PresetAccordionPopup::rebuildRowLayouts()
{
    rowLayouts_.clear();
    separatorY_    = -1;
    contentHeight_ = 0;

    const auto rows = state_.buildVisibleRows();
    const int innerX = kBorderPx + kPadPx;
    const int innerW = juce::jmax (40, getWidth() - (kBorderPx + kPadPx) * 2);
    int y = kBorderPx + kPadPx;

    bool sawUtility = false;
    bool addedSep   = false;
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem)
        {
            sawUtility = true;
            const int h = PinkXP::ui (kUtilRowH);
            rowLayouts_.push_back ({ r, { innerX, y, innerW, h } });
            y += h;
        }
        else
        {
            if (sawUtility && ! addedSep)
            {
                separatorY_ = y + PinkXP::ui (kSepBandH) / 2;
                y += PinkXP::ui (kSepBandH);
                addedSep = true;
            }
            const int h = PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
            rowLayouts_.push_back ({ r, { innerX, y, innerW, h } });
            y += h;
        }
    }

    contentHeight_ = y + kPadPx + kBorderPx;
    const int maxScroll = juce::jmax (0, contentHeight_ - getHeight());
    scrollOffsetY_ = juce::jlimit (0, maxScroll, scrollOffsetY_);
}

int PresetAccordionPopup::rowIndexAt (juce::Point<int> pt) const noexcept
{
    if (! getLocalBounds().reduced (kBorderPx).contains (pt))
        return -1;

    const juce::Point<int> scrolled { pt.x, pt.y + scrollOffsetY_ };
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        if (rowLayouts_[(size_t) i].bounds.contains (scrolled))
            return i;
    return -1;
}

juce::Rectangle<int> PresetAccordionPopup::getGroupHeaderBoundsForTest (int groupIndex) const noexcept
{
    for (const auto& rl : rowLayouts_)
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::groupHeader && rl.row.groupIndex == groupIndex)
            return rl.bounds.translated (0, -scrollOffsetY_);
    return {};
}

juce::Rectangle<int> PresetAccordionPopup::getPresetItemBoundsForTest (int groupIndex, int itemIndex) const noexcept
{
    for (const auto& rl : rowLayouts_)
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::presetItem
            && rl.row.groupIndex == groupIndex && rl.row.itemIndex == itemIndex)
            return rl.bounds.translated (0, -scrollOffsetY_);
    return {};
}

bool PresetAccordionPopup::isPointerInteractingInside() const noexcept
{
    if (! desktopPopup_ || ! isOnDesktop())
        return false;
    const auto mousePos = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    return getScreenBounds().contains (mousePos);
}

void PresetAccordionPopup::resized()
{
    rebuildRowLayouts();
}

void PresetAccordionPopup::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    // 1) Crisp Charter-compliant hard chassis (2px border, 0px corners, zero gradients)
    g.setColour (PinkXP::face);
    g.fillRect (bounds);
    g.setColour (PinkXP::dark);
    g.drawRect (bounds, kBorderPx);

    const auto inner = bounds.reduced (kBorderPx);
    g.setColour (PinkXP::hl);
    g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), 1);
    g.fillRect (inner.getX(), inner.getY(), 1, inner.getHeight());
    g.setColour (PinkXP::shdw);
    g.fillRect (inner.getX(), inner.getBottom() - 1, inner.getWidth(), 1);
    g.fillRect (inner.getRight() - 1, inner.getY(), 1, inner.getHeight());

    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (inner.reduced (1));

    const auto utilFont   = PinkXP::getNoteFont (10.5f, juce::Font::plain);
    const auto groupFont  = PinkXP::getNoteFont (10.5f, juce::Font::bold);
    const auto countFont  = PinkXP::getNoteFont (9.0f,  juce::Font::bold);
    const auto presetFont = PinkXP::getNoteFont (10.0f, juce::Font::plain);

    // 2) Separator between utility strip and preset groups
    if (separatorY_ >= 0)
    {
        const int sy = separatorY_ - scrollOffsetY_;
        g.setColour (PinkXP::dark);
        g.fillRect (inner.getX() + kPadPx, sy - 1, inner.getWidth() - kPadPx * 2, 2);
    }

    // 3) Rows
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        const auto rc  = rl.bounds.translated (0, -scrollOffsetY_);
        if (rc.getBottom() < inner.getY() || rc.getY() > inner.getBottom())
            continue;

        const bool isHot = rl.row.enabled && (i == hoveredRow_ || i == state_.focusedRowIndex);

        if (rl.row.kind == PresetAccordionVisibleRow::Kind::utilityItem)
        {
            if (isHot)
            {
                g.setColour (PinkXP::sel);
                g.fillRect (rc);
                g.setColour (PinkXP::dark);
                g.drawRect (rc, 1);
            }

            const auto textCol = ! rl.row.enabled ? PinkXP::ink.withAlpha (0.42f)
                                                  : (isHot ? PinkXP::selInk : PinkXP::ink);
            auto textRc = rc.reduced (PinkXP::ui (8), 0);
            g.setColour (textCol);
            PinkXP::SymbolGlyphs::drawText (g, rl.row.label, textRc, juce::Justification::centredLeft, utilFont);
        }
        else if (rl.row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
        {
            const auto bg = isHot
                                ? PinkXP::sel
                                : (rl.row.expanded ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.22f)
                                                   : PinkXP::btnFace);
            g.setColour (bg);
            g.fillRect (rc);
            g.setColour (PinkXP::dark);
            g.drawRect (rc, 1);

            const auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);

            // Hard pixel disclosure triangle (▸ collapsed / ▾ expanded) — zero glyph tofu!
            const int triSize = juce::jmax (5, PinkXP::ui (6));
            const int triX    = rc.getX() + PinkXP::ui (8);
            const int triCy   = rc.getCentreY();
            juce::Path tri;
            if (rl.row.expanded)
            {
                tri.addTriangle ((float) triX, (float) (triCy - triSize / 2),
                                 (float) (triX + triSize), (float) (triCy - triSize / 2),
                                 (float) (triX + triSize / 2), (float) (triCy + triSize / 2));
            }
            else
            {
                tri.addTriangle ((float) (triX + 1), (float) (triCy - triSize / 2),
                                 (float) (triX + 1), (float) (triCy + triSize / 2),
                                 (float) (triX + triSize), (float) triCy);
            }
            g.setColour (fg);
            g.fillPath (tri);

            // Count badge on right: "(7)"
            auto work = rc.withTrimmedLeft (PinkXP::ui (20)).withTrimmedRight (PinkXP::ui (6));
            const juce::String countStr = "(" + juce::String (rl.row.childCount) + ")";
            const int countW = juce::jmax (PinkXP::ui (26),
                                           (int) std::ceil (juce::GlyphArrangement::getStringWidth (countFont, countStr)) + PinkXP::ui (8));
            const auto badgeRc = work.removeFromRight (countW).reduced (0, PinkXP::ui (4));
            g.setColour (isHot ? PinkXP::dark : PinkXP::content);
            g.fillRect (badgeRc);
            g.setColour (PinkXP::dark);
            g.drawRect (badgeRc, 1);
            g.setColour (isHot ? juce::Colours::white : PinkXP::ink);
            g.setFont (countFont);
            g.drawText (countStr, badgeRc, juce::Justification::centred, false);

            work.removeFromRight (PinkXP::ui (4));
            g.setColour (fg);
            PinkXP::SymbolGlyphs::drawText (g, rl.row.label, work, juce::Justification::centredLeft, groupFont);
        }
        else // presetItem (indented inside expanded group)
        {
            const auto itemRc = rc.withTrimmedLeft (PinkXP::ui (10));
            const auto bg = isHot
                                ? PinkXP::sel
                                : (rl.row.active ? PinkXP::content.interpolatedWith (PinkXP::sel, 0.16f)
                                                 : PinkXP::content);
            g.setColour (bg);
            g.fillRect (itemRc);

            // Left hard vertical tree guide rail
            g.setColour (PinkXP::sel);
            g.fillRect (rc.getX() + PinkXP::ui (5), rc.getY(), 2, rc.getHeight());

            if (isHot || rl.row.active)
            {
                g.setColour (PinkXP::dark);
                g.drawRect (itemRc, 1);
            }

            auto textRc = itemRc.reduced (PinkXP::ui (6), 0);
            const auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);

            // Active checkmark indicator square
            const int dotSlot = PinkXP::ui (12);
            const auto dotRc = textRc.removeFromLeft (dotSlot);
            if (rl.row.active)
            {
                const int sq = juce::jmax (5, PinkXP::ui (5));
                g.setColour (isHot ? PinkXP::selInk : PinkXP::sel);
                g.fillRect (dotRc.getCentreX() - sq / 2, dotRc.getCentreY() - sq / 2, sq, sq);
            }

            g.setColour (fg);
            PinkXP::SymbolGlyphs::drawText (g, rl.row.label, textRc, juce::Justification::centredLeft, presetFont);
        }
    }

    // 4) Compact pixel scrollbar thumb if tall
    if (contentHeight_ > getHeight())
    {
        const int sbW = 5;
        const int trackH = inner.getHeight() - 4;
        const int thumbH = juce::jmax (18, (trackH * getHeight()) / juce::jmax (1, contentHeight_));
        const int maxScroll = juce::jmax (1, contentHeight_ - getHeight());
        const int thumbY = inner.getY() + 2 + ((trackH - thumbH) * scrollOffsetY_) / maxScroll;
        g.setColour (PinkXP::dark);
        g.fillRect (inner.getRight() - sbW - 2, thumbY, sbW, thumbH);
    }
}

void PresetAccordionPopup::mouseMove (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    const int idx = rowIndexAt (e.getPosition());
    if (idx != hoveredRow_)
    {
        hoveredRow_ = idx;
        if (idx >= 0 && idx < (int) rowLayouts_.size() && rowLayouts_[(size_t) idx].row.enabled)
            state_.focusedRowIndex = idx;
        repaint();
    }
}

void PresetAccordionPopup::mouseExit (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    if (hoveredRow_ != -1)
    {
        hoveredRow_ = -1;
        repaint();
    }
}

void PresetAccordionPopup::OutsideClickDismissListener::mouseDown (const juce::MouseEvent& e)
{
    auto& o = owner_;
    if (o.dismissed_ || ! o.desktopPopup_)
        return;

    // Clicks delivered to the popup itself (or its children) are handled ONLY by the popup's own
    // mouseUp -> never dismiss, never toggle twice.
    if (e.eventComponent == &o || (e.eventComponent != nullptr && o.isParentOf (e.eventComponent)))
        return;

    if (o.getScreenBounds().contains (e.getScreenPosition()))
        return;

    o.dismiss();
}

void PresetAccordionPopup::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    const int idx = rowIndexAt (e.getPosition());
    if (idx < 0 || idx >= (int) rowLayouts_.size())
        return;

    const auto& row = rowLayouts_[(size_t) idx].row;
    if (! row.enabled)
        return;

    if (row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
    {
        const int gIdx = row.groupIndex;
        toggleGroupAt (gIdx);
        // Keep keyboard focus aligned on the clicked group header
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        {
            if (rowLayouts_[(size_t) i].row.kind == PresetAccordionVisibleRow::Kind::groupHeader
                && rowLayouts_[(size_t) i].row.groupIndex == gIdx)
            {
                state_.focusedRowIndex = i;
                hoveredRow_ = i;
                break;
            }
        }
        repaint();
        return;
    }

    if (row.actionId > 0)
        triggerActionAndDismiss (row.actionId);
}

void PresetAccordionPopup::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.eventComponent != this)
        return;
    const int maxScroll = juce::jmax (0, contentHeight_ - getHeight());
    if (maxScroll <= 0)
        return;
    const int step = (int) std::lround (-wheel.deltaY * 72.0f);
    const int next = juce::jlimit (0, maxScroll, scrollOffsetY_ + step);
    if (next != scrollOffsetY_)
    {
        scrollOffsetY_ = next;
        repaint();
    }
}

bool PresetAccordionPopup::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        dismiss();
        return true;
    }
    if (key == juce::KeyPress::upKey)
    {
        state_.moveFocus (-1);
        hoveredRow_ = state_.focusedRowIndex;
        if (hoveredRow_ >= 0 && hoveredRow_ < (int) rowLayouts_.size())
        {
            const auto r = rowLayouts_[(size_t) hoveredRow_].bounds;
            if (r.getY() - scrollOffsetY_ < kBorderPx + kPadPx)
                scrollOffsetY_ = juce::jmax (0, r.getY() - kBorderPx - kPadPx);
        }
        repaint();
        return true;
    }
    if (key == juce::KeyPress::downKey)
    {
        state_.moveFocus (1);
        hoveredRow_ = state_.focusedRowIndex;
        if (hoveredRow_ >= 0 && hoveredRow_ < (int) rowLayouts_.size())
        {
            const auto r = rowLayouts_[(size_t) hoveredRow_].bounds;
            const int visBot = getHeight() - kBorderPx - kPadPx;
            if (r.getBottom() - scrollOffsetY_ > visBot)
                scrollOffsetY_ = juce::jmax (0, r.getBottom() - visBot);
        }
        repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        const int actionId = state_.activateFocusedRow();
        if (actionId > 0)
        {
            triggerActionAndDismiss (actionId);
        }
        else
        {
            if (desktopPopup_)
                updatePopupDesktopBounds();
            else
                rebuildRowLayouts();
            hoveredRow_ = state_.focusedRowIndex;
            repaint();
        }
        return true;
    }
    return false;
}

void PresetAccordionPopup::focusLost (FocusChangeType)
{
    if (! desktopPopup_ || dismissed_ || updatingBounds_)
        return;

    juce::Component::SafePointer<PresetAccordionPopup> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        auto* self = safe.getComponent();
        if (self == nullptr || self->dismissed_ || ! self->desktopPopup_ || self->updatingBounds_)
            return;
        // Never dismiss while the user is clicking / hovering inside the popup itself
        // (Windows temporary peers may transiently report focus changes around mouseDown/Up).
        if (self->hasKeyboardFocus (true) || self->isPointerInteractingInside())
            return;
        self->dismiss();
    });
}

void PresetAccordionPopup::triggerActionAndDismiss (int actionId)
{
    auto cb = std::move (onActionSelected_);
    onActionSelected_ = nullptr;
    dismiss();
    if (cb)
        cb (actionId);
}

} // namespace y2k::ui
