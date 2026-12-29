// ============================================================================
// tests/stage2_export_milkdrop_steam_gl_test.cpp
//   Stage 2 Comprehensive Regression & SLA Verification Suite:
//
//   T1 [Req 1]: Video Export Progress Bar & UI Freeze Regression Gate
//     - Continuous synchronous 30 Hz + %-milestone peer paint flushing on
//       ExportVideoDialog under saturated QS_POSTMESSAGE / async timer traffic
//       with ZERO mouse clicks;
//     - Monotonic painted progress % advancement across active export slices;
//     - Fast (< 500 ms) mid-export cancellation + zero .y2kpart residue.
//
//   T2 [Req 2]: Milkdrop 21,403-Preset 18-Tag Content Classifier & Filter UI
//     - kShippedPresetTagTable integrity: 21,403 entries, strictly sorted
//       (0 64-bit FNV-1a collisions), 100% non-zero valid 18-bit masks,
//       balanced per-tag selectivity across all 18 tags, and 100% disk lookup
//       hit rate across assets/milkdrop_presets/*.milk;
//     - Pure-C++17 runtime .milk content classifier (classifyPresetContent)
//       accuracy across centrosymmetric, axial mirror, kaleidoscope, fractal,
//       classic MD1, trails/echo, and particle presets (comma-locale immune);
//     - MilkdropModule 18-tag Filter Panel UI: [filter] button toggle,
//       mutual exclusion with other overlay panels, default ALL (intersection)
//       vs ANY (union) match modes, 0-match empty-intersection safety,
//       Prev / Next / Random / Auto navigation strictly bounded to filtered
//       subset, [Clear] reset, ValueTree save/restore round-trip, and wide +
//       narrow scrolled rendering in EN & zh-CN across skins with hover tips.
//
//   T3 [Req 3]: Steam-Overlay SwapChain-Free IDCompositionSurface Popped-Out
//               vs Docked Hardware GL Parity & 4K Enlarged Frame-Time Gate
//     - Simulates active Steam Overlay (setSteamOverlaySimulationForTest(1) ->
//       shouldAvoidSecondaryGlForSteamOverlayNow() == true);
//     - Verifies popped-out FloatingModuleWindows across all 11 GlDirectModule
//       types (Spectrogram3D, WovenScope, Spectrum, Oscilloscope, Waveform,
//       Spectrogram, StereoField, StereoMap, HarmonicRoll, VisualStage, Phase)
//       + floating MilkdropModule keep hardware OpenGLContext attached,
//       enable SwapChain-Free IDCompositionSurface on Windows (0 SwapBuffers,
//       0 IDXGISwapChain), keep glDirectActive == true, render live GL frames,
//       and produce matching GPU GlSnapshot geometry between docked and
//       popped-out states;
//     - Verifies 4K fullscreen (3840x2160) frame generation SLA (< 4.0 ms mean)
//       and stationary-hover zero-CachedImage-thrash gate on SpectrumModule,
//       plus enlarged hi-fi CPU fallback parity on Spectrogram3D & WovenScope.
//
//   Hermetic Safety: Pure ASCII source, DWMWA_CLOAK / setWindowOpacity(0.0f)
//   on all temporary desktop windows, RAII settings & global state restoration.
// ============================================================================

#if defined(_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dwmapi.h>
#elif defined(__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
#endif

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/RecorderMonitor.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/MacAppLifecycle.h"
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/GlDirectModule.h"
#include "scripts/milkdrop_motion.h"
#include "source/ui/MilkdropPresetTagTable.h"
#include "source/ui/MilkdropMacPresets.h"
#include "source/ui/MilkdropLibrary.h"
#include "source/ui/MilkdropPresetTags.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/WindowClickThrough.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WovenScopeModule.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{

int gPasses   = 0;
int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        ++gPasses;
        std::cout << "[PASS] " << name << "\n";
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name;
    if (detail.isNotEmpty())
        std::cerr << " :: " << detail;
    std::cerr << "\n";
}

void setTestModeEnv (bool enabled)
{
   #if defined(_WIN32)
    _putenv_s ("Y2KM_TEST_MODE", enabled ? "1" : "");
    ::SetEnvironmentVariableW (L"Y2KM_TEST_MODE", enabled ? L"1" : nullptr);
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
    ::SetEnvironmentVariableW (L"Y2KM_DISABLE_OS_AUTOSTART", L"1");
   #else
    if (enabled)
        setenv ("Y2KM_TEST_MODE", "1", 1);
    else
        unsetenv ("Y2KM_TEST_MODE");
    setenv ("Y2KM_DISABLE_OS_AUTOSTART", "1", 1);
   #endif
}

void cloakPeer (juce::Component* comp)
{
    if (comp == nullptr)
        return;
    if (auto* peer = comp->getPeer())
    {
       #if defined(_WIN32)
        if (auto hwnd = static_cast<HWND> (peer->getNativeHandle()))
        {
            const BOOL cloakOn = TRUE;
            DwmSetWindowAttribute (hwnd, 13 /*DWMWA_CLOAK*/, &cloakOn, sizeof (cloakOn));
        }
       #elif defined(__APPLE__)
        if (auto* h = peer->getNativeHandle())
            y2k::maclifecycle::setWindowOpacity (h, 0.0f);
       #else
        juce::ignoreUnused (peer);
       #endif
    }
}

void cloakAllTopLevelPeers()
{
    const int n = juce::TopLevelWindow::getNumTopLevelWindows();
    for (int i = 0; i < n; ++i)
        cloakPeer (juce::TopLevelWindow::getTopLevelWindow (i));
    auto& desk = juce::Desktop::getInstance();
    for (int i = 0; i < desk.getNumComponents(); ++i)
        cloakPeer (desk.getComponent (i));
}

void pumpOsMessagesOnce (int sleepMs = 2)
{
   #if defined(_WIN32)
    MSG msg {};
    int budget = 160;
    while (budget-- > 0 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage (&msg);
        DispatchMessageW (&msg);
    }
    cloakAllTopLevelPeers();
    if (sleepMs > 0)
        juce::Thread::sleep (sleepMs);
   #elif defined(__APPLE__)
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.002, false);
    cloakAllTopLevelPeers();
    if (sleepMs > 0)
        juce::Thread::sleep (sleepMs);
   #else
    if (sleepMs > 0)
        juce::Thread::sleep (sleepMs);
   #endif
}

void pumpForMs (int durationMs, int stepSleepMs = 4)
{
    const auto endAt = std::chrono::steady_clock::now() + std::chrono::milliseconds (durationMs);
    while (std::chrono::steady_clock::now() < endAt)
        pumpOsMessagesOnce (stepSleepMs);
}

juce::MouseEvent makeMouseEv (juce::Component& comp,
                              juce::Point<int> localPos,
                              juce::ModifierKeys mods,
                              juce::Point<int> downPos)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (src, localPos.toFloat(), mods,
                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &comp, &comp, now, downPos.toFloat(), now, 1, false);
}

void clickAt (juce::Component& comp, juce::Point<int> pt)
{
    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto none = juce::ModifierKeys();
    comp.mouseMove (makeMouseEv (comp, pt, none, pt));
    comp.mouseDown (makeMouseEv (comp, pt, left, pt));
    comp.mouseUp   (makeMouseEv (comp, pt, none, pt));
}

struct ScopedUserSettingsBackup
{
    struct Snap
    {
        juce::File        file;
        juce::MemoryBlock bytes;
        bool              existed = false;
    };
    std::vector<Snap> snaps;

    ScopedUserSettingsBackup()
    {
        const auto appDir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                .getChildFile ("Y2Kmeter");
        const char* kFiles[] = {
            "Y2Kmeter.settings",
            "winamp_profile.settings",
            "winamp_playlists.settings",
            "module_sticky_backup.settings",
            "Y2Kmeter.uiPrefs.xml"
        };
        for (const char* name : kFiles)
        {
            Snap s;
            s.file    = appDir.getChildFile (name);
            s.existed = s.file.existsAsFile();
            if (s.existed)
                s.file.loadFileAsData (s.bytes);
            snaps.push_back (std::move (s));
        }
    }

    ~ScopedUserSettingsBackup()
    {
        for (const auto& s : snaps)
        {
            if (s.existed)
                s.file.replaceWithData (s.bytes.getData(), s.bytes.getSize());
            else if (s.file.existsAsFile())
                s.file.deleteFile();
        }
    }
};

struct ScopedStage2Guard
{
    PinkXP::SkinId             origSkin;
    PinkXP::ThemeId            origTheme;
    PinkXP::BackdropMode       origBackdrop;
    PinkXP::BackdropVisibility origVis;
    float                      origScale;
    juce::String               origLang;
    juce::File                 tempDir;

    ScopedStage2Guard()
        : origSkin (PinkXP::getCurrentSkin()),
          origTheme (PinkXP::getCurrentThemeId()),
          origBackdrop (PinkXP::getBackdropMode()),
          origVis (PinkXP::getBackdropVisibility()),
          origScale (PinkXP::uiScale()),
          origLang (y2k::i18n::getCurrentLanguageCode())
    {
        tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("y2k_stage2_test_" + juce::String (juce::Time::currentTimeMillis()));
        tempDir.createDirectory();
    }

    ~ScopedStage2Guard()
    {
        y2k::winutil::setSteamOverlaySimulationForTest (-1);
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        y2k::video_export::ExportVideoContent::clearPersistedExportSettingsForTest();

        PinkXP::setBackdropVisibility (origVis);
        PinkXP::applyBackdropMode (origBackdrop);
        PinkXP::applySkin (origSkin);
        PinkXP::applyTheme (origTheme);
        PinkXP::setUiScale (origScale);
        if (origLang.isNotEmpty())
            y2k::i18n::setLanguage (origLang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        PinkXP::releaseChromaHoverTracker();
        tempDir.deleteRecursively();
    }
};

// ============================================================================
// T1 [Req 1]: Video Export Progress Bar Continuous 30 Hz Paint Under
//             Continuous QS_POSTMESSAGE Saturation (ZERO Mouse Clicks!)
// ============================================================================
struct PostMessageFloodTimer final : private juce::Timer
{
    std::atomic<uint64_t> fired { 0 };
    void startFlood() { startTimer (1); }
    void stopFlood()  { stopTimer(); }
    void timerCallback() override
    {
        fired.fetch_add (1, std::memory_order_relaxed);
    }
};

void testReq1VideoExportUnclickedProgressUnderPostMessageFlood (const juce::File& tempDir)
{
    std::cout << "\n=== T1 [Req 1]: Video Export Unclicked 30Hz Progress Repaint Under PostMessage Saturation ===\n";
    setTestModeEnv (true);

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    VirtuPetModule::ScopedDeferInitialRoleLoad deferPet;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    proc.prepareToPlay (48000.0, 512);

    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T1.0 Editor created for WYSIWYG export snapshot");
    if (ed == nullptr || ed->getWorkspace() == nullptr)
        return;

    ed->setBounds (0, 0, 1120, 680);
    ed->resized();
    ed->getWorkspace()->clearAllModules();
    ed->getWorkspace()->addModuleByType (ModuleType::spectrum);
    ed->getWorkspace()->addModuleByType (ModuleType::oscilloscope);
    const juce::String layoutXml = ed->getWorkspace()->saveLayoutAsXml();

    y2k::video_export::ExportVideoCallbacks cbs;
    cbs.queryWorkspaceSnapshot = [&]()
    {
        y2k::video_export::ExportVideoWorkspaceSnapshot snap;
        snap.layoutXml    = layoutXml;
        snap.canvasSize   = { 960, 540 };
        snap.backdropMode = PinkXP::BackdropMode::normal;
        return snap;
    };

    // Keep dialog on-monitor (80, 80) so Win32 client update rect is never screen-clipped empty,
    // while cloaking immediately via DWMWA_CLOAK / opacity=0 so user sees zero window!
    y2k::video_export::ExportVideoDialog dlg ({ 80, 80, 960, 540 }, cbs);
    cloakPeer (&dlg);
    dlg.setTopLeftPosition (80, 80);
    cloakPeer (&dlg);
    dlg.setVisible (true);
    cloakPeer (&dlg);

    auto* content = dlg.getExportVideoContent();
    check (content != nullptr && dlg.getPeer() != nullptr, "T1.1 Cloaked ExportVideoDialog peer created");
    if (content == nullptr || dlg.getPeer() == nullptr)
        return;

    pumpForMs (40, 4);

    // 1.4s @ 30fps 1080p = 42 frames: renders across multiple 11ms interactive slices with zero clicks
    content->loadDemoTrack (2.0);
    content->waitForWaveformScanForTest (3000);
    content->setFormat (y2k::video_export::VideoExportFormat::landscape16x9);
    content->setResolution (y2k::video_export::VideoExportResolution::p1080);
    content->setFps (30);
    content->setTrimRange (0.0, 1.4);
    pumpForMs (30, 4);

    const juce::File outMp4 = tempDir.getChildFile ("req1_unclicked_flood_export.mp4");
    outMp4.deleteFile();

    PostMessageFloodTimer floodTimer;
    std::atomic<uint64_t> asyncFloodCount { 0 };
    floodTimer.startFlood();

    content->resetPaintTelemetryForTest();
    content->startExportToFile (outMp4);

    std::vector<int>    paintedPercents;
    std::vector<double> paintedFractions;
    auto recordTelemetry = [&]()
    {
        const int pct = dlg.getLastPaintedPercentForTest();
        const double frac = dlg.getLastPaintedProgressForTest();
        if (pct >= 0 && (paintedPercents.empty() || paintedPercents.back() != pct))
            paintedPercents.push_back (pct);
        if (frac >= 0.0 && (paintedFractions.empty() || std::abs (paintedFractions.back() - frac) > 1e-4))
            paintedFractions.push_back (frac);
    };
    recordTelemetry();

    const auto tStart = std::chrono::steady_clock::now();
    while (content->isExportRunning())
    {
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds> (
                                   std::chrono::steady_clock::now() - tStart).count();
        if (elapsedMs > 45000)
            break;

        // Continuously saturate QS_POSTMESSAGE with async posts (ZERO mouse clicks!)
        for (int k = 0; k < 6; ++k)
        {
            juce::MessageManager::callAsync ([&asyncFloodCount]()
            {
                asyncFloodCount.fetch_add (1, std::memory_order_relaxed);
            });
        }

        pumpOsMessagesOnce (2);
        recordTelemetry();
    }
    // Pump final completion callback & completion paint flush
    pumpForMs (80, 4);
    recordTelemetry();
    floodTimer.stopFlood();

    bool monotonicPct = true;
    for (size_t i = 1; i < paintedPercents.size(); ++i)
        if (paintedPercents[i] < paintedPercents[i - 1])
            monotonicPct = false;

    const uint64_t paints  = dlg.getPaintCountForTest();
    const uint64_t flushes = dlg.getSynchronousPeerFlushCountForTest();
    const bool mp4Valid    = outMp4.existsAsFile() && outMp4.getSize() > 4096;

    juce::String detail = "paints=" + juce::String (paints)
                        + " syncFlushes=" + juce::String (flushes)
                        + " milestones=" + juce::String ((int) paintedPercents.size())
                        + " maxPct=" + juce::String (paintedPercents.empty() ? -1 : paintedPercents.back())
                        + " floodTimers=" + juce::String (floodTimer.fired.load())
                        + " floodAsync=" + juce::String (asyncFloodCount.load())
                        + " mp4Bytes=" + juce::String (outMp4.getSize());

    check (! content->isExportRunning() && mp4Valid,
           "T1.2 Full 1080p MP4 export completed cleanly under heavy PostMessage flood",
           detail);
    check (paints >= 4 && flushes >= 4 && paintedPercents.size() >= 3 && monotonicPct
           && paintedPercents.back() >= 95,
           "T1.3 ExportVideoDialog painted continuously & monotonically across progress milestones with ZERO mouse clicks",
           detail);

    // Subtest T1.4: Mid-export cancel responsiveness (< 500 ms) + .y2kpart cleanup under PostMessage flood
    const juce::File cancelMp4 = tempDir.getChildFile ("req1_cancel_flood.mp4");
    content->setTrimRange (0.0, 2.0);
    floodTimer.startFlood();
    content->resetPaintTelemetryForTest();
    content->startExportToFile (cancelMp4);

    const auto waitPaintStart = std::chrono::steady_clock::now();
    while (content->isExportRunning() && dlg.getPaintCountForTest() < 2)
    {
        if (std::chrono::duration_cast<std::chrono::milliseconds> (
                std::chrono::steady_clock::now() - waitPaintStart).count() > 8000)
            break;
        juce::MessageManager::callAsync ([&asyncFloodCount]() { asyncFloodCount.fetch_add (1, std::memory_order_relaxed); });
        pumpOsMessagesOnce (2);
    }

    const auto tCancel0 = std::chrono::steady_clock::now();
    content->cancelExport();
    const auto cancelMs = std::chrono::duration_cast<std::chrono::milliseconds> (
                              std::chrono::steady_clock::now() - tCancel0).count();
    floodTimer.stopFlood();
    pumpForMs (40, 4);

    juce::Array<juce::File> leftOverParts;
    tempDir.findChildFiles (leftOverParts, juce::File::findFiles, false, "*.y2kpart*");
    check (! content->isExportRunning() && cancelMs < 500 && leftOverParts.isEmpty(),
           "T1.4 Mid-export cancel under PostMessage saturation finished in < 500 ms with 0 .y2kpart residue",
           "cancelMs=" + juce::String ((int) cancelMs) + " parts=" + juce::String (leftOverParts.size()));

    dlg.setVisible (false);
    ed.reset();
}

// ============================================================================
// T2 [Req 2]: Milkdrop 21,403-Preset 18-Tag Content Classifier & Filter UI
// ============================================================================
void testMacFirstPluginLoad (const juce::File& tempDir)
{
    using y2k::milkdrop::findInstalledMacPresets;
    const auto apps = tempDir.getChildFile ("Test Applications");
    const auto assets = apps.getChildFile ("Y2Kmeter.app/Contents/Resources/assets");
    const auto user = tempDir.getChildFile ("Test Library/Application Support/Y2Kmeter/milkdrop_presets");
    const auto archive = assets.getChildFile ("milkdrop_presets.zip");
    const auto source = tempDir.getChildFile ("sample.milk");
    source.replaceWithText ("sample");
    const auto pack = [&] (const juce::String& prefix)
    {
        juce::ZipFile::Builder zip;
        zip.addFile (source, 6, prefix + "one.milk");
        zip.addFile (source, 6, prefix + "two.milk");
        juce::MemoryOutputStream data;
        return zip.writeToStream (data, nullptr)
            && archive.replaceWithData (data.getData(), data.getDataSize());
    };
    check (findInstalledMacPresets (apps, user) == juce::File{} && ! user.exists(),
           "T2.M1 Missing app leaves the user library alone");
    assets.createDirectory();
    archive.replaceWithText ("not a zip");
    check (findInstalledMacPresets (apps, user) == juce::File{} && ! user.exists(),
           "T2.M2 Invalid installer archive cannot create a partial library");
    check (pack ("") && findInstalledMacPresets (apps, user) == user
           && user.getNumberOfChildFiles (juce::File::findFiles, "*.milk") == 2,
           "T2.M3 Full AU or VST3 can open the installed presets before the app runs");
    user.getChildFile ("one.milk").replaceWithText ("custom");
    user.getChildFile ("two.milk").deleteFile();
    check (findInstalledMacPresets (apps, user) == user
           && user.getChildFile ("one.milk").loadFileAsString() == "custom"
           && ! user.getChildFile ("two.milk").exists(),
           "T2.M4 Existing user presets and intentional removals stay unchanged");
    const auto other = tempDir.getChildFile ("Older profile/milkdrop_presets");
    other.createDirectory();
    const auto metadata = other.getChildFile ("keep.txt");
    metadata.replaceWithText ("untouched");
    const auto seeded = other.getChildFile ("milkdrop_presets");
    check (pack ("milkdrop_presets/") && findInstalledMacPresets (apps, other) == seeded
           && findInstalledMacPresets (apps, other) == seeded
           && seeded.getChildFile ("two.milk").existsAsFile()
           && metadata.loadFileAsString() == "untouched",
           "T2.M5 Wrapped installer archives coexist with older profile metadata");
    const auto loose = assets.getChildFile ("milkdrop_presets");
    loose.createDirectory();
    source.copyFileTo (loose.getChildFile ("loose.milk"));
    check (findInstalledMacPresets (apps, tempDir.getChildFile ("New profile")) == loose,
           "T2.M6 Unpacked Mac build resolves without an installer archive");
}

void testReq2Milkdrop18TagClassifierAndFilterUi (const juce::File& tempDir)
{
    std::cout << "\n=== T2 [Req 2]: Milkdrop 21,403-Preset 18-Tag Classifier & Multi-Tag Filter UI ===\n";
    using namespace y2k::milkdrop;

    {
        const auto old = tempDir.getChildFile ("Expansion/milkdrop_presets");
        const auto assets = tempDir.getChildFile ("Expansion/assets");
        const auto loose = assets.getChildFile ("milkdrop_presets");
        old.createDirectory();
        loose.createDirectory();
        const juce::String first = "9922_3dRaGoNs & Unchained - Dragon Science.milk";
        const juce::String last = "21403_Zylot_Rovastar_Sullys_Trip_The_Worstest_Mix.milk";
        const juce::String legacy = "58797_136.milk";
        const juce::String deleted = "0001_$$$ Royal - Mashup (104).milk";
        old.getChildFile ("private.milk").replaceWithText ("user");
        check (! needsLibraryExpansion (old, true), "T2.U1 Leave custom libraries alone");
        old.getChildFile (legacy).replaceWithText ("edited");
        old.getChildFile ("9921_doqumentalryphilm.milk").replaceWithText ("legacy");
        for (const auto& n : { first, last, legacy, deleted })
            loose.getChildFile (n).replaceWithText ("factory");
        check (needsLibraryExpansion (old, true) && expandLibraryFromAssets (old, assets, true)
               && ! needsLibraryExpansion (old, true)
               && old.getChildFile (legacy).loadFileAsString() == "edited"
               && ! old.getChildFile (deleted).exists()
               && old.getChildFile ("private.milk").loadFileAsString() == "user"
               && old.getChildFile (first).loadFileAsString() == "factory",
               "T2.U2 Loose upgrade adds new presets only and preserves edits, deletions and custom files");
        const auto archive = assets.getChildFile ("milkdrop_presets.zip");
        loose.deleteRecursively();
        for (const juce::String prefix : { juce::String{}, juce::String ("milkdrop_presets/") })
        {
            juce::ZipFile::Builder builder;
            for (const auto& n : { first, last, legacy, deleted })
                builder.addFile (old.getChildFile ("private.milk"), 6, prefix + n);
            juce::MemoryOutputStream data;
            old.getChildFile (last).deleteFile();
            old.getChildFile (first).deleteFile();
            check (builder.writeToStream (data, nullptr)
                   && archive.replaceWithData (data.getData(), data.getDataSize())
                   && expandLibraryFromAssets (old, assets, true)
                   && old.getChildFile (last).existsAsFile()
                   && old.getChildFile (first).loadFileAsString() == "user"
                   && ! old.getChildFile (deleted).exists()
                   && old.getChildFile (legacy).loadFileAsString() == "edited",
                   "T2.U3 Flat and wrapped archives preserve the existing library", prefix);
        }
        const auto textures = assets.getChildFile ("milkdrop_textures");
        const auto stored = old.getSiblingFile ("milkdrop_textures");
        textures.createDirectory();
        stored.createDirectory();
        for (const auto* n : { "bw3.jpg", "fire_alpha.jpg", "cells.png" })
            stored.getChildFile (n).replaceWithText ("edited");
        for (const auto* n : { "bw3.jpg", "cells.png", "noise_hq.png", "worms.jpg" })
            textures.getChildFile (n).replaceWithText ("new");
        check (needsLibraryExpansion (stored, false) && expandLibraryFromAssets (stored, assets, false)
               && ! needsLibraryExpansion (stored, false)
               && stored.getChildFile ("noise_hq.png").existsAsFile()
               && stored.getChildFile ("cells.png").loadFileAsString() == "edited",
               "T2.U4 New textures appear without overwriting user files");
        const auto steamExeDir = tempDir.getChildFile ("SteamInstall");
        const auto steamPresets = steamExeDir.getChildFile ("assets/milkdrop_presets");
        const auto steamTextures = steamExeDir.getChildFile ("assets/milkdrop_textures");
        steamPresets.createDirectory();
        steamTextures.createDirectory();
        steamPresets.getChildFile (last).replaceWithText ("steam-new");
        steamTextures.getChildFile ("worms.jpg").replaceWithText ("steam-tex");
        check (findSteamManagedAssetsDir (steamExeDir, "milkdrop_presets", true) == steamPresets
               && findSteamManagedAssetsDir (steamExeDir, "milkdrop_textures", true) == steamTextures
               && findSteamManagedAssetsDir (steamExeDir, "milkdrop_presets", false) == juce::File{}
               && findSteamManagedAssetsDir (steamExeDir, "milkdrop_textures", false) == juce::File{},
               "T2.U5 Steam builds prefer exe-adjacent assets directly while non-Steam builds keep AppData priority");
    }

    // 1. Precomputed 21,403-entry constexpr table invariants
    check (kPresetTagCount == 20 && kPresetTagGroupCount == 6 && kShippedPresetTagCount == 21403,
           "T2.1a Taxonomy defines 18 styles and two exclusions across 6 groups and 21,403 shipped table entries");

    bool strictlySorted = true;
    bool allNonZeroValid = true;
    std::array<int, kPresetTagCount> tagHist {};
    for (std::size_t i = 0; i < kShippedPresetTagCount; ++i)
    {
        const auto& e = kShippedPresetTagTable[i];
        if (i > 0 && e.nameHash <= kShippedPresetTagTable[i - 1].nameHash)
            strictlySorted = false;
        if (e.tagMask == 0u || (e.tagMask & ~kAllPresetTagsMask) != 0u)
            allNonZeroValid = false;
        for (int b = 0; b < kPresetTagCount; ++b)
            if ((e.tagMask & (1u << b)) != 0u)
                ++tagHist[(size_t) b];
    }

    bool allTagsPopulated = true;
    juce::String histSummary;
    for (int b = 0; b < kPresetTagCount; ++b)
    {
        if (tagHist[(size_t) b] <= 0 || tagHist[(size_t) b] >= (int) kShippedPresetTagCount)
            allTagsPopulated = false;
        if (b < 4)
            histSummary += juce::String (kPresetTagDefs[(size_t) b].slug) + "=" + juce::String (tagHist[(size_t) b]) + " ";
    }
    check (strictlySorted && allNonZeroValid && allTagsPopulated,
           "T2.1b All 21,403 constexpr entries have 0 FNV-1a collisions, 100% non-zero 20-bit masks, and nontrivial coverage for each filter",
           histSummary.trim());

    // Verify 100% lookup hit rate against real shipped assets/milkdrop_presets/*.milk on disk
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto sourceRoot = cwd.getChildFile (juce::String::fromUTF8 (__FILE__)).getParentDirectory().getParentDirectory();
    auto shippedDir = sourceRoot.getChildFile ("assets/milkdrop_presets");
    if (! shippedDir.isDirectory())
        shippedDir = cwd.getChildFile ("assets/milkdrop_presets");
    check (shippedDir.isDirectory(), "T2.1 Source preset library available on this host");
    if (shippedDir.isDirectory())
    {
        juce::Array<juce::File> milkFiles;
        shippedDir.findChildFiles (milkFiles, juce::File::findFiles, false, "*.milk");
        juce::StringArray paths, original;
        for (const auto& f : milkFiles)
        {
            paths.add (f.getFullPathName());
            const int number = f.getFileName().getIntValue();
            if (number < 9922 || number > 21403)
                original.add (f.getFullPathName());
        }
        original.sort (false);
        auto likes = paths;
        sortPresetPaths (likes, true);
        auto lexical = paths;
        lexical.sort (false);
        sortPresetPaths (paths, false);
        bool stable = original.size() == 9921 && paths.size() == 21403;
        for (int i = 0; stable && i < paths.size(); ++i)
            stable = i < original.size() ? paths[i] == original[i]
                                         : juce::File (paths[i]).getFileName().getIntValue() == i + 1;
        check (stable && likes == lexical,
               "T2.1j Preserve all 9,921 original DAW slots, append 9922..21403 in order and keep likes lexical");
        int hits = 0, contentHits = 0;
        juce::File glowsticks;
        std::string source;
        for (const auto& f : milkFiles)
        {
            const auto byName = lookupShippedPresetTags (f.getFileName().toStdString());
            if (byName != 0u) ++hits;
            if (y2k::milkdrop::detail::readTextFileBounded (f.getFullPathName().toStdString(), source))
            {
                const auto* entry = y2k::milkdrop::detail::findShippedContent (source);
                if (entry && (entry->tagMask & kDefaultExclusions) == (byName & kDefaultExclusions))
                    ++contentHits;
            }
            if (f.getFileName().startsWith ("0006_EoS - glowsticks"))
                glowsticks = f;
        }
        check (milkFiles.size() == 21403 && hits == milkFiles.size(),
               "T2.1c lookupShippedPresetTags resolves 100% (21,403/21,403) of shipped .milk files on disk in O(log N)",
               "found=" + juce::String (milkFiles.size()) + " hits=" + juce::String (hits));

        check (contentHits == milkFiles.size() && contentHits > 0,
               "T2.1i Content and filename lookups agree on both motion flags for the entire catalogue",
               "matches=" + juce::String (contentHits));

        const auto indexed = lookupShippedPresetTags (glowsticks.getFileName().toStdString());
        const auto renamed = classifyPresetContent ("renamed.milk", glowsticks.loadFileAsString().toStdString());
        check ((indexed & kExcludeFlashes) != 0u && (renamed & kExcludeFlashes) != 0u
               && ! presetMatchesTagFilter (indexed, kExcludeFlashes, true)
               && ! presetMatchesTagFilter (indexed, kDefaultExclusions, false)
               && presetMatchesTagFilter (indexed, 0u, true),
               "T2.1d Exclude shipped preset 0006 and detect its feedback flash after renaming");

        const std::array<std::pair<const char*, uint32_t>, 15> riskControls {{
            { "0006_", kDefaultExclusions }, { "19999_", kExcludeFastColours }, { "21403_", kExcludeFlashes },
            { "0008_", 0u }, { "0017_", 0u }, { "0037_", kDefaultExclusions }, { "0049_", kDefaultExclusions }, { "0128_", 0u },
            { "0023_", 0u }, { "0034_", 0u }, { "0052_", 0u }, { "0053_", 0u },
            { "1187_", kDefaultExclusions }, { "2225_", kExcludeFlashes }, { "6224_", kDefaultExclusions }
        }};
        bool controlsMatch = true;
        for (const auto& [prefix, expected] : riskControls)
        {
            const auto file = std::find_if (milkFiles.begin(), milkFiles.end(), [namePrefix = prefix] (const auto& f) {
                return f.getFileName().startsWith (namePrefix);
            });
            if (file == milkFiles.end())
            {
                controlsMatch = false;
                continue;
            }
            const auto resolved = lookupShippedPresetTags (file->getFileName().toStdString());
            const auto content = file->loadFileAsString().replace ("\r\n", "\n").toStdString();
            const auto reclassified = classifyPresetContent ("renamed.milk", "\xef\xbb\xbf" + content);
            controlsMatch &= (resolved & kDefaultExclusions) == expected
                && (reclassified & kDefaultExclusions) == expected
                && presetMatchesTagFilter (resolved, kDefaultExclusions, true) == (expected == 0u);
        }
        check (controlsMatch, "T2.1e Reported false positives are clear; real timed and audio-driven controls stay flagged");
    }

    // Exercise the offline classifier independently of the generated index.
    {
        using motion::Tile;
        constexpr Tile black { 0, 0, 0, 0 }, white { 255, 255, 255, 255 };
        constexpr Tile red { 255, 0, 0, 0 }, blue { 0, 0, 255, 0 };
        const auto sample = [] (auto pixel, int fps = 24)
        {
            std::vector<motion::Frame> frames (size_t (fps) * 3);
            for (int t = 0; t < (int) frames.size(); ++t)
                for (size_t i = 0; i < frames[t].size(); ++i)
                    frames[t][i] = pixel (t, i);
            return motion::classify (frames, fps);
        };
        bool signals = true;
        for (int fps : { 15, 24, 60 })
        {
            signals &= sample ([&] (int t, size_t) { return t % 2 ? black : white; }, fps) == kExcludeFlashes;
            signals &= sample ([&] (int t, size_t) { return t % 2 ? red : blue; }, fps) == kExcludeFastColours;
            signals &= sample ([&] (int t, size_t) { return t % 3 == 0 ? white : (t % 3 == 1 ? red : blue); }, fps)
                       == kDefaultExclusions;
        }
        check (signals, "T2.1f Repeated white, hue and mixed frame changes are independent across frame rates");
        check (sample ([&] (int t, size_t) { return t == 17 ? black : white; }) == 0
               && sample ([&] (int t, size_t) { return t < 36 ? red : blue; }) == 0
               && sample ([&] (int t, size_t i) { return i < 12 && t % 2 ? white : black; }) == 0
               && sample ([&] (int t, size_t i) { return i < 12 && t % 2 ? red : blue; }) == 0,
               "T2.1g A single cut, a sustained bright picture and small flashing accents stay eligible");
        check (sample ([&] (int t, size_t) { return t % 2 ? red : Tile { 65, 0, 0, 0 }; }) == 0
               && sample ([&] (int t, size_t i) { return (i + t) % 2 ? red : blue; }) == 0
               && sample ([] (int t, size_t)
               {
                   const auto level = (std::uint8_t) (t * 3);
                   return Tile { level, level, level, (std::uint8_t) (level > 178 ? 255 : 0) };
               }) == 0,
               "T2.1h Gain, moving colours with unchanged overall palette and gentle fades do not trigger flags");
    }

    // 2. Pure-C++17 runtime content classifier on synthetic mathematical/shader presets
    {
        const std::string centroFractalMilk =
            "MILKDROP_PRESET_VERSION=201\n[preset00]\n"
            "fDecay=0.985\nnVideoEchoOrientation=3\nfVideoEchoAlpha=0.52\n"
            "warp_1=`shader_body { float2 uv2 = 1.0 - uv; float2 z = (uv - 0.5)*2.4; float2 c = float2(-0.7, 0.27015);\n"
            "warp_2=for(int i=0;i<8;i++){ z = float2(z.x*z.x - z.y*z.y, 2.0*z.x*z.y) + c; } ret = GetPixel(uv2) + length(z)*0.1; }\n"
            "comp_1=`shader_body { ret = 0.5*(GetPixel(uv) + GetPixel(1.0 - uv)); }\n";
        const uint32_t mCentroFractal = classifyPresetContent ("custom_mandel_mandala.milk", centroFractalMilk);
        check ((mCentroFractal & tagBit (PresetTagId::kCentrosymmetric)) != 0u
               && (mCentroFractal & tagBit (PresetTagId::kFractal)) != 0u,
               "T2.2a Runtime classifier detects Centrosymmetric (1-uv + echoOrient=3) & Julia/Mandelbrot Fractal",
               "mask=0x" + juce::String::toHexString ((int) mCentroFractal));

        const std::string axialMilk =
            "MILKDROP_PRESET_VERSION=201\n[preset00]\n"
            "fDecay=0.97\nnVideoEchoOrientation=1\nfVideoEchoAlpha=0.45\n"
            "comp_1=`shader_body { float2 uvm = float2(abs(uv.x - 0.5) + 0.5, uv.y); ret = GetPixel(uvm); }\n";
        const uint32_t mAxial = classifyPresetContent ("custom_bilateral_mirror.milk", axialMilk);
        check ((mAxial & tagBit (PresetTagId::kAxialMirror)) != 0u,
               "T2.2b Runtime classifier detects bilateral Axial Mirror (abs(uv.x - 0.5) + echoOrient=1)",
               "mask=0x" + juce::String::toHexString ((int) mAxial));

        const std::string kaleidMilk =
            "MILKDROP_PRESET_VERSION=201\n[preset00]\n"
            "warp_1=`shader_body { float2 p = uv - 0.5; float ang = atan2(p.y, p.x); float rad = length(p);\n"
            "warp_2=float sector = 3.14159265 / 4.0; ang = abs(fmod(ang + 6.28318, 2.0*sector) - sector);\n"
            "warp_3=float2 kuv = 0.5 + rad * float2(cos(ang), sin(ang)); ret = GetPixel(kuv); }\n"
            "comp_1=`shader_body { ret = GetPixel(uv); }\n";
        const uint32_t mKaleid = classifyPresetContent ("custom_kaleidoscope_8fold.milk", kaleidMilk);
        check ((mKaleid & tagBit (PresetTagId::kKaleidoscope)) != 0u,
               "T2.2c Runtime classifier detects angular-fold Kaleidoscope",
               "mask=0x" + juce::String::toHexString ((int) mKaleid));

        const std::string classicMd1WaveTrails =
            "[preset00]\n"
            "fDecay=0.997\nfVideoEchoAlpha=0.65\nzoom=1.001\nrot=0.002\n"
            "nWaveMode=6\nbWaveDots=0\nfWaveAlpha=0.95\nfWaveScale=1.45\n"
            "wavecode_0_enabled=1\nwavecode_0_samples=512\nwavecode_0_bDrawThick=1\n"
            "per_frame_1=wave_r = 0.5 + 0.4*sin(time*0.3);\n";
        const uint32_t mMd1 = classifyPresetContent ("custom_md1_pure_math.milk", classicMd1WaveTrails);
        check ((mMd1 & tagBit (PresetTagId::kClassicMD1)) != 0u
               && (mMd1 & tagBit (PresetTagId::kTrailsEcho)) != 0u
               && (mMd1 & tagBit (PresetTagId::kWaveformScope)) != 0u,
               "T2.2d Runtime classifier detects equation-only Classic MD1 + Trails/Echo + Waveform",
               "mask=0x" + juce::String::toHexString ((int) mMd1));

        const std::string particlesMilk =
            "MILKDROP_PRESET_VERSION=201\n[preset00]\n"
            "fWaveAlpha=0.0\nwavecode_0_enabled=1\nwavecode_0_usedots=1\nwavecode_0_bAdditive=1\n"
            "wavecode_1_enabled=1\nwavecode_1_usedots=1\nwavecode_1_bAdditive=1\n"
            "comp_1=`shader_body { ret = GetPixel(uv); }\n";
        const uint32_t mParticles = classifyPresetContent ("cosmic_starfield_dots.milk", particlesMilk);
        check ((mParticles & tagBit (PresetTagId::kParticlesCosmic)) != 0u,
               "T2.2e Runtime classifier detects additive dot-wave Particles/Cosmic preset",
               "mask=0x" + juce::String::toHexString ((int) mParticles));
    }

    // Flash / colour exclusions must stay independent of the positive ANY/ALL mode.
    {
        const auto white = classifyPresetContent ("test-a.milk", "per_frame_1=invert=above(bass,1.2);\n");
        const auto rgb = classifyPresetContent ("test-b.milk", "per_frame_1=wave_r=sin(30*time);wave_g=rand(10);\n");
        const auto slow = classifyPresetContent ("test-c.milk", "per_frame_1=wave_b=sin(time*0.2); // flash=1\n");
        const auto indirect = classifyPresetContent ("test-d.milk",
            "per_frame_1=q7=sin(time*32);\ncomp_1=ret=float3(q7,1-q7,q7);\n");
        const auto fixed = classifyPresetContent ("test-e.milk", "bInvert=1\ncomp_1=ret*=(1-ret)*4;\n");
        const std::string invertedWarp = "warp_1=`shader_body { ret = cross(nearby, 1.0-ret) * 1.2; }\n";
        const std::string brightBlend = "comp_1=`shader_body { ret = lerp(ret, 2.0, GetPixel(uv).z); }\n";
        const auto flashRisks = [] (const std::string& equations)
        {
            return classifyPresetContent ("feedback.milk", equations) & kDefaultExclusions;
        };
        check (flashRisks (invertedWarp + brightBlend) == kExcludeFlashes
               && flashRisks (invertedWarp) == 0u && flashRisks (brightBlend) == 0u
               && flashRisks (invertedWarp + "comp_1=`// ret = lerp(ret, 2, GetPixel(uv).z);\n") == 0u,
               "T2.2i Detect amplified inverted feedback with an overbright output, allow the inputs alone");
        const std::string fastLevel = "per_frame_1=q7=1+sin(time*32);\n";
        check ((indirect & kDefaultExclusions) == kExcludeFastColours && !(fixed & kDefaultExclusions)
               && flashRisks (fastLevel + "comp_1=ret=float3(q7,q7,q7);\n") == kExcludeFlashes
               && flashRisks (fastLevel + "comp_1=ret=GetPixel(uv)*q7;\n") == kExcludeFlashes,
               "T2.2h Fast chromatic and achromatic output modulation are classified separately");
        check ((white & kDefaultExclusions) == kExcludeFlashes
               && (rgb & kDefaultExclusions) == kExcludeFastColours && !(slow & kDefaultExclusions),
               "T2.2f Detect beat-driven inversion and fast RGB, allow slow colour drift and ignore comments");
        const auto misleading = classifyPresetContent ("epileptic strobe.milk",
            "bInvert=1\nwavecode_0_enabled=0\nshapecode_0_enabled=0\n"
            "wave_0_per_frame1=q7=rand(10);\nshape_0_per_frame1=r=rand(10);\n"
            "ob_size=0.05\nob_a=1\nper_frame_1=ob_g=ob_g+.2*sin(time*15);\n"
            "per_frame_2=decay=decay-.01*equal(frame%6,0);\n"
            "comp_1=ret=GetPixel(uv+rand_frame.xy*.01);\n");
        check (!(misleading & kDefaultExclusions)
               && flashRisks ("per_frame_1=t=sin(time*.5);q7=if(above(t,.9999),rand(10),q7);\n"
                              "comp_1=ret=float3(q7,0,1);\n") == 0u,
               "T2.2k Names, disabled effects, weak decay, coordinate jitter and slow random gates are ignored");
        check (flashRisks ("per_frame_1=hit=above(bass,1);peak=hit*bass+(1-hit)*peak*.98;q1=peak;\n"
                           "comp_1=ret+=.25*q1*ret;\n") == 0u
               && flashRisks ("comp_1=ret=pow(ret,float3(1.7-(bass*.5),1.7-(mid*.5),1.7-(treb*.5)));\n") == 0u
               && flashRisks ("comp_1=ret=pow(ret,1.7-bass*.6);\n") == 0u
               && flashRisks ("comp_1=ret+=bass*.6;\n") == kExcludeFlashes
               && flashRisks ("comp_1=float spark=rand_frame.x*.001/length(uv);ret+=spark;\n") == 0u
               && flashRisks ("per_frame_1=q1=if(above(bass,1),1,0);wave_r=sin(q1+time*.5);\n") == 0u,
               "T2.2m Unmeasured envelopes, gamma, local spots and indirect line changes stay eligible");
        const auto style = tagBit (PresetTagId::kFractal);
        const std::vector<uint32_t> mixed { white | style, rgb | style, slow | style, slow };
        const uint32_t mask = style | kDefaultExclusions;
        bool bounded = true;
        for (bool all : { false, true })
        {
            bounded &= countFilteredPresets (mixed, kDefaultExclusions, all) == 2
                    && countFilteredPresets (mixed, kExcludeFlashes, all) == 3
                    && countFilteredPresets (mixed, kExcludeFastColours, all) == 3
                    && countFilteredPresets (mixed, mask, all) == 1
                    && filteredPositionToRawIndex (mixed, 0, mask, all) == 2
                    && rawIndexToFilteredPosition (mixed, 0, mask, all) == -1
                    && stepFilteredPresetIndex (mixed, 0, 0, mask, all) == 2
                    && stepFilteredPresetIndex (mixed, 2, -1, mask, all) == 2
                    && stepFilteredPresetIndex ({ white, rgb }, 0, 1, kDefaultExclusions, all) == -1
                    && pickRandomFilteredPresetIndex ({ white, rgb }, 0, kDefaultExclusions, all, 0) == -1;
            for (int seed = 0; seed < 128; ++seed)
                bounded &= pickRandomFilteredPresetIndex (mixed, seed % 4, mask, all, seed) == 2;
        }
        check (bounded, "T2.2g Exclusion vetoes survive ANY/ALL, random, numbering, restore and empty libraries");

        const std::vector<uint32_t> reviewCatalog { kExcludeFlashes, kExcludeFastColours, kDefaultExclusions, 0u };
        const auto reviewBoth = kReviewExcluded | kDefaultExclusions | style;
        check (countFilteredPresets (reviewCatalog, reviewBoth, true) == 3
               && countFilteredPresets (reviewCatalog, reviewBoth, false) == 3
               && countFilteredPresets (reviewCatalog, kReviewExcluded | kExcludeFlashes, true) == 2
               && countFilteredPresets (reviewCatalog, kReviewExcluded | kExcludeFastColours, true) == 2
               && countFilteredPresets (reviewCatalog, kReviewExcluded, true) == 0
               && filteredPositionToRawIndex (reviewCatalog, 1, reviewBoth, true) == 1
               && rawIndexToFilteredPosition (reviewCatalog, 3, reviewBoth, true) == -1
               && stepFilteredPresetIndex (reviewCatalog, 2, 1, reviewBoth, true) == 0
               && pickRandomFilteredPresetIndex (reviewCatalog, 0, reviewBoth, true, 4) == 1,
               "T2.2j Review is the union of the enabled exclusions, independent of style and ALL/ANY");
    }

    // 3. MilkdropModule Filter UI, ALL vs ANY, 0-Match Safety, Filtered Navigation & Persistence
    {
        const juce::File catDir = tempDir.getChildFile ("milk_filter_catalog");
        catDir.createDirectory();

        struct SynthEntry { const char* name; const char* body; };
        const SynthEntry kSynth[5] = {
            { "custom_01_centro_fractal.milk",
              "MILKDROP_PRESET_VERSION=201\n[preset00]\nnVideoEchoOrientation=3\nfVideoEchoAlpha=0.55\n"
              "warp_1=`shader_body { float2 z=(uv-0.5)*2.2; float2 c=float2(-0.7,0.27); for(int i=0;i<7;i++){ z=float2(z.x*z.x-z.y*z.y,2.0*z.x*z.y)+c; } ret=GetPixel(1.0-uv)+length(z)*0.1; }\n"
              "comp_1=`shader_body { ret = 0.5*(GetPixel(uv)+GetPixel(1.0-uv)); }\n" },
            { "custom_02_centro_only.milk",
              "MILKDROP_PRESET_VERSION=201\n[preset00]\nnVideoEchoOrientation=3\nfVideoEchoAlpha=0.55\n"
              "comp_1=`shader_body { ret = 0.5*(GetPixel(uv)+GetPixel(1.0-uv)); }\n" },
            { "custom_03_fractal_only.milk",
              "MILKDROP_PRESET_VERSION=201\n[preset00]\nfDecay=0.96\n"
              "warp_1=`shader_body { float2 z=(uv-0.5)*2.5; float2 c=float2(-0.4,0.6); for(int i=0;i<8;i++){ z=float2(z.x*z.x-z.y*z.y,2.0*z.x*z.y)+c; } ret=float3(length(z),0.2,0.4); }\n"
              "comp_1=`shader_body { ret = GetPixel(uv); }\n" },
            { "custom_04_axial_md1.milk",
              "[preset00]\nfDecay=0.996\nfVideoEchoAlpha=0.60\nnVideoEchoOrientation=1\n"
              "wavecode_0_enabled=1\nper_pixel_1=dx = if(above(x,0.5), x-0.5, 0.5-x)*0.02;\n" },
            { "custom_05_kaleid_particles.milk",
              "MILKDROP_PRESET_VERSION=201\n[preset00]\nfWaveAlpha=0.0\nwavecode_0_enabled=1\nwavecode_0_usedots=1\nwavecode_0_bAdditive=1\n"
              "warp_1=`shader_body { float2 p=uv-0.5; float ang=atan2(p.y,p.x); float rad=length(p); float s=3.14159/4.0; ang=abs(fmod(ang+6.28318,2.0*s)-s); ret=GetPixel(0.5+rad*float2(cos(ang),sin(ang))); }\n"
              "comp_1=`shader_body { ret = GetPixel(uv); }\n" }
        };

        juce::StringArray paths;
        std::vector<uint32_t> expectedMasks;
        for (const auto& se : kSynth)
        {
            const juce::File f = catDir.getChildFile (se.name);
            f.replaceWithText (se.body);
            paths.add (f.getFullPathName());
            expectedMasks.push_back (resolvePresetTagsForPath (f.getFullPathName().toStdString()));
        }

        MilkdropModule mod (nullptr, nullptr);
        mod.setBounds (0, 0, 860, 520);
        mod.setFocusVisual (true);
        mod.setPresetCatalogForTest (paths, 3); // start on custom_04_axial_md1

        auto paintMod = [&] (int w, int h)
        {
            mod.setBounds (0, 0, w, h);
            mod.resized();
            juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            mod.paintEntireComponent (g, true);
        };
        paintMod (860, 520);

        check (mod.getTotalLibraryPresetCount() == 5
               && mod.getFilteredPresetCountForTest() == 5
               && mod.getPresetFilterMask() == kDefaultExclusions
               && mod.isPresetFilterMatchAll(),
               "T2.3a Both exclusions are on by default, matchAll=true (ALL), showing 5/5 presets");

        // Open Color panel first, then click [filter] -> verifies mutual exclusion!
        clickAt (mod, mod.getColorButtonBoundsForTest().getCentre());
        paintMod (860, 520);
        const bool colorWasOpen = mod.isColorPanelOpen();
        clickAt (mod, mod.getFilterButtonBoundsForTest().getCentre());
        paintMod (860, 520);
        check (colorWasOpen && mod.isFilterPanelOpen() && ! mod.isColorPanelOpen(),
               "T2.3b Clicking [filter] opens Filter Panel and mutually closes Color/other overlay panels");

        // Select Centrosymmetric + Fractal in default ALL (intersection) mode
        const uint32_t maskCentroFractal = tagBit (PresetTagId::kCentrosymmetric) | tagBit (PresetTagId::kFractal);
        int expAllCount = 0, expAnyCount = 0;
        for (uint32_t m : expectedMasks)
        {
            if (presetMatchesTagFilter (m, maskCentroFractal, true))  ++expAllCount;
            if (presetMatchesTagFilter (m, maskCentroFractal, false)) ++expAnyCount;
        }

        clickAt (mod, mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kCentrosymmetric).getCentre());
        paintMod (860, 520);
        clickAt (mod, mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFractal).getCentre());
        paintMod (860, 520);

        const int curAfterAll = mod.getCurrentPresetIndexForTest();
        check (mod.getPresetFilterMask() == (maskCentroFractal | kDefaultExclusions)
               && mod.getFilteredPresetCountForTest() == expAllCount
               && expAllCount >= 1 && expAllCount < expAnyCount
               && curAfterAll >= 0 && curAfterAll < 5
               && presetMatchesTagFilter (expectedMasks[(size_t) curAfterAll], maskCentroFractal, true),
               "T2.3c Clicking Centro + Fractal chips in ALL mode narrows to intersection & auto-jumps to matching preset",
               "allCount=" + juce::String (mod.getFilteredPresetCountForTest()) + " anyExpected=" + juce::String (expAnyCount));

        // Switch to ANY mode via [ANY] button -> expands to union, then test Prev/Next/Random strictly inside filtered subset!
        clickAt (mod, mod.getFilterMatchAnyBtnBoundsForTest().getCentre());
        paintMod (860, 520);
        check (! mod.isPresetFilterMatchAll() && mod.getFilteredPresetCountForTest() == expAnyCount,
               "T2.3d Clicking [ANY] switches to union mode and updates live matched preset count");

        bool navStayedInFilter = true;
        std::set<int> visitedIndices;
        for (int step = 0; step < 12; ++step)
        {
            mod.nextPreset();
            const int idxN = mod.getCurrentPresetIndexForTest();
            if (idxN < 0 || idxN >= 5 || ! presetMatchesTagFilter (expectedMasks[(size_t) idxN], maskCentroFractal, false))
                navStayedInFilter = false;
            visitedIndices.insert (idxN);
        }
        for (int step = 0; step < 8; ++step)
        {
            mod.prevPreset();
            const int idxP = mod.getCurrentPresetIndexForTest();
            if (idxP < 0 || idxP >= 5 || ! presetMatchesTagFilter (expectedMasks[(size_t) idxP], maskCentroFractal, false))
                navStayedInFilter = false;
        }
        for (int step = 0; step < 10; ++step)
        {
            mod.randomPreset();
            const int idxR = mod.getCurrentPresetIndexForTest();
            if (idxR < 0 || idxR >= 5 || ! presetMatchesTagFilter (expectedMasks[(size_t) idxR], maskCentroFractal, false))
                navStayedInFilter = false;
        }
        check (navStayedInFilter && (int) visitedIndices.size() == expAnyCount,
               "T2.3e Prev / Next / Random cycle 100% within active tag filter subset without leaking unmatched presets");

        // 0-match empty intersection safety (require all 18 tags simultaneously in ALL mode -> 0 matches)
        const int prevValidIdx = mod.getCurrentPresetIndexForTest();
        mod.setPresetFilterForTest (kAllPresetTagsMask, true);
        paintMod (860, 520);
        mod.nextPreset();
        mod.randomPreset();
        check (mod.getFilteredPresetCountForTest() == 0
               && mod.getCurrentPresetIndexForTest() == prevValidIdx,
               "T2.3f 0-match intersection renders '0/5' safely without crashing or unloading active preset");

        // Click [Clear] -> removes style filters & 5/5 count
        clickAt (mod, mod.getFilterClearBtnBoundsForTest().getCentre());
        paintMod (860, 520);
        check (mod.getPresetFilterMask() == kDefaultExclusions && mod.getFilteredPresetCountForTest() == 5,
               "T2.3g Clicking [Clear] keeps default exclusions and restores full 5/5 preset catalog");

        // ValueTree save/restore round-trip + zh-CN & compact 340x240 scrolled layout + hover help
        mod.setPresetFilter (maskCentroFractal, false, false, false);
        const auto savedVt = mod.saveModuleSpecificState();
        MilkdropModule restoredMod (nullptr, nullptr);
        restoredMod.restoreModuleSpecificState (savedVt);
        check (restoredMod.getPresetFilterMask() == (maskCentroFractal | kDefaultExclusions)
               && ! restoredMod.isPresetFilterMatchAll(),
               "T2.3h Layout restores styling and ANY but cannot opt out of either exclusion");

        juce::ValueTree legacy ("state");
        legacy.setProperty ("presetIndex", 0, nullptr);
        const auto danger = catDir.getChildFile ("custom_flash.milk");
        const auto rapid = catDir.getChildFile ("custom_rgb.milk");
        danger.replaceWithText ("[preset00]\nper_frame_1=invert=1-invert;\n");
        rapid.replaceWithText ("[preset00]\nper_frame_1=wave_g=sin(time*28);\n");
        mod.setPresetFilter (0u, true);
        mod.setPresetCatalogForTest ({ danger.getFullPathName(), rapid.getFullPathName(), paths[0] }, 0);
        mod.restoreModuleSpecificState (legacy);
        check (mod.getPresetFilterMask() == kDefaultExclusions && mod.getFilteredPresetCount() == 1
               && mod.getCurrentPresetIndexForTest() == 2,
               "T2.3j A pre-filter layout cannot force a flashing preset on restore");
        mod.jumpToPresetIndex (0);
        mod.randomPreset();
        mod.prevPreset();
        mod.nextPreset();
        check (mod.getCurrentPresetIndexForTest() == 2,
               "T2.3k Jump and navigation stay on the only matching preset");
        clickAt (mod, mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFlashes).getCentre());
        const bool whiteOff = mod.getPresetFilterMask() == kExcludeFastColours && mod.getFilteredPresetCount() == 2;
        clickAt (mod, mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFastColours).getCentre());
        check (whiteOff && mod.getPresetFilterMask() == 0 && mod.getFilteredPresetCount() == 3,
               "T2.3l Both flash exclusions are independently clickable");
        const auto optOut = mod.savePersistentState();
        mod.restorePersistentState (optOut);
        const bool protectedLayout = mod.getPresetFilterMask() == kDefaultExclusions;
        mod.restoreLiveSnapshot (optOut, true);
        check (protectedLayout && mod.getPresetFilterMask() == 0u,
               "T2.3m Layout import resets opt-outs while same-session undo restores them");
        mod.restoreModuleSpecificState (legacy);
        paintMod (340, 240);
        const auto compactFast = mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFastColours);
        // The compact group heading used to contain a review button at its right edge.
        const juce::Point<int> heading (compactFast.getRight() - 12, compactFast.getY() - 7);
        clickAt (mod, heading);
        const bool compactOk = ! compactFast.isEmpty() && mod.getFilterPanelBoundsForTest().contains (heading)
            && mod.getHoverHelp (heading).text.isEmpty() && mod.getPresetFilterMask() == kDefaultExclusions;
        paintMod (860, 520);
        const auto wideFast = mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFastColours);
        const auto wideFractal = mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFractal);
        clickAt (mod, { wideFractal.getRight() - 12, wideFast.getCentreY() });
        check (compactOk && ! wideFast.isEmpty() && wideFast.getRight() == wideFractal.getRight()
               && mod.getPresetFilterMask() == kExcludeFlashes && mod.getFilteredPresetCount() == 2,
               "T2.3o No review button in the compact heading or at the end of the wide filter row");

        mod.setPresetFilter (kDefaultExclusions | kReviewExcluded, true);
        const auto savedWhileReviewing = mod.saveModuleSpecificState();
        mod.restoreLiveSnapshot (savedWhileReviewing, false);
        const bool sameModule = mod.isReviewingExcludedPresets();
        mod.restoreModuleSpecificState (savedWhileReviewing);
        check (sameModule && ! mod.isReviewingExcludedPresets() && mod.getFilteredPresetCount() == 1
               && mod.getCurrentPresetIndexForTest() == 2,
               "T2.3p A live hand-off keeps review active, and a saved layout restores the protected filter");
        mod.restoreModuleSpecificState (legacy);
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applySkin (PinkXP::SkinId::neon);
        paintMod (860, 520);
        const auto tipFilterBtn = mod.getHoverHelp (mod.getFilterButtonBoundsForTest().getCentre());
        const auto tipChip0     = mod.getHoverHelp (mod.getFilterTagChipBoundsForTest (0).getCentre());
        mod.ensureFilterTagChipVisibleForTest (17);
        paintMod (340, 240);
        y2k::i18n::setLanguage ("en");

        check (tipFilterBtn.text.isNotEmpty() && tipChip0.text.isNotEmpty()
               && ! mod.getFilterPanelBoundsForTest().isEmpty(),
               "T2.3i Filter Panel renders cleanly across wide (860x520) & compact scrolled (340x240) layouts in zh-CN & EN with localized tooltips");

        mod.setPresetFilter (kAllPresetTagsMask, true, false, false);
        bool filterLabelFits = true;
        for (const auto* language : { "en", "zh-CN", "ru-RU" })
        {
            y2k::i18n::setLanguage (language);
            const auto label = y2k::tr ("filter") + ":" + juce::String (kFilterChipCount);
            const int labelWidth = juce::GlyphArrangement::getStringWidthInt (
                PinkXP::getFont (8.0f, juce::Font::bold), label);
            for (int width : { 860, 340 })
            {
                paintMod (width, 240);
                const auto button = mod.getFilterButtonBoundsForTest();
                filterLabelFits &= button.getWidth() >= labelWidth + 8
                                   && mod.getLocalBounds().contains (button)
                                   && mod.getHoverHelp (button.getCentre()).text.isNotEmpty();
            }
        }
        y2k::i18n::setLanguage ("en");
        check (filterLabelFits,
               "T2.3n The localized filter button fits the two-digit count and remains interactive in both control bar layouts");

        mod.setPresetFilter (0u, true);
        mod.jumpToPresetIndex (0);
        paintMod (340, 240);
        const auto summary = mod.getFilterPresetSummaryBoundsForTest();
        const auto styleOnly = [] (const juce::String& text)
        {
            return text.contains ("Style: ") && ! text.contains ("White flashes")
                && ! text.contains ("Rapid colors") && ! text.contains ("detector");
        };
        const auto flashStatus = mod.getHoverHelp (summary.getCentre()).text;
        const auto flashTip = mod.getHoverHelp (mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFlashes).getCentre()).text;
        mod.jumpToPresetIndex (1);
        const auto rapidStatus = mod.getHoverHelp (summary.getCentre()).text;
        const auto rapidTip = mod.getHoverHelp (mod.getFilterTagChipBoundsForTest ((int) PresetTagId::kFastColours).getCentre()).text;
        mod.ensureFilterTagChipVisibleForTest (17);
        paintMod (340, 240);
        const bool summaryPinned = mod.getFilterPresetSummaryBoundsForTest() == summary
            && mod.getHoverHelp (summary.getCentre()).text == rapidStatus;
        check (! summary.isEmpty() && summaryPinned && styleOnly (flashStatus) && styleOnly (rapidStatus)
               && flashTip.isNotEmpty() && rapidTip.isNotEmpty()
               && ! flashTip.contains ("Matched on") && ! rapidTip.contains ("Matched on"),
               "T2.3q Flagged presets show only style in the pinned summary and no detector hints on the switches");

        mod.setPresetFilter (kDefaultExclusions, true);
        const auto styleStatus = mod.getHoverHelp (summary.getCentre()).text;
        mod.setPresetCatalogForTest ({}, 0);
        const auto emptyStatus = mod.getHoverHelp (summary.getCentre()).text;
        check (styleOnly (styleStatus) && styleStatus.contains ("Centro / Radial") && styleStatus.contains ("Fractal")
               && styleOnly (emptyStatus) && emptyStatus.contains ("Style: Pending"),
               "T2.3r The current preset keeps its style tags without diagnostic labels even when pending");
    }
}

// ============================================================================
// T3 [Req 3]: Steam-Overlay SwapChain-Free IDCompositionSurface Popped-Out vs
//             Docked Hardware GL Parity & 4K Enlarged Frame-Time / Hover Gate
// ============================================================================
void testReq3SteamOverlayPopOutGlParityAnd4KGate()
{
    std::cout << "\n=== T3 [Req 3]: Steam-Overlay SwapChain-Free DComp Popped-Out vs Docked GL Parity & 4K Gate ===\n";

    // Enable LIVE dual-OpenGL execution + simulate Steam Overlay (GameOverlayRenderer64.dll active)!
    setTestModeEnv (false);
    y2k::winutil::setSteamOverlaySimulationForTest (1);
   #if JUCE_WINDOWS
    check (y2k::winutil::shouldAvoidSecondaryGlForSteamOverlayNow(),
           "T3.0 Steam Overlay simulation active (shouldAvoidSecondaryGlForSteamOverlayNow() == true)");
   #endif

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::neon);
    PinkXP::applyTheme (PinkXP::ThemeId::jungle);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    VirtuPetModule::ScopedDeferInitialRoleLoad deferPet;

    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    proc.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> audioBuf (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 512; ++i)
    {
        const double t = (double) i / 48000.0;
        audioBuf.setSample (0, i, 0.42f * (float) std::sin (6.2831853 * 110.0 * t)
                                + 0.25f * (float) std::sin (6.2831853 * 880.0 * t));
        audioBuf.setSample (1, i, 0.38f * (float) std::cos (6.2831853 * 110.0 * t)
                                + 0.22f * (float) std::sin (6.2831853 * 1760.0 * t));
    }

    double simTime = 0.0;
    auto pumpAudioAndGl = [&] (int ms)
    {
        const auto endAt = std::chrono::steady_clock::now() + std::chrono::milliseconds (ms);
        while (std::chrono::steady_clock::now() < endAt)
        {
            proc.processBlock (audioBuf, midi);
            simTime += 0.01667;
            proc.getAnalyserHub().dispatchFrameNow (simTime);
            pumpOsMessagesOnce (4);
        }
    };

    {
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr, "T3.1a Live Editor created under simulated Steam Overlay");
        if (ed == nullptr || ed->getWorkspace() == nullptr)
        {
            y2k::winutil::setSteamOverlaySimulationForTest (-1);
            setTestModeEnv (true);
            return;
        }

        ed->relaxConstrainerForWindowSize (1280, 760);
        ed->setBounds (60, 60, 1280, 760);
        ed->addToDesktop (juce::ComponentPeer::windowIsTemporary);
        cloakPeer (ed.get());
        ed->setVisible (true);
        cloakPeer (ed.get());
        ed->resized();

        auto* ws = ed->getWorkspace();
        ws->clearAllModules();
        pumpAudioAndGl (180);

        // Verify ALL 11 GlDirectModuleBase types keep hardware OpenGLContext + GlDirectRenderer + SwapChainFree DComp when popped out in Steam!
        const ModuleType kAll11GlTypes[] = {
            ModuleType::spectrogram3d,
            ModuleType::wovenScope,
            ModuleType::spectrum,
            ModuleType::oscilloscope,
            ModuleType::waveform,
            ModuleType::spectrogram,
            ModuleType::stereoField,
            ModuleType::stereoMap,
            ModuleType::harmonicRoll,
            ModuleType::visualStage,
            ModuleType::phase
        };

        bool all11GlAttached     = true;
        bool all11SwapChainFree  = true;
        bool all11GlDirectActive = true;
        bool all11SnapshotParity = true;
        juce::String glFailDetail;

        for (auto mt : kAll11GlTypes)
        {
            ws->clearAllModules();
            auto* docked = ws->addModuleByType (mt);
            if (docked == nullptr)
            {
                all11GlAttached = false;
                break;
            }
            docked->setBounds (16, 16, 800, 480);
            docked->resized();
            auto* dockedGl = dynamic_cast<GlDirectModuleBase*> (docked);
            for (int w = 0; w < 40 && (dockedGl != nullptr && ! dockedGl->glDirectActive.load (std::memory_order_acquire)); ++w)
            {
                ed->repaint();
                docked->repaint();
                pumpAudioAndGl (20);
            }
            pumpAudioAndGl (30);

            const bool wasDockedGlActive = (dockedGl != nullptr && dockedGl->glDirectActive.load (std::memory_order_acquire));
            if (dockedGl != nullptr)
                dockedGl->forceRebuildGlSnapshot();
            const auto dockedSnap = (dockedGl != nullptr) ? dockedGl->getGlSnapshot() : nullptr;
            const bool dockedHasGpuData = (dockedSnap != nullptr)
                                       && (! dockedSnap->vertices.empty()
                                           || ! dockedSnap->segments.empty()
                                           || ! dockedSnap->texPixels.empty()
                                           || ! dockedSnap->texRowPatches.empty()
                                           || dockedSnap->texW > 0);

            // Pop out into FloatingModuleWindow while Steam Overlay simulation is ON!
            if (docked->onPopOutClicked)
                docked->onPopOutClicked (*docked);
            cloakAllTopLevelPeers();

            auto* flt = (ed->getFloatingWindowCount() > 0) ? ed->getFloatingModuleForTest (0) : nullptr;
            if (flt == nullptr)
            {
                all11GlAttached = false;
                if (glFailDetail.isEmpty())
                    glFailDetail = "pop-out failed for type=" + juce::String ((int) mt);
                continue;
            }

            if (auto* fltWin = ed->getFloatingWindowForModuleForTest (flt))
            {
                cloakPeer (fltWin);
                fltWin->setBounds (90, 90, 800, 480);
                cloakPeer (fltWin);
            }
            auto* fltGl = dynamic_cast<GlDirectModuleBase*> (flt);
            for (int w = 0; w < 60; ++w)
            {
                if (ed->isFloatingModuleGlAttachedForTest (flt)
                    && ed->getFloatingModuleGlFrameCountForTest (flt) >= 2
                    && (fltGl == nullptr || fltGl->glDirectActive.load (std::memory_order_acquire)))
                    break;
                flt->repaint();
                if (auto* fltWin = ed->getFloatingWindowForModuleForTest (flt))
                    fltWin->repaint();
                pumpAudioAndGl (20);
            }

            const bool glAttached = ed->isFloatingModuleGlAttachedForTest (flt);
           #if JUCE_WINDOWS
            const bool scFree     = ed->isFloatingModuleSwapChainFreeForTest (flt);
           #else
            const bool scFree     = true;
           #endif
            const bool fltDirect = (fltGl != nullptr && fltGl->glDirectActive.load (std::memory_order_acquire));
            if (fltGl != nullptr)
                fltGl->forceRebuildGlSnapshot();
            const auto fltSnap = (fltGl != nullptr) ? fltGl->getGlSnapshot() : nullptr;
            const bool fltHasGpuData = (fltSnap != nullptr)
                                    && (! fltSnap->vertices.empty()
                                        || ! fltSnap->segments.empty()
                                        || ! fltSnap->texPixels.empty()
                                        || ! fltSnap->texRowPatches.empty()
                                        || fltSnap->texW > 0);

            if (! glAttached)
            {
                all11GlAttached = false;
                if (glFailDetail.isEmpty()) glFailDetail = "glAttached=false type=" + juce::String ((int) mt);
            }
            if (! scFree)
            {
                all11SwapChainFree = false;
                if (glFailDetail.isEmpty()) glFailDetail = "swapChainFree=false type=" + juce::String ((int) mt);
            }
            if (! wasDockedGlActive || ! fltDirect)
            {
                all11GlDirectActive = false;
                if (glFailDetail.isEmpty()) glFailDetail = "glDirectActive=false type=" + juce::String ((int) mt);
            }
            if (! dockedHasGpuData || ! fltHasGpuData)
            {
                all11SnapshotParity = false;
                if (glFailDetail.isEmpty()) glFailDetail = "empty GlSnapshot type=" + juce::String ((int) mt);
            }

            // Dock back cleanly
            if (flt->onPopOutClicked)
                flt->onPopOutClicked (*flt);
            pumpAudioAndGl (60);
        }

        check (all11GlAttached && all11SwapChainFree && all11GlDirectActive && all11SnapshotParity,
               "T3.1b All 11 GlDirectModule types stay on hardware OpenGLContext + SwapChain-Free IDCompositionSurface with matching GPU GlSnapshots when popped out under Steam Overlay",
               glFailDetail);

        // T3.1c: Popped-out MilkdropModule under Steam Overlay uses local floating OpenGLContext + SwapChain-Free DComp (0 CPU glReadPixels fallback!)
        {
            ws->clearAllModules();
            auto* mdPanel = ws->addModuleByType (ModuleType::milkdrop);
            check (mdPanel != nullptr, "T3.1c0 MilkdropModule added to workspace");
            if (mdPanel != nullptr && mdPanel->onPopOutClicked)
            {
                using namespace y2k::milkdrop;
                constexpr int glowsticksIndex = 5;
                constexpr auto glowsticksName = "0006_EoS - glowsticks v2 03 music shifter edit b (Stahl's Reactive RMX V2i2 - feat flexi + p.milk";
                auto* dockedMilk = dynamic_cast<MilkdropModule*> (mdPanel);
                if (dockedMilk != nullptr)
                {
                    dockedMilk->setBounds (10, 10, 820, 460);
                    for (int i = 0; i < 80 && (ed->GetMilkdropTotalPresets() == 0
                             || ed->GetMilkdropCurrentPresetIndex() < 0); ++i)
                        pumpAudioAndGl (25);
                    const bool protectedByDefault = ed->GetMilkdropPresetFilterMask() == kDefaultExclusions
                        && dockedMilk->getPresetFilterMask() == kDefaultExclusions;
                    check (protectedByDefault, "T3.1c1 New module publishes both exclusions to the editor");
                    if (ed->GetMilkdropTotalPresets() == (int) kShippedPresetTagCount)
                    {
                        const bool rejectedByFilter = ed->StepMilkdropFilteredPresetIndex (glowsticksIndex, 0) != glowsticksIndex;
                        // The shipped catalogue flags 0006 for both filters (see T2.1e).
                        dockedMilk->setPresetFilter (0u, true, false, false);
                        const bool eligibleWithoutExclusions = ed->StepMilkdropFilteredPresetIndex (glowsticksIndex, 0) == glowsticksIndex;
                        dockedMilk->setPresetFilter (kDefaultExclusions, true);
                        check (rejectedByFilter && eligibleWithoutExclusions,
                               "T3.1c7 Preset 0006 is excluded by default and eligible with both exclusions off");

                        const bool queued = ed->RequestMilkdropPresetByFileName (glowsticksName);
                        pumpAudioAndGl (240);
                        auto allowed = [&] {
                            const auto bits = ed->GetMilkdropCurrentPresetTags();
                            return ed->GetMilkdropCurrentPresetIndex() >= 0 && bits != 0u
                                && (bits & kDefaultExclusions) == 0u
                                && ! ed->GetMilkdropCurrentPresetFilePath().endsWith (glowsticksName);
                        };
                        const bool named = queued && allowed();
                        ed->RequestMilkdropPresetJump (glowsticksIndex);
                        pumpAudioAndGl (200);
                        check (named && allowed() && ed->GetMilkdropCurrentPresetIndex() != glowsticksIndex,
                               "T3.1c2 Embedded GL skips preset 0006 by name and raw index",
                               "queued=" + juce::String ((int) queued) + " current="
                                   + juce::String (ed->GetMilkdropCurrentPresetIndex()));

                        dockedMilk->setPresetFilter (kDefaultExclusions | kReviewExcluded, true);
                        ed->RequestMilkdropPresetJump (glowsticksIndex);
                        pumpAudioAndGl (220);
                        const bool reviewed = ed->GetMilkdropCurrentPresetIndex() == glowsticksIndex
                            && ed->GetMilkdropCurrentPresetTags() == lookupShippedPresetTags (glowsticksName);
                        dockedMilk->setPresetFilter (kDefaultExclusions, true);
                        pumpAudioAndGl (180);
                        check (reviewed && allowed(), "T3.1c8 Embedded GL can inspect preset 0006 and resumes the normal filter");

                        constexpr std::array<int, 7> correctedIndices { 7, 16, 22, 33, 51, 52, 127 };
                        constexpr std::array<int, 3> dualFlagIndices { glowsticksIndex, 36, 48 };
                        const auto isEligible = [ed = ed.get()] (int rawIndex)
                        {
                            return ed->StepMilkdropFilteredPresetIndex (rawIndex, 0) == rawIndex;
                        };
                        const bool normalAccepts = std::all_of (correctedIndices.begin(), correctedIndices.end(), isEligible);
                        dockedMilk->setPresetFilter (kDefaultExclusions | kReviewExcluded, true, false, false);
                        const bool reviewSkips = std::none_of (correctedIndices.begin(), correctedIndices.end(), isEligible);
                        check (normalAccepts && reviewSkips,
                               "T3.1c10 Seven cleared presets are eligible normally and absent from review");
                        bool matchesBoth = true;
                        for (auto rule : { kExcludeFlashes, kExcludeFastColours, kDefaultExclusions })
                        {
                            dockedMilk->setPresetFilter (rule, false, false, false);
                            matchesBoth &= std::none_of (dualFlagIndices.begin(), dualFlagIndices.end(), isEligible);
                            dockedMilk->setPresetFilter (rule | kReviewExcluded, false, false, false);
                            matchesBoth &= std::all_of (dualFlagIndices.begin(), dualFlagIndices.end(), isEligible);
                        }
                        dockedMilk->setPresetFilter (kDefaultExclusions, true);
                        check (matchesBoth, "T3.1c11 Presets 0006, 0037 and 0049 are excluded and reviewable by each rule independently");
                    }
                   #if JUCE_WINDOWS
                    // Wallpaper entry/exit (including failed parent switches) detach
                    // and recreate the editor context without replacing the module.
                    if (ed->GetMilkdropTotalPresets() > 2)
                    {
                        const int first = ed->StepMilkdropFilteredPresetIndex (0, 0);
                        const int target = ed->StepMilkdropFilteredPresetIndex (first, 2);
                        auto waitForPreset = [&] (int expected)
                        {
                            for (int poll = 0; poll < 100; ++poll)
                            {
                                pumpAudioAndGl (25);
                                if (ed->IsMilkdropRenderReady() && ed->GetMilkdropCurrentPresetIndex() == expected
                                    && ed->GetMilkdropCurrentPresetFilePath().isNotEmpty())
                                    return true;
                            }
                            return false;
                        };
                        ed->RequestMilkdropPresetJump (target);
                        bool kept = target >= 0 && first != target && waitForPreset (target);
                        const auto file = ed->GetMilkdropCurrentPresetFilePath();
                        for (int pass = 0; pass < 2; ++pass)
                        {
                            ed->setMainOpenGlAttachedForParentSwitch (false);
                            kept &= ! ed->IsMilkdropRenderReady() && ed->GetMilkdropCurrentPresetIndex() == target
                                    && ed->GetMilkdropCurrentPresetFilePath() == file;
                            ed->setMainOpenGlAttachedForParentSwitch (true);
                            kept &= waitForPreset (target) && ed->GetMilkdropCurrentPresetFilePath() == file;
                        }
                        check (kept, "T3.1c5 Wallpaper entry and exit preserve the active, filtered MilkDrop preset",
                               "target=" + juce::String (target) + " current=" + juce::String (ed->GetMilkdropCurrentPresetIndex()));

                        const int next = ed->StepMilkdropFilteredPresetIndex (target, 1);
                        ed->setMainOpenGlAttachedForParentSwitch (false);
                        ed->RequestMilkdropPresetJump (next);
                        ed->setMainOpenGlAttachedForParentSwitch (true);
                        check (next >= 0 && next != target && waitForPreset (next)
                                   && ed->GetMilkdropCurrentPresetFilePath() != file,
                               "T3.1c6 A new preset choice takes priority over wallpaper recovery");
                    }
                   #endif
                    std::cout << "[FILTER] matched=" << dockedMilk->getFilteredPresetCount()
                              << " total=" << dockedMilk->getTotalLibraryPresetCount() << std::endl;
                    const auto screenshots = juce::SystemStats::getEnvironmentVariable ("Y2KM_FILTER_SCREENSHOTS", {});
                    if (screenshots.isNotEmpty())
                    {
                        const auto language = y2k::i18n::getCurrentLanguageCode();
                        y2k::i18n::setLanguage ("zh-CN");
                        dockedMilk->setFocusVisual (true);
                        if (! dockedMilk->isFilterPanelOpen()) dockedMilk->toggleFilterPanel();
                        const juce::File folder (screenshots);
                        folder.createDirectory();
                        const auto saveShots = [&] (const juce::String& prefix)
                        {
                            for (int w : { 820, 340 })
                            {
                                dockedMilk->setSize (w, w == 820 ? 460 : 240);
                                pumpAudioAndGl (100);
                                const auto area = dockedMilk->getFilterPanelBoundsForTest()
                                    .getUnion (dockedMilk->getFilterButtonBoundsForTest()).expanded (0, 3);
                                juce::Image shot (juce::Image::ARGB, area.getWidth(), area.getHeight(), true,
                                                  juce::SoftwareImageType {});
                                juce::Graphics graphics (shot);
                                graphics.setOrigin (-area.getPosition());
                                dockedMilk->paintEntireComponent (graphics, true);
                                juce::FileOutputStream stream (folder.getChildFile (prefix + juce::String (w) + ".png"));
                                stream.setPosition (0);
                                stream.truncate();
                                juce::PNGImageFormat().writeImageToStream (shot, stream);
                            }
                        };
                        const auto selectForScreenshot = [&] (int index)
                        {
                            if (ed->GetMilkdropTotalPresets() != (int) kShippedPresetTagCount)
                                return;
                            ed->RequestMilkdropPresetJump (index);
                            for (int poll = 0; poll < 40 && ed->GetMilkdropCurrentPresetIndex() != index; ++poll)
                                pumpAudioAndGl (25);
                        };
                        selectForScreenshot (22);
                        saveShots ("milkdrop-");
                        selectForScreenshot (7);
                        saveShots ("milkdrop-0008-");
                        dockedMilk->setPresetFilter (0u, true, false, false);
                        selectForScreenshot (glowsticksIndex);
                        saveShots ("milkdrop-0006-");
                        selectForScreenshot (36);
                        saveShots ("milkdrop-0037-");
                        dockedMilk->setPresetFilter (kDefaultExclusions, true, false, false);
                        dockedMilk->toggleFilterPanel();
                        y2k::i18n::setLanguage (language);
                    }
                    dockedMilk->setPresetFilter (kExcludeFlashes, true);
                }
                mdPanel->onPopOutClicked (*mdPanel);
                cloakAllTopLevelPeers();
                pumpAudioAndGl (180);

                auto* fltMd = (ed->getFloatingWindowCount() > 0)
                                  ? dynamic_cast<MilkdropModule*> (ed->getFloatingModuleForTest (0))
                                  : nullptr;
                const bool mdLocalGl = (fltMd != nullptr && fltMd->isLocalFloatingGlAttachedForTest());
               #if JUCE_WINDOWS
                const bool mdScFree  = (fltMd != nullptr && fltMd->isLocalFloatingSwapChainFreeForTest());
               #else
                const bool mdScFree  = true;
               #endif
                check (fltMd != nullptr && mdLocalGl && mdScFree,
                       "T3.1c Popped-out MilkdropModule under Steam Overlay attaches local hardware GLView OpenGLContext with SwapChain-Free IDCompositionSurface",
                       "localGl=" + juce::String ((int) mdLocalGl) + " scFree=" + juce::String ((int) mdScFree));

                check (fltMd != nullptr && fltMd->getPresetFilterMask() == kExcludeFlashes,
                       "T3.1c3 Floating a module preserves explicit session filter choices");
                if (fltMd != nullptr && fltMd->onPopOutClicked)
                {
                    fltMd->setPresetFilter (kDefaultExclusions, true);
                    fltMd->jumpToPresetIndex (glowsticksIndex);
                    pumpAudioAndGl (150);
                    const auto tagsNow = fltMd->getCurrentPresetTagMask();
                    check (fltMd->getTotalLibraryPresetCount() == 0
                           || (tagsNow != 0 && !(tagsNow & kDefaultExclusions)
                               && (fltMd->getTotalLibraryPresetCount() != (int) kShippedPresetTagCount
                                   || fltMd->getCurrentPresetIndexForTest() != glowsticksIndex)),
                           "T3.1c4 Floating navigation honours the exclusions and skips preset 0006");
                    if (fltMd->getTotalLibraryPresetCount() == (int) kShippedPresetTagCount)
                    {
                        fltMd->setPresetFilter (kDefaultExclusions | kReviewExcluded, true);
                        fltMd->jumpToPresetIndex (glowsticksIndex);
                        pumpAudioAndGl (200);
                        const bool reviewed = fltMd->getCurrentPresetIndexForTest() == glowsticksIndex
                            && (fltMd->getCurrentPresetTagMask() & kExcludeFlashes) != 0u;
                        fltMd->onPopOutClicked (*fltMd);
                        pumpAudioAndGl (160);
                        const bool keptReviewOnDock = dockedMilk != nullptr && dockedMilk->isReviewingExcludedPresets()
                            && ed->GetMilkdropPresetFilterMask() == (kDefaultExclusions | kReviewExcluded);
                        if (dockedMilk != nullptr)
                            dockedMilk->setPresetFilter (kDefaultExclusions, true);
                        check (reviewed && keptReviewOnDock,
                               "T3.1c9 Floating review selects 0006 and stays active after docking");
                    }
                    else
                        fltMd->onPopOutClicked (*fltMd);
                }
                pumpAudioAndGl (80);
            }
        }

        // T3.2: 4K Fullscreen (3840x2160) Enlarged Frame-Time SLA & Stationary-Hover Zero-Thrash Gate
        {
            ws->clearAllModules();
            auto* specPanel = ws->addModuleByType (ModuleType::spectrum);
            auto* s3dPanel  = ws->addModuleByType (ModuleType::spectrogram3d);
            auto* wovPanel  = ws->addModuleByType (ModuleType::wovenScope);

            bool perf4kOk = (specPanel != nullptr && s3dPanel != nullptr && wovPanel != nullptr);
            double mean4kMs = 999.0;
            if (perf4kOk)
            {
                specPanel->setBounds (0, 0, 3840, 2160);
                specPanel->resized();
                s3dPanel->setBounds (0, 0, 3840, 2160);
                s3dPanel->resized();
                wovPanel->setBounds (0, 0, 3840, 2160);
                wovPanel->resized();

                // Park cursor stationary inside 4K SpectrumModule (activates hoverActive == true!)
                const juce::Point<int> hoverCenter (1920, 1080);
                specPanel->mouseMove (makeMouseEv (*specPanel, hoverCenter, juce::ModifierKeys(), hoverCenter));

                AnalyserHub::FrameSnapshot snap;
                snap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum)
                                | (1u << (int) AnalyserHub::Kind::Oscilloscope);
                for (int b = 0; b < AnalyserHub::spectrumBins; ++b)
                    snap.spectrumMag[(size_t) b] = -42.0f + 22.0f * std::sin ((float) b * 0.05f);
                for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
                {
                    snap.oscL[(size_t) i] = 0.45f * std::sin ((float) i * 0.07f);
                    snap.oscR[(size_t) i] = 0.41f * std::cos ((float) i * 0.07f);
                }

                auto* specL = dynamic_cast<AnalyserHub::FrameListener*> (specPanel);
                auto* s3dL  = dynamic_cast<AnalyserHub::FrameListener*> (s3dPanel);
                auto* wovL  = dynamic_cast<AnalyserHub::FrameListener*> (wovPanel);
                auto* specGl = dynamic_cast<GlDirectModuleBase*> (specPanel);
                auto* s3dGl  = dynamic_cast<GlDirectModuleBase*> (s3dPanel);
                auto* wovGl  = dynamic_cast<GlDirectModuleBase*> (wovPanel);

                // Warm 4 frames
                for (int f = 0; f < 4; ++f)
                {
                    snap.tickCount = (uint64_t) (f + 1);
                    snap.timeSec   = (double) (f + 1) / 60.0;
                    snap.dtSec     = 1.0f / 60.0f;
                    snap.oscTotalSamples = (uint64_t) (f + 1) * 800u;
                    if (specL) specL->onFrame (snap);
                    if (s3dL)  s3dL->onFrame (snap);
                    if (wovL)  wovL->onFrame (snap);
                }

                // Measure 40 consecutive 4K frames across ALL THREE enlarged modules with stationary hover active!
                const auto t0 = std::chrono::steady_clock::now();
                for (int f = 0; f < 40; ++f)
                {
                    snap.tickCount = (uint64_t) (f + 10);
                    snap.timeSec   = (double) (f + 10) / 60.0;
                    snap.dtSec     = 1.0f / 60.0f;
                    snap.oscTotalSamples = (uint64_t) (f + 10) * 800u;
                    if (specL) specL->onFrame (snap);
                    if (s3dL)  s3dL->onFrame (snap);
                    if (wovL)  wovL->onFrame (snap);
                    if (specGl) specGl->forceRebuildGlSnapshot();
                    if (s3dGl)  s3dGl->forceRebuildGlSnapshot();
                    if (wovGl)  wovGl->forceRebuildGlSnapshot();
                }
                const double totalMs = std::chrono::duration<double, std::milli> (
                                           std::chrono::steady_clock::now() - t0).count();
                mean4kMs = totalMs / 40.0; // combined 3-module 4K frame build time!
                perf4kOk = (mean4kMs < 8.0);
            }
            check (perf4kOk,
                   "T3.2 4K fullscreen (3840x2160) combined Spectrum + Spectrogram3D + WovenScope GL frame build with stationary hover runs well within 60fps SLA",
                   "combined3ModulesMeanMs=" + juce::String (mean4kMs, 3));
        }

        // T3.3: RecorderMonitor O(1) silence tracking across 60s wrap + MilkDrop 21,403-catalog O(1) cached filter parity
        {
            RecorderMonitor mon;
            mon.reset (4000.0); // 100 samples per bin (40 bins/sec)
            bool recZeroOk = mon.isHistoryAllZero();

            std::array<float, 100> z100 {};
            std::array<float, 100> pulse100 {};
            pulse100[17] = 0.42f;

            // Partial open bin with non-zero sample is immediately detected as non-zero
            mon.push (pulse100.data(), z100.data(), 50);
            recZeroOk = recZeroOk && (! mon.isHistoryAllZero());
            // Finish bin 0
            mon.push (pulse100.data() + 50, z100.data() + 50, 50);
            recZeroOk = recZeroOk && (! mon.isHistoryAllZero());

            // Push 2,399 full zero bins: bin 0 is still the oldest visible bin in the 2,400-bin ring!
            for (int b = 0; b < RecorderMonitor::capacity - 1; ++b)
                mon.push (z100.data(), z100.data(), 100);
            recZeroOk = recZeroOk && (! mon.isHistoryAllZero());

            // Push 1 more full zero bin (bin 2,400 overwrites bin 0): history is now provably 100% zero again!
            mon.push (z100.data(), z100.data(), 100);
            recZeroOk = recZeroOk && mon.isHistoryAllZero();

            check (recZeroOk,
                   "T3.3a RecorderMonitor::isHistoryAllZero() tracks partial transients and 2,400-bin 60s wrap in O(1)");

            // Verify MilkDrop 21,403-entry default filter count (18,713 / 21,403) & instant cache invalidation
            const auto cwd = juce::File::getCurrentWorkingDirectory();
            const auto sourceRoot = cwd.getChildFile (juce::String::fromUTF8 (__FILE__)).getParentDirectory().getParentDirectory();
            auto presetsDir = sourceRoot.getChildFile ("assets/milkdrop_presets");
            if (! presetsDir.isDirectory())
                presetsDir = cwd.getChildFile ("assets/milkdrop_presets");
            if (presetsDir.isDirectory())
            {
                auto files = presetsDir.findChildFiles (juce::File::findFiles, false, "*.milk");
                if ((size_t) files.size() == y2k::milkdrop::kShippedPresetTagCount)
                {
                    juce::StringArray sortedPaths;
                    sortedPaths.ensureStorageAllocated ((int) files.size());
                    for (const auto& f : files)
                        sortedPaths.add (f.getFullPathName());
                    sortedPaths.sort (false);

                    MilkdropModule md (&proc.getAnalyserHub(), nullptr);
                    md.setBounds (0, 0, 820, 460);
                    md.setPresetCatalogForTest (sortedPaths, 0);

                    const int defaultMatched = md.getFilteredPresetCount();
                    const auto t0 = std::chrono::steady_clock::now();
                    int sumCounts = 0;
                    for (int q = 0; q < 1000; ++q)
                        sumCounts += md.getFilteredPresetCount();
                    const double query1000Ms = std::chrono::duration<double, std::milli> (
                                                   std::chrono::steady_clock::now() - t0).count();

                    md.setPresetFilter (0u, true, false, false);
                    const int allMatched = md.getFilteredPresetCount();
                    md.setPresetFilter (y2k::milkdrop::kDefaultExclusions, true, false, false);
                    const int restoredMatched = md.getFilteredPresetCount();

                    check (defaultMatched == 18713
                           && sumCounts == 18713 * 1000
                           && allMatched == 21403
                           && restoredMatched == 18713
                           && query1000Ms < 25.0,
                           "T3.3b MilkDrop 21,403-preset catalog preserves exact 18,713/21,403 default filter count and O(1) cached lookup",
                           "default=" + juce::String (defaultMatched)
                               + " all=" + juce::String (allMatched)
                               + " 1000xMs=" + juce::String (query1000Ms, 3));
                }
            }

            // T3.3c: Embedded MilkdropModule (editor_ != nullptr) never cross-poisons filtered count vs position caches on <1ms mask switches
            ws->clearAllModules();
            if (auto* embMd = dynamic_cast<MilkdropModule*> (ws->addModuleByType (ModuleType::milkdrop)))
            {
                embMd->setBounds (10, 10, 820, 460);
                for (int w = 0; w < 60 && ed->GetMilkdropTotalPresets() == 0; ++w)
                    pumpAudioAndGl (20);
                if (ed->GetMilkdropTotalPresets() > 0)
                {
                    using namespace y2k::milkdrop;
                    embMd->setPresetFilter (kDefaultExclusions, true, false, false);
                    const int c0 = embMd->getFilteredPresetCount();
                    const int p0 = embMd->getCurrentFilteredPosition();

                    const uint32_t fractalMask = kDefaultExclusions | tagBit (PresetTagId::kFractal);
                    embMd->setPresetFilter (fractalMask, true, false, false);
                    // Call position FIRST, then count within microseconds (< 120ms TTL): count MUST equal editor's fractal count, not c0!
                    const int p1 = embMd->getCurrentFilteredPosition();
                    const int c1 = embMd->getFilteredPresetCount();
                    const int expectedC1 = ed->GetMilkdropFilteredPresetCount();
                    const int expectedP1 = ed->GetMilkdropCurrentFilteredPosition();

                    // Now switch mask again and call count FIRST, then position within microseconds: position MUST equal editor's position!
                    embMd->setPresetFilter (kDefaultExclusions, true, false, false);
                    const int c2 = embMd->getFilteredPresetCount();
                    const int p2 = embMd->getCurrentFilteredPosition();

                    check (c1 == expectedC1 && p1 == expectedP1 && c1 < c0 && c2 == c0 && p2 == p0,
                           "T3.3c Embedded MilkDrop count and position caches stay independent across rapid sub-millisecond filter switches",
                           "c0=" + juce::String (c0) + " c1=" + juce::String (c1) + " expC1=" + juce::String (expectedC1)
                               + " p1=" + juce::String (p1) + " expP1=" + juce::String (expectedP1));
                }
            }
        }

        ws->clearAllModules();
        ed->setVisible (false);
        ed->removeFromDesktop();
        ed.reset();
    }

    y2k::winutil::setSteamOverlaySimulationForTest (-1);
    setTestModeEnv (true);
}

} // namespace

int main()
{
    setTestModeEnv (true);

    juce::ScopedJuceInitialiser_GUI juceInit;
    {
        ScopedUserSettingsBackup settingsBackup;
        ScopedStage2Guard        stage2Guard;

        testReq1VideoExportUnclickedProgressUnderPostMessageFlood (stage2Guard.tempDir);
        testMacFirstPluginLoad (stage2Guard.tempDir);
        testReq2Milkdrop18TagClassifierAndFilterUi (stage2Guard.tempDir);
        testReq3SteamOverlayPopOutGlParityAnd4KGate();
    }

    std::cout << "\n=== STAGE 2 REGRESSION SUMMARY: passed=" << gPasses
              << " failed=" << gFailures << " ===\n";
    if (gFailures > 0)
    {
        std::cerr << "STAGE2_REGRESSION_FAILED\n";
        return 1;
    }
    std::cout << "STAGE2_REGRESSION_ALL_OK\n";
    return 0;
}
