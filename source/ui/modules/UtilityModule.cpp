#include "source/ui/modules/UtilityModule.h"

#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

using y2k::util::ToolKind;

// ==========================================================
// UtilityModule（小工具模块）
// ==========================================================

namespace
{
    constexpr const char* kToolParam = "tool";
}

UtilityModule::UtilityModule()
    : ModulePanel (ModuleType::utility)
{
    setMinSize (120, 96);
    setDefaultSize (304, 288);
    setControlPanelEnabled (true);

    // 交互型模块：点击按钮 / 输入框时不要触发 Toybox 的点击彩蛋
    getProperties().set ("toy.optOut", true);

    themeToken = PinkXP::subscribeThemeChanged ([this]
    {
        syncBackdropMode();
        if (view != nullptr)
            view->themeChanged();
        if (auto* cache = getCachedComponentImage())
            cache->invalidateAll();
        repaint();
    });

    chromaRevealToken = PinkXP::subscribeChromaRevealChanged ([this] (juce::Component* prev, juce::Component* next)
    {
        if (prev == this || next == this || next == nullptr)
        {
            syncBackdropMode();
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
    if (tool == ToolKind::notes && view != nullptr)
    {
        const bool hadPendingEdit = view->consumePendingUserEdit();
        if (hadPendingEdit)
        {
            saveStickyNotesIfPrimary();
        }
        else if (notesRegistered_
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
    setOpaque (! transparent);
    y2k::ui::setGlSafeImageCache (*this, true);

    if (view != nullptr)
    {
        const bool hideInteractive = transparent && ! PinkXP::isChromaRevealed (*this);
        view->setBackdropChromeHidden (hideInteractive);
    }
    if (auto* cache = getCachedComponentImage())
        cache->invalidateAll();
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

    const bool prevSuppress = suppressStickySave_;
    suppressStickySave_ = true;

    bool isPrimaryNotesNow = false;
    if (kind == ToolKind::notes && ! y2k::ui::ModuleStickyBackup::isSuppressed())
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
    layoutContent (getContentBounds());
    updateTitle();
    syncBackdropMode();
    repaint();
}

// ----------------------------------------------------------
// 布局 / 绘制
// ----------------------------------------------------------
void UtilityModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    if (view != nullptr)
        view->setBounds (contentBounds.reduced (6));
}

void UtilityModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto& tokens = PinkXP::getSkinTokens();
    if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (contentBounds);
    }
    else if (! PinkXP::isTransparentBackdrop())
    {
        if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
        {
            const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
            juce::ColourGradient grad (PinkXP::face.interpolatedWith (juce::Colours::white, isDark ? 0.05f : 0.11f),
                                       0.0f, (float) contentBounds.getY(),
                                       PinkXP::face.interpolatedWith (juce::Colours::black, isDark ? 0.06f : 0.04f),
                                       0.0f, (float) contentBounds.getBottom(), false);
            grad.addColour (0.38, PinkXP::face.interpolatedWith (juce::Colours::white, isDark ? 0.03f : 0.06f));
            grad.addColour (0.52, PinkXP::face.interpolatedWith (juce::Colours::black, isDark ? 0.03f : 0.02f));
            g.setGradientFill (grad);
            g.fillRect (contentBounds);
        }
        else if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
        {
            const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
            juce::ColourGradient grad (PinkXP::face.interpolatedWith (juce::Colours::white, isDark ? 0.06f : 0.15f),
                                       0.0f, (float) contentBounds.getY(),
                                       PinkXP::face.interpolatedWith (juce::Colours::black, isDark ? 0.05f : 0.03f),
                                       0.0f, (float) contentBounds.getBottom(), false);
            g.setGradientFill (grad);
            g.fillRect (contentBounds);
        }
        else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube
                 || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
        {
            const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
            const float darken = (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
                                     ? (isDark ? 0.16f : 0.07f)
                                     : (isDark ? 0.10f : 0.03f);
            g.setColour (PinkXP::face.interpolatedWith (juce::Colours::black, darken));
            g.fillRect (contentBounds);
        }
        else
        {
            g.setColour (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel ? PinkXP::btnFace : PinkXP::face);
            g.fillRect (contentBounds);
        }
    }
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
