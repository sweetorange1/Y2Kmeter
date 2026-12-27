#include "source/ui/modules/ExclusiveInstruments.h"
#include "source/ui/modules/UtilityModule.h"

#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/toys/ToyKit.h"

#include <atomic>

using y2k::util::ToolKind;

// ==========================================================
// UtilityModule（小工具模块）
// ==========================================================

namespace
{
    constexpr const char* kToolParam          = "tool";
    constexpr const char* kShowQuickTabsParam = "showQuickTabs";
    constexpr const char* kPrefQuickTabsKey   = "utilityShowQuickTabs";

    // -1 = uninitialized, 0 = hidden, 1 = visible (default)
    std::atomic<int> gUtilityQuickTabsState { -1 };
}

bool UtilityModule::isQuickSwitchBarEnabled() noexcept
{
    int state = gUtilityQuickTabsState.load (std::memory_order_acquire);
    if (state < 0)
    {
        const bool enabled = y2k::prefs::getBool (kPrefQuickTabsKey, true);
        state = enabled ? 1 : 0;
        gUtilityQuickTabsState.store (state, std::memory_order_release);
    }
    return state != 0;
}

void UtilityModule::setQuickSwitchBarEnabled (bool enabled)
{
    const int next = enabled ? 1 : 0;
    const int prev = gUtilityQuickTabsState.exchange (next, std::memory_order_acq_rel);
    y2k::prefs::setBool (kPrefQuickTabsKey, enabled);
    if (prev != next)
        PinkXP::notifyThemeSubscribers();
}

UtilityModule::UtilityModule (bool isPluginHost)
    : ModulePanel (ModuleType::utility),
      isPluginHost_ (isPluginHost)
{
    setMinSize (120, 96);
    setDefaultSize (304, 288);
    setControlPanelEnabled (true);

    themeToken = PinkXP::subscribeThemeChanged ([this]
    {
        syncBackdropMode();
        layoutContent (getContentBounds());
        if (view != nullptr)
            view->themeChanged();
        if (! PinkXP::isThemeLivePreviewActive())
            if (auto* cache = getCachedComponentImage())
                cache->invalidateAll();
        repaint();
    });

    chromaRevealToken = PinkXP::subscribeChromaRevealChanged ([this] (juce::Component* prev, juce::Component* next)
    {
        if (prev == this || next == this || next == nullptr)
        {
            syncBackdropMode();
            layoutContent (getContentBounds());
            if (auto* cache = getCachedComponentImage())
                cache->invalidateAll();
            repaint();
            if (! isOpaque())
                if (auto* parent = getParentComponent())
                    parent->repaint (getBoundsInParent());
        }
    });

    setTool (ToolKind::calculator, true);

    // 低频交互模块：所有背景模式（含透明模式）统一启用软件位图缓存，
    //   透明模式下结合 setOpaque(false) + chromaReveal 失效保持零残影与低开销。
    syncBackdropMode();
}

UtilityModule::~UtilityModule()
{
    if (tool == ToolKind::notes && view != nullptr && ! isPluginHost_)
    {
        const bool hadPendingEdit = view->consumePendingUserEdit();
        if (hadPendingEdit && ! fromWorkshopApply_)
        {
            saveStickyNotesIfPrimary();
        }
        else if (! hadPendingEdit
                 && notesRegistered_
                 && ! fromWorkshopApply_
                 && ! y2k::ui::ModuleStickyBackup::isSuppressed()
                 && ! y2k::ui::ModuleStickyBackup::isWriteSuppressed()
                 && ! y2k::ui::ModuleStickyBackup::isWorkshopApplyActive()
                 && y2k::ui::ModuleStickyBackup::isPrimaryNotes (this)
                 && ! y2k::ui::ModuleStickyBackup::hasSavedNotes())
        {
            juce::ValueTree snap ("notes");
            view->save (snap);
            const auto txt = snap.getProperty ("text", "").toString();
            const float sz = (float) (double) snap.getProperty ("noteSize", 15.0);
            if (txt.isNotEmpty() || std::abs (sz - 15.0f) > 0.01f)
                saveStickyNotesIfPrimary();
        }
    }

    if (notesRegistered_)
    {
        y2k::ui::ModuleStickyBackup::unregisterNotes (this);
        notesRegistered_ = false;
    }

    if (chromaRevealToken >= 0)
    {
        PinkXP::unsubscribeChromaRevealChanged (chromaRevealToken);
        chromaRevealToken = -1;
    }

    if (themeToken >= 0)
        PinkXP::unsubscribeThemeChanged (themeToken);

    if (view != nullptr)
        view->onStateChanged = nullptr;
    view.reset();
}

void UtilityModule::saveStickyNotesIfPrimary() const
{
    if (tool != ToolKind::notes
        || view == nullptr
        || isPluginHost_
        || fromWorkshopApply_
        || ! notesRegistered_
        || suppressStickySave_
        || y2k::ui::ModuleStickyBackup::isSuppressed()
        || y2k::ui::ModuleStickyBackup::isWriteSuppressed()
        || y2k::ui::ModuleStickyBackup::isWorkshopApplyActive()
        || ! y2k::ui::ModuleStickyBackup::isPrimaryNotes (this))
    {
        return;
    }

    juce::ValueTree snap ("notes");
    view->save (snap);

    y2k::ui::ModuleStickyBackup::NotesData nd;
    nd.valid    = true;
    nd.text     = snap.getProperty ("text", "").toString();
    nd.noteSize = juce::jlimit (10.0f, 32.0f, (float) (double) snap.getProperty ("noteSize", 15.0));
    y2k::ui::ModuleStickyBackup::saveNotes (nd);
}

void UtilityModule::setNotesTextByUserForTest (const juce::String& text)
{
    if (tool != ToolKind::notes || view == nullptr)
        return;
    view->setUserTextForTest (text);
}

juce::String UtilityModule::getNotesTextForTest() const
{
    if (tool != ToolKind::notes || view == nullptr)
        return {};
    juce::ValueTree snap ("notes");
    view->save (snap);
    return snap.getProperty ("text", "").toString();
}

float UtilityModule::getNotesFontSizeForTest() const
{
    if (tool != ToolKind::notes || view == nullptr)
        return 15.0f;
    juce::ValueTree snap ("notes");
    view->save (snap);
    return (float) (double) snap.getProperty ("noteSize", 15.0);
}

void UtilityModule::syncBackdropMode()
{
    const bool transparent = PinkXP::isTransparentBackdrop();
    // ModulePanel owns opacity, including during preview, dragging and focus mode.
    y2k::ui::setGlSafeImageCache (*this, true);

    if (view != nullptr)
    {
        const bool hideInteractive = isMeterOnlyMode()
                                  || (transparent && PinkXP::shouldHideModuleChrome (*this));
        view->setBackdropChromeHidden (hideInteractive);
    }
    if (auto* cache = getCachedComponentImage())
        cache->invalidateAll();
}

void UtilityModule::themeExclusiveChanged()
{
    // Keep the live editor, caret, current stopwatch and undo buffer.
    if (view != nullptr)
    {
        view->resized();
        view->repaint();
    }
    invalidateSurfaceCacheAndRepaint();
}

void UtilityModule::lookAndFeelChanged()
{
    ModulePanel::lookAndFeelChanged();
    if (view != nullptr)
        view->themeChanged();
}

void UtilityModule::updateTitle()
{
    setTitleText (y2k::util::toolDisplayName (tool));
}

void UtilityModule::captureCurrentToolState() const
{
    if (view == nullptr)
        return;

    const juce::Identifier name (y2k::util::toolStateName (tool));
    juce::ValueTree fresh (name);
    view->save (fresh);

    auto existing = toolStates.getChildWithName (name);
    if (existing.isValid())
        toolStates.removeChild (existing, nullptr);
    toolStates.appendChild (fresh, nullptr);
}

void UtilityModule::setTool (ToolKind kind, bool force, bool fromStateRestore)
{
    if (! force && kind == tool && view != nullptr)
        return;

    if (view != nullptr)
    {
        if (! fromStateRestore && tool == ToolKind::notes && view->consumePendingUserEdit())
            saveStickyNotesIfPrimary();
        captureCurrentToolState();
        view->onStateChanged = nullptr;
        removeChildComponent (view.get());
        view.reset();
    }

    // Leaving Notes -> unregister from Notes primary registry WITHOUT overwriting backup
    if (kind != ToolKind::notes && notesRegistered_)
    {
        y2k::ui::ModuleStickyBackup::unregisterNotes (this);
        notesRegistered_ = false;
    }

    tool = kind;
    view = y2k::util::createToolView (kind);
    if (view != nullptr)
    {
        view->accentFor = [this] (juce::Colour c, float t) { return moduleAccent (c, t); };
        view->setPluginHostMode (isPluginHost_);
    }

    const bool prevSuppress = suppressStickySave_;
    suppressStickySave_ = true;

    bool isPrimaryNotesNow = false;
    if (kind == ToolKind::notes && ! isPluginHost_ && ! y2k::ui::ModuleStickyBackup::isSuppressed())
    {
        if (y2k::ui::ModuleStickyBackup::isWorkshopApplyActive())
            fromWorkshopApply_ = true;
        if (! notesRegistered_)
        {
            notesRegistered_  = true;
            isPrimaryNotesNow = y2k::ui::ModuleStickyBackup::registerNotes (this);
        }
        else
        {
            isPrimaryNotesNow = y2k::ui::ModuleStickyBackup::isPrimaryNotes (this);
        }
    }

    const auto state = toolStates.getChildWithName (y2k::util::toolStateName (kind));
    if (state.isValid())
    {
        view->restore (state);
    }
    else if (kind == ToolKind::notes
             && isPrimaryNotesNow
             && ! fromStateRestore
             && ! y2k::ui::ModuleStickyBackup::isWorkshopApplyActive())
    {
        y2k::ui::ModuleStickyBackup::NotesData nd;
        if (y2k::ui::ModuleStickyBackup::loadNotes (nd) && nd.valid)
        {
            juce::ValueTree restored ("notes");
            restored.setProperty ("text", nd.text, nullptr);
            restored.setProperty ("noteSize", nd.noteSize, nullptr);
            view->restore (restored);
            toolStates.appendChild (restored, nullptr);
        }
    }

    suppressStickySave_ = prevSuppress;

    view->onStateChanged = [this]
    {
        if (tool == ToolKind::notes)
            saveStickyNotesIfPrimary();

        setLastChangedParamCoalesceKey ("utility:inline:" + getModuleId());
        setLastChangedParamFocusHint ("inline");
        if (onParamChangedByUser)
            onParamChangedByUser (*this);
        setLastChangedParamFocusHint ({});
        setLastChangedParamCoalesceKey ({});
    };

    // z 序放在最底层：控制面板抽屉 / 其它子组件始终盖在工具上面
    addAndMakeVisible (*view, 0);
    ensureActiveTabVisible();
    layoutContent (getContentBounds());
    updateTitle();
    syncBackdropMode();
    refreshControlPanel();
    invalidateSurfaceCacheAndRepaint();
}

void UtilityModule::onMeterOnlyModeChanged (bool)
{
    syncBackdropMode();
    invalidateSurfaceCacheAndRepaint();
}

void UtilityModule::invalidateSurfaceCacheAndRepaint()
{
    if (auto* cache = getCachedComponentImage())
        cache->invalidateAll();
    repaint();
}

bool UtilityModule::isSurfaceTabBarVisible (juce::Rectangle<int> contentBounds) const noexcept
{
    if (! isQuickSwitchBarEnabled())
        return false;
    if (contentBounds.getWidth() < 76 || contentBounds.getHeight() < 56)
        return false;
    if (isMeterOnlyMode() || PinkXP::shouldHideModuleChrome (*this))
        return false;
    return true;
}

juce::Rectangle<int> UtilityModule::computeTabBarBounds (juce::Rectangle<int> contentBounds) const noexcept
{
    if (! isSurfaceTabBarVisible (contentBounds))
        return {};

    const int padX = juce::jmin (4, juce::jmax (1, contentBounds.getWidth() / 24));
    const int padTop = contentBounds.getHeight() < 64 ? 2 : 3;
    const int preferredH = PinkXP::ui (contentBounds.getHeight() >= 140 ? 19 : 16);
    // Leave at least four rows of usable controls below the quick switch bar.
    const int barH = juce::jmin (preferredH, juce::jmax (12, contentBounds.getHeight() - 50));
    return { contentBounds.getX() + padX,
             contentBounds.getY() + padTop,
             juce::jmax (1, contentBounds.getWidth() - padX * 2),
             barH };
}

juce::Rectangle<int> UtilityModule::computeSingleTabBounds (juce::Rectangle<int> barBounds,
                                                            int idx,
                                                            int* outTotalContentW) const noexcept
{
    if (barBounds.isEmpty() || idx < 0 || idx >= y2k::util::kNumTools)
    {
        if (outTotalContentW != nullptr)
            *outTotalContentW = 0;
        return {};
    }

    constexpr int n = y2k::util::kNumTools;
    constexpr int gap = 2;
    const int totalGaps = (n - 1) * gap;
    const int minSingleW = PinkXP::ui (26);
    const int minPackedW = n * minSingleW + totalGaps;

    if (barBounds.getWidth() >= minPackedW)
    {
        if (outTotalContentW != nullptr)
            *outTotalContentW = barBounds.getWidth();

        const int avail = barBounds.getWidth() - totalGaps;
        const int baseW = avail / n;
        const int rem   = avail % n;
        int x = barBounds.getX();
        for (int i = 0; i < n; ++i)
        {
            const int w = baseW + (i < rem ? 1 : 0);
            if (i == idx)
                return { x, barBounds.getY(), w, barBounds.getHeight() };
            x += w + gap;
        }
        return {};
    }

    // 超窄宽度（< ~194px）下启用水平平滑滚动，保持每颗标签最小可点宽度
    const int totalW = minPackedW;
    if (outTotalContentW != nullptr)
        *outTotalContentW = totalW;

    const int maxScroll = juce::jmax (0, totalW - barBounds.getWidth());
    const int clampedScroll = juce::jlimit (0, maxScroll, tabScrollX_);
    const int x = barBounds.getX() - clampedScroll + idx * (minSingleW + gap);
    return { x, barBounds.getY(), minSingleW, barBounds.getHeight() };
}

juce::Rectangle<int> UtilityModule::getToolTabBarBounds() const
{
    return computeTabBarBounds (getContentBounds());
}

juce::Rectangle<int> UtilityModule::getToolTabBounds (ToolKind kind) const
{
    const auto bar = getToolTabBarBounds();
    if (bar.isEmpty())
        return {};
    return computeSingleTabBounds (bar, (int) kind).getIntersection (bar);
}

int UtilityModule::hitTestToolTab (juce::Point<int> localPos) const noexcept
{
    const auto bar = computeTabBarBounds (getContentBounds());
    if (bar.isEmpty() || ! bar.contains (localPos))
        return -1;

    for (int i = 0; i < y2k::util::kNumTools; ++i)
    {
        const auto rc = computeSingleTabBounds (bar, i).getIntersection (bar);
        if (! rc.isEmpty() && rc.contains (localPos))
            return i;
    }
    return -1;
}

void UtilityModule::ensureActiveTabVisible() noexcept
{
    const auto bar = computeTabBarBounds (getContentBounds());
    if (bar.isEmpty())
    {
        tabScrollX_ = 0;
        return;
    }

    int totalW = 0;
    const auto rawRc = computeSingleTabBounds (bar, (int) tool, &totalW);
    const int maxScroll = juce::jmax (0, totalW - bar.getWidth());
    if (maxScroll <= 0)
    {
        tabScrollX_ = 0;
        return;
    }

    if (rawRc.getX() < bar.getX())
        tabScrollX_ = juce::jlimit (0, maxScroll, tabScrollX_ - (bar.getX() - rawRc.getX()));
    else if (rawRc.getRight() > bar.getRight())
        tabScrollX_ = juce::jlimit (0, maxScroll, tabScrollX_ + (rawRc.getRight() - bar.getRight()));
    else
        tabScrollX_ = juce::jlimit (0, maxScroll, tabScrollX_);
}

// ----------------------------------------------------------
// 布局 / 绘制
// ----------------------------------------------------------
void UtilityModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    ensureActiveTabVisible();
    if (view == nullptr)
        return;

    const auto tabBar = computeTabBarBounds (contentBounds);
    if (! tabBar.isEmpty())
    {
        auto body = contentBounds.withTop (tabBar.getBottom() + 2);
        const int padX = juce::jmin (4, juce::jmax (0, body.getWidth() / 16));
        const int padBottom = body.getHeight() <= 44 ? 1 : juce::jmin (4, body.getHeight() / 16);
        view->setBounds (body.withTrimmedLeft (padX).withTrimmedRight (padX).withTrimmedBottom (padBottom));
    }
    else
    {
        const int maxPad = isMeterOnlyMode() ? 2 : 4;
        const int padX = juce::jmin (maxPad, juce::jmax (0, contentBounds.getWidth() / 4));
        const int padY = juce::jmin (maxPad, juce::jmax (0, contentBounds.getHeight() / 4));
        view->setBounds (contentBounds.reduced (padX, padY));
    }
}

void UtilityModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto& tokens = PinkXP::getSkinTokens();
    if (PinkXP::shouldHideModuleBackplate())
    {
        if (PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (PinkXP::chromaKeyGreen());
            g.fillRect (contentBounds);
        }
    }
    else
    {
        PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
    }

    // ---- 顶部表面工具一键切换标签栏 (#20.2) ----
    const auto tabBar = computeTabBarBounds (contentBounds);
    if (! tabBar.isEmpty())
    {
        juce::Graphics::ScopedSaveState clipState (g);
        g.reduceClipRegion (tabBar);

        const float fontPt = (tabBar.getWidth() >= PinkXP::ui (248)) ? 8.0f : 7.4f;
        for (int i = 0; i < y2k::util::kNumTools; ++i)
        {
            const auto tabRc = computeSingleTabBounds (tabBar, i);
            if (! tabRc.intersects (tabBar))
                continue;

            const bool isActive  = ((int) tool == i);
            const bool isPressed = (pressedTabIdx_ == i);
            const bool isHovered = (hoveredTabIdx_ == i);

            const auto state = isPressed ? PinkXP::ControlState::pressed
                             : isActive  ? PinkXP::ControlState::active
                             : isHovered ? PinkXP::ControlState::hover
                                         : PinkXP::ControlState::normal;
            const auto fill = isActive
                                ? ((tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
                                       ? PinkXP::btnFace
                                       : moduleAccent (PinkXP::sel, .67f))
                                : (isHovered ? moduleAccent (PinkXP::pink200, .44f) : PinkXP::btnFace);

            PinkXP::Craft::drawControlChrome (g, tabRc, fill, state);

            // Pixel XP 激活态填充纯正高对比选中色（消除浅抖动点对紧凑小字号的干扰）
            if (isActive && ! PinkXP::Millennium::enabled() && tokens.frameStyle == PinkXP::FrameStyle::pixelBevel
                && tabRc.getWidth() >= 6 && tabRc.getHeight() >= 6)
            {
                g.setColour (moduleAccent (PinkXP::sel, .67f));
                g.fillRect (tabRc.reduced (2));
            }

            const juce::String label = y2k::tr (y2k::util::toolShortTabName ((ToolKind) i));
            const auto tabFont = PinkXP::fitFontToHeight (
                PinkXP::SymbolGlyphs::buttonFont (label, fontPt, juce::Font::bold),
                (float) juce::jmax (6, tabRc.getHeight() - 3));
            const auto textCol = PinkXP::readableInkOn (fill);

            auto textRc = tabRc.reduced (1, 0);
            if (isPressed)
                textRc.translate (1, 1);

            g.setColour (textCol);
            g.setFont (tabFont);
            if (juce::GlyphArrangement::getStringWidth (tabFont, label) <= (float) textRc.getWidth())
                PinkXP::SymbolGlyphs::drawText (g, label, textRc, juce::Justification::centred, tabFont);
            else
                g.drawFittedText (label, textRc, juce::Justification::centred, 1, 0.68f);
        }
    }
}

bool UtilityModule::canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const
{
    if (hitTestToolTab (panelPos) >= 0)
        return false;
    if (view != nullptr && view->isVisible())
    {
        const auto viewPos = view->getLocalPoint (this, panelPos);
        if (! view->allowsCanvasDoubleClickSettings (viewPos))
            return false;
    }
    return true;
}

void UtilityModule::onResetExtraDefaults()
{
    setQuickSwitchBarEnabled (true);
    if (view != nullptr)
    {
        if (auto fresh = y2k::util::createToolView (tool))
        {
            std::vector<ParamDef> toolDefs;
            y2k::util::buildToolParams (tool, toolDefs);
            for (const auto& td : toolDefs)
            {
                double defVal = 0.0;
                if (fresh->getParam (td.id, defVal))
                    view->setParam (td.id, defVal);
            }
            if (tool == ToolKind::notes)
                saveStickyNotesIfPrimary();
        }
    }
    layoutContent (getContentBounds());
    invalidateSurfaceCacheAndRepaint();
}

void UtilityModule::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()
        && ! (e.mods.isAltDown() && ! isLayoutLockedInHost())
        && ! isResizeEdgePoint (e.getPosition()))
    {
        const int hit = hitTestToolTab (e.getPosition());
        if (hit >= 0)
        {
            pressedTabIdx_ = hit;
            if ((int) tool != hit)
            {
                setTool ((ToolKind) hit, false, false);
                if (onParamChangedByUser)
                    onParamChangedByUser (*this);
            }
            else
            {
                invalidateSurfaceCacheAndRepaint();
            }
            return;
        }
    }
    ModulePanel::mouseDown (e);
}

void UtilityModule::mouseUp (const juce::MouseEvent& e)
{
    if (pressedTabIdx_ >= 0)
    {
        pressedTabIdx_ = -1;
        invalidateSurfaceCacheAndRepaint();
        return;
    }
    ModulePanel::mouseUp (e);
}

void UtilityModule::mouseMove (const juce::MouseEvent& e)
{
    if (isPanelChromePointerActive()
        || isResizeEdgePoint (e.getPosition())
        || (e.mods.isAltDown() && ! isLayoutLockedInHost()))
    {
        if (hoveredTabIdx_ >= 0)
        {
            hoveredTabIdx_ = -1;
            invalidateSurfaceCacheAndRepaint();
        }
        ModulePanel::mouseMove (e);
        return;
    }

    const int hit = hitTestToolTab (e.getPosition());
    if (hit != hoveredTabIdx_)
    {
        hoveredTabIdx_ = hit;
        invalidateSurfaceCacheAndRepaint();
    }
    if (hit >= 0)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }
    ModulePanel::mouseMove (e);
}

void UtilityModule::mouseExit (const juce::MouseEvent& e)
{
    if (hoveredTabIdx_ >= 0)
    {
        hoveredTabIdx_ = -1;
        invalidateSurfaceCacheAndRepaint();
    }
    ModulePanel::mouseExit (e);
}

void UtilityModule::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto bar = computeTabBarBounds (getContentBounds());
    if (! bar.isEmpty() && bar.contains (e.getPosition()) && ! ModulePanel::isCtrlWheelModifierDown (e.mods))
    {
        int totalW = 0;
        (void) computeSingleTabBounds (bar, 0, &totalW);
        const int maxScroll = juce::jmax (0, totalW - bar.getWidth());
        if (maxScroll > 0)
        {
            const float delta = (std::abs (wheel.deltaX) > std::abs (wheel.deltaY)) ? wheel.deltaX : wheel.deltaY;
            const int nextScroll = juce::jlimit (0, maxScroll, tabScrollX_ - juce::roundToInt (delta * 72.0f));
            if (nextScroll != tabScrollX_)
            {
                tabScrollX_ = nextScroll;
                invalidateSurfaceCacheAndRepaint();
            }
            return;
        }
    }
    ModulePanel::mouseWheelMove (e, wheel);
}

ModulePanel::HoverHelp UtilityModule::getHoverHelp (juce::Point<int> localPos) const
{
    const int hit = hitTestToolTab (localPos);
    if (hit >= 0 && hit < y2k::util::kNumTools)
    {
        HoverHelp h;
        h.text = y2k::help::make (
            y2k::tr (y2k::util::toolDisplayName ((ToolKind) hit)),
            y2k::tr ("Click to switch tool. Every tool keeps its own contents when you switch away and back."));
        return h;
    }
    return ModulePanel::getHoverHelp (localPos);
}

bool UtilityModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (! ModulePanel::toyAccepts (panelPos) || getControlDrawerBounds().contains (panelPos))
        return false;

    const auto bar = computeTabBarBounds (getContentBounds());
    if (! bar.isEmpty() && bar.expanded (1).contains (panelPos))
        return false;

    if (view != nullptr && view->isVisible())
    {
        const auto viewPos = panelPos - view->getPosition();
        if (! view->allowsCanvasDoubleClickSettings (viewPos))
            return false;
    }

    return true;
}

bool UtilityModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! toyAccepts (panelPos))
        return false;

    const auto area = (view != nullptr && ! view->getBounds().isEmpty())
                          ? view->getBounds()
                          : getContentBounds();
    out.kind = static_cast<int> (tool);
    out.rect = area.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void UtilityModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto vr = hit.rect.toNearestInt();
    if (vr.getWidth() < 12 || vr.getHeight() < 12)
        return;

    ctx.addModuleActorCapped (
        makeUtilityToyActor (hit.pos, vr, hit.kind, moduleAccent (PinkXP::sel)),
        6);
}

juce::Rectangle<int> UtilityModule::getChromaKeyCanvas()
{
    if (view == nullptr)
        return {};
    const auto r = view->getChromaKeyRect();
    if (r.isEmpty())
        return {};
    return r.translated (view->getX(), view->getY());
}

// ----------------------------------------------------------
// 控制面板
// ----------------------------------------------------------
void UtilityModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    juce::StringArray names;
    for (int i = 0; i < y2k::util::kNumTools; ++i)
        names.add (y2k::util::toolDisplayName ((ToolKind) i));

    out.push_back (ParamDef::choice (kToolParam, "Tool", names,
        "Which tool this module shows. Every tool keeps its own contents when you switch away and back.")
        .in ("Tool"));

    out.push_back (ParamDef::toggle (kShowQuickTabsParam, "Quick Switch Bar",
        "Show the top quick-switch tab buttons inside Utility modules. Turn off to hide the bar and give the active tool more room.")
        .in ("Tool"));

    // 列出全部工具的参数，用 when 只显示当前工具的那几项
    for (int i = 0; i < y2k::util::kNumTools; ++i)
    {
        const auto kind = (ToolKind) i;
        std::vector<ParamDef> defs;
        y2k::util::buildToolParams (kind, defs);

        for (auto& d : defs)
        {
            d.group = y2k::util::toolDisplayName (kind);
            d.visibleIf = [this, kind] { return tool == kind; };
            out.push_back (d);
        }
    }
}

double UtilityModule::getParamValue (const juce::String& id) const
{
    if (id == kToolParam)
        return (double) (int) tool;
    if (id == kShowQuickTabsParam)
        return isQuickSwitchBarEnabled() ? 1.0 : 0.0;

    double v = 0.0;
    if (view != nullptr && view->getParam (id, v))
        return v;
    return 0.0;
}

void UtilityModule::setParamValue (const juce::String& id, double v)
{
    if (id == kToolParam)
    {
        setTool ((ToolKind) juce::jlimit (0, y2k::util::kNumTools - 1, juce::roundToInt (v)), false, false);
        return;
    }
    if (id == kShowQuickTabsParam)
    {
        setQuickSwitchBarEnabled (v >= 0.5);
        layoutContent (getContentBounds());
        invalidateSurfaceCacheAndRepaint();
        return;
    }

    if (view != nullptr && view->setParam (id, v))
    {
        if (tool == ToolKind::notes)
            saveStickyNotesIfPrimary();
    }
}

// ----------------------------------------------------------
// 存档
//   <state tool="0"><tools><calculator .../><notes text="..."/>...</tools></state>
// ----------------------------------------------------------
juce::ValueTree UtilityModule::saveModuleSpecificState() const
{
    captureCurrentToolState();

    juce::ValueTree s ("state");
    s.setProperty (kToolParam, (int) tool, nullptr);
    s.appendChild (toolStates.createCopy(), nullptr);
    return s;
}

void UtilityModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    const bool prevSuppress = suppressStickySave_;
    suppressStickySave_ = true;

    const auto tools = state.getChildWithName ("tools");
    if (tools.isValid())
        toolStates = tools.createCopy();
    else
        toolStates = juce::ValueTree ("tools");

    auto kind = tool;
    if (state.hasProperty (kToolParam))
        kind = (ToolKind) juce::jlimit (0, y2k::util::kNumTools - 1, (int) state.getProperty (kToolParam));

    // 同工具就地恢复：避免 Ctrl+Z 撤回计算器按键时在键盘事件链路途中销毁重建整个视图与 20 颗按钮
    if (view != nullptr && kind == tool)
    {
        const auto toolState = toolStates.getChildWithName (y2k::util::toolStateName (kind));
        if (toolState.isValid())
        {
            view->restore (toolState);
            syncBackdropMode();
            repaint();
            refreshControlPanel();
            suppressStickySave_ = prevSuppress;
            return;
        }
    }

    // 切换了工具或存档不含该工具节点时重建视图
    if (view != nullptr)
    {
        view->onStateChanged = nullptr;
        removeChildComponent (view.get());
        view.reset();
    }
    setTool (kind, true, true);

    suppressStickySave_ = prevSuppress;
    refreshControlPanel();
}
