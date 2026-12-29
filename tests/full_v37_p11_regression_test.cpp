// ============================================================================
// tests/full_v37_p11_regression_test.cpp
//   Comprehensive Hermetic Full-Feature Regression Suite covering EVERYTHING
//   added across v3.7.0, P10, v3.7.x real-hardware fixes (#1-#5), and P11:
//
//   T1: Palette Studio HueRing REAL mouseDown -> 10x mouseDrag -> mouseUp
//       while painting a FULL multi-module Workspace across all skins
//       (direct regression against drawMeterCellUncached stack-overflow crash!).
//   T2: Real-Time Theme Color Sync on ALL 4 Language Dropdowns + Toolbar
//       ComboBoxes (dark <-> light & during live HueRing drag, checking both
//       textColourId and rendered pixels).
//   T3: Preset Accordion Scrollbar PinkXPLookAndFeel & Theme-Color Parity
//       (dark vs light rendered pixel diff across all skins) + Exhaustive
//       Audit of ALL 101 Built-In Layout Presets (85 standard + 16 Stick),
//       search filtering, Layout-ONLY invariant & pre-preset restore banner.
//   T4: Transparent / Green Screen / Transparent Click-Through 6-Checkbox
//       Overlay Visibility Matrix (predicates + real offscreen pixel parity).
//   T5: Utility Module Quick-Switch Bar Setting (default ON, hide, param sync).
//   T6: Multi-Click Non-Sticking Language Dropdown Lifecycle (4 entry points,
//       3 open/dismiss/select cycles each) + 8-Language Full Translation Audit.
//   T7: P11-A 19 Steam Achievements + Bug #2 60-120 Hz Dead-Pipe IPC Storm
//       Regression (mock y2k::steam::Backend proves 200x LUFS = 1 IPC call).
//
//   Safety: 100% pure offscreen SoftwareImageType, Y2KM_TEST_MODE=1,
//   Y2KM_DISABLE_OS_AUTOSTART=1, ZERO addToDesktop, ZERO focus hijack.
// ============================================================================

#include <JuceHeader.h>
#include "scoped_test_gui.h"

#include "PluginEditor.h"
#include <Y2KmeterAssets.h>
#include "source/ui/WinWicImageLoader.h"
#include "PluginProcessor.h"
#include <set>
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/steam/Y2KAchievements.h"
#include "source/steam/Y2KSteam.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/GlobalSettings.h"
#include "source/ui/AcidMetal.h"
#include "source/ui/ObsGuideDialog.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/Millennium.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/Paper.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/palette/ThemeLibrary.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

struct PalettePanelScrollTest
{
    static bool run()
    {
        // Exercise the actual toggle and picker callbacks in a short viewport
        // without attaching a native window or applying a new global palette.
        PalettePanel panel;
        panel.floatingViewport_ = std::make_unique<juce::Viewport>();
        auto& host = *panel.floatingViewport_;
        host.setSize (700, 280);
        host.setViewedComponent (&panel, false);
        panel.myThemesToggle_.onClick();
        const bool themes = host.getViewArea().contains (panel.myThemesViewport_->getBounds());
        panel.advancedToggle_.onClick();
        auto& accent = *panel.roleRows_[(int) y2kpal::Role::Accent];
        auto& meter = *panel.roleRows_[(int) y2kpal::Role::Chart];
        const bool firstRows = host.getViewArea().contains (accent.getBounds())
                            && host.getViewArea().contains (meter.getBounds());
        const auto start = host.getViewPosition();
        for (int i = 0; i < meter.getNumChildComponents(); ++i)
            if (auto* button = dynamic_cast<juce::Button*> (meter.getChildComponent (i)))
                if (button->getButtonText() == juce::String::fromUTF8 ("\xe2\x96\xb6") && button->onClick)
                    button->onClick();
        const bool picker = panel.svPicker_.isVisible() && host.getViewPositionY() == 0;
        panel.compareHeld_ = true;
        panel.svPicker_.onAccepted (juce::Colours::white);
        const bool restored = ! panel.svPicker_.isVisible() && host.getViewPosition() == start;
        host.setViewedComponent (nullptr, false);
        return themes && firstRows && picker && restored;
    }
};

namespace
{

int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        std::cout << "[PASS] " << name.toStdString() << "\n";
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name.toStdString();
    if (detail.isNotEmpty())
        std::cerr << " :: " << detail.toStdString();
    std::cerr << "\n";
}

struct ScopedStateGuard
{
    PinkXP::ThemeId            theme;
    PinkXP::SkinId             skin;
    int                        pixelVariant = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
    int                        metalVariant = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
    PinkXP::PresetDecor        decor = PinkXP::getPresetDecor();
    PinkXP::BackdropMode       backdrop;
    PinkXP::BackdropVisibility vis;
    float                      uiScale;
    bool                       quickTabs;
    juce::String               lang;
    juce::File                 origThemeLibFile;
    juce::File                 tempThemeLibDir;
    const y2k::steam::Backend* prevSteamBackend;

    ScopedStateGuard()
        : theme (PinkXP::getCurrentThemeId()),
          skin (PinkXP::getCurrentSkin()),
          backdrop (PinkXP::getBackdropMode()),
          vis (PinkXP::getBackdropVisibility()),
          uiScale (PinkXP::uiScale()),
          quickTabs (UtilityModule::isQuickSwitchBarEnabled()),
          lang (y2k::i18n::getCurrentLanguageCode()),
          origThemeLibFile (PinkXP::ThemeLibrary::instance().getLibraryFile()),
          prevSteamBackend (y2k::steam::detail::backend())
    {
        tempThemeLibDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("y2k_full_v37_themelib_" + juce::String (juce::Time::currentTimeMillis()));
        tempThemeLibDir.createDirectory();
        PinkXP::ThemeLibrary::instance().setLibraryFile (tempThemeLibDir.getChildFile ("Y2Kmeter.themeLibrary.xml"));
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
    }

    ~ScopedStateGuard()
    {
        y2k::ach::detach();
        y2k::steam::detail::installBackend (prevSteamBackend);
        PinkXP::setThemeLivePreviewActive (false);
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
        PinkXP::ThemeLibrary::instance().setLibraryFile (origThemeLibFile);
        tempThemeLibDir.deleteRecursively();
        PinkXP::setBackdropVisibility (vis);
        PinkXP::applyBackdropMode (backdrop);
        PinkXP::restoreSkin (skin, pixelVariant, metalVariant);
        PinkXP::setPresetDecor (decor);
        PinkXP::applyTheme (theme);
        PinkXP::setUiScale (uiScale);
        UtilityModule::setQuickSwitchBarEnabled (quickTabs);
        if (lang.isNotEmpty())
            y2k::i18n::setLanguage (lang);
        PinkXP::loadActiveTypeface();
    }
};

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

void applyStyle (const char* langCode, PinkXP::ThemeId theme, PinkXP::SkinId skin)
{
    y2k::i18n::setLanguage (langCode);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (skin);
    PinkXP::applyTheme (theme);
    PinkXP::loadActiveTypeface();
}

juce::Image paintOffscreen (juce::Component& c, int w, int h, juce::Colour bg)
{
    c.setBounds (0, 0, w, h);
    c.resized();
    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    if (bg.getAlpha() > 0)
        g.fillAll (bg);
    c.paintEntireComponent (g, true);
    return img;
}

bool savePng (const juce::Image& img, const juce::File& file)
{
    if (! img.isValid())
        return false;
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto os = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        return png.writeImageToStream (img, *os);
    }
    return false;
}

void pushSyntheticAudio (Y2KmeterAudioProcessor& proc)
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    proc.prepareToPlay (sr, block);
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    for (int b = 0; b < 8; ++b)
    {
        for (int i = 0; i < block; ++i)
        {
            const double t = (double) (b * block + i) / sr;
            const float sL = 0.45f * std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * t)
                           + 0.25f * std::sin (2.0 * juce::MathConstants<double>::pi * 880.0 * t);
            const float sR = 0.42f * std::sin (2.0 * juce::MathConstants<double>::pi * 330.0 * t)
                           + 0.22f * std::sin (2.0 * juce::MathConstants<double>::pi * 1320.0 * t);
            buf.setSample (0, i, sL);
            buf.setSample (1, i, sR);
        }
        proc.processBlock (buf, midi);
    }
}

// A newly created offscreen component has no active frame dispatcher. Exercise
// actual FFT, meters and history buffers before recording a layout for review.
void primeLayoutCapture (AnalyserHub& hub, ModuleWorkspace& ws, double& time)
{
    std::vector<AnalyserHub::FrameListener*> listeners;
    for (int n = 0; n < ws.getNumModules(); ++n)
        if (auto* l = dynamic_cast<AnalyserHub::FrameListener*> (ws.getModule (n)))
            listeners.push_back (l);

    constexpr double tau = juce::MathConstants<double>::twoPi;
    std::array<float, 800> left {}, right {};
    for (int tick = 0; tick < 120; ++tick)
    {
        for (int i = 0; i < 800; ++i)
        {
            const double s = (tick * 800 + i) / 48000.0;
            const double sweep = std::sin (tau * (140.0 * s + 900.0 * s * s));
            const double pulse = std::exp (-14.0 * std::fmod (s, .37));
            const double bass = (.22 + .3 * pulse) * std::sin (tau * 86.0 * s);
            const double air = pulse * std::sin (tau * 7141.0 * s);
            left[(size_t) i] = (float) (bass + .26 * sweep + .17 * air);
            right[(size_t) i] = (float) (.81 * bass + .16 * sweep - .08 * air + .18 * std::sin (tau * 515.0 * s));
        }
        hub.pushStereo (left.data(), right.data(), 512, 2);
        hub.pushStereo (left.data() + 512, right.data() + 512, 288, 2);
        time += 1.0 / 60.0;
        hub.dispatchFrameNow (time);
        if (auto frame = hub.getLatestFrame())
            for (auto* listener : listeners)
                listener->onFrame (*frame);
    }
}

juce::MouseEvent makeSynthMouse (juce::Component& target, juce::Point<int> pt, bool down = true)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto mods = down ? juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)
                           : juce::ModifierKeys::noModifiers;
    return juce::MouseEvent (src, pt.toFloat(), mods,
                             juce::MouseInputSource::defaultPressure,
                             juce::MouseInputSource::defaultOrientation,
                             juce::MouseInputSource::defaultRotation,
                             0.0f, 0.0f, &target, &target,
                             juce::Time::getCurrentTime(), pt.toFloat(),
                             juce::Time::getCurrentTime(), 1, false);
}

juce::Viewport* findViewportRecursive (juce::Component& root)
{
    if (auto* vp = dynamic_cast<juce::Viewport*> (&root))
        return vp;
    for (int i = 0; i < root.getNumChildComponents(); ++i)
        if (auto* found = findViewportRecursive (*root.getChildComponent (i)))
            return found;
    return nullptr;
}

juce::ComboBox* settingsLanguage (GlobalSettings& panel)
{
    auto* vp = findViewportRecursive (panel);
    auto* form = vp != nullptr ? vp->getViewedComponent() : nullptr;
    return form != nullptr ? dynamic_cast<juce::ComboBox*> (form->findChildWithID ("settings-language")) : nullptr;
}

double averageRegionBrightness (const juce::Image& img, juce::Rectangle<int> rc)
{
    const auto clamped = rc.getIntersection (img.getBounds());
    if (clamped.isEmpty())
        return -1.0;
    double sum = 0.0;
    int cnt = 0;
    for (int y = clamped.getY(); y < clamped.getBottom(); ++y)
    {
        for (int x = clamped.getX(); x < clamped.getRight(); ++x)
        {
            sum += img.getPixelAt (x, y).getPerceivedBrightness();
            ++cnt;
        }
    }
    return cnt > 0 ? (sum / (double) cnt) : -1.0;
}

int countDifferentPixels (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> rc)
{
    const auto clamped = rc.getIntersection (a.getBounds()).getIntersection (b.getBounds());
    int diff = 0;
    for (int y = clamped.getY(); y < clamped.getBottom(); ++y)
        for (int x = clamped.getX(); x < clamped.getRight(); ++x)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                ++diff;
    return diff;
}

// ============================================================================
// Mock Steamworks backend for T7/T8/T9 (Bug #2 anti-storm + 19 achievements + offline backfill)
// ============================================================================
struct MockSteamState
{
    bool available = true;
    bool statsReady = true;
    bool forceUnlockFail = false;
    int  unlockAttempts = 0;
    int  batchCalls = 0;
    int  isUnlockedQueries = 0;
    std::map<std::string, int> unlockCounts;
};

MockSteamState gMockSteam;

const y2k::steam::Backend kMockSteamBackend {
    []() -> bool { return true; },
    []() {},
    []() {},
    []() -> bool { return gMockSteam.available; },
    [] (const char* apiName) -> bool
    {
        if (! gMockSteam.available || apiName == nullptr || apiName[0] == '\0')
            return false;
        gMockSteam.unlockAttempts += 1;
        if (gMockSteam.forceUnlockFail)
            return false;
        gMockSteam.unlockCounts[apiName] += 1;
        return true;
    },
    nullptr,
    [] (const char* apiName) -> bool
    {
        gMockSteam.isUnlockedQueries += 1;
        if (apiName == nullptr) return false;
        auto it = gMockSteam.unlockCounts.find (apiName);
        return it != gMockSteam.unlockCounts.end() && it->second > 0;
    },
    []() -> bool { return false; },
    [] (unsigned int) -> bool { return false; },
    nullptr,
    nullptr,
    nullptr,
    []() -> bool { return gMockSteam.available && gMockSteam.statsReady; },
    [] (const char* const* apiNames, int count) -> int
    {
        if (! gMockSteam.available || apiNames == nullptr || count <= 0)
            return 0;
        gMockSteam.batchCalls += 1;
        if (gMockSteam.forceUnlockFail)
            return 0;
        int ok = 0;
        for (int i = 0; i < count; ++i)
        {
            const char* nm = apiNames[i];
            if (nm == nullptr || nm[0] == '\0')
                continue;
            auto& cnt = gMockSteam.unlockCounts[nm];
            if (cnt == 0)
                cnt = 1;
            ++ok;
        }
        return ok;
    }
};

void runAllTests (const juce::File& dumpDir)
{
    const bool doDump = (dumpDir != juce::File {});
    if (doDump)
        dumpDir.createDirectory();

    VirtuPetModule::ScopedDeferInitialRoleLoad deferPetPng;
    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    pushSyntheticAudio (proc);

    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T0 Standalone Editor & Workspace constructed");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    auto* ws = ed->getWorkspace();
    PinkXP::setUiScale (1.0f);
    ed->prepareConstrainerForWindowRestore (1120, 680);
    ed->setBounds (0, 0, 1120, 680);
    ed->resized();

    // ========================================================================
    // T1: Palette Studio HueRing REAL mouseDown -> 10x mouseDrag -> mouseUp
    //     + Full-Workspace Paint across all skins (Zero Stack Overflow Crash!)
    // ========================================================================
    {
        applyStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        // Load a dense preset with Loudness, VU Meter, Dynamics, Spectrum, Oscilloscope, Phase, Waveform, Spectrogram3D
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::mixingConsole);
        ed->prepareConstrainerForWindowRestore (1120, 680);
        ed->setBounds (0, 0, 1120, 680);
        ed->resized();

        const bool originalMatching = y2k::ui::skinMenu::matchColours();
        y2k::ui::skinMenu::setMatchColours (true);
        PalettePanel pal;
        pal.setBounds (0, 0, 660, 312);
        pal.resized();
        pal.show();
        const bool preservedOnOpen = y2k::ui::skinMenu::matchColours();
        auto* ring = pal.getHueRingForTest();
        check (ring != nullptr && ! ring->getBounds().isEmpty(),
               "T1.1 PalettePanel exposes live HueRing component");

        bool livePreviewEntered   = false;
        bool livePreviewExited    = false;
        bool hueActuallyShifted   = false;
        bool allSkinsPaintedOk = true;

        if (ring != nullptr)
        {
            const auto centre = ring->getLocalBounds().getCentre();
            const float radius = (float) juce::jmin (ring->getWidth(), ring->getHeight()) * 0.36f;

            for (const auto& info : PinkXP::getAllSkins())
            {
                const auto skin = info.id;
                PinkXP::applySkin (skin);
                const auto selBefore = PinkXP::sel;

                // Real mouseDown on HueRing -> enters live preview mode
                const juce::Point<int> p0 (centre.x, centre.y - (int) radius);
                ring->mouseDown (makeSynthMouse (*ring, p0, true));
                if (PinkXP::isThemeLivePreviewActive())
                    livePreviewEntered = true;

                // 6 real mouseDrag angles + full-editor paint DURING live preview
                for (int step = 1; step <= 6; ++step)
                {
                    const float deg = (float) step * 55.0f;
                    const float rad = (deg - 90.0f) * (juce::MathConstants<float>::pi / 180.0f);
                    const juce::Point<int> pt (centre.x + juce::roundToInt (radius * std::cos (rad)),
                                               centre.y + juce::roundToInt (radius * std::sin (rad)));
                    ring->mouseDrag (makeSynthMouse (*ring, pt, true));

                    // Force immediate live apply + full editor & palette paint (exercises drawMeterCellUncached!)
                    PinkXP::applyThemeFromSpec (PinkXP::getCurrentThemeSpec(), PinkXP::getCustomThemeName());
                    juce::Image frame (juce::Image::ARGB, 1120, 680, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics g (frame);
                        ed->paintEntireComponent (g, true);
                        pal.paintEntireComponent (g, true);
                    }
                    if (! frame.isValid())
                        allSkinsPaintedOk = false;

                    if (doDump && skin == PinkXP::SkinId::modern && step == 3)
                        savePng (frame, dumpDir.getChildFile ("01_palette_huering_live_drag_modern.png"));
                }

                if (PinkXP::sel != selBefore)
                    hueActuallyShifted = true;

                // Real mouseUp -> MUST exit live preview cleanly
                ring->mouseUp (makeSynthMouse (*ring, p0, false));
                if (! PinkXP::isThemeLivePreviewActive())
                    livePreviewExited = true;
            }
        }
        check (preservedOnOpen && !y2k::ui::skinMenu::matchColours(),
               "T1.1b Opening Palette preserves matching, committing a hue edit keeps the user's colours");
        bool wholeRow = ring != nullptr && PinkXP::getAllThemes().size() == 12;
        if (ring != nullptr)
        {
            const auto skin = PinkXP::getCurrentSkin();
            for (int i = 0; i < (int) PinkXP::getAllThemes().size(); ++i)
            {
                const juce::Point<int> p { ring->getBounds().getCentreX() - 83 + i * 15, ring->getBottom() + 14 };
                wholeRow &= pal.getComponentAt (p) == &pal;
                pal.mouseDown (makeSynthMouse (pal, p));
                wholeRow &= !PinkXP::isCustomThemeActive() && PinkXP::getCurrentSkin() == skin
                         && PinkXP::getCurrentThemeId() == PinkXP::getAllThemes()[(size_t) i].id;
            }
        }
        check (wholeRow, "T1.1c Palette Studio opens all 12 colours below the wheel without changing the skin");
        {
            namespace menu = y2k::ui::skinMenu;
            auto* special = dynamic_cast<juce::Button*> (pal.findChildWithID ("palette-theme"));
            bool exclusive = ring && special && special->onClick && special->isVisible()
                          && pal.getComponentAt (special->getBounds().getCentre()) == special
                          && special->getButtonText() == y2k::tr ("Theme palette");
            if (exclusive)
            {
                PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
                special->onClick();
                const auto generation = PinkXP::getAppearanceGeneration();
                special->onClick();
                exclusive &= special->getToggleState() && menu::themePaletteSelected()
                          && ! menu::fixedPaletteSelected (PinkXP::ThemeId::blackPink)
                          && generation == PinkXP::getAppearanceGeneration();
                int i = 0;
                for (const auto& t : PinkXP::getAllThemes())
                {
                    if (t.id == PinkXP::ThemeId::blackPink)
                    {
                        const juce::Point<int> p { ring->getBounds().getCentreX() - 83 + i * 15, ring->getBottom() + 14 };
                        pal.mouseDown (makeSynthMouse (pal, p));
                    }
                    ++i;
                }
                exclusive &= menu::fixedPaletteSelected (PinkXP::ThemeId::blackPink)
                          && ! menu::matchColours() && ! special->getToggleState()
                          && PalettePanel::undoPreviousPalette() && menu::themePaletteSelected()
                          && special->getToggleState() && ! menu::fixedPaletteSelected (PinkXP::ThemeId::blackPink);
            }
            check (exclusive, "T1.1d Theme palette and its identical fixed swatch are exclusive and reversible");
            ThemeSwatchBar bar;
            bar.setVisible (true); // JUCE hit testing ignores hidden components.
            bar.setSize (220, 30);
            bool footer = bar.getVisibleSwatchCountForTest() == 12 && menu::themePaletteSelected();
            int index = 0;
            for (const auto& theme : PinkXP::getAllThemes())
            {
                if (theme.id == PinkXP::ThemeId::blackPink)
                {
                    const juce::Point<int> p { 28 + 8 + (index % 6) * 16, 8 + (index / 6) * 14 };
                    footer &= bar.getComponentAt (p) == &bar;
                    bar.mouseDown (makeSynthMouse (bar, p));
                    const auto fixed = PinkXP::getAppearanceGeneration();
                    bar.mouseDown (makeSynthMouse (bar, p));
                    footer &= fixed == PinkXP::getAppearanceGeneration();
                }
                ++index;
            }
            check (footer && ! menu::matchColours() && menu::fixedPaletteSelected (PinkXP::ThemeId::blackPink)
                   && ! special->getToggleState() && PalettePanel::undoPreviousPalette()
                   && menu::themePaletteSelected() && special->getToggleState(),
                   "T1.1e A real footer click fixes the same colour, updates the open studio and undoes in one step");
        }
        pal.dismiss();
        y2k::ui::skinMenu::setMatchColours (originalMatching);

        check (livePreviewEntered && livePreviewExited && hueActuallyShifted && allSkinsPaintedOk
               && ! PinkXP::isThemeLivePreviewActive(),
               "T1.2 HueRing real mouseDown/mouseDrag/mouseUp + full-workspace paint across all skins (0 crash)",
               "enter=" + juce::String (livePreviewEntered ? 1 : 0)
               + " exit=" + juce::String (livePreviewExited ? 1 : 0)
               + " shift=" + juce::String (hueActuallyShifted ? 1 : 0));
    }

    // ========================================================================
    // T2: Real-Time Theme Color Refresh on ALL 4 Language Dropdowns
    // ========================================================================
    {
        applyStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        GlobalSettings settings (*ws, false, JucePlugin_VersionString);
        auto* selector = settingsLanguage (settings);
        if (selector == nullptr) { check (false, "T2 Settings language selector missing"); return; }
        auto& tbLang = *selector;
        y2k::onboarding::OnboardingChooserContent chooser (true, true);
        y2k::onboarding::OnboardingCoachOverlay   coach;
        y2k::obs::ObsGuideContent                 obs ({});

        auto& obLang    = chooser.getLanguageComboForTest();
        auto& coachLang = coach.getLanguageComboForTest();
        auto& obsLang   = obs.getLanguageComboForTest();

        // Dark theme (blackPink): text on dark btnFace MUST be bright
        const float darkTbB    = tbLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const float darkObB    = obLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const float darkCoachB = coachLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const float darkObsB   = obsLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const auto darkShot    = paintOffscreen (tbLang, 94, 24, PinkXP::face);

        // Switch immediately to light theme (paperGrey): text on light btnFace MUST flip to dark in real time!
        PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
        const float lightTbB    = tbLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const float lightObB    = obLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const float lightCoachB = coachLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const float lightObsB   = obsLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        const auto lightShot    = paintOffscreen (tbLang, 94, 24, PinkXP::face);

        // Switch back to dark theme during LIVE PREVIEW: text MUST STILL update immediately!
        PinkXP::setThemeLivePreviewActive (true);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        const float liveDarkTbB = tbLang.findColour (juce::ComboBox::textColourId).getPerceivedBrightness();
        PinkXP::setThemeLivePreviewActive (false);

        const int pixelDiff = countDifferentPixels (darkShot, lightShot, { 0, 0, 94, 24 });
        const bool ok = (darkTbB > 0.65f && darkObB > 0.65f && darkCoachB > 0.65f && darkObsB > 0.65f)
                     && (lightTbB < 0.35f && lightObB < 0.35f && lightCoachB < 0.35f && lightObsB < 0.35f)
                     && (liveDarkTbB > 0.65f)
                     && (pixelDiff > 200);
        check (ok,
               "T2 All 4 LanguageDropdownBox instances refresh text colour in real time (dark <-> light & live drag)",
               "dark=" + juce::String (darkTbB, 2) + " light=" + juce::String (lightTbB, 2)
               + " liveDark=" + juce::String (liveDarkTbB, 2) + " diffPx=" + juce::String (pixelDiff));
    }

    // ========================================================================
    // T3: Preset Accordion Scrollbar Theme/Skin Parity + ALL 101 Layout Presets Audit
    // ========================================================================
    {
        applyStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        auto makeExpandedPopup = [&]()
        {
            auto p = std::make_unique<y2k::ui::PresetAccordionPopup> (
                ws->buildPresetAccordionState(), [] (int) {}, [] {});
            p->setBounds (0, 0, 360, 420);
            p->resized();
            p->toggleGroupAt (0); // 20 items -> vertical scrollbar guaranteed visible
            p->resized();
            return p;
        };

        auto popDark = makeExpandedPopup();
        auto* vpDark = findViewportRecursive (*popDark);
        const bool lnfOk = (vpDark != nullptr)
                        && (&popDark->getLookAndFeel() == &getPinkXPLookAndFeel())
                        && (&vpDark->getVerticalScrollBar().getLookAndFeel() == &getPinkXPLookAndFeel())
                        && vpDark->getVerticalScrollBar().isVisible();

        const auto sbBounds = (vpDark != nullptr)
                                  ? popDark->getLocalArea (vpDark, vpDark->getVerticalScrollBar().getBounds())
                                  : juce::Rectangle<int> {};
        const auto darkPopImg = paintOffscreen (*popDark, 360, 420, PinkXP::face);
        if (doDump)
            savePng (darkPopImg, dumpDir.getChildFile ("02_preset_accordion_scrollbar_blackpink.png"));

        // Switch theme to light PaperGrey & Modern Minimal skin -> scrollbar pixels MUST visibly follow theme!
        applyStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);
        auto popLight = makeExpandedPopup();
        const auto lightPopImg = paintOffscreen (*popLight, 360, 420, PinkXP::face);
        if (doDump)
            savePng (lightPopImg, dumpDir.getChildFile ("03_preset_accordion_scrollbar_papergrey.png"));

        const int sbDiffPx = countDifferentPixels (darkPopImg, lightPopImg, sbBounds);
        const double darkSbBr  = averageRegionBrightness (darkPopImg, sbBounds);
        const double lightSbBr = averageRegionBrightness (lightPopImg, sbBounds);

        check (lnfOk && ! sbBounds.isEmpty() && sbDiffPx > 100 && lightSbBr > darkSbBr + 0.20,
               "T3.1 PresetAccordionPopup vertical scrollbar uses PinkXPLookAndFeel & follows theme/skin pixels",
               "lnf=" + juce::String (lnfOk ? 1 : 0) + " sbDiffPx=" + juce::String (sbDiffPx)
               + " darkBr=" + juce::String (darkSbBr, 2) + " lightBr=" + juce::String (lightSbBr, 2));

        const auto shotPath = juce::SystemStats::getEnvironmentVariable ("Y2KM_LAYOUT_SCREENSHOTS", {});
        auto dumpImage = [&] (const juce::Image& img, const juce::String& name)
        {
            if (shotPath.isNotEmpty())
                savePng (img, juce::File (shotPath).getChildFile (name + ".png"));
        };

        // Compare the editor background, excluding children, to an independent
        // composition with the expected asset. Switch back to the first skin too.
        // Earlier tests resize the editor twice in one event turn. Finish that
        // gesture before comparing the settled, textured desktop to its cache.
        ed->beginInteractiveWindowResize();
        ed->endInteractiveWindowResize();
        check (! PinkXP::isInteractiveWindowResizeActive() && ! PinkXP::isThemeLivePreviewActive(),
               "T3.1a Desktop is in the settled rendering path");
        const char* artNames[] = { "pixel", "chrome", "modern", "glass", "neon", "crt", nullptr, nullptr,
                                   "pixel", "blueberry_md", "midnight_vcd", "dolphin_deck", "purikura",
                                   "b1_rave", "flip_phone", "air_pop", "mini_dv", "redline_02" };
        bool logosOk = true;
        juce::String logoDiff;
        for (int idx : { 8, 0, 1, 2, 3, 4, 5, 9, 10, 11, 12, 13, 14, 15, 16, 17, 8 })
        {
            PinkXP::applySkin (PinkXP::skinFromInt (idx));
            const auto* name = artNames[idx];
            const auto key = juce::String ("workspace_") + name + "_png";
            int size = 0;
            const auto* data = Y2KmeterAssets::getNamedResource (key.toRawUTF8(), size);
            auto art = data ? y2k::winwic::decodeMemorySafe (data, (size_t) size) : juce::Image {};
            const auto rc = ws->getBounds();
            auto base = PinkXP::getSharedDesktopTexture (rc.getWidth(), rc.getHeight());
            if (! art.isValid() || ! base.isValid()) { logosOk = false; continue; }
            juce::Image actual (juce::Image::RGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
            { juce::Graphics g (actual); ed->paint (g); }
            actual = actual.getClippedImage (rc);
            auto expected = base.createCopy();
            dumpImage (base, "base-" + juce::String (idx));
            { juce::Graphics g (expected); PinkXP::drawLogo (g, expected.getBounds(), art); }
            dumpImage (expected, "expected-" + juce::String (idx));
            int changed = 0, missed = 0;
            for (int y = 0; y < rc.getHeight(); y += 4)
                for (int x = 0; x < rc.getWidth(); x += 4)
                {
                    const auto target = expected.getPixelAt (x, y);
                    if (target == base.getPixelAt (x, y)) continue;
                    ++changed;
                    const auto drawn = actual.getPixelAt (x, y);
                    if (std::abs (drawn.getRed() - target.getRed()) > 4
                     || std::abs (drawn.getGreen() - target.getGreen()) > 4
                     || std::abs (drawn.getBlue() - target.getBlue()) > 4) ++missed;
                }
            logoDiff << name << " " << missed << "/" << changed << " ";
            logosOk &= changed > 200 && missed * 20 < changed;
            dumpImage (actual, "logo-" + juce::String (idx) + "-" + name);
        }
        check (logosOk, "T3.1b All families select valid workspace art and both classics share the pixel artwork", logoDiff);

        {
            ModulePanel panel (ModuleType::spectrum);
            panel.setPopOutEnabled (true);
            panel.setSize (384, 240);
            const auto standard = panel.getContentBounds();
            PinkXP::applySkin (PinkXP::SkinId::glass);
            const auto title = panel.getTitleBarBoundsForTest();
            const auto close = panel.getCloseButtonBoundsForTest();
            const auto pop = panel.getPopOutButtonBoundsForTest();
            const auto gear = panel.getControlButtonBoundsForTest();
            const auto plot = panel.getContentBounds();
            check (title.contains (close) && title.contains (gear) && title.contains (pop)
                   && gear.getRight() < pop.getX() && pop.getRight() < close.getX()
                   && plot == standard && plot.getY() == title.getBottom() + 1 && plot.getWidth() == panel.getWidth() - 4
                   && panel.getLocalBounds().contains (plot),
                   "T3.1c Glass controls fit the raised title with the plot below it");
            panel.setMeterOnlyMode (true);
            check (panel.getTitleBarBoundsForTest().isEmpty() && panel.getCloseButtonBoundsForTest().isEmpty()
                   && panel.isOpaque() && panel.getContentBounds() == panel.getLocalBounds(),
                   "T3.1d Glass focus mode fills the panel and restores rectangular occlusion");
            panel.setMeterOnlyMode (false);
            panel.setSize (180, 108);
            const auto compact = panel.getContentBounds();
            bool sameCorners = true;
            for (bool toolbar : { false, true })
            {
                juce::Image bar (juce::Image::ARGB, 384, toolbar ? PinkXP::ui (34) : PinkXP::meterTitleHeight(),
                                 true, juce::SoftwareImageType {});
                { juce::Graphics g (bar); PinkXP::Liquid::drawBar (g, bar.getBounds(), toolbar); }
                const auto corner = bar.getPixelAt (0, 0);
                sameCorners &= PinkXP::Liquid::shellRadius (bar.getBounds()) == PinkXP::ui (10)
                            && PinkXP::Liquid::shellRadius (panel.getLocalBounds()) == PinkXP::ui (10)
                            && corner == bar.getPixelAt (bar.getWidth() - 1, 0)
                            && corner == bar.getPixelAt (0, bar.getHeight() - 1)
                            && corner == bar.getPixelAt (bar.getWidth() - 1, bar.getHeight() - 1)
                            && corner != bar.getPixelAt (bar.getWidth() / 2, bar.getHeight() / 2);
            }
            check (sameCorners, "T3.1e1 Glass app bars have four clear corners and the compact module radius");
            // Compare against live pixels, including a sibling below the song card.
            // A solid matte matching just one background cannot satisfy both passes.
            struct Stripes final : juce::Component
            {
                void paint (juce::Graphics& g) override
                {
                    g.fillAll (juce::Colour (0xfffff4d9));
                    g.setColour (juce::Colour (0xff86bcf3));
                    for (int y = 0; y < getHeight(); y += 2) g.fillRect (0, y, getWidth(), 1);
                }
            };
            juce::Component stage;
            Stripes stripes;
            TrackCardModule card (proc.getAnalyserHub(), true);
            stage.addAndMakeVisible (stripes);
            stage.addAndMakeVisible (card);
            bool transparentCorners = ! panel.isOpaque() && ! card.isOpaque();
            auto checkRoundTrip = [&] (int w, int h)
            {
                card.setBounds (0, 0, w, h);
                stripes.setBounds (card.getBounds());
                const auto under = paintOffscreen (stripes, w, h, juce::Colours::transparentBlack);
                const auto solo = paintOffscreen (card, w, h, juce::Colours::transparentBlack);
                const auto stacked = paintOffscreen (stage, w, h, juce::Colours::transparentBlack);
                for (int i : { 0, 1 })
                    for (int x : { i, w - 1 - i })
                        for (int y : { i, h - 1 - i })
                            transparentCorners &= solo.getPixelAt (x, y).isTransparent()
                                               && stacked.getPixelAt (x, y) == under.getPixelAt (x, y);
                transparentCorners &= solo.getPixelAt (w / 2, 6).isOpaque()
                                   && solo.getPixelAt (w / 2, h - 1).isOpaque();
            };
            checkRoundTrip (384, 240);
            checkRoundTrip (180, 108);
            checkRoundTrip (180, 108); // cached optical strips
            PinkXP::setThemeLivePreviewActive (true);
            checkRoundTrip (180, 108);
            PinkXP::setThemeLivePreviewActive (false);
            PinkXP::beginInteractiveWindowResize();
            checkRoundTrip (280, 165);
            PinkXP::endInteractiveWindowResize();
            checkRoundTrip (180, PinkXP::meterTitleHeight() + 2);
            check (transparentCorners, "T3.1e2 Glass song card corners expose stripes during resize, preview and collapse");
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            check (card.isOpaque() && panel.isOpaque(), "T3.1e3 Returning to a solid finish restores occlusion");
            check (compact == panel.getContentBounds(), "T3.1e Compact glass preserves meter space");
            panel.setSize (384, 240);
            check (panel.getContentBounds() == standard, "T3.1f Switching away restores original content bounds");
            PinkXP::applySkin (PinkXP::SkinId::glass);
            ws->showPresetRestoreBanner ("Glass");
            const auto visible = ws->visiblePresetBannerBounds();
            ws->setHideRestoreBannerForCapture (true);
            check (! visible.isEmpty() && ws->visiblePresetBannerBounds().isEmpty(),
                   "T3.1g Capture hides the restore banner and its lens together");
            ws->setHideRestoreBannerForCapture (false);
            ws->hidePresetRestoreBanner();
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        }

        // Repaint only a moving panel's damage on a retained surface. A false
        // isOpaque() contract makes JUCE skip the stripes below the cut-outs.
        {
            using namespace PinkXP;
            using Rect = juce::Rectangle<int>;
            struct Pattern final : juce::Component
            {
                void paint (juce::Graphics& g) override
                {
                    g.fillAll (juce::Colour (0xfff7e5ee));
                    g.setColour (juce::Colour (0xffdcadcc));
                    for (int x = 0; x < getWidth(); x += 9) g.fillRect (x, 0, 2, getHeight());
                    for (int y = 0; y < getHeight(); y += 9) g.fillRect (0, y, getWidth(), 2);
                }
            } pattern;
            juce::Component stage;
            stage.setSize (472, 302);
            stage.addAndMakeVisible (pattern);
            const auto background = paintOffscreen (pattern, stage.getWidth(), stage.getHeight(), juce::Colours::transparentBlack);
            applySkin (SkinId::purikura);
            UtilityModule tools;
            SystemMonitorModule monitor;
            ModulePanel meter (ModuleType::spectrum);
            bool composited = ! tools.isOpaque() && ! monitor.isOpaque();
            bool consistent = true, rounded = true, focus = true;
            for (auto* item : { (ModulePanel*) &tools, (ModulePanel*) &monitor, &meter })
            {
                stage.addAndMakeVisible (item);
                for (auto skin : { SkinId::glass, SkinId::purikura, SkinId::flipPhone, SkinId::airPop })
                {
                    applySkin (skin);
                    composited &= ! item->isOpaque();
                    auto retained = background.createCopy();
                    int step = 0;
                    juce::Image first;
                    for (auto target : { Rect (10, 9, 384, 240), Rect (28, 27, 384, 240),
                                         Rect (69, 53, 165, 95), Rect (57, 49, 164, 95),
                                         Rect (52, 37, 165, 94), Rect (15, 19, 120, 96),
                                         Rect (34, 23, 280, 180) })
                    {
                        const auto dirty = item->getBounds().getUnion (target);
                        if (step == 2) beginInteractiveWindowResize();
                        if (step == 5) endInteractiveWindowResize();
                        item->setBounds (target);
                        {
                            juce::Graphics g (retained);
                            g.reduceClipRegion (dirty);
                            stage.paintEntireComponent (g, true);
                        }
                        if (doDump)
                            savePng (retained, dumpDir.getChildFile ("corners-" + juce::String ((int) skin) + "-"
                                + juce::String ((int) item->getModuleType()) + "-" + juce::String (step) + ".png"));
                        for (int x : {target.getX(), target.getRight() - 1})
                            for (int y : {target.getY(), target.getBottom() - 1})
                                composited &= retained.getPixelAt (x, y) == background.getPixelAt (x, y);
                        juce::Image alone (juce::Image::ARGB, target.getWidth(), target.getHeight(), true, juce::SoftwareImageType {});
                        { juce::Graphics g (alone); item->paintEntireComponent (g, true); }
                        if (step == 0) first = alone;
                        for (int y = 0; y < 6; ++y)
                            for (int x = 0; x < 6; ++x)
                            {
                                const auto a = alone.getPixelAt (x, y).getAlpha();
                                const auto b = first.getPixelAt (x, y).getAlpha();
                                if (x + y < 2) rounded &= a == 0;
                                if (skin != SkinId::glass) rounded &= (a > 127) == (b > 127);
                                if (x < 2 && y < 2)
                                    for (int px : {x, alone.getWidth() - 1 - x})
                                        for (int py : {y, alone.getHeight() - 1 - y})
                                            rounded &= alone.getPixelAt (px, py).isTransparent();
                            }
                        ++step;
                    }
                    item->setMeterOnlyMode (true);
                    focus &= item->isOpaque() && item->getContentBounds() == item->getLocalBounds();
                    item->setMeterOnlyMode (false);
                    focus &= ! item->isOpaque();
                }
                applySkin (SkinId::pinkXP);
                focus &= item->isOpaque();
                stage.removeChildComponent (item);
            }
            for (float scale : { .75f, 1.0f, 1.3f })
            {
                setUiScale (scale);
                for (auto size : { Rect (120, 96), Rect (164, 94), Rect (165, 95), Rect (384, 240), Rect (640, 120) })
                {
                    meter.setBounds (size);
                    for (const auto& skin : getAllSkins())
                    for (int v = 0; v < (skin.id == SkinId::pinkXP || skin.id == SkinId::chrome ? 2 : 1); ++v)
                    {
                        applySkinVariant (skin.id, v);
                        const auto title = size.reduced (2).withHeight (meterTitleHeight());
                        const auto plot = size.reduced (2).withTrimmedTop (meterTitleHeight() + 1);
                        consistent &= meter.getTitleBarBoundsForTest() == title && meter.getContentBounds() == plot;
                    }
                }
            }
            setUiScale (1.0f);
            applySkin (SkinId::pinkXP);
            check (composited, "T3.1g1 Tool, monitor and meter corners expose the live sibling throughout a move");
            check (rounded, "T3.1g2 Round module corner profiles stay fixed across compact breakpoints");
            check (focus, "T3.1g3 Framed vs meter-only mode restores the correct occlusion after a theme switch");
            check (consistent, "T3.1g4 All skins share identical title and plot rectangles across UI scales");

            // An opaque child draws after paintContent, just like the tool
            // pages. The LCD rim must contain it even on a partial repaint.
            struct FlatScreen final : juce::Component
            {
                void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::magenta); }
            } screen;
            applySkin (SkinId::flipPhone);
            meter.addAndMakeVisible (screen);
            screen.setOpaque (true);
            bool bezel = true;
            for (float scale : { .75f, 1.f, 1.3f })
            {
                setUiScale (scale);
                for (auto size : { Rect (164, 94), Rect (165, 95), Rect (384, 240) })
                {
                    meter.setBounds (size);
                    const auto plot = meter.getContentBounds();
                    screen.setBounds (plot);
                    const auto paint = [&] (Rect dirty)
                    {
                        juce::Image img (juce::Image::ARGB, size.getWidth(), size.getHeight(), true,
                                         juce::SoftwareImageType {});
                        juce::Graphics g (img);
                        g.reduceClipRegion (dirty);
                        meter.paintEntireComponent (g, true);
                        return img;
                    };
                    const auto all = paint (size);
                    bezel &= all.getPixelAt (plot.getCentreX(), plot.getCentreY()) == juce::Colours::magenta;
                    for (const bool left : { true, false })
                        for (const bool top : { true, false })
                        {
                            const auto x = left ? plot.getX() : plot.getRight() - 1;
                            const auto y = top ? plot.getY() : plot.getBottom() - 1;
                            const auto sample = all.getPixelAt (x + (left ? 2 : -2), y + (top ? 2 : -2));
                            bezel &= sample.isOpaque() && sample != juce::Colours::magenta
                                  && all.getPixelAt (x + (left ? 7 : -7), y + (top ? 7 : -7)) == juce::Colours::magenta;
                            const auto dirty = Rect (x - 12, y - 12, 25, 25).getIntersection (size);
                            // JUCE may round a clipped gradient one RGB step
                            // differently. Alpha must still match at every pixel.
                            const auto partial = paint (dirty);
                            const auto checkArea = dirty.getIntersection (plot);
                            for (int row = checkArea.getY(); row < checkArea.getBottom(); ++row)
                                for (int col = checkArea.getX(); col < checkArea.getRight(); ++col)
                                {
                                    const auto a = all.getPixelAt (col, row);
                                    const auto b = partial.getPixelAt (col, row);
                                    bezel &= a.getAlpha() == b.getAlpha()
                                          && std::abs (a.getRed()   - b.getRed())   <= 1
                                          && std::abs (a.getGreen() - b.getGreen()) <= 1
                                          && std::abs (a.getBlue()  - b.getBlue())  <= 1;
                                }
                        }
                }
            }
            meter.setMeterOnlyMode (true);
            screen.setBounds (meter.getContentBounds());
            const auto bare = paintOffscreen (meter, meter.getWidth(), meter.getHeight(), juce::Colours::transparentBlack);
            bezel &= bare.getPixelAt (0, 0) == juce::Colours::magenta;
            meter.removeChildComponent (&screen);
            meter.setMeterOnlyMode (false);
            setUiScale (1.f);
            applySkin (SkinId::pinkXP);
            check (bezel, "T3.1g5 Phone LCD rounds all four opaque child corners and preserves partial paints and bare mode");

            ModuleControlDrawer drawer (meter);
            bool drawerCorners = drawer.isOpaque();
            for (auto skin : { SkinId::purikura, SkinId::glass, SkinId::flipPhone, SkinId::airPop })
            {
                applySkin (skin);
                drawerCorners &= ! drawer.isOpaque();
                for (float density : { .75f, 1.f, 1.3f })
                {
                    setUiScale (density);
                    const auto shot = paintOffscreen (drawer, 320, 246, juce::Colours::transparentBlack);
                    for (int x : {0, 319})
                        for (int y : {0, 245})
                            drawerCorners &= shot.getPixelAt (x, y).isTransparent();
                    drawerCorners &= ! shot.getPixelAt (160, 123).isTransparent();
                }
                setUiScale (1.f);
                applySkin (SkinId::pinkXP);
                drawerCorners &= drawer.isOpaque();
            }
            check (drawerCorners, "T3.1g9 Reused drawers restore opacity and expose all four rounded corners");

        }

        // Each visible variant has to keep action, check, focus and disabled
        // states distinct when the palette is overridden independently.
        {
            using namespace PinkXP;
            using namespace PinkXP::Millennium;
            using Rect = juce::Rectangle<int>;
            const auto previous = getCurrentSkin();
            const int pixel = getSkinVariant (SkinId::pinkXP);
            const int metal = getSkinVariant (SkinId::chrome);
            const auto previousColour = getCurrentThemeId();
            const auto scale = uiScale();
            int finishes = 0;
            bool actions = true, controls = true, clipped = true;
            for (const auto& skin : getAllSkins())
            {
                const bool variants = skin.id == SkinId::pinkXP || skin.id == SkinId::chrome;
                for (int v = 0; v <= (int) variants; ++v)
                {
                    restoreSkin (skin.id, v, v);
                    ++finishes;
                    for (auto palette : { ThemeId::voidGrey, ThemeId::paperGrey })
                    {
                        applyTheme (palette);
                        const auto render = [] (auto paint)
                        {
                            juce::Image image (juce::Image::ARGB, 192, 64, true, juce::SoftwareImageType {});
                            juce::Graphics g (image);
                            paint (g);
                            return image;
                        };
                        const Rect row (0, 0, 160, 22);
                        auto menu = [&] (bool action, bool on)
                        {
                            auto icon = action ? menuGlyph (Glyph::settings) : nullptr;
                            return render ([&] (juce::Graphics& g)
                            {
                                getPinkXPLookAndFeel().drawPopupMenuItem (g, row, false, true, true,
                                    on, true, "Settings", {}, icon.get(), nullptr);
                            });
                        };
                        const auto item = menu (true, false);
                        actions &= countDifferentPixels (item, menu (false, false), row.withWidth (22)) >= 4;
                        actions &= countDifferentPixels (item, menu (true, true), row.withWidth (22)) >= 4;
                        const auto state = [&] (bool on, bool interactive)
                        {
                            return render ([&] (juce::Graphics& g)
                            {
                                y2k::ui::devicePanel::checkBox (g, {2, 2, 16, 16}, on, false, false, interactive);
                                y2k::ui::devicePanel::editorRim (g, {24, 1, 128, 20}, content, on);
                            });
                        };
                        const auto checked = state (true, true);
                        const auto off = state (false, true);
                        controls &= countDifferentPixels (checked, off, row.withWidth (20)) >= 4;
                        controls &= countDifferentPixels (checked, state (true, false), row.withWidth (20)) >= 4;
                        controls &= countDifferentPixels (checked, off, row.withTrimmedLeft (22)) >= 4;

                        setUiScale (1.3f);
                        const Rect plot (10, 6, 156, 50);
                        const auto ruler = [&] (const juce::String& suffix)
                        {
                            return render ([&] (juce::Graphics& g)
                            {
                                drawHoverRuler (g, plot, plot.getCentre(), "12345.67 Hz  -123.4 dBFS  " + suffix);
                            });
                        };
                        const auto low = ruler ("C1");
                        clipped &= countDifferentPixels (low, ruler ("F9"), plot) > 0;
                        const auto empty = render ([] (juce::Graphics&) {});
                        clipped &= countDifferentPixels (empty, low, low.getBounds()) == countDifferentPixels (empty, low, plot);
                        setUiScale (scale);
                    }
                }
            }
            restoreSkin (previous, pixel, metal);
            applyTheme (previousColour);
            check (finishes == 18 && actions, "T3.1g6 Every menu exposes its action, with a check taking priority");
            check (controls, "T3.1g7 Focus, disabled and checked states survive light and dark overrides");
            check (clipped, "T3.1g8 Narrow hover rulers preserve the final note and stay in the plot");
        }

        // Pin state is persistent. Hover and mouse-down must not impersonate a latch.
        {
            const juce::Rectangle<int> bounds (0, 0, 20, 18);
            const auto pin = [bounds] (bool on, bool over, bool down)
            {
                juce::Image img (juce::Image::RGB, bounds.getWidth(), bounds.getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics g (img);
                g.fillAll (PinkXP::face);
                if (PinkXP::Liquid::enabled())
                    PinkXP::Liquid::drawAction (g, { bounds, PinkXP::Liquid::Glyph::pin, over, down, on });
                else
                    PinkXP::drawTitleBarIconButton (g, bounds, "*", over, down, on, 14.f, -1, -2);
                return img;
            };
            const auto distinct = [bounds] (const juce::Image& a, const juce::Image& b)
            {
                return countDifferentPixels (a, b, bounds) > 16;
            };
            bool hoverOk = true, pressOk = true;
            for (auto theme : { PinkXP::ThemeId::blackPink, PinkXP::ThemeId::paperGrey })
            {
                for (const auto& info : PinkXP::getAllSkins())
                {
                    applyStyle ("zh-CN", theme, info.id);
                    const auto offHover = pin (false, true, false);
                    const auto onHover = pin (true, true, false);
                    hoverOk &= distinct (offHover, onHover) && distinct (offHover, pin (true, false, false));
                    if (PinkXP::Liquid::enabled())
                    {
                        const auto offDown = pin (false, true, true);
                        const auto onDown = pin (true, true, true);
                        pressOk &= distinct (offDown, onDown) && distinct (offHover, offDown)
                                && distinct (onHover, onDown) && distinct (onHover, pin (true, false, false))
                                && distinct (offHover, pin (false, false, false));
                    }
                }
            }
            check (hoverOk, "T3.1h Pin hover preserves the latch on all skins, dark and light");
            check (pressOk, "T3.1i Liquid Glass pin has separate idle, hover and press feedback");
            PinkXP::applySkin (PinkXP::skinFromInt (3));
            check (PinkXP::getCurrentSkin() == PinkXP::SkinId::glass
                   && y2k::ui::skinMenu::currentName() == juce::String::fromUTF8 ("液态玻璃"),
                   "T3.1j Liquid Glass retains saved skin ID 3 and has the new Chinese name");
        }

        {
            using namespace PinkXP;
            applyStyle ("zh-CN", ThemeId::cyberLilac, SkinId::glass);
            const auto savedVis = getBackdropVisibility();
            ModulePanel panel (ModuleType::spectrum);
            VuMeterModule meter (proc.getAnalyserHub());
            const auto normalMeter = paintOffscreen (meter, 384, 240, juce::Colours::transparentBlack);
            panel.setSize (384, 240);
            const auto title = panel.getTitleBarBoundsForTest();
            const auto contentArea = panel.getContentBounds();
            bool optics = true, mask = true, key = true;
            for (auto mode : { BackdropMode::normal, BackdropMode::transparent, BackdropMode::transparentClickThrough })
            {
                applyBackdropMode (mode);
                optics &= Liquid::enabled() && panel.getContentBounds() == contentArea
                    && panel.getTitleBarBoundsForTest() == title && ! getSkinTokens().hasCanvasFx();
                if (mode != BackdropMode::normal)
                {
                    BackdropVisibility vis {};
                    setBackdropVisibility (vis);
                    const auto hidden = paintOffscreen (panel, 384, 240, juce::Colours::transparentBlack);
                    vis.moduleChrome = true;
                    setBackdropVisibility (vis);
                    const auto shown = paintOffscreen (panel, 384, 240, juce::Colours::transparentBlack);
                    mask &= getSkinTokens().isChromaKey && shouldHideModuleBackplate()
                        && shown.getPixelAt (192, 120).isTransparent();
                    if (mode == BackdropMode::transparentClickThrough)
                        mask &= hidden.getPixelAt (192, title.getCentreY()).isTransparent()
                            && countDifferentPixels (hidden, shown, title) > 1000;
                    vis.moduleBackplate = vis.moduleGuides = true;
                    setBackdropVisibility (vis);
                    const auto retained = paintOffscreen (meter, 384, 240, juce::Colours::transparentBlack);
                    optics &= Liquid::keepsBackplate()
                        && countDifferentPixels (normalMeter, retained, contentArea) < contentArea.getWidth() * 6;
                }
                for (int d : { 22, 77, 176 })
                {
                    const juce::Rectangle<int> square (2, 2, d, d);
                    const auto paintKey = [square, d] (bool taking, float pressure)
                    {
                        juce::Image img (juce::Image::ARGB, d + 4, d + 4, true, juce::SoftwareImageType {});
                        juce::Graphics g (img);
                        Liquid::drawRecordKey (g, square, taking, pressure);
                        return img;
                    };
                    const auto idle = paintKey (false, 0.f);
                    const auto active = paintKey (true, 0.f);
                    key &= countDifferentPixels (idle, active, square) > d * d / 5;
                    for (bool taking : { false, true })
                    {
                        const auto& rest = taking ? active : idle;
                        const auto down = paintKey (taking, 1.f);
                        key &= countDifferentPixels (down, rest, square) > d * d / 6;
                        for (auto* img : { &down, &rest })
                        {
                            juce::RectangleList<int> maskArea;
                            img->createSolidAreaMask (maskArea, 0.5f);
                            const auto box = maskArea.getBounds();
                            key &= box.getCentre() == square.getCentre() && square.contains (box);
                        }
                    }
                }
            }
            applyBackdropMode (BackdropMode::greenScreen);
            check (optics && ! Liquid::enabled() && getSkinTokens().isChromaKey,
                   "T3.1k Glass keeps its geometry and material in both alpha modes, leaving green-screen keyed");
            check (mask, "T3.1l Click-through glass respects independent chrome and backdrop visibility");
            check (key, "T3.1m Glass record, press and stop have distinct pixels at fixed centres and three sizes");
            applyBackdropMode (BackdropMode::normal);
            setBackdropVisibility (savedVis);
        }

        // Styling a new tile used to seed a one-column texture before its first
        // setBounds(), which was then stretched across the entire waveform.
        {
            WaveformModule history (proc.getAnalyserHub());
            PinkXP::beginInteractiveWindowResize();
            history.setThemeExclusive (true);
            history.setSize (640, 160);
            const float seconds = history.getDisplaySeconds();
            history.setSize (800, 160);
            PinkXP::endInteractiveWindowResize();
            const bool reused = history.getDisplaySeconds() == seconds;
            history.setSize (0, 0);
            const bool collapsed = history.getDisplaySeconds() == seconds;
            history.setSize (800, 160);
            check (seconds > 4.f && reused && collapsed && history.getDisplaySeconds() > seconds,
                   "T3.1n New themed history allocates at full width and only defers a usable resize");
        }

        // Exhaustive audit of ALL standard built-in presets in buildPresetAccordionState()
        applyStyle ("zh-CN", PinkXP::ThemeId::starlight, PinkXP::SkinId::crt);
        const auto accState = ws->buildPresetAccordionState();
        bool visited[102] {};
        int tested = 0;
        bool benchOk = false;
        static constexpr int lastType = (int) ModuleType::stereoSpeakers;
        bool themedTypes[lastType + 1] {};
        bool allInOneOk = false;
        juce::String styleErrors;
        juce::String geometryErrors;
        double captureClock = juce::Time::getMillisecondCounterHiRes() * .001;
        const bool previouslyVisible = ed->isVisible();
        if (shotPath.isNotEmpty())
        {
            ed->setVisible (true); // headless, but onFrame skips hidden ancestors
            proc.getAnalyserHub().startFrameDispatcher (60);
        }
        auto audit = [&] (const y2k::ui::PresetAccordionItem& item)
        {
            if (item.id <= 0 || item.id > 101 || visited[item.id]) return;
            visited[item.id] = true;
            ++tested;
            const auto canvas = ws->getCanvasArea();
            bool types[lastType + 1] {};
            using Layout = ModuleWorkspace::LayoutPreset;
            const auto layout = (Layout) item.id;
            if ((layout == Layout::squareAlbumCoverMv && canvas.getWidth() != canvas.getHeight())
                || (layout == Layout::youtubeTypeBeatMv && canvas.getWidth() * 9 != canvas.getHeight() * 16))
                geometryErrors << item.id << " wrong capture ratio " << canvas.toString() << " ";
            int exclusive = 0;
            int needleChannels = 0;
            int scopes = 0, scopeModes = 0;
            for (int mi = 0; mi < ws->getNumModules(); ++mi)
            {
                auto* m = ws->getModule (mi);
                if (m == nullptr) continue;
                const auto kind = m->getModuleType();
                if (kind == ModuleType::virtuPet) continue;
                if ((int) kind > 0 && (int) kind <= lastType)
                {
                    types[(int) kind] = true;
                    if (m->isThemeExclusive())
                    {
                        ++exclusive;
                        themedTypes[(int) kind] = true;
                    }
                }
                if (kind == ModuleType::vuMeter && ! m->isThemeExclusive() && m->getParamValue ("meterType") == 0)
                {
                    if (m->getParamValue ("channels") == 2) needleChannels |= 1;
                    if (m->getParamValue ("channels") == 3) needleChannels |= 2;
                }
                if (kind == ModuleType::spectrogram && m->isThemeExclusive() && m->getParamValue ("contourMode") != 0)
                    styleErrors << item.id << " forced contours; ";
                if (kind == ModuleType::oscilloscope)
                {
                    const int mode = juce::roundToInt (m->getParamValue ("displayMode"));
                    if (mode >= 0 && mode < 3) scopeModes |= 1 << mode;
                    ++scopes;
                }
                const auto b = m->getBounds();
                if (b.isEmpty() || ! canvas.contains (b))
                    geometryErrors << item.id << "/" << mi << " outside " << b.toString() << " ";
                for (int j = 0; j < mi; ++j)
                    if (auto* peer = ws->getModule (j); peer && peer->getModuleType() != ModuleType::virtuPet
                        && b.intersects (peer->getBounds()))
                        geometryErrors << item.id << "/" << j << "+" << mi << " "
                                       << peer->getBounds().toString() << " vs " << b.toString() << "  ";
            }
            if (layout == Layout::fullModuleTestBench || layout == Layout::fullAllInOne)
            {
                bool complete = item.formFactorTag == "FULL"
                             && (int) item.wireframeTiles.size() == ws->getNumModules();
                for (int i = 1; i <= lastType; ++i)
                    if (! isRetiredModuleType ((ModuleType) i) && (ModuleType) i != ModuleType::virtuPet)
                        complete &= types[i];
                if (layout == Layout::fullModuleTestBench)
                    benchOk = complete && scopes == 3 && scopeModes == 7 && ws->getNumModules() == 25;
                else
                    allInOneOk = complete && ws->getNumModules() == 23;
            }
            if (exclusive != 0
                || item.searchKeywords.containsIgnoreCase ("theme exclusive")
                || (layout == Layout::dualVuShowcase && needleChannels != 3)
                || (layout == Layout::liquidChromeMastering && ! types[(int) ModuleType::liquidChrome])
                || (layout == Layout::hiFiRackStack && ! types[(int) ModuleType::stereoSpeakers]))
                styleErrors << item.id << " wrong style, unexpected exclusive, or missing module; ";
            if (shotPath.isNotEmpty())
            {
                primeLayoutCapture (proc.getAnalyserHub(), *ws, captureClock);
                auto index = juce::File (shotPath).getChildFile ("layouts.tsv");
                if (tested == 1) index.replaceWithText ("id\tname\tmodules\texclusive\n");
                index.appendText (juce::String (item.id) + "\t" + item.label + "\t"
                                  + juce::String (ws->getNumModules()) + "\t" + juce::String (exclusive) + "\n");
                ws->setHideRestoreBannerForCapture (true);
                dumpImage (ed->createComponentSnapshot (ed->getLocalBounds()), "layout-" + juce::String (item.id));
                ws->setHideRestoreBannerForCapture (false);
            }
        };
        const auto previewStyle = [&] (int id)
        {
            if (shotPath.isEmpty()) return;
            using S = PinkXP::SkinId;
            const S skins[] { S::pixelClassic, S::pinkXP, S::pinkXP, S::chrome, S::chrome, S::modern,
                              S::glass, S::neon, S::crt, S::blueberryMD, S::midnightVCD, S::dolphinDeck,
                              S::purikura, S::basementRave, S::flipPhone, S::airPop, S::miniDV, S::redline };
            int index = (id + 5) % 18;
            switch (id)
            {
                case 37: case 48: index = 8; break;
                case 46: index = 4; break;
                case 50: index = 1; break;
                case 47: case 85: index = 7; break;
                case 38: case 53: case 59: index = 5; break;
                case 42: case 20: index = 11; break;
                case 57: case 54: index = 3; break;
                case 72: index = 9; break;
                default: break;
            }
            PinkXP::applySkinVariant (skins[index], index == 2 || index == 4 ? 1 : 0);
            PinkXP::applyMatchingSkinPalette();
        };
        int totalStandardPresets = 0;
        int failedPresets = 0;
        juce::String firstFailDetail;

        for (const auto& grp : accState.groups)
        {
            for (const auto& item : grp.items)
            {
                ++totalStandardPresets;
                previewStyle (item.id);
                const auto expectedTheme = PinkXP::getCurrentThemeId();
                const auto expectedSkin = PinkXP::getCurrentSkin();
                ws->onLayoutPresetChanged ((ModuleWorkspace::LayoutPreset) item.id);
                audit (item);
                const bool hasModules = (ws->getNumModules() > 0);
                bool hasPet = false;
                for (int mi = 0; mi < ws->getNumModules(); ++mi)
                    if (auto* m = ws->getModule (mi); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
                        hasPet = true;

                const bool preservedStyle = (PinkXP::getCurrentThemeId() == expectedTheme)
                                         && (PinkXP::getCurrentSkin() == expectedSkin)
                                         && (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal);
                if (! hasModules || hasPet || ! preservedStyle)
                {
                    ++failedPresets;
                    if (firstFailDetail.isEmpty())
                        firstFailDetail = "id=" + juce::String (item.id) + " mods=" + juce::String (ws->getNumModules())
                                        + " pet=" + juce::String (hasPet ? 1 : 0)
                                        + " styleOk=" + juce::String (preservedStyle ? 1 : 0);
                }
            }
        }

        // Include the context-specific bar and sidebar menus as well.
        for (int edge : { 0, 2 })
        {
            ws->setStickActive (true, edge);
            const auto stick = ws->buildPresetAccordionState();
            for (const auto& group : stick.groups)
                for (const auto& item : group.items)
                    if (item.id > 0 && item.id <= 101 && ! visited[item.id])
                    {
                        previewStyle (item.id);
                        ws->onLayoutPresetChanged ((ModuleWorkspace::LayoutPreset) item.id);
                        audit (item);
                    }
        }
        ws->setStickActive (false);
        if (shotPath.isNotEmpty())
        {
            ed->setVisible (previouslyVisible);
            applyStyle ("zh-CN", PinkXP::ThemeId::starlight, PinkXP::SkinId::crt);
        }
        check (tested == 101 && geometryErrors.isEmpty(),
               "T3.2a All 101 built-in presets fit without overlapping or off-canvas modules",
               "tested=" + juce::String (tested) + " " + geometryErrors.substring (0, 1200));
        check (benchOk, "T3.2b Module Test Bench includes 23 dockable module types and three different oscilloscopes");
        bool anyThemed = false;
        for (int i = 1; i <= lastType; ++i)
            anyThemed |= themedTypes[i];
        if (anyThemed)
            styleErrors << "Built-in presets must not enable Theme exclusive; ";
        check (allInOneOk && styleErrors.isEmpty(),
               "T3.2c All-in-One covers all 23 dockable modules and all built-in presets keep Theme exclusive off",
               styleErrors);

        // Verify search finds new doubled presets
        auto countSearchMatches = [&] (const char* q)
        {
            popDark->setSearchQueryText (q);
            int hits = 0;
            for (const auto& r : popDark->getState().buildVisibleRows())
                if (r.kind == y2k::ui::PresetAccordionVisibleRow::Kind::presetItem)
                    ++hits;
            return hits;
        };
        const bool searchLofiOk   = (countSearchMatches ("Lo-Fi") >= 2);
        const bool searchVtuberOk = (countSearchMatches ("VTuber") >= 1);

        check (totalStandardPresets == 85 && failedPresets == 0 && searchLofiOk && searchVtuberOk
               && (int) ModuleWorkspace::LayoutPreset::stickSideVisuals == 100
               && ws->isPresetRestoreBannerVisible(),
               "T3.2 Exhaustive audit of ALL built-in layout presets (85 standard + 16 Stick = 101 IDs, Layout-ONLY, 0 Pet, search & restore)",
               "standardCount=" + juce::String (totalStandardPresets) + " failed=" + juce::String (failedPresets)
               + (firstFailDetail.isNotEmpty() ? (" " + firstFailDetail) : juce::String()));
    }

    // ========================================================================
    // Quick commands replace only the canvas and commit a single undo step.
    {
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
        const auto shotPath = juce::SystemStats::getEnvironmentVariable ("Y2KM_LAYOUT_SCREENSHOTS", {});
        const auto state = ws->buildPresetAccordionState();
        using Icon = y2k::ui::PresetAccordionIcon;
        const auto enabled = [] (const auto& st, Icon icon)
        {
            for (const auto& u : st.utilityItems) if (u.icon == icon) return u.enabled;
            return false;
        };
        check (enabled (state, Icon::fillCanvas) && enabled (state, Icon::clearCanvas),
               "T3.3 Canvas commands available on the normal desk");
        juce::Random rng (390);
        ws->resetUndoHistory();
        const int initial = ws->getNumModules();
        ws->setLayoutLocked (true);
        const auto locked = ws->buildPresetAccordionState();
        check (! enabled (locked, Icon::fillCanvas) && ! enabled (locked, Icon::clearCanvas)
               && ! ws->replaceCanvasModules (true, rng) && ! ws->replaceCanvasModules (false, rng)
               && ws->getNumModules() == initial, "T3.4 Layout lock protects both commands");
        ws->setLayoutLocked (false);
        check (ws->replaceCanvasModules (false, rng) && ws->getNumModules() == 0
               && ! enabled (ws->buildPresetAccordionState(), Icon::clearCanvas)
               && ws->isPresetRestoreBannerVisible()
               && ws->getUndoDepth() == 1 && ws->undo() && ws->getNumModules() == initial
               && ws->redo() && ws->getNumModules() == 0 && ws->undo(),
               "T3.5 Clear / undo / redo / undo");
        const bool wasVisible = ed->isVisible();
        if (shotPath.isNotEmpty()) ed->setVisible (true);
        double clock = juce::Time::getMillisecondCounterHiRes() * .001;
        bool correct = true;
        std::set<int> seen;
        const juce::Point<int> sizes[] { {1120, 680}, {731, 479}, {1543, 214}, {366, 960},
                                         {1920, 1080}, {1281, 719}, {632, 608}, {968, 560} };
        for (int i = 0; i < 24; ++i)
        {
            const auto size = sizes[i % 8];
            ed->prepareConstrainerForWindowRestore (size.x, size.y);
            ed->setSize (size.x, size.y);
            ed->resized();
            ws->resetUndoHistory();
            const int count = ws->getNumModules();
            const auto canvas = ws->getCanvasArea();
            bool ok = ws->replaceCanvasModules (true, rng);
            std::set<int> types;
            int covered = 0, exclusive = 0;
            for (int n = 0; n < ws->getNumModules(); ++n)
            {
                const auto* m = ws->getModule (n);
                const auto b = m->getBounds();
                seen.insert ((int) m->getModuleType());
                ok &= types.insert ((int) m->getModuleType()).second && canvas.contains (b);
                for (int j = 0; j < n; ++j)
                    ok &= ! b.intersects (ws->getModule (j)->getBounds());
                covered += b.getWidth() * b.getHeight();
                if (m->isThemeExclusive()) ++exclusive;
            }
            ok &= covered == canvas.getWidth() * canvas.getHeight() && exclusive == 0;
            if (shotPath.isNotEmpty() && i < 8)
            {
                ws->setHideRestoreBannerForCapture (true);
                primeLayoutCapture (proc.getAnalyserHub(), *ws, clock);
                savePng (ed->createComponentSnapshot (ed->getLocalBounds()),
                         juce::File (shotPath).getChildFile ("random-" + juce::String (i) + ".png"));
                ws->setHideRestoreBannerForCapture (false);
            }
            const int fillCount = ws->getNumModules();
            if (i == 0)
            {
                const auto menu = ws->buildPresetAccordionState();
                bool foundUndo = false;
                for (const auto& u : menu.utilityItems)
                    foundUndo |= u.enabled && u.icon == Icon::restorePrevious && u.label.contains (y2k::tr ("Random Fill"));
                ok &= foundUndo;
            }
            ok &= ws->getUndoDepth() == 1 && ws->undo() && ws->getNumModules() == count
                  && ws->redo() && ws->getNumModules() == fillCount;
            if (! ok) std::cerr << "Fill failure at " << i << " " << canvas.toString() << " count=" << fillCount
                                << " covered=" << covered << " exclusive=" << exclusive << "\n";
            correct &= ok;
        }
        check (correct && seen.size() >= 15, "T3.6 Random fill is diverse, exact, nonoverlapping and reversible",
               "types=" + juce::String ((int) seen.size()));
        if (shotPath.isNotEmpty())
        {
            ed->setVisible (wasVisible);
            auto expanded = state;
            expanded.toggleGroup (0);
            y2k::ui::PresetAccordionPopup menu (expanded, [] (int) {});
            const auto ideal = menu.computeIdealSize();
            savePng (paintOffscreen (menu, ideal.x, ideal.y, PinkXP::face),
                     juce::File (shotPath).getChildFile ("preset-menu.png"));
        }
        ws->resetUndoHistory();
    }

    // T4: Overlay Visible Elements 6-Checkbox Matrix (Predicates + Pixel Diff)
    // ========================================================================
    {
        applyStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
        ed->prepareConstrainerForWindowRestore (1120, 680);
        ed->setBounds (0, 0, 1120, 680);
        ed->resized();

        PinkXP::resetBackdropVisibility();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        const auto cleanTransparent = paintOffscreen (*ed, 1120, 680, juce::Colours::transparentBlack);

        PinkXP::BackdropVisibility vis {};
        vis.appTitleBar     = true;
        vis.bottomToolbar   = true;
        vis.moduleChrome    = true;
        vis.moduleBackplate = true;
        vis.moduleGuides    = true;
        PinkXP::setBackdropVisibility (vis);
        const auto customTransparent = paintOffscreen (*ed, 1120, 680, juce::Colours::transparentBlack);
        if (doDump)
            savePng (customTransparent, dumpDir.getChildFile ("04_overlay_visibility_checkboxes_transparent.png"));

        const int titleDiff = countDifferentPixels (cleanTransparent, customTransparent, { 0, 0, 1120, 28 });
        const int bodyDiff  = countDifferentPixels (cleanTransparent, customTransparent, { 20, 40, 1080, 560 });

        PinkXP::resetBackdropVisibility();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        check (titleDiff > 5000 && bodyDiff > 10000 && ! PinkXP::hasAnyBackdropVisibilityOverride(),
               "T4 Transparent Overlay 6-checkbox visibility visibly keeps/hides TitleBar, Toolbar, Module Chrome & Backplates",
               "titleDiff=" + juce::String (titleDiff) + " bodyDiff=" + juce::String (bodyDiff));
    }

    // ========================================================================
    // T5: Utility Module Quick-Switch Bar Toggle (Setting + Param Drawer + Pixels)
    // ========================================================================
    {
        applyStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        UtilityModule::setQuickSwitchBarEnabled (true);
        UtilityModule util;
        const auto shotOn = paintOffscreen (util, 320, 260, PinkXP::face);
        const bool tabOnOk = ! util.getToolTabBarBounds().isEmpty();

        UtilityModule::setQuickSwitchBarEnabled (false);
        const auto shotOff = paintOffscreen (util, 320, 260, PinkXP::face);
        const bool tabOffOk = util.getToolTabBarBounds().isEmpty();

        std::vector<ParamDef> defs;
        util.buildParamDefs (defs);
        bool hasParam = false;
        for (const auto& d : defs)
            if (d.id == "showQuickTabs")
                hasParam = true;

        util.setParamValue ("showQuickTabs", 1.0);
        util.resized();
        const bool restoredOk = UtilityModule::isQuickSwitchBarEnabled() && ! util.getToolTabBarBounds().isEmpty();

        if (doDump)
        {
            juce::Image sideBySide (juce::Image::ARGB, 650, 260, true, juce::SoftwareImageType {});
            juce::Graphics g (sideBySide);
            g.fillAll (PinkXP::face);
            g.drawImageAt (shotOn, 0, 0);
            g.drawImageAt (shotOff, 330, 0);
            savePng (sideBySide, dumpDir.getChildFile ("05_utility_quick_tabs_on_vs_off.png"));
        }

        const int tabDiff = countDifferentPixels (shotOn, shotOff, { 0, 0, 320, 80 });
        check (tabOnOk && tabOffOk && hasParam && restoredOk && tabDiff > 500,
               "T5 UtilityModule Quick Switch Bar toggle hides/shows top tab bar and syncs with Gear param",
               "diffPx=" + juce::String (tabDiff));
    }

    // ========================================================================
    // T6: Multi-Click Non-Sticking Language Dropdown Lifecycle + Full 8-Lang Audit
    // ========================================================================
    {
        auto verifyNonStickingCycles = [] (juce::ComboBox& box, const char* l1, const char* l2, const char* l3) -> bool
        {
            if (box.getNumItems() < 8 || box.isPopupActive())
                return false;
            const char* seq[] = { l1, l2, l3 };
            for (const char* code : seq)
            {
                box.showPopup();
                if (! box.isPopupActive())
                    return false;
                box.hidePopup();
                juce::PopupMenu::dismissAllActiveMenus();
                if (box.isPopupActive())
                    return false;
                const int idx = y2k::i18n::indexOfLanguage (code);
                if (idx < 0)
                    return false;
                box.setSelectedId (idx + 1, juce::sendNotificationSync);
                if (box.isPopupActive() || y2k::i18n::getCurrentLanguageCode() != code)
                    return false;
            }
            return true;
        };

        y2k::onboarding::OnboardingChooserContent chooser (true, true);
        chooser.setBounds (0, 0, 900, 560);
        chooser.resized();

        y2k::onboarding::OnboardingCoachOverlay coach;
        coach.setBounds (0, 0, 960, 620);
        coach.resized();
        coach.showStep (y2k::onboarding::getStepDescriptor (
            y2k::onboarding::Scenario::musicDesk, 0, true, false, PinkXP::BackdropMode::normal, false, false),
            { 60, 60, 320, 220 });

        y2k::obs::ObsGuideContent obs ({});
        obs.setBounds (0, 0, 668, 468);
        obs.resized();

        GlobalSettings settings (*ws, false, JucePlugin_VersionString);
        auto* language = settingsLanguage (settings);
        const bool cSettings = language != nullptr && verifyNonStickingCycles (*language, "ja-JP", "ko-KR", "ru-RU");
        const bool cChooser = verifyNonStickingCycles (chooser.getLanguageComboForTest(), "es-ES", "pt-BR", "zh-TW");
        const bool cCoach   = verifyNonStickingCycles (coach.getLanguageComboForTest(), "zh-CN", "ja-JP", "en");
        const bool cObs     = verifyNonStickingCycles (obs.getLanguageComboForTest(), "ko-KR", "zh-TW", "zh-CN");

        // Verify ALL 7 non-English language packs translate deep module/tooltip/pet/onboarding keys
        const char* nonEn[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "ru-RU", "es-ES", "pt-BR" };
        const char* deepKeys[] = {
            "Pick your desk in 5 seconds",
            "Overlay Visible Elements",
            "Show Utility Quick Switch Bar",
            "Export Video (MP4)...",
            "Lock Window Size (Prevent Resize & Keep Full FPS)",
            "Save Preset Locally",
            "Palette Studio",
            "Give Pixel Capsule (+HP Cure)",
            "Reset to Clean Overlay",
            "Module Title Bars & Controls"
        };
        int untranslated = 0;
        juce::String firstMiss;
        for (const char* code : nonEn)
        {
            y2k::i18n::setLanguage (code);
            for (const char* k : deepKeys)
            {
                const juce::String src (k);
                if (y2k::tr (src) == src)
                {
                    ++untranslated;
                    if (firstMiss.isEmpty())
                        firstMiss = juce::String (code) + ":" + src;
                }
            }
        }

        check (cSettings && cChooser && cCoach && cObs && untranslated == 0,
               "T6 All 4 language dropdowns pass 3-cycle non-sticking popup test & all 8 languages translate deep UI",
               "settings=" + juce::String (cSettings ? 1 : 0) + " ch=" + juce::String (cChooser ? 1 : 0)
               + " co=" + juce::String (cCoach ? 1 : 0) + " obs=" + juce::String (cObs ? 1 : 0)
               + (firstMiss.isNotEmpty() ? (" miss=" + firstMiss) : juce::String()));
    }

    // ========================================================================
    // T7: P11-A 19 Steam Achievements + Bug #2 60-120 Hz IPC Storm Anti-Latch
    // ========================================================================
    {
        gMockSteam = {};
        y2k::steam::detail::installBackend (&kMockSteamBackend);

        juce::PropertiesFile::Options opts;
        opts.applicationName     = "y2k_full_v37_ach_test";
        opts.filenameSuffix      = ".settings";
        opts.folderName          = "y2k_full_v37_ach_test_" + juce::String (juce::Time::currentTimeMillis());
        opts.storageFormat       = juce::PropertiesFile::storeAsXML;
        auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                           .getChildFile (opts.folderName + ".xml");
        tmpFile.deleteFile();
        {
            juce::PropertiesFile props (tmpFile, opts);
            y2k::ach::attach (props);

            // Simulate 200 consecutive 60Hz LUFS frames -> MUST unlock ACH_LOUDNESS_MASTER EXACTLY ONCE (not 200x!)
            for (int f = 0; f < 200; ++f)
                y2k::ach::reportShortTermLufs (-14.0f, 0.05);

            // Trigger every single P11 new achievement TWICE -> each MUST fire EXACTLY ONCE (in-memory latch!)
            for (int r = 0; r < 2; ++r)
            {
                y2k::ach::reportShareCardSaved();
                y2k::ach::reportVideoExported();
                y2k::ach::reportWinampUsed();
                y2k::ach::reportWinampSkinApplied();
                y2k::ach::reportPetHatched();
                y2k::ach::reportPetIntimacyLevel (9);
                y2k::ach::reportPetToyPlayed();
                y2k::ach::reportTrackCardEdited();
                y2k::ach::reportSkinSwitched (0);
                y2k::ach::reportSkinSwitched (1);
                y2k::ach::reportSkinSwitched (2);
                y2k::ach::reportBackdropSwitched (1);
                for (int pid = 52; pid <= 56; ++pid)
                    y2k::ach::reportLayoutPresetApplied (pid);
                y2k::ach::reportStickDockUsed();
            }
            y2k::ach::detach();
        }
        tmpFile.deleteFile();

        const int lufsCalls = gMockSteam.unlockCounts[y2k::ach::ids::loudnessMaster];
        const int shareCalls = gMockSteam.unlockCounts[y2k::ach::ids::shareCard];
        const int beatMvCalls = gMockSteam.unlockCounts[y2k::ach::ids::beatMv];
        const int petLv3Calls = gMockSteam.unlockCounts[y2k::ach::ids::petBondLv3];
        const int distinctUnlocked = (int) gMockSteam.unlockCounts.size();
        bool allOnce = true;
        for (const auto& kv : gMockSteam.unlockCounts)
            if (kv.second != 1)
                allOnce = false;

        check (y2k::ach::ids::kTotalAchievementCount == 19
               && lufsCalls == 1 && shareCalls == 1 && beatMvCalls == 1 && petLv3Calls == 1
               && distinctUnlocked == 13 && allOnce,
               "T7 P11-A 19 Steam achievements & Bug #2 anti-IPC-storm latch (200x LUFS -> exactly 1 IPC call)",
               "lufsCalls=" + juce::String (lufsCalls) + " distinct=" + juce::String (distinctUnlocked));
    }

    // ========================================================================
    // T8: Toys & Mini-Games menu options (41/42/43/44) each directly unlock
    //     ACH_PET_TOY_PLAY ("Toybox Jam" / 玩具箱合奏)
    // ========================================================================
    {
        bool allFourMenuIdsUnlock = true;
        juce::String failDetail;
        for (int menuId : { 41, 42, 43, 44 })
        {
            gMockSteam = {};
            y2k::steam::detail::installBackend (&kMockSteamBackend);

            juce::PropertiesFile::Options opts;
            opts.applicationName = "y2k_toybox_ach_test";
            opts.filenameSuffix  = ".settings";
            opts.folderName      = "y2k_toybox_ach_test_" + juce::String (menuId)
                                 + "_" + juce::String (juce::Time::currentTimeMillis());
            opts.storageFormat   = juce::PropertiesFile::storeAsXML;
            auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile (opts.folderName + ".xml");
            tmpFile.deleteFile();
            {
                juce::PropertiesFile props (tmpFile, opts);
                y2k::ach::attach (props);

                VirtuPetModule pet;
                pet.setSize (320, 200);
                // Ensure option 43 also exercises active toy confiscation when a toy is present
                if (menuId == 43)
                {
                    // Reset mock after spawning so we specifically verify menuId 43 itself unlocks
                    pet.spawnDesktopToy (VirtuPetModule::DesktopToyKind::bouncyBall);
                    y2k::ach::detach();
                    gMockSteam = {};
                    y2k::ach::attach (props);
                }

                const bool handled = pet.dispatchToysMiniGameMenuAction (menuId);
                const int calls = gMockSteam.unlockCounts[y2k::ach::ids::petToyPlay];
                if (! handled || calls != 1)
                {
                    allFourMenuIdsUnlock = false;
                    failDetail << "menuId=" << menuId << "(handled=" << (handled ? 1 : 0)
                               << ",calls=" << calls << ") ";
                }
                y2k::ach::detach();
            }
            tmpFile.deleteFile();
        }

        check (allFourMenuIdsUnlock,
               "T8 Toys & Mini-Games menu items (41/42/43/44) each directly unlock ACH_PET_TOY_PLAY",
               failDetail);
    }

    // ========================================================================
    // T9: Offline Achievement Pending Backfill Queue (v3.7.1)
    //     · Steam build offline (no-Steam direct launch / Steam closed mid-run)
    //       persists earned achievements into steam.pendingAchievements;
    //     · Next online Steam launch automatically replays pending + legacy
    //       cumulative achievements, strips unknown IDs, and clears the key;
    //     · Non-Steam build never writes steam.pendingAchievements;
    //     · Transient unlock failure retries in sessionTick with bounded cap.
    // ========================================================================
    {
        juce::PropertiesFile::Options opts;
        opts.applicationName = "y2k_offline_ach_backfill_test";
        opts.filenameSuffix  = ".settings";
        opts.folderName      = "y2k_offline_ach_backfill_" + juce::String (juce::Time::currentTimeMillis());
        opts.storageFormat   = juce::PropertiesFile::storeAsXML;
        auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                           .getChildFile (opts.folderName + ".xml");
        tmpFile.deleteFile();

        // Phase 1: Offline Steam session #1
        gMockSteam = {};
        gMockSteam.available = false;
        y2k::steam::detail::installBackend (&kMockSteamBackend);
        {
            juce::PropertiesFile props (tmpFile, opts);
            y2k::ach::attach (props);

            y2k::ach::reportFirstBoot(); // Must NOT pollute pending queue
            y2k::ach::reportPetToyPlayed();
            y2k::ach::reportThemeSaved (1);
            y2k::ach::reportShareCardSaved();
            for (int f = 0; f < 200; ++f)
                y2k::ach::reportShortTermLufs (-14.0f, 0.05);
            for (int p = 0; p < 5; ++p)
                y2k::ach::reportMilkdropPreset ("preset_" + juce::String (p) + ".milk");
            y2k::ach::reportSkinSwitched (0);
            y2k::ach::reportSkinSwitched (1);
            y2k::ach::reportSkinSwitched (2);
            for (int pid = 10; pid < 15; ++pid)
                y2k::ach::reportLayoutPresetApplied (pid);

            y2k::ach::detach();
            props.saveIfNeeded();
        }
        const bool offlineZeroIpc = gMockSteam.unlockCounts.empty() && gMockSteam.unlockAttempts == 0;

        // Phase 2: Offline Steam session #2 with injected bogus/duplicate token + 1 more achievement
        //          + legacy v3.7.0 marathon runtime >= 10h (not in pending queue)
        juce::String pendingAfterOffline2;
        {
            juce::PropertiesFile props (tmpFile, opts);
            const auto existingPending = props.getValue ("steam.pendingAchievements");
            props.setValue ("steam.pendingAchievements",
                            existingPending + ",ACH_BOGUS_FAKE,ACH_PET_TOY_PLAY, ");
            props.setValue ("steam.runtimeSeconds", 36005);
            props.saveIfNeeded();

            y2k::ach::attach (props);
            y2k::ach::reportStickDockUsed();
            y2k::ach::detach();
            props.saveIfNeeded();
            pendingAfterOffline2 = props.getValue ("steam.pendingAchievements");
        }
        const bool sanitizedOffline = ! pendingAfterOffline2.contains ("ACH_BOGUS_FAKE")
                                   && ! pendingAfterOffline2.contains (y2k::ach::ids::firstBoot)
                                   && pendingAfterOffline2.contains (y2k::ach::ids::petToyPlay)
                                   && pendingAfterOffline2.contains (y2k::ach::ids::stickDock);

        // Phase 3: Online Steam launch -> auto-replays all 8 pending + 1 legacy marathon, clears key
        gMockSteam = {};
        gMockSteam.available = true;
        bool pendingClearedOnDisk = false;
        {
            juce::PropertiesFile props (tmpFile, opts);
            y2k::ach::attach (props);
            // Re-triggering an already replayed achievement in the same session must stay latched (calls == 1)
            y2k::ach::reportPetToyPlayed();
            pendingClearedOnDisk = ! props.containsKey ("steam.pendingAchievements");
            y2k::ach::detach();
            props.saveIfNeeded();
        }
        const bool allNineReplayedOnce =
            gMockSteam.unlockCounts[y2k::ach::ids::petToyPlay]      == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::paletteSmith]    == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::shareCard]       == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::loudnessMaster]  == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::milkdropDiver]   == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::skinExplorer]    == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::presetSwitcher]  == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::stickDock]       == 1
         && gMockSteam.unlockCounts[y2k::ach::ids::marathon]        == 1
         && gMockSteam.unlockCounts.size() == 9
         && gMockSteam.unlockCounts.count ("ACH_BOGUS_FAKE") == 0;
        tmpFile.deleteFile();

        // Phase 4: Non-Steam build (backend == nullptr) must NEVER write steam.pendingAchievements
        auto nonSteamFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile (opts.folderName + "_nonsteam.xml");
        nonSteamFile.deleteFile();
        y2k::steam::detail::installBackend (nullptr);
        bool nonSteamClean = false;
        {
            juce::PropertiesFile props (nonSteamFile, opts);
            y2k::ach::attach (props);
            y2k::ach::reportPetToyPlayed();
            y2k::ach::reportThemeSaved (1);
            y2k::ach::detach();
            props.saveIfNeeded();
            nonSteamClean = ! props.containsKey ("steam.pendingAchievements");
        }
        nonSteamFile.deleteFile();

        // Phase 5: Transient unlock failure -> sessionTick retry succeeds & caps retries at 3
        auto retryFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile (opts.folderName + "_retry.xml");
        retryFile.deleteFile();
        y2k::steam::detail::installBackend (&kMockSteamBackend);
        bool retryRecovered = false;
        bool retryCapped    = false;
        {
            gMockSteam = {};
            gMockSteam.available = true;
            gMockSteam.forceUnlockFail = true;
            juce::PropertiesFile props (retryFile, opts);
            props.setValue ("steam.pendingAchievements", y2k::ach::ids::beatMv);
            props.saveIfNeeded();

            y2k::ach::attach (props); // attempt #1 fails
            const int afterAttach = gMockSteam.unlockAttempts;
            y2k::ach::sessionTick (1.0); // < 2.0s -> no retry yet
            const int after1s = gMockSteam.unlockAttempts;
            gMockSteam.forceUnlockFail = false;
            y2k::ach::sessionTick (1.5); // total 2.5s >= 2.0s -> retry succeeds!
            retryRecovered = (afterAttach == 1 && after1s == 1
                              && gMockSteam.unlockCounts[y2k::ach::ids::beatMv] == 1
                              && ! props.containsKey ("steam.pendingAchievements"));
            y2k::ach::detach();
        }
        {
            gMockSteam = {};
            gMockSteam.available = true;
            gMockSteam.forceUnlockFail = true;
            juce::PropertiesFile props (retryFile, opts);
            props.setValue ("steam.pendingAchievements", y2k::ach::ids::capture);
            props.saveIfNeeded();

            y2k::ach::attach (props); // attempt #1
            for (int i = 0; i < 10; ++i)
                y2k::ach::sessionTick (2.5); // capped at 3 retries -> total 4 attempts
            retryCapped = (gMockSteam.unlockAttempts == 4
                           && gMockSteam.unlockCounts.empty()
                           && props.getValue ("steam.pendingAchievements") == y2k::ach::ids::capture);
            y2k::ach::detach();
        }
        retryFile.deleteFile();

        check (offlineZeroIpc && sanitizedOffline && allNineReplayedOnce
               && pendingClearedOnDisk && nonSteamClean && retryRecovered && retryCapped,
               "T9 Offline achievement backfill queue (offline persist -> sanitize -> online replay + legacy cumulative + non-Steam isolation + bounded retry)",
               "zeroIpc=" + juce::String (offlineZeroIpc ? 1 : 0)
               + " sanitize=" + juce::String (sanitizedOffline ? 1 : 0)
               + " replay9=" + juce::String (allNineReplayedOnce ? 1 : 0)
               + " cleared=" + juce::String (pendingClearedOnDisk ? 1 : 0)
               + " nonSteam=" + juce::String (nonSteamClean ? 1 : 0)
               + " retryOk=" + juce::String (retryRecovered ? 1 : 0)
               + " retryCap=" + juce::String (retryCapped ? 1 : 0));
    }

    // ========================================================================
    // T10: Total VirtuPet Layout Decoupling across ALL layout channels (v3.7.1)
    //      · DeskShortCode encode & legacy wire decode strip virtuPet
    //      · Workshop sanitizeLayout/Floating & parsePayloadXml strip virtuPet
    //      · Applying ShortCode / Workshop / Revert / Restore Pre-Preset /
    //        Local XML/.settings / 9:16 Presets / Ctrl+Z Undo NEVER adds or
    //        deletes or replaces an active VirtuPet!
    // ========================================================================
    {
        auto makePoisonedPackage = []()
        {
            y2k::preset::PresetPackage pkg;
            pkg.kind       = y2k::preset::PresetKind::layoutOnly;
            pkg.title      = "Poisoned Pet Test";
            pkg.refCanvasW = 1120;
            pkg.refCanvasH = 680;

            juce::ValueTree lay ("PBEQ_Layout");
            {
                juce::ValueTree m1 ("Module");
                m1.setProperty ("type", "spectrum", nullptr);
                m1.setProperty ("id", "1", nullptr);
                m1.setProperty ("x", 0, nullptr);
                m1.setProperty ("y", 0, nullptr);
                m1.setProperty ("w", 560, nullptr);
                m1.setProperty ("h", 680, nullptr);
                lay.appendChild (m1, nullptr);

                juce::ValueTree mPet ("Module");
                mPet.setProperty ("type", "virtuPet", nullptr);
                mPet.setProperty ("id", "2", nullptr);
                mPet.setProperty ("x", 600, nullptr);
                mPet.setProperty ("y", 100, nullptr);
                mPet.setProperty ("w", 160, nullptr);
                mPet.setProperty ("h", 160, nullptr);
                lay.appendChild (mPet, nullptr);

                juce::ValueTree m2 ("Module");
                m2.setProperty ("type", "loudness", nullptr);
                m2.setProperty ("id", "3", nullptr);
                m2.setProperty ("x", 560, nullptr);
                m2.setProperty ("y", 0, nullptr);
                m2.setProperty ("w", 560, nullptr);
                m2.setProperty ("h", 680, nullptr);
                lay.appendChild (m2, nullptr);
            }
            pkg.layoutTree = lay;

            juce::ValueTree fl ("PBEQ_FloatingModules");
            {
                juce::ValueTree fp ("Module");
                fp.setProperty ("type", "virtuPet", nullptr);
                fp.setProperty ("id", "f1", nullptr);
                fp.setProperty ("floating", true, nullptr);
                fp.setProperty ("w", 160, nullptr);
                fp.setProperty ("h", 160, nullptr);
                fp.setProperty ("sw", 160, nullptr);
                fp.setProperty ("sh", 160, nullptr);
                fp.setProperty ("relScreenX", 0.5, nullptr);
                fp.setProperty ("relScreenY", 0.5, nullptr);
                fl.appendChild (fp, nullptr);
            }
            pkg.floatingTree = fl;
            return pkg;
        };

        auto treeHasVirtuPet = [] (const juce::ValueTree& tree)
        {
            if (! tree.isValid()) return false;
            for (int i = 0; i < tree.getNumChildren(); ++i)
                if (tree.getChild (i).getProperty ("type").toString().equalsIgnoreCase ("virtuPet"))
                    return true;
            return false;
        };

        // 1) Codec & XML sanitization strip virtuPet
        const auto poisoned = makePoisonedPackage();
        const auto enc = y2k::preset::encodeDeskShortCode (poisoned);
        const auto dec = y2k::preset::decodeDeskShortCode (enc.code);
        const bool codecStripsPet = enc.ok && enc.encodedModules == 2 && enc.encodedFloating == 0
                                 && dec.isValid()
                                 && ! treeHasVirtuPet (dec.package.layoutTree)
                                 && ! treeHasVirtuPet (dec.package.floatingTree)
                                 && dec.package.layoutTree.getNumChildren() == 2;

        // 2) Legacy XML payload containing virtuPet is stripped on parsePayloadXml
        const juce::String legacyXml =
            "<Y2K_WorkshopPreset version=\"1\" kind=\"layout\" title=\"LegacyPet\" refCanvasW=\"1120\" refCanvasH=\"680\">"
            "  <PBEQ_Layout>"
            "    <Module type=\"spectrum\" id=\"1\" x=\"0\" y=\"0\" w=\"560\" h=\"680\"/>"
            "    <Module type=\"virtuPet\" id=\"2\" x=\"100\" y=\"100\" w=\"160\" h=\"160\" virtuPetRoleName=\"cat\"/>"
            "  </PBEQ_Layout>"
            "  <PBEQ_FloatingModules>"
            "    <Module type=\"virtuPet\" id=\"f1\" floating=\"1\" w=\"160\" h=\"160\"/>"
            "  </PBEQ_FloatingModules>"
            "</Y2K_WorkshopPreset>";
        y2k::preset::PresetPackage parsedLegacy;
        juce::String parseErr;
        const bool xmlStripsPet = y2k::preset::parsePayloadXml (legacyXml, parsedLegacy, parseErr)
                               && ! treeHasVirtuPet (parsedLegacy.layoutTree)
                               && ! treeHasVirtuPet (parsedLegacy.floatingTree)
                               && parsedLegacy.layoutTree.getNumChildren() == 1;

        // 3) Legacy binary Y2K-SET://1-... wire stream with raw type code 19 ("virtuPet") in layout & floating
        auto buildLegacyWireShortCodeWithPet = []() -> juce::String
        {
            std::vector<uint8_t> body;
            auto u8  = [&] (uint8_t v)  { body.push_back (v); };
            auto u16 = [&] (uint16_t v) { body.push_back ((uint8_t) (v & 0xFFu)); body.push_back ((uint8_t) ((v >> 8) & 0xFFu)); };
            // Header: headerExt=0, stickMeta=0, optMask=0, refW=1120, refH=680
            u8 (0); u8 (0); u8 (0); u16 (1120); u16 (680);
            // Layout: wideCoords=0, count=3: spectrum(2), virtuPet(19), loudness(0)
            u8 (0); u8 (3);
            u8 (2);  u8 (0);  u8 (0); u8 (70); u8 (85); // spectrum
            u8 (19); u8 (10); u8 (10); u8 (20); u8 (20); // virtuPet (code 19)
            u8 (0);  u8 (70); u8 (0); u8 (70); u8 (85); // loudness
            // Floating: count=2: virtuPet(19), winamp_player(32)
            u8 (2);
            u8 (19); u8 (128); u8 (128); u16 (160); u16 (160);
            u8 (32); u8 (64);  u8 (64);  u16 (344); u16 (220);

            // flags: uncompressed (0x00) | layoutOnly (1<<1) | hasLayout (0x10) | hasFloating (0x20)
            const uint8_t flags = (uint8_t) ((1u << 1) | 0x10u | 0x20u);
            auto crc16 = [] (const uint8_t* data, size_t len, uint16_t seed) -> uint16_t
            {
                uint16_t crc = seed;
                for (size_t i = 0; i < len; ++i)
                {
                    crc ^= (uint16_t) ((uint16_t) data[i] << 8);
                    for (int b = 0; b < 8; ++b)
                        crc = (crc & 0x8000u) ? (uint16_t) ((crc << 1) ^ 0x1021u) : (uint16_t) (crc << 1);
                }
                return crc;
            };
            uint16_t crc = crc16 (&flags, 1, 0xFFFFu);
            crc = crc16 (body.data(), body.size(), crc);

            std::vector<uint8_t> wire;
            wire.push_back (flags);
            wire.push_back ((uint8_t) (crc & 0xFFu));
            wire.push_back ((uint8_t) ((crc >> 8) & 0xFFu));
            wire.insert (wire.end(), body.begin(), body.end());

            constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
            std::string b64;
            for (size_t i = 0; i < wire.size(); i += 3)
            {
                const uint32_t a = wire[i];
                const uint32_t b = (i + 1 < wire.size()) ? wire[i + 1] : 0u;
                const uint32_t c = (i + 2 < wire.size()) ? wire[i + 2] : 0u;
                const uint32_t v = (a << 16) | (b << 8) | c;
                b64 += kB64[(v >> 18) & 63u];
                b64 += kB64[(v >> 12) & 63u];
                if (i + 1 < wire.size()) b64 += kB64[(v >> 6) & 63u];
                if (i + 2 < wire.size()) b64 += kB64[v & 63u];
            }
            return juce::String ("Y2K-SET://1-") + juce::String (b64);
        };
        const auto legacyDecoded = y2k::preset::decodeDeskShortCode (buildLegacyWireShortCodeWithPet());
        const bool legacyWireDropsPet = legacyDecoded.isValid()
                                     && ! treeHasVirtuPet (legacyDecoded.package.layoutTree)
                                     && ! treeHasVirtuPet (legacyDecoded.package.floatingTree)
                                     && legacyDecoded.package.layoutTree.getNumChildren() == 2
                                     && legacyDecoded.package.floatingTree.getNumChildren() == 1;

        // 4) Live Editor end-to-end: (A) when NO pet is active, poisoned layouts/short codes/local XML add 0 pets;
        //    (B) when a live floating VirtuPet IS active, NONE of ShortCode / Workshop / Revert / Restore Pre-Preset /
        //        Local XML / 9:16 Vertical Preset / Ctrl+Z Undo deletes, duplicates, or resets the pet!
        juce::String applyErr;
        y2k::preset::ApplyOptions noResize;
        noResize.allowWindowResize = false;

        // (A) Zero pet before -> zero pet after applying poisoned package + poisoned local XML
        const bool noPetBefore = ! ed->hasActiveVirtuPet();
        const bool appliedPoisonedNoPet = ed->applyWorkshopPresetPackage (poisoned, applyErr, noResize);
        const bool stillZeroAfterWorkshop = ! ed->hasActiveVirtuPet();

        auto tmpLayoutXml = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_t10_poison_layout_" + juce::String (juce::Time::currentTimeMillis()) + ".xml");
        tmpLayoutXml.replaceWithText (
            "<PBEQ_Layout>"
            "  <Module type=\"spectrum\" id=\"1\" x=\"0\" y=\"0\" w=\"500\" h=\"500\"/>"
            "  <Module type=\"virtuPet\" id=\"2\" floating=\"1\" x=\"20\" y=\"20\" w=\"160\" h=\"160\"/>"
            "  <Module type=\"virtuPet\" id=\"3\" x=\"40\" y=\"40\" w=\"160\" h=\"160\"/>"
            "</PBEQ_Layout>");
        juce::String localErr;
        const bool loadedLocalNoPet = ed->hotLoadLocalArchiveFile (tmpLayoutXml, localErr);
        const bool stillZeroAfterLocal = ! ed->hasActiveVirtuPet();

        // (B) Spawn a live VirtuPet floating record + verify every layout swap preserves its exact state & HWND untouched
        juce::ValueTree petState ("state");
        petState.setProperty ("intimacySchemaVersion", 2, nullptr);
        petState.setProperty ("intimacyPoints", 420, nullptr);
        ws->addFloatingState ("pet_keep_99", ModuleType::virtuPet,
                              { 0, 0, 160, 160 }, { 100, 100, 160, 160 },
                              petState, true);

        void* firstPetHwnd = nullptr;
        auto verifyPreservedPetRecord = [&]() -> bool
        {
            if (! ed->hasActiveVirtuPet())
                return false;
            void* curHwnd = ed->getVirtuPetWindowHandle();
            if (curHwnd != nullptr)
            {
                if (firstPetHwnd == nullptr)
                    firstPetHwnd = curHwnd;
                else if (firstPetHwnd != curHwnd)
                    return false; // Must never destroy & recreate the live VirtuPet window!
            }
            const auto& raw = ws->getFloatingModuleStatesRaw();
            int petCount = 0;
            bool intact = false;
            for (const auto& [id, st] : raw)
            {
                if (st.type == ModuleType::virtuPet)
                {
                    ++petCount;
                    if (id == "pet_keep_99"
                        && (int) st.moduleState.getProperty ("intimacyPoints", 0) == 420)
                        intact = true;
                }
            }
            return petCount == 1 && intact;
        };

        // Capture Workshop package / ShortCode while pet is present -> must NOT include pet
        const auto capturedPkg = ed->captureCurrentWorkshopPreset (
            y2k::preset::PresetKind::fullSetup, "LiveWithPet", false);
        const bool captureExcludesPet = ! treeHasVirtuPet (capturedPkg.layoutTree)
                                     && ! treeHasVirtuPet (capturedPkg.floatingTree);

        // Apply DeskShortCode (without pet) -> pet MUST survive untouched!
        juce::String scErr;
        const bool scApplied = ed->applyDeskShortCodeText (enc.code, &scErr);
        const bool petAfterShortCode = verifyPreservedPetRecord();

        // Apply poisoned Workshop package (with pet) -> our pet MUST survive untouched & no 2nd pet!
        const bool wksApplied = ed->applyWorkshopPresetPackage (poisoned, applyErr, noResize);
        const bool petAfterWorkshop = verifyPreservedPetRecord();

        // Revert Workshop -> pet MUST survive untouched!
        ed->revertWorkshopPreApplySnapshot();
        const bool petAfterRevert = verifyPreservedPetRecord();

        // Switch to 9:16 vertical preset + Restore Pre-Preset -> pet MUST survive untouched!
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::verticalCyberBeat);
        const bool petAfter9x16 = verifyPreservedPetRecord();
        ed->restorePrePresetLayout();
        const bool petAfterRestoreBanner = verifyPreservedPetRecord();

        // Hot-load local layout XML containing poisoned pets -> our pet MUST survive untouched!
        const bool localWithPetOk = ed->hotLoadLocalArchiveFile (tmpLayoutXml, localErr);
        const bool petAfterLocalXml = verifyPreservedPetRecord();
        tmpLayoutXml.deleteFile();

        // Ctrl+Z layout undo -> pet MUST survive untouched!
        ws->undo();
        const bool petAfterUndo = verifyPreservedPetRecord();

        // Clean up synthetic floating pet record (ed destructor closes the floating window cleanly)
        ws->loadFloatingModulesFromTree ({}, /*preserveVirtuPet=*/false);

        check (codecStripsPet && xmlStripsPet && legacyWireDropsPet
               && noPetBefore && appliedPoisonedNoPet && stillZeroAfterWorkshop
               && loadedLocalNoPet && stillZeroAfterLocal
               && captureExcludesPet && scApplied && petAfterShortCode
               && wksApplied && petAfterWorkshop && petAfterRevert
               && petAfter9x16 && petAfterRestoreBanner
               && localWithPetOk && petAfterLocalXml && petAfterUndo,
               "T10 Total VirtuPet decoupling across DeskShortCode, Workshop, Revert, Restore Banner, 9:16 Presets, Local XML, and Ctrl+Z Undo",
               "codec=" + juce::String (codecStripsPet ? 1 : 0)
               + " xml=" + juce::String (xmlStripsPet ? 1 : 0)
               + " wire=" + juce::String (legacyWireDropsPet ? 1 : 0)
               + " noPet=" + juce::String ((noPetBefore && stillZeroAfterWorkshop && stillZeroAfterLocal) ? 1 : 0)
               + " cap=" + juce::String (captureExcludesPet ? 1 : 0)
               + " sc=" + juce::String ((scApplied && petAfterShortCode) ? 1 : 0)
               + " wks=" + juce::String ((wksApplied && petAfterWorkshop) ? 1 : 0)
               + " rev=" + juce::String (petAfterRevert ? 1 : 0)
               + " v916=" + juce::String (petAfter9x16 ? 1 : 0)
               + " rst=" + juce::String (petAfterRestoreBanner ? 1 : 0)
               + " loc=" + juce::String ((localWithPetOk && petAfterLocalXml) ? 1 : 0)
               + " undo=" + juce::String (petAfterUndo ? 1 : 0));
    }

    // ========================================================================
    // T11: Standalone VirtuPet actions, minimisation, whole-app tray and legacy saves
    // ========================================================================
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        Y2KmeterAudioProcessor proc;
        proc.prepareToPlay (48000.0, 512);

        // Drive the real pose renderer without a native peer, sleeps or any
        // dependency on the machine's accessibility animation preference.
        {
            using Action = VirtuPetModule::WindowAction;
            VirtuPetModule preview (true);
            preview.restorePersistentState ("Mametchi", 92.0f, 94.0f);
            preview.setDesktopScale (1);
            const auto render = [&] { return paintOffscreen (preview, 208, 204, juce::Colours::transparentBlack); };
            const auto idle = render();
            const auto before = preview.saveModuleSpecificState();
            const auto frame = preview.getCurrentFrameIdxForTest();
            int completed = 0, stale = 0;
            preview.playWindowActionForTest (Action::open, [&] { ++completed; });
            preview.advanceWindowActionForTest (0.48f);
            const auto greeting = render();
            preview.advanceWindowActionForTest (1.0f);
            preview.playWindowActionForTest (Action::minimise, [&] { ++stale; });
            preview.advanceWindowActionForTest (0.68f);
            const auto duck = render();
            preview.playWindowActionForTest (Action::restore, [&] { ++completed; });
            preview.advanceWindowActionForTest (0.06f);
            const auto peek = render();
            preview.advanceWindowActionForTest (1.0f);
            preview.advanceWindowActionForTest (1.0f);
            const auto settled = render();
            const auto area = idle.getBounds();
            check (countDifferentPixels (idle, greeting, area) > 20
                   && countDifferentPixels (greeting, duck, area) > 20
                   && countDifferentPixels (duck, peek, area) > 20
                   && countDifferentPixels (idle, settled, area) == 0
                   && ! preview.isWindowActionPlaying() && completed == 2 && stale == 0
                   && frame == preview.getCurrentFrameIdxForTest()
                   && before.isEquivalentTo (preview.saveModuleSpecificState()),
                   "T11.1 VirtuPet greeting, duck, interrupted restore and idle settle preserve the simulation");

            preview.playWindowActionForTest (Action::minimise, [&] { ++completed; });
            preview.playWindowActionForTest (Action::minimise, [&] { ++stale; });
            preview.advanceWindowActionForTest (1.0f);
            preview.playWindowActionForTest (Action::minimise, [&] { ++stale; });
            preview.setDesktopStageCallbacks ({});
            preview.advanceWindowActionForTest (1.0f);
            const bool interruptsOk = completed == 3 && stale == 0 && ! preview.isWindowActionPlaying();
            preview.setSimulationPaused (true);
            preview.setMinimised (true);
            preview.setMinimised (false);
            const bool stillPaused = ! preview.isSimulationTimerRunningForTest();
            preview.setSimulationPaused (false);
            const bool resumed = preview.isSimulationTimerRunningForTest();
            preview.setOfflineDeterministicClock (true);
            preview.playWindowActionForTest (Action::minimise, [&] { ++completed; });
            preview.setMinimised (true);
            preview.setOfflineDeterministicClock (false);
            const bool stillMinimised = ! preview.isSimulationTimerRunningForTest();
            preview.setMinimised (false);
            check (interruptsOk && stillPaused && resumed && stillMinimised
                   && ! preview.isWindowActionPlaying() && completed == 4 && preview.isSimulationTimerRunningForTest(),
                   "T11.2 Duplicate actions, host detach, pause and offline clock never leave stale timers");
        }

        bool hudGeometryOk = false;
        bool minimiseOk = false;
        bool restoreOk = false;
        bool fullscreenWhileMinimisedOk = false;
        bool hideStateOk = false;
        bool callbackOrderOk = false;
        bool fullscreenOrthogonalOk = false;
        bool restoreFromTrayOk = false;
        bool coldRestoreVisibleOk = false;
        juce::String savedFloatingXml;
        std::vector<juce::String> events;

        {
            std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
            auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
            auto* ws = (ed != nullptr) ? ed->getWorkspace() : nullptr;
            if (ed != nullptr && ws != nullptr)
            {
                ed->setBounds (0, 0, 1280, 760);
                ed->resized();

                // Adopt VirtuPet (popped out to floating window with DesktopStageCallbacks wired)
                auto* added = ws->addModuleByType (ModuleType::virtuPet);
                auto* pet = dynamic_cast<VirtuPetModule*> (ed->findVirtuPetModuleForTest());
                if (added != nullptr && pet != nullptr)
                {
                    pet->restorePersistentState ("Mametchi", 92.0f, 94.0f);
                    pet->setIntimacyPointsForTest (60); // Lv.5 -> Trick button visible alongside [–]
                    pet->setDesktopScale (1);           // Tightest 1x stage width (208px) -> stress test pill fit!
                    pet->setFocusVisual (true);

                    const auto pillRc  = pet->getFloatingHudPillBoundsForTest();
                    const auto trickRc = pet->getTrickButtonBoundsForTest();
                    const auto scaleRc = pet->getScaleButtonBoundsForTest();
                    const auto minimiseRc  = pet->getMinimiseButtonBoundsForTest();
                    hudGeometryOk = pet->hasMinimiseButton()
                                 && ! pillRc.isEmpty()
                                 && ! trickRc.isEmpty()
                                 && ! scaleRc.isEmpty()
                                 && ! minimiseRc.isEmpty()
                                 && pillRc.contains (minimiseRc)
                                 && ! trickRc.intersects (scaleRc)
                                 && ! scaleRc.intersects (minimiseRc)
                                 && scaleRc.getRight() < minimiseRc.getX();

                    // A manual minimise keeps the OS window available, never enters the tray.
                    ed->onVirtuPetTrayStateChanged = [&] (bool hidden)
                    {
                        events.push_back (hidden ? "tray:hide" : "tray:show");
                    };
                    ed->onFloatingWindowsChanged = [&] (int visibleCount)
                    {
                        events.push_back ("float:" + juce::String (visibleCount));
                    };

                    pet->mouseDown (makeSynthMouse (*pet, minimiseRc.getCentre()));
                    pet->mouseUp (makeSynthMouse (*pet, minimiseRc.getCentre(), false));
                    pet->advanceWindowActionForTest (1.0f);
                    minimiseOk = ed->isVirtuPetMinimised() && pet->isMinimised()
                              && ! ed->isVirtuPetHiddenInTray() && ! pet->isHiddenInTray()
                              && ! ed->isVirtuPetVisibleOnDesktop()
                              && ed->getVisibleFloatingWindowCount() == 1 && ed->hasVisibleFloatingWindows()
                              && ! pet->isSimulationTimerRunningForTest() && ! pet->isWindowActionPlaying()
                              && ! pet->saveModuleSpecificState().hasProperty ("minimised")
                              && std::find (events.begin(), events.end(), "tray:hide") == events.end();
                    pet->requestMinimise(); // duplicate via the context menu action
                    ed->setVirtuPetHiddenByFullscreen (true);
                    ed->setVirtuPetHiddenByFullscreen (false);
                    fullscreenWhileMinimisedOk = ed->isVirtuPetMinimised() && ! ed->isVirtuPetVisibleOnDesktop()
                                              && ! pet->isSimulationTimerRunningForTest();
                    ed->restoreMinimisedVirtuPet();
                    pet->advanceWindowActionForTest (1.0f);
                    restoreOk = ! ed->isVirtuPetMinimised() && ! pet->isMinimised()
                             && ed->isVirtuPetVisibleOnDesktop() && pet->isSimulationTimerRunningForTest()
                             && pet->getIntimacyPoints() == 60 && pet->getRoleName() == "Mametchi";

                    // The independent whole-app tray path still clears transient input.
                    pet->spawnDesktopToy (VirtuPetModule::DesktopToyKind::bouncyBall);
                    pet->startSnackBaitTeaseMode();
                    pet->setTaskbarClickThroughEnabled (true);
                    events.clear();
                    ed->hideVirtuPetToTray();

                    hideStateOk = ed->hasActiveVirtuPet()
                               && ed->isVirtuPetHiddenInTray()
                               && ! ed->isVirtuPetVisibleOnDesktop()
                               && ed->getFloatingWindowCount() == 1
                               && ed->getVisibleFloatingWindowCount() == 0
                               && ! ed->hasVisibleFloatingWindows()
                               && pet->isHiddenInTray()
                               && ! pet->isToyActiveForTest()
                               && ! pet->isSnackBaitActiveForTest()
                               && ! pet->isTaskbarClickThroughEnabled();

                    callbackOrderOk = (events.size() == 2 && events[0] == "tray:hide" && events[1] == "float:0");

                    // Fullscreen auto-hide enter + exit MUST NOT unhide a tray-stashed pet
                    ed->setVirtuPetHiddenByFullscreen (true);
                    ed->setVirtuPetHiddenByFullscreen (false);
                    fullscreenOrthogonalOk = ed->isVirtuPetHiddenInTray()
                                          && ! ed->isVirtuPetVisibleOnDesktop()
                                          && ed->getVisibleFloatingWindowCount() == 0;

                    savedFloatingXml = proc.getSavedFloatingModulesXml();
                    ed->showVirtuPetFromTray();
                    pet->advanceWindowActionForTest (1.0f);
                    restoreFromTrayOk = ed->hasActiveVirtuPet() && ! ed->isVirtuPetHiddenInTray()
                                     && ed->isVirtuPetVisibleOnDesktop() && ! pet->isHiddenInTray()
                                     && ed->getVisibleFloatingWindowCount() == 1
                                     && pet->getIntimacyPoints() == 60 && pet->getRoleName() == "Mametchi";
                }
            }
        }

        // Simulate an older build's persisted per-pet hide flag on a cold start.
        const auto legacyXml = savedFloatingXml.replace ("roleName=\"Mametchi\"",
                                                        "roleName=\"Mametchi\" hiddenInTray=\"1\"");
        proc.setSavedFloatingModulesXml (legacyXml);
        {
            std::unique_ptr<juce::AudioProcessorEditor> baseEd2 (proc.createEditor());
            auto* ed2 = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd2.get());
            auto* ws2 = (ed2 != nullptr) ? ed2->getWorkspace() : nullptr;
            if (ed2 != nullptr && ws2 != nullptr)
            {
                ed2->setBounds (0, 0, 1280, 760);
                ed2->resized();

                auto* pet2 = dynamic_cast<VirtuPetModule*> (ed2->findVirtuPetModuleForTest());
                coldRestoreVisibleOk = ! savedFloatingXml.contains ("hiddenInTray=")
                                    && legacyXml.contains ("hiddenInTray=\"1\"")
                                    && pet2 != nullptr && ed2->hasActiveVirtuPet()
                                    && ! ed2->isVirtuPetHiddenInTray() && ! ed2->isVirtuPetMinimised()
                                    && ed2->isVirtuPetVisibleOnDesktop() && ed2->getVisibleFloatingWindowCount() == 1
                                    && ! pet2->isHiddenInTray() && ! pet2->isMinimised()
                                    && pet2->getIntimacyPoints() == 60 && pet2->getRoleName() == "Mametchi";

                ws2->loadFloatingModulesFromTree ({}, /*preserveVirtuPet=*/false);
            }
        }

        check (hudGeometryOk && minimiseOk && fullscreenWhileMinimisedOk && restoreOk,
               "T11.3 HUD minimise, taskbar availability, fullscreen isolation and explicit restore",
               "hud=" + juce::String ((int) hudGeometryOk)
               + " minimise=" + juce::String ((int) minimiseOk)
               + " fs=" + juce::String ((int) fullscreenWhileMinimisedOk)
               + " restore=" + juce::String ((int) restoreOk));
        check (hideStateOk && callbackOrderOk && fullscreenOrthogonalOk && restoreFromTrayOk && coldRestoreVisibleOk,
               "T11.4 Whole-app tray cleanup, callback order, restore and legacy hidden pet recovery",
               "hide=" + juce::String ((int) hideStateOk)
               + " ord=" + juce::String ((int) callbackOrderOk)
               + " fs=" + juce::String ((int) fullscreenOrthogonalOk)
               + " show=" + juce::String ((int) restoreFromTrayOk)
               + " cold=" + juce::String ((int) coldRestoreVisibleOk));
    }

    // ========================================================================
    // T12: Legacy 7/7 -> Automatic 19/19 Steam Achievement Completion Backfill
    //      (delayed UserStatsReceived_t, anti-IPC-storm, partial 6/7 guard,
    //       mid-session 7th legacy unlock, offline 7th -> online backfill, non-Steam)
    // ========================================================================
    {
        static const char* const kLegacy7[] = {
            y2k::ach::ids::firstBoot,
            y2k::ach::ids::marathon,
            y2k::ach::ids::milkdropDiver,
            y2k::ach::ids::paletteSmith,
            y2k::ach::ids::capture,
            y2k::ach::ids::loudnessMaster,
            y2k::ach::ids::isaacDeptStore,
        };

        auto makeTempPropsFile = [] (const char* suffix) -> juce::File
        {
            auto f = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile (juce::String ("y2k_t12_") + suffix + "_"
                                        + juce::String (juce::Time::currentTimeMillis()) + ".xml");
            f.deleteFile();
            return f;
        };

        juce::PropertiesFile::Options opts;
        opts.applicationName = "y2k_t12_legacy_ach";
        opts.filenameSuffix  = ".settings";
        opts.folderName      = "y2k_t12_legacy_ach";
        opts.storageFormat   = juce::PropertiesFile::storeAsXML;

        // 1) Veteran who already had all 7 legacy achievements on Steam server (fresh local settings,
        //    delayed UserStatsReceived_t): waits cleanly, then unlocks all 12 expansion in 1 batch call,
        //    and 100 subsequent ticks trigger 0 additional queries/batches!
        bool delayedVeteranOk = false;
        {
            auto tmp = makeTempPropsFile ("vet");
            gMockSteam = {};
            gMockSteam.available = true;
            gMockSteam.statsReady = false;
            for (const char* id : kLegacy7)
                gMockSteam.unlockCounts[id] = 1;
            y2k::steam::detail::installBackend (&kMockSteamBackend);

            {
                juce::PropertiesFile props (tmp, opts);
                y2k::ach::attach (props);
                y2k::ach::onSteamTick();
                const bool waitedBeforeReady = (gMockSteam.batchCalls == 0 && (int) gMockSteam.unlockCounts.size() == 7);

                gMockSteam.statsReady = true;
                y2k::ach::onSteamTick();
                const int queriesAfterGrant = gMockSteam.isUnlockedQueries;
                const int batchesAfterGrant = gMockSteam.batchCalls;
                const int totalAfterGrant   = (int) gMockSteam.unlockCounts.size();

                for (int i = 0; i < 100; ++i)
                    y2k::ach::onSteamTick();

                delayedVeteranOk = waitedBeforeReady
                                && batchesAfterGrant == 1
                                && totalAfterGrant == y2k::ach::ids::kTotalAchievementCount
                                && gMockSteam.batchCalls == 1
                                && gMockSteam.isUnlockedQueries == queriesAfterGrant;
                y2k::ach::detach();
            }
            tmp.deleteFile();
        }

        // 2) Partial 6/7 user does NOT auto-unlock; unlocking the 7th mid-session immediately completes 19/19!
        bool partialThenCompleteOk = false;
        {
            auto tmp = makeTempPropsFile ("partial");
            gMockSteam = {};
            gMockSteam.available = true;
            gMockSteam.statsReady = true;
            for (int i = 0; i < 6; ++i) // missing ACH_ISAAC_DEPT_STORE (#7)
                gMockSteam.unlockCounts[kLegacy7[i]] = 1;
            y2k::steam::detail::installBackend (&kMockSteamBackend);

            {
                juce::PropertiesFile props (tmp, opts);
                y2k::ach::attach (props);
                y2k::ach::onSteamTick();
                const bool stillSix = (gMockSteam.batchCalls == 0 && (int) gMockSteam.unlockCounts.size() == 6);

                // Unlock the 7th legacy achievement mid-session -> immediately grants all 12 expansion achievements!
                y2k::ach::reportWebsiteVisited();
                partialThenCompleteOk = stillSix
                                     && gMockSteam.batchCalls == 1
                                     && (int) gMockSteam.unlockCounts.size() == y2k::ach::ids::kTotalAchievementCount;
                y2k::ach::detach();
            }
            tmp.deleteFile();
        }

        // 3) Offline 7th legacy achievement -> next Steam online launch replays 7th AND grants 19/19!
        bool offline7thBackfillOk = false;
        {
            auto tmp = makeTempPropsFile ("offline7");
            gMockSteam = {};
            gMockSteam.available = false;
            gMockSteam.statsReady = false;
            y2k::steam::detail::installBackend (&kMockSteamBackend);
            {
                juce::PropertiesFile props (tmp, opts);
                y2k::ach::attach (props);
                y2k::ach::reportWebsiteVisited(); // queued offline
                y2k::ach::detach();
                props.saveIfNeeded();
            }

            // Reopen online via Steam with first 6 already on Steam server
            gMockSteam = {};
            gMockSteam.available = true;
            gMockSteam.statsReady = true;
            for (int i = 0; i < 6; ++i)
                gMockSteam.unlockCounts[kLegacy7[i]] = 1;
            {
                juce::PropertiesFile props (tmp, opts);
                y2k::ach::attach (props);
                offline7thBackfillOk = (gMockSteam.batchCalls == 1)
                                    && ((int) gMockSteam.unlockCounts.size() == y2k::ach::ids::kTotalAchievementCount)
                                    && ! props.containsKey ("steam.pendingAchievements");
                y2k::ach::detach();
            }
            tmp.deleteFile();
        }

        // 4) Non-Steam build (backend == nullptr): zero unlocks, zero pending writes
        bool nonSteamZeroOk = false;
        {
            auto tmp = makeTempPropsFile ("nonsteam");
            y2k::steam::detail::installBackend (nullptr);
            {
                juce::PropertiesFile props (tmp, opts);
                y2k::ach::attach (props);
                y2k::ach::onSteamTick();
                y2k::ach::reportWebsiteVisited();
                nonSteamZeroOk = ! props.containsKey ("steam.pendingAchievements");
                y2k::ach::detach();
            }
            tmp.deleteFile();
        }

        check (delayedVeteranOk && partialThenCompleteOk && offline7thBackfillOk && nonSteamZeroOk,
               "T12 Legacy 7/7 -> automatic 19/19 Steam achievement backfill (delayed stats, mid-session 7th, offline replay, non-Steam isolation)",
               "vet=" + juce::String (delayedVeteranOk ? 1 : 0)
               + " mid=" + juce::String (partialThenCompleteOk ? 1 : 0)
               + " off=" + juce::String (offline7thBackfillOk ? 1 : 0)
               + " ns=" + juce::String (nonSteamZeroOk ? 1 : 0));
    }
}

void testTitleVariants()
{
    using namespace PinkXP;
    const bool wasFollowing = followsThemeIcon();
    setUiScale (1.f);
    applyBackdropMode (BackdropMode::normal);
    ModulePanel spectrum (ModuleType::spectrum), scope (ModuleType::oscilloscope);
    spectrum.setPopOutEnabled (true);
    scope.setPopOutEnabled (true);
    auto frame = [] (ModulePanel& panel)
    {
        return paintOffscreen (panel, 384, 240, juce::Colours::transparentBlack);
    };

    bool iconsOk = true, tintOk = true, boundsOk = true;
    for (const auto& info : getAllSkins())
    {
        const auto skin = info.id;
        applyStyle ("zh-CN", ThemeId::starlight, skin);
        initCustomTypeface (loadActiveTypeface());
        for (int v = 0; v < (skin == SkinId::pinkXP || skin == SkinId::chrome ? 2 : 1); ++v)
        {
            applySkinVariant (skin, v);
            setFollowsThemeIcon (false);
            applyPresetDecor (y2kpal::Pattern::Hearts, 0);
            const auto preferred = frame (spectrum);
            const auto bar = spectrum.getTitleBarBoundsForTest();
            const auto iconArea = bar.withWidth (ui (skin == SkinId::glass ? 24 : 21));
            iconsOk &= countDifferentPixels (preferred, frame (scope), iconArea) == 0;
            applyPresetDecor (y2kpal::Pattern::Hearts, 1);
            const auto star = frame (spectrum);
            iconsOk &= countDifferentPixels (preferred, star, iconArea) > 3;
            setFollowsThemeIcon (true);
            const auto adaptive = frame (spectrum);
            iconsOk &= countDifferentPixels (adaptive, frame (scope), iconArea) > 3;
            setFollowsThemeIcon (false);
            iconsOk &= countDifferentPixels (star, frame (spectrum), iconArea) == 0
                    && getPresetDecor().titleIconIndex == 1;
            for (float scale : { .75f, .85f, 1.f, 1.25f, 1.3f })
            {
                setUiScale (scale);
                for (int width : { 156, 384 })
                {
                    spectrum.setSize (width, 240);
                    const auto title = spectrum.getTitleBarBoundsForTest();
                    const auto plot = spectrum.getContentBounds();
                    boundsOk &= title.getHeight() == meterTitleHeight() && title.getBottom() <= plot.getY()
                              && title.contains (spectrum.getCloseButtonBoundsForTest())
                              && title.contains (spectrum.getPopOutButtonBoundsForTest())
                              && title.contains (spectrum.getControlButtonBoundsForTest());
                    boundsOk &= plot.getY() == meterTitleHeight() + 3;
                }
            }
            setUiScale (1.f);
            if (skin != SkinId::chrome) continue;
            // Compare plates of two dark palettes, well away from text and controls.
            auto rails = []()
            {
                juce::Image image (juce::Image::RGB, 420, 52, true, juce::SoftwareImageType {});
                juce::Graphics g (image);
                Metal::drawBar (g, { 0, 0, 420, 26 }, false);
                Metal::drawBar (g, { 0, 26, 420, 26 }, true);
                return image;
            };
            const auto blue = rails();
            applyTheme (ThemeId::crimsonNoir);
            const auto red = rails();
            tintOk &= countDifferentPixels (blue, red, { 36, 0, 360, 26 }) > 6000
                   && countDifferentPixels (blue, red, { 36, 26, 360, 26 }) > 6000
                   && countDifferentPixels (star, frame (spectrum), { 130, 4, 100, 14 }) > 970;
            applyTheme (ThemeId::starlight);
        }
    }
    setFollowsThemeIcon (wasFollowing);
    check (iconsOk, "T14.1 All finishes respect manual icons, opt into module marks and restore the chosen icon");
    check (boundsOk, "T14.2 All module headers match the app caption and contain their buttons across UI scales");
    check (tintOk, "T14.3 Both metal finishes respond to same-brightness palette changes across all three bars");
}

void testPaletteLinkedChrome()
{
    using namespace PinkXP;
    setUiScale (1.f);
    applyBackdropMode (BackdropMode::normal);
    applyStyle ("zh-CN", ThemeId::starlight, SkinId::chrome);
    initCustomTypeface (loadActiveTypeface());
    auto draw = [] (bool metal)
    {
        juce::Image image (juce::Image::RGB, 492, 82, true, juce::SoftwareImageType {});
        juce::Graphics g (image);
        if (metal)
        {
            Metal::drawBar (g, {0, 0, 492, 26}, false, -1.f, 0.f, 120);
            Metal::drawPlate (g, {0, 26, 492, 24});
            Metal::drawBar (g, {0, 50, 492, 32}, true);
        }
        else
        {
            getPinkXPLookAndFeel().drawPopupMenuBackground (g, 492, 82);
            PinkXP::Desktop::drawControl (g, {0, 50, 492, 32}, btnFace, false, false);
        }
        return image;
    };
    auto mean = [] (const juce::Image& img, int y)
    {
        float sum = 0;
        for (int j = y - 2; j <= y + 2; ++j)
            for (int i = 52; i < 125; ++i)
                sum += img.getPixelAt (i,j).getPerceivedBrightness();
        return sum / (73.f * 5.f);
    };
    bool responds = true, different = true, type = true;
    for (auto skin : { SkinId::pinkXP, SkinId::chrome })
    {
        const bool metal = skin == SkinId::chrome;
        juce::Image first;
        juce::String firstFace;
        for (int variant : {0,1})
        {
            applySkinVariant (skin, variant);
            const auto family = captionFont ("Y2Kmeter", 12.f).getTypefacePtr()->getName();
            if (metal)
                type &= family.containsIgnoreCase ("Audiowide")
                     && SymbolGlyphs::buttonFont ("Grid", 12.f, juce::Font::bold).getTypefacePtr()->getName() == family;
            else if (variant == 0) firstFace = family;
            else type &= family != firstFace;
            y2kpal::ThemeSpec spec;
            spec.hue = 252.f;
            spec.brightness = y2kpal::Brightness::Dark;
            applyThemeFromSpec (spec, "Dark");
            const auto darkBlue = draw (metal);
            if (variant == 0) first = darkBlue;
            else different &= countDifferentPixels (first, darkBlue, first.getBounds()) > 320;
            spec.brightness = y2kpal::Brightness::Light;
            applyThemeFromSpec (spec, "Light");
            const auto lightBlue = draw (metal);
            for (int y : {13, 37, 66})
                responds &= mean (lightBlue,y) > mean (darkBlue,y) + .24f;
            spec.hue = 345.f;
            applyThemeFromSpec (spec, "Pink");
            const auto lightPink = draw (metal);
            responds &= countDifferentPixels (lightBlue, lightPink, {52, 8, 70, 10}) > 350;
        }
    }
    applySkin (SkinId::glass);
    type &= captionFont (juce::String::fromUTF8 ("频谱"), 12.f).getTypefacePtr()->getName().contains ("Y2KMeterRound");
    check (responds, "T15.1 Both metal finishes and desktop menus follow hue and light mode independently");
    check (different, "T15.2 Both finishes remain visually distinct within a fixed palette");
    check (type, "T15.3 Chinese UI uses the selected display fonts including Audiowide in both metal variants");
}

void testSkinVariantMenuAndState()
{
    using namespace PinkXP;
    namespace menu = y2k::ui::skinMenu;

    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_VST3);
    auto processor = std::make_unique<Y2KmeterAudioProcessor>();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    check (processor->editorStyle != nullptr, "T13.0 VST3 owns a private editor appearance");
    const juce::UICallbackContext::Scope editor (processor->editorStyle);

    // Simulate a host calling the state API while a different editor is active.
    const auto neighbour = createInstanceStyle();
    const auto hostState = [&] (juce::MemoryBlock& block, bool saving)
    {
        const juce::UICallbackContext::Scope other (neighbour);
        restoreSkin (SkinId::modern, 0, 0);
        applyTheme (ThemeId::paperGrey);
        applyBackdropMode (BackdropMode::transparent);
        if (saving)
            processor->getStateInformation (block);
        else
            processor->setStateInformation (block.getData(), (int) block.getSize());
        check (getCurrentSkin() == SkinId::modern && getSkinVariant (SkinId::pinkXP) == 0
               && getSkinVariant (SkinId::chrome) == 0 && getCurrentThemeId() == ThemeId::paperGrey
               && getBackdropMode() == BackdropMode::transparent,
               "T13 Host state operations leave the neighbouring editor untouched");
    };

    applyStyle ("zh-CN", ThemeId::starlight, SkinId::pinkXP);
    restoreSkin (SkinId::pinkXP, 0, 0);
    applyBackdropMode (BackdropMode::transparent);

    // Inspect the same menu model used by ThemeSwatchBar, without opening any OS window.
    const auto menuMatches = [] (bool canRestore = false)
    {
        juce::PopupMenu popup;
        menu::addChoices (popup, canRestore);
        const bool windows = getCurrentSkin() == SkinId::pinkXP;
        const auto& skins = getAllSkins();
        constexpr int storedIds[] = { 8, 0, 1, 2, 3, 4, 5, 9, 10, 11, 12, 13, 14, 15, 16, 17 };
        if (skins.size() != std::size (storedIds) || popup.getNumItems() != (int) skins.size() + 1 + (int) windows + (int) canRestore)
            return false;
        juce::PopupMenu::MenuItemIterator rows (popup);
        const int ids[] = { menu::classic, menu::luna, menu::silver, menu::mercury };
        const char* names[] = { "经典桌面", "月神桌面", "镜面冰银", "液态水银" };
        for (size_t i = 0; i < skins.size(); ++i)
        {
            if (! rows.next()) return false;
            const auto& row = rows.getItem();
            const auto& skin = skins[i];
            if ((int) skin.id != storedIds[i] || row.isTicked != (getCurrentSkin() == skin.id)
                || ! row.text.contains (y2k::tr (skin.displayName))) return false;
            if (i == 0 && row.text != juce::String::fromUTF8 ("像素经典")) return false;
            if (i == 1 && ! row.text.startsWith (juce::String::fromUTF8 ("Windows 经典"))) return false;
            if (skin.id != SkinId::pinkXP && skin.id != SkinId::chrome)
            {
                if (row.subMenu != nullptr || row.itemID != menu::choiceId (skin.id, 0)) return false;
                continue;
            }
            if (row.itemID != 0 || row.subMenu == nullptr || row.subMenu->getNumItems() != 2) return false;
            juce::PopupMenu::MenuItemIterator children (*row.subMenu);
            for (int v = 0; v < 2; ++v)
            {
                if (v == 1 && (! children.next() || ! children.getItem().isSeparator
                               || children.getItem().itemID != 0)) return false;
                if (! children.next()) return false;
                const auto& child = children.getItem();
                const int index = (skin.id == SkinId::pinkXP ? 0 : 2) + v;
                if (child.itemID != ids[index] || child.customComponent == nullptr
                    || child.text != juce::String::fromUTF8 (names[index])
                    || child.isTicked != (getCurrentSkin() == skin.id && v == getSkinVariant (skin.id))
                    || (child.isTicked && ! row.text.contains (child.text))) return false;
            }
        }
        if (! rows.next() || ! rows.getItem().isSeparator || ! rows.next()) return false;
        if (canRestore && (rows.getItem().itemID != menu::restoreStyleItem || ! rows.next())) return false;
        if (windows && (rows.getItem().itemID != menu::legacyPixelItem || ! rows.next())) return false;
        const auto& option = rows.getItem();
        return option.itemID == menu::matchColoursItem && option.customComponent != nullptr
            && option.text == y2k::tr ("Theme palette") && option.isTicked == menu::themePaletteSelected() && ! rows.next();
    };

    const auto initial = getAppearanceGeneration();
    const std::vector<int> order { 9, menu::classic, menu::luna, menu::silver, menu::mercury, 3, 4, 5, 6,
                                   30, 31, 32, 33, 34, 35, 36, 37, 38 };
    check (menuMatches() && menuMatches (true) && menu::browseOrder() == order
           && ! menu::applyChoice (0) && ! menu::applyChoice (7) && ! menu::applyChoice (8) && ! menu::applyChoice (100)
           && getAppearanceGeneration() == initial,
           "T13.1 Sixteen ordered rows and eighteen choices skip retired IDs, cancellation and backdrop actions");

    const auto matches = [] (SkinId current, int pixel, int metal)
    {
        return getCurrentSkin() == current && getSkinVariant (SkinId::pinkXP) == pixel
            && getSkinVariant (SkinId::chrome) == metal;
    };
    const bool wasMatching = menu::matchColours();
    menu::setMatchColours (false);
    const auto originalPalette = PalettePanel::currentPalette();
    const bool chosen = menu::applyChoice (menu::matchColoursItem) && menu::themePaletteSelected()
                     && menu::matchColours() && getAppearanceGeneration() != initial && menuMatches();
    const auto once = getAppearanceGeneration();
    check (chosen && menu::applyChoice (menu::matchColoursItem) && getAppearanceGeneration() == once
           && menu::themePaletteSelected() && PalettePanel::undoPreviousPalette() && ! menu::matchColours()
           && PalettePanel::samePalette (originalPalette, PalettePanel::currentPalette()) && menuMatches(),
           "T13.1b Theme palette applies at once, repeat is inert and a single Undo restores fixed colours");
    bool refresh = true;
    for (int id : { menu::luna, 9, menu::silver, menu::mercury, menu::classic })
    {
        const auto before = getAppearanceGeneration();
        refresh &= menu::applyChoice (id) && getAppearanceGeneration() != before && menuMatches() && menuMatches (true);
        if (id == 9)
            refresh &= matches (SkinId::pixelClassic, 1, 0) && ! PinkXP::Desktop::enabled()
                       && menu::currentChoice() == 9 && menu::currentName() == juce::String::fromUTF8 ("像素经典");
        const auto after = getAppearanceGeneration();
        refresh &= menu::applyChoice (id) && getAppearanceGeneration() == after;
    }
    check (refresh && matches (SkinId::pinkXP, 0, 1) && getCurrentThemeId() == ThemeId::starlight
           && getBackdropMode() == BackdropMode::transparent,
           "T13.2 Variant choice refreshes immediately, repeat is inert and palette/backdrop stay intact");

    applyTheme (ThemeId::paperGrey);
    bool retained = true;
    for (const auto& info : getAllSkins())
        if (info.id != SkinId::pinkXP && info.id != SkinId::chrome)
            retained &= menu::applyChoice (menu::choiceId (info.id, 0)) && matches (info.id, 0, 1) && menuMatches();
    check (retained && menu::applyChoice (menu::mercury) && matches (SkinId::chrome, 0, 1)
           && getCurrentThemeId() == ThemeId::paperGrey && getBackdropMode() == BackdropMode::transparent,
           "T13.3 Both choices survive a palette change and all single-style skins");

    juce::MemoryBlock data;
    hostState (data, true);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (data.getData(), (int) data.getSize());
    const bool stored = xml != nullptr && xml->getIntAttribute ("skinId", -1) == 1
        && xml->getIntAttribute ("pixelVariant", -1) == 0 && xml->getIntAttribute ("metalVariant", -1) == 1
        && xml->getIntAttribute ("followThemeIcon", -1) == (followsThemeIcon() ? 1 : 0)
        && ! xml->hasAttribute ("backdropMode");
    restoreSkin (SkinId::pinkXP, 1, 0);
    hostState (data, false);
    check (stored && matches (SkinId::chrome, 0, 1) && getBackdropMode() == BackdropMode::normal,
           "T13.4 VST3 state restores both preferences and the active skin, never the overlay");

    restoreSkin (SkinId::chrome, 1, 1);
    bool compatible = true;
    for (int oldId : { 6, 7 })
    {
        juce::XmlElement legacy ("PBEQ_State");
        legacy.setAttribute ("skinId", oldId);
        juce::AudioProcessor::copyXmlToBinary (legacy, data);
        hostState (data, false);
        compatible &= matches (oldId == 6 ? SkinId::modern : SkinId::pinkXP, 1, 1)
                   && getBackdropMode() == BackdropMode::normal;
    }
    check (compatible, "T13.5 Legacy skin IDs 6 and 7 migrate without overwriting the remembered variants");
    compatible = true;
    for (int id : { 0, 1 })
    {
        restoreSkin (SkinId::glass, 1, 1);
        juce::XmlElement legacy ("PBEQ_State");
        legacy.setAttribute ("skinId", id);
        legacy.setAttribute ("themeId", (int) ThemeId::starlight);
        legacy.setAttribute ("presetIcon", id == 0 ? 0 : -1);
        juce::AudioProcessor::copyXmlToBinary (legacy, data);
        hostState (data, false);
        compatible &= matches (skinFromInt (id), id, 1 - id) && followsThemeIcon() == (id == 1);
    }
    check (compatible, "T13.6 Legacy plugin states reset only the loaded family and respect a manual icon at index zero");
    restoreSkin (SkinId::pixelClassic, 1, 1);
    hostState (data, true);
    restoreSkin (SkinId::pinkXP, 0, 0);
    hostState (data, false);
    check (matches (SkinId::pixelClassic, 1, 1) && getSkinVariant (SkinId::pixelClassic) == 0,
           "T13.7 VST3 keeps Pixel Classic separate from the remembered Luna and Mercury finishes");
    const auto vis = getBackdropVisibility();
    bool overlays = true;
    int cases = 0;
    for (int theme = 0; theme <= (int) ThemeId::blackPink; ++theme)
    {
        if (theme == (int) ThemeId::custom) continue;
        applyTheme ((ThemeId) theme);
        const auto palette = getCurrentThemeSpec();
        for (auto mode : { BackdropMode::normal, BackdropMode::greenScreen, BackdropMode::transparent,
                           BackdropMode::transparentClickThrough })
        {
            applyBackdropMode (mode);
            for (int id = 9; id <= 17; ++id)
            {
                const auto skin = (SkinId) id;
                restoreSkin (skin, 1, 1);
                overlays &= getCurrentThemeSpec().canonicalEquals (palette) && getBackdropMode() == mode
                         && getSkinTokens().isChromaKey == (mode != BackdropMode::normal)
                         && ! getSkinTokens().hasCanvasFx() && matches (skin, 1, 1);
                juce::Image desktopImage (juce::Image::ARGB, 96, 54, true, juce::SoftwareImageType {});
                { juce::Graphics g (desktopImage); drawDesktop (g, desktopImage.getBounds()); }
                const auto sample = desktopImage.getPixelAt (16, 20);
                if (mode == BackdropMode::greenScreen) overlays &= sample == chromaKeyGreen();
                else if (mode == BackdropMode::normal) overlays &= sample.isOpaque();
                else overlays &= sample.isTransparent();
                ++cases;
            }
        }
    }
    check (overlays && cases == 432, "T13.7b Nine finishes x twelve palettes x four backdrops keep separate colour and keying state");
    setBackdropVisibility (vis);
    applyBackdropMode (BackdropMode::normal);
    for (int id = 9; id <= 17; ++id)
    {
        auto skin = (SkinId) id;
        restoreSkin (skin, 1, 1);
        applyTheme (ThemeId::starlight);
        hostState (data, true);
        restoreSkin (SkinId::pinkXP, 0, 0);
        applyTheme (ThemeId::paperGrey);
        hostState (data, false);
        check (matches (skin, 1, 1) && getCurrentThemeId() == ThemeId::starlight && getSkinVariant (skin) == 0,
               "T13.8 VST3 round-trip retains palette and both saved variants for " + juce::String (id));
    }
    menu::setMatchColours (wasMatching);
}

void testStyleMigrationAndMatching()
{
    using namespace PinkXP;
    namespace menu = y2k::ui::skinMenu;
    using y2k::preset::PresetKind;
    const bool wasMatching = menu::matchColours();

    applyStyle ("zh-CN", ThemeId::starlight, SkinId::modern);
    restorePresetDecor (ThemeId::starlight, -1, -1);
    applyTheme (ThemeId::starlight);
    const auto original = getCurrentThemeSpec();
    setFollowsThemeIcon (false);
    restoreThemeIconMode (-1, true);
    const bool local = ! followsThemeIcon();
    restoreThemeIconMode (-1);
    bool migration = local && followsThemeIcon() && ! y2k::prefs::getBool ("followThemeIcon", true);
    applyThemeFromSpec (original, "Unedited");
    restoreThemeIconMode (-1);
    migration &= followsThemeIcon();
    auto manual = original;
    manual.titleIcon = original.titleIcon == 0 ? 7 : 0;
    applyThemeFromSpec (manual, "Icon only");
    restoreThemeIconMode (-1);
    migration &= ! followsThemeIcon();
    restoreThemeIconMode (1);
    migration &= followsThemeIcon() && getCurrentThemeSpec().titleIcon == manual.titleIcon;
    check (migration, "T16.1 Old default, edited and explicitly opted-in icons are independent of local preferences");

    manual.titleIcon = 7;
    setFollowsThemeIcon (false);
    applyThemeFromSpec (manual, "My palette");
    menu::setMatchColours (true);
    bool matched = true;
    for (int choice : menu::browseOrder())
    {
        const auto previous = getCurrentThemeSpec();
        matched &= menu::applyChoice (choice);
        const auto skin = getCurrentSkin();
        auto spec = skinPaletteSpec (skin, getSkinVariant (skin));
        if (! spec) { matched = false; continue; }
        spec->titleIcon = 7;
        matched &= getCurrentThemeSpec().canonicalEquals (*spec) && ! followsThemeIcon()
                && menu::themePaletteSelected();
        for (const auto& fixed : getAllThemes()) matched &= ! menu::fixedPaletteSelected (fixed.id);
        if (skin == SkinId::pixelClassic)
            matched &= getCurrentThemeId() == ThemeId::blackPink;
        if (choice == 5 || choice == 6)
            matched &= getCurrentThemeId() == (choice == 5 ? ThemeId::cyberLilac : ThemeId::jungle);
        if (choice == 3)
        {
            const auto graphite = juce::Colour (0xffacafae);
            bool ramp = usesPaperPair() && chartRamp[1] == graphite;
            applySkin (SkinId::neon);
            ramp &= chartRamp[1] != graphite;
            applySkin (SkinId::modern);
            check (ramp && chartRamp[1] == graphite, "T16.2a Paper middle tones apply only to the paired modern skin");
        }
        const auto generation = getAppearanceGeneration();
        matched &= menu::applyChoice (choice) && menu::applyChoice (menu::matchColoursItem)
                && generation == getAppearanceGeneration();
        matched &= PalettePanel::undoPreviousPalette() && getCurrentThemeSpec().canonicalEquals (previous);
    }
    check (matched, "T16.2 All eighteen matching palettes preserve manual icons and support colour undo");
    if (auto modern = skinPaletteSpec (SkinId::modern, 0))
    {
        applySkin (SkinId::modern);
        applyThemeFromSpec (y2kpal::switchSpecBrightness (*modern, y2kpal::Brightness::Dark), "Dark paper");
        const auto marker = Paper::accent();
        check (marker.getRed() > marker.getGreen() + 40 && marker.getRed() > marker.getBlue() + 40
               && Paper::paper().getPerceivedBrightness() < .5f,
               "T16.2c Dark paper keeps a distinct red-orange marker over a dark surface");
    }

    VirtuPetModule::ScopedDeferInitialRoleLoad deferPetPng;
    ScopedStandaloneWrapper standalone;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (! ed) { check (false, "T16 Editor creation"); return; }
    juce::String err;
    y2k::preset::ApplyOptions options;
    options.allowWindowResize = false;
    applyThemeFromSpec (manual, "My palette");
    restoreSkin (SkinId::chrome, 1, 1);
    setFollowsThemeIcon (false);
    const auto captured = ed->captureCurrentWorkshopPreset (PresetKind::fullSetup, "Test", false);
    auto legacy = ed->captureCurrentWorkshopPreset (PresetKind::paletteOnly, "Test", false);
    check (captured.theme.includeSkin && ! legacy.theme.includeSkin,
           "T16.2b Only full desktop captures include the active skin by default");
    auto& theme = legacy.theme;
    theme.isCustom = false;
    theme.themeId = (int) ThemeId::starlight;
    theme.skinId = (int) SkinId::pinkXP;
    theme.includeSkin = true;
    theme.skinVariant = -1;
    theme.followThemeIcon = -1;
    theme.decorActive = false;
    check (ed->applyWorkshopPresetPackage (legacy, err, options) && followsThemeIcon()
           && getCurrentSkin() == SkinId::pinkXP && getSkinVariant (SkinId::pinkXP) == 0
           && getSkinVariant (SkinId::chrome) == 1 && getCurrentThemeId() == ThemeId::starlight,
           "T16.3 Old Workshop palette uses first variant without substituting paired colours");
    const auto workshopColours = getCurrentThemeSpec();
    check (menu::matchColours() && menu::applyChoice (menu::legacyPixelItem)
           && getCurrentSkin() == SkinId::pixelClassic && getCurrentThemeId() == ThemeId::starlight
           && getCurrentThemeSpec().canonicalEquals (workshopColours) && followsThemeIcon()
           && menu::matchColours() && theme.skinId == 0 && theme.skinVariant == -1
           && ! menu::applyChoice (menu::legacyPixelItem),
           "T16.3e The legacy pixel action keeps the imported palette, preferences and source package intact");
    for (const auto skin : { SkinId::neon, SkinId::crt })
    {
        theme.skinId = static_cast<int> (skin);
        check (ed->applyWorkshopPresetPackage (legacy, err, options) && followsThemeIcon()
               && getCurrentSkin() == skin && getCurrentThemeId() == ThemeId::starlight,
               skin == SkinId::neon ? "T16.3a Old Neon Workshop palette stays intact"
                                    : "T16.3b Old CRT Workshop palette stays intact");
    }
    theme.skinId = (int) SkinId::pinkXP;
    theme.skinVariant = 1;
    check (ed->applyWorkshopPresetPackage (legacy, err, options) && getCurrentSkin() == SkinId::pinkXP
           && getSkinVariant (SkinId::pinkXP) == 1 && getCurrentThemeId() == ThemeId::starlight,
           "T16.3c Old Workshop skin 0 and variant 1 still open Luna Desktop");
    theme.skinId = (int) SkinId::pixelClassic;
    theme.skinVariant = -1;
    check (ed->applyWorkshopPresetPackage (legacy, err, options) && getCurrentSkin() == SkinId::pixelClassic
           && getSkinVariant (SkinId::pinkXP) == 1 && getSkinVariant (SkinId::chrome) == 1
           && getCurrentThemeId() == ThemeId::starlight && followsThemeIcon(),
           "T16.3d Pixel Classic imports keep the Workshop palette and both local variant choices");
    for (int id = 9; id <= 17; ++id)
    {
        theme.skinId = id;
        check (ed->applyWorkshopPresetPackage (legacy, err, options) && getCurrentSkin() == (SkinId) id
               && getSkinVariant (SkinId::pinkXP) == 1 && getSkinVariant (SkinId::chrome) == 1
               && getCurrentThemeId() == ThemeId::starlight && followsThemeIcon(),
               "T16.3f Imported palette independent of auto-match for style " + juce::String (id));
    }
    theme.skinId = (int) SkinId::pinkXP;
    theme.includeSkin = false;
    theme.decorActive = true;
    theme.presetIcon = 0;
    restoreSkin (SkinId::chrome, 1, 1);
    check (ed->applyWorkshopPresetPackage (legacy, err, options) && ! followsThemeIcon()
           && getCurrentThemeSpec().titleIcon == 0 && getCurrentSkin() == SkinId::chrome
           && getSkinVariant (SkinId::chrome) == 1 && getSkinVariant (SkinId::pinkXP) == 1,
           "T16.4 A colour-only import protects manual icons and both local style preferences");
    restoreThemeIconMode (1);
    restoreSkin (SkinId::glass, 0, 0);
    check (captured.theme.followThemeIcon == 0 && captured.theme.skinVariant == 1
           && ed->applyWorkshopPresetPackage (captured, err, options) && ! followsThemeIcon()
           && getCurrentThemeSpec().canonicalEquals (manual) && getCurrentSkin() == SkinId::chrome
           && getSkinVariant (SkinId::chrome) == 1,
           "T16.5 Current Workshop capture restores exact colours, icon mode and variant");
    const juce::TemporaryFile archive (".settings");
    const auto& file = archive.getFile();
    const auto xml = "<PROPERTIES><VALUE name=\"ui.themeId\" val=\"" + juce::String ((int) ThemeId::starlight)
                   + "\"/><VALUE name=\"ui.skinId\" val=\"1\"/></PROPERTIES>";
    check (file.replaceWithText (xml) && ed->hotLoadLocalArchiveFile (file, err)
           && getCurrentSkin() == SkinId::chrome && getSkinVariant (SkinId::chrome) == 0
           && getCurrentThemeId() == ThemeId::starlight && followsThemeIcon(),
           "T16.6 Old local archives choose first metal, default icon mode and original palette");
    applyThemeFromSpec (manual, "Local");
    restoreSkin (SkinId::pinkXP, 1, 1);
    setFollowsThemeIcon (false);
    const bool exported = ed->exportLocalSettingsFileFromEditor (file, err);
    applyTheme (ThemeId::paperGrey);
    restoreSkin (SkinId::glass, 0, 0);
    restoreThemeIconMode (1);
    check (exported && ed->hotLoadLocalArchiveFile (file, err) && getCurrentSkin() == SkinId::pinkXP
           && getSkinVariant (SkinId::pinkXP) == 1 && getSkinVariant (SkinId::chrome) == 1
           && getCurrentThemeSpec().canonicalEquals (manual) && ! followsThemeIcon(),
           "T16.7 New local archives preserve icon intent, both variants and edited colours");
    const auto beforeSwitch = file.loadFileAsString();
    check (menu::applyChoice (menu::legacyPixelItem) && getCurrentSkin() == SkinId::pixelClassic
           && menu::matchColours() && getCurrentThemeSpec().canonicalEquals (manual)
           && getSkinVariant (SkinId::pinkXP) == 1 && ! followsThemeIcon() && beforeSwitch == file.loadFileAsString(),
           "T16.7a The Luna shortcut preserves the hand-tuned palette, icon mode and original file");
    const bool savedPixel = ed->exportLocalSettingsFileFromEditor (file, err);
    restoreSkin (SkinId::pinkXP, 0, 0);
    applyTheme (ThemeId::paperGrey);
    restoreThemeIconMode (1);
    check (savedPixel && ed->hotLoadLocalArchiveFile (file, err) && getCurrentSkin() == SkinId::pixelClassic
           && getSkinVariant (SkinId::pinkXP) == 1 && getSkinVariant (SkinId::chrome) == 1
           && getCurrentThemeSpec().canonicalEquals (manual) && ! followsThemeIcon(),
           "T16.8 Pixel Classic archives keep edited colours and the manual icon even with matching enabled");
    for (int id = 9; id <= 17; ++id)
    {
        restoreSkin ((SkinId) id, 1, 1);
        const bool ok = ed->exportLocalSettingsFileFromEditor (file, err);
        restoreSkin (SkinId::modern, 0, 0);
        applyTheme (ThemeId::paperGrey);
        restoreThemeIconMode (1);
        check (ok && ed->hotLoadLocalArchiveFile (file, err) && getCurrentSkin() == (SkinId) id
               && getSkinVariant (SkinId::pinkXP) == 1 && getSkinVariant (SkinId::chrome) == 1
               && getCurrentThemeSpec().canonicalEquals (manual) && ! followsThemeIcon(),
               "T16.8b Local archive keeps edited colours, manual icon and style " + juce::String (id));
    }

    const auto oldPink = "<PROPERTIES><VALUE name=\"ui.themeId\" val=\"" + juce::String ((int) ThemeId::blackPink)
                       + "\"/><VALUE name=\"ui.skinId\" val=\"0\"/></PROPERTIES>";
    check (file.replaceWithText (oldPink) && ed->hotLoadLocalArchiveFile (file, err)
           && getCurrentSkin() == SkinId::pinkXP && getSkinVariant (SkinId::pinkXP) == 0
           && getCurrentThemeId() == ThemeId::blackPink, "T16.9 Old local black/pink has an unambiguous colour and a default variant");

    // Opt-in local fixtures from the 3.6.1 collection. Validate the package through the real
    // loader and apply its appearance in isolation, without launching the bundled player.
    const auto oldCollection = juce::SystemStats::getEnvironmentVariable ("Y2KM_LEGACY_COLLECTION", "");
    if (oldCollection.isNotEmpty())
    {
        for (const auto* folder : { "03_kawaii_pixel_pet_desk", "04_win98_nostalgia_desk" })
        {
            const auto dir = juce::File (oldCollection).getChildFile (folder);
            const auto payload = dir.getChildFile ("payload.xml");
            const auto originalXml = payload.loadFileAsString();
            y2k::preset::PresetPackage imported;
            const int id = folder[1] == '3' ? 0 : 7;
            auto* workspace = ed->getWorkspace();
            bool ok = y2k::preset::loadPackageFromDirectory (dir, imported, err) && workspace != nullptr
                   && imported.kind == PresetKind::fullSetup && imported.theme.includeSkin
                   && imported.theme.skinId == 0 && imported.theme.themeId == id
                   && ! originalXml.contains ("skinVariant=");
            imported.kind = PresetKind::paletteOnly;
            restoreSkin (SkinId::pinkXP, 1, 1);
            ok = ok && ed->applyWorkshopPresetPackage (imported, err, options)
                && getCurrentSkin() == SkinId::pinkXP && getSkinVariant (SkinId::pinkXP) == 0
                && (int) getCurrentThemeId() == id;
            auto before = getCurrentThemeSpec();
            ok = ok && workspace->previewVisualStyle (menu::legacyPixelItem)
                 && getCurrentSkin() == SkinId::pixelClassic && getCurrentThemeSpec().canonicalEquals (before)
                 && workspace->previewVisualStyle (menu::mercury)
                 && workspace->selectVisualStyle (menu::restoreStyleItem)
                 && getCurrentSkin() == SkinId::pinkXP && getSkinVariant (SkinId::pinkXP) == 0
                 && getCurrentThemeSpec().canonicalEquals (before)
                 && ed->exportLocalSettingsFileFromEditor (file, err);
            applyTheme (ThemeId::paperGrey);
            ok = ok && ed->hotLoadLocalArchiveFile (file, err) && getCurrentThemeSpec().canonicalEquals (before)
                 && getCurrentSkin() == SkinId::pinkXP && getSkinVariant (SkinId::pinkXP) == 0
                 && originalXml == payload.loadFileAsString();
            if (! ok) std::fprintf (stderr, "Legacy appearance %s: %s\n", folder, err.toRawUTF8());
            check (ok, id == 0 ? "T16.10 Kawaii 3.6.1 theme import, try, restore and reload"
                               : "T16.11 Win98 3.6.1 theme import, try, restore and reload");
        }
    }
    menu::setMatchColours (wasMatching);
}

void testToolbarReadoutMargins()
{
    using namespace PinkXP;
    const auto oldScale = uiScale();
    bool layout = true, colours = true, readout = true, styleAccess = true;
    int samples = 0;
    for (const auto* language : {"zh-CN", "zh-TW", "en", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU"})
    {
        applyStyle (language, ThemeId::starlight, SkinId::chrome);
        layout &= y2k::i18n::getCurrentLanguageCode() == language;
        for (int finish : {0, 1})
        {
            applySkinVariant (SkinId::chrome, finish);
            ModuleWorkspace ws;
            ws.setLookAndFeel (&getPinkXPLookAndFeel());
            ws.onOpenShareCardClicked = [] {};
            ws.onWorkshopClicked = [] {};
            ws.setWorkshopUiVisible (true);
            ws.setLayoutPresetUiVisible (true);
            ws.setAudioSourceUiVisible (true);
            ws.setMeasuredFps (59.5f);
            auto* bar = dynamic_cast<ThemeSwatchBar*> (ws.findChildWithID ("footer-palette"));
            auto* audio = ws.findChildWithID ("source-gain");
            auto* shop = ws.findChildWithID ("footer-workshop");
            auto* style = bar != nullptr ? dynamic_cast<juce::Button*> (bar->findChildWithID ("footer-style")) : nullptr;
            auto& presets = ws.getLayoutPresetDropdownForTest();
            if (bar == nullptr || audio == nullptr || shop == nullptr || style == nullptr) { layout = false; continue; }
            int styleOpens = 0, paletteOpens = 0;
            ws.onStyleStripRequested = [&] (ModuleWorkspace::StyleOrigin origin) { if (origin == ModuleWorkspace::StyleOrigin::footer) ++styleOpens; };
            bar->onPreviewClicked = [&] { ++paletteOpens; };
            for (float density : {0.85f, 1.f, 1.5f})
            {
                setUiScale (density);
                for (int height : {420, 180})
                for (int width : {1136, 760, 410, 360, 240})
                {
                    ws.setSize (ui (width), ui (height));
                    ws.resized();
                    const auto tb = ws.getToolbarArea();
                    const auto share = ws.getShareTriggerBounds();
                    layout &= tb.getHeight() == ui (height == 420 ? 34 : 28)
                           && audio->getHeight() == ui (height == 420 ? 24 : 22)
                           && presets.getHeight() == audio->getHeight();
                    layout &= bar->isVisible() && audio->isVisible() && presets.isVisible()
                           && !share.isEmpty() && tb.contains (share) && tb.contains (audio->getBounds())
                           && tb.contains (bar->getBounds()) && tb.contains (presets.getBounds())
                           && bar->getRight() <= presets.getX() && presets.getRight() <= share.getX()
                           && share.getRight() <= audio->getX();
                    if (shop->isVisible())
                        layout &= shop->getX() >= presets.getRight() && shop->getRight() <= share.getX();
                    for (auto* c : ws.getChildren())
                    {
                        if (!c->isVisible()) continue;
                        if (auto* combo = dynamic_cast<juce::ComboBox*> (c)) layout &= combo == &presets;
                        if (auto* b = dynamic_cast<juce::Button*> (c)) layout &= b->getButtonText() != "Grid";
                    }
                    bar->mouseMove (makeSynthMouse (*bar, { ui (10), bar->getHeight() / 2 }, false));
                    colours &= bar->getTooltip().contains (
                        y2k::trf ("Palette: {0}", y2k::tr (getCurrentTheme().displayName)));
                    if (width == 1136)
                        colours &= bar->getVisibleSwatchCountForTest() == (height == 420 ? 12 : 8) && shop->isVisible();
                    if (width == 410) colours &= bar->getVisibleSwatchCountForTest() == 4;
                    if (width >= 410)
                    {
                        styleAccess &= style->isVisible() && bar->getLocalBounds().contains (style->getBounds())
                                    && style->getButtonText() == y2k::ui::skinMenu::currentName()
                                    && style->getTitle() == y2k::trf ("Style: {0}", y2k::ui::skinMenu::currentName())
                                    && bar->getTitle() == y2k::ui::skinMenu::activePaletteLabel()
                                    && bar->getComponentAt (style->getBounds().getCentre()) == style;
                        if (style->onClick) style->onClick();
                        bar->mouseDown (makeSynthMouse (*bar, {ui (10), bar->getHeight()/2}));
                    }
                    readout &= ws.getMeasuredFpsDisplay() == "59.5 fps"
                            && ws.getOnboardingSpotlightBounds (ModuleWorkspace::OnboardingSpotlightTarget::audioSource)
                                .contains (audio->getBounds());
                    ++samples;
                }
            }
            styleAccess &= styleOpens == 18 && paletteOpens == 18;
            ws.onStyleStripRequested = {};
            bar->onPreviewClicked = {};
            ws.setLookAndFeel (nullptr);
        }
    }
    check (layout && samples == 480, "T17.1 Both footer heights stay ordered without overlap across languages, widths and finishes",
           "samples=" + juce::String (samples));
    check (colours && readout, "T17.2 Palette scales from 12 to 4 chips, FPS stays live, audio spotlight follows the merged button");
    check (styleAccess, "T17.2b Independent style and palette names and actions remain accessible at 410px and above");

    setUiScale (1.f);
    int gainEvents = 0;
    ModuleWorkspace ws;
    // Snapshot restoration requires the same module factory hook the editor installs.
    ws.setModuleFactory ([] (ModuleType) -> std::unique_ptr<ModulePanel> { return nullptr; });
    ws.onInputGainChanged = [&] (float) { ++gainEvents; };
    ws.setSize (1136, 520);
    ws.setAudioSourceUiVisible (true);
    juce::Array<ModuleWorkspace::AudioSourceItem> items;
    items.add ({ "Output", "loopback:default", true });
    items.add ({ "Microphone", "input:default", false });
    ws.setAudioSourceItems (items, "loopback:default");
    juce::StringArray requests;
    ws.onAudioSourceListRequested = [&] (const juce::String& menu)
    {
        requests.add (menu);
        // Simulate the targets disappearing on refresh. This exercises the real
        // menu dispatch path without displaying any native popup in a test.
        ws.setAudioSourceItems (items, "loopback:default");
    };
    ws.resetUndoHistory();
    auto* trigger = dynamic_cast<juce::Button*> (ws.findChildWithID ("source-gain"));
    if (trigger != nullptr) trigger->onClick();
    auto* panel = ws.findChildWithID ("source-gain-panel");
    bool actions = panel != nullptr && ws.isGainPopupVisible();
    if (actions)
    {
        auto* slider = dynamic_cast<juce::Slider*> (panel->findChildWithID ("meter-gain"));
        auto* reset = dynamic_cast<juce::Button*> (panel->findChildWithID ("gain-reset"));
        auto* mic = dynamic_cast<juce::Button*> (panel->findChildWithID ("source-mic"));
        actions &= slider != nullptr && reset != nullptr && mic != nullptr;
        if (actions)
        {
            slider->onDragStart();
            slider->setValue (3., juce::sendNotificationSync);
            slider->setValue (6., juce::sendNotificationSync);
            slider->onDragEnd();
            actions &= ws.getInputGainDb() == 6.f && ws.getUndoDepth() == 1 && gainEvents == 2;
            ws.setAudioSourceItems (items, "input:default");
            actions &= mic->getToggleState() && ws.getInputGainDb() == 6.f && gainEvents == 2;
            reset->onClick();
            actions &= ws.getInputGainDb() == 0.f && gainEvents == 3 && ws.getUndoDepth() == 2;
            actions &= ws.undo() && ws.getInputGainDb() == 6.f && gainEvents == 4;
            actions &= ws.redo() && ws.getInputGainDb() == 0.f && gainEvents == 5;
            actions &= ws.getSelectedAudioSourceId() == "input:default";

            // Device menus: the buttons keep their source name and show the chosen device beside it.
            auto* out  = dynamic_cast<juce::Button*> (panel->findChildWithID ("source-output"));
            auto* apps = dynamic_cast<juce::Button*> (panel->findChildWithID ("source-app"));
            auto* outMenu = dynamic_cast<juce::Button*> (panel->findChildWithID ("source-output-menu"));
            auto* micMenu = dynamic_cast<juce::Button*> (panel->findChildWithID ("source-mic-menu"));
            bool devices = out != nullptr && apps != nullptr && outMenu != nullptr && micMenu != nullptr
                        && ! outMenu->isVisible() && ! micMenu->isVisible() && requests.isEmpty();
            if (devices)
            {
                juce::Array<ModuleWorkspace::AudioSourceItem> perDevice;
                perDevice.add ({ "Default (Desk Mic)", "input:default", false, { ModuleWorkspace::kMicSourceMenu } });
                perDevice.add ({ "USB Interface", "input:device:{in}", false, { ModuleWorkspace::kMicSourceMenu }, true });
                perDevice.add ({ "Default (Speakers)", "loopback:default", true, { ModuleWorkspace::kOutputSourceMenu } });
                perDevice.add ({ "Headphones", "loopback:device:{out}", true, { ModuleWorkspace::kOutputSourceMenu }, true });

                ws.setAudioSourceItems (perDevice, "loopback:default");
                devices &= out->getToggleState() && ! mic->getToggleState() && ! apps->isVisible();
                devices &= ! out->getButtonText().contains ("Speakers") && ! out->getButtonText().endsWith (">");
                auto separateMenu = [panel] (juce::Button& row, juce::Button& menu)
                {
                    return menu.isVisible() && menu.getWantsKeyboardFocus() && menu.getTitle().isNotEmpty()
                        && menu.getTooltip() == menu.getTitle() && row.getTooltip() == row.getTitle()
                        && menu.getWidth() >= ui (28) && row.getRight() <= menu.getX() && row.getY() == menu.getY()
                        && panel->getComponentAt (row.getBounds().getCentre()) == &row
                        && panel->getComponentAt (menu.getBounds().getCentre()) == &menu;
                };
                devices &= separateMenu (*out, *outMenu) && separateMenu (*mic, *micMenu);
                devices &= ws.getSelectedAudioSourceId() == "loopback:default";

                ws.setAudioSourceItems (perDevice, "loopback:device:{out}");
                devices &= out->getToggleState() && ! mic->getToggleState() && out->getButtonText().contains ("Headphones");

                ws.setAudioSourceItems (perDevice, "input:device:{in}");
                devices &= mic->getToggleState() && ! out->getToggleState() && mic->getButtonText().contains ("USB Interface");
                devices &= ws.getSelectedAudioSourceId() == "input:device:{in}";

               #if JUCE_WINDOWS
                juce::StringArray defaults;
                ws.onAudioSourceChanged = [&] (const juce::String& id, bool loopback)
                {
                    defaults.add (id + (loopback ? "/out" : "/in"));
                };
                mic->onClick();
                out->onClick();
                // requestAudioSource defers switching until the next message turn.
                MSG msg {};
                for (int i = 0; i < 256 && defaults.size() < 2 && ::PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
                    ::DispatchMessageW (&msg);
                ws.onAudioSourceChanged = {};
                check (defaults == juce::StringArray { "input:default/in", "loopback:default/out" } && requests.isEmpty(),
                       "T17.3c One click returns to the default device without enumerating targets");
               #endif
                outMenu->onClick();
                ws.setAudioSourceItems (perDevice, "input:device:{in}");
                micMenu->onClick();
                perDevice.add ({ "Player", "app:player.exe", true, { ModuleWorkspace::kAppSourceMenu } });
                ws.setAudioSourceItems (perDevice, "app:player.exe");
                devices &= apps->isVisible() && apps->getToggleState() && apps->getWidth() > mic->getWidth();
                apps->onClick();
                check (requests == juce::StringArray { ModuleWorkspace::kOutputSourceMenu, ModuleWorkspace::kMicSourceMenu,
                                                      ModuleWorkspace::kAppSourceMenu },
                       "T17.3d Each device arrow and the whole app row refresh only their own menu");
                ws.setAudioSourceItems (items, "input:default");
                devices &= ! outMenu->isVisible() && ! micMenu->isVisible() && out->getWidth() == apps->getWidth();
            }
            ws.onAudioSourceListRequested = {};
            check (devices, "T17.3b Selected devices and independently focusable menus keep separate hit targets");

            actions &= ws.dismissAudioPanel() && !ws.isGainPopupVisible();
            ws.setPluginHostMode (true);
            ws.setAudioSourceUiVisible (false);
            trigger->onClick();
            actions &= ws.isGainPopupVisible() && !mic->isVisible() && slider->isVisible();
            ws.dismissAudioPanel();
        }
    }
    check (actions, "T17.3 Gain gesture, source refresh, reset, undo, redo and host-only gain work through a single panel",
           "gain events=" + juce::String (gainEvents) + " undo depth=" + juce::String (ws.getUndoDepth()));
    setUiScale (oldScale);
}

void dumpAudioPanels (const juce::File& dir)
{
    using namespace PinkXP;
    setUiScale (1.f);
    bool ok = dir.createDirectory().wasOk();
    for (auto* lang : { "zh-CN", "en" })
    {
        applyStyle (lang, ThemeId::winXP, SkinId::pinkXP);
        ModuleWorkspace ws;
        ws.setLookAndFeel (&getPinkXPLookAndFeel());
        ws.onOpenShareCardClicked = [] {};
        ws.onWorkshopClicked = [] {};
        ws.setWorkshopUiVisible (true);
        ws.setLayoutPresetUiVisible (true);
        ws.setAudioSourceUiVisible (true);
        ws.setInputGainDb (3.f);
        juce::Array<ModuleWorkspace::AudioSourceItem> items;
        items.add ({ "Microphone", "input:default", false });
        items.add ({ "Output", "loopback:default", true });
        items.add ({ "Music Player", "app:player.exe", true, { "App Audio Capture" } });
        ws.setAudioSourceItems (items, "loopback:default");
        ws.setSize (1136, 460);
        auto* trigger = dynamic_cast<juce::Button*> (ws.findChildWithID ("source-gain"));
        if (trigger != nullptr) trigger->onClick();
        auto* panel = ws.findChildWithID ("source-gain-panel");
        if (panel != nullptr && ws.isGainPopupVisible() && panel->getPeer() == nullptr)
        {
            auto capture = [&] (const char* suffix)
            {
                auto clip = ws.getLocalBounds().withTop (juce::jmax (0, panel->getY() - 6));
                auto img = ws.createComponentSnapshot (clip);
                ok &= savePng (img, dir.getChildFile (juce::String (lang) + "-" + suffix + ".png"));
            };
            capture ("system");
            auto perDevice = items;
            perDevice.getReference (0).submenuPath = { ModuleWorkspace::kMicSourceMenu };
            perDevice.getReference (1).submenuPath = { ModuleWorkspace::kOutputSourceMenu };
            perDevice.insert (2, { "Realtek Digital Output (Realtek USB Audio)", "loopback:device:{out}", true, { ModuleWorkspace::kOutputSourceMenu } });
            ws.setAudioSourceItems (perDevice, "loopback:device:{out}");
            capture ("device");
            ws.setSize (410, 460);
            ws.setAudioSourceItems (items, "app:player.exe");
            capture ("app");
            items.removeLast();
            items.getReference (1).displayName = y2k::tr ("Output (permission needed)");
            items.add ({ y2k::tr ("Open System Settings"), "mac:settings", true });
            items.add ({ y2k::tr ("Retry"), "mac:retry", true });
            ws.setAudioSourceItems (items, "loopback:default");
            capture ("permissions");
            ws.setPluginHostMode (true);
            ws.setAudioSourceUiVisible (false);
            capture ("plugin");
            ws.dismissAudioPanel();
        }
        else ok = false;
        ws.setLookAndFeel (nullptr);
    }
    check (ok, "T17.4 Wrote English and Chinese audio panels without a desktop peer");
}

void testLunaCaptionButtons()
{
    using namespace PinkXP;
    using Glyph = PinkXP::Desktop::Glyph;
    const auto oldScale = uiScale();
    applyStyle ("zh-CN", ThemeId::winXP, SkinId::pinkXP);
    applySkinVariant (SkinId::pinkXP, 1);
    setUiScale (1.f);
    bool edgesOk = true, statesOk = true;
    for (float dpi : { 1.f, 1.25f, 1.5f, 1.75f, 2.f })
    {
        // Odd origins leave the straight edges between pixels at fractional DPI.
        const juce::Rectangle<int> bounds (3, 5, 16, 16);
        const auto render = [&] (Glyph glyph, bool hover = false, bool down = false, bool active = false)
        {
            juce::Image image (juce::Image::ARGB, 48, 48, true, juce::SoftwareImageType {});
            juce::Graphics g (image);
            g.addTransform (juce::AffineTransform::scale (dpi));
            PinkXP::Desktop::drawAction (g, { bounds, glyph, hover, down, active });
            return image;
        };
        const int x = juce::roundToInt (bounds.getX() * dpi);
        const int y = juce::roundToInt (bounds.getY() * dpi);
        const int n = juce::roundToInt (bounds.getWidth() * dpi);
        const juce::Rectangle<int> key (x, y, n, n);
        const auto distinct = [&] (const juce::Image& a, const juce::Image& b)
        {
            return countDifferentPixels (a, b, key) > 16;
        };
        for (auto glyph : { Glyph::settings, Glyph::popOut, Glyph::dock, Glyph::close })
        {
            const auto normal = render (glyph);
            const auto hover = render (glyph, true);
            statesOk &= distinct (normal, hover) && distinct (hover, render (glyph, true, true));
            for (int i = n / 3; i < n * 2 / 3; ++i)
            {
                edgesOk &= normal.getPixelAt (x + i, y) == juce::Colours::white
                        && normal.getPixelAt (x + i, y + n - 1) == juce::Colours::white
                        && normal.getPixelAt (x, y + i) == juce::Colours::white
                        && normal.getPixelAt (x + n - 1, y + i) == juce::Colours::white
                        && normal.getPixelAt (x + i, y - 1).isTransparent()
                        && normal.getPixelAt (x - 1, y + i).isTransparent();
            }
        }
        statesOk &= distinct (render (Glyph::popOut), render (Glyph::dock));
        for (auto glyph : { Glyph::settings, Glyph::pin })
        {
            const auto onHover = render (glyph, true, false, true);
            statesOk &= distinct (onHover, render (glyph, true))
                     && distinct (onHover, render (glyph, false, false, true))
                     && distinct (onHover, render (glyph, true, true, true));
        }
    }
    setUiScale (oldScale);
    check (edgesOk, "T18.1 Luna caption keylines stay solid and aligned at 100-200% DPI");
    check (statesOk, "T18.2 Luna separates pop-out, dock and latched controls from hover and press");
}

void testPresetPopupScreens()
{
    using namespace y2k::ui;
    using Rect = juce::Rectangle<int>;
    // Upper-right 1280x720 screen at 150%, with a taskbar. The physical
    // desktop and JUCE origins are deliberately not a scaled pair.
    popup_guard::ResolvedSingleMonitor monitor;
    monitor.scale = 1.5;
    monitor.topLeftPhysical = { 2560, -720 };
    monitor.logicalTotalArea = { 2048, -480, 853, 480 };
    const auto work = preset_popup::toLogical ({ 2560, -720, 1280, 672 }, monitor);
    const auto anchor = preset_popup::toLogical ({ 2800, -120, 180, 36 }, monitor);
    const auto up = preset_popup::chooseSlot (anchor, work, 360, 620);
    check (work == Rect (2048, -480, 853, 448) && anchor == Rect (2208, -80, 120, 24)
           && up.opensUp && up.bounds == Rect (2208, -476, 360, 394)
           && up.forHeight (180) == up.forHeight (900) && work.contains (up.bounds),
           "T19.1 Upper-right 150% popup stays two logical pixels above its button on expand and search");

    bool anchored = true;
    for (double dpi : { 1.0, 1.25, 1.5, 1.75, 2.0 })
    {
        monitor.scale = dpi;
        monitor.topLeftPhysical = { -1920, 0 };
        const int width = juce::roundToInt (1920.0 / dpi);
        monitor.logicalTotalArea = { -width, 0, width, juce::roundToInt (1080.0 / dpi) };
        const auto left = preset_popup::toLogical ({ -1920, 0, 1920, 1040 }, monitor);
        const auto nearEdge = preset_popup::toLogical ({ -160, 80, 140, 36 }, monitor);
        const auto down = preset_popup::chooseSlot (nearEdge, left, 360, 360);
        const auto expanded = down.forHeight (1000);
        anchored &= ! down.opensUp && left.contains (expanded) && expanded.getRight() == -4
                    && expanded.getY() == nearEdge.getBottom() + 2
                    && expanded.getPosition() == down.forHeight (120).getPosition();
    }
    const auto centre = preset_popup::chooseSlot ({ 96, 190, 120, 28 }, { 0, 0, 800, 480 }, 360, 620);
    check (anchored && ! centre.opensUp && centre.bounds == Rect (96, 220, 360, 256),
           "T19.2 Primary and left displays use only the available side and keep the opening direction");

    // The two right-hand monitors meet at physical Y=498 with a 9px X offset.
    // A button near this seam must use the upper display's origin and DPI.
    bool seam = true;
    for (const auto screen : { Rect (0, 0, 3840, 2160), Rect (3840, -942, 2560, 1440),
                               Rect (3849, 498, 3840, 2160) })
    {
        for (double dpi : { 1.0, 1.25, 1.5, 2.0 })
        {
            monitor.topLeftPhysical = screen.getPosition();
            monitor.scale = dpi;
            monitor.logicalTotalArea = { screen.getX() / 2, screen.getY() / 2,
                                         juce::roundToInt (screen.getWidth() / dpi),
                                         juce::roundToInt (screen.getHeight() / dpi) };
            const auto area = preset_popup::toLogical (screen.withTrimmedBottom (48), monitor);
            const auto button = preset_popup::toLogical ({ screen.getX() + 120, screen.getBottom() - 96, 150, 36 }, monitor);
            const auto slot = preset_popup::chooseSlot (button, area, 360, 620);
            const int physicalBottom = screen.getY() + juce::roundToInt (
                (slot.forHeight (920).getBottom() - monitor.logicalTotalArea.getY()) * dpi);
            seam &= slot.opensUp && slot.bounds.getHeight() == 620 && area.contains (slot.bounds)
                    && std::abs (physicalBottom - (screen.getBottom() - 96 - 2 * dpi)) <= 1.0;
        }
    }
    check (seam, "T19.2a Stacked monitors with mismatched physical and logical origins retain the physical button gap");

    // Force the original failure: the utility strip is taller than the popup.
    PresetAccordionState state;
    for (int i = 0; i < 10; ++i)
        state.utilityItems.push_back ({ 100 + i, "Utility " + juce::String (i), false, true });
    state.backdropGroupTitle = "Backdrop";
    for (int i = 0; i < 6; ++i)
        state.backdropItems.push_back ({ 200 + i, "Mode " + juce::String (i), false, true });
    state.backdropItems.front().icon = PresetAccordionIcon::backdropOptions;
    for (int g = 0; g < 6; ++g)
    {
        PresetAccordionGroup group;
        group.title = "Group " + juce::String (g);
        for (int i = 0; i < 10; ++i)
            group.items.push_back ({ 300 + 10 * g + i, "Preset " + juce::String (10 * g + i), false, true });
        state.groups.push_back (std::move (group));
    }

    int action = 0;
    PresetAccordionPopup menu (state, [&] (int id) { action = id; });
    menu.setSize (PinkXP::ui (330), PinkXP::ui (176) + 16);
    auto* vp = findViewportRecursive (menu);
    if (vp == nullptr || vp->getViewedComponent() == nullptr)
    {
        check (false, "T19.3 Short popup has a usable viewport");
        return;
    }
    auto* content = vp->getViewedComponent();
    auto click = [&] (Rect target)
    {
        if (target.isEmpty() || ! vp->getBounds().contains (target))
            return false;
        const auto pt = content->getLocalPoint (&menu, target.getCentre());
        content->mouseUp (makeSynthMouse (*content, pt, false));
        return true;
    };
    const auto search = menu.getSearchBoxBoundsForTest();
    const bool initial = vp->getViewPositionY() > 0 && vp->getVerticalScrollBar().isVisible()
                         && vp->getBounds().contains (menu.getGroupHeaderBoundsForTest (0));
    const bool backdrop = click (menu.getBackdropHeaderBoundsForTest()) && menu.getState().backdropExpanded
                          && menu.getBackdropHeaderBoundsForTest().getY() == vp->getY();
    menu.simulateHoverAtPopupPointForTest (menu.getBackdropOptionsRowBoundsForTest().getCentre());
    const bool flyout = menu.isBackdropOptionsFlyoutVisibleForTest();
    vp->setViewPosition (0, content->getHeight());
    check (flyout && ! vp->getBounds().intersects (menu.getBackdropOptionsRowBoundsForTest())
           && ! menu.isBackdropOptionsFlyoutVisibleForTest(),
           "T19.3a Scrolling the backdrop options out of view closes the flyout without a mouse move");
    const bool category = click (menu.getGroupHeaderBoundsForTest (5)) && menu.getState().isGroupExpanded (5)
                          && menu.getGroupHeaderBoundsForTest (5).getY() == vp->getY()
                          && vp->getBounds().contains (menu.getPresetItemBoundsForTest (5, 2));
    check (initial && backdrop && category && menu.getSearchBoxBoundsForTest() == search,
           "T19.3 Short popup exposes categories upfront and scrolls backdrop and group rows into view");

    menu.setSearchQueryText ("Preset 59");
    const bool filtered = vp->getBounds().contains (menu.getPresetItemBoundsForTest (5, 9));
    menu.setSearchQueryText ({});
    menu.getState().focusedRowIndex = -1;
    menu.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    const bool top = vp->getViewPositionY() == 0;
    menu.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
    const bool last = click (menu.getPresetItemBoundsForTest (5, 9));
    check (filtered && top && last && action == 359 && menu.isDismissed(),
           "T19.4 Filtering, keyboard wrap to the top tool and clicking the last scrolled preset work");

    PalettePanel palette;
    const auto below = palette.floatingBoundsFor ({ 2100, -465, 1, 32 }, work);
    const auto above = palette.floatingBoundsFor (anchor, work);
    check (below.getY() == -431 && above.getBottom() == anchor.getY() - 6
           && below.getHeight() == palette.getHeight() && above.getHeight() == palette.getHeight()
           && work.contains (above) && work.contains (below),
           "T19.5 Palette uses the real toolbar edges on both sides of a negative-Y display");
    palette.setSize (660, 698); // Advanced and My Themes open together.
    const auto shortBounds = palette.floatingBoundsFor (anchor, work);
    juce::Viewport host;
    host.setScrollBarThickness (PinkXP::ui (12));
    host.setBounds (shortBounds);
    host.setViewedComponent (&palette, false);
    host.setViewPosition (0, palette.getHeight());
    check (work.contains (shortBounds) && shortBounds.getBottom() == anchor.getY() - 6
           && host.getVerticalScrollBar().isVisible() && ! host.getHorizontalScrollBar().isVisible()
           && host.getViewArea().getBottom() == palette.getHeight(),
           "T19.6 Expanded palette reaches its bottom actions without shrinking the content");
    host.setViewedComponent (nullptr, false);

    check (PalettePanelScrollTest::run(),
           "T19.6a Advanced opens at its first roles above My Themes, picker returns to its original scroll position");

    const auto drawer = ModulePanel::computeControlDrawerPlacement (
        true, {}, {}, {}, anchor, work.reduced (6), {}, 320, 220, 410, 6, 80, [] (int) { return 375; });
    check (drawer.host == ModulePanel::ControlDrawerPlacement::Host::desktop
           && work.contains (drawer.bounds) && ! drawer.bounds.intersects (anchor),
           "T19.7 A floating module uses its own display for its external drawer");
}

} // namespace

int main (int argc, char** argv)
{
   #if defined(_WIN32)
    _putenv_s ("Y2KM_TEST_MODE", "1");
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
    setenv ("Y2KM_DISABLE_OS_AUTOSTART", "1", 1);
   #endif

    y2k::test::ScopedTestGui juceInit;
    check (y2k::prefs::getString (y2k::ui::skinMenu::matchColoursPref, {}).isEmpty()
           && y2k::ui::skinMenu::matchColours(), "T0.1 Fresh preferences match colours to style by default");
    if (argc == 3 && juce::String (argv[1]) == "--dump-audio")
    {
        ScopedStateGuard guard;
        const auto path = juce::String::fromUTF8 (argv[2]);
        testToolbarReadoutMargins();
        dumpAudioPanels (juce::File::isAbsolutePath (path) ? juce::File (path)
                         : juce::File::getCurrentWorkingDirectory().getChildFile (path));
        return gFailures > 0 ? 1 : 0;
    }
    const juce::String dumpDirStr = juce::SystemStats::getEnvironmentVariable ("Y2KM_DUMP_V37_AUDIT_DIR", "").trim();
    const juce::File dumpDir = dumpDirStr.isNotEmpty()
                                   ? (juce::File::isAbsolutePath (dumpDirStr)
                                          ? juce::File (dumpDirStr)
                                          : juce::File::getCurrentWorkingDirectory().getChildFile (dumpDirStr))
                                   : juce::File {};

    {
        ScopedStateGuard guard;
        runAllTests (dumpDir);
        testSkinVariantMenuAndState();
        testTitleVariants();
        testPaletteLinkedChrome();
        testStyleMigrationAndMatching();
        testToolbarReadoutMargins();
        testLunaCaptionButtons();
        testPresetPopupScreens();
    }

    if (gFailures > 0)
    {
        std::cerr << "FULL_V37_P11_REGRESSION_FAILED count=" << gFailures << "\n";
        return 1;
    }

    std::cout << "FULL_V37_P11_REGRESSION_ALL_OK\n";
    return 0;
}
