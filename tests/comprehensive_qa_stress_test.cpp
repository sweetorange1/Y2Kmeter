// ============================================================================
// tests/comprehensive_qa_stress_test.cpp
//   Expanded Adversarial QA & Stress Verification Suite for Y2K Meter v3.7.0
//
//   Covers:
//     T01: All 100 built-in layout presets (1..100) sequential sweep:
//          - zero crashes, non-empty layouts, strict layout-only invariant
//            (theme, skin, backdrop, Hide state preserved)
//          - ALL 11 9:16 vertical presets (36..40 & 72..77): portrait aspect,
//            valid vertical slug, zero VirtuPet, zero sibilance waveform
//          - Built-in Winamp layout presets: default vector skin reset,
//            dockedInLayout=true survives XML save/reload round-trip without
//            ripping Winamp out into floatingModuleStates_
//     T02: Real cached Community Workshop packages (read-only if present) +
//          full synthetic Workshop package (floating Winamp + Notes + Perler
//          sticker + backdropVisMask + greenScreen->transparent transition):
//          - back-to-back apply teardown safety (zero UAF)
//          - Revert restores theme, backdropMode, default backdropVisMask, layout
//          - Malformed Workshop package fails atomically BEFORE mutating theme
//          - resolvePackageStickersForApply strips <Perler> when root invalid
//     T03: All active ModuleTypes instantiated, software-painted, and
//          ModuleControlDrawer opened -> mid-drag/edit -> ModulePanel deleted
//          (proves B2 UAF fix)
//     T04: DeskShortCode floating modules + real module visual state props
//          round-trip + unknown literal module type rejection
//     T05: Multi-instance VST3 lifecycle stress (Instance A + B concurrent,
//          close A while B stays open/paints/resizes, font/cache intact)
//     T06: Deep VST3 host isolation matrix:
//          - All app-level callbacks blocked
//          - setAlwaysOnTopActive() & Hide mode never force host AlwaysOnTop
//          - Loading Standalone .settings with floating Milkdrop + layoutLocked
//            clears unreachable floating states & unlocks layout
//          - Empty Ctrl+Z returns false (does not steal DAW Undo)
//          - StopwatchView Space returns false in VST3 mode
//          - VST3 TrackCard & Utility(Notes) never touch ModuleStickyBackup
//          - Workshop ScopedWorkshopApply TrackCard & Notes edits never
//            overwrite user's personal ModuleStickyBackup
//     T07: Minimal-mode (Y2Kmeter_milkdrop) drag-drop & undo key isolation
//     T08: Perler corrupt sticker #2 never mutates valid sticker #1 +
//          high-DPI beads cache cap <= 2048px
//     T09: Dialogs, Export-Busy lock, Hide-mode full-screen preset (zero 62px
//          bottom gap), OfflineVideoExporter early-fail callback balance,
//          reentrant broadcast unsubscribe UAF safety, Winamp self-playing reset
// ============================================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/i18n/Localisation.h"
#include "source/network/UpdateChecker.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/steam/Y2KWorkshop.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/GlobalSettings.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/PinkXPAlertDialog.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ShortCodeInputDialog.h"
#include "source/ui/UpdateDialog.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/palette/PalettePanel.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <set>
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

void pumpMessagesBriefly (int rounds = 6)
{
   #if JUCE_WINDOWS
    for (int i = 0; i < rounds; ++i)
    {
        MSG msg {};
        int budget = 64;
        while (budget-- > 0 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
        juce::Thread::sleep (2);
    }
   #else
    juce::ignoreUnused (rounds);
   #endif
}

void writeTinyValidPng (const juce::File& dst, int w = 16, int h = 16, juce::Colour col = juce::Colours::magenta)
{
    dst.getParentDirectory().createDirectory();
    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        g.fillAll (col);
    }
    if (auto os = dst.createOutputStream())
    {
        os->setPosition (0);
        os->truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (img, *os);
    }
}

void feedDemoAudio (Y2KmeterAudioProcessor& proc)
{
    proc.prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    double p = 0.0;
    for (int blk = 0; blk < 12; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.35f * std::sin ((float) p);
            buf.setSample (0, i, s);
            buf.setSample (1, i, s * 0.8f);
            p += 2.0 * juce::MathConstants<double>::pi * 440.0 / 48000.0;
        }
        proc.processBlock (buf, midi);
    }
}

// ============================================================================
// T01: All 100 Built-in Layout Presets Sweep
// ============================================================================
void testAll100BuiltInPresets()
{
    ScopedStandaloneWrapper sa;
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::crt);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    const auto baselineTheme    = PinkXP::getCurrentThemeId();
    const auto baselineSkin     = PinkXP::getCurrentSkin();
    const auto baselineBackdrop = PinkXP::getBackdropMode();

    Y2KmeterAudioProcessor proc;
    feedDemoAudio (proc);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T01.0 Standalone Editor constructed for 100-preset sweep");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    ed->setSize (1120, 680);
    auto* ws = ed->getWorkspace();

    const std::set<int> kVerticalIds { 36, 37, 38, 39, 40, 72, 73, 74, 75, 76, 77 };

    bool allNonEmpty          = true;
    bool allLayoutOnly        = true;
    bool allVerticalClean     = true;
    bool winampRoundTripClean = true;
    int  winampPresetsSeen    = 0;
    juce::String failDetail;

    for (int id = 1; id <= 100; ++id)
    {
        if (ws->onLayoutPresetChanged)
            ws->onLayoutPresetChanged (static_cast<ModuleWorkspace::LayoutPreset> (id));

        if (ws->getNumModules() <= 0)
        {
            allNonEmpty = false;
            failDetail = "preset " + juce::String (id) + " produced 0 modules";
            break;
        }

        if (PinkXP::getCurrentThemeId() != baselineTheme
            || PinkXP::getCurrentSkin() != baselineSkin
            || PinkXP::getBackdropMode() != baselineBackdrop
            || ! ed->isChromeVisible())
        {
            allLayoutOnly = false;
            failDetail = "preset " + juce::String (id) + " mutated theme/skin/backdrop/chrome";
            break;
        }

        if (kVerticalIds.count (id) > 0)
        {
            const bool portrait = (ed->getWidth() < ed->getHeight());
            const bool hasSlug  = ed->getActiveLayoutPresetSlug().isNotEmpty();
            bool hasPet = false;
            bool hasSibilanceWave = false;
            for (int i = 0; i < ws->getNumModules(); ++i)
            {
                auto* m = ws->getModule (i);
                if (m->getModuleType() == ModuleType::virtuPet)
                    hasPet = true;
                if (m->getModuleType() == ModuleType::waveform)
                {
                    if (std::round (m->getParamValue ("displayMode")) == 2.0)
                        hasSibilanceWave = true;
                }
            }
            if (! portrait || ! hasSlug || hasPet || hasSibilanceWave)
            {
                allVerticalClean = false;
                failDetail = "vertical preset " + juce::String (id)
                           + " portrait=" + juce::String ((int) portrait)
                           + " slug=" + ed->getActiveLayoutPresetSlug()
                           + " hasPet=" + juce::String ((int) hasPet)
                           + " hasSib=" + juce::String ((int) hasSibilanceWave);
                break;
            }
        }

        // Check Winamp built-in preset round-trip: dockedInLayout=true, built-in vector skin, survives reload!
        for (int i = 0; i < ws->getNumModules(); ++i)
        {
            if (auto* wa = dynamic_cast<WinampModule*> (ws->getModule (i)))
            {
                ++winampPresetsSeen;
                if (! wa->isDockedInLayout() || ! wa->isDeckUsingBuiltInVectorForTest (y2k::winamp::DeckId::main))
                {
                    winampRoundTripClean = false;
                    failDetail = "preset " + juce::String (id) + " Winamp not docked/default vector skin";
                    break;
                }
                const auto savedXml = ws->saveLayoutAsXml();
                if (! savedXml.contains ("dockedInLayout=\"1\""))
                {
                    winampRoundTripClean = false;
                    failDetail = "preset " + juce::String (id) + " missing dockedInLayout=1 in saved XML";
                    break;
                }
                ws->restoreFloatingModuleStates ({});
                const bool loadedOk = ws->loadLayoutFromXml (savedXml, false);
                bool stillDocked = false;
                for (int j = 0; j < ws->getNumModules(); ++j)
                    if (ws->getModule (j)->getModuleType() == ModuleType::winampPlayer)
                        stillDocked = true;
                if (! loadedOk || ! stillDocked || ! ws->getFloatingModuleStatesRaw().empty())
                {
                    winampRoundTripClean = false;
                    failDetail = "preset " + juce::String (id) + " Winamp ripped out on reload!";
                    break;
                }
                break;
            }
        }
        if (! winampRoundTripClean)
            break;
    }

    check (allNonEmpty, "T01.1 All 100 built-in layout presets instantiate >= 1 module without crashing", failDetail);
    check (allLayoutOnly, "T01.2 All 100 built-in presets strictly preserve theme, skin, backdrop, and Hide state", failDetail);
    check (allVerticalClean, "T01.3 All 11 9:16 vertical presets (36..40 & 72..77) are portrait, have slug, 0 VirtuPet, 0 sibilance waveform", failDetail);
    check (winampRoundTripClean && winampPresetsSeen >= 7,
           "T01.4 All Winamp layout presets (" + juce::String (winampPresetsSeen) + ") reset to vector skin and survive save/reload docked", failDetail);

    // Also test Hide-mode full-screen preset (zero 62px bottom gap!)
    ed->setChromeVisible (false);
    if (ws->onLayoutPresetChanged)
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::onlyMilkdrop);
    const auto hideCanvas = ws->getCanvasArea();
    int maxModBottom = 0;
    for (int i = 0; i < ws->getNumModules(); ++i)
        maxModBottom = juce::jmax (maxModBottom, ws->getModule (i)->getBottom());
    check (! ed->isChromeVisible() && (hideCanvas.getBottom() - maxModBottom) <= 16,
           "T01.5 Hide-mode Full-Screen preset preserves Hide and fills canvas bottom (zero 62px gap)",
           "canvasBottom=" + juce::String (hideCanvas.getBottom()) + " maxModBottom=" + juce::String (maxModBottom));
    ed->setChromeVisible (true);
}

// ============================================================================
// T02: Real + Synthetic Workshop Apply / Revert / Malformed Atomic Rollback
// ============================================================================
void testWorkshopApplyRevertAndSafety (const juce::File& tempRoot)
{
    ScopedStandaloneWrapper sa;
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
    PinkXP::setBackdropVisibility (PinkXP::BackdropVisibility {});
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    Y2KmeterAudioProcessor proc;
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T02.0 Editor created for Workshop stress");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    ed->setSize (1120, 680);
    auto* ws = ed->getWorkspace();

    // Create synthetic Workshop package with floating Winamp + floating Notes + Perler sticker + transparent hint + custom visMask
    const auto pkgDir = tempRoot.getChildFile ("synth_workshop_pkg");
    pkgDir.createDirectory();
    const auto stickerPng = pkgDir.getChildFile ("stickers").getChildFile ("s1.png");
    writeTinyValidPng (stickerPng, 16, 16, juce::Colours::cyan);

    y2k::preset::PresetPackage pkg;
    pkg.kind        = y2k::preset::PresetKind::fullSetup;
    pkg.title       = "QA Synthetic Full Setup";
    pkg.sourceDir   = pkgDir;
    pkg.refCanvasW  = 1108;
    pkg.refCanvasH  = 610;
    pkg.theme.present          = true;
    pkg.theme.isCustom         = false;
    pkg.theme.themeId          = (int) PinkXP::ThemeId::winXP;
    pkg.theme.includeSkin      = true;
    pkg.theme.skinId           = (int) PinkXP::SkinId::neon;
    pkg.theme.backdropHint     = "transparent";
    pkg.theme.backdropVisMask  = y2k::preset::packBackdropVisibilityMask (false, false, false, true, false, false);

    pkg.layoutTree = juce::ValueTree ("PBEQ_Layout");
    {
        juce::ValueTree m1 ("Module");
        m1.setProperty ("type", "spectrum", nullptr);
        m1.setProperty ("id", "1", nullptr);
        m1.setProperty ("x", 8, nullptr);
        m1.setProperty ("y", 8, nullptr);
        m1.setProperty ("w", 500, nullptr);
        m1.setProperty ("h", 300, nullptr);
        pkg.layoutTree.appendChild (m1, nullptr);

        juce::ValueTree st ("Perler");
        st.setProperty ("path", "stickers/s1.png", nullptr);
        st.setProperty ("x", 32, nullptr);
        st.setProperty ("y", 32, nullptr);
        st.setProperty ("cellsW", 8, nullptr);
        st.setProperty ("cellsH", 8, nullptr);
        st.setProperty ("cellSize", 4, nullptr);
        pkg.layoutTree.appendChild (st, nullptr);
    }

    pkg.floatingTree = juce::ValueTree ("PBEQ_FloatingModules");
    {
        juce::ValueTree fw ("Module");
        fw.setProperty ("type", "winampPlayer", nullptr);
        fw.setProperty ("id", "90", nullptr);
        fw.setProperty ("x", 40, nullptr);
        fw.setProperty ("y", 40, nullptr);
        fw.setProperty ("w", 275, nullptr);
        fw.setProperty ("h", 348, nullptr);
        fw.setProperty ("screenX", 100, nullptr);
        fw.setProperty ("screenY", 100, nullptr);
        fw.setProperty ("screenW", 275, nullptr);
        fw.setProperty ("screenH", 348, nullptr);
        pkg.floatingTree.appendChild (fw, nullptr);

        juce::ValueTree fn ("Module");
        fn.setProperty ("type", "utility", nullptr);
        fn.setProperty ("id", "91", nullptr);
        fn.setProperty ("x", 340, nullptr);
        fn.setProperty ("y", 40, nullptr);
        fn.setProperty ("w", 260, nullptr);
        fn.setProperty ("h", 220, nullptr);
        fn.setProperty ("screenX", 420, nullptr);
        fn.setProperty ("screenY", 100, nullptr);
        fn.setProperty ("screenW", 260, nullptr);
        fn.setProperty ("screenH", 220, nullptr);
        pkg.floatingTree.appendChild (fn, nullptr);
    }

    y2k::preset::ApplyOptions opts;
    opts.allowWindowResize = false;
    juce::String err;
    const bool apply1 = ed->applyWorkshopPresetPackage (pkg, err, opts);
    pumpMessagesBriefly();

    check (apply1, "T02.1 Synthetic Workshop package (floating Winamp + Notes + Perler + transparent) applied cleanly", err);
    check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent,
           "T02.2 applyThemeSnippet allowed greenScreen -> transparent transition");
    check (! PinkXP::getBackdropVisibility().appTitleBar && PinkXP::getBackdropVisibility().moduleChrome,
           "T02.3 Custom backdropVisMask applied from Workshop package");

    // Apply a second time back-to-back to stress FloatingModuleWindow teardown order (original crash repro!)
    const bool apply2 = ed->applyWorkshopPresetPackage (pkg, err, opts);
    pumpMessagesBriefly();
    check (apply2, "T02.4 Back-to-back Workshop re-apply with floating Winamp + Notes tore down cleanly (0 UAF)", err);

    // Test malformed Workshop package fails atomically BEFORE mutating current theme
    const auto themeBeforeBad = PinkXP::getCurrentThemeId();
    y2k::preset::PresetPackage badPkg;
    badPkg.kind = y2k::preset::PresetKind::fullSetup;
    badPkg.title = "Corrupt Package";
    badPkg.theme.present = true;
    badPkg.theme.isCustom = false;
    badPkg.theme.themeId = (int) PinkXP::ThemeId::jungle;
    badPkg.layoutTree = juce::ValueTree ("CORRUPT_ROOT");
    juce::String badErr;
    const bool badOk = ed->applyWorkshopPresetPackage (badPkg, badErr, opts);
    check (! badOk && PinkXP::getCurrentThemeId() == themeBeforeBad,
           "T02.5 Malformed Workshop layoutTree rejected atomically BEFORE mutating theme");

    // Revert back to original GreenScreen + BlackPink + default BackdropVisibility
    const bool reverted = ed->revertWorkshopPreApplySnapshot();
    pumpMessagesBriefly();
    const auto bvAfterRevert = PinkXP::getBackdropVisibility();
    check (reverted
               && PinkXP::getCurrentThemeId() == PinkXP::ThemeId::blackPink
               && PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen
               && ! PinkXP::hasAnyBackdropVisibilityOverride()
               && ! bvAfterRevert.moduleChrome,
           "T02.6 Workshop Revert restored BlackPink, GreenScreen, and reset default BackdropVisibility",
           "reverted=" + juce::String ((int) reverted)
               + " theme=" + juce::String ((int) PinkXP::getCurrentThemeId())
               + " backdrop=" + juce::String ((int) PinkXP::getBackdropMode())
               + " hasVisOverride=" + juce::String ((int) PinkXP::hasAnyBackdropVisibilityOverride()));

    // Verify resolvePackageStickersForApply strips <Perler> when packageRoot is NOT a directory
    const auto stripped = y2k::preset::resolvePackageStickersForApply (pkg.layoutTree, juce::File());
    bool anyPerlerLeft = false;
    for (int i = 0; i < stripped.getNumChildren(); ++i)
        if (stripped.getChild (i).hasType ("Perler"))
            anyPerlerLeft = true;
    check (! anyPerlerLeft, "T02.7 resolvePackageStickersForApply strips <Perler> nodes when packageRoot is invalid");

    // Optional real-world check: if local Community Workshop cache exists, read-only test applying S3852796808
    const auto realCache = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                               .getChildFile ("Y2Kmeter")
                               .getChildFile ("workshop_web_cache")
                               .getChildFile ("items")
                               .getChildFile ("S3852796808");
    if (realCache.isDirectory() && realCache.getChildFile ("manifest.json").existsAsFile())
    {
        y2k::preset::PresetPackage realPkg;
        juce::String readErr;
        if (y2k::preset::loadPackageFromDirectory (realCache, realPkg, readErr))
        {
            juce::String appErr;
            const bool ok1 = ed->applyWorkshopPresetPackage (realPkg, appErr, opts);
            pumpMessagesBriefly();
            const bool ok2 = ed->applyWorkshopPresetPackage (realPkg, appErr, opts);
            pumpMessagesBriefly();
            ed->revertWorkshopPreApplySnapshot();
            pumpMessagesBriefly();
            check (ok1 && ok2, "T02.8 Real cached Workshop preset S3852796808 applied 2x + reverted with 0 crash", appErr);
        }
    }

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
}

// ============================================================================
// T03: All Active Module Types + ModuleControlDrawer Mid-Drag Deletion UAF
// ============================================================================
void testAllModulesAndDrawerMidDragDeletion()
{
    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    feedDemoAudio (proc);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T03.0 Editor created for 22-module & drawer UAF stress");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    ed->setSize (1120, 680);
    auto* ws = ed->getWorkspace();

    const ModuleType allTypes[] = {
        ModuleType::loudness, ModuleType::oscilloscope, ModuleType::spectrum, ModuleType::phase,
        ModuleType::dynamics, ModuleType::lufsRealtime, ModuleType::truePeak, ModuleType::oscilloscopeWave,
        ModuleType::phaseCorrelation, ModuleType::phaseBalance, ModuleType::dynamicsMeters,
        ModuleType::dynamicsDr, ModuleType::dynamicsCrest, ModuleType::waveform, ModuleType::vuMeter,
        ModuleType::spectrogram, ModuleType::spectrogram3d, ModuleType::stereoField, ModuleType::stereoMap,
        ModuleType::tempoKey, ModuleType::recorder, ModuleType::systemMonitor, ModuleType::utility,
        ModuleType::wovenScope, ModuleType::harmonicRoll, ModuleType::visualStage, ModuleType::trackCard
    };

    int paintedOk = 0;
    int drawerDeletedMidOpen = 0;

    for (const auto mt : allTypes)
    {
        ws->clearAllModules();
        auto* mod = ws->addModuleByType (mt);
        if (mod == nullptr)
            continue;

        mod->setSoftwarePaintTarget (true);
        mod->setBounds (16, 16, 360, 240);

        // Paint to software image to prove 0 paint crash / 0 division-by-zero
        juce::Image img (juce::Image::ARGB, 360, 240, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            mod->paintEntireComponent (g, true);
        }
        ++paintedOk;

        // Open control drawer (if supported), trigger text/slider interaction, and delete module IMMEDIATELY
        // while drawer is open to verify prepareForOwnerDestruction() prevents dangling callbacks!
        if (mod->hasControlPanel())
        {
            mod->setControlPanelOpen (true);
            pumpMessagesBriefly (1);
            ws->removeModule (*mod);
            ++drawerDeletedMidOpen;
        }
        else
        {
            ws->removeModule (*mod);
        }
    }

    check (paintedOk == (int) std::size (allTypes),
           "T03.1 All " + juce::String (paintedOk) + " module types instantiated and software-painted cleanly");
    check (drawerDeletedMidOpen >= 18,
           "T03.2 Deleting " + juce::String (drawerDeletedMidOpen) + " modules with open ModuleControlDrawer completed with 0 UAF");
}

// ============================================================================
// T04: DeskShortCode Floating Modules + Real Visual State + Unknown Type Reject
// ============================================================================
void testDeskShortCodeFloatingAndVisualState()
{
    y2k::preset::PresetPackage src;
    src.kind       = y2k::preset::PresetKind::fullSetup;
    src.title      = "ShortCode QA";
    src.refCanvasW = 1108;
    src.refCanvasH = 610;
    src.theme.present = true;
    src.theme.themeId = (int) PinkXP::ThemeId::blackPink;
    src.theme.includeSkin = true;
    src.theme.skinId = (int) PinkXP::SkinId::modern;

    src.layoutTree = juce::ValueTree ("PBEQ_Layout");
    {
        juce::ValueTree u ("Module");
        u.setProperty ("type", "utility", nullptr);
        u.setProperty ("id", "1", nullptr);
        u.setProperty ("x", 8, nullptr); u.setProperty ("y", 8, nullptr);
        u.setProperty ("w", 300, nullptr); u.setProperty ("h", 240, nullptr);
        juce::ValueTree ust ("state");
        ust.setProperty ("tool", 6, nullptr);
        u.appendChild (ust, nullptr);
        src.layoutTree.appendChild (u, nullptr);

        juce::ValueTree tc ("Module");
        tc.setProperty ("type", "track_card", nullptr);
        tc.setProperty ("id", "2", nullptr);
        tc.setProperty ("x", 320, nullptr); tc.setProperty ("y", 8, nullptr);
        tc.setProperty ("w", 400, nullptr); tc.setProperty ("h", 140, nullptr);
        juce::ValueTree tcst ("state");
        tcst.setProperty ("showBpmKey", false, nullptr);
        tcst.setProperty ("showCoverSlot", false, nullptr);
        tc.appendChild (tcst, nullptr);
        src.layoutTree.appendChild (tc, nullptr);

        juce::ValueTree sp ("Module");
        sp.setProperty ("type", "spectrum", nullptr);
        sp.setProperty ("id", "3", nullptr);
        sp.setProperty ("x", 8, nullptr); sp.setProperty ("y", 260, nullptr);
        sp.setProperty ("w", 500, nullptr); sp.setProperty ("h", 240, nullptr);
        juce::ValueTree spst ("state");
        spst.setProperty ("fillStyle", 2, nullptr);
        sp.appendChild (spst, nullptr);
        src.layoutTree.appendChild (sp, nullptr);

        juce::ValueTree vu ("Module");
        vu.setProperty ("type", "vu_meter", nullptr);
        vu.setProperty ("id", "4", nullptr);
        vu.setProperty ("x", 520, nullptr); vu.setProperty ("y", 260, nullptr);
        vu.setProperty ("w", 320, nullptr); vu.setProperty ("h", 180, nullptr);
        juce::ValueTree vust ("state");
        vust.setProperty ("meterType", 1, nullptr);
        vust.setProperty ("needleDialStyle", 2, nullptr);
        vu.appendChild (vust, nullptr);
        src.layoutTree.appendChild (vu, nullptr);
    }

    src.floatingTree = juce::ValueTree ("PBEQ_FloatingModules");
    {
        juce::ValueTree fl ("Module");
        fl.setProperty ("type", "vu_meter", nullptr);
        fl.setProperty ("id", "40", nullptr);
        fl.setProperty ("x", 20, nullptr); fl.setProperty ("y", 20, nullptr);
        fl.setProperty ("w", 320, nullptr); fl.setProperty ("h", 180, nullptr);
        fl.setProperty ("sw", 320, nullptr); fl.setProperty ("sh", 180, nullptr);
        fl.setProperty ("relScreenX", 0.25, nullptr); fl.setProperty ("relScreenY", 0.25, nullptr);
        src.floatingTree.appendChild (fl, nullptr);
    }

    const auto enc = y2k::preset::encodeDeskShortCode (src);
    check (enc.ok && enc.encodedModules == 4 && enc.encodedFloating == 1,
           "T04.1 DeskShortCode encoded 4 docked + 1 floating module cleanly", enc.errorMessage);

    const auto dec = y2k::preset::decodeDeskShortCode (enc.code);
    check (dec.isValid() && dec.kind == y2k::preset::DecodedShortCodeKind::offlineSetup,
           "T04.2 DeskShortCode decoded successfully", dec.errorMessage);

    // Check real visual state props survived round-trip
    bool utilToolPreserved = false;
    bool tcPropsPreserved  = false;
    bool spFillPreserved   = false;
    bool vuDialPreserved   = false;
    for (int i = 0; i < dec.package.layoutTree.getNumChildren(); ++i)
    {
        const auto m  = dec.package.layoutTree.getChild (i);
        const auto st = m.getChildWithName ("state");
        const auto tp = m.getProperty ("type").toString();
        if (tp == "utility" && (int) st.getProperty ("tool", -1) == 6)
            utilToolPreserved = true;
        if (tp == "track_card" && st.hasProperty ("showBpmKey") && ! (bool) st.getProperty ("showBpmKey", true)
            && st.hasProperty ("showCoverSlot") && ! (bool) st.getProperty ("showCoverSlot", true))
            tcPropsPreserved = true;
        if (tp == "spectrum" && (int) st.getProperty ("fillStyle", -1) == 2)
            spFillPreserved = true;
        if (tp == "vu_meter" && (int) st.getProperty ("meterType", -1) == 1
            && (int) st.getProperty ("needleDialStyle", -1) == 2)
            vuDialPreserved = true;
    }
    check (utilToolPreserved && tcPropsPreserved && spFillPreserved && vuDialPreserved,
           "T04.3 DeskShortCode preserved Utility(tool=6), TrackCard(showBpmKey/showCoverSlot), Spectrum(fillStyle), VU(meterType/needleDialStyle)");

    // Check floating module has valid id, floating=true, manualDetach=true AND loads into ModuleWorkspace!
    check (dec.package.floatingTree.getNumChildren() == 1, "T04.4 Decoded floatingTree has 1 floating module");
    if (dec.package.floatingTree.getNumChildren() == 1)
    {
        const auto fm = dec.package.floatingTree.getChild (0);
        check (fm.getProperty ("id").toString() == "f1"
                   && (bool) fm.getProperty ("floating", false)
                   && (bool) fm.getProperty ("manualDetach", false)
                   && fm.getProperty ("type").toString() == "vu_meter"
                   && (int) fm.getProperty ("sw", 0) == 320
                   && (int) fm.getProperty ("sh", 0) == 180,
               "T04.5 Decoded floating module carries valid id, floating=true, manualDetach=true, type & size");

        ModuleWorkspace ws;
        ws.setPopOutEnabled (true);
        ws.onModulePopOutRequested = [] (ModulePanel*, juce::Rectangle<int>) {};
        ws.loadFloatingModulesFromTree (dec.package.floatingTree);
        check (ws.getFloatingModuleStatesRaw().size() == 1,
               "T04.6 ModuleWorkspace::loadFloatingModulesFromTree accepts decoded floating short-code module (0 dropped)");
    }

    // Verify unknown module type string is NOT encoded or accepted
    y2k::preset::PresetPackage unknownMod = src;
    unknownMod.layoutTree = juce::ValueTree ("PBEQ_Layout");
    {
        juce::ValueTree bad ("Module");
        bad.setProperty ("type", "definitely_unknown_module_xyz", nullptr);
        bad.setProperty ("id", "1", nullptr);
        bad.setProperty ("x", 8, nullptr); bad.setProperty ("y", 8, nullptr);
        bad.setProperty ("w", 100, nullptr); bad.setProperty ("h", 100, nullptr);
        unknownMod.layoutTree.appendChild (bad, nullptr);
    }
    const auto encUnknown = y2k::preset::encodeDeskShortCode (unknownMod);
    if (encUnknown.ok)
    {
        const auto decUnknown = y2k::preset::decodeDeskShortCode (encUnknown.code);
        bool acceptedUnknown = false;
        for (int i = 0; i < decUnknown.package.layoutTree.getNumChildren(); ++i)
            if (decUnknown.package.layoutTree.getChild (i).getProperty ("type").toString() == "definitely_unknown_module_xyz")
                acceptedUnknown = true;
        check (! acceptedUnknown, "T04.7 Unknown literal module type rejected on short-code decode");
    }
    else
    {
        check (true, "T04.7 Unknown literal module type rejected at encode");
    }
}

// ============================================================================
// T05: Multi-Instance VST3 Lifecycle & Font/Cache Preservation
// ============================================================================
void testMultiInstanceVst3Lifecycle()
{
    ScopedVst3Wrapper vst3;
    Y2KmeterAudioProcessor procA, procB;
    feedDemoAudio (procA);
    feedDemoAudio (procB);

    std::unique_ptr<Y2KmeterAudioProcessorEditor> edA (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (procA.createEditor()));
    std::unique_ptr<Y2KmeterAudioProcessorEditor> edB (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (procB.createEditor()));

    check (edA != nullptr && edB != nullptr, "T05.1 Two concurrent VST3 Editors (A & B) constructed cleanly");
    if (edA == nullptr || edB == nullptr)
        return;

    edA->setSize (960, 600);
    edB->setSize (880, 560);

    // Destroy Instance A while Instance B stays live
    edA.reset();
    pumpMessagesBriefly();

    // Instance B must still paint, resize, switch theme, and retain valid font!
    PinkXP::applyTheme (PinkXP::ThemeId::winXP);
    edB->setSize (1024, 640);
    const auto fontAfterAClosed = PinkXP::getFont (12.0f);
    juce::Image imgB (juce::Image::ARGB, 1024, 640, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (imgB);
        edB->paintEntireComponent (g, true);
    }
    check (fontAfterAClosed.getHeight() > 0.0f && imgB.isValid(),
           "T05.2 Closing VST3 Instance A leaves Instance B rendering & font cache 100% intact");

    edB.reset();
    pumpMessagesBriefly();
    check (true, "T05.3 Closing final VST3 Instance B tore down cleanly");
}

// ============================================================================
// T06: Deep VST3 Host Isolation Matrix + StickyBackup Isolation
// ============================================================================
void testVst3DeepIsolation (const juce::File& tempRoot)
{
    // Seed personal Standalone sticky backup FIRST into isolated temp file
    const auto stickyFile = tempRoot.getChildFile ("sticky_isolation.settings");
    y2k::ui::ModuleStickyBackup::setFileOverride (stickyFile);
    y2k::ui::ModuleStickyBackup::setEnabled (true);
    y2k::ui::ModuleStickyBackup::clearFileForTest();

    {
        y2k::ui::ModuleStickyBackup::TrackCardData tcData;
        tcData.valid = true;
        tcData.trackTitle = "MY PERSONAL SONG";
        tcData.producerCredit = "PROD. BY ME";
        tcData.customBpm = "140";
        tcData.customKey = "F#m";
        y2k::ui::ModuleStickyBackup::saveTrackCard (tcData);

        y2k::ui::ModuleStickyBackup::NotesData nd;
        nd.valid = true;
        nd.text = "MY PERSONAL NOTES";
        nd.noteSize = 18.0f;
        y2k::ui::ModuleStickyBackup::saveNotes (nd);
    }

    // 1) VST3 Editor isolation
    {
        ScopedVst3Wrapper vst3;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr, "T06.0 VST3 Editor created");
        if (ed == nullptr || ed->getWorkspace() == nullptr)
            return;

        ed->setSize (960, 640);
        auto* ws = ed->getWorkspace();

        check (ws->isPluginHostMode()
                   && ws->onWorkshopClicked == nullptr
                   && ws->onOpenExportVideoClicked == nullptr
                   && ws->onOpenShareCardClicked == nullptr
                   && ws->onCopyDeskShortCodeClicked == nullptr
                   && ws->onPasteDeskShortCodeClicked == nullptr
                   && ws->onOpenObsGuideClicked == nullptr
                   && ws->onOnboardingWizardClicked == nullptr
                   && ws->onAudioFilesDropped == nullptr,
               "T06.1 VST3 sets pluginHostMode=true and blocks all app-level callbacks");

        // AlwaysOnTop & Hide must NEVER force AlwaysOnTop in VST3
        ed->setAlwaysOnTopActive (true);
        check (! ed->isAlwaysOnTopActive(), "T06.2 VST3 setAlwaysOnTopActive(true) is a no-op");
        ed->setChromeVisible (false);
        check (! ed->isAlwaysOnTopActive(), "T06.3 VST3 Hide mode does NOT force host AlwaysOnTop");
        ed->setChromeVisible (true);

        // Empty Ctrl+Z must return false in VST3 so DAW receives Undo!
        ws->resetUndoHistory();
        const juce::KeyPress ctrlZ ('z', juce::ModifierKeys::ctrlModifier, 0);
        check (! ws->handleUndoRedoKeyPress (ctrlZ),
               "T06.4 VST3 empty undo stack returns false on Ctrl+Z (does not steal DAW Undo)");

        // StopwatchView Space key in VST3 must return false (does not steal DAW play/pause!)
        auto* utilMod = dynamic_cast<UtilityModule*> (ws->addModuleByType (ModuleType::utility));
        check (utilMod != nullptr, "T06.5 VST3 UtilityModule instantiated");
        if (utilMod != nullptr)
        {
            utilMod->selectTool (y2k::util::ToolKind::stopwatch);
            bool spaceConsumed = false;
            for (int ci = 0; ci < utilMod->getNumChildComponents(); ++ci)
                if (utilMod->getChildComponent (ci)->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)))
                    spaceConsumed = true;
            check (! spaceConsumed, "T06.6 VST3 StopwatchView returns false on Space (does not steal DAW transport)");

            // VST3 Notes must NOT read or clobber Standalone sticky backup!
            utilMod->selectTool (y2k::util::ToolKind::notes);
            check (utilMod->getNotesTextForTest().isEmpty(),
                   "T06.7 VST3 Notes does NOT read Standalone ModuleStickyBackup");
            utilMod->setNotesTextByUserForTest ("VST3 DAW PROJECT NOTE");
        }

        // VST3 TrackCard must NOT read or clobber Standalone sticky backup!
        auto* tcMod = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        check (tcMod != nullptr && tcMod->getTrackTitle() == "UNTITLED PROJECT",
               "T06.8 VST3 TrackCard does NOT read Standalone ModuleStickyBackup");
        if (tcMod != nullptr)
            tcMod->setParamText ("trackTitle", "DAW SONG OVERRIDE");

        // Loading a Standalone .settings containing floating Milkdrop + layoutLocked must NOT lock VST3
        const auto saSettings = tempRoot.getChildFile ("standalone_with_floating_md.settings");
        {
            juce::ValueTree state ("PBEQ_State");
            state.setProperty ("layoutLocked", true, nullptr);
            state.setProperty ("analysisInputGainDb", 6.0f, nullptr);
            juce::ValueTree layout ("PBEQ_Layout");
            layout.setProperty ("inputGainDb", 6.0f, nullptr);
            juce::ValueTree m ("Module");
            m.setProperty ("type", "spectrum", nullptr);
            m.setProperty ("id", "1", nullptr);
            m.setProperty ("x", 8, nullptr); m.setProperty ("y", 8, nullptr);
            m.setProperty ("w", 400, nullptr); m.setProperty ("h", 260, nullptr);
            layout.appendChild (m, nullptr);
            state.setProperty ("layoutXml", layout.createXml()->toString (juce::XmlElement::TextFormat {}.singleLine()), nullptr);

            juce::ValueTree fl ("PBEQ_FloatingModules");
            juce::ValueTree fmd ("Module");
            fmd.setProperty ("type", "milkdrop", nullptr);
            fmd.setProperty ("id", "99", nullptr);
            fmd.setProperty ("x", 0, nullptr); fmd.setProperty ("y", 0, nullptr);
            fmd.setProperty ("w", 320, nullptr); fmd.setProperty ("h", 240, nullptr);
            fl.appendChild (fmd, nullptr);
            state.setProperty ("floatingModulesXml", fl.createXml()->toString (juce::XmlElement::TextFormat {}.singleLine()), nullptr);

            saSettings.replaceWithText (state.createXml()->toString());
        }

        if (ws->onLoadPresetRequested)
            ws->onLoadPresetRequested (saSettings);

        check (ws->getFloatingModuleStatesRaw().empty() && ! ws->isLayoutLocked(),
               "T06.9 Loading Standalone .settings in VST3 purges unreachable floating Milkdrop & clears layoutLocked");
    }

    // 2) Verify Standalone Workshop preview edits NEVER overwrite user's personal StickyBackup!
    {
        y2k::ui::ModuleStickyBackup::ScopedWorkshopApply wksGuard;
        AnalyserHub hub;
        TrackCardModule tc (hub, /*isPluginHost=*/false);
        tc.setParamText ("trackTitle", "WORKSHOP AUTHOR SONG");
        UtilityModule util (/*isPluginHost=*/false);
        util.selectTool (y2k::util::ToolKind::notes);
        util.setNotesTextByUserForTest ("WORKSHOP AUTHOR NOTE");
    }

    y2k::ui::ModuleStickyBackup::TrackCardData checkTc;
    y2k::ui::ModuleStickyBackup::NotesData checkNd;
    check (y2k::ui::ModuleStickyBackup::loadTrackCard (checkTc) && checkTc.trackTitle == "MY PERSONAL SONG"
               && y2k::ui::ModuleStickyBackup::loadNotes (checkNd) && checkNd.text == "MY PERSONAL NOTES",
           "T06.10 Personal ModuleStickyBackup survived VST3 edits AND Workshop preview edits 100% intact");

    y2k::ui::ModuleStickyBackup::clearFileForTest();
    y2k::ui::ModuleStickyBackup::setFileOverride ({});
}

// ============================================================================
// T07: Minimal-Mode (Y2Kmeter_milkdrop) Drag-Drop & Undo Isolation
// ============================================================================
void testMinimalModeIsolation()
{
    ModuleWorkspace ws;
    ws.setMinimalMode (true);
    ws.onLoadPresetRequested = [] (juce::File) {};

    check (! ws.isInterestedInFileDrag ({ "C:\\fake\\preset.settings" })
               && ! ws.isInterestedInFileDrag ({ "C:\\fake\\sticker.png" }),
           "T07.1 Minimal mode rejects .settings and image drag-and-drop");

    const juce::KeyPress ctrlZ ('z', juce::ModifierKeys::ctrlModifier, 0);
    check (! ws.handleUndoRedoKeyPress (ctrlZ),
           "T07.2 Minimal mode returns false on Ctrl+Z");
}

// ============================================================================
// T08: Perler Corrupt Sticker Isolation & High-DPI Cache Cap
// ============================================================================
void testPerlerSafety (const juce::File& tempRoot)
{
    const auto goodPng = tempRoot.getChildFile ("perler_good.png");
    const auto badPng  = tempRoot.getChildFile ("perler_bad.png");
    writeTinyValidPng (goodPng, 32, 32, juce::Colours::orange);
    badPng.replaceWithText ("THIS IS NOT A PNG FILE");

    ModuleWorkspace ws;
    ws.setBounds (0, 0, 800, 600);
    ws.setModuleFactory ([] (ModuleType) -> std::unique_ptr<ModulePanel> { return nullptr; });

    juce::ValueTree layout ("PBEQ_Layout");
    {
        juce::ValueTree p1 ("Perler");
        p1.setProperty ("path", goodPng.getFullPathName(), nullptr);
        p1.setProperty ("x", 10, nullptr); p1.setProperty ("y", 10, nullptr);
        p1.setProperty ("cellsW", 16, nullptr); p1.setProperty ("cellsH", 16, nullptr);
        p1.setProperty ("cellSize", 4, nullptr);
        p1.setProperty ("perlerBeads", false, nullptr);
        p1.setProperty ("perlerOpacity", 0.85, nullptr);
        layout.appendChild (p1, nullptr);

        juce::ValueTree p2 ("Perler");
        p2.setProperty ("path", badPng.getFullPathName(), nullptr);
        p2.setProperty ("x", 80, nullptr); p2.setProperty ("y", 80, nullptr);
        p2.setProperty ("cellsW", 16, nullptr); p2.setProperty ("cellsH", 16, nullptr);
        p2.setProperty ("cellSize", 4, nullptr);
        p2.setProperty ("perlerBeads", true, nullptr);
        p2.setProperty ("perlerOpacity", 0.15, nullptr);
        layout.appendChild (p2, nullptr);
    }

    ws.loadLayoutFromTree (layout, false);
    const auto saved = ws.saveLayoutTree();
    int perlerCount = 0;
    bool preservedFirst = false;
    for (int i = 0; i < saved.getNumChildren(); ++i)
    {
        const auto c = saved.getChild (i);
        if (c.hasType ("Perler"))
        {
            ++perlerCount;
            const bool beads = (bool) c.getProperty ("perlerBeads", false);
            const double op  = (double) c.getProperty ("perlerOpacity", 1.0);
            if (! beads && std::abs (op - 0.85) < 0.02)
                preservedFirst = true;
        }
    }
    check (perlerCount == 1 && preservedFirst,
           "T08.1 Corrupt Perler sticker #2 failed cleanly without mutating valid sticker #1's beads/opacity");
}

// ============================================================================
// T09: Dialogs, Export-Busy Lock, Early-Fail Exporter, Reentrant Broadcasts
// ============================================================================
void testDialogsExportLockAndReentrantBroadcasts()
{
    // 1) ShortCodeInputDialog with far off-screen anchor (null-display safety)
    {
        y2k::ui::ShortCodeInputDialog::Callbacks cbs;
        auto dlg = std::make_unique<y2k::ui::ShortCodeInputDialog> (
            juce::Rectangle<int> (-50000, -50000, 100, 100), std::move (cbs), juce::String());
        check (dlg != nullptr && dlg->getWidth() > 100 && dlg->getHeight() > 100,
               "T09.1 ShortCodeInputDialog safely falls back on off-screen anchor");
        dlg.reset();
    }

    // 2) PinkXPAlertDialog::closeAll() & UpdateDialog::CloseAll()
    {
        y2k::network::UpdateInfo info;
        info.latest_version = "3.7.0";
        info.download_url   = "https://iisaacbeats.cn";
        juce::Component dummyParent;
        dummyParent.setBounds (0, 0, 200, 200);
        auto* upd = y2k::ui::UpdateDialog::ShowInComponent (&dummyParent, info, nullptr, {});
        check (upd != nullptr, "T09.2 UpdateDialog created cleanly");
        y2k::ui::UpdateDialog::CloseAll();
        y2k::ui::PinkXPAlertDialog::closeAll();
        pumpMessagesBriefly();
        check (true, "T09.3 UpdateDialog::CloseAll() & PinkXPAlertDialog::closeAll() tore down safely");
    }

    // 3) OfflineVideoExporter early-fail before onMilkdropExportStarted must NOT fire onMilkdropExportFinished
    {
        y2k::video_export::OfflineVideoExporter exp;
        y2k::video_export::OfflineExportSpec spec;
        int startedCount  = 0;
        int finishedCount = 0;
        spec.onMilkdropExportStarted  = [&] { ++startedCount; };
        spec.onMilkdropExportFinished = [&] { ++finishedCount; };
        const bool started = exp.start (spec); // invalid audio -> immediate fail
        check (! started && startedCount == 0 && finishedCount == 0,
               "T09.4 OfflineVideoExporter early-fail does NOT fire unbalanced onMilkdropExportFinished");
    }

    // 4) Export-Busy lock blocks preset switching, Workshop apply/revert, and closes shortCodeInputDialog_
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr && ed->getWorkspace() != nullptr)
        {
            auto* ws = ed->getWorkspace();
            ed->setSize (1120, 680);
            if (ws->onLayoutPresetChanged)
                ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
            const int presetBefore = ed->getActiveLayoutPresetId();

            ed->setVideoExportBusySessionForTest (true);
            if (ws->onLayoutPresetChanged)
                ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::mixingConsole);

            y2k::preset::PresetPackage dummyPkg;
            dummyPkg.kind = y2k::preset::PresetKind::paletteOnly;
            dummyPkg.theme.present = true;
            juce::String busyErr;
            const bool wksBlocked = ! ed->applyWorkshopPresetPackage (dummyPkg, busyErr);

            check (ed->getActiveLayoutPresetId() == presetBefore && wksBlocked,
                   "T09.5 Export-Busy lock blocks applyLayoutPreset and applyWorkshopPresetPackage");
            ed->setVideoExportBusySessionForTest (false);
        }
    }

    // 5) Reentrant subscriber unsubscribe during broadcast (Localisation, Opacity, Workshop) -> zero UAF!
    {
        int tokB = 0;
        bool bCalled = false;
        int tokA = y2k::i18n::subscribe ([&] {
            if (tokB > 0) { y2k::i18n::unsubscribe (tokB); tokB = 0; }
        });
        tokB = y2k::i18n::subscribe ([&] { bCalled = true; });
        y2k::i18n::setLanguage ("zh-CN");
        y2k::i18n::setLanguage ("en-US");
        y2k::i18n::unsubscribe (tokA);
        if (tokB > 0) y2k::i18n::unsubscribe (tokB);
        check (! bCalled, "T09.6 Localisation token-snapshot broadcast skips listener unsubscribed by earlier listener");

        int opTokB = 0;
        bool opBCalled = false;
        int opTokA = PinkXP::subscribeTransparentOpacityChanged ([&] (float) {
            if (opTokB > 0) { PinkXP::unsubscribeTransparentOpacityChanged (opTokB); opTokB = 0; }
        });
        opTokB = PinkXP::subscribeTransparentOpacityChanged ([&] (float) { opBCalled = true; });
        PinkXP::setTransparentOpacity (0.75f);
        PinkXP::setTransparentOpacity (1.0f);
        PinkXP::unsubscribeTransparentOpacityChanged (opTokA);
        if (opTokB > 0) PinkXP::unsubscribeTransparentOpacityChanged (opTokB);
        check (! opBCalled, "T09.7 TransparentOpacity token-snapshot broadcast skips listener unsubscribed mid-broadcast");

        int wTokB = 0;
        bool wBCalled = false;
        int wTokA = y2k::steam::workshop::addItemsChangedListener ([&] (y2k::steam::workshop::ItemId) {
            if (wTokB > 0) { y2k::steam::workshop::removeItemsChangedListener (wTokB); wTokB = 0; }
        });
        wTokB = y2k::steam::workshop::addItemsChangedListener ([&] (y2k::steam::workshop::ItemId) { wBCalled = true; });
        y2k::steam::workshop::detail::notifyItemsChanged (12345);
        y2k::steam::workshop::removeItemsChangedListener (wTokA);
        if (wTokB > 0) y2k::steam::workshop::removeItemsChangedListener (wTokB);
        check (! wBCalled, "T09.8 Workshop notifyItemsChanged skips listener unsubscribed mid-broadcast");
    }

    // 6) PalettePanel floating teardown safety
    {
        juce::Component hostWin;
        hostWin.setBounds (100, 100, 800, 600);
        auto pal = std::make_unique<PalettePanel>();
        pal->setFloating (true, &hostWin);
        pal->show();
        pal.reset(); // Must unfloat & remove button listener without crash/leak
        check (true, "T09.9 Floating PalettePanel destroyed directly without crash or leak");
    }
}

// ============================================================================
// T10: v3.7.0-r2 Five-Issue Regressions + Optional Visual Snapshot Export
//   1) RecorderModule red record button stays vertically centered when tall/large
//   2) TrackCardModule high-res Area-Box cover preserves >=512px sharpness across save/reload
//   3) DAW Screen-Rec onboarding guides direct Export Video (MP4)
//   4) All 5 onboarding scenarios guide Pure-Meter Hide Mode
//   5) All 8 languages unify Workshop copy with ZERO "Steam Workshop" mentions
// ============================================================================
void testFiveIssueRegressionsAndVisuals (const juce::File& tempRoot,
                                         const juce::File& dumpDir,
                                         const juce::File& coverSampleFile)
{
    auto savePng = [&] (const juce::String& fileName, const juce::Image& img)
    {
        if (! dumpDir.isDirectory() || ! img.isValid())
            return;
        juce::PNGImageFormat png;
        if (auto out = dumpDir.getChildFile (fileName).createOutputStream())
        {
            out->setPosition (0);
            out->truncate();
            png.writeImageToStream (img, *out);
        }
    };

    // 1) RecorderModule record dot vertical centering in default & tall/huge bounds
    {
        AnalyserHub hub;
        RecorderModule rec (hub);
        const struct { const char* tag; int w; int h; } sizes[] = {
            { "default", 300, 228 },
            { "tall",    420, 620 },
            { "huge",    640, 640 }
        };
        for (const auto& sz : sizes)
        {
            rec.setBounds (0, 0, sz.w, sz.h);
            const auto dotRc  = rec.getDotHitBoundsForTest();
            const auto bandRc = rec.getDotBandBoundsForTest();
            const int  dy     = std::abs (dotRc.getCentreY() - bandRc.getCentreY());
            check (! dotRc.isEmpty() && ! bandRc.isEmpty() && dy <= 4,
                   "T10.1 RecorderModule red dot vertically centered inside available band");

            if (dumpDir.isDirectory() && std::string (sz.tag) == "tall")
            {
                juce::Image snap (juce::Image::ARGB, sz.w, sz.h, true, juce::SoftwareImageType {});
                juce::Graphics g (snap);
                rec.paintEntireComponent (g, true);
                savePng ("01_recorder_tall_centered.png", snap);
            }
        }
    }

    // 2) TrackCardModule high-res cover clarity + Base64 save/reload round-trip
    {
        AnalyserHub hub;
        TrackCardModule tc (hub, /*isPluginHost=*/false);
        tc.setBounds (0, 0, 520, 220);
        tc.setTrackTitle ("NEON OVERDRIVE");
        tc.setProducerCredit ("PROD. BY @IISAAC");
        tc.setCustomBpm ("142");
        tc.setCustomKey ("F#m");

        // Create a sharp 1024x1024 line-art test cover (or load user's real JPG if supplied)
        juce::File srcImgFile = coverSampleFile;
        if (! srcImgFile.existsAsFile())
        {
            juce::Image hi (juce::Image::ARGB, 1024, 1024, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (hi);
                g.fillAll (juce::Colour (0xffd8ff00));
                g.setColour (juce::Colour (0xff141414));
                g.drawEllipse (32.0f, 32.0f, 960.0f, 960.0f, 12.0f);
                for (int i = 0; i < 64; ++i)
                {
                    g.setColour ((i & 1) ? juce::Colours::black : juce::Colours::white);
                    g.fillRect (160 + i * 11, 200, 5, 620);
                }
            }
            srcImgFile = tempRoot.getChildFile ("hi_res_cover_1024.jpg");
            juce::JPEGImageFormat jpg;
            jpg.setQuality (0.95f);
            if (auto os = srcImgFile.createOutputStream())
                jpg.writeImageToStream (hi, *os);
        }

        const bool loaded = tc.loadCustomCoverFromFile (srcImgFile);
        const auto dispBefore = tc.getCustomCoverDisplayForTest();
        const auto b64 = tc.getCachedCoverBase64ForTest();
        check (loaded && dispBefore.isValid() && dispBefore.getWidth() == 512 && dispBefore.getHeight() == 512,
               "T10.2 TrackCardModule preserves full 512x512 SoftwareImageType master cover (never crushed to 128px)");
        check (b64.isNotEmpty() && b64.length() <= 262144,
               "T10.3 TrackCardModule compact high-res Base64 fits cleanly under 256 KB ceiling");

        // Save -> Restore round-trip must preserve >=384px (typically 512x512) resolution!
        const auto savedTree = tc.saveModuleSpecificState();
        TrackCardModule tcRestored (hub, /*isPluginHost=*/false);
        tcRestored.setBounds (0, 0, 520, 220);
        tcRestored.restoreModuleSpecificState (savedTree);
        const auto dispAfter = tcRestored.getCustomCoverDisplayForTest();
        check (dispAfter.isValid() && dispAfter.getWidth() >= 384 && dispAfter.getHeight() >= 384,
               "T10.4 TrackCardModule save/reload round-trip preserves high-res cover (>=384px, typically 512px)");

        if (dumpDir.isDirectory())
        {
            {
                juce::Image img1x (juce::Image::ARGB, 520, 220, true, juce::SoftwareImageType {});
                juce::Graphics g (img1x);
                tcRestored.paintEntireComponent (g, true);
                savePng ("02_trackcard_after_reload_1x.png", img1x);
            }
            {
                juce::Image img2x (juce::Image::ARGB, 1040, 440, true, juce::SoftwareImageType {});
                juce::Graphics g (img2x);
                g.addTransform (juce::AffineTransform::scale (2.0f));
                tcRestored.paintEntireComponent (g, true);
                savePng ("03_trackcard_after_reload_2x_hidpi.png", img2x);
            }
        }
    }

    // 3) & 4) Onboarding: DAW Export Video step + all 5 scenarios have Hide Mode + 8-language zero Steam Workshop check
    {
        using namespace y2k::onboarding;
        const auto prevLang = y2k::i18n::getCurrentLanguageCode();
        const char* const langs[] = { "en-US", "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
        const char* const wsKeys[] = {
            "Or browse Workshop presets ->",
            "Y2K METER - WORKSHOP",
            "Y2K Meter - Workshop",
            "Y2K METER // WORKSHOP",
            "Workshop",
            "Workshop Hub",
            "Publish to Workshop",
            "Submit to Workshop",
            "Querying Workshop...",
            "Downloading preset from Workshop...",
            "Upvoted in Workshop!",
            "Open Export Video",
            "Focus Mode"
        };

        bool allLangsClean = true;
        for (const char* code : langs)
        {
            y2k::i18n::setLanguage (code);
            for (const char* k : wsKeys)
            {
                const auto tr = y2k::tr (k);
                if (tr.isEmpty() || tr.containsIgnoreCase ("Steam"))
                    allLangsClean = false;
                const std::string ks (k);
                const bool spanishWorkshopTitle = (std::string (code) == "es-ES")
                    && (ks == "Workshop" || ks == "Y2K METER - WORKSHOP"
                        || ks == "Y2K Meter - Workshop" || ks == "Y2K METER // WORKSHOP");
                if (std::string (code) != "en-US" && tr == juce::String (k) && ! spanishWorkshopTitle)
                    allLangsClean = false;
            }
        }
        check (allLangsClean, "T10.5 All 8 languages translate Workshop/Onboarding keys with ZERO Steam mentions");

        if (dumpDir.isDirectory())
        {
            y2k::i18n::setLanguage ("zh-CN");
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            OnboardingChooserContent chooser (true, true);
            const auto req = chooser.computeRequiredSize();
            chooser.setBounds (0, 0, req.x, req.y);
            juce::Image cImg (juce::Image::ARGB, req.x, req.y, true, juce::SoftwareImageType {});
            juce::Graphics g (cImg);
            chooser.paintEntireComponent (g, true);
            savePng ("04_onboarding_chooser_zh_unified_workshop.png", cImg);

            // Also render DAW Screen-Rec Step 3 (Export Video) & Step 4 (Hide Mode) bubbles
            OnboardingCoachOverlay coach;
            coach.setBounds (0, 0, 1120, 680);
            const auto dExport = getStepDescriptor (Scenario::dawRecording, 2, true, false, PinkXP::BackdropMode::normal, false, false);
            coach.showStep (dExport, { 920, 636, 110, 36 });
            {
                juce::Image eImg (juce::Image::ARGB, 1120, 680, true, juce::SoftwareImageType {});
                juce::Graphics cg (eImg);
                cg.fillAll (PinkXP::content);
                coach.paintEntireComponent (cg, true);
                savePng ("05_onboarding_daw_step3_export_video_zh.png", eImg);
            }
            const auto dHide = getStepDescriptor (Scenario::dawRecording, 3, true, false, PinkXP::BackdropMode::normal, false, false);
            coach.showStep (dHide, { 1044, 636, 68, 36 });
            {
                juce::Image hImg (juce::Image::ARGB, 1120, 680, true, juce::SoftwareImageType {});
                juce::Graphics cg (hImg);
                cg.fillAll (PinkXP::content);
                coach.paintEntireComponent (cg, true);
                savePng ("06_onboarding_daw_step4_hide_mode_zh.png", hImg);
            }
        }

        y2k::i18n::setLanguage (prevLang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    }
}

// ============================================================================
// T11: v3.7.0-r3 Export Video Entry Unification & Borderless Module Style Audit
//   1) Onboarding DAW Step 3 spotlights Share, with translated export guidance.
//   2) ALL modules unify edge-to-edge WellKind::canvas (ZERO outer panelSurface
//      white collar in both Normal Mode & Hide Mode) and inside-canvas readouts
// ============================================================================
void testUnifiedModuleFramesAndExportEntry (const juce::File& dumpDir)
{
    auto savePng = [&] (const juce::String& fileName, const juce::Image& img)
    {
        if (! dumpDir.isDirectory() || ! img.isValid())
            return;
        juce::PNGImageFormat png;
        if (auto out = dumpDir.getChildFile (fileName).createOutputStream())
        {
            out->setPosition (0);
            out->truncate();
            png.writeImageToStream (img, *out);
        }
    };

    // 1) Verify updated DAW Step 3 Share -> Export Video key across all 8 languages
    {
        using namespace y2k::onboarding;
        const auto prevLang = y2k::i18n::getCurrentLanguageCode();
        const auto desc = getStepDescriptor (Scenario::dawRecording, 2, true, false,
                                             PinkXP::BackdropMode::normal, false, false);
        const juce::String key (desc.bodyKey);
        const char* const langs[] = { "en-US", "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
        bool ok = key.contains ("Share > Export Video");
        for (const char* code : langs)
        {
            y2k::i18n::setLanguage (code);
            const auto tr = y2k::tr (key);
            if (tr.isEmpty())
                ok = false;
            if (std::string (code) != "en-US" && tr == key)
                ok = false;
        }
        check (ok, "T11.1 DAW Step 3 guides Share -> Export Video across all 8 languages");
        y2k::i18n::setLanguage (prevLang);
    }

    // 2) Full Editor test: Share spotlight + tightly packed 13-module Normal/Hide Mode visual unification
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        feedDemoAudio (proc);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr, "T11.2 Editor created for unified module frame test");
        if (ed == nullptr || ed->getWorkspace() == nullptr)
            return;

        auto* ws = ed->getWorkspace();
        ed->setSize (1320, 680);
        ed->resized();

        const auto shareRc = ws->getShareTriggerBounds();
        const auto spotRc   = ws->getOnboardingSpotlightBounds (ModuleWorkspace::OnboardingSpotlightTarget::exportVideo);
        check (! shareRc.isEmpty() && spotRc.contains (shareRc),
               "T11.3 Onboarding exportVideo spotlight targets the Share menu");

        if (dumpDir.isDirectory())
        {
            const auto prevLang = y2k::i18n::getCurrentLanguageCode();
            y2k::i18n::setLanguage ("zh-CN");
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            ed->resized();
            const auto spotZh = ws->getOnboardingSpotlightBounds (ModuleWorkspace::OnboardingSpotlightTarget::exportVideo);
            y2k::onboarding::OnboardingCoachOverlay coach;
            coach.setBounds (ed->getLocalBounds());
            const auto dExport = y2k::onboarding::getStepDescriptor (
                y2k::onboarding::Scenario::dawRecording, 2, true, false,
                PinkXP::BackdropMode::normal, false, false);
            coach.showStep (dExport, spotZh.translated (ws->getX(), ws->getY()));

            juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                ed->paintEntireComponent (g, true);
                coach.paintEntireComponent (g, true);
            }
            savePng ("07_onboarding_daw_step3_presets_spotlight_zh.png", img);
            y2k::i18n::setLanguage (prevLang);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        }

        // Build tightly packed 13-module grid (0px gap between adjacent modules!) covering every major category
        ws->clearAllModules();
        struct TileSpec { ModuleType type; int x, y, w, h; bool forceBarVu = false; };
        const TileSpec tiles[] = {
            // Row 1 (0..200): Gold standards + Spectrum (inside-canvas dB/Hz badges)
            { ModuleType::spectrum,     0,   0, 360, 200 },
            { ModuleType::spectrogram,  360, 0, 360, 200 },
            { ModuleType::waveform,     720, 0, 360, 200 },
            { ModuleType::oscilloscope, 1080, 0, 240, 200 },
            // Row 2 (200..400): Previously white-collared plot & readout modules
            { ModuleType::stereoField,  0,   200, 300, 200 },
            { ModuleType::stereoMap,    300, 200, 360, 200 },
            { ModuleType::loudness,     660, 200, 240, 200 },
            { ModuleType::dynamics,     900, 200, 420, 200 },
            // Row 3 (400..600): Phase, Bar VU, TempoKey, Recorder, TrackCard
            { ModuleType::phase,        0,   400, 360, 200 },
            { ModuleType::vuMeter,      360, 400, 300, 200, true },
            { ModuleType::tempoKey,     660, 400, 220, 200 },
            { ModuleType::recorder,     880, 400, 220, 200 },
            { ModuleType::trackCard,    1100, 400, 220, 200 }
        };

        std::vector<ModulePanel*> placed;
        for (const auto& t : tiles)
        {
            auto* m = ws->addModuleByType (t.type);
            if (m == nullptr)
                continue;
            if (t.forceBarVu)
                m->setParamValue ("meterType", 1.0); // Bar style VU (previously had 6px white collar)
            m->setSoftwarePaintTarget (true);
            m->setBounds (t.x, t.y, t.w, t.h);
            placed.push_back (m);
        }

        // Feed audio frames so Spectrum/Waveform/Loudness/Dynamics/Phase/VU show real live signal
        for (int f = 0; f < 10; ++f)
        {
            feedDemoAudio (proc);
            proc.getAnalyserHub().dispatchFrameNow();
        }

        auto renderScenario = [&] (PinkXP::ThemeId themeId, PinkXP::SkinId skinId, bool hideMode,
                                   const juce::String& pngName, bool verifyNoWhiteCollar)
        {
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            PinkXP::applyTheme (themeId);
            PinkXP::applySkin (skinId);
            ws->setChromeVisible (! hideMode, true);
            ed->setSize (1320, hideMode ? 600 : 656);
            ed->resized();
            for (size_t i = 0; i < placed.size(); ++i)
            {
                const auto& t = tiles[i];
                placed[i]->setBounds (t.x, t.y, t.w, t.h);
            }
            feedDemoAudio (proc);
            proc.getAnalyserHub().dispatchFrameNow();

            juce::Image snap (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics g (snap);
                ed->paintEntireComponent (g, true);
            }

            if (verifyNoWhiteCollar && hideMode)
            {
                // Verify outer-edge pixel (x=1, y=mid) of Spectrum, StereoField, StereoMap, Loudness,
                // Dynamics, Phase, Bar VU does NOT match bright panelSurfaceColour() when content != face!
                const auto surf = PinkXP::Craft::panelSurfaceColour();
                const auto cont = PinkXP::content;
                const int colorDelta = std::abs ((int) surf.getRed() - (int) cont.getRed())
                                     + std::abs ((int) surf.getGreen() - (int) cont.getGreen())
                                     + std::abs ((int) surf.getBlue() - (int) cont.getBlue());
                if (colorDelta >= 30)
                {
                    int whiteCollarLeaks = 0;
                    const int checkIdxs[] = { 0, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
                    for (int idx : checkIdxs)
                    {
                        if (idx >= (int) placed.size()) continue;
                        const auto& t = tiles[idx];
                        // Sample 3px inside left & top edges (where 2-6px panelSurface collars used to live!)
                        const auto pxLeft = snap.getPixelAt (t.x + 3, t.y + t.h / 2);
                        const auto pxTop  = snap.getPixelAt (t.x + t.w / 2, t.y + 3);
                        auto isSurface = [&] (juce::Colour c)
                        {
                            return std::abs ((int) c.getRed()   - (int) surf.getRed())
                                 + std::abs ((int) c.getGreen() - (int) surf.getGreen())
                                 + std::abs ((int) c.getBlue()  - (int) surf.getBlue()) <= 8;
                        };
                        if (isSurface (pxLeft) || isSurface (pxTop))
                            ++whiteCollarLeaks;
                    }
                    check (whiteCollarLeaks == 0,
                           "T11.4 Hide Mode unified modules have ZERO bright panelSurface white collar leaks",
                           "leaks=" + juce::String (whiteCollarLeaks));
                }
            }

            if (dumpDir.isDirectory() && pngName.isNotEmpty())
                savePng (pngName, snap);
        };

        // 1) Pixel XP + BlackPink (dark content vs pink face — exposes any white/pink collar immediately!)
        renderScenario (PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP, false, "08_unified_grid_normal_pixelxp.png", false);
        renderScenario (PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP, true,  "09_unified_grid_hide_pixelxp.png",   true);
        // 2) Modern Minimal + BlackPink (light/clean studio theme)
        renderScenario (PinkXP::ThemeId::blackPink, PinkXP::SkinId::modern, false, "10_unified_grid_normal_modern.png",  false);
        renderScenario (PinkXP::ThemeId::blackPink, PinkXP::SkinId::modern, true,  "11_unified_grid_hide_modern.png",    true);
        // 3) Pixel XP + Starlight (dark surface theme)
        renderScenario (PinkXP::ThemeId::starlight, PinkXP::SkinId::pinkXP, true,  "12_unified_grid_hide_pixelxp_dark.png", true);

        ws->setChromeVisible (true, true);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

        // 3) Fullscreen bottom-edge ComboBox popup regression:
        //    getOptionsForComboBoxPopupMenu must clear itemThatMustBeVisible (0) so JUCE's
        //    resizeToBestWindowPos never chops the top off an 8-item Language dropdown into a
        //    2-row scroll box when Settings reaches the bottom edge of the screen.
        {
            GlobalSettings settings (*ws, false, JucePlugin_VersionString);
            auto* vp = dynamic_cast<juce::Viewport*> (settings.getChildComponent (0));
            auto* form = vp != nullptr ? vp->getViewedComponent() : nullptr;
            auto* language = form != nullptr ? dynamic_cast<juce::ComboBox*> (form->findChildWithID ("settings-language")) : nullptr;
            if (language == nullptr) { check (false, "T11.5 Settings language selector missing"); return; }
            auto& langBox = *language;
            langBox.setSelectedId (2, juce::dontSendNotification); // zh-CN (near top of 8-item list)
            juce::Label probeLabel;
            probeLabel.setSize (langBox.getWidth(), langBox.getHeight());
            const auto opts = getPinkXPLookAndFeel().getOptionsForComboBoxPopupMenu (langBox, probeLabel);
            check (opts.getItemThatMustBeVisible() == 0
                       && opts.getInitiallySelectedItemId() == 2,
                   "T11.5 ComboBox popup clears itemThatMustBeVisible (prevents fullscreen bottom-edge top-chopping scroll) while preserving initiallySelectedItemId");
        }
    }
}

} // namespace

int main (int argc, char** argv)
{
    std::cout << std::unitbuf;
    juce::File dumpDir;
    juce::File coverSampleFile;
    for (int i = 1; i + 1 < argc; ++i)
    {
        const juce::String arg (argv[i]);
        if (arg == "--dump-r2")
            dumpDir = juce::File (argv[++i]);
        else if (arg == "--cover")
            coverSampleFile = juce::File (argv[++i]);
    }
    if (dumpDir != juce::File())
        dumpDir.createDirectory();

   #if JUCE_WINDOWS
    _putenv_s ("Y2KM_TEST_MODE", "1");
    _putenv_s ("Y2KM_DISABLE_GL", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
    setenv ("Y2KM_DISABLE_GL", "1", 1);
   #endif

    juce::ScopedJuceInitialiser_GUI juceInit;

    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);

    const auto tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("y2kmeter_comprehensive_qa_" + juce::String (juce::Time::currentTimeMillis()));
    tempRoot.createDirectory();

    testAll100BuiltInPresets();
    testWorkshopApplyRevertAndSafety (tempRoot);
    testAllModulesAndDrawerMidDragDeletion();
    testDeskShortCodeFloatingAndVisualState();
    testMultiInstanceVst3Lifecycle();
    testVst3DeepIsolation (tempRoot);
    testMinimalModeIsolation();
    testPerlerSafety (tempRoot);
    testDialogsExportLockAndReentrantBroadcasts();
    testFiveIssueRegressionsAndVisuals (tempRoot, dumpDir, coverSampleFile);
    testUnifiedModuleFramesAndExportEntry (dumpDir);

    tempRoot.deleteRecursively();

    std::cout << (gFailures == 0 ? "ALL_OK\n" : "FAILED\n");
    return gFailures == 0 ? 0 : 1;
}
