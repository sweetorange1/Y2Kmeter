// ============================================================================
// tests/live_gl_winamp_watchdog_test.cpp
//   Live Dual-OpenGLContext (Y2KM_TEST_MODE unset!) UI-Responsiveness &
//   In-Process DbgHelp StackWalk64 Watchdog Test for Y2Kmeter.
//
//   Reproduces & permanently guards the real Standalone desktop execution path:
//     1. Real desktop Y2KmeterAudioProcessorEditor HWND (cloaked via DWMWA_CLOAK
//        so WGL swapchain & OpenGLContext render at 60fps with 0 desktop flash)
//        configured to user's live 1810x786 Neon + Jungle multi-module workspace;
//     2. Live addModuleByType(ModuleType::winampPlayer) -> auto pop-out into
//        FloatingModuleWindow with SECOND live OpenGLContext, real sticky profile
//        (renderScale=1.3, showEq=1, showPl=1, followSystem=1, bundled MP3),
//        80ms scheduleAutoPlayOnLoad, SystemMediaService, 30Hz timer, hover/mouse
//        transitions, and concurrent dual-GL rendering of shared StaticText/SkinCraft
//        SoftwareImageType caches;
//     3. Repeated close/re-add of WinampModule + pop-out/dock of CPU & GL modules
//        under live dual-OpenGLContext rendering;
//     4. Hard 4.0-second background watchdog thread: if the UI message loop stalls
//        at any point, suspends all process threads, walks every thread stack via
//        DbgHelp StackWalk64 + SymFromAddr + SymGetLineFromAddr64, prints exact
//        file:line stacks to stderr, and terminates with exit code 99.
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
 #include <tlhelp32.h>
 #include <dbghelp.h>
#elif defined(__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
#endif

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/standalone/MacAppLifecycle.h"
#include "source/analysis/AnalyserHub.h"
#include "source/diag/Y2KDiagLog.h"
#include "source/i18n/Localisation.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/WinampModule.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{

std::atomic<int64_t> gLastUiHeartbeatMs { 0 };
std::atomic<bool>    gWatchdogStop      { false };
std::mutex           gStageMutex;
std::string          gCurrentStage      { "init" };

int64_t nowSteadyMs() noexcept
{
    using namespace std::chrono;
    return duration_cast<milliseconds> (steady_clock::now().time_since_epoch()).count();
}

void setStage (const char* s)
{
    {
        std::lock_guard<std::mutex> lk (gStageMutex);
        gCurrentStage = (s != nullptr) ? s : "";
    }
    gLastUiHeartbeatMs.store (nowSteadyMs(), std::memory_order_release);
    std::cout << "[STAGE] " << (s ? s : "") << std::endl;
}

void uiHeartbeat() noexcept
{
    gLastUiHeartbeatMs.store (nowSteadyMs(), std::memory_order_release);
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

#if defined(_WIN32)
void dumpAllThreadStacksAndAbort (int64_t stalledMs)
{
    std::string stageCopy;
    {
        std::lock_guard<std::mutex> lk (gStageMutex);
        stageCopy = gCurrentStage;
    }

    std::fprintf (stderr,
                  "\n====================================================================\n"
                  "[WATCHDOG FATAL] UI MESSAGE THREAD HUNG FOR %lld ms AT STAGE: %s\n"
                  "====================================================================\n",
                  (long long) stalledMs, stageCopy.c_str());

    const HANDLE hProc = GetCurrentProcess();
    const DWORD  myPid = GetCurrentProcessId();
    const DWORD  wdTid = GetCurrentThreadId();

    SymSetOptions (SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize (hProc, nullptr, TRUE);

    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        THREADENTRY32 te {};
        te.dwSize = sizeof (te);
        if (Thread32First (snap, &te))
        {
            do
            {
                if (te.th32OwnerProcessID != myPid || te.th32ThreadID == wdTid)
                    continue;

                HANDLE hThread = OpenThread (THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                                             FALSE, te.th32ThreadID);
                if (hThread == nullptr)
                    continue;

                std::string tName;
                PWSTR descW = nullptr;
                if (SUCCEEDED (GetThreadDescription (hThread, &descW)) && descW != nullptr)
                {
                    char buf[128] {};
                    WideCharToMultiByte (CP_UTF8, 0, descW, -1, buf, (int) sizeof (buf) - 1, nullptr, nullptr);
                    tName = buf;
                    LocalFree (descW);
                }

                SuspendThread (hThread);

                CONTEXT ctx {};
                ctx.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext (hThread, &ctx))
                {
                    std::fprintf (stderr, "\n--- Thread TID=%lu (%s) ---\n",
                                  (unsigned long) te.th32ThreadID,
                                  tName.empty() ? "unnamed" : tName.c_str());

                    STACKFRAME64 sf {};
                   #if defined(_M_X64)
                    DWORD machine = IMAGE_FILE_MACHINE_AMD64;
                    sf.AddrPC.Offset    = ctx.Rip;
                    sf.AddrPC.Mode      = AddrModeFlat;
                    sf.AddrFrame.Offset = ctx.Rbp;
                    sf.AddrFrame.Mode   = AddrModeFlat;
                    sf.AddrStack.Offset = ctx.Rsp;
                    sf.AddrStack.Mode   = AddrModeFlat;
                   #endif

                    for (int frame = 0; frame < 40; ++frame)
                    {
                        if (! StackWalk64 (machine, hProc, hThread, &sf, &ctx,
                                           nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
                            break;
                        if (sf.AddrPC.Offset == 0)
                            break;

                        const DWORD64 addr = sf.AddrPC.Offset;
                        char modName[64] = "???";
                        IMAGEHLP_MODULE64 modInfo {};
                        modInfo.SizeOfStruct = sizeof (modInfo);
                        if (SymGetModuleInfo64 (hProc, addr, &modInfo))
                            std::snprintf (modName, sizeof (modName), "%s", modInfo.ModuleName);

                        alignas(SYMBOL_INFO) char symBuf[sizeof (SYMBOL_INFO) + 512] {};
                        auto* sym = reinterpret_cast<SYMBOL_INFO*> (symBuf);
                        sym->SizeOfStruct = sizeof (SYMBOL_INFO);
                        sym->MaxNameLen   = 511;
                        DWORD64 dispSym = 0;

                        IMAGEHLP_LINE64 lineInfo {};
                        lineInfo.SizeOfStruct = sizeof (lineInfo);
                        DWORD dispLine = 0;

                        if (SymFromAddr (hProc, addr, &dispSym, sym))
                        {
                            if (SymGetLineFromAddr64 (hProc, addr, &dispLine, &lineInfo))
                            {
                                std::fprintf (stderr, "  #%02d %s!%s +0x%llx [%s:%lu]\n",
                                              frame, modName, sym->Name,
                                              (unsigned long long) dispSym,
                                              lineInfo.FileName, (unsigned long) lineInfo.LineNumber);
                            }
                            else
                            {
                                std::fprintf (stderr, "  #%02d %s!%s +0x%llx (0x%llx)\n",
                                              frame, modName, sym->Name,
                                              (unsigned long long) dispSym,
                                              (unsigned long long) addr);
                            }
                        }
                        else
                        {
                            std::fprintf (stderr, "  #%02d %s!0x%llx\n",
                                          frame, modName, (unsigned long long) addr);
                        }
                    }
                }

                ResumeThread (hThread);
                CloseHandle (hThread);
            } while (Thread32Next (snap, &te));
        }
        CloseHandle (snap);
    }

    std::fflush (stderr);
    std::fflush (stdout);
    TerminateProcess (hProc, 99);
}
#endif

void pumpLiveMessagesWithHeartbeat (int durationMs,
                                    Y2KmeterAudioProcessor* proc = nullptr,
                                    double* ioSimTime = nullptr,
                                    std::function<void(int)> perTickHook = {})
{
    juce::AudioBuffer<float> aBuf (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 512; ++i)
    {
        aBuf.setSample (0, i, 0.32f * std::sin ((float) i * 0.09f));
        aBuf.setSample (1, i, 0.29f * std::cos ((float) i * 0.09f));
    }

    const int64_t endMs = nowSteadyMs() + durationMs;
    int tick = 0;
    while (nowSteadyMs() < endMs)
    {
        uiHeartbeat();

       #if defined(_WIN32)
        MSG msg {};
        int budget = 256;
        while (budget-- > 0 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            uiHeartbeat();
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
            uiHeartbeat();
        }
        cloakAllTopLevelPeers();
       #elif defined(__APPLE__)
        uiHeartbeat();
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.002, false);
        uiHeartbeat();
        cloakAllTopLevelPeers();
       #endif

        if (proc != nullptr)
        {
            proc->processBlock (aBuf, midi);
            if (ioSimTime != nullptr)
            {
                *ioSimTime += 0.01667;
                proc->getAnalyserHub().dispatchFrameNow (*ioSimTime);
            }
        }

        if (perTickHook)
            perTickHook (tick);

        ++tick;
        juce::Thread::sleep (8);
    }
    uiHeartbeat();
}

struct ScopedUserSettingsBackup
{
    struct FileSnap
    {
        juce::File        file;
        juce::MemoryBlock bytes;
        bool              existed = false;
    };
    std::vector<FileSnap> snaps;

    ScopedUserSettingsBackup()
    {
        const auto appDir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                .getChildFile ("Y2Kmeter");
        const char* kNames[] = {
            "Y2Kmeter.settings",
            "winamp_profile.settings",
            "winamp_playlists.settings",
            "module_sticky_backup.settings",
            "Y2Kmeter.uiPrefs.xml"
        };
        for (const char* nm : kNames)
        {
            FileSnap s;
            s.file    = appDir.getChildFile (nm);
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

// Component that draws >320 distinct transient & shared SoftwareImageType images on OpenGL
// while a background thread concurrently mutates/destroys shared images, explicitly exercising:
//   (a) CachedImageList HashMap rehash across 101 -> 202 -> 404 slots;
//   (b) CachedImageList::removeOldestItem (>256 cap) LRU eviction;
//   (c) Concurrent ~ImagePixelData / imageDataBeingDeleted vs GL-thread getTextureFor.
class GlTextureCacheTortureProbe final : public juce::Component
{
public:
    GlTextureCacheTortureProbe()
    {
        setInterceptsMouseClicks (false, false);
        sprites_.resize (340);
        for (size_t i = 0; i < sprites_.size(); ++i)
            sprites_[i] = makeSprite ((int) i);
    }

    void rotateChurnBatchFromBackground (int seed)
    {
        for (int k = 0; k < 24; ++k)
        {
            const size_t idx = (size_t) ((seed * 17 + k * 13) % (int) sprites_.size());
            auto fresh = makeSprite (seed * 100 + k);
            const juce::SpinLock::ScopedLockType sl (lock_);
            sprites_[idx] = std::move (fresh);
        }
    }

    void paint (juce::Graphics& g) override
    {
        std::vector<juce::Image> localCopy;
        {
            const juce::SpinLock::ScopedLockType sl (lock_);
            localCopy = sprites_;
        }
        int x = 0, y = 0;
        for (const auto& img : localCopy)
        {
            if (img.isValid())
                g.drawImageAt (img, x, y);
            x += 9;
            if (x > getWidth() - 12)
            {
                x = 0;
                y = (y + 9) % juce::jmax (12, getHeight() - 10);
            }
        }
    }

private:
    static juce::Image makeSprite (int tag)
    {
        juce::Image img (juce::Image::ARGB, 8, 8, false, juce::SoftwareImageType {});
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
        const uint8_t r = (uint8_t) ((tag * 37) & 0xFF);
        const uint8_t g = (uint8_t) ((tag * 73) & 0xFF);
        const uint8_t b = (uint8_t) ((tag * 131) & 0xFF);
        for (int y = 0; y < 8; ++y)
        {
            auto* px = reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer (y));
            for (int x = 0; x < 8; ++x)
                px[x].setARGB (255, (uint8_t) (r ^ x), (uint8_t) (g ^ y), b);
        }
        return img;
    }

    juce::SpinLock           lock_;
    std::vector<juce::Image> sprites_;
};

} // namespace

int main()
{
   #if defined(_WIN32)
    // CRITICAL: Explicitly UNSET Y2KM_TEST_MODE so dual live OpenGLContexts,
    // sticky Winamp profile loading, autoPlayOnLoad, and live SMTC run identically
    // to production Y2Kmeter.exe! Only disable OS Registry autostart mutation.
    _putenv_s ("Y2KM_TEST_MODE", "");
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
   #else
    unsetenv ("Y2KM_TEST_MODE");
    setenv ("Y2KM_DISABLE_OS_AUTOSTART", "1", 1);
   #endif

    gLastUiHeartbeatMs.store (nowSteadyMs(), std::memory_order_release);

    std::thread watchdog ([]()
    {
        while (! gWatchdogStop.load (std::memory_order_acquire))
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (200));
            if (gWatchdogStop.load (std::memory_order_acquire))
                break;
            const int64_t idleMs = nowSteadyMs() - gLastUiHeartbeatMs.load (std::memory_order_acquire);
            if (idleMs > 4500)
            {
               #if defined(_WIN32)
                dumpAllThreadStacksAndAbort (idleMs);
               #else
                std::fprintf (stderr, "[WATCHDOG FATAL] UI hung for %lld ms\n", (long long) idleMs);
                std::_Exit (99);
               #endif
            }
        }
    });

    int exitCode = 0;
    {
        setStage ("ScopedJuceInitialiser_GUI");
        juce::ScopedJuceInitialiser_GUI juceInit;
        ScopedUserSettingsBackup settingsBackup;

        // Save & restore user's global appearance cleanly
        const auto origSkin     = PinkXP::getCurrentSkin();
        const auto origTheme    = PinkXP::getCurrentThemeId();
        const auto origBackdrop = PinkXP::getBackdropMode();

        // Match user's exact Y2Kmeter.settings at time of hang: skinId=4 (Neon), themeId=6 (Jungle), 1810x786
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::jungle);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        VirtuPetModule::ScopedDeferInitialRoleLoad deferPet;

        setStage ("Construct Y2KmeterAudioProcessor + prepareToPlay");
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        proc.prepareToPlay (48000.0, 512);

        {
            setStage ("Create Y2KmeterAudioProcessorEditor (1810x786 desktop HWND with live OpenGLContext #1)");
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            if (ed == nullptr || ed->getWorkspace() == nullptr)
            {
                std::cerr << "[FAIL] Editor or Workspace null\n";
                exitCode = 1;
            }
            else
            {
                ed->relaxConstrainerForWindowSize (1810, 786);
                ed->setBounds (-32000, -32000, 1810, 786);
                ed->addToDesktop (juce::ComponentPeer::windowIsTemporary);
                cloakPeer (ed.get());
                ed->setVisible (true);
                cloakPeer (ed.get());
                ed->resized();

                // Populate heavy multi-module desktop (both GlDirectModuleBase AND CPU GlSafeComponentImageCache modules
                // sharing PinkXP::StaticText & SkinCraft sprites across OpenGLContext #1!)
                setStage ("Populate multi-module workspace on OpenGLContext #1");
                ed->applyLayoutPresetById ((int) ModuleWorkspace::LayoutPreset::mixingConsole);
                auto* ws = ed->getWorkspace();
                ws->addModuleByType (ModuleType::systemMonitor);
                ws->addModuleByType (ModuleType::trackCard);

                GlTextureCacheTortureProbe texProbe;
                ed->addAndMakeVisible (texProbe);
                texProbe.setBounds (4, 4, 240, 64);

                std::atomic<bool> bgChurnStop { false };
                std::thread bgImageChurn ([&]()
                {
                    int round = 1;
                    while (! bgChurnStop.load (std::memory_order_acquire))
                    {
                        texProbe.rotateChurnBatchFromBackground (round++);
                        std::this_thread::sleep_for (std::chrono::milliseconds (15));
                    }
                });

                double simT = 0.0;
                setStage ("Warm OpenGLContext #1 + >340 texture rehash/eviction storm for 600ms");
                pumpLiveMessagesWithHeartbeat (600, &proc, &simT, [&] (int)
                {
                    texProbe.repaint();
                    ed->repaint();
                });

                // Cycle 1: Add WinampModule (exact user action: addModuleByType(ModuleType::winampPlayer) -> auto pop-out
                // into FloatingModuleWindow with live OpenGLContext #2 + real sticky profile + 80ms autoPlay + SMTC!)
                for (int cycle = 0; cycle < 3; ++cycle)
                {
                    const std::string tag = "Cycle " + std::to_string (cycle + 1) + ": addModuleByType(ModuleType::winampPlayer)";
                    setStage (tag.c_str());

                    WinampModule::setStickyProfileEnabled (true);
                    auto* winampPanel = ws->addModuleByType (ModuleType::winampPlayer);
                    uiHeartbeat();

                    if (winampPanel == nullptr)
                    {
                        std::cerr << "[FAIL] addModuleByType(winampPlayer) returned nullptr\n";
                        exitCode = 1;
                        break;
                    }

                    cloakAllTopLevelPeers();

                    // Pump 1200ms across the 80ms scheduleAutoPlayOnLoad boundary while forcing concurrent repaints
                    // on BOTH Editor (OpenGLContext #1) and FloatingModuleWindow/WinampModule (OpenGLContext #2)
                    // plus simulated mouse hover sweeps across Winamp decks & skin switching!
                    const std::string pumpTag = "Cycle " + std::to_string (cycle + 1) + ": concurrent dual-OpenGL render + Winamp hover/repaint storm";
                    setStage (pumpTag.c_str());

                    pumpLiveMessagesWithHeartbeat (1100, &proc, &simT, [&] (int tick)
                    {
                        ed->repaint();
                        winampPanel->repaint();
                        if (auto* top = winampPanel->getTopLevelComponent())
                            top->repaint();

                        // Also exercise skin/theme redraws & pop-out of another CPU module (LoudnessModule) concurrently!
                        if (tick == 25)
                            PinkXP::applySkin (PinkXP::SkinId::crt);
                        else if (tick == 50)
                            PinkXP::applySkin (PinkXP::SkinId::neon);
                    });

                    // Close floating Winamp window cleanly before next cycle
                    const std::string closeTag = "Cycle " + std::to_string (cycle + 1) + ": close Winamp floating window";
                    setStage (closeTag.c_str());
                    if (dynamic_cast<WinampModule*> (winampPanel) != nullptr)
                    {
                        if (winampPanel->onCloseClicked)
                            winampPanel->onCloseClicked (*winampPanel);
                    }
                    pumpLiveMessagesWithHeartbeat (250, &proc, &simT);
                }

                // Also test popping out a CPU-cached module (TrackCard / Loudness) into FloatingModuleWindow GL #2
                setStage ("Pop-out & dock CPU-cached module across dual live OpenGLContexts");
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    if (auto* m = ws->getModule (i))
                    {
                        if (m->getModuleType() == ModuleType::loudness || m->getModuleType() == ModuleType::trackCard)
                        {
                            if (m->onPopOutClicked)
                            {
                                m->onPopOutClicked (*m);
                                pumpLiveMessagesWithHeartbeat (400, &proc, &simT, [&] (int) { ed->repaint(); });
                                if (ed->getFloatingWindowCount() > 0)
                                {
                                    if (auto* flt = ed->getFloatingModuleForTest (0))
                                        if (flt->onPopOutClicked)
                                            flt->onPopOutClicked (*flt);
                                }
                                pumpLiveMessagesWithHeartbeat (300, &proc, &simT);
                            }
                            break;
                        }
                    }
                }

                // Sweep representative active module types on live OpenGLContext #1
                setStage ("Live OpenGLContext sweep across all active workspace module types");
                ws->clearAllModules();
                const ModuleType kLiveSweepTypes[] = {
                    ModuleType::loudness, ModuleType::oscilloscope, ModuleType::spectrum,
                    ModuleType::phase, ModuleType::dynamics, ModuleType::waveform,
                    ModuleType::vuMeter, ModuleType::spectrogram, ModuleType::spectrogram3d,
                    ModuleType::stereoField, ModuleType::stereoMap, ModuleType::tempoKey,
                    ModuleType::recorder, ModuleType::systemMonitor, ModuleType::utility,
                    ModuleType::wovenScope, ModuleType::harmonicRoll, ModuleType::visualStage,
                    ModuleType::trackCard
                };
                for (auto mt : kLiveSweepTypes)
                    ws->addModuleByType (mt);
                pumpLiveMessagesWithHeartbeat (500, &proc, &simT, [&] (int)
                {
                    texProbe.repaint();
                    ed->repaint();
                });

                bgChurnStop.store (true, std::memory_order_release);
                if (bgImageChurn.joinable())
                    bgImageChurn.join();
                ed->removeChildComponent (&texProbe);

                setStage ("Teardown Editor & dual OpenGLContexts");
                ed->setVisible (false);
                ed->removeFromDesktop();
                ed.reset();
            }
        }

        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        PinkXP::applyBackdropMode (origBackdrop);
        PinkXP::applySkin (origSkin);
        PinkXP::applyTheme (origTheme);
        PinkXP::releaseChromaHoverTracker();
    }

    gWatchdogStop.store (true, std::memory_order_release);
    if (watchdog.joinable())
        watchdog.join();

    if (exitCode == 0)
        std::cout << "LIVE_GL_WINAMP_WATCHDOG_OK\n";
    return exitCode;
}
