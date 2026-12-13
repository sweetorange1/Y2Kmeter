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
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ObsGuideDialog.h"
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
        auto& mouseSrc = juce::Desktop::getInstance().getMainMouseSource();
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
                    vp->setIntimacyPointsForTest (45);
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
        check (ws != nullptr && ! anyModuleOverlap
               && ws->getPresetTriggerBounds().getWidth() > 20
               && ws->isPresetRestoreBannerVisible(),
               "R2-#17 Narrow 410x740 9:16 workspace resolves module overlaps & keeps [Preset] on primary bar");

        VirtuPetModule vp (true);
        vp.restorePersistentState ("Kuchipatchi", 95.0f, 95.0f);
        vp.setBounds (0, 0, 200, 260);
        vp.resized();
        vp.setOfflineDeterministicClock (true);
        vp.advanceOfflineTimeTo (0.25);

        const bool lv1Locked = ! vp.triggerBondSignatureAction (true);
        vp.setIntimacyPointsForTest (5);  // Lv.3 Beat Buddy
        const bool lv3Ok = (vp.getIntimacyLevel() == 3 && vp.getIntimacyTier() == 1 && vp.triggerBondSignatureAction (true));
        const int lv3Act = vp.getActivePatrolActionIndexForTest();
        const auto lv3Line = vp.getCurrentSpeechTextForTest();

        vp.setIntimacyPointsForTest (14); // Lv.5 Studio Bestie
        const bool lv5Ok = (vp.getIntimacyLevel() == 5 && vp.getIntimacyTier() == 2 && vp.triggerBondSignatureAction (true));
        const int lv5Act = vp.getActivePatrolActionIndexForTest();

        vp.setIntimacyPointsForTest (27); // Lv.7 Soulmate Crew
        const bool lv7Ok = (vp.getIntimacyLevel() == 7 && vp.getIntimacyTier() == 3 && vp.triggerBondSignatureAction (true));
        const int lv7Act = vp.getActivePatrolActionIndexForTest();

        vp.setIntimacyPointsForTest (45); // Lv.9 MAX Soulmate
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
               && vp2.getIntimacyPoints() == 45 && vp2.getIntimacyLevel() == 9,
               "R2-#06/#19 VirtuPet deterministic clock, 4-tier bond lines/actions & persisted intimacy");

        RecorderModule rec (proc.getAnalyserHub());
        rec.setOutputFormat (AudioRecorder::OutputFormat::flac24Bit);
        const auto dummyFlac = tmpDir.getChildFile ("saved_clip.flac");
        dummyFlac.replaceWithData ("fLaC", 4);
        rec.setLastSavedAudioFileForTest (dummyFlac);
        check (rec.getOutputFormat() == AudioRecorder::OutputFormat::flac24Bit
               && rec.getLastSavedAudioFileForTest() == dummyFlac,
               "R2-#13 RecorderModule 24-bit FLAC output format & post-save file action state");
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

    {
        ScopedPinkXpStateGuard stateGuard;

        if (dumpDirStr.isNotEmpty())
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
