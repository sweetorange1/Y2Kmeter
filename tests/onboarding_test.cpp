// ==========================================================
// tests/onboarding_test.cpp
//   5 秒首启场景 4 选 1 向导 + 四赛道新手引导自动化测试。
//
//   覆盖：
//     1) 4 场景 × 3 步骤 × Steam/非 Steam × 菜单/透明态 纯状态机校验
//     2) 气泡落位几何避让（含 1200×280 矮条、360×900 侧栏、模块侧避让）
//     3) OnboardingChooserContent 鼠标/快捷键交互与 6 皮肤 × EN/ZH 尺寸自检
//     4) OnboardingCoachOverlay 自毁回调安全（UAF 防护）与右键聚光灯事件
//     5) PluginProcessor 持久化往返（含旧存档兼容）与 PluginEditor 4 赛道实机集成
//     6) 可选 --dump-png <dir> 导出离线 SoftwareImageType 像素验收截图
// ==========================================================

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/AutostartHelper.h"
#include "source/standalone/MacCaptureAccess.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VirtuPetDex.h"
#include "source/steam/Y2KSteam.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/WindowTools.h"
#include "source/ui/GlobalSettings.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/WelcomePanel.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/modules/UtilityTools.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/AcidMetal.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Paper.h"
#include "source/ui/SignalChrome.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/SteamReviewBanner.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace
{

int gFailures = 0;

void check (bool cond, const char* msg)
{
    if (! cond)
    {
        ++gFailures;
        std::fprintf (stderr, "[FAIL] %s\n", msg);
    }
}

void pumpPendingMessages (int waitMs)
{
   #if JUCE_WINDOWS
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmax (1, waitMs);
    do
    {
        MSG msg {};
        while (::PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            ::TranslateMessage (&msg);
            ::DispatchMessageW (&msg);
        }
        if (juce::Time::getMillisecondCounter() < deadline)
            juce::Thread::sleep (5);
    } while (juce::Time::getMillisecondCounter() < deadline);
   #else
    juce::Thread::sleep (juce::jmax (1, waitMs));
   #endif
}

juce::Image renderComponentSoftware (juce::Component& comp, int w, int h)
{
    comp.setBounds (0, 0, w, h);
    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    juce::Graphics g (img);
    comp.paintEntireComponent (g, true);
    return img;
}

void savePngIfRequested (const juce::File& dumpDir, const juce::String& name, const juce::Image& img)
{
    if (! dumpDir.isDirectory())
        return;
    juce::PNGImageFormat png;
    auto outFile = dumpDir.getChildFile (name);
    if (auto stream = outFile.createOutputStream())
    {
        stream->setPosition (0);
        stream->truncate();
        png.writeImageToStream (img, *stream);
    }
}

void feedSyntheticAudio (Y2KmeterAudioProcessor& proc, ModuleWorkspace* preview = nullptr);

void testMacCaptureAccess()
{
    using Gate = y2k::MacCaptureAccess;
    using S = Gate::Status;
    using A = Gate::Action;
    Gate gate;
    check (gate.check (S::unsupported, true) == A::unavailable, "old macOS never prompts");
    gate.watch();
    check (gate.check (S::missing, false) == A::wait && ! gate.shouldCheck (false),
           "background launch does not request capture");
    check (gate.shouldCheck (true) && gate.check (S::missing, true) == A::request,
           "first foreground request");
    gate.watch();
    for (int i = 0; i < 60; ++i)
        check (gate.shouldCheck (true) && gate.check (S::missing, true) == A::wait,
               "no second prompt while waiting or denied");
    check (! gate.shouldCheck (true) && ! gate.shouldCheck (false) && gate.shouldCheck (true),
           "bounded checks, resume on return from settings");
    check (gate.check (S::granted, true) == A::start && ! gate.shouldCheck (true),
           "delayed grant starts capture once");
    Gate upgraded;
    check (upgraded.check (S::granted, true) == A::start, "existing grant skips request");
    upgraded.watch();
    check (upgraded.check (S::missing, true) == A::wait, "revocation does not trigger reauthorization");
    upgraded.cancel();
    check (! upgraded.isWaiting() && ! upgraded.shouldCheck (true), "microphone cancels pending capture");
}

void testPetDesktopPixels (const juce::File& dumpDir)
{
    VirtuPetModule pet (true);
    pet.restorePersistentState ("Kuchipatchi", 85.f, 92.f);
    pet.setOfflineDeterministicClock (true);
    for (int scale : { 1, 2, 3, 4 })
    {
        pet.setDesktopScale (scale);
        pet.setFocusVisual (false);
        const auto size = VirtuPetModule::computeStageSizeForScale (scale);
        if (scale == 1)
        {
            pet.setSize (size.x, size.y);
            check (! pet.hitTestDesktopPixel (pet.getLocalBounds().getCentre()),
                   "unpainted pet does not intercept clicks");
        }
        const auto image = renderComponentSoftware (pet, size.x, size.y);
        const auto body = pet.getPetOpaqueVisualBoundsForTest();
        int solid = 0, holes = 0, blocked = 0, missed = 0;
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x)
            {
                const bool hit = pet.hitTestDesktopPixel ({ x, y });
                const auto alpha = image.getPixelAt (x, y).getAlpha();
                if (alpha == 0 && hit) ++blocked;
                if (body.contains (x, y) && alpha == 0 && ! hit) ++holes;
                if (alpha == 255 && hit) ++solid;
                if (body.contains (x, y) && alpha == 255 && ! hit) ++missed;
            }
        check (solid > 30 && holes > 0 && blocked == 0 && missed == 0,
               "real sprite holes pass clicks, solid body remains interactive");
        pet.setFocusVisual (true);
        check (pet.hitTestDesktopPixel (pet.getScaleButtonBoundsForTest().getCentre()),
               "desktop pet HUD still responds");
        if (scale == 3) savePngIfRequested (dumpDir, "pet-3x.png", image);
    }
}

void testGlassTooltip (const juce::File& dumpDir, const juce::String& lang)
{
    auto& look = getPinkXPLookAndFeel();
    const auto name = y2k::tr ("Modern Minimal");
    for (const auto& text : { name, name + "\nClick to apply this preset theme." })
    {
        const auto bounds = look.getTooltipBounds (text, { 60, 60 }, { 0, 0, 800, 600 });
        for (int scale : { 1, 2 })
        {
            juce::Image img (juce::Image::ARGB, bounds.getWidth() * scale, bounds.getHeight() * scale,
                             true, juce::SoftwareImageType());
            juce::Graphics g (img);
            g.addTransform (juce::AffineTransform::scale ((float) scale));
            look.drawTooltip (g, text, bounds.getWidth(), bounds.getHeight());
            const int w = img.getWidth(), h = img.getHeight();
            check (img.getPixelAt (0, 0).isTransparent() && img.getPixelAt (w - 1, 0).isTransparent()
                   && img.getPixelAt (0, h - 1).isTransparent() && img.getPixelAt (w - 1, h - 1).isTransparent(),
                   "glass tooltip has no rectangular backing");
            check (img.getPixelAt (w / 2, h / 2).isOpaque(), "glass tooltip stays readable inside the rim");
            if (scale == 2)
                savePngIfRequested (dumpDir, "glass-" + lang + (text == name ? "-name.png" : "-hint.png"), img);
        }
    }
}

void testStylePickerTooltip (y2k::onboarding::WelcomePanel& panel, const juce::File& dumpDir)
{
    using namespace PinkXP;
    const auto savedSkin = getCurrentSkin();
    const auto savedTheme = getCurrentThemeId();
    const bool savedTips = y2k::help::isEnabled();
    applySkin (SkinId::glass);
    applyTheme (ThemeId::starlight);
    initCustomTypeface (loadActiveTypeface());
    panel.refresh();
    panel.setSize (1280, 274);

    juce::TooltipWindow* tip = nullptr;
    juce::Button* tile = nullptr;
    for (auto* child : panel.getChildren())
    {
        if (auto* window = dynamic_cast<juce::TooltipWindow*> (child))
            tip = window;
        if (child->getComponentID().startsWith ("style-") && child->getName() == y2k::tr ("Modern Minimal"))
            tile = dynamic_cast<juce::Button*> (child);
    }
    check (tile && tip, "daily picker has Modern Minimal and a tooltip");
    if (tile && tip)
    {
        check (! tip->isOpaque(), "picker must paint the thumbnail under rounded corners");
        // Position the offscreen panel under the pointer without moving the user's mouse.
        auto hoverName = [&] (bool enabled)
        {
            y2k::help::setEnabled (enabled);
            panel.setTopLeftPosition (juce::Desktop::getMousePosition() - tile->getBounds().getCentre());
            return tip->getTipFor (*tile);
        };
        check (hoverName (false).isEmpty(), "global hover-off suppresses the style name");
        const auto name = hoverName (true);
        check (name.isNotEmpty() && name == tile->getTooltip(), "re-enable without reopening the picker");

        const auto card = tile->getBounds();
        const auto size = tip->getLookAndFeel().getTooltipBounds (name, {}, panel.getLocalBounds());
        // Straddle the light preview and the dark strip with the style name.
        const auto pos = card.getCentre().translated (-size.getWidth() / 2 - ui (14), -ui (2));
        for (int scale : { 1, 2 })
        {
            auto render = [&]
            {
                juce::Image img (juce::Image::ARGB, panel.getWidth() * scale, panel.getHeight() * scale,
                                 true, juce::SoftwareImageType());
                juce::Graphics g (img);
                g.addTransform (juce::AffineTransform::scale ((float) scale));
                panel.paintEntireComponent (g, true);
                return img;
            };
            const auto background = render();
            tip->displayTip (panel.localPointToGlobal (pos), name);
            // Settle TipMotion's t=0 entrance fade (alpha=0 when OS animations are enabled) so we verify the resting glass tooltip.
            tip->setTransform ({});
            tip->setAlpha (1.0f);
            const auto shown = render();
            const auto bounds = tip->getBounds() * scale;
            check (tip->isVisible() && ! bounds.isEmpty(), "real style name popup shown");
            bool cornersMatch = true;
            for (int x : { bounds.getX(), bounds.getRight() - 1 })
                for (int y : { bounds.getY(), bounds.getBottom() - 1 })
                    cornersMatch = cornersMatch && shown.getPixelAt (x, y) == background.getPixelAt (x, y);
            check (cornersMatch, "glass tooltip preserves all four underlying card pixels");
            check (shown.getPixelAt (bounds.getCentreX(), bounds.getCentreY())
                       != background.getPixelAt (bounds.getCentreX(), bounds.getCentreY()),
                   "glass tooltip body is painted");
            if (scale == 2)
            {
                const auto crop = (card * scale).expanded (12);
                savePngIfRequested (dumpDir, "modern-card.png", background.getClippedImage (crop));
                savePngIfRequested (dumpDir, "modern-hover.png", shown.getClippedImage (crop));
            }
            tip->hideTip();
        }
    }
    y2k::help::setEnabled (savedTips);
    applySkin (savedSkin);
    applyTheme (savedTheme);
    initCustomTypeface (loadActiveTypeface());
}

#if JUCE_WINDOWS
template<class T> T* visibleWindow();

juce::Component* findControl (juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id) return &root;
    for (auto* child : root.getChildren())
        if (auto* found = findControl (*child, id)) return found;
    return nullptr;
}
#endif

WindowTools* titleToolsFor (juce::Component& editor)
{
    for (auto* child : editor.getChildren())
        if (auto* tools = dynamic_cast<WindowTools*> (child)) return tools;
    return nullptr;
}

void testGlassPopups (ModuleWorkspace& workspace, const juce::File& dumpDir)
{
    using namespace PinkXP;
    const auto skin = getCurrentSkin();
    const auto theme = getCurrentThemeId();
    applySkin (SkinId::glass);
    initCustomTypeface (loadActiveTypeface());

    auto inspect = [&] (juce::Component& popup, juce::Rectangle<int> frame, const juce::String& name)
    {
        check (! popup.isOpaque(), (name + " allows transparent corners").toRawUTF8());
        for (int scale : { 1, 2 })
        {
            juce::Image image (juce::Image::ARGB, popup.getWidth() * scale, popup.getHeight() * scale,
                               true, juce::SoftwareImageType());
            juce::Graphics g (image);
            g.addTransform (juce::AffineTransform::scale ((float) scale));
            popup.paintEntireComponent (g, true);
            const auto b = frame * scale;
            for (int x : { b.getX(), b.getRight() - 1 })
                for (int y : { b.getY(), b.getBottom() - 1 })
                    check (image.getPixelAt (x, y).isTransparent(), (name + " clear corner").toRawUTF8());
            check (image.getPixelAt (b.getCentreX(), b.getCentreY()).isOpaque(),
                   (name + " solid body").toRawUTF8());
            if (scale == 2)
                savePngIfRequested (dumpDir, name + ".png", image);
        }
    };

    auto notes = y2k::util::createToolView (y2k::util::ToolKind::notes);
    auto* editor = dynamic_cast<juce::TextEditor*> (notes->getChildComponent (0));
    check (editor != nullptr, "notes has an editable text field");
    for (auto palette : { ThemeId::bubblegum, ThemeId::starlight })
    {
        applyTheme (palette);
        const juce::String suffix = palette == ThemeId::bubblegum ? "-light" : "-dark";
        y2k::ui::PresetAccordionState state;
        state.groups.push_back ({ y2k::tr ("Presets"), { { 1, "Studio" } } });
        state.expandedGroupIndex = 0;
        state.backdropGroupTitle = y2k::tr ("Backdrop");
        state.backdropItems.push_back ({ 2, y2k::tr ("Options"), false, true,
                                         y2k::ui::PresetAccordionIcon::backdropOptions });
        state.backdropExpanded = true;
        y2k::ui::PresetAccordionPopup presets (state, [] (int) {});
        presets.setSize (340, 240);
        inspect (presets, presets.getLocalBounds(), "presets" + suffix);
        const auto preview = presets.renderWireframePreviewForTest (state.groups.front().items.front());
        for (int x : { 0, preview.getWidth() - 1 })
            for (int y : { 0, preview.getHeight() - 1 })
                check (preview.getPixelAt (x, y).isTransparent(), "preset preview clear corner");
        savePngIfRequested (dumpDir, "preview" + suffix + ".png", preview);
        presets.simulateHoverAtPopupPointForTest (presets.getBackdropOptionsRowBoundsForTest().getCentre());
        auto* flyout = presets.getBackdropOptionsFlyoutComponentForTest();
        check (flyout != nullptr, "backdrop flyout opened");
        if (flyout != nullptr)
            inspect (*flyout, flyout->getLocalBounds(), "backdrop" + suffix);

        y2k::review::SteamReviewBanner banner;
        for (int width : { 350, 740 })
        {
            const int shadow = y2k::review::SteamReviewBanner::kShadowMargin;
            banner.setSize (width + shadow, banner.computeRequiredHeight (width) + shadow);
            inspect (banner, banner.getCardBounds(), "review-" + juce::String (width) + suffix);
        }
        if (editor != nullptr)
            check (dynamic_cast<PinkXPLookAndFeel*> (&editor->getLookAndFeel()) != nullptr,
                   "notes context menu uses the application theme");
        for (const auto* action : { "Cut", "Copy", "Paste", "Delete", "Select All", "Undo", "Redo" })
            check (y2k::tr (action) != action, "edit commands are translated in Chinese");

       #if JUCE_WINDOWS
        auto inspectOpenMenu = [&] (const juce::String& name)
        {
            auto* menu = juce::Component::getCurrentlyModalComponent();
            check (menu != nullptr && menu->getName() == "menu", (name + " opened").toRawUTF8());
            if (menu && menu->getName() == "menu")
                inspect (*menu, menu->getLocalBounds(), name + suffix);
            juce::PopupMenu::dismissAllActiveMenus();
            pumpPendingMessages (35);
        };
        // Standalone can embed a menu inside the GL editor. JUCE paints an extra
        // resizable frame over child menus, so test that path independently.
        juce::Component host;
        host.setBounds (0, 0, 900, 600);
        host.setVisible (true);
        juce::PopupMenu embedded;
        embedded.setLookAndFeel (&getPinkXPLookAndFeel());
        embedded.addItem (1, "Embedded");
        embedded.showMenuAsync (juce::PopupMenu::Options().withParentComponent (&host)
                                  .withTargetScreenArea ({ 100, 100, 2, 2 }));
        auto* childMenu = juce::Component::getCurrentlyModalComponent();
        check (childMenu && childMenu->getParentComponent() == &host, "menu is embedded in its host");
        inspectOpenMenu ("embedded");

        auto* parent = workspace.findParentComponentOfClass<Y2KmeterAudioProcessorEditor>();
        auto* tools = parent ? titleToolsFor (*parent) : nullptr;
        auto* gear = tools ? dynamic_cast<juce::Button*> (&tools->anchor (WindowTools::settings)) : nullptr;
        check (gear && gear->isVisible() && gear->onClick, "visible title settings control");
        if (gear && gear->onClick) gear->onClick();
        auto* settings = visibleWindow<GlobalSettings>();
        auto* lang = settings ? dynamic_cast<juce::ComboBox*> (findControl (*settings, "settings-language")) : nullptr;
        check (lang && lang->isVisible() && lang->getExplicitFocusOrder() == 1
               && ! workspace.getLanguageDropdownForTest().isVisible(), "language has moved to the first settings row");
        if (lang)
        {
            lang->showPopup();
            inspectOpenMenu ("language");
        }
        if (settings) settings->dismiss();
        auto* audio = dynamic_cast<juce::Button*> (workspace.findChildWithID ("source-gain"));
        check (audio && audio->isVisible() && audio->onClick, "combined source and gain button");
        if (audio && audio->onClick) audio->onClick();
        auto* panel = workspace.findChildWithID ("source-gain-panel");
        if (! panel)
        {
            auto& desktop = juce::Desktop::getInstance();
            for (int i = 0; i < desktop.getNumComponents() && ! panel; ++i)
                panel = findControl (*desktop.getComponent (i), "source-gain-panel");
        }
        check (workspace.isGainPopupVisible() && panel && panel->isVisible(), "audio button opens the combined panel");
        if (panel)
        {
            auto* output = panel->findChildWithID ("source-output");
            auto* gain = dynamic_cast<juce::Slider*> (panel->findChildWithID ("meter-gain"));
            check (output && output->isVisible() && gain && gain->isVisible()
                   && output->getBottom() <= gain->getY() && gain->getMinimum() == -4 && gain->getMaximum() == 18,
                   "source choices above the gain slider with the original range");
            const auto snap = renderComponentSoftware (*panel, panel->getWidth(), panel->getHeight());
            check (snap.isValid() && snap.getPixelAt (snap.getWidth() / 2, snap.getHeight() / 2).isOpaque(),
                   "combined panel body is solid");
            savePngIfRequested (dumpDir, "audio" + suffix + ".png", snap);
            check (panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey))
                   && ! workspace.isGainPopupVisible(), "Esc closes the audio panel");
        }
        if (editor)
        {
            juce::PopupMenu edit;
            edit.setLookAndFeel (&editor->getLookAndFeel());
            editor->addPopupMenuItems (edit, nullptr);
            edit.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (editor));
            inspectOpenMenu ("notes");
        }
       #else
        juce::ignoreUnused (workspace);
       #endif
    }
    applySkin (skin);
    applyTheme (theme);
    initCustomTypeface (loadActiveTypeface());
}

void testLaunchAgentUpdates()
{
    using namespace y2k::standalone;
    juce::TemporaryFile temp (".plist");
    const auto file = temp.getFile();
    const juce::String path ("/Applications/A & B/Y2Kmeter.app/Contents/MacOS/Y2Kmeter");
    auto sync = [&] (const juce::String& exe, SteamAutostartMode mode)
    {
        return y2k::standalone::detail::syncMacLaunchAgent (file, exe, mode);
    };
    check (sync (path, SteamAutostartMode::resident), "create isolated Mac login item");
    const auto contents = file.loadFileAsString();
    check (contents.contains ("A &amp; B") && contents.contains ("<string>--autostart</string>"),
           "login item escapes the path and uses the resident mode");
    check (file.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (1)),
           "set test timestamp");
    const auto stamp = file.getLastModificationTime();
    check (sync (path, SteamAutostartMode::resident) && file.getLastModificationTime() == stamp,
           "unchanged login item preserves its timestamp");
    check (sync (path, SteamAutostartMode::steamClient)
           && file.loadFileAsString().contains ("<string>--autostart-steam</string>"), "update changed login mode");
    check (sync ("/new/Y2Kmeter", SteamAutostartMode::steamClient)
           && file.loadFileAsString().contains ("<string>/new/Y2Kmeter</string>"), "update moved app");
}

void testWelcomeSignal()
{
    using namespace y2k::onboarding;
    auto analyser = std::make_unique<AnalyserHub>();
    analyser->prepare (48000, 512);
    std::array<float, 512> left {}, right {};
    left[0] = 0.5f;
    analyser->pushStereo (left.data(), right.data(), 512, 2);
    WelcomeInput input (*analyser);
    check (! input.poll (0.).audible, "old audio must not light the welcome page");
    analyser->pushStereo (left.data(), right.data(), 512, 2);
    auto levels = input.poll (60.);
    check (levels.audible && levels.left > .8f && levels.right == 0.f,
           "input meter shows real stereo signal");
    check (! input.poll (501.).audible, "input stops when capture goes stale");
    input.reset();
    std::swap (left, right);
    analyser->pushStereo (left.data(), right.data(), 512, 2);
    levels = input.poll (530.);
    check (levels.audible && levels.right > .8f && levels.left == 0.f, "source reset discards old channel");
    input.reset();
    right.fill (0.f);
    analyser->pushStereo (left.data(), right.data(), 512, 2);
    check (! input.poll (540.).audible, "stream with all zero samples is silent");
}

void checkWelcomeAdvance (juce::Button& button)
{
    auto render = [&] (juce::Button::ButtonState state)
    {
        button.setState (state);
        juce::Image img (juce::Image::ARGB, button.getWidth(), button.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (img);
        button.paintEntireComponent (g, true);
        return img;
    };
    auto differs = [] (const juce::Image& a, const juce::Image& b)
    {
        int changed = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++changed;
        return changed > a.getWidth() * a.getHeight() / 100;
    };
    const auto idle = render (juce::Button::buttonNormal);
    const auto hover = render (juce::Button::buttonOver);
    const auto down = render (juce::Button::buttonDown);
    button.setState (juce::Button::buttonNormal);
    check (button.getWantsKeyboardFocus() && differs (idle, hover) && differs (idle, down) && differs (hover, down),
           "quick setup advance button accepts focus and distinguishes hover from press");
}

void testWelcomeMeterPalette (ModuleWorkspace& ws, const juce::File& dumpDir)
{
    using namespace y2k::onboarding;
    // A private analyser supplies an impulse to the visual probe only. No device is opened.
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000, 512);
    WelcomePanel panel (ws, *hub, true, WelcomePanel::Page::input, {});
    const auto bounds = panel.desiredBounds ({ 0, 0, 1120, 680 }, { 0, 0, 1920, 1080 });
    auto render = [&]() { return renderComponentSoftware (panel, bounds.getWidth(), bounds.getHeight()); };
    const auto count = [] (const juce::Image& image, juce::Colour colour)
    {
        int pixels = 0;
        for (int y = image.getHeight() * 37 / 100; y < image.getHeight() * 55 / 100; ++y)
            for (int x = image.getWidth() / 10; x < image.getWidth() * 9 / 10; ++x)
                if (image.getPixelAt (x, y) == colour) ++pixels;
        return pixels;
    };
    for (bool dark : { true, false })
    {
        auto spec = PinkXP::getCurrentThemeSpec();
        spec.brightness = dark ? y2kpal::Brightness::Dark : y2kpal::Brightness::Light;
        spec.overrides[(size_t) y2kpal::Role::Chart] = { true, dark ? y2kpal::Rgb8 { 30, 230, 175 }
                                                                   : y2kpal::Rgb8 { 36, 75, 170 } };
        PinkXP::applyThemeFromSpec (spec, "Meter test");
        panel.setPage (WelcomePanel::Page::input);
        const auto bg = PinkXP::content;
        const auto signal = y2k::palette::meterPrimaryOn (bg, 3.5f);
        const auto unlit = bg.interpolatedWith (signal, .18f);
        const int minimum = bounds.getWidth() * bounds.getHeight() / 200;
        const auto quiet = render();
        check (y2k::palette::isDarkSurface (bg) == dark && count (quiet, bg) > minimum
               && count (quiet, unlit) > minimum && count (quiet, signal) < minimum,
               "waiting meter uses the active light or dark surface and muted chart colour");
        std::array<float, 512> left {}, right {};
        left[0] = .8f;
        right[0] = .26f;
        hub->pushStereo (left.data(), right.data(), (int) left.size(), 2);
        pumpPendingMessages (55);
        juce::Timer::callPendingTimersSynchronously();
        const auto live = render();
        check (count (live, signal) > minimum && count (live, unlit) < count (quiet, unlit),
               "active meter follows the edited chart colour independently of the title bar");
        savePngIfRequested (dumpDir, dark ? "meter-dark.png" : "meter-light.png", live);
    }
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
}

void testWelcomeStrip (Y2KmeterAudioProcessorEditor& ed, AnalyserHub& hub, const juce::File& dumpDir)
{
    using namespace y2k::onboarding;
    auto* ws = ed.getWorkspace();
    check (ws != nullptr, "welcome test needs workspace");
    if (ws == nullptr) return;
    const auto prevLanguage = y2k::i18n::getCurrentLanguageCode();
    const auto root = juce::SystemStats::getEnvironmentVariable ("Y2KM_WELCOME_DUMP", "");
    const auto dir = root.isNotEmpty() ? juce::File (root) : juce::File{};
    int closeCalls = 0, sceneCalls = 0, inputCalls = 0, playCalls = 0;
    juce::String input;
    WelcomePanel::Actions actions;
    actions.close = [&] { ++closeCalls; };
    actions.chooseScene = [&] { ++sceneCalls; };
    actions.selectInput = [&] (const juce::String& id) { input = id; ++inputCalls; };
    actions.bundledTrack = y2k::winamp::WinampAudioEngine::findBundledDemoMp3();
    actions.playFile = [&] (const juce::File& track)
    {
        check (track == actions.bundledTrack, "only the bundled demo is sent to Winamp");
        ++playCalls;
        return false; // mock player, no output device opened
    };
    PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    WelcomePanel panel (*ws, hub, true, WelcomePanel::Page::input, actions);
    auto* close = dynamic_cast<PinkXP::TitleBarCloseButton*> (panel.findChildWithID ("welcome-close"));
    check (close && close->getWantsKeyboardFocus(), "Welcome uses the focusable themed title close button");
    auto click = [&] (juce::String id)
    {
        auto* b = dynamic_cast<juce::Button*> (panel.findChildWithID (id));
        check (b != nullptr && b->isVisible() && b->isEnabled(), ("enabled " + id).toRawUTF8());
        if (b != nullptr && b->isEnabled() && b->onClick) b->onClick();
    };
    auto snap = [&] (int width, const juce::String& file)
    {
        const juce::Rectangle<int> host (0, 0, width, 680);
        auto bounds = panel.desiredBounds (host, { 0, 0, 1920, 1080 });
        const auto image = renderComponentSoftware (panel, bounds.getWidth(), bounds.getHeight());
        int styleCount = 0, colourCount = 0;
        for (int i = 0; i < panel.getNumChildComponents(); ++i)
        {
            auto* b = panel.getChildComponent (i);
            if (! b->isVisible()) continue;
            if (b->getComponentID().startsWith ("style-"))
            {
                ++styleCount;
                auto* tile = dynamic_cast<juce::Button*> (b);
                check (tile && tile->getName().isNotEmpty() && tile->getTooltip() == tile->getName(),
                       "Style preview has a translated hover name");
            }
            if (b->getComponentID().startsWith ("colour-")) ++colourCount;
            if (b->getComponentID() == "welcome-next")
                if (auto* next = dynamic_cast<juce::Button*> (b))
                    checkWelcomeAdvance (*next);
            check (! b->getBounds().isEmpty() && panel.getLocalBounds().contains (b->getBounds()), "all welcome controls fit");
            for (int j = 0; j < i; ++j)
            {
                auto* other = panel.getChildComponent (j);
                if (other->isVisible()) check (! b->getBounds().intersects (other->getBounds()), "welcome controls do not overlap");
            }
        }
        if (panel.currentPage() == WelcomePanel::Page::styles)
            check (styleCount == 18 && colourCount == (int) PinkXP::getAllThemes().size(), "all styles and colours visible");
        savePngIfRequested (dir, file + ".png", image);
    };
    check (inputCalls == 0 && playCalls == 0, "first page never enables mic or playback on its own");
    // Refreshing the welcome page must reflect a fixed endpoint without switching to the default.
    juce::Array<ModuleWorkspace::AudioSourceItem> endpoints;
    endpoints.add ({ "Desk mic", "input:device:{mic}", false });
    endpoints.add ({ "Headphones", "loopback:device:{out}", true });
    endpoints.add ({ "Player", "app:player.exe", true });
    auto* mic = dynamic_cast<juce::Button*> (panel.findChildWithID ("welcome-mic"));
    auto* output = dynamic_cast<juce::Button*> (panel.findChildWithID ("welcome-system"));
    for (const auto& endpoint : endpoints)
    {
        ws->setAudioSourceItems (endpoints, endpoint.sourceId);
        panel.refresh();
        check (mic != nullptr && output != nullptr && inputCalls == 0
               && mic->getToggleState() == (endpoint.sourceId == "input:device:{mic}")
               && output->getToggleState() == (endpoint.sourceId == "loopback:device:{out}"),
               "welcome highlights only the selected endpoint category without changing audio");
    }
    // Restore the editor's initial source for the following audio-panel tests.
    endpoints.clear();
    endpoints.add ({ "System Output (Loopback)", "loopback:default", true });
    ws->setAudioSourceItems (endpoints, "loopback:default");
    panel.refresh();
    click ("welcome-mic");
    pumpPendingMessages (10);
    check (input == "input:default", "microphone only after click");
    click ("welcome-system");
    pumpPendingMessages (10);
    check (input == "loopback:default", "can return to system output");
    for (const auto* lang : { "zh-CN", "en", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU", "zh-TW" })
    {
        y2k::i18n::setLanguage (lang);
        panel.refresh();
        snap (1120, juce::String ("input-") + lang);
        click ("welcome-next");
        for (auto width : { 1280, 900, 720, 440 })
            snap (width, "strip-" + juce::String (lang) + "-" + juce::String (width));
        click ("welcome-back");
        check (panel.currentPage() == WelcomePanel::Page::input, "return to input");
    }
    y2k::i18n::setLanguage ("zh-CN");
    if (dir.isDirectory())
    {
        panel.refresh();
        std::array<float, 512> left {}, right {};
        left[0] = .5f;
        right[0] = .14f;
        hub.pushStereo (left.data(), right.data(), (int) left.size(), 2);
        pumpPendingMessages (55);
        snap (1280, "detected-zh-CN");
    }
    testWelcomeMeterPalette (*ws, dir);
    if (actions.bundledTrack.existsAsFile())
    {
        click ("welcome-winamp");
        check (playCalls == 1 && inputCalls == 2, "demo requested exactly once by click, no extra source change");
        auto* file = dynamic_cast<juce::Button*> (panel.findChildWithID ("welcome-winamp"));
        check (file && file->getButtonText() == y2k::tr ("Choose a local file and play it in Winamp"),
               "unreadable bundled file offers a local choice");
    }
    const auto beforeNext = playCalls;
    click ("welcome-next");
    namespace choices = y2k::ui::skinMenu;
    const auto& order = choices::browseOrder();
    check (order.size() == 18, "Eighteen quick picks including the nine millennium skins");
    for (int k = 1; k <= (int) order.size(); ++k)
    {
        if (k <= 9) panel.keyPressed (juce::KeyPress ('0' + k));
        else click ("style-" + juce::String (order[(size_t) k - 1]));
        check (choices::currentChoice() == order[(size_t) k - 1], "Picker selects the intended menu item");
        snap (1200, "choice-" + juce::String (k));
    }
    check (! panel.keyPressed (juce::KeyPress (';')) && PinkXP::getCurrentSkin() == PinkXP::SkinId::redline,
           "Style slots above nine never bind punctuation");
    check (panel.keyPressed (juce::KeyPress (juce::KeyPress::rightKey))
           && PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic
           && panel.keyPressed (juce::KeyPress (juce::KeyPress::leftKey))
           && PinkXP::getCurrentSkin() == PinkXP::SkinId::redline,
           "Both arrow directions wrap through all styles");
    click ("colour-0");
    check (choices::fixedPaletteSelected (PinkXP::ThemeId::bubblegum) && ! choices::matchColours(),
           "A fixed swatch clears the first-run theme choice");
    click ("welcome-match");
    const auto themeGeneration = PinkXP::getAppearanceGeneration();
    click ("welcome-match");
    check (choices::themePaletteSelected() && PinkXP::getAppearanceGeneration() == themeGeneration
           && PinkXP::getCurrentSkin() == PinkXP::SkinId::redline,
           "The first-run theme palette applies immediately and a repeated click leaves it selected");
    click ("welcome-restore");
    check (PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic
           && PinkXP::getCurrentThemeId() == PinkXP::ThemeId::blackPink, "entire welcome visit restores once");
    click ("welcome-next");
    check (sceneCalls == 1 && closeCalls == 0 && inputCalls == 2 && playCalls == beforeNext, "scene advance has no extra input work");
    WelcomePanel daily (*ws, hub, false, WelcomePanel::Page::input, actions);
    check (daily.currentPage() == WelcomePanel::Page::styles && ! daily.inSetup(), "daily style strip skips audio");
    auto* paired = dynamic_cast<juce::Button*> (daily.findChildWithID ("welcome-match"));
    auto* fixed = dynamic_cast<juce::Button*> (daily.findChildWithID (
        "colour-" + juce::String ((int) PinkXP::ThemeId::blackPink)));
    bool exclusive = paired && fixed && paired->onClick && fixed->onClick;
    if (exclusive)
    {
        paired->onClick();
        exclusive &= paired->getToggleState() && ! fixed->getToggleState()
                  && paired->getButtonText() == y2k::tr ("Theme palette");
        fixed->onClick();
        exclusive &= ! paired->getToggleState() && fixed->getToggleState() && ! choices::matchColours()
                  && choices::fixedPaletteSelected (PinkXP::ThemeId::blackPink);
        paired->onClick();
        exclusive &= paired->getToggleState() && ! fixed->getToggleState() && choices::themePaletteSelected();
        ws->selectVisualStyle (choices::restoreStyleItem);
    }
    check (exclusive, "Daily picker distinguishes linked and fixed black-pink swatches with identical RGB");
    const juce::Rectangle<int> sample (100, 120, 1136, 674), monitor (0, 0, 1920, 1080);
    check (daily.desiredBounds (sample, monitor).getBottom() == sample.getBottom() - ws->getToolbarHeightPx(),
           "Footer style picker stays directly above the swatches");
    actions.fromTitle = true;
    WelcomePanel titlePicker (*ws, hub, false, WelcomePanel::Page::styles, actions);
    check (titlePicker.desiredBounds (sample, monitor).getY() >= sample.getY()
           && titlePicker.desiredBounds (sample, monitor).getY() <= sample.getY() + 8,
           "Header appearance picker stays beneath the title");
    testStylePickerTooltip (daily, dumpDir);
    testGlassPopups (*ws, dumpDir);
    daily.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    check (closeCalls == 1 && sceneCalls == 1, "daily escape does not trigger setup");
    y2k::i18n::setLanguage (prevLanguage);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
}

#if JUCE_WINDOWS
template<class T>
T* visibleWindow()
{
    auto& desktop = juce::Desktop::getInstance();
    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* c = dynamic_cast<T*> (desktop.getComponent (i)); c != nullptr && c->isVisible())
            return c;
    return nullptr;
}

void testWelcomeWindows (Y2KmeterAudioProcessorEditor& ed, Y2KmeterAudioProcessor& proc)
{
    using namespace y2k::onboarding;
    auto* ws = ed.getWorkspace();
    if (ws == nullptr) return;
    auto click = [] (juce::Component* parent, const juce::String& id)
    {
        auto* b = parent == nullptr ? nullptr : dynamic_cast<juce::Button*> (parent->findChildWithID (id));
        check (b && b->isVisible() && b->isEnabled() && b->onClick, ("window control " + id).toRawUTF8());
        if (b != nullptr && b->isEnabled())
            if (auto cb = b->onClick) cb();
        pumpPendingMessages (40);
    };
    const auto root = juce::SystemStats::getEnvironmentVariable ("Y2KM_WELCOME_DUMP", "");
    auto scene = []() -> juce::Component*
    {
        if (auto* w = visibleWindow<OnboardingChooserDialog>()) return w->getContentComponent();
        return nullptr;
    };
    auto panel = []() { return visibleWindow<WelcomePanel>(); };
    const auto completed = proc.isTutorialCompleted();
    const auto oldSize = ed.getLocalBounds();
    const auto oldSkin = PinkXP::getCurrentSkin();
    PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
    ed.setSize (1280, 720);
    const auto previousSourceHandler = ed.onAudioSourceChanged;
    ed.onAudioSourceChanged = [] (const juce::String&, bool) { check (false, "unexpected source change"); };
    proc.setTutorialCompleted (false);
    ed.openOnboardingWizard();
    pumpPendingMessages (30);
    check (panel() != nullptr && panel()->currentPage() == WelcomePanel::Page::input
           && ed.isOnboardingActive() && ! ed.hasActiveWinampModule(), "first page uses existing input");
    if (panel() && root.isNotEmpty())
    {
        feedSyntheticAudio (proc);
        pumpPendingMessages (65);
        savePngIfRequested (juce::File (root), "test-install-zh-CN.png",
                            panel()->createComponentSnapshot (panel()->getLocalBounds()));
    }
    click (panel(), "welcome-next");
    check (panel() != nullptr && panel()->currentPage() == WelcomePanel::Page::styles, "actual editor opens the strip");
    if (auto* strip = panel())
    {
        strip->keyPressed (juce::KeyPress ('7'));
        pumpPendingMessages (50);
        check (PinkXP::getCurrentSkin() == PinkXP::SkinId::glass && ! ws->isPresetRestoreBannerVisible(),
               "First-run strip restyles the editor without a second overlay");
        if (root.isNotEmpty())
        {
            // Render the two native components at their real relative positions. No screen capture.
            auto& hub = proc.getAnalyserHub();
            const bool visible = ed.isVisible();
            ed.setVisible (true);
            std::vector<GlDirectModuleBase*> gl;
            for (int i = 0; i < ws->getNumModules(); ++i)
                if (auto* direct = dynamic_cast<GlDirectModuleBase*> (ws->getModule (i)); direct && direct->isGlHostAvailable())
                {
                    gl.push_back (direct);
                    direct->setGlHostAvailable (false);
                }
            for (int f = 0; f < 24; ++f)
            {
                hub.dispatchFrameNow (juce::Time::getMillisecondCounterHiRes() * .001 + f / 60.);
                if (const auto frame = hub.getLatestFrame())
                    for (int i = 0; i < ws->getNumModules(); ++i)
                        if (auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (ws->getModule (i)))
                            listener->onFrame (*frame);
            }
            juce::Image image (juce::Image::ARGB, ed.getWidth(), ed.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (image);
            ed.paintEntireComponent (g, true);
            const auto offset = strip->getScreenPosition() - ed.getScreenPosition();
            g.setOrigin (offset.x, offset.y);
            g.reduceClipRegion (strip->getLocalBounds());
            strip->paintEntireComponent (g, true);
            savePngIfRequested (juce::File (root), "desktop-zh-CN.png", image);
            for (auto* direct : gl) direct->setGlHostAvailable (true);
            ed.setVisible (visible);
        }
        click (strip, "welcome-restore");
        check (PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic, "restore in the real setup strip");
    }
    click (panel(), "welcome-next");
    check (panel() == nullptr && scene() != nullptr, "scene replaces strip");
    if (scene() != nullptr && root.isNotEmpty())
        savePngIfRequested (juce::File (root), "scene-zh-CN.png", scene()->createComponentSnapshot (scene()->getLocalBounds()));
    if (ws->onStyleStripRequested) ws->onStyleStripRequested (ModuleWorkspace::StyleOrigin::footer);
    check (scene() != nullptr && panel() == nullptr, "cannot stack the daily strip on a setup scene");
    click (scene(), "scene-back-to-styles");
    check (panel() && panel()->currentPage() == WelcomePanel::Page::styles && scene() == nullptr,
           "scene back opens the existing setup at style selection");
    click (panel(), "welcome-next");
    if (auto* ui = scene()) ui->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    pumpPendingMessages (60);
    check (proc.isTutorialCompleted() && ! ed.isOnboardingActive(), "escape saves skip, hides all setup windows");
    ed.startFirstRunOnboardingIfNeeded();
    check (! ed.isOnboardingActive(), "saved completion prevents another launch");
    if (ws->onStyleStripRequested) ws->onStyleStripRequested (ModuleWorkspace::StyleOrigin::footer);
    pumpPendingMessages (30);
    check (panel() && ! panel()->inSetup() && ! ed.isOnboardingActive(), "daily strip has its own lifecycle");
    if (auto* daily = panel())
    {
        const auto initialStyle = PinkXP::getCurrentSkin();
        const auto initialPalette = PinkXP::getCurrentThemeSpec();
        daily->keyPressed (juce::KeyPress (initialStyle == PinkXP::SkinId::glass ? '1' : '7'));
        pumpPendingMessages (35);
        auto* banner = ws->findChildWithID ("style-restore-banner");
        check (banner && banner->isVisible() && ! ws->visiblePresetBannerBounds().isEmpty()
               && ! banner->getScreenBounds().intersects (daily->getScreenBounds()) && daily->isVisible(),
               "Daily style preview immediately presents accessible restore controls outside the strip");
        if (banner && banner->isVisible())
        {
            if (root.isNotEmpty())
            {
                int i = 0;
                for (int choice : y2k::ui::skinMenu::browseOrder())
                {
                    ++i;
                    click (daily, "style-" + juce::String (choice));
                    pumpPendingMessages (25);
                    savePngIfRequested (juce::File (root), "style-banner-" + juce::String (i) + ".png",
                                        banner->createComponentSnapshot (banner->getLocalBounds()));
                }
            }
            const auto pos = banner->getLocalBounds().getCentre().toFloat();
            const auto time = juce::Time::getCurrentTime();
            daily->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                              juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                              0.f, 0.f, 0.f, 0.f, 0.f, banner, banner, time, pos, time, 1, false));
            click (banner, "style-next");
            check (panel() == daily && ws->isPresetRestoreBannerVisible(),
                   "Interacting with the live banner leaves the picker open");
            click (banner, "style-restore");
            check (panel() == daily && ! ws->isPresetRestoreBannerVisible()
                   && PinkXP::getCurrentSkin() == initialStyle && PinkXP::getCurrentThemeSpec().canonicalEquals (initialPalette),
                   "Quick restore returns to the opening style and palette before Finish");
        }
        if (auto* current = panel()) current->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    }
    pumpPendingMessages (50);
    check (scene() == nullptr && panel() == nullptr && ! ed.hasActiveWinampModule(), "no orphan windows or playback");
    ed.setSize (oldSize.getWidth(), oldSize.getHeight());
    ed.onAudioSourceChanged = previousSourceHandler;
    PinkXP::applySkin (oldSkin);
    proc.setTutorialCompleted (completed);
}
#endif

void testStateMachineAndDescriptors()
{
    using namespace y2k::onboarding;

    check (scenarioFromInt (0) == Scenario::none,          "scenarioFromInt(0)");
    check (scenarioFromInt (1) == Scenario::musicDesk,     "scenarioFromInt(1)");
    check (scenarioFromInt (2) == Scenario::pixelPet,      "scenarioFromInt(2)");
    check (scenarioFromInt (3) == Scenario::proAudio,      "scenarioFromInt(3)");
    check (scenarioFromInt (4) == Scenario::streamOverlay, "scenarioFromInt(4)");
    check (scenarioFromInt (5) == Scenario::dawRecording,  "scenarioFromInt(5)");
    check (scenarioFromInt (99) == Scenario::none,         "scenarioFromInt(99) clamps to none");
    check (getStepCount (Scenario::none) == 0,             "none has 0 steps");
    check (defaultAutostartForScenario (Scenario::dawRecording), "defaultAutostart(dawRecording) is true by default");

    const Scenario all[5] = {
        Scenario::musicDesk, Scenario::pixelPet, Scenario::proAudio, Scenario::streamOverlay, Scenario::dawRecording
    };

    for (Scenario s : all)
    {
        const int expectedSteps = (s == Scenario::proAudio && isStickModeSupportedOnPlatform()) ? 5 : 4;
        check (getStepCount (s) == expectedSteps, "scenario step count matches design");
        check (juce::String (scenarioTitleKey (s)).isNotEmpty(),    "scenario title non-empty");
        check (juce::String (scenarioSubtitleKey (s)).isNotEmpty(), "scenario subtitle non-empty");
        for (bool steam : { false, true })
        {
            const auto tags = scenarioTagKeys (s, steam);
            for (const char* t : tags)
                check (juce::String (t).isNotEmpty(), "scenario tag non-empty");

            bool hasHideModeStep = false;
            for (int step = 0; step < expectedSteps; ++step)
            {
                const auto d = getStepDescriptor (s, step, steam, false, PinkXP::BackdropMode::normal);
                check (d.scenario == s, "descriptor scenario matches");
                check (d.stepIndex == step, "descriptor stepIndex matches");
                check (d.totalSteps == expectedSteps, "descriptor totalSteps matches");
                check (juce::String (d.titleKey).isNotEmpty(), "step title non-empty");
                check (juce::String (d.bodyKey).isNotEmpty(),  "step body non-empty");
                check (! juce::String (d.bodyKey).containsIgnoreCase ("Steam Workshop"),
                       "step body never says Steam Workshop");
                if (d.spotlight == SpotlightKind::hideChrome)
                    hasHideModeStep = true;
                if (d.action != ActionKind::none)
                    check (juce::String (d.actionButtonKey).isNotEmpty(), "action has label");
            }
            check (hasHideModeStep, "every onboarding scenario guides Pure-Meter Hide Mode");
        }
    }

    // 验证赛道 1 Step 1 动作与中文译文（“打开复古音乐播放器并收听电台”）
    {
        const auto dMusic0 = getStepDescriptor (Scenario::musicDesk, 0, false);
        check (dMusic0.action == ActionKind::openRetroPlayer, "musicDesk step 0 opens retro player on demand");
        check (juce::String (dMusic0.actionButtonKey) == "Open Retro Player & Radio", "musicDesk step 0 button key");
    }

    // 验证 Steam vs 非 Steam 赛道 1 Step 3 差异
    const auto dSteam    = getStepDescriptor (Scenario::musicDesk, 2, true);
    const auto dNonSteam = getStepDescriptor (Scenario::musicDesk, 2, false);
    check (dSteam.action == ActionKind::openWorkshop, "musicDesk step 2 steam has Workshop action");
    check (dNonSteam.action == ActionKind::none,      "musicDesk step 2 non-steam hides Workshop action");

    // 验证 VirtuPet Step 1 右键菜单打开态切换文案，且 Step 3 改为手动动手引导（绝不自动强切透明！）
    const auto dPetClosed = getStepDescriptor (Scenario::pixelPet, 0, false, false);
    const auto dPetOpen   = getStepDescriptor (Scenario::pixelPet, 0, false, true);
    check (dPetClosed.allowCanvasRightClickForPet, "pixelPet step 0 allows canvas right-click");
    check (juce::String (dPetClosed.bodyKey) != juce::String (dPetOpen.bodyKey), "pixelPet menu open changes body");
    const auto dPetStep3Normal = getStepDescriptor (Scenario::pixelPet, 2, false, false, PinkXP::BackdropMode::normal);
    const auto dPetStep3Trans  = getStepDescriptor (Scenario::pixelPet, 2, false, false, PinkXP::BackdropMode::transparent);
    check (dPetStep3Normal.action == ActionKind::none && dPetStep3Normal.spotlight == SpotlightKind::themeAndSkin,
           "pixelPet step 3 hands-on guide spotlights Background without auto-switching");
    check (juce::String (dPetStep3Normal.bodyKey) != juce::String (dPetStep3Trans.bodyKey),
           "pixelPet step 3 dynamically celebrates when user manually enables Transparent");

    // 验证 OBS 赛道 4 步：Step 1/2/4 全部为动手引导（无 auto-switch），手动切背景/隐藏边框时动态庆祝反馈
    const auto dStream0Off  = getStepDescriptor (Scenario::streamOverlay, 0, false, false, PinkXP::BackdropMode::normal);
    const auto dStream0On   = getStepDescriptor (Scenario::streamOverlay, 0, false, false, PinkXP::BackdropMode::greenScreen);
    const auto dStream1On   = getStepDescriptor (Scenario::streamOverlay, 1, false, false, PinkXP::BackdropMode::greenScreen);
    const auto dStream1Off  = getStepDescriptor (Scenario::streamOverlay, 1, false, false, PinkXP::BackdropMode::normal);
    const auto dStream3Vis  = getStepDescriptor (Scenario::streamOverlay, 3, false, false, PinkXP::BackdropMode::normal, false, false);
    const auto dStream3Hid  = getStepDescriptor (Scenario::streamOverlay, 3, false, false, PinkXP::BackdropMode::normal, false, true);
    check (dStream0Off.action == ActionKind::none && dStream0Off.spotlight == SpotlightKind::themeAndSkin,
           "stream step 0 hands-on spotlights Background (no auto green screen)");
    check (juce::String (dStream0Off.bodyKey) != juce::String (dStream0On.bodyKey),
           "stream step 0 updates copy when user toggles backdrop");
    check (dStream1On.action == ActionKind::none && dStream1Off.action == ActionKind::none
           && juce::String (dStream1On.bodyKey) != juce::String (dStream1Off.bodyKey),
           "stream step 1 teaches Background/Tray/Taskbar revert cleanly");
    check (dStream3Vis.action == ActionKind::none && dStream3Vis.spotlight == SpotlightKind::hideChrome
           && juce::String (dStream3Vis.bodyKey) != juce::String (dStream3Hid.bodyKey),
           "stream step 3 spotlights Hide and dynamically celebrates when chrome is hidden");

    // 验证 DAW Screen-Rec Step 3 引导直接导出音视频 MP4，Step 4 引导隐藏模式（动态庆祝反馈）
    const auto dDaw2Export = getStepDescriptor (Scenario::dawRecording, 2, false, false, PinkXP::BackdropMode::normal, false, false);
    check (dDaw2Export.spotlight == SpotlightKind::exportVideo
           && dDaw2Export.action == ActionKind::openExportVideo
           && juce::String (dDaw2Export.actionButtonKey) == "Open Export Video",
           "dawRecording step 3 guides direct Export Video (MP4)");
    const auto dDaw3Vis = getStepDescriptor (Scenario::dawRecording, 3, false, false, PinkXP::BackdropMode::normal, false, false);
    const auto dDaw3Hid = getStepDescriptor (Scenario::dawRecording, 3, false, false, PinkXP::BackdropMode::normal, false, true);
    check (dDaw3Vis.action == ActionKind::none && dDaw3Vis.spotlight == SpotlightKind::hideChrome
           && juce::String (dDaw3Vis.bodyKey) != juce::String (dDaw3Hid.bodyKey),
           "dawRecording step 4 hands-on spotlights Hide Mode and dynamically reacts to chromeHidden");

    // 验证专业混音赛道 Windows 下第 3 步 Stick 贴边模式引导、第 4 步扒谱、第 5 步隐藏模式
    if (isStickModeSupportedOnPlatform())
    {
        const auto dStickOff = getStepDescriptor (Scenario::proAudio, 2, false, false, PinkXP::BackdropMode::normal, false);
        const auto dStickOn  = getStepDescriptor (Scenario::proAudio, 2, false, false, PinkXP::BackdropMode::normal, true);
        check (dStickOff.spotlight == SpotlightKind::stickControl, "proAudio step 3 spotlights stickControl");
        check (dStickOff.action == ActionKind::toggleStickMode,    "proAudio step 3 toggles stick mode");
        check (juce::String (dStickOff.actionButtonKey) != juce::String (dStickOn.actionButtonKey),
               "proAudio step 3 flips label between Enable and Exit Stick Mode");
        const auto dProStep4 = getStepDescriptor (Scenario::proAudio, 3, false, false, PinkXP::BackdropMode::normal, false);
        check (dProStep4.action == ActionKind::switchToTranscriber, "proAudio step 4 offers Try Transcriber");
        const auto dProLastVis = getStepDescriptor (Scenario::proAudio, 4, false, false, PinkXP::BackdropMode::normal, false, false);
        const auto dProLastHid = getStepDescriptor (Scenario::proAudio, 4, false, false, PinkXP::BackdropMode::normal, false, true);
        check (dProLastVis.spotlight == SpotlightKind::hideChrome
               && juce::String (dProLastVis.bodyKey) != juce::String (dProLastHid.bodyKey),
               "proAudio step 5 spotlights Hide Mode and dynamically reacts to chromeHidden");
    }
}

void testBubblePlacementGeometry()
{
    using namespace y2k::onboarding;

    struct Case
    {
        const char*          name;
        juce::Rectangle<int> editor;
        juce::Rectangle<int> spotlight;
        int                  bw;
        int                  bh;
        bool                 preferSide;
        bool                 expectNoOverlap;
    };

    const Case cases[] = {
        { "OBS 1200x280 bottom-left SKIN",   { 0, 0, 1200, 280 }, { 8, 240, 320, 36 },   380, 134, false, true },
        { "OBS 1200x280 bottom-right Hide",  { 0, 0, 1200, 280 }, { 1120, 240, 72, 36 }, 380, 134, false, true },
        { "OBS 1200x280 bottom Source",      { 0, 0, 1200, 280 }, { 860, 240, 180, 36 }, 380, 134, false, true },
        { "Pet right-side module",           { 0, 0, 1120, 680 }, { 820, 380, 260, 220 }, 380, 140, true,  true },
        { "ProAudio top-left module",        { 0, 0, 1440, 800 }, { 8, 30, 620, 360 },   390, 146, true,  true },
        { "VirtuPet full canvas",            { 0, 0, 1120, 680 }, { 4, 28, 1112, 610 },  390, 146, false, false },
        { "Narrow 360x900 sidebar",          { 0, 0, 360, 900 },  { 8, 860, 344, 34 },   340, 148, false, true }
    };

    for (const auto& c : cases)
    {
        const auto b = computeCoachBubbleBounds (c.editor, c.spotlight, c.bw, c.bh, c.preferSide);
        check (! b.isEmpty(), c.name);
        check (c.editor.contains (b), c.name);
        if (c.expectNoOverlap)
            check (! b.intersects (c.spotlight), c.name);
    }
}

void testChooserAndOverlayInteractions (const juce::File& dumpDir)
{
    using namespace y2k::onboarding;

    const auto prevLang = y2k::i18n::getCurrentLanguageCode();
    struct LangGuard
    {
        juce::String saved;
        ~LangGuard() { if (saved.isNotEmpty()) y2k::i18n::setLanguage (saved); }
    } langGuard { prevLang };
    juce::ignoreUnused (langGuard);

    // 1) 6 皮肤 × 2 语言尺寸校验 + 离屏渲染
    const PinkXP::SkinId skins[] = {
        PinkXP::SkinId::pinkXP,
        PinkXP::SkinId::chrome,
        PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,
        PinkXP::SkinId::neon,
        PinkXP::SkinId::crt
    };

    for (const char* lang : { "en", "zh-CN" })
    {
        y2k::i18n::setLanguage (lang);
        for (auto skin : skins)
        {
            PinkXP::applySkin (skin);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            if (skin == PinkXP::SkinId::glass)
                testGlassTooltip (dumpDir, lang);
            OnboardingChooserContent chooser (true);
            const auto req = chooser.computeRequiredSize();
            check (req.x >= 680 && req.x <= 960, "chooser required width reasonable");
            check (req.y >= 420 && req.y <= 640, "chooser required height reasonable");

            const auto img = renderComponentSoftware (chooser, req.x, req.y);
            check (img.isValid() && img.getWidth() == req.x && img.getHeight() == req.y, "chooser rendered");

            if (skin == PinkXP::SkinId::pinkXP)
                savePngIfRequested (dumpDir, juce::String ("chooser_pixel_") + lang + ".png", img);
            else if (skin == PinkXP::SkinId::crt && juce::String (lang) == "zh-CN")
                savePngIfRequested (dumpDir, "chooser_crt_zh.png", img);
            else if (skin == PinkXP::SkinId::neon && juce::String (lang) == "en")
                savePngIfRequested (dumpDir, "chooser_neon_en.png", img);
        }
    }

    // 恢复默认皮肤与英文做按键与回调测试
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    y2k::i18n::setLanguage ("en");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    // 2) Chooser 键盘 1-4 & Esc 回调
    {
        Scenario picked = Scenario::none;
        bool skipped = false;
        OnboardingChooserContent chooser (false);
        chooser.setBounds (0, 0, 760, 460);
        chooser.onScenarioChosen = [&] (Scenario s) { picked = s; };
        chooser.onSkipChosen     = [&]() { skipped = true; };

        check (chooser.keyPressed (juce::KeyPress ('1', juce::ModifierKeys(), '1')), "key 1 handled");
        check (picked == Scenario::musicDesk, "key 1 picks musicDesk");
        check (chooser.keyPressed (juce::KeyPress ('2', juce::ModifierKeys(), '2')), "key 2 handled");
        check (picked == Scenario::pixelPet, "key 2 picks pixelPet");
        check (chooser.keyPressed (juce::KeyPress ('3', juce::ModifierKeys(), '3')), "key 3 handled");
        check (picked == Scenario::proAudio, "key 3 picks proAudio");
        check (chooser.keyPressed (juce::KeyPress ('4', juce::ModifierKeys(), '4')), "key 4 handled");
        check (picked == Scenario::streamOverlay, "key 4 picks streamOverlay");
        check (chooser.keyPressed (juce::KeyPress ('5', juce::ModifierKeys(), '5')), "key 5 handled");
        check (picked == Scenario::dawRecording, "key 5 picks dawRecording");
        check (chooser.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)), "Esc handled");
        check (skipped, "Esc triggers skip");
    }

    // 3) CoachOverlay 自毁回调安全性（回调内立即 reset overlay，不可崩溃）
    {
        auto overlay = std::make_unique<OnboardingCoachOverlay>();
        bool nextCalled = false;
        bool skipCalled = false;
        overlay->onNextRequested = [&]()
        {
            nextCalled = true;
            overlay.reset();
        };
        overlay->onSkipRequested = [&]()
        {
            skipCalled = true;
            overlay.reset();
        };
        overlay->setBounds (0, 0, 1200, 280);
        overlay->showStep (getStepDescriptor (Scenario::streamOverlay, 0, false), { 8, 240, 300, 36 });
        check (overlay->isStepActive(), "overlay active");
        check (overlay->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)), "Enter triggers next safely");
        check (nextCalled && overlay == nullptr, "self-destroying next callback completed safely");

        overlay = std::make_unique<OnboardingCoachOverlay>();
        overlay->onSkipRequested = [&]()
        {
            skipCalled = true;
            overlay.reset();
        };
        overlay->setBounds (0, 0, 1120, 680);
        overlay->showStep (getStepDescriptor (Scenario::pixelPet, 0, false), { 8, 30, 1100, 600 });
        overlay->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)); // open confirm
        overlay->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // confirm skip -> self-destroy
        check (skipCalled && overlay == nullptr, "self-destroying skip callback completed safely");
    }
}

void testProcessorAndEditorIntegration (const juce::File& dumpDir)
{
    using namespace y2k::onboarding;

    // 1) 持久化往返（含 onboardingScenario 与旧存档缺键兼容）
    {
        Y2KmeterAudioProcessor p1;
        check (! p1.isTutorialCompleted(), "fresh processor tutorialCompleted == false");
        check (p1.getOnboardingScenario() == 0, "fresh processor onboardingScenario == 0");

        p1.setTutorialCompleted (true);
        p1.setOnboardingScenario (static_cast<int> (Scenario::streamOverlay));
        juce::MemoryBlock blob;
        p1.getStateInformation (blob);

        Y2KmeterAudioProcessor p2;
        p2.setStateInformation (blob.getData(), (int) blob.getSize());
        check (p2.isTutorialCompleted(), "restored tutorialCompleted == true");
        check (p2.getOnboardingScenario() == static_cast<int> (Scenario::streamOverlay), "restored onboardingScenario == 4");
    }

    struct ScopedWrapperType
    {
        explicit ScopedWrapperType (juce::AudioProcessor::WrapperType wt)
        {
            juce::AudioProcessor::setTypeOfNextNewPlugin (wt);
        }
        ~ScopedWrapperType()
        {
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        }
    };

    // 2) Editor 插件宿主屏蔽校验（VST3 下必须彻底禁用引导）
    {
        ScopedWrapperType wtGuard (juce::AudioProcessor::wrapperType_VST3);
        juce::ignoreUnused (wtGuard);
        Y2KmeterAudioProcessor vstProc;
        check (vstProc.wrapperType == juce::AudioProcessor::wrapperType_VST3, "vstProc has wrapperType_VST3");
        std::unique_ptr<Y2KmeterAudioProcessorEditor> vstEd (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (vstProc.createEditor()));
        check (vstEd != nullptr, "created VST3 editor");
        if (vstEd != nullptr)
        {
            vstEd->applyOnboardingScenarioAndStartGuide (Scenario::pixelPet);
            check (! vstEd->isOnboardingActive(), "VST3 host strictly ignores onboarding");
           #if JUCE_WINDOWS
            if (auto* ws = vstEd->getWorkspace(); ws && ws->onStyleStripRequested) ws->onStyleStripRequested (ModuleWorkspace::StyleOrigin::footer);
            auto* strip = visibleWindow<WelcomePanel>();
            check (strip && ! strip->inSetup() && ! vstEd->isOnboardingActive(), "VST3 can use daily styles without onboarding");
            if (strip) strip->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            pumpPendingMessages (40);
           #endif
            vstEd->showSteamReviewBanner();
            check (! vstEd->isSteamReviewBannerVisible(), "VST3 host strictly ignores SteamReviewBanner");
        }
        vstEd.reset();
    }

    // 3) Standalone Editor 4 赛道实机集成 + 离屏截图验收
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    ScopedWrapperType standaloneGuard (juce::AudioProcessor::wrapperType_Standalone);
    juce::ignoreUnused (standaloneGuard);
    Y2KmeterAudioProcessor proc;
    check (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone, "proc has wrapperType_Standalone");
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr, "created Standalone Y2KmeterAudioProcessorEditor");
    if (ed == nullptr)
        return;

    // 构造期不应在未上屏时自动弹顶层窗口或占住 overlay
    check (! ed->isOnboardingActive(), "headless editor ctor does not eagerly launch onboarding");
    testWelcomeStrip (*ed, proc.getAnalyserHub(), dumpDir);

    // 赛道 2（电子宠物）中文离屏快照
    const auto prevLang = y2k::i18n::getCurrentLanguageCode();
    struct LangGuard
    {
        juce::String saved;
        ~LangGuard() { if (saved.isNotEmpty()) y2k::i18n::setLanguage (saved); }
    } langGuard { prevLang };
    juce::ignoreUnused (langGuard);

    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
   #if JUCE_WINDOWS
    testWelcomeWindows (*ed, proc);
   #endif

    auto findOverlay = [&]() -> y2k::onboarding::OnboardingCoachOverlay*
    {
        for (int i = 0; i < ed->getNumChildComponents(); ++i)
            if (auto* ov = dynamic_cast<y2k::onboarding::OnboardingCoachOverlay*> (ed->getChildComponent (i)))
                return ov;
        return nullptr;
    };

    // 赛道 1（听歌桌搭）中文离屏快照：验证进入后绝不自动打开 Winamp，须等用户点击按钮
    ed->applyOnboardingScenarioAndStartGuide (Scenario::musicDesk);
    pumpPendingMessages (30);
    check (ed->isOnboardingActive(), "musicDesk guide active");
    check (! ed->hasActiveWinampModule(), "musicDesk does NOT auto-open Winamp before user clicks button");
    check (proc.getOnboardingScenario() == static_cast<int> (Scenario::musicDesk), "processor records musicDesk");
    {
        const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
        savePngIfRequested (dumpDir, "track1_music_step1_zh.png", img);
    }

    // 赛道 2（电子宠物）Step 1 与 Step 3（无脱离，改透明穿底引导）中文离屏快照
    ed->applyOnboardingScenarioAndStartGuide (Scenario::pixelPet);
    check (ed->isOnboardingActive(), "pixelPet guide active");
    check (proc.getOnboardingScenario() == static_cast<int> (Scenario::pixelPet), "processor records pixelPet");
    {
        const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
        savePngIfRequested (dumpDir, "track2_pet_step1_zh.png", img);
    }
    if (auto* ov = findOverlay())
    {
        ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 0 -> 1 (auto-adds pet)
        ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 1 -> 2 (hands-on transparent guide)
        auto* tools = titleToolsFor (*ed);
        check (tools && ov->getHighlightArea() == tools->anchor (WindowTools::backdrop).getBounds()
               && ov->getCurrentDescriptor().action == ActionKind::none
               && ov->getCurrentDescriptor().spotlight == SpotlightKind::themeAndSkin
               && PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal,
               "pixelPet step 3 keeps Normal and spotlights the visible Background tool");
        const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
        savePngIfRequested (dumpDir, "track2_pet_step3_zh.png", img);
    }

    // 赛道 3（专业混音）：验证点击“展开齿轮设置”后抽屉真正保持打开，且覆盖层放行抽屉内点击
    ed->applyOnboardingScenarioAndStartGuide (Scenario::proAudio);
    check (ed->isOnboardingActive(), "proAudio guide active");
    check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal, "proAudio uses normal backdrop");
    {
        const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
        savePngIfRequested (dumpDir, "track3_pro_step1_zh.png", img);
    }
    if (auto* ov = findOverlay())
    {
        if (ov->onActionRequested)
            ov->onActionRequested (ActionKind::openModuleGear);
        pumpPendingMessages (40);
        const auto drawerBounds = ModulePanel::getOpenInWindowDrawerBoundsIn (*ed);
        #if JUCE_WINDOWS
        check (! drawerBounds.isEmpty(), "proAudio openModuleGear keeps control drawer open after async dispatch");
        #endif
        if (! drawerBounds.isEmpty())
        {
            const auto pt = drawerBounds.getCentre();
            if (! ov->getBubbleBounds().contains (pt))
                check (! ov->hitTest (pt.x, pt.y), "coach overlay passes mouse hitTest through to open gear drawer");
        }
        const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
        savePngIfRequested (dumpDir, "track3_pro_step1_drawer_zh.png", img);

        // 验证聚光灯框住抬头「吸附」入口。
        if (isStickModeSupportedOnPlatform())
        {
            ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 0 -> 1
            ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 1 -> 2 (Stick)
            check (ov->getCurrentDescriptor().action == ActionKind::toggleStickMode,
                   "proAudio live step 3 uses toggleStickMode");
            auto* tools = titleToolsFor (*ed);
            check (tools && ! ov->getHighlightArea().isEmpty()
                   && ov->getHighlightArea() == tools->anchor (WindowTools::stick).getBounds(),
                   "proAudio Stick step highlights the visible title control");
            const auto stickImg = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
            savePngIfRequested (dumpDir, "track3_pro_step3_stick_zh.png", stickImg);
        }
    }

    // 赛道 4（OBS 直播挂件，1200×280）：验证默认正常背景 + 右侧极坐标声环 + 绿幕开/关 4 步闭环
    ed->applyOnboardingScenarioAndStartGuide (Scenario::streamOverlay);
    check (ed->isOnboardingActive(), "streamOverlay guide active");
    check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal, "streamOverlay starts in normal backdrop");
    {
        bool hasVisualStage = false;
        bool hasTempoKey    = false;
        if (auto* ws = ed->getWorkspace())
        {
            for (int i = 0; i < ws->getNumModules(); ++i)
            {
                if (auto* m = ws->getModule (i))
                {
                    if (m->getModuleType() == ModuleType::visualStage) hasVisualStage = true;
                    if (m->getModuleType() == ModuleType::tempoKey)    hasTempoKey    = true;
                }
            }
        }
        check (hasVisualStage && ! hasTempoKey, "streamOverlay preset replaces Tempo/Key with Polar Radar (visualStage)");
    }
    {
        const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
        savePngIfRequested (dumpDir, "track4_obs_step1_normal_zh.png", img);
    }

    // 模拟用户手动切换背景并检查引导同步。
    if (auto* ov = findOverlay())
    {
        auto* tools = titleToolsFor (*ed);
        check (tools && ov->getHighlightArea() == tools->anchor (WindowTools::backdrop).getBounds(),
               "OBS guide targets the visible Background control");
        const auto bodyBefore = juce::String (ov->getCurrentDescriptor().bodyKey);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen, "manual greenScreen switch activates greenScreen");
        check (PinkXP::isChromaRevealed (*ed), "Editor chrome stays revealed during OBS greenScreen step");
        check (juce::String (ov->getCurrentDescriptor().bodyKey) != bodyBefore,
               "CoachOverlay dynamically celebrates when user manually enables Green Screen");
        {
            const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
            savePngIfRequested (dumpDir, "track4_obs_step2_green_zh.png", img);
        }

        // 用户手动切回正常背景 → 文案同步更新
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal, "manual revert restores normal backdrop");
        check (juce::String (ov->getCurrentDescriptor().bodyKey) == bodyBefore,
               "CoachOverlay returns to prompt copy when reverted to Normal");
        {
            const auto img = renderComponentSoftware (*ed, ed->getWidth(), ed->getHeight());
            savePngIfRequested (dumpDir, "track4_obs_step2_off_zh.png", img);
        }

        // 走完 Step 2/3/4（先临时开回绿幕验证结束时自动解除 chroma 固定）
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 0 -> 1 (2/4)
        check (ed->isOnboardingActive(), "step 2/4 active");
        ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 1 -> 2 (3/4)
        check (ed->isOnboardingActive(), "step 3/4 active");
        ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 2 -> 3 (4/4)
        check (ed->isOnboardingActive(), "step 4/4 active");
        ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // step 3 -> Done! (completeTutorial)
    }
    check (! ed->isOnboardingActive(), "completing step 4/4 deactivates onboarding");
    check (proc.isTutorialCompleted(), "completing marks processor tutorialCompleted == true");
    check (! PinkXP::isChromaRevealed (*ed), "chroma reveal unpinned after completing onboarding");

    // 清理：切回正常背景以免污染后续测试状态
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    ed.reset();
}

void testAutostartAndSteamWorkshopChooser()
{
    using namespace y2k::onboarding;

    // 1) v3.7.3 场景默认自启动策略：所有有效场景均默认勾选开机自启动（仅 Scenario::none 为 false）
    check (defaultAutostartForScenario (Scenario::musicDesk),     "defaultAutostart(musicDesk) == true");
    check (defaultAutostartForScenario (Scenario::pixelPet),      "defaultAutostart(pixelPet) == true");
    check (defaultAutostartForScenario (Scenario::proAudio),      "defaultAutostart(proAudio) == true");
    check (defaultAutostartForScenario (Scenario::streamOverlay), "defaultAutostart(streamOverlay) == true");
    check (! defaultAutostartForScenario (Scenario::none),        "defaultAutostart(none) == false");

    // 2) 非 Steam 构建：绝对不展示 Steam 创意工坊按钮
    {
        OnboardingChooserContent nonSteam (false, true);
        const auto sz = nonSteam.computeRequiredSize();
        nonSteam.setBounds (0, 0, sz.x, sz.y);
        check (nonSteam.getWorkshopButtonBounds().isEmpty(),
               "non-Steam chooser hides Steam Workshop secondary button");
        check (! nonSteam.getAutostartRowBounds().isEmpty(),
               "chooser shows autostart row when enabled");
        check (nonSteam.isAutostartChecked(),
               "chooser initially checks autostart for card 0 (musicDesk)");

        // 键盘切到 Card 2 (proAudio) -> 依旧保持默认勾选开机自启动
        nonSteam.keyPressed (juce::KeyPress (juce::KeyPress::downKey)); // 0 -> 2 (proAudio)
        check (nonSteam.isAutostartChecked(),
               "moving focus to proAudio keeps default autostart checked");
        nonSteam.keyPressed (juce::KeyPress (juce::KeyPress::upKey));   // 2 -> 0 (musicDesk)
        nonSteam.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)); // 0 -> 1 (pixelPet)
        check (nonSteam.isAutostartChecked(),
               "moving focus to pixelPet keeps default autostart checked");

        // 直接按数字键 3 选择 proAudio（未手动覆写）-> 回调拿到 autostart == true
        Scenario picked = Scenario::none;
        bool pickedAuto = false;
        nonSteam.onScenarioChosenWithAutostart = [&] (Scenario s, bool autoOn)
        {
            picked = s;
            pickedAuto = autoOn;
        };
        nonSteam.keyPressed (juce::KeyPress ('3'));
        check (picked == Scenario::proAudio && pickedAuto,
               "key '3' passes autostart=true by default");

        // 用户手动取消覆写复选框后，按 '3' 保留用户明确取消态
        nonSteam.setInitialAutostartState (false, true);
        picked = Scenario::none;
        pickedAuto = true;
        nonSteam.keyPressed (juce::KeyPress ('3'));
        check (picked == Scenario::proAudio && ! pickedAuto,
               "manual autostart opt-out override is preserved across scenario choice");
    }

    // 3) Steam 构建：展示创意工坊按钮且不与 Skip 按钮重叠（EN / ZH 双语校验）
    for (const char* lang : { "en", "zh-CN" })
    {
        y2k::i18n::setLanguage (lang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        OnboardingChooserContent steamChooser (true, true);
        const auto sz = steamChooser.computeRequiredSize();
        steamChooser.setBounds (0, 0, sz.x, sz.y);

        const auto wsBtn   = steamChooser.getWorkshopButtonBounds();
        const auto skipBtn = steamChooser.getSkipButtonBounds();
        const auto optRow  = steamChooser.getAutostartRowBounds();
        check (! wsBtn.isEmpty(), "Steam chooser displays Workshop secondary button");
        check (steamChooser.getLocalBounds().contains (wsBtn), "Workshop button inside chooser bounds");
        check (! wsBtn.intersects (skipBtn), "Workshop button does not overlap Skip button");
        check (! optRow.intersects (wsBtn), "Autostart row does not overlap Workshop button");
        check (! optRow.intersects (skipBtn), "Autostart row does not overlap Skip button");

        bool wsClicked = false;
        steamChooser.onWorkshopChosen = [&]() { wsClicked = true; };
        const auto img = renderComponentSoftware (steamChooser, sz.x, sz.y);
        check (img.isValid(), "Steam chooser software render succeeds");

        // 直接模拟点击 Workshop 按钮中心（通过 mouseDown）
        const auto fakeMouse = juce::Desktop::getInstance().getMainMouseSource();
        const juce::MouseEvent clickEv (
            fakeMouse, wsBtn.getCentre().toFloat(),
            juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
            0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
            &steamChooser, &steamChooser,
            juce::Time::getCurrentTime(),
            wsBtn.getCentre().toFloat(),
            juce::Time::getCurrentTime(), 1, false);
        steamChooser.mouseDown (clickEv);
        check (wsClicked, "clicking Steam Workshop button invokes onWorkshopChosen");
    }
    y2k::i18n::setLanguage ("en");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    // 4) AutostartHelper --autostart 参数拼装/解析 + 干跑模式安全校验（绝不触碰真实 HKCU Run）
    {
        const auto winCmd = y2k::standalone::buildWindowsAutostartCommand ("C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe");
        check (winCmd == "\"C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe\" --autostart",
               "buildWindowsAutostartCommand quotes exePath and appends --autostart");
        check (! y2k::standalone::hasAutostartCommandLineFlag (""), "empty cmdline has no --autostart");
        check (y2k::standalone::hasAutostartCommandLineFlag ("--autostart"), "bare --autostart detected");
        check (y2k::standalone::hasAutostartCommandLineFlag ("\"--autostart\""), "quoted --autostart detected");
        check (y2k::standalone::hasAutostartCommandLineFlag ("--foo --AUTOSTART --bar"), "case-insensitive --autostart detected");
        check (! y2k::standalone::hasAutostartCommandLineFlag ("--autostart-extra"), "partial prefix --autostart-extra rejected");
    }

    // 5) Steam --autostart 静默常驻绕过（跳过 SteamAPI_RestartAppIfNecessary，零强拉弹窗/不霸占正在游戏）
    {
        static int sNormalInitCalls = 0;
        static int sExCalls         = 0;
        static bool sLastSkipFlag   = false;
        sNormalInitCalls = 0;
        sExCalls = 0;
        sLastSkipFlag = false;

        y2k::steam::Backend mock {};
        mock.initialise = []() -> bool { ++sNormalInitCalls; return true; };
        mock.initialiseEx = [] (bool skip) -> bool
        {
            ++sExCalls;
            sLastSkipFlag = skip;
            if (skip)
                return false;
            ++sNormalInitCalls;
            return true;
        };
        mock.restartRequested = []() -> bool { return false; };

        const auto* prevBackend = y2k::steam::detail::backend();
        struct SteamBackendGuard
        {
            const y2k::steam::Backend* saved = nullptr;
            ~SteamBackendGuard() { y2k::steam::detail::installBackend (saved); }
        } guard { prevBackend };
        juce::ignoreUnused (guard);

        y2k::steam::detail::installBackend (&mock);
        check (! y2k::steam::initialise (true), "y2k::steam::initialise(true) returns false in --autostart silent bypass");
        check (sExCalls == 1 && sLastSkipFlag && sNormalInitCalls == 0,
               "--autostart skips SteamAPI_RestartAppIfNecessary and normal SteamAPI_Init");
        check (! y2k::steam::restartRequested(), "--autostart never sets restartRequested");
        check (y2k::steam::initialise (false), "manual launch y2k::steam::initialise(false) invokes normal Steam init");
        check (sExCalls == 2 && ! sLastSkipFlag && sNormalInitCalls == 1,
               "manual launch calls normal SteamAPI_Init exactly once");
    }

    // 6) 老用户升级零误弹判定（resolveFirstRunCompleted 全真值表）
    {
        check (resolveFirstRunCompleted (false, false, true, false),
               "upgrading veteran with existing settings but no ui.firstRunCompleted key is NEVER interrupted");
        check (! resolveFirstRunCompleted (false, false, false, false),
               "brand-new fresh install triggers first-run wizard");
        check (resolveFirstRunCompleted (false, false, false, true),
               "fresh settings with processor tutorialCompleted=true does not re-trigger");
        check (! resolveFirstRunCompleted (true, false, true, true),
               "explicit ui.firstRunCompleted=false respects incomplete first run");
        check (resolveFirstRunCompleted (true, true, false, false),
               "explicit ui.firstRunCompleted=true permanently suppresses auto-popup");
    }

    // 7) 150% DPI (uiScale=1.5f) @ 1280x720 视口约束下 4 卡 + 自启行 + Steam 工坊 + Skip 零越界零重叠
    {
        const float prevScale = PinkXP::uiScale();
        struct ScaleGuard { float saved; ~ScaleGuard() { PinkXP::setUiScale (saved); } } scaleGuard { prevScale };
        juce::ignoreUnused (scaleGuard);

        PinkXP::setUiScale (1.5f);
        for (const char* lang : { "en", "zh-CN" })
        {
            y2k::i18n::setLanguage (lang);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            OnboardingChooserContent chooser (true, true);
            const auto req = chooser.computeRequiredSize();
            const int w = juce::jmin (req.x, 1280 - 32);
            const int h = juce::jmin (req.y, 720 - 32);
            chooser.setBounds (0, 0, w, h);

            const auto b       = chooser.getLocalBounds();
            const auto optRow  = chooser.getAutostartRowBounds();
            const auto wsBtn   = chooser.getWorkshopButtonBounds();
            const auto skipBtn = chooser.getSkipButtonBounds();
            check (b.contains (optRow) && b.contains (wsBtn) && b.contains (skipBtn),
                   "150% DPI @ 1280x720: autostart/workshop/skip strictly inside dialog bounds");
            check (! wsBtn.intersects (skipBtn), "150% DPI @ 1280x720: workshop and skip do not overlap");
            check (! optRow.intersects (wsBtn) && ! optRow.intersects (skipBtn),
                   "150% DPI @ 1280x720: autostart row does not overlap footer buttons");
            for (int i = 0; i < 5; ++i)
            {
                const auto card = chooser.getCardBounds (i);
                check (b.contains (card) && card.getWidth() >= 220 && card.getHeight() >= 140,
                       "150% DPI @ 1280x720: all 5 cards inside bounds with readable height");
                check (! card.intersects (optRow), "150% DPI @ 1280x720: card does not overlap autostart row");
            }
            const auto img = renderComponentSoftware (chooser, w, h);
            check (img.isValid(), "150% DPI @ 1280x720 chooser software render succeeds");
        }
        y2k::i18n::setLanguage ("en");
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    }

   #if JUCE_WINDOWS
    ::SetEnvironmentVariableW (L"Y2KM_TEST_MODE", L"1");
   #else
    ::setenv ("Y2KM_TEST_MODE", "1", 1);
   #endif
    check (y2k::standalone::setLaunchAtLoginEnabled (true), "Autostart dry-run enable returns true");
    check (y2k::standalone::isLaunchAtLoginEnabled(),       "Autostart dry-run reports enabled");
    for (bool steam : { false, true })
        for (int path = 0; path < 4; ++path)
        {
            int writes = 0, routes = 0;
            bool enabled = true;
            OnboardingChooserDialog dialog ({ 0, 0, 900, 700 }, steam,
                [&] (Scenario) { ++routes; }, [&] { ++routes; }, [&] { ++routes; },
                [&] (bool value) { ++writes; enabled = value; });
            auto* ui = dynamic_cast<OnboardingChooserContent*> (dialog.getContentComponent());
            check (ui != nullptr && ui->isAutostartChecked(), "Dialog reflects current startup state");
            if (ui == nullptr) continue;
            ui->setInitialAutostartState (false, true);
            if (path == 0) ui->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
            if (path == 1) ui->onSkipChosen();
            if (path == 2) ui->onWorkshopChosen();
            dialog.closeButtonPressed();
            dialog.closeButtonPressed();
            check (routes == 1 && writes == 1 && ! enabled, "All exits apply opt-out exactly once");
        }
    check (y2k::standalone::setLaunchAtLoginEnabled (false), "Autostart dry-run disable returns true");
    check (! y2k::standalone::isLaunchAtLoginEnabled(),      "Autostart dry-run reports disabled");
    int writes = 0;
    OnboardingChooserDialog disabled ({ 0, 0, 900, 700 }, false, {}, {}, {},
                                       [&] (bool) { ++writes; });
    auto* ui = dynamic_cast<OnboardingChooserContent*> (disabled.getContentComponent());
    check (ui != nullptr && ! ui->isAutostartChecked(), "Preserve existing startup opt-out");
    if (ui != nullptr) ui->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    check (writes == 0, "Untouched choice never overwrites OS settings");
}

void testSteamReviewBannerLogicAndUi()
{
    using namespace y2k::review;

    // 1) 老用户资格真值表完整校验（含 380px 最小高度与 60s 会话预热缓冲）
    ReviewPromptEligibility base;
    base.steamBackendLinked    = true;
    base.isPluginHost          = false;
    base.reviewPromptShown     = false;
    base.runtimeSeconds        = kVeteranMinRuntimeSeconds; // 10800s (3h)
    base.distinctActiveDays    = 1;
    base.editorHeight          = 680;
    base.sessionVisibleSeconds = kMinSessionWarmupSeconds;  // 60s
    check (shouldShowReviewBanner (base), "veteran by 3h runtime eligible on Steam Standalone after 60s warmup");

    // 启动 0ms / <60s 预热期内不抢眼弹窗
    {
        auto e = base;
        e.sessionVisibleSeconds = 0.0;
        check (! shouldShowReviewBanner (e), "suppressed at cold startup t=0ms");
        e.sessionVisibleSeconds = kMinSessionWarmupSeconds - 0.5;
        check (! shouldShowReviewBanner (e), "suppressed below 60s warmup");
    }
    // Stick 250px / Compact 248px 矮窗避让
    {
        auto e = base;
        e.editorHeight = 250;
        check (! shouldShowReviewBanner (e), "suppressed on 250px Stick / Compact short window");
        e.editorHeight = kMinEditorHeightPx - 1;
        check (! shouldShowReviewBanner (e), "suppressed below 380px editor height");
        e.editorHeight = kMinEditorHeightPx;
        check (shouldShowReviewBanner (e), "eligible at >= 380px editor height");
    }

    // 阈值边界：10799s + 2天 仍不满足
    {
        auto e = base;
        e.runtimeSeconds = kVeteranMinRuntimeSeconds - 1.0;
        e.distinctActiveDays = kVeteranMinDistinctDays - 1;
        check (! shouldShowReviewBanner (e), "below both 3h and 3 days is NOT eligible");
    }
    // 独立启动 >= 3 天即可满足（即使时长 < 3h）
    {
        auto e = base;
        e.runtimeSeconds = 120.0;
        e.distinctActiveDays = kVeteranMinDistinctDays;
        check (shouldShowReviewBanner (e), "veteran by 3 distinct launch days eligible");
    }
    // 非 Steam 绝不展示
    {
        auto e = base;
        e.steamBackendLinked = false;
        e.runtimeSeconds = 999999.0;
        e.distinctActiveDays = 100;
        check (! shouldShowReviewBanner (e), "non-Steam build NEVER shows Steam review banner");
    }
    // 插件宿主（VST3/AU）绝不展示
    {
        auto e = base;
        e.isPluginHost = true;
        check (! shouldShowReviewBanner (e), "plugin host NEVER shows Steam review banner");
    }
    // 一次性抑制：已点击/关闭过终身不再展示
    {
        auto e = base;
        e.reviewPromptShown = true;
        check (! shouldShowReviewBanner (e), "reviewPromptShown=true permanently suppresses banner");
    }
    // 敏感态顺延抑制
    {
        auto e = base; e.onboardingActive = true;
        check (! shouldShowReviewBanner (e), "suppressed during onboarding");
    }
    {
        auto e = base; e.isFullscreen = true;
        check (! shouldShowReviewBanner (e), "suppressed during fullscreen");
    }
    {
        auto e = base; e.isClickThrough = true;
        check (! shouldShowReviewBanner (e), "suppressed during click-through");
    }
    {
        auto e = base; e.isHiddenInTray = true;
        check (! shouldShowReviewBanner (e), "suppressed while hidden in tray");
    }
    {
        auto e = base; e.isMinimised = true;
        check (! shouldShowReviewBanner (e), "suppressed while minimised");
    }
    {
        auto e = base; e.isChromeHidden = true;
        check (! shouldShowReviewBanner (e), "suppressed while chrome hidden (OBS clean capture)");
    }

    // 2) 独立启动自然日去重计数 + 持久化（严格隔离于临时文件，绝不触碰真实 %APPDATA%）
    {
        const auto dayStr = formatLocalCalendarDay (juce::Time::getCurrentTime());
        check (dayStr.length() == 10 && dayStr[4] == '-' && dayStr[7] == '-',
               "formatLocalCalendarDay returns YYYY-MM-DD");

        const auto tempFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("y2k_p04_review_days_test.settings");
        tempFile.deleteFile();
        {
            juce::PropertiesFile::Options opts;
            opts.storageFormat = juce::PropertiesFile::storeAsXML;
            juce::PropertiesFile pf (tempFile, opts);

            check (recordStandaloneLaunchCalendarDay (pf, "2026-12-01") == 1, "day 1 -> count 1");
            check (recordStandaloneLaunchCalendarDay (pf, "2026-12-01") == 1, "same day dedup -> still 1");
            check (recordStandaloneLaunchCalendarDay (pf, "2026-12-02") == 2, "day 2 -> count 2");
            check (recordStandaloneLaunchCalendarDay (pf, "2026-12-03") == 3, "day 3 -> count 3");
            pf.save();
        }
        {
            juce::PropertiesFile::Options opts;
            opts.storageFormat = juce::PropertiesFile::storeAsXML;
            juce::PropertiesFile pf (tempFile, opts);
            check (pf.getIntValue (kKeyActiveDayCount, 0) == 3, "activeDayCount persists across reload");
            check (pf.getValue (kKeyLastActiveDay, {}) == "2026-12-03", "lastActiveDay persists across reload");
        }
        tempFile.deleteFile();
    }

    // 3) openSteamReviewUrl 路由：优先 Steam Overlay，失败回退 https:// 校验默认浏览器，拦截非 https URL
    {
        int overlayCalls = 0, browserCalls = 0;
        juce::String lastBrowserUrl;
        auto okOverlay = [&] (const char*) { ++overlayCalls; return true; };
        auto failOverlay = [&] (const char*) { ++overlayCalls; return false; };
        auto mockBrowser = [&] (const juce::String& u) { ++browserCalls; lastBrowserUrl = u; return true; };

        check (! openSteamReviewUrl ("http://store.steampowered.com/recommended/recommendgame/4972120",
                                     okOverlay, mockBrowser),
               "non-https URL rejected");
        check (overlayCalls == 0 && browserCalls == 0, "rejected URL invokes zero openers");

        check (openSteamReviewUrl (kSteamReviewPageUrl, okOverlay, mockBrowser),
               "overlay opener success short-circuits browser fallback");
        check (overlayCalls == 1 && browserCalls == 0, "browser not called when overlay succeeds");

        check (openSteamReviewUrl (kSteamReviewPageUrl, failOverlay, mockBrowser),
               "browser fallback succeeds when overlay unavailable");
        check (overlayCalls == 2 && browserCalls == 1 && lastBrowserUrl == kSteamReviewPageUrl,
               "browser fallback receives exact Steam review URL");
    }

    // 4) SteamReviewBanner 组件双语布局 + 宽/窄双尺寸无重叠 + 自毁回调安全
    for (const char* lang : { "en", "zh-CN" })
    {
        y2k::i18n::setLanguage (lang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        for (int w : { 1120, 640 })
        {
            auto banner = std::make_unique<SteamReviewBanner>();
            const int cardH = banner->computeRequiredHeight (w);
            const int totalW = w + SteamReviewBanner::kShadowMargin;
            const int totalH = cardH + SteamReviewBanner::kShadowMargin;
            check (cardH >= 36 && cardH <= 110, "SteamReviewBanner height in clean non-modal range");
            banner->setBounds (0, 0, totalW, totalH);

            const auto cardB = banner->getCardBounds();
            const auto msgB  = banner->getMessageBounds();
            const auto revB  = banner->getReviewButtonBounds();
            const auto disB  = banner->getDismissButtonBounds();
            check (cardB.contains (revB), "Review button inside banner card bounds");
            check (cardB.contains (disB), "Dismiss button inside banner card bounds");
            check (! revB.intersects (disB), "Review and Dismiss buttons do not overlap");
            check (! msgB.intersects (revB) && ! msgB.intersects (disB), "Message does not overlap buttons");
            check (! banner->hitTest (totalW - 1, totalH - 1), "4px shadow corner passes mouse clicks through");

            const auto img = renderComponentSoftware (*banner, totalW, totalH);
            check (img.isValid(), "SteamReviewBanner software render valid");

            // 验证自毁回调安全（回调内销毁 banner 自身）
            bool fired = false;
            banner->onDismissClicked = [&]()
            {
                fired = true;
                banner.reset();
            };
            const auto fakeMouse = juce::Desktop::getInstance().getMainMouseSource();
            const juce::MouseEvent downEv (
                fakeMouse, disB.getCentre().toFloat(),
                juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                banner.get(), banner.get(),
                juce::Time::getCurrentTime(),
                disB.getCentre().toFloat(),
                juce::Time::getCurrentTime(), 1, false);
            const juce::MouseEvent upEv (
                fakeMouse, disB.getCentre().toFloat(),
                juce::ModifierKeys(),
                0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                banner.get(), banner.get(),
                juce::Time::getCurrentTime(),
                disB.getCentre().toFloat(),
                juce::Time::getCurrentTime(), 1, false);
            banner->mouseDown (downEv);
            banner->mouseUp (upEv);
            check (fired && banner == nullptr, "SteamReviewBanner self-destroying callback is UAF-safe");
        }
    }

    // 5) 验证所有新增中文字条均已在 zh-CN.lang 中完整翻译（不回退为英文原文）
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    const char* const p04ZhKeys[] = {
        "Start at Login",
        "Start Y2K Meter at login (can disable anytime in System Tray)",
        "Or browse Workshop presets ->",
        "Open Export Video",
        "Focus Mode",
        "Enjoying Y2K Meter? It's 100% free & open-source - an honest review on Steam really helps an indie dev!",
        "Leave a Review on Steam",
        "Don't Ask Again"
    };
    for (const char* k : p04ZhKeys)
    {
        const auto translated = y2k::tr (k);
        check (translated.isNotEmpty() && translated != juce::String (k),
               "P04 zh-CN translation exists and differs from English key");
    }
    check (! y2k::tr ("Or browse Workshop presets ->").containsIgnoreCase ("Steam"),
           "Workshop chooser CTA zh-CN translation never mentions Steam");

    // 6) 真实 PluginEditor 零裁切悬浮几何不变量 + Pixel Pet 清爽无重叠布局不变量
    {
        struct ScopedStandaloneWt
        {
            ScopedStandaloneWt()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
            ~ScopedStandaloneWt() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
        } wtGuard;
        juce::ignoreUnused (wtGuard);

        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr, "created editor for floating banner & pixelPet geometry invariants");
        if (ed != nullptr && ed->getWorkspace() != nullptr)
        {
            ed->setBounds (0, 0, 1120, 680);
            if (ed->getWorkspace()->onLayoutPresetChanged)
                ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
            ed->setBounds (0, 0, 1120, 680);

            const auto wsBefore = ed->getWorkspace()->getBounds();
            ed->showSteamReviewBanner();
            const auto wsAfterShow = ed->getWorkspace()->getBounds();
            const auto bannerB     = ed->getSteamReviewBannerBounds();
            const auto tbInEd      = ed->getWorkspace()->getToolbarArea().translated (
                ed->getWorkspace()->getX(), ed->getWorkspace()->getY());

            check (wsAfterShow == wsBefore, "showSteamReviewBanner leaves workspace bounds 100% IDENTICAL (zero clip)");
            check (! bannerB.isEmpty() && ed->getLocalBounds().contains (bannerB),
                   "floating SteamReviewBanner lies strictly within editor bounds");
            check (! bannerB.intersects (tbInEd) && bannerB.getBottom() <= tbInEd.getY(),
                   "floating SteamReviewBanner sits strictly above bottom toolbar with zero overlap");

            ed->hideSteamReviewBanner();
            check (ed->getWorkspace()->getBounds() == wsBefore,
                   "hideSteamReviewBanner preserves exact workspace bounds");

            // 清爽 Pixel Pet 伴侣开局布局（仅底条 2 表 + 上方开放陪伴场 + 领养后宠物零重叠）
            ed->applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario::pixelPet);
            check (ed->getWorkspace()->getNumModules() == 2,
                   "pixelPet starter layout uses clean 2-module bottom strip instead of 7-meter wall");
            for (int i = 0; i < ed->getNumChildComponents(); ++i)
            {
                if (auto* ov = dynamic_cast<y2k::onboarding::OnboardingCoachOverlay*> (ed->getChildComponent (i)))
                {
                    if (ov->onActionRequested)
                        ov->onActionRequested (y2k::onboarding::ActionKind::adoptVirtuPet);
                    break;
                }
            }
            ModulePanel* petMod = ed->findVirtuPetModuleForTest();
            check (petMod != nullptr, "pixelPet adoptVirtuPet spawns VirtuPetModule");
            if (petMod != nullptr)
            {
                bool anyOverlap = false;
                if (! petMod->isFloating())
                {
                    for (int i = 0; i < ed->getWorkspace()->getNumModules(); ++i)
                    {
                        auto* other = ed->getWorkspace()->getModule (i);
                        if (other != nullptr && other != petMod && petMod->getBounds().intersects (other->getBounds()))
                            anyOverlap = true;
                    }
                }
                check (! anyOverlap, "adopted VirtuPet and HUD have ZERO overlap with any module or titlebar");
            }
        }
        ed.reset();
    }

    y2k::i18n::setLanguage ("en");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

void feedSyntheticAudio (Y2KmeterAudioProcessor& proc, ModuleWorkspace* preview)
{
    constexpr double sr = 48000.0;
    constexpr int blockSize = 512;
    proc.prepareToPlay (sr, blockSize);
    juce::AudioBuffer<float> buf (2, blockSize);
    juce::MidiBuffer midi;
    double phase1 = 0.0, phase2 = 0.0, phase3 = 0.0, phase4 = 0.0;

    for (int blk = 0; blk < (preview ? 304 : 48); ++blk)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const double t = (double) (blk * blockSize + i) / sr;
            const float env = 0.65f + 0.30f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 2.2 * t);
            const float sL = env * (0.34f * (float) std::sin (phase1)
                                  + 0.22f * (float) std::sin (phase2)
                                  + 0.16f * (float) std::sin (phase3)
                                  + 0.10f * (float) std::sin (phase4));
            const float sR = env * (0.32f * (float) std::sin (phase1 + 0.45)
                                  + 0.24f * (float) std::sin (phase2 - 0.35)
                                  + 0.14f * (float) std::sin (phase3 + 0.8)
                                  + 0.11f * (float) std::sin (phase4 - 0.5));
            buf.setSample (0, i, sL);
            buf.setSample (1, i, sR);
            phase1 += 2.0 * juce::MathConstants<double>::pi * 110.0  / sr;
            phase2 += 2.0 * juce::MathConstants<double>::pi * 440.0  / sr;
            phase3 += 2.0 * juce::MathConstants<double>::pi * 1760.0 / sr;
            phase4 += 2.0 * juce::MathConstants<double>::pi * 5280.0 / sr;
        }
        proc.processBlock (buf, midi);
        // A software preview has no native peer. Dispatch each analysis frame
        // so the history meter shows the whole input, not a single last sample.
        if (preview && (blk & 1) != 0)
        {
            auto& hub = proc.getAnalyserHub();
            hub.dispatchFrameNow ((double) (blk + 1) * blockSize / sr);
            if (const auto audio = hub.getLatestFrame())
                for (int i = 0; i < preview->getNumModules(); ++i)
                    if (auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (preview->getModule (i)))
                        listener->onFrame (*audio);
        }
    }
}

#if JUCE_WINDOWS
void testCanvasWorkflow (const juce::File& dumpDir)
{
    using Rect = juce::Rectangle<int>;
    using Mode = PinkXP::BackdropMode;
    struct Restore
    {
        juce::String language = y2k::i18n::getCurrentLanguageCode();
        PinkXP::SkinId skin = PinkXP::getCurrentSkin();
        PinkXP::ThemeId theme = PinkXP::getCurrentThemeId();
        Mode backdrop = PinkXP::getBackdropMode();
        ~Restore()
        {
            y2k::media::SystemMediaService::getInstance().setMockSnapshotOverride (false);
            PinkXP::applyBackdropMode (backdrop);
            PinkXP::applySkin (skin);
            PinkXP::applyTheme (theme);
            y2k::i18n::setLanguage (language);
        }
    } restore;
    y2k::media::SystemMediaSnapshot song;
    song.active = song.playing = song.canControl = true;
    song.title = juce::String::fromUTF8 ("凌晨三点的便利店");
    song.sourceAppId = "spotify.exe";
    song.sessionId = 91;
    y2k::media::SystemMediaService::getInstance().setMockSnapshotOverride (true, song);
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applyBackdropMode (Mode::normal);
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    Y2KmeterAudioProcessor proc;
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    proc.setTutorialCompleted (true);
    proc.setAnalysisActive (true);
    auto& hub = proc.getAnalyserHub();
    hub.setExternalFrameClock (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> editor (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (! editor || ! editor->getWorkspace()) { check (false, "Canvas editor construction"); return; }
    auto& ws = *editor->getWorkspace();
    editor->setSize (1136, 704);
    editor->setVisible (true);
    // Let the editor finish its deferred typeface and theme setup before
    // capturing the first frame so the preview and committed frame match.
    pumpPendingMessages (25);
    if (auto* tools = titleToolsFor (*editor))
    {
        tools->transport.setListening (true);
        tools->transport.refresh ({});
    }
    editor->resized();
    ws.clearAllModules();
    ws.hidePresetRestoreBanner();
    ws.setLayoutLocked (false);
    const auto canvas = ws.getCanvasArea();
    auto* add = dynamic_cast<juce::Button*> (ws.findChildWithID ("canvasAddModule"));
    if (! add || ! add->onClick) { check (false, "Canvas Add button missing"); return; }
    auto refresh = [&]
    {
        const auto now = juce::Time::getCurrentTime();
        const auto centre = canvas.getCentre().toFloat();
        ws.mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
            centre, juce::ModifierKeys(), 0.f, 0.f, 0.f, 0.f, 0.f, &ws, &ws, now, centre, now, 0, false));
    };
    auto shot = [&] (const char* name)
    {
        if (! dumpDir.isDirectory()) return;
        // In this software renderer there is no native peer. The normal
        // visibility timer can unsubscribe between popup callbacks.
        if (auto* tools = titleToolsFor (*editor))
        {
            tools->transport.setListening (true);
            tools->transport.refresh ({});
        }
        savePngIfRequested (dumpDir, name,
            renderComponentSoftware (*editor, editor->getWidth(), editor->getHeight()));
    };
    refresh();
    check (add->isVisible() && add->getWantsKeyboardFocus() && add->hitTest (1, 1)
           && add->getBounds().getCentre().getDistanceFrom (canvas.getCentre()) <= 1.5f, "Empty canvas Add is centred and focusable");
    shot ("canvas-empty.png");
    for (auto mode : { Mode::greenScreen, Mode::transparent, Mode::transparentClickThrough })
    {
        PinkXP::applyBackdropMode (mode);
        refresh();
        check (! add->isVisible() && ! add->hitTest (1, 1), "Capture modes remove the Add hit area");
    }
    PinkXP::applyBackdropMode (Mode::normal);
    auto wallpaperQuery = ws.isWallpaperModeActiveQuery;
    ws.isWallpaperModeActiveQuery = [] { return true; };
    refresh();
    check (! add->isVisible() && ! add->hitTest (1, 1), "Wallpaper disables the Add button");
    ws.isWallpaperModeActiveQuery = wallpaperQuery;
    editor->setChromeVisible (false);
    refresh();
    check (ws.isPureMeterMode() && ! add->isVisible() && ! add->hitTest (1, 1),
           "Focus removes both the Add button and its hit area");
    editor->setChromeVisible (true);
    ws.setLayoutLocked (true);
    refresh();
    const auto locked = ws.buildPresetAccordionState();
    check (! add->isVisible() && ! locked.utilityItems.empty() && ! locked.utilityItems.front().enabled,
           "Layout lock blocks Add both on canvas and in presets");
    ws.setLayoutLocked (false);

    // One free tile in the centre of the second row.
    constexpr int unit = ModuleWorkspace::getGridSize();
    const int w = (canvas.getWidth() - unit * 4) / 3 / unit * unit;
    const int h = (canvas.getHeight() - unit * 3) / 2 / unit * unit;
    auto cell = [=] (int x, int y) { return Rect (unit + x * (w + unit), unit + y * (h + unit), w, h); };
    auto meter = [&] (ModuleType type, Rect r)
    {
        auto* m = ws.addModuleByType (type);
        check (m != nullptr, "Canvas fixture meter");
        if (! m) return;
        if (auto* direct = dynamic_cast<GlDirectModuleBase*> (m)) direct->setGlHostAvailable (false);
        m->setSoftwarePaintTarget (true);
        m->setBounds (r);
    };
    meter (ModuleType::spectrum, cell (0, 0));
    meter (ModuleType::oscilloscope, cell (1, 0));
    meter (ModuleType::vuMeter, cell (2, 0));
    meter (ModuleType::waveform, cell (0, 1));
    meter (ModuleType::loudness, cell (2, 1));
    if (dumpDir.isDirectory()) feedSyntheticAudio (proc, &ws);
    refresh();
    check (add->isVisible() && cell (1, 1).contains (add->getBounds()) && add->hitTest (1, 1),
           "Add button fits the only free cell");
    shot ("canvas-gap.png");

    // Exercise JUCE's real custom item, popup callbacks and undo stack.
    ws.setAvailableModuleTypes ({ ModuleType::phase });
    ws.resetUndoHistory();
    auto menu = [] { return juce::Component::getCurrentlyModalComponent(); };
    auto pick = [&] (const char* screenshot = nullptr) -> Rect
    {
        auto locate = [] (auto& self, juce::Component& parent) -> juce::PopupMenu::CustomComponent*
        {
            for (auto* child : parent.getChildren())
            {
                if (auto* row = dynamic_cast<juce::PopupMenu::CustomComponent*> (child))
                    if (row->getItem() && row->getItem()->itemID == 1) return row;
                if (auto* row = self (self, *child)) return row;
            }
            return nullptr;
        };
        auto* row = menu() ? locate (locate, *menu()) : nullptr;
        check (row && row->isEnabled(), "Phase row enabled in native module menu");
        if (! row) return {};
        ws.setAddMenuHoverPreview (true, ModuleType::phase);
        const auto preview = ws.getAddPreviewBoundsForTest();
        check (! preview.isEmpty() && ! ws.canUndo(), "Hover shows placement without recording an edit");
        check (ws.getHoverPreviewImageForTest (ModuleType::phase).getBounds() == preview.withZeroOrigin(),
               "Preview draws the meter at final size without stretching its title");
        if (screenshot) shot (screenshot);
        row->triggerMenuItem();
        pumpPendingMessages (45);
        return preview;
    };
    const int bottom = canvas.getBottom() / unit * unit;
    const int left = cell (0, 1).getRight();
    const int top = cell (1, 0).getBottom();
    const Rect largestGap (left, top, cell (2, 1).getX() - left, bottom - top);
    const Rect phaseSize (320, 192);
    const auto addFromPresets = [&]
    {
        const auto state = ws.buildPresetAccordionState();
        check (! state.utilityItems.empty() && state.utilityItems.front().enabled, "Preset add is available");
        if (! state.utilityItems.empty()) ws.handlePresetAccordionAction (state.utilityItems.front().id);
        pumpPendingMessages (35);
    };
    const auto buttonCentre = add->getBounds().getCentre();
    add->onClick();
    check (menu() && menu()->getScreenBounds().expanded (unit * 2).contains (ws.localPointToGlobal (buttonCentre)),
           "Canvas Add keeps the popup by the button even when fitting the module");
    const auto buttonPreview = pick ("canvas-button-preview.png");
    check (buttonPreview == largestGap
           && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == buttonPreview && ! menu(),
           "Canvas Add preview and insertion fill the clicked gap up to all four edges");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 5, "Undo shortcut placement");
    check (ws.redo() && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == largestGap && ws.undo(),
           "Redo restores the fitted module without a second resize step");

    refresh();
    const auto buttonLocal = add->getLocalBounds().getCentre().toFloat();
    const auto buttonTime = juce::Time::getCurrentTime();
    static_cast<juce::Component*> (add)->mouseDown (juce::MouseEvent (
        juce::Desktop::getInstance().getMainMouseSource(), buttonLocal,
        juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier), 0.f, 0.f, 0.f, 0.f, 0.f,
        add, add, buttonTime, buttonLocal, buttonTime, 1, false));
    const auto onButton = pick();
    check (onButton.withZeroOrigin() == phaseSize && onButton.getCentre().getDistanceFrom (buttonCentre) <= unit
           && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == onButton && ! menu(),
           "Right-click on the Add button still places the default size at the pointer");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 5, "Undo context placement from Add button");

    const auto overMeter = juce::Point<int> (200, 160);
    if (auto* covered = ws.getModule (0); covered && covered->onRightClick)
        covered->onRightClick (*covered, overMeter - covered->getPosition());
    check (menu() && menu()->getScreenBounds().expanded (unit * 2).contains (ws.localPointToGlobal (overMeter)),
           "Context menu stays at the pointer on the existing meter even with a distant empty tile");
    const auto stacked = pick ("canvas-stacked-preview.png");
    check (stacked == phaseSize.withCentre (overMeter) && ! stacked.intersects (largestGap)
           && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == stacked && ! menu(),
           "Right-click over a meter stacks the preview at the click without moving to an empty tile");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 5 && ws.getModule (0)->getBounds() == cell (0, 0),
           "Undo reveals the untouched meter below");
    check (ws.redo() && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == stacked && ws.undo(),
           "Redo preserves the clicked position even with free space");

    const auto inGap = largestGap.getTopLeft().translated (16, 16);
    const auto now = juce::Time::getCurrentTime();
    ws.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), inGap.toFloat(),
        juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier), 0.f, 0.f, 0.f, 0.f, 0.f,
        &ws, &ws, now, inGap.toFloat(), now, 1, false));
    const auto atGap = pick();
    check (atGap == phaseSize.withCentre (inGap) && atGap.intersects (cell (0, 0))
           && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == atGap && ! menu(),
           "Right-click on empty canvas ignores the gap boundaries and can overlap neighbouring meters");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 5, "Undo direct placement from a gap");

    addFromPresets();
    const auto gapPreview = pick ("canvas-gap-preview.png");
    check (ws.getNumModules() == 6 && gapPreview == largestGap && gapPreview == buttonPreview
           && ws.getModule (5)->getBounds() == gapPreview && ws.canUndo() && ! menu(),
           "Presets and Canvas Add fill the same free rectangle exactly as previewed");
    if (dumpDir.isDirectory() && ws.getNumModules() == 6)
    {
        auto* added = ws.getModule (5);
        if (auto* direct = dynamic_cast<GlDirectModuleBase*> (added)) direct->setGlHostAvailable (false);
        added->setSoftwarePaintTarget (true);
        feedSyntheticAudio (proc, &ws);
        shot ("canvas-gap-filled.png");
    }
    check (ws.undo() && ws.getNumModules() == 5 && ! ws.canUndo(), "One undo removes only the new meter");
    if (ws.getNumModules() == 5)
        for (int i = 0; i < 5; ++i)
            check (ws.getModule (i)->getBounds() == cell (i == 4 ? 2 : i % 3, i / 3),
                   "Undo preserves every previous panel and its gutters");
    check (ws.redo() && ws.getNumModules() == 6 && ws.getModule (5)->getBounds() == gapPreview,
           "Redo restores the exact expanded bounds");

    ws.clearAllModules();
    ws.resetUndoHistory();
    refresh();
    add->onClick();
    const auto emptyPreview = pick ("canvas-empty-preview.png");
    check (ws.getNumModules() == 1 && emptyPreview == Rect (canvas.getWidth() / unit * unit, bottom)
           && ws.getModule (0)->getBounds() == emptyPreview && ! menu(),
           "First meter from Canvas Add fills the entire empty canvas with inward snapping");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 0, "One undo restores an empty desk");
    addFromPresets();
    const auto fullPreview = pick();
    check (ws.getNumModules() == 1 && fullPreview == emptyPreview
           && ws.getModule (0)->getBounds() == fullPreview && ! menu(),
           "Presets still expands the first meter using title double-click snapping");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 0, "Undo preset placement on an empty desk");

    ws.clearAllModules();
    meter (ModuleType::spectrum, canvas);
    ws.resetUndoHistory();
    refresh();
    const auto preset = ws.buildPresetAccordionState();
    check (! add->isVisible() && ! preset.utilityItems.empty() && preset.utilityItems.front().enabled
           && preset.utilityItems.front().label == y2k::tr ("Add Module"), "Full canvas keeps Presets > Add Module");
    if (! preset.utilityItems.empty())
    {
        ws.handlePresetAccordionAction (preset.utilityItems.front().id);
        pumpPendingMessages (35);
        const auto overlapPreview = pick();
        check (! menu() && ws.getNumModules() == 2 && ws.canUndo() && overlapPreview.withZeroOrigin() == phaseSize
               && ws.getModule (0)->getBounds() == canvas && ws.getModule (1)->getBounds() == overlapPreview,
               "Full canvas stacks the default-sized preview immediately with no second popup");
        check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 1 && ws.getModule (0)->getBounds() == canvas,
               "One undo removes the new meter and leaves the covered module untouched");
        check (ws.redo() && ws.getNumModules() == 2 && ws.getModule (1)->getBounds() == overlapPreview,
               "Redo restores the stacked meter at the preview coordinates");
    }
    // Where Toybox is absent, double-click uses the same fit logic. A smaller
    // clicked gap must win over a larger disconnected area on the right.
    ws.clearAllModules();
    ws.setToyDirector (nullptr);
    meter (ModuleType::spectrum, Rect (w, 0, 24 * unit, canvas.getHeight()));
    ws.resetUndoHistory();
    const auto spot = juce::Point<float> (w * .5f, h * .5f);
    const auto clickTime = juce::Time::getCurrentTime();
    ws.mouseDoubleClick (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), spot,
        juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 0.f, 0.f, 0.f, 0.f, 0.f,
        &ws, &ws, clickTime, spot, clickTime, 2, false));
    const auto clicked = pick();
    check (clicked == Rect (w, bottom) && ws.getNumModules() == 2
           && ws.getModule (1)->getBounds() == clicked && ! menu(),
           "Double-click fills the clicked gap instead of the largest gap elsewhere");
    check (ws.undo() && ! ws.canUndo() && ws.getNumModules() == 1, "Undo double-click placement");
    juce::PopupMenu::dismissAllActiveMenus();
    pumpPendingMessages (15);
}
#endif

void dumpP04FullWindowScreenshots (const juce::File& outDir)
{
    if (! outDir.isDirectory())
        return;

    using namespace y2k::onboarding;
    constexpr int kWinW = 1120;
    constexpr int kWinH = 680;

    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::setUiScale (1.0f);

    struct ScopedStandaloneWrapper
    {
        ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
        ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
    } wtGuard;
    juce::ignoreUnused (wtGuard);

    Y2KmeterAudioProcessor proc;
    feedSyntheticAudio (proc);

    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (ed == nullptr)
        return;

    // Clean 1120x680 defaultGrid workspace (7 crisp CPU-rendered meters, ZERO VirtuPet residue)
    ed->setBounds (0, 0, kWinW, kWinH);
    if (ed->getWorkspace() != nullptr && ed->getWorkspace()->onLayoutPresetChanged)
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
    ed->setBounds (0, 0, kWinW, kWinH);
    feedSyntheticAudio (proc);
    pumpPendingMessages (80);

    // Helper: composite centered 4-in-1 OnboardingChooserContent over live full-window editor
    auto captureWizardOverWindow = [&] (const char* langCode, const char* fileName)
    {
        y2k::i18n::setLanguage (langCode);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        ed->setBounds (0, 0, kWinW, kWinH);
        feedSyntheticAudio (proc);
        pumpPendingMessages (60);

        juce::Image frame = renderComponentSoftware (*ed, kWinW, kWinH);
        juce::Graphics g (frame);
        // Subtle modal scrim behind the floating top-level chooser window
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRect (0, 0, kWinW, kWinH);

        OnboardingChooserContent chooser (/*isSteamBuild=*/true, /*showAutostartOption=*/true);
        const auto req = chooser.computeRequiredSize();
        const int cw = juce::jmin (req.x, kWinW - 40);
        const int ch = juce::jmin (req.y, kWinH - 40);
        const int cx = (kWinW - cw) / 2;
        const int cy = (kWinH - ch) / 2;
        g.setOpacity (1.0f);
        PinkXP::drawHardShadow (g, { cx, cy, cw, ch }, 6);

        const auto chooserImg = renderComponentSoftware (chooser, cw, ch);
        g.setOpacity (1.0f);
        g.drawImageAt (chooserImg, cx, cy);
        savePngIfRequested (outDir, fileName, frame);
    };

    // 1) Onboarding 4-in-1 Wizard — Chinese (ZH)
    captureWizardOverWindow ("zh-CN", "01_p04_onboarding_wizard_zh.png");

    // 2) Onboarding 4-in-1 Wizard — English (EN)
    captureWizardOverWindow ("en", "02_p04_onboarding_wizard_en.png");

    // 4) Steam Veteran Review Banner — Chinese (ZH) floating above bottom toolbar (ZERO clipping, ZERO VirtuPet)
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        ed->setBounds (0, 0, kWinW, kWinH);
        ed->showSteamReviewBanner();
        ed->setBounds (0, 0, kWinW, kWinH);
        feedSyntheticAudio (proc);
        pumpPendingMessages (80);
        const auto img = renderComponentSoftware (*ed, kWinW, kWinH);
        savePngIfRequested (outDir, "04_p04_steam_review_banner_zh.png", img);
    }

    // 5) Steam Veteran Review Banner — English (EN) floating above bottom toolbar (ZERO clipping, ZERO VirtuPet)
    {
        y2k::i18n::setLanguage ("en");
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        ed->setBounds (0, 0, kWinW, kWinH);
        ed->showSteamReviewBanner();
        ed->setBounds (0, 0, kWinW, kWinH);
        feedSyntheticAudio (proc);
        pumpPendingMessages (80);
        const auto img = renderComponentSoftware (*ed, kWinW, kWinH);
        savePngIfRequested (outDir, "05_p04_steam_review_banner_en.png", img);
    }

    ed->hideSteamReviewBanner();
    ed.reset();

    // 3) Dedicated clean Pixel Pet Companion workspace after applying Scenario::pixelPet + adopting VirtuPet
    {
        Y2KmeterAudioProcessor petProc;
        feedSyntheticAudio (petProc);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> petEd (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (petProc.createEditor()));
        if (petEd != nullptr)
        {
            y2k::i18n::setLanguage ("zh-CN");
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            petEd->setBounds (0, 0, kWinW, kWinH);
            petEd->applyOnboardingScenarioAndStartGuide (Scenario::pixelPet);
            for (int i = 0; i < petEd->getNumChildComponents(); ++i)
            {
                if (auto* ov = dynamic_cast<OnboardingCoachOverlay*> (petEd->getChildComponent (i)))
                {
                    if (ov->onActionRequested)
                        ov->onActionRequested (ActionKind::adoptVirtuPet);
                    ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // 1 -> 2
                    ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // 2 -> complete
                    break;
                }
            }
            petEd->setBounds (0, 0, kWinW, kWinH);
            feedSyntheticAudio (petProc);
            pumpPendingMessages (80);
            const auto img = renderComponentSoftware (*petEd, kWinW, kWinH);
            savePngIfRequested (outDir, "03_p04_workspace_scene_applied.png", img);
            petEd.reset();
        }
    }

    y2k::i18n::setLanguage ("en");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

void testRefinementAccordionDawRecAndReviewPreview()
{
    using namespace y2k::onboarding;
    using namespace y2k::ui;

    // 1) PresetAccordionState strict single-expand invariant
    {
        PresetAccordionState st;
        st.utilityItems.push_back ({ 1001, "Quick Setup Wizard...", false, true });
        st.utilityItems.push_back ({ 1002, "OBS Capture Help...",   false, true });
        st.groups.push_back ({ "Everyday & Desktop", { { 1, "Default", false, true }, { 2, "Mini Bar", false, true } } });
        st.groups.push_back ({ "Mixing & Audio",     { { 3, "Mixing",  false, true }, { 4, "Mastering", false, true } } });
        st.groups.push_back ({ "9:16 Vertical",      { { 5, "9:16 Cyber", false, true } } });

        check (st.expandedGroupIndex == -1, "PresetAccordion starts with ALL groups collapsed");
        check (st.getOpenGroupCount() == 0, "PresetAccordion getOpenGroupCount == 0 initially");
        check ((int) st.buildVisibleRows().size() == 2 + 3, "Collapsed visible row count = utilities + group headers");

        st.toggleGroup (0);
        check (st.expandedGroupIndex == 0 && st.getOpenGroupCount() == 1, "Expanding group 0 opens only group 0");
        check ((int) st.buildVisibleRows().size() == 2 + 3 + 2, "Group 0 items visible");

        st.toggleGroup (2);
        check (st.expandedGroupIndex == 2 && st.getOpenGroupCount() == 1, "Expanding group 2 auto-collapses group 0");
        check ((int) st.buildVisibleRows().size() == 2 + 3 + 1, "Only group 2 items visible");

        st.toggleGroup (2);
        check (st.expandedGroupIndex == -1 && st.getOpenGroupCount() == 0, "Clicking open group collapses all");
    }

    // 2) [5] DAW Screen-Rec & [2] Pixel Pet zero-clipping regression (even from narrow 1200x280 bar)
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        Y2KmeterAudioProcessor proc;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);

        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr, "Created Standalone editor for DAW Screen-Rec clipping regression");
        if (ed != nullptr)
        {
            // Simulate starting from narrow 1200x280 OBS strip before applying [5] DAW Screen-Rec
            ed->setSize (1200, 280);
            ed->resized();
            ed->applyOnboardingScenarioAndStartGuide (Scenario::dawRecording);
            ed->resized();

            check (ed->getHeight() >= 560, "DAW Screen-Rec expands narrow 1200x280 editor to standard canvas height");
            if (auto* ws = ed->getWorkspace())
            {
                const auto canvas = ws->getCanvasArea();
                int visibleMods = 0;
                int clippedMods = 0;
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    if (auto* m = ws->getModule (i))
                    {
                        if (! m->isVisible()) continue;
                        ++visibleMods;
                        const auto mb = m->getBounds();
                        if (mb.getX() < canvas.getX() || mb.getY() < canvas.getY()
                            || mb.getRight() > canvas.getRight() || mb.getBottom() > canvas.getBottom())
                            ++clippedMods;
                    }
                }
                check (visibleMods == 5 && clippedMods == 0,
                       "DAW Screen-Rec fits all 5 modules 100% inside canvas with ZERO clipping");

                // Also verify PresetAccordionState built by ModuleWorkspace starts all-collapsed
                const auto accState = ws->buildPresetAccordionState();
                check (accState.expandedGroupIndex == -1 && accState.groups.size() >= 3
                       && accState.utilityItems.size() >= 2,
                       "ModuleWorkspace builds all-collapsed single-expand PresetAccordionState");
            }

            // 3) Steam Review Banner preview mode never invokes onSteamReviewBannerAction
            int persistedActionCalls = 0;
            ed->onSteamReviewBannerAction = [&] (bool) { ++persistedActionCalls; };
            ed->showSteamReviewBanner (true);
            check (ed->isSteamReviewBannerVisible() && ed->isSteamReviewBannerPreviewMode(),
                   "showSteamReviewBanner(true) displays banner in preview mode");
            ed->hideSteamReviewBanner();
            check (! ed->isSteamReviewBannerVisible() && ! ed->isSteamReviewBannerPreviewMode()
                   && persistedActionCalls == 0,
                   "Review banner preview never triggers onSteamReviewBannerAction or mutates settings");

            ed.reset();
        }
    }
}

int maxImageByteDiffExact (const juce::Image& a, const juce::Image& b)
{
    if (! a.isValid() || ! b.isValid()
        || a.getWidth() != b.getWidth()
        || a.getHeight() != b.getHeight()
        || a.getFormat() != b.getFormat())
    {
        return 999;
    }

    const juce::Image::BitmapData bdA (a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData bdB (b, juce::Image::BitmapData::readOnly);
    const size_t rowBytes = (size_t) a.getWidth() * (size_t) bdA.pixelStride;
    int maxDiff = 0;
    for (int y = 0; y < a.getHeight(); ++y)
    {
        const auto* pA = bdA.getLinePointer (y);
        const auto* pB = bdB.getLinePointer (y);
        for (size_t x = 0; x < rowBytes; ++x)
        {
            const int d = std::abs ((int) pA[x] - (int) pB[x]);
            if (d > maxDiff)
                maxDiff = d;
        }
    }
    return maxDiff;
}

void testSkinUiPerfAndCacheInvariants()
{
    using namespace y2k::onboarding;
    using namespace y2k::ui;

    const auto savedSkin        = PinkXP::getCurrentSkin();
    const int  savedPixVar      = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
    const int  savedChrVar      = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
    const auto savedTheme       = PinkXP::getCurrentThemeId();
    const auto savedBackdrop    = PinkXP::getBackdropMode();
    const float savedUiScale    = PinkXP::uiScale();
    const auto savedLang        = y2k::i18n::getCurrentLanguageCode();

    auto restoreAll = [&]()
    {
        PinkXP::setUiScale (savedUiScale);
        PinkXP::restoreSkin (savedSkin, savedPixVar, savedChrVar);
        PinkXP::applyBackdropMode (savedBackdrop);
        PinkXP::applyTheme (savedTheme);
        y2k::i18n::setLanguage (savedLang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    };

    // 1) LiquidGlass Panel cache invalidation (uiScale & ModuleType without resize) + multi-scale partial-clip parity
    {
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::glass);
        PinkXP::applyTheme (PinkXP::ThemeId::cyberLilac);

        const juce::Rectangle<int> bounds (0, 0, 420, 300);
        auto renderPanel = [&] (PinkXP::Liquid::Panel& panel,
                                float physScale,
                                ModuleType modType,
                                juce::Rectangle<int> clipLogical,
                                const juce::Image* seedBase = nullptr) -> juce::Image
        {
            const int pw = juce::roundToInt ((float) bounds.getWidth() * physScale);
            const int ph = juce::roundToInt ((float) bounds.getHeight() * physScale);
            juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType {});
            if (seedBase != nullptr)
            {
                juce::Graphics sg (img);
                sg.drawImageAt (*seedBase, 0, 0);
            }
            const auto title = PinkXP::Liquid::titleBounds (bounds);
            const auto plot  = PinkXP::Liquid::plotBounds (bounds);
            const int  bsz   = PinkXP::ui (18);
            const int  by    = title.getCentreY() - bsz / 2;
            PinkXP::Liquid::Button btnSet   { { title.getRight() - bsz * 3 - 10, by, bsz, bsz }, PinkXP::Liquid::Glyph::settings, false, false, false };
            PinkXP::Liquid::Button btnDock  { { title.getRight() - bsz * 2 - 7,  by, bsz, bsz }, PinkXP::Liquid::Glyph::popOut,   false, false, false };
            PinkXP::Liquid::Button btnClose { { title.getRight() - bsz - 4,      by, bsz, bsz }, PinkXP::Liquid::Glyph::close,    true,  false, false };

            juce::Graphics g (img);
            if (physScale != 1.0f)
                g.addTransform (juce::AffineTransform::scale (physScale));
            if (! clipLogical.isEmpty())
            {
                g.reduceClipRegion (clipLogical);
                if (seedBase != nullptr)
                {
                    juce::Graphics::ScopedSaveState clr (g);
                    const juce::Image::BitmapData srcBd (*seedBase, juce::Image::BitmapData::readOnly);
                    juce::Image::BitmapData dstBd (img, juce::Image::BitmapData::writeOnly);
                    const auto physClip = (clipLogical.toFloat() * physScale).getSmallestIntegerContainer()
                                              .getIntersection ({ 0, 0, pw, ph });
                    for (int py = physClip.getY(); py < physClip.getBottom(); ++py)
                    {
                        std::memset (dstBd.getLinePointer (py) + (size_t) physClip.getX() * 4u,
                                     0,
                                     (size_t) physClip.getWidth() * 4u);
                    }
                }
            }
            PinkXP::drawDesktop (g, bounds);
            panel.pointerX = 165;
            panel.draw (g, bounds, title, plot, { 24, 36 }, modType, "SPECTRUM",
                        btnSet, btnDock, btnClose, false, false);
            PinkXP::Liquid::drawSurface (g, plot.reduced (8).toFloat(), PinkXP::Liquid::Surface::panel,
                                         PinkXP::content, PinkXP::accent2, 8.0f);
            return img;
        };

        PinkXP::Liquid::Panel reusedPanel;
        for (float uiSc : { 1.0f, 1.25f, 1.0f })
        {
            PinkXP::setUiScale (uiSc);
            for (auto mt : { ModuleType::spectrum, ModuleType::spectrogram })
            {
                PinkXP::Liquid::Panel freshCold;
                const auto warmImg  = renderPanel (reusedPanel, 1.5f, mt, {});
                const auto freshImg = renderPanel (freshCold,   1.5f, mt, {});
                check (maxImageByteDiffExact (warmImg, freshImg) == 0,
                       "Liquid::Panel cache invalidates cleanly across uiScale & ModuleType without bounds resize");
            }
        }

        PinkXP::setUiScale (1.0f);
        for (float physScale : { 1.0f, 1.25f, 1.5f, 2.0f })
        {
            PinkXP::Liquid::Panel pFull, pClip;
            const auto fullImg = renderPanel (pFull, physScale, ModuleType::spectrum, {});
            (void) renderPanel (pClip, physScale, ModuleType::spectrum, {});
            for (const auto& subClip : { juce::Rectangle<int> (330, 0, 90, 36),
                                         juce::Rectangle<int> (110, 0, 110, 36),
                                         juce::Rectangle<int> (20, 120, 380, 170) })
            {
                const auto clipped = renderPanel (pClip, physScale, ModuleType::spectrum, subClip, &fullImg);
                const auto delta = maxImageByteDiffExact (fullImg, clipped);
                if (delta != 0)
                {
                    int n = 0;
                    juce::Rectangle<int> damage;
                    for (int y = 0; y < fullImg.getHeight(); ++y)
                        for (int x = 0; x < fullImg.getWidth(); ++x)
                            if (fullImg.getPixelAt (x, y) != clipped.getPixelAt (x, y))
                            {
                                damage = damage.getUnion ({x, y, 1, 1});
                                ++n;
                            }
                    std::printf ("Glass repaint scale %.2f clip %s: %d pixels at %s, max difference %d\n",
                                 physScale, subClip.toString().toRawUTF8(), n, damage.toString().toRawUTF8(), (int) delta);
                }
                check (delta == 0,
                       "LiquidGlass partial-clip render (actions / pointerX glint / tall surface) has 0 byte diff vs full render");
            }
        }
    }

    // 2) All finishes (AcidMetal / SignalChrome / PixelDesktop / Paper / drawRaised) partial-clip & desktop cache parity
    {
        PinkXP::setUiScale (1.0f);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        // Verify PinkXP Classic 98 (variant 0) <-> XP Luna (variant 1) desktop texture cache never returns stale variant pixels
        PinkXP::applyTheme (PinkXP::ThemeId::winXP);
        PinkXP::restoreSkin (PinkXP::SkinId::pinkXP, 0, 0);
        const auto texClassic = PinkXP::getSharedDesktopTexture (192, 144);
        PinkXP::applySkinVariant (PinkXP::SkinId::pinkXP, 1);
        const auto texLuna = PinkXP::getSharedDesktopTexture (192, 144);
        juce::Image expectedLuna (juce::Image::RGB, 192, 144, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (expectedLuna);
            PinkXP::drawDesktop (g, { 0, 0, 192, 144 });
        }
        check (maxImageByteDiffExact (texLuna, expectedLuna) == 0,
               "getSharedDesktopTexture invalidates cleanly across pinkXP Classic 98 <-> XP Luna variant switch");
        (void) texClassic;

        // Verify Paper White (SkinId::modern + ThemeId::paperGrey scanGrid 48x48) periodic tile memcpy matches full drawDesktop
        PinkXP::applySkin (PinkXP::SkinId::modern);
        PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
        PinkXP::invalidateDesktopTextureCache();
        const auto t0 = juce::Time::getHighResolutionTicks();
        const auto texPaper4k = PinkXP::getSharedDesktopTexture (3840, 2160);
        const double paper4kMs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1000.0;
        const auto texPaperSmall = PinkXP::getSharedDesktopTexture (260, 190);
        juce::Image expectedPaperSmall (juce::Image::RGB, 260, 190, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (expectedPaperSmall);
            PinkXP::drawDesktop (g, { 0, 0, 260, 190 });
        }
        check (texPaper4k.isValid() && maxImageByteDiffExact (texPaperSmall, expectedPaperSmall) == 0,
               "Paper White periodic tile memcpy desktop texture has 0 byte diff vs drawDesktop");
        std::printf ("  [PERF-SKIN] PaperWhite 4K (3840x2160) getSharedDesktopTexture cold bake: %.3f ms\n", paper4kMs);

        // Verify AcidMetal (with active phase=0.42f glint), PixelDesktop, Paper partial right-button clip parity
        const juce::Rectangle<int> pBounds (0, 0, 440, 240);
        for (int mode = 0; mode < 3; ++mode)
        {
            if (mode == 0) { PinkXP::restoreSkin (PinkXP::SkinId::chrome, 0, 0); PinkXP::applyTheme (PinkXP::ThemeId::starlight); }
            if (mode == 1) { PinkXP::restoreSkin (PinkXP::SkinId::pinkXP, 1, 0); PinkXP::applyTheme (PinkXP::ThemeId::bubblegum); }
            if (mode == 2) { PinkXP::applySkin (PinkXP::SkinId::modern);         PinkXP::applyTheme (PinkXP::ThemeId::paperGrey); }

            auto paintChrome = [&] (juce::Rectangle<int> subClip, const juce::Image* baseImg) -> juce::Image
            {
                juce::Image img (juce::Image::ARGB, pBounds.getWidth(), pBounds.getHeight(), true, juce::SoftwareImageType {});
                if (baseImg != nullptr)
                {
                    juce::Graphics sg (img);
                    sg.drawImageAt (*baseImg, 0, 0);
                }
                juce::Graphics g (img);
                if (! subClip.isEmpty())
                {
                    g.reduceClipRegion (subClip);
                    juce::Image::BitmapData dstBd (img, juce::Image::BitmapData::writeOnly);
                    for (int py = subClip.getY(); py < subClip.getBottom(); ++py)
                        std::memset (dstBd.getLinePointer (py) + (size_t) subClip.getX() * 4u, 0, (size_t) subClip.getWidth() * 4u);
                }
                const auto title = (mode == 0) ? PinkXP::Metal::titleBounds (pBounds)
                                               : juce::Rectangle<int> (2, 2, pBounds.getWidth() - 4, PinkXP::ui (22));
                const auto plot  = (mode == 0) ? PinkXP::Metal::plotBounds (pBounds)
                                               : pBounds.reduced (4).withTop (title.getBottom() + 2);
                const int bsz = PinkXP::ui (16);
                const int by  = title.getCentreY() - bsz / 2;
                PinkXP::Liquid::Button b1 { { title.getRight() - bsz * 3 - 8, by, bsz, bsz }, PinkXP::Liquid::Glyph::settings, false, false, false };
                PinkXP::Liquid::Button b2 { { title.getRight() - bsz * 2 - 5, by, bsz, bsz }, PinkXP::Liquid::Glyph::popOut,   false, false, false };
                PinkXP::Liquid::Button b3 { { title.getRight() - bsz - 2,     by, bsz, bsz }, PinkXP::Liquid::Glyph::close,    true,  false, false };
                if (mode == 0)
                    PinkXP::Metal::drawPanel (g, pBounds, title, plot, ModuleType::oscilloscope, "OSCILLOSCOPE", b1, b2, b3, false, 180.0f, 0.42f);
                else if (mode == 1)
                    PinkXP::Desktop::drawPanel (g, pBounds, title, plot, ModuleType::oscilloscope, "OSCILLOSCOPE", b1, b2, b3, false);
                else
                    PinkXP::Paper::drawPanel (g, pBounds, title, plot, ModuleType::oscilloscope, 1, "OSCILLOSCOPE", b1, b2, b3, false);
                return img;
            };

            const auto full = paintChrome ({}, nullptr);
            const auto clipRight = paintChrome ({ 370, 0, 70, 32 }, &full);
            check (maxImageByteDiffExact (full, clipRight) == 0,
                   "Panel header right-button partial clip has 0 byte diff vs full paint (AcidMetal/Desktop/Paper)");
        }

        // Verify SkinCraft CanvasFinishOverlayCache across Neon -> CRT -> Neon(theme change) -> CRT
        auto renderOverlay = [&] (bool uncached) -> juce::Image
        {
            juce::Image img (juce::Image::ARGB, 360, 220, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            g.fillAll (PinkXP::content);
            if (uncached) PinkXP::beginInteractiveWindowResize();
            PinkXP::Craft::drawCanvasFinishOverlay (g, { 0, 0, 360, 220 });
            if (uncached) PinkXP::endInteractiveWindowResize();
            return img;
        };
        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::cyberLilac);
        const auto neon1Cached   = renderOverlay (false);
        const auto neon1Uncached = renderOverlay (true);
        check (maxImageByteDiffExact (neon1Cached, neon1Uncached) == 0, "Neon finish overlay cached == uncached");

        PinkXP::applySkin (PinkXP::SkinId::crt);
        const auto crt1Cached   = renderOverlay (false);
        const auto crt1Uncached = renderOverlay (true);
        // full1x bakes two alpha passes (scanlines + radial vignette) into an 8-bit ARGB texture before compositing (<= 1 LSB rounding)
        check (maxImageByteDiffExact (crt1Cached, crt1Uncached) <= 1, "CRT finish overlay cached matches uncached within 8-bit premul 1 LSB");

        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::jungle);
        const auto neon2Cached   = renderOverlay (false);
        const auto neon2Uncached = renderOverlay (true);
        check (maxImageByteDiffExact (neon2Cached, neon2Uncached) == 0,
               "Neon finish overlay invalidates cleanly on theme switch without corrupting cache");

        PinkXP::applySkin (PinkXP::SkinId::crt);
        PinkXP::applyTheme (PinkXP::ThemeId::cyberLilac);
        const auto crt2Cached = renderOverlay (false);
        check (maxImageByteDiffExact (crt2Cached, crt1Cached) == 0,
               "CRT finish overlay survives Neon<->CRT switches with 0 byte diff");

        // Verify GreenScreen interior clip frame-skip across all 6 skins
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);
        const juce::Rectangle<int> gsBounds (0, 0, 320, 200);
        const juce::Rectangle<int> gsInterior = gsBounds.reduced (8, 24);
        for (auto sk : { PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
                         PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt })
        {
            PinkXP::applySkin (sk);
            juce::Image fullGs (juce::Image::ARGB, gsBounds.getWidth(), gsBounds.getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics g (fullGs);
                PinkXP::drawRaised (g, gsBounds, PinkXP::face);
            }
            juce::Image clipGs = fullGs.createCopy();
            {
                juce::Graphics g (clipGs);
                g.reduceClipRegion (gsInterior);
                PinkXP::drawRaised (g, gsBounds, PinkXP::face);
            }
            check (maxImageByteDiffExact (fullGs, clipGs) == 0,
                   "drawRaised interior-clip fast path has 0 byte diff across all 6 skins");
        }
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }

    // 3) PresetAccordionPopup computeIdealSize cache invariance & partial hover repaint parity
    {
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        y2k::i18n::setLanguage ("en");
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        PresetAccordionState st;
        st.utilityItems = {
            { 1001, "Quick Setup Wizard...", false, true, PresetAccordionIcon::quickWizard },
            { 1002, "OBS Capture Help...",   false, true, PresetAccordionIcon::obsGuide },
            { 1003, "Save Current Layout",   false, true, PresetAccordionIcon::saveLocal },
            { 1004, "Load Layout File...",   false, true, PresetAccordionIcon::loadLocal }
        };
        st.backdropGroupTitle = "Backdrop Mode";
        st.backdropItems = {
            { 2001, "Normal Opaque",       true,  true, PresetAccordionIcon::backdropNormal },
            { 2002, "Green Screen",        false, true, PresetAccordionIcon::backdropGreen },
            { 2003, "Transparent Overlay", false, true, PresetAccordionIcon::backdropTransparent }
        };
        for (int g = 0; g < 6; ++g)
        {
            PresetAccordionGroup grp;
            grp.title = "Category Group " + juce::String (g + 1);
            for (int it = 0; it < 8; ++it)
                grp.items.push_back ({ g * 100 + it + 1, "Studio Preset Layout #" + juce::String (it + 1), (g == 0 && it == 0), true });
            st.groups.push_back (std::move (grp));
        }

        PresetAccordionPopup popup (st, nullptr);
        const auto szCollapsedWarm = popup.computeIdealSize();
        PresetAccordionPopup freshCollapsed (st, nullptr);
        check (szCollapsedWarm == freshCollapsed.computeIdealSize(),
               "PresetAccordionPopup::computeIdealSize collapsed warm == cold");

        popup.toggleGroupAt (2);
        PresetAccordionState stExp = st;
        stExp.toggleGroup (2);
        PresetAccordionPopup freshExpanded (stExp, nullptr);
        check (popup.computeIdealSize() == freshExpanded.computeIdealSize(),
               "PresetAccordionPopup::computeIdealSize expanded group 2 warm == cold");

        popup.toggleBackdropSection();
        stExp.backdropExpanded = true;
        PresetAccordionPopup freshBdExp (stExp, nullptr);
        check (popup.computeIdealSize() == freshBdExp.computeIdealSize(),
               "PresetAccordionPopup::computeIdealSize backdrop-expanded warm == cold");

        // Direct getState() mutation + skin typeface switch invalidation test
        popup.getState().groups[0].title = "Extra Wide Custom Mastering Category Header Title";
        PresetAccordionPopup freshMutated (popup.getState(), nullptr);
        check (popup.computeIdealSize() == freshMutated.computeIdealSize(),
               "PresetAccordionPopup::computeIdealSize FNV-1a hash detects direct getState() mutation");

        PinkXP::applySkin (PinkXP::SkinId::crt); // VT323 typeface vs Silkscreen
        PresetAccordionPopup freshCrt (popup.getState(), nullptr);
        check (popup.computeIdealSize() == freshCrt.computeIdealSize(),
               "PresetAccordionPopup::computeIdealSize invalidates across skin typeface switch");
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);

        const auto t0 = juce::Time::getHighResolutionTicks();
        int sinkW = 0;
        for (int iter = 0; iter < 200; ++iter)
        {
            popup.getState().toggleGroup (iter % 6);
            sinkW += popup.computeIdealSize().x;
        }
        const double ideal200Ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1000.0;
        check (sinkW > 0, "PresetAccordionPopup::computeIdealSize benchmark sink valid");
        std::printf ("  [PERF-SKIN] PresetAccordionPopup::computeIdealSize 200x group-toggle total: %.3f ms (%.4f ms/call)\n",
                     ideal200Ms, ideal200Ms / 200.0);
    }

    // 4) OnboardingChooserContent (Steam OFF/ON), OnboardingCoachOverlay & drawTooltip cache parity + micro-benchmarks
    {
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);

        for (bool steamMode : { false, true })
        {
            OnboardingChooserContent chooser (true, steamMode);
            const auto req = chooser.computeRequiredSize();
            chooser.setBounds (0, 0, req.x, req.y);
            juce::Image fullChooser (juce::Image::ARGB, req.x, req.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (fullChooser);
                chooser.paint (g);
            }
            juce::Image clipChooser = fullChooser.createCopy();
            const juce::Rectangle<int> subCard (req.x / 3, 70, req.x / 3, 180);
            {
                juce::Graphics g (clipChooser);
                g.reduceClipRegion (subCard);
                chooser.paint (g);
            }
            check (maxImageByteDiffExact (fullChooser, clipChooser) == 0,
                   "OnboardingChooserContent partial card clip paint has 0 byte diff (Steam OFF & ON)");
        }

        OnboardingCoachOverlay coach;
        coach.setBounds (0, 0, 1280, 720);
        const auto desc = getStepDescriptor (Scenario::proAudio, 0, true);
        coach.showStep (desc, { 80, 90, 420, 280 });

        const auto t0 = juce::Time::getHighResolutionTicks();
        juce::Image coachImg (juce::Image::ARGB, 640, 360, true, juce::SoftwareImageType {});
        for (int iter = 0; iter < 200; ++iter)
        {
            juce::Graphics g (coachImg);
            coach.paint (g);
        }
        const double coach200Ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1000.0;
        std::printf ("  [PERF-SKIN] OnboardingCoachOverlay::paint 200x warm total: %.3f ms (%.4f ms/paint)\n",
                     coach200Ms, coach200Ms / 200.0);

        auto& lnf = getPinkXPLookAndFeel();
        const juce::String tipText = "Spectrum Analyzer\nReal-time 1/24-octave perceptual FFT analyzer with peak hold and harmonic cursor readout.";
        const auto tipBounds = lnf.getTooltipBounds (tipText, { 100, 100 }, { 0, 0, 1280, 720 });
        juce::Image tipLight (juce::Image::ARGB, tipBounds.getWidth(), tipBounds.getHeight(), true, juce::SoftwareImageType {});
        {
            juce::Graphics g (tipLight);
            lnf.drawTooltip (g, tipText, tipBounds.getWidth(), tipBounds.getHeight());
        }
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        juce::Image tipDark1 (juce::Image::ARGB, tipBounds.getWidth(), tipBounds.getHeight(), true, juce::SoftwareImageType {});
        {
            juce::Graphics g (tipDark1);
            lnf.drawTooltip (g, tipText, tipBounds.getWidth(), tipBounds.getHeight());
        }
        // Force cold tip cache by measuring a dummy string, then re-render dark tooltip and verify 0 byte diff
        (void) lnf.getTooltipBounds ("Dummy\nReset", { 0, 0 }, { 0, 0, 800, 600 });
        juce::Image tipDarkCold (juce::Image::ARGB, tipBounds.getWidth(), tipBounds.getHeight(), true, juce::SoftwareImageType {});
        {
            juce::Graphics g (tipDarkCold);
            lnf.drawTooltip (g, tipText, tipBounds.getWidth(), tipBounds.getHeight());
        }
        check (maxImageByteDiffExact (tipDark1, tipDarkCold) == 0 && maxImageByteDiffExact (tipLight, tipDark1) > 0,
               "drawTooltip cached TextLayout updates ink colour cleanly across light/dark theme switch with 0 byte diff");

        const auto tTip = juce::Time::getHighResolutionTicks();
        for (int iter = 0; iter < 500; ++iter)
        {
            juce::Graphics g (tipDark1);
            lnf.drawTooltip (g, tipText, tipBounds.getWidth(), tipBounds.getHeight());
        }
        const double tip500Ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - tTip) * 1000.0;
        std::printf ("  [PERF-SKIN] PinkXPLookAndFeel::drawTooltip 500x warm total: %.3f ms (%.4f ms/paint)\n",
                     tip500Ms, tip500Ms / 500.0);

        // Liquid::Panel cold strip bake + Liquid::drawSurface tall panel benchmark (@ 1.5x DPI)
        PinkXP::applySkin (PinkXP::SkinId::glass);
        PinkXP::applyTheme (PinkXP::ThemeId::cyberLilac);
        {
            juce::Image surfImg (juce::Image::ARGB, 960, 840, true, juce::SoftwareImageType {});
            const auto tCold = juce::Time::getHighResolutionTicks();
            for (int iter = 0; iter < 40; ++iter)
            {
                PinkXP::Liquid::Panel coldP;
                juce::Graphics g (surfImg);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                const juce::Rectangle<int> pb (0, 0, 640, 420);
                const auto tb = PinkXP::Liquid::titleBounds (pb);
                const auto pl = PinkXP::Liquid::plotBounds (pb);
                PinkXP::Liquid::Button btn { { 0, 0, 16, 16 }, PinkXP::Liquid::Glyph::close, false, false, false };
                coldP.draw (g, pb, tb, pl, { 0, 0 }, ModuleType::spectrum, "BENCH", btn, btn, btn, false, false);
            }
            const double cold40Ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - tCold) * 1000.0;
            std::printf ("  [PERF-SKIN] Liquid::Panel cold 640x420@1.5x strip bake 40x: %.3f ms (%.3f ms/panel)\n",
                         cold40Ms, cold40Ms / 40.0);

            const auto tSurf = juce::Time::getHighResolutionTicks();
            for (int iter = 0; iter < 100; ++iter)
            {
                juce::Graphics g (surfImg);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                PinkXP::Liquid::drawSurface (g, { 0.0f, 0.0f, 480.0f, 560.0f }, PinkXP::Liquid::Surface::panel,
                                             PinkXP::content, PinkXP::accent2, 8.0f);
            }
            const double surf100Ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - tSurf) * 1000.0;
            std::printf ("  [PERF-SKIN] Liquid::drawSurface tall 480x560@1.5x 100x: %.3f ms (%.3f ms/call)\n",
                         surf100Ms, surf100Ms / 100.0);
        }

        // 5) WelcomePanel idle 24Hz timer 0-repaint invariant + partial meter/tip clip parity
        {
            struct RepaintCounter final : public juce::CachedComponentImage
            {
                int invalidations = 0;
                void paint (juce::Graphics&) override {}
                bool invalidateAll() override { ++invalidations; return true; }
                bool invalidate (const juce::Rectangle<int>&) override { ++invalidations; return true; }
                void releaseResources() override {}
            };

            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
            Y2KmeterAudioProcessor proc;
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            if (ed != nullptr && ed->getWorkspace() != nullptr)
            {
                ed->setSize (1200, 720);
                ed->resized();
                pumpPendingMessages (60); // drain Editor/Workspace async audio-source init before opening WelcomePanel
                WelcomePanel wp (*ed->getWorkspace(), proc.getAnalyserHub(), true, WelcomePanel::Page::input, {});
                wp.setBounds (0, 0, 560, 420);
                wp.setVisible (true);
                wp.resized();

                // Initial full paint records lastPainted* state
                juce::Image wpFull (juce::Image::ARGB, 560, 420, true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (wpFull);
                    wp.paint (g);
                }

                // Partial clip over meter+tip region must match full paint with 0 byte diff
                juce::Image wpPartial = wpFull.createCopy();
                {
                    juce::Graphics g (wpPartial);
                    g.reduceClipRegion ({ 0, 120, 560, 160 });
                    wp.paint (g);
                }
                check (maxImageByteDiffExact (wpFull, wpPartial) == 0,
                       "WelcomePanel partial meter+tip clip paint has 0 byte diff vs full paint");

                auto* counter = new RepaintCounter();
                wp.setCachedComponentImage (counter);
                counter->invalidations = 0;
                pumpPendingMessages (260); // ~6 ticks at 24Hz while completely silent
                const int idleInvalidations = counter->invalidations;
                wp.setCachedComponentImage (nullptr);
                check (idleInvalidations == 0,
                       "WelcomePanel 24Hz timer triggers 0 repaints when silent and state unchanged");
                std::printf ("  [PERF-SKIN] WelcomePanel 260ms silent 24Hz timer repaints: %d (expected 0)\n",
                             idleInvalidations);
            }
            ed.reset();
        }
    }

    restoreAll();
}

void drawCheckerboardBackdrop (juce::Graphics& g, juce::Rectangle<int> area, int cell = 8)
{
    const juce::Colour lightCol (0xfff0f2f6);
    const juce::Colour darkCol  (0xffd2d8e2);
    for (int y = area.getY(); y < area.getBottom(); y += cell)
    {
        for (int x = area.getX(); x < area.getRight(); x += cell)
        {
            const bool alt = (((x - area.getX()) / cell + (y - area.getY()) / cell) & 1) != 0;
            g.setColour (alt ? darkCol : lightCol);
            g.fillRect (x, y,
                        juce::jmin (cell, area.getRight() - x),
                        juce::jmin (cell, area.getBottom() - y));
        }
    }
}

void renderVirtuPetShowcasePng (const juce::File& outFile)
{
    if (outFile == juce::File{})
        return;

    const auto savedSkin       = PinkXP::getCurrentSkin();
    const int  savedPixelVar   = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
    const int  savedMetalVar   = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
    const auto savedTheme      = PinkXP::getCurrentThemeId();
    const bool savedCustom     = PinkXP::isCustomThemeActive();
    const auto savedCustomSpec = PinkXP::getCurrentThemeSpec();
    const auto savedCustomName = PinkXP::getCustomThemeName();
    const auto savedBackdrop   = PinkXP::getBackdropMode();
    const auto savedLang       = y2k::i18n::getCurrentLanguageCode();

    struct ShowcaseSkin
    {
        PinkXP::SkinId skin;
        int            variant;
        const char*    label;
    };
    const ShowcaseSkin kSkins[] = {
        { PinkXP::SkinId::flipPhone,    0, "Flip Phone" },
        { PinkXP::SkinId::purikura,     0, "Purikura" },
        { PinkXP::SkinId::airPop,       0, "Air Pop" },
        { PinkXP::SkinId::glass,        0, "Liquid Glass" },
        { PinkXP::SkinId::blueberryMD,  0, "Blueberry MD" },
        { PinkXP::SkinId::pixelClassic, 0, "Pixel Classic" }
    };

    constexpr int kCols  = 6;
    constexpr int kColW  = 372;
    constexpr int kPad   = 10;
    constexpr int kHdrH  = 26;
    constexpr int kRow1H = 212; // 208x204 hover HUD + speech bubble
    constexpr int kRow2H = 136; // 128x128 compact wrapped hover HUD
    constexpr int kRow3H = 118; // VirtuPetConfirmOverlay
    constexpr int kRow4H = 258; // PetProfileWindow (356x250)
    const int totalW = kCols * kColW + (kCols + 1) * kPad;
    const int totalH = kPad + kHdrH + kPad + kRow1H + kPad + kRow2H + kPad + kRow3H + kPad + kRow4H + kPad;

    juce::Image canvas (juce::Image::ARGB, totalW, totalH, true, juce::SoftwareImageType {});
    juce::Graphics g (canvas);
    g.fillAll (juce::Colour (0xff1c1f28));

    y2k::i18n::setLanguage ("en");
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);

    for (int col = 0; col < kCols; ++col)
    {
        const auto& sk = kSkins[col];
        if (sk.skin == PinkXP::SkinId::pinkXP || sk.skin == PinkXP::SkinId::chrome)
            PinkXP::applySkinVariant (sk.skin, sk.variant);
        else
            PinkXP::applySkin (sk.skin);
        PinkXP::applyMatchingSkinPalette();
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        const int cx = kPad + col * (kColW + kPad);
        int cy = kPad;

        // Column header
        const juce::Rectangle<int> hdrRc (cx, cy, kColW, kHdrH);
        g.setColour (juce::Colour (0xff2b3040));
        g.fillRect (hdrRc);
        g.setColour (juce::Colours::white);
        g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
        g.drawText (sk.label, hdrRc, juce::Justification::centred, false);
        cy += kHdrH + kPad;

        // Row 1: Standard 208x204 hover HUD + speech bubble on checkerboard
        VirtuPetModule pet (true);
        pet.restorePersistentState ("Kuchipatchi", 82.0f, 94.0f);
        pet.setOfflineDeterministicClock (true);
        pet.setFloating (true);
        pet.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (5));
        {
            VirtuPetModule::DesktopStageCallbacks stageCbs;
            stageCbs.onMinimiseRequested = [] {};
            pet.setDesktopStageCallbacks (std::move (stageCbs));
        }

        {
            const juce::Rectangle<int> cellRc (cx, cy, kColW, kRow1H);
            drawCheckerboardBackdrop (g, cellRc, 8);
            pet.setDesktopScale (1);
            pet.setSize (208, 204);
            pet.setFocusVisual (true);
            pet.showSpeechBubbleForTest ("Y2K Beat! OK");
            const auto snap = renderComponentSoftware (pet, 208, 204);
            g.drawImageAt (snap, cellRc.getCentreX() - 104, cellRc.getCentreY() - 102);
            g.setColour (juce::Colour (0xff404658));
            g.drawRect (cellRc, 1);
            cy += kRow1H + kPad;
        }

        // Row 2: Compact 128x128 hover HUD (wrapped 2-button-row proof, clean without bubble)
        {
            const juce::Rectangle<int> cellRc (cx, cy, kColW, kRow2H);
            drawCheckerboardBackdrop (g, cellRc, 8);
            VirtuPetModule compactPet (true);
            compactPet.restorePersistentState ("Kuchipatchi", 82.0f, 94.0f);
            compactPet.setOfflineDeterministicClock (true);
            compactPet.setFloating (true);
            compactPet.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (5));
            VirtuPetModule::DesktopStageCallbacks compactCbs;
            compactCbs.onMinimiseRequested = [] {};
            compactPet.setDesktopStageCallbacks (std::move (compactCbs));
            compactPet.setDesktopScale (1);
            compactPet.setSize (128, 128);
            compactPet.setFocusVisual (true);
            const auto snap = renderComponentSoftware (compactPet, 128, 128);
            g.drawImageAt (snap, cellRc.getCentreX() - 64, cellRc.getCentreY() - 64);
            g.setColour (juce::Colour (0xff404658));
            g.drawRect (cellRc, 1);
            cy += kRow2H + kPad;
        }

        // Row 3: VirtuPetConfirmOverlay ("r u sure?" dialog) on checkerboard
        {
            const juce::Rectangle<int> cellRc (cx, cy, kColW, kRow3H);
            drawCheckerboardBackdrop (g, cellRc, 8);
            VirtuPetConfirmOverlay overlay ({ 0, 0, 208, 114 }, [] {}, [] {});
            const auto snap = renderComponentSoftware (overlay, overlay.getWidth(), overlay.getHeight());
            g.drawImageAt (snap, cellRc.getCentreX() - snap.getWidth() / 2, cellRc.getCentreY() - snap.getHeight() / 2);
            g.setColour (juce::Colour (0xff404658));
            g.drawRect (cellRc, 1);
            cy += kRow3H + kPad;
        }

        // Row 4: PetProfileWindow (356x250 top-level DocumentWindow) on checkerboard
        {
            const juce::Rectangle<int> cellRc (cx, cy, kColW, kRow4H);
            drawCheckerboardBackdrop (g, cellRc, 8);

            y2k::petdex::PetProfileSnapshot pSnap;
            pSnap.roleName              = "Kuchipatchi";
            pSnap.intimacyLevel         = 5;
            pSnap.tierTitle             = "Bestie";
            pSnap.intimacyPoints        = 60;
            pSnap.levelFloorPoints      = 50;
            pSnap.nextLevelPoints       = 80;
            pSnap.dailyPatEarned        = 2;
            pSnap.dailyPatCap           = 3;
            pSnap.dailyFeedEarned       = 3;
            pSnap.dailyFeedCap          = 4;
            pSnap.dailyCatchEarned      = 1;
            pSnap.dailyCatchCap         = 2;
            pSnap.companionSeconds      = 14400.0;
            pSnap.musicCompanionSeconds = 9000.0;
            pSnap.tastePersonaTitle     = "Bass Head";
            pSnap.favoriteSnackIndex    = 2;
            pSnap.favoriteSnackName     = "Berry Cake";
            pSnap.unlockedDexCount      = 7;
            pSnap.portrait              = VirtuPetModule::loadSpeciesPortraitForDex ("Kuchipatchi");

            y2k::petdex::PetProfileCallbacks pCbs;
            auto win = y2k::petdex::createPetProfileWindow (std::move (pSnap), std::move (pCbs), pet, { 80, 80, 200, 200 });
            if (win != nullptr)
            {
                const auto snap = renderComponentSoftware (*win, win->getWidth(), win->getHeight());
                g.drawImageAt (snap, cellRc.getCentreX() - snap.getWidth() / 2, cellRc.getCentreY() - snap.getHeight() / 2);
                win.reset();
            }
            g.setColour (juce::Colour (0xff404658));
            g.drawRect (cellRc, 1);
        }
    }

    outFile.getParentDirectory().createDirectory();
    juce::PNGImageFormat png;
    if (auto stream = outFile.createOutputStream())
    {
        stream->setPosition (0);
        stream->truncate();
        png.writeImageToStream (canvas, *stream);
        std::printf ("[VIRTUPET_RENDER] Wrote %s (%dx%d)\n",
                     outFile.getFullPathName().toRawUTF8(), totalW, totalH);
    }

    PinkXP::applyBackdropMode (savedBackdrop);
    PinkXP::restoreSkin (savedSkin, savedPixelVar, savedMetalVar);
    if (savedCustom)
        PinkXP::applyThemeFromSpec (savedCustomSpec, savedCustomName);
    else
        PinkXP::applyTheme (savedTheme);
    y2k::i18n::setLanguage (savedLang);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    pumpPendingMessages (10);
}

void testVirtuPetHoverMenuAndRoundedCorners (const juce::File& renderOutFile)
{
    const auto savedSkin       = PinkXP::getCurrentSkin();
    const int  savedPixelVar   = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
    const int  savedMetalVar   = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
    const auto savedTheme      = PinkXP::getCurrentThemeId();
    const bool savedCustom     = PinkXP::isCustomThemeActive();
    const auto savedCustomSpec = PinkXP::getCurrentThemeSpec();
    const auto savedCustomName = PinkXP::getCustomThemeName();
    const auto savedBackdrop   = PinkXP::getBackdropMode();
    const auto savedLang       = y2k::i18n::getCurrentLanguageCode();

    struct SkinCase
    {
        PinkXP::SkinId skin;
        int            variant;
        const char*    name;
    };
    const SkinCase kAll18Skins[] = {
        { PinkXP::SkinId::pixelClassic, 0, "Pixel Classic" },
        { PinkXP::SkinId::pinkXP,       0, "Classic Desktop" },
        { PinkXP::SkinId::pinkXP,       1, "Luna Desktop" },
        { PinkXP::SkinId::chrome,       0, "Mirror Silver" },
        { PinkXP::SkinId::chrome,       1, "Liquid Mercury" },
        { PinkXP::SkinId::modern,       0, "Modern Minimal" },
        { PinkXP::SkinId::glass,        0, "Liquid Glass" },
        { PinkXP::SkinId::neon,         0, "Neon Cyber" },
        { PinkXP::SkinId::crt,          0, "CRT Terminal" },
        { PinkXP::SkinId::blueberryMD,  0, "Blueberry MD" },
        { PinkXP::SkinId::midnightVCD,  0, "Midnight VCD" },
        { PinkXP::SkinId::dolphinDeck,  0, "Dolphin Deck" },
        { PinkXP::SkinId::purikura,     0, "Shibuya Purikura" },
        { PinkXP::SkinId::basementRave, 0, "B1 Rave" },
        { PinkXP::SkinId::flipPhone,    0, "Flip Phone" },
        { PinkXP::SkinId::airPop,       0, "Air Pop" },
        { PinkXP::SkinId::miniDV,       0, "Mini DV" },
        { PinkXP::SkinId::redline,      0, "Redline 02" }
    };
    check ((int) std::size (kAll18Skins) == (int) y2k::ui::skinMenu::browseOrder().size(),
           "VirtuPet test matrix covers all 18 visual themes");

    auto checkCornersTransparent = [] (const juce::Image& img,
                                       juce::Rectangle<int> rect,
                                       bool keyMode,
                                       const juce::String& label)
    {
        if (! y2k::petui::skinHasTransparentCorners (rect, keyMode))
            return;

        const bool allFour = y2k::petui::skinHasAllFourTransparentCorners (rect, keyMode);
        const int x0 = rect.getX();
        const int y0 = rect.getY();
        const int x1 = rect.getRight() - 1;
        const int y1 = rect.getBottom() - 1;
        const int aTL = img.getPixelAt (x0, y0).getAlpha();
        const int aTR = img.getPixelAt (x1, y0).getAlpha();
        const int aBL = img.getPixelAt (x0, y1).getAlpha();
        const int aBR = img.getPixelAt (x1, y1).getAlpha();
        const bool ok = allFour ? (aTL == 0 && aTR == 0 && aBL == 0 && aBR == 0)
                                : (aTL == 0 && aBR == 0);
        if (! ok)
        {
            const auto msg = label + " corners alpha TL=" + juce::String (aTL)
                           + " TR=" + juce::String (aTR)
                           + " BL=" + juce::String (aBL)
                           + " BR=" + juce::String (aBR);
            check (false, msg.toRawUTF8());
        }
        else
        {
            check (true, label.toRawUTF8());
        }
    };

    y2k::i18n::setLanguage ("en");
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);

    VirtuPetModule pet (true);
    pet.restorePersistentState ("Kuchipatchi", 84.0f, 92.0f);
    pet.setOfflineDeterministicClock (true);
    pet.setFloating (true);
    pet.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (5));
    VirtuPetModule::DesktopStageCallbacks stageCbs;
    stageCbs.onMinimiseRequested = [] {};
    pet.setDesktopStageCallbacks (std::move (stageCbs));

    const std::array<juce::Point<int>, 4> kTestSizes = {{
        { 208, 204 }, // standard 1x stage
        { 248, 272 }, // standard 3x stage
        { 144, 144 }, // compact square
        { 128, 128 }  // narrow minimum size (triggers 2-button-row wrap)
    }};

    for (auto backdrop : { PinkXP::BackdropMode::normal, PinkXP::BackdropMode::transparent })
    {
        PinkXP::applyBackdropMode (backdrop);
        const juce::String modeTag = (backdrop == PinkXP::BackdropMode::normal) ? "normal" : "transparent";

        for (const auto& sc : kAll18Skins)
        {
            if (sc.skin == PinkXP::SkinId::pinkXP || sc.skin == PinkXP::SkinId::chrome)
                PinkXP::applySkinVariant (sc.skin, sc.variant);
            else
                PinkXP::applySkin (sc.skin);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            const juce::String skinTag = juce::String (sc.name) + " [" + modeTag + "]";

            // 1) Issue 2: Hover menu buttons strictly inside rounded frame & safe inset at standard + compact sizes
            for (const auto& sz : kTestSizes)
            {
                pet.setSize (sz.x, sz.y);
                pet.setFocusVisual (true);

                const auto pillRc   = pet.getFloatingHudPillBoundsForTest();
                const auto safeRc   = pet.getHoverPillSafeInnerBoundsForTest();
                const auto feedRc   = pet.getFeedButtonBoundsForTest();
                const auto trickRc  = pet.getTrickButtonBoundsForTest();
                const auto scaleRc  = pet.getScaleButtonBoundsForTest();
                const auto minRc    = pet.getMinimiseButtonBoundsForTest();
                const auto menuRc   = pet.getMenuButtonBoundsForTest();
                const auto badgeRc  = pet.getIntimacyBadgeBoundsForTest();
                const bool wrapped  = pet.isHoverPillWrappedForTest();

                const auto ctx = skinTag + " (" + juce::String (sz.x) + "x" + juce::String (sz.y) + ")";
                check (! pillRc.isEmpty() && pet.getLocalBounds().contains (pillRc),
                       (ctx + ": hover pill inside module bounds").toRawUTF8());
                check (! safeRc.isEmpty() && pillRc.contains (safeRc),
                       (ctx + ": hover pill safe inner bounds inside pill").toRawUTF8());
                check (! feedRc.isEmpty() && ! scaleRc.isEmpty() && ! minRc.isEmpty() && ! menuRc.isEmpty() && ! badgeRc.isEmpty(),
                       (ctx + ": core hover buttons & intimacy badge non-empty").toRawUTF8());
                check (! trickRc.isEmpty(),
                       (ctx + ": Lv.5 trick button visible without disappearing").toRawUTF8());
                check (scaleRc.getRight() < minRc.getX() && minRc.getRight() < menuRc.getX(),
                       (ctx + ": utility buttons ordered left-to-right without overlap").toRawUTF8());

                const std::array<juce::Rectangle<int>, 6> controls = {{
                    feedRc, trickRc, scaleRc, minRc, menuRc, badgeRc
                }};

                bool allContained = true;
                bool noOverlap = true;
                for (size_t i = 0; i < controls.size(); ++i)
                {
                    if (controls[i].isEmpty())
                        continue;
                    if (! safeRc.contains (controls[i]) || ! pillRc.contains (controls[i]) || ! pet.getLocalBounds().contains (controls[i]))
                        allContained = false;
                    for (size_t j = i + 1; j < controls.size(); ++j)
                        if (! controls[j].isEmpty() && controls[i].intersects (controls[j]))
                            noOverlap = false;
                }
                check (allContained, (ctx + ": every hover control strictly inside rounded safe inset").toRawUTF8());
                check (noOverlap,    (ctx + ": zero overlap between hover controls").toRawUTF8());

                // Pixel-level proof: render bare hover pill card surface and assert ALL 4 corners of every control
                // lie strictly on solid painted interior pixels (ZERO corner protrusion outside rounded/beveled arc!)
                juce::Image cardImg (juce::Image::ARGB, pillRc.getWidth(), pillRc.getHeight(), true, juce::SoftwareImageType {});
                {
                    juce::Graphics cg (cardImg);
                    y2k::petui::drawCardSurface (cg, { 0, 0, pillRc.getWidth(), pillRc.getHeight() },
                                                 PinkXP::content.withAlpha (0.94f),
                                                 ! wrapped,
                                                 PinkXP::sel, PinkXP::accent2);
                }

                bool pixelInside = true;
                for (const auto& ctrl : controls)
                {
                    if (ctrl.isEmpty())
                        continue;
                    const auto rel = ctrl.translated (-pillRc.getX(), -pillRc.getY());
                    for (int cx : { rel.getX(), rel.getRight() - 1 })
                        for (int cy : { rel.getY(), rel.getBottom() - 1 })
                            if (cardImg.getPixelAt (cx, cy).getAlpha() < 200)
                                pixelInside = false;
                }
                check (pixelInside, (ctx + ": pixel-level proof all 4 corners of every hover button stay inside rounded bezel").toRawUTF8());

                // Verify outer corners of hover pill itself are 100% alpha == 0 on rounded/beveled skins
                checkCornersTransparent (cardImg, { 0, 0, pillRc.getWidth(), pillRc.getHeight() }, ! wrapped,
                                         ctx + ": hover pill outer corners transparent");
            }

            // 2) Issue 3a: Full rendered VirtuPet hover pill + speech bubble outer corners alpha == 0
            {
                pet.setSize (208, 204);
                pet.setFocusVisual (true);
                pet.showSpeechBubbleForTest ("Y2K Beat! OK");
                const auto pillRc   = pet.getFloatingHudPillBoundsForTest();
                const auto bubbleRc = pet.getSpeechBubbleBoundsForTest();
                const auto rendered = renderComponentSoftware (pet, 208, 204);

                check (! bubbleRc.isEmpty() && pet.getLocalBounds().contains (bubbleRc),
                       (skinTag + ": speech bubble inside module bounds").toRawUTF8());
                check (! bubbleRc.intersects (pillRc),
                       (skinTag + ": speech bubble clears hover menu").toRawUTF8());

                checkCornersTransparent (rendered, pillRc, ! pet.isHoverPillWrappedForTest(),
                                         skinTag + ": rendered hover pill outer corners alpha==0");
                checkCornersTransparent (rendered, bubbleRc, false,
                                         skinTag + ": rendered speech bubble outer corners alpha==0");
                check (rendered.getPixelAt (bubbleRc.getCentreX(), bubbleRc.getCentreY()).getAlpha() >= 220,
                       (skinTag + ": speech bubble interior opaque").toRawUTF8());

                // Also verify unfocused speech bubble (with pointer tail visible) has alpha==0 outside corners
                pet.setFocusVisual (false);
                pet.showSpeechBubbleForTest ("Tail Check OK");
                const auto tailBubbleRc = pet.getSpeechBubbleBoundsForTest();
                const auto tailRendered = renderComponentSoftware (pet, 208, 204);
                check (! tailBubbleRc.isEmpty() && pet.getLocalBounds().contains (tailBubbleRc),
                       (skinTag + ": unfocused speech bubble inside module bounds").toRawUTF8());
                checkCornersTransparent (tailRendered, tailBubbleRc, false,
                                         skinTag + ": unfocused speech bubble (with tail) outer corners alpha==0");
            }

            // 3) Issue 3b: VirtuPetConfirmOverlay outer corners alpha == 0 & non-opaque
            {
                VirtuPetConfirmOverlay overlay ({ 0, 0, 208, 204 }, [] {}, [] {});
                check (! overlay.isOpaque(), (skinTag + ": VirtuPetConfirmOverlay is non-opaque").toRawUTF8());
                const auto dlgRc = overlay.getDialogBoundsForTest();
                const auto img   = renderComponentSoftware (overlay, overlay.getWidth(), overlay.getHeight());
                checkCornersTransparent (img, dlgRc, false, skinTag + ": confirm dialog outer corners alpha==0");
                check (img.getPixelAt (dlgRc.getCentreX(), dlgRc.getCentreY()).getAlpha() >= 240,
                       (skinTag + ": confirm dialog interior opaque").toRawUTF8());
            }

            // 4) Issue 3c: Top-level PetProfileWindow & PixelDexWindow non-opaque & outer corners alpha == 0
            {
                y2k::petdex::PetProfileSnapshot pSnap;
                pSnap.roleName           = "Kuchipatchi";
                pSnap.intimacyLevel      = 5;
                pSnap.tierTitle          = "Bestie";
                pSnap.intimacyPoints     = 60;
                pSnap.levelFloorPoints   = 50;
                pSnap.nextLevelPoints    = 80;
                pSnap.favoriteSnackIndex = 2;
                pSnap.favoriteSnackName  = "Berry Cake";
                pSnap.unlockedDexCount   = 5;

                auto profileWin = y2k::petdex::createPetProfileWindow (std::move (pSnap), {}, pet, { 60, 60, 200, 200 });
                check (profileWin != nullptr && ! profileWin->isOpaque()
                       && profileWin->getContentComponent() != nullptr
                       && ! profileWin->getContentComponent()->isOpaque(),
                       (skinTag + ": PetProfileWindow & content non-opaque").toRawUTF8());
                if (profileWin != nullptr)
                {
                    const auto img = renderComponentSoftware (*profileWin, profileWin->getWidth(), profileWin->getHeight());
                    checkCornersTransparent (img, { 0, 0, img.getWidth(), img.getHeight() }, false,
                                             skinTag + ": PetProfileWindow outer corners alpha==0");
                    check (img.getPixelAt (img.getWidth() / 2, img.getHeight() / 2).getAlpha() >= 240,
                           (skinTag + ": PetProfileWindow interior opaque").toRawUTF8());
                    profileWin.reset();
                }

                // Test PixelDexWindow on the key rounded/beveled/classic skins
                const bool testDexHere = (sc.skin == PinkXP::SkinId::flipPhone
                                          || sc.skin == PinkXP::SkinId::purikura
                                          || sc.skin == PinkXP::SkinId::airPop
                                          || sc.skin == PinkXP::SkinId::glass
                                          || sc.skin == PinkXP::SkinId::dolphinDeck
                                          || sc.skin == PinkXP::SkinId::blueberryMD
                                          || sc.skin == PinkXP::SkinId::redline
                                          || sc.skin == PinkXP::SkinId::pixelClassic
                                          || (sc.skin == PinkXP::SkinId::pinkXP && sc.variant == 1));
                if (testDexHere)
                {
                    auto dexWin = y2k::petdex::createPixelDexWindow ("Kuchipatchi", {}, pet, { 60, 60, 200, 200 });
                    check (dexWin != nullptr && ! dexWin->isOpaque()
                           && dexWin->getContentComponent() != nullptr
                           && ! dexWin->getContentComponent()->isOpaque(),
                           (skinTag + ": PixelDexWindow & content non-opaque").toRawUTF8());
                    if (dexWin != nullptr)
                    {
                        const auto img = renderComponentSoftware (*dexWin, dexWin->getWidth(), dexWin->getHeight());
                        checkCornersTransparent (img, { 0, 0, img.getWidth(), img.getHeight() }, false,
                                                 skinTag + ": PixelDexWindow outer corners alpha==0");
                        check (img.getPixelAt (img.getWidth() / 2, img.getHeight() / 2).getAlpha() >= 240,
                               (skinTag + ": PixelDexWindow interior opaque").toRawUTF8());
                        dexWin.reset();
                    }
                }
            }
        }
    }

    PinkXP::applyBackdropMode (savedBackdrop);
    PinkXP::restoreSkin (savedSkin, savedPixelVar, savedMetalVar);
    if (savedCustom)
        PinkXP::applyThemeFromSpec (savedCustomSpec, savedCustomName);
    else
        PinkXP::applyTheme (savedTheme);
    y2k::i18n::setLanguage (savedLang);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    pumpPendingMessages (10);

    if (renderOutFile != juce::File{})
        renderVirtuPetShowcasePng (renderOutFile);
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File dumpDir;
    juce::File p04ShotDir;
    juce::File virtuPetRenderFile;
    bool virtuPetOnly = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg (argv[i]);
        if (arg == "--dump-png" && i + 1 < argc)
        {
            dumpDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[++i]);
            dumpDir.createDirectory();
        }
        else if (arg == "--dump-p04-screenshots" && i + 1 < argc)
        {
            p04ShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[++i]);
            p04ShotDir.createDirectory();
        }
        else if (arg == "--render-virtupet" && i + 1 < argc)
        {
            const juce::String rawPath (argv[++i]);
            virtuPetRenderFile = juce::File::isAbsolutePath (rawPath)
                                     ? juce::File (rawPath)
                                     : juce::File::getCurrentWorkingDirectory().getChildFile (rawPath);
        }
        else if (arg == "--virtupet-only")
        {
            virtuPetOnly = true;
        }
    }

    if (virtuPetOnly)
    {
        testVirtuPetHoverMenuAndRoundedCorners (virtuPetRenderFile);
        if (gFailures == 0)
        {
            std::printf ("VIRTUPET_UI_TEST_OK\n");
            return 0;
        }
        std::fprintf (stderr, "VIRTUPET_UI_TEST_FAILED (%d failure(s))\n", gFailures);
        return 1;
    }

   #if JUCE_WINDOWS
    if (argc > 1 && std::string (argv[1]) == "--canvas-only")
    {
        testCanvasWorkflow (dumpDir);
        if (gFailures == 0) std::printf ("CANVAS_WORKFLOW_OK\n");
        return gFailures == 0 ? 0 : 1;
    }
   #endif
    testMacCaptureAccess();
    testPetDesktopPixels (dumpDir);
    testVirtuPetHoverMenuAndRoundedCorners (virtuPetRenderFile);
    testWelcomeSignal();
    testStateMachineAndDescriptors();
    testBubblePlacementGeometry();
    testChooserAndOverlayInteractions (dumpDir);
    testProcessorAndEditorIntegration (dumpDir);
    testLaunchAgentUpdates();
    testAutostartAndSteamWorkshopChooser();
    testSteamReviewBannerLogicAndUi();
    testRefinementAccordionDawRecAndReviewPreview();
    testSkinUiPerfAndCacheInvariants();
   #if JUCE_WINDOWS
    testCanvasWorkflow (dumpDir);
   #endif
    if (p04ShotDir.isDirectory())
        dumpP04FullWindowScreenshots (p04ShotDir);

    if (gFailures == 0)
    {
        std::printf ("ONBOARDING_TEST_ALL_OK\n");
        return 0;
    }
    std::fprintf (stderr, "ONBOARDING_TEST_FAILED (%d failure(s))\n", gFailures);
    return 1;
}
