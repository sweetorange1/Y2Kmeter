#include "source/ui/modules/HistoryClock.h"
#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/ExclusiveWeave.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <cmath>

namespace
{
    inline float clamp01 (float v) noexcept
    {
        return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    }

    inline float smoothstep (float edge0, float edge1, float x) noexcept
    {
        if (edge1 <= edge0)
            return x >= edge1 ? 1.0f : 0.0f;
        const float t = clamp01 ((x - edge0) / (edge1 - edge0));
        return t * t * (3.0f - 2.0f * t);
    }

    inline float sanitize (float v) noexcept
    {
        return std::isfinite (v) ? v : 0.0f;
    }

    // Canonical UI roster order aligned with Spectrum / Spectrogram / Waveform (plus Pitch at end)
    constexpr int kWovenUiCount = WovenScopeModule::kNumColorMaps;
    constexpr WovenScopeModule::ColorMap kWovenUiRoster[kWovenUiCount] = {
        WovenScopeModule::ColorMap::theme,
        WovenScopeModule::ColorMap::dualAccent,
        WovenScopeModule::ColorMap::miniMeter,
        WovenScopeModule::ColorMap::heat,
        WovenScopeModule::ColorMap::magma,
        WovenScopeModule::ColorMap::inferno,
        WovenScopeModule::ColorMap::plasma,
        WovenScopeModule::ColorMap::ice,
        WovenScopeModule::ColorMap::viridis,
        WovenScopeModule::ColorMap::mono,
        WovenScopeModule::ColorMap::rainbow,
        WovenScopeModule::ColorMap::pitch
    };

    inline int wovenColorMapToUiIndex (WovenScopeModule::ColorMap m) noexcept
    {
        for (int i = 0; i < kWovenUiCount; ++i)
            if (kWovenUiRoster[i] == m)
                return i;
        return 0;
    }

    inline WovenScopeModule::ColorMap wovenColorMapFromUiIndex (int idx) noexcept
    {
        return kWovenUiRoster[juce::jlimit (0, kWovenUiCount - 1, idx)];
    }

    inline y2k::palette::PaletteId wovenColorMapToPaletteId (WovenScopeModule::ColorMap m) noexcept
    {
        using CM = WovenScopeModule::ColorMap;
        using P  = y2k::palette::PaletteId;
        switch (m)
        {
            case CM::dualAccent: return P::dualAccent;
            case CM::miniMeter:  return P::miniMeter;
            case CM::heat:       return P::heat;
            case CM::magma:      return P::magma;
            case CM::inferno:    return P::inferno;
            case CM::plasma:     return P::plasma;
            case CM::ice:        return P::ice;
            case CM::viridis:    return P::viridis;
            case CM::mono:       return P::mono;
            case CM::pitch:      return P::pitch;
            case CM::rainbow:    return P::rainbow;
            case CM::theme:
            default:             return P::theme;
        }
    }

    inline WovenScopeModule::ColorMap paletteIdToWovenColorMap (y2k::palette::PaletteId id) noexcept
    {
        using CM = WovenScopeModule::ColorMap;
        using P  = y2k::palette::PaletteId;
        switch (id)
        {
            case P::dualAccent: return CM::dualAccent;
            case P::miniMeter:  return CM::miniMeter;
            case P::heat:       return CM::heat;
            case P::magma:      return CM::magma;
            case P::inferno:    return CM::inferno;
            case P::plasma:     return CM::plasma;
            case P::ice:        return CM::ice;
            case P::viridis:    return CM::viridis;
            case P::mono:       return CM::mono;
            case P::pitch:      return CM::pitch;
            case P::rainbow:    return CM::rainbow;
            case P::theme:
            default:            return CM::theme;
        }
    }

    inline void pushVert (std::vector<float>& v, float x, float y,
                          float r, float g, float b, float a)
    {
        v.push_back (x);
        v.push_back (y);
        v.push_back (r);
        v.push_back (g);
        v.push_back (b);
        v.push_back (a);
    }

    inline void pushVGradQuad (std::vector<float>& v,
                               float x0, float y0Top, float y0Bot,
                               float x1, float y1Top, float y1Bot,
                               float r0, float g0, float b0, float a0Top, float a0Bot,
                               float r1, float g1, float b1, float a1Top, float a1Bot)
    {
        pushVert (v, x0, y0Top, r0, g0, b0, a0Top);
        pushVert (v, x1, y1Top, r1, g1, b1, a1Top);
        pushVert (v, x0, y0Bot, r0, g0, b0, a0Bot);
        pushVert (v, x1, y1Top, r1, g1, b1, a1Top);
        pushVert (v, x1, y1Bot, r1, g1, b1, a1Bot);
        pushVert (v, x0, y0Bot, r0, g0, b0, a0Bot);
    }

    // 4-corner full RGBA quad: (x0,y0Top)=TL, (x1,y1Top)=TR, (x0,y0Bot)=BL, (x1,y1Bot)=BR
    inline void pushGradQuad4 (std::vector<float>& v,
                               float x0, float y0Top, float y0Bot,
                               float x1, float y1Top, float y1Bot,
                               juce::Colour c0Top, juce::Colour c0Bot,
                               juce::Colour c1Top, juce::Colour c1Bot)
    {
        const float q[36] = {
            x0, y0Top, c0Top.getFloatRed(), c0Top.getFloatGreen(), c0Top.getFloatBlue(), c0Top.getFloatAlpha(),
            x1, y1Top, c1Top.getFloatRed(), c1Top.getFloatGreen(), c1Top.getFloatBlue(), c1Top.getFloatAlpha(),
            x0, y0Bot, c0Bot.getFloatRed(), c0Bot.getFloatGreen(), c0Bot.getFloatBlue(), c0Bot.getFloatAlpha(),
            x1, y1Top, c1Top.getFloatRed(), c1Top.getFloatGreen(), c1Top.getFloatBlue(), c1Top.getFloatAlpha(),
            x1, y1Bot, c1Bot.getFloatRed(), c1Bot.getFloatGreen(), c1Bot.getFloatBlue(), c1Bot.getFloatAlpha(),
            x0, y0Bot, c0Bot.getFloatRed(), c0Bot.getFloatGreen(), c0Bot.getFloatBlue(), c0Bot.getFloatAlpha(),
        };
        v.insert (v.end(), q, q + 36);
    }

    // Slot role stagger multipliers tuned for cohesive braided silk rather than loose drift
    constexpr float kSlotTimeMult[WovenScopeModule::kNumLayers]   = { 1.00f, 1.26f, 0.72f };
    constexpr float kSlotWidthMult[WovenScopeModule::kNumLayers]  = { 1.00f, 1.10f, 0.80f };
    constexpr float kSlotSmoothBias[WovenScopeModule::kNumLayers] = { 0.00f, 0.16f, -0.12f };
    constexpr float kSlotStrideMult[WovenScopeModule::kNumLayers] = { 1.00f, 1.28f, 0.76f };
    constexpr float kSlotPhaseShift[WovenScopeModule::kNumLayers] = { 0.00f, 0.28f, 0.62f };

    constexpr float kPitchLowNote  = 24.0f; // C1
    constexpr float kPitchHighNote = 96.0f; // C7
}

// ==========================================================
// Construction / Destruction
// ==========================================================

WovenScopeModule::WovenScopeModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::wovenScope),
      hub (h)
{
    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.addFrameListener (this);

    setMinSize (160, 64);
    setDefaultSize (460, 150);
    setControlPanelEnabled (true);

    cachedSampleRate = hub.getSampleRate();
    if (cachedSampleRate <= 0.0)
        cachedSampleRate = 48000.0;

    rawRingL.assign ((size_t) kRawRingSize, 0.0f);
    rawRingR.assign ((size_t) kRawRingSize, 0.0f);
    historyCols.assign ((size_t) kHistoryCapacity, HistoryColumn {});
    // liveSync_ is lazily allocated & prepared only when Pitch sync or Cycle layer is used
    bandSplitter.prepare (cachedSampleRate);
    splitterSampleRate = cachedSampleRate;

    updateSamplesPerColumn();
    resetAccumulator();
    clearPendingColumns();

    // Start in the flagship Silk Ribbon preset (Theme-synced, silky envelope + braided ribbons)
    applyStylePreset (StylePreset::silkRibbon, false);

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        lutValid_ = false;
        markVisualDirtyAndRequestFrame();
    });
}

WovenScopeModule::~WovenScopeModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Oscilloscope);
    if (spectrumRetained)
    {
        hub.release (AnalyserHub::Kind::Spectrum);
        spectrumRetained = false;
    }
}

bool WovenScopeModule::anyBandLayerActive() const noexcept
{
    return layers[0].mode == LayerMode::band
        || layers[1].mode == LayerMode::band
        || layers[2].mode == LayerMode::band;
}

bool WovenScopeModule::anyStrandCountLayerActive() const noexcept
{
    for (int i = 0; i < kNumLayers; ++i)
    {
        const auto m = layers[(size_t) i].mode;
        if (m == LayerMode::trail || m == LayerMode::cycle || m == LayerMode::stereo)
            return true;
    }
    return false;
}

void WovenScopeModule::updateSpectrumRetention()
{
    const bool want = (colorMap == ColorMap::pitch);
    if (want == spectrumRetained)
        return;

    if (want)
        hub.retain (AnalyserHub::Kind::Spectrum);
    else
        hub.release (AnalyserHub::Kind::Spectrum);
    spectrumRetained = want;
}

void WovenScopeModule::ensureBandRingBuffers()
{
    if (! anyBandLayerActive())
        return;

    const bool srChanged = std::abs (splitterSampleRate - cachedSampleRate) > 1.0;
    const bool firstInit = bandLowRing_.size() != (size_t) kRawRingSize;
    if (! firstInit && ! srChanged)
        return;

    if (firstInit)
    {
        bandLowRing_.assign ((size_t) kRawRingSize, 0.0f);
        bandMidRing_.assign ((size_t) kRawRingSize, 0.0f);
        bandHighRing_.assign ((size_t) kRawRingSize, 0.0f);
    }

    bandSplitter.prepare (cachedSampleRate);
    splitterSampleRate = cachedSampleRate;
    bandWriteTotal_ = rawWriteTotal;

    // Prime continuous 3-band ring from recent rawRing history so switching to Band is instant
    if (rawWriteTotal > 0)
    {
        const int warmN = (int) std::min<std::uint64_t> (rawWriteTotal, 4096u);
        sanitizedL_.resize ((size_t) warmN);
        sanitizedR_.resize ((size_t) warmN);
        const std::uint64_t startAbs = rawWriteTotal - (std::uint64_t) warmN;
        for (int i = 0; i < warmN; ++i)
        {
            const size_t pos = (size_t) ((startAbs + (std::uint64_t) i) & (std::uint64_t) kRawRingMask);
            sanitizedL_[(size_t) i] = rawRingL[pos];
            sanitizedR_[(size_t) i] = rawRingR[pos];
        }

        bandLowL.resize ((size_t) warmN);  bandLowR.resize ((size_t) warmN);
        bandMidL.resize ((size_t) warmN);  bandMidR.resize ((size_t) warmN);
        bandHighL.resize ((size_t) warmN); bandHighR.resize ((size_t) warmN);
        bandSplitter.split (sanitizedL_.data(), sanitizedR_.data(), warmN,
                            bandLowL.data(), bandLowR.data(),
                            bandMidL.data(), bandMidR.data(),
                            bandHighL.data(), bandHighR.data());

        for (int i = 0; i < warmN; ++i)
        {
            const size_t pos = (size_t) ((startAbs + (std::uint64_t) i) & (std::uint64_t) kRawRingMask);
            bandLowRing_[pos]  = 0.5f * (bandLowL[(size_t) i]  + bandLowR[(size_t) i]);
            bandMidRing_[pos]  = 0.5f * (bandMidL[(size_t) i]  + bandMidR[(size_t) i]);
            bandHighRing_[pos] = 0.5f * (bandHighL[(size_t) i] + bandHighR[(size_t) i]);
        }
    }
}

// ==========================================================
// Persistence & Control Drawer
// ==========================================================

juce::ValueTree WovenScopeModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("stylePreset",     (int) stylePreset,       nullptr);
    s.setProperty ("colorMap",        (int) colorMap,          nullptr);
    y2k::palette::savePitchAwarePalette (s, wovenColorMapToPaletteId (colorMap));
    s.setProperty ("darkHalo",        darkHalo,                nullptr);

    for (int i = 0; i < kNumLayers; ++i)
    {
        const juce::String p = "layer" + juce::String (i + 1);
        s.setProperty (p + "Mode",    (int) layers[(size_t) i].mode,      nullptr);
        s.setProperty (p + "Scale",   (double) layers[(size_t) i].scale,  nullptr);
        s.setProperty (p + "Opacity", (double) layers[(size_t) i].opacity,nullptr);
        s.setProperty (p + "Invert",  layers[(size_t) i].invertY,         nullptr);
    }
    s.setProperty ("weaveSymmetry",   weaveSymmetry,           nullptr);

    s.setProperty ("syncMode",        (int) syncMode,          nullptr);
    s.setProperty ("strandCount",     strandCount,             nullptr);
    s.setProperty ("smoothness",      (double) smoothness,     nullptr);
    s.setProperty ("lineWidth",       (double) lineWidth,      nullptr);
    s.setProperty ("scopeHeight",     (double) scopeHeight,    nullptr);
    s.setProperty ("scopeTimeMs",     (double) scopeTimeMs,    nullptr);
    s.setProperty ("glowIntensity",   (double) glowIntensity,  nullptr);

    s.setProperty ("historyStyle",    (int) historyStyle,      nullptr);
    s.setProperty ("pixelsPerSecond", (double) pixelsPerSecond,nullptr);
    s.setProperty ("symmetric",       symmetric,               nullptr);
    s.setProperty ("showRms",         showRms,                 nullptr);
    s.setProperty ("floorDb",         (double) floorDb,        nullptr);

    s.setProperty ("seamStyle",       (int) seamStyle,         nullptr);
    s.setProperty ("splitRatio",      (double) splitRatio,     nullptr);
    s.setProperty ("mirror",          mirror,                  nullptr);
    s.setProperty ("seamWidth",       (double) seamWidth,      nullptr);
    s.setProperty ("loomNeedleWidth", (double) loomNeedleWidth,nullptr);
    s.setProperty ("seamGlow",        seamGlow,                nullptr);
    s.setProperty ("edgeFade",        edgeFade,                nullptr);
    s.setProperty ("showGrid",        showGrid,                nullptr);

    s.setProperty ("autoGain",        autoGain,                nullptr);
    s.setProperty ("gainDb",          (double) gainDb,         nullptr);
    return s;
}

void WovenScopeModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    applyingPreset_ = true;

    const bool hasModernColorMap = state.hasProperty ("paletteId") || state.hasProperty ("colorMap");
    y2k::palette::PaletteId savedPid = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPitchAwarePalette (state, savedPid))
    {
        setColorMap (paletteIdToWovenColorMap (savedPid));
    }
    else if (state.hasProperty ("colorMap"))
    {
        setColorMap ((ColorMap) juce::jlimit (0, kNumColorMaps - 1, (int) state.getProperty ("colorMap")));
    }
    else if (state.hasProperty ("colorMode"))
    {
        // Backward-compatible migration from legacy ColorMode (0=theme, 1=oled, 2=pitch) + OledTint
        const int legacyMode = (int) state.getProperty ("colorMode");
        if (legacyMode == 1)
        {
            const int legacyTint = state.hasProperty ("oledTint") ? (int) state.getProperty ("oledTint") : 0;
            if (legacyTint == 4)      setColorMap (ColorMap::ice);
            else if (legacyTint == 2) setColorMap (ColorMap::inferno);
            else                      setColorMap (ColorMap::mono);
        }
        else if (legacyMode == 2)
        {
            setColorMap (ColorMap::pitch);
        }
        else
        {
            setColorMap (ColorMap::theme);
        }
    }

    if (state.hasProperty ("darkHalo"))
        setDarkHalo ((bool) state.getProperty ("darkHalo"));

    bool anyLegacyInvert = false;
    for (int i = 0; i < kNumLayers; ++i)
    {
        const juce::String p = "layer" + juce::String (i + 1);
        if (state.hasProperty (p + "Mode"))
            setLayerMode (i, (LayerMode) juce::jlimit (0, 4, (int) state.getProperty (p + "Mode")));
        if (state.hasProperty (p + "Scale"))
            setLayerScale (i, (float) (double) state.getProperty (p + "Scale"));
        if (state.hasProperty (p + "Opacity"))
            setLayerOpacity (i, (float) (double) state.getProperty (p + "Opacity"));
        if (state.hasProperty (p + "Invert"))
        {
            const bool inv = (bool) state.getProperty (p + "Invert");
            setLayerInvert (i, inv);
            anyLegacyInvert = anyLegacyInvert || inv;
        }
    }
    if (state.hasProperty ("weaveSymmetry"))
        setWeaveSymmetry ((bool) state.getProperty ("weaveSymmetry"));
    else if (anyLegacyInvert)
        weaveSymmetry = true;

    if (state.hasProperty ("syncMode"))
        setSyncMode ((SyncMode) juce::jlimit (0, 1, (int) state.getProperty ("syncMode")));
    if (state.hasProperty ("strandCount"))
        setStrandCount ((int) state.getProperty ("strandCount"));
    if (state.hasProperty ("smoothness"))
        setSmoothness ((float) (double) state.getProperty ("smoothness"));
    if (state.hasProperty ("lineWidth"))
        setLineWidth ((float) (double) state.getProperty ("lineWidth"));
    if (state.hasProperty ("scopeHeight"))
        setScopeHeight ((float) (double) state.getProperty ("scopeHeight"));
    if (state.hasProperty ("scopeTimeMs"))
        setScopeTimeMs ((float) (double) state.getProperty ("scopeTimeMs"));
    if (state.hasProperty ("glowIntensity"))
        setGlowIntensity ((float) (double) state.getProperty ("glowIntensity"));

    if (state.hasProperty ("historyStyle"))
        setHistoryStyle ((HistoryStyle) juce::jlimit (0, 1, (int) state.getProperty ("historyStyle")));
    if (state.hasProperty ("pixelsPerSecond"))
        setPixelsPerSec ((float) (double) state.getProperty ("pixelsPerSecond"));
    else if (state.hasProperty ("speed"))
        setPixelsPerSec ((float) (double) state.getProperty ("speed"));
    if (state.hasProperty ("symmetric"))
        setSymmetric ((bool) state.getProperty ("symmetric"));
    if (state.hasProperty ("showRms"))
        setShowRms ((bool) state.getProperty ("showRms"));
    if (state.hasProperty ("floorDb"))
        setFloorDb ((float) (double) state.getProperty ("floorDb"));

    if (state.hasProperty ("seamStyle"))
        setSeamStyle ((SeamStyle) juce::jlimit (0, 2, (int) state.getProperty ("seamStyle")));
    if (state.hasProperty ("splitRatio"))
        setSplitRatio ((float) (double) state.getProperty ("splitRatio"));
    if (state.hasProperty ("mirror"))
        setMirror ((bool) state.getProperty ("mirror"));
    if (state.hasProperty ("seamWidth"))
        setSeamWidth ((float) (double) state.getProperty ("seamWidth"));
    if (state.hasProperty ("loomNeedleWidth"))
        setLoomNeedleWidth ((float) (double) state.getProperty ("loomNeedleWidth"));
    if (state.hasProperty ("seamGlow"))
        setSeamGlow ((bool) state.getProperty ("seamGlow"));
    if (state.hasProperty ("edgeFade"))
        setEdgeFade ((bool) state.getProperty ("edgeFade"));
    if (state.hasProperty ("showGrid"))
        setShowGrid ((bool) state.getProperty ("showGrid"));

    if (state.hasProperty ("autoGain"))
        setAutoGain ((bool) state.getProperty ("autoGain"));
    if (state.hasProperty ("gainDb"))
        setGainDb ((float) (double) state.getProperty ("gainDb"));

    if (state.hasProperty ("stylePreset"))
    {
        const int rawPreset = (int) state.getProperty ("stylePreset");
        if (hasModernColorMap)
        {
            stylePreset = (StylePreset) juce::jlimit (0, kNumStylePresets - 1, rawPreset);
        }
        else
        {
            // Legacy preset mapping: preserve user's restored parameters cleanly
            if      (rawPreset == 1) stylePreset = StylePreset::silkRibbon;
            else if (rawPreset == 2) stylePreset = StylePreset::studioOled;
            else                     stylePreset = StylePreset::custom;
        }
    }

    updateSpectrumRetention();
    ensureBandRingBuffers();
    lutValid_ = false;
    applyingPreset_ = false;
    refreshControlPanel();
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // ---- 1. Style (Appearance) ----
    out.push_back (ParamDef::choice ("stylePreset", "Style preset",
        { "Custom", "Silk Ribbon", "Cyber Loom", "DNA Helix", "Studio OLED", "Thermal Braid" },
        "Curated visual presets (includes recommended colour map). Changing Colour map or any control below keeps your geometry and switches preset to Custom.")
        .in ("Style"));

    out.push_back (ParamDef::choice ("colorMap", "Color map",
        y2k::palette::standardVizLabels ({ "Pitch" }),
        "Unified studio colour maps aligned with Spectrum, Spectrogram & Waveform. Theme, Dual Accent and Pitch follow the active Y2Kmeter skin; studio maps use a deep dark canvas (unless Transparent or Green Screen backdrop is active).")
        .in ("Style"));

    out.push_back (ParamDef::slider ("glowIntensity", "Glow", 0.0, 1.0, 0.05, "",
        "Unified luminous bloom for waveform history, woven strands and seam glow. Set to 0 to disable all glow.")
        .in ("Style"));

    // ---- 2. Weave (Oscilloscope Layers & Feel) ----
    const juce::StringArray layerChoices { "Off", "Trail", "Band", "Cycle", "Stereo" };
    out.push_back (ParamDef::choice ("layer1Mode", "Primary weave",
        layerChoices,
        "Main weave layer. Combine different modes (1+2+3) or repeat the same mode (1+1+1) with automatic role stagger.")
        .in ("Weave"));

    out.push_back (ParamDef::choice ("layer2Mode", "Weave layer 2",
        layerChoices,
        "Second stackable weave layer with automatic cadence stagger and energy normalization.")
        .in ("Weave"));

    out.push_back (ParamDef::choice ("layer3Mode", "Weave layer 3",
        layerChoices,
        "Optional third weave layer for rich multi-mode braiding.")
        .in ("Weave").when ([this]
        {
            return layers[1].mode != LayerMode::off || layers[2].mode != LayerMode::off;
        }));

    out.push_back (ParamDef::toggle ("weaveSymmetry", "Helix symmetry",
        "Mirror alternate weave layers (or strands) vertically across the zero line for symmetric helix braiding.")
        .in ("Weave"));

    out.push_back (ParamDef::choice ("syncMode", "Time flow",
        { "Flow", "Pitch" },
        "Flow streams right-to-left seamlessly into the waveform history. Pitch locks wave phase using autocorrelation.")
        .in ("Weave"));

    out.push_back (ParamDef::slider ("strandCount", "Strands", 2.0, 6.0, 1.0, "",
        "Number of intertwined strands drawn by Trail / Cycle / Stereo layers.")
        .in ("Weave").when ([this] { return anyStrandCountLayerActive(); }));

    out.push_back (ParamDef::slider ("smoothness", "Smoothness", 0.0, 1.0, 0.05, "",
        "Softens high-frequency jaggedness into silky woven ribbons.")
        .in ("Weave"));

    out.push_back (ParamDef::slider ("lineWidth", "Line thickness", 1.0, 4.0, 0.1, " px",
        "Base stroke width of the woven oscilloscope strands.")
        .in ("Weave"));

    out.push_back (ParamDef::slider ("scopeHeight", "Scope height", 0.25, 1.50, 0.05, " x",
        "Independent vertical height scale of the woven oscilloscope relative to the waveform history.", 1.0)
        .in ("Weave"));

    out.push_back (ParamDef::slider ("scopeTimeMs", "Time window", 6.0, 60.0, 1.0, " ms",
        "Horizontal time span of the woven oscilloscope. Shorter values stretch larger waves; longer values show denser ripples.", 20.0)
        .in ("Weave"));

    // ---- 3. History & Gain ----
    out.push_back (ParamDef::choice ("historyStyle", "History style",
        { "Bars", "Solid" },
        "Bars: high-contrast hardware vertical columns with energy gradient. Solid: continuous seamless gradient envelope with luminous peak contour.")
        .in ("History & Gain"));

    out.push_back (ParamDef::choice ("historyShape", "Envelope mode",
        { "Symmetric", "Symmetric + RMS", "Waveform" },
        "Symmetric: clean mirrored peak envelope. Symmetric + RMS: adds brighter inner loudness core. Waveform: true asymmetric positive/negative contour.")
        .in ("History & Gain"));

    out.push_back (ParamDef::slider ("speed", "Scroll speed",
        (double) kMinPixelsPerSecond, (double) kMaxPixelsPerSecond, 5.0, " px/s",
        "Scrolling speed of the waveform history side.", 120.0)
        .in ("History & Gain"));

    out.push_back (ParamDef::toggle ("autoGain", "Auto gain",
        "Off by default for accurate rigid levels. Turn on to automatically boost quiet passages.")
        .in ("History & Gain"));

    out.push_back (ParamDef::slider ("gainDb", "Vertical zoom", -12.0, 18.0, 1.0, " dB",
        "Unified vertical gain applied equally to both waveform history and woven strands.")
        .in ("History & Gain"));

    // ---- 4. Layout & Seam ----
    out.push_back (ParamDef::choice ("seamStyle", "Seam transition",
        { "Crisp", "Smooth", "Loom Head" },
        "Crisp: sharp hardware junction. Smooth: cross-dissolve morph zone. Loom Head: tapered luminous scan needle at the seam.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::slider ("seamWidth", "Seam blend width", 12.0, 72.0, 2.0, " px",
        "Width of the smooth cross-dissolve transition zone around the seam.")
        .in ("Seam & Layout").when ([this] { return seamStyle == SeamStyle::smooth; }));

    out.push_back (ParamDef::slider ("loomNeedleWidth", "Needle width", 0.5, 8.0, 0.5, " px",
        "Horizontal thickness of the glowing Loom Head needle at the seam.")
        .in ("Seam & Layout").when ([this] { return seamStyle == SeamStyle::loomHead; }));

    out.push_back (ParamDef::slider ("splitRatio", "Split ratio", 0.20, 0.80, 0.01, "",
        "Horizontal split between waveform history and woven scope. You can also drag the seam directly on the canvas (double-click to reset 50%).")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::choice ("layoutDir", "Layout direction",
        { "History Left", "History Right" },
        "Choose whether scrolling waveform history sits on the left or right side of the woven oscilloscope.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::toggle ("showGrid", "Reference grid",
        "Show subtle zero-line, seam axis and quarter dividers.")
        .in ("Seam & Layout"));
}

double WovenScopeModule::getParamValue (const juce::String& id) const
{
    if (id == "stylePreset")   return (double) (int) stylePreset;
    if (id == "colorMap")      return (double) wovenColorMapToUiIndex (colorMap);
    if (id == "darkHalo")      return darkHalo ? 1.0 : 0.0;
    if (id == "glowIntensity") return (double) glowIntensity;

    for (int i = 0; i < kNumLayers; ++i)
    {
        const juce::String p = "layer" + juce::String (i + 1);
        if (id == p + "Mode")    return (double) (int) layers[(size_t) i].mode;
        if (id == p + "Scale")   return (double) layers[(size_t) i].scale;
        if (id == p + "Opacity") return (double) layers[(size_t) i].opacity;
        if (id == p + "Invert")  return layers[(size_t) i].invertY ? 1.0 : 0.0;
    }
    if (id == "weaveSymmetry")   return weaveSymmetry ? 1.0 : 0.0;

    if (id == "syncMode")        return (double) (int) syncMode;
    if (id == "strandCount")     return (double) strandCount;
    if (id == "smoothness")      return (double) smoothness;
    if (id == "lineWidth")       return (double) lineWidth;
    if (id == "scopeHeight")     return (double) scopeHeight;
    if (id == "scopeTimeMs")     return (double) scopeTimeMs;

    if (id == "seamStyle")       return (double) (int) seamStyle;
    if (id == "splitRatio")      return (double) splitRatio;
    if (id == "seamWidth")       return (double) seamWidth;
    if (id == "loomNeedleWidth") return (double) loomNeedleWidth;
    if (id == "seamGlow")        return seamGlow ? 1.0 : 0.0;
    if (id == "mirror")          return mirror ? 1.0 : 0.0;
    if (id == "layoutDir")       return mirror ? 1.0 : 0.0;
    if (id == "edgeFade")        return edgeFade ? 1.0 : 0.0;
    if (id == "showGrid")        return showGrid ? 1.0 : 0.0;

    if (id == "historyStyle")    return (double) (int) historyStyle;
    if (id == "historyShape")
    {
        if (! symmetric) return (double) (int) HistoryShape::rawWave;
        return showRms ? (double) (int) HistoryShape::symmetricRms
                       : (double) (int) HistoryShape::symmetric;
    }
    if (id == "speed")           return (double) pixelsPerSecond;
    if (id == "symmetric")       return symmetric ? 1.0 : 0.0;
    if (id == "showRms")         return showRms ? 1.0 : 0.0;
    if (id == "autoGain")        return autoGain ? 1.0 : 0.0;
    if (id == "gainDb")          return (double) gainDb;
    if (id == "floorDb")         return (double) floorDb;
    return 0.0;
}

void WovenScopeModule::setParamValue (const juce::String& id, double v)
{
    if (id == "stylePreset")
    {
        applyStylePreset ((StylePreset) juce::jlimit (0, kNumStylePresets - 1, juce::roundToInt (v)), true);
        return;
    }

    if      (id == "colorMap")        setColorMap (wovenColorMapFromUiIndex (juce::roundToInt (v)));
    else if (id == "darkHalo")        setDarkHalo (v >= 0.5);
    else if (id == "glowIntensity")   setGlowIntensity ((float) v);
    else if (id == "weaveSymmetry")   setWeaveSymmetry (v >= 0.5);
    else if (id == "syncMode")        setSyncMode ((SyncMode) juce::jlimit (0, 1, juce::roundToInt (v)));
    else if (id == "strandCount")     setStrandCount (juce::roundToInt (v));
    else if (id == "smoothness")      setSmoothness ((float) v);
    else if (id == "lineWidth")       setLineWidth ((float) v);
    else if (id == "scopeHeight")     setScopeHeight ((float) v);
    else if (id == "scopeTimeMs")     setScopeTimeMs ((float) v);
    else if (id == "seamStyle")       setSeamStyle ((SeamStyle) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "splitRatio")      setSplitRatio ((float) v);
    else if (id == "seamWidth")       setSeamWidth ((float) v);
    else if (id == "loomNeedleWidth") setLoomNeedleWidth ((float) v);
    else if (id == "seamGlow")        setSeamGlow (v >= 0.5);
    else if (id == "mirror")          setMirror (v >= 0.5);
    else if (id == "layoutDir")       setMirror (juce::roundToInt (v) != 0);
    else if (id == "edgeFade")        setEdgeFade (v >= 0.5);
    else if (id == "showGrid")        setShowGrid (v >= 0.5);
    else if (id == "historyStyle")    setHistoryStyle ((HistoryStyle) juce::jlimit (0, 1, juce::roundToInt (v)));
    else if (id == "historyShape")    setHistoryShape ((HistoryShape) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "speed")           setPixelsPerSec ((float) v);
    else if (id == "symmetric")       setSymmetric (v >= 0.5);
    else if (id == "showRms")         setShowRms (v >= 0.5);
    else if (id == "autoGain")        setAutoGain (v >= 0.5);
    else if (id == "gainDb")          setGainDb ((float) v);
    else if (id == "floorDb")         setFloorDb ((float) v);
    else
    {
        for (int i = 0; i < kNumLayers; ++i)
        {
            const juce::String p = "layer" + juce::String (i + 1);
            if      (id == p + "Mode")    setLayerMode (i, (LayerMode) juce::jlimit (0, 4, juce::roundToInt (v)));
            else if (id == p + "Scale")   setLayerScale (i, (float) v);
            else if (id == p + "Opacity") setLayerOpacity (i, (float) v);
            else if (id == p + "Invert")  setLayerInvert (i, v >= 0.5);
        }
    }
}

void WovenScopeModule::applyStylePreset (StylePreset preset, bool notify)
{
    stylePreset = preset;
    if (preset == StylePreset::custom)
        return;

    applyingPreset_ = true;

    if (preset == StylePreset::silkRibbon)
    {
        // Default flagship: Theme-synced silky envelope + luminous ridge + braided twin silk trails
        colorMap        = ColorMap::theme;
        darkHalo        = true;
        historyStyle    = HistoryStyle::solid;
        symmetric       = true;
        showRms         = true;
        seamStyle       = SeamStyle::smooth;
        seamWidth       = 40.0f;
        loomNeedleWidth = 2.0f;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::flow;
        strandCount     = 3;
        smoothness      = 0.62f;
        lineWidth       = 1.8f;
        scopeHeight     = 1.00f;
        scopeTimeMs     = 20.0f;
        glowIntensity   = 0.56f;
        weaveSymmetry   = false;
        layers[0]       = { LayerMode::trail, 1.00f, 1.00f, false };
        layers[1]       = { LayerMode::trail, 1.28f, 0.58f, false };
        layers[2]       = { LayerMode::off,   0.72f, 0.60f, false };
    }
    else if (preset == StylePreset::cyberLoom)
    {
        // Flagship MiniMeter neon bar spectrum + 3-band laser loom needle
        colorMap        = ColorMap::miniMeter;
        darkHalo        = true;
        historyStyle    = HistoryStyle::bars;
        symmetric       = true;
        showRms         = false;
        seamStyle       = SeamStyle::loomHead;
        seamWidth       = 34.0f;
        loomNeedleWidth = 2.2f;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::flow;
        strandCount     = 3;
        smoothness      = 0.44f;
        lineWidth       = 1.85f;
        scopeHeight     = 1.05f;
        scopeTimeMs     = 18.0f;
        glowIntensity   = 0.72f;
        weaveSymmetry   = false;
        layers[0]       = { LayerMode::band,  1.00f, 1.00f, false };
        layers[1]       = { LayerMode::trail, 1.18f, 0.48f, false };
        layers[2]       = { LayerMode::off,   0.75f, 0.60f, false };
    }
    else if (preset == StylePreset::dnaHelix)
    {
        // Plasma symmetric dual-pole L/R stereo helix + luminous solid envelope
        colorMap        = ColorMap::plasma;
        darkHalo        = true;
        historyStyle    = HistoryStyle::solid;
        symmetric       = true;
        showRms         = true;
        seamStyle       = SeamStyle::smooth;
        seamWidth       = 36.0f;
        loomNeedleWidth = 2.0f;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::flow;
        strandCount     = 4;
        smoothness      = 0.56f;
        lineWidth       = 2.0f;
        scopeHeight     = 1.02f;
        scopeTimeMs     = 22.0f;
        glowIntensity   = 0.66f;
        weaveSymmetry   = true;
        layers[0]       = { LayerMode::stereo, 1.00f, 1.00f, false };
        layers[1]       = { LayerMode::off,    1.25f, 0.60f, false };
        layers[2]       = { LayerMode::off,    0.75f, 0.60f, false };
    }
    else if (preset == StylePreset::studioOled)
    {
        // Ultra-crisp monochrome studio OLED bars + pitch-locked standing-wave cycle weave
        colorMap        = ColorMap::mono;
        darkHalo        = true;
        historyStyle    = HistoryStyle::bars;
        symmetric       = true;
        showRms         = false;
        seamStyle       = SeamStyle::crisp;
        seamWidth       = 32.0f;
        loomNeedleWidth = 1.6f;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::pitch;
        strandCount     = 4;
        smoothness      = 0.45f;
        lineWidth       = 1.75f;
        scopeHeight     = 0.90f;
        scopeTimeMs     = 24.0f;
        glowIntensity   = 0.54f;
        weaveSymmetry   = false;
        layers[0]       = { LayerMode::cycle, 1.00f, 1.00f, false };
        layers[1]       = { LayerMode::off,   1.30f, 0.60f, false };
        layers[2]       = { LayerMode::off,   0.72f, 0.60f, false };
    }
    else if (preset == StylePreset::thermalBraid)
    {
        // Inferno molten solid energy curtain + fiery 3-band + ghost laser needle
        colorMap        = ColorMap::inferno;
        darkHalo        = true;
        historyStyle    = HistoryStyle::solid;
        symmetric       = true;
        showRms         = false;
        seamStyle       = SeamStyle::loomHead;
        seamWidth       = 34.0f;
        loomNeedleWidth = 2.4f;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::flow;
        strandCount     = 2;
        smoothness      = 0.50f;
        lineWidth       = 1.95f;
        scopeHeight     = 1.05f;
        scopeTimeMs     = 20.0f;
        glowIntensity   = 0.76f;
        weaveSymmetry   = false;
        layers[0]       = { LayerMode::band,  1.00f, 1.00f, false };
        layers[1]       = { LayerMode::trail, 1.32f, 0.50f, false };
        layers[2]       = { LayerMode::off,   0.70f, 0.55f, false };
    }

    updateSpectrumRetention();
    ensureBandRingBuffers();
    lutValid_ = false;
    applyingPreset_ = false;
    markVisualDirtyAndRequestFrame();
    if (notify)
        refreshControlPanel();
}

// ==========================================================
// Individual Parameter Setters
// ==========================================================

void WovenScopeModule::setColorMap (ColorMap m)
{
    if (colorMap == m) return;
    colorMap = m;
    lutValid_ = false;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    updateSpectrumRetention();
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setDarkHalo (bool b)
{
    if (darkHalo == b) return;
    darkHalo = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setLayerMode (int idx, LayerMode m)
{
    if (idx < 0 || idx >= kNumLayers) return;
    if (layers[(size_t) idx].mode == m) return;
    layers[(size_t) idx].mode = m;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    ensureBandRingBuffers();
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setLayerScale (int idx, float s)
{
    if (idx < 0 || idx >= kNumLayers) return;
    const float c = juce::jlimit (0.40f, 2.20f, s);
    if (std::abs (layers[(size_t) idx].scale - c) < 1.0e-4f) return;
    layers[(size_t) idx].scale = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setLayerOpacity (int idx, float o)
{
    if (idx < 0 || idx >= kNumLayers) return;
    const float c = juce::jlimit (0.10f, 1.00f, o);
    if (std::abs (layers[(size_t) idx].opacity - c) < 1.0e-4f) return;
    layers[(size_t) idx].opacity = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setLayerInvert (int idx, bool inv)
{
    if (idx < 0 || idx >= kNumLayers) return;
    if (layers[(size_t) idx].invertY == inv) return;
    layers[(size_t) idx].invertY = inv;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setWeaveSymmetry (bool b)
{
    if (weaveSymmetry == b) return;
    weaveSymmetry = b;
    for (int i = 0; i < kNumLayers; ++i)
        layers[(size_t) i].invertY = false;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSyncMode (SyncMode m)
{
    if (syncMode == m) return;
    syncMode = m;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setStrandCount (int count)
{
    const int c = juce::jlimit (2, 6, count);
    if (strandCount == c) return;
    strandCount = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSmoothness (float s)
{
    const float c = juce::jlimit (0.0f, 1.0f, s);
    if (std::abs (smoothness - c) < 1.0e-4f) return;
    smoothness = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setLineWidth (float w)
{
    const float c = juce::jlimit (1.0f, 4.0f, w);
    if (std::abs (lineWidth - c) < 1.0e-4f) return;
    lineWidth = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setScopeHeight (float h)
{
    const float c = juce::jlimit (0.25f, 1.50f, h);
    if (std::abs (scopeHeight - c) < 1.0e-4f) return;
    scopeHeight = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setScopeTimeMs (float ms)
{
    const float c = juce::jlimit (6.0f, 60.0f, ms);
    if (std::abs (scopeTimeMs - c) < 1.0e-3f) return;
    scopeTimeMs = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setGlowIntensity (float g)
{
    const float c = juce::jlimit (0.0f, 1.0f, g);
    if (std::abs (glowIntensity - c) < 1.0e-4f) return;
    glowIntensity = c;
    seamGlow = (c > 0.02f);
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setHistoryStyle (HistoryStyle s)
{
    if (historyStyle == s) return;
    historyStyle = s;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setHistoryShape (HistoryShape s)
{
    const bool wantSym = (s != HistoryShape::rawWave);
    const bool wantRms = (s == HistoryShape::symmetricRms);
    if (symmetric == wantSym && showRms == wantRms)
        return;
    symmetric = wantSym;
    showRms   = wantRms;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setPixelsPerSec (float pxPerSec)
{
    const float c = juce::jlimit (kMinPixelsPerSecond, kMaxPixelsPerSecond, pxPerSec);
    if (std::abs (pixelsPerSecond - c) < 1.0e-3f) return;
    pixelsPerSecond = c;
    updateSamplesPerColumn();
    resetAccumulator();
    clearPendingColumns();
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSymmetric (bool b)
{
    if (symmetric == b) return;
    symmetric = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setShowRms (bool b)
{
    if (showRms == b) return;
    showRms = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setFloorDb (float db)
{
    const float c = juce::jlimit (-90.0f, -30.0f, db);
    if (std::abs (floorDb - c) < 1.0e-3f) return;
    floorDb = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSeamStyle (SeamStyle s)
{
    if (seamStyle == s) return;
    seamStyle = s;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSplitRatio (float r)
{
    const float c = juce::jlimit (0.20f, 0.80f, r);
    if (std::abs (splitRatio - c) < 1.0e-4f) return;
    splitRatio = c;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setMirror (bool b)
{
    if (mirror == b) return;
    mirror = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSeamWidth (float px)
{
    const float c = juce::jlimit (12.0f, 72.0f, px);
    if (std::abs (seamWidth - c) < 1.0e-3f) return;
    seamWidth = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setLoomNeedleWidth (float px)
{
    const float c = juce::jlimit (0.5f, 8.0f, px);
    if (std::abs (loomNeedleWidth - c) < 1.0e-3f) return;
    loomNeedleWidth = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setSeamGlow (bool b)
{
    if (seamGlow == b) return;
    seamGlow = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setEdgeFade (bool b)
{
    if (edgeFade == b) return;
    edgeFade = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setShowGrid (bool b)
{
    if (showGrid == b) return;
    showGrid = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setAutoGain (bool b)
{
    if (autoGain == b) return;
    autoGain = b;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setGainDb (float db)
{
    const float c = juce::jlimit (-12.0f, 18.0f, db);
    if (std::abs (gainDb - c) < 1.0e-3f) return;
    gainDb = c;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    markVisualDirtyAndRequestFrame();
}

// ==========================================================
// Layout & Mouse Interaction
// ==========================================================

juce::Rectangle<int> WovenScopeModule::getCanvasBounds (juce::Rectangle<int> content) const
{
    return content;
}

juce::Rectangle<int> WovenScopeModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return getCanvasBounds (contentBounds);
}

WovenScopeModule::LayoutGeom WovenScopeModule::computeLayout (juce::Rectangle<int> canvas) const
{
    LayoutGeom g;
    g.canvas = canvas;
    if (canvas.getWidth() < 16 || canvas.getHeight() < 12)
        return g;

    const bool backdropBare = (PinkXP::isTransparentBackdrop() || PinkXP::isGreenScreenBackdrop())
                              && ! PinkXP::isChromaRevealed (*this);
    const int inset = backdropBare ? 1 : 2;
    g.inner = canvas.reduced (inset).toFloat();
    if (g.inner.getWidth() < 12.0f || g.inner.getHeight() < 8.0f)
        return g;

    // Unified full-canvas theme-exclusive stage: the refactored theme artwork spans 100%
    // of the canvas while the real WovenScope (scrolling history + draggable seam + braided
    // strands) anchors seamlessly along the lower ~42% acoustic horizon.
    if (isThemeExclusive() && g.inner.getHeight() >= 22.f)
    {
        g.stage = g.inner;
        const auto strip = juce::jlimit (14.f, g.inner.getHeight() * 0.56f,
                                         std::round (g.inner.getHeight() * 0.42f));
        g.inner = g.inner.removeFromBottom (strip);
    }

    // Integer-align splitX and midY in logical coordinates so history columns and seam needle never shimmer
    g.splitX = std::round (g.inner.getX() + g.inner.getWidth() * juce::jlimit (0.20f, 0.80f, splitRatio));
    g.midY   = std::round (g.inner.getCentreY());
    g.halfH  = juce::jmax (4.0f, g.inner.getHeight() * 0.45f);

    const float maxSeamHalf = juce::jmin (g.splitX - g.inner.getX(), g.inner.getRight() - g.splitX) * 0.65f;
    g.seamHalfW = (seamStyle == SeamStyle::smooth)
                      ? juce::jmin (seamWidth * 0.5f, juce::jmax (4.0f, maxSeamHalf))
                      : 0.0f;

    if (! mirror)
    {
        g.historyRect = { g.inner.getX(), g.inner.getY(),
                          juce::jmax (1.0f, g.splitX - g.inner.getX()), g.inner.getHeight() };
        g.scopeRect   = { g.splitX, g.inner.getY(),
                          juce::jmax (1.0f, g.inner.getRight() - g.splitX), g.inner.getHeight() };
    }
    else
    {
        g.scopeRect   = { g.inner.getX(), g.inner.getY(),
                          juce::jmax (1.0f, g.splitX - g.inner.getX()), g.inner.getHeight() };
        g.historyRect = { g.splitX, g.inner.getY(),
                          juce::jmax (1.0f, g.inner.getRight() - g.splitX), g.inner.getHeight() };
    }

    g.valid = true;
    return g;
}

bool WovenScopeModule::isOverSeam (juce::Point<int> pos) const
{
    if (isResizeEdgePoint (pos))
        return false;
    const auto canvas = getCanvasBounds (getContentBounds());
    if (! canvas.contains (pos) || getControlDrawerBounds().contains (pos))
        return false;
    const auto g = computeLayout (canvas);
    if (! g.valid)
        return false;
    return std::abs ((float) pos.x - g.splitX) <= 8.0f;
}

void WovenScopeModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = getCanvasBounds (contentBounds);
    if (glCanvasSizeChanged (canvas))
    {
        irDirty_ = true;
        steadySilentSnapshotPublished_ = false;
        if (wantsGlSnapshot())
            buildGlSnapshot();
    }
}

void WovenScopeModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    const bool over = ! isPanelChromePointerActive()
                   && ! (e.mods.isAltDown() && ! isLayoutLockedInHost())
                   && isOverSeam (e.getPosition());
    hoveringSeam = over;
    if (over)
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

void WovenScopeModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (hoveringSeam && ! draggingSeam)
    {
        hoveringSeam = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }
}

void WovenScopeModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

bool WovenScopeModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (! ModulePanel::toyAccepts (panelPos) || getControlDrawerBounds().contains (panelPos))
        return false;
    if (isOverSeam (panelPos))
        return false;
    return getCanvasBounds (getContentBounds()).contains (panelPos);
}

bool WovenScopeModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! toyAccepts (panelPos))
        return false;
    const auto geom = computeLayout (getCanvasBounds (getContentBounds()));
    if (! geom.valid)
        return false;

    const auto pf = panelPos.toFloat();
    const float top = geom.stage.isEmpty() ? geom.inner.getY() : geom.stage.getY();
    const auto history = geom.historyRect.withTop (top), scope = geom.scopeRect.withTop (top);
    if (! history.isEmpty() && history.contains (pf))
    {
        out.kind = 0;
        out.rect = history;
        out.pos  = pf;
        return true;
    }
    if (! scope.isEmpty() && scope.contains (pf))
    {
        out.kind = 1;
        out.rect = scope;
        out.pos  = pf;
        return true;
    }
    return false;
}

void WovenScopeModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto zr = hit.rect.toNearestInt();
    const int w = zr.getWidth();
    if (w < 8 || zr.getHeight() < 8)
        return;

    std::vector<float> topOrStrandY ((size_t) w, zr.getCentreY() * 1.0f);
    std::vector<float> botY;

    if (hit.kind == 0)
    {
        botY.assign ((size_t) w, (float) zr.getCentreY());
        if (! renderIR_.solidCols.empty())
        {
            for (const auto& sc : renderIR_.solidCols)
            {
                if (! sc.active)
                    continue;
                const int ix = juce::roundToInt (sc.x) - zr.getX();
                if (ix >= 0 && ix < w)
                {
                    topOrStrandY[(size_t) ix] = sc.topY;
                    botY[(size_t) ix]         = sc.botY;
                }
            }
        }
        else if (! renderIR_.bars.empty())
        {
            for (const auto& b : renderIR_.bars)
            {
                const int i0 = juce::jmax (0, (int) std::floor (b.x) - zr.getX());
                const int i1 = juce::jmin (w - 1, (int) std::ceil (b.x + b.w) - zr.getX());
                for (int ix = i0; ix <= i1; ++ix)
                {
                    topOrStrandY[(size_t) ix] = b.topY;
                    botY[(size_t) ix]         = b.botY;
                }
            }
        }
    }
    else
    {
        if (renderIR_.activeStrands > 0 && ! renderIR_.strands[0].pts.empty())
        {
            const auto& pts = renderIR_.strands[0].pts;
            const size_t np = pts.size();
            for (int ix = 0; ix < w; ++ix)
            {
                const float u = (w > 1) ? ((float) ix / (float) (w - 1)) : 0.0f;
                const float fi = u * (float) (np - 1);
                const size_t i0 = (size_t) juce::jlimit (0, (int) np - 1, (int) std::floor (fi));
                const size_t i1 = juce::jmin (np - 1, i0 + 1);
                const float f = fi - (float) i0;
                topOrStrandY[(size_t) ix] = pts[i0].y + (pts[i1].y - pts[i0].y) * f;
            }
        }
    }

    juce::Component::SafePointer<WovenScopeModule> safe (this);
    auto isSlowMo = [safe]() -> bool
    {
        return safe != nullptr && safe->hold.active;
    };
    ctx.addModuleActorCapped (
        makeWovenScopeToyActor (hit.pos, zr, hit.kind, topOrStrandY, botY, std::move (isSlowMo)), 6);
}

void WovenScopeModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);

    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()) || ! e.mods.isLeftButtonDown())
        return;

    const auto pos    = e.getPosition();
    const auto canvas = getCanvasBounds (getContentBounds());
    if (! canvas.contains (pos) || getControlDrawerBounds().contains (pos))
        return;

    if (isOverSeam (pos))
    {
        if (onWillChangeParamByUser)
            onWillChangeParamByUser (*this);
        draggingSeam = true;
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        return;
    }

    hold.press();
    clearPendingColumns();
    resetAccumulator();
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::mouseDrag (const juce::MouseEvent& e)
{
    if (isPanelChromePointerActive())
    {
        draggingSeam = false;
        ModulePanel::mouseDrag (e);
        return;
    }

    if (draggingSeam)
    {
        const auto canvas = getCanvasBounds (getContentBounds());
        const auto g = computeLayout (canvas);
        if (g.valid && g.inner.getWidth() > 16.0f)
        {
            const float ratio = ((float) e.getPosition().x - g.inner.getX()) / g.inner.getWidth();
            setSplitRatio (ratio);
            refreshControlPanel();
        }
        return;
    }

    ModulePanel::mouseDrag (e);
}

void WovenScopeModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);

    if (draggingSeam)
    {
        draggingSeam = false;
        hoveringSeam = isOverSeam (e.getPosition());
        if (hoveringSeam)
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        else
            ModulePanel::mouseMove (e);
        refreshControlPanel();
        if (onParamChangedByUser)
            onParamChangedByUser (*this);
        if (onParamGestureEnded)
            onParamGestureEnded (*this);
        return;
    }

    if (hold.active)
    {
        hold.release();
        markVisualDirtyAndRequestFrame();
    }
}

void WovenScopeModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! isResizeEdgePoint (e.getPosition())
        && ! getControlDrawerBounds().contains (e.getPosition())
        && isOverSeam (e.getPosition()))
    {
        draggingSeam = false;
        if (onWillChangeParamByUser)
            onWillChangeParamByUser (*this);
        setSplitRatio (0.50f);
        refreshControlPanel();
        if (onParamChangedByUser)
            onParamChangedByUser (*this);
        if (onParamGestureEnded)
            onParamGestureEnded (*this);
        return;
    }

    ModulePanel::mouseDoubleClick (e);
}

// ==========================================================
// Audio Frame Ingestion & Burst-Smoothed History Queue
// ==========================================================

void WovenScopeModule::updateSamplesPerColumn()
{
    const float sr = (float) juce::jmax (8000.0, cachedSampleRate);
    samplesPerColumn = juce::jmax (1.0f, sr / juce::jmax (1.0f, pixelsPerSecond));
    if (samplesUntilNextColumn <= 0.0f || samplesUntilNextColumn > samplesPerColumn)
        samplesUntilNextColumn = samplesPerColumn;
}

void WovenScopeModule::resetAccumulator()
{
    accMin   =  1.0f;
    accMax   = -1.0f;
    accSumSq =  0.0f;
    accCount =  0;
}

void WovenScopeModule::clearPendingColumns()
{
    pendingHead_  = 0;
    pendingCount_ = 0;
}

void WovenScopeModule::queueHistoryColumn (const HistoryColumn& col)
{
    if (pendingCount_ >= kPendingColCap)
    {
        pendingHead_ = (pendingHead_ + 1) % kPendingColCap;
        --pendingCount_;
    }
    pendingCols_[(size_t) ((pendingHead_ + pendingCount_) % kPendingColCap)] = col;
    ++pendingCount_;
}

int WovenScopeModule::drainPendingColumns (int maxColumns)
{
    if (maxColumns <= 0 || pendingCount_ <= 0)
        return 0;

    const int n = juce::jmin (maxColumns, pendingCount_);
    for (int i = 0; i < n; ++i)
    {
        historyCols[(size_t) historyWriteIdx] = pendingCols_[(size_t) pendingHead_];
        pendingHead_ = (pendingHead_ + 1) % kPendingColCap;
        --pendingCount_;

        historyWriteIdx = (historyWriteIdx + 1) % kHistoryCapacity;
        if (historyValidCols < kHistoryCapacity)
            ++historyValidCols;
        ++totalHistoryCols_;
    }
    return n;
}

int WovenScopeModule::columnBudgetForDt (float dtSec) const
{
    const float nominal = pixelsPerSecond * juce::jmax (0.0f, dtSec);
    int budget = juce::jmax (1, (int) std::ceil (nominal));
    if (pendingCount_ > 8)
        budget += juce::jmin (4, pendingCount_ / 8);
    return juce::jlimit (1, 32, budget);
}

void WovenScopeModule::pushHistorySample (float l, float r, float step)
{
    const float mono = 0.5f * (l + r);
    const float hi   = juce::jmax (mono, juce::jmax (l, r));
    const float lo   = juce::jmin (mono, juce::jmin (l, r));
    if (accCount == 0)
    {
        accMin = lo;
        accMax = hi;
    }
    else
    {
        if (lo < accMin) accMin = lo;
        if (hi > accMax) accMax = hi;
    }
    accSumSq += 0.5f * (l * l + r * r);
    ++accCount;

    samplesUntilNextColumn -= step;
    while (samplesUntilNextColumn <= 0.0f)
    {
        HistoryColumn col;
        if (accCount > 0)
        {
            col.minVal    = accMin;
            col.maxVal    = accMax;
            col.rms       = std::sqrt (accSumSq / (float) accCount);
            col.peakAbs   = juce::jmax (std::abs (accMin), std::abs (accMax));
            col.pitchNote = currentPitchNote;
            col.pitchConf = currentPitchConf;
        }
        queueHistoryColumn (col);
        resetAccumulator();
        samplesUntilNextColumn += samplesPerColumn;
    }
}

void WovenScopeModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this))
        return;
    processFrameSnapshot (frame);
}

y2k::osc::OscilloscopeSync& WovenScopeModule::ensureLiveSync()
{
    if (liveSync_ == nullptr)
    {
        liveSync_ = std::make_unique<y2k::osc::OscilloscopeSync>();
        liveSync_->prepare (cachedSampleRate);
    }
    return *liveSync_;
}

void WovenScopeModule::processFrameSnapshot (const AnalyserHub::FrameSnapshot& frame)
{
    if (! frame.has (AnalyserHub::Kind::Oscilloscope))
        return;

    float dtSec = std::isfinite (frame.dtSec) ? juce::jlimit (.001f, .1f, frame.dtSec) : 1.f / 60.f;

    const double srNow = hub.getSampleRate();
    if (srNow > 0.0 && std::abs (srNow - cachedSampleRate) > 0.5)
    {
        cachedSampleRate = srNow;
        if (liveSync_ != nullptr)
            liveSync_->prepare (cachedSampleRate);
        if (anyBandLayerActive())
            ensureBandRingBuffers();
        else
        {
            bandSplitter.prepare (cachedSampleRate);
            splitterSampleRate = cachedSampleRate;
        }
        updateSamplesPerColumn();
        resetAccumulator();
        clearPendingColumns();
        steadySilentSnapshotPublished_ = false;
    }

    if (frame.has (AnalyserHub::Kind::Spectrum))
    {
        currentPitchNote = frame.pitch.noteNumber;
        currentPitchConf = frame.pitch.confidence;
    }

    const int winLen = (int) frame.oscL.size();
    if (winLen <= 0 || (int) frame.oscR.size() < winLen)
        return;

    const std::uint64_t total = frame.oscTotalSamples;

    if (hold.active)
    {
        lastOscTotal  = total;
        oscTotalValid = true;
        return;
    }

    int fresh = 0;
    std::uint64_t elapsedSamples = 0;
    if (! oscTotalValid || total < lastOscTotal)
    {
        lastOscTotal  = total;
        oscTotalValid = true;
        fresh = 0;
    }
    else
    {
        elapsedSamples = total - lastOscTotal;
        lastOscTotal = total;
        fresh = (int) std::min<std::uint64_t> (elapsedSamples, (std::uint64_t) winLen);
    }

    if (isThemeExclusive() && fresh > 0)
        dtSec = motionDt_ = juce::jlimit (.001f, .1f, (float) (elapsedSamples / cachedSampleRate));

    float framePeak = 0.0f;
    if (fresh > 0)
    {
        const int startIdx = winLen - fresh;
        const float step = y2k::history::sampleStep (elapsedSamples, fresh, cachedSampleRate);
        const bool needSync = (syncMode == SyncMode::pitch)
                              || layers[0].mode == LayerMode::cycle
                              || layers[1].mode == LayerMode::cycle
                              || layers[2].mode == LayerMode::cycle;
        const bool needBand = anyBandLayerActive();

        if (needSync || needBand)
        {
            sanitizedL_.resize ((size_t) fresh);
            sanitizedR_.resize ((size_t) fresh);
        }

        const std::uint64_t writeStart = rawWriteTotal;
        for (int k = 0; k < fresh; ++k)
        {
            const float l = sanitize (frame.oscL[(size_t) (startIdx + k)]);
            const float r = sanitize (frame.oscR[(size_t) (startIdx + k)]);
            if (needSync || needBand)
            {
                sanitizedL_[(size_t) k] = l;
                sanitizedR_[(size_t) k] = r;
            }

            const size_t pos = (size_t) (rawWriteTotal & (std::uint64_t) kRawRingMask);
            rawRingL[pos] = l;
            rawRingR[pos] = r;
            ++rawWriteTotal;

            const float pk = juce::jmax (std::abs (l), std::abs (r));
            if (pk > framePeak)
                framePeak = pk;

            pushHistorySample (l, r, step);
        }

        // Multi-band RMS, punchy beat transients, and independent L/R stereo energy
        // driving the unified Theme Exclusive stage directly from real audio.
        if (isThemeExclusive())
        {
            const auto pole = [this] (double hz)
            { return (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * hz / cachedSampleRate)); };
            const float lo = pole (170.0), hi = pole (2400.0);
            std::array<float, 3> power {};
            float pwrL = 0.0f, pwrR = 0.0f, pwrSide = 0.0f;
            for (int j = 0; j < fresh; ++j)
            {
                const auto index = (size_t) ((writeStart + (std::uint64_t) j) & kRawRingMask);
                const float xL = rawRingL[index];
                const float xR = rawRingR[index];
                pwrL    += xL * xL;
                pwrR    += xR * xR;
                const float sd = 0.5f * (xL - xR);
                pwrSide += sd * sd;

                for (size_t ch = 0; ch < 2; ++ch)
                {
                    const float x = ch ? xR : xL;
                    auto& l = poleLow_[ch];
                    auto& m = poleMid_[ch];
                    l += lo * (x - l);
                    m += hi * (x - m);
                    power[0] += l * l;
                    power[1] += (m - l) * (m - l);
                    power[2] += (x - m) * (x - m);
                }
            }
            const float gain = framePeak < juce::Decibels::decibelsToGain (floorDb) ? 0.0f : computeEffectiveGain();
            constexpr float scale[3] { 3.2f, 4.4f, 7.6f };
            const float invFresh = 1.0f / (float) juce::jmax (1, fresh);
            for (size_t j = 0; j < 3; ++j)
            {
                const float target = clamp01 (gain * scale[j] * std::sqrt (power[j] * (0.5f * invFresh)));
                auto& smoothV = motionEnv_[j];
                smoothV += (target - smoothV) * (1.0f - std::exp (-dtSec / (target > smoothV ? 0.036f : 0.19f)));

                auto& fastV = motionFast_[j];
                fastV += (target - fastV) * (1.0f - std::exp (-dtSec / (target > fastV ? 0.010f : 0.085f)));

                auto& slowV = motionSlow_[j];
                slowV += (target - slowV) * (1.0f - std::exp (-dtSec / (target > slowV ? 0.24f : 0.32f)));

                const float onset = clamp01 ((fastV - slowV * 0.72f) * 2.8f);
                auto& hitV = motionHit_[j];
                hitV += (onset - hitV) * (1.0f - std::exp (-dtSec / (onset > hitV ? 0.012f : 0.11f)));
            }

            const float tgtL = clamp01 (gain * 2.8f * std::sqrt (pwrL * invFresh));
            const float tgtR = clamp01 (gain * 2.8f * std::sqrt (pwrR * invFresh));
            const float tgtS = clamp01 (gain * 3.6f * std::sqrt (pwrSide * invFresh));
            motionStereo_[0] += (tgtL - motionStereo_[0]) * (1.0f - std::exp (-dtSec / (tgtL > motionStereo_[0] ? 0.025f : 0.16f)));
            motionStereo_[1] += (tgtR - motionStereo_[1]) * (1.0f - std::exp (-dtSec / (tgtR > motionStereo_[1] ? 0.025f : 0.16f)));
            motionStereoWidth_ += (tgtS - motionStereoWidth_) * (1.0f - std::exp (-dtSec / 0.12f));

            const float drive = juce::jmax (motionEnv_[0], juce::jmax (motionEnv_[1], motionEnv_[2]));
            const float actTarget = clamp01 (drive * 4.5f);
            motionActivity_ += (actTarget - motionActivity_) * (1.0f - std::exp (-dtSec / (actTarget > motionActivity_ ? 0.04f : 0.35f)));
            motionTime_ += dtSec * motionActivity_ * (0.62f + 0.85f * motionEnv_[0] + 1.15f * motionHit_[0]);
        }

        const bool settledZeroDsp = (framePeak == 0.0f)
                                 && (silentSamplesRun_ >= (std::uint64_t) kRawRingSize);
        if (needSync && ! settledZeroDsp)
            ensureLiveSync().pushStereo (sanitizedL_.data(), sanitizedR_.data(), fresh, true);

        if (needBand)
        {
            ensureBandRingBuffers();
            if (settledZeroDsp)
            {
                for (int k = 0; k < fresh; ++k)
                {
                    const size_t pos = (size_t) ((writeStart + (std::uint64_t) k) & (std::uint64_t) kRawRingMask);
                    bandLowRing_[pos]  = 0.0f;
                    bandMidRing_[pos]  = 0.0f;
                    bandHighRing_[pos] = 0.0f;
                }
            }
            else
            {
                bandLowL.resize ((size_t) fresh);  bandLowR.resize ((size_t) fresh);
                bandMidL.resize ((size_t) fresh);  bandMidR.resize ((size_t) fresh);
                bandHighL.resize ((size_t) fresh); bandHighR.resize ((size_t) fresh);
                bandSplitter.split (sanitizedL_.data(), sanitizedR_.data(), fresh,
                                    bandLowL.data(), bandLowR.data(),
                                    bandMidL.data(), bandMidR.data(),
                                    bandHighL.data(), bandHighR.data());
                for (int k = 0; k < fresh; ++k)
                {
                    const size_t pos = (size_t) ((writeStart + (std::uint64_t) k) & (std::uint64_t) kRawRingMask);
                    bandLowRing_[pos]  = 0.5f * (bandLowL[(size_t) k]  + bandLowR[(size_t) k]);
                    bandMidRing_[pos]  = 0.5f * (bandMidL[(size_t) k]  + bandMidR[(size_t) k]);
                    bandHighRing_[pos] = 0.5f * (bandHighL[(size_t) k] + bandHighR[(size_t) k]);
                }
            }
            bandWriteTotal_ = rawWriteTotal;
        }
    }

    // Drain burst-buffered history columns evenly across frames (prevents choppy jumps)
    drainPendingColumns (columnBudgetForDt (dtSec));

    // Update smooth auto-gain & instantaneous seam envelope
    const float attackAlpha  = 1.0f - std::exp (-dtSec / 0.035f);
    const float releaseAlpha = 1.0f - std::exp (-dtSec / 1.10f);
    const float envAlpha     = (framePeak > autoGainEnv) ? attackAlpha : releaseAlpha;
    autoGainEnv += (framePeak - autoGainEnv) * envAlpha;

    const float seamAttack  = 1.0f - std::exp (-dtSec / 0.025f);
    const float seamRelease = 1.0f - std::exp (-dtSec / 0.16f);
    instantEnv += (framePeak - instantEnv) * (framePeak > instantEnv ? seamAttack : seamRelease);

    const float floorLin = juce::Decibels::decibelsToGain (floorDb);
    if (framePeak < floorLin * 1.25f)
    {
        silenceTimerSec = juce::jmin (10.0f, silenceTimerSec + dtSec);
        silentSamplesRun_ = std::min<std::uint64_t> ((std::uint64_t) kRawRingSize * 2u,
                                                     silentSamplesRun_ + (std::uint64_t) juce::jmax (0, fresh));
    }
    else
    {
        silenceTimerSec = 0.0f;
        silentSamplesRun_ = 0;
        silentPitchTrailRun_ = 0;
        steadySilentSnapshotPublished_ = false;
    }

    // Record pitch-locked trail frame when Pitch sync + any Trail layer is active
    const bool anyTrail = (layers[0].mode == LayerMode::trail
                        || layers[1].mode == LayerMode::trail
                        || layers[2].mode == LayerMode::trail);
    const bool skipSilentPitchTrail = (framePeak == 0.0f)
                                   && (silentSamplesRun_ >= (std::uint64_t) kRawRingSize)
                                   && (silentPitchTrailRun_ >= kPitchTrailCapacity);
    if (syncMode == SyncMode::pitch && anyTrail && liveSync_ != nullptr && liveSync_->totalSamples() >= 128
        && ! skipSilentPitchTrail)
    {
        const int baseWin = juce::jlimit (192, 4096,
                                          (int) std::round (cachedSampleRate * (double) (scopeTimeMs * 0.001f)));
        const auto tr = liveSync_->extractTrace (true, false, baseWin, 0.0, syncBufL, syncBufR);
        auto& slot = pitchTrailRing[(size_t) pitchTrailWriteIdx];
        const int guard = y2k::osc::OscilloscopeSync::kGuardSamples;
        const int usable = juce::jmax (0, (int) syncBufL.size() - guard * 2);
        slot.left.resize ((size_t) usable);
        slot.right.resize ((size_t) usable);
        slot.mono.resize ((size_t) usable);
        for (int i = 0; i < usable; ++i)
        {
            const float l = syncBufL[(size_t) (i + guard)];
            const float r = syncBufR[(size_t) (i + guard)];
            slot.left[(size_t) i]  = l;
            slot.right[(size_t) i] = r;
            slot.mono[(size_t) i]  = 0.5f * (l + r);
        }
        slot.spanSamples = tr.exactSpanSamples;
        pitchTrailWriteIdx = (pitchTrailWriteIdx + 1) % kPitchTrailCapacity;
        if (pitchTrailCount < kPitchTrailCapacity)
            ++pitchTrailCount;
        if (framePeak == 0.0f && silentSamplesRun_ >= (std::uint64_t) kRawRingSize)
            ++silentPitchTrailRun_;
    }

    // Steady-state silence fast path: once the entire raw ring is zero, no active history columns remain,
    // no pending columns are queued, and transparent-mode fade has settled, the output pixels are invariant.
    const bool fading = renderIR_.transparentBg || (isThemeExclusive() && renderIR_.greenScreenBg);
    const bool fadeSettled = ! fading || silenceTimerSec >= 3.05f;
    const bool exclusiveSettled = ! isThemeExclusive()
                               || (motionActivity_ < 1.0e-3f && motionHit_[0] < 1.0e-3f && motionEnv_[0] < 1.0e-3f);
    const bool steadySilent = (framePeak < floorLin * 1.25f)
                           && (silentSamplesRun_ >= (std::uint64_t) kRawRingSize)
                           && (! hadActiveHistoryCols_)
                           && (pendingCount_ == 0)
                           && (instantEnv < 1.0e-4f)
                           && exclusiveSettled
                           && fadeSettled
                           && (! hoveringSeam && ! draggingSeam);
    if (steadySilent && steadySilentSnapshotPublished_ && ! irDirty_)
        return;

    irDirty_ = true;
    if (wantsGlSnapshot())
        buildGlSnapshot();
    if (steadySilent && ! hadActiveHistoryCols_)
        steadySilentSnapshotPublished_ = true;
    if (! requestGlFrameOnly())
        repaintFrameContent();
}

// ==========================================================
// Studio Colormap LUTs & Colour Resolution
// ==========================================================

float WovenScopeModule::computeEffectiveGain() const noexcept
{
    const float manualLin = juce::Decibels::decibelsToGain (gainDb);
    if (! autoGain)
        return manualLin;

    const float targetPeak = 0.72f;
    const float refPeak    = juce::jmax (autoGainEnv, 0.045f);
    const float autoFactor = juce::jlimit (0.35f, 7.5f, targetPeak / refPeak);
    return manualLin * autoFactor;
}

float WovenScopeModule::softShape (float v) noexcept
{
    constexpr float kDrive = 1.15f;
    constexpr float kInvNorm = 1.0f / 0.817754078f; // 1 / tanh(1.15)
    return std::tanh (v * kDrive) * kInvNorm;
}

std::uint64_t WovenScopeModule::computeThemeColourKey() const noexcept
{
    auto mix = [] (std::uint64_t h, std::uint64_t v) noexcept -> std::uint64_t
    {
        h ^= v;
        h *= 1099511628211ull;
        return h;
    };
    std::uint64_t h = 14695981039346656037ull;
    h = mix (h, (std::uint64_t) PinkXP::getAppearanceGeneration());
    h = mix (h, (std::uint64_t) PinkXP::content.getARGB());
    h = mix (h, (std::uint64_t) PinkXP::sel.getARGB());
    h = mix (h, (std::uint64_t) PinkXP::chartAnchor.getARGB());
    h = mix (h, (std::uint64_t) PinkXP::accent2.getARGB());
    h = mix (h, (std::uint64_t) PinkXP::chartRamp[3].getARGB());
    h = mix (h, (std::uint64_t) PinkXP::chartRamp[6].getARGB());
    return h;
}

juce::Colour WovenScopeModule::resolveStudioBgColour() const noexcept
{
    switch (colorMap)
    {
        case ColorMap::miniMeter: return juce::Colour (0xff070410);
        case ColorMap::heat:      return juce::Colour (0xff09040a);
        case ColorMap::magma:     return juce::Colour (0xff06050c);
        case ColorMap::inferno:   return juce::Colour (0xff06040b);
        case ColorMap::plasma:    return juce::Colour (0xff080614);
        case ColorMap::ice:       return juce::Colour (0xff040914);
        case ColorMap::viridis:   return juce::Colour (0xff060b12);
        case ColorMap::rainbow:
        case ColorMap::mono:      return juce::Colour (0xff08090c);
        case ColorMap::theme:
        case ColorMap::dualAccent:
        case ColorMap::pitch:
        default:                  return PinkXP::content;
    }
}

juce::Colour WovenScopeModule::resolveContourColour (bool darkCanvas) const noexcept
{
    if (colorMap == ColorMap::pitch)
        return y2k::palette::contourColourFor (y2k::palette::PaletteId::theme, darkCanvas);
    return y2k::palette::contourColourFor (wovenColorMapToPaletteId (colorMap), darkCanvas);
}

void WovenScopeModule::ensurePaletteLuts() const
{
    const auto themeKey = computeThemeColourKey();
    const bool themeDependent = (colorMap == ColorMap::theme
                              || colorMap == ColorMap::dualAccent
                              || colorMap == ColorMap::pitch);
    if (lutValid_
        && lutColorMap_ == colorMap
        && (! themeDependent || lutThemeKey_ == themeKey))
        return;

    const bool lightThemeCanvas = (PinkXP::content.getPerceivedBrightness() > 0.55f);
    const bool useLightLut      = lightThemeCanvas && ! usesStudioDarkCanvas();
    const auto pid              = (colorMap == ColorMap::pitch)
                                      ? y2k::palette::PaletteId::theme
                                      : wovenColorMapToPaletteId (colorMap);
    paletteLut_ = y2k::palette::getPaletteLut (pid, useLightLut);

    // Pre-bake Light-Theme history ridge contour LUT (indexed by shapedE in [0, 1]) so
    // resolveHistoryColours() is an O(1) lookup instead of per-column WCAG binary search.
    if (useLightLut)
    {
        for (int i = 0; i < kPaletteLutSize; ++i)
        {
            const float se    = (float) i / (float) (kPaletteLutSize - 1);
            const float tPeak = 0.60f + 0.38f * se;
            const int   pIdx  = juce::jlimit (0, kPaletteLutSize - 1,
                                              juce::roundToInt (tPeak * (float) (kPaletteLutSize - 1)));
            lightContourLut_[(size_t) i] =
                PinkXP::Craft::readableAccentOn (paletteLut_[(size_t) pIdx], PinkXP::content, 3.2f + 0.8f * se);
        }
    }

    // OKLCH theme-harmonious pitch LUT (exact same C1..C7 philosophy as WaveformModule)
    if (colorMap == ColorMap::pitch)
    {
        pitchLutDark_ = ! lightThemeCanvas;
        const bool dualAccent = PinkXP::Craft::hasDistinctAccent2();
        const auto secCol     = y2k::palette::meterSecondaryOn (PinkXP::content, false, PinkXP::accent2,
                                                                pitchLutDark_ ? 2.8f : 2.1f);
        const auto neutral    = PinkXP::sampleChartRamp (pitchLutDark_ ? 0.58f : 0.42f);

        for (int it = 0; it < kPitchLutSteps; ++it)
        {
            const float t     = (float) it / (float) (kPitchLutSteps - 1);
            const float rampT = pitchLutDark_ ? (0.42f + 0.58f * t) : (0.16f + 0.56f * t);
            juce::Colour rampCol = PinkXP::sampleChartRamp (rampT);

            if (dualAccent && t > 0.50f)
            {
                const float u  = clamp01 ((t - 0.50f) / 0.50f);
                const float sm = u * u * (3.0f - 2.0f * u);
                rampCol = PinkXP::Craft::interpolateVivid (rampCol, secCol, sm * 0.90f);
            }

            for (int iw = 0; iw < kPitchConfSteps; ++iw)
            {
                const float w = (float) iw / (float) (kPitchConfSteps - 1);
                pitchLut_[(size_t) it][(size_t) iw] =
                    PinkXP::Craft::interpolateVivid (neutral, rampCol, 0.45f + 0.55f * w);
            }
        }
    }

    lutColorMap_ = colorMap;
    lutThemeKey_ = themeKey;
    lutValid_    = true;
}

juce::Colour WovenScopeModule::samplePalette (float t) const noexcept
{
    const int idx = juce::jlimit (0, kPaletteLutSize - 1,
                                  juce::roundToInt (clamp01 (t) * (float) (kPaletteLutSize - 1)));
    return paletteLut_[(size_t) idx];
}

juce::Colour WovenScopeModule::samplePitchPalette (float noteNumber, float confidence, float energy01) const noexcept
{
    const float t = clamp01 ((noteNumber - kPitchLowNote) / (kPitchHighNote - kPitchLowNote));
    const float w = clamp01 ((confidence - 0.05f) / 0.40f);
    const int it  = juce::jlimit (0, kPitchLutSteps - 1,
                                  juce::roundToInt (t * (float) (kPitchLutSteps - 1)));
    const int iw  = juce::jlimit (0, kPitchConfSteps - 1,
                                  juce::roundToInt (w * (float) (kPitchConfSteps - 1)));
    juce::Colour c = pitchLut_[(size_t) it][(size_t) iw];

    const float e = clamp01 (energy01);
    if (pitchLutDark_)
    {
        c = c.withMultipliedBrightness (0.90f + 0.16f * e);
        const float minBr = 0.58f + 0.14f * e;
        if (c.getBrightness() < minBr)
            c = c.withBrightness (minBr);
        if (e > 0.72f)
            c = c.interpolatedWith (PinkXP::Craft::adaptiveNeonCore (c, 0.36f), (e - 0.72f) / 0.28f);
    }
    else
    {
        // Keep light-theme pitch colours crisp and jewel-toned without muddying;
        // quantize contrast target to 4 tiers so readableAccentOn hits its thread_local cache.
        const float qContrast = 2.0f + 0.25f * (float) juce::roundToInt (e * 3.0f);
        c = PinkXP::Craft::readableAccentOn (c, PinkXP::content, qContrast);
    }
    return c.withAlpha (1.0f);
}

void WovenScopeModule::updateFrameColourCache (FrameColourCache& cache) const
{
    ensurePaletteLuts();

    const bool forceDual = (colorMap == ColorMap::dualAccent);
    cache.studioDark = usesStudioDarkCanvas();
    cache.darkCanvas = cache.studioDark || (PinkXP::content.getPerceivedBrightness() <= 0.55f);
    cache.dualAccent = forceDual || PinkXP::Craft::hasDistinctAccent2();
    cache.contourCol = resolveContourColour (cache.darkCanvas);

    if (cache.studioDark)
    {
        cache.baseAccentCol = samplePalette (0.76f);
        cache.secondaryCol  = samplePalette (0.96f);
        cache.gridMajorCol  = samplePalette (0.64f);
        cache.gridMinorCol  = samplePalette (0.44f);
    }
    else
    {
        cache.baseAccentCol = forceDual
                                  ? y2k::palette::meterPrimaryOn (PinkXP::content, cache.darkCanvas ? 2.8f : 2.2f)
                                  : samplePalette (cache.darkCanvas ? 0.74f : 0.68f);
        cache.secondaryCol  = y2k::palette::meterSecondaryOn (PinkXP::content, forceDual,
                                                              samplePalette (0.92f),
                                                              cache.darkCanvas ? 2.8f : 2.2f);
        cache.gridMajorCol  = PinkXP::pink400;
        cache.gridMinorCol  = PinkXP::pink300;
    }
}

void WovenScopeModule::resolveHistoryColours (const FrameColourCache& cache, float energy01,
                                              float pitchNote, float pitchConf,
                                              juce::Colour& outBase, juce::Colour& outPeak,
                                              juce::Colour& outContour, juce::Colour& outCore) const
{
    const float e = clamp01 (energy01);
    const float shapedE = std::pow (e, 0.68f);

    if (colorMap == ColorMap::pitch)
    {
        const auto midCol = samplePitchPalette (pitchNote, pitchConf, e * 0.6f);
        outPeak = samplePitchPalette (pitchNote, pitchConf, e);
        if (cache.darkCanvas)
        {
            outBase    = midCol.interpolatedWith (PinkXP::content, 0.42f).withAlpha (1.0f);
            outContour = PinkXP::Craft::adaptiveNeonCore (outPeak, 0.46f);
            outCore    = PinkXP::Craft::adaptiveNeonCore (outPeak, 0.34f);
        }
        else
        {
            outBase    = midCol.interpolatedWith (PinkXP::content, 0.46f).withAlpha (1.0f);
            outContour = PinkXP::Craft::readableAccentOn (outPeak, PinkXP::content, 3.3f);
            outCore    = outPeak.interpolatedWith (cache.contourCol, 0.35f);
        }
        return;
    }

    if (cache.darkCanvas)
    {
        const float tBase = 0.24f + 0.16f * shapedE;
        const float tPeak = 0.50f + 0.50f * shapedE;
        outBase    = samplePalette (tBase);
        outPeak    = samplePalette (tPeak);
        outContour = outPeak.interpolatedWith (cache.contourCol, 0.54f + 0.36f * shapedE);
        outCore    = samplePalette (clamp01 (tPeak + 0.16f)).interpolatedWith (cache.contourCol, 0.35f);
    }
    else
    {
        // Light Theme canvas: clean airy pastel near zero-line -> vivid jewel saturation at peaks
        const float tBase = 0.14f + 0.14f * shapedE;
        const float tPeak = 0.60f + 0.38f * shapedE;
        outBase    = samplePalette (tBase);
        outPeak    = samplePalette (tPeak);
        const int cIdx = juce::jlimit (0, kPaletteLutSize - 1,
                                       juce::roundToInt (shapedE * (float) (kPaletteLutSize - 1)));
        outContour = lightContourLut_[(size_t) cIdx];
        outCore    = outPeak.interpolatedWith (cache.contourCol, 0.32f);
    }
}

WovenScopeModule::StrandPaletteSpec WovenScopeModule::resolveTrailStrandPalette (
    const FrameColourCache& cache, int layerIdx, float ageNorm, bool isLead,
    float pitchNote, float pitchConf) const
{
    StrandPaletteSpec spec;
    const float age = clamp01 (ageNorm);

    if (colorMap == ColorMap::pitch)
    {
        const float noteShift = (layerIdx == 1) ? 7.0f : (layerIdx == 2 ? -5.0f : 0.0f);
        const auto pLow  = samplePitchPalette (pitchNote + noteShift, pitchConf, 0.25f * (1.0f - age));
        const auto pHigh = samplePitchPalette (pitchNote + noteShift, pitchConf, 0.65f + 0.35f * (1.0f - age));
        spec.lowCol  = pLow;
        spec.highCol = pHigh;
        spec.glowCol = pHigh;
        spec.coreCol = cache.darkCanvas
                           ? PinkXP::Craft::adaptiveNeonCore (pHigh, 0.52f)
                           : PinkXP::Craft::readableAccentOn (pHigh, PinkXP::content, 3.4f);
        spec.coreAlpha = isLead ? (layerIdx == 0 ? 0.78f : 0.42f) : (0.18f * (1.0f - age));
        return spec;
    }

    // Layer offset gives twin Trail layers subtle chromatic braiding depth
    const float layerBias = (layerIdx == 1) ? -0.10f : (layerIdx == 2 ? 0.08f : 0.0f);
    const float tLow  = clamp01 ((cache.darkCanvas ? 0.56f : 0.46f) - 0.28f * age + layerBias);
    const float tHigh = clamp01 ((cache.darkCanvas ? 0.96f : 0.92f) - 0.30f * age + layerBias * 0.5f);

    spec.lowCol  = samplePalette (tLow);
    spec.highCol = samplePalette (tHigh);

    // On Dual Accent mode (or dual-accent Theme), give layer 2 a vivid secondary accent weave contrast
    if ((colorMap == ColorMap::theme || colorMap == ColorMap::dualAccent) && cache.dualAccent && layerIdx == 1)
    {
        const float mixLo = (colorMap == ColorMap::dualAccent) ? 0.68f : 0.48f;
        const float mixHi = (colorMap == ColorMap::dualAccent) ? 0.90f : 0.72f;
        spec.lowCol  = PinkXP::Craft::interpolateVivid (spec.lowCol,  cache.secondaryCol, mixLo);
        spec.highCol = PinkXP::Craft::interpolateVivid (spec.highCol, cache.secondaryCol, mixHi);
    }

    spec.glowCol = spec.highCol;
    if (cache.darkCanvas)
    {
        spec.coreCol = isLead
                           ? spec.highCol.interpolatedWith (cache.contourCol, 0.68f)
                           : PinkXP::Craft::adaptiveNeonCore (spec.highCol, 0.42f);
        spec.coreAlpha = isLead ? (layerIdx == 0 ? 0.84f : 0.44f) : (0.20f * (1.0f - age));
    }
    else
    {
        // Light theme: crisp saturated jewel core filament rather than white-on-white
        spec.coreCol   = PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 3.2f);
        spec.coreAlpha = isLead ? (layerIdx == 0 ? 0.58f : 0.30f) : 0.0f;
    }
    return spec;
}

WovenScopeModule::StrandPaletteSpec WovenScopeModule::resolveBandStrandPalette (
    const FrameColourCache& cache, int bandIdx, float pitchNote, float pitchConf) const
{
    StrandPaletteSpec spec;
    // bandIdx: 0 = Low (Bass foundation), 1 = Mid (Hero body), 2 = High (Air filament)
    if (colorMap == ColorMap::pitch)
    {
        const float shift = (bandIdx == 0) ? -12.0f : (bandIdx == 2 ? 12.0f : 0.0f);
        spec.lowCol    = samplePitchPalette (pitchNote + shift, pitchConf, bandIdx == 0 ? 0.20f : 0.45f);
        spec.highCol   = samplePitchPalette (pitchNote + shift, pitchConf, bandIdx == 2 ? 1.00f : 0.75f);
        spec.glowCol   = spec.highCol;
        spec.coreCol   = cache.darkCanvas
                             ? PinkXP::Craft::adaptiveNeonCore (spec.highCol, 0.54f)
                             : PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 3.4f);
        spec.coreAlpha = (bandIdx == 2) ? 0.82f : (bandIdx == 1 ? 0.54f : 0.22f);
        return spec;
    }

    if (bandIdx == 0)
    {
        // Low / Bass: rich deep lower-mid anchor
        spec.lowCol    = samplePalette (cache.darkCanvas ? 0.30f : 0.34f);
        spec.highCol   = samplePalette (cache.darkCanvas ? 0.58f : 0.62f);
        spec.glowCol   = spec.highCol;
        spec.coreCol   = cache.darkCanvas
                             ? PinkXP::Craft::adaptiveNeonCore (spec.highCol, 0.30f)
                             : PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 2.8f);
        spec.coreAlpha = cache.darkCanvas ? 0.26f : 0.20f;
    }
    else if (bandIdx == 1)
    {
        // Mid: vibrant primary heart of the palette
        spec.lowCol    = samplePalette (cache.darkCanvas ? 0.56f : 0.52f);
        spec.highCol   = samplePalette (cache.darkCanvas ? 0.84f : 0.82f);
        spec.glowCol   = spec.highCol;
        spec.coreCol   = cache.darkCanvas
                             ? spec.highCol.interpolatedWith (cache.contourCol, 0.45f)
                             : PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 3.2f);
        spec.coreAlpha = cache.darkCanvas ? 0.62f : 0.44f;
    }
    else
    {
        // High: shimmering luminous peak / secondary filament
        spec.lowCol    = samplePalette (cache.darkCanvas ? 0.78f : 0.74f);
        spec.highCol   = ((colorMap == ColorMap::theme || colorMap == ColorMap::dualAccent) && cache.dualAccent)
                             ? cache.secondaryCol
                             : samplePalette (1.00f);
        spec.glowCol   = spec.highCol;
        spec.coreCol   = cache.darkCanvas
                             ? cache.contourCol
                             : PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 3.4f);
        spec.coreAlpha = cache.darkCanvas ? 0.88f : 0.60f;
    }
    return spec;
}

WovenScopeModule::StrandPaletteSpec WovenScopeModule::resolveStereoStrandPalette (
    const FrameColourCache& cache, bool isRight, bool isEcho,
    float pitchNote, float pitchConf) const
{
    StrandPaletteSpec spec;
    if (colorMap == ColorMap::pitch)
    {
        const float shift = isRight ? 9.0f : -6.0f;
        spec.lowCol    = samplePitchPalette (pitchNote + shift, pitchConf, isEcho ? 0.22f : 0.42f);
        spec.highCol   = samplePitchPalette (pitchNote + shift, pitchConf, isEcho ? 0.62f : 0.96f);
        spec.glowCol   = spec.highCol;
        spec.coreCol   = cache.darkCanvas
                             ? PinkXP::Craft::adaptiveNeonCore (spec.highCol, 0.50f)
                             : PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 3.3f);
        spec.coreAlpha = isEcho ? 0.0f : (cache.darkCanvas ? 0.74f : 0.48f);
        return spec;
    }

    if ((colorMap == ColorMap::theme || colorMap == ColorMap::dualAccent) && cache.dualAccent)
    {
        // Dual-accent mode / Dual-accent Theme: Left = primary jewel pole, Right = secondary accent pole
        if (! isRight)
        {
            spec.lowCol  = (colorMap == ColorMap::dualAccent)
                               ? cache.baseAccentCol.interpolatedWith (PinkXP::content, 0.25f)
                               : samplePalette (cache.darkCanvas ? 0.42f : 0.36f);
            spec.highCol = (colorMap == ColorMap::dualAccent)
                               ? cache.baseAccentCol
                               : samplePalette (cache.darkCanvas ? 0.76f : 0.72f);
        }
        else
        {
            spec.lowCol  = PinkXP::Craft::interpolateVivid (samplePalette (0.58f), cache.secondaryCol,
                                                            (colorMap == ColorMap::dualAccent) ? 0.75f : 0.58f);
            spec.highCol = cache.darkCanvas
                               ? PinkXP::Craft::adaptiveNeonCore (cache.secondaryCol, 0.26f)
                               : cache.secondaryCol;
        }
    }
    else if (! isRight)
    {
        // Pole A (Left): cooler/deeper vibrant band
        spec.lowCol  = samplePalette (cache.darkCanvas ? 0.34f : 0.36f);
        spec.highCol = samplePalette (cache.darkCanvas ? 0.70f : 0.70f);
    }
    else
    {
        // Pole B (Right): warmer/brighter peak band
        spec.lowCol  = samplePalette (cache.darkCanvas ? 0.66f : 0.64f);
        spec.highCol = samplePalette (cache.darkCanvas ? 0.98f : 0.96f);
    }

    spec.glowCol = spec.highCol;
    if (cache.darkCanvas)
    {
        spec.coreCol   = isRight ? cache.contourCol : spec.highCol.interpolatedWith (cache.contourCol, 0.52f);
        spec.coreAlpha = isEcho ? 0.0f : (isRight ? 0.80f : 0.64f);
    }
    else
    {
        spec.coreCol   = PinkXP::Craft::readableAccentOn (spec.highCol, PinkXP::content, 3.2f);
        spec.coreAlpha = isEcho ? 0.0f : 0.48f;
    }
    return spec;
}

// ==========================================================
// Shared Render IR Construction
// ==========================================================

void WovenScopeModule::extractRingSegment (const std::vector<float>& ring,
                                           double startAbs, double spanSamples,
                                           int outCount, std::vector<float>& outBuf) const
{
    outBuf.resize ((size_t) outCount);
    if (ring.size() < (size_t) kRawRingSize || bandWriteTotal_ < 8 || outCount <= 1 || spanSamples <= 1.0)
    {
        std::fill (outBuf.begin(), outBuf.end(), 0.0f);
        return;
    }

    const double oldestAvail = (bandWriteTotal_ > (std::uint64_t) kRawRingSize)
                                   ? (double) (bandWriteTotal_ - (std::uint64_t) kRawRingSize)
                                   : 0.0;
    const double newestAvail = (double) (bandWriteTotal_ - 1);
    const double invDenom    = 1.0 / (double) (outCount - 1);

    for (int i = 0; i < outCount; ++i)
    {
        const double pos = startAbs + (double) i * invDenom * spanSamples;
        if (pos < oldestAvail || pos > newestAvail)
        {
            outBuf[(size_t) i] = 0.0f;
            continue;
        }
        const auto i0 = (std::uint64_t) std::floor (pos);
        const auto i1 = std::min<std::uint64_t> (i0 + 1, bandWriteTotal_ - 1);
        const float frac = (float) (pos - (double) i0);
        const float v0 = ring[(size_t) (i0 & (std::uint64_t) kRawRingMask)];
        const float v1 = ring[(size_t) (i1 & (std::uint64_t) kRawRingMask)];
        outBuf[(size_t) i] = v0 + (v1 - v0) * frac;
    }
}

void WovenScopeModule::extractScopeSegment (double startAbs, double spanSamples,
                                            int outCount, int channelMode,
                                            std::vector<float>& outBuf) const
{
    outBuf.resize ((size_t) outCount);
    if (rawWriteTotal < 8 || outCount <= 1 || spanSamples <= 1.0)
    {
        std::fill (outBuf.begin(), outBuf.end(), 0.0f);
        return;
    }

    const double oldestAvail = (rawWriteTotal > (std::uint64_t) kRawRingSize)
                                   ? (double) (rawWriteTotal - (std::uint64_t) kRawRingSize)
                                   : 0.0;
    const double newestAvail = (double) (rawWriteTotal - 1);
    const double invDenom    = 1.0 / (double) (outCount - 1);

    for (int i = 0; i < outCount; ++i)
    {
        const double pos = startAbs + (double) i * invDenom * spanSamples;
        if (pos < oldestAvail || pos > newestAvail)
        {
            outBuf[(size_t) i] = 0.0f;
            continue;
        }
        const auto i0 = (std::uint64_t) std::floor (pos);
        const auto i1 = std::min<std::uint64_t> (i0 + 1, rawWriteTotal - 1);
        const float frac = (float) (pos - (double) i0);
        const size_t p0 = (size_t) (i0 & (std::uint64_t) kRawRingMask);
        const size_t p1 = (size_t) (i1 & (std::uint64_t) kRawRingMask);

        float v0 = 0.0f, v1 = 0.0f;
        if (channelMode == 0)      { v0 = rawRingL[p0]; v1 = rawRingL[p1]; }
        else if (channelMode == 1) { v0 = rawRingR[p0]; v1 = rawRingR[p1]; }
        else                       { v0 = 0.5f * (rawRingL[p0] + rawRingR[p0]); v1 = 0.5f * (rawRingL[p1] + rawRingR[p1]); }

        outBuf[(size_t) i] = v0 + (v1 - v0) * frac;
    }
}

void WovenScopeModule::applySmoothing (std::vector<float>& samples, float amount) const
{
    const int n = (int) samples.size();
    const float amt = clamp01 (amount);
    if (n < 5 || amt <= 0.01f)
        return;

    const int passes = juce::jlimit (1, 5, (int) std::ceil (amt * 4.5f));
    const float mix  = clamp01 (amt * 1.15f);
    scratchSmoothTmp.resize ((size_t) n);

    for (int pass = 0; pass < passes; ++pass)
    {
        scratchSmoothTmp[0] = samples[0];
        scratchSmoothTmp[(size_t) (n - 1)] = samples[(size_t) (n - 1)];
        for (int i = 1; i < n - 1; ++i)
        {
            const float avg = 0.25f * samples[(size_t) (i - 1)]
                            + 0.50f * samples[(size_t) i]
                            + 0.25f * samples[(size_t) (i + 1)];
            scratchSmoothTmp[(size_t) i] = samples[(size_t) i] + (avg - samples[(size_t) i]) * mix;
        }
        samples.swap (scratchSmoothTmp);
    }
}

void WovenScopeModule::buildLayerStrands (int layerIdx, const LayoutGeom& geom,
                                          const FrameColourCache& colCache,
                                          float effectiveGain, float energyScale,
                                          float effGlow, WovenRenderIR& ir)
{
    const auto& slot = layers[(size_t) layerIdx];
    if (slot.mode == LayerMode::off || rawWriteTotal < 32)
        return;

    const float scopeW = geom.scopeRect.getWidth();
    if (scopeW < 6.0f)
        return;

    const float seamExtend = (seamStyle == SeamStyle::smooth) ? (geom.seamHalfW * 0.58f) : 0.0f;
    const float xStart = ! mirror
                             ? juce::jmax (geom.inner.getX(), geom.splitX - seamExtend)
                             : geom.inner.getX();
    const float xEnd   = ! mirror
                             ? geom.inner.getRight()
                             : juce::jmin (geom.inner.getRight(), geom.splitX + seamExtend);
    const float drawW  = xEnd - xStart;
    if (drawW < 6.0f)
        return;

    // Count active layers so Helix Symmetry knows whether to invert alternate layers or alternate strands
    int activeLayerCount = 0;
    for (int i = 0; i < kNumLayers; ++i)
        if (layers[(size_t) i].mode != LayerMode::off)
            ++activeLayerCount;
    const bool invertWholeLayer = slot.invertY || (weaveSymmetry && activeLayerCount >= 2 && (layerIdx == 1));
    const bool invertAltStrands = weaveSymmetry && activeLayerCount == 1;

    const int sampleCount = juce::jlimit (64, 240, (int) std::round (drawW * 0.70f));
    const float effScale  = slot.scale * kSlotTimeMult[layerIdx];
    const float effSmooth = clamp01 (smoothness + kSlotSmoothBias[layerIdx]);
    const float effWidth  = juce::jmax (0.9f, lineWidth * kSlotWidthMult[layerIdx]);
    const float baseSpan  = juce::jlimit (64.0f, 6000.0f,
                                          (float) (cachedSampleRate * (double) (scopeTimeMs * 0.001f)) * effScale);
    const float layerAlpha = slot.opacity * energyScale;
    int emittedInLayer = 0;

    auto emitWaveAsStrand = [&] (const std::vector<float>& wave,
                                 const StrandPaletteSpec& pal,
                                 float widthMul, float alphaMul,
                                 float verticalPinchBias)
    {
        if (wave.size() < 2)
            return;

        const bool flipY = invertWholeLayer || (invertAltStrands && ((emittedInLayer & 1) == 1));
        ++emittedInLayer;

        if (ir.activeStrands >= (int) ir.strands.size())
            ir.strands.emplace_back();
        auto& st = ir.strands[(size_t) ir.activeStrands++];
        st.pts.resize (wave.size());
        st.lowColour  = pal.lowCol;
        st.highColour = pal.highCol;
        st.glowColour = pal.glowCol;
        st.coreColour = pal.coreCol;
        st.coreAlpha  = pal.coreAlpha;
        st.width      = juce::jmax (0.85f, effWidth * widthMul);
        st.glowWidth  = st.width * (2.4f + 3.0f * effGlow);
        st.alpha      = clamp01 (layerAlpha * alphaMul);
        st.darkHalo   = ir.showDarkHalo;

        // Filter corresponding knots once per new audio block, irrespective
        // of how often a paint / GL snapshot reads this frame.
        const auto* samples = &wave;
        if (isThemeExclusive())
        {
            if (st.filtered.size() != wave.size())
                st.filtered = wave;
            else if (st.filteredAt != rawWriteTotal)
            {
                const float mix = 1.f - std::exp (-motionDt_ / (.020f + .035f * effSmooth));
                for (size_t j = 0; j < wave.size(); ++j)
                    st.filtered[j] += mix * (wave[j] - st.filtered[j]);
            }
            st.filteredAt = rawWriteTotal;
            samples = &st.filtered;
        }
        const int n = (int) wave.size();
        const float invN = 1.0f / (float) (n - 1);
        const float outerFadeSpan = juce::jmin (drawW * 0.18f, 36.0f);
        const float ySign = flipY ? -1.0f : 1.0f;

        for (int i = 0; i < n; ++i)
        {
            const float u = (float) i * invN; // 0 = seam side, 1 = outer side
            const float x = ! mirror ? (xStart + u * drawW) : (xEnd - u * drawW);

            float a = 1.0f;
            float pinch = 1.0f;
            float heightMult = scopeHeight;

            if (seamStyle == SeamStyle::smooth && geom.seamHalfW > 1.0f)
            {
                const float distFromSeam = ! mirror ? (x - (geom.splitX - seamExtend))
                                                    : ((geom.splitX + seamExtend) - x);
                const float blendSpan = seamExtend + geom.seamHalfW * 0.50f;
                const float s = smoothstep (0.0f, juce::jmax (2.0f, blendSpan), distFromSeam);
                a *= s;
                pinch = 1.0f - (1.0f - s) * verticalPinchBias;
                heightMult = 1.0f + (scopeHeight - 1.0f) * s;
            }

            if (edgeFade && outerFadeSpan > 2.0f)
            {
                const float distFromOuter = ! mirror ? (xEnd - x) : (x - xStart);
                a *= smoothstep (0.0f, outerFadeSpan, distFromOuter);
            }

            const float shaped = softShape ((*samples)[(size_t) i] * ySign * effectiveGain) * pinch;
            const float energy = clamp01 (std::pow (std::abs (shaped), 0.72f));
            const float y = juce::jlimit (geom.inner.getY() + 1.0f,
                                          geom.inner.getBottom() - 1.0f,
                                          geom.midY - shaped * (geom.halfH * heightMult));
            st.pts[(size_t) i] = { x, y, a, energy };
        }
    };

    // ---- Mode 1: Trail (cohesive braided multi-frame ribbons) ----
    if (slot.mode == LayerMode::trail)
    {
        const int count = juce::jlimit (2, 6, strandCount);
        const bool usePitchTrail = (syncMode == SyncMode::pitch && pitchTrailCount > 0);
        const double strideSamples = std::max (110.0,
                                               (double) baseSpan * (0.21 + 0.06 * (double) kSlotStrideMult[layerIdx]));

        for (int sIdx = count - 1; sIdx >= 0; --sIdx)
        {
            const float ageNorm = (count > 1) ? ((float) sIdx / (float) (count - 1)) : 0.0f;
            const bool  isLead  = (sIdx == 0);
            const float strandAlpha = isLead ? 1.0f : (0.70f - 0.44f * std::pow (ageNorm, 0.85f));
            const float widthMul    = isLead ? 1.06f : (0.94f - 0.24f * ageNorm);

            if (usePitchTrail)
            {
                const int backSteps = juce::jmin (pitchTrailCount - 1, sIdx);
                const int ringIdx   = (pitchTrailWriteIdx - 1 - backSteps + kPitchTrailCapacity * 4) % kPitchTrailCapacity;
                const auto& pf      = pitchTrailRing[(size_t) ringIdx];
                if (pf.mono.size() < 4)
                    continue;

                scratchWave.resize ((size_t) sampleCount);
                const float srcLen = (float) (pf.mono.size() - 1);
                const float phaseOff = kSlotPhaseShift[layerIdx] * 0.07f * (float) sIdx;
                for (int i = 0; i < sampleCount; ++i)
                {
                    float u = (float) i / (float) (sampleCount - 1);
                    u = std::fmod (u + phaseOff, 1.0f);
                    const float p = u * srcLen;
                    const int i0 = juce::jlimit (0, (int) pf.mono.size() - 1, (int) p);
                    const int i1 = juce::jlimit (0, (int) pf.mono.size() - 1, i0 + 1);
                    const float fr = p - (float) i0;
                    scratchWave[(size_t) i] = pf.mono[(size_t) i0] + (pf.mono[(size_t) i1] - pf.mono[(size_t) i0]) * fr;
                }
            }
            else
            {
                const double extraShift = (double) kSlotPhaseShift[layerIdx] * strideSamples * 0.55;
                const double endPos   = (double) (rawWriteTotal - 1) - (double) sIdx * strideSamples - extraShift;
                const double startPos = endPos - (double) baseSpan;
                const int ch = isLead ? 2 : ((sIdx % 2 == 1) ? 0 : 1);
                extractScopeSegment (startPos, (double) baseSpan, sampleCount, ch, scratchWave);
            }

            applySmoothing (scratchWave, effSmooth + 0.10f * ageNorm);
            const auto pal = resolveTrailStrandPalette (colCache, layerIdx, ageNorm, isLead,
                                                        currentPitchNote, currentPitchConf);
            emitWaveAsStrand (scratchWave, pal, widthMul, strandAlpha, 0.24f * ageNorm);
        }
        return;
    }

    // ---- Mode 2: Band (Continuous streaming LR4 Low / Mid / High 3-strand braid) ----
    if (slot.mode == LayerMode::band)
    {
        ensureBandRingBuffers();
        if (bandWriteTotal_ < 32)
            return;

        const double extraShift = (double) kSlotPhaseShift[layerIdx] * (double) baseSpan * 0.14;
        const double endPos     = (double) (bandWriteTotal_ - 1) - extraShift;
        const double startPos   = endPos - (double) baseSpan;

        auto emitBand = [&] (const std::vector<float>& ring, float bandGain, float extraSmooth,
                             int bandIdx, float widthMul, float alphaMul, float pinch)
        {
            extractRingSegment (ring, startPos, (double) baseSpan, sampleCount, scratchWave);
            for (float& v : scratchWave)
                v *= bandGain;
            applySmoothing (scratchWave, clamp01 (effSmooth + extraSmooth));
            const auto pal = resolveBandStrandPalette (colCache, bandIdx, currentPitchNote, currentPitchConf);
            emitWaveAsStrand (scratchWave, pal, widthMul, alphaMul, pinch);
        };

        emitBand (bandLowRing_,  1.18f,  0.24f, 0, 1.36f, 0.80f, 0.15f);
        emitBand (bandMidRing_,  1.26f,  0.04f, 1, 1.02f, 0.96f, 0.10f);
        emitBand (bandHighRing_, 1.68f, -0.14f, 2, 0.74f, 0.90f, 0.05f);
        return;
    }

    // ---- Mode 3: Cycle (pitch-period standing-wave braided slices) ----
    if (slot.mode == LayerMode::cycle)
    {
        const int count = juce::jlimit (2, 6, strandCount);
        const float syncPeriod = (liveSync_ != nullptr) ? liveSync_->getPeriodSamples() : 0.0f;
        const float period = juce::jlimit (32.0f, 1600.0f,
                                           syncPeriod > 16.0f
                                               ? syncPeriod
                                               : (float) (cachedSampleRate / 120.0));
        const double windowSpan = std::max ((double) period * 2.0, (double) baseSpan);

        for (int cIdx = count - 1; cIdx >= 0; --cIdx)
        {
            const float ageNorm = (count > 1) ? ((float) cIdx / (float) (count - 1)) : 0.0f;
            const bool  isLead  = (cIdx == 0);
            const double endPos   = (double) (rawWriteTotal - 1) - (double) cIdx * (double) period;
            const double startPos = endPos - windowSpan;
            extractScopeSegment (startPos, windowSpan, sampleCount, 2, scratchWave);
            applySmoothing (scratchWave, effSmooth + 0.06f * ageNorm);
            const auto pal = resolveTrailStrandPalette (colCache, layerIdx, ageNorm, isLead,
                                                        currentPitchNote, currentPitchConf);
            emitWaveAsStrand (scratchWave, pal,
                              isLead ? 1.04f : (0.92f - 0.22f * ageNorm),
                              isLead ? 1.00f : (0.68f - 0.38f * ageNorm),
                              0.16f * ageNorm);
        }
        return;
    }

    // ---- Mode 4: Stereo (L & R dual-pole interwoven helix) ----
    if (slot.mode == LayerMode::stereo)
    {
        const double endPos   = (double) (rawWriteTotal - 1);
        const double startPos = endPos - (double) baseSpan;

        if (strandCount >= 4)
        {
            const double echoShift = (double) baseSpan * 0.20;
            extractScopeSegment (startPos - echoShift, (double) baseSpan, sampleCount, 0, scratchWave);
            applySmoothing (scratchWave, clamp01 (effSmooth + 0.20f));
            emitWaveAsStrand (scratchWave,
                              resolveStereoStrandPalette (colCache, false, true, currentPitchNote, currentPitchConf),
                              0.86f, 0.36f, 0.22f);

            extractScopeSegment (startPos - echoShift, (double) baseSpan, sampleCount, 1, scratchWave);
            applySmoothing (scratchWave, clamp01 (effSmooth + 0.20f));
            emitWaveAsStrand (scratchWave,
                              resolveStereoStrandPalette (colCache, true, true, currentPitchNote, currentPitchConf),
                              0.86f, 0.36f, 0.22f);
        }

        extractScopeSegment (startPos, (double) baseSpan, sampleCount, 0, scratchWave);
        applySmoothing (scratchWave, effSmooth);
        emitWaveAsStrand (scratchWave,
                          resolveStereoStrandPalette (colCache, false, false, currentPitchNote, currentPitchConf),
                          1.04f, 0.96f, 0.08f);

        extractScopeSegment (startPos, (double) baseSpan, sampleCount, 1, scratchWave);
        applySmoothing (scratchWave, effSmooth);
        emitWaveAsStrand (scratchWave,
                          resolveStereoStrandPalette (colCache, true, false, currentPitchNote, currentPitchConf),
                          0.98f, 0.94f, 0.08f);
    }
}

void WovenScopeModule::rebuildRenderIR (juce::Rectangle<int> canvas)
{
    renderIR_.bars.clear();
    renderIR_.solidCols.clear();
    renderIR_.activeStrands = 0;
    renderIR_.seam = SeamBeamIR {};
    renderIR_.geom = computeLayout (canvas);
    if (! renderIR_.geom.valid)
        return;

    FrameColourCache colCache;
    updateFrameColourCache (colCache);

    const auto& geom = renderIR_.geom;
    renderIR_.transparentBg   = PinkXP::isTransparentBackdrop() && ! PinkXP::isChromaRevealed (*this);
    renderIR_.greenScreenBg   = PinkXP::isGreenScreenBackdrop() && ! PinkXP::isChromaRevealed (*this);
    renderIR_.useDarkCanvas   = colCache.studioDark && ! renderIR_.transparentBg && ! renderIR_.greenScreenBg;
    renderIR_.bgColour        = renderIR_.useDarkCanvas ? resolveStudioBgColour() : PinkXP::content;
    renderIR_.showDarkHalo    = (colorMap == ColorMap::mono && darkHalo && renderIR_.transparentBg);
    // SkinCraft iron rule #3: suppress translucent glow in Green Screen mode to avoid green fringing
    renderIR_.effectiveGlow   = renderIR_.greenScreenBg ? 0.0f : glowIntensity;
    renderIR_.gridMajorColour = colCache.gridMajorCol;
    renderIR_.gridMinorColour = colCache.gridMinorCol;
    renderIR_.hintColour      = (renderIR_.useDarkCanvas || colCache.darkCanvas)
                                    ? colCache.contourCol
                                    : PinkXP::ink;

    const float effectiveGain = computeEffectiveGain();
    const float floorLin      = juce::Decibels::decibelsToGain (floorDb);
    const float alphaDbDiv    = juce::jmin (24.0f, juce::jmax (12.0f, -floorDb - 10.0f));

    // Silence baseline alpha (hidden on green screen; fades gently in transparent backdrop after 1.5s silence)
    float baseAlpha = renderIR_.greenScreenBg ? 0.0f : 0.24f;
    if (renderIR_.transparentBg && silenceTimerSec > 1.5f)
    {
        const float fadeT = smoothstep (1.5f, 3.0f, silenceTimerSec);
        baseAlpha = 0.24f * (1.0f - fadeT) + 0.05f * fadeT;
    }
    renderIR_.baselineAlpha  = baseAlpha;
    renderIR_.baselineColour = colCache.studioDark
                                   ? samplePalette (0.48f)
                                   : colCache.baseAccentCol;

    // ---- 1. Build History Side (Flicker-Free Integer-Aligned Bars or Seamless Continuous Solid) ----
    const float seamHistExtend = (seamStyle == SeamStyle::smooth) ? (geom.seamHalfW * 0.42f) : 0.0f;
    const float histStart = ! mirror ? geom.inner.getX()
                                     : juce::jmax (geom.inner.getX(), geom.splitX - seamHistExtend);
    const float histEnd   = ! mirror ? juce::jmin (geom.inner.getRight(), geom.splitX + seamHistExtend)
                                     : geom.inner.getRight();
    const float histSpan  = histEnd - histStart;

    if (histSpan >= 2.0f && historyValidCols > 0 && totalHistoryCols_ > 0)
    {
        const float outerFadeSpan = juce::jmin (histSpan * 0.16f, 32.0f);
        const float anchorX = ! mirror ? std::floor (histEnd) : std::ceil (histStart);
        const std::uint64_t newestColId = totalHistoryCols_ - 1;
        const std::uint64_t oldestColId = totalHistoryCols_ - (std::uint64_t) historyValidCols;

        auto fetchColByAge = [&] (int age) noexcept -> const HistoryColumn&
        {
            const int clamped = juce::jlimit (0, historyValidCols - 1, age);
            const int idx = (historyWriteIdx - 1 - clamped + kHistoryCapacity * 2) % kHistoryCapacity;
            return historyCols[(size_t) idx];
        };

        auto evalSpatialAlpha = [&] (float centreX, float leftX, float rightX) noexcept -> float
        {
            float a = 1.0f;
            if (edgeFade && outerFadeSpan > 2.0f)
            {
                const float distOuter = ! mirror ? (leftX - histStart) : (histEnd - rightX);
                a *= smoothstep (0.0f, outerFadeSpan, distOuter);
            }
            if (seamStyle == SeamStyle::smooth && geom.seamHalfW > 1.0f)
            {
                const float distIntoHist = ! mirror ? (histEnd - centreX) : (centreX - histStart);
                const float fadeW = seamHistExtend + geom.seamHalfW * 0.55f;
                a *= smoothstep (0.0f, juce::jmax (2.0f, fadeW), distIntoHist);
            }
            return a;
        };

        if (historyStyle == HistoryStyle::bars)
        {
            // Rigid absolute column grouping: every [3g, 3g+1, 3g+2] permanently stays one bar
            // and shifts by exact 1.0 logical px per written column (zero mod-3 phase shimmer).
            constexpr float barW = 2.0f;
            const std::uint64_t newestGroup = newestColId / (std::uint64_t) kBarPitchPx;
            const std::uint64_t oldestGroup = oldestColId / (std::uint64_t) kBarPitchPx;
            const int estBars = (int) std::ceil (histSpan / (float) kBarPitchPx) + 2;
            renderIR_.bars.reserve ((size_t) juce::jmax (0, estBars));

            for (std::uint64_t g = newestGroup; ; --g)
            {
                const std::uint64_t cStart = g * (std::uint64_t) kBarPitchPx;
                const std::uint64_t cEnd   = cStart + (std::uint64_t) (kBarPitchPx - 1);
                const float dist = (float) (newestColId - cStart + 1);
                const float xPos = ! mirror ? (anchorX - dist) : (anchorX + dist - barW);

                if (! mirror && (xPos + barW <= histStart))
                    break;
                if (mirror && (xPos >= histEnd))
                    break;

                if (xPos + barW > histStart && xPos < histEnd)
                {
                    const std::uint64_t rStart = std::max (cStart, oldestColId);
                    const std::uint64_t rEnd   = std::min (cEnd, newestColId);

                    float aggMin = 1.0f, aggMax = -1.0f, aggRms = 0.0f, aggPeak = 0.0f;
                    float aggNote = currentPitchNote, aggConf = 0.0f;
                    int   used = 0;

                    for (std::uint64_t cid = rStart; cid <= rEnd; ++cid)
                    {
                        const int age = (int) (newestColId - cid);
                        const auto& col = fetchColByAge (age);
                        if (used == 0)
                        {
                            aggMin  = col.minVal;
                            aggMax  = col.maxVal;
                            aggNote = col.pitchNote;
                            aggConf = col.pitchConf;
                        }
                        else
                        {
                            if (col.minVal < aggMin) aggMin = col.minVal;
                            if (col.maxVal > aggMax) aggMax = col.maxVal;
                            if (col.pitchConf > aggConf) { aggNote = col.pitchNote; aggConf = col.pitchConf; }
                        }
                        if (col.rms > aggRms) aggRms = col.rms;
                        if (col.peakAbs > aggPeak) aggPeak = col.peakAbs;
                        ++used;
                    }

                    if (used > 0 && aggPeak >= floorLin)
                    {
                        const float pkDb = juce::Decibels::gainToDecibels (aggPeak, -100.0f);
                        float alpha = smoothstep (0.0f, 1.0f, clamp01 ((pkDb - floorDb) / alphaDbDiv));
                        alpha *= evalSpatialAlpha (xPos + barW * 0.5f, xPos, xPos + barW);

                        if (alpha > 0.01f)
                        {
                            float topNorm = 0.0f, botNorm = 0.0f;
                            const float shapedPeak = clamp01 (softShape (aggPeak * effectiveGain));
                            if (symmetric)
                            {
                                topNorm = shapedPeak;
                                botNorm = -shapedPeak;
                            }
                            else
                            {
                                topNorm = softShape (aggMax * effectiveGain);
                                botNorm = softShape (aggMin * effectiveGain);
                            }

                            float topY = juce::jlimit (geom.inner.getY() + 1.0f, geom.inner.getBottom() - 1.0f, geom.midY - topNorm * geom.halfH);
                            float botY = juce::jlimit (geom.inner.getY() + 1.0f, geom.inner.getBottom() - 1.0f, geom.midY - botNorm * geom.halfH);
                            if (botY - topY < 1.5f)
                            {
                                const float cY = 0.5f * (topY + botY);
                                topY = cY - 0.75f;
                                botY = cY + 0.75f;
                            }

                            juce::Colour baseCol, peakCol, tipCol, coreCol;
                            resolveHistoryColours (colCache, shapedPeak, aggNote, aggConf,
                                                   baseCol, peakCol, tipCol, coreCol);

                            HistoryBarIR bar;
                            bar.x          = juce::jmax (histStart, xPos);
                            bar.w          = juce::jmin (histEnd, xPos + barW) - bar.x;
                            bar.topY       = topY;
                            bar.botY       = botY;
                            bar.baseColour = baseCol;
                            bar.peakColour = peakCol;
                            bar.tipColour  = tipCol;
                            bar.coreColour = coreCol;
                            bar.glowColour = peakCol;
                            bar.alpha      = alpha;
                            bar.energy     = shapedPeak;

                            if (showRms && aggRms > floorLin * 0.5f)
                            {
                                const float rmsH = softShape (aggRms * effectiveGain) * geom.halfH;
                                bar.hasRms  = true;
                                bar.rmsTopY = juce::jlimit (topY, geom.midY, geom.midY - rmsH);
                                bar.rmsBotY = juce::jlimit (geom.midY, botY, geom.midY + rmsH);
                            }

                            if (bar.w > 0.2f)
                                renderIR_.bars.push_back (bar);
                        }
                    }
                }

                if (g == oldestGroup || g == 0)
                    break;
            }
        }
        else
        {
            // Solid continuous seamless envelope strip with vertical energy gradient + luminous ridge contour:
            //   - Strict integer logical X (1 column = 1 logical px, zero sub-pixel drift)
            //   - Gentle peak-preserving [0.20, 0.60, 0.20] horizontal anti-aliasing kernel
            const int maxCols = juce::jmin (historyValidCols, (int) std::ceil (histSpan) + 2);
            int actualCols = 0;
            for (; actualCols < maxCols; ++actualCols)
            {
                const float x = ! mirror ? (anchorX - (float) actualCols) : (anchorX + (float) actualCols);
                if (! mirror && x < histStart - 1.0f)
                    break;
                if (mirror && x > histEnd + 1.0f)
                    break;
            }
            renderIR_.solidCols.resize ((size_t) actualCols);

            for (int age = 0; age < actualCols; ++age)
            {
                const float x = ! mirror ? (anchorX - (float) age) : (anchorX + (float) age);

                const auto& cPrev = fetchColByAge (juce::jmin (historyValidCols - 1, age + 1));
                const auto& cCur  = fetchColByAge (age);
                const auto& cNext = fetchColByAge (juce::jmax (0, age - 1));

                const float smMin  = 0.20f * cPrev.minVal  + 0.60f * cCur.minVal  + 0.20f * cNext.minVal;
                const float smMax  = 0.20f * cPrev.maxVal  + 0.60f * cCur.maxVal  + 0.20f * cNext.maxVal;
                const float smPeak = 0.20f * cPrev.peakAbs + 0.60f * cCur.peakAbs + 0.20f * cNext.peakAbs;
                const float smRms  = 0.20f * cPrev.rms     + 0.60f * cCur.rms     + 0.20f * cNext.rms;

                const float clampedX = juce::jlimit (histStart, histEnd, x);
                const float shapedPeak = clamp01 (softShape (smPeak * effectiveGain));

                SolidColIR sc;
                sc.x       = clampedX;
                sc.topY    = geom.midY;
                sc.botY    = geom.midY;
                sc.rmsTopY = geom.midY;
                sc.rmsBotY = geom.midY;
                sc.energy  = shapedPeak;

                if (smPeak >= floorLin)
                {
                    const float pkDb = juce::Decibels::gainToDecibels (smPeak, -100.0f);
                    float alpha = smoothstep (0.0f, 1.0f, clamp01 ((pkDb - floorDb) / alphaDbDiv));
                    alpha *= evalSpatialAlpha (clampedX, clampedX, clampedX);

                    if (alpha > 0.01f)
                    {
                        resolveHistoryColours (colCache, shapedPeak, cCur.pitchNote, cCur.pitchConf,
                                               sc.baseColour, sc.peakColour, sc.contourColour, sc.coreColour);
                        float topNorm = 0.0f, botNorm = 0.0f;
                        if (symmetric)
                        {
                            topNorm = shapedPeak;
                            botNorm = -shapedPeak;
                        }
                        else
                        {
                            topNorm = softShape (smMax * effectiveGain);
                            botNorm = softShape (smMin * effectiveGain);
                        }

                        float topY = juce::jlimit (geom.inner.getY() + 1.0f, geom.inner.getBottom() - 1.0f, geom.midY - topNorm * geom.halfH);
                        float botY = juce::jlimit (geom.inner.getY() + 1.0f, geom.inner.getBottom() - 1.0f, geom.midY - botNorm * geom.halfH);
                        if (botY - topY < 1.5f)
                        {
                            const float cY = 0.5f * (topY + botY);
                            topY = cY - 0.75f;
                            botY = cY + 0.75f;
                        }

                        sc.topY   = topY;
                        sc.botY   = botY;
                        sc.alpha  = alpha;
                        sc.active = true;

                        if (showRms && smRms > floorLin * 0.5f)
                        {
                            const float rmsH = softShape (smRms * effectiveGain) * geom.halfH;
                            sc.hasRms  = true;
                            sc.rmsTopY = juce::jlimit (topY, geom.midY, geom.midY - rmsH);
                            sc.rmsBotY = juce::jlimit (geom.midY, botY, geom.midY + rmsH);
                        }
                    }
                }

                // Write directly in left-to-right order (zero std::reverse copy over SolidColIR structs)
                const size_t dstIdx = (size_t) (! mirror ? (actualCols - 1 - age) : age);
                renderIR_.solidCols[dstIdx] = sc;
            }
        }
    }

    bool anyActiveHist = ! renderIR_.bars.empty();
    if (! anyActiveHist)
    {
        for (const auto& sc : renderIR_.solidCols)
        {
            if (sc.active)
            {
                anyActiveHist = true;
                break;
            }
        }
    }
    hadActiveHistoryCols_ = anyActiveHist;

    // ---- 2. Build Right/Scope Stackable Weave Layers ----
    int activeLayerCount = 0;
    for (int i = 0; i < kNumLayers; ++i)
        if (layers[(size_t) i].mode != LayerMode::off)
            ++activeLayerCount;

    if (activeLayerCount > 0)
    {
        // Keep foreground hero vibrant while gently moderating multi-layer sum
        const float energyScale = (activeLayerCount == 1) ? 1.00f
                                : (activeLayerCount == 2 ? 0.92f : 0.82f);
        const int drawOrder[kNumLayers] = { 1, 2, 0 };
        for (int k = 0; k < kNumLayers; ++k)
            buildLayerStrands (drawOrder[k], geom, colCache, effectiveGain, energyScale,
                               renderIR_.effectiveGlow, renderIR_);
    }

    // ---- 3. Build Spindle-Tapered Feathered Seam Beam / Loom Head ----
    const float energyNorm = clamp01 (softShape (instantEnv * effectiveGain));
    const float seamEnvH   = juce::jmax (geom.halfH * (seamStyle == SeamStyle::loomHead ? 0.66f : 0.28f),
                                         energyNorm * geom.halfH * 1.12f);

    juce::Colour seamBase, seamPeak, seamContour, seamCore;
    resolveHistoryColours (colCache, juce::jmax (0.55f, energyNorm), currentPitchNote, currentPitchConf,
                           seamBase, seamPeak, seamContour, seamCore);

    renderIR_.seam.x          = geom.splitX;
    renderIR_.seam.midY       = geom.midY;
    renderIR_.seam.topY       = juce::jlimit (geom.inner.getY() + 1.0f, geom.midY, geom.midY - seamEnvH);
    renderIR_.seam.botY       = juce::jlimit (geom.midY, geom.inner.getBottom() - 1.0f, geom.midY + seamEnvH);
    renderIR_.seam.energy     = energyNorm;
    renderIR_.seam.showGlow   = seamGlow && (renderIR_.effectiveGlow > 0.02f) && ! renderIR_.greenScreenBg
                                && (energyNorm > 0.02f || seamStyle == SeamStyle::loomHead);
    renderIR_.seam.showNeedle = (seamStyle == SeamStyle::loomHead);
    renderIR_.seam.glowHalfW  = (seamStyle == SeamStyle::loomHead)
                                    ? juce::jmax (11.0f, loomNeedleWidth * 3.8f + 7.5f)
                                    : 9.0f;
    renderIR_.seam.coreHalfW  = loomNeedleWidth * 0.5f;

    const float darkGlowMul   = colCache.darkCanvas ? 1.0f : 0.65f;
    renderIR_.seam.glowColour = seamPeak.withAlpha (clamp01 (((seamStyle == SeamStyle::loomHead ? 0.24f : 0.14f)
                                                              + 0.36f * energyNorm)
                                                             * (0.40f + 0.60f * renderIR_.effectiveGlow)
                                                             * darkGlowMul));
    renderIR_.seam.coreColour = (colCache.darkCanvas
                                     ? seamPeak.interpolatedWith (colCache.contourCol, 0.80f)
                                     : seamContour)
                                    .withAlpha (clamp01 (0.72f + 0.28f * energyNorm));
    renderIR_.seam.glintColour = (colCache.darkCanvas ? colCache.contourCol : seamContour)
                                     .withAlpha (clamp01 ((0.45f + 0.50f * energyNorm)
                                                          * (0.40f + 0.60f * renderIR_.effectiveGlow)
                                                          * darkGlowMul));

    irDirty_ = false;
    ++renderIRGen_;
}

// ==========================================================
// GL Direct Rendering Path (Logical FBO + Seamless Strips)
// ==========================================================

void WovenScopeModule::appendClampedQuad (std::vector<float>& verts,
                                          float x0, float y0, float x1, float y1,
                                          juce::Colour c, const juce::Rectangle<float>& clipRect) const
{
    const float lx = juce::jmax (clipRect.getX(), x0);
    const float rx = juce::jmin (clipRect.getRight(), x1);
    const float ty = juce::jmax (clipRect.getY(), y0);
    const float by = juce::jmin (clipRect.getBottom(), y1);
    if (rx <= lx || by <= ty)
        return;
    appendQuad (verts, { lx, ty, rx - lx, by - ty }, c);
}

void WovenScopeModule::emitSolidHistoryGl (std::vector<float>& verts,
                                           const juce::Rectangle<float>& clipRect,
                                           float effGlow) const
{
    const auto& cols = renderIR_.solidCols;
    const int n = (int) cols.size();
    if (n < 2)
        return;

    const float clipTop = clipRect.getY();
    const float clipBot = clipRect.getBottom();
    const float midY    = renderIR_.geom.midY;
    auto clampY = [clipTop, clipBot] (float y) noexcept
    {
        return juce::jlimit (clipTop, clipBot, y);
    };

    // Pass 1: Continuous Dark Halo (Mono + transparent backdrop)
    if (renderIR_.showDarkHalo)
    {
        constexpr float haloPad = 2.6f;
        for (int i = 0; i < n - 1; ++i)
        {
            const auto& p = cols[(size_t) i];
            const auto& q = cols[(size_t) (i + 1)];
            if ((! p.active && ! q.active) || q.x <= p.x)
                continue;

            const float a0 = 0.36f * p.alpha;
            const float a1 = 0.36f * q.alpha;
            const float ptOut = clampY (p.topY - haloPad), qtOut = clampY (q.topY - haloPad);
            const float pbOut = clampY (p.botY + haloPad), qbOut = clampY (q.botY + haloPad);
            pushVGradQuad (verts, p.x, ptOut, p.topY, q.x, qtOut, q.topY, 0.0f, 0.0f, 0.0f, 0.0f, a0, 0.0f, 0.0f, 0.0f, 0.0f, a1);
            pushVGradQuad (verts, p.x, p.topY, p.botY, q.x, q.topY, q.botY, 0.0f, 0.0f, 0.0f, a0, a0, 0.0f, 0.0f, 0.0f, a1, a1);
            pushVGradQuad (verts, p.x, p.botY, pbOut, q.x, q.botY, qbOut, 0.0f, 0.0f, 0.0f, a0, 0.0f, 0.0f, 0.0f, 0.0f, a1, 0.0f);
        }
    }

    // Pass 2: Continuous Outline Feather Glow (zero horizontal quad overlap -> zero shimmer)
    if (effGlow > 0.02f)
    {
        const float padY  = 3.0f + 5.8f * effGlow;
        const float glowA = 0.36f * effGlow;
        for (int i = 0; i < n - 1; ++i)
        {
            const auto& p = cols[(size_t) i];
            const auto& q = cols[(size_t) (i + 1)];
            if ((! p.active && ! q.active) || q.x <= p.x)
                continue;

            const float pr = p.peakColour.getFloatRed(), pg = p.peakColour.getFloatGreen(), pb = p.peakColour.getFloatBlue();
            const float qr = q.peakColour.getFloatRed(), qg = q.peakColour.getFloatGreen(), qb = q.peakColour.getFloatBlue();
            const float ga0 = glowA * p.alpha * (0.60f + 0.40f * p.energy);
            const float ga1 = glowA * q.alpha * (0.60f + 0.40f * q.energy);

            pushVGradQuad (verts, p.x, clampY (p.topY - padY), p.topY,
                                  q.x, clampY (q.topY - padY), q.topY,
                                  pr, pg, pb, 0.0f, ga0,
                                  qr, qg, qb, 0.0f, ga1);
            pushVGradQuad (verts, p.x, p.botY, clampY (p.botY + padY),
                                  q.x, q.botY, clampY (q.botY + padY),
                                  pr, pg, pb, ga0, 0.0f,
                                  qr, qg, qb, ga1, 0.0f);
        }
    }

    // Pass 3: Seamless Vertical Energy-Gradient Body + 0.75px Anti-Aliased Skirts
    constexpr float aaSkirt = 0.75f;
    for (int i = 0; i < n - 1; ++i)
    {
        const auto& p = cols[(size_t) i];
        const auto& q = cols[(size_t) (i + 1)];
        if ((! p.active && ! q.active) || q.x <= p.x)
            continue;

        const float pMid = juce::jlimit (p.topY, p.botY, midY);
        const float qMid = juce::jlimit (q.topY, q.botY, midY);

        const auto pPeakC = p.peakColour.withAlpha (p.alpha);
        const auto qPeakC = q.peakColour.withAlpha (q.alpha);
        const auto pBaseC = p.baseColour.withAlpha (p.alpha * 0.90f);
        const auto qBaseC = q.baseColour.withAlpha (q.alpha * 0.90f);

        if ((pMid - p.topY) > 0.05f || (qMid - q.topY) > 0.05f)
            pushGradQuad4 (verts, p.x, p.topY, pMid, q.x, q.topY, qMid, pPeakC, pBaseC, qPeakC, qBaseC);

        if ((p.botY - pMid) > 0.05f || (q.botY - qMid) > 0.05f)
            pushGradQuad4 (verts, p.x, pMid, p.botY, q.x, qMid, q.botY, pBaseC, pPeakC, qBaseC, qPeakC);

        if (! renderIR_.greenScreenBg)
        {
            const auto pPeak0 = p.peakColour.withAlpha (0.0f);
            const auto qPeak0 = q.peakColour.withAlpha (0.0f);
            pushGradQuad4 (verts, p.x, clampY (p.topY - aaSkirt), p.topY,
                                  q.x, clampY (q.topY - aaSkirt), q.topY,
                                  pPeak0, pPeakC, qPeak0, qPeakC);
            pushGradQuad4 (verts, p.x, p.botY, clampY (p.botY + aaSkirt),
                                  q.x, q.botY, clampY (q.botY + aaSkirt),
                                  pPeakC, pPeak0, qPeakC, qPeak0);
        }
    }

    // Pass 4: Seamless Vertically-Feathered RMS Plasma Inner Core (zero hard cutout stripe)
    if (showRms)
    {
        for (int i = 0; i < n - 1; ++i)
        {
            const auto& p = cols[(size_t) i];
            const auto& q = cols[(size_t) (i + 1)];
            if ((! p.hasRms && ! q.hasRms) || q.x <= p.x)
                continue;

            const float pa = p.hasRms ? clamp01 (p.alpha * 0.42f) : 0.0f;
            const float qa = q.hasRms ? clamp01 (q.alpha * 0.42f) : 0.0f;
            const float pMid = juce::jlimit (p.rmsTopY, p.rmsBotY, midY);
            const float qMid = juce::jlimit (q.rmsTopY, q.rmsBotY, midY);

            const auto pCenter = p.coreColour.withAlpha (pa);
            const auto qCenter = q.coreColour.withAlpha (qa);
            const auto pEdge   = p.coreColour.withAlpha (0.0f);
            const auto qEdge   = q.coreColour.withAlpha (0.0f);

            if ((pMid - p.rmsTopY) > 0.05f || (qMid - q.rmsTopY) > 0.05f)
                pushGradQuad4 (verts, p.x, p.rmsTopY, pMid, q.x, q.rmsTopY, qMid, pEdge, pCenter, qEdge, qCenter);
            if ((p.rmsBotY - pMid) > 0.05f || (q.rmsBotY - qMid) > 0.05f)
                pushGradQuad4 (verts, p.x, pMid, p.rmsBotY, q.x, qMid, q.rmsBotY, pCenter, pEdge, qCenter, qEdge);
        }
    }

    // Pass 5: Crisp Luminous Envelope Ridge Contour along top & bottom silhouettes
    //   Uses continuous averaged vertical projection of constant stroke thickness (zero overlap / zero shimmer).
    {
        auto emitRidge = [&] (bool isTop)
        {
            auto getY = [isTop] (const SolidColIR& c) noexcept { return isTop ? c.topY : c.botY; };
            const float baseHalf = 0.62f;

            // Precompute per-column ridge half-thickness once (1 sqrt per segment instead of 4 hypot per segment)
            ridgeHalfScratch_.assign ((size_t) n, baseHalf);
            for (int i = 0; i < n; ++i)
            {
                if (! cols[(size_t) i].active
                    && (i == 0 || ! cols[(size_t) (i - 1)].active)
                    && (i + 1 >= n || ! cols[(size_t) (i + 1)].active))
                    continue;

                float sum = 0.0f;
                int cnt = 0;
                if (i > 0 && cols[(size_t) i].x > cols[(size_t) (i - 1)].x)
                {
                    const float dx = cols[(size_t) i].x - cols[(size_t) (i - 1)].x;
                    const float dy = getY (cols[(size_t) i]) - getY (cols[(size_t) (i - 1)]);
                    const float invDx = 1.0f / juce::jmax (dx, 0.25f);
                    sum += baseHalf * juce::jmin (2.1f, std::sqrt (dx * dx + dy * dy) * invDx);
                    ++cnt;
                }
                if (i + 1 < n && cols[(size_t) (i + 1)].x > cols[(size_t) i].x)
                {
                    const float dx = cols[(size_t) (i + 1)].x - cols[(size_t) i].x;
                    const float dy = getY (cols[(size_t) (i + 1)]) - getY (cols[(size_t) i]);
                    const float invDx = 1.0f / juce::jmax (dx, 0.25f);
                    sum += baseHalf * juce::jmin (2.1f, std::sqrt (dx * dx + dy * dy) * invDx);
                    ++cnt;
                }
                if (cnt > 0)
                    ridgeHalfScratch_[(size_t) i] = sum / (float) cnt;
            }

            for (int i = 0; i < n - 1; ++i)
            {
                const auto& p = cols[(size_t) i];
                const auto& q = cols[(size_t) (i + 1)];
                if ((! p.active && ! q.active) || q.x <= p.x)
                    continue;

                const float pa = p.active ? clamp01 (p.alpha * (0.44f + 0.54f * p.energy)) : 0.0f;
                const float qa = q.active ? clamp01 (q.alpha * (0.44f + 0.54f * q.energy)) : 0.0f;
                if (pa <= 0.01f && qa <= 0.01f)
                    continue;

                const float py = getY (p);
                const float qy = getY (q);
                const float ph = ridgeHalfScratch_[(size_t) i];
                const float qh = ridgeHalfScratch_[(size_t) (i + 1)];

                const auto pc = p.contourColour.withAlpha (pa);
                const auto qc = q.contourColour.withAlpha (qa);
                pushGradQuad4 (verts, p.x, clampY (py - ph), clampY (py + ph),
                                      q.x, clampY (qy - qh), clampY (qy + qh),
                                      pc, pc, qc, qc);
            }
        };

        emitRidge (true);
        emitRidge (false);
    }
}

void WovenScopeModule::computeStrandMiters (StrandIR& strand)
{
    const int n = (int) strand.pts.size();
    strand.miterX.resize ((size_t) n);
    strand.miterY.resize ((size_t) n);
    if (n < 2)
        return;

    // Precompute continuous clamped miter normals ONCE per strand (shared across halo/glow/body/core passes)
    bool  hasPrev = false;
    float pnx = 0.0f, pny = 1.0f;

    for (int i = 0; i < n; ++i)
    {
        bool  hasNext = false;
        float nnx = 0.0f, nny = 1.0f;

        if (i + 1 < n)
        {
            const float dx = strand.pts[(size_t) (i + 1)].x - strand.pts[(size_t) i].x;
            const float dy = strand.pts[(size_t) (i + 1)].y - strand.pts[(size_t) i].y;
            const float l2 = dx * dx + dy * dy;
            if (l2 > 1.0e-7f)
            {
                const float inv = 1.0f / std::sqrt (l2);
                nnx = -dy * inv;
                nny =  dx * inv;
                hasNext = true;
            }
        }

        if (hasPrev && hasNext)
        {
            const float bx = pnx + nnx;
            const float by = pny + nny;
            const float bl2 = bx * bx + by * by;
            if (bl2 > 1.0e-8f)
            {
                const float invBl = 1.0f / std::sqrt (bl2);
                const float ux = bx * invBl;
                const float uy = by * invBl;
                const float dot = ux * nnx + uy * nny;
                const float miter = 1.0f / juce::jmax (dot, 0.48f); // Clamp miter <= ~2.08x on sharp peaks
                strand.miterX[(size_t) i] = ux * miter;
                strand.miterY[(size_t) i] = uy * miter;
            }
            else
            {
                strand.miterX[(size_t) i] = nnx;
                strand.miterY[(size_t) i] = nny;
            }
        }
        else if (hasNext)
        {
            strand.miterX[(size_t) i] = nnx;
            strand.miterY[(size_t) i] = nny;
        }
        else if (hasPrev)
        {
            strand.miterX[(size_t) i] = pnx;
            strand.miterY[(size_t) i] = pny;
        }
        else
        {
            strand.miterX[(size_t) i] = 0.0f;
            strand.miterY[(size_t) i] = 1.0f;
        }

        hasPrev = hasNext;
        pnx = nnx;
        pny = nny;
    }
}

void WovenScopeModule::emitStrandGl (std::vector<float>& verts, const StrandIR& strand,
                                     StrandPass pass, const juce::Rectangle<float>& clipRect) const
{
    const int n = (int) strand.pts.size();
    if (n < 2 || (int) strand.miterX.size() < n)
        return;

    float baseAlpha = 0.0f;
    float halfW     = 1.0f;
    float feather   = 0.75f;

    if (pass == StrandPass::halo)
    {
        baseAlpha = 0.38f * strand.alpha;
        halfW     = (strand.width + 4.4f) * 0.5f;
        feather   = juce::jmax (1.2f, halfW * 0.62f);
    }
    else if (pass == StrandPass::glow)
    {
        baseAlpha = clamp01 (0.20f * renderIR_.effectiveGlow * strand.alpha);
        halfW     = strand.glowWidth * 0.5f;
        feather   = juce::jmax (1.4f, halfW * 0.70f);
    }
    else if (pass == StrandPass::core)
    {
        if (strand.coreAlpha <= 0.01f)
            return;
        baseAlpha = clamp01 (strand.alpha * strand.coreAlpha);
        halfW     = juce::jmax (0.42f, strand.width * 0.30f);
        feather   = renderIR_.greenScreenBg ? 0.25f : 0.50f;
    }
    else // StrandPass::body
    {
        baseAlpha = strand.alpha;
        halfW     = strand.width * 0.5f;
        feather   = renderIR_.greenScreenBg ? 0.30f : 0.72f;
    }

    if (baseAlpha <= 0.004f)
        return;

    const bool softPass = (pass == StrandPass::glow || pass == StrandPass::halo);
    const float coreHW  = juce::jmax (0.22f, halfW - (softPass ? feather * 0.35f : 0.22f));
    const float outerHW = coreHW + feather;

    const float loR = strand.lowColour.getFloatRed(),  loG = strand.lowColour.getFloatGreen(),  loB = strand.lowColour.getFloatBlue();
    const float hiR = strand.highColour.getFloatRed(), hiG = strand.highColour.getFloatGreen(), hiB = strand.highColour.getFloatBlue();
    const float glR = strand.glowColour.getFloatRed(), glG = strand.glowColour.getFloatGreen(), glB = strand.glowColour.getFloatBlue();
    const float coR = strand.coreColour.getFloatRed(), coG = strand.coreColour.getFloatGreen(), coB = strand.coreColour.getFloatBlue();

    auto vertexRgba = [&] (const StrandPointIR& pt, float& outR, float& outG, float& outB, float& outA) noexcept
    {
        if (pass == StrandPass::halo)
        {
            outR = 0.0f; outG = 0.0f; outB = 0.0f;
            outA = clamp01 (pt.a * baseAlpha);
        }
        else if (pass == StrandPass::glow)
        {
            const float mix = 0.35f * pt.energy;
            outR = glR + (hiR - glR) * mix;
            outG = glG + (hiG - glG) * mix;
            outB = glB + (hiB - glB) * mix;
            outA = clamp01 (pt.a * baseAlpha * (0.72f + 0.36f * pt.energy));
        }
        else if (pass == StrandPass::core)
        {
            outR = coR; outG = coG; outB = coB;
            outA = clamp01 (pt.a * baseAlpha * (0.44f + 0.56f * pt.energy));
        }
        else
        {
            const float mix = pt.energy;
            outR = loR + (hiR - loR) * mix;
            outG = loG + (hiG - loG) * mix;
            outB = loB + (hiB - loB) * mix;
            outA = clamp01 (pt.a * baseAlpha);
        }
    };

    const float clipL = clipRect.getX();
    const float clipR = clipRect.getRight();
    const float clipT = clipRect.getY();
    const float clipB = clipRect.getBottom();
    auto clampPt = [clipL, clipR, clipT, clipB] (float& px, float& py) noexcept
    {
        px = juce::jlimit (clipL, clipR, px);
        py = juce::jlimit (clipT, clipB, py);
    };

    float r0 = 0.0f, g0 = 0.0f, bl0 = 0.0f, a0 = 0.0f;
    vertexRgba (strand.pts[0], r0, g0, bl0, a0);

    const float* mx = strand.miterX.data();
    const float* my = strand.miterY.data();

    for (int i = 0; i < n - 1; ++i)
    {
        const auto& p0 = strand.pts[(size_t) i];
        const auto& p1 = strand.pts[(size_t) (i + 1)];

        float r1 = 0.0f, g1 = 0.0f, bl1 = 0.0f, a1 = 0.0f;
        vertexRgba (p1, r1, g1, bl1, a1);

        const bool skip = (a0 <= 0.003f && a1 <= 0.003f)
            || (p0.x < clipL - outerHW && p1.x < clipL - outerHW)
            || (p0.x > clipR + outerHW && p1.x > clipR + outerHW)
            || (p0.y < clipT - outerHW && p1.y < clipT - outerHW)
            || (p0.y > clipB + outerHW && p1.y > clipB + outerHW);

        if (! skip)
        {
            const float m0x = mx[i],     m0y = my[i];
            const float m1x = mx[i + 1], m1y = my[i + 1];

            float t0x = p0.x + m0x * coreHW, t0y = p0.y + m0y * coreHW;
            float b0x = p0.x - m0x * coreHW, b0y = p0.y - m0y * coreHW;
            float t1x = p1.x + m1x * coreHW, t1y = p1.y + m1y * coreHW;
            float b1x = p1.x - m1x * coreHW, b1y = p1.y - m1y * coreHW;
            clampPt (t0x, t0y); clampPt (b0x, b0y); clampPt (t1x, t1y); clampPt (b1x, b1y);

            float ot0x = p0.x + m0x * outerHW, ot0y = p0.y + m0y * outerHW;
            float ot1x = p1.x + m1x * outerHW, ot1y = p1.y + m1y * outerHW;
            clampPt (ot0x, ot0y); clampPt (ot1x, ot1y);

            float ob0x = p0.x - m0x * outerHW, ob0y = p0.y - m0y * outerHW;
            float ob1x = p1.x - m1x * outerHW, ob1y = p1.y - m1y * outerHW;
            clampPt (ob0x, ob0y); clampPt (ob1x, ob1y);

            const size_t base = verts.size();
            verts.resize (base + 108u);
            float* d = verts.data() + base;
            auto put = [&d] (float x, float y, float r, float g, float b, float a) noexcept
            {
                d[0] = x; d[1] = y; d[2] = r; d[3] = g; d[4] = b; d[5] = a;
                d += 6;
            };

            // Continuous ribbon body strip
            put (t0x, t0y, r0, g0, bl0, a0);
            put (b0x, b0y, r0, g0, bl0, a0);
            put (t1x, t1y, r1, g1, bl1, a1);
            put (t1x, t1y, r1, g1, bl1, a1);
            put (b0x, b0y, r0, g0, bl0, a0);
            put (b1x, b1y, r1, g1, bl1, a1);

            // Upper & lower smooth AA feather skirts
            put (ot0x, ot0y, r0, g0, bl0, 0.0f);
            put (t0x,  t0y,  r0, g0, bl0, a0);
            put (ot1x, ot1y, r1, g1, bl1, 0.0f);
            put (ot1x, ot1y, r1, g1, bl1, 0.0f);
            put (t0x,  t0y,  r0, g0, bl0, a0);
            put (t1x,  t1y,  r1, g1, bl1, a1);

            put (b0x,  b0y,  r0, g0, bl0, a0);
            put (ob0x, ob0y, r0, g0, bl0, 0.0f);
            put (b1x,  b1y,  r1, g1, bl1, a1);
            put (b1x,  b1y,  r1, g1, bl1, a1);
            put (ob0x, ob0y, r0, g0, bl0, 0.0f);
            put (ob1x, ob1y, r1, g1, bl1, 0.0f);
        }

        r0 = r1; g0 = g1; bl0 = bl1; a0 = a1;
    }
}

void WovenScopeModule::emitSeamGl (std::vector<float>& verts, const SeamBeamIR& sm,
                                   const juce::Rectangle<float>& clipRect, bool needlePass) const
{
    if (! needlePass && ! sm.showGlow)
        return;
    if (needlePass && ! sm.showNeedle)
        return;

    const float topY = juce::jlimit (clipRect.getY(), clipRect.getBottom(), sm.topY);
    const float botY = juce::jlimit (clipRect.getY(), clipRect.getBottom(), sm.botY);
    if (botY - topY < 2.0f)
        return;

    const float midY = juce::jlimit (topY, botY, sm.midY);
    const float yKnots[5] = {
        topY,
        topY + (midY - topY) * 0.48f,
        midY,
        midY + (botY - midY) * 0.52f,
        botY
    };

    auto emitFeatheredSpindle = [&] (const float* xKnots, const float* xProfile, int xCount,
                                     const float* yProfile, juce::Colour baseCol)
    {
        const float peakA = baseCol.getFloatAlpha();
        if (peakA <= 0.003f)
            return;

        for (int r = 0; r < 4; ++r)
        {
            const float y0 = yKnots[r];
            const float y1 = yKnots[r + 1];
            if (y1 <= y0 + 0.01f)
                continue;
            const float ya0 = yProfile[r];
            const float ya1 = yProfile[r + 1];

            for (int c = 0; c < xCount - 1; ++c)
            {
                const float rx0 = xKnots[c];
                const float rx1 = xKnots[c + 1];
                const float cx0 = juce::jmax (clipRect.getX(), rx0);
                const float cx1 = juce::jmin (clipRect.getRight(), rx1);
                if (cx1 <= cx0 + 0.01f || rx1 <= rx0 + 1.0e-5f)
                    continue;

                const float t0 = (cx0 - rx0) / (rx1 - rx0);
                const float t1 = (cx1 - rx0) / (rx1 - rx0);
                const float xa0 = xProfile[c] + (xProfile[c + 1] - xProfile[c]) * t0;
                const float xa1 = xProfile[c] + (xProfile[c + 1] - xProfile[c]) * t1;

                pushGradQuad4 (verts, cx0, y0, y1, cx1, y0, y1,
                               baseCol.withAlpha (peakA * xa0 * ya0),
                               baseCol.withAlpha (peakA * xa0 * ya1),
                               baseCol.withAlpha (peakA * xa1 * ya0),
                               baseCol.withAlpha (peakA * xa1 * ya1));
            }
        }
    };

    // Pass A (behind main strands): wide horizontally-feathered & vertically-tapered optical glow veil
    if (! needlePass)
    {
        const float gx[5] = {
            sm.x - sm.glowHalfW,
            sm.x - sm.glowHalfW * 0.30f,
            sm.x,
            sm.x + sm.glowHalfW * 0.30f,
            sm.x + sm.glowHalfW
        };
        constexpr float hx[5] = { 0.0f, 0.46f, 1.0f, 0.46f, 0.0f };
        constexpr float vy[5] = { 0.0f, 0.80f, 1.0f, 0.80f, 0.0f };
        emitFeatheredSpindle (gx, hx, 5, vy, sm.glowColour);
        return;
    }

    // Pass B (above strands at exact weave junction): crisp spindle-tapered Loom Head laser needle + focal glint
    const float innerHW = juce::jmax (0.45f, sm.coreHalfW);
    const float outerHW = innerHW + (renderIR_.greenScreenBg ? 0.25f : 0.95f);
    const float nx[4] = {
        sm.x - outerHW,
        sm.x - innerHW,
        sm.x + innerHW,
        sm.x + outerHW
    };
    constexpr float hCore[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    constexpr float vCore[5] = { 0.0f, 0.86f, 1.0f, 0.86f, 0.0f };
    emitFeatheredSpindle (nx, hCore, 4, vCore, sm.coreColour);

    if (! renderIR_.greenScreenBg && sm.glintColour.getFloatAlpha() > 0.01f)
    {
        const float glintW = innerHW + 4.0f + 4.0f * sm.energy;
        const float glintH = juce::jmin ((botY - topY) * 0.38f, 7.0f + 9.0f * sm.energy);
        const float gtY = juce::jmax (clipRect.getY(), midY - glintH);
        const float gbY = juce::jmin (clipRect.getBottom(), midY + glintH);
        const float glX = juce::jmax (clipRect.getX(), sm.x - glintW);
        const float grX = juce::jmin (clipRect.getRight(), sm.x + glintW);
        const float cx  = juce::jlimit (glX, grX, sm.x);
        const auto  gc0 = sm.glintColour.withAlpha (0.0f);
        const auto  gc1 = sm.glintColour;
        if (cx > glX && midY > gtY)
            pushGradQuad4 (verts, glX, gtY, midY, cx, gtY, midY, gc0, gc0, gc0, gc1);
        if (grX > cx && midY > gtY)
            pushGradQuad4 (verts, cx, gtY, midY, grX, gtY, midY, gc0, gc1, gc0, gc0);
        if (cx > glX && gbY > midY)
            pushGradQuad4 (verts, glX, midY, gbY, cx, midY, gbY, gc0, gc0, gc1, gc0);
        if (grX > cx && gbY > midY)
            pushGradQuad4 (verts, cx, midY, gbY, grX, midY, gbY, gc1, gc0, gc0, gc0);
    }
}

// Emit unified full-canvas theme-exclusive scene tightly coupled to real audio,
// live stereo waveform, scrolling history envelope, and draggable seam position.
void WovenScopeModule::emitLoom (std::vector<float>& out) const
{
    const auto& ir = renderIR_;
    if (ir.geom.stage.isEmpty()) return;
    const bool bare = ir.transparentBg || ir.greenScreenBg;
    const auto fade = bare ? 1.f - smoothstep (1.5f, 3.f, silenceTimerSec) : 1.f;
    if (fade <= 0.f) return;

    FrameColourCache cache;
    updateFrameColourCache (cache);
    const auto bg = ir.bgColour;
    const auto colour = [&] (float t)
    {
        const auto col = colorMap == ColorMap::pitch ? samplePitchPalette (currentPitchNote, currentPitchConf, t)
                                                     : samplePalette (t);
        return PinkXP::Craft::readableAccentOn (col, bg, 2.45f);
    };
    const auto themed = colorMap == ColorMap::theme || colorMap == ColorMap::dualAccent;
    const auto accent = themed ? cache.baseAccentCol : colour (.72f);
    auto second = themed ? cache.secondaryCol : colour (.98f);
    if (themed && accent.getSaturation() > .22f
        && std::abs (second.getHue() - accent.getHue()) < .075f)
    {
        const auto offset = y2k::exclusive::index() == 17 ? -.105f : .13f;
        second = PinkXP::Craft::readableAccentOn (accent.withRotatedHue (offset), bg, 2.6f);
    }
    const auto third = themed ? colour (.36f).interpolatedWith (accent, .22f) : colour (.38f);

    const float stW = juce::jmax (1.0f, ir.geom.stage.getWidth());
    const float stH = juce::jmax (1.0f, ir.geom.stage.getHeight());
    const float splitU    = clamp01 ((ir.geom.splitX - ir.geom.stage.getX()) / stW);
    const float horizonV  = clamp01 ((ir.geom.inner.getY() - ir.geom.stage.getY()) / stH);
    const float scopeMidV = clamp01 ((ir.geom.midY - ir.geom.stage.getY()) / stH);
    const float pitchNorm = clamp01 ((currentPitchNote - kPitchLowNote) / (kPitchHighNote - kPitchLowNote));

    y2k::loom::Scene scene { out, ir.geom.stage, bg, PinkXP::readableInkOn (bg), accent, second, third,
                             (float) motionTime_,
                             motionEnv_[0], motionEnv_[1], motionEnv_[2],
                             motionHit_[0], motionHit_[1], motionHit_[2],
                             motionStereo_[0], motionStereo_[1], motionStereoWidth_,
                             motionActivity_, pitchNorm, currentPitchConf,
                             ir.effectiveGlow, lineWidth,
                             splitU, horizonV, scopeMidV, mirror, bare };

    // Feed real live stereo L/R waveform samples from the raw ring buffer
    const float effGain = computeEffectiveGain();
    if (rawWriteTotal > 16)
    {
        const double span = juce::jlimit (64.0, (double) (kRawRingSize / 2),
                                          cachedSampleRate * (double) (scopeTimeMs * 0.001f));
        const double startAbs = (double) (rawWriteTotal - 1) - span;
        for (size_t i = 0; i < scene.waveL.size(); ++i)
        {
            const double u = (double) i / (double) (scene.waveL.size() - 1);
            const double absPos = startAbs + u * span;
            if (absPos < 0.0) continue;
            const std::uint64_t idx0 = (std::uint64_t) absPos;
            const float fr = (float) (absPos - (double) idx0);
            const size_t p0 = (size_t) (idx0 & (std::uint64_t) kRawRingMask);
            const size_t p1 = (size_t) ((idx0 + 1u) & (std::uint64_t) kRawRingMask);
            const float l = rawRingL[p0] + (rawRingL[p1] - rawRingL[p0]) * fr;
            const float r = rawRingR[p0] + (rawRingR[p1] - rawRingR[p0]) * fr;
            scene.waveL[i] = softShape (l * effGain);
            scene.waveR[i] = softShape (r * effGain);
        }
    }

    // Feed real scrolling history peak & RMS envelope (aligned left-to-right with historyRect)
    if (historyValidCols > 0)
    {
        const int visibleCols = juce::jlimit (1, historyValidCols,
                                              juce::jmax (1, (int) std::round (ir.geom.historyRect.getWidth())));
        for (size_t i = 0; i < scene.histPeak.size(); ++i)
        {
            const float u = (float) i / (float) (scene.histPeak.size() - 1);
            // !mirror: left=oldest, right=newest at seam; mirror: left=newest at seam, right=oldest
            const float ageNorm = ! mirror ? (1.0f - u) : u;
            const int age = juce::jlimit (0, historyValidCols - 1,
                                          (int) std::round (ageNorm * (float) (visibleCols - 1)));
            const int idx = (historyWriteIdx - 1 - age + kHistoryCapacity * 2) % kHistoryCapacity;
            const auto& col = historyCols[(size_t) idx];
            scene.histPeak[i] = clamp01 (std::abs (softShape (col.peakAbs * effGain)));
            scene.histRms[i]  = clamp01 (std::abs (softShape (col.rms * effGain)));
        }
    }

    const auto first = out.size();
    scene.draw (y2k::exclusive::index());
    if (fade < 1.f)
        for (size_t i = first + 5; i < out.size(); i += 6) out[i] *= fade;
}

void WovenScopeModule::buildGlSnapshot()
{
    const auto canvas = getCanvasBounds (getContentBounds());
    if (canvas.getWidth() < 8 || canvas.getHeight() < 8)
    {
        publishGlSnapshot (beginGlSnapshot());
        return;
    }

    if (irDirty_ || renderIR_.geom.canvas != canvas)
        rebuildRenderIR (canvas);

    auto snap = beginGlSnapshot();
    // Logical-domain FBO rendering (2x SSAA + linear blit): eliminates 125%/150% DPI
    // physical-grid beat-frequency flickering on scrolling history peaks & woven lines.
    snap->snapToPixels    = false;
    snap->renderToLogical = true;
    snap->logicalW        = canvas.getWidth();
    snap->logicalH        = canvas.getHeight();
    snap->canvasLocal     = canvas;
    snap->fxRect          = canvas;

    if (! renderIR_.geom.valid)
    {
        publishGlSnapshot (std::move (snap));
        return;
    }

    const auto& geom    = renderIR_.geom;
    const auto& clip    = geom.inner;
    const float effGlow = renderIR_.effectiveGlow;
    auto& verts = snap->vertices;

    const auto curAppGen = PinkXP::getAppearanceGeneration();
    const uint8_t silentCacheFlags = (uint8_t) ((showGrid ? 1u : 0u)
                                              | (showRms ? 2u : 0u)
                                              | (hoveringSeam ? 4u : 0u)
                                              | (draggingSeam ? 8u : 0u));
    const bool isSettledSilentIR = (! hadActiveHistoryCols_)
                                && (silentSamplesRun_ >= (std::uint64_t) kRawRingSize)
                                && (pendingCount_ == 0)
                                && (instantEnv < 1.0e-4f);
    if (isSettledSilentIR
        && renderIRGen_ != 0
        && glSilentCachedIrGen_ == renderIRGen_
        && glSilentCachedCanvas_ == canvas
        && glSilentCachedAppGen_ == curAppGen
        && glSilentCachedFlags_ == silentCacheFlags
        && ! glSilentCachedVerts_.empty())
    {
        verts = glSilentCachedVerts_;
        snap->segments.push_back ({ 0, (int) (verts.size() / 6), Primitive::Triangles, 0 });
        publishGlSnapshot (std::move (snap));
        return;
    }

    // Generous pre-reservation avoids reallocations per frame
    const size_t strandPasses = 2u + (effGlow > 0.02f ? 1u : 0u) + (renderIR_.showDarkHalo ? 1u : 0u);
    size_t strandSegsTotal = 0;
    for (int si = 0; si < renderIR_.activeStrands; ++si)
        if (renderIR_.strands[(size_t) si].pts.size() > 1)
            strandSegsTotal += renderIR_.strands[(size_t) si].pts.size() - 1;
    const size_t histReserve = renderIR_.bars.size() * 324u + renderIR_.solidCols.size() * 432u;

    const uint8_t curBgFlags = (uint8_t) ((showGrid ? 1u : 0u)
                                        | (renderIR_.useDarkCanvas ? 2u : 0u)
                                        | (renderIR_.transparentBg ? 4u : 0u)
                                        | (renderIR_.greenScreenBg ? 8u : 0u)
                                        | (isThemeExclusive() ? 16u : 0u));
    if (glStaticBgCanvas_ != canvas
        || std::abs (glStaticBgSplitX_ - geom.splitX) > 0.01f
        || glStaticBgAppGen_ != curAppGen
        || glStaticBgCol_ != renderIR_.bgColour.getARGB()
        || glStaticGridMajCol_ != renderIR_.gridMajorColour.getARGB()
        || glStaticGridMinCol_ != renderIR_.gridMinorColour.getARGB()
        || glStaticBaseCol_ != renderIR_.baselineColour.getARGB()
        || std::abs (glStaticBaseAlpha_ - renderIR_.baselineAlpha) > 1.0e-4f
        || glStaticFlags_ != curBgFlags)
    {
        glStaticBgVerts_.clear();
        size_t bgReserve = 2048u;
        if (showGrid && ! renderIR_.greenScreenBg
            && PinkXP::getSkinTokens().gridStyle == PinkXP::GridStyle::dottedPixel
            && ! renderIR_.useDarkCanvas && ! renderIR_.transparentBg)
        {
            const size_t dotCount = (size_t) (((int) clip.getWidth() / 8 + 2) * ((int) clip.getHeight() / 8 + 2));
            bgReserve += dotCount * 36u;
        }
        glStaticBgVerts_.reserve (bgReserve);

        // 1. Background well (FBO is only auto-cleared in transparent mode, so always fill opaque/green modes)
        if (renderIR_.greenScreenBg)
        {
            appendQuad (glStaticBgVerts_, canvas.toFloat(), PinkXP::chromaKeyGreen());
        }
        else if (! renderIR_.transparentBg)
        {
            if (PinkXP::getSkinTokens().isChromaKey)
                appendQuad (glStaticBgVerts_, canvas.toFloat(), renderIR_.bgColour);
            else
                appendWellFrame (glStaticBgVerts_, canvas, renderIR_.bgColour);
        }

        // 2. Optional reference grid (studio colormaps get cohesive palette-tinted grid)
        if (showGrid && ! renderIR_.greenScreenBg)
        {
            const auto& tokens = PinkXP::getSkinTokens();
            if (tokens.gridStyle == PinkXP::GridStyle::dottedPixel
                && ! renderIR_.useDarkCanvas && ! renderIR_.transparentBg)
            {
                const auto dot = PinkXP::pink200.withAlpha (0.35f);
                constexpr int dotStep = 8;
                for (int y = (int) clip.getY(); y < (int) clip.getBottom(); y += dotStep)
                    for (int x = (int) clip.getX() + ((y / dotStep) % 2) * (dotStep / 2);
                         x < (int) clip.getRight(); x += dotStep)
                        appendClampedQuad (glStaticBgVerts_, (float) x, (float) y, (float) x + 1.0f, (float) y + 1.0f, dot, clip);
            }

            const auto majorCol = renderIR_.gridMajorColour;
            const auto minorCol = renderIR_.gridMinorColour;

            appendGridLine (glStaticBgVerts_, clip.getX(), geom.midY, clip.getRight(), geom.midY, true, majorCol);
            appendGridLine (glStaticBgVerts_, clip.getX(), geom.midY - geom.halfH * 0.5f,
                            clip.getRight(), geom.midY - geom.halfH * 0.5f, false, minorCol);
            appendGridLine (glStaticBgVerts_, clip.getX(), geom.midY + geom.halfH * 0.5f,
                            clip.getRight(), geom.midY + geom.halfH * 0.5f, false, minorCol);
            appendGridLine (glStaticBgVerts_, clip.getX(), geom.midY - geom.halfH,
                            clip.getRight(), geom.midY - geom.halfH, false, minorCol);
            appendGridLine (glStaticBgVerts_, clip.getX(), geom.midY + geom.halfH,
                            clip.getRight(), geom.midY + geom.halfH, false, minorCol);

            appendGridLine (glStaticBgVerts_, geom.splitX, clip.getY(), geom.splitX, clip.getBottom(), true, majorCol);
            appendGridLine (glStaticBgVerts_, geom.historyRect.getCentreX(), clip.getY(),
                            geom.historyRect.getCentreX(), clip.getBottom(), false, minorCol);
            appendGridLine (glStaticBgVerts_, geom.scopeRect.getCentreX(), clip.getY(),
                            geom.scopeRect.getCentreX(), clip.getBottom(), false, minorCol);
        }

        // Subtle centre baseline across canvas
        if (renderIR_.baselineAlpha > 0.01f)
        {
            appendClampedQuad (glStaticBgVerts_, clip.getX(), geom.midY - 0.5f, clip.getRight(), geom.midY + 0.5f,
                               renderIR_.baselineColour.withAlpha (renderIR_.baselineAlpha * 0.45f), clip);
        }

        glStaticBgCanvas_     = canvas;
        glStaticBgSplitX_     = geom.splitX;
        glStaticBgAppGen_     = curAppGen;
        glStaticBgCol_        = renderIR_.bgColour.getARGB();
        glStaticGridMajCol_   = renderIR_.gridMajorColour.getARGB();
        glStaticGridMinCol_   = renderIR_.gridMinorColour.getARGB();
        glStaticBaseCol_      = renderIR_.baselineColour.getARGB();
        glStaticBaseAlpha_    = renderIR_.baselineAlpha;
        glStaticFlags_        = curBgFlags;
    }

    verts.reserve (glStaticBgVerts_.size() + histReserve + strandSegsTotal * 108u * strandPasses + 512u);
    verts.insert (verts.end(), glStaticBgVerts_.begin(), glStaticBgVerts_.end());
    if (isThemeExclusive()) emitLoom (verts);

    // 3. History rendering (Solid uses continuous vertical-gradient strip + ridge; Bars uses rigid integer-aligned gradient columns)
    if (! renderIR_.solidCols.empty())
    {
        emitSolidHistoryGl (verts, clip, effGlow);
    }
    else if (! renderIR_.bars.empty())
    {
        if (renderIR_.showDarkHalo)
        {
            for (const auto& b : renderIR_.bars)
                appendClampedQuad (verts, b.x - 1.5f, b.topY - 2.0f, b.x + b.w + 1.5f, b.botY + 2.0f,
                                   juce::Colours::black.withAlpha (0.36f * b.alpha), clip);
        }

        if (effGlow > 0.02f)
        {
            // Keep horizontal glow pad modest so neighbouring bars do not cross-stack and flicker
            const float barGlowPadX = 0.65f + 0.65f * effGlow;
            const float barGlowPadY = 2.0f + 3.5f * effGlow;
            const float barGlowA    = 0.20f * effGlow;
            for (const auto& b : renderIR_.bars)
            {
                const float gx0 = juce::jmax (clip.getX(), b.x - barGlowPadX);
                const float gx1 = juce::jmin (clip.getRight(), b.x + b.w + barGlowPadX);
                if (gx1 <= gx0)
                    continue;
                const float gr = b.glowColour.getFloatRed();
                const float gg = b.glowColour.getFloatGreen();
                const float gb = b.glowColour.getFloatBlue();
                const float ga = barGlowA * b.alpha * (0.65f + 0.35f * b.energy);
                const float ty = juce::jmax (clip.getY(), b.topY - barGlowPadY);
                const float by = juce::jmin (clip.getBottom(), b.botY + barGlowPadY);
                pushVGradQuad (verts, gx0, ty, b.topY, gx1, ty, b.topY, gr, gg, gb, 0.0f, ga, gr, gg, gb, 0.0f, ga);
                pushVGradQuad (verts, gx0, b.topY, b.botY, gx1, b.topY, b.botY, gr, gg, gb, ga, ga, gr, gg, gb, ga, ga);
                pushVGradQuad (verts, gx0, b.botY, by, gx1, b.botY, by, gr, gg, gb, ga, 0.0f, gr, gg, gb, ga, 0.0f);
            }
        }

        const float midY = geom.midY;
        for (const auto& b : renderIR_.bars)
        {
            const float lx = juce::jmax (clip.getX(), b.x);
            const float rx = juce::jmin (clip.getRight(), b.x + b.w);
            const float ty = juce::jmax (clip.getY(), b.topY);
            const float by = juce::jmin (clip.getBottom(), b.botY);
            if (rx <= lx || by <= ty)
                continue;

            const auto peakC = b.peakColour.withAlpha (b.alpha);
            const auto baseC = b.baseColour.withAlpha (b.alpha * 0.92f);

            if (ty < midY - 0.5f && by > midY + 0.5f)
            {
                pushGradQuad4 (verts, lx, ty, midY, rx, ty, midY, peakC, baseC, peakC, baseC);
                pushGradQuad4 (verts, lx, midY, by, rx, midY, by, baseC, peakC, baseC, peakC);
            }
            else if (std::abs (ty - midY) >= std::abs (by - midY))
            {
                pushGradQuad4 (verts, lx, ty, by, rx, ty, by, peakC, baseC, peakC, baseC);
            }
            else
            {
                pushGradQuad4 (verts, lx, ty, by, rx, ty, by, baseC, peakC, baseC, peakC);
            }

            // Crisp luminous peak tip cap on energetic columns
            if (b.energy > 0.16f && (by - ty) >= 5.0f)
            {
                const float capA = clamp01 (b.alpha * smoothstep (0.16f, 0.72f, b.energy) * 0.78f);
                const float capH = 1.6f;
                const auto capHi = b.tipColour.withAlpha (capA);
                const auto capLo = b.tipColour.withAlpha (capA * 0.25f);
                if (ty < midY - 2.0f)
                {
                    const float cBot = juce::jmin (midY, ty + capH);
                    pushGradQuad4 (verts, lx, ty, cBot, rx, ty, cBot, capHi, capLo, capHi, capLo);
                }
                if (by > midY + 2.0f)
                {
                    const float cTop = juce::jmax (midY, by - capH);
                    pushGradQuad4 (verts, lx, cTop, by, rx, cTop, by, capLo, capHi, capLo, capHi);
                }
            }

            if (b.hasRms)
                appendClampedQuad (verts, lx, b.rmsTopY, rx, b.rmsBotY,
                                   b.coreColour.withAlpha (clamp01 (b.alpha * 0.65f)), clip);
        }
    }


    // Precompute strand miters ONCE per active strand (shared across halo/glow/body/core passes)
    for (int si = 0; si < renderIR_.activeStrands; ++si)
        computeStrandMiters (renderIR_.strands[(size_t) si]);

    // 4. Woven strands dark halo & bloom glow passes
    if (renderIR_.showDarkHalo)
    {
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            emitStrandGl (verts, renderIR_.strands[(size_t) si], StrandPass::halo, clip);
    }

    if (effGlow > 0.02f)
    {
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            emitStrandGl (verts, renderIR_.strands[(size_t) si], StrandPass::glow, clip);
    }

    // 5. Spindle-tapered feathered Seam Glow (behind main strands)
    emitSeamGl (verts, renderIR_.seam, clip, false);

    // 6. Woven strands: main per-vertex energy ribbon + crisp optical core filament (back-to-front)
    for (int si = 0; si < renderIR_.activeStrands; ++si)
    {
        const auto& st = renderIR_.strands[(size_t) si];
        emitStrandGl (verts, st, StrandPass::body, clip);
        if (st.coreAlpha > 0.01f)
            emitStrandGl (verts, st, StrandPass::core, clip);
    }

    // 7. Crisp Loom Head laser shuttle needle + focal glint (above weave junction)
    emitSeamGl (verts, renderIR_.seam, clip, true);

    // Subtle drag feedback indicator when hovering/dragging the seam
    if (hoveringSeam || draggingSeam)
    {
        const auto hintCol = renderIR_.hintColour.withAlpha (draggingSeam ? 0.72f : 0.42f);
        appendClampedQuad (verts, geom.splitX - 0.75f, clip.getY() + 2.0f,
                           geom.splitX + 0.75f, clip.getBottom() - 2.0f, hintCol, clip);
    }

    if (isSettledSilentIR)
    {
        glSilentCachedVerts_  = verts;
        glSilentCachedIrGen_  = renderIRGen_;
        glSilentCachedCanvas_ = canvas;
        glSilentCachedAppGen_ = curAppGen;
        glSilentCachedFlags_  = silentCacheFlags;
    }

    if (! verts.empty())
        snap->segments.push_back ({ 0, (int) (verts.size() / 6), Primitive::Triangles, 0 });

    publishGlSnapshot (std::move (snap));
}

void WovenScopeModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    juce::ignoreUnused (g, canvas);
}

// ==========================================================
// CPU Fallback Path (macOS Transparent Backdrop + Hover Preview)
// ==========================================================

void WovenScopeModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const bool transparent = PinkXP::isTransparentBackdrop() && ! PinkXP::isChromaRevealed (*this);
    const bool greenScreen = PinkXP::isGreenScreenBackdrop() && ! PinkXP::isChromaRevealed (*this);

    if (greenScreen)
        g.fillAll (PinkXP::chromaKeyGreen());

    const auto canvas = getCanvasBounds (contentBounds);
    if (canvas.getWidth() < 8 || canvas.getHeight() < 8)
    {
        if (! transparent && ! greenScreen)
            PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
        return;
    }

    if (irDirty_ || renderIR_.geom.canvas != canvas)
        rebuildRenderIR (canvas);

    if (! renderIR_.geom.valid)
        return;

    const auto& geom = renderIR_.geom;
    const auto& clip = geom.inner;

    if (! transparent && ! greenScreen)
        PinkXP::Craft::drawPanelWell (g, canvas, renderIR_.bgColour, PinkXP::WellKind::canvas);

    if (isThemeExclusive())
    {
        VertexStream cloth;
        emitLoom (cloth.vertices);
        y2k::lab::paintVertexStreamCpu (g,cloth,canvas);
    }
    juce::Graphics::ScopedSaveState clipGuard (g);
    g.reduceClipRegion (clip.toNearestInt());

    // Reference grid (matches GL path using SkinTokens grid alpha + palette tint)
    if (showGrid && ! greenScreen)
    {
        const auto& tokens = PinkXP::getSkinTokens();
        const float majA = juce::jmax (0.24f, tokens.gridMajorAlpha);
        const float minA = juce::jmax (0.15f, tokens.gridMinorAlpha);
        const auto majorCol = renderIR_.gridMajorColour.withAlpha (majA);
        const auto minorCol = renderIR_.gridMinorColour.withAlpha (minA);

        if (tokens.gridStyle == PinkXP::GridStyle::dottedPixel
            && ! renderIR_.useDarkCanvas && ! transparent)
        {
            const auto dotCol = PinkXP::pink200.withAlpha (0.35f);
            constexpr int dotStep = 8;
            const auto clipInt = clip.toNearestInt();
            if ((juce::int64) clipInt.getWidth() * (juce::int64) clipInt.getHeight() > 200000)
            {
                const int y0 = (int) clip.getY();
                const int x0 = (int) clip.getX();
                const int parity0 = ((y0 / dotStep) % 2) * (dotStep / 2);
                const int parity1 = (((y0 + dotStep) / dotStep) % 2) * (dotStep / 2);
                juce::Image tile (juce::Image::ARGB, 8, 16, true, juce::SoftwareImageType());
                {
                    juce::Graphics tg (tile);
                    tg.setColour (dotCol);
                    tg.fillRect (parity0, 0, 1, 1);
                    tg.fillRect (parity1, 8, 1, 1);
                }
                juce::Graphics::ScopedSaveState ss (g);
                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                g.setFillType (juce::FillType (tile, juce::AffineTransform::translation ((float) x0, (float) y0)));
                g.fillRect (clipInt);
            }
            else
            {
                g.setColour (dotCol);
                for (int y = (int) clip.getY(); y < (int) clip.getBottom(); y += dotStep)
                    for (int x = (int) clip.getX() + ((y / dotStep) % 2) * (dotStep / 2);
                         x < (int) clip.getRight(); x += dotStep)
                        g.fillRect (x, y, 1, 1);
            }
        }

        const float dashLens[2] = { 3.0f, 3.0f };
        auto drawDashed = [&] (float x0, float y0, float x1, float y1)
        {
            g.drawDashedLine (juce::Line<float> (x0, y0, x1, y1), dashLens, 2, 1.0f);
        };

        g.setColour (majorCol);
        g.drawHorizontalLine (juce::roundToInt (geom.midY), clip.getX(), clip.getRight());
        g.drawVerticalLine (juce::roundToInt (geom.splitX), clip.getY(), clip.getBottom());

        g.setColour (minorCol);
        drawDashed (clip.getX(), geom.midY - geom.halfH * 0.5f, clip.getRight(), geom.midY - geom.halfH * 0.5f);
        drawDashed (clip.getX(), geom.midY + geom.halfH * 0.5f, clip.getRight(), geom.midY + geom.halfH * 0.5f);
        drawDashed (clip.getX(), geom.midY - geom.halfH,        clip.getRight(), geom.midY - geom.halfH);
        drawDashed (clip.getX(), geom.midY + geom.halfH,        clip.getRight(), geom.midY + geom.halfH);
        drawDashed (geom.historyRect.getCentreX(), clip.getY(), geom.historyRect.getCentreX(), clip.getBottom());
        drawDashed (geom.scopeRect.getCentreX(),   clip.getY(), geom.scopeRect.getCentreX(),   clip.getBottom());
    }

    // Subtle baseline
    if (renderIR_.baselineAlpha > 0.01f)
    {
        g.setColour (renderIR_.baselineColour.withAlpha (renderIR_.baselineAlpha * 0.45f));
        g.fillRect (clip.getX(), geom.midY - 0.5f, clip.getWidth(), 1.0f);
    }

    const juce::int64 swCanvasArea = (juce::int64) canvas.getWidth() * (juce::int64) canvas.getHeight();
    const bool offlineTarget   = isSoftwarePaintTarget();
    const bool enlargedHiFiCpu = offlineTarget || (swCanvasArea > 360000);

    auto drawStrandCpu = [&] (const StrandIR& st, StrandPass pass)
    {
        const int n = (int) st.pts.size();
        if (n < 2)
            return;

        float baseAlpha = 0.0f;
        float strokeW   = st.width;
        if (pass == StrandPass::halo)
        {
            baseAlpha = 0.36f * st.alpha;
            strokeW   = st.width + 4.2f;
        }
        else if (pass == StrandPass::glow)
        {
            baseAlpha = clamp01 (0.18f * renderIR_.effectiveGlow * st.alpha);
            strokeW   = st.glowWidth;
        }
        else if (pass == StrandPass::core)
        {
            if (st.coreAlpha <= 0.01f)
                return;
            baseAlpha = clamp01 (st.alpha * st.coreAlpha);
            strokeW   = juce::jmax (0.85f, st.width * 0.42f);
        }
        else
        {
            baseAlpha = st.alpha;
            strokeW   = st.width;
        }

        if (baseAlpha <= 0.004f)
            return;

        const int kChunk = enlargedHiFiCpu ? 4 : 6;
        const juce::PathStrokeType strandStroke (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path path;
        path.preallocateSpace ((kChunk + 2) * 3);
        for (int i = 0; i < n - 1; i += kChunk)
        {
            const int end = juce::jmin (n - 1, i + kChunk);
            float avgA = 0.0f, avgE = 0.0f;
            const int cnt = end - i + 1;
            for (int k = i; k <= end; ++k)
            {
                avgA += st.pts[(size_t) k].a;
                avgE += st.pts[(size_t) k].energy;
            }
            avgA /= (float) cnt;
            avgE /= (float) cnt;
            if (avgA <= 0.005f)
                continue;

            path.clear();
            path.startNewSubPath (st.pts[(size_t) i].x, st.pts[(size_t) i].y);
            for (int k = i + 1; k <= end; ++k)
                path.lineTo (st.pts[(size_t) k].x, st.pts[(size_t) k].y);

            juce::Colour col;
            if (pass == StrandPass::halo)
                col = juce::Colours::black.withAlpha (clamp01 (baseAlpha * avgA));
            else if (pass == StrandPass::glow)
                col = st.glowColour.interpolatedWith (st.highColour, 0.35f * avgE)
                                   .withAlpha (clamp01 (baseAlpha * avgA * (0.72f + 0.36f * avgE)));
            else if (pass == StrandPass::core)
                col = st.coreColour.withAlpha (clamp01 (baseAlpha * avgA * (0.44f + 0.56f * avgE)));
            else
                col = st.lowColour.interpolatedWith (st.highColour, avgE)
                                  .withAlpha (clamp01 (baseAlpha * avgA));

            g.setColour (col);
            g.strokePath (path, strandStroke);
        }
    };

    const float effGlow = renderIR_.effectiveGlow;

    // History rendering (CPU mirrors GL vertical-gradient Solid + ridge contour & gradient Bars)
    if (! renderIR_.solidCols.empty())
    {
        const auto& cols = renderIR_.solidCols;
        const int n = (int) cols.size();
        const int kChunk = enlargedHiFiCpu
                               ? ((offlineTarget || swCanvasArea <= 2200000) ? 1 : 2)
                               : 3;
        juce::Path scratchPoly, topRidge, botRidge;
        scratchPoly.preallocateSpace ((kChunk * 2 + 4) * 3);
        topRidge.preallocateSpace ((kChunk + 2) * 3);
        botRidge.preallocateSpace ((kChunk + 2) * 3);
        const juce::PathStrokeType ridgeStroke (1.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        auto drawSolidChunk = [&] (int i0, int i1, float expandY, juce::Colour colOverride,
                                   bool useOverride, float alphaMul, bool rmsOnly, bool useVGrad)
        {
            scratchPoly.clear();
            float minY = geom.midY, maxY = geom.midY;
            scratchPoly.startNewSubPath (cols[(size_t) i0].x,
                                         (rmsOnly ? cols[(size_t) i0].rmsTopY : cols[(size_t) i0].topY) - expandY);
            for (int k = i0; k <= i1; ++k)
            {
                const float ty = (rmsOnly ? cols[(size_t) k].rmsTopY : cols[(size_t) k].topY) - expandY;
                const float by = (rmsOnly ? cols[(size_t) k].rmsBotY : cols[(size_t) k].botY) + expandY;
                if (k > i0)
                    scratchPoly.lineTo (cols[(size_t) k].x, ty);
                if (ty < minY) minY = ty;
                if (by > maxY) maxY = by;
            }
            for (int k = i1; k >= i0; --k)
                scratchPoly.lineTo (cols[(size_t) k].x,
                                    (rmsOnly ? cols[(size_t) k].rmsBotY : cols[(size_t) k].botY) + expandY);
            scratchPoly.closeSubPath();

            const int mid = (i0 + i1) / 2;
            const bool pairBlend = enlargedHiFiCpu && (i1 == i0 + 1)
                                && (rmsOnly ? (cols[(size_t) i0].hasRms && cols[(size_t) i1].hasRms)
                                            : (cols[(size_t) i0].active && cols[(size_t) i1].active));
            const juce::Colour peakCol = pairBlend
                                             ? cols[(size_t) i0].peakColour.interpolatedWith (cols[(size_t) i1].peakColour, 0.5f)
                                             : cols[(size_t) mid].peakColour;
            const juce::Colour baseCol = pairBlend
                                             ? cols[(size_t) i0].baseColour.interpolatedWith (cols[(size_t) i1].baseColour, 0.5f)
                                             : cols[(size_t) mid].baseColour;
            const juce::Colour coreCol = pairBlend
                                             ? cols[(size_t) i0].coreColour.interpolatedWith (cols[(size_t) i1].coreColour, 0.5f)
                                             : cols[(size_t) mid].coreColour;

            float sumA = 0.0f;
            int   cntA = 0;
            for (int k = i0; k <= i1; ++k)
            {
                if (rmsOnly ? cols[(size_t) k].hasRms : cols[(size_t) k].active)
                {
                    sumA += cols[(size_t) k].alpha;
                    ++cntA;
                }
            }
            const float avgA = (cntA > 0 ? (sumA / (float) cntA) : 0.0f) * alphaMul;
            if (avgA <= 0.005f)
                return;

            if (rmsOnly && (maxY - minY) > 2.0f)
            {
                const float midFrac = clamp01 ((geom.midY - minY) / (maxY - minY));
                juce::ColourGradient grad (coreCol.withAlpha (0.0f), 0.0f, minY,
                                           coreCol.withAlpha (0.0f), 0.0f, maxY, false);
                grad.addColour (midFrac, coreCol.withAlpha (clamp01 (avgA)));
                g.setGradientFill (grad);
            }
            else if (useVGrad && (maxY - minY) > 2.0f)
            {
                const float midFrac = clamp01 ((geom.midY - minY) / (maxY - minY));
                juce::ColourGradient grad (peakCol.withAlpha (clamp01 (avgA)), 0.0f, minY,
                                           peakCol.withAlpha (clamp01 (avgA)), 0.0f, maxY, false);
                grad.addColour (midFrac, baseCol.withAlpha (clamp01 (avgA * 0.90f)));
                g.setGradientFill (grad);
            }
            else
            {
                const auto base = useOverride ? colOverride
                                              : (rmsOnly ? coreCol : peakCol);
                g.setColour (base.withAlpha (clamp01 (avgA)));
            }
            g.fillPath (scratchPoly);
        };

        for (int i = 0; i < n - 1; i += kChunk)
        {
            const int end = juce::jmin (n - 1, i + kChunk);
            bool anyActive = false;
            bool anyRms    = false;
            for (int k = i; k <= end; ++k)
            {
                anyActive = anyActive || cols[(size_t) k].active;
                anyRms    = anyRms || cols[(size_t) k].hasRms;
            }
            if (! anyActive)
                continue;

            if (renderIR_.showDarkHalo)
                drawSolidChunk (i, end, 2.4f, juce::Colours::black, true, 0.34f, false, false);
            if (effGlow > 0.02f)
                drawSolidChunk (i, end, 2.5f + 4.2f * effGlow, {}, false, 0.22f * effGlow, false, false);
            drawSolidChunk (i, end, 0.0f, {}, false, 1.0f, false, true);
            if (showRms && anyRms)
                drawSolidChunk (i, end, 0.0f, {}, false, 0.42f, true, false);

            // Crisp luminous ridge contour along top & bottom envelope
            const int mid = (i + end) / 2;
            const auto& mc = cols[(size_t) mid];
            const bool pairBlend = enlargedHiFiCpu && (end == i + 1)
                                && cols[(size_t) i].active && cols[(size_t) end].active;
            const float effAlpha  = pairBlend ? 0.5f * (cols[(size_t) i].alpha  + cols[(size_t) end].alpha)  : mc.alpha;
            const float effEnergy = pairBlend ? 0.5f * (cols[(size_t) i].energy + cols[(size_t) end].energy) : mc.energy;
            const juce::Colour contourCol = pairBlend
                                                ? cols[(size_t) i].contourColour.interpolatedWith (cols[(size_t) end].contourColour, 0.5f)
                                                : mc.contourColour;
            const float ridgeA = clamp01 (effAlpha * (0.44f + 0.54f * effEnergy));
            if (ridgeA > 0.01f)
            {
                topRidge.clear();
                botRidge.clear();
                topRidge.startNewSubPath (cols[(size_t) i].x, cols[(size_t) i].topY);
                botRidge.startNewSubPath (cols[(size_t) i].x, cols[(size_t) i].botY);
                for (int k = i + 1; k <= end; ++k)
                {
                    topRidge.lineTo (cols[(size_t) k].x, cols[(size_t) k].topY);
                    botRidge.lineTo (cols[(size_t) k].x, cols[(size_t) k].botY);
                }
                g.setColour (contourCol.withAlpha (ridgeA));
                g.strokePath (topRidge, ridgeStroke);
                g.strokePath (botRidge, ridgeStroke);
            }
        }
    }
    else if (! renderIR_.bars.empty())
    {
        if (renderIR_.showDarkHalo)
        {
            for (const auto& b : renderIR_.bars)
            {
                g.setColour (juce::Colours::black.withAlpha (0.34f * b.alpha));
                g.fillRect (b.x - 1.5f, b.topY - 2.0f, b.w + 3.0f, (b.botY - b.topY) + 4.0f);
            }
        }
        if (effGlow > 0.02f)
        {
            const float padX = 0.65f + 0.65f * effGlow;
            const float padY = 2.0f + 3.5f * effGlow;
            const float ga   = 0.16f * effGlow;
            for (const auto& b : renderIR_.bars)
            {
                g.setColour (b.glowColour.withAlpha (ga * b.alpha * (0.65f + 0.35f * b.energy)));
                g.fillRect (b.x - padX, b.topY - padY, b.w + padX * 2.0f, (b.botY - b.topY) + padY * 2.0f);
            }
        }
        for (const auto& b : renderIR_.bars)
        {
            const float h = b.botY - b.topY;
            if (h > 2.5f && b.topY < geom.midY && b.botY > geom.midY)
            {
                const float midFrac = clamp01 ((geom.midY - b.topY) / h);
                juce::ColourGradient grad (b.peakColour.withAlpha (b.alpha), b.x, b.topY,
                                           b.peakColour.withAlpha (b.alpha), b.x, b.botY, false);
                grad.addColour (midFrac, b.baseColour.withAlpha (b.alpha * 0.92f));
                g.setGradientFill (grad);
            }
            else
            {
                g.setColour (b.peakColour.withAlpha (b.alpha));
            }
            g.fillRect (b.x, b.topY, b.w, h);

            if (b.energy > 0.16f && h >= 5.0f)
            {
                const float capA = clamp01 (b.alpha * smoothstep (0.16f, 0.72f, b.energy) * 0.72f);
                g.setColour (b.tipColour.withAlpha (capA));
                if (b.topY < geom.midY - 2.0f)
                    g.fillRect (b.x, b.topY, b.w, 1.5f);
                if (b.botY > geom.midY + 2.0f)
                    g.fillRect (b.x, b.botY - 1.5f, b.w, 1.5f);
            }

            if (b.hasRms)
            {
                g.setColour (b.coreColour.withAlpha (clamp01 (b.alpha * 0.65f)));
                g.fillRect (b.x, b.rmsTopY, b.w, b.rmsBotY - b.rmsTopY);
            }
        }
    }

    // Woven strands halo & glow passes
    if (renderIR_.showDarkHalo)
    {
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            drawStrandCpu (renderIR_.strands[(size_t) si], StrandPass::halo);
    }

    if (effGlow > 0.02f)
    {
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            drawStrandCpu (renderIR_.strands[(size_t) si], StrandPass::glow);
    }

    // Spindle-tapered feathered Seam glow (behind main strands)
    if (renderIR_.seam.showGlow)
    {
        const auto& sm = renderIR_.seam;
        const float span = sm.botY - sm.topY;
        if (span >= 2.0f)
        {
            const float peakA = sm.glowColour.getFloatAlpha();
            constexpr int kBands = 6;
            for (int bi = 0; bi < kBands; ++bi)
            {
                const float u0 = (float) bi / (float) kBands;
                const float u1 = (float) (bi + 1) / (float) kBands;
                const float uc = 0.5f * (u0 + u1);
                const float taper = std::sin (uc * juce::MathConstants<float>::pi);
                const float by0 = sm.topY + u0 * span;
                const float by1 = sm.topY + u1 * span;
                const auto  c0  = sm.glowColour.withAlpha (0.0f);
                const auto  cMid = sm.glowColour.withAlpha (peakA * taper);
                juce::ColourGradient hg (c0, sm.x - sm.glowHalfW, by0,
                                         c0, sm.x + sm.glowHalfW, by0, false);
                hg.addColour (0.35, sm.glowColour.withAlpha (peakA * taper * 0.46f));
                hg.addColour (0.50, cMid);
                hg.addColour (0.65, sm.glowColour.withAlpha (peakA * taper * 0.46f));
                g.setGradientFill (hg);
                g.fillRect (sm.x - sm.glowHalfW, by0, sm.glowHalfW * 2.0f, (by1 - by0) + 0.5f);
            }
        }
    }

    // Main woven strands + crisp optical core filament
    for (int si = 0; si < renderIR_.activeStrands; ++si)
    {
        const auto& st = renderIR_.strands[(size_t) si];
        drawStrandCpu (st, StrandPass::body);
        if (st.coreAlpha > 0.01f)
            drawStrandCpu (st, StrandPass::core);
    }

    // Crisp tapered Loom Head needle (above weave junction)
    if (renderIR_.seam.showNeedle)
    {
        const auto& sm = renderIR_.seam;
        const float span = sm.botY - sm.topY;
        if (span >= 2.0f)
        {
            juce::ColourGradient vg (sm.coreColour.withAlpha (0.0f), sm.x, sm.topY,
                                     sm.coreColour.withAlpha (0.0f), sm.x, sm.botY, false);
            vg.addColour (0.24, sm.coreColour.withMultipliedAlpha (0.86f));
            vg.addColour (0.50, sm.coreColour);
            vg.addColour (0.76, sm.coreColour.withMultipliedAlpha (0.86f));
            g.setGradientFill (vg);
            g.fillRect (sm.x - sm.coreHalfW, sm.topY, sm.coreHalfW * 2.0f, span);
        }
    }

    // Seam drag feedback line
    if (hoveringSeam || draggingSeam)
    {
        g.setColour (renderIR_.hintColour.withAlpha (draggingSeam ? 0.72f : 0.42f));
        g.fillRect (geom.splitX - 0.75f, clip.getY() + 2.0f, 1.5f, clip.getHeight() - 4.0f);
    }
}

void WovenScopeModule::markVisualDirtyAndRequestFrame()
{
    irDirty_ = true;
    steadySilentSnapshotPublished_ = false;
    if (wantsGlSnapshot())
        buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaintFrameContent();
}
