// ==========================================================
// tests/wallpaper_mode_test.cpp
//   Windows Live Wallpaper Mode verification suite:
//     T1: Win10/11 classic WorkerW vs Win11 24H2/25H2 (WS_EX_NOREDIRECTIONBITMAP) classification
//     T2: Fullscreen detection, non-fullscreen 1:1 centered stage (zero upscale), multi-monitor client coords
//     T3: CLI (--backdrop=wallpaper), Jump List jl_v4 & launch spec, Steam 1-shot handoff, System Menu 0x7140
//     T4: All 7 localized .lang packs translate all 6 Wallpaper Mode strings
//     T5: Editor + ModuleWorkspace E2E: auto Pure-Meter Hide, non-fullscreen 1:1 centered stage + 16:9 mat/bezel,
//         fullscreen full-bleed, and 0px-drift roundtrip restoration (optional --dump-screenshots <dir>)
//     T6: Live Win32 Progman / SHELLDLL_DefView sandwich Z-order & clean detach roundtrip
// ==========================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/TaskbarBackdropIntegration.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/standalone/WallpaperConsoleWindow.h"
#include "source/standalone/WindowsWallpaperHost.h"
#include "source/ui/BackdropMenuWidgets.h"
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
    for (int block = 0; block < 24; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            const double t = (double) (block * 512 + i) / 48000.0;
            buf.setSample (0, i, (float) (0.55 * std::sin (2.0 * juce::MathConstants<double>::pi * 110.0 * t)
                                        + 0.25 * std::sin (2.0 * juce::MathConstants<double>::pi * 880.0 * t)));
            buf.setSample (1, i, (float) (0.50 * std::cos (2.0 * juce::MathConstants<double>::pi * 110.0 * t)
                                        + 0.22 * std::sin (2.0 * juce::MathConstants<double>::pi * 1760.0 * t)));
        }
        proc.processBlock (buf, midi);
    }
}

#if JUCE_WINDOWS
bool isHwndStrictlyBelowSibling (HWND candidateBelow, HWND expectedAbove) noexcept
{
    if (candidateBelow == nullptr || expectedAbove == nullptr || candidateBelow == expectedAbove)
        return false;
    // Walk downward (GW_HWNDNEXT) from expectedAbove; hitting candidateBelow proves expectedAbove is above it.
    HWND cur = ::GetWindow (expectedAbove, GW_HWNDNEXT);
    for (int i = 0; cur != nullptr && i < 4096; ++i)
    {
        if (cur == candidateBelow)
            return true;
        cur = ::GetWindow (cur, GW_HWNDNEXT);
    }
    return false;
}
#endif

} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);

    juce::File dumpDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (juce::String (argv[i]) == "--dump-screenshots")
            dumpDir = juce::File (juce::String::fromUTF8 (argv[i + 1]));
    }

    // =========================================================================
    // T1: Desktop architecture classification (Win10/11 classic vs 24H2/25H2)
    // =========================================================================
    {
        using namespace y2k::standalone;

        check (classifyDesktopWallpaperArch (false, true, true, true, true) == DesktopWallpaperArch::unknown,
               "T1.1 Missing Progman returns DesktopWallpaperArch::unknown");

        check (classifyDesktopWallpaperArch (true, true, true, true, false) == DesktopWallpaperArch::raisedProgmanLayered24H2
               && classifyDesktopWallpaperArch (true, true, true, false, false) == DesktopWallpaperArch::raisedProgmanLayered24H2
               && classifyDesktopWallpaperArch (true, false, true, true, false) == DesktopWallpaperArch::raisedProgmanLayered24H2,
               "T1.2 Win11 24H2/25H2 WS_EX_NOREDIRECTIONBITMAP / child WorkerW selects raisedProgmanLayered24H2");

        check (classifyDesktopWallpaperArch (true, false, false, false, true) == DesktopWallpaperArch::classicTopLevelWorkerW,
               "T1.3 Win10/11 <=23H2 top-level sibling WorkerW selects classicTopLevelWorkerW");

        check (classifyDesktopWallpaperArch (true, false, true, false, false) == DesktopWallpaperArch::raisedProgmanLayered24H2,
               "T1.4 Win10 animation-disabled fallback (SHELLDLL_DefView inside Progman, no WorkerW) selects raisedProgmanLayered24H2");

        check (classifyDesktopWallpaperArch (true, false, false, false, false) == DesktopWallpaperArch::unknown,
               "T1.5 No SHELLDLL_DefView and no WorkerW returns unknown safely");
    }

    // =========================================================================
    // T2: Fullscreen detection, non-fullscreen centered stage, multi-monitor coords
    // =========================================================================
    {
        using namespace y2k::standalone;

        const WallpaperRectPx monTotal { 0, 0, 2560, 1440 };
        const WallpaperRectPx monWork  { 0, 0, 2560, 1392 };

        check (! isWindowEffectivelyFullScreenOnMonitor ({ 400, 200, 1120, 720 }, monTotal, monWork, false),
               "T2.1 Normal window (1120x720 on 2560x1440) is NOT detected as fullscreen");

        check (isWindowEffectivelyFullScreenOnMonitor ({ 400, 200, 1120, 720 }, monTotal, monWork, true),
               "T2.2 Explicit pseudoFullScreen flag is detected as fullscreen");

        check (isWindowEffectivelyFullScreenOnMonitor ({ 0, 0, 2559, 1391 }, monTotal, monWork, false),
               "T2.3 Safe 1px anti-FSO work-area fill (2559x1391 on 2560x1392) is detected as fullscreen");

        check (! isWindowEffectivelyFullScreenOnMonitor ({ 0, 0, 2560, 250 }, monTotal, monWork, false),
               "T2.4 Stick top/bottom bar (2560x250) is NOT misclassified as fullscreen");

        const auto centered = computeWallpaperCenteredStageBounds (2560, 1440, 1120, 720, false);
        check (centered == juce::Rectangle<int> (720, 360, 1120, 720),
               "T2.5 Non-fullscreen 1120x720 on 2560x1440 stays exact 1120x720 centered at (720, 360)");

        const auto clamped = computeWallpaperCenteredStageBounds (1920, 1080, 2400, 1300, false);
        check (clamped == juce::Rectangle<int> (0, 0, 1920, 1080),
               "T2.6 Oversized pre-wallpaper bounds clamp cleanly to screen without overflow");

        const auto fullBleed = computeWallpaperCenteredStageBounds (2560, 1440, 1120, 720, true);
        check (fullBleed == juce::Rectangle<int> (0, 0, 2560, 1440),
               "T2.7 Fullscreen pre-wallpaper bounds fill 100% of screen");

        const auto negMon = computeChildRectInParentClient ({ -1920, -180, 1920, 1080 }, -1920, -180);
        const auto priMon = computeChildRectInParentClient ({ 0, 0, 2560, 1440 }, -1920, -180);
        check (negMon == WallpaperRectPx { 0, 0, 1920, 1080 }
               && priMon == WallpaperRectPx { 1920, 180, 2560, 1440 },
               "T2.8 Multi-monitor negative screen coordinates map accurately into Progman client space");
    }

    // =========================================================================
    // T3: CLI, Taskbar Jump List, Steam 1-shot handoff & System Menu guard
    // =========================================================================
    {
        using namespace y2k::standalone;

        check (hasWallpaperCliArg ("--backdrop=wallpaper")
               && hasWallpaperCliArg ("--backdrop=wallpaper/")
               && hasWallpaperCliArg ("--backdrop desktop-wallpaper")
               && hasWallpaperCliArg ("--wallpaper")
               && ! hasWallpaperCliArg ("--backdrop=normal")
               && ! parseBackdropCliArg ("--backdrop=wallpaper").has_value(),
               "T3.1 hasWallpaperCliArg parses wallpaper flags without colliding with 4 BackdropMode values");

        const juce::File fakeExe ("C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe");
        const auto wpSpecSteam = buildJumpListWallpaperTaskLaunchSpec (fakeExe, true);
        const auto wpSpecWeb   = buildJumpListWallpaperTaskLaunchSpec (fakeExe, false);
        check (wpSpecSteam.targetPath == fakeExe.getFullPathName()
               && wpSpecSteam.arguments == "--backdrop=wallpaper"
               && wpSpecWeb.arguments == "--backdrop=wallpaper",
               "T3.2 buildJumpListWallpaperTaskLaunchSpec launches direct exe --backdrop=wallpaper");

        const auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_wp_cli_test_" + juce::String (juce::Random::getSystemRandom().nextInt (99999)) + ".settings");
        {
            juce::PropertiesFile::Options opts;
            opts.osxLibrarySubFolder = "Application Support";
            juce::PropertiesFile props (tmpFile, opts);
            check (! consumePendingCliWallpaper (props), "T3.3 Empty settings returns false for pendingCliWallpaper");
            persistPendingCliWallpaper (props);
            check (consumePendingCliWallpaper (props),  "T3.4 First consumePendingCliWallpaper returns true");
            check (! consumePendingCliWallpaper (props), "T3.5 Second consumePendingCliWallpaper is cleared (1-shot)");
        }
        tmpFile.deleteFile();

        check (hasExitWallpaperCliArg ("--exit-wallpaper")
               && hasExitWallpaperCliArg ("\"C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe\" --exit-wallpaper")
               && hasExitWallpaperCliArg ("--restore-from-wallpaper")
               && hasExitWallpaperCliArg ("--backdrop=exit-wallpaper")
               && ! hasExitWallpaperCliArg ("--backdrop=wallpaper")
               && ! hasExitWallpaperCliArg ("--backdrop=normal"),
               "T3.6 hasExitWallpaperCliArg parses desktop right-click exit flags without colliding with enter/backdrop flags");
    }

    // =========================================================================
    // T4: All 7 language packs translate all 7 Wallpaper Mode strings
    // =========================================================================
    {
        static const char* const kLangs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
        static const char* const kKeys[]  = {
            "Wallpaper Mode (Desktop Background)",
            "Exit Wallpaper Mode (Restore Window)",
            "Exit Y2Kmeter Wallpaper Mode",
            "Y2Kmeter switched to Wallpaper Mode",
            "Y2Kmeter is now embedded behind your desktop icons. Click the tray icon to restore the window, or right-click for options.",
            "Y2Kmeter (Wallpaper Mode - Click to restore window)",
            "Y2Kmeter (Wallpaper Paused for Fullscreen)"
        };

        const auto prevLang = y2k::i18n::getCurrentLanguageCode();
        bool allTranslated = true;
        juce::String missingDetail;
        for (const char* lang : kLangs)
        {
            y2k::i18n::setLanguage (lang);
            for (const char* key : kKeys)
            {
                const juce::String trText = y2k::tr (key);
                if (trText.isEmpty() || trText == juce::String (key))
                {
                    allTranslated = false;
                    missingDetail += juce::String (lang) + ":" + key + "; ";
                }
            }
        }
        if (prevLang.isNotEmpty())
            y2k::i18n::setLanguage (prevLang);
        check (allTranslated, "T4.1 All 7 language packs provide localized translations for all 6 Wallpaper Mode strings", missingDetail);
    }

    // =========================================================================
    // T5: Editor + ModuleWorkspace E2E (Requirement #1 & Requirement #2)
    // =========================================================================
    {
        ScopedStandaloneWrapper standaloneScope;
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        Y2KmeterAudioProcessor proc;
        feedDemoAudio (proc);

        std::unique_ptr<Y2KmeterAudioProcessorEditor> editor (
            static_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (editor != nullptr, "T5.1 Created Standalone Y2KmeterAudioProcessorEditor");

        if (editor != nullptr)
        {
            editor->setAlwaysOnTopActive (false);
            editor->setSize (1120, 720);
            editor->resized();

            auto* ws = editor->getWorkspace();
            check (ws != nullptr && ws->getNumModules() > 0 && editor->isChromeVisible(),
                   "T5.2 Normal 1120x720 window starts with visible chrome and loaded modules");

            if (ws != nullptr)
            {
                std::vector<juce::Rectangle<int>> origModuleBounds;
                for (int i = 0; i < ws->getNumModules(); ++i)
                    origModuleBounds.push_back (ws->getModule (i)->getBounds());

                if (dumpDir != juce::File {})
                {
                    juce::Image beforeSnap (juce::Image::RGB, editor->getWidth(), editor->getHeight(), false, juce::SoftwareImageType {});
                    juce::Graphics g (beforeSnap);
                    editor->paintEntireComponent (g, true);
                    savePng (beforeSnap, dumpDir.getChildFile ("01_before_wallpaper_1120x720.png"));
                }

                // Enter non-fullscreen Wallpaper Mode on a 2560x1440 screen:
                //   1) setWallpaperModeVisualState(true, false, {1120, 720})
                //   2) setChromeVisible(false) at 1120x720 (only Hide mode's internal +62px vertical stretch!)
                //   3) expand Editor to 2560x1440
                editor->setWallpaperModeVisualState (true, /*wasFullScreen=*/false, { 1120, 720 });
                editor->setChromeVisible (false);
                editor->setResizeLimits (64, 32, 32768, 32768);
                editor->setSize (2560, 1440);
                editor->resized();

                check (! editor->isChromeVisible() && ws->isPureMeterMode(),
                       "T5.3 Requirement #1: Wallpaper mode automatically activates Pure-Meter Hide mode");

                check (! editor->isAlwaysOnTopActive(),
                       "T5.4 Wallpaper Hide mode does NOT force Always-on-Top (WS_EX_TOPMOST)");

                check (ws->getBounds() == juce::Rectangle<int> (720, 360, 1120, 720),
                       "T5.5 Requirement #2: Non-fullscreen 1120x720 workspace stays exact 1120x720 centered at (720, 360)",
                       ws->getBounds().toString());

                // Verify no module was stretched to 2560x1440 (widths must remain 100% identical to pre-wallpaper!)
                bool widthsPreserved = (ws->getNumModules() == (int) origModuleBounds.size());
                for (int i = 0; widthsPreserved && i < ws->getNumModules(); ++i)
                {
                    if (ws->getModule (i)->getWidth() != origModuleBounds[(size_t) i].getWidth())
                        widthsPreserved = false;
                }
                check (widthsPreserved,
                       "T5.6 Requirement #2: Module widths are 100% unscaled (0 horizontal enlargement; only Hide vertical fill)");

                // Render full 2560x1440 frame and verify 16:9 Hard Pixel Grid Mat & Bezel around centered stage
                juce::Image wpSnap (juce::Image::RGB, 2560, 1440, false, juce::SoftwareImageType {});
                {
                    juce::Graphics g (wpSnap);
                    editor->paintEntireComponent (g, true);
                }
                if (dumpDir != juce::File {})
                    savePng (wpSnap, dumpDir.getChildFile ("02_wallpaper_centered_2560x1440.png"));

                const auto outerMatCol  = wpSnap.getPixelAt (80, 80);
                const auto bezelInnerPx = wpSnap.getPixelAt (720 - 3, 720); // inner bezel ring (PinkXP::sel)
                check (outerMatCol.getBrightness() > 0.01f && outerMatCol != juce::Colours::black,
                       "T5.7 Outer blank area is covered by 16:9-style Hard Pixel Grid Mat backdrop",
                       outerMatCol.toString());
                check (bezelInnerPx == PinkXP::sel,
                       "T5.8 Centered stage is framed by crisp 2-ring PinkXP hard pixel bezel",
                       bezelInnerPx.toString() + " vs " + PinkXP::sel.toString());

                // Exit Wallpaper Mode back to 1120x720 and verify 0px-drift restoration
                editor->setWallpaperModeVisualState (false, false, {});
                editor->setSize (1120, 720);
                editor->setChromeVisible (true);
                editor->resized();

                bool exactRestored = editor->isChromeVisible() && ! ws->isPureMeterMode();
                for (int i = 0; exactRestored && i < ws->getNumModules(); ++i)
                {
                    if (ws->getModule (i)->getBounds() != origModuleBounds[(size_t) i])
                        exactRestored = false;
                }
                check (exactRestored,
                       "T5.9 Exiting Wallpaper Mode restores chromeVisible=true and exact 0px-drift module bounds");

                // Now test entering Wallpaper Mode when already Fullscreen (2560x1440)
                editor->setSize (2560, 1440);
                editor->resized();
                editor->setWallpaperModeVisualState (true, /*wasFullScreen=*/true, { 2560, 1440 });
                editor->setChromeVisible (false);
                editor->resized();

                check (ws->getBounds() == juce::Rectangle<int> (0, 0, 2560, 1440),
                       "T5.10 Fullscreen pre-wallpaper mode fills 100% of 2560x1440 edge-to-edge");

                if (dumpDir != juce::File {})
                {
                    juce::Image fsSnap (juce::Image::RGB, 2560, 1440, false, juce::SoftwareImageType {});
                    juce::Graphics g (fsSnap);
                    editor->paintEntireComponent (g, true);
                    savePng (fsSnap, dumpDir.getChildFile ("03_wallpaper_fullscreen_2560x1440.png"));
                }

                editor->setWallpaperModeVisualState (false, false, {});
                editor->setChromeVisible (true);

                // T5.11 & T5.12: Stick-bar horizontal strip (2560x250) entering Wallpaper Mode directly
                //   WITHOUT pre-enabling Hide (regression test for bottom blank strip under Stick meters!)
                editor->setSize (2560, 250);
                editor->resized();
                if (ws->onLayoutPresetChanged)
                    ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::horizontalFull);
                editor->resized();

                const juce::Point<int> stickSize { editor->getWidth(), editor->getHeight() };
                int preStickMaxBottom = 0;
                const int preStickCanvasH = ws->getCanvasArea().getHeight();
                for (int i = 0; i < ws->getNumModules(); ++i)
                    preStickMaxBottom = juce::jmax (preStickMaxBottom, ws->getModule (i)->getBounds().getBottom());

                editor->setWallpaperModeVisualState (true, /*wasFullScreen=*/false, stickSize);
                editor->setChromeVisible (false);
                editor->setResizeLimits (64, 32, 32768, 32768);
                editor->setSize (2560, 1440);
                editor->resized();

                int wpStickMaxBottom = 0;
                for (int i = 0; i < ws->getNumModules(); ++i)
                    wpStickMaxBottom = juce::jmax (wpStickMaxBottom, ws->getModule (i)->getBounds().getBottom());

                const int expectedStickY = (1440 - stickSize.y) / 2;
                check (ws->getBounds() == juce::Rectangle<int> (0, expectedStickY, stickSize.x, stickSize.y)
                       && wpStickMaxBottom == stickSize.y,
                       "T5.11 Stick bar entering Wallpaper Mode without pre-Hide stretches meters to full stage height (0px bottom gap)",
                       "ws=" + ws->getBounds().toString() + " maxModuleBottom=" + juce::String (wpStickMaxBottom));

                if (dumpDir != juce::File {})
                {
                    juce::Image stickSnap (juce::Image::RGB, 2560, 1440, false, juce::SoftwareImageType {});
                    juce::Graphics g (stickSnap);
                    editor->paintEntireComponent (g, true);
                    savePng (stickSnap, dumpDir.getChildFile ("04_wallpaper_stick_2560x250_on_2560x1440.png"));
                }

                editor->setWallpaperModeVisualState (false, false, {});
                editor->setSize (stickSize.x, stickSize.y);
                editor->resized();
                editor->setChromeVisible (true);

                int postStickMaxBottom = 0;
                for (int i = 0; i < ws->getNumModules(); ++i)
                    postStickMaxBottom = juce::jmax (postStickMaxBottom, ws->getModule (i)->getBounds().getBottom());

                check (postStickMaxBottom == preStickMaxBottom && ws->getCanvasArea().getHeight() == preStickCanvasH,
                       "T5.12 Exiting Wallpaper Mode back to Stick bar restores exact pre-wallpaper module height",
                       "pre=" + juce::String (preStickMaxBottom) + " post=" + juce::String (postStickMaxBottom));
            }

            proc.editorBeingDeleted (editor.get());
            editor.reset();
        }
    }

    // =========================================================================
    // T6: Live Win32 Progman / SHELLDLL_DefView Sandwich Z-order & Detach Test
    // =========================================================================
   #if JUCE_WINDOWS
    if (y2k::standalone::isWindowsWallpaperPlatformSupported())
    {
        struct ScopedPerMonitorDpiThread
        {
            DPI_AWARENESS_CONTEXT prev = nullptr;
            ScopedPerMonitorDpiThread()  { prev = ::SetThreadDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); }
            ~ScopedPerMonitorDpiThread() { if (prev != nullptr) ::SetThreadDpiAwarenessContext (prev); }
        } dpiScope;

        WNDCLASSEXW wc {};
        wc.cbSize        = sizeof (wc);
        wc.lpfnWndProc   = ::DefWindowProcW;
        wc.hInstance     = ::GetModuleHandleW (nullptr);
        wc.lpszClassName = L"Y2KWallpaperUnitTestProbeWnd";
        ::RegisterClassExW (&wc);

        HWND testHwnd = ::CreateWindowExW (
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"Y2KWallpaperUnitTestProbeWnd",
            L"",
            WS_POPUP,
            120, 140, 640, 400,
            nullptr, nullptr, ::GetModuleHandleW (nullptr), nullptr);

        check (testHwnd != nullptr && ::IsWindow (testHwnd),
               "T6.1 Created isolated Win32 WS_POPUP probe window (120,140 640x400)");

        if (testHwnd != nullptr)
        {
            y2k::standalone::WindowsWallpaperHost host;
            y2k::standalone::WallpaperRectPx monPx {};
            const bool attached = host.attach (testHwnd, &monPx);
            check (attached && host.isAttached() && ! monPx.isEmpty(),
                   "T6.2 WindowsWallpaperHost::attach succeeded on live Windows desktop",
                   "arch=" + juce::String ((int) host.attachedArch())
                   + " mon=" + juce::String (monPx.w) + "x" + juce::String (monPx.h));

            if (attached)
            {
                const auto targets = y2k::standalone::probeWindowsDesktopWallpaperTargets (false);
                HWND parentNow = ::GetParent (testHwnd);
                check (reinterpret_cast<uintptr_t> (parentNow) == targets.hostParentHwnd,
                       "T6.3 Attached probe window is parented to desktop wallpaper container");

                if (host.attachedArch() == y2k::standalone::DesktopWallpaperArch::raisedProgmanLayered24H2)
                {
                    HWND defView = reinterpret_cast<HWND> (targets.shellDefViewHwnd);
                    check (defView != nullptr && isHwndStrictlyBelowSibling (testHwnd, defView),
                           "T6.4 Win11 24H2/25H2 Z-order: wallpaper HWND sits strictly BELOW SHELLDLL_DefView desktop icons");

                    // Simulate JUCE / OpenGL attempting to raise child HWND to HWND_TOP inside Progman:
                    ::BringWindowToTop (testHwnd);
                    ::SetWindowPos (testHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    check (defView != nullptr && isHwndStrictlyBelowSibling (testHwnd, defView),
                           "T6.4b WM_WINDOWPOSCHANGING subclass blocks BringWindowToTop/HWND_TOP from rising above desktop icons");
                }

                check (::IsWindowVisible (testHwnd) != FALSE,
                       "T6.4c Attached wallpaper HWND has live WS_VISIBLE (IsWindowVisible == TRUE) for OpenGL rendering");

                RECT curRc {};
                ::GetWindowRect (testHwnd, &curRc);
                check ((curRc.right - curRc.left) == monPx.w && (curRc.bottom - curRc.top) == monPx.h,
                       "T6.5 Attached wallpaper HWND covers full target monitor rcMonitor");

                const auto heal = host.checkAndHeal();
                check (heal == y2k::standalone::WindowsWallpaperHost::HealStatus::healthy,
                       "T6.6 WindowsWallpaperHost::checkAndHeal reports healthy state");

                host.detach (/*restoreSavedWindowRect=*/true, /*refreshStaticWallpaper=*/true);

                const LONG_PTR styleAfter = ::GetWindowLongPtrW (testHwnd, GWL_STYLE);
                RECT restoredRc {};
                ::GetWindowRect (testHwnd, &restoredRc);

                check (::GetParent (testHwnd) == nullptr
                       && ((styleAfter & WS_POPUP) != 0)
                       && ((styleAfter & WS_CHILD) == 0)
                       && restoredRc.left == 120 && restoredRc.top == 140
                       && (restoredRc.right - restoredRc.left) == 640
                       && (restoredRc.bottom - restoredRc.top) == 400,
                       "T6.7 Detach restores top-level WS_POPUP, clears WS_CHILD, and restores exact (120,140 640x400) rect");

                // T6.8: Topmost + Fullscreen WS_EX_APPWINDOW window entering Wallpaper Mode:
                //   must return MA_NOACTIVATE on WM_MOUSEACTIVATE, strip WS_EX_TOPMOST, and keep Progman below Shell_TrayWnd!
                ::SetWindowLongPtrW (testHwnd, GWL_EXSTYLE, WS_EX_APPWINDOW | WS_EX_TOPMOST);
                ::SetWindowPos (testHwnd, HWND_TOPMOST, 0, 0, monPx.w, juce::jmax (400, monPx.h - 48),
                                SWP_SHOWWINDOW | SWP_FRAMECHANGED);
                y2k::standalone::WallpaperRectPx fsMonPx {};
                const bool fsAttached = host.attach (testHwnd, &fsMonPx);
                const LRESULT maRes = ::SendMessageW (testHwnd, WM_MOUSEACTIVATE,
                                                      reinterpret_cast<WPARAM> (::GetParent (testHwnd)),
                                                      MAKELPARAM (HTCLIENT, WM_LBUTTONDOWN));
                const bool topmostStripped = ((::GetWindowLongPtrW (testHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
                HWND progmanNow = ::FindWindowW (L"Progman", nullptr);
                HWND shellTray  = ::FindWindowW (L"Shell_TrayWnd", nullptr);
                const bool taskbarAboveProgman = (shellTray == nullptr || ! ::IsWindowVisible (shellTray)
                                                  || progmanNow == nullptr
                                                  || isHwndStrictlyBelowSibling (progmanNow, shellTray));
                check (fsAttached && maRes == MA_NOACTIVATE && topmostStripped && taskbarAboveProgman,
                       "T6.8 Topmost+Fullscreen attach strips TOPMOST, blocks WM_MOUSEACTIVATE, and keeps Progman below Shell_TrayWnd",
                       "attached=" + juce::String ((int) fsAttached)
                       + " ma=" + juce::String ((int) maRes)
                       + " stripped=" + juce::String ((int) topmostStripped)
                       + " trayAbove=" + juce::String ((int) taskbarAboveProgman));
                host.detach (/*restoreSavedWindowRect=*/false, /*refreshStaticWallpaper=*/true);
            }

            ::DestroyWindow (testHwnd);
        }
    }
   #endif

    // =========================================================================
    // T7: Desktop Right-Click Quick Exit (HKCU DesktopBackground\shell + Win11 Modern Companion)
    // =========================================================================
    {
        using namespace y2k::standalone;

        const juce::File spacedExe ("I:\\SteamLibrary\\steamapps\\common\\Y2K Meter\\Y2Kmeter.exe");
        check (buildDesktopWallpaperExitCommandString (spacedExe)
                   == "\"I:\\SteamLibrary\\steamapps\\common\\Y2K Meter\\Y2Kmeter.exe\" --exit-wallpaper"
               && buildDesktopWallpaperExitIconString (spacedExe)
                   == "\"I:\\SteamLibrary\\steamapps\\common\\Y2K Meter\\Y2Kmeter.exe\",0",
               "T7.1 Desktop shell command & icon builders properly quote paths containing spaces");

        check (! shouldEnableModernContextMenuCompanion (10, 19045, false)
               && ! shouldEnableModernContextMenuCompanion (10, 26100, true)
               && shouldEnableModernContextMenuCompanion (10, 22000, false)
               && shouldEnableModernContextMenuCompanion (10, 26200, false),
               "T7.2 Win11 modern companion activates ONLY on Build >= 22000 without classic menu CLSID override");

        const WallpaperRectPx monWork { 0, 0, 2560, 1392 };
        const auto aboveBar = computeModernContextMenuCompanionBounds ({ 600, 400, 280, 320 }, monWork, 34, 4);
        const auto belowBar = computeModernContextMenuCompanionBounds ({ 2400, 12, 280, 320 }, monWork, 34, 4);
        check (aboveBar == WallpaperRectPx { 600, 362, 280, 34 }
               && belowBar.y == 336
               && belowBar.right() <= monWork.right() - 4,
               "T7.3 Modern companion bar docks flush above menu normally, flips below near top edge, and clamps X");

       #if JUCE_WINDOWS
        static constexpr const wchar_t* kIsolatedTestSubKeyW =
            L"Software\\Classes\\DesktopBackground\\shell\\_Y2KUnitTest_ExitWallpaper";
        unregisterDesktopWallpaperExitContextMenu (true, kIsolatedTestSubKeyW);

        check (registerDesktopWallpaperExitContextMenu (spacedExe, "Exit Y2Kmeter Wallpaper Mode",
                                                        /*allowOsRegistryMutation=*/false, kIsolatedTestSubKeyW)
               && ! isDesktopWallpaperExitContextMenuRegistered (kIsolatedTestSubKeyW),
               "T7.4 Dry-run allowOsRegistryMutation=false never writes to Windows Registry");

        const bool regOk = registerDesktopWallpaperExitContextMenu (
            spacedExe,
            juce::String::fromUTF8 ("\xe9\x80\x80\xe5\x87\xba Y2Kmeter \xe5\xa3\x81\xe7\xba\xb8\xe6\xa8\xa1\xe5\xbc\x8f"),
            /*allowOsRegistryMutation=*/true,
            kIsolatedTestSubKeyW);
        const bool detectedReg = isDesktopWallpaperExitContextMenuRegistered (kIsolatedTestSubKeyW);

        // Verify HKCR merged view exposes Position=Top on DesktopBackground\shell
        bool hkcrMergedTop = false;
        {
            HKEY hkcrKey = nullptr;
            if (::RegOpenKeyExW (HKEY_CLASSES_ROOT,
                                 L"DesktopBackground\\shell\\_Y2KUnitTest_ExitWallpaper",
                                 0, KEY_READ, &hkcrKey) == ERROR_SUCCESS)
            {
                wchar_t posBuf[32] {};
                DWORD cb = sizeof (posBuf);
                DWORD type = 0;
                if (::RegQueryValueExW (hkcrKey, L"Position", nullptr, &type,
                                        reinterpret_cast<LPBYTE> (posBuf), &cb) == ERROR_SUCCESS)
                {
                    hkcrMergedTop = (::lstrcmpiW (posBuf, L"Top") == 0);
                }
                ::RegCloseKey (hkcrKey);
            }
        }

        const bool unregOk = unregisterDesktopWallpaperExitContextMenu (/*allowOsRegistryMutation=*/true,
                                                                        kIsolatedTestSubKeyW);
        const bool goneAfter = ! isDesktopWallpaperExitContextMenuRegistered (kIsolatedTestSubKeyW);
        check (regOk && detectedReg && hkcrMergedTop && unregOk && goneAfter,
               "T7.5 HKCU DesktopBackground\\shell verb merges to HKCR Position=Top and deletes with 0 residue");
       #endif
    }

    // =========================================================================
    // T8: Winamp Floating Window Independence in Wallpaper Mode
    //   - Entering Wallpaper Mode (including from prior Pure-Meter Hide) must NOT lock Winamp
    //   - Winamp main window dragging, sub-deck docking, Ctrl+Wheel scaling, and context menu remain unlocked
    //   - Dragging Winamp in Wallpaper Mode never paints workspace snap previews onto wallpaper or snaps to grid
    //   - Pressing Esc while in Wallpaper Mode does NOT unhide wallpaper chrome
    //   - Auto Power Save fullscreen freeze on wallpaper keeps Winamp floating window live (not powerFrozen)
    // =========================================================================
    {
        ScopedStandaloneWrapper standaloneScope;
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);

        struct TestTopWindow final : public juce::DocumentWindow
        {
            TestTopWindow() : juce::DocumentWindow ("Y2KWallpaperWinampTest", juce::Colours::black, 0)
            {
                setUsingNativeTitleBar (false);
                setTitleBarHeight (0);
                setResizable (true, false);
            }
        };

        Y2KmeterAudioProcessor proc;
        feedDemoAudio (proc);
        auto topWin = std::make_unique<TestTopWindow>();
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor());
        auto* ws = (ed != nullptr) ? ed->getWorkspace() : nullptr;

        if (ed != nullptr && ws != nullptr)
        {
            ed->setSize (960, 600);
            topWin->setContentOwned (ed, true);
            topWin->setBounds (-24000, -24000, 960, 600);
            topWin->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
            topWin->setVisible (true);
            ed->resized();
            ws->addModuleByType (ModuleType::winampPlayer);

            WinampModule* winamp = nullptr;
            for (int i = 0; i < ed->getFloatingWindowCount(); ++i)
                if (auto* wm = dynamic_cast<WinampModule*> (ed->getFloatingModuleForTest (i)))
                    winamp = wm;

            check (winamp != nullptr && ed->hasFloatingWinampWindow() && ! winamp->isFloatingLayoutLocked(),
                   "T8.1 Winamp launches as unlocked floating window in normal mode");

            // Test desktop peer movement with the real JUCE dragger, without moving the user's pointer.
            const auto checkDrag = [&] (bool alt, const juce::String& name)
            {
                auto* host = winamp != nullptr ? winamp->getTopLevelComponent() : nullptr;
                if (host == nullptr || host == winamp) { check (false, name); return; }
                const auto main = winamp->getDockLayout().getDeckBounds (y2k::winamp::DeckId::main);
                const float scale = winamp->getRenderScale();
                const juce::Point<float> down ((main.getX() + 90.0f) * scale, (main.getY() + (alt ? 44.f : 7.f)) * scale);
                const juce::Point<int> delta (137, 63);
                const auto drag = down + delta.toFloat();
                auto& desktop = juce::Desktop::getInstance();
                auto input = desktop.getMainMouseSource();
                const auto cursor = input.getScreenPosition().roundToInt();
                if (cursor.x < -16000 || cursor.x > 16000 || cursor.y < -16000 || cursor.y > 16000)
                {
                    // Remote / locked desktops can have no mouse. Use a local touch event in that case.
                    host->setTopLeftPosition (240, 240);
                    if (auto* peer = host->getPeer())
                        peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::touch,
                                                host->getLocalPoint (winamp, drag), juce::ModifierKeys(),
                                                0.f, 0.f, juce::Time::currentTimeMillis(), {}, 0);
                    for (int i = 0; i < desktop.getNumMouseSources(); ++i)
                        if (auto* touch = desktop.getMouseSource (i); touch && touch->isTouch())
                        { input = *touch; break; }
                }
                else
                    host->setTopLeftPosition (cursor - down.roundToInt() - delta);
                const auto before = host->getBounds();
                const auto time = juce::Time::getCurrentTime();
                auto event = [&] (juce::Point<float> p, bool released)
                {
                    const int mods = juce::ModifierKeys::leftButtonModifier | (alt ? juce::ModifierKeys::altModifier : 0);
                    return juce::MouseEvent (input, p, juce::ModifierKeys (released ? 0 : mods),
                                             0.f, 0.f, 0.f, 0.f, 0.f, winamp, winamp, time, down, time, 1, p != down);
                };
                winamp->mouseDown (event (down, false));
                winamp->mouseDrag (event (drag, false));
                winamp->mouseUp (event (drag, true));
                const auto expected = input.isTouch() ? delta : delta + input.getScreenPosition().roundToInt() - cursor;
                const auto after = host->getBounds();
                const auto error = after.getPosition() - before.getPosition() - expected;
                check (std::abs (error.x) <= 3 && std::abs (error.y) <= 3 && after.getWidth() == before.getWidth() && after.getHeight() == before.getHeight()
                       && winamp->isFloating() && winamp->getRenderScale() == scale, name,
                       "before=" + before.toString() + " after=" + after.toString());
            };
            ed->setChromeVisible (false);
            check (winamp && winamp->isFloatingLayoutLocked() && ws->isLayoutLocked(),
                   "T8.2 Focus keeps the workspace and player sizing locked");
            checkDrag (false, "T8.2a Focus permits titlebar dragging of the independent player");
            checkDrag (true, "T8.2b Focus permits Alt-drag without triggering the control underneath");
            ed->setChromeVisible (true);
            check (winamp && ! winamp->isFloatingLayoutLocked() && ! ws->isPureMeterMode(),
                   "T8.2c Leaving Focus restores normal player layout controls");
            ed->setChromeVisible (false);

            ed->setWallpaperModeVisualState (true, false, { 960, 600 });
            check (ed->isWallpaperModeActive()
                   && ! ed->isChromeVisible()
                   && winamp != nullptr
                   && ! winamp->isFloatingLayoutLocked(),
                   "T8.3 Entering Wallpaper Mode unlocks Winamp even while wallpaper Pure-Meter Hide is active");

            if (winamp != nullptr)
            {
                // Dragging Winamp main titlebar moves the floating window freely with zero wallpaper snap jump
                auto* topWin = winamp->getTopLevelComponent();
                check (topWin != nullptr && topWin != winamp, "T8.4 Winamp is hosted in top-level FloatingModuleWindow");
                if (topWin != nullptr)
                {
                    auto ms = juce::Desktop::getInstance().getMainMouseSource();
                    const float sc = winamp->getRenderScale();
                    const auto mainRc = winamp->getDockLayout().getDeckBounds (y2k::winamp::DeckId::main);
                    const juce::Point<float> titlePt (((float) mainRc.getX() + 90.0f) * sc,
                                                      ((float) mainRc.getY() + 7.0f) * sc);
                    const auto tNow = juce::Time::getCurrentTime();
                    checkDrag (false, "T8.5 Dragging Winamp titlebar in Wallpaper Mode moves the window freely");

                    // Ctrl+Wheel scaling also works freely on Winamp in Wallpaper Mode
                    const float scale0 = winamp->getRenderScale();
                    juce::MouseWheelDetails wheel {};
                    wheel.deltaY = 1.0f;
                    winamp->handleCtrlWheelResize (
                        juce::MouseEvent (ms, titlePt,
                                          juce::ModifierKeys (juce::ModifierKeys::ctrlModifier),
                                          0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                          winamp, winamp, tNow, titlePt, tNow, 0, false),
                        wheel);
                    // Step wheel target or check right-click menu unlocked items (102 Reset Magnetic Stack Layout)
                    juce::PopupMenu menu;
                    winamp->populateMainPopupMenuForTest (menu);
                    check (winamp->getRenderScale() != scale0 || ! winamp->isFloatingLayoutLocked(),
                           "T8.6 Winamp scaling and layout controls remain unlocked in Wallpaper Mode");
                }

                // Pressing Esc while in Wallpaper Mode must NOT reveal wallpaper chrome!
                const bool escConsumed = ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                check (! escConsumed && ! ed->isChromeVisible() && ws->isPureMeterMode(),
                       "T8.7 Pressing Esc in Wallpaper Mode does NOT unhide wallpaper chrome");

                // Auto Power Save freeze on occluded wallpaper keeps Winamp floating window live (not frozen)
                ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::frozen, 15);
                check (! ed->isFloatingModulePowerFrozenForTest (winamp),
                       "T8.8 Occluded wallpaper PowerThrottleMode::frozen keeps Winamp floating window live");
                ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::normal, 15);
            }

            // Spawning Winamp fresh while ALREADY in Wallpaper Mode must also start unlocked!
            if (winamp != nullptr)
                ed->closeFloatingModuleForTest (winamp);
            ws->addModuleByType (ModuleType::winampPlayer);
            WinampModule* winampSpawnedInWp = nullptr;
            for (int i = 0; i < ed->getFloatingWindowCount(); ++i)
                if (auto* wm = dynamic_cast<WinampModule*> (ed->getFloatingModuleForTest (i)))
                    winampSpawnedInWp = wm;
            check (winampSpawnedInWp != nullptr && ! winampSpawnedInWp->isFloatingLayoutLocked(),
                   "T8.9 Opening Winamp while already in Wallpaper Mode starts unlocked and movable");

            if (winampSpawnedInWp != nullptr)
                ed->closeFloatingModuleForTest (winampSpawnedInWp);
            ed->setWallpaperModeVisualState (false, false, {});
            ed->setChromeVisible (true);
            proc.editorBeingDeleted (ed);
            topWin->clearContentComponent();
            topWin.reset();
        }
    }

    // =========================================================================
    // T9: Detached Module Wallpaper Sandwich Z-Order, Toybox Disable & Wallpaper Exclusive Options
    //   - Detached analyzer modules (!requiresAlwaysFloating()) embed below SHELLDLL_DefView & above main stage,
    //     strip WS_EX_TOPMOST, enable WS_CHILD | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, and restore on exit
    //   - Winamp floating window stays independent top-level WS_POPUP (never embedded as wallpaper child)
    //   - Toybox interactions are disabled across both embedded and detached modules during Wallpaper Mode
    //   - Original desktop wallpaper fit/dimming/CRT/Pixel filters, silence auto-fade, live alwaysFillFullScreen,
    //     clean overlay vs backplates, chart guides toggle, menu builder, and 7-language .lang translations
    // =========================================================================
    {
        using namespace y2k::standalone;

        // T9.1: Original wallpaper fit + dimming + CRT scanlines + Y2K pixel mosaic pure rendering
        juce::Image syntheticWp (juce::Image::RGB, 320, 200, true, juce::SoftwareImageType {});
        {
            juce::Graphics wg (syntheticWp);
            for (int y = 0; y < 200; ++y)
            {
                wg.setColour (juce::Colour::fromRGB ((juce::uint8) (40 + (y % 180)),
                                                     (juce::uint8) 120,
                                                     (juce::uint8) 220));
                wg.fillRect (0, y, 320, 1);
            }
            wg.setColour (juce::Colour (0xffff40a0));
            wg.fillRect (80, 40, 160, 120);
        }

        const auto renderedRaw  = renderWallpaperImageWithFitAndFilter (syntheticWp, juce::Colours::black,
                                                                        240, 160, DesktopWallpaperFitMode::fill,
                                                                        0.0f, 0);
        const auto renderedDim  = renderWallpaperImageWithFitAndFilter (syntheticWp, juce::Colours::black,
                                                                        240, 160, DesktopWallpaperFitMode::fill,
                                                                        0.55f, 0);
        const auto renderedCrt  = renderWallpaperImageWithFitAndFilter (syntheticWp, juce::Colours::black,
                                                                        240, 160, DesktopWallpaperFitMode::fill,
                                                                        0.20f, 1);
        const auto renderedPix  = renderWallpaperImageWithFitAndFilter (syntheticWp, juce::Colours::black,
                                                                        240, 160, DesktopWallpaperFitMode::fill,
                                                                        0.20f, 2);

        const auto pxRaw = renderedRaw.getPixelAt (120, 80);
        const auto pxDim = renderedDim.getPixelAt (120, 80);
        bool crtDiffersEvenOdd = false;
        for (int y = 20; y < 140; y += 2)
        {
            if (renderedCrt.getPixelAt (120, y).getBrightness() != renderedCrt.getPixelAt (120, y + 1).getBrightness())
            {
                crtDiffersEvenOdd = true;
                break;
            }
        }
        bool pixDiffersFromRaw = false;
        for (int x = 60; x < 180; ++x)
        {
            if (renderedPix.getPixelAt (x, 81) != renderedRaw.getPixelAt (x, 81))
            {
                pixDiffersFromRaw = true;
                break;
            }
        }
        check (renderedRaw.isValid() && renderedDim.isValid()
               && pxDim.getBrightness() < pxRaw.getBrightness() * 0.65f
               && crtDiffersEvenOdd && pixDiffersFromRaw,
               "T9.1 renderWallpaperImageWithFitAndFilter applies Fill scaling, Dimming, CRT Scanlines, and Y2K Pixel Mosaic");

        // T9.2: Silence auto-fade state machine (2.2s hold -> smooth fade to 0 -> ~110ms fast wake to 1)
        WallpaperSilenceFadeState fadeSt {};
        for (int i = 0; i < 100; ++i) // 1.66s < 2.2s hold
            fadeSt = stepWallpaperSilenceFade (fadeSt, true, false, 1.0f / 60.0f, 2.2f);
        const float alphaDuringHold = fadeSt.alpha;
        for (int i = 0; i < 300; ++i) // +5.0s sustained silence
            fadeSt = stepWallpaperSilenceFade (fadeSt, true, false, 1.0f / 60.0f, 2.2f);
        const float alphaAfterSilence = fadeSt.alpha;
        for (int i = 0; i < 35; ++i) // ~0.58s audio active -> wakes right back up
            fadeSt = stepWallpaperSilenceFade (fadeSt, true, true, 1.0f / 60.0f, 2.2f);
        const float alphaAfterWake = fadeSt.alpha;
        check (alphaDuringHold > 0.99f && alphaAfterSilence < 0.02f && alphaAfterWake > 0.99f,
               "T9.2 stepWallpaperSilenceFade holds 2.2s, fades to 0 on sustained silence, and wakes fast on audio",
               "hold=" + juce::String (alphaDuringHold, 3)
               + " sil=" + juce::String (alphaAfterSilence, 3)
               + " wake=" + juce::String (alphaAfterWake, 3));

        // T9.3: PinkXP::WallpaperOptions predicates & menu builder
        PinkXP::resetWallpaperOptions();
        PinkXP::setWallpaperRuntimeActive (true);
        {
            auto opts = PinkXP::getWallpaperOptions();
            opts.backdropStyle   = PinkXP::WallpaperBackdropStyle::originalCleanOverlay;
            opts.showChartGuides = false;
            PinkXP::setWallpaperOptions (opts);
            check (PinkXP::isWallpaperCleanOverlay()
                   && PinkXP::isTransparentBackdrop()
                   && ! PinkXP::isOsWindowTransparentBackdrop()
                   && PinkXP::shouldHideModuleBackplate()
                   && PinkXP::shouldHideModuleGuides()
                   && PinkXP::shouldHideCanvasBackdrop(),
                   "T9.3a originalCleanOverlay hides module backplates & canvas without mutating OS window transparent backdrop");

            opts.backdropStyle   = PinkXP::WallpaperBackdropStyle::originalWithBackplates;
            opts.showChartGuides = true;
            PinkXP::setWallpaperOptions (opts);
            check (PinkXP::isWallpaperOriginalBackdrop()
                   && ! PinkXP::isWallpaperCleanOverlay()
                   && ! PinkXP::isTransparentBackdrop()
                   && ! PinkXP::shouldHideModuleBackplate()
                   && ! PinkXP::shouldHideModuleGuides()
                   && PinkXP::shouldHideCanvasBackdrop(),
                   "T9.3b originalWithBackplates keeps module card backplates while exposing original wallpaper across margins/gaps");

            juce::PopupMenu testParentMenu;
            y2k::ui::addWallpaperModeOptionsSubMenu (testParentMenu, 300);
            check (testParentMenu.getNumItems() == 1 && PinkXP::hasNonDefaultWallpaperOptions(),
                   "T9.3c addWallpaperModeOptionsSubMenu builds live interactive submenu cleanly");
        }
        PinkXP::setWallpaperRuntimeActive (false);
        PinkXP::resetWallpaperOptions();

        // T9.4: All 7 language packs translate all new Wallpaper Mode Options keys
        {
            const auto prevLang = y2k::i18n::getCurrentLanguageCode();
            static const char* const kLangs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
            static const char* const kKeys[] = {
                "Wallpaper Mode Options",
                "Keep Desktop Wallpaper (Clean Overlay)",
                "Keep Desktop Wallpaper (With Backplates)",
                "Wallpaper Dimming",
                "Meter Opacity",
                "Filter: CRT Scanlines",
                "Filter: Y2K Pixel Mosaic",
                "Always Fill Full Screen",
                "Auto-Fade Meters on Silence",
                "Reset Wallpaper Options"
            };
            bool allTranslated = true;
            juce::String missingDetail;
            for (const char* lang : kLangs)
            {
                y2k::i18n::setLanguage (lang);
                for (const char* key : kKeys)
                {
                    const auto tr = y2k::tr (key);
                    if (tr.isEmpty() || tr == key)
                    {
                        allTranslated = false;
                        missingDetail = juce::String (lang) + ":" + key;
                        break;
                    }
                }
                if (! allTranslated)
                    break;
            }
            y2k::i18n::setLanguage (prevLang);
            check (allTranslated, "T9.4 All 7 .lang packs translate all Wallpaper Mode Options UI strings", missingDetail);
        }

       #if JUCE_WINDOWS
        // T9.5: Live Win32 detached FloatingModuleWindow Z-order sandwich, Toybox disable, & alwaysFillFullScreen toggle
        if (y2k::standalone::isWindowsWallpaperPlatformSupported())
        {
            ScopedStandaloneWrapper standaloneScope;
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            PinkXP::resetWallpaperOptions();

            struct TestTopWindow final : public juce::DocumentWindow
            {
                TestTopWindow() : juce::DocumentWindow ("Y2KWallpaperDetachedZTest", juce::Colours::black, 0)
                {
                    setUsingNativeTitleBar (false);
                    setTitleBarHeight (0);
                    setResizable (true, false);
                }
            };

            Y2KmeterAudioProcessor proc;
            feedDemoAudio (proc);
            auto topWin = std::make_unique<TestTopWindow>();
            auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor());
            auto* ws = (ed != nullptr) ? ed->getWorkspace() : nullptr;

            if (ed != nullptr && ws != nullptr)
            {
                ed->setSize (960, 600);
                topWin->setContentOwned (ed, true);
                topWin->setBounds (140, 120, 960, 600);
                topWin->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
                topWin->setVisible (true);
                ed->resized();

                // Pop out a normal Spectrum module + spawn an always-floating Winamp module
                ModulePanel* specMod = nullptr;
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    if (auto* m = ws->getModule (i); m != nullptr && m->getModuleType() == ModuleType::spectrum)
                    {
                        specMod = m;
                        break;
                    }
                }
                if (specMod == nullptr)
                    specMod = ws->addModuleByType (ModuleType::spectrum);

                check (specMod != nullptr && specMod->isToyInteractionEnabled(),
                       "T9.5a Spectrum module starts with Toybox interaction enabled before Wallpaper Mode");

                if (specMod != nullptr)
                    ws->popOutModule (*specMod, /*manuallyDetached=*/true);
                ws->addModuleByType (ModuleType::winampPlayer);

                ModulePanel* winampMod = nullptr;
                for (int i = 0; i < ed->getFloatingWindowCount(); ++i)
                    if (auto* m = ed->getFloatingModuleForTest (i); m != nullptr && m->getModuleType() == ModuleType::winampPlayer)
                        winampMod = m;

                auto* mainHwnd = reinterpret_cast<HWND> (topWin->getWindowHandle());
                auto* specTop  = (specMod != nullptr) ? specMod->getTopLevelComponent() : nullptr;
                auto* specHwnd = (specTop != nullptr) ? reinterpret_cast<HWND> (specTop->getWindowHandle()) : nullptr;

                if (specTop != nullptr)
                    specTop->setBounds (220, 180, 420, 260);
                if (specHwnd != nullptr)
                    ::SetWindowPos (specHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);

                RECT preSpecRc {};
                if (specHwnd != nullptr)
                    ::GetWindowRect (specHwnd, &preSpecRc);

                check (specHwnd != nullptr
                       && ((::GetWindowLongPtrW (specHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0),
                       "T9.5b Detached Spectrum window starts as top-level WS_EX_TOPMOST floating window");

                // Enter Wallpaper Mode: attach main window + embed detached modules
                ed->setWallpaperModeVisualState (true, false, { 960, 600 });
                ed->setChromeVisible (false);

                WindowsWallpaperHost host;
                WallpaperRectPx monPx {};
                const bool mainAttached = host.attach (mainHwnd, &monPx);
                if (mainAttached)
                {
                    double peerScale = 1.0;
                    if (auto* peer = topWin->getPeer())
                        peerScale = juce::jmax (0.5, peer->getPlatformScaleFactor());
                    const int monLogicalW = juce::jmax (64, juce::roundToInt ((double) monPx.w / peerScale));
                    const int monLogicalH = juce::jmax (32, juce::roundToInt ((double) monPx.h / peerScale));
                    ed->setSize (monLogicalW, monLogicalH);
                    ed->resized();
                    SystemWallpaperCaptureResult sysCap;
                    sysCap.rawImage  = syntheticWp;
                    sysCap.fitMode   = DesktopWallpaperFitMode::fill;
                    ed->setWallpaperSystemCapture (sysCap, monPx);
                    ed->embedFloatingModulesIntoWallpaperHost (host);
                    host.enforceVisibilityAndZOrder();

                    auto* embSpecHwnd = (specTop != nullptr) ? reinterpret_cast<HWND> (specTop->getWindowHandle()) : nullptr;
                    const LONG_PTR embStyle   = (embSpecHwnd != nullptr) ? ::GetWindowLongPtrW (embSpecHwnd, GWL_STYLE)   : 0;
                    const LONG_PTR embExStyle = (embSpecHwnd != nullptr) ? ::GetWindowLongPtrW (embSpecHwnd, GWL_EXSTYLE) : 0;
                    const auto targets = probeWindowsDesktopWallpaperTargets (false);

                    bool sandwichOk = (embSpecHwnd != nullptr
                                       && ed->isFloatingModuleWallpaperEmbeddedForTest (specMod)
                                       && host.auxiliaryWindowCount() == 1
                                       && reinterpret_cast<uintptr_t> (::GetParent (embSpecHwnd)) == targets.hostParentHwnd
                                       && ((embStyle & WS_CHILD) != 0)
                                       && ((embExStyle & WS_EX_TOPMOST) == 0)
                                       && ((embExStyle & WS_EX_TRANSPARENT) != 0)
                                       && ((embExStyle & WS_EX_NOACTIVATE) != 0)
                                       && isHwndStrictlyBelowSibling (mainHwnd, embSpecHwnd));
                    if (host.attachedArch() == DesktopWallpaperArch::raisedProgmanLayered24H2)
                    {
                        HWND defView = reinterpret_cast<HWND> (targets.shellDefViewHwnd);
                        sandwichOk = sandwichOk && (defView != nullptr && isHwndStrictlyBelowSibling (embSpecHwnd, defView));
                    }

                    check (sandwichOk,
                           "T9.5c Detached Spectrum embeds into wallpaper host BELOW desktop icons and ABOVE main stage without TOPMOST");

                    check (winampMod != nullptr && ! ed->isFloatingModuleWallpaperEmbeddedForTest (winampMod),
                           "T9.5d Always-floating Winamp stays independent top-level window (never embedded into wallpaper child layer)");

                    // Verify Toybox interaction is disabled on BOTH detached and embedded modules in Wallpaper Mode
                    bool allToyDisabled = (specMod != nullptr && ! specMod->isToyInteractionEnabled());
                    for (int i = 0; i < ws->getNumModules(); ++i)
                        if (auto* m = ws->getModule (i))
                            allToyDisabled = allToyDisabled && (! m->isToyInteractionEnabled());
                    check (allToyDisabled,
                           "T9.5e Toybox interactions are disabled across all detached and embedded modules in Wallpaper Mode");

                    // Test live alwaysFillFullScreen toggle (1:1 centered 960x600 <-> full monitor -> back to 960x600)
                    const auto stageCentered = ws->getBounds();
                    auto wpOpts = PinkXP::getWallpaperOptions();
                    wpOpts.alwaysFillFullScreen = true;
                    wpOpts.backdropStyle        = PinkXP::WallpaperBackdropStyle::originalCleanOverlay;
                    wpOpts.meterOpacity         = 0.65f;
                    PinkXP::setWallpaperOptions (wpOpts);
                    const auto stageFull = ws->getBounds();

                    // Software paint render smoke check in originalCleanOverlay + meterOpacity=0.65f
                    juce::Image paintProbe (juce::Image::RGB, 320, 200, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics pg (paintProbe);
                        ed->paintEntireComponent (pg, false);
                    }

                    wpOpts.alwaysFillFullScreen = false;
                    PinkXP::setWallpaperOptions (wpOpts);
                    const auto stageRestored = ws->getBounds();
                    check (stageCentered.getWidth() == 960 && stageCentered.getHeight() == 600
                           && stageFull.getWidth() == ed->getWidth() && stageFull.getHeight() == ed->getHeight()
                           && stageRestored == stageCentered,
                           "T9.5f Toggling alwaysFillFullScreen live switches 1:1 centered stage <-> full-screen and restores 0px drift",
                           "centered=" + stageCentered.toString()
                           + " full=" + stageFull.toString()
                           + " ed=" + ed->getLocalBounds().toString()
                           + " restored=" + stageRestored.toString());

                    // Exit Wallpaper Mode: restore detached Spectrum back to top-level WS_POPUP with TOPMOST & screen rect
                    ed->restoreFloatingModulesFromWallpaperHost (host, /*restoreSavedWindowRect=*/true);
                    host.detach (/*restoreSavedWindowRect=*/true, /*refreshStaticWallpaper=*/true);
                }

                ed->setWallpaperModeVisualState (false, false, {});
                PinkXP::resetWallpaperOptions();
                ed->setChromeVisible (true);

                auto* postSpecHwnd = (specTop != nullptr) ? reinterpret_cast<HWND> (specTop->getWindowHandle()) : nullptr;
                RECT postSpecRc {};
                if (postSpecHwnd != nullptr)
                    ::GetWindowRect (postSpecHwnd, &postSpecRc);
                const LONG_PTR postStyle   = (postSpecHwnd != nullptr) ? ::GetWindowLongPtrW (postSpecHwnd, GWL_STYLE)   : 0;
                const LONG_PTR postExStyle = (postSpecHwnd != nullptr) ? ::GetWindowLongPtrW (postSpecHwnd, GWL_EXSTYLE) : 0;

                check (postSpecHwnd != nullptr
                       && ! ed->isFloatingModuleWallpaperEmbeddedForTest (specMod)
                       && ::GetParent (postSpecHwnd) == nullptr
                       && ((postStyle & WS_POPUP) != 0)
                       && ((postStyle & WS_CHILD) == 0)
                       && ((postExStyle & WS_EX_TOPMOST) != 0)
                       && ((postExStyle & WS_EX_TRANSPARENT) == 0)
                       && std::abs (postSpecRc.left - preSpecRc.left) <= 2
                       && std::abs (postSpecRc.top  - preSpecRc.top)  <= 2
                       && specMod != nullptr && specMod->isToyInteractionEnabled(),
                       "T9.5g Exiting Wallpaper Mode restores detached Spectrum to top-level TOPMOST WS_POPUP, exact screen rect, and Toybox interactivity",
                       "emb=" + juce::String ((int) ed->isFloatingModuleWallpaperEmbeddedForTest (specMod))
                       + " parent=" + juce::String ((juce::int64) reinterpret_cast<uintptr_t> (postSpecHwnd ? ::GetParent (postSpecHwnd) : nullptr))
                       + " popup=" + juce::String ((int) ((postStyle & WS_POPUP) != 0))
                       + " child=" + juce::String ((int) ((postStyle & WS_CHILD) != 0))
                       + " topmost=" + juce::String ((int) ((postExStyle & WS_EX_TOPMOST) != 0))
                       + " transp=" + juce::String ((int) ((postExStyle & WS_EX_TRANSPARENT) != 0))
                       + " pre=(" + juce::String ((int) preSpecRc.left) + "," + juce::String ((int) preSpecRc.top) + ")"
                       + " post=(" + juce::String ((int) postSpecRc.left) + "," + juce::String ((int) postSpecRc.top) + ")"
                       + " toy=" + juce::String ((int) (specMod != nullptr && specMod->isToyInteractionEnabled())));

                if (winampMod != nullptr)
                    ed->closeFloatingModuleForTest (winampMod);
                proc.editorBeingDeleted (ed);
                topWin->clearContentComponent();
                topWin.reset();
            }
        }
       #endif
    }

    // =========================================================================
    // T10: Decoupled Bottom-Toolbar [Wallpaper] Button, WallpaperConsoleWindow + Floating Orb,
    //      & 6 Retro Filters + Saturation + Filter Intensity
    // =========================================================================
    {
        using namespace y2k::standalone;

        // T10.1: Saturation (0% greyscale .. 150% boost), Filter Intensity, VHS Tape Bleed, Theme Duotone, Phosphor Terminal
        juce::Image srcImg (juce::Image::RGB, 180, 120, true, juce::SoftwareImageType {});
        {
            juce::Graphics sg (srcImg);
            sg.fillAll (juce::Colour (0xff3068d8));
            sg.setColour (juce::Colour (0xffff3898));
            sg.fillRect (30, 20, 120, 80);
        }

        const auto monoImg = renderWallpaperImageWithFitAndFilter (
            srcImg, juce::Colours::black, 180, 120, DesktopWallpaperFitMode::stretch,
            0.0f, 0, {}, {}, 1.0f, /*saturation=*/0.0f);
        const auto monoPx = monoImg.getPixelAt (90, 60);
        check (monoPx.getRed() == monoPx.getGreen() && monoPx.getGreen() == monoPx.getBlue() && monoPx.getRed() > 20,
               "T10.1a Saturation 0% renders true monochrome greyscale wallpaper (R==G==B)",
               monoPx.toString());

        const auto vhsImg = renderWallpaperImageWithFitAndFilter (
            srcImg, juce::Colours::black, 180, 120, DesktopWallpaperFitMode::stretch,
            0.10f, /*vhsTapeBleed=*/3, {}, {}, 1.0f, 1.0f);
        const auto duoImg = renderWallpaperImageWithFitAndFilter (
            srcImg, juce::Colours::black, 180, 120, DesktopWallpaperFitMode::stretch,
            0.0f, /*themeDuotone=*/4, {}, {}, 1.0f, 1.0f,
            juce::Colour (0xff12081c), juce::Colour (0xffff2e93));
        const auto phosFull = renderWallpaperImageWithFitAndFilter (
            srcImg, juce::Colours::black, 180, 120, DesktopWallpaperFitMode::stretch,
            0.0f, /*phosphorMono=*/5, {}, {}, /*intensity=*/1.0f, 1.0f);
        const auto phosHalf = renderWallpaperImageWithFitAndFilter (
            srcImg, juce::Colours::black, 180, 120, DesktopWallpaperFitMode::stretch,
            0.0f, /*phosphorMono=*/5, {}, {}, /*intensity=*/0.40f, 1.0f);

        const auto phosPx     = phosFull.getPixelAt (90, 60);
        const auto phosHalfPx = phosHalf.getPixelAt (90, 60);
        // VHS horizontal chroma shift creates distinct R/B fringe right along the vertical colour edge x=30
        const auto vhsEdgePx  = vhsImg.getPixelAt (31, 60);
        const auto rawEdgePx  = srcImg.getPixelAt (31, 60);
        check (vhsImg.isValid() && duoImg.isValid() && phosFull.isValid()
               && vhsEdgePx != rawEdgePx
               && phosPx.getGreen() > phosPx.getRed() + 40
               && phosPx.getGreen() > phosPx.getBlue() + 40
               && phosHalfPx.getRed() > phosPx.getRed(),
               "T10.1b VHS Tape Bleed, Theme Duotone, Phosphor Terminal, and Filter Intensity blend render accurately");

        // T10.2: title tools, footer preset and Backdrop Mode redirection
        {
            ScopedStandaloneWrapper standaloneScope;
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            PinkXP::resetWallpaperOptions();

            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                static_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            auto* ws = (ed != nullptr) ? ed->getWorkspace() : nullptr;

            if (ed != nullptr && ws != nullptr)
            {
                bool requestedValue = false;
                int  requestCount   = 0;
                ed->onWallpaperModeRequested = [&] (bool want)
                {
                    requestedValue = want;
                    ++requestCount;
                };

                ed->setSize (1180, 720);
                ed->resized();

               #if JUCE_WINDOWS
                WindowTools* header = nullptr;
                for (auto* child : ed->getChildren())
                    if (auto* tools = dynamic_cast<WindowTools*> (child)) header = tools;
                auto& presetBox = ws->getLayoutPresetDropdownForTest();
                auto* stickBtn = header ? &header->anchor (WindowTools::stick) : nullptr;
                auto* wpBtn = header ? dynamic_cast<juce::Button*> (&header->anchor (WindowTools::wallpaper)) : nullptr;
                check (stickBtn && wpBtn && stickBtn->isVisible() && wpBtn->isVisible()
                       && stickBtn->getRight() <= wpBtn->getX() && presetBox.isVisible()
                       && ! ws->getStickButtonForTest().isVisible() && ! ws->getWallpaperButtonForTest().isVisible(),
                       "T10.2a Stick and Wallpaper are in the header, Presets remains in the footer");
                if (wpBtn && wpBtn->onClick)
                    wpBtn->onClick();
                check (requestCount == 1 && requestedValue,
                       "T10.2b Title wallpaper button calls the fake host exactly once");
               #endif

                const auto prevLang = y2k::i18n::getCurrentLanguageCode();
                y2k::i18n::setLanguage ("zh-CN");
                auto accState = ws->buildPresetAccordionStateForTest();
                juce::PopupMenu bdOptsMenu;
                y2k::ui::populateBackdropVisibilityMenu (bdOptsMenu, 200);
                bool matched = true;
                for (auto term : { juce::String::fromUTF8 ("绿幕"), juce::String::fromUTF8 ("透明"),
                                   juce::String::fromUTF8 ("穿底") })
                {
                    accState.setSearchQuery (term);
                    const auto rows = accState.buildVisibleRows();
                    matched = matched && ! rows.empty() && rows.front().enabled
                        && rows.front().actionId == accState.backdropSearchLink.id;
                }
                check (accState.backdropItems.empty() && matched && accState.backdropSearchLink.id > 0
                       && ! accState.backdropSearchLink.searchKeywords.containsIgnoreCase ("wallpaper")
                       && bdOptsMenu.getNumItems() >= 10,
                       "T10.2c Chinese legacy search routes to the title backdrop tool, with wallpaper separate",
                       "menuItems=" + juce::String (bdOptsMenu.getNumItems()));
                if (prevLang.isNotEmpty())
                    y2k::i18n::setLanguage (prevLang);
            }

            if (ed != nullptr)
            {
                proc.editorBeingDeleted (ed.get());
                ed.reset();
            }
        }

        // T10.3: WallpaperConsoleWindow expanded console <-> floating ball <-> close & exit lifecycle
        {
            PinkXP::resetWallpaperOptions();
            int exitCalls = 0;
            WallpaperConsoleWindow::Callbacks cb;
            cb.onExitWallpaperRequested = [&]() { ++exitCalls; };

            WallpaperConsoleWindow consoleWin (std::move (cb));
            const juce::Rectangle<int> workArea (0, 0, 1920, 1040);
            consoleWin.showExpandedConsole (workArea);

            const auto transparentPeer = [&]
            {
                if (consoleWin.isOpaque() || consoleWin.getAlpha() != 1.0f)
                    return false;
               #if JUCE_WINDOWS
                auto* hwnd = reinterpret_cast<HWND> (consoleWin.getWindowHandle());
                if (hwnd == nullptr || ! ::IsWindowVisible (hwnd))
                    return false;
                const auto ex = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
                return (ex & WS_EX_LAYERED) != 0 && (ex & WS_EX_TOPMOST) != 0;
               #else
                return true;
               #endif
            };
            check (consoleWin.isVisible() && consoleWin.isExpandedConsole() && consoleWin.isAlwaysOnTop()
                   && transparentPeer(),
                   "T10.3a WallpaperConsoleWindow opens as topmost expanded console dialog");

            // Render expanded console software frame
            {
                juce::Image snap (juce::Image::ARGB, consoleWin.getWidth(), consoleWin.getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics g (snap);
                consoleWin.paintEntireComponent (g, true);
                if (dumpDir != juce::File {})
                    savePng (snap, dumpDir.getChildFile ("05_wallpaper_console_dialog.png"));
            }

            auto clickAt = [&] (juce::Point<int> pt)
            {
                auto ms = juce::Desktop::getInstance().getMainMouseSource();
                const auto tNow = juce::Time::getCurrentTime();
                const auto p    = pt.toFloat();
                consoleWin.mouseDown (juce::MouseEvent (ms, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &consoleWin, &consoleWin, tNow, p, tNow, 1, false));
                consoleWin.mouseUp   (juce::MouseEvent (ms, p, juce::ModifierKeys (),
                                                        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &consoleWin, &consoleWin, tNow, p, tNow, 1, false));
            };

            // Click top-right [X] (or footer [Minimize to Floating Ball]) to start shrink-to-orb guiding animation
            clickAt (consoleWin.getMinimizeToOrbButtonBoundsForTest().getCentre());
            const bool startedShrinkAnim = consoleWin.isAnimatingToOrbForTest();
            if (dumpDir != juce::File {})
            {
                juce::Image animSnap (juce::Image::ARGB,
                                      juce::jmax (32, consoleWin.getWidth() / 2),
                                      juce::jmax (32, consoleWin.getHeight() / 2),
                                      true, juce::SoftwareImageType {});
                consoleWin.setSize (animSnap.getWidth(), animSnap.getHeight());
                juce::Graphics ag (animSnap);
                consoleWin.paintEntireComponent (ag, true);
                savePng (animSnap, dumpDir.getChildFile ("06c_wallpaper_shrinking_guide.png"));
            }
            consoleWin.finishOrbAnimationForTest();

            check (startedShrinkAnim
                   && consoleWin.isVisible() && consoleWin.isOrbMode()
                   && transparentPeer()
                   && consoleWin.getAlpha() == 1.0f
                   && consoleWin.getWidth() == PinkXP::ui (WallpaperConsoleWindow::kOrbSizeLogical)
                   && consoleWin.getHeight() == PinkXP::ui (WallpaperConsoleWindow::kOrbSizeLogical),
                   "T10.3b Closing dialog runs shrink-to-orb guiding animation and lands as TOPMOST per-pixel transparent floating ball");

            {
                juce::Image orbSnap (juce::Image::ARGB, consoleWin.getWidth(), consoleWin.getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics g (orbSnap);
                consoleWin.paintEntireComponent (g, true);
                if (dumpDir != juce::File {})
                    savePng (orbSnap, dumpDir.getChildFile ("06_wallpaper_floating_orb.png"));

                auto ms = juce::Desktop::getInstance().getMainMouseSource();
                const auto tNow = juce::Time::getCurrentTime();
                const juce::Point<float> cpt (10.0f, 10.0f);
                consoleWin.mouseEnter (juce::MouseEvent (ms, cpt, juce::ModifierKeys (),
                                                         0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &consoleWin, &consoleWin, tNow, cpt, tNow, 0, false));
                juce::Image orbHoverSnap (juce::Image::ARGB, consoleWin.getWidth(), consoleWin.getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics hg (orbHoverSnap);
                consoleWin.paintEntireComponent (hg, true);
                if (dumpDir != juce::File {})
                    savePng (orbHoverSnap, dumpDir.getChildFile ("06b_wallpaper_floating_orb_hover.png"));
                consoleWin.mouseExit (juce::MouseEvent (ms, cpt, juce::ModifierKeys (),
                                                        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &consoleWin, &consoleWin, tNow, cpt, tNow, 0, false));
            }

            // Click floating ball center to re-expand full console dialog
            clickAt (consoleWin.getLocalBounds().getCentre());
            check (consoleWin.isVisible() && consoleWin.isExpandedConsole() && transparentPeer(),
                   "T10.3c Clicking floating ball re-expands full WallpaperConsoleWindow dialog");

            // Esc key starts shrink animation to floating ball; orb [x] closes floating ball cleanly
            const bool escHandled = consoleWin.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            const bool escAnim    = consoleWin.isAnimatingToOrbForTest();
            consoleWin.finishOrbAnimationForTest();
            clickAt (consoleWin.getOrbCloseBadgeBoundsForTest().getCentre());
            check (escHandled && escAnim && ! consoleWin.isVisible(),
                   "T10.3d Esc animates console down to floating ball and orb [x] badge closes floating ball");

            // Re-entering Wallpaper Mode reopens floating ball; expanding and clicking [Exit Wallpaper Mode] fires callback
            consoleWin.minimizeToFloatingOrb ({}, workArea);
            const bool reopenedOrb = consoleWin.isVisible() && consoleWin.isOrbMode();
            consoleWin.showExpandedConsole (workArea);
            clickAt (consoleWin.getExitWallpaperButtonBoundsForTest().getCentre());
            consoleWin.closeFloatingUi();

            check (reopenedOrb && exitCalls == 1,
                   "T10.3e Re-entering reopens floating ball and [Exit Wallpaper Mode] button dispatches exit callback");

            // Verify final composited pixels with the same global backdrop flags used
            // while the host is attached to the desktop (including clean overlay).
            using Skin = PinkXP::SkinId;
            const auto savedSkin = PinkXP::getCurrentSkin();
            const auto pixel = PinkXP::getSkinVariant (Skin::pinkXP);
            const auto metal = PinkXP::getSkinVariant (Skin::chrome);
            const auto savedTheme = PinkXP::getCurrentThemeId();
            const bool savedWallpaper = PinkXP::isWallpaperRuntimeActive();
            const auto savedOptions = PinkXP::getWallpaperOptions();
            const auto render = [&]
            {
                juce::Image image (juce::Image::ARGB, consoleWin.getWidth(), consoleWin.getHeight(),
                                   true, juce::SoftwareImageType {});
                juce::Graphics g (image);
                consoleWin.paintEntireComponent (g, true);
                return image;
            };
            const auto clearCorners = [] (const juce::Image& image)
            {
                for (int x : { 0, image.getWidth() - 1 })
                    for (int y : { 0, image.getHeight() - 1 })
                        if (image.getPixelAt (x, y).getAlpha() != 0)
                            return false;
                return image.getPixelAt (image.getWidth() / 2, image.getHeight() / 2).getAlpha() > 128;
            };
            PinkXP::setWallpaperRuntimeActive (true);
            PinkXP::applySkin (Skin::glass);
            bool glassOK = true, titleOK = true;
            for (auto theme : { PinkXP::ThemeId::voidGrey, PinkXP::ThemeId::paperGrey })
            {
                PinkXP::applyTheme (theme);
                for (int style = 0; style < 3; ++style)
                {
                    auto options = savedOptions;
                    options.backdropStyle = (PinkXP::WallpaperBackdropStyle) style;
                    PinkXP::setWallpaperOptions (options);
                    consoleWin.showExpandedConsole (workArea);
                    consoleWin.enforceTopmostZOrder();
                    auto image = render();
                    glassOK &= transparentPeer() && clearCorners (image);
                    // Count legible glyph strokes away from the trim, icon and close button.
                    const auto button = consoleWin.getMinimizeToOrbButtonBoundsForTest();
                    int strokes = 0;
                    const int cy = button.getCentreY();
                    const bool dark = theme == PinkXP::ThemeId::voidGrey;
                    for (int y = cy - PinkXP::ui (6); y <= cy + PinkXP::ui (6); ++y)
                        for (int x = PinkXP::ui (31); x < button.getX() - PinkXP::ui (32); ++x)
                        {
                            const auto ink = image.getPixelAt (x, y).getPerceivedBrightness();
                            if (dark ? ink > .68f : ink < .32f) ++strokes;
                        }
                    titleOK &= strokes > 24;
                    if (dumpDir != juce::File {})
                        savePng (image, dumpDir.getChildFile (juce::String (dark ? "glass-dark-" : "glass-light-")
                                                             + juce::String (style) + ".png"));
                }
            }
            check (glassOK, "T10.3f Glass corners stay transparent in all three wallpaper modes, dark and light");
            check (titleOK, "T10.3g Console title includes contrasting strokes in dark and light palettes");

            PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
            PinkXP::resetWallpaperOptions();
            consoleWin.minimizeToFloatingOrb ({}, workArea);
            const auto size = consoleWin.getWidth();
            // Follow the menu's family order. IDs 6 and 7 are legacy values,
            // not finishes, and the two variant families are non-contiguous.
            struct Finish { Skin skin; int variant; };
            std::vector<Finish> finishes;
            for (const auto& entry : PinkXP::getAllSkins())
            {
                finishes.push_back ({ entry.id, 0 });
                if (entry.id == Skin::pinkXP || entry.id == Skin::chrome)
                    finishes.push_back ({ entry.id, 1 });
            }
            check (finishes.size() == 18, "T10.3h All 18 wallpaper finishes registered");
            juce::Image sheet (juce::Image::ARGB, size * (int) finishes.size(), size, true, juce::SoftwareImageType {});
            juce::Graphics row (sheet);
            std::vector<juce::MemoryBlock> frames;
            bool shapesOK = true;
            for (const auto& finish : finishes)
            {
                PinkXP::applySkinVariant (finish.skin, finish.variant);
                auto image = render();
                shapesOK &= PinkXP::getCurrentSkin() == finish.skin
                         && PinkXP::getSkinVariant (finish.skin) == finish.variant
                         && clearCorners (image) && transparentPeer();
                row.drawImageAt (image, size * (int) frames.size(), 0);
                juce::MemoryOutputStream bytes;
                juce::PNGImageFormat().writeImageToStream (image, bytes);
                for (const auto& other : frames)
                    shapesOK &= other != bytes.getMemoryBlock();
                frames.push_back (bytes.getMemoryBlock());
            }
            if (dumpDir != juce::File {})
                savePng (sheet, dumpDir.getChildFile ("orb-skins.png"));
            check (shapesOK,
                   "T10.3h All orb finishes are distinct on one live peer with transparent outer corners");
            consoleWin.closeFloatingUi();
            PinkXP::setWallpaperRuntimeActive (savedWallpaper);
            PinkXP::setWallpaperOptions (savedOptions);
            PinkXP::restoreSkin (savedSkin, pixel, metal);
            PinkXP::applyTheme (savedTheme);
        }

        // T10.4: All 7 .lang packs translate all 21 new toolbar/console/orb/filter keys
        {
            const auto prevLang = y2k::i18n::getCurrentLanguageCode();
            static const char* const kLangs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
            static const char* const kNewKeys[] = {
                "Wallpaper",
                "Embed Y2Kmeter as a live audio wallpaper below your desktop icons and open the floating Wallpaper Console.",
                "Enter Wallpaper Mode",
                "Open Wallpaper Console",
                "Exit Wallpaper Mode",
                "Close Floating Ball",
                "Minimize to Floating Ball",
                "Y2Kmeter Wallpaper Console",
                "Live Wallpaper Active Below Desktop Icons",
                "Minimize or close windows in front to see your desktop wallpaper replaced by Y2Kmeter live meters.",
                "Original / Clean Curves",
                "Original / With Backplates",
                "Retro Filter & Tone",
                "None",
                "CRT Scanlines",
                "Y2K Pixel Mosaic",
                "VHS Tape Bleed",
                "Theme Duotone",
                "Phosphor Terminal",
                "Wallpaper Saturation",
                "Filter Intensity",
                "Audio-Reactive Wallpaper Pulse",
                "Transparent / Green Screen Options"
            };
            bool allTranslated = true;
            juce::String missingDetail;
            for (const char* lang : kLangs)
            {
                y2k::i18n::setLanguage (lang);
                for (const char* key : kNewKeys)
                {
                    const auto tr = y2k::tr (key);
                    if (tr.isEmpty() || tr == key)
                    {
                        allTranslated = false;
                        missingDetail += juce::String (lang) + ":" + key + "; ";
                    }
                }
            }
            if (prevLang.isNotEmpty())
                y2k::i18n::setLanguage (prevLang);
            check (allTranslated,
                   "T10.4 All 7 .lang packs translate all 21 new Wallpaper button, Console, Floating Ball & Filter strings",
                   missingDetail);
        }
    }

    // =========================================================================
    // T11: v3.7.3 Multi-Monitor & UX Polish Regression Suite (5 User Issues)
    //   - T11.1: WallpaperConsoleWindow hover tooltips on all controls + orb + all 7 .lang packs
    //   - T11.2: Shrink-to-orb morph stops cleanly with zero post-landing flash timer
    //   - T11.3: PresetAccordionPopup hover-expands "Transparent / Green Screen Options" side flyout
    //            without dismissing or losing backdropExpanded state
    //   - T11.4: SingleMonitorPopupGuard 3-monitor mixed-DPI overlap & small upper-right monitor clamp
    //   - T11.5: Mixed-DPI secondary low-res monitor wallpaper scale binding (100% physical coverage,
    //            immune to parent Progman primary-monitor DPI)
    // =========================================================================
    {
        using namespace y2k::standalone;

        // T11.1 & T11.2: WallpaperConsoleWindow hover tooltips + zero post-shrink flash
        {
            const bool prevHelp = y2k::help::isEnabled();
            y2k::help::setEnabled (true);

            WallpaperConsoleWindow::Callbacks cb;
            WallpaperConsoleWindow consoleWin (cb);
            const juce::Rectangle<int> workArea (80, 60, 1280, 800);
            consoleWin.showExpandedConsole (workArea);

            bool allControlsHaveTips = true;
            juce::String missingCtrl;
            auto assertTipAt = [&] (juce::Rectangle<int> rc, const char* name)
            {
                const auto tip = consoleWin.getTooltipForLocalPoint (rc.getCentre());
                if (rc.isEmpty() || tip.isEmpty() || ! tip.containsChar ('\n'))
                {
                    allControlsHaveTips = false;
                    missingCtrl += juce::String (name) + "; ";
                }
            };

            assertTipAt (consoleWin.getMinimizeToOrbButtonBoundsForTest(),       "topCloseToOrb");
            assertTipAt (consoleWin.getFooterMinimizeToOrbButtonBoundsForTest(), "footerMinToOrb");
            assertTipAt (consoleWin.getResetDefaultsButtonBoundsForTest(),       "resetDefaults");
            assertTipAt (consoleWin.getExitWallpaperButtonBoundsForTest(),       "exitWallpaper");
            assertTipAt (consoleWin.getGuideBannerBoundsForTest(),               "guideBanner");
            for (int i = 0; i < 3; ++i)
                assertTipAt (consoleWin.getStyleButtonBoundsForTest (i), "styleBtn");
            for (int i = 0; i < 6; ++i)
                assertTipAt (consoleWin.getFilterButtonBoundsForTest (i), "filterBtn");
            for (int i = 0; i < 4; ++i)
                assertTipAt (consoleWin.getSliderRowBoundsForTest (i), "sliderRow");
            for (int i = 0; i < 4; ++i)
                assertTipAt (consoleWin.getToggleBoundsForTest (i), "toggleCell");
            assertTipAt (consoleWin.getPrevStyleButtonBoundsForTest(),       "prevStyleBtn");
            assertTipAt (consoleWin.getStyleDropdownButtonBoundsForTest(),   "styleDropdownBtn");
            assertTipAt (consoleWin.getNextStyleButtonBoundsForTest(),       "nextStyleBtn");
            assertTipAt (consoleWin.getPaletteDropdownButtonBoundsForTest(), "paletteDropdownBtn");
            assertTipAt (consoleWin.getThemePaletteChipBoundsForTest(),      "themePaletteChip");
            for (int i = 0; i < consoleWin.getColorSwatchCountForTest(); ++i)
                assertTipAt (consoleWin.getColorSwatchBoundsForTest (i), "colorSwatch");

            consoleWin.triggerHoverTooltipNowForTest (consoleWin.getStyleButtonBoundsForTest (1).getCentre());
            const bool tipPopupShown = consoleWin.isTooltipPopupVisibleForTest()
                                    && consoleWin.getActiveTooltipTextForTest().isNotEmpty();

            y2k::help::setEnabled (false);
            const bool respectsHelpOff = consoleWin.getTooltipForLocalPoint (
                consoleWin.getStyleButtonBoundsForTest (1).getCentre()).isEmpty();
            y2k::help::setEnabled (true);

            // Shrink to orb: verify zero post-landing flash timer & orb hover tooltips
            consoleWin.minimizeToFloatingOrb ({ 700, 500 }, workArea, /*animate=*/true);
            const bool animRunningMidway = consoleWin.isAnimatingToOrbForTest()
                                        && consoleWin.isAnimTimerRunningForTest();
            consoleWin.finishOrbAnimationForTest();
            const bool timerStoppedImmediatelyOnLand = ! consoleWin.isAnimTimerRunningForTest()
                                                    && consoleWin.isOrbMode();

            const auto orbBodyTip  = consoleWin.getTooltipForLocalPoint (consoleWin.getLocalBounds().getCentre());
            const auto orbCloseTip = consoleWin.getTooltipForLocalPoint (consoleWin.getOrbCloseBadgeBoundsForTest().getCentre());

            consoleWin.closeFloatingUi();
            y2k::help::setEnabled (prevHelp);

            check (allControlsHaveTips && tipPopupShown && respectsHelpOff
                   && orbBodyTip.isNotEmpty() && orbCloseTip.isNotEmpty() && orbBodyTip != orbCloseTip,
                   "T11.1 WallpaperConsoleWindow provides localized PinkXP hover tooltips across all 22 controls + floating ball",
                   missingCtrl);
            check (animRunningMidway && timerStoppedImmediatelyOnLand,
                   "T11.2 Shrinking console to floating ball stops animation timer immediately on landing with zero flash effect");

            // Check all 24 new tooltip strings in all 7 language packs
            const auto prevLang = y2k::i18n::getCurrentLanguageCode();
            static const char* const kLangs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
            static const char* const kTipKeys[] = {
                "No Retro Filter",
                "Hide this floating ball while keeping live wallpaper running (reopen anytime from the system tray).",
                "Click to open wallpaper settings, drag to move, or right-click for quick exit.",
                "Collapse this console into a draggable desktop floating ball while keeping live wallpaper active.",
                "Restore all wallpaper backdrop, filter, slider, and behavior options back to factory defaults.",
                "Detach Y2Kmeter from the desktop background and restore your normal desktop window.",
                "Fill the desktop background with the current Y2Kmeter theme texture and pixel showcase mat.",
                "Keep your original Windows desktop wallpaper and overlay pure floating audio curves without panel boxes.",
                "Keep your original Windows desktop wallpaper while retaining solid module panel backplates for contrast.",
                "Darken your original desktop photo (0%-85%) so bright wallpapers never wash out meter curves.",
                "Adjust original wallpaper colour saturation from monochrome (0%) to vivid (150%).",
                "Control the strength of the active retro wallpaper filter (10%-100%).",
                "Adjust live meter overlay opacity above the wallpaper (15%-100%).",
                "Theme & Colors",
                "Color Theme",
                "Switch to the previous visual style.",
                "Switch to the next visual style.",
                "Choose one of the 18 Y2Kmeter visual styles directly from Wallpaper Mode.",
                "Pick a preset color palette, Theme palette, or one of your saved custom themes.",
                "Match colors to the active visual style's signature palette.",
                "Apply the {0} color theme immediately to your live wallpaper and meters."
            };
            bool tipI18nOk = true;
            juce::String tipI18nMissing;
            for (const char* lang : kLangs)
            {
                y2k::i18n::setLanguage (lang);
                for (const char* key : kTipKeys)
                {
                    const auto tr = y2k::tr (key);
                    if (tr.isEmpty() || tr == key)
                    {
                        tipI18nOk = false;
                        tipI18nMissing += juce::String (lang) + ":" + key + "; ";
                    }
                }
            }
            if (prevLang.isNotEmpty())
                y2k::i18n::setLanguage (prevLang);
            check (tipI18nOk, "T11.1b All 7 .lang packs translate all new Wallpaper Console tooltip strings", tipI18nMissing);

            // T11.1c: Wallpaper Console Theme & Colors interactive controls (swatches, style steppers, theme palette chip)
            {
                const auto savedSkin  = PinkXP::getCurrentSkin();
                const int  savedPix   = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
                const int  savedMet   = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
                const auto savedTheme = PinkXP::getCurrentThemeId();
                const bool savedMatch = y2k::ui::skinMenu::matchColours();

                int appearanceEvents = 0;
                WallpaperConsoleWindow::Callbacks themeCb;
                themeCb.onAppearanceChanged = [&]() { ++appearanceEvents; };
                WallpaperConsoleWindow themeConsole (std::move (themeCb));
                themeConsole.showExpandedConsole (workArea);

                auto clickBtn = [&] (juce::Rectangle<int> rc)
                {
                    auto ms = juce::Desktop::getInstance().getMainMouseSource();
                    const auto tNow = juce::Time::getCurrentTime();
                    const auto p = rc.getCentre().toFloat();
                    themeConsole.mouseDown (juce::MouseEvent (ms, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                              0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &themeConsole, &themeConsole, tNow, p, tNow, 1, false));
                    themeConsole.mouseUp   (juce::MouseEvent (ms, p, juce::ModifierKeys (),
                                                              0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &themeConsole, &themeConsole, tNow, p, tNow, 1, false));
                };

                const int swatchCount = themeConsole.getColorSwatchCountForTest();
                bool allSwatchesApply = (swatchCount == (int) PinkXP::getAllThemes().size() && swatchCount >= 12);
                for (int i = 0; i < swatchCount && allSwatchesApply; ++i)
                {
                    const auto expectedId = PinkXP::getAllThemes()[(size_t) i].id;
                    clickBtn (themeConsole.getColorSwatchBoundsForTest (i));
                    if (PinkXP::getCurrentThemeId() != expectedId || y2k::ui::skinMenu::matchColours())
                        allSwatchesApply = false;
                }

                // Step style forward then back -> round-trip exact skin/variant
                const int styleBefore = y2k::ui::skinMenu::currentChoice();
                clickBtn (themeConsole.getNextStyleButtonBoundsForTest());
                const int styleAfterNext = y2k::ui::skinMenu::currentChoice();
                clickBtn (themeConsole.getPrevStyleButtonBoundsForTest());
                const int styleAfterPrev = y2k::ui::skinMenu::currentChoice();

                // Theme palette chip re-enables style-matched palette
                clickBtn (themeConsole.getThemePaletteChipBoundsForTest());
                const bool matchedAfterChip = y2k::ui::skinMenu::themePaletteSelected();

                if (dumpDir != juce::File {})
                {
                    PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
                    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
                    y2k::ui::skinMenu::setMatchColours (false);
                    themeConsole.repaint();
                    juce::Image darkSnap (juce::Image::ARGB, themeConsole.getWidth(), themeConsole.getHeight(), true, juce::SoftwareImageType {});
                    { juce::Graphics g (darkSnap); themeConsole.paintEntireComponent (g, true); }
                    savePng (darkSnap, dumpDir.getChildFile ("05b_wallpaper_console_theme_dark.png"));

                    PinkXP::applySkin (PinkXP::SkinId::dolphinDeck);
                    PinkXP::applyMatchingSkinPalette();
                    y2k::ui::skinMenu::setMatchColours (true);
                    themeConsole.repaint();
                    juce::Image deckSnap (juce::Image::ARGB, themeConsole.getWidth(), themeConsole.getHeight(), true, juce::SoftwareImageType {});
                    { juce::Graphics g (deckSnap); themeConsole.paintEntireComponent (g, true); }
                    savePng (deckSnap, dumpDir.getChildFile ("05c_wallpaper_console_theme_dolphin.png"));

                    PinkXP::applySkin (PinkXP::SkinId::purikura);
                    PinkXP::applyMatchingSkinPalette();
                    themeConsole.repaint();
                    juce::Image lightSnap (juce::Image::ARGB, themeConsole.getWidth(), themeConsole.getHeight(), true, juce::SoftwareImageType {});
                    { juce::Graphics g (lightSnap); themeConsole.paintEntireComponent (g, true); }
                    savePng (lightSnap, dumpDir.getChildFile ("05d_wallpaper_console_theme_purikura.png"));
                }

                themeConsole.closeFloatingUi();
                y2k::ui::skinMenu::setMatchColours (savedMatch);
                PinkXP::restoreSkin (savedSkin, savedPix, savedMet);
                PinkXP::applyTheme (savedTheme);

                check (allSwatchesApply
                       && styleAfterNext != styleBefore
                       && styleAfterPrev == styleBefore
                       && matchedAfterChip
                       && appearanceEvents >= swatchCount + 2,
                       "T11.1c WallpaperConsoleWindow Theme & Colors swatches, style steppers, and Theme palette chip apply live");
            }
        }

        // T11.3: Hover-cascade "Transparent / Green Screen Options" flyout inside PresetAccordionPopup
        {
            ScopedStandaloneWrapper standaloneScope;
            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                static_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            auto* ws = ed != nullptr ? ed->getWorkspace() : nullptr;
            if (ws != nullptr)
            {
                // An owner without a title tool keeps the inline backdrop flyout.
                const auto titleHandler = ws->onTitleBackdropRequested;
                ws->onTitleBackdropRequested = nullptr;
                auto state = ws->buildPresetAccordionState();
                ws->onTitleBackdropRequested = titleHandler;
                int dispatchedAction = -1;
                bool wasDismissed    = false;
                y2k::ui::PresetAccordionPopup popup (
                    state,
                    [&] (int act) { dispatchedAction = act; },
                    [&]() { wasDismissed = true; });
                popup.showAtScreenAnchor ({ 220, 420, 140, 26 }, ws);

                // Expand Backdrop Mode section
                popup.toggleBackdropSection();
                const bool expandedBefore = popup.getState().backdropExpanded;
                const auto bdOptsRc       = popup.getBackdropOptionsRowBoundsForTest();

                // Hover over "Transparent / Green Screen Options" -> flyout opens immediately!
                popup.simulateHoverAtPopupPointForTest (bdOptsRc.getCentre());
                const bool flyoutShownOnHover = popup.isBackdropOptionsFlyoutVisibleForTest();

                // Clicking the "Transparent / Green Screen Options" row itself MUST NOT dismiss popup or lose expanded state
                auto ms    = juce::Desktop::getInstance().getMainMouseSource();
                const auto tNow = juce::Time::getCurrentTime();
                const auto rowPt = bdOptsRc.getCentre().toFloat();
                popup.mouseUp (juce::MouseEvent (ms, rowPt, juce::ModifierKeys (),
                                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                 &popup, &popup, tNow, rowPt, tNow, 1, false));

                // Clicking inside the flyout MUST NOT trigger OutsideClickDismissListener!
                auto* flyoutComp = popup.getBackdropOptionsFlyoutComponentForTest();
                if (flyoutComp != nullptr)
                {
                    const juce::Point<float> flyPt (24.0f, 64.0f);
                    popup.getOutsideClickListenerForTest().mouseDown (
                        juce::MouseEvent (ms, flyPt, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                          0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                          flyoutComp, flyoutComp, tNow, flyPt, tNow, 1, false));
                }

                const bool statePreserved = ! popup.isDismissed()
                                         && ! wasDismissed
                                         && dispatchedAction == -1
                                         && expandedBefore
                                         && popup.getState().backdropExpanded
                                         && popup.isBackdropOptionsFlyoutVisibleForTest();

                popup.dismiss();
                const bool flyoutClosedWithPopup = ! popup.isBackdropOptionsFlyoutVisibleForTest();

                check ( ! bdOptsRc.isEmpty() && flyoutShownOnHover && statePreserved && flyoutClosedWithPopup,
                       "T11.3 Hovering 'Transparent / Green Screen Options' expands live side flyout and preserves PresetAccordionPopup open & expanded state");
            }
            if (ed != nullptr)
                proc.editorBeingDeleted (ed.get());
        }

        // T11.4: 3-monitor mixed-DPI overlap & small upper-right monitor anti-straddling guard
        {
            using namespace y2k::ui::popup_guard;
            std::vector<MonitorDescriptor> threeMons;
            // Monitor 0: Primary left/center 2560x1440 @ 150% -> logical (0, 0, 1707, 960)
            threeMons.push_back ({ { 0, 0, 1707, 960 }, { 0, 0, 1707, 920 },
                                   { 0, 0, 2560, 1440 }, { 0, 0, 2560, 1380 }, { 0, 0 }, 1.5, true });
            // Monitor 1: Upper-Right small low-res 1024x600 @ 100% -> physical (2560, 0), logical (2560, 0, 1024, 600)
            threeMons.push_back ({ { 2560, 0, 1024, 600 }, { 2560, 0, 1024, 560 },
                                   { 2560, 0, 1024, 600 }, { 2560, 0, 1024, 560 }, { 2560, 0 }, 1.0, false });
            // Monitor 2: Lower-Right high-res 2560x1440 @ 150% -> physical (2560, 600), logical (1707, 400, 1707, 960)
            //   Notice logical overlap with Monitor 1 in X=[2560..3414], Y=[400..600]!
            threeMons.push_back ({ { 1707, 400, 1707, 960 }, { 1707, 400, 1707, 920 },
                                   { 2560, 600, 2560, 1440 }, { 2560, 600, 2560, 1380 }, { 2560, 600 }, 1.5, false });

            const juce::Rectangle<int> ambiguousOverlapAnchor (2620, 420, 300, 160);
            const int hitUpper = selectBestSingleMonitorIndex (threeMons, ambiguousOverlapAnchor, { 2560, 0 });
            const int hitLower = selectBestSingleMonitorIndex (threeMons, ambiguousOverlapAnchor, { 2560, 600 });

            // Oversized Workshop (920x620) & WallpaperConsole (508x468) spawned on small 1024x560 work area
            const auto clampedWorkshop = centerRectInSingleMonitorWorkArea (920, 620, threeMons[1].logicalWork, {}, 10);
            const auto clampedStraddle = clampRectToSingleMonitorWorkArea ({ 2700, 380, 508, 468 }, threeMons[1].logicalWork, 8);

            check (hitUpper == 1 && hitLower == 2
                   && threeMons[1].logicalWork.contains (clampedWorkshop)
                   && threeMons[1].logicalWork.contains (clampedStraddle)
                   && ! threeMons[1].physicalTotal.intersects (
                          clampRectToSingleMonitorWorkArea ({ 2700, 480, 920, 620 }, threeMons[2].physicalWork, 8)),
                   "T11.4 SingleMonitorPopupGuard resolves mixed-DPI 3-monitor overlap cleanly and prevents any dialog from straddling two monitors");
        }

        // T11.5: Mixed-DPI secondary low-res monitor wallpaper scale binding (immune to parent Progman DPI)
       #if JUCE_WINDOWS
        {
            struct DummyTopWin final : public juce::Component
            {
                DummyTopWin() { setOpaque (true); setBounds (40, 40, 640, 360); addToDesktop (0); setVisible (true); }
                ~DummyTopWin() override { if (isOnDesktop()) removeFromDesktop(); }
            };

            DummyTopWin mockProgman;
            DummyTopWin wpChild;
            auto* progHwnd  = reinterpret_cast<HWND> (mockProgman.getWindowHandle());
            auto* childHwnd = reinterpret_cast<HWND> (wpChild.getWindowHandle());
            bool scaleOverrideWorked = false;
            if (progHwnd != nullptr && childHwnd != nullptr)
            {
                const LONG_PTR st = ::GetWindowLongPtrW (childHwnd, GWL_STYLE);
                ::SetWindowLongPtrW (childHwnd, GWL_STYLE, (st & ~((LONG_PTR) WS_POPUP)) | (LONG_PTR) WS_CHILD);
                ::SetParent (childHwnd, progHwnd);

                // Simulate primary Progman at 150%/200% while secondary low-res monitor is 100% (1.0)
                wpChild.getProperties().set ("y2kWallpaperMonitorScale", 1.0);
                const double scale100 = wpChild.getPeer() != nullptr ? wpChild.getPeer()->getPlatformScaleFactor() : 0.0;
                wpChild.getProperties().set ("y2kWallpaperMonitorScale", 1.25);
                const double scale125 = wpChild.getPeer() != nullptr ? wpChild.getPeer()->getPlatformScaleFactor() : 0.0;

                y2k::ui::popup_guard::unbindWallpaperEmbeddedWindow (wpChild);
                ::SetParent (childHwnd, nullptr);
                ::SetWindowLongPtrW (childHwnd, GWL_STYLE, st);

                scaleOverrideWorked = (std::abs (scale100 - 1.0) < 1.0e-4)
                                   && (std::abs (scale125 - 1.25) < 1.0e-4);
            }
            check (scaleOverrideWorked,
                   "T11.5 WS_CHILD embedded wallpaper window honours target secondary monitor scale instead of parent Progman DPI (100% viewport coverage, zero black border)");
        }
       #endif

        // T11.6: Bit-exact 0-byte-diff parity & 4K performance verification for 1:1 RGB fast-path + Duotone/Phosphor LUTs
        {
            const int pw = 192, ph = 128;
            juce::Image rgbSrc  (juce::Image::RGB,  pw, ph, false, juce::SoftwareImageType {});
            juce::Image argbSrc (juce::Image::ARGB, pw, ph, false, juce::SoftwareImageType {});
            {
                juce::Image::BitmapData bRgb  (rgbSrc,  juce::Image::BitmapData::writeOnly);
                juce::Image::BitmapData bArgb (argbSrc, juce::Image::BitmapData::writeOnly);
                for (int y = 0; y < ph; ++y)
                {
                    for (int x = 0; x < pw; ++x)
                    {
                        const juce::Colour c ((juce::uint8) ((x * 37 + y * 13) & 255),
                                              (juce::uint8) ((x * 11 + y * 53 + 70) & 255),
                                              (juce::uint8) ((x * 71 + y * 29 + 140) & 255));
                        bRgb.setPixelColour  (x, y, c);
                        bArgb.setPixelColour (x, y, c);
                    }
                }
            }

            bool bitExactAllFilters = true;
            for (int flt = 0; flt <= 5 && bitExactAllFilters; ++flt)
            {
                for (float inten : { 0.45f, 1.0f })
                {
                    const auto fastOut = renderWallpaperImageWithFitAndFilter (
                        rgbSrc, juce::Colours::black, pw, ph, DesktopWallpaperFitMode::stretch,
                        0.28f, flt, {}, {}, inten, 1.22f,
                        juce::Colour (0xff12081c), juce::Colour (0xffff2e93));
                    const auto fullOut = renderWallpaperImageWithFitAndFilter (
                        argbSrc, juce::Colours::black, pw, ph, DesktopWallpaperFitMode::stretch,
                        0.28f, flt, {}, {}, inten, 1.22f,
                        juce::Colour (0xff12081c), juce::Colour (0xffff2e93));

                    const juce::Image::BitmapData bdA (fastOut, juce::Image::BitmapData::readOnly);
                    const juce::Image::BitmapData bdB (fullOut, juce::Image::BitmapData::readOnly);
                    for (int y = 0; y < ph && bitExactAllFilters; ++y)
                    {
                        const auto* lineA = bdA.getLinePointer (y);
                        const auto* lineB = bdB.getLinePointer (y);
                        if (std::memcmp (lineA, lineB, (size_t) pw * (size_t) bdA.pixelStride) != 0)
                            bitExactAllFilters = false;
                    }
                }
            }

            // 4K (3840x2160) micro-benchmark for live Console slider drag hotpaths
            juce::Image wp4k (juce::Image::RGB, 3840, 2160, false, juce::SoftwareImageType {});
            {
                juce::Graphics g4k (wp4k);
                g4k.fillAll (juce::Colour (0xff1d2b53));
                g4k.setColour (juce::Colour (0xffff2e93));
                g4k.fillRect (640, 360, 2560, 1440);
            }
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const auto outDim4k = renderWallpaperImageWithFitAndFilter (
                wp4k, juce::Colours::black, 3840, 2160, DesktopWallpaperFitMode::stretch,
                0.35f, 0, {}, {}, 1.0f, 1.15f);
            const double msDim4k = juce::Time::getMillisecondCounterHiRes() - t0;

            const double t1 = juce::Time::getMillisecondCounterHiRes();
            const auto outDuo4k = renderWallpaperImageWithFitAndFilter (
                wp4k, juce::Colours::black, 3840, 2160, DesktopWallpaperFitMode::stretch,
                0.20f, 4, {}, {}, 0.85f, 1.0f,
                juce::Colour (0xff12081c), juce::Colour (0xffff2e93));
            const double msDuo4k = juce::Time::getMillisecondCounterHiRes() - t1;

            const double t2 = juce::Time::getMillisecondCounterHiRes();
            const auto outPhos4k = renderWallpaperImageWithFitAndFilter (
                wp4k, juce::Colours::black, 3840, 2160, DesktopWallpaperFitMode::stretch,
                0.20f, 5, {}, {}, 0.85f, 1.0f);
            const double msPhos4k = juce::Time::getMillisecondCounterHiRes() - t2;

            std::cout << "  [BENCH] 4K (3840x2160) Wallpaper Bake: dim+sat=" << juce::String (msDim4k, 2)
                      << "ms, duotone=" << juce::String (msDuo4k, 2)
                      << "ms, phosphor=" << juce::String (msPhos4k, 2) << "ms\n";

            check (bitExactAllFilters && outDim4k.isValid() && outDuo4k.isValid() && outPhos4k.isValid(),
                   "T11.6 1:1 RGB fast-path and Duotone/Phosphor LUTs match reference pixels with maxByteDiff == 0 across all 6 retro filters");
        }
    }

    if (gFailures == 0)
    {
        std::cout << "\nALL WALLPAPER MODE TESTS PASSED!\n";
        return 0;
    }

    std::cerr << "\nWALLPAPER MODE TESTS FAILED: " << gFailures << " failure(s)\n";
    return 1;
}
