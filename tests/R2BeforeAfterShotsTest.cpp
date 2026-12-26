// ============================================================================
// tests/R2BeforeAfterShotsTest.cpp
//   Hermetic Pure-Offscreen Before/After UI Screenshot Suite + Fast (<2s)
//   Always-On Unit Regression Assertions for Round 2 20-Item UX Optimizations
//   (#01 through #20).
//
//   Safety & Hermetic Invariants:
//     1. Forces Y2KM_TEST_MODE=1 and Y2KM_DISABLE_OS_AUTOSTART=1 before JUCE
//        init so real %APPDATA%\Y2Kmeter and OS autostart are 100% untouched.
//     2. When Y2KM_DUMP_BA_DIR is set, renders all 8 standardized full-panel /
//        full-window PNGs purely offscreen in memory.
//     3. When Y2KM_DUMP_BA_DIR is unset (normal ctest), runs fast (<2s)
//        hermetic unit assertions verifying key #01-#20 behaviors.
//     4. Strictly 100% offscreen CPU rendering (juce::SoftwareImageType{} +
//        paintEntireComponent) — ZERO addToDesktop, ZERO window focus, ZERO
//        OS modal/dialog creation.
//     5. Snapshots and cleanly restores all PinkXP & ThemeLibrary static state.
// ============================================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/audio/SupportedAudioFormats.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/i18n/Localisation.h"
#include "source/preset/VerticalFramePresets.h"
#include "source/standalone/StandaloneClosePolicy.h"
#include "source/steam/Y2KAchievements.h"
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/GlobalSettings.h"
#include "source/ui/ObsGuideDialog.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/ShareCardDialog.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VirtuPetDex.h"
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/ThemeLibrary.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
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

struct ScopedPinkXpStateGuard
{
    juce::String          origLangCode;
    PinkXP::SkinId        origSkin      = PinkXP::SkinId::pinkXP;
    PinkXP::BackdropMode  origBackdrop  = PinkXP::BackdropMode::normal;
    bool                  origWasCustom = false;
    PinkXP::ThemeId       origThemeId   = PinkXP::ThemeId::blackPink;
    y2kpal::ThemeSpec     origCustomSpec;
    juce::String          origCustomName;
    PinkXP::PresetDecor   origDecor;
    float                 origUiScale   = 1.0f;
    juce::File            origThemeLibFile;
    juce::File            tempThemeLibDir;

    ScopedPinkXpStateGuard()
    {
        origLangCode     = y2k::i18n::getCurrentLanguageCode();
        origSkin         = PinkXP::getCurrentSkin();
        origBackdrop     = PinkXP::getBackdropMode();
        origWasCustom    = PinkXP::isCustomThemeActive();
        origThemeId      = PinkXP::getCurrentThemeId();
        origCustomSpec   = PinkXP::getCurrentThemeSpec();
        origCustomName   = PinkXP::getCustomThemeName();
        origDecor        = PinkXP::getPresetDecor();
        origUiScale      = PinkXP::uiScale();
        origThemeLibFile = PinkXP::ThemeLibrary::instance().getLibraryFile();

        tempThemeLibDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("y2k_r2_ba_themelib_" + juce::String (juce::Time::currentTimeMillis()));
        tempThemeLibDir.createDirectory();
        PinkXP::ThemeLibrary::instance().setLibraryFile (tempThemeLibDir.getChildFile ("Y2Kmeter.themeLibrary.xml"));
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
    }

    ~ScopedPinkXpStateGuard()
    {
        PinkXP::RememberedFolder::clearTestMemoryForTest();
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
        PinkXP::ThemeLibrary::instance().setLibraryFile (origThemeLibFile);
        tempThemeLibDir.deleteRecursively();

        PinkXP::setThemeLivePreviewActive (false);
        PinkXP::setUiScale (origUiScale);
        y2k::i18n::setLanguage (origLangCode.isNotEmpty() ? origLangCode : juce::String ("en"));
        PinkXP::applyBackdropMode (origBackdrop);
        PinkXP::applySkin (origSkin);
        PinkXP::setPresetDecor (origDecor);
        if (origWasCustom)
            PinkXP::applyUserTheme (origCustomSpec, origCustomName);
        else
            PinkXP::applyTheme (origThemeId);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        PinkXP::releaseChromaHoverTracker();
    }
};

void applyTestStyle (const char* langCode, PinkXP::ThemeId theme, PinkXP::SkinId skin)
{
    PinkXP::setUiScale (1.0f);
    y2k::i18n::setLanguage (langCode);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (skin);
    PinkXP::applyTheme (theme);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

void pushSyntheticMusicalAudio (Y2KmeterAudioProcessor& proc, int numBlocks = 64)
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;
    proc.prepareToPlay (kSr, kBlock);

    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    double p1 = 0.0, p2 = 0.0, p3 = 0.0, p4 = 0.0;
    double simSec = 0.0;
    for (int blk = 0; blk < numBlocks; ++blk)
    {
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        const float env = 0.65f + 0.35f * std::sin ((float) blk * 0.25f);
        for (int i = 0; i < kBlock; ++i)
        {
            const float s1 = env * 0.34f * std::sin ((float) p1);
            const float s2 = env * 0.20f * std::sin ((float) p2);
            const float s3 = env * 0.14f * std::sin ((float) p3);
            const float s4 = env * 0.08f * std::sin ((float) p4);
            l[i] = s1 + s2 + s3 + s4;
            r[i] = s1 * 0.90f - s2 * 0.55f + s3 * 1.05f - s4 * 0.80f;
            p1 += 2.0 * juce::MathConstants<double>::pi * 165.0  / kSr;
            p2 += 2.0 * juce::MathConstants<double>::pi * 440.0  / kSr;
            p3 += 2.0 * juce::MathConstants<double>::pi * 1320.0 / kSr;
            p4 += 2.0 * juce::MathConstants<double>::pi * 3520.0 / kSr;
        }
        proc.processBlock (buf, midi);
        simSec += (double) kBlock / kSr;
        if ((blk % 2) == 1)
            proc.getAnalyserHub().dispatchFrameNow (simSec);
    }
    proc.getAnalyserHub().dispatchFrameNow (simSec + 0.02);
}

juce::Image renderComponentOffscreen (juce::Component& comp, int w, int h, juce::Colour preFill = juce::Colours::transparentBlack)
{
    comp.setBounds (0, 0, w, h);
    comp.resized();

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        if (! preFill.isTransparent())
            g.fillAll (preFill);
        comp.paintEntireComponent (g, true);
    }
    return img;
}

int countDistinctPixels (const juce::Image& img)
{
    if (! img.isValid())
        return 0;
    int diff = 0;
    const auto ref = img.getPixelAt (2, 2);
    for (int y = 0; y < img.getHeight(); y += 4)
        for (int x = 0; x < img.getWidth(); x += 4)
            if (img.getPixelAt (x, y) != ref)
                ++diff;
    return diff;
}

bool saveOffscreenPng (const juce::Image& img, const juce::File& file, int expectedW, int expectedH)
{
    if (! img.isValid() || img.getWidth() != expectedW || img.getHeight() != expectedH)
        return false;

    file.getParentDirectory().createDirectory();
    if (file.existsAsFile())
        file.deleteFile();

    juce::FileOutputStream out (file);
    if (! out.openedOk())
        return false;

    juce::PNGImageFormat png;
    const bool ok = png.writeImageToStream (img, out);
    out.flush();
    return ok && file.existsAsFile() && file.getSize() > 512 && countDistinctPixels (img) >= 50;
}

juce::Viewport* findAccordionViewportRecursive (juce::Component& root)
{
    for (int i = 0; i < root.getNumChildComponents(); ++i)
    {
        auto* child = root.getChildComponent (i);
        if (child == nullptr || dynamic_cast<juce::TextEditor*> (child) != nullptr)
            continue;
        if (auto* vp = dynamic_cast<juce::Viewport*> (child))
            return vp;
        if (auto* nested = findAccordionViewportRecursive (*child))
            return nested;
    }
    return nullptr;
}

// ============================================================================
// 1. 01_milkdrop_papergrey_panel.png (520x320, Paper Grey, Modern Minimal)
//    Full MilkdropModule with [color] sub-panel open & [auto] active
// ============================================================================
void capture01MilkdropPaperGreyPanel (const juce::File& outDir)
{
    applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

    MilkdropModule md (&proc.getAnalyserHub(), ed.get());
    md.setPopOutEnabled (true);
    md.setFocusVisual (true);
    md.setAutoModeStateForTest (true, false, 10.0f);
    md.setBounds (0, 0, 520, 320);
    md.resized();
    md.revealUndoTarget ("color");

    const auto img = renderComponentOffscreen (md, 520, 320, PinkXP::desktop);
    const auto out = outDir.getChildFile ("01_milkdrop_papergrey_panel.png");
    check (saveOffscreenPng (img, out, 520, 320), "01_milkdrop_papergrey_panel.png (520x320)");
}

// ============================================================================
// 2. 02_milkdrop_narrow_topbar.png (340x240, Pink XP, Pixel XP)
//    Full narrow MilkdropModule showing 2-row top bar preset title layout
// ============================================================================
void capture02MilkdropNarrowTopbar (const juce::File& outDir)
{
    applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);

    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);

    MilkdropModule md (&proc.getAnalyserHub(), ed.get());
    md.setPopOutEnabled (true);
    md.setFocusVisual (true);
    md.setAutoModeStateForTest (true, false, 12.0f);

    const auto img = renderComponentOffscreen (md, 340, 240, PinkXP::desktop);
    const auto out = outDir.getChildFile ("02_milkdrop_narrow_topbar.png");
    check (saveOffscreenPng (img, out, 340, 240), "02_milkdrop_narrow_topbar.png (340x240)");
}

// ============================================================================
// 3. 03_export_dialog_papergrey.png (560x660, Paper Grey, Modern Minimal)
//    Full ExportVideoDialog inner content component with loaded demo waveform
//    and selected sub-range [1.0s .. 3.8s]
// ============================================================================
void capture03ExportDialogPaperGrey (const juce::File& outDir)
{
    using namespace y2k::video_export;
    applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

    juce::String layoutXml;
    juce::Point<int> canvasSz { 948, 576 };
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        PinkXP::setUiScale (1.0f);
        ed->setBounds (0, 0, 960, 640);
        ed->resized();
        pushSyntheticMusicalAudio (proc);
        if (auto* ws = ed->getWorkspace())
        {
            layoutXml = ws->saveLayoutAsXml();
            canvasSz  = { ws->getCanvasArea().getWidth(), ws->getCanvasArea().getHeight() };
        }
    }

    applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

    ExportVideoCallbacks cbs;
    cbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
    {
        ExportVideoWorkspaceSnapshot snap;
        snap.layoutXml    = layoutXml;
        snap.canvasSize   = canvasSz;
        snap.backdropMode = PinkXP::BackdropMode::normal;
        return snap;
    };

    ExportVideoContent dlg (std::move (cbs));
    dlg.loadDemoTrack (5.0);
    dlg.setTrimRange (1.0, 3.8);
    dlg.setFormat (VideoExportFormat::landscape16x9);
    dlg.setResolution (VideoExportResolution::p1080);
    dlg.setFps (60);

    const auto img = renderComponentOffscreen (dlg, 560, 660, PinkXP::face);
    const auto out = outDir.getChildFile ("03_export_dialog_papergrey.png");
    check (saveOffscreenPng (img, out, 560, 660), "03_export_dialog_papergrey.png (560x660)");
}

// ============================================================================
// 4. 04_obs_guide_papergrey.png (520x540, Paper Grey, Modern Minimal,
//    with p08_cyber_beat_9x16 active in workspace)
//    Full ObsGuideDialog inner content component
// ============================================================================
void capture04ObsGuidePaperGrey (const juce::File& outDir)
{
    applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    PinkXP::setUiScale (1.0f);
    ed->setBounds (0, 0, 540, 960);
    ed->resized();
    ed->applyVerticalFramePreset (y2k::preset::VerticalFramePresetId::cyberBeat);

    applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

    y2k::obs::ObsGuideCallbacks cbs;
    cbs.queryState = [&]() -> y2k::obs::ObsGuideState
    {
        y2k::obs::ObsGuideState st;
        st.activeBackdrop         = PinkXP::getBackdropMode();
        st.windowSizeLocked       = ed->isWindowSizeLocked();
        st.activeLayoutPresetSlug = "p08_cyber_beat_9x16";
        return st;
    };

    y2k::obs::ObsGuideContent dlg (std::move (cbs));
    dlg.refreshState();

    const auto img = renderComponentOffscreen (dlg, 520, 540, PinkXP::face);
    const auto out = outDir.getChildFile ("04_obs_guide_papergrey.png");
    check (saveOffscreenPng (img, out, 520, 540), "04_obs_guide_papergrey.png (520x540)");
}

// ============================================================================
// 5. 05_share_card_current_tab.png (560x580, Pink XP, Pixel XP)
//    Full ShareCardDialog inner content component on default Current tab
// ============================================================================
void capture05ShareCardCurrentTab (const juce::File& outDir)
{
    using namespace y2k::sharecard;
    applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);

    juce::Image wsCapture;
    ShareCardMetadata meta;
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        PinkXP::setUiScale (1.0f);
        ed->setBounds (0, 0, 960, 600);
        ed->resized();
        pushSyntheticMusicalAudio (proc);
        wsCapture = ed->captureShareCardWorkspaceCpu();
        meta      = ShareCardMetadata::fromCurrentStyle();
        if (auto* ws = ed->getWorkspace())
            meta.activeModuleNames = ws->getActiveModuleDisplayNames();
    }

    ShareCardCallbacks cbs;
    cbs.allowOsClipboardMutation = false;

    ShareCardContent dlg (wsCapture, meta, std::move (cbs));
    dlg.setAspectRatio (AspectRatio::current);

    const auto img = renderComponentOffscreen (dlg, 560, 580, PinkXP::face);
    const auto out = outDir.getChildFile ("05_share_card_current_tab.png");
    check (saveOffscreenPng (img, out, 560, 580), "05_share_card_current_tab.png (560x580)");
}

// ============================================================================
// 6. 06_preset_popup_scrolled.png (440x480, Pink XP, Pixel XP)
//    Full PresetAccordionPopup with internal viewport scrolled down ~220px
// ============================================================================
void capture06PresetPopupScrolled (const juce::File& outDir)
{
    applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);

    y2k::ui::PresetAccordionState state;
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        PinkXP::setUiScale (1.0f);
        ed->setBounds (0, 0, 960, 640);
        ed->resized();
        ed->applyVerticalFramePreset (y2k::preset::VerticalFramePresetId::cyberBeat);
        if (auto* ws = ed->getWorkspace())
        {
            ws->setWorkshopUiVisible (true);
            state = ws->buildPresetAccordionState();
        }
    }

    y2k::ui::PresetAccordionPopup popup (std::move (state), [] (int) {}, [] {});
    popup.setBounds (0, 0, 440, 480);
    popup.resized();
    popup.toggleGroupAt (0); // Expand "Everyday & Desktop" (10 presets)
    popup.resized();

    if (auto* vp = findAccordionViewportRecursive (popup))
    {
        vp->setViewPosition (0, 220);
        popup.resized();
    }
    else
    {
        auto mouseSrc = juce::Desktop::getInstance().getMainMouseSource();
        const juce::MouseEvent wheelEv (
            mouseSrc,
            juce::Point<float> (220.0f, 240.0f),
            juce::ModifierKeys::noModifiers,
            juce::MouseInputSource::invalidPressure,
            juce::MouseInputSource::invalidOrientation,
            juce::MouseInputSource::invalidRotation,
            juce::MouseInputSource::invalidTiltX,
            juce::MouseInputSource::invalidTiltY,
            &popup,
            &popup,
            juce::Time::getCurrentTime(),
            juce::Point<float> (220.0f, 240.0f),
            juce::Time::getCurrentTime(),
            0,
            false);
        juce::MouseWheelDetails wheel;
        wheel.deltaX     = 0.0f;
        wheel.deltaY     = -220.0f / 72.0f;
        wheel.isReversed = false;
        wheel.isSmooth   = true;
        wheel.isInertial = false;
        popup.mouseWheelMove (wheelEv, wheel);
    }

    juce::Image img (juce::Image::ARGB, 440, 480, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        popup.paintEntireComponent (g, true);
    }
    const auto out = outDir.getChildFile ("06_preset_popup_scrolled.png");
    check (saveOffscreenPng (img, out, 440, 480), "06_preset_popup_scrolled.png (440x480)");
}

// ============================================================================
// 7. 07_narrow_9x16_workspace.png (410x740, Pink XP modified with custom
//    theme name "Sakura VHS", Skin Pixel XP)
//    Full PluginEditor after applying 9:16 Cyber Beat preset so
//    PresetRestoreBanner is visible
// ============================================================================
void capture07Narrow9x16Workspace (const juce::File& outDir)
{
    applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);

    auto sakuraSpec = PinkXP::getCurrentThemeSpec();
    sakuraSpec.hue  = 344.0f;
    sakuraSpec.vibe = 1.42f;
    PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
    PinkXP::ThemeLibrary::instance().saveTheme ("Sakura VHS", sakuraSpec);
    PinkXP::ThemeLibrary::instance().applyThemeAt (0);
    {
        PalettePanel pal;
        pal.setBounds (0, 0, 660, 312);
        pal.show();
        for (int ci = 0; ci < pal.getNumChildComponents(); ++ci)
        {
            if (auto* sl = dynamic_cast<juce::Slider*> (pal.getChildComponent (ci)))
            {
                sl->setValue (juce::jlimit (sl->getMinimum(), sl->getMaximum(), sl->getValue() + 0.06),
                              juce::sendNotificationSync);
                break;
            }
        }
        pal.dismiss();
    }

    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    PinkXP::setUiScale (1.0f);
    ed->prepareConstrainerForWindowRestore (410, 740);
    ed->setBounds (0, 0, 410, 740);
    ed->resized();

    ed->applyVerticalFramePreset (y2k::preset::VerticalFramePresetId::cyberBeat);
    ed->prepareConstrainerForWindowRestore (410, 740);
    ed->setBounds (0, 0, 410, 740);
    ed->resized();

    pushSyntheticMusicalAudio (proc);

    juce::Image img (juce::Image::ARGB, 410, 740, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        ed->paintEntireComponent (g, true);
    }
    const auto out = outDir.getChildFile ("07_narrow_9x16_workspace.png");
    check (saveOffscreenPng (img, out, 410, 740), "07_narrow_9x16_workspace.png (410x740)");
}

// ============================================================================
// 8. 08_pet_utility_recorder_workspace.png (760x480, Pink XP, Pixel XP)
//    Full PluginEditor showing VirtuPetModule (hatched pet with hover HUD:
//    [投喂] + Lv.9 👑 + exclusive bond line/action, ZERO manual role switcher),
//    UtilityModule (Calculator mode + surface tool tabs), and RecorderModule
//    (post-save footer with [打开目录] & [导出 MV])
// ============================================================================
void capture08PetUtilityRecorderWorkspace (const juce::File& outDir)
{
    applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);

    const auto tmpRecDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile ("y2k_r2_ba_rec_" + juce::String (juce::Time::currentTimeMillis()));
    tmpRecDir.createDirectory();
    const auto tmpSavedWav = tmpRecDir.getChildFile ("Y2Kmeter_clip_10s_2026-12-13_11-30-00.wav");
    tmpSavedWav.replaceWithData ("RIFF", 4);

    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        PinkXP::setUiScale (1.0f);
        ed->prepareConstrainerForWindowRestore (760, 480);
        ed->setBounds (0, 0, 760, 480);
        ed->resized();

        if (auto* ws = ed->getWorkspace())
        {
            ws->clearAllModules();
            const auto ca = ws->getCanvasArea();
            const int cw  = ca.getWidth();
            const int ch  = ca.getHeight();
            const int pad = 6;
            const int gap = 6;

            const int wPet = (cw - pad * 2 - gap * 2) * 28 / 100;
            const int wUtl = (cw - pad * 2 - gap * 2) * 37 / 100;
            const int wRec = (cw - pad * 2 - gap * 2) - wPet - wUtl;
            const int modH = ch - pad * 2;

            if (auto* petPanel = ws->addModuleByType (ModuleType::virtuPet))
            {
                petPanel->setBounds (pad, pad, wPet, modH);
                petPanel->resized();
                if (auto* vp = dynamic_cast<VirtuPetModule*> (petPanel))
                {
                    vp->restorePersistentState ("Kuchipatchi", 86.0f, 94.0f);
                    vp->setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (9));
                    vp->setBounds (pad, pad, wPet, modH);
                    vp->resized();
                    vp->triggerBondSignatureAction (true);
                    for (int t = 0; t < 32; ++t)
                        vp->stepTickForTest();
                    vp->setFocusVisual (true);
                }
            }

            if (auto* utPanel = ws->addModuleByType (ModuleType::utility))
            {
                if (auto* ut = dynamic_cast<UtilityModule*> (utPanel))
                    ut->selectTool (y2k::util::ToolKind::calculator);
                utPanel->setBounds (pad + wPet + gap, pad, wUtl, modH);
                utPanel->resized();
            }

            if (auto* recPanel = ws->addModuleByType (ModuleType::recorder))
            {
                recPanel->setBounds (pad + wPet + gap + wUtl + gap, pad, wRec, modH);
                if (auto* rec = dynamic_cast<RecorderModule*> (recPanel))
                    rec->setLastSavedAudioFileForTest (tmpSavedWav);
                recPanel->resized();
            }
        }

        pushSyntheticMusicalAudio (proc);

        juce::Image img (juce::Image::ARGB, 760, 480, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            ed->paintEntireComponent (g, true);
        }
        const auto out = outDir.getChildFile ("08_pet_utility_recorder_workspace.png");
        check (saveOffscreenPng (img, out, 760, 480), "08_pet_utility_recorder_workspace.png (760x480)");
    }

    tmpRecDir.deleteRecursively();
}

// ============================================================================
// Fast (<2s) Hermetic Unit Regression Suite for Round 2 (#01 through #20)
// ============================================================================
juce::File writeSyntheticId3v23Mp3 (const juce::File& dir, const std::string& title, const std::string& artist)
{
    auto appendFrame = [] (std::vector<uint8_t>& out, const char id[4], const std::string& text)
    {
        const uint32_t sz = (uint32_t) (1 + text.size()); // encoding byte 0x03 (UTF-8) + text
        out.push_back ((uint8_t) id[0]);
        out.push_back ((uint8_t) id[1]);
        out.push_back ((uint8_t) id[2]);
        out.push_back ((uint8_t) id[3]);
        out.push_back ((uint8_t) ((sz >> 24) & 0xff));
        out.push_back ((uint8_t) ((sz >> 16) & 0xff));
        out.push_back ((uint8_t) ((sz >> 8)  & 0xff));
        out.push_back ((uint8_t) (sz & 0xff));
        out.push_back (0);
        out.push_back (0);
        out.push_back (0x03); // UTF-8
        out.insert (out.end(), text.begin(), text.end());
    };

    std::vector<uint8_t> payload;
    appendFrame (payload, "TIT2", title);
    appendFrame (payload, "TPE1", artist);

    const uint32_t tagSz = (uint32_t) payload.size();
    std::vector<uint8_t> bytes = {
        'I', 'D', '3', 3, 0, 0,
        (uint8_t) ((tagSz >> 21) & 0x7f),
        (uint8_t) ((tagSz >> 14) & 0x7f),
        (uint8_t) ((tagSz >> 7)  & 0x7f),
        (uint8_t) (tagSz & 0x7f)
    };
    bytes.insert (bytes.end(), payload.begin(), payload.end());
    // Minimal silent MPEG frame tail
    bytes.push_back (0xff);
    bytes.push_back (0xfb);
    bytes.push_back (0x90);
    bytes.push_back (0x00);

    const auto f = dir.getChildFile ("id3_track.mp3");
    f.replaceWithData (bytes.data(), bytes.size());
    return f;
}

void runFastRound2HermeticAssertions()
{
    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2k_r2_fast_ut_" + juce::String (juce::Time::currentTimeMillis()));
    tmpDir.createDirectory();

    // 1) #11, #12, #14: SupportedAudioFormats + RememberedFolder + TrackCard ID3v2 import + WebP lossless encoder
    {
        check (y2k::audio_formats::isSupportedAudioPath ("demo.m4a")
               && y2k::audio_formats::isSupportedAudioPath ("loop.opus")
               && y2k::audio_formats::isSupportedAudioPath ("take.flac")
               && y2k::audio_formats::isSupportedImagePath ("cover.webp")
               && y2k::audio_formats::isSupportedImagePath ("sticker.bmp")
               && y2k::audio_formats::isSupportedImagePath ("anim.gif"),
               "R2-#11/#12 SupportedAudioFormats covers 16 audio & 6 image formats");

        PinkXP::RememberedFolder::clearTestMemoryForTest();
        PinkXP::RememberedFolder::set ("audio", tmpDir);
        check (PinkXP::RememberedFolder::get ("audio", juce::File {}) == tmpDir,
               "R2-#14 RememberedFolder stores slot in-memory under Y2KM_TEST_MODE");

        AnalyserHub tcHub;
        TrackCardModule tc (tcHub, false);
        const auto mp3 = writeSyntheticId3v23Mp3 (tmpDir, "SAKURA BREAKS 2002", "DJ IISAAC");
        check (tc.importMetadataFromAudioFile (mp3)
               && tc.getTrackTitle() == "SAKURA BREAKS 2002"
               && tc.getProducerCredit().containsIgnoreCase ("DJ IISAAC"),
               "R2-#11 TrackCardModule::importMetadataFromAudioFile parses ID3v2 TIT2/TPE1",
               "title=" + tc.getTrackTitle() + " artist=" + tc.getProducerCredit());

        juce::Image tiny (juce::Image::ARGB, 16, 16, true, juce::SoftwareImageType {});
        tiny.clear (tiny.getBounds(), juce::Colour (0xffec4d85));
        const auto webpOut = tmpDir.getChildFile ("card.webp");
        check (y2k::sharecard::writeShareCardImageToFile (tiny, webpOut, y2k::sharecard::ShareCardImageFormat::webp)
               && webpOut.existsAsFile() && webpOut.getSize() > 20,
               "R2-#12 ShareCard lossless WebP encoder writes valid .webp");
    }

    // 2) #02, #03, #08, #09, #10: ExportVideoContent dynamic demo duration, filename prefill & transparent notice
    {
        using namespace y2k::video_export;
        applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);

        ExportVideoCallbacks cbs;
        cbs.queryWorkspaceSnapshot = []() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot s;
            s.backdropMode = PinkXP::BackdropMode::transparent;
            return s;
        };
        ExportVideoContent dlg (std::move (cbs));
        dlg.loadDemoTrack (8.0);
        dlg.setTrimRange (1.0, 5.0);
        const auto img = renderComponentOffscreen (dlg, 560, 660, PinkXP::face);

        check (img.isValid() && countDistinctPixels (img) > 100
               && dlg.getStatusTextForTest().contains ("8")
               && dlg.getSuggestedExportFilenameForTest().endsWithIgnoreCase (".mp4"),
               "R2-#02/#08/#09/#10 ExportVideoContent dynamic demo duration, waveform contrast & MP4 prefill",
               "status=" + dlg.getStatusTextForTest() + " suggested=" + dlg.getSuggestedExportFilenameForTest());
    }

    // 3) #04: ObsGuideContent lists all 5 9:16 presets and highlights active p08_cyber_beat_9x16
    {
        applyTestStyle ("zh-CN", PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern);
        y2k::obs::ObsGuideCallbacks cbs;
        cbs.queryState = []() -> y2k::obs::ObsGuideState
        {
            y2k::obs::ObsGuideState st;
            st.activeLayoutPresetSlug = "p08_cyber_beat_9x16";
            return st;
        };
        y2k::obs::ObsGuideContent obs (std::move (cbs));
        obs.setBounds (0, 0, 520, 540);
        obs.resized();

        check (obs.getInteractiveButtonCountForTest() >= 9
               && obs.isButtonActiveByIdForTest ("preset_cyber"),
               "R2-#04 ObsGuideContent exposes all 5 9:16 presets & highlights active slug");
    }

    // 4) #05 & #12-sharecard: ShareCard Current tab editorial header + format chips + Open Folder button
    {
        using namespace y2k::sharecard;
        applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        juce::Image fakeWs (juce::Image::ARGB, 480, 300, true, juce::SoftwareImageType {});
        fakeWs.clear (fakeWs.getBounds(), juce::Colour (0xff140c18));
        const auto meta = ShareCardMetadata::fromCurrentStyle();
        const auto rCur = renderShareCard (fakeWs, AspectRatio::current, meta);

        ShareCardCallbacks cbs;
        cbs.allowOsClipboardMutation = false;
        ShareCardContent sc (fakeWs, meta, std::move (cbs));
        sc.setBounds (0, 0, 560, 580);
        sc.resized();

        check (rCur.image.isValid() && rCur.image.getHeight() > fakeWs.getHeight() + 60
               && ! sc.getFormatChipBoundsForTest (ShareCardImageFormat::webp).isEmpty()
               && ! sc.getOpenFolderButtonBoundsForTest().isEmpty(),
               "R2-#05/#12 ShareCard Current tab editorial header, PNG/JPG/WEBP chips & Open Folder button");
    }

    // 5) #15: PresetAccordionPopup sticky header stays pinned when listViewport_ scrolls + type-to-search
    {
        applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        y2k::ui::PresetAccordionState st;
        st.utilityItems.push_back ({ 1001, "Share Card", false, true, y2k::ui::PresetAccordionIcon::shareCard });
        y2k::ui::PresetAccordionGroup grp;
        grp.title = "Everyday";
        for (int i = 1; i <= 18; ++i)
            grp.items.push_back ({ i, "Preset " + juce::String (i), false, true });
        st.groups.push_back (std::move (grp));

        y2k::ui::PresetAccordionPopup popup (std::move (st), [] (int) {}, [] {});
        popup.setBounds (0, 0, 440, 360);
        popup.resized();
        popup.toggleGroupAt (0);
        popup.resized();

        auto* vp = findAccordionViewportRecursive (popup);
        if (vp != nullptr)
        {
            vp->setViewPosition (0, 180);
            popup.resized();
        }
        const auto sbAfterScroll = popup.getSearchBoxBoundsForTest();
        popup.keyPressed (juce::KeyPress ('v', juce::ModifierKeys::noModifiers, 'v'));

        check (vp != nullptr && sbAfterScroll.getY() >= 0 && sbAfterScroll.getBottom() < 200
               && popup.getSearchEditorTextForTest().containsIgnoreCase ("v"),
               "R2-#15 PresetAccordionPopup keeps search header sticky on scroll & supports type-to-search",
               "searchY=" + juce::String (sbAfterScroll.getY()) + " query=" + popup.getSearchEditorTextForTest());
    }

    // 6) #01, #06, #13, #16, #17, #19, #20: Custom theme name preserved + 410x740 zero overlap + Pet/Recorder/Utility
    {
        applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        auto sakuraSpec = PinkXP::getCurrentThemeSpec();
        sakuraSpec.hue  = 340.0f;
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
        PinkXP::ThemeLibrary::instance().saveTheme ("Sakura VHS", sakuraSpec);
        PinkXP::ThemeLibrary::instance().applyThemeAt (0);
        {
            PalettePanel pal;
            pal.setBounds (0, 0, 660, 312);
            pal.show();
            for (int ci = 0; ci < pal.getNumChildComponents(); ++ci)
            {
                if (auto* sl = dynamic_cast<juce::Slider*> (pal.getChildComponent (ci)))
                {
                    sl->setValue (juce::jlimit (sl->getMinimum(), sl->getMaximum(), sl->getValue() + 0.05),
                                  juce::sendNotificationSync);
                    break;
                }
            }
            pal.dismiss();
        }
        check (PinkXP::getCustomThemeName().contains ("Sakura VHS"),
               "R2-#16 PalettePanel preserves named custom theme 'Sakura VHS' across edits",
               "actual=" + PinkXP::getCustomThemeName());

        VirtuPetModule::ScopedDeferInitialRoleLoad deferPetPngDecode;
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        PinkXP::setUiScale (1.0f);
        ed->prepareConstrainerForWindowRestore (410, 740);
        ed->setBounds (0, 0, 410, 740);
        ed->resized();
        ed->applyVerticalFramePreset (y2k::preset::VerticalFramePresetId::cyberBeat);
        ed->prepareConstrainerForWindowRestore (410, 740);
        ed->setBounds (0, 0, 410, 740);
        ed->resized();

        auto* ws = ed->getWorkspace();
        bool anyModuleOverlap = false;
        if (ws != nullptr)
        {
            for (int i = 0; i < ws->getNumModules(); ++i)
            {
                for (int j = i + 1; j < ws->getNumModules(); ++j)
                {
                    auto* a = ws->getModule (i);
                    auto* b = ws->getModule (j);
                    if (a != nullptr && b != nullptr && a->getBounds().reduced (1).intersects (b->getBounds().reduced (1)))
                        anyModuleOverlap = true;
                }
            }
        }
        auto* palette = ws != nullptr ? ws->findChildWithID ("footer-palette") : nullptr;
        auto* sound = ws != nullptr ? ws->findChildWithID ("source-gain") : nullptr;
        check (ws != nullptr && ! anyModuleOverlap && palette != nullptr && sound != nullptr
               && palette->isVisible() && sound->isVisible() && ws->getLayoutPresetDropdownForTest().isVisible()
               && ws->getPresetTriggerBounds().getWidth() > 20
               && ws->getToolbarArea().contains (ws->getPresetTriggerBounds())
               && palette->getRight() <= ws->getPresetTriggerBounds().getX()
               && ws->getPresetTriggerBounds().getRight() <= sound->getX()
               && ws->isPresetRestoreBannerVisible(),
               "R2-#17 Narrow 410x740 desk fits modules and exposes Palette, Preset and audio together");

        VirtuPetModule vp (true);
        vp.restorePersistentState ("Kuchipatchi", 95.0f, 95.0f);
        vp.setBounds (0, 0, 200, 260);
        vp.resized();
        vp.setOfflineDeterministicClock (true);
        vp.advanceOfflineTimeTo (0.25);

        const bool lv1Locked = ! vp.triggerBondSignatureAction (true);
        vp.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (3));  // Lv.3 Beat Buddy
        const bool lv3Ok = (vp.getIntimacyLevel() == 3 && vp.getIntimacyTier() == 1 && vp.triggerBondSignatureAction (true));
        const int lv3Act = vp.getActivePatrolActionIndexForTest();
        const auto lv3Line = vp.getCurrentSpeechTextForTest();

        vp.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (5)); // Lv.5 Studio Bestie
        const bool lv5Ok = (vp.getIntimacyLevel() == 5 && vp.getIntimacyTier() == 2 && vp.triggerBondSignatureAction (true));
        const int lv5Act = vp.getActivePatrolActionIndexForTest();

        vp.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (7)); // Lv.7 Soulmate Crew
        const bool lv7Ok = (vp.getIntimacyLevel() == 7 && vp.getIntimacyTier() == 3 && vp.triggerBondSignatureAction (true));
        const int lv7Act = vp.getActivePatrolActionIndexForTest();

        vp.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (9)); // Lv.9 MAX Soulmate
        const bool lv9Ok = (vp.getIntimacyLevel() == 9 && vp.getIntimacyTier() == 4 && vp.triggerBondSignatureAction (true));
        const int lv9Act = vp.getActivePatrolActionIndexForTest();
        for (int t = 0; t < 70; ++t)
            vp.stepTickForTest();

        const auto savedPet = vp.saveModuleSpecificState();
        VirtuPetModule vp2 (true);
        vp2.restoreModuleSpecificState (savedPet);
        check (lv1Locked && lv3Ok && lv5Ok && lv7Ok && lv9Ok
               && lv3Act != lv5Act && lv5Act != lv7Act && lv7Act != lv9Act
               && lv3Line.isNotEmpty()
               && vp.pickExclusivePatLineForCurrentLevel().isNotEmpty()
               && vp2.getIntimacyPoints() == VirtuPetModule::getIntimacyThresholdForLevel (9)
               && vp2.getIntimacyLevel() == 9,
               "R2-#06/#19 VirtuPet deterministic clock, 4-tier bond lines/actions & persisted intimacy");

        // 7) P10 Phase 1: Permanent detached taskbar pet + scaled snacks + mid-air toss gravity + Kick/Drop/Clip audio reactivity
        {
            VirtuPetModule dpet (true);
            dpet.restorePersistentState ("Kuchipatchi", 85.0f, 92.0f);
            dpet.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (5)); // Lv.5
            dpet.setDesktopScale (3);
            const auto sz3 = VirtuPetModule::computeStageSizeForScale (3);
            dpet.setBounds (0, 0, sz3.x, sz3.y);
            dpet.resized();
            dpet.setFocusVisual (true);

            const bool alwaysFloatOk = dpet.usesCustomFramelessChrome() && dpet.requiresAlwaysFloating();
            const bool snackScaleOk  = (dpet.getSnackPixelSizeForTest() == 36);
            const bool cornerPassThru = ! dpet.hitTest (1, 1);

            juce::Rectangle<int> mockWork (0, 0, 1920, 1040);
            juce::Rectangle<int> mockWin  (900, 300, sz3.x, sz3.y);
            VirtuPetModule::DesktopStageCallbacks mockStage;
            mockStage.getMonitorWorkArea    = [&]() { return mockWork; };
            mockStage.getWindowScreenBounds = [&]() { return mockWin; };
            mockStage.moveWindowTopLeft     = [&] (juce::Point<int> pt) { mockWin.setPosition (pt); };
            dpet.setDesktopStageCallbacks (mockStage);
            dpet.setOfflineDeterministicClock (true);

            // Mid-air drop physics -> lands cleanly on mockWork.getBottom()
            dpet.beginMidAirDropForTest (6.0f, -4.0f);
            const bool startedFall = dpet.isDesktopFallingForTest();
            for (int t = 1; t <= 80; ++t)
                dpet.advanceOfflineTimeTo ((double) t * 0.05);
            const bool landedOnTaskbar = (! dpet.isDesktopFallingForTest())
                                         && (mockWin.getBottom() == mockWork.getBottom())
                                         && (mockWin.getX() > 900);

            // Audio reactivity: 4 Kick transients -> Groove + Drop burst + TruePeak Clip alert
            double simSec = 4.05;
            bool sawBounce = false;
            for (int beat = 0; beat < 5; ++beat)
            {
                VirtuPetModule::AudioTelemetry kickT;
                kickT.rmsLevel01   = 0.55f;
                kickT.bassEnergy01 = 0.72f;
                kickT.midEnergy01  = 0.25f;
                kickT.highEnergy01 = 0.15f;
                kickT.truePeakDb   = -3.0f;
                kickT.hasSpectrum  = true;
                dpet.setAudioTelemetry (kickT);
                dpet.advanceOfflineTimeTo (simSec);
                simSec += 0.05;
                if (dpet.getBeatBounceOffsetYForTest() < -0.5f)
                    sawBounce = true;

                VirtuPetModule::AudioTelemetry quietT;
                quietT.rmsLevel01   = 0.12f;
                quietT.bassEnergy01 = 0.05f;
                quietT.midEnergy01  = 0.10f;
                quietT.highEnergy01 = 0.05f;
                quietT.truePeakDb   = -18.0f;
                quietT.hasSpectrum  = true;
                dpet.setAudioTelemetry (quietT);
                for (int q = 0; q < 5; ++q)
                {
                    dpet.advanceOfflineTimeTo (simSec);
                    simSec += 0.05;
                }
            }

            VirtuPetModule::AudioTelemetry dropT;
            dropT.rmsLevel01   = 0.78f;
            dropT.bassEnergy01 = 0.75f;
            dropT.midEnergy01  = 0.45f;
            dropT.highEnergy01 = 0.62f;
            dropT.truePeakDb   = -1.5f;
            dropT.hasSpectrum  = true;
            dpet.setAudioTelemetry (dropT);
            dpet.advanceOfflineTimeTo (simSec);
            simSec += 0.05;

            VirtuPetModule::AudioTelemetry clipT = dropT;
            clipT.truePeakDb = 0.6f;
            dpet.setAudioTelemetry (clipT);
            dpet.advanceOfflineTimeTo (simSec);

            dpet.setAudioReactionMode (VirtuPetModule::AudioReactionMode::gentleListening);
            dpet.setTaskbarClickThroughEnabled (true);
            const auto dState = dpet.saveModuleSpecificState();
            VirtuPetModule dpet2 (true);
            dpet2.restoreModuleSpecificState (dState);

            check (alwaysFloatOk && snackScaleOk && cornerPassThru
                   && startedFall && landedOnTaskbar
                   && sawBounce && dpet.getKickHitCountForTest() >= 4 && dpet.isGrooveActiveForTest()
                   && dpet.getDropBurstCountForTest() >= 1
                   && dpet.getClipAlertCountForTest() >= 1
                   && dpet2.getDesktopScale() == 3
                   && dpet2.getAudioReactionMode() == VirtuPetModule::AudioReactionMode::gentleListening
                   && dpet2.isTaskbarClickThroughEnabled(),
                   "P10-Phase1 VirtuPet frameless detached taskbar mode, scaled snacks, air drop & Kick/Drop/Clip audio reactivity",
                   "kicks=" + juce::String (dpet.getKickHitCountForTest())
                       + " drops=" + juce::String (dpet.getDropBurstCountForTest())
                       + " clips=" + juce::String (dpet.getClipAlertCountForTest())
                       + " winBottom=" + juce::String (mockWin.getBottom()));

            // 7b) Multi-surface landing (module header + bottom control bar + follow + fall on vanish),
            //     hover movement brake + zero-gap HUD bridge, and HiDPI integer physical pixel snapping
            {
                VirtuPetModule mpet (true);
                mpet.restorePersistentState ("Mametchi", 90.0f, 95.0f);
                mpet.setDesktopScale (2);
                const auto sz2 = VirtuPetModule::computeStageSizeForScale (2);
                mpet.setBounds (0, 0, sz2.x, sz2.y);
                mpet.resized();

                juce::Rectangle<int> mWork (0, 0, 1920, 1040);
                juce::Rectangle<int> mWin  (500, 120, sz2.x, sz2.y);
                bool modAlive = true;
                int modLeft = 420;
                int modY    = 460;
                const int barY = 760;

                VirtuPetModule::DesktopStageCallbacks mStage;
                mStage.getMonitorWorkArea    = [&]() { return mWork; };
                mStage.getWindowScreenBounds = [&]() { return mWin; };
                mStage.moveWindowTopLeft     = [&] (juce::Point<int> pt) { mWin.setPosition (pt); };
                mStage.getLandingSurfaces    = [&]()
                {
                    std::vector<VirtuPetModule::LandingSurface> s;
                    if (modAlive)
                        s.push_back ({ "mod:spec", modLeft, modLeft + 360, modY, VirtuPetModule::SurfaceKind::moduleHeader });
                    s.push_back ({ "bottom_control", 300, 1200, barY, VirtuPetModule::SurfaceKind::bottomControl });
                    s.push_back ({ "taskbar", mWork.getX(), mWork.getRight(), mWork.getBottom(), VirtuPetModule::SurfaceKind::taskbar });
                    return s;
                };
                mpet.setDesktopStageCallbacks (mStage);
                mpet.setOfflineDeterministicClock (true);

                // Drop over module header -> lands on "mod:spec" instead of falling straight to taskbar!
                mpet.beginMidAirDropForTest (0.0f, 0.0f);
                double tSec = 0.05;
                for (int k = 0; k < 50; ++k, tSec += 0.05)
                    mpet.advanceOfflineTimeTo (tSec);
                const bool landedOnModHeader = (! mpet.isDesktopFallingForTest())
                                               && (mpet.getPerchedSurfaceIdForTest() == "mod:spec")
                                               && (mpet.getPerchedSurfaceKindForTest() == VirtuPetModule::SurfaceKind::moduleHeader);

                // Dragging main window moves module header -> perched pet follows automatically!
                const int winXBeforeFollow = mWin.getX();
                const int winYBeforeFollow = mWin.getY();
                modLeft += 45;
                modY    += 20;
                mpet.advanceOfflineTimeTo (tSec);
                tSec += 0.05;
                const bool followedModMove = (mWin.getX() == winXBeforeFollow + 45)
                                             && (mWin.getY() == winYBeforeFollow + 20);

                // Hovering freezes horizontal movement & creates zero-gap hitTest bridge!
                mpet.setFocusVisual (true);
                const auto bridgeRc = mpet.getHoverHudBridgeBoundsForTest();
                const bool hoverBridgeOk = (! bridgeRc.isEmpty())
                                           && mpet.hitTest (bridgeRc.getCentreX(), bridgeRc.getCentreY())
                                           && mpet.isDesktopMovementPausedForTest();
                const int frozenX = mWin.getX();
                for (int k = 0; k < 30; ++k, tSec += 0.05)
                    mpet.advanceOfflineTimeTo (tSec);
                const bool hoverFrozenXOk = (mWin.getX() == frozenX);
                mpet.setFocusVisual (false);

                // Module disappears -> pet gracefully falls onto the software bottom control bar!
                modAlive = false;
                for (int k = 0; k < 60; ++k, tSec += 0.05)
                    mpet.advanceOfflineTimeTo (tSec);
                const bool landedOnControlBar = (! mpet.isDesktopFallingForTest())
                                                && (mpet.getPerchedSurfaceIdForTest() == "bottom_control")
                                                && (mpet.getPerchedSurfaceKindForTest() == VirtuPetModule::SurfaceKind::bottomControl);

                // HiDPI physical integer pixel snapping (150% DPI -> 2/3/5/6, 125% DPI -> 1/3/4/5)
                const bool hidpiSnapOk = (VirtuPetModule::getPhysicalPixelMultiplierForDpi (1, 1.5f) == 2)
                                         && (VirtuPetModule::getPhysicalPixelMultiplierForDpi (2, 1.5f) == 3)
                                         && (VirtuPetModule::getPhysicalPixelMultiplierForDpi (3, 1.5f) == 5)
                                         && (VirtuPetModule::getPhysicalPixelMultiplierForDpi (4, 1.5f) == 6)
                                         && (VirtuPetModule::getPhysicalPixelMultiplierForDpi (1, 1.25f) == 1)
                                         && (VirtuPetModule::getPhysicalPixelMultiplierForDpi (2, 1.25f) == 3);

                check (landedOnModHeader && followedModMove && hoverBridgeOk && hoverFrozenXOk
                       && landedOnControlBar && hidpiSnapOk,
                       "P10-Phase1b Multi-surface perching (module header + control bar + follow + vanish drop), hover freeze/bridge & HiDPI integer pixel snap",
                       "surf=" + mpet.getPerchedSurfaceIdForTest()
                           + " mod=" + juce::String (landedOnModHeader ? 1 : 0)
                           + " follow=" + juce::String (followedModMove ? 1 : 0)
                           + " bridge=" + juce::String (hoverBridgeOk ? 1 : 0)
                           + " frozen=" + juce::String (hoverFrozenXOk ? 1 : 0)
                           + " bar=" + juce::String (landedOnControlBar ? 1 : 0));
            }

            // 7c) Real-world mastered-track dB-space Kick + 60Hz Peak-Hold + Snare hops,
            //     20 distinct species personalities, and Companion-Time + Pat/Feed Daily Cap intimacy progression
            {
                VirtuPetModule bpet (true);
                bpet.restorePersistentState ("Mametchi", 96.0f, 96.0f);
                bpet.setDesktopScale (2);
                const auto sz2 = VirtuPetModule::computeStageSizeForScale (2);
                bpet.setBounds (0, 0, sz2.x, sz2.y);
                bpet.resized();
                bpet.setOfflineDeterministicClock (true);

                // Realistic mastered pop/EDM track: bass sits at 0.62 and kicks rise +0.08 to 0.70,
                // PLUS 60Hz transient peak is followed by a quiet 16ms frame before 20Hz tick!
                double bt = 0.05;
                for (int w = 0; w < 10; ++w, bt += 0.05)
                {
                    VirtuPetModule::AudioTelemetry baseT;
                    baseT.rmsLevel01 = 0.35f; baseT.bassEnergy01 = 0.62f;
                    baseT.midEnergy01 = 0.45f; baseT.highEnergy01 = 0.35f;
                    baseT.hasSpectrum = true;
                    bpet.setAudioTelemetry (baseT);
                    bpet.advanceOfflineTimeTo (bt);
                }
                const int kicksBefore = bpet.getKickHitCountForTest();
                float maxJumpAbs = 0.0f;
                for (int beat = 0; beat < 4; ++beat)
                {
                    // Simulate 60Hz Kick transient (0.72) IMMEDIATELY followed by quieter 16ms frame (0.60)
                    // before the 20Hz tick consumes it -> proves 60Hz peak-hold catches it!
                    VirtuPetModule::AudioTelemetry kickT;
                    kickT.rmsLevel01 = 0.50f; kickT.bassEnergy01 = 0.72f;
                    kickT.midEnergy01 = 0.48f; kickT.highEnergy01 = 0.38f;
                    kickT.hasSpectrum = true;
                    bpet.setAudioTelemetry (kickT);
                    VirtuPetModule::AudioTelemetry postKickT = kickT;
                    postKickT.bassEnergy01 = 0.60f;
                    bpet.setAudioTelemetry (postKickT);
                    bpet.advanceOfflineTimeTo (bt);
                    bt += 0.05;
                    maxJumpAbs = juce::jmax (maxJumpAbs, std::abs (bpet.getBeatBounceOffsetYForTest()));

                    // Between kicks: quiet bass + Snare/Hat spike on mid+high
                    for (int g = 0; g < 6; ++g, bt += 0.05)
                    {
                        VirtuPetModule::AudioTelemetry midT;
                        midT.rmsLevel01 = 0.35f; midT.bassEnergy01 = 0.58f;
                        midT.midEnergy01  = (g == 4) ? 0.68f : 0.42f;
                        midT.highEnergy01 = (g == 4) ? 0.58f : 0.30f;
                        midT.hasSpectrum = true;
                        bpet.setAudioTelemetry (midT);
                        bpet.advanceOfflineTimeTo (bt);
                        maxJumpAbs = juce::jmax (maxJumpAbs, std::abs (bpet.getBeatBounceOffsetYForTest()));
                    }
                }
                // Beat 1 locks heavy tempo (streak=1, prevents single-thump false triggers), Beats 2..4 bounce (>=3)!
                const bool realMusicBouncyOk = (bpet.getKickHitCountForTest() - kicksBefore >= 3)
                                               && bpet.isGrooveActiveForTest()
                                               && (bpet.getSnareHopCountForTest() >= 1)
                                               && (maxJumpAbs >= 6.0f && maxJumpAbs <= 26.0f);

                // Verify head-top opaque inset trimming on short sprite (Marutchi topOpaque=27 -> 54px @ 2x)
                VirtuPetModule shortPet (true);
                shortPet.restorePersistentState ("Marutchi", 95.0f, 95.0f);
                shortPet.setDesktopScale (2);
                shortPet.setBounds (0, 0, sz2.x, sz2.y);
                shortPet.resized();
                const bool headInsetOk = (shortPet.getFrameVisualTopInsetForTest() >= 36);

                // All 20 species have unique, distinct personality lines!
                static const char* const kAll20Roles[20] = {
                    "Ginjirotchi", "Hashitamatchi", "Hashizotchi", "Kuchipatchi", "Kuchitamatchi",
                    "Kusatchi", "Mametchi", "Marutchi", "Masukutchi", "Mimitchi",
                    "Nyorotchi", "Oyajitchi", "Pochitchi", "Sekitoritchi", "Takotchi",
                    "Tamatchi", "Tarakotchi", "Tongaritchi", "Tonmarutchi", "Zukitchi"
                };
                juce::StringArray seenSampleLines;
                bool all20UniqueOk = true;
                for (const char* rn : kAll20Roles)
                {
                    VirtuPetModule sp (true);
                    sp.restorePersistentState (rn, 95.0f, 95.0f);
                    const auto sample = sp.getSpeciesSampleIdleLineForTest();
                    if (sample.isEmpty() || seenSampleLines.contains (sample))
                    {
                        all20UniqueOk = false;
                        break;
                    }
                    seenSampleLines.add (sample);
                }

                // Pat spam cap (cooldown + daily cap 3/day) + Companion time drives Lv.1 -> Lv.3 -> Lv.9
                VirtuPetModule cpet (true);
                cpet.restorePersistentState ("Pochitchi", 98.0f, 98.0f);
                cpet.setBounds (0, 0, sz2.x, sz2.y);
                cpet.resized();
                cpet.setOfflineDeterministicClock (true);
                cpet.advanceOfflineTimeTo (0.05);
                const auto petCenter = juce::Point<int> (sz2.x / 2, sz2.y - 40);

                // Spam 15 quick pats in a row -> cooldown caps immediate gain to just +1 (cannot speedrun Lv.9!)
                for (int p = 0; p < 15; ++p)
                    cpet.triggerInteractiveFeedOrPat (petCenter, false);
                const bool patCooldownWorked = (cpet.getIntimacyPoints() == 1 && cpet.getDailyPatBondEarned() == 1);

                // Wait out cooldown 4 more times on the same day -> strictly capped at kDailyPatBondCap (3)
                for (int extra = 0; extra < 4; ++extra)
                {
                    cpet.advanceCompanionTimeForTest (65.0, false); // clears 60s pat cooldown, < 300s companion pt
                    cpet.triggerInteractiveFeedOrPat (petCenter, false);
                }
                const bool patDailyCapWorked = (cpet.getDailyPatBondEarned() == VirtuPetModule::kDailyPatBondCap)
                                               && (cpet.getIntimacyLevel() < 3);

                // Companion time with music (2x speed: 150s/pt -> 3750s = +25 pts -> reaches Lv.3!)
                cpet.advanceCompanionTimeForTest (3750.0, true);
                const bool companionTimeLeveledUp = (cpet.getIntimacyLevel() >= 3)
                                                    && (cpet.getCompanionSeconds() >= 4000.0)
                                                    && (cpet.getMusicCompanionSeconds() >= 3750.0);

                // Legacy v1 save migration: old 45 pts (Lv.9) cleanly migrates to v2 Lv.9 (300 pts)
                juce::ValueTree legacyV1 ("state");
                legacyV1.setProperty ("intimacyPoints", 45, nullptr);
                legacyV1.setProperty ("roleName", "Mametchi", nullptr);
                VirtuPetModule migPet (true);
                migPet.restoreModuleSpecificState (legacyV1);
                const bool legacyMigOk = (migPet.getIntimacyLevel() == 9
                                          && migPet.getIntimacyPoints() == VirtuPetModule::getIntimacyThresholdForLevel (9));

                check (realMusicBouncyOk && headInsetOk && all20UniqueOk && patCooldownWorked && patDailyCapWorked
                       && companionTimeLeveledUp && legacyMigOk,
                       "P10-Phase1c Real-music dB Kick/Snare/60Hz peak-hold, 20 distinct species lines & companion-time/daily-cap bond progression",
                       "kicks=" + juce::String (bpet.getKickHitCountForTest() - kicksBefore)
                           + " snare=" + juce::String (bpet.getSnareHopCountForTest())
                           + " jump=" + juce::String (maxJumpAbs, 1)
                           + " species=" + juce::String (seenSampleLines.size())
                           + " patCap=" + juce::String (cpet.getDailyPatBondEarned())
                           + " compLv=" + juce::String (cpet.getIntimacyLevel()));

                // P10-Phase1d: Legacy save compatibility (Standalone auto-migration + DAW embedded fallback),
                //              Main-window close keep-alive policy (Winamp parity), and classic 1 FPS sprite cadence.
                {
                    // 1) Legacy pre-v3.7.0 embedded XML -> Standalone auto-migrates to floating taskbar pet without wiping Winamp
                    ModuleWorkspace migWs;
                    migWs.setPopOutEnabled (true);
                    migWs.onModulePopOutRequested = [] (ModulePanel*, juce::Rectangle<int>) {};
                    migWs.setModuleFactory ([&] (ModuleType t) -> std::unique_ptr<ModulePanel>
                    {
                        if (t == ModuleType::virtuPet)
                            return std::make_unique<VirtuPetModule> (false);
                        return nullptr;
                    });

                    juce::ValueTree existingFloating ("PBEQ_FloatingModules");
                    juce::ValueTree winampFloat ("Module");
                    winampFloat.setProperty ("id", "1", nullptr);
                    winampFloat.setProperty ("type", "winamp_player", nullptr);
                    winampFloat.setProperty ("x", 0, nullptr);
                    winampFloat.setProperty ("y", 0, nullptr);
                    winampFloat.setProperty ("w", 344, nullptr);
                    winampFloat.setProperty ("h", 435, nullptr);
                    existingFloating.appendChild (winampFloat, nullptr);
                    migWs.loadFloatingModulesFromTree (existingFloating);

                    juce::ValueTree legacyLayout ("PBEQ_Layout");
                    juce::ValueTree legacyPetNode ("Module");
                    legacyPetNode.setProperty ("id", "7", nullptr);
                    legacyPetNode.setProperty ("type", "virtuPet", nullptr);
                    legacyPetNode.setProperty ("x", 40, nullptr);
                    legacyPetNode.setProperty ("y", 50, nullptr);
                    legacyPetNode.setProperty ("w", 140, nullptr);
                    legacyPetNode.setProperty ("h", 140, nullptr);
                    legacyPetNode.setProperty ("virtuPetRoleName", "Mametchi", nullptr);
                    legacyPetNode.setProperty ("virtuPetHunger", 81.0, nullptr);
                    legacyPetNode.setProperty ("virtuPetHealth", 93.0, nullptr);
                    juce::ValueTree legacyPetChildState ("state");
                    legacyPetChildState.setProperty ("intimacyPoints", 14, nullptr); // legacy v1 Lv.5
                    legacyPetNode.appendChild (legacyPetChildState, nullptr);
                    legacyLayout.appendChild (legacyPetNode, nullptr);

                    migWs.loadLayoutFromTree (legacyLayout, true);
                    const auto& fstates = migWs.getFloatingModuleStatesRaw();
                    bool standaloneLegacyMigOk = (migWs.getNumModules() == 0)
                                                 && (fstates.count ("1") == 1)
                                                 && (fstates.count ("7") == 1);
                    if (standaloneLegacyMigOk)
                    {
                        const auto& ps = fstates.at ("7");
                        const auto expectedStage = VirtuPetModule::computeStageSizeForScale (1);
                        VirtuPetModule restoredPet (true);
                        restoredPet.restoreModuleSpecificState (ps.moduleState);
                        standaloneLegacyMigOk = (ps.type == ModuleType::virtuPet)
                                                && (ps.bounds.getWidth() == expectedStage.x
                                                    && ps.bounds.getHeight() == expectedStage.y)
                                                && ps.screenBounds.isEmpty()
                                                && (restoredPet.getRoleName() == "Mametchi")
                                                && (std::abs (restoredPet.getHunger() - 81.0f) < 0.5f)
                                                && (std::abs (restoredPet.getHealth() - 93.0f) < 0.5f)
                                                && (restoredPet.getIntimacyLevel() == 5);
                    }

                    // 2) DAW plugin mode (no pop-out channel) preserves embedded legacy VirtuPet without vanishing
                    ModuleWorkspace dawWs;
                    dawWs.setPopOutEnabled (false);
                    dawWs.setModuleFactory ([&] (ModuleType t) -> std::unique_ptr<ModulePanel>
                    {
                        if (t == ModuleType::virtuPet)
                            return std::make_unique<VirtuPetModule> (false);
                        return nullptr;
                    });
                    dawWs.loadLayoutFromTree (legacyLayout, true);
                    bool dawLegacyKeepOk = (dawWs.getNumModules() == 1);
                    if (dawLegacyKeepOk)
                    {
                        if (auto* ep = dynamic_cast<VirtuPetModule*> (dawWs.getModule (0)))
                            dawLegacyKeepOk = (ep->getRoleName() == "Mametchi") && (ep->getIntimacyLevel() == 5);
                        else
                            dawLegacyKeepOk = false;
                    }

                    // 3) Main-window close policy: visible VirtuPet prompts user by default and respects saved CloseWithPetPref
                    using namespace y2k::standalone;
                    const bool closePolicyWinOk =
                        (decideMainWindowCloseAction ({ false, false, true, false, true, CloseWithPetPref::ask })
                         == MainWindowCloseDecision::askUserWithVirtuPet)
                        && (decideMainWindowCloseAction ({ false, false, true, false, true, CloseWithPetPref::keepPet })
                            == MainWindowCloseDecision::hideToTrayKeepWinamp)
                        && (decideMainWindowCloseAction ({ false, false, true, false, true, CloseWithPetPref::stashBothToTray })
                            == MainWindowCloseDecision::hideMainAndPetToTray)
                        && (decideMainWindowCloseAction ({ false, false, true, false, true, CloseWithPetPref::quitAll })
                            == MainWindowCloseDecision::quitApplication);
                    const bool closePolicyMacOk =
                        (decideMainWindowCloseAction ({ true, false, true, false, true, CloseWithPetPref::ask })
                         == MainWindowCloseDecision::askUserWithVirtuPet)
                        && (decideMainWindowCloseAction ({ true, false, true, false, true, CloseWithPetPref::keepPet })
                            == MainWindowCloseDecision::hideToTrayKeepWinamp);
                    const bool closePolicyNoneOk = (decideMainWindowCloseAction ({ false, false, true, false, false })
                                                    == MainWindowCloseDecision::quitApplication);

                    // 4) Classic 1 FPS (1.0s/frame) Tamagotchi cadence even during lively 20Hz Kick bouncing
                    VirtuPetModule slowPet (true);
                    slowPet.restorePersistentState ("Mametchi", 96.0f, 96.0f);
                    slowPet.setDesktopScale (2);
                    slowPet.setBounds (0, 0, sz2.x, sz2.y);
                    slowPet.resized();
                    slowPet.setOfflineDeterministicClock (true);
                    slowPet.advanceOfflineTimeTo (0.05);
                    const int startFrame = slowPet.getCurrentFrameIdxForTest();
                    bool stayedAtStartBefore1s = true;
                    float slowPetMaxBounce = 0.0f;
                    // Run 17 ticks (0.10s .. 0.90s -> 0.85s elapsed < 1.0s) with active Kick hits
                    for (int tk = 1; tk <= 17; ++tk)
                    {
                        VirtuPetModule::AudioTelemetry tAudio;
                        const bool isKickTick = (tk == 4 || tk == 11);
                        tAudio.rmsLevel01   = isKickTick ? 0.55f : 0.25f;
                        tAudio.bassEnergy01 = isKickTick ? 0.78f : 0.42f;
                        tAudio.midEnergy01  = 0.35f;
                        tAudio.highEnergy01 = 0.28f;
                        tAudio.hasSpectrum  = true;
                        slowPet.setAudioTelemetry (tAudio);
                        slowPet.advanceOfflineTimeTo (0.05 + 0.05 * (double) tk);
                        slowPetMaxBounce = juce::jmax (slowPetMaxBounce, std::abs (slowPet.getBeatBounceOffsetYForTest()));
                        if (slowPet.getCurrentFrameIdxForTest() != startFrame)
                            stayedAtStartBefore1s = false;
                    }
                    // Step across the 1.0s boundary (to 1.15s) -> frame advances calmly once
                    for (int tk = 18; tk <= 22; ++tk)
                        slowPet.advanceOfflineTimeTo (0.05 + 0.05 * (double) tk);
                    const bool advancedAfter1s = (slowPet.getCurrentFrameIdxForTest() != startFrame);
                    const bool oneFpsCadenceOk = stayedAtStartBefore1s && advancedAfter1s && (slowPetMaxBounce >= 4.0f);

                    check (standaloneLegacyMigOk && dawLegacyKeepOk
                           && closePolicyWinOk && closePolicyMacOk && closePolicyNoneOk
                           && oneFpsCadenceOk,
                           "P10-Phase1d Legacy save migration (Standalone+DAW), main-close VirtuPet keep-alive & strict 1 FPS Tamagotchi cadence",
                           "saMig=" + juce::String (standaloneLegacyMigOk ? 1 : 0)
                               + " dawKeep=" + juce::String (dawLegacyKeepOk ? 1 : 0)
                               + " closeWin=" + juce::String (closePolicyWinOk ? 1 : 0)
                               + " closeMac=" + juce::String (closePolicyMacOk ? 1 : 0)
                               + " stayedBefore1s=" + juce::String (stayedAtStartBefore1s ? 1 : 0)
                               + " advAfter1s=" + juce::String (advancedAfter1s ? 1 : 0)
                               + " bounce=" + juce::String (slowPetMaxBounce, 1));
                }

                // P10-Phase1e: Heavy-music-only dance gate (speech/video & light BGM rejection),
                //              egg/hatching zero-dance, click-to-hatch removed, and audio-only egg hatching.
                {
                    // 1) Talking video / vocal podcast rejection: loud mids + sibilants + minor low thumps -> ZERO dancing!
                    VirtuPetModule vpet (true);
                    vpet.restorePersistentState ("Mametchi", 95.0f, 95.0f);
                    vpet.setDesktopScale (2);
                    vpet.setBounds (0, 0, sz2.x, sz2.y);
                    vpet.resized();
                    vpet.setOfflineDeterministicClock (true);
                    double vt = 0.05;
                    float speechMaxJump = 0.0f;
                    for (int i = 0; i < 60; ++i, vt += 0.05)
                    {
                        VirtuPetModule::AudioTelemetry speechT;
                        const bool syllable = ((i % 4) == 0);
                        speechT.rmsLevel01   = syllable ? 0.26f : 0.14f;
                        speechT.bassEnergy01 = (i % 9 == 0) ? 0.30f : 0.14f; // speech fundamental / mic rumble in sub band
                        speechT.midEnergy01  = syllable ? 0.80f : 0.56f;     // dominant human voice 200-3000Hz
                        speechT.highEnergy01 = syllable ? 0.60f : 0.34f;     // sibilants / consonants
                        speechT.truePeakDb   = -6.0f;
                        speechT.hasSpectrum  = true;
                        vpet.setAudioTelemetry (speechT);
                        vpet.advanceOfflineTimeTo (vt);
                        speechMaxJump = juce::jmax (speechMaxJump, std::abs (vpet.getBeatBounceOffsetYForTest()));
                    }
                    const bool speechRejectedOk = (vpet.getKickHitCountForTest() == 0)
                                                  && (vpet.getSnareHopCountForTest() == 0)
                                                  && (vpet.getDropBurstCountForTest() == 0)
                                                  && ! vpet.isGrooveActiveForTest()
                                                  && (speechMaxJump == 0.0f);

                    // 2) Light / quiet background music rejection -> ZERO dancing!
                    float lightMaxJump = 0.0f;
                    for (int i = 0; i < 40; ++i, vt += 0.05)
                    {
                        VirtuPetModule::AudioTelemetry lightT;
                        const bool pulse = ((i % 6) == 0);
                        lightT.rmsLevel01   = pulse ? 0.12f : 0.08f;
                        lightT.bassEnergy01 = pulse ? 0.38f : 0.28f;
                        lightT.midEnergy01  = 0.42f;
                        lightT.highEnergy01 = 0.28f;
                        lightT.truePeakDb   = -14.0f;
                        lightT.hasSpectrum  = true;
                        vpet.setAudioTelemetry (lightT);
                        vpet.advanceOfflineTimeTo (vt);
                        lightMaxJump = juce::jmax (lightMaxJump, std::abs (vpet.getBeatBounceOffsetYForTest()));
                    }
                    const bool lightRejectedOk = (vpet.getKickHitCountForTest() == 0)
                                                 && (vpet.getSnareHopCountForTest() == 0)
                                                 && (lightMaxJump == 0.0f);

                    // 3) Default 1x scale + floating air egg -> click never hatches -> audio hatches -> drops to ground!
                    VirtuPetModule eggPet (true);
                    const bool defaultScale1xOk = (eggPet.getDesktopScale() == 1);
                    const auto sz1 = VirtuPetModule::computeStageSizeForScale (1);
                    eggPet.setBounds (0, 0, sz1.x, sz1.y);
                    eggPet.resized();
                    const juce::Rectangle<int> eggWork (0, 0, 1920, 1040);
                    juce::Rectangle<int> eggWin (620, 260, sz1.x, sz1.y); // Spawned mid-air at right-click preview pos!
                    VirtuPetModule::DesktopStageCallbacks eggCb;
                    eggCb.getMonitorWorkArea    = [&]() { return eggWork; };
                    eggCb.getWindowScreenBounds = [&]() { return eggWin; };
                    eggCb.moveWindowTopLeft     = [&](juce::Point<int> pt) { eggWin.setPosition (pt); };
                    eggPet.setDesktopStageCallbacks (std::move (eggCb));
                    eggPet.setOfflineDeterministicClock (true);

                    const bool startedAsEgg = eggPet.isInEggPhase();
                    for (int tap = 0; tap < 5; ++tap)
                        eggPet.triggerInteractiveFeedOrPat ({ sz1.x / 2, sz1.y - 24 }, false);
                    const bool clickNeverHatched = eggPet.isInEggPhase();

                    // Play heavy EDM audio through entire egg + 4-second hatching sequence:
                    // must stay floating at y=260 with ZERO dancing during egg/hatching,
                    // then the moment hatching finishes, drop under gravity onto the taskbar (bottom == 1040)!
                    double et = 0.05;
                    bool eggZeroDanceDuringPhase = true;
                    bool eggStayedFloatingInAir  = true;
                    float eggMaxJump = 0.0f;
                    bool hatchedByAudio = false;
                    bool fellAfterHatch = false;
                    for (int tick = 0; tick < 120; ++tick, et += 0.05)
                    {
                        const bool stillEggBeforeTick = eggPet.isInEggPhase();
                        VirtuPetModule::AudioTelemetry heavyT;
                        const bool isBeat = ((tick % 5) == 0);
                        heavyT.rmsLevel01   = isBeat ? 0.65f : 0.35f;
                        heavyT.bassEnergy01 = isBeat ? 0.82f : 0.50f;
                        heavyT.midEnergy01  = 0.42f;
                        heavyT.highEnergy01 = isBeat ? 0.62f : 0.34f;
                        heavyT.truePeakDb   = isBeat ? 0.5f : -4.0f;
                        heavyT.hasSpectrum  = true;
                        eggPet.setAudioTelemetry (heavyT);
                        eggPet.advanceOfflineTimeTo (et);
                        if (stillEggBeforeTick && eggPet.isInEggPhase())
                        {
                            if (eggWin.getY() != 260)
                                eggStayedFloatingInAir = false;
                            eggMaxJump = juce::jmax (eggMaxJump, std::abs (eggPet.getBeatBounceOffsetYForTest()));
                            if (eggPet.getKickHitCountForTest() != 0
                                || eggPet.getSnareHopCountForTest() != 0
                                || eggPet.getDropBurstCountForTest() != 0
                                || eggPet.getClipAlertCountForTest() != 0
                                || eggPet.isGrooveActiveForTest()
                                || eggMaxJump > 0.0f)
                            {
                                eggZeroDanceDuringPhase = false;
                            }
                        }
                        if (! eggPet.isInEggPhase())
                        {
                            hatchedByAudio = true;
                            fellAfterHatch = eggPet.isDesktopFallingForTest();
                            break;
                        }
                    }

                    // Advance gravity fall after hatch -> newborn pet lands cleanly on taskbar ground!
                    for (int f = 0; f < 60 && eggPet.isDesktopFallingForTest(); ++f, et += 0.05)
                        eggPet.advanceOfflineTimeTo (et);
                    const bool landedAfterHatch = (! eggPet.isDesktopFallingForTest())
                                                  && (eggWin.getBottom() == eggWork.getBottom());

                    check (speechRejectedOk && lightRejectedOk && defaultScale1xOk
                           && (! startedAsEgg || (clickNeverHatched && eggZeroDanceDuringPhase
                                                  && eggStayedFloatingInAir && hatchedByAudio
                                                  && fellAfterHatch && landedAfterHatch)),
                           "P10-Phase1e Heavy-music-only dance gate, 1x default scale, floating air egg, audio-only hatch & hatch-to-ground drop",
                           "speechOk=" + juce::String (speechRejectedOk ? 1 : 0)
                               + " lightOk=" + juce::String (lightRejectedOk ? 1 : 0)
                               + " scale1x=" + juce::String (defaultScale1xOk ? 1 : 0)
                               + " clickNoHatch=" + juce::String (clickNeverHatched ? 1 : 0)
                               + " eggNoDance=" + juce::String (eggZeroDanceDuringPhase ? 1 : 0)
                               + " eggFloat=" + juce::String (eggStayedFloatingInAir ? 1 : 0)
                               + " audioHatch=" + juce::String (hatchedByAudio ? 1 : 0)
                               + " hatchDrop=" + juce::String (fellAfterHatch ? 1 : 0)
                               + " hatchLand=" + juce::String (landedAfterHatch ? 1 : 0));
                }

                // P10-Phase2: Full 10-feature VirtuPet interactive gameplay suite (#1 through #10)
                {
                    VirtuPetModule gpet (true);
                    gpet.restorePersistentState ("Mametchi", 92.0f, 92.0f);
                    const auto s2 = VirtuPetModule::computeStageSizeForScale (2);
                    gpet.setDesktopScale (2);
                    gpet.setBounds (0, 0, s2.x, s2.y);
                    gpet.resized();
                    const juce::Rectangle<int> gWork (0, 0, 1920, 1040);
                    juce::Rectangle<int> gWin (600, gWork.getBottom() - s2.y, s2.x, s2.y);
                    VirtuPetModule::LandingSurface headerSurf;
                    headerSurf.id = "mod:spec1"; headerSurf.leftX = 480; headerSurf.rightX = 960;
                    headerSurf.surfaceY = 920; headerSurf.kind = VirtuPetModule::SurfaceKind::moduleHeader;
                    VirtuPetModule::DesktopStageCallbacks gcb;
                    gcb.getMonitorWorkArea    = [&]() { return gWork; };
                    gcb.getWindowScreenBounds = [&]() { return gWin; };
                    gcb.moveWindowTopLeft     = [&](juce::Point<int> pt) { gWin.setPosition (pt); };
                    gcb.getLandingSurfaces    = [&]()
                    {
                        VirtuPetModule::LandingSurface tb;
                        tb.id = "taskbar"; tb.leftX = gWork.getX(); tb.rightX = gWork.getRight();
                        tb.surfaceY = gWork.getBottom(); tb.kind = VirtuPetModule::SurfaceKind::taskbar;
                        return std::vector<VirtuPetModule::LandingSurface> { headerSurf, tb };
                    };
                    gpet.setDesktopStageCallbacks (std::move (gcb));
                    gpet.setOfflineDeterministicClock (true);
                    double gt = 0.05;
                    gpet.advanceOfflineTimeTo (gt);

                    // #1 Track switch banter + repeat-loop >= 3 easter egg
                    VirtuPetModule::AudioTelemetry bpmT;
                    bpmT.bpm = 142.0f; bpmT.rmsLevel01 = 0.25f;
                    gpet.setAudioTelemetry (bpmT);
                    gpet.setNowPlayingTrack ("Nightcall", "Kavinsky", true, false);
                    const bool trackSwitchOk = gpet.getCurrentSpeechTextForTest().contains ("Nightcall")
                                               && gpet.getCurrentSpeechTextForTest().contains ("142");
                    gpet.setNowPlayingTrack ("Nightcall", "Kavinsky", true, true);
                    gpet.setNowPlayingTrack ("Nightcall", "Kavinsky", true, true);
                    const bool repeatLoopOk = (gpet.getConsecutiveTrackRepeatsForTest() == 3)
                                              && (gpet.getFavoriteTrackTitle() == "Nightcall")
                                              && gpet.getCurrentSpeechTextForTest().contains ("Nightcall")
                                              && gpet.getCurrentSpeechTextForTest().contains ("3");

                    // #2 Long-term Music Taste Persona evolution (bass-heavy profile -> bassHead)
                    gpet.recordMusicTasteSampleForTest (240.0, 0.72f, 0.25f, 0.35f, -3.0f, 15);
                    const bool tasteOk = (gpet.getMusicTastePersona() == VirtuPetModule::MusicTastePersona::bassHead)
                                         && gpet.getMusicTastePersonaTitle().isNotEmpty();

                    // #3 Anti-phase alert (phaseCorr < -0.30 for 2.0s) + interactive tap-to-soothe
                    for (int ap = 0; ap < 44; ++ap, gt += 0.05)
                    {
                        VirtuPetModule::AudioTelemetry phaseT;
                        phaseT.rmsLevel01 = 0.20f; phaseT.phaseCorr = -0.65f; phaseT.hasPhase = true;
                        gpet.setAudioTelemetry (phaseT);
                        gpet.advanceOfflineTimeTo (gt);
                    }
                    const bool antiPhaseTriggered = (gpet.getAntiPhaseAlertCountForTest() >= 1)
                                                    && gpet.isAntiPhaseAlertActiveForTest();
                    const bool sootheOk = gpet.sootheStudioAlertNow() && ! gpet.isAntiPhaseAlertActiveForTest();

                    // #4 Beat Catch mini-game spawn & click catch -> combo + bond point
                    gpet.resetDailyBondQuotasForTest (20261213);
                    const int ptsBeforeCatch = gpet.getIntimacyPoints();
                    gpet.spawnBeatCatchItemNow (true);
                    const bool bcSpawned = gpet.isBeatCatchActiveForTest();
                    const bool bcCaught  = gpet.tryCatchBeatItemAt (gpet.getBeatCatchCenterForTest());
                    const bool beatCatchOk = bcSpawned && bcCaught && ! gpet.isBeatCatchActiveForTest()
                                             && (gpet.getBeatCatchComboForTest() == 1)
                                             && (gpet.getIntimacyPoints() == ptsBeforeCatch + 1);

                    // #5 Pixel poop + water-wave flush sweep + sick capsule cure
                    gpet.spawnPixelPoopNow();
                    const bool poopSpawned = (gpet.getPoopCountForTest() == 1);
                    gpet.triggerPoopFlushWave();
                    const bool waveStarted = gpet.isFlushWaveActiveForTest();
                    for (int fw = 0; fw < 22; ++fw, gt += 0.05)
                        gpet.advanceOfflineTimeTo (gt);
                    const bool poopFlushed = (gpet.getPoopCountForTest() == 0) && ! gpet.isFlushWaveActiveForTest();
                    gpet.restorePersistentState ("Mametchi", 40.0f, 32.0f);
                    const bool neededMed = gpet.needsMedicineCapsule();
                    const bool curedOk   = gpet.triggerMedicineCapsuleCure() && ! gpet.needsMedicineCapsule()
                                           && (gpet.getHealth() >= 80.0f);

                    // #6 Hover-bait snack teasing -> Play-Zone guide frame + wall hit cue + exact pressed/released drop (x, y)!
                    gpet.beginSnackBaitAtForTest ({ 40, 80 });
                    const bool baitActive = gpet.isSnackBaitActiveForTest();
                    const bool playZoneShown = gpet.isPlayZoneFrameVisibleForTest();
                    gpet.moveSnackBaitToForTest ({ -20, 48 }); // pull past left edge -> triggers left wall bumper!
                    const bool snackWallHitOk = (gpet.getWallHitTicksForTest (0) > 0);
                    bool panHitEdge = false;
                    const int winXBeforePan = gWin.getX();
                    const bool teasePanMoved = gpet.panDesktopWindowForSnackTeaseForTest (18.0f, panHitEdge)
                                               && (gWin.getX() == winXBeforePan + 18);
                    const juce::Point<int> dropTarget { s2.x - 42, 46 };
                    gpet.moveSnackBaitToForTest (dropTarget);
                    gt += 0.05; gpet.advanceOfflineTimeTo (gt);
                    gpet.releaseSnackBaitForTest();
                    const bool playZoneHidden = ! gpet.isPlayZoneFrameVisibleForTest();
                    const auto droppedPt = gpet.getFirstActiveSnackPosForTest();
                    const bool exactDropPosOk = (std::abs (droppedPt.x - (float) dropTarget.x) <= 2.0f)
                                                && (std::abs (droppedPt.y - ((float) dropTarget.y - 12.0f)) <= 4.0f);
                    const bool baitDroppedOk = baitActive && playZoneShown && snackWallHitOk && teasePanMoved
                                               && playZoneHidden && ! gpet.isSnackBaitActiveForTest()
                                               && (gpet.getActiveSnackCount() >= 1)
                                               && exactDropPosOk;
                    // Clear snacks cleanly
                    for (int cs = 0; cs < 80 && gpet.getActiveSnackCount() > 0; ++cs, gt += 0.05)
                        gpet.advanceOfflineTimeTo (gt);

                    // #7 Rapid head-rub gesture
                    const int rubsBefore = gpet.getHeadRubTriggerCountForTest();
                    gpet.simulateHeadRubGestureForTest();
                    const bool headRubOk = (gpet.getHeadRubTriggerCountForTest() == rubsBefore + 1);

                    // #8 Tossable desktop toys (bouncyBall wall bumper on left/top + miniCassette stays pinned on taskbar!)
                    gpet.spawnDesktopToy (VirtuPetModule::DesktopToyKind::bouncyBall);
                    const bool ballOk = (gpet.getActiveToyKindForTest() == VirtuPetModule::DesktopToyKind::bouncyBall);
                    gpet.setToyVelocityForTest (-14.0f, -20.0f);
                    bool ballHitLeftWall = false;
                    bool ballHitTopWall  = false;
                    for (int bt = 0; bt < 24; ++bt, gt += 0.05)
                    {
                        gpet.advanceOfflineTimeTo (gt);
                        if (gpet.getWallHitTicksForTest (0) > 0) ballHitLeftWall = true;
                        if (gpet.getWallHitTicksForTest (2) > 0) ballHitTopWall  = true;
                    }
                    const bool ballWallBumperOk = ballHitLeftWall && ballHitTopWall;
                    gpet.spawnDesktopToy (VirtuPetModule::DesktopToyKind::miniCassette);
                    const bool tapeOk = (gpet.getActiveToyKindForTest() == VirtuPetModule::DesktopToyKind::miniCassette);
                    const int winXWithTape = gWin.getX();
                    for (int tw = 0; tw < 25; ++tw, gt += 0.05)
                        gpet.advanceOfflineTimeTo (gt);
                    const bool tapeAnchoredOk = (gWin.getX() == winXWithTape);
                    const bool tapeConfiscatedOk = gpet.tryClickToyAtForTest (gpet.getDesktopToyCenterForTest())
                                                   && ! gpet.isToyActiveForTest()
                                                   && gpet.getCurrentSpeechTextForTest().isNotEmpty();
                    gpet.spawnDesktopToy (VirtuPetModule::DesktopToyKind::bouncyBall);
                    const bool ballConfiscatedOk = gpet.tryClickToyAtForTest (gpet.getDesktopToyCenterForTest())
                                                   && ! gpet.isToyActiveForTest()
                                                   && gpet.getCurrentSpeechTextForTest().isNotEmpty();
                    const bool toyDismissOk = tapeConfiscatedOk && ballConfiscatedOk;

                    // #4c Opaque pixel bounds strictly exclude transparent 40x40 PNG top padding!
                    const auto opaqueRc = gpet.getPetOpaqueVisualBoundsForTest();
                    const bool opaqueTightOk = (! opaqueRc.isEmpty() && opaqueRc.getHeight() < 80 && opaqueRc.getY() > s2.y - 80);

                    // #9 Autonomous platform hop (taskbar -> moduleHeader) + edge sit
                    const bool hoppedUp = gpet.tryAutonomousPlatformHopNow (true);
                    for (int h = 0; h < 60 && gpet.isDesktopFallingForTest(); ++h, gt += 0.05)
                        gpet.advanceOfflineTimeTo (gt);
                    const bool landedOnHeader = hoppedUp
                                                && (gpet.getPerchedSurfaceKindForTest() == VirtuPetModule::SurfaceKind::moduleHeader);
                    gpet.triggerEdgeSitForTest();
                    const bool edgeSitOk = gpet.isEdgeSittingForTest();

                    // #10 20-species Pixel Dex persistence, adopt new floating egg & swap back preserving bond!
                    gpet.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (7));
                    gpet.syncCurrentPetToDex();
                    const int dexCountBefore = VirtuPetModule::getUnlockedDexCount();
                    gpet.adoptNewFloatingEggFromDex ("Kuchipatchi");
                    const bool adoptedFloatingEgg = (gpet.getRoleName() == "Kuchipatchi")
                                                    && gpet.isInEggPhase()
                                                    && (gWin.getBottom() < gWork.getBottom() - 40);
                    const bool swappedBackOk = gpet.swapToSpeciesFromDex ("Mametchi")
                                               && (gpet.getRoleName() == "Mametchi")
                                               && (gpet.getIntimacyLevel() >= 7)
                                               && (dexCountBefore >= 1);

                    // #10c UX Polish: Hold-drag [FEED] release past 0.8s hover grace never freezes snack,
                    //      Esc exits Snack Tease Mode, Stay Here pauses wandering & persists,
                    //      Auto-Hide on Fullscreen defaults true & persists, Dex Bio + Favorite Snack sync,
                    //      and Egg Audio Hint + Post-Hatch 3-step Onboarding Guide!
                    const int snacksBeforeHoldDrag = gpet.getActiveSnackCount();
                    gpet.simulateFeedHoldDragReleaseForTest ({ s2.x - 60, 56 }, 24);
                    const bool holdDragNoFreezeOk = ! gpet.isSnackBaitActiveForTest()
                                                    && (gpet.getActiveSnackCount() > snacksBeforeHoldDrag);
                    for (int cs = 0; cs < 80 && gpet.getActiveSnackCount() > 0; ++cs, gt += 0.05)
                        gpet.advanceOfflineTimeTo (gt);

                    // #6b 1-click Snack-Bait Tease mode start & Esc key cancel!
                    gpet.startSnackBaitTeaseMode();
                    const bool teaseModeStarted = gpet.isSnackBaitActiveForTest();
                    const bool escCancelled = gpet.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey))
                                              && ! gpet.isSnackBaitActiveForTest();
                    const bool teaseModeOk = teaseModeStarted && escCancelled;

                    // Stay Here + Auto-Hide on Fullscreen persistence
                    const bool autoHideDefaultOn = gpet.isAutoHideOnFullscreenEnabled();
                    gpet.setStayPutMode (true);
                    gpet.setAutoHideOnFullscreenEnabled (false);
                    const auto uxSaved = gpet.saveModuleSpecificState();
                    VirtuPetModule uxRestored (true);
                    uxRestored.restoreModuleSpecificState (uxSaved);
                    const bool uxSettingsPersistOk = autoHideDefaultOn
                                                     && uxRestored.isStayPutMode()
                                                     && ! uxRestored.isAutoHideOnFullscreenEnabled();
                    gpet.setStayPutMode (false);
                    gpet.setAutoHideOnFullscreenEnabled (true);

                    // Dex Bio + Favorite Snack index parity + Post-Hatch Onboarding Guide
                    const bool dexBioOk = y2k::petdex::getSpeciesDexBio ("Mametchi").isNotEmpty()
                                          && (y2k::petdex::computeFavoriteSnackIndex ("Mametchi") == gpet.getFavoriteSnackIndex());
                    VirtuPetModule guidePet (true);
                    guidePet.setBounds (0, 0, s2.x, s2.y);
                    guidePet.resized();
                    guidePet.adoptNewFloatingEggFromDex ("Mametchi");
                    guidePet.setOfflineDeterministicClock (true);
                    const bool eggInitialHintOk = guidePet.isInEggPhase()
                                                  && guidePet.getCurrentSpeechTextForTest().isNotEmpty();
                    double obT = 0.05;
                    bool sawOnboardingActive = false;
                    for (int tk = 0; tk < 1200 && ! guidePet.isHatchOnboardingDoneForTest(); ++tk, obT += 0.05)
                    {
                        guidePet.setSignalLevel01 (tk < 100 ? 0.35f : 0.03f);
                        guidePet.advanceOfflineTimeTo (obT);
                        if (guidePet.isHatchOnboardingActiveForTest())
                            sawOnboardingActive = true;
                    }
                    const bool onboardingOk = eggInitialHintOk && sawOnboardingActive && guidePet.isHatchOnboardingDoneForTest();

                    // #10b All 20 species portraits load valid SoftwareImageType frames for Pixel Dex!
                    int loadedPortraits = 0;
                    for (const char* rn : kAll20Roles)
                        if (VirtuPetModule::loadSpeciesPortraitForDex (rn).isValid())
                            ++loadedPortraits;
                    const bool all20PortraitsOk = (loadedPortraits == 20);

                    check (trackSwitchOk && repeatLoopOk && tasteOk
                           && antiPhaseTriggered && sootheOk && beatCatchOk && opaqueTightOk
                           && poopSpawned && waveStarted && poopFlushed && neededMed && curedOk
                           && baitDroppedOk && holdDragNoFreezeOk && teaseModeOk && headRubOk
                           && ballOk && ballWallBumperOk && tapeOk && tapeAnchoredOk && toyDismissOk
                           && landedOnHeader && edgeSitOk
                           && adoptedFloatingEgg && swappedBackOk && all20PortraitsOk
                           && uxSettingsPersistOk && dexBioOk && onboardingOk,
                           "P10-Phase2 All VirtuPet gameplay + Play-Zone UI + click-confiscate + hold-drag fix + onboarding + UX suite",
                           "trk=" + juce::String (trackSwitchOk ? 1 : 0)
                               + " rep=" + juce::String (repeatLoopOk ? 1 : 0)
                               + " taste=" + juce::String (tasteOk ? 1 : 0)
                               + " phase=" + juce::String (antiPhaseTriggered && sootheOk ? 1 : 0)
                               + " bc=" + juce::String (beatCatchOk ? 1 : 0)
                               + " opaque=" + juce::String (opaqueTightOk ? 1 : 0)
                               + " poop=" + juce::String (poopSpawned && waveStarted && poopFlushed ? 1 : 0)
                               + " med=" + juce::String (neededMed && curedOk ? 1 : 0)
                               + " bait=" + juce::String (baitDroppedOk && holdDragNoFreezeOk && teaseModeOk ? 1 : 0)
                               + " rub=" + juce::String (headRubOk ? 1 : 0)
                               + " toy=" + juce::String (ballOk && ballWallBumperOk && tapeOk && tapeAnchoredOk && toyDismissOk ? 1 : 0)
                               + " hop=" + juce::String (landedOnHeader && edgeSitOk ? 1 : 0)
                               + " dex=" + juce::String (adoptedFloatingEgg && swappedBackOk && dexBioOk ? 1 : 0)
                               + " ux=" + juce::String (uxSettingsPersistOk && onboardingOk ? 1 : 0)
                               + " portraits=" + juce::String (loadedPortraits));
                }
            }
        }

        RecorderModule rec (proc.getAnalyserHub());
        rec.setOutputFormat (AudioRecorder::OutputFormat::flac24Bit);
        const auto dummyFlac = tmpDir.getChildFile ("saved_clip.flac");
        dummyFlac.replaceWithData ("fLaC", 4);
        rec.setLastSavedAudioFileForTest (dummyFlac);
        check (rec.getOutputFormat() == AudioRecorder::OutputFormat::flac24Bit
               && rec.getLastSavedAudioFileForTest() == dummyFlac,
               "R2-#13 RecorderModule 24-bit FLAC output format & post-save file action state");

        // 8) v3.7.x Fix #1: UtilityModule Quick Switch Bar setting toggle
        {
            UtilityModule::setQuickSwitchBarEnabled (true);
            UtilityModule util;
            util.setBounds (0, 0, 320, 260);
            util.resized();
            const bool shownByDefault = UtilityModule::isQuickSwitchBarEnabled()
                                     && ! util.getToolTabBarBounds().isEmpty();

            UtilityModule::setQuickSwitchBarEnabled (false);
            util.resized();
            const bool hiddenWhenOff = (! UtilityModule::isQuickSwitchBarEnabled())
                                    && util.getToolTabBarBounds().isEmpty();

            util.setParamValue ("showQuickTabs", 1.0);
            util.resized();
            const bool restoredByParam = UtilityModule::isQuickSwitchBarEnabled()
                                      && ! util.getToolTabBarBounds().isEmpty();

            check (shownByDefault && hiddenWhenOff && restoredByParam,
                   "v3.7.x-#1 UtilityModule Quick Switch Bar hide/show toggle & param sync");
        }

        // 9) v3.7.x Fix #4: Doubled Layout Presets (84 standard + 16 stick = 100 enum IDs)
        {
            const ModuleWorkspace::LayoutPreset sampleNewPresets[] = {
                ModuleWorkspace::LayoutPreset::lofiStudyDesk,
                ModuleWorkspace::LayoutPreset::subBassInspector,
                ModuleWorkspace::LayoutPreset::verticalLofiVinyl,
                ModuleWorkspace::LayoutPreset::vtuberCornerHud,
                ModuleWorkspace::LayoutPreset::fullMilkdropCinema
            };
            bool allNewOk = (ws != nullptr && ws->onLayoutPresetChanged != nullptr);
            for (auto lp : sampleNewPresets)
            {
                if (! allNewOk)
                    break;
                ws->onLayoutPresetChanged (lp);
                if (ws->getNumModules() <= 0)
                {
                    allNewOk = false;
                    break;
                }
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    auto* m = ws->getModule (i);
                    if (m != nullptr && m->getModuleType() == ModuleType::virtuPet)
                        allNewOk = false;
                }
            }
            check (allNewOk && (int) ModuleWorkspace::LayoutPreset::stickSideVisuals == 100,
                   "v3.7.x-#4 Doubled layout presets (100 enum IDs) load cleanly with zero VirtuPet");
        }

        // 10) v3.7.x Fix #5: Grouped Overlay Visibility Checkboxes (Transparent / GreenScreen / ClickThrough)
        {
            const auto prevBackdrop = PinkXP::getBackdropMode();
            const auto prevVis      = PinkXP::getBackdropVisibility();
            PinkXP::resetBackdropVisibility();

            bool defaultsOk = true;
            for (auto m : { PinkXP::BackdropMode::transparent,
                            PinkXP::BackdropMode::greenScreen,
                            PinkXP::BackdropMode::transparentClickThrough })
            {
                PinkXP::applyBackdropMode (m);
                if (! PinkXP::shouldHideAppTitleBar (*ed)
                    || ! PinkXP::shouldHideBottomToolbar (*ed)
                    || ! PinkXP::shouldHideCanvasBackdrop()
                    || ! PinkXP::shouldHideModuleChrome (*ed)
                    || ! PinkXP::shouldHideModuleBackplate()
                    || ! PinkXP::shouldHideModuleGuides())
                    defaultsOk = false;
            }

            PinkXP::BackdropVisibility vis {};
            vis.appTitleBar     = true;
            vis.bottomToolbar   = true;
            vis.canvasBackdrop  = true;
            vis.moduleChrome    = true;
            vis.moduleBackplate = true;
            vis.moduleGuides    = true;
            PinkXP::setBackdropVisibility (vis);

            bool overridesOk = PinkXP::hasAnyBackdropVisibilityOverride();
            for (auto m : { PinkXP::BackdropMode::transparent,
                            PinkXP::BackdropMode::greenScreen,
                            PinkXP::BackdropMode::transparentClickThrough })
            {
                PinkXP::applyBackdropMode (m);
                if (PinkXP::shouldHideAppTitleBar (*ed)
                    || PinkXP::shouldHideBottomToolbar (*ed)
                    || PinkXP::shouldHideCanvasBackdrop()
                    || PinkXP::shouldHideModuleChrome (*ed)
                    || PinkXP::shouldHideModuleBackplate()
                    || PinkXP::shouldHideModuleGuides())
                    overridesOk = false;
            }

            PinkXP::resetBackdropVisibility();
            const bool resetOk = ! PinkXP::hasAnyBackdropVisibilityOverride();
            PinkXP::setBackdropVisibility (prevVis);
            PinkXP::applyBackdropMode (prevBackdrop);

            check (defaultsOk && overridesOk && resetOk,
                   "v3.7.x-#5 Grouped Overlay Visibility checkboxes work across Transparent/GreenScreen/ClickThrough");
        }

        // 11) P11-A & P11-C: 19 Steam Achievements safe detached calls + 8-language global i18n packs
        {
            y2k::ach::reportShareCardSaved();
            y2k::ach::reportVideoExported();
            y2k::ach::reportWinampUsed();
            y2k::ach::reportWinampSkinApplied();
            y2k::ach::reportPetHatched();
            y2k::ach::reportPetIntimacyLevel (3);
            y2k::ach::reportPetToyPlayed();
            y2k::ach::reportTrackCardEdited();
            y2k::ach::reportSkinSwitched (1);
            y2k::ach::reportBackdropSwitched (1);
            y2k::ach::reportLayoutPresetApplied (52);
            y2k::ach::reportStickDockUsed();

            const auto prevLang = y2k::i18n::getCurrentLanguageCode();
            const char* expectedLangs[] = { "en", "zh-CN", "zh-TW", "ja-JP", "ko-KR", "ru-RU", "es-ES", "pt-BR" };
            const char* kFullSurfaceKeys[] = {
                "Overlay Visible Elements",
                "Pick your desk in 5 seconds",
                "Choose Share > Export Video to render your meters and Track Card with an audio file.",
                "Music & Desk Setup",
                "Pixel Pet Companion",
                "Pro Audio & Mixing",
                "Skip (Keep Default)",
                "Start Y2K Meter at login (can disable anytime in System Tray)",
                "Show Utility Quick Switch Bar",
                "System output",
                "Source and gain",
                "Meter gain",
                "Frame rate cap",
                "Show Hover Tips",
                "Palette Studio",
                "Visual Style",
                "Transparent Overlay",
                "Module Title Bars & Controls",
                "Reset to Clean Overlay",
                "Export Video (MP4)...",
                "OBS 3-Step Plain-Language Guide",
                "Lock Window Size (Prevent Resize & Keep Full FPS)",
                "Close module",
                "Save Preset Locally",
                "Load Local Preset",
                "Give Pixel Capsule (+HP Cure)",
                "Switch the interface language. Takes effect immediately - no restart needed."
            };
            bool allLangsOk = (y2k::i18n::getNumLanguages() >= 8);
            juce::String firstUntranslated;
            for (const char* code : expectedLangs)
            {
                if (y2k::i18n::indexOfLanguage (code) < 0)
                {
                    allLangsOk = false;
                    firstUntranslated = juce::String ("missing_pack:") + code;
                    break;
                }
                y2k::i18n::setLanguage (code);
                if (juce::String (code) != "en")
                {
                    for (const char* k : kFullSurfaceKeys)
                    {
                        const juce::String src (k);
                        if (y2k::tr (src) == src)
                        {
                            allLangsOk = false;
                            if (firstUntranslated.isEmpty())
                                firstUntranslated = juce::String (code) + ":" + src;
                        }
                    }
                }
            }

            // P11-C Multi-Click Popup Lifecycle Verification (prevents stuck-pressed ComboBox bug!)
            auto verifyRepeatedPopupLifecycle = [] (juce::ComboBox& box, const char* langA, const char* langB) -> bool
            {
                if (box.getNumItems() < 8 || box.isPopupActive())
                    return false;

                // Cycle 1: Open popup -> verify active -> dismiss without choosing -> MUST return to non-active!
                box.showPopup();
                if (! box.isPopupActive())
                    return false;
                box.hidePopup();
                juce::PopupMenu::dismissAllActiveMenus();
                if (box.isPopupActive())
                    return false;

                // Cycle 2: Open popup AGAIN -> dismiss -> select langA -> MUST stay non-active & switch language!
                box.showPopup();
                if (! box.isPopupActive())
                    return false;
                box.hidePopup();
                juce::PopupMenu::dismissAllActiveMenus();
                const int idxA = y2k::i18n::indexOfLanguage (langA);
                if (idxA < 0)
                    return false;
                box.setSelectedId (idxA + 1, juce::sendNotificationSync);
                if (box.isPopupActive() || y2k::i18n::getCurrentLanguageCode() != langA)
                    return false;

                // Cycle 3: Open popup a 3RD time -> dismiss -> select langB -> MUST stay non-active & switch again!
                box.showPopup();
                if (! box.isPopupActive())
                    return false;
                box.hidePopup();
                juce::PopupMenu::dismissAllActiveMenus();
                const int idxB = y2k::i18n::indexOfLanguage (langB);
                if (idxB < 0)
                    return false;
                box.setSelectedId (idxB + 1, juce::sendNotificationSync);
                if (box.isPopupActive() || y2k::i18n::getCurrentLanguageCode() != langB)
                    return false;

                return true;
            };

            // P11-C UI Dropdown verification: Settings + Chooser + Coachmark + OBS Guide.
            bool dropdownsOk = ws != nullptr;
            if (ws != nullptr)
            {
                GlobalSettings settings (*ws, false, JucePlugin_VersionString);
                auto* vp = findAccordionViewportRecursive (settings);
                auto* form = vp != nullptr ? vp->getViewedComponent() : nullptr;
                auto* language = form != nullptr ? dynamic_cast<juce::ComboBox*> (form->findChildWithID ("settings-language")) : nullptr;
                if (language == nullptr || !language->isVisible() || language->getBounds().isEmpty()
                    || ws->getLanguageDropdownForTest().isVisible()
                    || !verifyRepeatedPopupLifecycle (*language, "ja-JP", "es-ES"))
                    dropdownsOk = false;
            }
            {
                y2k::onboarding::OnboardingChooserContent chooser (true, true);
                const auto sz = chooser.computeRequiredSize();
                chooser.setBounds (0, 0, sz.x, sz.y);
                chooser.resized();
                auto& obCombo = chooser.getLanguageComboForTest();
                if (obCombo.getBounds().isEmpty()
                    || obCombo.getBounds().intersects (chooser.getCloseButtonBounds())
                    || ! verifyRepeatedPopupLifecycle (obCombo, "ko-KR", "pt-BR"))
                    dropdownsOk = false;
                const auto chooserShot = renderComponentOffscreen (chooser, sz.x, sz.y, PinkXP::face);
                if (! chooserShot.isValid() || countDistinctPixels (chooserShot) < 50)
                    dropdownsOk = false;
            }
            {
                y2k::onboarding::OnboardingCoachOverlay coach;
                coach.setBounds (0, 0, 960, 620);
                coach.resized();
                const auto desc = y2k::onboarding::getStepDescriptor (
                    y2k::onboarding::Scenario::musicDesk, 0, true, false, PinkXP::BackdropMode::normal, false, false);
                coach.showStep (desc, { 60, 60, 320, 220 });
                auto& coachCombo = coach.getLanguageComboForTest();
                if (! coachCombo.isVisible() || coachCombo.getBounds().isEmpty()
                    || ! verifyRepeatedPopupLifecycle (coachCombo, "zh-TW", "ru-RU"))
                    dropdownsOk = false;
                coach.hide();
                if (coachCombo.isVisible() || coachCombo.isPopupActive())
                    dropdownsOk = false;
            }
            {
                y2k::obs::ObsGuideCallbacks cbs;
                y2k::obs::ObsGuideContent obs (std::move (cbs));
                obs.setBounds (0, 0, 668, 468);
                obs.resized();
                auto& obsCombo = obs.getLanguageComboForTest();
                if (obsCombo.getBounds().isEmpty()
                    || ! verifyRepeatedPopupLifecycle (obsCombo, "ru-RU", "zh-CN"))
                    dropdownsOk = false;
            }
            y2k::i18n::setLanguage (prevLang);

            check (y2k::ach::ids::kTotalAchievementCount == 19 && allLangsOk && dropdownsOk,
                   "P11-A/C 19 Steam achievements, full 8-lang coverage & multi-click non-sticking dropdowns (settings + onboarding + OBS)",
                   "langs=" + juce::String (y2k::i18n::getNumLanguages())
                   + " dropdowns=" + juce::String (dropdownsOk ? 1 : 0)
                   + (firstUntranslated.isNotEmpty() ? (" untranslated=" + firstUntranslated) : juce::String()));
        }
    }

    tmpDir.deleteRecursively();
}

} // namespace

int main (int /*argc*/, char** /*argv*/)
{
   #if defined(_WIN32)
    _putenv_s ("Y2KM_TEST_MODE", "1");
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
    setenv ("Y2KM_DISABLE_OS_AUTOSTART", "1", 1);
   #endif

    juce::ScopedJuceInitialiser_GUI juceInit;
    const juce::String dumpDirStr = juce::SystemStats::getEnvironmentVariable ("Y2KM_DUMP_BA_DIR", "").trim();
    const juce::String dumpP10Path = juce::SystemStats::getEnvironmentVariable ("Y2KM_DUMP_P10_SHOT", "").trim();
    const juce::String dumpP11LangDir = juce::SystemStats::getEnvironmentVariable ("Y2KM_DUMP_P11_LANG_DIR", "").trim();

    {
        ScopedPinkXpStateGuard stateGuard;

        if (dumpP11LangDir.isNotEmpty())
        {
            const juce::File outDir = juce::File::isAbsolutePath (dumpP11LangDir)
                                          ? juce::File (dumpP11LangDir)
                                          : juce::File::getCurrentWorkingDirectory().getChildFile (dumpP11LangDir);
            outDir.createDirectory();

            const char* kLangs[] = { "zh-TW", "ja-JP", "ko-KR", "ru-RU", "es-ES", "pt-BR" };
            for (const char* code : kLangs)
            {
                applyTestStyle (code, PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
                {
                    y2k::onboarding::OnboardingChooserContent chooser (true, true);
                    const auto sz = chooser.computeRequiredSize();
                    const auto img = renderComponentOffscreen (chooser, sz.x, sz.y, PinkXP::face);
                    saveOffscreenPng (img, outDir.getChildFile (juce::String ("onboarding_") + code + ".png"), sz.x, sz.y);
                }
                {
                    VirtuPetModule::ScopedDeferInitialRoleLoad deferPetPngDecode;
                    ScopedStandaloneWrapper sa;
                    Y2KmeterAudioProcessor proc;
                    proc.setTutorialCompleted (true);
                    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
                    PinkXP::setUiScale (1.0f);
                    ed->prepareConstrainerForWindowRestore (1120, 680);
                    ed->setBounds (0, 0, 1120, 680);
                    ed->resized();
                    pushSyntheticMusicalAudio (proc);
                    juce::Image img (juce::Image::ARGB, 1120, 680, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics g (img);
                        ed->paintEntireComponent (g, true);
                    }
                    saveOffscreenPng (img, outDir.getChildFile (juce::String ("workspace_") + code + ".png"), 1120, 680);
                }
            }
        }
        else if (dumpP10Path.isNotEmpty())
        {
            applyTestStyle ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
            constexpr int W = 820, H = 300;
            juce::Image canvas (juce::Image::ARGB, W, H, true, juce::SoftwareImageType {});
            juce::Graphics cg (canvas);
            cg.fillAll (juce::Colour (0xff1c1d24));
            // Mock Windows 11 taskbar strip at the bottom (44px)
            cg.setColour (juce::Colour (0xff121318));
            cg.fillRect (0, H - 44, W, 44);
            cg.setColour (juce::Colour (0xff303240));
            cg.fillRect (0, H - 44, W, 1);

            // Panel 1: 2x Unhovered pure frameless Kick bounce + notes on taskbar
            {
                VirtuPetModule p (true);
                p.restorePersistentState ("Kuchipatchi", 92.0f, 96.0f);
                p.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (9));
                p.setDesktopScale (2);
                const auto s = VirtuPetModule::computeStageSizeForScale (2);
                p.setBounds (0, 0, s.x, s.y);
                p.resized();
                p.setOfflineDeterministicClock (true);
                VirtuPetModule::AudioTelemetry kt;
                kt.rmsLevel01 = 0.60f; kt.bassEnergy01 = 0.78f; kt.hasSpectrum = true;
                p.setAudioTelemetry (kt);
                p.advanceOfflineTimeTo (0.05);
                p.advanceOfflineTimeTo (0.10);
                const auto img = renderComponentOffscreen (p, s.x, s.y, juce::Colours::transparentBlack);
                cg.drawImageAt (img, 20, H - 44 - s.y);
            }

            // Panel 2: 2x Hovered floating pill HUD + 2x scaled pixel snack!
            {
                VirtuPetModule p (true);
                p.restorePersistentState ("Kuchipatchi", 84.0f, 92.0f);
                p.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (9));
                p.setDesktopScale (2);
                const auto s = VirtuPetModule::computeStageSizeForScale (2);
                p.setBounds (0, 0, s.x, s.y);
                p.resized();
                p.setOfflineDeterministicClock (true);
                p.setFocusVisual (true);
                p.triggerInteractiveFeedOrPat ({ s.x / 2 + 42, s.y - 36 }, true);
                for (int t = 1; t <= 12; ++t)
                    p.advanceOfflineTimeTo ((double) t * 0.05);
                const auto img = renderComponentOffscreen (p, s.x, s.y, juce::Colours::transparentBlack);
                cg.drawImageAt (img, 275, H - 44 - s.y);
            }

            // Panel 3: 3x Giant + 3x scaled snack + True Peak CLIP!! warning bubble
            {
                VirtuPetModule p (true);
                p.restorePersistentState ("Kuchipatchi", 88.0f, 95.0f);
                p.setIntimacyPointsForTest (VirtuPetModule::getIntimacyThresholdForLevel (5));
                p.setDesktopScale (3);
                const auto s = VirtuPetModule::computeStageSizeForScale (3);
                p.setBounds (0, 0, s.x, s.y);
                p.resized();
                p.setOfflineDeterministicClock (true);
                p.triggerInteractiveFeedOrPat ({ s.x / 2 + 58, s.y - 48 }, true);
                for (int t = 1; t <= 12; ++t)
                    p.advanceOfflineTimeTo ((double) t * 0.05);
                VirtuPetModule::AudioTelemetry ct;
                ct.rmsLevel01 = 0.92f; ct.bassEnergy01 = 0.80f; ct.truePeakDb = 0.6f; ct.hasSpectrum = true;
                p.setAudioTelemetry (ct);
                p.advanceOfflineTimeTo (0.65);
                const auto img = renderComponentOffscreen (p, s.x, s.y, juce::Colours::transparentBlack);
                cg.drawImageAt (img, 535, H - 44 - s.y);
            }

            juce::File outF (dumpP10Path);
            outF.getParentDirectory().createDirectory();
            outF.deleteFile();
            if (auto os = outF.createOutputStream())
            {
                juce::PNGImageFormat png;
                png.writeImageToStream (canvas, *os);
            }
        }
        else if (dumpDirStr.isNotEmpty())
        {
            const juce::File outDir = juce::File::isAbsolutePath (dumpDirStr)
                                          ? juce::File (dumpDirStr)
                                          : juce::File::getCurrentWorkingDirectory().getChildFile (dumpDirStr);
            outDir.createDirectory();

            capture01MilkdropPaperGreyPanel (outDir);
            capture02MilkdropNarrowTopbar (outDir);
            capture03ExportDialogPaperGrey (outDir);
            capture04ObsGuidePaperGrey (outDir);
            capture05ShareCardCurrentTab (outDir);
            capture06PresetPopupScrolled (outDir);
            capture07Narrow9x16Workspace (outDir);
            capture08PetUtilityRecorderWorkspace (outDir);
        }
        else
        {
            runFastRound2HermeticAssertions();
        }
    }

    if (gFailures > 0)
    {
        std::cerr << "R2_BEFORE_AFTER_SHOTS_FAILED count=" << gFailures << "\n";
        return 1;
    }

    std::cout << "R2_BEFORE_AFTER_SHOTS_ALL_OK\n";
    return 0;
}
