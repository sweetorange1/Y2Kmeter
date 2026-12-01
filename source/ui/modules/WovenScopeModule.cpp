#include "source/ui/modules/WovenScopeModule.h"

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

    // 12-semitone chroma colour (compatible with both light and dark themes)
    juce::Colour pitchNoteToColour (float noteNumber, float confidence, juce::Colour fallback)
    {
        const float conf = clamp01 (confidence);
        if (conf < 0.12f)
            return fallback;

        float pc = std::fmod (noteNumber, 12.0f);
        if (pc < 0.0f)
            pc += 12.0f;
        const float hue = pc / 12.0f;
        const bool  darkBg = PinkXP::content.getPerceivedBrightness() < 0.45f;
        const float sat = darkBg ? 0.78f : 0.72f;
        const float val = darkBg ? 0.96f : 0.80f;
        const auto  chromaCol = juce::Colour::fromHSV (hue, sat, val, 1.0f);
        const float mix = smoothstep (0.12f, 0.55f, conf);
        return fallback.interpolatedWith (chromaCol, mix);
    }

    // Liang-Barsky segment clipping to rectangle (strict GL clipping, no glScissor in GlDirectRenderer)
    bool clipSegmentToRect (float& x0, float& y0, float& x1, float& y1,
                            float& a0, float& a1,
                            const juce::Rectangle<float>& r) noexcept
    {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        float t0 = 0.0f;
        float t1 = 1.0f;

        auto clipEdge = [&] (float p, float q) noexcept -> bool
        {
            if (std::abs (p) < 1.0e-8f)
                return q >= 0.0f;
            const float ratio = q / p;
            if (p < 0.0f)
            {
                if (ratio > t1) return false;
                if (ratio > t0) t0 = ratio;
            }
            else
            {
                if (ratio < t0) return false;
                if (ratio < t1) t1 = ratio;
            }
            return true;
        };

        if (! clipEdge (-dx, x0 - r.getX()))      return false;
        if (! clipEdge ( dx, r.getRight() - x0))  return false;
        if (! clipEdge (-dy, y0 - r.getY()))      return false;
        if (! clipEdge ( dy, r.getBottom() - y0)) return false;

        if (t1 < 1.0f)
        {
            const float na1 = a0 + (a1 - a0) * t1;
            x1 = x0 + dx * t1;
            y1 = y0 + dy * t1;
            a1 = na1;
        }
        if (t0 > 0.0f)
        {
            const float na0 = a0 + (a1 - a0) * t0;
            x0 = x0 + dx * t0;
            y0 = y0 + dy * t0;
            a0 = na0;
        }
        return true;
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

    // Slot role stagger multipliers so homogeneous 1+1+1 stacking creates rich interwoven layers
    constexpr float kSlotTimeMult[WovenScopeModule::kNumLayers]   = { 1.00f, 1.42f, 0.66f };
    constexpr float kSlotWidthMult[WovenScopeModule::kNumLayers]  = { 1.00f, 1.24f, 0.74f };
    constexpr float kSlotSmoothBias[WovenScopeModule::kNumLayers] = { 0.00f, 0.22f, -0.16f };
    constexpr float kSlotStrideMult[WovenScopeModule::kNumLayers] = { 1.00f, 1.37f, 0.73f };
    constexpr float kSlotPhaseShift[WovenScopeModule::kNumLayers] = { 0.00f, 0.31f, 0.67f };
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
    liveSync.prepare (cachedSampleRate);
    bandSplitter.prepare (cachedSampleRate);
    splitterSampleRate = cachedSampleRate;

    updateSamplesPerColumn();
    resetAccumulator();

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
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

void WovenScopeModule::updateSpectrumRetention()
{
    const bool want = (colorMode == ColorMode::pitch);
    if (want == spectrumRetained)
        return;

    if (want)
        hub.retain (AnalyserHub::Kind::Spectrum);
    else
        hub.release (AnalyserHub::Kind::Spectrum);
    spectrumRetained = want;
}

// ==========================================================
// Persistence & Control Drawer
// ==========================================================

juce::ValueTree WovenScopeModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("stylePreset",     (int) stylePreset,       nullptr);
    s.setProperty ("colorMode",       (int) colorMode,         nullptr);
    s.setProperty ("oledTint",        (int) oledTint,          nullptr);
    s.setProperty ("darkHalo",        darkHalo,                nullptr);

    for (int i = 0; i < kNumLayers; ++i)
    {
        const juce::String p = "layer" + juce::String (i + 1);
        s.setProperty (p + "Mode",    (int) layers[(size_t) i].mode,      nullptr);
        s.setProperty (p + "Scale",   (double) layers[(size_t) i].scale,  nullptr);
        s.setProperty (p + "Opacity", (double) layers[(size_t) i].opacity,nullptr);
        s.setProperty (p + "Invert",  layers[(size_t) i].invertY,         nullptr);
    }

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

    if (state.hasProperty ("colorMode"))
        setColorMode ((ColorMode) juce::jlimit (0, 2, (int) state.getProperty ("colorMode")));
    if (state.hasProperty ("oledTint"))
        setOledTint ((OledTint) juce::jlimit (0, 4, (int) state.getProperty ("oledTint")));
    if (state.hasProperty ("darkHalo"))
        setDarkHalo ((bool) state.getProperty ("darkHalo"));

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
            setLayerInvert (i, (bool) state.getProperty (p + "Invert"));
    }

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
        stylePreset = (StylePreset) juce::jlimit (0, 3, (int) state.getProperty ("stylePreset"));

    applyingPreset_ = false;
    refreshControlPanel();
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // ---- Style & Colours ----
    out.push_back (ParamDef::choice ("stylePreset", "Style preset",
        { "Custom", "Theme Ribbon", "OLED Loom", "Triple Weave" },
        "Quick visual starting points. Tweaking any control below switches back to Custom.")
        .in ("Style"));

    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
        { "Theme", "OLED High-Contrast", "Pitch" },
        "Theme follows the active Y2Kmeter skin. OLED uses high-contrast monochrome hardware lighting. Pitch maps musical note chroma.")
        .in ("Style"));

    out.push_back (ParamDef::choice ("oledTint", "OLED phosphor",
        { "Pure White", "Warm White", "Amber", "Phosphor Green", "Ice Cyan" },
        "High-contrast monochrome tint used in OLED mode.")
        .in ("Style").when ([this] { return colorMode == ColorMode::oled; }));

    out.push_back (ParamDef::toggle ("darkHalo", "Transparent dark halo",
        "Add a subtle dark shadow halo behind bright OLED traces in transparent backdrop mode so they stay legible on light wallpapers.")
        .in ("Style").when ([this] { return colorMode == ColorMode::oled; }));

    out.push_back (ParamDef::slider ("glowIntensity", "Glow", 0.0, 1.0, 0.05, "",
        "Luminous bloom shared by both waveform history and woven strands.")
        .in ("Style"));

    // ---- Stackable Weave Layers (1+2+3 or 1+1+1) ----
    const juce::StringArray layerChoices { "Off", "Trail", "Band", "Cycle", "Stereo" };
    for (int i = 0; i < kNumLayers; ++i)
    {
        const juce::String idxStr = juce::String (i + 1);
        const juce::String p = "layer" + idxStr;
        out.push_back (ParamDef::choice (p + "Mode", "Weave layer " + idxStr,
            layerChoices,
            "Stackable weave layer. Combine different modes (1+2+3) or repeat the same mode (1+1+1) with automatic role stagger.")
            .in ("Weave Layers"));

        out.push_back (ParamDef::slider (p + "Scale", "Layer " + idxStr + " scale", 0.40, 2.20, 0.05, " x",
            "Time-window & weave cadence multiplier for this layer.", 1.0)
            .in ("Weave Layers").when ([this, i] { return layers[(size_t) i].mode != LayerMode::off; }));

        out.push_back (ParamDef::slider (p + "Opacity", "Layer " + idxStr + " weight", 0.10, 1.00, 0.05, "",
            "Relative opacity of this weave layer (auto energy-normalized when stacking multiple layers).")
            .in ("Weave Layers").when ([this, i] { return layers[(size_t) i].mode != LayerMode::off; }));

        out.push_back (ParamDef::toggle (p + "Invert", "Layer " + idxStr + " flip Y",
            "Mirror this weave layer vertically across the horizontal zero line to create symmetric helix-like braiding.")
            .in ("Weave Layers").when ([this, i] { return layers[(size_t) i].mode != LayerMode::off; }));
    }

    // ---- Weave Feel ----
    out.push_back (ParamDef::choice ("syncMode", "Time flow",
        { "Flow", "Pitch" },
        "Flow streams right-to-left seamlessly into the waveform history. Pitch locks wave phase using autocorrelation.")
        .in ("Weave"));

    out.push_back (ParamDef::slider ("strandCount", "Strands", 2.0, 6.0, 1.0, "",
        "Number of intertwined strands drawn by Trail / Cycle layers.")
        .in ("Weave"));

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

    // ---- Seam & Layout ----
    out.push_back (ParamDef::choice ("seamStyle", "Seam transition",
        { "Crisp", "Smooth", "Loom Head" },
        "Crisp: sharp hardware junction. Smooth: cross-dissolve morph zone. Loom Head: luminous breathing scan needle at the seam.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::slider ("splitRatio", "Split ratio", 0.20, 0.80, 0.01, "",
        "Horizontal split between waveform history and woven scope. You can also drag the seam directly on the canvas.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::slider ("seamWidth", "Seam blend width", 12.0, 72.0, 2.0, " px",
        "Width of the smooth cross-dissolve transition zone around the seam.")
        .in ("Seam & Layout").when ([this] { return seamStyle == SeamStyle::smooth; }));

    out.push_back (ParamDef::slider ("loomNeedleWidth", "Needle width", 0.5, 8.0, 0.5, " px",
        "Horizontal thickness of the glowing Loom Head needle at the seam.")
        .in ("Seam & Layout").when ([this] { return seamStyle == SeamStyle::loomHead; }));

    out.push_back (ParamDef::toggle ("seamGlow", "Seam glow",
        "Add a subtle luminous bond where the woven strands meet the waveform history.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::toggle ("mirror", "Mirror layout",
        "Swap sides: put the woven oscilloscope on the left and scrolling history on the right.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::toggle ("edgeFade", "Edge fade",
        "Softly taper the outer left and right edges for a borderless floating-instrument feel.")
        .in ("Seam & Layout"));

    out.push_back (ParamDef::toggle ("showGrid", "Reference grid",
        "Show subtle zero-line and quarter dividers.")
        .in ("Seam & Layout"));

    // ---- History & Gain ----
    out.push_back (ParamDef::choice ("historyStyle", "History style",
        { "Bars", "Solid" },
        "Bars: high-contrast hardware OLED vertical bars. Solid: continuous filled waveform envelope.")
        .in ("History & Gain"));

    out.push_back (ParamDef::slider ("speed", "Scroll speed",
        (double) kMinPixelsPerSecond, (double) kMaxPixelsPerSecond, 5.0, " px/s",
        "Scrolling speed of the waveform history side.", 120.0)
        .in ("History & Gain"));

    out.push_back (ParamDef::toggle ("symmetric", "Symmetric history",
        "Mirror waveform history peaks symmetrically above and below centre.")
        .in ("History & Gain"));

    out.push_back (ParamDef::toggle ("showRms", "RMS inner core",
        "Overlay a brighter inner RMS energy core inside the waveform history.")
        .in ("History & Gain"));

    out.push_back (ParamDef::toggle ("autoGain", "Auto gain",
        "Smoothly normalizes quiet and loud passages so both history and woven strands stay expressive.")
        .in ("History & Gain"));

    out.push_back (ParamDef::slider ("gainDb", "Vertical zoom", -12.0, 18.0, 1.0, " dB",
        "Unified vertical gain applied equally to both waveform history and woven strands.")
        .in ("History & Gain"));

    out.push_back (ParamDef::slider ("floorDb", "Noise gate", -90.0, -30.0, 2.0, " dB",
        "Quiet passages below this level fade cleanly out of the waveform history.")
        .in ("History & Gain"));
}

double WovenScopeModule::getParamValue (const juce::String& id) const
{
    if (id == "stylePreset")   return (double) (int) stylePreset;
    if (id == "colorMode")     return (double) (int) colorMode;
    if (id == "oledTint")      return (double) (int) oledTint;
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
    if (id == "seamGlow")     return seamGlow ? 1.0 : 0.0;
    if (id == "mirror")       return mirror ? 1.0 : 0.0;
    if (id == "edgeFade")     return edgeFade ? 1.0 : 0.0;
    if (id == "showGrid")     return showGrid ? 1.0 : 0.0;

    if (id == "historyStyle") return (double) (int) historyStyle;
    if (id == "speed")        return (double) pixelsPerSecond;
    if (id == "symmetric")    return symmetric ? 1.0 : 0.0;
    if (id == "showRms")      return showRms ? 1.0 : 0.0;
    if (id == "autoGain")     return autoGain ? 1.0 : 0.0;
    if (id == "gainDb")       return (double) gainDb;
    if (id == "floorDb")      return (double) floorDb;
    return 0.0;
}

void WovenScopeModule::setParamValue (const juce::String& id, double v)
{
    if (id == "stylePreset")
    {
        applyStylePreset ((StylePreset) juce::jlimit (0, 3, juce::roundToInt (v)), true);
        return;
    }

    if      (id == "colorMode")     setColorMode ((ColorMode) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "oledTint")      setOledTint ((OledTint) juce::jlimit (0, 4, juce::roundToInt (v)));
    else if (id == "darkHalo")      setDarkHalo (v >= 0.5);
    else if (id == "glowIntensity") setGlowIntensity ((float) v);
    else if (id == "syncMode")      setSyncMode ((SyncMode) juce::jlimit (0, 1, juce::roundToInt (v)));
    else if (id == "strandCount")   setStrandCount (juce::roundToInt (v));
    else if (id == "smoothness")    setSmoothness ((float) v);
    else if (id == "lineWidth")       setLineWidth ((float) v);
    else if (id == "scopeHeight")     setScopeHeight ((float) v);
    else if (id == "scopeTimeMs")     setScopeTimeMs ((float) v);
    else if (id == "seamStyle")       setSeamStyle ((SeamStyle) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "splitRatio")      setSplitRatio ((float) v);
    else if (id == "seamWidth")       setSeamWidth ((float) v);
    else if (id == "loomNeedleWidth") setLoomNeedleWidth ((float) v);
    else if (id == "seamGlow")      setSeamGlow (v >= 0.5);
    else if (id == "mirror")        setMirror (v >= 0.5);
    else if (id == "edgeFade")      setEdgeFade (v >= 0.5);
    else if (id == "showGrid")      setShowGrid (v >= 0.5);
    else if (id == "historyStyle")  setHistoryStyle ((HistoryStyle) juce::jlimit (0, 1, juce::roundToInt (v)));
    else if (id == "speed")         setPixelsPerSec ((float) v);
    else if (id == "symmetric")     setSymmetric (v >= 0.5);
    else if (id == "showRms")       setShowRms (v >= 0.5);
    else if (id == "autoGain")      setAutoGain (v >= 0.5);
    else if (id == "gainDb")        setGainDb ((float) v);
    else if (id == "floorDb")       setFloorDb ((float) v);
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

    if (preset == StylePreset::themeRibbon)
    {
        colorMode     = ColorMode::theme;
        historyStyle  = HistoryStyle::solid;
        symmetric     = true;
        showRms       = true;
        seamStyle     = SeamStyle::smooth;
        seamWidth     = 42.0f;
        seamGlow      = true;
        edgeFade      = true;
        syncMode      = SyncMode::flow;
        strandCount     = 4;
        smoothness      = 0.58f;
        lineWidth       = 1.8f;
        scopeHeight     = 0.90f;
        scopeTimeMs     = 20.0f;
        loomNeedleWidth = 1.7f;
        glowIntensity   = 0.50f;
        autoGain        = true;
        layers[0]     = { LayerMode::trail, 1.00f, 1.00f, false };
        layers[1]     = { LayerMode::trail, 1.40f, 0.68f, false };
        layers[2]     = { LayerMode::off,   0.70f, 0.60f, false };
    }
    else if (preset == StylePreset::oledLoom)
    {
        colorMode       = ColorMode::oled;
        oledTint        = OledTint::pureWhite;
        darkHalo        = true;
        historyStyle    = HistoryStyle::bars;
        symmetric       = true;
        showRms         = false;
        seamStyle       = SeamStyle::crisp;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::flow;
        strandCount     = 4;
        smoothness      = 0.52f;
        lineWidth       = 1.9f;
        scopeHeight     = 0.68f;
        scopeTimeMs     = 22.0f;
        loomNeedleWidth = 1.7f;
        glowIntensity   = 0.72f;
        autoGain        = true;
        layers[0]     = { LayerMode::trail, 1.00f, 1.00f, false };
        layers[1]     = { LayerMode::trail, 1.38f, 0.74f, false };
        layers[2]     = { LayerMode::off,   0.68f, 0.65f, false };
    }
    else if (preset == StylePreset::tripleWeave)
    {
        colorMode       = ColorMode::theme;
        historyStyle    = HistoryStyle::bars;
        symmetric       = true;
        showRms         = true;
        seamStyle       = SeamStyle::loomHead;
        seamGlow        = true;
        edgeFade        = true;
        syncMode        = SyncMode::flow;
        strandCount     = 4;
        smoothness      = 0.45f;
        lineWidth       = 1.7f;
        scopeHeight     = 0.95f;
        scopeTimeMs     = 20.0f;
        loomNeedleWidth = 2.0f;
        glowIntensity   = 0.62f;
        autoGain      = true;
        layers[0]     = { LayerMode::trail,  1.00f, 1.00f, false };
        layers[1]     = { LayerMode::band,   1.15f, 0.85f, false };
        layers[2]     = { LayerMode::stereo, 0.85f, 0.78f, false };
    }

    updateSpectrumRetention();
    applyingPreset_ = false;
    markVisualDirtyAndRequestFrame();
    if (notify)
        refreshControlPanel();
}

// ==========================================================
// Individual Parameter Setters
// ==========================================================

void WovenScopeModule::setColorMode (ColorMode m)
{
    if (colorMode == m) return;
    colorMode = m;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
    updateSpectrumRetention();
    markVisualDirtyAndRequestFrame();
}

void WovenScopeModule::setOledTint (OledTint t)
{
    if (oledTint == t) return;
    oledTint = t;
    if (! applyingPreset_) stylePreset = StylePreset::custom;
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

void WovenScopeModule::setPixelsPerSec (float pxPerSec)
{
    const float c = juce::jlimit (kMinPixelsPerSecond, kMaxPixelsPerSecond, pxPerSec);
    if (std::abs (pixelsPerSecond - c) < 1.0e-3f) return;
    pixelsPerSecond = c;
    updateSamplesPerColumn();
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
    return content.reduced (1);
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

    g.splitX = g.inner.getX() + g.inner.getWidth() * juce::jlimit (0.20f, 0.80f, splitRatio);
    g.midY   = g.inner.getCentreY();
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
    const auto canvas = getCanvasBounds (getContentBounds());
    if (! canvas.reduced (4).contains (pos) || getControlDrawerBounds().contains (pos))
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
        if (wantsGlSnapshot())
            buildGlSnapshot();
    }
}

void WovenScopeModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    const bool over = isOverSeam (e.getPosition());
    if (over != hoveringSeam)
    {
        hoveringSeam = over;
        setMouseCursor (over ? juce::MouseCursor::LeftRightResizeCursor
                             : juce::MouseCursor::NormalCursor);
    }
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

void WovenScopeModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);

    if (! e.mods.isLeftButtonDown())
        return;

    const auto pos    = e.getPosition();
    const auto canvas = getCanvasBounds (getContentBounds());
    if (! canvas.reduced (4).contains (pos) || getControlDrawerBounds().contains (pos))
        return;

    if (isOverSeam (pos))
    {
        if (onWillChangeParamByUser)
            onWillChangeParamByUser (*this);
        draggingSeam = true;
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        return;
    }

    if (canvas.reduced (6).contains (pos))
    {
        hold.press();
        resetAccumulator();
        markVisualDirtyAndRequestFrame();
    }
}

void WovenScopeModule::mouseDrag (const juce::MouseEvent& e)
{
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
        setMouseCursor (hoveringSeam ? juce::MouseCursor::LeftRightResizeCursor
                                     : juce::MouseCursor::NormalCursor);
        refreshControlPanel();
        if (onParamChangedByUser)
            onParamChangedByUser (*this);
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
    if (isOverSeam (e.getPosition()))
    {
        if (onWillChangeParamByUser)
            onWillChangeParamByUser (*this);
        setSplitRatio (0.50f);
        refreshControlPanel();
        if (onParamChangedByUser)
            onParamChangedByUser (*this);
        return;
    }

    ModulePanel::mouseDoubleClick (e);
}

// ==========================================================
// Audio Frame Ingestion (UI Thread)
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

void WovenScopeModule::pushHistorySample (float l, float r)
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

    samplesUntilNextColumn -= 1.0f;
    while (samplesUntilNextColumn <= 0.0f)
    {
        flushHistoryColumn();
        samplesUntilNextColumn += samplesPerColumn;
    }
}

void WovenScopeModule::flushHistoryColumn()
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

    historyCols[(size_t) historyWriteIdx] = col;
    historyWriteIdx = (historyWriteIdx + 1) % kHistoryCapacity;
    if (historyValidCols < kHistoryCapacity)
        ++historyValidCols;

    resetAccumulator();
}

void WovenScopeModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isShowing() || ! isVisuallyActiveInWorkspace())
        return;
    if (! frame.has (AnalyserHub::Kind::Oscilloscope))
        return;

    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    float dtSec = (lastFrameTimeMs > 0.0) ? (float) ((nowMs - lastFrameTimeMs) * 0.001) : (1.0f / 60.0f);
    dtSec = juce::jlimit (0.001f, 0.10f, dtSec);
    lastFrameTimeMs = nowMs;

    const double srNow = hub.getSampleRate();
    if (srNow > 0.0 && std::abs (srNow - cachedSampleRate) > 0.5)
    {
        cachedSampleRate = srNow;
        liveSync.prepare (cachedSampleRate);
        bandSplitter.prepare (cachedSampleRate);
        splitterSampleRate = cachedSampleRate;
        updateSamplesPerColumn();
        resetAccumulator();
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
    if (! oscTotalValid || total < lastOscTotal)
    {
        lastOscTotal  = total;
        oscTotalValid = true;
        fresh = juce::jmin (winLen, 512);
    }
    else
    {
        const std::uint64_t diff = total - lastOscTotal;
        lastOscTotal = total;
        fresh = (int) std::min<std::uint64_t> (diff, (std::uint64_t) winLen);
    }

    float framePeak = 0.0f;
    if (fresh > 0)
    {
        const int startIdx = winLen - fresh;
        const bool needSync = (syncMode == SyncMode::pitch)
                              || layers[0].mode == LayerMode::cycle
                              || layers[1].mode == LayerMode::cycle
                              || layers[2].mode == LayerMode::cycle;

        for (int i = startIdx; i < winLen; ++i)
        {
            const float l = sanitize (frame.oscL[(size_t) i]);
            const float r = sanitize (frame.oscR[(size_t) i]);
            const size_t pos = (size_t) (rawWriteTotal & (std::uint64_t) kRawRingMask);
            rawRingL[pos] = l;
            rawRingR[pos] = r;
            ++rawWriteTotal;

            const float pk = juce::jmax (std::abs (l), std::abs (r));
            if (pk > framePeak)
                framePeak = pk;

            pushHistorySample (l, r);
        }

        if (needSync)
            liveSync.pushStereo (frame.oscL.data() + startIdx,
                                 frame.oscR.data() + startIdx,
                                 fresh, true);
    }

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
        silenceTimerSec = juce::jmin (10.0f, silenceTimerSec + dtSec);
    else
        silenceTimerSec = 0.0f;

    // Record pitch-locked trail frame when Pitch sync + any Trail layer is active
    const bool anyTrail = (layers[0].mode == LayerMode::trail
                        || layers[1].mode == LayerMode::trail
                        || layers[2].mode == LayerMode::trail);
    if (syncMode == SyncMode::pitch && anyTrail && liveSync.totalSamples() >= 128)
    {
        const int baseWin = juce::jlimit (192, 4096,
                                          (int) std::round (cachedSampleRate * (double) (scopeTimeMs * 0.001f)));
        const auto tr = liveSync.extractTrace (true, false, baseWin, 0.0, syncBufL, syncBufR);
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
    }

    irDirty_ = true;
    if (wantsGlSnapshot())
        buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaintFrameContent();
}

// ==========================================================
// Colour & Shaping Helpers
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

juce::Colour WovenScopeModule::resolveOledBaseColour() const noexcept
{
    switch (oledTint)
    {
        case OledTint::pureWhite:     return juce::Colour (0xfff7faff);
        case OledTint::warmWhite:     return juce::Colour (0xfffff3e0);
        case OledTint::amber:         return juce::Colour (0xffffb840);
        case OledTint::phosphorGreen: return juce::Colour (0xff52ff92);
        case OledTint::iceCyan:       return juce::Colour (0xff64eeff);
        default:                      return juce::Colour (0xfff7faff);
    }
}

juce::Colour WovenScopeModule::resolvePrimaryColour (float pitchNote, float pitchConf) const
{
    if (colorMode == ColorMode::oled)
        return resolveOledBaseColour();

    const bool darkBg = PinkXP::content.getPerceivedBrightness() < 0.45f;
    const auto themeBase = darkBg ? PinkXP::pink400.interpolatedWith (PinkXP::pink500, 0.45f)
                                  : PinkXP::pink500;
    if (colorMode == ColorMode::pitch)
        return pitchNoteToColour (pitchNote, pitchConf, themeBase);

    return themeBase;
}

juce::Colour WovenScopeModule::resolveStrandColour (int layerIdx, int subRole,
                                                    float pitchNote, float pitchConf) const
{
    if (colorMode == ColorMode::oled)
    {
        const auto base = resolveOledBaseColour();
        if (subRole == 1) return base.interpolatedWith (juce::Colours::white, 0.25f);
        if (subRole == 2) return base.withMultipliedBrightness (0.86f);
        return base;
    }

    if (colorMode == ColorMode::pitch)
    {
        const auto base = resolvePrimaryColour (pitchNote, pitchConf);
        if (layerIdx == 1) return base.withRotatedHue (0.04f);
        if (layerIdx == 2) return base.withRotatedHue (-0.05f);
        return base;
    }

    // Theme mode: pick harmonious tones along the active PinkXP chartRamp
    const float rampT = (layerIdx == 0) ? 0.42f : (layerIdx == 1 ? 0.72f : 0.18f);
    juce::Colour c = PinkXP::sampleChartRamp (rampT);
    if (c.getAlpha() < 10)
        c = (layerIdx == 0) ? PinkXP::pink500 : (layerIdx == 1 ? PinkXP::pink400 : PinkXP::pink600);

    if (subRole == 1)      c = c.interpolatedWith (PinkXP::pink300, 0.35f);
    else if (subRole == 2) c = c.interpolatedWith (PinkXP::pink600, 0.30f);
    return c.withAlpha (1.0f);
}

// ==========================================================
// Shared Render IR Construction
// ==========================================================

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

    const int sampleCount = juce::jlimit (64, 240, (int) std::round (drawW * 0.65f));
    const float effScale  = slot.scale * kSlotTimeMult[layerIdx];
    const float effSmooth = clamp01 (smoothness + kSlotSmoothBias[layerIdx]);
    const float effWidth  = juce::jmax (0.9f, lineWidth * kSlotWidthMult[layerIdx]);
    const float baseSpan  = juce::jlimit (64.0f, 6000.0f,
                                          (float) (cachedSampleRate * (double) (scopeTimeMs * 0.001f)) * effScale);
    const float layerAlpha = slot.opacity * energyScale;

    auto emitWaveAsStrand = [&] (const std::vector<float>& wave,
                                 juce::Colour col, float widthMul, float alphaMul,
                                 float verticalPinchBias)
    {
        if (wave.size() < 2)
            return;

        if (ir.activeStrands >= (int) ir.strands.size())
            ir.strands.emplace_back();
        auto& st = ir.strands[(size_t) ir.activeStrands++];
        st.pts.resize (wave.size());
        st.colour     = col;
        st.glowColour = col;
        st.width      = juce::jmax (0.85f, effWidth * widthMul);
        st.glowWidth  = st.width * (2.2f + 2.6f * effGlow);
        st.alpha      = clamp01 (layerAlpha * alphaMul);
        st.darkHalo   = (colorMode == ColorMode::oled && darkHalo && ir.transparentBg);

        const int n = (int) wave.size();
        const float invN = 1.0f / (float) (n - 1);
        const float outerFadeSpan = juce::jmin (drawW * 0.18f, 34.0f);

        for (int i = 0; i < n; ++i)
        {
            const float u = (float) i * invN; // 0 = seam side (or left), 1 = outer side
            const float x = ! mirror ? (xStart + u * drawW) : (xEnd - u * drawW);

            // Compute per-vertex alpha for Smooth seam morph + outer edge fade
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
                // Smoothly morph vertical scale from history height (1.0) at seam to scopeHeight
                heightMult = 1.0f + (scopeHeight - 1.0f) * s;
            }

            if (edgeFade && outerFadeSpan > 2.0f)
            {
                const float distFromOuter = ! mirror ? (xEnd - x) : (x - xStart);
                a *= smoothstep (0.0f, outerFadeSpan, distFromOuter);
            }

            const float ySign  = slot.invertY ? -1.0f : 1.0f;
            const float shaped = softShape (wave[(size_t) i] * ySign * effectiveGain) * pinch;
            const float y = juce::jlimit (geom.inner.getY() + 1.0f,
                                          geom.inner.getBottom() - 1.0f,
                                          geom.midY - shaped * (geom.halfH * heightMult));
            st.pts[(size_t) i] = { x, y, a };
        }
    };

    // ---- Mode 1: Trail (multi-frame braided strands) ----
    if (slot.mode == LayerMode::trail)
    {
        const int count = juce::jlimit (2, 6, strandCount);
        const bool usePitchTrail = (syncMode == SyncMode::pitch && pitchTrailCount > 0);
        const double strideSamples = std::max (140.0,
                                               (double) baseSpan * (0.28 + 0.08 * (double) kSlotStrideMult[layerIdx]));

        // Draw oldest -> newest so brightest strand always weaves on top
        for (int sIdx = count - 1; sIdx >= 0; --sIdx)
        {
            const float ageNorm = (count > 1) ? ((float) sIdx / (float) (count - 1)) : 0.0f;
            const float strandAlpha = 1.0f - 0.62f * std::pow (ageNorm, 0.85f);
            const float widthMul    = 1.0f - 0.24f * ageNorm;

            if (usePitchTrail)
            {
                const int backSteps = juce::jmin (pitchTrailCount - 1, sIdx);
                const int ringIdx   = (pitchTrailWriteIdx - 1 - backSteps + kPitchTrailCapacity * 4) % kPitchTrailCapacity;
                const auto& pf      = pitchTrailRing[(size_t) ringIdx];
                if (pf.mono.size() < 4)
                    continue;

                scratchWave.resize ((size_t) sampleCount);
                const float srcLen = (float) (pf.mono.size() - 1);
                const float phaseOff = kSlotPhaseShift[layerIdx] * 0.08f * (float) sIdx;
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
                // Flow mode: right-to-left stream with non-harmonic stride so strands naturally braid
                const double extraShift = (double) kSlotPhaseShift[layerIdx] * strideSamples * 0.65;
                const double endPos   = (double) (rawWriteTotal - 1) - (double) sIdx * strideSamples - extraShift;
                const double startPos = endPos - (double) baseSpan;
                // Subtle L/R alternation on middle strands enriches stereo weaving without splitting mono
                const int ch = (sIdx == 0) ? 2 : ((sIdx % 2 == 1) ? 0 : 1);
                extractScopeSegment (startPos, (double) baseSpan, sampleCount, ch, scratchWave);
            }

            applySmoothing (scratchWave, effSmooth + 0.08f * ageNorm);
            const auto col = resolveStrandColour (layerIdx, sIdx == 0 ? 1 : 0, currentPitchNote, currentPitchConf);
            emitWaveAsStrand (scratchWave, col, widthMul, strandAlpha, 0.25f * ageNorm);
        }
        return;
    }

    // ---- Mode 2: Band (Low / Mid / High 3-strand LR4 crossover braid) ----
    if (slot.mode == LayerMode::band)
    {
        if (std::abs (splitterSampleRate - cachedSampleRate) > 1.0)
        {
            bandSplitter.prepare (cachedSampleRate);
            splitterSampleRate = cachedSampleRate;
        }

        const int analysisN = juce::jlimit (256, 2048, (int) std::round (baseSpan) + 128);
        bandInL.resize ((size_t) analysisN);
        bandInR.resize ((size_t) analysisN);
        const std::uint64_t newest = rawWriteTotal - 1;
        for (int i = 0; i < analysisN; ++i)
        {
            const std::int64_t idx = (std::int64_t) newest - (std::int64_t) (analysisN - 1 - i);
            if (idx < 0 || (std::uint64_t) idx < (rawWriteTotal > (std::uint64_t) kRawRingSize ? rawWriteTotal - kRawRingSize : 0))
            {
                bandInL[(size_t) i] = 0.0f;
                bandInR[(size_t) i] = 0.0f;
            }
            else
            {
                const size_t pos = (size_t) ((std::uint64_t) idx & (std::uint64_t) kRawRingMask);
                bandInL[(size_t) i] = rawRingL[pos];
                bandInR[(size_t) i] = rawRingR[pos];
            }
        }

        bandLowL.resize ((size_t) analysisN);  bandLowR.resize ((size_t) analysisN);
        bandMidL.resize ((size_t) analysisN);  bandMidR.resize ((size_t) analysisN);
        bandHighL.resize ((size_t) analysisN); bandHighR.resize ((size_t) analysisN);
        bandSplitter.split (bandInL.data(), bandInR.data(), analysisN,
                            bandLowL.data(), bandLowR.data(),
                            bandMidL.data(), bandMidR.data(),
                            bandHighL.data(), bandHighR.data());

        // Skip leading 128 samples of filter warm-up
        const int usableStart = juce::jmin (128, analysisN / 4);
        const int usableLen   = juce::jmax (16, analysisN - usableStart);

        auto resampleBand = [&] (const std::vector<float>& bl, const std::vector<float>& br,
                                  float bandGain, float extraSmooth)
        {
            scratchWave.resize ((size_t) sampleCount);
            const float denom = (float) (sampleCount - 1);
            for (int i = 0; i < sampleCount; ++i)
            {
                const float p = (float) usableStart + ((float) i / denom) * (float) (usableLen - 1);
                const int i0 = juce::jlimit (usableStart, analysisN - 1, (int) p);
                const int i1 = juce::jlimit (usableStart, analysisN - 1, i0 + 1);
                const float fr = p - (float) i0;
                const float m0 = 0.5f * (bl[(size_t) i0] + br[(size_t) i0]);
                const float m1 = 0.5f * (bl[(size_t) i1] + br[(size_t) i1]);
                scratchWave[(size_t) i] = (m0 + (m1 - m0) * fr) * bandGain;
            }
            applySmoothing (scratchWave, clamp01 (effSmooth + extraSmooth));
        };

        // Low (thick warm spine), Mid (main body), High (crisp fine filament)
        resampleBand (bandLowL, bandLowR, 1.15f, 0.25f);
        emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 2, currentPitchNote, currentPitchConf), 1.35f, 0.78f, 0.15f);

        resampleBand (bandMidL, bandMidR, 1.25f, 0.05f);
        emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 0, currentPitchNote, currentPitchConf), 1.00f, 0.95f, 0.10f);

        resampleBand (bandHighL, bandHighR, 1.65f, -0.15f);
        emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 1, currentPitchNote, currentPitchConf), 0.72f, 0.85f, 0.05f);
        return;
    }

    // ---- Mode 3: Cycle (pitch-period braided slices) ----
    if (slot.mode == LayerMode::cycle)
    {
        const int count = juce::jlimit (2, 6, strandCount);
        const float period = juce::jlimit (32.0f, 1600.0f,
                                           liveSync.getPeriodSamples() > 16.0f
                                               ? liveSync.getPeriodSamples()
                                               : (float) (cachedSampleRate / 120.0));
        const double windowSpan = std::max ((double) period * 2.0, (double) baseSpan);

        for (int cIdx = count - 1; cIdx >= 0; --cIdx)
        {
            const float ageNorm = (count > 1) ? ((float) cIdx / (float) (count - 1)) : 0.0f;
            const double endPos   = (double) (rawWriteTotal - 1) - (double) cIdx * (double) period;
            const double startPos = endPos - windowSpan;
            extractScopeSegment (startPos, windowSpan, sampleCount, 2, scratchWave);
            applySmoothing (scratchWave, effSmooth);
            const auto col = resolveStrandColour (layerIdx, cIdx == 0 ? 1 : 0, currentPitchNote, currentPitchConf);
            emitWaveAsStrand (scratchWave, col, 1.0f - 0.20f * ageNorm, 1.0f - 0.55f * ageNorm, 0.18f * ageNorm);
        }
        return;
    }

    // ---- Mode 4: Stereo (L & R interwoven dual braid) ----
    if (slot.mode == LayerMode::stereo)
    {
        const double endPos   = (double) (rawWriteTotal - 1);
        const double startPos = endPos - (double) baseSpan;

        // Subtle echo behind L/R when strandCount >= 4
        if (strandCount >= 4)
        {
            const double echoShift = (double) baseSpan * 0.22;
            extractScopeSegment (startPos - echoShift, (double) baseSpan, sampleCount, 0, scratchWave);
            applySmoothing (scratchWave, clamp01 (effSmooth + 0.18f));
            emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 2, currentPitchNote, currentPitchConf), 0.85f, 0.42f, 0.22f);

            extractScopeSegment (startPos - echoShift, (double) baseSpan, sampleCount, 1, scratchWave);
            applySmoothing (scratchWave, clamp01 (effSmooth + 0.18f));
            emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 1, currentPitchNote, currentPitchConf), 0.85f, 0.42f, 0.22f);
        }

        extractScopeSegment (startPos, (double) baseSpan, sampleCount, 0, scratchWave);
        applySmoothing (scratchWave, effSmooth);
        emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 0, currentPitchNote, currentPitchConf), 1.02f, 0.94f, 0.08f);

        extractScopeSegment (startPos, (double) baseSpan, sampleCount, 1, scratchWave);
        applySmoothing (scratchWave, effSmooth);
        emitWaveAsStrand (scratchWave, resolveStrandColour (layerIdx, 1, currentPitchNote, currentPitchConf), 0.94f, 0.88f, 0.08f);
    }
}

void WovenScopeModule::rebuildRenderIR (juce::Rectangle<int> canvas)
{
    renderIR_.bars.clear();
    renderIR_.activeStrands = 0;
    renderIR_.seam = SeamBeamIR {};
    renderIR_.geom = computeLayout (canvas);
    if (! renderIR_.geom.valid)
        return;

    const auto& geom = renderIR_.geom;
    renderIR_.transparentBg = PinkXP::isTransparentBackdrop() && ! PinkXP::isChromaRevealed (*this);
    renderIR_.greenScreenBg = PinkXP::isGreenScreenBackdrop() && ! PinkXP::isChromaRevealed (*this);
    renderIR_.useOledBg     = (colorMode == ColorMode::oled) && ! renderIR_.transparentBg && ! renderIR_.greenScreenBg;
    renderIR_.bgColour      = renderIR_.useOledBg ? juce::Colour (0xff08090c) : PinkXP::content;
    renderIR_.showDarkHalo  = (colorMode == ColorMode::oled && darkHalo && renderIR_.transparentBg);
    // SkinCraft iron rule #3: suppress translucent glow in Green Screen mode to avoid green fringing
    renderIR_.effectiveGlow = renderIR_.greenScreenBg ? 0.0f : glowIntensity;

    const float effectiveGain = computeEffectiveGain();
    const float floorLin      = juce::Decibels::decibelsToGain (floorDb);
    const float floorDbSpan   = juce::jmax (12.0f, -floorDb - 10.0f);

    // Silence baseline alpha (hidden on green screen; fades gently in transparent backdrop after 1.5s silence)
    float baseAlpha = renderIR_.greenScreenBg ? 0.0f : 0.28f;
    if (renderIR_.transparentBg && silenceTimerSec > 1.5f)
    {
        const float fadeT = smoothstep (1.5f, 3.0f, silenceTimerSec);
        baseAlpha = 0.28f * (1.0f - fadeT) + 0.06f * fadeT;
    }
    renderIR_.baselineAlpha  = baseAlpha;
    renderIR_.baselineColour = resolvePrimaryColour (currentPitchNote, currentPitchConf);

    // ---- 1. Build Left/History Side Bars ----
    const float seamHistExtend = (seamStyle == SeamStyle::smooth) ? (geom.seamHalfW * 0.42f) : 0.0f;
    const float histStart = ! mirror ? geom.inner.getX()
                                     : juce::jmax (geom.inner.getX(), geom.splitX - seamHistExtend);
    const float histEnd   = ! mirror ? juce::jmin (geom.inner.getRight(), geom.splitX + seamHistExtend)
                                     : geom.inner.getRight();
    const float histSpan  = histEnd - histStart;

    if (histSpan >= 2.0f && historyValidCols > 0)
    {
        const float pitchPx   = (historyStyle == HistoryStyle::bars) ? 3.0f : 1.0f;
        const float barWidth  = (historyStyle == HistoryStyle::bars) ? 2.0f : 1.15f;
        const int   numSlots  = (int) std::ceil (histSpan / pitchPx) + 1;
        const float subColFrac = clamp01 (1.0f - (samplesUntilNextColumn / juce::jmax (1.0f, samplesPerColumn)));
        const float outerFadeSpan = juce::jmin (histSpan * 0.16f, 32.0f);

        renderIR_.bars.reserve ((size_t) juce::jmax (0, numSlots));

        for (int slot = 0; slot < numSlots; ++slot)
        {
            // Distance in pixels from the newest edge (seam edge)
            const float pxFromNewest = ((float) slot + subColFrac) * pitchPx;
            const float xPos = ! mirror ? (histEnd - pxFromNewest - barWidth)
                                        : (histStart + pxFromNewest);

            if (xPos + barWidth <= histStart || xPos >= histEnd)
                continue;

            // Aggregate columns covered by this visual bar slot (prevents peak skipping when pitchPx == 3)
            const int colAgeStart = (int) std::floor ((float) slot * pitchPx);
            const int colAgeCount = juce::jmax (1, (int) std::ceil (pitchPx));
            if (colAgeStart >= historyValidCols)
                break;

            float aggMin = 1.0f, aggMax = -1.0f, aggRms = 0.0f, aggPeak = 0.0f;
            float aggNote = currentPitchNote, aggConf = 0.0f;
            int   used = 0;

            for (int c = 0; c < colAgeCount; ++c)
            {
                const int age = colAgeStart + c;
                if (age >= historyValidCols)
                    break;
                const int idx = (historyWriteIdx - 1 - age + kHistoryCapacity * 4) % kHistoryCapacity;
                const auto& col = historyCols[(size_t) idx];
                if (used == 0)
                {
                    aggMin = col.minVal;
                    aggMax = col.maxVal;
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

            if (used == 0 || aggPeak < floorLin)
                continue;

            const float pkDb = juce::Decibels::gainToDecibels (aggPeak, -100.0f);
            float alpha = clamp01 ((pkDb - floorDb) / juce::jmin (24.0f, floorDbSpan));
            alpha = smoothstep (0.0f, 1.0f, alpha);

            // Outer edge fade
            if (edgeFade && outerFadeSpan > 2.0f)
            {
                const float distOuter = ! mirror ? (xPos - histStart) : (histEnd - (xPos + barWidth));
                alpha *= smoothstep (0.0f, outerFadeSpan, distOuter);
            }

            // Smooth seam crossfade at newest edge
            if (seamStyle == SeamStyle::smooth && geom.seamHalfW > 1.0f)
            {
                const float barCentreX = xPos + barWidth * 0.5f;
                const float distIntoHist = ! mirror ? (histEnd - barCentreX) : (barCentreX - histStart);
                const float fadeW = seamHistExtend + geom.seamHalfW * 0.55f;
                alpha *= smoothstep (0.0f, juce::jmax (2.0f, fadeW), distIntoHist);
            }

            if (alpha <= 0.01f)
                continue;

            float topNorm = 0.0f, botNorm = 0.0f;
            if (symmetric)
            {
                const float h = softShape (aggPeak * effectiveGain);
                topNorm = h;
                botNorm = -h;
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

            const auto col = resolvePrimaryColour (aggNote, aggConf);
            const auto coreCol = (colorMode == ColorMode::oled)
                                     ? juce::Colours::white
                                     : col.interpolatedWith (juce::Colours::white, 0.42f);

            HistoryBarIR bar;
            bar.x          = juce::jmax (geom.inner.getX(), xPos);
            bar.w          = juce::jmin (geom.inner.getRight(), xPos + barWidth) - bar.x;
            bar.topY       = topY;
            bar.botY       = botY;
            bar.colour     = col;
            bar.coreColour = coreCol;
            bar.glowColour = col;
            bar.alpha      = alpha;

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

    // ---- 2. Build Right/Scope Stackable Weave Layers ----
    int activeLayerCount = 0;
    for (int i = 0; i < kNumLayers; ++i)
        if (layers[(size_t) i].mode != LayerMode::off)
            ++activeLayerCount;

    if (activeLayerCount > 0)
    {
        // Energy normalization prevents clipping to solid white when stacking 2-3 layers
        const float energyScale = 1.0f / std::sqrt ((float) activeLayerCount);
        // Draw Layer 2 -> Layer 3 -> Layer 1 order so Layer 1 stays crisp hero on top
        const int drawOrder[kNumLayers] = { 1, 2, 0 };
        for (int k = 0; k < kNumLayers; ++k)
            buildLayerStrands (drawOrder[k], geom, effectiveGain, energyScale,
                               renderIR_.effectiveGlow, renderIR_);
    }

    // ---- 3. Build Seam Glow / Loom Head ----
    const float seamEnvH = juce::jmax (geom.halfH * 0.14f,
                                       softShape (instantEnv * effectiveGain) * geom.halfH * 1.06f);
    const auto seamCol   = resolvePrimaryColour (currentPitchNote, currentPitchConf);
    const float energyNorm = clamp01 (softShape (instantEnv * effectiveGain));

    renderIR_.seam.x         = geom.splitX;
    renderIR_.seam.topY      = juce::jlimit (geom.inner.getY() + 1.0f, geom.midY, geom.midY - seamEnvH);
    renderIR_.seam.botY      = juce::jlimit (geom.midY, geom.inner.getBottom() - 1.0f, geom.midY + seamEnvH);
    renderIR_.seam.showGlow  = seamGlow && ! renderIR_.greenScreenBg
                               && (energyNorm > 0.02f || seamStyle == SeamStyle::loomHead);
    renderIR_.seam.showNeedle = (seamStyle == SeamStyle::loomHead);
    renderIR_.seam.glowHalfW = (seamStyle == SeamStyle::loomHead)
                                   ? juce::jmax (7.0f, loomNeedleWidth * 3.0f + 5.0f)
                                   : 7.0f;
    renderIR_.seam.coreHalfW = loomNeedleWidth * 0.5f;
    renderIR_.seam.glowColour = seamCol.withAlpha (clamp01 ((0.12f + 0.24f * energyNorm) * (0.4f + 0.6f * renderIR_.effectiveGlow)));
    renderIR_.seam.coreColour = seamCol.interpolatedWith (juce::Colours::white, 0.55f)
                                       .withAlpha (clamp01 (0.35f + 0.62f * energyNorm));

    irDirty_ = false;
}

// ==========================================================
// GL Direct Rendering Path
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

void WovenScopeModule::emitStrandGl (std::vector<float>& verts, const StrandIR& strand,
                                     bool glowPass, bool haloPass,
                                     const juce::Rectangle<float>& clipRect) const
{
    const int n = (int) strand.pts.size();
    if (n < 2)
        return;

    juce::Colour col;
    float halfW = 1.0f;
    if (haloPass)
    {
        col   = juce::Colours::black.withAlpha (0.38f * strand.alpha);
        halfW = (strand.width + 4.4f) * 0.5f;
    }
    else if (glowPass)
    {
        col   = strand.glowColour.withAlpha (clamp01 (0.17f * renderIR_.effectiveGlow * strand.alpha));
        halfW = strand.glowWidth * 0.5f;
    }
    else
    {
        col   = strand.colour.withAlpha (strand.alpha);
        halfW = strand.width * 0.5f;
    }

    const float cr = col.getFloatRed();
    const float cg = col.getFloatGreen();
    const float cb = col.getFloatBlue();
    const float ca = col.getFloatAlpha();
    if (ca <= 0.004f)
        return;

    const float feather = (glowPass || haloPass) ? juce::jmax (1.2f, halfW * 0.65f) : 0.75f;
    const float coreHW  = juce::jmax (0.25f, halfW - (glowPass || haloPass ? feather * 0.35f : 0.25f));
    const float outerHW = coreHW + feather;

    for (int i = 0; i < n - 1; ++i)
    {
        float x0 = strand.pts[(size_t) i].x;
        float y0 = strand.pts[(size_t) i].y;
        float a0 = strand.pts[(size_t) i].a * ca;
        float x1 = strand.pts[(size_t) (i + 1)].x;
        float y1 = strand.pts[(size_t) (i + 1)].y;
        float a1 = strand.pts[(size_t) (i + 1)].a * ca;

        if (a0 <= 0.003f && a1 <= 0.003f)
            continue;
        if (! clipSegmentToRect (x0, y0, x1, y1, a0, a1, clipRect))
            continue;

        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float lenSq = dx * dx + dy * dy;
        if (lenSq < 1.0e-6f)
            continue;
        const float invLen = 1.0f / std::sqrt (lenSq);
        const float nx = -dy * invLen;
        const float ny =  dx * invLen;

        auto clampPt = [&] (float& px, float& py) noexcept
        {
            px = juce::jlimit (clipRect.getX(), clipRect.getRight(), px);
            py = juce::jlimit (clipRect.getY(), clipRect.getBottom(), py);
        };

        // Core ribbon quad
        float p0x = x0 + nx * coreHW, p0y = y0 + ny * coreHW;
        float p1x = x0 - nx * coreHW, p1y = y0 - ny * coreHW;
        float p2x = x1 + nx * coreHW, p2y = y1 + ny * coreHW;
        float p3x = x1 - nx * coreHW, p3y = y1 - ny * coreHW;
        clampPt (p0x, p0y); clampPt (p1x, p1y); clampPt (p2x, p2y); clampPt (p3x, p3y);

        pushVert (verts, p0x, p0y, cr, cg, cb, a0);
        pushVert (verts, p1x, p1y, cr, cg, cb, a0);
        pushVert (verts, p2x, p2y, cr, cg, cb, a1);
        pushVert (verts, p2x, p2y, cr, cg, cb, a1);
        pushVert (verts, p1x, p1y, cr, cg, cb, a0);
        pushVert (verts, p3x, p3y, cr, cg, cb, a1);

        // Soft anti-aliased feather skirts (top & bottom)
        float o0x = x0 + nx * outerHW, o0y = y0 + ny * outerHW;
        float o2x = x1 + nx * outerHW, o2y = y1 + ny * outerHW;
        clampPt (o0x, o0y); clampPt (o2x, o2y);
        pushVert (verts, o0x, o0y, cr, cg, cb, 0.0f);
        pushVert (verts, p0x, p0y, cr, cg, cb, a0);
        pushVert (verts, o2x, o2y, cr, cg, cb, 0.0f);
        pushVert (verts, o2x, o2y, cr, cg, cb, 0.0f);
        pushVert (verts, p0x, p0y, cr, cg, cb, a0);
        pushVert (verts, p2x, p2y, cr, cg, cb, a1);

        float o1x = x0 - nx * outerHW, o1y = y0 - ny * outerHW;
        float o3x = x1 - nx * outerHW, o3y = y1 - ny * outerHW;
        clampPt (o1x, o1y); clampPt (o3x, o3y);
        pushVert (verts, p1x, p1y, cr, cg, cb, a0);
        pushVert (verts, o1x, o1y, cr, cg, cb, 0.0f);
        pushVert (verts, p3x, p3y, cr, cg, cb, a1);
        pushVert (verts, p3x, p3y, cr, cg, cb, a1);
        pushVert (verts, o1x, o1y, cr, cg, cb, 0.0f);
        pushVert (verts, o3x, o3y, cr, cg, cb, 0.0f);
    }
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
    if (! renderIR_.geom.valid)
    {
        publishGlSnapshot (std::move (snap));
        return;
    }

    const auto& geom  = renderIR_.geom;
    const auto& clip  = geom.inner;
    const float effGlow = renderIR_.effectiveGlow;
    auto& verts = snap->vertices;
    verts.reserve (renderIR_.bars.size() * 72 + (size_t) renderIR_.activeStrands * 4800 + 512);

    // 1. Background well (skipped in transparent/green-screen backdrop)
    if (! renderIR_.transparentBg && ! renderIR_.greenScreenBg)
        appendWellFrame (verts, canvas, renderIR_.bgColour);

    // 2. Optional reference grid (pass opaque/full-strength colours: appendGridLine applies SkinTokens grid alpha)
    if (showGrid && ! renderIR_.greenScreenBg)
    {
        const auto& tokens = PinkXP::getSkinTokens();
        if (tokens.gridStyle == PinkXP::GridStyle::dottedPixel
            && ! renderIR_.useOledBg && ! renderIR_.transparentBg)
        {
            const auto dot = PinkXP::pink200.withAlpha (0.35f);
            constexpr int dotStep = 8;
            for (int y = (int) clip.getY(); y < (int) clip.getBottom(); y += dotStep)
                for (int x = (int) clip.getX() + ((y / dotStep) % 2) * (dotStep / 2);
                     x < (int) clip.getRight(); x += dotStep)
                    appendClampedQuad (verts, (float) x, (float) y, (float) x + 1.0f, (float) y + 1.0f, dot, clip);
        }

        const auto majorCol = renderIR_.useOledBg
                                  ? resolveOledBaseColour().withAlpha (0.95f)
                                  : PinkXP::pink400;
        const auto minorCol = renderIR_.useOledBg
                                  ? resolveOledBaseColour().withAlpha (0.75f)
                                  : PinkXP::pink300;

        // Horizontal: zero line (major) + +/-50% & +/-100% amplitude guides (minor)
        appendGridLine (verts, clip.getX(), geom.midY, clip.getRight(), geom.midY, true, majorCol);
        appendGridLine (verts, clip.getX(), geom.midY - geom.halfH * 0.5f,
                        clip.getRight(), geom.midY - geom.halfH * 0.5f, false, minorCol);
        appendGridLine (verts, clip.getX(), geom.midY + geom.halfH * 0.5f,
                        clip.getRight(), geom.midY + geom.halfH * 0.5f, false, minorCol);
        appendGridLine (verts, clip.getX(), geom.midY - geom.halfH,
                        clip.getRight(), geom.midY - geom.halfH, false, minorCol);
        appendGridLine (verts, clip.getX(), geom.midY + geom.halfH,
                        clip.getRight(), geom.midY + geom.halfH, false, minorCol);

        // Vertical: seam axis (major) + history/scope half-dividers (minor)
        appendGridLine (verts, geom.splitX, clip.getY(), geom.splitX, clip.getBottom(), true, majorCol);
        appendGridLine (verts, geom.historyRect.getCentreX(), clip.getY(),
                        geom.historyRect.getCentreX(), clip.getBottom(), false, minorCol);
        appendGridLine (verts, geom.scopeRect.getCentreX(), clip.getY(),
                        geom.scopeRect.getCentreX(), clip.getBottom(), false, minorCol);
    }

    // Subtle centre baseline across scope side (keeps empty/silent visual grounded)
    if (renderIR_.baselineAlpha > 0.01f)
    {
        appendClampedQuad (verts, clip.getX(), geom.midY - 0.5f, clip.getRight(), geom.midY + 0.5f,
                           renderIR_.baselineColour.withAlpha (renderIR_.baselineAlpha * 0.45f), clip);
    }

    // 3. Optional dark halo pass (OLED + transparent backdrop legibility)
    if (renderIR_.showDarkHalo)
    {
        for (const auto& b : renderIR_.bars)
            appendClampedQuad (verts, b.x - 2.0f, b.topY - 2.0f, b.x + b.w + 2.0f, b.botY + 2.0f,
                               juce::Colours::black.withAlpha (0.36f * b.alpha), clip);
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            emitStrandGl (verts, renderIR_.strands[(size_t) si], false, true, clip);
    }

    // 4. Unified Glow pass (history bars + woven strands; suppressed on Green Screen)
    if (effGlow > 0.02f)
    {
        const float barGlowPadX = 1.6f + 2.4f * effGlow;
        const float barGlowPadY = 2.0f + 4.0f * effGlow;
        const float barGlowA    = 0.16f * effGlow;
        for (const auto& b : renderIR_.bars)
            appendClampedQuad (verts,
                               b.x - barGlowPadX, b.topY - barGlowPadY,
                               b.x + b.w + barGlowPadX, b.botY + barGlowPadY,
                               b.glowColour.withAlpha (barGlowA * b.alpha), clip);

        for (int si = 0; si < renderIR_.activeStrands; ++si)
            emitStrandGl (verts, renderIR_.strands[(size_t) si], true, false, clip);
    }

    // 5. History bars + optional RMS inner core
    for (const auto& b : renderIR_.bars)
    {
        appendClampedQuad (verts, b.x, b.topY, b.x + b.w, b.botY, b.colour.withAlpha (b.alpha), clip);
        if (b.hasRms)
            appendClampedQuad (verts, b.x, b.rmsTopY, b.x + b.w, b.rmsBotY,
                               b.coreColour.withAlpha (clamp01 (b.alpha * 0.92f)), clip);
    }

    // 6. Seam Glow & Loom Head beam
    if (renderIR_.seam.showGlow)
    {
        const auto& sm = renderIR_.seam;
        appendClampedQuad (verts, sm.x - sm.glowHalfW, sm.topY, sm.x + sm.glowHalfW, sm.botY,
                           sm.glowColour, clip);
        appendClampedQuad (verts, sm.x - sm.glowHalfW * 0.4f, sm.topY, sm.x + sm.glowHalfW * 0.4f, sm.botY,
                           sm.glowColour.withMultipliedAlpha (1.25f), clip);
    }
    if (renderIR_.seam.showNeedle)
    {
        const auto& sm = renderIR_.seam;
        appendClampedQuad (verts, sm.x - sm.coreHalfW, sm.topY, sm.x + sm.coreHalfW, sm.botY,
                           sm.coreColour, clip);
    }

    // 7. Woven strands (main crisp pass, back-to-front)
    for (int si = 0; si < renderIR_.activeStrands; ++si)
        emitStrandGl (verts, renderIR_.strands[(size_t) si], false, false, clip);

    // Subtle drag feedback indicator when hovering/dragging the seam
    if (hoveringSeam || draggingSeam)
    {
        const auto hintCol = renderIR_.useOledBg
                                 ? juce::Colours::white.withAlpha (draggingSeam ? 0.72f : 0.42f)
                                 : PinkXP::ink.withAlpha (draggingSeam ? 0.65f : 0.35f);
        appendClampedQuad (verts, geom.splitX - 0.75f, clip.getY() + 2.0f,
                           geom.splitX + 0.75f, clip.getBottom() - 2.0f, hintCol, clip);
    }

    snap->canvasLocal = canvas;
    snap->fxRect      = canvas;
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

    if (! transparent)
    {
        if (greenScreen)
            g.fillAll (PinkXP::chromaKeyGreen());
        else
            g.fillAll (PinkXP::face);
    }

    const auto canvas = getCanvasBounds (contentBounds);
    if (canvas.getWidth() < 8 || canvas.getHeight() < 8)
        return;

    if (irDirty_ || renderIR_.geom.canvas != canvas)
        rebuildRenderIR (canvas);

    if (! renderIR_.geom.valid)
        return;

    const auto& geom = renderIR_.geom;
    const auto& clip = geom.inner;

    if (! transparent && ! greenScreen)
        PinkXP::Craft::drawPanelWell (g, canvas, renderIR_.bgColour, PinkXP::WellKind::canvas);

    juce::Graphics::ScopedSaveState clipGuard (g);
    g.reduceClipRegion (clip.toNearestInt());

    // Reference grid (matches GL path using SkinTokens grid alpha)
    if (showGrid && ! greenScreen)
    {
        const auto& tokens = PinkXP::getSkinTokens();
        const float majA = juce::jmax (0.24f, tokens.gridMajorAlpha);
        const float minA = juce::jmax (0.15f, tokens.gridMinorAlpha);
        const auto majorCol = (renderIR_.useOledBg ? resolveOledBaseColour() : PinkXP::pink400).withAlpha (majA);
        const auto minorCol = (renderIR_.useOledBg ? resolveOledBaseColour() : PinkXP::pink300).withAlpha (minA);

        if (tokens.gridStyle == PinkXP::GridStyle::dottedPixel
            && ! renderIR_.useOledBg && ! transparent)
        {
            g.setColour (PinkXP::pink200.withAlpha (0.35f));
            constexpr int dotStep = 8;
            for (int y = (int) clip.getY(); y < (int) clip.getBottom(); y += dotStep)
                for (int x = (int) clip.getX() + ((y / dotStep) % 2) * (dotStep / 2);
                     x < (int) clip.getRight(); x += dotStep)
                    g.fillRect (x, y, 1, 1);
        }

        const float dashLens[2] = { 3.0f, 3.0f };
        auto drawDashed = [&] (float x0, float y0, float x1, float y1)
        {
            g.drawDashedLine (juce::Line<float> (x0, y0, x1, y1), dashLens, 2, 1.0f);
        };

        // Major axes (centre zero line + seam vertical)
        g.setColour (majorCol);
        g.drawHorizontalLine (juce::roundToInt (geom.midY), clip.getX(), clip.getRight());
        g.drawVerticalLine (juce::roundToInt (geom.splitX), clip.getY(), clip.getBottom());

        // Minor dividers (+/-50%, +/-100%, history/scope midpoints)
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

    auto drawStrandCpu = [&] (const StrandIR& st, bool glowPass, bool haloPass)
    {
        const int n = (int) st.pts.size();
        if (n < 2)
            return;

        juce::Colour baseCol;
        float strokeW = st.width;
        if (haloPass)
        {
            baseCol = juce::Colours::black.withAlpha (0.36f * st.alpha);
            strokeW = st.width + 4.2f;
        }
        else if (glowPass)
        {
            baseCol = st.glowColour.withAlpha (clamp01 (0.18f * renderIR_.effectiveGlow * st.alpha));
            strokeW = st.glowWidth;
        }
        else
        {
            baseCol = st.colour.withAlpha (st.alpha);
            strokeW = st.width;
        }

        if (baseCol.getFloatAlpha() <= 0.004f)
            return;

        // Chunked path drawing: preserves smooth edgeFade & Smooth seam alpha without per-pixel overhead
        constexpr int kChunk = 8;
        for (int i = 0; i < n - 1; i += kChunk)
        {
            const int end = juce::jmin (n - 1, i + kChunk);
            const float avgA = 0.5f * (st.pts[(size_t) i].a + st.pts[(size_t) end].a);
            if (avgA <= 0.005f)
                continue;

            juce::Path path;
            path.startNewSubPath (st.pts[(size_t) i].x, st.pts[(size_t) i].y);
            for (int k = i + 1; k <= end; ++k)
                path.lineTo (st.pts[(size_t) k].x, st.pts[(size_t) k].y);

            g.setColour (baseCol.withMultipliedAlpha (avgA));
            g.strokePath (path, juce::PathStrokeType (strokeW,
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        }
    };

    // Dark halo pass (OLED + transparent)
    if (renderIR_.showDarkHalo)
    {
        for (const auto& b : renderIR_.bars)
        {
            g.setColour (juce::Colours::black.withAlpha (0.34f * b.alpha));
            g.fillRect (b.x - 2.0f, b.topY - 2.0f, b.w + 4.0f, (b.botY - b.topY) + 4.0f);
        }
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            drawStrandCpu (renderIR_.strands[(size_t) si], false, true);
    }

    // Unified Glow pass (suppressed on Green Screen)
    const float effGlow = renderIR_.effectiveGlow;
    if (effGlow > 0.02f)
    {
        const float padX = 1.6f + 2.4f * effGlow;
        const float padY = 2.0f + 4.0f * effGlow;
        const float ga   = 0.16f * effGlow;
        for (const auto& b : renderIR_.bars)
        {
            g.setColour (b.glowColour.withAlpha (ga * b.alpha));
            g.fillRect (b.x - padX, b.topY - padY, b.w + padX * 2.0f, (b.botY - b.topY) + padY * 2.0f);
        }
        for (int si = 0; si < renderIR_.activeStrands; ++si)
            drawStrandCpu (renderIR_.strands[(size_t) si], true, false);
    }

    // History bars + RMS core
    for (const auto& b : renderIR_.bars)
    {
        g.setColour (b.colour.withAlpha (b.alpha));
        g.fillRect (b.x, b.topY, b.w, b.botY - b.topY);
        if (b.hasRms)
        {
            g.setColour (b.coreColour.withAlpha (clamp01 (b.alpha * 0.92f)));
            g.fillRect (b.x, b.rmsTopY, b.w, b.rmsBotY - b.rmsTopY);
        }
    }

    // Seam glow & Loom Head
    if (renderIR_.seam.showGlow)
    {
        const auto& sm = renderIR_.seam;
        g.setColour (sm.glowColour);
        g.fillRect (sm.x - sm.glowHalfW, sm.topY, sm.glowHalfW * 2.0f, sm.botY - sm.topY);
        g.setColour (sm.glowColour.withMultipliedAlpha (1.25f));
        g.fillRect (sm.x - sm.glowHalfW * 0.4f, sm.topY, sm.glowHalfW * 0.8f, sm.botY - sm.topY);
    }
    if (renderIR_.seam.showNeedle)
    {
        const auto& sm = renderIR_.seam;
        g.setColour (sm.coreColour);
        g.fillRect (sm.x - sm.coreHalfW, sm.topY, sm.coreHalfW * 2.0f, sm.botY - sm.topY);
    }

    // Main woven strands
    for (int si = 0; si < renderIR_.activeStrands; ++si)
        drawStrandCpu (renderIR_.strands[(size_t) si], false, false);

    // Seam drag feedback line
    if (hoveringSeam || draggingSeam)
    {
        const auto hintCol = renderIR_.useOledBg
                                 ? juce::Colours::white.withAlpha (draggingSeam ? 0.72f : 0.42f)
                                 : PinkXP::ink.withAlpha (draggingSeam ? 0.65f : 0.35f);
        g.setColour (hintCol);
        g.fillRect (geom.splitX - 0.75f, clip.getY() + 2.0f, 1.5f, clip.getHeight() - 4.0f);
    }
}

void WovenScopeModule::markVisualDirtyAndRequestFrame()
{
    irDirty_ = true;
    if (wantsGlSnapshot())
        buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaintFrameContent();
}
