// Offscreen only. No desktop peer, real session, speaker or microphone needed.
#include <JuceHeader.h>
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/GlobalSettings.h"
#include "settings_options_test.h"
#include "audio_popup_corners_test.h"
#include "source/ui/AppearancePanel.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/Millennium.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/WindowTools.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>

struct AppearancePanelTest
{
    static void begin (AppearancePanel& panel, juce::Component& button) { panel.beginSession (button); }
};

// Sample the actual controller without wall-clock sleeps, desktop peers,
// changes to OS accessibility settings or synthetic global pointer movement.
struct WindowToolsMotionTest
{
    using T = WindowTools;
    static void reset (T& t) { t.resetMotion(); }
    static void enter (T& t, T::Action a, double now, bool touch = false) { t.point (a, now, touch); }
    static void frame (T& t, double now, bool reduce = false) { t.advance (now, reduce); }
    static float value (T& t, T::Action a) { return t.amount[a]; }
    static void focus (T& t, T::Action a) { t.focusKey (a); }
    static T::Action next (T& t, T::Action a, int delta) { return t.adjacent (a, delta); }
    static void cold (T& t) { t.labels = {}; t.transport.caption_.reset(); }
    static void error (T& t) { t.transport.showError(); }
    static const void* snapshots (T& t) { return t.transport.previous_.data(); }
};

namespace
{
    using Motion = WindowToolsMotionTest;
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
        juce::Component host;
        WindowTools tools (ws);
        host.addAndMakeVisible (tools);
        host.setVisible (true);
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
        int passes = 0, attempts = 0, stableLayouts = 0, fixedTargets = 0;
        for (int language = 0; language < y2k::i18n::getNumLanguages(); ++language)
        {
            const auto code = y2k::i18n::getLanguage (language).code;
            y2k::i18n::setLanguage (code);
            for (const auto& family : PinkXP::getAllSkins())
            {
                const auto style = family.id;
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
                                host.setSize (width, 120);
                                tools.setSize (width, PinkXP::meterTitleHeight());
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
                                const auto songBounds = player.getBounds();
                                auto stableHit = [&]
                                {
                                    if (player.getBounds() != songBounds) return false;
                                    for (const auto& [button, box] : withSong)
                                        if (button->getBounds() != box || tools.getComponentAt (box.getCentre()) != button)
                                            return false;
                                    return true;
                                };
                                using T = WindowTools;
                                bool fixed = true;
                                const auto first = tools.anchor (T::view).isVisible() ? T::view : T::appearance;
                                auto key = first;
                                for (size_t i = 0; i < withSong.size(); ++i)
                                {
                                    auto* button = dynamic_cast<juce::Button*> (&tools.anchor (key));
                                    fixed = fixed && button && button->isVisible() && button->getTitle().isNotEmpty()
                                                && button->getTooltip().isEmpty() && (key == T::view || button->getWidth() == PinkXP::ui (38));
                                    Motion::enter (tools, key, 0.);
                                    Motion::frame (tools, 129.);
                                    fixed = fixed && Motion::value (tools, key) == 0.f && stableHit();
                                    Motion::frame (tools, 200.);
                                    fixed = fixed && Motion::value (tools, key) > 0.f && Motion::value (tools, key) < 1.f && stableHit();
                                    Motion::frame (tools, 330.);
                                    fixed = fixed && Motion::value (tools, key) == 1.f && stableHit();
                                    Motion::enter (tools, T::count, 330.);
                                    Motion::frame (tools, 419.);
                                    fixed = fixed && Motion::value (tools, key) == 1.f;
                                    Motion::frame (tools, 620.);
                                    fixed = fixed && Motion::value (tools, key) == 0.f && stableHit();
                                    Motion::focus (tools, key);
                                    const auto next = Motion::next (tools, key, 1);
                                    fixed = fixed && Motion::value (tools, key) == 1.f && Motion::next (tools, next, -1) == key
                                                && stableHit();
                                    for (auto* child : host.getChildren())
                                        if (child != &tools && child->isVisible())
                                            fixed = fixed && host.getLocalBounds().contains (child->getBounds())
                                                        && ! child->getBounds().intersects (songBounds);
                                    Motion::reset (tools);
                                    key = next;
                                }
                                if (fixed && key == first) ++fixedTargets;
                                else check (false, "Hover or focus " + code + " width=" + juce::String (width)
                                            + " skin=" + juce::String ((int) style) + " dock=" + juce::String (dock));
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
        check (attempts == 8 * 18 * 2 * 6 * 2 && attempts == passes,
               "Toolbar geometry, hit areas and settings access in " + juce::String (passes) + " layouts");
        check (attempts == stableLayouts, "Same right-side buttons and bounds without a track in "
               + juce::String (stableLayouts) + " layouts");
        check (attempts == fixedTargets, "Fixed button centres, adjacent focus and 130/90 ms dwell in "
               + juce::String (fixedTargets) + " layouts");

        const int right = 1050;
        tools.setSize (1136, 30);
        tools.arrange (30, right, -1, false, false);
        const int stable = tools.toolsStart();
        using T = WindowTools;
        Motion::enter (tools, T::appearance, 0.);
        Motion::enter (tools, T::backdrop, 89.);
        Motion::frame (tools, 218.);
        check (Motion::value (tools, T::appearance) == 0 && Motion::value (tools, T::backdrop) == 0,
               "Sweeping across a neighbour restarts the dwell");
        Motion::frame (tools, 219., true);
        check (Motion::value (tools, T::backdrop) == 1, "Reduced motion keeps dwell and skips movement");
        Motion::enter (tools, T::appearance, 400.);
        Motion::frame (tools, 600.);
        check (Motion::value (tools, T::backdrop) > 0 && Motion::value (tools, T::appearance) > 0,
               "Previous key retracts while new key reveals");
        Motion::enter (tools, T::appearance, 700., true);
        Motion::frame (tools, 1149.);
        const bool pendingTouch = Motion::value (tools, T::appearance) == 0.f;
        Motion::frame (tools, 1150.);
        check (pendingTouch && Motion::value (tools, T::appearance) == 1.f, "Long touch reveals name after 450 ms");
        Motion::reset (tools);
        int opens = 0;
        ws.onStyleStripRequested = [&] (ModuleWorkspace::StyleOrigin origin)
        {
            if (origin == ModuleWorkspace::StyleOrigin::title) ++opens;
        };
        auto& look = tools.anchor (T::appearance);
        for (const auto mods : { juce::ModifierKeys::leftButtonModifier, juce::ModifierKeys::rightButtonModifier })
        {
            const auto pos = look.getLocalBounds().getCentre().toFloat();
            const auto time = juce::Time::getCurrentTime();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), pos, mods,
                                      0.f, 0.f, 0.f, 0.f, 0.f, &look, &look, time, pos, time, 1, false);
            look.mouseDown (e);
            look.mouseUp (e);
        }
        check (opens == 2, "Both mouse buttons open the same appearance panel exactly once without waiting");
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

    void checkTitleMetricCache()
    {
        y2k::i18n::setLanguage ("zh-CN");
        selectStyle (Skin::glass, 0);
        ModuleWorkspace ws;
        WindowTools tools (ws);
        tools.setVisible (true);
        auto& bar = tools.transport;
        auto track = song();
        auto refresh = [&]
        {
            media().setMockSnapshotOverride (true, track);
            bar.refresh ({});
        };
        bar.setListening (true);
        refresh();
        const auto* a = Motion::snapshots (tools);
        refresh();
        const auto* b = Motion::snapshots (tools);
        refresh();
        check (a && b && a != b && a == Motion::snapshots (tools), "Media snapshots reuse two alternating buffers");

        auto compare = [&] (int w, int dock = -1)
        {
            tools.setSize (w, PinkXP::meterTitleHeight());
            auto draw = [&]
            {
                tools.arrange (PinkXP::ui (30), w - PinkXP::ui (78), dock, false, false);
                juce::Image image (juce::Image::ARGB, w, tools.getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics g (image);
                tools.paintEntireComponent (g, true);
                return image;
            };
            const auto warm = draw();
            const auto songArea = bar.getBounds();
            const auto label = tools.anchor (WindowTools::backdrop).getTitle();
            Motion::cold (tools);
            const auto cold = draw();
            return bar.isVisible() && songArea == bar.getBounds()
                && label == tools.anchor (WindowTools::backdrop).getTitle() && ! different (warm, cold);
        };
        check (compare (1136) && compare (410) && compare (410, 1) && compare (1136),
               "Cached title matches cold paint across resize, fold and dock");
        PinkXP::setUiScale (.8f);
        check (compare (1136), "Density change remeasures title");
        PinkXP::setUiScale (1.f);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        check (compare (1136), "Backdrop label updates without a skin change");
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        selectStyle (Skin::chrome, 1);
        check (compare (1136), "Style updates before the next media polling tick");
        auto custom = PinkXP::getCurrentThemeSpec();
        custom.hue = 155.f;
        PinkXP::applyThemeFromSpec (custom, "Test");
        check (compare (1136), "Custom palette keeps fresh text colours");
        selectStyle (Skin::glass, 0);
        track.canControl = false;
        refresh();
        check (compare (1136), "Restored style and read-only source match cold paint");
        y2k::i18n::setLanguage ("en");
        check (compare (1136), "Read-only caption changes language without waiting for new media");
        Motion::error (tools);
        check (compare (1136), "Player error replaces the song caption");
        track.canControl = true;
        track.sourceAppName = "Player";
        track.title += "  /  Midnight shift, extended instrumental version, alternative take";
        refresh();
        check (compare (1136), "New title and source clear the previous error");
        tools.setVisible (false);
        bar.setListening (false);
        tools.setVisible (true);
        bar.setListening (true);
        refresh();
        check (compare (1136), "Restoring the window resubscribes and repaints the player");

        juce::Image strip (juce::Image::ARGB, 350, 32, true, juce::SoftwareImageType {});
        auto bench = [&] (bool cold)
        {
            const auto start = juce::Time::getMillisecondCounterHiRes();
            for (int i = 0; i < 200; ++i)
            {
                if (cold) Motion::cold (tools);
                tools.arrange (30, 1050 + i % 32, -1, false, false);
                juce::Graphics g (strip);
                bar.paintButton (g, false, false);
            }
            return juce::Time::getMillisecondCounterHiRes() - start;
        };
        std::cout << "[PERF-TITLE] 200 layout+paint cold_ms=" << bench (true)
                  << " warm_ms=" << bench (false) << '\n';
        bar.setListening (false);
        media().setMockSnapshotOverride (true, {});
    }

    // Route the proof through the actual title, TextButton and popup painters.
    // A raw font specimen would miss a second font selection inside the L&F.
    void drawChineseControls (juce::Image& sheet, int row)
    {
        auto& look = getPinkXPLookAndFeel();
        juce::Graphics g (sheet);
        g.setOrigin (0, row * 40);
        g.setColour (PinkXP::face);
        g.fillRect (6, 3, sheet.getWidth() - 12, 34);
        PinkXP::drawPinkTitleBar (g, { 12, 9, 196, 22 },
                                  y2k::ui::skinMenu::currentName() + "   FFT " + y2k::tr ("Spectrum"));
        int x = 214;
        const auto drawButton = [&] (const char* key, int width)
        {
            juce::TextButton button (y2k::tr (key));
            button.setLookAndFeel (&look);
            button.setSize (width, 24);
            g.setOpacity (1.f);
            g.drawImageAt (renderTool (button, 0), x, 8);
            x += width + 6;
            button.setLookAndFeel (nullptr);
        };
        drawButton ("Source and gain", 112);
        drawButton ("Presets", 76);
        drawButton ("FFT", 56);
        g.setColour (PinkXP::readableInkOn (PinkXP::face));
        g.setFont (PinkXP::instrumentFont (17.f));
        g.drawFittedText ("-13.7 dB", x, 8, 88, 24, juce::Justification::centred, 1);
        x += 94;
        g.setOrigin (x, 6);
        const int width = sheet.getWidth() - x - 12;
        // Native menus own their entire paint clip and may call fillAll().
        // Match that clip here so one menu cannot erase the preceding samples.
        g.reduceClipRegion (0, 0, width, 28);
        look.drawPopupMenuBackground (g, width, 28);
        look.drawPopupMenuItem (g, { 2, 2, width - 4, 24 }, false, true, false, false, true,
                                "Add Module", {}, nullptr, nullptr);
    }

    void checkChineseFonts()
    {
        using Glyphs = PinkXP::SymbolGlyphs;
        const auto name = [] (const juce::Font& f) { return f.getTypefacePtr()->getName(); };
        const auto button = [] (const juce::String& t) { return Glyphs::buttonFont (t, 11.f, juce::Font::bold); };
        const auto title = [] (const juce::String& t) { return PinkXP::captionFont (t, 11.f); };
        const auto menu = [] (const juce::String& t)
        {
            return PinkXP::controlLabelFont (t, Glyphs::getFont (t, 12.f, juce::Font::bold));
        };
        const auto originalScale = PinkXP::uiScale();
        for (auto language : { "zh-CN", "zh-TW" })
        {
            y2k::i18n::setLanguage (language);
            selectStyle (Skin::pixelClassic, 0);
            const auto spectrum = y2k::tr ("Spectrum");
            const auto mixed = spectrum + " FFT";
            const auto presets = y2k::tr ("Presets");
            const auto add = y2k::tr ("Add Module");
            const auto pixel = name (PinkXP::getFont (11.f));
            check (spectrum != "Spectrum" && ! pixel.contains ("Noto"), "Chinese pixel baseline " + juce::String (language));
            const juce::String noto ("Noto Sans SC");
            struct Style { Skin skin; int variant; juce::String caption, control, latin; };
            const Style styles[] {
                { Skin::pixelClassic, 0, pixel, pixel, {} },
                { Skin::pinkXP, 0, pixel, pixel, "Silkscreen" },
                { Skin::pinkXP, 1, noto, pixel, "Barlow" },
                { Skin::modern, 0, noto, noto, "Inter" },
                { Skin::chrome, 0, "Y2KMeterCondensed", "Y2KMeterCondensed", "Audiowide" },
                { Skin::chrome, 1, "Y2KMeterCondensed", "Y2KMeterCondensed", "Audiowide" },
                { Skin::glass, 0, "Y2KMeterRound", "Y2KMeterRound", "Nunito" },
                { Skin::neon, 0, "Y2KMeterTech", "Y2KMeterTech", "Orbitron" },
                { Skin::crt, 0, pixel, pixel, "VT323" },
                { Skin::blueberryMD, 0, "Y2KMeterCondensed", "Y2KMeterCondensed", "Audiowide" },
                { Skin::midnightVCD, 0, pixel, pixel, "VT323" },
                { Skin::dolphinDeck, 0, "Y2KMeterTech", "Y2KMeterTech", "Orbitron" },
                { Skin::purikura, 0, "Y2KMeterRound", "Y2KMeterRound", "Y2KMeterRound" },
                { Skin::basementRave, 0, "Y2KMeterCondensed", "Y2KMeterCondensed", "Barlow" },
                { Skin::flipPhone, 0, pixel, pixel, "Silkscreen" },
                { Skin::airPop, 0, "Y2KMeterRound", "Y2KMeterRound", "Audiowide" },
                { Skin::miniDV, 0, "Y2KMeterCondensed", "Y2KMeterCondensed", "Inter" },
                { Skin::redline, 0, "Y2KMeterTech", "Y2KMeterTech", "Exo 2" }
            };
            juce::Image sheet;
            if (output != juce::File {})
                sheet = juce::Image (juce::Image::ARGB, 722, 560, true, juce::SoftwareImageType {});
            int row = 0;
            for (const auto& s : styles)
            {
                selectStyle (s.skin, s.variant);
                const auto label = juce::String (language) + " " + y2k::ui::skinMenu::currentName();
                bool ok = true;
                float lastTitle = 0, lastButton = 0;
                for (float scale : { .75f, 1.f, 1.3f })
                {
                    PinkXP::setUiScale (scale);
                    const auto cap = title (spectrum), key = button (presets), item = menu (add);
                    int w = 0, h = 0;
                    getPinkXPLookAndFeel().getIdealPopupMenuItemSize ("Add Module", false, 0, w, h);
                    ok &= name (cap).contains (s.caption) && name (title (mixed)) == name (cap)
                       && name (key).contains (s.control) && name (item) == name (key)
                       && name (button (mixed)) == name (key) && name (menu (mixed)) == name (key)
                       && cap.getHeight() >= lastTitle && key.getHeight() >= lastButton
                       && cap.getHeight() <= PinkXP::meterTitleHeight() + 1 && key.getHeight() <= PinkXP::ui (24)
                       && w >= Glyphs::getTextWidth (add, item) + 30 && h >= item.getHeight();
                    lastTitle = cap.getHeight();
                    lastButton = key.getHeight();
                    if (scale == 1.f && sheet.isValid() && (s.skin == Skin::chrome || s.skin == Skin::glass
                                                            || s.skin == Skin::neon || s.skin == Skin::crt
                                                            || PinkXP::isMillenniumSkin (s.skin)))
                        drawChineseControls (sheet, row++);
                }
                PinkXP::setUiScale (1.f);
                check (ok, label + " caption / button / menu at 75, 100, 130%: " + name (title (mixed))
                           + " / " + name (button (presets)) + " / " + name (menu (add)));
                if (s.latin.isNotEmpty() && ! PinkXP::isMillenniumSkin (s.skin))
                    check (name (title ("FFT")).contains (s.latin)
                           && ! name (button ("FFT")).startsWith ("Y2KMeter")
                           && ! name (menu ("FFT")).startsWith ("Y2KMeter"), label + " preserves Latin labels");
                if (PinkXP::isMillenniumSkin (s.skin))
                {
                    const auto meter = PinkXP::instrumentFont (13.f);
                    check (name (title ("FFT")).contains (s.latin) && name (button ("FFT")).contains (s.latin)
                           && name (menu ("BPM")).contains (s.latin)
                           && name (meter).contains (s.latin) && meter.getHeight() == 13.f,
                           label + " instrument labels, controls and fixed-height readings share the Latin face");
                    const auto before = name (title (mixed));
                    PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
                    check (name (title (mixed)) == before && name (PinkXP::instrumentFont (13.f)) == name (meter),
                           label + " manual palette keeps both typefaces");
                }
                if (s.control.startsWith ("Y2KMeter"))
                {
                    const auto localized = juce::String::fromUTF8 ("佈局與頻譜 / 尝试回溯");
                    check (name (button (localized)) == s.control && name (menu (localized)) == s.control,
                           label + " covers Chinese controls including traditional variants");
                    const auto myColorsBtn = y2k::tr (juce::String::fromUTF8 ("My Colors \xE2\x96\xB8"));
                    const auto advancedBtn = y2k::tr (juce::String::fromUTF8 ("Advanced \xE2\x96\xB8"));
                    check (name (button (myColorsBtn)) == s.control && name (button (advancedBtn)) == s.control,
                           label + " preserves display font on mixed-symbol My Colors & Advanced toggles");
                    const auto additions = juce::String::fromUTF8 ("涩澀豚蜂窝碳膜陶瓷滴岛島鏤镂牆");
                    check (name (title (additions)) == s.caption && name (menu (additions)) == s.control,
                           label + " keeps new speaker materials and theme names in the display subset");
                    const auto rare = mixed + juce::String::charToString (0x9f98);
                    check (name (title (rare)).contains (noto) && name (button (rare)).contains (noto)
                           && name (menu (rare)).contains (noto) && name (title (mixed)) == s.caption
                           && name (button (presets)) == s.control && name (menu (add)) == s.control,
                           label + " falls back for the entire custom name without poisoning the next label");
                }
            }
            if (sheet.isValid())
            {
                bool distinctRows = true;
                const auto first = sheet.getClippedImage ({ 12, 9, 196, 22 });
                for (int i = 1; i < row; ++i)
                    distinctRows &= different (first, sheet.getClippedImage ({ 12, i * 40 + 9, 196, 22 }));
                check (row == 14 && distinctRows, "Fourteen Chinese control samples retain their own title bars");
                saveImage (sheet, "40-chinese-controls-" + juce::String (language) + ".png");
            }
            // The selected body typeface stays the same across these three.
            // The cached button texture still needs to follow the display face.
            selectStyle (Skin::airPop, 0);
            PinkXP::restoreSkin (Skin::miniDV, 0, 0);
            check (! PinkXP::activeTypefaceStale() && name (button (presets)) == "Y2KMeterCondensed"
                   && name (title ("FFT")).contains ("Inter"),
                   "Mini DV replaces Air Pop display faces while keeping the Chinese body");
            PinkXP::restoreSkin (Skin::redline, 0, 0);
            check (name (button (presets)) == "Y2KMeterTech"
                   && name (PinkXP::instrumentFont (13.f)).contains ("Exo 2"),
                   "Redline replaces Mini DV instrument and Chinese faces in a live preview");
            selectStyle (Skin::glass, 0);
            const auto gen = PinkXP::getFontGeneration();
            PinkXP::restoreSkin (Skin::neon, 0, 0);
            check (PinkXP::getFontGeneration() != gen && name (button (presets)) == "Y2KMeterTech",
                   "Restyling without a language reload invalidates the text cache");
            PinkXP::restoreSkin (Skin::chrome, 0, 1);
            check (name (button (presets)) == "Y2KMeterCondensed", "Metal face follows live style switch");
            selectStyle (Skin::glass, 0);
            check (name (button (presets)) == "Y2KMeterRound" && name (title (spectrum)) == "Y2KMeterRound",
                   "Returning to glass after CRT reloads both Chinese faces");
        }
        PinkXP::setUiScale (originalScale);
        y2k::i18n::setLanguage ("zh-CN");
        selectStyle (Skin::pixelClassic, 0);
    }

    void checkToolFinishes()
    {
        using T = WindowTools;
        using Theme = PinkXP::ThemeId;
        y2k::i18n::setLanguage ("zh-CN");
        ModuleWorkspace ws;
        WindowTools tools (ws);
        juce::Image sheet (juce::Image::ARGB, 644, 18 * 37 + 8, true, juce::SoftwareImageType {});
        juce::Graphics proof (sheet);
        proof.fillAll (juce::Colour (0xff19151d));
        int row = 0, checked = 0;
        for (const auto& family : PinkXP::getAllSkins())
        {
            const auto style = family.id;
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
                                proof.drawImageAt (frames[i], 454 + i * 46, y);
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
                    x = 255;
                    sample (T::view, x);
                    sample (T::settings, x);
                    tools.setSize (240, 26);
                    tools.arrange (30, 213, -1, true, false);
                    x = 395;
                    sample (T::view, x);
                }
            }
        }
       #if JUCE_WINDOWS
        constexpr int keysPerFinish = 9;
       #else
        constexpr int keysPerFinish = 7;
       #endif
        check (row == 18 && checked == 18 * 13 * keysPerFinish,
               juce::String (checked) + " title buttons with four distinct states and stable bounds");
        if (output != juce::File {}) saveImage (sheet, "09-window-tool-states.png");
    }

    void checkMillenniumSymbols()
    {
        using namespace PinkXP::Millennium;
        constexpr int nGlyphs = int (Glyph::expand) + 1, nModules = int (ModuleType::stereoSpeakers);
        constexpr int keyCount = int (Glyph::view) + 1;
        juce::Image contact (juce::Image::RGB, juce::jmax (nGlyphs, nModules) * 26, 9 * 58, true, juce::SoftwareImageType {});
        juce::Graphics proof (contact);
        int row = 0;
        for (int size : { 12, 16, 21 })
        {
            for (auto background : { juce::Colours::white, juce::Colours::black })
            {
                const auto ink = background.contrasting();
                std::vector<juce::Image> seen[keyCount + nModules];
                row = 0;
                for (const auto& skin : PinkXP::getAllSkins())
                {
                    if (! PinkXP::isMillenniumSkin (skin.id)) continue;
                    PinkXP::restoreSkin (skin.id, 0, 0);
                    PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
                    const bool capture = size == 21 && background == juce::Colours::white;
                    if (capture)
                    {
                        proof.setColour (background);
                        proof.fillRect (0, row*58, contact.getWidth(), 54);
                    }
                    bool inside = true, unique = true;
                    for (int group : { 0, 1 })
                    {
                        std::vector<juce::Image> siblings;
                        for (int i = 0; i < (group ? nModules : nGlyphs); ++i)
                        {
                            juce::Image tile (juce::Image::RGB, 26, 26, true, juce::SoftwareImageType {});
                            const auto bounds = tile.getBounds().withSizeKeepingCentre (size, size);
                            {
                                juce::Graphics g (tile);
                                g.fillAll (background);
                                if (group) drawModuleMark (g, bounds, ModuleType (i+1), ink, background);
                                else drawGlyph (g, bounds, Glyph (i), ink, ink, 2);
                            }
                            int painted = 0;
                            for (int y = 0; y < 26; ++y)
                                for (int x = 0; x < 26; ++x)
                                    if (tile.getPixelAt (x,y) != background)
                                    {
                                        ++painted;
                                        inside = inside && bounds.contains (x,y);
                                    }
                            inside = inside && painted > 4;
                            if (capture) proof.drawImageAt (tile, i*26, row*58+group*27);
                            if (!group && i >= keyCount) continue;
                            auto& earlier = seen[group ? keyCount+i : i];
                            for (const auto& prev : earlier) unique = unique && different (prev, tile);
                            for (const auto& prev : siblings) unique = unique && different (prev, tile);
                            siblings.push_back (tile);
                            earlier.push_back (tile);
                        }
                    }
                    const auto context = " skin " + juce::String ((int) skin.id) + " size " + juce::String (size)
                                       + " paper " + background.toDisplayString (false);
                    check (inside, "Every symbol paints within its allotted area" + context);
                    check (unique, "Action and module symbols remain distinct on identical paper" + context);
                    ++row;
                }
                check (row == 9, "Nine symbol sets");
            }
        }
        if (output != juce::File {}) saveImage (contact, "41-action-and-module-symbols.png");
        selectStyle (Skin::pixelClassic, 0);
    }

    void checkMillenniumMaterials()
    {
        // Same paper, no captions, theme glyphs, patterns or audio. Compare
        // luminance so changing a default hue alone cannot satisfy this test.
        using namespace PinkXP;
        std::vector<juce::Image> surfaces;
        for (const auto& family : getAllSkins())
        {
            if (! isMillenniumSkin (family.id)) continue;
            selectStyle (family.id, 0);
            applyTheme (ThemeId::paperGrey);
            const auto name = juce::String ((int) family.id);
            juce::Image sample (juce::Image::RGB, 210, 78, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (sample);
                g.fillAll (face);
                Millennium::drawFrame (g, sample.getBounds(), face, Millennium::Relief::raised);
                Millennium::drawKey (g, { 10, 10, 88, 24 }, btnFace, Millennium::Relief::raised);
                Millennium::drawKey (g, { 108, 10, 92, 24 }, btnFace, Millennium::Relief::pressed);
                Millennium::drawBand (g, { 8, 43, 194, 22 }, false, 30);
            }
            for (const auto& other : surfaces)
            {
                int changed = 0;
                for (int y = 0; y < sample.getHeight(); ++y)
                    for (int x = 0; x < sample.getWidth(); ++x)
                        changed += std::abs (sample.getPixelAt (x, y).getPerceivedBrightness()
                                            - other.getPixelAt (x, y).getPerceivedBrightness()) > .12f;
                check (changed > 400, "Distinct material on paper grey " + name
                                      + ", different pixels=" + juce::String (changed));
            }
            surfaces.push_back (sample);
            juce::Image menu (juce::Image::ARGB, 108, 44, true, juce::SoftwareImageType {});
            {
                juce::Graphics mg (menu);
                getPinkXPLookAndFeel().drawPopupMenuBackground (mg, 108, 44);
            }
            bool solid = true;
            for (int y : { 0, 43 })
                for (int x : { 0, 107 })
                    solid &= menu.getPixelAt (x, y).isOpaque();
            check (solid, "Two-row menu has a complete backing " + name);
        }
        check (surfaces.size() == 9, "Every millennium material compared");
        selectStyle (Skin::pixelClassic, 0);
    }

    void checkPopupTitles()
    {
        using namespace PinkXP;
        const auto originalScale = uiScale();
        y2k::i18n::setLanguage ("zh-CN");
        juce::Image sheet (juce::Image::ARGB, 704, 18 * 34, true, juce::SoftwareImageType {});
        juce::Graphics proof (sheet);
        proof.fillAll (juce::Colour (0xff34323a));
        for (const auto scale : { .75f, 1.f, 1.3f })
        {
            setUiScale (scale);
            ModuleWorkspace ws;
            ws.setLookAndFeel (&getPinkXPLookAndFeel());
            ws.setSize (1136, 680);
            ws.setAudioSourceUiVisible (true);
            ws.setAudioSourceItems ({}, {});
            auto* trigger = findControl<juce::Button> (ws, "source-gain");
            if (trigger) trigger->onClick();
            auto* audio = ws.findChildWithID ("source-gain-panel");
            GlobalSettings settings (ws, false, JucePlugin_VersionString);
            AppearancePanel appearance (ws);
            auto* a = findControl<TitleBarCloseButton> (ws, "source-gain-close");
            auto* b = findControl<TitleBarCloseButton> (settings, "settings-close");
            auto* c = findControl<TitleBarCloseButton> (appearance, "appearance-close");
            const auto suffix = " at " + juce::String (juce::roundToInt (scale * 100)) + "%";
            check (audio && a && b && c, "Tool panels use skinned title close buttons" + suffix);
            if (! audio || ! a || ! b || ! c) continue;
            const auto expected = computeTitleBarCloseButtonBounds (
                audio->getLocalBounds().reduced (2).withHeight (meterTitleHeight()), 18, 6);
            auto* slider = audio->findChildWithID ("meter-gain");
            check (a->getBounds() == expected && a->getWantsKeyboardFocus()
                   && slider && slider->getBottom() + ui (50) < audio->getHeight(),
                   "Compact header and room for gain while sources are loading" + suffix);
            juce::Array<ModuleWorkspace::AudioSourceItem> devices;
            devices.add ({ "Output", "loopback:default", true });
            devices.add ({ "Microphone", "input:default", false });
            devices.add ({ "Player", "app:player", true, { "App Audio Capture" } });
            devices.add ({ "Permissions", "mac:settings", false });
            devices.add ({ "Retry", "mac:retry", false });
            ws.setAudioSourceItems (devices, "loopback:default");
            check (inBounds (*audio, audio->getWidth()) && slider && slider->getBottom() + ui (50) < audio->getHeight(),
                   "Device refresh and permission rows preserve the gain controls" + suffix);
            int row = 0;
            bool matched = true;
            for (const auto& family : getAllSkins())
            {
                const int variants = family.id == Skin::pinkXP || family.id == Skin::chrome ? 2 : 1;
                for (int variant = 0; variant < variants; ++variant, ++row)
                {
                    selectStyle (family.id, variant);
                    if (hasTrioDisplayRim (family.id))
                    {
                        const auto normal = renderTool (*a, 0);
                        const auto hover = renderTool (*a, 1);
                        check (different (normal, hover) && different (hover, renderTool (*a, 2)),
                               "Close key distinguishes rest, hover and press " + juce::String (family.displayName) + suffix);
                    }
                    for (int state : { 0, 1, 2 })
                    {
                        const auto ref = renderTool (*a, state);
                        for (auto* btn : { b, c })
                            matched &= btn->getBounds().withZeroOrigin() == expected.withZeroOrigin()
                                && btn->getY() + 2 == expected.getY() && ! different (ref, renderTool (*btn, state));
                    }
                    for (auto* btn : { a, b, c }) btn->setState (juce::Button::buttonNormal);
                    if (scale == 1.f && output != juce::File {})
                    {
                        for (int column : { 0, 1 })
                        {
                            if (column) applyTheme (ThemeId::blackPink);
                            const auto top = audio->createComponentSnapshot (audio->getLocalBounds().withHeight (28));
                            proof.drawImageAt (top, 4 + column * 352, 3 + row * 34);
                        }
                    }
                }
            }
            check (matched && row == 18, "Eighteen finishes share close geometry, normal, hover and press pixels" + suffix);
            a->onClick();
            check (! ws.isGainPopupVisible(), "Title close button dismisses audio" + suffix);
            ws.setLookAndFeel (nullptr);
        }
        if (output != juce::File {}) saveImage (sheet, "36-audio-titles.png");
        setUiScale (originalScale);
        selectStyle (Skin::pixelClassic, 0);
    }

    void checkAppearance()
    {
        namespace menu = y2k::ui::skinMenu;
        using Theme = PinkXP::ThemeId;
        const bool wasPaired = menu::matchColours();
        menu::setMatchColours (true);
        selectStyle (Skin::pixelClassic, 0);
        ModuleWorkspace ws;
        ws.setSize (1136, 674);
        ws.setLayoutLocked (false);
        for (int i = 0; i < 5; ++i)
        {
            auto meter = std::make_unique<ModulePanel> (ModuleType::spectrum);
            auto* panel = meter.get();
            ws.addModule (std::move (meter));
            panel->setBounds (8 + i % 3 * 368, 8 + i / 3 * 320, 352, 296);
        }
        ws.resetUndoHistory();
        auto* first = ws.getModule (0);
        const auto initial = first->getBounds();
        AppearancePanel panel (ws);
        auto key = [&] (const juce::String& id) { return findControl<juce::Button> (panel, "appearance-" + id); };
        auto click = [&] (const juce::String& id)
        {
            auto* b = key (id);
            if (! b || ! b->isVisible() || ! b->isEnabled() || ! b->onClick)
            {
                check (false, "Not actionable: " + id);
                return;
            }
            b->onClick();
        };
        int pages = 0;
        for (auto lang : { "zh-CN", "en", "zh-TW", "ja-JP", "ko-KR", "ru-RU", "es-ES", "pt-BR" })
        {
            y2k::i18n::setLanguage (lang);
            AppearancePanelTest::begin (panel, ws);
            for (int i = 0; i < 3; ++i)
            {
                const auto id = "page-" + juce::String (i);
                click (id);
                if (auto* b = key (id))
                {
                    auto& form = *b->getParentComponent();
                    if (b->getToggleState() && inBounds (form, form.getWidth())) ++pages;
                }
                if (juce::String (lang) == "zh-CN" || juce::String (lang) == "en")
                    save (panel, "15-appearance-" + juce::String (lang) + "-" + juce::String (i) + ".png");
            }
            panel.dismiss();
        }
        check (pages == 24, "Three pages fit all eight languages without overlaps");
        y2k::i18n::setLanguage ("zh-CN");
        {
            auto geometry = [&]
            {
                std::vector<Area> result;
                for (int i = 0; i < ws.getNumModules(); ++i)
                    result.push_back (ws.getModule (i)->getBounds());
                return result;
            };
            const auto before = geometry();
            const auto canvas = ws.getCanvasArea();
            auto fillsCanvas = [&] (const std::vector<Area>& boxes)
            {
                if (boxes.size() != 5) return false;
                int remaining = canvas.getWidth() * canvas.getHeight();
                for (size_t i = 0; i < boxes.size(); ++i)
                {
                    const auto box = boxes[i];
                    if (box.isEmpty() || ! canvas.contains (box)) return false;
                    for (size_t j = 0; j < i; ++j)
                        if (boxes[j].intersects (box)) return false;
                    remaining -= box.getWidth() * box.getHeight();
                }
                return remaining == 0;
            };
            // Snapshot the complete subtree. A rectangular viewport or header
            // can overwrite the glass corners after the shell has been painted.
            auto checkShell = [&] (bool glass, const juce::String& label)
            {
                const auto frame = panel.createComponentSnapshot (panel.getLocalBounds());
                const int w = frame.getWidth(), h = frame.getHeight();
                bool ok = frame.isValid() && frame.getPixelAt (w / 2, h / 2).getAlpha() == 255;
                if (ok)
                    for (int d : { 0, 2 })
                        for (int x : { d, w - 1 - d })
                            for (int y : { d, h - 1 - d })
                                ok &= frame.getPixelAt (x, y).getAlpha() == (glass ? 0 : 255);
                check (ok, label);
            };

            AppearancePanelTest::begin (panel, ws);
            checkShell (false, "Classic appearance panel is solid to the edges");
            click ("style-" + juce::String (menu::choiceId (Skin::glass, 0)));
            checkShell (true, "Glass style page has transparent corners and a solid centre");
            save (panel, "32-appearance-glass-0.png");
            click ("page-1");
            checkShell (true, "Glass colour page stays inside the lens");
            save (panel, "33-appearance-glass-colours.png");
            click ("page-2");
            checkShell (true, "Glass layout page stays inside the lens");
            save (panel, "34-appearance-glass-layout.png");
            int visible = 0;
            for (int i = 1; i <= 8; ++i)
                if (auto* b = key ("arrange-" + juce::String (i)))
                    if (b->isVisible() && b->isEnabled() && ! b->getBounds().isEmpty()) ++visible;
            check (visible == 8, "All eight arrangements are available for five meters");

            click ("arrange-8");
            const auto sample = geometry();
            check (fillsCanvas (sample), "Random fill covers every canvas pixel exactly once");
            click ("arrange-8");
            const auto shuffled = geometry();
            check (shuffled != sample && fillsCanvas (shuffled) && ! ws.canUndo(),
                   "A second click reshuffles the preview without gaps, overlaps or history entries");
            save (panel, "35-appearance-random.png");
            click ("page-0");
            click ("page-2");
            auto* random = key ("arrange-8");
            check (random && random->getToggleState() && geometry() == shuffled,
                   "Changing pages preserves the selected random layout");
            click ("apply");
            check (ws.getUndoDepth() == 1 && geometry() == shuffled && PinkXP::getCurrentSkin() == Skin::glass,
                   "Apply keeps the exact shuffled layout and glass style as one edit");
            check (ws.undo() && ! ws.canUndo() && geometry() == before && PinkXP::getCurrentSkin() == Skin::pixelClassic,
                   "One undo restores all five meters and the original finish");
            ws.resetUndoHistory();
        }
        AppearancePanelTest::begin (panel, ws);
        const auto orange = "colour-" + juce::String ((int) Theme::tangerinePop);
        click ("style-" + juce::String (menu::choiceId (Skin::glass, 0)));
        click ("page-1");
        click (orange);
        click ("page-0");
        click ("style-" + juce::String (menu::mercury));
        check (PinkXP::getCurrentThemeId() == Theme::tangerinePop && menu::currentChoice() == menu::mercury
               && ! menu::matchColours(), "Manual colour survives a style change on another page");
        click ("match");
        check (menu::matchColours() && PinkXP::getCurrentThemeId() != Theme::tangerinePop, "Match takes effect immediately");
        click ("page-2");
        click ("arrange-2");
        check (first->getBounds() != initial && ! ws.canUndo(), "Preview rearranges existing panels without a history entry");
        click ("original");
        check (first->getBounds() == initial && menu::currentChoice() == menu::mercury, "Reset arrangement leaves the style alone");
        click ("arrange-4");
        const auto arranged = first->getBounds();
        check (key ("restore") && key ("restore")->isVisible(), "Restore is available before Apply");
        save (panel, "17-quick-restore-mercury.png");
        click ("restore");
        check (first->getBounds() == arranged && PinkXP::getCurrentSkin() == Skin::pixelClassic
               && ! key ("restore")->isVisible() && ! ws.canUndo(), "Instant restore keeps the proposed arrangement");
        if (auto* hold = key ("preview"))
        {
            hold->setState (juce::Button::buttonDown);
            check (panel.getAlpha() == 0.f, "Hold hides the entire panel");
            hold->setState (juce::Button::buttonNormal);
            check (panel.getAlpha() == 1.f, "Release restores panel");
        }
        check (panel.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey))
               && first->getBounds() == initial && PinkXP::getCurrentSkin() == Skin::pixelClassic && ! ws.canUndo(),
               "Escape rolls back all pages");
        AppearancePanelTest::begin (panel, ws);
        click ("style-" + juce::String (menu::choiceId (Skin::glass, 0)));
        click ("page-1");
        click (orange);
        click ("page-2");
        click ("arrange-2");
        save (panel, "16-appearance-glass-orange.png");
        click ("apply");
        const auto applied = first->getBounds();
        check (ws.getUndoDepth() == 1 && applied != initial && ws.undo() && first->getBounds() == initial
               && PinkXP::getCurrentSkin() == Skin::pixelClassic && ws.redo() && first->getBounds() == applied
               && PinkXP::getCurrentThemeId() == Theme::tangerinePop && PinkXP::getCurrentSkin() == Skin::glass,
               "Apply, undo and redo restore the full selection");
        ws.setLayoutLocked (true);
        AppearancePanelTest::begin (panel, ws);
        click ("page-2");
        check (key ("arrange-1") && ! key ("arrange-1")->isEnabled(), "Locked layout disables reflow");
        click ("cancel");
        menu::setMatchColours (wasPaired);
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
        checkSystemSettings (panel);
        auto* language = findControl<juce::ComboBox> (panel, "settings-language");
        auto* cap = findControl<juce::ComboBox> (panel, "settings-fps");
        auto* track = findControl<juce::Button> (panel, "settings-track");
        check (language && cap && track && findControl<juce::Button> (panel, "settings-obs")
               && findControl<juce::Button> (panel, "settings-wizard")
               && findControl<juce::Button> (panel, "settings-website"), "Standalone settings controls");
        if (! language || ! cap || ! track) return;
        check (language->getNumItems() == 8 && language->getY() < track->getY() && track->getY() < cap->getY(),
               "Language first, then visibility and frame rate");
        save (panel, "02-settings-zh.png");
        selectStyle (Skin::glass, 0);
        const auto size = panel.getLocalBounds();
        panel.setSize (size.getWidth(), size.getHeight() / 2);
        if (auto* viewport = findControl<juce::Viewport> (panel))
        {
            viewport->setViewPosition (0, size.getHeight());
            const auto frame = panel.createComponentSnapshot (panel.getLocalBounds());
            bool clipped = ! panel.isOpaque() && viewport->getViewPositionY() > 0;
            for (int x : { 2, frame.getWidth() - 3 })
                for (int y : { 2, frame.getHeight() - 3 })
                    clipped &= frame.getPixelAt (x, y).isTransparent();
            check (clipped, "Scrolled settings and scrollbar respect all four glass corners");
            viewport->setViewPosition (0, 0);
        }
        else check (false, "Settings viewport missing");
        panel.setSize (size.getWidth(), size.getHeight());
        save (panel, "02-settings-glass.png");
        selectStyle (Skin::pixelClassic, 0);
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
                if (type == ModuleType::vuMeter && PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin()))
                {
                    module->setParamValue ("meterType", 1);
                    module->setParamValue ("channels", 1);
                    module->setParamValue ("barDialStyle", 0);
                    module->setParamValue ("scaleRange", 2);
                }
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

    void saveTitleBars (Editor& editor, WindowTools& tools, Processor& processor)
    {
        if (output == juce::File {}) return;
        y2k::i18n::setLanguage ("zh-CN");
        const int w = editor.getWidth(), h = tools.getHeight(), gap = 8;
        juce::Image sheet (juce::Image::ARGB, w, 18 * h + 17 * gap, true, juce::SoftwareImageType {});
        const auto stripWidth = PinkXP::ui (6 * 38) + 2 * gap;
        auto image = [&] (int width) { return juce::Image (juce::Image::ARGB, width, sheet.getHeight(),
                                                           true, juce::SoftwareImageType {}); };
        auto expanded = image (w), motion = image (stripWidth * 5 + 4 * gap), orange = image (motion.getWidth());
        const double durations[] { 144., 118., 156., 162., 190., 112., 176., 154., 180.,
                                   138., 160., 124., 148., 110., 169., 175., 150., 118. };
        int row = 0;
        {
            juce::Graphics g (sheet), expandedG (expanded), motionG (motion), orangeG (orange);
            for (auto* page : { &g, &expandedG, &motionG, &orangeG }) page->fillAll (juce::Colour (0xff19151d));
            for (const auto& family : PinkXP::getAllSkins())
            {
                const auto style = family.id;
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
                    auto capture = [&] (juce::Graphics& page, int column = -1)
                    {
                        const int start = column < 0 ? 0 : tools.toolsStart() - gap;
                        const int left = column < 0 ? 0 : column * (stripWidth + gap);
                        juce::Graphics::ScopedSaveState saved (page);
                        page.setOrigin (left - start, row * (h + gap));
                        page.reduceClipRegion (start, 0, column < 0 ? w : stripWidth, h);
                        editor.paintEntireComponent (page, true);
                    };
                    using T = WindowTools;
                    Motion::reset (tools);
                    capture (g);
                    auto action = (T::Action) (row % 6);
                   #if ! JUCE_WINDOWS
                    if (action == T::stick || action == T::wallpaper) action = T::settings;
                   #endif
                    Motion::focus (tools, action);
                    capture (expandedG);
                    for (auto* page : { &motionG, &orangeG })
                    {
                        Motion::reset (tools);
                        if (page == &orangeG)
                        {
                            PinkXP::applyTheme (PinkXP::ThemeId::tangerinePop);
                            editor.resized();
                        }
                        const auto before = tools.anchor (T::appearance).getBounds();
                        capture (*page, 0);
                        Motion::enter (tools, T::appearance, 0.);
                        int x = 1;
                        for (const double position : { .27, .52, .79, 1. })
                        {
                            Motion::frame (tools, 130. + durations[row] * position);
                            capture (*page, x++);
                        }
                        check (Motion::value (tools, T::appearance) == 1.f
                               && tools.anchor (T::appearance).getBounds() == before, "Timed native finish " + juce::String (row + 1));
                        Motion::reset (tools);
                    }
                    ++row;
                }
            }
        }
        check (row == 18, "Eighteen complete title bars");
        saveImage (sheet, "08-title-bars.png");
        saveImage (motion, "10-title-motion.png");
        saveImage (orange, "11-title-motion-orange.png");
        saveImage (expanded, "12-title-expanded.png");
        y2k::i18n::setLanguage ("en");
        selectStyle (Skin::chrome, 0);
        editor.resized();
        Motion::focus (tools, WindowTools::appearance);
        save (editor, "13-title-english.png");
        Motion::reset (tools);
        populateMeters (editor, processor, 360, 640);
        tools.transport.refresh ({});
        editor.resized();
        Motion::focus (tools, WindowTools::settings);
        save (editor, "14-title-narrow-english.png");
        Motion::reset (tools);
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
                check (tools->getHeight() == PinkXP::meterTitleHeight()
                       && editor->getWorkspace()->getNumModules() > 0
                       && tools->getHeight() == editor->getWorkspace()->getModule (0)->getTitleBarBoundsForTest().getHeight()
                       && editor->getWorkspace()->getToolbarHeightPx() == PinkXP::ui (compact ? 28 : 34),
                       juce::String ("Compact chrome budget ") + filename);
                check (tools->isVisible() && tools->transport.isVisible() && tools->getWidth() == editor->getWidth()
                       && inBounds (*tools, tools->getWidth()) && tools->afterSong() <= tools->toolsStart(),
                       juce::String ("Real editor geometry ") + filename);
                save (*editor, filename);
            };
            capture (1136, 704, "01-main-zh.png");
            // A layout undo can enlarge the grid between two scroll ticks.
            // Recolour it before the next paint, just as the palette editor does.
            auto* spectrum = dynamic_cast<SpectrogramModule*> (editor->getWorkspace()->getModule (3));
            const auto latest = processor->getAnalyserHub().getLatestFrame();
            check (spectrum && latest && latest->has (AnalyserHub::Kind::Spectrum), "Spectrogram has an analysis frame");
            if (spectrum && latest)
            {
                auto frame = std::make_unique<AnalyserHub::FrameSnapshot> (*latest);
                frame->dtSec = .001f;
                spectrum->setScrollSpeed (5.f);
                bool valid = true;
                for (int i = 0; i < 8; ++i)
                {
                    spectrum->setSize (i % 2 == 0 ? 148 : 475, i % 2 == 0 ? 103 : 328);
                    spectrum->onFrame (*frame);
                    PinkXP::notifyThemeSubscribers();
                    const auto result = spectrum->createComponentSnapshot (spectrum->getLocalBounds());
                    valid &= result.isValid() && result.getBounds() == spectrum->getLocalBounds();
                }
                check (valid, "Repeated layout undo and immediate palette changes between scroll ticks");
            }
            capture (410, 740, "03-narrow-zh.png");
            capture (360, 640, "04-compact-zh.png");
            capture (240, 120, "05-mini-zh.png");
            for (const auto& family : PinkXP::getAllSkins())
            {
                if (! PinkXP::isMillenniumSkin (family.id)) continue;
                selectStyle (family.id, 0);
                const auto name = juce::String ("skin-") + juce::String ((int) family.id) + ".png";
                capture (1136, 704, name.toRawUTF8());
                const bool light = PinkXP::content.getPerceivedBrightness() > .55f;
                for (int index : { 1, 5 })
                {
                    auto& module = *editor->getWorkspace()->getModule (index);
                    const auto image = module.createComponentSnapshot (module.getLocalBounds());
                    int clearPixels = 0;
                    // Exclude chrome, labels and grid margins. The live signal
                    // must stand out even when the grid uses translucent dots.
                    for (int y = image.getHeight() / 4; y < image.getHeight() * 3 / 4; ++y)
                        for (int x = 24; x < image.getWidth() - 24; ++x)
                        {
                            const auto p = image.getPixelAt (x, y).getPerceivedBrightness();
                            const auto background = PinkXP::content.getPerceivedBrightness();
                            clearPixels += (light ? background - p : p - background) > .30f;
                        }
                    check (clearPixels > 100, name + " trace contrast " + juce::String (index)
                                            + " samples=" + juce::String (clearPixels));
                }
            }
            y2k::i18n::setLanguage ("en");
            selectStyle (Skin::chrome, 0);
            capture (1136, 704, "01-main-en.png");
            saveTitleBars (*editor, *tools, *processor);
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
    checkTitleMetricCache();
    checkToolFinishes();
    checkChineseFonts();
    checkSettings();
    checkAudioPopupCorners();
    checkMillenniumMaterials();
    checkMillenniumSymbols();
    checkPopupTitles();
    checkAppearance();
    checkEditor (false);
    checkEditor (true);
    check (! media().isBackendRunning() && media().getActiveConsumerCount() == 0, "No live media backend or leaked consumers");
    media().setMockSnapshotOverride (false);
    std::cout << "TITLE_TOOLS_FAILURES=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
