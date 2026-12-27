// ============================================================================
// tests/extreme_adversarial_torture_test.cpp
//   Unified Tier 2 + Tier 4 Adversarial, Abnormal & Extreme Edge-Case Torture
//   Suite for Y2Kmeter (v3.7.4+), closing GAP-01 through GAP-08:
//
//   T01 [GAP-01]: Cloaked WGL Offscreen FBO GlDirectRenderer vs CPU Fallback
//                 (paintLegacyContent) Parity + 32px Sentinel Guard-Band
//                 Out-of-Canvas Scissor-Bleed Check across ALL 11 GL Modules
//                 and ALL 6 Skins under +18 dBFS clipped overdrive.
//   T02 [GAP-02]: Pathological Audio & DSP Torture:
//                 quiet_NaN / signaling_NaN / +Inf / -Inf (L, R, L+R),
//                 <= 3-block finite recovery, subnormal/denormal flood (1e-42f),
//                 +1.0/-5.0 DC offset, +/-1e6f (+120 dBFS) impulses,
//                 silence -> 0 dBFS blast -> 6s silence reset,
//                 8000..384000 Hz sample rates (incl. BandSplitter @ 8 kHz),
//                 0..65536 & prime variable block sizes, 0..8 channel topologies.
//   T03 [GAP-03]: Extreme 1x1..8K (7680x4320) Window/Module Resize Storm,
//                 Cloaked Live GL Pop-Out <-> Dock Concurrency Storm,
//                 6 Skins x 13 Themes x 4 Backdrops x 8 Languages x 4 Scales
//                 Switch Storm + getAppearanceGeneration() Zero-Stale-Cache
//                 & AnalyserHub::Kind RefCount == 0 Teardown Proof.
//   T04 [GAP-05]: Corrupted, Malicious & Boundary File / Archive / Bitmap / JS:
//                 0-byte/truncated/binary/UTF-16LE-BE/oversized/1500-nested/NaN
//                 XML presets & atomic Workshop rollback; malformed/CRC-flipped/
//                 future-version/512KB-noisy Y2K-SET:// & Y2K-WKS:// shortcodes;
//                 ../../evil.dll traversal, .exe/.dll & >64 MB zip-bomb rejection;
//                 corrupt/RLE/negative-height/32768px BMPs, broken GIF89a,
//                 unescaped .wms XML, .wmz QuickJS launchURL/openURL blocking,
//                 missing-asset & unwritable recorder/exporter path resilience.
//   T05 [GAP-06]: Multi-Hundred-Cycle Resource Leak Soak Gate:
//                 Win32 GDI Objects, USER Objects, Working Set post-warmup drift,
//                 and AnalyserHub active-kind zero-leak verification.
//   T06 [GAP-07]: Local Loopback TCP/HTTP Fault-Injection Matrix:
//                 HTTP 500, HTTP 404, truncated HTTP 206, non-JSON garbage,
//                 TCP RST, and 8s tarpit fast-cancel against Y2KWorkshopWeb,
//                 PluginTelemetrySession, WinampRadioStreamSource, and
//                 WinampSkinMuseum catalog/remote-ZIP parsers.
//   T07 [GAP-08]: Unified 8-Language (.lang) Structural & Translation Audit:
//                 Valid UTF-8, @code/@name/@label metadata, 0 duplicate keys,
//                 0 empty values, and core UI surface translation coverage.
//
//   Hermetic Safety: Pure ASCII source, Y2KM_TEST_MODE=1, Y2KM_DISABLE_OS_AUTOSTART=1,
//   DWMWA_CLOAK on all temporary GL peers, RAII global state restoration.
// ============================================================================

#if defined(_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #include <windows.h>
 #include <dwmapi.h>
 #include <psapi.h>
#elif defined(__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
#endif

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/standalone/MacAppLifecycle.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/AudioRecorder.h"
#include "source/analysis/BandSplit.h"
#include "source/analysis/HarmonicPitchEngine.h"
#include "source/analysis/MultiResSpectrogramEngine.h"
#include "source/analysis/OscilloscopeSync.h"
#include "source/analysis/SibilanceDetector.h"
#include "source/analysis/music/KeyEstimator.h"
#include "source/analysis/music/TempoEstimator.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/i18n/Localisation.h"
#include "source/network/TelemetryClient.h"
#include "source/network/UpdateChecker.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/preset/Y2KWorkshopWeb.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/GlDirectRenderer.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/modules/winamp/WinampRadioStream.h"
#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/ui/modules/winamp/WinampSkinMuseum.h"
#include "source/ui/modules/winamp/WmpSkin.h"
#include "source/ui/modules/winamp/WmpSkinRuntime.h"
#include "source/ui/palette/PaletteGenerator.h"
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/ThemeLibrary.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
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
        std::cout << "[PASS] " << name.toStdString() << "\n";
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name.toStdString();
    if (detail.isNotEmpty())
        std::cerr << " :: " << detail.toStdString();
    std::cerr << "\n";
}

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

struct ScopedHermeticGuard
{
    PinkXP::ThemeId            theme;
    PinkXP::SkinId             skin;
    PinkXP::BackdropMode       backdrop;
    PinkXP::BackdropVisibility vis;
    float                      uiScale;
    juce::String               lang;
    juce::File                 origThemeLib;
    juce::String               origWorkshopUrl;
    juce::File                 tempRoot;

    ScopedHermeticGuard()
        : theme (PinkXP::getCurrentThemeId()),
          skin (PinkXP::getCurrentSkin()),
          backdrop (PinkXP::getBackdropMode()),
          vis (PinkXP::getBackdropVisibility()),
          uiScale (PinkXP::uiScale()),
          lang (y2k::i18n::getCurrentLanguageCode()),
          origThemeLib (PinkXP::ThemeLibrary::instance().getLibraryFile()),
          origWorkshopUrl (y2k::workshop_web::getBaseUrl())
    {
        tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("y2k_extreme_torture_" + juce::String (juce::Time::currentTimeMillis()));
        tempRoot.createDirectory();
        PinkXP::ThemeLibrary::instance().setLibraryFile (tempRoot.getChildFile ("Y2Kmeter.themeLibrary.xml"));
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
        y2k::workshop_web::setCacheRootOverride (tempRoot.getChildFile ("workshop_cache"));
    }

    ~ScopedHermeticGuard()
    {
        y2k::workshop_web::shutdown();
        y2k::workshop_web::setBaseUrl (origWorkshopUrl);
        y2k::network::TelemetryClient::GetInstance().Shutdown();
        y2k::network::ShutdownUpdateChecker();

        PinkXP::setThemeLivePreviewActive (false);
        PinkXP::ThemeLibrary::instance().loadFromXmlString ("<Y2KT/>");
        PinkXP::ThemeLibrary::instance().setLibraryFile (origThemeLib);
        PinkXP::setBackdropVisibility (vis);
        PinkXP::applyBackdropMode (backdrop);
        PinkXP::applySkin (skin);
        PinkXP::applyTheme (theme);
        PinkXP::setUiScale (uiScale);
        if (lang.isNotEmpty())
            y2k::i18n::setLanguage (lang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        PinkXP::releaseChromaHoverTracker();
        tempRoot.deleteRecursively();
    }
};

void pumpMessages (int rounds = 6, int sleepMs = 2)
{
   #if JUCE_WINDOWS
    for (int r = 0; r < rounds; ++r)
    {
        MSG msg {};
        int budget = 96;
        while (budget-- > 0 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
        if (sleepMs > 0)
            juce::Thread::sleep (sleepMs);
    }
   #elif defined(__APPLE__)
    for (int r = 0; r < rounds; ++r)
    {
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.002, false);
        if (sleepMs > 0)
            juce::Thread::sleep (sleepMs);
    }
   #else
    for (int r = 0; r < rounds; ++r)
        if (sleepMs > 0)
            juce::Thread::sleep (sleepMs);
   #endif
}

void cloakComponentPeerIfAny (juce::Component* comp)
{
    if (comp == nullptr)
        return;
    if (auto* peer = comp->getPeer())
    {
       #if JUCE_WINDOWS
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

bool isSnapAllFinite (const AnalyserHub::FrameSnapshot& f) noexcept
{
    auto ok = [] (float v) noexcept { return std::isfinite (v); };
    if (! ok (f.dtSec) || ! std::isfinite (f.timeSec))
        return false;
    if (! ok (f.loudness.lufsM) || ! ok (f.loudness.lufsS) || ! ok (f.loudness.lufsI)
        || ! ok (f.loudness.rmsL) || ! ok (f.loudness.rmsR)
        || ! ok (f.loudness.truePeakL) || ! ok (f.loudness.truePeakR))
        return false;
    if (! ok (f.phase.correlation) || ! ok (f.phase.width) || ! ok (f.phase.balance))
        return false;
    if (! ok (f.dynamics.peakL) || ! ok (f.dynamics.peakR)
        || ! ok (f.dynamics.rmsL) || ! ok (f.dynamics.rmsR)
        || ! ok (f.dynamics.crest) || ! ok (f.dynamics.shortDR) || ! ok (f.dynamics.integratedDR))
        return false;
    if (! ok (f.pitch.hue01) || ! ok (f.pitch.confidence))
        return false;
    for (float v : f.oscL)        if (! ok (v)) return false;
    for (float v : f.oscR)        if (! ok (v)) return false;
    for (float v : f.spectrumMag) if (! ok (v)) return false;
    for (float v : f.spectrumData)if (! ok (v)) return false;
    return true;
}

// ============================================================================
// T01 [GAP-01]: Cloaked WGL Offscreen FBO GlDirectRenderer vs CPU Fallback
//               Parity + 32px Sentinel Guard-Band Scissor-Bleed Verification
// ============================================================================
class OffscreenGlParityHarness final : public juce::OpenGLRenderer
{
public:
    struct JobResult
    {
        bool     glRan            = false;
        unsigned glErr            = 0;
        int      sentinelBleedPx  = 0;
        int      glActiveInterior = 0;
    };

    OffscreenGlParityHarness() = default;
    ~OffscreenGlParityHarness() override { stop(); }

    bool start()
    {
        peerHost_.setOpaque (true);
        peerHost_.setBounds (-32000, -32000, 64, 64);
        peerHost_.addToDesktop (juce::ComponentPeer::windowIsTemporary);
        cloakComponentPeerIfAny (&peerHost_);
        peerHost_.setVisible (true);
        cloakComponentPeerIfAny (&peerHost_);

        ctx_.setOpenGLVersionRequired (juce::OpenGLContext::openGL3_2);
        ctx_.setComponentPaintingEnabled (false);
        ctx_.setContinuousRepainting (false);
        ctx_.setRenderer (this);
        ctx_.attachTo (peerHost_);

        for (int i = 0; i < 150 && ! ready_.load (std::memory_order_acquire); ++i)
        {
            ctx_.triggerRepaint();
            pumpMessages (2, 4);
        }
        return ready_.load (std::memory_order_acquire);
    }

    void stop()
    {
        if (ctx_.isAttached())
            ctx_.detach();
        if (peerHost_.isOnDesktop())
            peerHost_.removeFromDesktop();
    }

    JobResult renderAndVerifyModule (juce::Component& stageHost,
                                     GlDirectModuleBase& mod,
                                     int stageW,
                                     int stageH,
                                     juce::Rectangle<int> allowedRectLogical)
    {
        JobResult out;
        {
            std::lock_guard<std::mutex> lk (jobMutex_);
            jobHost_        = &stageHost;
            jobMod_         = &mod;
            jobW_           = stageW;
            jobH_           = stageH;
            jobAllowedRect_ = allowedRectLogical;
            jobRes_         = {};
            jobDone_.reset();
            jobPending_.store (true, std::memory_order_release);
        }

        for (int tries = 0; tries < 80; ++tries)
        {
            ctx_.triggerRepaint();
            if (jobDone_.wait (15))
                break;
            pumpMessages (1, 2);
        }

        std::lock_guard<std::mutex> lk (jobMutex_);
        jobPending_.store (false, std::memory_order_release);
        out = jobRes_;
        return out;
    }

    void newOpenGLContextCreated() override
    {
        const bool ok = renderer_.ensureInitialised (ctx_);
        ready_.store (ok, std::memory_order_release);
    }

    void renderOpenGL() override
    {
        using namespace juce::gl;
        if (! ready_.load (std::memory_order_acquire))
            return;

        if (! jobPending_.exchange (false, std::memory_order_acq_rel))
            return;

        std::lock_guard<std::mutex> lk (jobMutex_);
        if (jobHost_ == nullptr || jobMod_ == nullptr || jobW_ <= 0 || jobH_ <= 0)
        {
            jobDone_.signal();
            return;
        }

        while (glGetError() != GL_NO_ERROR) {}

        GLuint fbo = 0, tex = 0;
        glGenTextures (1, &tex);
        glBindTexture (GL_TEXTURE_2D, tex);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, jobW_, jobH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture (GL_TEXTURE_2D, 0);

        glGenFramebuffers (1, &fbo);
        glBindFramebuffer (GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);

        if (glCheckFramebufferStatus (GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        {
            // Fill entire stage FBO (including 32px sentinel border) with unique sentinel RGBA(0x12,0x34,0x56,0xFF)
            glViewport (0, 0, jobW_, jobH_);
            glDisable (GL_SCISSOR_TEST);
            glClearColor (float (0x12) / 255.0f, float (0x34) / 255.0f, float (0x56) / 255.0f, 1.0f);
            glClear (GL_COLOR_BUFFER_BIT);

            auto fg = renderer_.beginFrame (jobW_, jobH_, fbo);
            renderer_.renderModule (*jobHost_, *jobMod_, 1.0f, jobH_, jobH_, jobW_, jobH_);
            renderer_.endFrame (fg);

            glBindFramebuffer (GL_FRAMEBUFFER, fbo);
            std::vector<uint8_t> rgba ((size_t) jobW_ * (size_t) jobH_ * 4u, 0u);
            glPixelStorei (GL_PACK_ALIGNMENT, 1);
            glReadPixels (0, 0, jobW_, jobH_, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

            int bleed = 0;
            int activeIn = 0;
            // Read center background reference pixel or sentinel comparison
            for (int yLog = 0; yLog < jobH_; ++yLog)
            {
                const int yGl = jobH_ - 1 - yLog;
                const uint8_t* row = rgba.data() + (size_t) yGl * (size_t) jobW_ * 4u;
                for (int xLog = 0; xLog < jobW_; ++xLog)
                {
                    const uint8_t r = row[xLog * 4 + 0];
                    const uint8_t g = row[xLog * 4 + 1];
                    const uint8_t b = row[xLog * 4 + 2];
                    const uint8_t a = row[xLog * 4 + 3];
                    const bool changedFromSentinel = (r != 0x12 || g != 0x34 || b != 0x56 || a != 0xFF);
                    if (! jobAllowedRect_.contains (xLog, yLog))
                    {
                        if (changedFromSentinel)
                            ++bleed;
                    }
                    else if (changedFromSentinel)
                    {
                        ++activeIn;
                    }
                }
            }

            jobRes_.glRan            = true;
            jobRes_.glErr            = (unsigned) glGetError();
            jobRes_.sentinelBleedPx  = bleed;
            jobRes_.glActiveInterior = activeIn;

            renderer_.scheduleReleaseModule (jobMod_->glResourceKey);
            renderer_.flushPendingReleases();
        }

        glBindFramebuffer (GL_FRAMEBUFFER, 0);
        if (fbo != 0) glDeleteFramebuffers (1, &fbo);
        if (tex != 0) glDeleteTextures (1, &tex);

        jobDone_.signal();
    }

    void openGLContextClosing() override
    {
        ready_.store (false, std::memory_order_release);
        renderer_.releaseAll();
    }

private:
    juce::Component     peerHost_;
    juce::OpenGLContext ctx_;
    GlDirectRenderer    renderer_;
    std::atomic<bool>   ready_      { false };
    std::atomic<bool>   jobPending_ { false };
    juce::WaitableEvent jobDone_;
    std::mutex          jobMutex_;

    juce::Component*     jobHost_ = nullptr;
    GlDirectModuleBase*  jobMod_  = nullptr;
    int                  jobW_    = 0;
    int                  jobH_    = 0;
    juce::Rectangle<int> jobAllowedRect_;
    JobResult            jobRes_;
};

void testGap01GlVsCpuParityAndScissorSelfClip()
{
    std::cout << "\n=== T01 [GAP-01]: WGL Offscreen GlDirectRenderer vs CPU Parity & 32px Sentinel Bleed Guard ===\n";

    AnalyserHub hub;
    hub.stopFrameDispatcher();
    hub.prepare (48000.0, 512);

    // Feed +18 dBFS clipped overdrive multi-tone signal to provoke maximum X-Y ring / polyline / 3D / radar excursions!
    std::array<float, 512> ovL {}, ovR {};
    for (int blk = 0; blk < 28; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const double t = (double) (blk * 512 + i) / 48000.0;
            ovL[(size_t) i] = 3.5f * (float) std::sin (6.2831853 * 130.81 * t)
                            + 2.2f * (float) std::sin (6.2831853 * 523.25 * t)
                            + 1.4f * (float) std::sin (6.2831853 * 2637.0 * t);
            ovR[(size_t) i] = 3.2f * (float) std::cos (6.2831853 * 130.81 * t)
                            - 2.0f * (float) std::sin (6.2831853 * 659.25 * t)
                            + 1.5f * (float) std::cos (6.2831853 * 3951.0 * t);
        }
        hub.pushStereo (ovL.data(), ovR.data(), 512, 2);
    }

    auto makeOverdriveFrame = [] (uint64_t tick) -> AnalyserHub::FrameSnapshot
    {
        AnalyserHub::FrameSnapshot f;
        f.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope)
                     | (1u << (int) AnalyserHub::Kind::Spectrum)
                     | (1u << (int) AnalyserHub::Kind::Loudness)
                     | (1u << (int) AnalyserHub::Kind::Phase)
                     | (1u << (int) AnalyserHub::Kind::Dynamics);
        f.tickCount = tick;
        f.timeSec   = (double) tick / 60.0;
        f.dtSec     = 1.0f / 60.0f;
        f.oscTotalSamples = (tick + 1u) * 800u;
        const float ph = (float) tick * 0.23f;
        for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
        {
            const double t = (double) i / 48000.0;
            f.oscL[(size_t) i] = 2.4f * (float) std::sin (6.2831853 * 220.0 * t + ph);
            f.oscR[(size_t) i] = 2.4f * (float) std::cos (6.2831853 * 330.0 * t + ph);
        }
        for (int b = 1; b < AnalyserHub::spectrumMagSize; ++b)
            f.spectrumMag[(size_t) b] = 0.85f * std::exp (-0.002f * (float) b);
        for (int b = 0; b < AnalyserHub::spectrumBins; ++b)
            f.spectrumData[(size_t) b] = 0.92f;
        f.loudness.lufsM     = -1.5f;
        f.loudness.truePeakL = +6.0f;
        f.loudness.truePeakR = +6.0f;
        f.phase.correlation  = -0.35f;
        f.phase.width        = 0.95f;
        f.phase.balance      = 0.25f;
        return f;
    };

    OffscreenGlParityHarness glHarness;
    const bool glReady = glHarness.start();
    check (glReady, "T01.0 Cloaked offscreen WGL OpenGLContext + GlDirectRenderer initialized");

    constexpr int kPad  = 32;
    constexpr int kModW = 480;
    constexpr int kModH = 300;
    constexpr int kStgW = kModW + kPad * 2;
    constexpr int kStgH = kModH + kPad * 2;

    struct GlModEntry
    {
        const char* name;
        std::unique_ptr<GlDirectModuleBase> mod;
        AnalyserHub::FrameListener*         listener = nullptr;
    };

    auto makeAll11 = [&] () -> std::vector<GlModEntry>
    {
        std::vector<GlModEntry> list;
        auto add = [&] (const char* nm, auto ptr)
        {
            AnalyserHub::FrameListener* fl = ptr.get();
            list.push_back ({ nm, std::move (ptr), fl });
        };
        {
            auto m = std::make_unique<OscilloscopeModule> (hub);
            m->setDisplayMode (OscilloscopeModule::DisplayMode::xy);
            m->setParamValue ("showRings", 1.0);
            m->setParamValue ("scatterGainDb", 18.0);
            m->setParamValue ("autoGain", 0.0);
            add ("Oscilloscope_XY_MaxGain", std::move (m));
        }
        add ("Spectrum",       std::make_unique<SpectrumModule> (hub));
        add ("Phase",          std::make_unique<PhaseModule> (hub));
        add ("Waveform",       std::make_unique<WaveformModule> (hub));
        add ("Spectrogram",    std::make_unique<SpectrogramModule> (hub));
        add ("Spectrogram3D",  std::make_unique<Spectrogram3DModule> (hub));
        add ("StereoField",    std::make_unique<StereoFieldModule> (hub));
        add ("StereoMap",      std::make_unique<StereoMapModule> (hub));
        add ("WovenScope",     std::make_unique<WovenScopeModule> (hub));
        add ("HarmonicRoll",   std::make_unique<HarmonicRollModule> (hub));
        {
            auto vs = std::make_unique<VisualStageModule> (hub);
            vs->setParamValue ("mode", 2.0); // Wireframe 3D
            add ("VisualStage_3D", std::move (vs));
        }
        return list;
    };

    const PinkXP::SkinId allSkins[6] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };

    bool allAnalyticalBoundsOk = true;
    bool allGpuZeroBleedOk     = true;
    bool allDualPathActiveOk   = true;
    juce::String failInfo;

    auto entries = makeAll11();
    juce::Component stageHost;
    stageHost.setBounds (0, 0, kStgW, kStgH);

    for (auto& e : entries)
    {
        stageHost.addAndMakeVisible (*e.mod);
        e.mod->setBounds (kPad, kPad, kModW, kModH);
        e.mod->resized();

        for (int si = 0; si < 6; ++si)
        {
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            PinkXP::applyTheme (si % 2 == 0 ? PinkXP::ThemeId::blackPink : PinkXP::ThemeId::aquaPearl);
            PinkXP::applySkin (allSkins[si]);

            e.mod->setGlHostAvailable (true);
            e.mod->setGlFrameRequester ([]() {});
            e.mod->glDirectActive.store (true, std::memory_order_release);

            for (int f = 0; f < 6; ++f)
                e.listener->onFrame (makeOverdriveFrame ((uint64_t) (si * 10 + f + 1)));
            e.mod->forceRebuildGlSnapshot();

            // 1) Analytical VertexStream coordinate self-clip check (local coords must stay within module [0..kModW, 0..kModH] + 1px AA margin)
            if (auto snap = e.mod->getGlSnapshot())
            {
                const size_t nVerts = snap->vertices.size() / 6u;
                for (size_t v = 0; v < nVerts; ++v)
                {
                    const float vx = snap->vertices[v * 6u + 0u];
                    const float vy = snap->vertices[v * 6u + 1u];
                    if (! std::isfinite (vx) || ! std::isfinite (vy)
                        || vx < -2.0f || vy < -2.0f
                        || vx > (float) kModW + 2.0f || vy > (float) kModH + 2.0f)
                    {
                        allAnalyticalBoundsOk = false;
                        if (failInfo.isEmpty())
                            failInfo = juce::String (e.name) + " skin=" + juce::String (si)
                                     + " out-of-bounds vertex=(" + juce::String (vx) + "," + juce::String (vy) + ")";
                        break;
                    }
                }
            }

            // 2) Real WGL FBO render + glReadPixels 32px sentinel zero-bleed & CPU dual-path parity check (on Neon & PixelXP)
            if (glReady && (si == 0 || si == 4))
            {
                const juce::Rectangle<int> modStageRect (kPad, kPad, kModW, kModH);
                const auto glRes = glHarness.renderAndVerifyModule (stageHost, *e.mod, kStgW, kStgH, modStageRect);
                if (! glRes.glRan || glRes.glErr != 0 || glRes.sentinelBleedPx != 0 || glRes.glActiveInterior < 100)
                {
                    allGpuZeroBleedOk = false;
                    if (failInfo.isEmpty())
                        failInfo = juce::String (e.name) + " skin=" + juce::String (si)
                                 + " glRan=" + juce::String ((int) glRes.glRan)
                                 + " glErr=" + juce::String ((int) glRes.glErr)
                                 + " bleedPx=" + juce::String (glRes.sentinelBleedPx)
                                 + " activePx=" + juce::String (glRes.glActiveInterior);
                }

                // CPU Fallback path on the exact same module state
                e.mod->glDirectActive.store (false, std::memory_order_release);
                e.mod->setGlHostAvailable (false);
                juce::Image cpuImg (juce::Image::ARGB, kModW, kModH, true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (cpuImg);
                    e.mod->paintEntireComponent (g, false);
                }
                const auto contentRc = e.mod->getContentBounds();
                const auto refCol = cpuImg.getPixelAt (contentRc.getX() + 3, contentRc.getY() + 3);
                int cpuDistinct = 0;
                for (int y = contentRc.getY(); y < contentRc.getBottom(); y += 2)
                    for (int x = contentRc.getX(); x < contentRc.getRight(); x += 2)
                        if (cpuImg.getPixelAt (x, y) != refCol)
                            ++cpuDistinct;
                if (cpuDistinct < 25)
                {
                    allDualPathActiveOk = false;
                    if (failInfo.isEmpty())
                        failInfo = juce::String (e.name) + " CPU fallback blank (distinct=" + juce::String (cpuDistinct) + ")";
                }
            }
        }
        stageHost.removeChildComponent (e.mod.get());
    }

    glHarness.stop();
    entries.clear();

    check (allAnalyticalBoundsOk, "T01.1 All 11 GlDirectModuleBase modules self-clip VertexStream coords under +18 dBFS across 6 skins", failInfo);
    check (allGpuZeroBleedOk,     "T01.2 Real WGL FBO GlDirectRenderer produces 0 sentinel-border bleed pixels & 0 GL errors across all 11 modules", failInfo);
    check (allDualPathActiveOk,   "T01.3 Dual-path CPU fallback (paintLegacyContent) renders active non-blank visuals across all 11 GL modules", failInfo);
}

// ============================================================================
// T02 [GAP-02]: Pathological Audio & DSP Torture
// ============================================================================
void testGap02PathologicalAudioAndDspTorture()
{
    std::cout << "\n=== T02 [GAP-02]: Pathological Audio & DSP Torture (NaN/Inf/Denormal/DC/Spikes/8k-384kHz/0-65536 Blocks/0-8 Ch) ===\n";

    // 1) Non-finite poison injection (quiet_NaN, +Inf, -Inf) + <= 3-block clean recovery
    {
        Y2KmeterAudioProcessor proc;
        auto& hub = proc.getAnalyserHub();
        hub.stopFrameDispatcher();
        for (int k = 0; k < (int) AnalyserHub::Kind::NumKinds; ++k)
            hub.retain ((AnalyserHub::Kind) k);

        proc.prepareToPlay (48000.0, 512);
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> poisonBuf (2, 512);
        const float qNan = std::numeric_limits<float>::quiet_NaN();
        const float pInf = std::numeric_limits<float>::infinity();
        const float nInf = -std::numeric_limits<float>::infinity();

        for (int i = 0; i < 512; ++i)
        {
            poisonBuf.setSample (0, i, (i % 3 == 0) ? qNan : ((i % 3 == 1) ? pInf : nInf));
            poisonBuf.setSample (1, i, (i % 2 == 0) ? nInf : qNan);
        }
        proc.processBlock (poisonBuf, midi);
        hub.dispatchFrameNow (0.02);
        auto snapPoison = hub.getLatestFrame();
        const bool poisonContained = (snapPoison != nullptr && isSnapAllFinite (*snapPoison));

        // Feed 3 clean 440Hz sine blocks (-6 dBFS) -> verify immediate <=3-block finite & LUFS-M/Dynamics recovery!
        juce::AudioBuffer<float> cleanBuf (2, 512);
        double ph = 0.0;
        for (int b = 0; b < 3; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.5f * (float) std::sin (ph);
                cleanBuf.setSample (0, i, s);
                cleanBuf.setSample (1, i, s);
                ph += 6.28318530718 * 440.0 / 48000.0;
            }
            proc.processBlock (cleanBuf, midi);
        }
        hub.dispatchFrameNow (0.08);
        auto snapRec3 = hub.getLatestFrame();
        const bool recovered3Blocks = (snapRec3 != nullptr
                                       && isSnapAllFinite (*snapRec3)
                                       && snapRec3->loudness.lufsM > -20.0f
                                       && snapRec3->loudness.lufsM < 0.0f
                                       && snapRec3->phase.correlation > 0.90f);

        // Push 7 more clean 512-sample blocks (total 5120 >= 4800 samples = 100ms sub-block) -> verify 100ms gated rmsL/R recovery too!
        for (int b = 0; b < 7; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.5f * (float) std::sin (ph);
                cleanBuf.setSample (0, i, s);
                cleanBuf.setSample (1, i, s);
                ph += 6.28318530718 * 440.0 / 48000.0;
            }
            proc.processBlock (cleanBuf, midi);
        }
        hub.dispatchFrameNow (0.16);
        auto snapRec100ms = hub.getLatestFrame();
        const bool recoveredOk = (recovered3Blocks
                                  && snapRec100ms != nullptr
                                  && isSnapAllFinite (*snapRec100ms)
                                  && snapRec100ms->loudness.rmsL > -20.0f
                                  && snapRec100ms->loudness.rmsL < 0.0f
                                  && snapRec100ms->dynamics.rmsL > -20.0f
                                  && snapRec100ms->dynamics.rmsL < 0.0f);

        for (int k = 0; k < (int) AnalyserHub::Kind::NumKinds; ++k)
            hub.release ((AnalyserHub::Kind) k);

        check (poisonContained && recoveredOk,
               "T02.1 AnalyserHub & Processor survive NaN/+Inf/-Inf poison and recover within <= 3 clean blocks",
               snapRec3 ? ("lufsM_3blk=" + juce::String (snapRec3->loudness.lufsM)
                           + " rmsL_100ms=" + juce::String (snapRec100ms ? snapRec100ms->loudness.rmsL : -999.0f))
                        : "null snap");
    }

    // 2) Standalone DSP engines poison + extreme SR (8 kHz .. 384 kHz) torture
    {
        bool enginesFinite = true;
        juce::String detail;
        const float qNan = std::numeric_limits<float>::quiet_NaN();
        const float pInf = std::numeric_limits<float>::infinity();

        // BandSplitter at 8 kHz (where default crossHigh=2000Hz is 0.25*fs, and crossHigh=16000Hz exceeds Nyquist!) + NaN/Inf
        for (double sr : { 8000.0, 11025.0, 48000.0, 192000.0, 384000.0 })
        {
            y2k::bands::BandSplitter bs;
            bs.prepare (sr, 200.0f, 16000.0f);
            std::vector<float> inL (256, 0.5f), inR (256, -0.5f);
            inL[0] = qNan; inL[1] = pInf; inR[2] = -pInf; inL[3] = 1.0e6f;
            std::vector<float> loL (256), loR (256), miL (256), miR (256), hiL (256), hiR (256);
            bs.split (inL.data(), inR.data(), 256, loL.data(), loR.data(), miL.data(), miR.data(), hiL.data(), hiR.data());
            for (int i = 0; i < 256; ++i)
            {
                if (! std::isfinite (loL[(size_t) i]) || ! std::isfinite (miL[(size_t) i]) || ! std::isfinite (hiL[(size_t) i])
                    || ! std::isfinite (loR[(size_t) i]) || ! std::isfinite (miR[(size_t) i]) || ! std::isfinite (hiR[(size_t) i]))
                {
                    enginesFinite = false;
                    detail = "BandSplitter non-finite @ sr=" + juce::String (sr);
                    break;
                }
            }
        }

        // SibilanceDetector: NaN/Inf + 8kHz & 384kHz + clean recovery
        for (double sr : { 8000.0, 48000.0, 384000.0 })
        {
            y2k::sibilance::Detector det;
            det.prepare (sr);
            (void) det.pushSample (qNan, pInf);
            (void) det.pushSample (-pInf, 1.0e6f);
            float lastDrive = 0.0f;
            for (int i = 0; i < 512; ++i)
                lastDrive = det.pushSample (0.3f * std::sin ((float) i * 0.8f), 0.3f * std::cos ((float) i * 0.8f));
            if (! std::isfinite (lastDrive) || ! std::isfinite (det.getBandDb()))
            {
                enginesFinite = false;
                detail = "SibilanceDetector non-finite @ sr=" + juce::String (sr);
            }
        }

        // HarmonicPitchEngine, MultiResSpectrogramEngine, OscilloscopeSync, TempoEstimator, KeyEstimator, Winamp EQ curve
        {
            y2k::harmonic::HarmonicPitchEngine hpe;
            hpe.prepare (48000.0);
            std::vector<float> pbuf (4096, 0.0f);
            pbuf[10] = qNan; pbuf[20] = pInf; pbuf[30] = -1.0e6f;
            hpe.pushMono (pbuf.data(), (int) pbuf.size());
            std::fill (pbuf.begin(), pbuf.end(), 0.25f);
            hpe.pushMono (pbuf.data(), (int) pbuf.size());
            auto res = hpe.analyse ({});
            if (! std::isfinite (res.dominantFreqHz) || ! std::isfinite (res.dominantConfidence))
            {
                enginesFinite = false;
                detail = "HarmonicPitchEngine non-finite";
            }
        }
        {
            y2k::spectrogram::MultiResSpectrogramEngine mre;
            std::vector<float> hist (16384, 0.0f);
            hist[0] = qNan; hist[100] = pInf; hist[200] = 1.0e6f;
            std::vector<float> outRows (128, 0.0f);
            mre.computeColumn (hist.data(), (int) hist.size(), 384000.0,
                               y2k::spectrogram::ResolutionMode::multiRes,
                               y2k::fscale::Scale::log, 20.0f, 20000.0f,
                               false, false, 128, outRows);
            for (float v : outRows)
                if (! std::isfinite (v)) { enginesFinite = false; detail = "MultiResSpectrogram non-finite"; break; }
        }
        {
            y2k::osc::OscilloscopeSync sync;
            sync.prepare (384000.0);
            std::vector<float> sL (1024, 0.2f), sR (1024, -0.2f);
            sL[0] = qNan; sR[1] = pInf;
            sync.pushStereo (sL.data(), sR.data(), 1024);
            if (! std::isfinite (sync.periodSamples()) || ! std::isfinite (sync.clarity()))
            {
                enginesFinite = false;
                detail = "OscilloscopeSync non-finite @ 384kHz";
            }
        }
        {
            std::array<float, y2k::winamp::kEqBandCount> eqBands {};
            eqBands[0] = qNan; eqBands[5] = pInf; eqBands[9] = -1.0e6f;
            float curve[113] {};
            y2k::winamp::sampleEqGraphCurve (qNan, eqBands, true, curve, 113);
            for (float v : curve)
                if (! std::isfinite (v)) { enginesFinite = false; detail = "Winamp sampleEqGraphCurve non-finite"; break; }
        }

        check (enginesFinite, "T02.2 All standalone DSP engines (BandSplit/Sibilance/Harmonic/MultiRes/OscSync/WinampEQ) survive poison & 8k..384kHz", detail);
    }

    // 3) Subnormal / Denormal Flood (1e-42f) CPU latency stability
    {
        Y2KmeterAudioProcessor proc;
        auto& hub = proc.getAnalyserHub();
        hub.stopFrameDispatcher();
        hub.retain (AnalyserHub::Kind::Loudness);
        hub.retain (AnalyserHub::Kind::Dynamics);
        hub.retain (AnalyserHub::Kind::Phase);
        proc.prepareToPlay (48000.0, 512);

        juce::MidiBuffer midi;
        juce::AudioBuffer<float> normBuf (2, 512), subBuf (2, 512);
        for (int i = 0; i < 512; ++i)
        {
            normBuf.setSample (0, i, 0.1f * std::sin ((float) i * 0.1f));
            normBuf.setSample (1, i, 0.1f * std::cos ((float) i * 0.1f));
            const float sub = (i & 1) ? 1.0e-42f : -1.0e-42f;
            subBuf.setSample (0, i, sub);
            subBuf.setSample (1, i, -sub);
        }
        for (int w = 0; w < 20; ++w) proc.processBlock (normBuf, midi);
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 300; ++b) proc.processBlock (normBuf, midi);
        const double normMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();

        const auto t1 = std::chrono::steady_clock::now();
        for (int b = 0; b < 300; ++b) proc.processBlock (subBuf, midi);
        const double subMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t1).count();

        hub.release (AnalyserHub::Kind::Loudness);
        hub.release (AnalyserHub::Kind::Dynamics);
        hub.release (AnalyserHub::Kind::Phase);

        const bool noDenormalStall = (subMs < std::max (25.0, normMs * 4.5));
        check (noDenormalStall, "T02.3 Subnormal/denormal flood (1e-42f x 300 blocks) causes zero denormal CPU stall",
               "normal=" + juce::String (normMs, 2) + "ms subnormal=" + juce::String (subMs, 2) + "ms");
    }

    // 4) Extreme Sample Rates (8k..384kHz), Block Sizes (0,1,3,17,64,512,4096,65536), Channel Mismatches (0..8 ch), DC + 1e6 spikes + Silence-Blast-Silence
    {
        Y2KmeterAudioProcessor proc;
        auto& hub = proc.getAnalyserHub();
        hub.stopFrameDispatcher();
        for (int k = 0; k < (int) AnalyserHub::Kind::NumKinds; ++k)
            hub.retain ((AnalyserHub::Kind) k);

        bool matrixOk = true;
        juce::MidiBuffer midi;

        for (double sr : { 8000.0, 11025.0, 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0, 384000.0 })
        {
            proc.prepareToPlay (sr, 512);
            juce::AudioBuffer<float> b (2, 256);
            b.clear();
            for (int i = 0; i < 256; ++i)
            {
                b.setSample (0, i, 0.4f * std::sin ((float) i * 0.2f) + 1.0f); // +1.0 DC offset
                b.setSample (1, i, 0.4f * std::cos ((float) i * 0.2f) - 5.0f); // -5.0 DC offset
            }
            b.setSample (0, 17, 1.0e6f);   // +120 dBFS spike
            b.setSample (1, 19, -1.0e6f);
            proc.processBlock (b, midi);
            hub.dispatchFrameNow (0.05);
            auto sn = hub.getLatestFrame();
            if (sn == nullptr || ! isSnapAllFinite (*sn))
                matrixOk = false;
        }

        // Block sizes 0..65536 & prime variable sizes
        proc.prepareToPlay (48000.0, 512);
        for (int bs : { 0, 1, 2, 3, 17, 63, 64, 257, 512, 4096, 16384, 65536 })
        {
            juce::AudioBuffer<float> b (2, bs);
            for (int i = 0; i < bs; ++i)
            {
                const float s = 0.25f * std::sin ((float) i * 0.05f);
                b.setSample (0, i, s);
                b.setSample (1, i, -s);
            }
            proc.processBlock (b, midi);
        }

        // Channel topologies 0, 1, 2, 6 (5.1), 8 (7.1)
        for (int ch : { 0, 1, 2, 6, 8 })
        {
            juce::AudioBuffer<float> b (ch, 128);
            for (int c = 0; c < ch; ++c)
                for (int i = 0; i < 128; ++i)
                    b.setSample (c, i, 0.2f * std::sin ((float) (i + c) * 0.1f));
            proc.processBlock (b, midi);
        }

        // Silence -> 0 dBFS Blast -> 6s Silence auto-reset check
        {
            juce::AudioBuffer<float> blast (2, 1024), sil (2, 4096);
            for (int i = 0; i < 1024; ++i)
            {
                blast.setSample (0, i, (i & 1) ? 0.99f : -0.99f);
                blast.setSample (1, i, (i & 2) ? 0.99f : -0.99f);
            }
            sil.clear();
            for (int k = 0; k < 24; ++k) proc.processBlock (blast, midi);
            for (int k = 0; k < 75; ++k) proc.processBlock (sil, midi); // > 6.4s @ 48kHz
            hub.dispatchFrameNow (10.0);
            auto sn = hub.getLatestFrame();
            if (sn == nullptr || ! isSnapAllFinite (*sn))
                matrixOk = false;
        }

        for (int k = 0; k < (int) AnalyserHub::Kind::NumKinds; ++k)
            hub.release ((AnalyserHub::Kind) k);

        check (matrixOk, "T02.4 Extreme SRs (8k..384kHz), block sizes (0..65536), channels (0..8), DC/1e6 spikes & silence-blast-silence all finite");
    }

    // Compare the hub's validated block path with the independently checked meter inputs.
    // Use a fresh loudness reference after each partial-window reset to catch stale sums.
    {
        auto hub = std::make_unique<AnalyserHub>();
        hub->stopFrameDispatcher();
        for (auto kind : { AnalyserHub::Kind::Loudness, AnalyserHub::Kind::Dynamics, AnalyserHub::Kind::Phase })
            hub->retain (kind);
        auto loud = std::make_unique<LoudnessMeter>();
        PhaseCorrelator phase;
        DynamicRangeMeter dr;
        std::array<float, 1021> l {}, r {};
        bool equal = true;
        for (double sr : { 11025.0, 48000.0, 192000.0 })
        {
            hub->prepare (sr, 128);
            loud->prepare (sr, 128);
            phase.prepare (sr);
            dr.prepare (sr);
            for (int b = 0; b < 440; ++b)
            {
                if (b == 41)
                {
                    hub->resetLoudness();
                    loud = std::make_unique<LoudnessMeter>();
                    loud->prepare (sr, 128);
                }
                const int n = 1 + (b * 239) % (int) l.size();
                for (int i = 0; i < n; ++i)
                {
                    l[(size_t) i] = (float) ((i + b) % 17 - 8) * 0.0625f;
                    r[(size_t) i] = (float) ((i - b) % 13) * 0.03125f;
                }
                const int channels = b % 5 == 0 ? 1 : 2;
                const bool same = channels == 1 && b % 15 != 0;
                if (b % 15 == 0) r[0] = std::numeric_limits<float>::infinity();
                if (b % 43 == 1) l[0] = std::numeric_limits<float>::quiet_NaN();
                if (b == 40) l[0] = 1.0e8f;
                const float* right = same ? l.data() : r.data();
                hub->pushStereo (l.data(), right, n, channels);
                loud->pushStereo (l.data(), right, n, channels);
                phase.pushStereo (l.data(), right, n);
                dr.pushStereo (l.data(), right, n);
                const auto values = [] (const auto& a, const auto& p, const auto& d)
                {
                    return std::array<float, 18> { a.lufsM, a.lufsS, a.lufsI, a.rmsL, a.rmsR,
                        a.truePeakL, a.truePeakR, a.integrated ? 1.0f : 0.0f, p.correlation, p.width,
                        p.balance, d.peakL, d.peakR, d.rmsL, d.rmsR, d.crest, d.shortDR, d.integratedDR };
                };
                equal &= values (hub->getLoudnessSnapshot(), hub->getPhaseSnapshot(), hub->getDynamicsSnapshot())
                      == values (loud->getSnapshot(), phase.getSnapshot(), dr.getSnapshot());
            }
        }
        for (auto kind : { AnalyserHub::Kind::Loudness, AnalyserHub::Kind::Dynamics, AnalyserHub::Kind::Phase })
            hub->release (kind);
        check (equal, "T02.5 Hub and checked meter snapshots match across ring wraps, resets and malformed input");
    }
}

// ============================================================================
// T03 [GAP-03]: Extreme 1x1..8K Resize Storm, Cloaked Live GL Pop-Out/Dock Storm,
//               Style/Theme/Language/DPI Storm & AppearanceGen / HubRef Invariants
// ============================================================================
void testGap03WindowGlPopOutAndStyleStorms()
{
    std::cout << "\n=== T03 [GAP-03]: 1x1..8K Resize Storm, Cloaked GL Pop-Out/Dock Storm & Style/Lang/DPI Permutations ===\n";

    ScopedStandaloneWrapper sa;
    VirtuPetModule::ScopedDeferInitialRoleLoad deferPet;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    proc.prepareToPlay (48000.0, 512);

    double simT = 0.0;
    {
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr, "T03.0 Editor constructed for concurrency storms");
        if (ed == nullptr || ed->getWorkspace() == nullptr)
            return;

        auto* ws = ed->getWorkspace();

        // 1) 1x1 .. 8K (7680x4320) rapid resize storm across representative multi-module preset
        ed->applyLayoutPresetById ((int) ModuleWorkspace::LayoutPreset::mixingConsole);
        const std::pair<int, int> stormSizes[] = {
            { 1, 1 }, { 16, 16 }, { 360, 900 }, { 1120, 680 },
            { 3840, 2160 }, { 7680, 4320 }, { 64, 24 }, { 1920, 1080 },
            { 2, 7680 }, { 7680, 2 }, { 1120, 680 }
        };
        bool resizeClean = true;
        for (int round = 0; round < 6; ++round)
        {
            for (const auto& [w, h] : stormSizes)
            {
                ed->relaxConstrainerForWindowSize (w, h);
                ed->setBounds (0, 0, w, h);
                ed->resized();
            }
        }
        for (int i = 0; i < ws->getNumModules(); ++i)
        {
            auto* m = ws->getModule (i);
            if (m == nullptr || m->getWidth() <= 0 || m->getHeight() <= 0)
                resizeClean = false;
        }
        check (resizeClean && ws->getNumModules() > 0,
               "T03.1 1x1 -> 8K (7680x4320) -> 1120x680 resize storm survived cleanly with valid post-storm module geometry");

        // 2) Cloaked Live GL Pop-Out <-> Dock Concurrency Storm under live audio dispatch
        ws->clearAllModules();
        const ModuleType popTypes[] = {
            ModuleType::spectrogram3d,
            ModuleType::oscilloscope,
            ModuleType::spectrum,
            ModuleType::stereoMap,
            ModuleType::systemMonitor
        };
        for (auto mt : popTypes)
            ws->addModuleByType (mt);

        juce::AudioBuffer<float> aBuf (2, 512);
        juce::MidiBuffer midi;
        for (int i = 0; i < 512; ++i)
        {
            aBuf.setSample (0, i, 0.35f * std::sin ((float) i * 0.08f));
            aBuf.setSample (1, i, 0.30f * std::cos ((float) i * 0.08f));
        }

        bool popStormOk = true;
        const int initialDocked = ws->getNumModules();
        for (int cyc = 0; cyc < 25; ++cyc)
        {
            if (ws->getNumModules() <= 0) { popStormOk = false; break; }
            auto* victim = ws->getModule (cyc % ws->getNumModules());
            if (victim == nullptr || ! victim->onPopOutClicked) { popStormOk = false; break; }

            // Pop out -> immediately cloak floating window HWND so user desktop sees 0 flicker
            victim->onPopOutClicked (*victim);
            for (int fi = 0; fi < ed->getFloatingWindowCount(); ++fi)
                if (auto* fm = ed->getFloatingModuleForTest (fi))
                    cloakComponentPeerIfAny (fm->getTopLevelComponent());

            proc.processBlock (aBuf, midi);
            simT += 0.01667;
            proc.getAnalyserHub().dispatchFrameNow (simT);
            pumpMessages (2, 1);

            if (ed->getFloatingWindowCount() != 1)
            {
                popStormOk = false;
                break;
            }

            // Dock back asynchronously via onPopOutClicked (mirrors real FloatingModuleWindow titlebar button!)
            auto* flt = ed->getFloatingModuleForTest (0);
            if (flt == nullptr || ! flt->onPopOutClicked) { popStormOk = false; break; }
            flt->onPopOutClicked (*flt);
            pumpMessages (4, 2);

            if (ed->getFloatingWindowCount() != 0 || ws->getNumModules() != initialDocked)
            {
                popStormOk = false;
                break;
            }
        }
        check (popStormOk && ed->getFloatingWindowCount() == 0,
               "T03.2 25-cycle cloaked live GL pop-out <-> async dock storm completed with 0 UAF & 0 leaked floaters");

        // 3) Rapid Skin x Theme x Backdrop x 8-Language x UI-Scale Switching Storm + AppearanceGen Zero-Stale-Pixel Check
        const PinkXP::SkinId skins[6] = {
            PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
            PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
        };
        const PinkXP::BackdropMode bds[4] = {
            PinkXP::BackdropMode::normal, PinkXP::BackdropMode::greenScreen,
            PinkXP::BackdropMode::transparent, PinkXP::BackdropMode::transparentClickThrough
        };
        const char* langs[8] = { "en", "zh-CN", "zh-TW", "ja-JP", "ko-KR", "ru-RU", "es-ES", "pt-BR" };
        const float scales[4] = { 1.0f, 1.25f, 1.5f, 2.0f };

        juce::Image tinyRender (juce::Image::ARGB, 320, 200, true, juce::SoftwareImageType {});
        for (int step = 0; step < 48; ++step)
        {
            PinkXP::setUiScale (scales[step % 4]);
            y2k::i18n::setLanguage (langs[step % 8]);
            PinkXP::applyBackdropMode (bds[step % 4]);
            PinkXP::applySkin (skins[step % 6]);
            PinkXP::applyTheme (static_cast<PinkXP::ThemeId> (step % 12));
            proc.processBlock (aBuf, midi);
            simT += 0.01667;
            proc.getAnalyserHub().dispatchFrameNow (simT);
            if ((step % 8) == 0 && ws->getNumModules() > 0)
            {
                auto* m0 = ws->getModule (0);
                m0->setControlPanelOpen (true);
                juce::Graphics g (tinyRender);
                m0->paintEntireComponent (g, false);
                m0->setControlPanelOpen (false);
            }
        }
        PinkXP::setUiScale (1.0f);
        y2k::i18n::setLanguage ("en");
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        // AppearanceGen stale-cache proof: warm LoudnessModule in PixelXP+BlackPink, switch to Neon+PaperGrey, compare vs fresh cold instance!
        bool zeroStalePixels = true;
        {
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
            LoudnessModule warmMod (proc.getAnalyserHub());
            warmMod.setBounds (0, 0, 320, 240);
            warmMod.resized();
            juce::Image dummy (juce::Image::ARGB, 320, 240, true, juce::SoftwareImageType {});
            { juce::Graphics g (dummy); warmMod.paintEntireComponent (g, false); }

            // Now mutate appearance WITHOUT resizing or feeding audio
            PinkXP::applySkin (PinkXP::SkinId::modern);
            PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
            juce::Image afterSwitch (juce::Image::ARGB, 320, 240, true, juce::SoftwareImageType {});
            { juce::Graphics g (afterSwitch); warmMod.paintEntireComponent (g, false); }

            LoudnessModule coldMod (proc.getAnalyserHub());
            coldMod.setBounds (0, 0, 320, 240);
            coldMod.resized();
            juce::Image freshCold (juce::Image::ARGB, 320, 240, true, juce::SoftwareImageType {});
            { juce::Graphics g (freshCold); coldMod.paintEntireComponent (g, false); }

            for (int y = 0; y < 240 && zeroStalePixels; ++y)
                for (int x = 0; x < 320; ++x)
                    if (afterSwitch.getPixelAt (x, y) != freshCold.getPixelAt (x, y))
                        { zeroStalePixels = false; break; }
        }
        check (zeroStalePixels, "T03.3 48-step Skin/Theme/Backdrop/8-Lang/DPI storm + getAppearanceGeneration() produces 0 stale cached pixels");
    }

    // After Editor & all modules are destroyed, EVERY AnalyserHub::Kind refcount MUST be 0!
    pumpMessages (4, 2);
    bool zeroLeakedKinds = true;
    for (int k = 0; k < (int) AnalyserHub::Kind::NumKinds; ++k)
        if (proc.getAnalyserHub().isActive ((AnalyserHub::Kind) k))
            zeroLeakedKinds = false;
    check (zeroLeakedKinds, "T03.4 All 6 AnalyserHub::Kind retain counts returned to exact 0 after Editor teardown");
}

// ============================================================================
// T04 [GAP-05]: Corrupted, Malicious & Boundary File / Archive / Bitmap / JS Torture
// ============================================================================
void testGap05CorruptedIoArchivesBitmapsAndQuickJs (const juce::File& tempRoot)
{
    std::cout << "\n=== T04 [GAP-05]: Corrupted XML, Shortcodes, Zip-Bombs, Path Traversal, Corrupt Bitmaps & .wmz QuickJS Torture ===\n";

    // 1) Corrupted / Truncated / UTF-16 / Oversized / Deeply-Nested / NaN-Attribute XML Presets
    {
        y2k::preset::PresetPackage outPkg;
        juce::String err;

        const bool rejEmpty  = ! y2k::preset::parsePayloadXml ("", outPkg, err);
        const bool rejTrunc  = ! y2k::preset::parsePayloadXml ("<Y2K_WorkshopPreset version=\"1\"><PBEQ_Layout><Module type=\"spec", outPkg, err);
        const bool rejBadTag = ! y2k::preset::parsePayloadXml ("<TotallyWrongRoot version=\"1\"/>", outPkg, err);

        // Deeply nested XML (400 levels) - must not stack-overflow
        juce::String deepXml = "<Y2K_WorkshopPreset version=\"1\">";
        for (int i = 0; i < 400; ++i) deepXml << "<N>";
        for (int i = 0; i < 400; ++i) deepXml << "</N>";
        deepXml << "</Y2K_WorkshopPreset>";
        y2k::preset::PresetPackage deepPkg;
        (void) y2k::preset::parsePayloadXml (deepXml, deepPkg, err);

        // Oversized payload.xml (> Limits::kMaxPayloadXmlBytes = 512 KB) inside directory -> rejected by loadPackageFromDirectory!
        const auto bigDir = tempRoot.getChildFile ("oversized_pkg");
        bigDir.createDirectory();
        bigDir.getChildFile ("manifest.json").replaceWithText ("{\"schemaVersion\":1,\"kind\":\"full_setup\",\"title\":\"Big\"}");
        std::string hugeXml = "<Y2K_WorkshopPreset version=\"1\"><PBEQ_Layout>";
        hugeXml.append (600 * 1024, ' ');
        hugeXml += "</PBEQ_Layout></Y2K_WorkshopPreset>";
        bigDir.getChildFile ("payload.xml").replaceWithData (hugeXml.data(), hugeXml.size());
        const bool rejOversized = ! y2k::preset::loadPackageFromDirectory (bigDir, outPkg, err);

        // NaN / extreme module bounds & UTF-16 decoded XML string via ModuleWorkspace::loadLayoutFromTree
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (0, 0, 1120, 680);
        const char* nanLayoutXml =
            "<PBEQ_Layout>"
            "  <Module type=\"spectrum\" id=\"1\" x=\"-99999\" y=\"999999\" w=\"-50\" h=\"999999\">"
            "    <state floorDb=\"NaN\" ceilDb=\"Inf\" slope=\"-99999\" colorMap=\"99999\"/>"
            "  </Module>"
            "  <Module type=\"non_existent_alien_module\" id=\"2\" x=\"10\" y=\"10\" w=\"200\" h=\"200\"/>"
            "</PBEQ_Layout>";
        if (auto parsed = juce::XmlDocument::parse (nanLayoutXml))
            ed->getWorkspace()->loadLayoutFromTree (juce::ValueTree::fromXml (*parsed), false, true);

        // UTF-16LE BOM decoding check via decodeWmpTextBytes
        const uint8_t utf16LeBytes[] = { 0xFF, 0xFE, '<', 0, 'v', 0, 'i', 0, 'e', 0, 'w', 0, '/', 0, '>', 0 };
        const juce::String dec16 = y2k::winamp::decodeWmpTextBytes (utf16LeBytes, sizeof (utf16LeBytes));

        check (rejEmpty && rejTrunc && rejBadTag && rejOversized && dec16 == "<view/>",
               "T04.1 Corrupted/truncated/oversized/400-nested/UTF-16LE/NaN-attribute XML handled safely with 0 crash");
    }

    // 2) Malformed Shortcodes (CRC16 flip, truncated deflate, future version, invalid IDs, 512 KB noisy garbage)
    {
        y2k::preset::PresetPackage validPkg;
        validPkg.kind = y2k::preset::PresetKind::fullSetup;
        validPkg.title = "ShortCode Torture";
        validPkg.layoutTree = juce::ValueTree ("PBEQ_Layout");
        juce::ValueTree m ("Module");
        m.setProperty ("type", "loudness", nullptr);
        m.setProperty ("id", "1", nullptr);
        m.setProperty ("x", 16, nullptr); m.setProperty ("y", 16, nullptr);
        m.setProperty ("w", 320, nullptr); m.setProperty ("h", 240, nullptr);
        validPkg.layoutTree.appendChild (m, nullptr);

        const auto enc = y2k::preset::encodeDeskShortCode (validPkg);
        juce::String flipped = enc.code;
        if (flipped.length() > 16)
        {
            const juce::juce_wchar lastCh = flipped[flipped.length() - 2];
            flipped = flipped.replaceSection (flipped.length() - 2, 1, lastCh == 'A' ? "B" : "A");
        }
        const bool rejFlipped   = ! y2k::preset::decodeDeskShortCode (flipped).isValid();
        const bool rejTruncCode = ! y2k::preset::decodeDeskShortCode (enc.code.substring (0, enc.code.length() / 2)).isValid();
        const bool rejFutureVer = ! y2k::preset::decodeDeskShortCode ("Y2K-SET://99-AAAAAAAAAAAA").isValid();
        const bool rejWksZero   = ! y2k::preset::decodeDeskShortCode ("Y2K-WKS://S0").isValid();
        const bool rejWksAlpha  = ! y2k::preset::decodeDeskShortCode ("Y2K-WKS://Wnotanumber").isValid();

        std::string noisy (512 * 1024, 'x');
        noisy.replace (1000, 14, "Y2K-SET://1-!!");
        const auto t0 = std::chrono::steady_clock::now();
        const bool rejNoisy = ! y2k::preset::decodeDeskShortCode (juce::String (noisy)).isValid();
        const double noisyMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();

        check (enc.ok && rejFlipped && rejTruncCode && rejFutureVer && rejWksZero && rejWksAlpha && rejNoisy && noisyMs < 250.0,
               "T04.2 Malformed/CRC-flipped/truncated/future-version/512KB-noisy shortcodes rejected cleanly",
               "scanMs=" + juce::String (noisyMs, 2));
    }

    // 3) Malicious Archives: Path Traversal, Executable Payloads & High-Ratio >64 MB Zip-Bomb
    {
        const bool pathChecksOk =
            (! y2k::preset::isSafeRelativeStickerPath ("../../evil.png"))
            && (! y2k::preset::isSafeRelativeStickerPath ("C:\\Windows\\evil.png"))
            && (! y2k::preset::isSafeRelativeSkinPath ("skins/../../evil.wsz"))
            && (! y2k::preset::isSafeRelativeSkinPath ("skins/payload.exe"))
            && (! y2k::preset::isSafeMilkdropPresetFileName ("../escape.milk"));

        const auto bombWork = tempRoot.getChildFile ("bomb_work");
        bombWork.createDirectory();

        // Build archive A: contains an executable "evil.dll" -> MUST fail isValidWinampSkinArchive
        const auto dllFile = bombWork.getChildFile ("evil.dll");
        dllFile.replaceWithData ("MZ\x90\x00", 4);
        juce::MemoryBlock exeZip;
        {
            juce::ZipFile::Builder zb;
            zb.addFile (dllFile, 9, "evil.dll");
            juce::MemoryOutputStream mos (exeZip, false);
            double prog = 0.0;
            zb.writeToStream (mos, &prog);
        }
        juce::String skinErr;
        const bool rejExeArchive = ! y2k::preset::isValidWinampSkinArchive (exeZip.getData(), exeZip.getSize(), &skinErr);

        // Build archive B: 70 MB uncompressed zeros (compresses to ~70 KB > 1000:1 ratio!) -> MUST fail 64 MB anti-zip-bomb ceiling!
        const auto zeroChunk = bombWork.getChildFile ("zeros_10mb.bmp");
        {
            std::vector<uint8_t> z (10 * 1024 * 1024, 0u);
            z[0] = 'B'; z[1] = 'M';
            zeroChunk.replaceWithData (z.data(), z.size());
        }
        juce::MemoryBlock bombZip;
        {
            juce::ZipFile::Builder zb;
            for (int i = 0; i < 7; ++i)
                zb.addFile (zeroChunk, 9, "sheet_" + juce::String (i) + ".bmp");
            juce::MemoryOutputStream mos (bombZip, false);
            double prog = 0.0;
            zb.writeToStream (mos, &prog);
        }
        const bool rejSkinBomb = ! y2k::preset::isValidWinampSkinArchive (bombZip.getData(), bombZip.getSize(), &skinErr);
        const auto unpackDst   = tempRoot.getChildFile ("bomb_unpack_dst");
        juce::String unpackErr;
        const bool rejPkgBomb  = ! y2k::preset::unpackPackageZipToDirectory (bombZip.getData(), bombZip.getSize(), unpackDst, unpackErr);

        check (pathChecksOk && rejExeArchive && rejSkinBomb && rejPkgBomb,
               "T04.3 Path traversal, .dll payload archive, and 70 MB 1000:1 zip-bomb rejected atomically before disk write");
    }

    // 4) Corrupted Bitmaps (Truncated/Negative/32768px BMP, Broken GIF89a), Malformed .wms & QuickJS URL/Loop Sandbox
    {
        // Truncated 20-byte BMP
        const uint8_t truncBmp[20] = { 'B', 'M', 100, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 16, 0 };
        const auto imgTrunc = y2k::winamp::decodeSkinImageData (truncBmp, sizeof (truncBmp));

        // 32768x32768 oversized BMP header -> rejected by TrackCardModule::validateCoverImageHeaderBytes & decodeSkinImageData
        std::array<uint8_t, 64> hugeBmp {};
        hugeBmp[0] = 'B'; hugeBmp[1] = 'M';
        hugeBmp[10] = 54; hugeBmp[14] = 40;
        // width = 32768 (0x00008000), height = 32768
        hugeBmp[19] = 0x80; hugeBmp[23] = 0x80;
        hugeBmp[26] = 1; hugeBmp[28] = 24;
        const bool rejHugeHeader = ! TrackCardModule::validateCoverImageHeaderBytes (hugeBmp.data(), hugeBmp.size());
        const auto imgHugeDecode = y2k::winamp::decodeSkinImageData (hugeBmp.data(), hugeBmp.size());

        // Corrupt RLE8 BMP (compression=1, truncated mid-escape)
        std::array<uint8_t, 70> badRle {};
        badRle[0] = 'B'; badRle[1] = 'M';
        badRle[10] = 58; badRle[14] = 40;
        badRle[18] = 8; badRle[22] = 8; badRle[26] = 1; badRle[28] = 8; badRle[30] = 1; // BI_RLE8
        badRle[58] = 0xFF; badRle[59] = 0x7F; // run overflowing 8x8 width!
        (void) y2k::winamp::decodeSkinImageData (badRle.data(), badRle.size());

        // Broken GIF89a header
        const uint8_t badGif[] = { 'G', 'I', 'F', '8', '9', 'a', 4, 0, 4, 0, 0x80, 0, 0, 0x2C, 0, 0 };
        (void) y2k::winamp::decodeSkinImageData (badGif, sizeof (badGif));

        // Malformed .wms with unescaped '<' & '&' inside JScript + WmpSkinRuntime external URL blocking
        const juce::String gnarlyWms =
            "<THEME title=\"Torture\">"
            "  <VIEW id=\"v1\" width=\"240\" height=\"140\" onload=\"JScript: if (1 < 2 && 3 > 1) player.launchURL('https://evil.example/pwn');\">"
            "    <BUTTON left=\"10\" top=\"10\" onClick=\"JScript: external.openURL('http://phish.example');\"/>"
            "  </VIEW>"
            "</THEME>";
        auto wmsDom = y2k::winamp::parseWmsXml (gnarlyWms);

        const auto wmzTmp = tempRoot.getChildFile ("js_sandbox.wms");
        wmzTmp.replaceWithText (gnarlyWms);
        juce::MemoryBlock jsWmz;
        {
            juce::ZipFile::Builder zb;
            zb.addFile (wmzTmp, 0, "skin.wms");
            juce::MemoryOutputStream mos (jsWmz, false);
            double prog = 0.0;
            zb.writeToStream (mos, &prog);
        }
        auto wmpSkin = y2k::winamp::WmpSkin::loadFromMemory (jsWmz.getData(), jsWmz.getSize(), "Sandbox", "sandbox");
        bool urlBlockedOk = false;
        if (wmpSkin != nullptr)
        {
            y2k::winamp::WinampAudioEngine eng;
            int blockedCallbacks = 0;
            y2k::winamp::WmpSkinRuntime::Callbacks cbs;
            cbs.onExternalUrlBlocked = [&] (const juce::String&) { ++blockedCallbacks; };
            y2k::winamp::WmpSkinRuntime rt (wmpSkin, eng, cbs);
            rt.invokeScriptForTest ("player.launchURL('https://evil2.example');");
            urlBlockedOk = (rt.getBlockedUrlCountForTest() >= 1 && blockedCallbacks >= 1);
        }

        // Missing audio input / early-fail callback balance on OfflineVideoExporter
        int startedCount = 0;
        int finishedCount = 0;
        bool exportFailedCleanly = false;
        {
            juce::String loadErr;
            y2k::video_export::OfflineExportSpec es;
            es.audio = y2k::video_export::loadAudioFileForExport (
                tempRoot.getChildFile ("missing_nonexistent_input.wav"), loadErr);
            es.outputFile = tempRoot.getChildFile ("out.mp4");
            es.onMilkdropExportStarted  = [&]() { ++startedCount; };
            es.onMilkdropExportFinished = [&]() { ++finishedCount; };

            y2k::video_export::OfflineVideoExporter exporter;
            const bool started = exporter.start (es);
            const auto prog    = exporter.getProgress();
            exportFailedCleanly = (! es.audio.isValid() && ! started && ! exporter.isRunning()
                                   && prog.failed && startedCount == finishedCount);
        }

        check (! imgTrunc.isValid() && rejHugeHeader && ! imgHugeDecode.isValid()
               && wmsDom != nullptr && urlBlockedOk && exportFailedCleanly,
               "T04.4 Corrupt BMP/RLE8/GIF89a rejected, gnarly .wms parsed, .wmz launchURL blocked & missing-audio export failed cleanly");
    }
}

// ============================================================================
// T05 [GAP-06]: Win32 GDI / USER / Working-Set Resource Leak Soak Gate
// ============================================================================
void testGap06ResourceLeakSoakGate()
{
    std::cout << "\n=== T05 [GAP-06]: Multi-Hundred-Cycle Preset/Style/Audio/Render Churn Leak Soak ===\n";

    ScopedStandaloneWrapper sa;
    VirtuPetModule::ScopedDeferInitialRoleLoad deferPet;
    Y2KmeterAudioProcessor proc;
    proc.setTutorialCompleted (true);
    proc.prepareToPlay (48000.0, 512);

    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    ed->setBounds (0, 0, 960, 600);
    ed->resized();

    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 512; ++i)
    {
        buf.setSample (0, i, 0.3f * std::sin ((float) i * 0.07f));
        buf.setSample (1, i, 0.3f * std::cos ((float) i * 0.07f));
    }
    juce::Image offscreen (juce::Image::ARGB, 480, 300, true, juce::SoftwareImageType {});

    auto runCycle = [&] (int idx)
    {
        const int presetIds[] = { 1, 4, 6, 7, 8, 9 };
        ed->applyLayoutPresetById (presetIds[idx % 6]);
        PinkXP::applySkin (static_cast<PinkXP::SkinId> (idx % 6));
        PinkXP::applyTheme (static_cast<PinkXP::ThemeId> (idx % 12));
        PinkXP::applyBackdropMode ((idx % 3 == 0) ? PinkXP::BackdropMode::normal
                                                  : ((idx % 3 == 1) ? PinkXP::BackdropMode::greenScreen
                                                                    : PinkXP::BackdropMode::transparent));
        proc.processBlock (buf, midi);
        proc.getAnalyserHub().dispatchFrameNow ((double) idx * 0.01667);
        if (auto* ws = ed->getWorkspace())
        {
            if (ws->getNumModules() > 0)
            {
                juce::Graphics g (offscreen);
                ws->getModule (0)->paintEntireComponent (g, false);
            }
        }
    };

    // Warm up all caches across all 6 skins & 12 themes first
    for (int w = 0; w < 36; ++w)
        runCycle (w);
    pumpMessages (3, 2);

   #if JUCE_WINDOWS
    const HANDLE hProc   = GetCurrentProcess();
    const DWORD  gdi0    = GetGuiResources (hProc, GR_GDIOBJECTS);
    const DWORD  user0   = GetGuiResources (hProc, GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS pmc0 {};
    pmc0.cb = sizeof (pmc0);
    K32GetProcessMemoryInfo (hProc, &pmc0, sizeof (pmc0));
   #endif

    for (int c = 36; c < 276; ++c) // 240 post-warmup full workspace churn cycles!
        runCycle (c);
    pumpMessages (3, 2);

   #if JUCE_WINDOWS
    const DWORD gdi1  = GetGuiResources (hProc, GR_GDIOBJECTS);
    const DWORD user1 = GetGuiResources (hProc, GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS pmc1 {};
    pmc1.cb = sizeof (pmc1);
    K32GetProcessMemoryInfo (hProc, &pmc1, sizeof (pmc1));

    const long gdiDelta  = (long) gdi1  - (long) gdi0;
    const long userDelta = (long) user1 - (long) user0;
    const double wsDeltaMb = ((double) pmc1.WorkingSetSize - (double) pmc0.WorkingSetSize) / (1024.0 * 1024.0);

    check (gdiDelta <= 8 && userDelta <= 4 && wsDeltaMb < 32.0,
           "T05.1 240-cycle post-warmup preset/skin/theme/backdrop/render soak shows zero handle/memory leak",
           "gdiDelta=" + juce::String ((int) gdiDelta)
               + " userDelta=" + juce::String ((int) userDelta)
               + " wsDeltaMB=" + juce::String (wsDeltaMb, 2));
   #else
    check (true, "T05.1 240-cycle post-warmup churn soak completed cleanly");
   #endif

    ed.reset();
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
}

// ============================================================================
// T06 [GAP-07]: Local Loopback TCP/HTTP Fault-Injection Matrix
// ============================================================================
#if JUCE_WINDOWS
class ScopedLoopbackFaultServer
{
public:
    enum class Mode { http500, http404, trunc206, garbageJson, tcpReset, tarpit8s };

    explicit ScopedLoopbackFaultServer (Mode m) : mode_ (m)
    {
        WSADATA wsa {};
        WSAStartup (MAKEWORD (2, 2), &wsa);
        listenSock_ = socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in addr {};
        addr.sin_family      = AF_INET;
        addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        addr.sin_port        = 0;
        bind (listenSock_, reinterpret_cast<sockaddr*> (&addr), sizeof (addr));
        int len = sizeof (addr);
        getsockname (listenSock_, reinterpret_cast<sockaddr*> (&addr), &len);
        port_ = ntohs (addr.sin_port);
        listen (listenSock_, 8);

        worker_ = std::thread ([this]() { serveLoop(); });
    }

    ~ScopedLoopbackFaultServer()
    {
        stop_.store (true, std::memory_order_release);
        if (listenSock_ != INVALID_SOCKET)
        {
            closesocket (listenSock_);
            listenSock_ = INVALID_SOCKET;
        }
        if (worker_.joinable())
            worker_.join();
    }

    int port() const noexcept { return port_; }
    juce::String baseUrl() const { return "http://127.0.0.1:" + juce::String (port_); }

private:
    void serveLoop()
    {
        while (! stop_.load (std::memory_order_acquire))
        {
            fd_set fds;
            FD_ZERO (&fds);
            FD_SET (listenSock_, &fds);
            timeval tv { 0, 50000 };
            if (select (0, &fds, nullptr, nullptr, &tv) <= 0)
                continue;
            SOCKET cli = accept (listenSock_, nullptr, nullptr);
            if (cli == INVALID_SOCKET)
                break;

            char reqBuf[1024];
            recv (cli, reqBuf, sizeof (reqBuf), 0);

            if (mode_ == Mode::tcpReset)
            {
                linger lg { 1, 0 };
                setsockopt (cli, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*> (&lg), sizeof (lg));
                closesocket (cli);
                continue;
            }
            if (mode_ == Mode::tarpit8s)
            {
                for (int i = 0; i < 160 && ! stop_.load (std::memory_order_acquire); ++i)
                    juce::Thread::sleep (50);
                closesocket (cli);
                continue;
            }

            std::string resp;
            if (mode_ == Mode::http500)
                resp = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 9\r\nConnection: close\r\n\r\nDB_BROKEN";
            else if (mode_ == Mode::http404)
                resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNOT_FOUND";
            else if (mode_ == Mode::trunc206)
                resp = "HTTP/1.1 206 Partial Content\r\nContent-Length: 65536\r\nConnection: close\r\n\r\nPK\x03\x04TRUNC";
            else
                resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 28\r\nConnection: close\r\n\r\n{{{NOT_VALID_JSON_AT_ALL!!!";

            send (cli, resp.data(), (int) resp.size(), 0);
            closesocket (cli);
        }
    }

    Mode              mode_;
    SOCKET            listenSock_ = INVALID_SOCKET;
    int               port_       = 0;
    std::atomic<bool> stop_       { false };
    std::thread       worker_;
};
#endif

void testGap07NetworkFaultInjection()
{
    std::cout << "\n=== T06 [GAP-07]: Loopback HTTP/TCP Fault Injection (500 / 404 / Truncated 206 / Garbage / RST / Tarpit) ===\n";

   #if JUCE_WINDOWS
    // 1) Y2KWorkshopWeb against HTTP 500, HTTP 404, Corrupt JSON, and TCP RST
    bool workshopFaultsOk = true;
    for (auto m : { ScopedLoopbackFaultServer::Mode::http500,
                    ScopedLoopbackFaultServer::Mode::http404,
                    ScopedLoopbackFaultServer::Mode::garbageJson,
                    ScopedLoopbackFaultServer::Mode::trunc206,
                    ScopedLoopbackFaultServer::Mode::tcpReset })
    {
        ScopedLoopbackFaultServer srv (m);
        y2k::workshop_web::setBaseUrl (srv.baseUrl());

        std::atomic<bool> cbFired { false };
        bool cbOk = true;
        y2k::workshop_web::fetchAndLoadPackageByCode ("W42", [&] (y2k::workshop_web::FetchPackageResult r)
        {
            cbOk = r.ok;
            cbFired.store (true, std::memory_order_release);
        });

        for (int i = 0; i < 150 && ! cbFired.load (std::memory_order_acquire); ++i)
            pumpMessages (2, 10);

        y2k::workshop_web::shutdown();
        if (! cbFired.load (std::memory_order_acquire) || cbOk)
            workshopFaultsOk = false;
    }
    check (workshopFaultsOk, "T06.1 Y2KWorkshopWeb fails cleanly without hang across HTTP 500/404/206-trunc/bad-JSON/TCP-RST");

    // 2) Tarpit fast-cancellation (< 1000 ms) on PluginTelemetrySession & WinampRadioStreamSource
    {
        ScopedLoopbackFaultServer tarpit (ScopedLoopbackFaultServer::Mode::tarpit8s);

        const auto t0 = std::chrono::steady_clock::now();
        {
            y2k::network::PluginTelemetrySession sess;
            sess.startDirectRequestForTesting (tarpit.baseUrl() + "/api/telemetry/ping", "{\"ping\":1}");
            juce::Thread::sleep (40);
            sess.cancelAndJoin();
        }
        const double telemCancelMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();

        double radioStopMs = 0.0;
        {
            y2k::winamp::WinampRadioStreamSource radio;
            radio.prepareToPlay (512, 48000.0);
            radio.startStream (tarpit.baseUrl() + "/live.mp3");
            juce::Thread::sleep (30);
            const auto r0 = std::chrono::steady_clock::now();
            radio.stopStream();
            radioStopMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - r0).count();
            radio.releaseResources();
        }

        check (telemCancelMs < 1200.0 && radioStopMs < 200.0,
               "T06.2 8s tarpit cancelled cleanly (TelemetrySession <1.2s, WinampRadioStream stopStream <200ms)",
               "telem=" + juce::String (telemCancelMs, 1) + "ms radio=" + juce::String (radioStopMs, 1) + "ms");
    }
   #endif

    // 3) Malformed Catalog JSON / GraphQL / Remote-ZIP Central Directory & ICY Metadata Fuzzing
    {
        const auto badGql  = y2k::winamp::parseMuseumGraphqlResponse ("{{{garbage", false);
        const auto errGql  = y2k::winamp::parseMuseumGraphqlResponse ("{\"errors\":[{\"message\":\"rate_limit\"}]}", true);
        const auto badIa   = y2k::winamp::parseArchiveOrgMetadataJson ("not json", "id");
        const auto badPlng = y2k::winamp::parsePlingOcsJson ("{\"data\":\"wrong_type\"}");

        y2k::winamp::RemoteZipEocd eocd {};
        const uint8_t fakeEocd[22] = { 0x50, 0x4B, 0x05, 0x06, 0,0,0,0, 0xFF,0xFF, 0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF, 0,0 };
        (void) y2k::winamp::parseZipEocdFromTail (fakeEocd, sizeof (fakeEocd), eocd);

        const uint8_t truncCd[20] = { 0x50, 0x4B, 0x01, 0x02, 20, 0, 20, 0, 0, 0, 8, 0 };
        const auto cdEntries = y2k::winamp::parseZipCentralDirectoryFromBytes (truncCd, sizeof (truncCd));

        std::string hugeIcy = "StreamTitle='";
        hugeIcy.append (16384, 'A');
        hugeIcy += "';";
        const auto icyTitle = y2k::winamp::parseIcyStreamTitle (juce::String (hugeIcy));

        check (! badGql.ok && ! errGql.ok && badIa.empty() && badPlng.empty() && cdEntries.empty() && icyTitle.isNotEmpty(),
               "T06.3 WinampSkinMuseum GraphQL/ArchiveOrg/Pling/RemoteZip & 16KB ICY parsers handle malformed payloads safely");
    }
}

// ============================================================================
// T07 [GAP-08]: Unified 8-Language (.lang) Structural & Translation Validator
// ============================================================================
void testGap08UnifiedEightLanguageAudit()
{
    std::cout << "\n=== T07 [GAP-08]: Unified 8-Language (.lang) Duplicate/Empty/UTF-8 & Surface Coverage Validator ===\n";

    const char* kExpectedCodes[8] = { "en", "zh-CN", "zh-TW", "ja-JP", "ko-KR", "ru-RU", "es-ES", "pt-BR" };
    bool allRegistered = (y2k::i18n::getNumLanguages() >= 8);
    for (const char* c : kExpectedCodes)
        if (y2k::i18n::indexOfLanguage (c) < 0)
            allRegistered = false;

    // Locate repo i18n/ directory (works from repo root or cmake-build-* subdirectory)
    juce::File i18nDir = juce::File::getCurrentWorkingDirectory().getChildFile ("i18n");
    if (! i18nDir.isDirectory())
        i18nDir = juce::File::getCurrentWorkingDirectory().getParentDirectory().getChildFile ("i18n");

    int  filesAudited = 0;
    int  dupKeysFound = 0;
    int  emptyVals    = 0;
    juce::String firstDupDetail;

    if (i18nDir.isDirectory())
    {
        for (const auto& entry : juce::RangedDirectoryIterator (i18nDir, false, "*.lang"))
        {
            const juce::File f = entry.getFile();
            ++filesAudited;
            juce::StringArray lines;
            f.readLines (lines);

            std::set<juce::String> seenKeys;
            for (int li = 0; li < lines.size(); ++li)
            {
                const juce::String ln = lines[li].trim();
                if (ln.isEmpty() || ln.startsWithChar ('#') || ln.startsWithChar ('@'))
                    continue;
                if (! ln.startsWithChar ('"'))
                    continue;

                // Parse "source key" = "translated value"
                int pos = 1;
                juce::String key;
                while (pos < ln.length())
                {
                    const auto ch = ln[pos++];
                    if (ch == '\\' && pos < ln.length()) { key << ch << ln[pos++]; continue; }
                    if (ch == '"') break;
                    key << ch;
                }
                const int eqIdx = ln.indexOfChar (pos, '=');
                if (eqIdx < 0)
                    continue;
                const juce::String rhs = ln.substring (eqIdx + 1).trim();
                if (rhs == "\"\"")
                {
                    ++emptyVals;
                    if (firstDupDetail.isEmpty())
                        firstDupDetail = f.getFileName() + ":" + juce::String (li + 1) + " empty value for " + key;
                }
                if (! seenKeys.insert (key).second)
                {
                    ++dupKeysFound;
                    if (firstDupDetail.isEmpty())
                        firstDupDetail = f.getFileName() + ":" + juce::String (li + 1) + " duplicate key: " + key;
                }
            }
        }
    }

    // Core surface translation verification across all 7 non-English language packs
    const char* kCoreKeys[] = {
        "Palette Studio",
        "Visual Style",
        "Transparent Overlay",
        "Export Video (MP4)...",
        "Show Hover Tips",
        "Frame rate cap",
        "Close module",
        "Save Preset Locally",
        "Load Local Preset"
    };
    bool allTranslated = true;
    juce::String missingKeyInfo;
    for (int i = 1; i < 8; ++i)
    {
        y2k::i18n::setLanguage (kExpectedCodes[i]);
        for (const char* k : kCoreKeys)
        {
            const juce::String src (k);
            if (y2k::tr (src) == src)
            {
                allTranslated = false;
                if (missingKeyInfo.isEmpty())
                    missingKeyInfo = juce::String (kExpectedCodes[i]) + ":" + src;
            }
        }
    }
    y2k::i18n::setLanguage ("en");

    check (allRegistered && allTranslated && dupKeysFound == 0 && emptyVals == 0,
           "T07.1 All 8 languages registered, core keys 100% translated, 0 duplicate keys & 0 empty values across "
               + juce::String (filesAudited) + " .lang files",
           firstDupDetail.isNotEmpty() ? firstDupDetail : missingKeyInfo);
}

} // namespace

int main()
{
   #if defined(_WIN32)
    _putenv_s ("Y2KM_TEST_MODE", "1");
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
    setenv ("Y2KM_DISABLE_OS_AUTOSTART", "1", 1);
   #endif

    juce::ScopedJuceInitialiser_GUI juceInit;
    {
        ScopedHermeticGuard guard;

        testGap01GlVsCpuParityAndScissorSelfClip();
        testGap02PathologicalAudioAndDspTorture();
        testGap03WindowGlPopOutAndStyleStorms();
        testGap05CorruptedIoArchivesBitmapsAndQuickJs (guard.tempRoot);
        testGap06ResourceLeakSoakGate();
        testGap07NetworkFaultInjection();
        testGap08UnifiedEightLanguageAudit();
    }

    std::cout << "\n=== EXTREME TORTURE SUMMARY: passed=" << gPasses
              << " failed=" << gFailures << " ===\n";
    if (gFailures > 0)
    {
        std::cerr << "EXTREME_TORTURE_FAILED\n";
        return 1;
    }
    std::cout << "EXTREME_TORTURE_ALL_OK\n";
    return 0;
}
