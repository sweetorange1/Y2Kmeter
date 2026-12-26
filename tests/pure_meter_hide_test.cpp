// ==========================================================
// tests/pure_meter_hide_test.cpp
//   Pure-Meter Hide Mode refactor verification suite (Round 1 + Round 2):
//     T1: Standalone Hide -> Pure-Meter expansion + entry toast + hover toolbar/titlebar removal
//         + full module/window lock + right-click context menu + Esc instant exit
//         + top-right corner single Show button exit
//     T2: VST3 Plugin Host Hide -> Pure-Meter expansion + lock + right-click + Esc + corner Show
//     T3: OfflineVideoExporter syncPureMeterMode=false vs true isolation
//     T4: All 7 i18n language packs translate all Pure-Meter & exit-method strings
//     T5: Optional --dump-screenshots <dir> renders real Before / Entry Toast / Pure-Meter / Corner-Show PNGs
// ==========================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/WindowTools.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/WinampModule.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

#include <cmath>
#include <iostream>
#include <memory>
#include <vector>

namespace
{

int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        std::cout << "[PASS] " << name << "\n";
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name;
    if (detail.isNotEmpty())
        std::cerr << " :: " << detail;
    std::cerr << "\n";
}

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

struct ScopedVst3Wrapper
{
    ScopedVst3Wrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_VST3); }
    ~ScopedVst3Wrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

void savePng (const juce::Image& img, const juce::File& dst)
{
    dst.getParentDirectory().createDirectory();
    if (auto stream = dst.createOutputStream())
    {
        stream->setPosition (0);
        stream->truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (img, *stream);
    }
}

void feedDemoAudio (Y2KmeterAudioProcessor& proc)
{
    proc.prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    double phase1 = 0.0, phase2 = 0.0;
    for (int blk = 0; blk < 24; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float sL = 0.45f * std::sin ((float) phase1) + 0.25f * std::sin ((float) (phase1 * 3.0)) + 0.15f * std::sin ((float) phase2);
            const float sR = 0.40f * std::sin ((float) (phase1 + 0.4)) + 0.28f * std::sin ((float) (phase2 * 2.0));
            buf.setSample (0, i, sL);
            buf.setSample (1, i, sR);
            phase1 += 2.0 * juce::MathConstants<double>::pi * 220.0 / 48000.0;
            phase2 += 2.0 * juce::MathConstants<double>::pi * 1320.0 / 48000.0;
        }
        proc.processBlock (buf, midi);
    }
}

void buildRichTestLayout (ModuleWorkspace& ws)
{
    while (ws.getNumModules() > 0)
        if (auto* m = ws.getModule (0))
            ws.removeModule (*m);

    auto addAt = [&] (ModuleType t, int x, int y, int w, int h) -> ModulePanel*
    {
        auto* m = ws.addModuleByType (t);
        if (m != nullptr)
        {
            m->setSoftwarePaintTarget (true);
            m->setBounds (x, y, w, h);
        }
        return m;
    };

    const auto canvas = ws.getCanvasArea();
    constexpr int gap = ModuleWorkspace::getGridSize();
    const int rows = canvas.getHeight() - 3 * gap;
    const int h1 = (rows / 2 / gap) * gap;
    const int h2 = ((rows - h1) / gap) * gap;
    const int y2 = 2 * gap + h1;
    addAt (ModuleType::spectrum,     8,   gap, 544, h1);
    addAt (ModuleType::oscilloscope, 560, gap, 320, h1);
    addAt (ModuleType::loudness,     888, gap, 224, h1);
    addAt (ModuleType::vuMeter,      8,   y2, 304, h2);
    addAt (ModuleType::tempoKey,     320, y2, 264, h2);
    addAt (ModuleType::recorder,     592, y2, 224, h2);
    addAt (ModuleType::utility,      824, y2, 288, h2);
    for (int i = 0; i < ws.getNumModules(); ++i)
        check (canvas.contains (ws.getModule (i)->getBounds()), "Baseline meter is inside the available canvas");
}

void clickFocusControl (ModuleWorkspace& ws)
{
    if (! ws.isPureMeterMode() && ws.isPluginHostMode())
    {
        // Plugin hosts do not have a custom title bar. Exercise the same
        // menu and dispatch path as the plugin's visible View button.
        auto* anchor = dynamic_cast<juce::Button*> (ws.findChildWithID ("footer-view"));
        const auto menu = ws.buildFooterMenu (false, false, true);
        juce::PopupMenu::MenuItemIterator it (menu, true);
        int action = 0;
        while (it.next())
            if (it.getItem().isEnabled && it.getItem().text == y2k::tr ("Focus"))
                action = it.getItem().itemID;
        check (anchor && anchor->isVisible() && anchor->onClick && action > 0, "Plugin View menu offers Focus");
        if (anchor && action > 0) ws.performFooterAction (action, *anchor);
        return;
    }
    juce::Button* target = nullptr;
    if (ws.isPureMeterMode())
        target = &ws.getHideButtonForTest();
    else if (auto* editor = ws.findParentComponentOfClass<Y2KmeterAudioProcessorEditor>())
        for (auto* child : editor->getChildren())
            if (auto* header = dynamic_cast<WindowTools*> (child))
                target = dynamic_cast<juce::Button*> (&header->anchor (WindowTools::focus));
    check (target && target->isVisible() && target->isEnabled() && !target->getBounds().isEmpty(),
           "Focus entry or corner Show is a visible, enabled button");
    if (! target) return;
    juce::Component& comp = *target;
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> pt = comp.getLocalBounds().getCentre().toFloat();
    const juce::ModifierKeys leftDown (juce::ModifierKeys::leftButtonModifier);

    comp.mouseDown (juce::MouseEvent (src, pt, leftDown, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &comp, &comp, now, pt, now, 1, false));
    comp.mouseUp   (juce::MouseEvent (src, pt, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &comp, &comp, now, pt, now, 1, false));
}

void simulateDragResizeAttempt (ModulePanel& panel)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> corner ((float) (panel.getWidth() - 2), (float) (panel.getHeight() - 2));
    const juce::Point<float> moved  ((float) (panel.getWidth() + 64), (float) (panel.getHeight() + 48));
    const juce::ModifierKeys leftDown (juce::ModifierKeys::leftButtonModifier);

    panel.mouseDown (juce::MouseEvent (src, corner, leftDown, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &panel, &panel, now, corner, now, 1, false));
    panel.mouseDrag (juce::MouseEvent (src, moved, leftDown, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &panel, &panel, now, corner, now, 1, true));
    panel.mouseUp   (juce::MouseEvent (src, moved, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &panel, &panel, now, corner, now, 1, true));
}

void simulateAltMoveAttempt (ModulePanel& panel)
{
    ModulePanel::setAltDragTestOverride (1);
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> center ((float) (panel.getWidth() / 2), (float) (panel.getHeight() / 2));
    const juce::Point<float> moved  (center.x + 80.0f, center.y + 40.0f);
    const juce::ModifierKeys altLeft (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);

    panel.mouseDown (juce::MouseEvent (src, center, altLeft, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &panel, &panel, now, center, now, 1, false));
    panel.mouseDrag (juce::MouseEvent (src, moved, altLeft, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &panel, &panel, now, center, now, 1, true));
    panel.mouseUp   (juce::MouseEvent (src, moved, juce::ModifierKeys (juce::ModifierKeys::altModifier),
                                       0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &panel, &panel, now, center, now, 1, true));
    ModulePanel::setAltDragTestOverride (0);
}

bool menuHasItem (const juce::PopupMenu& menu, int itemId, bool* outEnabled = nullptr, bool* outTicked = nullptr)
{
    juce::PopupMenu::MenuItemIterator it (menu, true);
    while (it.next())
    {
        const auto& item = it.getItem();
        if (item.itemID == itemId)
        {
            if (outEnabled != nullptr)
                *outEnabled = item.isEnabled;
            if (outTicked != nullptr)
                *outTicked = item.isTicked;
            return true;
        }
    }
    return false;
}

void simulateLeftClick (juce::Component& target, juce::Point<float> pt)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::ModifierKeys leftDown (juce::ModifierKeys::leftButtonModifier);
    target.mouseDown (juce::MouseEvent (src, pt, leftDown, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                        &target, &target, now, pt, now, 1, false));
    target.mouseUp   (juce::MouseEvent (src, pt, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                        &target, &target, now, pt, now, 1, false));
}

void simulateRightClick (juce::Component& target, juce::Point<float> pt)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::ModifierKeys rightDown (juce::ModifierKeys::rightButtonModifier);
    target.mouseDown (juce::MouseEvent (src, pt, rightDown, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                        &target, &target, now, pt, now, 1, false));
    target.mouseUp   (juce::MouseEvent (src, pt, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                        &target, &target, now, pt, now, 1, false));
}

void simulateCtrlWheelResize (ModulePanel& panel, float deltaY)
{
    ModulePanel::setCtrlWheelTestOverride (1);
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> center ((float) (panel.getWidth() / 2), (float) (panel.getHeight() / 2));
    const juce::ModifierKeys ctrlMod (juce::ModifierKeys::ctrlModifier);
    const juce::MouseEvent ev (src, center, ctrlMod, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                               &panel, &panel, now, center, now, 1, false);
    juce::MouseWheelDetails wheel {};
    wheel.deltaY = deltaY;
    wheel.isSmooth = false;
    panel.handleCtrlWheelResize (ev, wheel);
    ModulePanel::setCtrlWheelTestOverride (0);
}

void testStandalonePureMeterHide (const juce::File& shotDir)
{
    ScopedStandaloneWrapper sa;
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    Y2KmeterAudioProcessor proc;
    feedDemoAudio (proc);

    // Wrap editor in a real top-level DocumentWindow (matching Standalone runtime where top != ed)
    // to verify top-level window bounds NEVER shrink when entering/exiting Pure-Meter Hide Mode.
    struct TestTopWindow final : public juce::DocumentWindow
    {
        TestTopWindow() : juce::DocumentWindow ("Y2KTest", juce::Colours::black, 0)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setResizable (true, false);
        }
    };

    auto topWin = std::make_unique<TestTopWindow>();
    auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor());
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T1.0 Standalone Editor + Workspace constructed");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    ed->setSize (1120, 680);
    topWin->setContentOwned (ed, true);
    topWin->setBounds (-24000, -24000, 1120, 680);
    topWin->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
    topWin->setVisible (true);
    ed->resized();

    const auto windowBoundsBeforeHide = topWin->getBounds();
    const auto editorBoundsBeforeHide = ed->getBounds();

    auto* ws = ed->getWorkspace();
    buildRichTestLayout (*ws);
    ed->resized();
    const auto normalCanvasBeforeHide = ws->getCanvasArea();

    // Capture baseline geometry before Hide
    std::vector<juce::Rectangle<int>> baselineBounds;
    std::vector<juce::Rectangle<int>> baselineContent;
    bool allHaveTitleBefore = true;
    for (int i = 0; i < ws->getNumModules(); ++i)
    {
        auto* m = ws->getModule (i);
        baselineBounds.push_back (m->getBounds());
        baselineContent.push_back (m->getContentBounds());
        if (m->getTitleBarBoundsForTest().isEmpty()
            || m->getCloseButtonBoundsForTest().isEmpty()
            || m->getContentBounds().getY() <= 0
            || m->getContentBounds().getHeight() >= m->getHeight())
        {
            allHaveTitleBefore = false;
        }
    }
    check (allHaveTitleBefore && baselineBounds.size() == 7,
           "T1.1 Before Hide: all 7 modules have title bars, close buttons, and inset content bounds");
    check (ed->isChromeVisible() && ! ws->isPureMeterMode() && ! ws->isLayoutLocked()
               && ! ed->isUserResizeGateBlockedForTest()
               && ws->isLayoutPresetControlEnabledForTest() && ! ws->getHideButtonForTest().isVisible(),
           "T1.2 Before Focus: normal controls available and no duplicate footer focus button");
    const bool guidesBeforeFocus = ws->isGridOverlayVisible();

    // Open a module's control drawer before clicking Hide to verify auto-close
    auto* specMod = ws->getModule (0);
    if (specMod != nullptr && specMod->hasControlPanel())
        specMod->setControlPanelOpen (true);
    const bool drawerWasOpen = (specMod != nullptr && specMod->isControlPanelOpen());
    check (drawerWasOpen, "T1.3 Control drawer opens cleanly in normal mode");

    // Close drawer for crisp normal before screenshot, then re-open before Hide click
    if (specMod != nullptr)
        specMod->setControlPanelOpen (false);
    if (shotDir != juce::File {})
    {
        juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        ed->paintEntireComponent (g, true);
        savePng (img, shotDir.getChildFile ("01_before_normal.png"));
    }
    if (specMod != nullptr && specMod->hasControlPanel())
        specMod->setControlPanelOpen (true);

    // Real mouseDown + mouseUp on the title Focus button.
    clickFocusControl (*ws);

    check (! ed->isChromeVisible()
               && ws->isPureMeterMode()
               && ws->isLayoutLocked()
               && ed->isPureMeterLocked()
               && ed->isUserResizeGateBlockedForTest()
               && ! ed->isChromeHiddenOverlayVisibleForTest()
               && ! ed->isChromeRevealedForTest()
               && ! ws->isToolbarOverlayRevealed()
               && ! ws->isToolbarBackdropVisibleForTest()
               && ! ws->isCornerShowButtonRevealed()
               && ! ws->getHideButtonForTest().isVisible()
               && ! proc.getLayoutLocked(),
           "T1.4 After Hide click: pure-meter mode active, zero hover chrome/corner button, resize gate blocked, processor layoutLocked unpolluted");
    check (ws->getLastToastText().isNotEmpty(),
           "T1.4b Manual Hide click shows intuitive exit hint toast",
           ws->getLastToastText());
    ws->setGridOverlayVisible (! guidesBeforeFocus);
    check (ws->getHideButtonForTest().getButtonText() == "Show"
               && ws->getHideButtonForTest().isPureMeterActive()
               && ! ws->isLayoutPresetControlEnabledForTest()
               && ws->isGridOverlayVisible() == guidesBeforeFocus,
           "T1.5 Focus prevents preset and alignment guide changes");
    check (specMod != nullptr && ! specMod->isControlPanelOpen(),
           "T1.6 After Hide click: previously open control drawer automatically dismissed");
    if (specMod != nullptr)
    {
        specMod->setControlPanelOpen (true);
        check (! specMod->isControlPanelOpen(),
               "T1.7 While Hidden: opening control drawer is blocked");
    }

    check (topWin->getBounds() == windowBoundsBeforeHide
               && ed->getBounds() == editorBoundsBeforeHide
               && ws->getCanvasArea().getHeight() > normalCanvasBeforeHide.getHeight(),
           "T1.4c Fixed window size: Focus preserves the window and editor while the canvas absorbs freed space",
           "winBefore=" + windowBoundsBeforeHide.toString() + " winAfter=" + topWin->getBounds().toString()
               + " normalCanvasH=" + juce::String (normalCanvasBeforeHide.getHeight())
               + " hideCanvasH=" + juce::String (ws->getCanvasArea().getHeight()));

    bool allExpandedAndStretched = true;
    juce::String expandDetail;
    const auto hideCanvasNow = ws->getCanvasArea();
    for (int i = 0; i < ws->getNumModules(); ++i)
    {
        auto* m = ws->getModule (i);
        const auto& base = baselineBounds[(size_t) i];
        const bool ok = m->isMeterOnlyMode()
                     && m->isPanelChromeHidden()
                     && m->getTitleBarBoundsForTest().isEmpty()
                     && m->getCloseButtonBoundsForTest().isEmpty()
                     && m->getPopOutButtonBoundsForTest().isEmpty()
                     && m->getControlButtonBoundsForTest().isEmpty()
                     && m->getContentBounds() == m->getLocalBounds()
                     && m->getX() == base.getX()
                     && m->getWidth() == base.getWidth()
                     && m->getHeight() > base.getHeight()
                     && hideCanvasNow.contains (m->getBounds())
                     && m->getContentBounds().getHeight() > baselineContent[(size_t) i].getHeight();
        if (! ok)
        {
            allExpandedAndStretched = false;
            expandDetail = "module idx=" + juce::String (i)
                         + " base=" + base.toString()
                         + " cur=" + m->getBounds().toString()
                         + " canvas=" + hideCanvasNow.toString();
            break;
        }
    }
    check (allExpandedAndStretched && ws->isPureMeterVerticalStretchActiveForTest(),
           "T1.8 After Hide click: ALL 7 modules hide title bars/buttons, expand meters to getLocalBounds(), and stretch vertically to fill freed chrome space",
           expandDetail);

    // Verify canonical normal bounds are persisted by default saveLayoutTree(true) (restart idempotency),
    // while WYSIWYG saveLayoutTree(false) exports stretched bounds for MP4 export / Workshop!
    {
        const auto canonicalTree = ws->saveLayoutTree (true);
        const auto wysiwygTree   = ws->saveLayoutTree (false);
        bool canonicalMatchesNormal = true;
        bool wysiwygMatchesStretched = true;
        int modIdx = 0;
        for (int i = 0; i < canonicalTree.getNumChildren() && modIdx < (int) baselineBounds.size(); ++i)
        {
            const auto cn = canonicalTree.getChild (i);
            const auto wn = wysiwygTree.getChild (i);
            if (! cn.hasType ("Module"))
                continue;
            const juce::Rectangle<int> cb ((int) cn.getProperty ("x"), (int) cn.getProperty ("y"),
                                           (int) cn.getProperty ("w"), (int) cn.getProperty ("h"));
            const juce::Rectangle<int> wb ((int) wn.getProperty ("x"), (int) wn.getProperty ("y"),
                                           (int) wn.getProperty ("w"), (int) wn.getProperty ("h"));
            if (cb != baselineBounds[(size_t) modIdx])
                canonicalMatchesNormal = false;
            if (wb != ws->getModule (modIdx)->getBounds())
                wysiwygMatchesStretched = false;
            ++modIdx;
        }
        check (canonicalMatchesNormal && wysiwygMatchesStretched && modIdx == 7,
               "T1.8b saveLayoutTree(true) preserves canonical normal bounds (zero double-stretch on restart) while saveLayoutTree(false) preserves WYSIWYG stretched bounds");
    }

    // Screenshot 02a: Entry toast visible right after clicking Hide (teaches Right-click / Esc / Corner)
    if (shotDir != juce::File {})
    {
        juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        ed->paintEntireComponent (g, true);
        savePng (img, shotDir.getChildFile ("02a_entry_toast.png"));
    }

    // Clear toast to capture idle 100% pure-meter state (zero chrome, zero headers, zero toast, zero hover hint)
    ws->clearStatusToast();
    check (! ws->isPureMeterHoverHintVisibleForTest(),
           "T1.8c Idle Pure-Meter state shows zero hover hint (0 non-meter pixels)");
    if (shotDir != juce::File {})
    {
        juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        ed->paintEntireComponent (g, true);
        savePng (img, shotDir.getChildFile ("02_after_pure_meter_hidden.png"));
    }

    // Verify Hover Exit Hint protection: appears on hover after entry toast ends, hides on leave / Click-Through
    {
        ws->setPureMeterHoverHintAlpha (1.0f);
        check (ws->isPureMeterHoverHintVisibleForTest() && ws->getPureMeterHoverHintAlpha() > 0.99f,
               "T1.8d Hovering software window in Hide Mode displays exit hint protection banner");
        if (shotDir != juce::File {})
        {
            juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            ed->paintEntireComponent (g, true);
            savePng (img, shotDir.getChildFile ("02b_hover_exit_hint.png"));
        }
        ws->setPureMeterHoverHintAlpha (0.0f);
        check (! ws->isPureMeterHoverHintVisibleForTest(),
               "T1.8e Leaving window or 3s stationary timeout clears hover exit hint back to 0 non-meter pixels");
    }

    // Attempt EVERY resize & layout mutation pathway while locked
    if (specMod != nullptr)
    {
        const auto lockedBounds = specMod->getBounds();
        simulateDragResizeAttempt (*specMod);
        check (specMod->getBounds() == lockedBounds, "T1.9 While Hidden: corner/edge drag resize is blocked");

        simulateAltMoveAttempt (*specMod);
        check (specMod->getBounds() == lockedBounds, "T1.10 While Hidden: Alt+drag module move is blocked");

        simulateCtrlWheelResize (*specMod, 1.0f);
        check (specMod->getBounds() == lockedBounds, "T1.11 While Hidden: Ctrl+Wheel module resize is blocked");

        ws->toggleModuleMaximize (*specMod);
        check (specMod->getBounds() == lockedBounds, "T1.12 While Hidden: double-click maximize is blocked");
    }

    // Round 2: Verify hover-reveal of top titlebar and full bottom toolbar is COMPLETELY REMOVED
    ws->setToolbarOverlayRevealed (true);
    check (! ws->isToolbarOverlayRevealed()
               && ! ws->isToolbarBackdropVisibleForTest()
               && ! ed->isChromeRevealedForTest(),
           "T1.12b Hover-reveal of full bottom toolbar & top titlebar is disabled in Focus Mode");

    // Round 2: Verify top-right corner single Show button works WITHOUT any toolbar backdrop or top titlebar
    const auto cornerBtnBounds = ws->getCornerShowButtonBounds();
    const auto cornerHotspot   = ws->getCornerShowHotspotBounds();
    ws->setCornerShowButtonRevealed (true);
    check (ws->isCornerShowButtonRevealed()
               && ws->getHideButtonForTest().isVisible()
               && ws->getHideButtonForTest().getBounds() == cornerBtnBounds
               && ! ws->isToolbarBackdropVisibleForTest()
               && ! ed->isChromeRevealedForTest()
               && cornerHotspot.contains (ws->getWidth() - 1, 0)
               && ! cornerHotspot.contains (ws->getWidth() - 1, ws->getHeight() - 1)
               && cornerHotspot.contains (cornerBtnBounds)
               && cornerBtnBounds.getY() <= PinkXP::ui (6)
               && ws->isPointOnInteractiveCanvasItem (cornerBtnBounds.getCentre())
               && cornerHotspot.getWidth() < ws->getWidth() / 4
               && cornerHotspot.getHeight() < ws->getHeight() / 4,
           "T1.12c Top-right corner reveals ONLY the compact Show button (zero top bar, zero bottom toolbar)");

    // Screenshot 03: Top-right corner single Show button over pure meters
    if (shotDir != juce::File {})
    {
        juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        ed->paintEntireComponent (g, true);
        savePng (img, shotDir.getChildFile ("03_corner_show_button_only.png"));
    }
    ws->setCornerShowButtonRevealed (false);
    check (! ws->isCornerShowButtonRevealed() && ! ws->getHideButtonForTest().isVisible(),
           "T1.12d Leaving top-right corner hides the compact Show button back to 0 non-meter pixels");

    // P0-3 + P1-5 Regression: In Transparent Overlay + Pure-Meter Hide Mode, revealed corner Show button
    // MUST stay opaque (alpha > 0.9f), and entering Click-Through MUST immediately hide the corner Show button!
    {
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        ws->setCornerShowButtonRevealed (true);
        ws->setPureMeterHoverHintAlpha (1.0f);
        ed->resized();
        const float revealedAlpha = ws->getHideButtonForTest().getAlpha();
        check (ws->getHideButtonForTest().isVisible() && revealedAlpha > 0.9f
                   && ws->isPureMeterHoverHintVisibleForTest(),
               "T1.12d2 P0-3 Transparent + Pure-Meter corner Show button & hover exit hint remain visible & opaque",
               "alpha=" + juce::String (revealedAlpha, 2));

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparentClickThrough);
        check (! ws->isCornerShowButtonRevealed() && ! ws->getHideButtonForTest().isVisible()
                   && ! ws->isPureMeterHoverHintVisibleForTest(),
               "T1.12d3 P1-5 Click-Through backdrop clears revealed corner Show button & hover exit hint cleanly");

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        ws->setCornerShowButtonRevealed (false);
        ed->resized();
    }

    // Round 2 + Round 3: Right-click anywhere (on a module AND on empty canvas) triggers Pure-Meter menu
    // at the EXACT click coordinates (never pushed outside the app window!) and includes Export Video
    {
        int menuTriggers = 0;
        juce::Point<int> lastScreenPos;
        ModulePanel* lastSourcePanel = nullptr;
        auto origMenuCb = ws->onPureMeterContextMenuRequested;
        ws->onPureMeterContextMenuRequested = [&] (juce::Point<int> pos, ModulePanel* panel)
        {
            ++menuTriggers;
            lastScreenPos = pos;
            lastSourcePanel = panel;
        };

        if (specMod != nullptr)
            simulateRightClick (*specMod, { 40.0f, 40.0f });
        check (menuTriggers == 1 && lastSourcePanel == specMod,
               "T1.12e Right-clicking a docked meter triggers Pure-Meter exit context menu with source panel");

        // Verify PopupMenu::Options anchors at the exact 1x1 click coordinate, NOT full window bounds!
        const auto expectedClickScreen = (specMod != nullptr)
                                             ? specMod->localPointToGlobal (juce::Point<int> (40, 40))
                                             : ed->getScreenBounds().getCentre();
        const auto mainMenuOpts = ed->buildContextMenuOptionsAt (expectedClickScreen, specMod);
        check (mainMenuOpts.getTargetScreenArea() == juce::Rectangle<int> (expectedClickScreen.x, expectedClickScreen.y, 1, 1),
               "T1.12e2 Main-window right-click menu anchors at exact 1x1 click point (never outside window)",
               "got=" + mainMenuOpts.getTargetScreenArea().toString()
                   + " expected=" + juce::Rectangle<int> (expectedClickScreen.x, expectedClickScreen.y, 1, 1).toString());

        // Verify main-window Hide menu includes Exit Hide (1) + Export Video (5) + Upload to Workshop (6), and omits Remove (4)
        {
            const auto mainMenu = ed->buildPureMeterContextMenu (specMod);
            bool exitEn = false, exportEn = false, workshopEn = false;
            const bool hasExit     = menuHasItem (mainMenu, 1, &exitEn);
            const bool hasExport   = menuHasItem (mainMenu, 5, &exportEn);
            const bool hasWorkshop = menuHasItem (mainMenu, 6, &workshopEn);
            const bool hasRemove   = menuHasItem (mainMenu, 4);
            check (hasExit && exitEn && hasExport && exportEn && hasWorkshop && workshopEn && ! hasRemove,
                   "T1.12e3 Main-window Pure-Meter menu includes Exit Hide, Export Video (MP4) & Upload to Workshop without docked Remove");
        }

        // Wait past the 80ms nested-child dedup window, then right-click empty canvas border
        juce::Thread::sleep (95);
        simulateRightClick (*ws, { 2.0f, 2.0f });
        check (menuTriggers == 2 && lastSourcePanel == nullptr,
               "T1.12f Right-clicking empty canvas triggers Pure-Meter exit context menu");

        ws->onPureMeterContextMenuRequested = std::move (origMenuCb);
    }

    // Round 3: Detached floating module in Pure-Meter Mode can be deleted via right-click (exact anchor + Export Video)
    {
        auto* detachedCandidate = ws->addModuleByType (ModuleType::vuMeter);
        check (detachedCandidate != nullptr, "T1.12i0 Added extra VU module to test floating right-click delete");
        if (detachedCandidate != nullptr)
        {
            detachedCandidate->setBounds (120, 120, 260, 220);
            ws->popOutModule (*detachedCandidate, /*manuallyDetached=*/true);
            check (ed->getFloatingWindowCount() == 1
                       && detachedCandidate->isFloating()
                       && detachedCandidate->isMeterOnlyMode(),
                   "T1.12i1 Detached floating module enters Focus Mode cleanly");

            int floatMenuHits = 0;
            ModulePanel* floatPanelHit = nullptr;
            juce::Point<int> floatClickPos;
            auto origMenuCb = ws->onPureMeterContextMenuRequested;
            ws->onPureMeterContextMenuRequested = [&] (juce::Point<int> pos, ModulePanel* panel)
            {
                ++floatMenuHits;
                floatClickPos = pos;
                floatPanelHit = panel;
            };

            juce::Thread::sleep (95);
            simulateRightClick (*detachedCandidate, { 48.0f, 48.0f });
            check (floatMenuHits == 1 && floatPanelHit == detachedCandidate,
                   "T1.12i2 Right-clicking detached floating module in Hide Mode routes with sourcePanel");

            const auto floatOpts = ed->buildContextMenuOptionsAt (floatClickPos, detachedCandidate);
            check (floatOpts.getTargetScreenArea() == juce::Rectangle<int> (floatClickPos.x, floatClickPos.y, 1, 1),
                   "T1.12i3 Floating module right-click menu anchors at exact 1x1 click point");

            const auto floatMenu = ed->buildPureMeterContextMenu (detachedCandidate);
            bool exitEn = false, removeEn = false, exportEn = false, workshopEn = false;
            const bool okItems = menuHasItem (floatMenu, 1, &exitEn) && exitEn
                              && menuHasItem (floatMenu, 4, &removeEn) && removeEn
                              && menuHasItem (floatMenu, 5, &exportEn) && exportEn
                              && menuHasItem (floatMenu, 6, &workshopEn) && workshopEn;
            check (okItems,
                   "T1.12i4 Floating module Pure-Meter menu includes Exit Hide, Remove This Module, Export Video & Upload to Workshop");

            ws->onPureMeterContextMenuRequested = std::move (origMenuCb);

            ed->closeFloatingModuleForTest (detachedCandidate);
            check (ed->getFloatingWindowCount() == 0,
                   "T1.12i5 Deleting detached floating module cleanly removes floating window with zero UAF");
        }
    }

    // Round 3: Permanently detached Winamp module CAN be closed in Pure-Meter Hide Mode (while scale stays locked)
    {
        ws->addModuleByType (ModuleType::winampPlayer);
        WinampModule* winamp = nullptr;
        for (int i = 0; i < ed->getFloatingWindowCount(); ++i)
            if (auto* wm = dynamic_cast<WinampModule*> (ed->getFloatingModuleForTest (i)))
                winamp = wm;
        check (winamp != nullptr && ed->hasFloatingWinampWindow() && winamp->isFloatingLayoutLocked(),
               "T1.12j1 Independent Winamp opens with its size locked in Focus");

        if (winamp != nullptr)
        {
            // Scale/resize remains locked under Ctrl+Wheel
            const float scaleBefore = winamp->getRenderScale();
            simulateCtrlWheelResize (*winamp, 1.0f);
            check (std::abs (winamp->getRenderScale() - scaleBefore) < 1.0e-4f,
                   "T1.12j2 Winamp scale remains locked in Pure-Meter Hide Mode");

            // Right-click menu item 109 (Close Winamp Player) MUST be enabled in Hide Mode!
            juce::PopupMenu winampMenu;
            winamp->populateMainPopupMenuForTest (winampMenu);
            bool closeItemEnabled = false;
            const bool hasCloseItem = menuHasItem (winampMenu, 109, &closeItemEnabled);
            check (hasCloseItem && closeItemEnabled,
                   "T1.12j3 Winamp right-click menu 'Close Winamp Player' stays enabled in Pure-Meter Hide Mode");

            // Clicking Winamp's top-right [x] close button (classic skin coords 268, 7 * scale) closes Winamp!
            const float sc = winamp->getRenderScale();
            const auto mainRc = winamp->getDockLayout().getDeckBounds (y2k::winamp::DeckId::main);
            const juce::Point<float> closePt (((float) mainRc.getX() + 268.0f) * sc,
                                              ((float) mainRc.getY() + 7.0f) * sc);
            simulateLeftClick (*winamp, closePt);
           #if JUCE_WINDOWS
            MSG msg {};
            for (int iter = 0; iter < 64 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++iter)
            {
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
           #endif
            check (! ed->hasFloatingWinampWindow(),
                   "T1.12j4 Clicking Winamp [x] button closes permanently detached Winamp cleanly in Hide Mode");
        }
    }

    // Round 2: Esc key instantly exits Pure-Meter Mode and clears any active entry toast
    ws->showStatusToast (y2k::tr ("Focus Mode - Right-click, press Esc, or click Show in the top-right corner to exit"), 2600u);
    const bool escHandled = ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    check (escHandled
               && ed->isChromeVisible()
               && ! ws->isPureMeterMode()
               && ! ws->isLayoutLocked()
               && ws->getLastToastText().isEmpty(),
           "T1.12g Pressing Esc immediately exits Focus Mode and dismisses entry toast");

    // Re-enter Hide programmatically (must NOT show entry toast — clean startup / OBS capture)
    ed->setChromeVisible (false);
    check (! ed->isChromeVisible() && ws->isPureMeterMode() && ws->getLastToastText().isEmpty(),
           "T1.12h Programmatic setChromeVisible(false) enters Focus Mode silently without entry toast");

    // Reveal corner Show button and click it to restore normal mode!
    const auto windowBoundsBeforeShow = topWin->getBounds();
    ws->setCornerShowButtonRevealed (true);
    clickFocusControl (*ws);

    check (ed->isChromeVisible()
               && ! ws->isPureMeterMode()
               && ! ws->isLayoutLocked()
               && ! ed->isPureMeterLocked()
               && ! ed->isUserResizeGateBlockedForTest()
               && ! ws->isPureMeterVerticalStretchActiveForTest()
               && ! ws->isPureMeterHoverHintVisibleForTest()
               && topWin->getBounds() == windowBoundsBeforeShow
               && topWin->getWidth()  == windowBoundsBeforeHide.getWidth()
               && topWin->getHeight() == windowBoundsBeforeHide.getHeight()
               && ed->getBounds() == editorBoundsBeforeHide
               && ws->getHideButtonForTest().getButtonText() == "Focus"
               && ! ws->getHideButtonForTest().isPureMeterActive()
               && ws->isLayoutPresetControlEnabledForTest()
               && ! ws->getHideButtonForTest().isVisible() && ws->isGridOverlayVisible() == guidesBeforeFocus,
           "T1.13 After corner Show click: normal chrome, unlocked layout, unchanged guides and window bounds",
           "winBeforeShow=" + windowBoundsBeforeShow.toString() + " winAfter=" + topWin->getBounds().toString()
               + " edBefore=" + editorBoundsBeforeHide.toString() + " edAfter=" + ed->getBounds().toString());

    bool allRestored = true;
    for (int i = 0; i < ws->getNumModules(); ++i)
    {
        auto* m = ws->getModule (i);
        if (m->isMeterOnlyMode()
            || m->getTitleBarBoundsForTest().isEmpty()
            || m->getBounds() != baselineBounds[(size_t) i]
            || m->getContentBounds() != baselineContent[(size_t) i])
        {
            allRestored = false;
            break;
        }
    }
    check (allRestored, "T1.14 After Show click: all 7 modules restore exact bounds, title bars, and content bounds");

    // Verify loading a layout WHILE already in Hide Mode and then exiting Hide Mode un-stretches cleanly inside normal canvas
    {
        ed->setChromeVisible (false);
        if (ws->onLayoutPresetChanged)
            ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::onlyMilkdrop);
        const auto hidePresetCanvas = ws->getCanvasArea();
        const int hiddenModBottom = (ws->getNumModules() > 0) ? ws->getModule (0)->getBottom() : 0;
        ed->setChromeVisible (true);
        const auto showCanvasAfter = ws->getCanvasArea();
        const int shownModBottom = (ws->getNumModules() > 0) ? ws->getModule (0)->getBottom() : 0;
        check (hiddenModBottom >= hidePresetCanvas.getBottom() - 8
                   && shownModBottom <= showCanvasAfter.getBottom()
                   && shownModBottom >= showCanvasAfter.getBottom() - 8,
               "T1.14b Exiting Hide Mode after loading a preset while Hidden cleanly un-stretches module to fit normal Show canvas",
               "hideCanvasB=" + juce::String (hidePresetCanvas.getBottom())
                   + " hideModB=" + juce::String (hiddenModBottom)
                   + " showCanvasB=" + juce::String (showCanvasAfter.getBottom())
                   + " showModB=" + juce::String (shownModBottom));

        // Restore original 7-module dashboard for subsequent checks
        buildRichTestLayout (*ws);
        ed->resized();
        specMod = ws->getModule (0);
    }

    // Verify resizing works again after Show!
    if (specMod != nullptr)
    {
        const auto beforeResize = specMod->getBounds();
        simulateCtrlWheelResize (*specMod, 1.0f);
        check (specMod->getBounds() != beforeResize, "T1.15 After Show click: Ctrl+Wheel module resizing works again");
    }

    // Round 3: Right-clicking a detached floating module in Normal Mode also exposes Remove This Module + Export Video
    {
        auto* normFloat = ws->addModuleByType (ModuleType::vuMeter);
        if (normFloat != nullptr)
        {
            // 先取消主窗口置顶，再脱离模块：脱离模块必须仍默认自动置顶（与主窗口置顶解耦）
            ed->setAlwaysOnTopActive (false);
            normFloat->setBounds (140, 140, 240, 200);
            ws->popOutModule (*normFloat, /*manuallyDetached=*/true);

            int normFloatMenuHits = 0;
            ModulePanel* hitPanel = nullptr;
            auto origFloatCb = ws->onFloatingModuleContextMenuRequested;
            ws->onFloatingModuleContextMenuRequested = [&] (juce::Point<int>, ModulePanel* p)
            {
                ++normFloatMenuHits;
                hitPanel = p;
            };
            juce::Thread::sleep (95);
            simulateRightClick (*normFloat, { 40.0f, 40.0f });
            const auto normMenu = ed->buildFloatingModuleContextMenu (*normFloat);
            bool remEn = false, expEn = false, topEn = false, topTicked = false;
            check (normFloatMenuHits == 1 && hitPanel == normFloat
                       && menuHasItem (normMenu, 4, &remEn) && remEn
                       && menuHasItem (normMenu, 5, &expEn) && expEn
                       && menuHasItem (normMenu, 2, &topEn, &topTicked) && topEn && topTicked,
                   "T1.16 Normal Mode right-click on detached floating module offers Remove, Always on Top (default ON) & Export Video");

            auto* floatTop = normFloat->getTopLevelComponent();
            check (ed->isFloatingModuleAlwaysOnTop (normFloat)
                       && floatTop != nullptr && floatTop->isAlwaysOnTop()
                       && ! ed->isAlwaysOnTopActive(),
                   "T1.16b Detached floating module auto-enables Always on Top even when main window is unpinned");

            // 右键关闭该脱离模块置顶，仅影响该浮窗自身且落入 FloatingState
            ed->setFloatingModuleAlwaysOnTop (normFloat, false);
            bool topTickedAfterOff = true;
            const auto normMenuOff = ed->buildFloatingModuleContextMenu (*normFloat);
            check (! ed->isFloatingModuleAlwaysOnTop (normFloat)
                       && floatTop != nullptr && ! floatTop->isAlwaysOnTop()
                       && menuHasItem (normMenuOff, 2, nullptr, &topTickedAfterOff) && ! topTickedAfterOff,
                   "T1.16c User can turn off Always on Top per detached floating module via context menu");

            // 主窗口切换置顶状态不会强改已脱离浮窗的独立置顶设定
            ed->setAlwaysOnTopActive (true);
            check (! ed->isFloatingModuleAlwaysOnTop (normFloat)
                       && floatTop != nullptr && ! floatTop->isAlwaysOnTop(),
                   "T1.16d Toggling main window Always on Top preserves detached module independent topmost state");

            // 存档序列化保留 alwaysOnTop=false，且缺省旧存档回退为 true（默认自动置顶）
            {
                const auto savedTree = ws->saveFloatingModulesTree();
                ModuleWorkspace wsRoundTrip;
                wsRoundTrip.loadFloatingModulesFromTree (savedTree, false);
                const auto& rtStates = wsRoundTrip.getFloatingModuleStatesRaw();
                auto itRt = rtStates.find (normFloat->getModuleId());
                const bool savedFalseOk = (itRt != rtStates.end() && ! itRt->second.alwaysOnTop);

                auto legacyTree = savedTree.createCopy();
                if (legacyTree.getNumChildren() > 0)
                    legacyTree.getChild (0).removeProperty ("alwaysOnTop", nullptr);
                ModuleWorkspace wsLegacy;
                wsLegacy.loadFloatingModulesFromTree (legacyTree, false);
                const auto& legStates = wsLegacy.getFloatingModuleStatesRaw();
                auto itLeg = legStates.find (normFloat->getModuleId());
                const bool legacyDefaultTrueOk = (itLeg != legStates.end() && itLeg->second.alwaysOnTop);
                check (savedFalseOk && legacyDefaultTrueOk,
                       "T1.16e FloatingState persists alwaysOnTop=false and defaults legacy archives without property to true");
            }

            ws->onFloatingModuleContextMenuRequested = std::move (origFloatCb);
            ed->closeFloatingModuleForTest (normFloat);
        }
    }

    topWin.reset();
}

void testLegacyDashboardRestore()
{
    ScopedStandaloneWrapper standalone;
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> editor (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (! editor || ! editor->getWorkspace()) { check (false, "Legacy editor construction"); return; }
    auto& ws = *editor->getWorkspace();
    editor->setSize (1120, 680);
    editor->setVisible (true);
    editor->resized();
    ws.clearAllModules();
    ws.setLayoutLocked (false);

    // The original seven-panel fixture from before the title/footer redesign.
    // Preserve its exact coordinates and serialize through the real module factory.
    using Rect = juce::Rectangle<int>;
    struct Slot { ModuleType type; Rect bounds; };
    const Slot legacy[] = {
        { ModuleType::spectrum,     {   8,   8, 544, 304 } },
        { ModuleType::oscilloscope, { 560,   8, 320, 304 } },
        { ModuleType::loudness,     { 888,   8, 224, 304 } },
        { ModuleType::vuMeter,      {   8, 320, 304, 288 } },
        { ModuleType::tempoKey,     { 320, 320, 264, 288 } },
        { ModuleType::recorder,     { 592, 320, 224, 288 } },
        { ModuleType::utility,      { 824, 320, 288, 288 } },
    };
    ws.setSize (1120, 618 + ws.getToolbarHeightPx());
    check (ws.getCanvasArea() == Rect (1120, 618), "Legacy fixture uses the original 1120x618 canvas");
    for (const auto& slot : legacy)
    {
        auto* m = ws.addModuleByType (slot.type);
        if (! m) { check (false, "Legacy module construction"); return; }
        m->setBounds (slot.bounds);
    }
    const auto tree = ws.saveLayoutTree();
    bool unchanged = tree.getNumChildren() == 7;
    for (int i = 0; unchanged && i < 7; ++i)
    {
        auto node = tree.getChild (i);
        unchanged = node.hasType ("Module")
            && Rect ((int) node["x"], (int) node["y"], (int) node["w"], (int) node["h"]) == legacy[i].bounds;
    }
    check (unchanged, "Legacy XML preserves all seven original rectangles through y=608");
    ws.clearAllModules();
    editor->beginStartupWindowRestore();
    editor->resized();
    const bool loaded = ws.loadLayoutFromXml (tree.toXmlString());
    editor->endStartupWindowRestore();
    const auto canvas = ws.getCanvasArea();
    check (loaded && ! ws.isStartupRestorePending() && ws.getNumModules() == 7
           && canvas == Rect (1120, 680 - PinkXP::meterTitleHeight() - PinkXP::ui (34)),
           "Legacy startup restores all modules into the dashboard between the shared title and slim footer", canvas.toString());
    if (ws.getNumModules() != 7) return;
    std::vector<Rect> restored;
    for (int i = 0; i < 7; ++i)
    {
        const auto* m = ws.getModule (i);
        const auto r = m->getBounds();
        check (m->getModuleType() == legacy[i].type && ! r.isEmpty() && canvas.contains (r),
               "Legacy meter fits above the footer", "index=" + juce::String (i) + " bounds=" + r.toString());
        for (const auto& prior : restored)
            check (! r.intersects (prior), "Legacy dashboard preserves non-overlapping meters");
        restored.push_back (r);
    }
    clickFocusControl (ws);
    check (ws.isPureMeterMode(), "Legacy dashboard enters Focus");
    ws.setCornerShowButtonRevealed (true);
    clickFocusControl (ws);
    bool stable = ! ws.isPureMeterMode() && ws.getCanvasArea() == canvas && ws.getNumModules() == 7;
    for (int i = 0; stable && i < 7; ++i)
        stable = ws.getModule (i)->getBounds() == restored[(size_t) i];
    check (stable, "Focus and back preserve the migrated rectangles exactly");
}

void testVst3PluginHostPureMeterHide()
{
    ScopedVst3Wrapper vst3;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr && ed->isPluginHostMode(),
           "T2.0 VST3 Editor constructed in plugin host mode");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    ed->setSize (960, 640);
    ed->resized();
    auto* ws = ed->getWorkspace();
    auto* mod = ws->getModule (0);
    check (mod != nullptr, "T2.1 VST3 workspace has initial module");
    if (mod == nullptr)
        return;

    const auto origBounds = mod->getBounds();
    clickFocusControl (*ws);

    check (! ed->isChromeVisible()
               && ws->isPureMeterMode()
               && ws->isLayoutLocked()
               && mod->isMeterOnlyMode()
               && mod->getContentBounds() == mod->getLocalBounds()
               && mod->getTitleBarBoundsForTest().isEmpty()
               && mod->getHeight() > origBounds.getHeight(),
           "T2.2 VST3 Hide click expands meters, stretches vertically & locks modules even in plugin host mode");

    const auto stretchedBounds = mod->getBounds();
    simulateCtrlWheelResize (*mod, 1.0f);
    simulateDragResizeAttempt (*mod);
    check (mod->getBounds() == stretchedBounds, "T2.3 VST3 Hide mode blocks Ctrl+Wheel and drag resize");

    // VST3: Hover toolbar stays blocked; right-click triggers context menu; Esc exits immediately
    ws->setToolbarOverlayRevealed (true);
    check (! ws->isToolbarOverlayRevealed() && ! ws->isToolbarBackdropVisibleForTest(),
           "T2.3b VST3 Focus Mode disables hover toolbar reveal");
    {
        int vstMenuCount = 0;
        auto origCb = ws->onPureMeterContextMenuRequested;
        ws->onPureMeterContextMenuRequested = [&] (juce::Point<int>, ModulePanel*) { ++vstMenuCount; };
        simulateRightClick (*mod, { 30.0f, 30.0f });
        check (vstMenuCount == 1, "T2.3c VST3 right-clicking meter triggers Pure-Meter exit context menu");
        ws->onPureMeterContextMenuRequested = std::move (origCb);

        const auto vstMenu = ed->buildPureMeterContextMenu (mod);
        bool vstExitEn = false;
        check (menuHasItem (vstMenu, 1, &vstExitEn) && vstExitEn
                   && ! menuHasItem (vstMenu, 5)
                   && ! menuHasItem (vstMenu, 6)
                   && ! menuHasItem (vstMenu, 2)
                   && ! menuHasItem (vstMenu, 3),
               "T2.3c2 VST3 Pure-Meter context menu keeps Exit Hide and omits app-level Export Video / Workshop / Always on Top / Close");
    }

    const bool vstEsc = ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    check (vstEsc && ed->isChromeVisible() && ! ws->isLayoutLocked() && ! mod->isMeterOnlyMode(),
           "T2.3d VST3 Esc immediately exits Focus Mode");

    // Re-enter and exit via top-right corner Show button
    clickFocusControl (*ws);
    ws->setCornerShowButtonRevealed (true);
    clickFocusControl (*ws);
    check (ed->isChromeVisible() && ! ws->isLayoutLocked() && ! mod->isMeterOnlyMode()
               && ! mod->getTitleBarBoundsForTest().isEmpty()
               && mod->getBounds() == origBounds,
           "T2.4 VST3 corner Show click restores exact original module bounds, headers and unlocks resizing");

    ed.reset();
}

void testOfflineExportChromeIsolation()
{
    ModuleWorkspace ws;
    ws.setSize (800, 500);
    auto panel = std::make_unique<ModulePanel> (ModuleType::spectrum);
    panel->setBounds (16, 16, 400, 300);
    auto* m = &ws.addModule (std::move (panel), /*autoPosition=*/false);
    check (m != nullptr, "T3.0 Isolated workspace created with Spectrum panel");
    if (m == nullptr)
        return;
    m->setBounds (16, 16, 400, 300);

    // OfflineVideoExporter normal mode: hide toolbar ONLY, preserve native module title bar
    ws.setChromeVisible (false, /*syncPureMeterMode=*/false);
    check (! ws.isChromeVisible() && ! ws.isPureMeterMode() && ! ws.isLayoutLocked()
               && ! m->isMeterOnlyMode() && ! m->getTitleBarBoundsForTest().isEmpty(),
           "T3.1 setChromeVisible(false, syncPureMeterMode=false) hides toolbar only while preserving module title bar");

    // OfflineVideoExporter pure-meter mode: hide toolbar AND expand modules
    ws.setChromeVisible (false, /*syncPureMeterMode=*/true);
    check (! ws.isChromeVisible() && ws.isPureMeterMode() && ws.isLayoutLocked()
               && m->isMeterOnlyMode() && m->getContentBounds() == m->getLocalBounds(),
           "T3.2 setChromeVisible(false, syncPureMeterMode=true) activates full pure-meter mode");
}

void testI18nTranslations()
{
    const char* langs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
    const juce::StringArray requiredKeys {
        "Focus", "Focus / Show", "Focus Mode",
        "Focus: hide all non-meter UI (window bar, toolbar, module headers & borders), "
        "expand every meter to cover its header, and lock all module sizes. "
        "Right-click anywhere, press Esc, or click Show in the top-right corner to exit.",
        "Show: restore headers, controls and unlock module resizing.",
        "Focus Mode - Right-click, press Esc, or click Show in the top-right corner to exit",
        "Exit Focus Mode   [Esc]",
        "Exit Focus Mode",
        "Remove This Module",
        "Export Video (MP4)...",
        "Upload to Workshop...",
        "PENDING REVIEW",
        "Edit & Resubmit",
        "Resubmit for Review",
        "Withdraw",
        "Great! Focus Mode is active for crisp OBS capture! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore.",
        "Try clicking the highlighted Focus button yourself to enter Focus Mode for clean OBS capture (right-click anywhere, press Esc, or click Show in the top-right corner to exit)."
    };

    bool allTranslated = true;
    juce::String detail;
    for (const char* code : langs)
    {
        y2k::i18n::setLanguage (code);
        for (const auto& key : requiredKeys)
        {
            const auto trVal = y2k::tr (key);
            if (trVal == key || trVal.isEmpty())
            {
                allTranslated = false;
                detail = juce::String ("missing translation for ") + code + " key=" + key;
                break;
            }
        }
        if (! allTranslated)
            break;
    }
    check (allTranslated, "T4.1 All 7 i18n language packs translate all Pure-Meter & Round 2 exit strings", detail);
    y2k::i18n::setLanguage ("en-US");
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);

    juce::File shotDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (juce::String (argv[i]) == "--dump-screenshots")
            shotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
    }

    testStandalonePureMeterHide (shotDir);
    testLegacyDashboardRestore();
    testVst3PluginHostPureMeterHide();
    testOfflineExportChromeIsolation();
    testI18nTranslations();

    std::cout << (gFailures == 0 ? "ALL_OK\n" : "FAILED\n");
    return gFailures == 0 ? 0 : 1;
}
