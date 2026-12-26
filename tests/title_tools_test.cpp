// Offscreen only. No desktop peer, real session, speaker or microphone needed.
#include <JuceHeader.h>
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/GlobalSettings.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/WindowTools.h"
#include "source/ui/modules/WinampModule.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace
{
    using Skin = PinkXP::SkinId;
    using Track = y2k::media::SystemMediaSnapshot;
    using Editor = Y2KmeterAudioProcessorEditor;
    using Processor = Y2KmeterAudioProcessor;
    using Area = juce::Rectangle<int>;
    auto& media() { return y2k::media::SystemMediaService::getInstance(); }
    int failures = 0;
    juce::File output;

    void check (bool passed, const juce::String& label)
    {
        if (! passed)
        {
            if (failures < 25) std::cerr << "[FAIL] " << label << '\n';
            ++failures;
        }
        else std::cout << "[PASS] " << label << '\n';
    }

    template <typename T>
    T* findControl (juce::Component& root, const juce::String& id = {})
    {
        for (auto* child : root.getChildren())
        {
            if (id.isEmpty() || child->getComponentID() == id)
                if (auto* result = dynamic_cast<T*> (child)) return result;
            if (auto* nested = findControl<T> (*child, id)) return nested;
        }
        return nullptr;
    }

    Track song()
    {
        Track test;
        test.active = test.playing = test.canControl = true;
        test.sourceAppId = "spotify.exe";
        test.sessionId = 91;
        test.title = juce::String::fromUTF8 ("凌晨三点的便利店");
        return test;
    }

    void saveImage (const juce::Image& frame, const juce::String& name)
    {
        juce::MemoryOutputStream bytes;
        check (juce::PNGImageFormat().writeImageToStream (frame, bytes)
               && output.getChildFile (name).replaceWithData (bytes.getData(), bytes.getDataSize()), name);
    }

    void save (juce::Component& view, const juce::String& name)
    {
        if (output == juce::File {}) return;
        juce::Image frame (juce::Image::ARGB, view.getWidth(), view.getHeight(), true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            view.paintEntireComponent (g, true);
        }
        saveImage (frame, name);
    }

    void selectStyle (Skin skin, int variant)
    {
        PinkXP::restoreSkin (skin, variant, variant);
        PinkXP::applyMatchingSkinPalette();
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    }

    bool inBounds (juce::Component& container, int right)
    {
        const auto available = container.getLocalBounds().withRight (right);
        std::vector<Area> occupied;
        for (auto* child : container.getChildren())
        {
            if (! child->isVisible()) continue;
            const auto bounds = child->getBounds();
            if (bounds.isEmpty() || ! available.contains (bounds)) return false;
            for (const auto& previous : occupied)
                if (bounds.intersects (previous)) return false;
            occupied.push_back (bounds);
        }
        return ! occupied.empty();
    }

    void checkTools()
    {
        ModuleWorkspace ws;
        WindowTools tools (ws);
        tools.transport.setListening (true);
        auto now = song();
        now.title += " / Midnight shift, extended instrumental version, alternative take";
        media().setMockSnapshotOverride (true, now);
        tools.transport.refresh ({});
        auto buttonPositions = [&tools]
        {
            std::vector<std::pair<juce::Component*, Area>> buttons;
            for (auto* child : tools.getChildren())
                if (child != &tools.transport && child->isVisible())
                    buttons.emplace_back (child, child->getBounds());
            return buttons;
        };
        int passes = 0, attempts = 0, stableLayouts = 0;
        for (int language = 0; language < y2k::i18n::getNumLanguages(); ++language)
        {
            const auto code = y2k::i18n::getLanguage (language).code;
            y2k::i18n::setLanguage (code);
            for (auto style : { Skin::pixelClassic, Skin::pinkXP, Skin::chrome, Skin::modern,
                                Skin::glass, Skin::neon, Skin::crt })
            {
                for (int variant = 0; variant < ((style == Skin::pinkXP || style == Skin::chrome) ? 2 : 1); ++variant)
                {
                    selectStyle (style, variant);
                    tools.transport.refresh ({});
                    for (const auto scale : { 1.0f, 0.8f })
                    {
                        PinkXP::setUiScale (scale);
                        for (int width : { 240, 360, 410, 760, 1136, 1600 })
                        {
                            for (int dock : { -1, 3 })
                            {
                                const bool tiny = width == 240;
                                const int right = width - PinkXP::ui (tiny || dock >= 0 ? 27 : 78);
                                tools.setSize (width, PinkXP::ui (tiny ? 26 : 30));
                                tools.arrange (PinkXP::ui (30), right, dock, tiny, false);
                                ++attempts;
                                auto& player = tools.transport;
                                if (player.isVisible() && player.getWidth() >= PinkXP::ui (32)
                                    && tools.brandArea().getRight() <= player.getX()
                                    && tools.afterSong() <= tools.toolsStart() && inBounds (tools, right)
                                    && tools.anchor (WindowTools::settings).isVisible()
                                    && player.hitTest (7, player.getHeight() / 2)
                                    && ! player.hitTest (player.getWidth() - 1, player.getHeight() / 2))
                                    ++passes;
                                else
                                    check (false, "layout " + code + " skin=" + juce::String ((int) style)
                                           + "/" + juce::String (variant) + " width=" + juce::String (width)
                                           + " scale=" + juce::String (scale) + " dock=" + juce::String (dock));
                                const auto withSong = buttonPositions();
                                media().setMockSnapshotOverride (true, {});
                                player.refresh ({});
                                tools.arrange (PinkXP::ui (30), right, dock, tiny, false);
                                if (! player.isVisible() && withSong == buttonPositions()
                                    && inBounds (tools, right) && tools.afterSong() <= tools.toolsStart())
                                    ++stableLayouts;
                                else
                                    check (false, "No track moved tools " + code + " skin=" + juce::String ((int) style)
                                           + "/" + juce::String (variant) + " width=" + juce::String (width)
                                           + " scale=" + juce::String (scale) + " dock=" + juce::String (dock));
                                media().setMockSnapshotOverride (true, now);
                                player.refresh ({});
                            }
                        }
                    }
                    PinkXP::setUiScale (1.0f);
                }
            }
        }
        check (attempts == 8 * 9 * 2 * 6 * 2 && attempts == passes,
               "Toolbar geometry, hit areas and settings access in " + juce::String (passes) + " layouts");
        check (attempts == stableLayouts, "Same right-side buttons and bounds without a track in "
               + juce::String (stableLayouts) + " layouts");

        const int right = 1050;
        tools.setSize (1136, 30);
        tools.arrange (30, right, -1, false, false);
        const int stable = tools.toolsStart();
        now.playing = false;
        media().setMockSnapshotOverride (true, now);
        tools.transport.refresh ({});
        tools.arrange (30, right, -1, false, false);
        check (tools.toolsStart() == stable && tools.transport.getTooltip().contains (now.title),
               "Pause holds source and full title without moving tools");
        media().setMockSnapshotOverride (true, {});
        tools.transport.refresh ({});
        tools.arrange (30, right, -1, false, false);
        check (! tools.transport.isVisible() && tools.toolsStart() == stable, "No media: controls stay put");
        tools.transport.setListening (false);
    }

    juce::Image renderTool (juce::Button& button, int state)
    {
        using B = juce::Button;
        button.setToggleState (state == 3, juce::dontSendNotification);
        button.setState (state == 1 ? B::buttonOver : state == 2 ? B::buttonDown : B::buttonNormal);
        juce::Image image (juce::Image::ARGB, button.getWidth(), button.getHeight(), true, juce::SoftwareImageType {});
        juce::Graphics g (image);
        button.paintEntireComponent (g, true);
        return image;
    }

    bool different (const juce::Image& a, const juce::Image& b)
    {
        const juce::Image::BitmapData left (a, juce::Image::BitmapData::readOnly);
        const juce::Image::BitmapData right (b, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < left.height; ++y)
            if (std::memcmp (left.getLinePointer (y), right.getLinePointer (y), left.width * left.pixelStride) != 0)
                return true;
        return false;
    }

    void checkToolFinishes()
    {
        using T = WindowTools;
        using Theme = PinkXP::ThemeId;
        y2k::i18n::setLanguage ("zh-CN");
        ModuleWorkspace ws;
        WindowTools tools (ws);
        juce::Image sheet (juce::Image::ARGB, 1088, 340, true, juce::SoftwareImageType {});
        juce::Graphics proof (sheet);
        proof.fillAll (juce::Colour (0xff19151d));
        int row = 0, checked = 0;
        for (auto style : { Skin::pixelClassic, Skin::pinkXP, Skin::chrome, Skin::modern,
                            Skin::glass, Skin::neon, Skin::crt })
        {
            const int variants = style == Skin::pinkXP || style == Skin::chrome ? 2 : 1;
            for (int variant = 0; variant < variants; ++variant, ++row)
            {
                selectStyle (style, variant);
                for (int palette = -1; palette <= (int) Theme::blackPink; ++palette)
                {
                    if (palette == (int) Theme::custom) continue;
                    if (palette >= 0) PinkXP::applyTheme ((Theme) palette);
                    const int y = row * 37 + 8;
                    auto sample = [&] (T::Action action, int& x)
                    {
                        auto* button = dynamic_cast<juce::Button*> (&tools.anchor (action));
                        if (button == nullptr || ! button->isVisible() || button->getLocalBounds().isEmpty())
                        {
                            check (false, "Missing title action " + juce::String ((int) action));
                            return;
                        }
                        const auto before = button->getBounds();
                        juce::Image frames[4];
                        bool distinct = true;
                        for (int state = 0; state < 4; ++state)
                        {
                            frames[state] = renderTool (*button, state);
                            for (int old = 0; old < state; ++old)
                                distinct = distinct && different (frames[old], frames[state]);
                        }
                        button->setToggleState (false, juce::dontSendNotification);
                        button->setState (juce::Button::buttonNormal);
                        if (! distinct || before != button->getBounds())
                            check (false, "Tool paint row=" + juce::String (row) + " palette=" + juce::String (palette)
                                   + " action=" + juce::String ((int) action));
                        else ++checked;
                        if (palette == -1)
                        {
                            proof.drawImageAt (frames[0], x, y);
                            x += before.getWidth();
                        }
                        // Compare the same four states with the same palette across finishes.
                        if (palette == (int) Theme::tangerinePop && action == T::appearance)
                            for (int i = 0; i < 4; ++i)
                                proof.drawImageAt (frames[i], 730 + i * 88, y);
                    };
                    tools.setSize (1600, 30);
                    tools.arrange (30, 1520, -1, false, false);
                    int x = 8;
                    for (auto action : { T::appearance, T::backdrop, T::stick, T::wallpaper, T::focus, T::settings })
                    {
                       #if ! JUCE_WINDOWS
                        if (action == T::stick || action == T::wallpaper) continue;
                       #endif
                        sample (action, x);
                    }
                    tools.setSize (410, 30);
                    tools.arrange (30, 332, -1, false, false);
                    x = 545;
                    sample (T::view, x);
                    sample (T::settings, x);
                    tools.setSize (240, 26);
                    tools.arrange (30, 213, -1, true, false);
                    x = 680;
                    sample (T::view, x);
                }
            }
        }
       #if JUCE_WINDOWS
        constexpr int keysPerFinish = 9;
       #else
        constexpr int keysPerFinish = 7;
       #endif
        check (row == 9 && checked == 9 * 13 * keysPerFinish,
               juce::String (checked) + " title buttons with four distinct states and stable bounds");
        if (output != juce::File {}) saveImage (sheet, "09-window-tool-states.png");
    }

    void checkSettings()
    {
        ModuleWorkspace ws;
        ws.setFpsLimit (120);
        ws.setMeasuredFps (119.7f);
        int applied = -1;
        ws.onFpsLimitChanged = [&] (int hz) { applied = hz; };
        ws.onOnboardingWizardClicked = [] {};
        ws.onOpenObsGuideClicked = [] {};
        y2k::i18n::setLanguage ("zh-CN");
        selectStyle (Skin::pixelClassic, 0);
        const juce::String version = juce::String ("v") + JucePlugin_VersionString;
        GlobalSettings panel (ws, false, version);
        auto* language = findControl<juce::ComboBox> (panel, "settings-language");
        auto* cap = findControl<juce::ComboBox> (panel, "settings-fps");
        auto* track = findControl<juce::Button> (panel, "settings-track");
        check (language && cap && track && findControl<juce::Button> (panel, "settings-obs")
               && findControl<juce::Button> (panel, "settings-wizard")
               && findControl<juce::Button> (panel, "settings-version"), "Standalone settings controls");
        if (! language || ! cap || ! track) return;
        check (language->getNumItems() == 8 && language->getY() < track->getY() && track->getY() < cap->getY(),
               "Language first, then visibility and frame rate");
        save (panel, "02-settings-zh.png");
        int languages = 0;
        for (int index = 0; index < language->getNumItems(); ++index)
        {
            language->setSelectedItemIndex (index, juce::sendNotificationSync);
            const auto& expected = y2k::i18n::getLanguage (index);
            if (y2k::i18n::getCurrentLanguageCode() == expected.code
                && language->getText() == expected.nativeName
                && inBounds (*language->getParentComponent(), language->getParentWidth()))
                ++languages;
            if (expected.isSource) save (panel, "02-settings-en.png");
        }
        check (languages == 8, "Native language labels and immediate switching in all eight locales");
        int correct = 0;
        for (int hz : { 30, 60, 120, 0 })
        {
            cap->setSelectedId (hz == 0 ? 1 : hz, juce::sendNotificationSync);
            if (applied == hz && ws.getFpsLimit() == hz) ++correct;
        }
        check (correct == 4 && ws.getMeasuredFpsDisplay().contains ("119.7"),
               "All four caps use the workspace callback and preserve measured FPS");
        bool visible = true;
        panel.onTrackVisibilityChanged = [&] (bool on) { visible = on; };
        track->setToggleState (false, juce::dontSendNotification);
        track->onClick();
        check (! visible && ! y2k::prefs::getBool ("showTitleTrack", true), "Title privacy is a local preference");
        GlobalSettings again (ws, false, version);
        auto* restored = findControl<juce::Button> (again, "settings-track");
        check (restored != nullptr && ! restored->getToggleState(), "Title privacy survives new settings instance");
        track->setToggleState (true, juce::dontSendNotification);
        track->onClick();
        y2k::i18n::setLanguage ("zh-CN");
        GlobalSettings plugin (ws, true, version);
        check (! findControl<juce::Button> (plugin, "settings-track")
               && ! findControl<juce::Button> (plugin, "settings-obs")
               && ! findControl<juce::Button> (plugin, "settings-wizard")
               && findControl<juce::ComboBox> (plugin, "settings-language")
               && findControl<juce::ComboBox> (plugin, "settings-fps"), "Plugin has no standalone-only settings");
        save (plugin, "02-settings-plugin.png");
    }

    void populateMeters (Editor& editor, Processor& processor, int width, int height)
    {
        auto& ws = *editor.getWorkspace();
        ws.clearAllModules();
        editor.setSize (width, height);
        editor.resized();
        auto content = ws.getCanvasArea().reduced (6);
        auto add = [&] (ModuleType type, Area bounds)
        {
            if (auto* module = ws.addModuleByType (type))
            {
                module->setSoftwarePaintTarget (true);
                if (auto* direct = dynamic_cast<GlDirectModuleBase*> (module))
                    direct->setGlHostAvailable (false);
                module->setBounds (bounds.reduced (3));
            }
        };
        if (width >= 760)
        {
            auto top = content.removeFromTop (content.getHeight() / 2);
            add (ModuleType::spectrum, top.removeFromLeft (top.getWidth() * 4 / 10));
            add (ModuleType::oscilloscope, top.removeFromLeft (top.getWidth() / 2));
            add (ModuleType::vuMeter, top);
            add (ModuleType::spectrogram, content.removeFromLeft (content.getWidth() * 4 / 10));
            add (ModuleType::phase, content.removeFromLeft (content.getWidth() / 2));
            add (ModuleType::waveform, content);
        }
        else if (width >= 360)
        {
            add (ModuleType::spectrum, content.removeFromTop (content.getHeight() / 3));
            add (ModuleType::oscilloscope, content.removeFromTop (content.getHeight() / 2));
            add (ModuleType::vuMeter, content);
        }
        else add (ModuleType::oscilloscope, content);

        processor.setAnalysisActive (true);
        auto& hub = processor.getAnalyserHub();
        hub.setExternalFrameClock (true);
        juce::AudioBuffer<float> signal (2, 512);
        juce::Random noise (16728);
        int frames = 0;
        // The dispatcher's normal fan-out skips components without a desktop
        // peer. Deliver its real analysis snapshots to these panels in memory.
        std::vector<AnalyserHub::FrameListener*> listeners;
        for (int i = 0; i < ws.getNumModules(); ++i)
            if (auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (ws.getModule (i)))
                listeners.push_back (listener);
        // In-memory calibration tones only. Do not create an AudioDeviceManager.
        for (int block = 0; block < (width > 760 ? 376 : 64); ++block)
        {
            for (int i = 0; i < 512; ++i)
            {
                const auto t = (double) (block * 512 + i) / 48000.0;
                const auto p = t * juce::MathConstants<double>::twoPi;
                const auto transient = std::exp (-14.0 * std::fmod (t + 0.15, 0.32));
                const double env = 0.55 + 0.26 * std::sin (1.35 * p) + 0.31 * transient;
                const double base = env * (0.42 * std::sin (137.0 * p) + 0.24 * std::sin (274.0 * p)
                                       + 0.075 * std::sin (1918.0 * p) + 0.1 * std::sin (73.0 * p));
                const double hiss = (0.025 + 0.09 * transient) * (noise.nextFloat() - 0.5);
                signal.setSample (0, i, (float) (base + hiss + 0.13 * std::sin ((600.0 + 250.0 * t) * p)));
                signal.setSample (1, i, (float) (0.88 * base - hiss + 0.17 * std::sin (475.0 * p)));
            }
            hub.pushStereo (signal.getReadPointer (0), signal.getReadPointer (1), 512, 2);
            if ((block & 1) == 0) continue;
            hub.dispatchFrameNow ((double) (block + 1) * 512.0 / 48000.0);
            if (const auto frame = hub.getLatestFrame())
            {
                for (auto* listener : listeners) listener->onFrame (*frame);
                if (frame->has (AnalyserHub::Kind::Oscilloscope)) ++frames;
            }
        }
        check (frames > 0 && ! listeners.empty() && hub.getLatestInputRmsDb() > -48.0f, "In-memory signal delivered");
    }

    void saveTitleBars (Editor& editor, WindowTools& tools)
    {
        if (output == juce::File {}) return;
        y2k::i18n::setLanguage ("zh-CN");
        const int w = editor.getWidth(), h = tools.getHeight(), gap = 8;
        juce::Image sheet (juce::Image::ARGB, w, 9 * h + 8 * gap, true, juce::SoftwareImageType {});
        int row = 0;
        {
            juce::Graphics g (sheet);
            g.fillAll (juce::Colour (0xff19151d));
            for (auto style : { Skin::pixelClassic, Skin::pinkXP, Skin::chrome, Skin::modern,
                                Skin::glass, Skin::neon, Skin::crt })
            {
                const int variants = style == Skin::pinkXP || style == Skin::chrome ? 2 : 1;
                for (int variant = 0; variant < variants; ++variant)
                {
                    selectStyle (style, variant);
                    tools.transport.refresh ({});
                    editor.resized();
                    check (tools.getBounds() == Area (0, 0, w, h) && tools.transport.isVisible()
                           && inBounds (tools, w), "Full title strip " + juce::String (row + 1));
                    // Clip the real editor, including its brand and native window
                    // actions painted outside the child WindowTools component.
                    juce::Graphics::ScopedSaveState saved (g);
                    g.setOrigin (0, row++ * (h + gap));
                    g.reduceClipRegion (0, 0, w, h);
                    editor.paintEntireComponent (g, true);
                }
            }
        }
        check (row == 9, "Nine complete title bars");
        saveImage (sheet, "08-title-bars.png");
    }

    void checkEditor (bool plugin)
    {
        media().setMockSnapshotOverride (true, song());
        y2k::i18n::setLanguage ("zh-CN");
        selectStyle (Skin::pixelClassic, 0);
        juce::AudioProcessor::setTypeOfNextNewPlugin (plugin ? juce::AudioProcessor::wrapperType_VST3
                                                              : juce::AudioProcessor::wrapperType_Standalone);
        auto processor = std::make_unique<Processor>();
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        processor->prepareToPlay (48000.0, 512);
        std::unique_ptr<Editor> editor (dynamic_cast<Editor*> (processor->createEditor()));
        if (! editor || ! editor->getWorkspace()) { check (false, "Editor missing"); return; }
        editor->setVisible (true);
        auto* tools = findControl<WindowTools> (*editor);
        if (plugin)
        {
            check (tools == nullptr && editor->getWorkspace()->onSettingsRequested != nullptr,
                   "Hosted editor: no transport or native title tools, settings reachable");
            populateMeters (*editor, *processor, 960, 640);
            save (*editor, "06-vst3.png");
        }
        else
        {
            if (! tools) { check (false, "Standalone editor missing WindowTools"); return; }
            auto capture = [&] (int width, int height, const char* filename)
            {
                populateMeters (*editor, *processor, width, height);
                // isShowing() intentionally needs a real peer in production. In
                // this renderer inject the same mock directly into the real strip.
                tools->transport.setListening (true);
                tools->transport.refresh ({});
                editor->resized();
                const bool compact = height < 260;
                check (tools->getHeight() == PinkXP::ui (compact ? 26 : 30)
                       && editor->getWorkspace()->getToolbarHeightPx() == PinkXP::ui (compact ? 28 : 34),
                       juce::String ("Compact chrome budget ") + filename);
                check (tools->isVisible() && tools->transport.isVisible() && tools->getWidth() == editor->getWidth()
                       && inBounds (*tools, tools->getWidth()) && tools->afterSong() <= tools->toolsStart(),
                       juce::String ("Real editor geometry ") + filename);
                save (*editor, filename);
            };
            capture (1136, 704, "01-main-zh.png");
            capture (410, 740, "03-narrow-zh.png");
            capture (360, 640, "04-compact-zh.png");
            capture (240, 120, "05-mini-zh.png");
            y2k::i18n::setLanguage ("en");
            selectStyle (Skin::chrome, 0);
            capture (1136, 704, "01-main-en.png");
            saveTitleBars (*editor, *tools);
        }
        check (! editor->isOnDesktop(), "No editor desktop peer");
        editor.reset();
        processor->releaseResources();
    }
}

int main (int argc, char** argv)
{
   #if JUCE_WINDOWS
    _putenv_s ("Y2KM_TEST_MODE", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
   #endif
    juce::ScopedJuceInitialiser_GUI init;
    for (int i = 1; i + 1 < argc; ++i)
        if (juce::String (argv[i]) == "--out")
        {
            output = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            if (output.createDirectory().failed()) return 2;
        }

    y2k::ui::ModuleStickyBackup::setEnabled (false);
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);
    media().setMockSnapshotOverride (true, {});
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    checkTools();
    checkToolFinishes();
    checkSettings();
    checkEditor (false);
    checkEditor (true);
    check (! media().isBackendRunning() && media().getActiveConsumerCount() == 0, "No live media backend or leaked consumers");
    media().setMockSnapshotOverride (false);
    std::cout << "TITLE_TOOLS_FAILURES=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
