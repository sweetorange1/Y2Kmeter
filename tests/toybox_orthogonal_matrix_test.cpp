// ============================================================================
// tests/toybox_orthogonal_matrix_test.cpp
//   All-Module x All-Style Orthogonal Toybox Click Interaction,
//   Hold-Read Decoupling, Universal Settings Toggle & Floating Z-Order Suite:
//
//   M1: All current ModulePanel classes x 18 appearances, with the same palette.
//      Step the actual module actors to t = 0.12s, then hash the isolated
//      overlay. The 13 families must stay distinct even without the extra
//      Windows drag marquee. Classic and Luna share a motion model, as
//      do the two chrome variants. All actors must expire after their TTL.
//      Y2KM_TOY_SCREENSHOTS optionally exports actual panel renders.
//      Y2KM_SECOND_SCREEN_DUMP=<directory> runs only the separate software
//      contact-sheet and timing pass. No editor, device or native window.
//
//   M2 [Hard Law #3 - Universal Default-ON Per-Module Settings Toggle]:
//      Verifies all modules default to isToyInteractionEnabled() == true,
//      toggle OFF clears active actors & blocks clicks, toggle ON restores
//      clicks, ValueTree savePersistentState/restorePersistentState round-trips
//      false <-> true, Spectrogram3D exposes separate "Toybox interaction" &
//      "View drag" toggles, and native settings UI controls exist on Milkdrop
//      ([tweak] chip), Winamp (menu id=25), and VirtuPet (Pet Settings id=36).
//
//   M3 [Hard Law #2 - Hold-Read / Freeze / 3D-Orbit / Key-Audition Decoupling]:
//      With Toybox interaction turned OFF (setToyInteractionEnabled(false)),
//      verifies all 9 functional hold/drag data-reading features remain 100%
//      operational: Spectrum bullet-time, Oscilloscope 50x slow-mo, Waveform
//      hold freeze, Spectrogram hold freeze, StereoMap bullet-time, WovenScope
//      hold slow-mo, Spectrogram3D 3D camera orbit, VisualStage 3D drag, and
//      HarmonicRoll piano-key audition + roll hold-freeze.
//
//   M4 [Child-Control Exclusions & Focused FloatingModuleWindow Dispatch]:
//      Verifies interactive child zones (Recorder REC dot, Utility tool tabs,
//      Milkdrop top overlay bar, Winamp transport/close buttons) never misfire
//      Toybox, while clicking a popped-out FloatingModuleWindow and floating
//      MilkdropModule routes & composites Toybox overlays cleanly.
//
//   Hermetic Safety: Pure ASCII source, Y2KM_TEST_MODE=1, DWMWA_CLOAK /
//   setWindowOpacity(0.0f) on temporary peers, RAII global state restoration.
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
#include "scoped_test_gui.h"

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/MacAppLifecycle.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/StereoSpeakersModule.h"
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
#include "source/ui/modules/TempoKeyModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/HistoryClock.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#if JUCE_WINDOWS
 #include "source/standalone/WallpaperOrb.h"
#endif
#include "source/ui/palette/ModulePalette.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <typeinfo>
#include <vector>

juce::String getDesktopToyReadoutForTest (const ModulePanel&);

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

void pumpBrief (int rounds = 4, int sleepMs = 2)
{
   #if defined(_WIN32)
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

juce::MouseEvent makeMouseEv (juce::Component& comp,
                              juce::Point<int> localPos,
                              juce::ModifierKeys mods,
                              juce::Point<int> downPos,
                              bool isDrag = false)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (src, localPos.toFloat(), mods,
                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &comp, &comp, now, downPos.toFloat(), now, 1, isDrag);
}

void clickAt (juce::Component& comp, juce::Point<int> pt)
{
    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto none = juce::ModifierKeys();
    comp.mouseMove (makeMouseEv (comp, pt, none, pt));
    comp.mouseDown (makeMouseEv (comp, pt, left, pt));
    comp.mouseUp   (makeMouseEv (comp, pt, none, pt));
}

struct ScopedHermeticState
{
    PinkXP::SkinId       origSkin;
    PinkXP::ThemeId      origTheme;
    int                  origDesktop = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
    int                  origMetal   = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
    PinkXP::BackdropMode origBackdrop;
    float                origScale;
    juce::String         origLang;

    ScopedHermeticState()
        : origSkin (PinkXP::getCurrentSkin()),
          origTheme (PinkXP::getCurrentThemeId()),
          origBackdrop (PinkXP::getBackdropMode()),
          origScale (PinkXP::uiScale()),
          origLang (y2k::i18n::getCurrentLanguageCode())
    {
    }

    ~ScopedHermeticState()
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        PinkXP::applyBackdropMode (origBackdrop);
        PinkXP::restoreSkin (origSkin, origDesktop, origMetal);
        PinkXP::applyTheme (origTheme);
        PinkXP::setUiScale (origScale);
        if (origLang.isNotEmpty())
            y2k::i18n::setLanguage (origLang);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        PinkXP::releaseChromaHoverTracker();
    }
};

struct ModuleSpec
{
    ModuleType  type;
    const char* name;
    // Independent expectations for the drawer's stable public IDs and indices.
    // The three native menus have no drawer selector.
    const char* styleId;
    int         ordinaryStyles;
};

constexpr ModuleSpec kModules[] {
    { ModuleType::loudness,        "Loudness",        "style",            2 },
    { ModuleType::oscilloscope,    "Oscilloscope",    "displayMode",      3 },
    { ModuleType::spectrum,        "Spectrum",        "fillStyle",        7 },
    { ModuleType::phase,           "Phase",           "gonioStyle",       2 },
    { ModuleType::dynamics,        "Dynamics",        "style",            3 },
    { ModuleType::waveform,        "Waveform",        "symmetric",        2 },
    { ModuleType::vuMeter,         "VuMeter",         "meterType",        2 },
    { ModuleType::spectrogram,     "Spectrogram",     "displayStyle",     1 },
    { ModuleType::spectrogram3d,   "Spectrogram3D",   "renderStyle",      6 },
    { ModuleType::stereoField,     "StereoField",     "dotShape",         3 },
    { ModuleType::stereoMap,       "StereoMap",       "style",            3 },
    { ModuleType::virtuPet,        "VirtuPet",        nullptr,            0 },
    { ModuleType::milkdrop,        "Milkdrop",        nullptr,            0 },
    { ModuleType::tempoKey,        "TempoKey",        "displayStyle",     1 },
    { ModuleType::recorder,        "Recorder",        "recorderDisplay",  4 },
    { ModuleType::systemMonitor,   "SystemMonitor",   "style",            4 },
    { ModuleType::utility,         "Utility",         "displayStyle",     1 },
    { ModuleType::wovenScope,      "WovenScope",      "stylePreset",      6 },
    { ModuleType::harmonicRoll,    "HarmonicRoll",    "displayStyle",     1 },
    { ModuleType::visualStage,     "VisualStage",     "polar_mode",       8 },
    { ModuleType::winampPlayer,    "Winamp",          nullptr,            0 },
    { ModuleType::trackCard,       "TrackCard",       "style",            6 },
    { ModuleType::liquidChrome,    "LiquidChrome",    "lcShape",          6 },
    { ModuleType::stereoSpeakers,  "StereoSpeakers",  "speakerModel",     8 },
};
constexpr int kModuleCount = (int) std::size (kModules);

void checkModuleCoverage (const ModuleWorkspace& workspace)
{
    // The standalone editor registers the full Add menu, including detached
    // panels. canAddType() would hide singletons already open in this layout.
    // Resolve saved-layout aliases through the same migration as createModule().
    std::set<ModuleType> registered;
    for (const auto type : workspace.getAvailableModuleTypesForTest())
    {
        juce::ValueTree seed;
        registered.insert (resolveRetiredModuleType (type, seed));
    }

    std::set<ModuleType> fixtures;
    for (const auto& spec : kModules)
        fixtures.insert (spec.type);
    check (fixtures.size() == std::size (kModules), "M0.1 Toybox module fixtures are unique");

    juce::StringArray missing;
    for (const auto type : registered)
        if (fixtures.count (type) == 0)
            missing.add (moduleTypeToString (type) + " (#" + juce::String ((int) type) + ")");
    check (! registered.empty() && missing.isEmpty(),
           "M0.2 Every registered panel has a Toybox module x skin fixture",
           registered.empty() ? juce::String ("Empty standalone Add menu")
                              : "Add to kModules and createModuleInstance: " + missing.joinIntoString (", "));
}

struct ToyStyle
{
    PinkXP::SkinId skin;
    int variant;
    const char* name;
    void apply() const { PinkXP::applySkinVariant (skin, variant); }
};

constexpr std::array<ToyStyle, 18> kStyles {{
    { PinkXP::SkinId::pixelClassic, 0, "pixelClassic" },
    { PinkXP::SkinId::pinkXP, 0, "classic" },
    { PinkXP::SkinId::pinkXP, 1, "luna" },
    { PinkXP::SkinId::chrome, 0, "mirror" },
    { PinkXP::SkinId::chrome, 1, "mercury" },
    { PinkXP::SkinId::modern, 0, "modern" },
    { PinkXP::SkinId::glass, 0, "glass" },
    { PinkXP::SkinId::neon, 0, "neon" },
    { PinkXP::SkinId::crt, 0, "crt" },
    { PinkXP::SkinId::blueberryMD, 0, "blueberryMD" },
    { PinkXP::SkinId::midnightVCD, 0, "midnightVCD" },
    { PinkXP::SkinId::dolphinDeck, 0, "dolphinDeck" },
    { PinkXP::SkinId::purikura, 0, "purikura" },
    { PinkXP::SkinId::basementRave, 0, "basementRave" },
    { PinkXP::SkinId::flipPhone, 0, "flipPhone" },
    { PinkXP::SkinId::airPop, 0, "airPop" },
    { PinkXP::SkinId::miniDV, 0, "miniDV" },
    { PinkXP::SkinId::redline, 0, "redline" }
}};

std::unique_ptr<ModulePanel> createModuleInstance (ModuleType mt, AnalyserHub& hub)
{
    switch (mt)
    {
        case ModuleType::loudness:      return std::make_unique<LoudnessModule> (hub);
        case ModuleType::oscilloscope:  return std::make_unique<OscilloscopeModule> (hub);
        case ModuleType::spectrum:      return std::make_unique<SpectrumModule> (hub);
        case ModuleType::phase:         return std::make_unique<PhaseModule> (hub);
        case ModuleType::dynamics:      return std::make_unique<DynamicsModule> (hub);
        case ModuleType::waveform:      return std::make_unique<WaveformModule> (hub);
        case ModuleType::vuMeter:       return std::make_unique<VuMeterModule> (hub);
        case ModuleType::spectrogram:   return std::make_unique<SpectrogramModule> (hub);
        case ModuleType::spectrogram3d: return std::make_unique<Spectrogram3DModule> (hub);
        case ModuleType::stereoField:   return std::make_unique<StereoFieldModule> (hub);
        case ModuleType::stereoMap:     return std::make_unique<StereoMapModule> (hub);
        case ModuleType::virtuPet:      return std::make_unique<VirtuPetModule> (/*deferInitialRoleLoad=*/true);
        case ModuleType::milkdrop:
        {
            auto m = std::make_unique<MilkdropModule> (&hub, nullptr);
            m->setFocusVisual (false);
            return m;
        }
        case ModuleType::tempoKey:      return std::make_unique<TempoKeyModule> (hub);
        case ModuleType::recorder:      return std::make_unique<RecorderModule> (hub);
        case ModuleType::systemMonitor: return std::make_unique<SystemMonitorModule>();
        case ModuleType::utility:       return std::make_unique<UtilityModule> (false);
        case ModuleType::wovenScope:    return std::make_unique<WovenScopeModule> (hub);
        case ModuleType::harmonicRoll:  return std::make_unique<HarmonicRollModule> (hub);
        case ModuleType::visualStage:   return std::make_unique<VisualStageModule> (hub);
        case ModuleType::winampPlayer:  return std::make_unique<WinampModule>();
        case ModuleType::trackCard:     return std::make_unique<TrackCardModule> (hub, false);
        case ModuleType::liquidChrome:   return std::make_unique<LiquidChromeModule> (hub);
        case ModuleType::stereoSpeakers: return std::make_unique<StereoSpeakersModule> (hub);
        default:                        return nullptr;
    }
}

AnalyserHub::FrameSnapshot makeRichFrame (uint64_t tick)
{
    AnalyserHub::FrameSnapshot f;
    f.activeMask = ~0u;
    f.tickCount  = tick;
    f.timeSec    = (double) tick / 60.0;
    f.dtSec      = 1.0f / 60.0f;
    f.oscTotalSamples = tick * 800u;

    f.loudness.lufsM     = -13.5f;
    f.loudness.lufsS     = -14.2f;
    f.loudness.lufsI     = -14.0f;
    f.loudness.rmsL      = -15.0f;
    f.loudness.rmsR      = -14.6f;
    f.loudness.truePeakL = -1.2f;
    f.loudness.truePeakR = -1.0f;

    f.phase.correlation = 0.72f;
    f.phase.width       = 0.58f;
    f.phase.balance     = 0.06f;

    f.dynamics.peakL        = -3.2f;
    f.dynamics.peakR        = -2.9f;
    f.dynamics.rmsL         = -14.5f;
    f.dynamics.rmsR         = -14.1f;
    f.dynamics.crest        = 11.3f;
    f.dynamics.shortDR      = 10.4f;
    f.dynamics.integratedDR = 10.8f;

    f.pitch.hue01      = 0.35f;
    f.pitch.confidence = 0.88f;

    const float ph = (float) tick * 0.21f;
    for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
    {
        const double t = (double) i / 48000.0;
        f.oscL[(size_t) i] = 0.55f * (float) std::sin (6.2831853 * 220.0 * t + ph)
                           + 0.22f * (float) std::sin (6.2831853 * 660.0 * t);
        f.oscR[(size_t) i] = 0.48f * (float) std::cos (6.2831853 * 220.0 * t + ph)
                           + 0.20f * (float) std::sin (6.2831853 * 880.0 * t);
    }
    for (int b = 0; b < AnalyserHub::spectrumBins; ++b)
    {
        const float v = -48.0f + 26.0f * std::sin ((float) b * 0.045f + ph);
        f.spectrumMag[(size_t) b]  = v;
        f.spectrumData[(size_t) b] = juce::jlimit (0.0f, 1.0f, (v + 90.0f) / 90.0f);
    }
    return f;
}

// Opt-in, offscreen review of real panels. Honour the same per-module
// minimums as the workspace, including cards with a fixed minimum width.
int dumpAspectRatios (const juce::File& directory)
{
    if (directory.createDirectory().failed())
        return 1;
    PinkXP::setUiScale (1.f);
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    struct Size { int width, height; };
    for (const auto& spec : kModules)
    {
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000.0, 512);
        hub->setExternalFrameClock (true);
        auto panel = createModuleInstance (spec.type, *hub);
        if (! panel)
            return 1;
        if (auto* direct = dynamic_cast<GlDirectModuleBase*> (panel.get()))
            direct->setGlHostAvailable (false);
        panel->setVisible (true);
        panel->setThemeExclusive (false);
        const auto render = [&] (Size requested, const char* variant = "")
        {
            const int w = juce::jmax (requested.width, panel->getMinWidth());
            const int h = juce::jmax (requested.height, panel->getMinHeight());
            const auto name = juce::String (spec.name) + variant + "-" + juce::String (w) + "x" + juce::String (h);
            std::cout << "[Aspect] " << name << "\n";
            panel->setSize (w, h);
            if (auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (panel.get()))
                for (uint64_t t = 1; t <= 50; ++t)
                    listener->onFrame (makeRichFrame (t));
            juce::Image image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
            juce::Graphics g (image);
            panel->paintEntireComponent (g, true);
            juce::MemoryOutputStream png;
            check (juce::PNGImageFormat().writeImageToStream (image, png)
                   && directory.getChildFile (name + ".png").replaceWithData (png.getData(), png.getDataSize()),
                   name + " offscreen capture");
        };
        for (const Size size : { Size {384, 256}, Size {160, 720}, Size {720, 112} })
            render (size);
        switch (spec.type)
        {
            case ModuleType::phase:
            case ModuleType::loudness:
            case ModuleType::dynamics:
            case ModuleType::harmonicRoll:
            case ModuleType::stereoMap:
                render ({ 64, 640 });
                render ({ 640, 64 });
                break;
            case ModuleType::tempoKey: render ({ 160, 96 }); break;
            case ModuleType::trackCard:
                render ({ 260, 70 });
                render ({ 420, 107 });
                break;
            default: break;
        }
        // Exercise styles and UI scales for which title and label insets
        // could previously consume the entire body of a valid panel.
        switch (spec.type)
        {
            case ModuleType::vuMeter:
                PinkXP::setUiScale (1.3f);
                panel->setParamValue ("meterType", 1);
                panel->setParamValue ("barDialStyle", 3);
                render ({ 640, 80 }, "-mirror");
                panel->setParamValue ("barDialStyle", 4);
                render ({ 640, 80 }, "-minimal");
                break;
            case ModuleType::waveform:
                panel->setParamValue ("dual", 1);
                panel->setParamValue ("showGuides", 1);
                render ({ 640, 64 }, "-dual");
                break;
            case ModuleType::trackCard:
                panel->setParamValue ("style", 2);
                render ({ 420, 107 }, "-poster");
                panel->setParamValue ("style", 4);
                render ({ 420, 114 }, "-cassette");
                break;
            case ModuleType::systemMonitor:
            case ModuleType::dynamics:
                panel->setParamValue ("style", 1);
                render ({ 128, 640 }, "-bars");
                render ({ 640, 80 }, "-bars");
                break;
            case ModuleType::stereoMap:
                PinkXP::setUiScale (1.5f);
                render ({ 640, 80 }, "-scaled");
                break;
            case ModuleType::wovenScope:
                PinkXP::setUiScale (1.5f);
                panel->setThemeExclusive (true);
                render ({ 640, 64 }, "-scaled");
                break;
            default: break;
        }
        PinkXP::setUiScale (1.f);
    }
    return gFailures > 0 ? 1 : 0;
}

// Render actual panels at their final sizes. There is deliberately no
// processor, device manager, desktop peer, GL context or message pump here.
int dumpSecondScreen (const juce::File& directory)
{
    if (auto result = directory.createDirectory(); result.failed())
    {
        std::cerr << "Cannot create second-screen directory: " << result.getErrorMessage() << "\n";
        return 1;
    }

    struct Layout { const char* name; int w, h, columns, rows; bool transparent; };
    constexpr Layout layouts[] {
        { "strip",       1920, 144, 6, 1, false },
        { "window",      1120, 620, 3, 2, false },
        { "small",        480, 164, 3, 1, false },
        { "transparent", 1920, 144, 6, 1, true  }
    };
    constexpr ModuleType types[] { ModuleType::spectrum, ModuleType::oscilloscope, ModuleType::vuMeter,
                                   ModuleType::waveform, ModuleType::phase, ModuleType::loudness };
    constexpr int warmup = 52, warmPaints = 6, samples = 41;
    std::vector<AnalyserHub::FrameSnapshot> input;
    input.reserve (warmup + samples);
    for (int i = 1; i <= warmup + samples; ++i)
        input.push_back (makeRichFrame ((uint64_t) i));

    PinkXP::setUiScale (1.f);
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    juce::String csv ("style,layout,width,height,panels,title_area_pct,clear_area_pct,samples,paint_p50_ms,paint_p95_ms\n");
    std::cout << "[SECOND_SCREEN] JUCE SoftwareImageType, full panel paint only, "
              << "language=" << y2k::i18n::getCurrentLanguageCode() << " history=" << warmup << " warmup=" << warmPaints
              << " timed=" << samples << "\n";

    for (const auto& style : kStyles)
    {
        style.apply();
        PinkXP::applyMatchingSkinPalette();
        for (const auto& layout : layouts)
        {
            PinkXP::applyBackdropMode (layout.transparent ? PinkXP::BackdropMode::transparentClickThrough
                                                        : PinkXP::BackdropMode::normal);
            const auto stem = juce::String (style.name) + "-" + layout.name;
            auto hub = std::make_unique<AnalyserHub>();
            hub->prepare (48000.0, 512);
            hub->setExternalFrameClock (true);
            hub->startFrameDispatcher (60);
            juce::Component stage;
            stage.setSize (layout.w, layout.h);
            stage.setVisible (true);
            std::vector<std::unique_ptr<ModulePanel>> panels;
            std::vector<AnalyserHub::FrameListener*> listeners;
            int titleArea = 0;
            const int count = layout.columns * layout.rows;
            for (int i = 0; i < count; ++i)
            {
                auto panel = createModuleInstance (types[i], *hub);
                auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (panel.get());
                if (! listener) { check (false, stem + " missing panel listener"); return 1; }
                if (auto* direct = dynamic_cast<GlDirectModuleBase*> (panel.get()))
                    direct->setGlHostAvailable (false);
                if (auto* wave = dynamic_cast<WaveformModule*> (panel.get()))
                    wave->setPixelsPerSecond (480.f);
                const int col = i % layout.columns, row = i / layout.columns;
                const auto cell = juce::Rectangle<int>::leftTopRightBottom (
                    col * layout.w / layout.columns, row * layout.h / layout.rows,
                    (col + 1) * layout.w / layout.columns, (row + 1) * layout.h / layout.rows);
                stage.addAndMakeVisible (*panel);
                panel->setBounds (cell.reduced (1));
                if (! PinkXP::shouldHideModuleChrome (*panel) && ! panel->isPanelChromeHidden())
                {
                    const auto bar = panel->getTitleBarBoundsForTest().getIntersection (panel->getLocalBounds());
                    titleArea += bar.getWidth() * bar.getHeight();
                }
                listeners.push_back (listener);
                panels.push_back (std::move (panel));
            }

            juce::Image image (juce::Image::ARGB, layout.w, layout.h, true, juce::SoftwareImageType {});
            std::array<double, samples> paintMs {};
            bool hasSignal = false;
            for (int i = 0; i < warmup + samples; ++i)
            {
                // 800 existing fixture samples per tick at 48 kHz / 60 Hz.
                // The hub updates the FFT and history buffers in memory.
                const auto& src = input[(size_t) i];
                constexpr int first = AnalyserHub::oscilloscopeBufferSize - 800;
                hub->pushStereo (src.oscL.data() + first, src.oscR.data() + first, 512, 2);
                hub->pushStereo (src.oscL.data() + first + 512, src.oscR.data() + first + 512, 288, 2);
                hub->dispatchFrameNow (src.timeSec);
                const auto frame = hub->getLatestFrame();
                if (! frame) { check (false, stem + " missing analysis frame"); return 1; }
                // FrameDispatcher skips components without a showing peer.
                for (auto* listener : listeners) listener->onFrame (*frame);
                if (i >= warmup && ! frame->oscSilent && ! frame->spectrumSilent) hasSignal = true;
                if (i < warmup - warmPaints) continue;

                const auto start = juce::Time::getMillisecondCounterHiRes();
                image.clear (image.getBounds(), layout.transparent ? juce::Colours::transparentBlack : PinkXP::desktop);
                {
                    juce::Graphics g (image);
                    stage.paintEntireComponent (g, true);
                }
                if (i >= warmup)
                    paintMs[(size_t) (i - warmup)] = juce::Time::getMillisecondCounterHiRes() - start;
            }
            hub->stopFrameDispatcher();
            std::sort (paintMs.begin(), paintMs.end());
            const double p50 = paintMs[samples / 2], p95 = paintMs[(samples * 95 + 99) / 100 - 1];
            int clear = 0;
            {
                juce::Image::BitmapData data (image, juce::Image::BitmapData::readOnly);
                for (int y = 0; y < layout.h; ++y)
                {
                    const auto* row = reinterpret_cast<const juce::PixelARGB*> (data.getLinePointer (y));
                    for (int x = 0; x < layout.w; ++x) clear += row[x].getAlpha() == 0;
                }
            }
            const int area = layout.w * layout.h;
            const auto titlePct = juce::String (100.0 * titleArea / area, 2);
            const auto clearPct = juce::String (100.0 * clear / area, 2);
            csv << style.name << "," << layout.name << "," << layout.w << "," << layout.h << "," << count
                << "," << titlePct << "," << clearPct << "," << samples << ","
                << juce::String (p50, 3) << "," << juce::String (p95, 3) << "\n";
            juce::MemoryOutputStream png;
            const bool saved = juce::PNGImageFormat().writeImageToStream (image, png)
                            && directory.getChildFile (stem + ".png").replaceWithData (png.getData(), png.getDataSize());
            check (saved && hasSignal && clear < area && stage.getPeer() == nullptr,
                   stem + " title=" + titlePct + "% clear=" + clearPct + "% p50=" + juce::String (p50, 3)
                       + "ms p95=" + juce::String (p95, 3) + "ms",
                   "saved=" + juce::String ((int) saved) + " signal=" + juce::String ((int) hasSignal));
        }
    }
    check (directory.getChildFile ("paint-times.csv").replaceWithText (csv), "second-screen CSV");
    return gFailures > 0 ? 1 : 0;
}

void warmModuleLayoutAndTelemetry (ModulePanel& mod, int w = 640, int h = 380)
{
    mod.setBounds (0, 0, w, h);
    mod.resized();
    if (auto* fl = dynamic_cast<AnalyserHub::FrameListener*> (&mod))
    {
        for (uint64_t t = 1; t <= 6; ++t)
            fl->onFrame (makeRichFrame (t));
    }
    juce::Image warmImg (juce::Image::ARGB, juce::jmax (16, mod.getWidth()), juce::jmax (16, mod.getHeight()),
                         true, juce::SoftwareImageType {});
    juce::Graphics wg (warmImg);
    mod.paintEntireComponent (wg, true);
}

bool findDeterministicToyHitPoint (ModulePanel& mod, juce::Point<int>& outPt, ToyHit& outHit)
{
    const int w = mod.getWidth();
    const int h = mod.getHeight();
    // Prefer center-outward scan where BOTH toyAccepts and specialized toyHitTest succeed
    const std::pair<int, int> candidates[] = {
        { w / 2, h / 2 }, { w / 3, h / 2 }, { (2 * w) / 3, h / 2 },
        { w / 2, h / 3 }, { w / 2, (2 * h) / 3 }, { w / 4, h / 2 },
        { (3 * w) / 4, h / 2 }, { w / 3, h / 3 }, { (2 * w) / 3, (2 * h) / 3 }
    };
    for (const auto& [cx, cy] : candidates)
    {
        const juce::Point<int> p (cx, cy);
        ToyHit hit;
        if (mod.toyAccepts (p) && mod.toyHitTest (p, hit))
        {
            outPt  = p;
            outHit = hit;
            return true;
        }
    }
    for (int y = 18; y < h - 14; y += 12)
    {
        for (int x = 14; x < w - 14; x += 12)
        {
            const juce::Point<int> p (x, y);
            ToyHit hit;
            if (mod.toyAccepts (p) && mod.toyHitTest (p, hit))
            {
                outPt  = p;
                outHit = hit;
                return true;
            }
        }
    }
    return false;
}

struct OverlayHashResult
{
    uint64_t hash64      = 0;
    int      nonZeroPx   = 0;
};

OverlayHashResult hashOverlayImage (const juce::Image& img)
{
    OverlayHashResult res;
    uint64_t h = 14695981039346656037ull;
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < img.getHeight(); ++y)
    {
        for (int x = 0; x < img.getWidth(); ++x)
        {
            const juce::uint32 argb = img.getPixelAt (x, y).getARGB();
            if ((argb >> 24) != 0u)
                ++res.nonZeroPx;
            for (int b = 0; b < 4; ++b)
            {
                h ^= (uint64_t) ((argb >> (b * 8)) & 0xFFu);
                h *= 1099511628211ull;
            }
        }
    }
    res.hash64 = h;
    return res;
}

// ============================================================================
// All appearances use one colour scheme to catch silent fallbacks to CRT
// artwork. Verify gesture input and the enlarged hover/drag paint region.
void testDeviceOrbsAndRoles()
{
    const auto oldSkin = PinkXP::getCurrentSkin();
    const auto oldTheme = PinkXP::getCurrentThemeId();
    PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);
   #if JUCE_WINDOWS
    std::set<uint64_t> orbs;
   #endif
    std::set<ToyObjectSet> objects;
    for (const auto& style : kStyles)
    {
        style.apply();
        if (const auto* set = millenniumToyObjects (style.skin))
        {
            objects.insert (*set);
            check (toyRoleEmoji (ToyRole::Reward) == set->front()
                   && toyRoleEmoji (ToyRole::Pin) == set->back()
                   && toyRoleEmoji (ToyRole::Alert) == EmojiId::Warning
                   && toyRoleEmoji (ToyRole::Clear) == EmojiId::Check
                   && toyRoleEmoji (ToyRole::Flame) == EmojiId::Fire,
                   juce::String (style.name) + " role semantics");
        }
       #if JUCE_WINDOWS
        // The wallpaper console exists only in the Windows standalone app.
        for (int state = 0; state < 3; ++state)
        {
            juce::Image image (juce::Image::ARGB, 74, 74, true, juce::SoftwareImageType {});
            const juce::Rectangle<int> area (6, 6, 62, 62);
            {
                juce::Graphics g (image);
                y2k::standalone::paintWallpaperOrb (g, area, state == 0 ? 0.f : 1.f, state == 2, state == 2);
            }
            const auto result = hashOverlayImage (image);
            if (state == 0) orbs.insert (result.hash64);
            check (result.nonZeroPx > 0 && image.getPixelAt (0, 0).isTransparent()
                   && image.getPixelAt (73, 73).isTransparent(), juce::String (style.name) + " orb bounds");
        }
       #endif
    }
    check (objects.size() == 9, "device fountains have distinct object pools");
   #if JUCE_WINDOWS
    check (orbs.size() == kStyles.size(), "all wallpaper orbs have distinct idle artwork");
   #endif
    PinkXP::applySkin (oldSkin);
    PinkXP::applyTheme (oldTheme);
}

// M1: Module x style pixel-distinct orthogonality gate
// ============================================================================
void testM1AllModulesByStyle (AnalyserHub& hub, ToyDirector& director)
{
    std::cout << "\n=== M1: " << kModuleCount << " Modules x " << kStyles.size() << " Styles = "
              << kModuleCount * kStyles.size() << " Pixel-Distinct Orthogonal Click Effects ===\n";

    // Pin a single ThemeId so palette differences cannot supply the signature.
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);
    PinkXP::setUiScale (1.0f);
    y2k::i18n::setLanguage ("en");
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    int totalCellsNonEmpty = 0;
    int modulesDistinct = 0;
    int uncalibratedDrags = 0;
    bool allIdleCleanAfterTtl = true;
    juce::String firstFail;

    for (const auto& ms : kModules)
    {
        // Resolve a single shared click coordinate on a reference instance first.
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);
        auto refMod = createModuleInstance (ms.type, hub);
        if (refMod == nullptr)
        {
            if (firstFail.isEmpty()) firstFail = juce::String (ms.name) + ": createModuleInstance returned null";
            continue;
        }
        warmModuleLayoutAndTelemetry (*refMod);
        juce::Point<int> sharedClickPt (320, 190);
        ToyHit dummyHit;
        const bool foundPt = findDeterministicToyHitPoint (*refMod, sharedClickPt, dummyHit);
        if (! foundPt && firstFail.isEmpty())
            firstFail = juce::String (ms.name) + ": no valid toyAccepts point found";

        std::set<uint64_t> skinHashes;
        bool moduleNonEmpty = true;

        for (size_t si = 0; si < kStyles.size(); ++si)
        {
            kStyles[si].apply();
            PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl); // keep theme strictly constant!

            auto mod = createModuleInstance (ms.type, hub);
            warmModuleLayoutAndTelemetry (*mod);

            juce::Point<int> pt = sharedClickPt;
            ToyHit hit;
            if (! (mod->toyAccepts (pt) && mod->toyHitTest (pt, hit)))
            {
                if (! findDeterministicToyHitPoint (*mod, pt, hit))
                {
                    moduleNonEmpty = false;
                    if (firstFail.isEmpty())
                        firstFail = juce::String (ms.name) + "/" + kStyles[si].name + ": toyHitTest/toyAccepts missed";
                    continue;
                }
            }

            mod->toyState = std::make_unique<ModuleToyState> (*mod, director);
            ToyContext ctx;
            ctx.director = &director;
            ctx.panel    = mod.get();
            ctx.state    = mod->toyState.get();
            ctx.hit      = hit;

            mod->toyPoke (hit, ctx);

            // Step 3 deterministic 40ms frames -> t = 0.12s
            for (int step = 0; step < 3; ++step)
                mod->toyState->step (0.04f);

            const int ow = juce::jmax (64, mod->getWidth());
            const int oh = juce::jmax (64, mod->getHeight());
            juce::Image overlayOnly (juce::Image::ARGB, ow, oh, true, juce::SoftwareImageType {});
            {
                juce::Graphics og (overlayOnly);
                mod->toyState->paint (og);
            }
            // Also verify full panel compositing with active Toybox actor
            {
                juce::Image fullImg (juce::Image::ARGB, ow, oh, true, juce::SoftwareImageType {});
                juce::Graphics fg (fullImg);
                mod->paintEntireComponent (fg, true);
            }

            const auto hr = hashOverlayImage (overlayOnly);
            if (hr.nonZeroPx > 0)
            {
                ++totalCellsNonEmpty;
                if (kStyles[si].variant == 0) skinHashes.insert (hr.hash64);
            }
            else
            {
                moduleNonEmpty = false;
                if (firstFail.isEmpty())
                    firstFail = juce::String (ms.name) + "/" + kStyles[si].name + ": 0 painted pixels";
            }

            // Exercise the extra gesture only after measuring each instrument's
            // own artwork. A marquee must not invent a ruler for other panels.
            if (kStyles[si].skin == PinkXP::SkinId::pinkXP && ms.type != ModuleType::spectrum
                && ms.type != ModuleType::waveform)
            {
                const auto area = mod->getContentBounds();
                const int dx = hit.pos.x < (float) area.getCentreX() ? 84 : -84;
                beginDesktopToyGesture (ctx, hit);
                updateDesktopToyGesture (*mod, hit.pos.translated ((float) dx, 12.f), true);
                mod->toyState->step (.016f);
                if (getDesktopToyReadoutForTest (*mod).isEmpty()) ++uncalibratedDrags;
                else if (firstFail.isEmpty()) firstFail = juce::String (ms.name) + " unexpected drag units";
            }

            // Advance past actor TTL -> verify 0 steady-state idle actors left alive
            for (int drain = 0; drain < 30; ++drain)
                mod->toyState->step (0.5f);
            if (! mod->toyState->actors.empty())
            {
                allIdleCleanAfterTtl = false;
                if (firstFail.isEmpty())
                    firstFail = juce::String (ms.name) + "/" + kStyles[si].name + ": actor leaked after 15s TTL";
            }
        }

        if (moduleNonEmpty && skinHashes.size() == PinkXP::getAllSkins().size())
        {
            ++modulesDistinct;
        }
        else if (firstFail.isEmpty())
        {
            firstFail = juce::String (ms.name) + ": distinctSkinHashes=" + juce::String ((int) skinHashes.size())
                      + "/" + juce::String ((int) PinkXP::getAllSkins().size());
        }
    }

    check (totalCellsNonEmpty == kModuleCount * (int) kStyles.size(),
           "M1.1 All module x style click effects spawn & render non-empty overlay pixels",
           firstFail);
    check (modulesDistinct == kModuleCount,
           "M1.2 Every module produces distinct skin overlay hashes under a fixed ThemeId",
           "distinctModules=" + juce::String (modulesDistinct) + "/" + juce::String (kModuleCount) + " " + firstFail);
    check (allIdleCleanAfterTtl,
           "M1.3 All module x skin actors expire cleanly to 0 idle actors after TTL",
           firstFail);
    check (uncalibratedDrags == (kModuleCount - 2) * 2,
           "M1.4 All except spectrum and waveform omit uncalibrated drag units on both desktops", firstFail);
}

// ============================================================================
// M1b: desktop gesture lifetime, invalidation, variant parity and real renders
// ============================================================================
void testDesktopToyGestures (AnalyserHub& hub, ToyDirector& director)
{
    uint64_t desktopDrag = 0;
    for (const auto& style : kStyles)
    {
        if (! PinkXP::usesPixelBevel (style.skin)) continue;
        style.apply();
        PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);
        SpectrumModule mod (hub);
        warmModuleLayoutAndTelemetry (mod);
        mod.toyState = std::make_unique<ModuleToyState> (mod, director);
        ToyHit hit;
        const juce::Point<int> start { 220, 145 }, end { 321, 199 };
        const juce::String prefix = "M1b " + juce::String (style.name) + " ";
        if (! mod.toyHitTest (start, hit))
        {
            check (false, prefix + "spectrum hit");
            continue;
        }
        ToyContext ctx { &director, &mod, mod.toyState.get(), hit };
        beginDesktopToyGesture (ctx, hit);
        auto& state = *mod.toyState;
        if (style.skin == PinkXP::SkinId::pixelClassic)
        {
            check (state.actors.empty(), prefix + "keeps its original actors only");
            continue;
        }
        if (state.actors.size() != 1)
        {
            check (false, prefix + "creates one desktop gesture");
            continue;
        }
        state.step (.04f);
        const auto before = state.actors.front()->getBounds().getSmallestIntegerContainer();
        updateDesktopToyGesture (mod, end.toFloat(), false);
        const auto dirty = state.step (.05f);
        const auto after = state.actors.front()->getBounds().getSmallestIntegerContainer();
        check (before != after && dirty.contains (before) && dirty.contains (after),
               prefix + "repaints both old and new selection bounds");
        juce::Image image (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType {});
        {
            juce::Graphics g (image);
            state.paint (g);
        }
        const auto overlay = hashOverlayImage (image);
        if (desktopDrag == 0) desktopDrag = overlay.hash64;
        check (overlay.nonZeroPx > 0 && desktopDrag == overlay.hash64, prefix + "shared desktop drag artwork");
        updateDesktopToyGesture (mod, end.toFloat(), true);
        for (int i = 0; i < 8; ++i) state.step (.04f);
        check (state.actors.empty(), prefix + "drag contracts and expires on release");
        beginDesktopToyGesture (ctx, hit);
        beginDesktopToyGesture (ctx, hit);
        check (state.actors.size() == 1, prefix + "repeated clicks replace the previous marquee");
        PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
        state.step (.016f);
        check (state.actors.empty(), prefix + "no stale marquee after changing family");
    }
}

void testDesktopSelectionUnits (AnalyserHub& hub, ToyDirector& director)
{
    const float savedScale = PinkXP::uiScale();
    for (const auto& style : kStyles)
    {
        if (style.skin != PinkXP::SkinId::pinkXP) continue;
        style.apply();
        for (const float scale : { .8f, 1.25f })
        {
            PinkXP::setUiScale (scale);
            const auto prefix = "M1c " + juce::String (style.name) + " " + juce::String (scale, 2) + " ";
            auto begin = [&] (ModulePanel& mod, juce::Point<int> start)
            {
                mod.toyState = std::make_unique<ModuleToyState> (mod, director);
                ToyHit hit;
                if (! mod.toyHitTest (start, hit)) return false;
                ToyContext ctx { &director, &mod, mod.toyState.get(), hit };
                beginDesktopToyGesture (ctx, hit);
                return mod.toyState->actors.size() == 1;
            };
            auto expect = [&] (ModulePanel& mod, juce::Point<int> end, bool release,
                               const juce::String& expected, const juce::String& name)
            {
                updateDesktopToyGesture (mod, end.toFloat(), release);
                mod.toyState->step (.016f);
                const auto text = getDesktopToyReadoutForTest (mod);
                check (! mod.toyState->actors.empty() && text == expected, prefix + name,
                       "expected [" + expected + "] got [" + text + "]");
            };

            SpectrumModule spectrum (hub);
            warmModuleLayoutAndTelemetry (spectrum);
            spectrum.setFreqRange (SpectrumModule::FreqRange::vocal);
            const auto plot = spectrum.getToyCanvasBounds();
            const auto left = plot.getCentre().withX (plot.getX());
            const auto mid = plot.getCentre();
            const auto right = plot.getCentre().withX (plot.getRight() + 100);
            for (auto axis : { y2k::fscale::Scale::log, y2k::fscale::Scale::mel, y2k::fscale::Scale::linear })
            {
                spectrum.setFftScale (axis);
                const auto axisName = "frequency scale " + juce::String ((int) axis);
                if (! begin (spectrum, mid))
                {
                    check (false, prefix + axisName + " gesture");
                    continue;
                }
                const auto hz = juce::String (juce::roundToInt (spectrum.toyFrequencyAt (mid.toFloat())));
                expect (spectrum, left, false, "80 - " + hz + " Hz", axisName + " reverse drag");
                // Release within the text update throttle, well beyond the
                // visual marquee limit, and outside the module's right edge.
                expect (spectrum, right, true, hz + " - 8000 Hz", axisName + " clamped release");
                for (int i = 0; i < 8; ++i) spectrum.toyState->step (.04f);
                check (spectrum.toyState->actors.empty(), prefix + axisName + " release cleanup");
            }
            if (begin (spectrum, mid))
                expect (spectrum, mid.translated (0, 50), false, {}, "vertical drag has no frequency span");
            else
                check (false, prefix + "vertical drag hit");

            for (int d : { 2, 3 })
            for (int order : { 0, 1 })
            {
                spectrum.setParamValue ("direction", d);
                spectrum.setParamValue ("freqOrder", order);
                const auto top = mid.withY (plot.getY());
                const auto bottom = mid.withY (plot.getBottom() + 60);
                if (begin (spectrum, top))
                    expect (spectrum, bottom, true, "80 - 8000 Hz", "vertical drag measures frequency in either order");
                else
                    check (false, prefix + "vertical spectrum gesture");
            }

            WaveformModule wave (hub);
            warmModuleLayoutAndTelemetry (wave);
            const auto wavePlot = wave.getToyCanvasBounds().reduced (4);
            const auto start = wavePlot.getCentre().withX (wavePlot.getX() + 40);
            for (int direction : { 0, 1 })
            {
                wave.setScrollDirection (direction);
                wave.setPixelsPerSecond (120.f);
                if (! begin (wave, start))
                {
                    check (false, prefix + "waveform gesture");
                    continue;
                }
                expect (wave, start.translated (90, 25), false, "750 ms", "waveform subsecond span");
                expect (wave, start.translated (360, 10), true, "3.00 s", "waveform full span");
            }
            for (int d : { 2, 3 })
            {
                wave.setScrollDirection (d);
                const auto upper = wavePlot.getCentre().withY (wavePlot.getY() + 8);
                if (begin (wave, upper))
                    expect (wave, upper.translated (0, 90), true, "750 ms", "vertical waveform duration");
                else
                    check (false, prefix + "vertical waveform gesture");
            }
            wave.setScrollDirection (1);
            wave.setPixelsPerSecond (240.f);
            if (begin (wave, start.translated (80, 0)))
                expect (wave, start.translated (-90, 0), true, "500 ms", "waveform clipped to inner ruler");
            else
                check (false, prefix + "waveform speed hit");
            if (begin (wave, start))
            {
                const auto end = start.translated (120, 0);
                expect (wave, end, false, "500 ms", "waveform speed while held");
                wave.setPixelsPerSecond (120.f);
                expect (wave, end, true, "1.00 s", "release reads current ruler at same endpoint");
                wave.setSize (wave.getWidth() - 24, wave.getHeight());
                if (wave.toyState) wave.toyState->step (.016f);
                check (getDesktopToyReadoutForTest (wave).isEmpty(), prefix + "no stale label after resizing");
            }

            SpectrogramModule waterfall (hub);
            warmModuleLayoutAndTelemetry (waterfall);
            const auto point = waterfall.getToyCanvasBounds().getCentre();
            if (begin (waterfall, point))
            {
                check (getDesktopToyReadoutForTest (waterfall).isEmpty(), prefix + "no scroll speed on click");
                expect (waterfall, point.translated (95, 51), false, {}, "marquee without an invented unit");
            }
            else
                check (false, prefix + "spectrogram hit");
        }
    }
    PinkXP::setUiScale (savedScale);
}

void exportToyPanelsIfRequested (AnalyserHub& hub, ToyDirector& director)
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("Y2KM_TOY_SCREENSHOTS", {});
    if (path.isEmpty()) return;
    const juce::File dir (path);
    if (! dir.createDirectory().wasOk())
    {
        check (false, "Create Toybox screenshot directory", path);
        return;
    }
    for (const auto& style : kStyles)
    {
        if (! PinkXP::usesPixelBevel (style.skin) && ! PinkXP::isMillenniumSkin (style.skin)) continue;
        style.apply();
        PinkXP::applyMatchingSkinPalette();
        for (auto type : { ModuleType::spectrum, ModuleType::waveform, ModuleType::loudness })
        {
            auto mod = createModuleInstance (type, hub);
            mod->setVisible (true);
            if (auto* spectrum = dynamic_cast<SpectrumModule*> (mod.get()))
            {
                spectrum->setFillStyle (SpectrumModule::FillStyle::led);
                // SpectrumModule reads its FFT from the hub, not the frame's
                // legacy spectrumMag. Feed the existing test signal to that path.
                for (int i = 0; i < 8; ++i)
                {
                    const auto input = makeRichFrame ((uint64_t) i + 1);
                    for (int j = 0; j + 512 <= AnalyserHub::oscilloscopeBufferSize; j += 512)
                        hub.pushStereo (input.oscL.data() + j, input.oscR.data() + j, 512, 2);
                }
            }
            warmModuleLayoutAndTelemetry (*mod, 500, 280);
            juce::Point<int> pt;
            ToyHit hit;
            if (! findDeterministicToyHitPoint (*mod, pt, hit))
            {
                check (false, "Preview panel hit", style.name);
                continue;
            }
            mod->toyState = std::make_unique<ModuleToyState> (*mod, director);
            ToyContext ctx { &director, mod.get(), mod->toyState.get(), hit };
            mod->toyPoke (hit, ctx);
            beginDesktopToyGesture (ctx, hit);
            const auto capture = [&] (const char* phase)
            {
                juce::Image panel (juce::Image::ARGB, mod->getWidth(), mod->getHeight(), true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (panel);
                    mod->paintEntireComponent (g, true);
                }
                juce::MemoryOutputStream png;
                const auto name = juce::String (style.name) + "-" + moduleTypeToString (type) + "-" + phase + ".png";
                check (juce::PNGImageFormat().writeImageToStream (panel, png)
                       && dir.getChildFile (name).replaceWithData (png.getData(), png.getDataSize()),
                       "Toybox render " + name);
            };
            for (int i = 0; i < 3; ++i) mod->toyState->step (.04f);
            capture ("click");
            if (style.skin != PinkXP::SkinId::pinkXP) continue;
            const auto end = pt.toFloat().translated (95.f, 51.f);
            updateDesktopToyGesture (*mod, end, false);
            mod->toyState->step (.04f);
            capture ("drag");
            updateDesktopToyGesture (*mod, end, true);
            for (int i = 0; i < 4; ++i) mod->toyState->step (.04f);
            capture ("release");
        }
    }
}

// ============================================================================
// M2: Universal Default-ON Settings Toggle, Native UI Menus & Persistence Gate
// ============================================================================
// Drive the same ordering as a panel mouse event followed by the recursive
// editor listener. The panel's own drag code is not proof of Toybox dispatch.
void clickWithDirector (ModulePanel& panel, ToyDirector& director, juce::Point<int> point)
{
    const auto down = makeMouseEv (panel, point, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), point);
    const auto up = makeMouseEv (panel, point, juce::ModifierKeys(), point);
    panel.mouseDown (down);
    director.mouseDown (down);
    panel.mouseUp (up);
    director.mouseUp (up);
}

void testPaletteChoices (const ModuleSpec& ms, ModulePanel& panel, ModulePanel& restored)
{
    // Keep this expectation independent of the roster implementation: a
    // change to the shared order would otherwise change both sides at once.
    const juce::StringArray expected { "Theme", "Dual Accent", "MiniMeter", "Heat", "Magma", "Inferno",
                                       "Plasma", "Ice", "Viridis", "Mono", "Rainbow" };
    auto verify = [&] (const juce::String& id)
    {
        const auto label = "M2.palette " + juce::String (ms.name) + "/" + id;
        std::vector<ParamDef> defs;
        panel.buildFullParamDefs (defs);
        const auto matches = [&] (const ParamDef& d) { return d.id == id; };
        const auto it = std::find_if (defs.begin(), defs.end(), matches);
        const bool valid = it != defs.end() && std::count_if (defs.begin(), defs.end(), matches) == 1
                           && it->kind == ParamDef::Kind::choice && it->choices.size() >= expected.size()
                           && it->minV == 0 && it->maxV >= expected.size()-1 && (! it->visibleIf || it->visibleIf());
        check (valid, label + " has one accessible shared colour selector");
        if (! valid) return;
        for (int i = 0; i < expected.size(); ++i)
        {
            panel.setFullParamValue (id, i);
            const double selected = panel.getFullParamValue (id);
            const auto state = panel.savePersistentState();
            // A no-op restore must fail, including on the default Theme entry.
            const int other = (i + 1) % expected.size();
            restored.setFullParamValue (id, other);
            const double changed = restored.getFullParamValue (id);
            restored.restorePersistentState (state);
            const double loaded = restored.getFullParamValue (id);
            check (it->choices[i] == expected[i] && selected == i && state.isValid()
                   && changed == other && loaded == i,
                   label + " #" + juce::String (i) + " " + expected[i],
                   "actual=" + it->choices[i] + " set=" + juce::String (selected)
                   + " before restore=" + juce::String (changed) + " loaded=" + juce::String (loaded));
        }
    };
    switch (ms.type)
    {
        case ModuleType::oscilloscope:
            panel.setFullParamValue ("displayMode", 0);
            verify ("waveColor");
            panel.setFullParamValue ("displayMode", 1);
            panel.setFullParamValue ("bandColour", 0);
            verify ("scatterColor");
            break;
        case ModuleType::phase:
        case ModuleType::stereoField:
            if (ms.type == ModuleType::phase) panel.setFullParamValue ("itemGonio", 1);
            panel.setFullParamValue ("bandColour", 0);
            verify ("scatterColor");
            break;
        case ModuleType::loudness:
        case ModuleType::dynamics:
        case ModuleType::harmonicRoll:
        case ModuleType::stereoMap:
            if (ms.type == ModuleType::stereoMap) panel.setFullParamValue ("mode", 0);
            verify ("colorMode");
            break;
        case ModuleType::visualStage:   verify ("polar_color"); break;
        case ModuleType::spectrogram3d: verify ("colourMode"); break;
        case ModuleType::spectrogram:   verify ("colour"); break;
        default:
            if (ms.type == ModuleType::waveform) panel.setFullParamValue ("colorSource", 0);
            verify ("colorMap");
            break;
    }
}

void testExclusiveStyle (const ModuleSpec& ms, ModulePanel& panel, ModulePanel& restored)
{
    const bool native = ms.styleId == nullptr;
    const juce::String id = native ? "native" : ms.styleId;
    const auto label = "M2.style " + juce::String (ms.name) + "/" + id;
    const int last = ms.ordinaryStyles;
    const auto select = [&] (ModulePanel& m, int index)
    {
        if (native) m.setThemeExclusive (index == last);
        else m.setFullParamValue (id, index);
    };
    const auto selected = [&] (const ModulePanel& m, int index)
    {
        return m.isThemeExclusive() == (index == last) && (native || m.getFullParamValue (id) == index);
    };

    // Check both sides of a transition. In particular, hiding the primary row
    // while exclusive is active would trap the user in the new mode.
    const auto validSelector = [&]
    {
        std::vector<ParamDef> defs;
        panel.buildFullParamDefs (defs);
        int visibleEntries = 0, matchingRows = 0;
        for (const auto& d : defs)
        {
            if (d.id == "themeExclusive" || d.label == "Theme exclusive") return false;
            if (d.visibleIf && ! d.visibleIf()) continue;
            visibleEntries += (int) std::count (d.choices.begin(), d.choices.end(), juce::String ("Theme exclusive"));
            if (d.id != id) continue;
            ++matchingRows;
            if (d.kind != ParamDef::Kind::choice || d.minV != 0 || d.maxV != last
                || d.choices.size() != last + 1 || d.choices[last] != "Theme exclusive")
                return false;
        }
        return visibleEntries == (native ? 0 : 1) && matchingRows == visibleEntries;
    };

    check (! panel.isThemeExclusive() && ! restored.isThemeExclusive() && validSelector(),
           label + (native ? " starts in ordinary mode without an extra drawer row"
                           : " appends exactly one visible entry to its existing style choice"));

    // The panel must be able to exit via every ordinary choice, even if it
    // selects the same underlying enum value as before entering exclusive mode.
    for (int i = 0; i < last; ++i)
    {
        select (panel, i);
        const bool regular = selected (panel, i);
        select (panel, last);
        const bool exclusive = selected (panel, last);
        select (panel, i);
        check (regular && exclusive && selected (panel, i) && ! panel.savePersistentState().hasProperty ("themeExclusive"),
               label + " round-trips ordinary choice #" + juce::String (i));
    }

    // Exercise the original Energy mode explicitly. Stripping the new state
    // field simulates opening this same layout in a pre-exclusive client.
    const int ordinary = native ? -1 : ms.type == ModuleType::spectrum ? 4 : 0;
    select (panel, ordinary);
    select (panel, last);
    const auto saved = panel.savePersistentState();
    check (selected (panel, last) && validSelector() && (bool) saved.getProperty ("themeExclusive", false),
           label + " keeps the active selector accessible and saves its selection");
    select (restored, ordinary);
    restored.restorePersistentState (saved);
    check (selected (restored, last), label + " restores exclusive into another panel");

    auto legacy = saved.createCopy();
    legacy.removeProperty ("themeExclusive", nullptr);
    restored.restorePersistentState (legacy);
    check (selected (restored, ordinary), label + " restores the original ordinary style without a flag");
    select (panel, ordinary);
    check (selected (panel, ordinary) && ! panel.savePersistentState().hasProperty ("themeExclusive"),
           label + " exits exclusive without writing a new property to ordinary layouts");
    select (restored, last);
    restored.restorePersistentState ({});
    check (! restored.isThemeExclusive(), label + " empty legacy state clears an earlier selection");

    // Layout shuffling uses the same range as the visible selector. In particular,
    // a normal choice must leave exclusive mode without changing the utility tool.
    juce::Random rng (39777), reference (39777);
    const auto oldTool = ms.type == ModuleType::utility ? panel.getParamValue ("tool") : 0.0;
    bool shuffled = true;
    for (int trial = 0; trial < 6; ++trial)
    {
        panel.randomiseBaseStyle (rng, true);
        shuffled &= selected (panel, last);
        panel.randomiseBaseStyle (rng, false);
        const int regular = last > 1 ? reference.nextInt (last) : ordinary;
        shuffled &= selected (panel, regular);
    }
    check (shuffled && (ms.type != ModuleType::utility || panel.getParamValue ("tool") == oldTool),
           label + " seeded layout shuffle selects only primary styles and leaves utility tools alone");
}

void testSettingsDrawer (const ModuleSpec& ms, ModulePanel& panel)
{
    const auto label = "M2.drawer " + juce::String (ms.name);
    if (ms.styleId == nullptr || ! panel.hasControlPanel())
    {
        check (ms.styleId == nullptr && ! panel.hasControlPanel(), label + " uses its native menu");
        return;
    }

    y2k::ui::ModuleStickyBackup::ScopedSuppress noUserNotes;
    ModuleControlDrawer drawer (panel);
    drawer.setSize (drawer.getPreferredOuterWidth(), 300);
    std::vector<ParamDef> defs;
    panel.buildFullParamDefs (defs);
    const bool utility = ms.type == ModuleType::utility;
    const auto originalTool = utility ? panel.getFullParamValue ("tool") : 0.0;
    const auto* firstPage = utility ? "Tool" : ms.type == ModuleType::trackCard ? "Card"
                                   : ms.type == ModuleType::recorder ? "Recording" : "View";

    // Reuse one open drawer to exercise conditional rows across every Utility mode.
    for (int mode = 0; mode < (utility ? y2k::util::kNumTools : 1); ++mode)
    {
        if (utility)
        {
            panel.setFullParamValue ("tool", mode);
            drawer.syncFromModule();
        }
        const int count = drawer.getTabCount();
        bool valid = count >= 2 && count <= 4 && drawer.getTabName (0) == firstPage
                     && drawer.getTabName (count - 1) == "Interact"
                     && (ms.type == ModuleType::recorder || drawer.getTabName (1) == "Style")
                     && (! utility || panel.getFullParamValue ("tool") == mode);
        juce::StringArray pages, misplaced;
        int rows = 0;
        for (int t = 0; t < count; ++t)
        {
            drawer.selectTab (t);
            const auto title = y2k::tr (drawer.getTabName (t));
            valid &= title.isNotEmpty() && ! pages.contains (title)
                     && drawer.getActiveTabIndex() == t && drawer.getVisibleRowCount() > 0;
            pages.add (title);
            rows += drawer.getVisibleRowCount();
        }

        // The independent parameter list is also used by undo and preset restoration.
        std::set<juce::String> visible;
        for (const auto& def : defs)
        {
            if (def.visibleIf && ! def.visibleIf()) continue;
            drawer.revealParam (def.id);
            const auto tab = drawer.getActiveTabIndex();
            const bool orientation = def.id == "direction" || def.id == "freqOrder" || def.id == "layoutDir";
            const bool toy = def.id == ModulePanel::kParamToyInteract || def.id == ModulePanel::kParamToyEmojiBurst;
            if (! visible.insert (def.id).second || drawer.getHighlightedParamId() != def.id
                || (orientation && (tab != 0 || drawer.getTabName (tab) != "View"))
                || (toy && tab != count - 1))
                misplaced.add (def.id);
        }
        check (valid && rows == (int) visible.size() && misplaced.isEmpty(),
               label + (utility ? "/" + juce::String (mode) : juce::String()) + " reaches every visible setting in <=4 tabs",
               pages.joinIntoString ("/") + " rows=" + juce::String (rows) + "/" + juce::String ((int) visible.size())
                   + " misplaced=" + misplaced.joinIntoString (", "));
    }
    if (utility) panel.setFullParamValue ("tool", originalTool);
}

void testM2UniversalSettingsToggleAndPersistence (AnalyserHub& hub, ToyDirector& director)
{
    std::cout << "\n=== M2: Universal Default-ON Settings Toggle, Native Menus & Persistence ===\n";

    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    bool allDefaultOn      = true;
    bool allToggleAndSave  = true;
    juce::String failDetail;

    for (const auto& ms : kModules)
    {
        auto mod = createModuleInstance (ms.type, hub);
        if (mod == nullptr) { allDefaultOn = false; break; }
        warmModuleLayoutAndTelemetry (*mod);

        if (! mod->isToyInteractionEnabled())
        {
            allDefaultOn = false;
            if (failDetail.isEmpty()) failDetail = juce::String (ms.name) + " default OFF";
        }

        juce::Point<int> pt (320, 190);
        ToyHit hit;
        const bool acceptedWhenOn = findDeterministicToyHitPoint (*mod, pt, hit);

        mod->toyState = std::make_unique<ModuleToyState> (*mod, director);
        ToyContext ctx { &director, mod.get(), mod->toyState.get(), hit };
        if (acceptedWhenOn) mod->toyPoke (hit, ctx);
        const bool specialized = ! mod->toyState->actors.empty();
        const bool visual = ms.type == ModuleType::liquidChrome || ms.type == ModuleType::stereoSpeakers;
        const std::type_info* nativeType = nullptr;
        if (visual)
        {
            // Capture the dedicated actor class, then discard that direct
            // poke. A desktop selection or generic burst must not pass.
            if (specialized)
            {
                auto* actor = mod->toyState->actors.front().get();
                if (actor && dynamic_cast<SparkBurstActor*> (actor) == nullptr) nativeType = &typeid (*actor);
            }
            mod->toyState->clear();
            clickWithDirector (*mod, director, pt);
            const auto& actors = mod->toyState->actors;
            const bool routed = nativeType && std::any_of (actors.begin(), actors.end(), [nativeType] (const auto& a)
            {
                auto* actor = a.get();
                return actor && actor->alive && typeid (*actor) == *nativeType;
            });
            check (routed, juce::String (ms.name) + " ToyDirector routes a real click to its own actor");
        }

        // Toggle OFF -> clears active actors and blocks toyAccepts
        mod->setToyInteractionEnabled (false);
        if (visual) clickWithDirector (*mod, director, pt);
        const bool blockedWhenOff = ! mod->toyAccepts (pt) && mod->toyState->actors.empty();

        // Persist OFF state -> restore into fresh module -> verify OFF -> toggle ON -> persist & restore ON
        const auto vtOff = mod->savePersistentState();
        auto restored = createModuleInstance (ms.type, hub);
        warmModuleLayoutAndTelemetry (*restored);
        restored->restorePersistentState (vtOff);
        if (visual) clickWithDirector (*restored, director, pt);
        const bool restoredOffOk = ! restored->isToyInteractionEnabled() && ! restored->toyAccepts (pt)
                                   && (! restored->toyState || restored->toyState->actors.empty());

        restored->setToyInteractionEnabled (true);
        const auto vtOn = restored->savePersistentState();
        auto restoredOn = createModuleInstance (ms.type, hub);
        warmModuleLayoutAndTelemetry (*restoredOn);
        restoredOn->restorePersistentState (vtOn);
        const bool restoredOnOk = restoredOn->isToyInteractionEnabled() && restoredOn->toyAccepts (pt);

        if (visual)
        {
            clickWithDirector (*restoredOn, director, pt);
            const auto* actor = restoredOn->toyState && ! restoredOn->toyState->actors.empty()
                                    ? restoredOn->toyState->actors.front().get() : nullptr;
            check (blockedWhenOff && restoredOffOk && nativeType && actor && typeid (*actor) == *nativeType,
                   juce::String (ms.name) + " ToyDirector stays silent when disabled and resumes after restore");
        }
        testSettingsDrawer (ms, *restoredOn);
        testPaletteChoices (ms, *restoredOn, *restored);
        if (ms.type == ModuleType::utility)
            restoredOn->setFullParamValue ("tool", (int) y2k::util::ToolKind::calculator);
        testExclusiveStyle (ms, *restoredOn, *restored);
        if (ms.type == ModuleType::loudness)
        {
            LoudnessModule meter (hub);
            meter.setFullParamValue ("style", 2);
            constexpr const char* metrics[] = { "itemM", "itemS", "itemI", "itemTp", "itemRms" };
            bool complete = true;
            for (int mask = 1; mask < 32; ++mask)
            {
                auto state = meter.saveModuleSpecificState();
                for (int i=0; i<5; ++i)
                    state.setProperty (metrics[i], (mask & (1 << i)) != 0, nullptr);
                meter.restoreModuleSpecificState (state);
                for (auto size : { juce::Point<int> (64,64), {128,96}, {192,128}, {320,256}, {128,384}, {560,100} })
                {
                    meter.setSize (size.x,size.y);
                    const auto area = meter.getContentBounds();
                    int seen = 0;
                    for (int y=area.getY(); y<area.getBottom(); ++y)
                        for (int x : {area.getX()+6,area.getRight()-7})
                        {
                            ToyHit hit;
                            if (! meter.toyHitTest ({x,y},hit)) continue;
                            if (hit.kind < 0 || hit.kind > 4 || ! area.toFloat().contains (hit.rect))
                                complete = false;
                            else
                                seen |= 1 << hit.kind;
                        }
                    complete &= seen == mask;
                }
            }
            check (complete, "M2.loudness all enabled metrics retain hit areas across 31 combinations and 6 sizes");
        }
        if (ms.type == ModuleType::utility)
        {
            // Clock has an existing style choice. It replaces the general
            // Standard/Theme exclusive row while this tool is visible.
            restoredOn->setFullParamValue ("tool", (int) y2k::util::ToolKind::clock);
            testExclusiveStyle ({ ms.type, ms.name, "clkStyle", 2 }, *restoredOn, *restored);
        }
        if (! (acceptedWhenOn && specialized && blockedWhenOff && restoredOffOk && restoredOnOk))
        {
            allToggleAndSave = false;
            if (failDetail.isEmpty())
                failDetail = juce::String (ms.name)
                           + " on=" + juce::String ((int) acceptedWhenOn)
                           + " actor=" + juce::String ((int) specialized)
                           + " off=" + juce::String ((int) blockedWhenOff)
                           + " restOff=" + juce::String ((int) restoredOffOk)
                           + " restOn=" + juce::String ((int) restoredOnOk);
        }
    }

    check (allDefaultOn, "M2.1 All modules default to Toybox interaction = ON (true)", failDetail);
    check (allToggleAndSave,
           "M2.2 All modules clear actors & block clicks when OFF, re-enable when ON, and round-trip ValueTree persistence",
           failDetail);

    // Verify Spectrogram3D exposes BOTH canonical kParamToyInteract ("Toybox interaction") AND independent "viewDrag"
    {
        Spectrogram3DModule s3d (hub);
        warmModuleLayoutAndTelemetry (s3d);
        bool foundToyInteract = false;
        bool foundViewDrag    = false;
        std::vector<ParamDef> pdefs;
        s3d.buildFullParamDefs (pdefs);
        for (const auto& pd : pdefs)
        {
            if (pd.id == ModulePanel::kParamToyInteract) foundToyInteract = true;
            if (pd.id == "viewDrag")                     foundViewDrag    = true;
        }
        check (foundToyInteract && foundViewDrag && s3d.isToyInteractionEnabled() && s3d.isViewDragEnabled(),
               "M2.3 Spectrogram3D exposes independent 'Toybox interaction' (toyInteract) and 'View drag' (viewDrag) toggles (both default ON)");
    }

    // Verify native settings UI toggles on the 3 non-drawer modules (Milkdrop [tweak] chip + Winamp popup menu id=25)
    {
        MilkdropModule md (&hub, nullptr);
        md.setBounds (0, 0, 860, 520);
        md.setFocusVisual (true);
        {
            juce::Image img (juce::Image::ARGB, 860, 520, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            md.paintEntireComponent (g, true);
        }
        const int topBarY = md.getFilterButtonBoundsForTest().getCentreY();
        juce::Point<int> tweakBtnPt (-1, -1);
        for (int x = 16; x < 844; x += 6)
        {
            if (md.getHoverHelp ({ x, topBarY }).text.startsWithIgnoreCase ("Tweak"))
            {
                tweakBtnPt = { x, topBarY };
                break;
            }
        }
        if (tweakBtnPt.x > 0)
            clickAt (md, tweakBtnPt);
        {
            juce::Image img (juce::Image::ARGB, 860, 520, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            md.paintEntireComponent (g, true);
        }
        const auto chipRc = md.getTweakToyboxBoundsForTest();
        const bool wasOn = md.isTweakPanelOpen() && md.isToyInteractionEnabled();
        clickAt (md, chipRc.getCentre());
        const bool toggledOff = ! md.isToyInteractionEnabled();
        clickAt (md, chipRc.getCentre());
        const bool toggledBackOn = md.isToyInteractionEnabled();
        check (! chipRc.isEmpty() && wasOn && toggledOff && toggledBackOn,
               "M2.4 MilkdropModule [tweak] panel 'Toybox interaction' chip toggles ON -> OFF -> ON cleanly");

        check (WinampModule::getStickyProfileFile() == juce::File(),
               "M2.5a Winamp test sessions never open the user profile");
        juce::TemporaryFile scratchProfile (".settings");
        WinampModule::setStickyProfileFileOverride (scratchProfile.getFile());
        juce::ValueTree savedPlayer;
        {
            WinampModule player;
            player.setFullParamValue ("colorMap", 7);
            player.setToyInteractionEnabled (false);
            savedPlayer = player.savePersistentState();
        }
        {
            WinampModule reopened;
            check (reopened.getFullParamValue ("colorMap") == 7 && reopened.isToyInteractionEnabled(),
                   "M2.5b Re-inserting Winamp remembers the palette but starts a fresh Toybox");
            reopened.restorePersistentState (savedPlayer);
            check (! reopened.isToyInteractionEnabled(), "M2.5c Restoring a layout respects its own Toybox switch");
        }
        WinampModule::setStickyProfileFileOverride ({});
        WinampModule wa;
        warmModuleLayoutAndTelemetry (wa);
        juce::PopupMenu waMenu;
        wa.populateMainPopupMenuForTest (waMenu);
        bool foundWaItem25Checked = false;
        juce::PopupMenu::MenuItemIterator it (waMenu, true);
        while (it.next())
        {
            if (it.getItem().itemID == 25 && it.getItem().isTicked)
                foundWaItem25Checked = true;
        }
        check (foundWaItem25Checked,
               "M2.5 WinampModule main popup menu exposes ticked 'Toybox interaction' toggle (itemID=25)");
    }
}

// ============================================================================
// M3: Hold-Read / Freeze / 3D-Orbit / Key-Audition Decoupling Gate (9 Modules)
// ============================================================================
void testM3HoldReadAnd3DOrbitDecoupling (AnalyserHub& hub)
{
    std::cout << "\n=== M3: Hold-Mouse Data-Reading / 3D-Orbit / Key-Audition Decoupling When Toybox is OFF ===\n";

    const auto leftDown = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto leftUp   = juce::ModifierKeys();

    // 1. SpectrumModule bullet-time works when Toybox OFF
    {
        SpectrumModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> c (320, 190);
        m.mouseDown (makeMouseEv (m, c, leftDown, c));
        const bool active = m.isBulletTimeActive();
        m.mouseUp (makeMouseEv (m, c, leftUp, c));
        check (active && ! m.isBulletTimeActive() && ! m.toyAccepts (c),
               "M3.1 SpectrumModule hold bullet-time works with Toybox interaction OFF");
    }

    // 2. OscilloscopeModule 50x hold slow-mo works when Toybox OFF
    {
        OscilloscopeModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> c (320, 190);
        m.mouseDown (makeMouseEv (m, c, leftDown, c));
        const bool active = m.isHoldActive();
        m.mouseUp (makeMouseEv (m, c, leftUp, c));
        check (active && ! m.isHoldActive() && ! m.toyAccepts (c),
               "M3.2 OscilloscopeModule 50x hold slow-mo works with Toybox interaction OFF");
    }

    // 3. WaveformModule hold freeze works when Toybox OFF
    {
        WaveformModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> c (320, 190);
        m.mouseDown (makeMouseEv (m, c, leftDown, c));
        const bool active = m.isHoldActive();
        m.mouseUp (makeMouseEv (m, c, leftUp, c));
        check (active && ! m.isHoldActive() && ! m.toyAccepts (c),
               "M3.3 WaveformModule hold freeze works with Toybox interaction OFF");
    }

    // 4. SpectrogramModule hold freeze works when Toybox OFF
    {
        SpectrogramModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> c (320, 190);
        m.mouseDown (makeMouseEv (m, c, leftDown, c));
        const bool active = m.isHoldActive();
        m.mouseUp (makeMouseEv (m, c, leftUp, c));
        check (active && ! m.isHoldActive() && ! m.toyAccepts (c),
               "M3.4 SpectrogramModule hold freeze works with Toybox interaction OFF");
    }

    // 5. StereoMapModule hold bullet-time works when Toybox OFF
    {
        StereoMapModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> c (320, 190);
        m.mouseDown (makeMouseEv (m, c, leftDown, c));
        const bool active = m.isBulletTimeActive();
        m.mouseUp (makeMouseEv (m, c, leftUp, c));
        check (active && ! m.isBulletTimeActive() && ! m.toyAccepts (c),
               "M3.5 StereoMapModule hold bullet-time works with Toybox interaction OFF");
    }

    // 6. WovenScopeModule hold slow-mo works when Toybox OFF
    {
        WovenScopeModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> c (160, 190);
        m.mouseDown (makeMouseEv (m, c, leftDown, c));
        const bool active = m.isHoldActive();
        m.mouseUp (makeMouseEv (m, c, leftUp, c));
        check (active && ! m.isHoldActive() && ! m.toyAccepts (c),
               "M3.6 WovenScopeModule hold slow-mo works with Toybox interaction OFF");
    }

    // 7. Spectrogram3DModule 3D camera orbit works when Toybox OFF (and locks only when viewDrag is OFF)
    {
        Spectrogram3DModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> p0 = m.getToyCanvasBounds().getCentre();
        const juce::Point<int> p1 = p0 + juce::Point<int> (60, -25);
        const float yaw0 = m.getEffectiveYawDeg();
        m.mouseDown (makeMouseEv (m, p0, leftDown, p0));
        m.mouseDrag (makeMouseEv (m, p1, leftDown, p0, true));
        const bool dragged = m.isCameraDragging() && std::abs (m.getEffectiveYawDeg() - yaw0) > 0.5f;
        m.mouseUp (makeMouseEv (m, p1, leftUp, p0));

        // Disabling viewDrag locks camera orbit independently
        m.setViewDragEnabled (false);
        const float yawLocked = m.getEffectiveYawDeg();
        m.mouseDown (makeMouseEv (m, p0, leftDown, p0));
        m.mouseDrag (makeMouseEv (m, p1, leftDown, p0, true));
        const bool lockedOk = ! m.isCameraDragging() && std::abs (m.getEffectiveYawDeg() - yawLocked) < 1e-3f;
        m.mouseUp (makeMouseEv (m, p1, leftUp, p0));
        check (dragged && lockedOk,
               "M3.7 Spectrogram3D 3D camera orbit works when Toybox is OFF and locks only when 'viewDrag' is OFF");
    }

    // 8. VisualStageModule 3D Wireframe drag works when Toybox OFF
    {
        VisualStageModule m (hub);
        m.setParamValue ("polar_mode", 2.0); // Wireframe 3D
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        const juce::Point<int> p0 (320, 190);
        const juce::Point<int> p1 (375, 160);
        m.mouseDown (makeMouseEv (m, p0, leftDown, p0));
        m.mouseDrag (makeMouseEv (m, p1, leftDown, p0, true));
        const bool dragging = m.isInteractiveDragging();
        m.mouseUp (makeMouseEv (m, p1, leftUp, p0));
        check (dragging && ! m.isInteractiveDragging(),
               "M3.8 VisualStageModule 3D interactive orbit drag works with Toybox interaction OFF");
    }

    // 9. HarmonicRollModule piano-key audition + roll hold-freeze work when Toybox OFF
    {
        HarmonicRollModule m (hub);
        warmModuleLayoutAndTelemetry (m);
        m.setToyInteractionEnabled (false);
        m.pressPianoKey (69);
        const bool keyHeld = (m.getPressedKeyMidi() == 69);
        m.releasePianoKey();

        const juce::Point<int> rollPt (320, 80);
        m.mouseDown (makeMouseEv (m, rollPt, leftDown, rollPt));
        const bool rollFrozen = m.isHoldFreezeActive();
        m.mouseUp (makeMouseEv (m, rollPt, leftUp, rollPt));
        check (keyHeld && rollFrozen,
               "M3.9 HarmonicRollModule piano-key audition & roll hold-freeze work with Toybox interaction OFF");
    }
}

// ============================================================================
// M4: Child-Control Exclusions & Popped-Out FloatingModuleWindow Routing
// ============================================================================
void testM4ChildControlExclusionsAndFloatingDispatch (Y2KmeterAudioProcessor& proc,
                                                      Y2KmeterAudioProcessorEditor& ed,
                                                      ToyDirector& director)
{
    std::cout << "\n=== M4: Child-Control Hit Exclusions & Popped-Out FloatingModuleWindow Toybox Dispatch ===\n";
    auto& hub = proc.getAnalyserHub();

    // 1. Recorder REC dot excluded
    {
        RecorderModule rec (hub);
        warmModuleLayoutAndTelemetry (rec);
        const auto dotRc = rec.getDotHitBoundsForTest();
        check (! dotRc.isEmpty() && ! rec.toyAccepts (dotRc.getCentre()),
               "M4.1 RecorderModule excludes pixel REC button from Toybox click misfires");
    }

    // 2. Utility tool tab bar excluded
    {
        UtilityModule util (false);
        warmModuleLayoutAndTelemetry (util);
        const auto tabRc = util.getToolTabBarBounds();
        check (! tabRc.isEmpty() && ! util.toyAccepts (tabRc.getCentre()),
               "M4.2 UtilityModule excludes quick-switch tool tab bar from Toybox click misfires");
    }

    // 3. Milkdrop top overlay bar excluded when focused, open stage accepted, floating child-view hook works
    {
        MilkdropModule md (&hub, nullptr);
        md.setBounds (0, 0, 860, 520);
        md.setFocusVisual (true);
        {
            juce::Image img (juce::Image::ARGB, 860, 520, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            md.paintEntireComponent (g, true);
        }
        const auto filterBtnRc = md.getFilterButtonBoundsForTest();
        const bool topBarExcluded = ! filterBtnRc.isEmpty() && ! md.toyAccepts (filterBtnRc.getCentre());
        const bool stageAccepted  = md.toyAccepts ({ 430, 320 });
        check (topBarExcluded && stageAccepted,
               "M4.3 MilkdropModule excludes top overlay HUD buttons while accepting open visualizer stage clicks");
    }

    // 4. Popped-out FloatingModuleWindow ToyDirector routing & Milkdrop floating Z-order parity
    auto* ws = ed.getWorkspace();
    ws->clearAllModules();
    auto* spec = ws->addModuleByType (ModuleType::spectrum);
    check (spec != nullptr, "M4.4a Added SpectrumModule to workspace for pop-out routing test");
    if (spec != nullptr && spec->onPopOutClicked)
    {
        spec->onPopOutClicked (*spec);
        pumpBrief (4, 3);
        auto* flt = (ed.getFloatingWindowCount() > 0) ? ed.getFloatingModuleForTest (0) : nullptr;
        if (flt != nullptr)
        {
            if (auto* fltWin = ed.getFloatingWindowForModuleForTest (flt))
                cloakPeer (fltWin);
            warmModuleLayoutAndTelemetry (*flt, flt->getWidth(), flt->getHeight());

            juce::Point<int> pt (flt->getWidth() / 2, flt->getHeight() / 2);
            ToyHit hit;
            const bool fltHitOk = findDeterministicToyHitPoint (*flt, pt, hit);
            if (fltHitOk)
            {
                flt->toyState = std::make_unique<ModuleToyState> (*flt, director);
                ToyContext ctx { &director, flt, flt->toyState.get(), hit };
                flt->toyPoke (hit, ctx);
                flt->toyState->step (0.04f);
                juce::Image fltImg (juce::Image::ARGB, juce::jmax (64, flt->getWidth()), juce::jmax (64, flt->getHeight()),
                                    true, juce::SoftwareImageType {});
                juce::Graphics fg (fltImg);
                flt->paintEntireComponent (fg, true);
                check (! flt->toyState->actors.empty(),
                       "M4.4b Popped-out FloatingModuleWindow spawns, steps & composites Toybox actors cleanly");
            }
            if (flt->onPopOutClicked)
                flt->onPopOutClicked (*flt);
            pumpBrief (4, 3);
        }
    }
    ws->clearAllModules();
}

// ============================================================================
// M5: 120Hz pinkXP Smoothness, Spectrogram Waterfall Odometer Lock & StereoMap L/C/R Probe
// ============================================================================
void testM5Smooth120HzPinkXPWaterfallLockAndStereoMapLCR (AnalyserHub& hub, ToyDirector& director)
{
    std::cout << "\n=== M5: 120Hz pinkXP Smoothness, Spectrogram Waterfall Lock & StereoMap PAN L/C/R Probe ===\n";

    // 1. 120Hz animation across all modules:
    //    Stepping 12 consecutive 120Hz ticks (dt = 1/120s = 8.333ms) must advance smooth float physics
    //    on every display frame without 24-28Hz quantized clock skipping or multi-frame stalls.
    for (const auto& style : kStyles)
    {
        if (! PinkXP::usesPixelBevel (style.skin)) continue;
        style.apply();
        PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);

        int smoothModulesCount = 0;
        juce::String smoothFail;

        for (const auto& ms : kModules)
        {
            auto mod = createModuleInstance (ms.type, hub);
            if (mod == nullptr) continue;
            warmModuleLayoutAndTelemetry (*mod);

            juce::Point<int> pt (320, 190);
            ToyHit hit;
            if (! findDeterministicToyHitPoint (*mod, pt, hit))
            {
                if (smoothFail.isEmpty()) smoothFail = juce::String (ms.name) + " no dedicated hit";
                continue;
            }

            mod->toyState = std::make_unique<ModuleToyState> (*mod, director);
            ToyContext ctx { &director, mod.get(), mod->toyState.get(), hit };
            mod->toyPoke (hit, ctx);

            const int ow = juce::jmax (64, mod->getWidth());
            const int oh = juce::jmax (64, mod->getHeight());
            std::set<uint64_t> frameHashes120Hz;

            for (int f = 0; f < 24; ++f)
            {
                mod->toyState->step (1.0f / 120.0f);
                juce::Image overlayImg (juce::Image::ARGB, ow, oh, true, juce::SoftwareImageType {});
                {
                    juce::Graphics og (overlayImg);
                    mod->toyState->paint (og);
                }
                const auto hr = hashOverlayImage (overlayImg);
                if (hr.nonZeroPx > 0)
                    frameHashes120Hz.insert (hr.hash64);
            }

            // Old 24-28Hz stepQuantizedClock could produce at most 4-5 distinct steps across 24 x 8.33ms (0.20s) ticks;
            // continuous 120Hz float physics + 1px std::lround snap advances >= 8 distinct frames/0.20s even on compact 7px tape-reel hubs.
            if (frameHashes120Hz.size() >= 8u)
            {
                ++smoothModulesCount;
            }
            else if (smoothFail.isEmpty())
            {
                smoothFail = juce::String (ms.name) + " distinct120HzFrames=" + juce::String ((int) frameHashes120Hz.size()) + "/24";
            }
        }

        check (smoothModulesCount == kModuleCount,
               "M5.1 All modules animate smoothly at 120Hz under " + juce::String (style.name),
               "smooth=" + juce::String (smoothModulesCount) + "/" + juce::String (kModuleCount) + " " + smoothFail);
    }

    // 2a. SpectrogramBuoyActor closed-loop waterfall odometer lock.
    {
        PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);
        const juce::Rectangle<int> canvas (0, 0, 640, 380);
        const juce::Point<float> startPt (420.0f, 190.0f);
        bool allLockedZeroSlip = true;
        juce::String lockFail;

        for (size_t si = 0; si < kStyles.size(); ++si)
        {
            kStyles[si].apply();
            juce::Point<float> liveOdometer (100.0f, 50.0f);
            bool frozenFlag = false;

            auto buoy = makeSpectrogramBuoyActor (
                startPt, canvas, juce::Point<float> (-90.0f, 0.0f),
                [&frozenFlag]() { return frozenFlag; },
                [&liveOdometer]() { return liveOdometer; });

            // Advance 0.45s so initial radial wake pop damps out and locks to waterfall frame
            for (int k = 0; k < 27; ++k)
            {
                liveOdometer.x -= 2.0f;
                buoy->step (1.0f / 60.0f, director);
            }

            // Freeze age/wake evolution and shift waterfall odometer by exact (-64.0f, -22.0f):
            // leading min-X / min-Y bounds must translate by exact (-64.0f, -22.0f) with 0.00px drift!
            frozenFlag = true;
            buoy->step (0.0f, director);
            const auto b0 = buoy->getBounds();

            liveOdometer += juce::Point<float> (-64.0f, -22.0f);
            buoy->step (0.0f, director);
            const auto b1 = buoy->getBounds();

            const float dxErr = std::abs ((b1.getX() - b0.getX()) - (-64.0f));
            const float dyErr = std::abs ((b1.getY() - b0.getY()) - (-22.0f));
            if (dxErr > 0.05f || dyErr > 0.05f)
            {
                allLockedZeroSlip = false;
                if (lockFail.isEmpty())
                    lockFail = juce::String (kStyles[si].name) + " dxErr=" + juce::String (dxErr) + " dyErr=" + juce::String (dyErr);
            }
        }
        check (allLockedZeroSlip,
               "M5.2a SpectrogramBuoyActor tracks closed-loop waterfall odometer with 0.00px slip across all 18 styles",
               lockFail);
    }

    // 2b. SpectrogramModule live odometer across all 4 scroll directions + 0.00px freeze lock
    {
        auto testDirOdometer = [&] (SpectrogramModule::Direction dir, float expectSignX, float expectSignY) -> bool
        {
            SpectrogramModule sp (hub);
            sp.setVisible (true);
            sp.setBounds (0, 0, 640, 380);
            sp.setDirection (dir);
            sp.setScrollSpeed (180.0f);

            const auto d0 = sp.getLiveWaterfallDisplacementPx();
            for (uint64_t t = 1; t <= 14; ++t)
                sp.onFrame (makeRichFrame (t));
            const auto d1 = sp.getLiveWaterfallDisplacementPx();
            const float dx = d1.x - d0.x;
            const float dy = d1.y - d0.y;

            if (expectSignX < 0.0f && ! (dx < -4.0f && std::abs (dy) < 1e-3f)) return false;
            if (expectSignX > 0.0f && ! (dx >  4.0f && std::abs (dy) < 1e-3f)) return false;
            if (expectSignY < 0.0f && ! (dy < -4.0f && std::abs (dx) < 1e-3f)) return false;
            if (expectSignY > 0.0f && ! (dy >  4.0f && std::abs (dx) < 1e-3f)) return false;

            // Hold-freeze must freeze odometer displacement at 0.00px delta
            const auto c = sp.getToyCanvasBounds().getCentre();
            const juce::ModifierKeys leftDown (juce::ModifierKeys::leftButtonModifier);
            const juce::ModifierKeys leftUp;
            sp.mouseDown (makeMouseEv (sp, c, leftDown, c));
            const auto df0 = sp.getLiveWaterfallDisplacementPx();
            for (uint64_t t = 15; t <= 22; ++t)
                sp.onFrame (makeRichFrame (t));
            const auto df1 = sp.getLiveWaterfallDisplacementPx();
            sp.mouseUp (makeMouseEv (sp, c, leftUp, c));
            return std::hypot (df1.x - df0.x, df1.y - df0.y) < 1e-4f;
        };

        const bool dirsOk = testDirOdometer (SpectrogramModule::Direction::Left,  -1.0f,  0.0f)
                         && testDirOdometer (SpectrogramModule::Direction::Right, +1.0f,  0.0f)
                         && testDirOdometer (SpectrogramModule::Direction::Up,     0.0f, -1.0f)
                         && testDirOdometer (SpectrogramModule::Direction::Down,   0.0f, +1.0f);
        check (dirsOk,
               "M5.2b SpectrogramModule waterfall displacement odometer advances accurately across Left/Right/Up/Down and freezes 0.00px on hold");
    }

    // 3. StereoMap PAN L/C/R Vertical Stereo Balance Probe + Frequency-Band Curve Runners + MONO Ceiling Probe.
    {
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        const juce::Rectangle<int> plot (20, 20, 440, 240); // midY = 140
        const float midY = (float) plot.getCentreY();
        std::vector<float> panCurveY (96, 62.0f); // Upper L hemisphere (y = 62 < midY = 140)
        std::vector<float> monoCurveY (96, 78.0f);
        const juce::Colour pureLeftGreen (0xFF00FF40u);
        const juce::Colour pureRightRed  (0xFFFF1040u);

        bool allPanLcrValid = true;
        bool allPanVsMonoDistinct = true;
        juce::String stereoFail;

        for (size_t si = 0; si < kStyles.size(); ++si)
        {
            kStyles[si].apply();

            auto panActor = makeStereoMapToyActor (
                { 240.0f, 54.0f }, plot, /*isMonoMode=*/false, panCurveY,
                pureLeftGreen, pureRightRed, "1.2 kHz  L65%");
            for (int s = 0; s < 5; ++s)
                panActor->step (0.04f, director); // t = 0.20s

            juce::Image panImg (juce::Image::ARGB, 480, 280, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (panImg);
                panActor->paint (g, director);
            }

            // Scan upper L hemisphere (y < midY - 14), lower R mirror hemisphere (y > midY + 14),
            // and horizontal wave runner spread (x < 195 and x > 285)
            int upperLPixels = 0, lowerRMirrorPixels = 0, runnerLeftPx = 0, runnerRightPx = 0;
            juce::Image::BitmapData bd (panImg, juce::Image::BitmapData::readOnly);
            for (int y = plot.getY(); y < plot.getBottom(); ++y)
            {
                const auto* row = bd.getLinePointer (y);
                for (int x = plot.getX(); x < plot.getRight(); ++x)
                {
                    const auto px = reinterpret_cast<const juce::PixelARGB*> (row)[x];
                    if (px.getAlpha() < 16)
                        continue;
                    if ((float) y < midY - 14.0f) ++upperLPixels;
                    if ((float) y > midY + 14.0f) ++lowerRMirrorPixels;
                    if (x < 195) ++runnerLeftPx;
                    if (x > 285) ++runnerRightPx;
                }
            }

            if (upperLPixels == 0 || lowerRMirrorPixels == 0 || runnerLeftPx == 0 || runnerRightPx == 0)
            {
                allPanLcrValid = false;
                if (stereoFail.isEmpty())
                    stereoFail = juce::String (kStyles[si].name)
                               + " upperL=" + juce::String (upperLPixels)
                               + " lowerR=" + juce::String (lowerRMirrorPixels)
                               + " runL=" + juce::String (runnerLeftPx)
                               + " runR=" + juce::String (runnerRightPx);
            }

            auto monoActor = makeStereoMapToyActor (
                { 240.0f, 84.0f }, plot, /*isMonoMode=*/true, monoCurveY,
                pureLeftGreen, pureRightRed, "1.2 kHz  86% MONO");
            for (int s = 0; s < 5; ++s)
                monoActor->step (0.04f, director);

            juce::Image monoImg (juce::Image::ARGB, 480, 280, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (monoImg);
                monoActor->paint (g, director);
            }
            if (hashOverlayImage (panImg).hash64 == hashOverlayImage (monoImg).hash64)
                allPanVsMonoDistinct = false;
        }

        check (allPanLcrValid,
               "M5.3a StereoMap PAN mode renders L<->R vertical balance probe across midY + bilateral frequency-band curve runners across all 18 styles",
               stereoFail);
        check (allPanVsMonoDistinct,
               "M5.3b StereoMap PAN vs MONO modes render distinct domain-specific probe geometry across all 18 styles");
    }
}

// Compare the actual displayed faces, not only the audio values in the hub.
// The clocks and snapshots below are synthetic. No sleeps or desktop peer.
void testM6MotionContinuity (AnalyserHub& hub)
{
    auto prepare = [] (ModulePanel& panel)
    {
        panel.setSoftwarePaintTarget (true);
        panel.setVisible (true);
        panel.setSize (410, 222);
    };
    auto picture = [] (ModulePanel& panel)
    {
        juce::Image image (juce::Image::ARGB, 410, 222, true, juce::SoftwareImageType {});
        juce::Graphics g (image);
        panel.paintEntireComponent (g, true);
        return hashOverlayImage (image).hash64;
    };
    auto frame = makeRichFrame (1);
    auto vuAfter = [&] (bool reverse, bool pulse)
    {
        VuMeterModule meter (hub);
        prepare (meter);
        meter.setParamValue ("peakHold", 0);
        // Settle below the target. Alternate 8.33/25 ms over exactly 100 ms.
        for (int i = 1; i <= 126; ++i)
        {
            const bool odd = (i & 1) != 0;
            const float level = i <= 120 || (pulse && ! odd) ? .0125f : .5f;
            frame.oscL.fill (level);
            frame.oscR.fill (level);
            frame.tickCount = (juce::uint64) i;
            frame.dtSec = i <= 120 ? 1.f / 60.f : (odd != reverse ? 1.f / 120.f : .025f);
            meter.onFrame (frame);
        }
        return meter.getDisplayedLeftDbForTest();
    };
    check (std::abs (vuAfter (false, false) - vuAfter (true, false)) < .001f,
           "M6.1 VU response follows elapsed time, independent of frame parity");
    check (vuAfter (false, true) < vuAfter (true, true) - .5f,
           "M6.2 VU responds to peaks that occur only on odd ticks");

    auto afterSilence = [&] (int face, int middle, bool hide)
    {
        LoudnessModule loud (hub);
        DynamicsModule dyn (hub);
        prepare (loud);
        prepare (dyn);
        loud.setFullParamValue ("style", face);
        loud.setParamValue ("itemTp", 1);
        auto enable = [&] (int on)
        {
            loud.setParamValue ("itemRms", on);
            dyn.setParamValue ("itemPeak", on);
            dyn.setParamValue ("itemRms", on);
        };
        enable (1);
        auto step = [&] (int ticks, float db)
        {
            frame.dtSec = 1.f / 60.f;
            auto& l = frame.loudness;
            l.lufsM = l.lufsS = l.lufsI = l.truePeakL = l.truePeakR = l.rmsL = l.rmsR = db;
            auto& d = frame.dynamics;
            d.peakL = d.peakR = d.rmsL = d.rmsR = db;
            while (ticks-- > 0)
            {
                ++frame.tickCount;
                loud.onFrame (frame);
                dyn.onFrame (frame);
            }
        };
        step (120, -3.f);
        loud.setFullParamValue ("style", middle);
        if (hide) enable (0);
        step (90 * 60, -144.f);
        loud.setFullParamValue ("style", face);
        enable (1);
        step (1, -144.f);
        return std::make_pair (picture (loud), picture (dyn));
    };
    for (int face = 0; face < 3; ++face)
    {
        const auto reference = afterSilence (face, face, false);
        for (int other = 0; other < 3; ++other)
            check (afterSilence (face, other, true) == reference,
                   "M6.3 No stale peak after hidden rows or face change "
                       + juce::String (face) + " via " + juce::String (other));
    }
    for (int rate : { 48000, 96000, 192000 })
        for (int hz : { 30, 60, 120 })
        {
            const int elapsed = rate / hz;
            const int retained = std::min (elapsed, AnalyserHub::oscilloscopeBufferSize);
            const double step = y2k::history::sampleStep ((std::uint64_t) elapsed, retained, rate);
            check (std::abs (step * retained * hz / rate - 1.) < .00001,
                   "M6.4 History retains a one-second axis at " + juce::String (rate) + "/" + juce::String (hz));
        }

    // Fixed signal, dropped frames and offline playback must use the same
    // zoom clock as real time. Neither a wall clock nor a one-frame jump can
    // satisfy both the intermediate position and equal elapsed-time result.
    float referenceGain = 0.f;
    for (int hz : { 30, 60, 120 })
    {
        y2k::meter::ScatterAutoGain gain;
        float current = 1.f;
        for (int i = 0; i < hz; ++i)
            current = gain.advance (current, .125f, 1.f, 1.f / hz);
        const float first = gain.advance (current, .125f, 1.f, 1.f / hz);
        check (std::abs (current - 1.f) < .001f && first > 1.f && first < 1.5f,
               "M6.8 Scatter zoom eases into the next peak window at " + juce::String (hz));
        current = first;
        for (int i = 1; i < hz / 2; ++i)
            current = gain.advance (current, .125f, 1.f, 1.f / hz);
        if (hz == 30) referenceGain = current;
        check (current > 6.f && current < 8.f && std::abs (current - referenceGain) < .001f,
               "M6.9 Scatter zoom follows elapsed time at " + juce::String (hz));
    }

    struct TrailProbe : OscilloscopeModule
    {
        using OscilloscopeModule::OscilloscopeModule;
        juce::uint64 submit (bool trail, bool reset)
        {
            auto next = beginGlSnapshot();
            next->trailFbo = trail;
            next->trailClear = reset;
            const auto version = next->version;
            publishGlSnapshot (std::move (next));
            return version;
        }
    };
    TrailProbe trails (hub);
    const auto first = trails.submit (true, false);
    trails.submit (true, false);
    check (trails.getGlSnapshot()->trailResetVersion == first, "M6.5 Initial trail survives dropped frame");
    const auto reset = trails.submit (true, true);
    for (int i = 0; i < 8; ++i) trails.submit (true, false);
    check (trails.getGlSnapshot()->trailResetVersion == reset, "M6.6 Pending trail clear survives skipped snapshots");
    trails.submit (false, false);
    const auto next = trails.submit (true, false);
    trails.submit (true, false);
    check (trails.getGlSnapshot()->trailResetVersion == next, "M6.7 Switching back starts an empty trail");
}

} // namespace

#include "source/ui/toys/MetronomeGeometry.h"

int main()
{
    std::cout << std::unitbuf;
    for (const auto r : { juce::Rectangle<float> (6, 4, 46, 126), juce::Rectangle<float> (5, 8, 161, 60) })
    {
        const auto a = y2ktoy::metronomeArm (r, 0.f);
        const auto b = y2ktoy::metronomeArm (r, 0.5f);
        const auto c = y2ktoy::metronomeArm (r, 1.f);
        check (a.pivot == b.pivot && a.pivot == c.pivot && a.pivot.y > r.getCentreY()
            && a.weight.y < a.pivot.y && b.weight.y < a.weight.y && c.weight.y < c.pivot.y
            && r.contains (a.weight) && r.contains (c.weight) && a.weight.x < b.weight.x && b.weight.x < c.weight.x
            && std::abs (a.weight.getDistanceFrom (a.pivot) - b.weight.getDistanceFrom (b.pivot)) < 0.01f,
            "Metronome swings from the bottom on a fixed arm, one beat per side");
    }
   #if defined(_WIN32)
    _putenv_s ("Y2KM_TEST_MODE", "1");
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
    setenv ("Y2KM_DISABLE_OS_AUTOSTART", "1", 1);
   #endif

    y2k::test::ScopedTestGui juceInit;
    const auto aspects = juce::SystemStats::getEnvironmentVariable ("Y2KM_ASPECT_DUMP", {});
    if (aspects.isNotEmpty())
    {
        ScopedHermeticState guard;
        return dumpAspectRatios (juce::File::getCurrentWorkingDirectory().getChildFile (aspects));
    }
    const auto secondScreen = juce::SystemStats::getEnvironmentVariable ("Y2KM_SECOND_SCREEN_DUMP", {});
    if (secondScreen.isNotEmpty())
        return dumpSecondScreen (juce::File::getCurrentWorkingDirectory().getChildFile (secondScreen));
    {
        ScopedHermeticState guard;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        VirtuPetModule::ScopedDeferInitialRoleLoad deferPet;

        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        proc.prepareToPlay (48000.0, 512);

        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr,
               "M0 Editor & Workspace initialized");
        if (ed != nullptr && ed->getWorkspace() != nullptr)
        {
            ed->setBounds (0, 0, 1120, 680);
            ed->resized();
            ToyDirector testDirector (*ed, *ed->getWorkspace(), proc.getAnalyserHub());

            checkModuleCoverage (*ed->getWorkspace());
            testDeviceOrbsAndRoles();
            testM1AllModulesByStyle (proc.getAnalyserHub(), testDirector);
            testDesktopToyGestures (proc.getAnalyserHub(), testDirector);
            testDesktopSelectionUnits (proc.getAnalyserHub(), testDirector);
            testM2UniversalSettingsToggleAndPersistence (proc.getAnalyserHub(), testDirector);
            testM3HoldReadAnd3DOrbitDecoupling (proc.getAnalyserHub());
            testM4ChildControlExclusionsAndFloatingDispatch (proc, *ed, testDirector);
            testM5Smooth120HzPinkXPWaterfallLockAndStereoMapLCR (proc.getAnalyserHub(), testDirector);
            testM6MotionContinuity (proc.getAnalyserHub());
            exportToyPanelsIfRequested (proc.getAnalyserHub(), testDirector);
        }
    }

    std::cout << "\n=== TOYBOX " << kModuleCount << "x" << kStyles.size() << " ORTHOGONAL MATRIX SUMMARY: passed=" << gPasses
              << " failed=" << gFailures << " ===\n";
    if (gFailures > 0)
    {
        std::cerr << "TOYBOX_ORTHOGONAL_MATRIX_FAILED\n";
        return 1;
    }
    std::cout << "TOYBOX_ORTHOGONAL_MATRIX_ALL_OK\n";
    return 0;
}
