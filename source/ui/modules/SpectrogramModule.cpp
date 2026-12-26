#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/palette/OkLchUtils.h"
#include <cmath>
#include <algorithm>

// ==========================================================
// SpectrogramModule
// ==========================================================

namespace
{
    inline y2k::palette::PaletteId toPaletteId (SpectrogramModule::ColourScheme s) noexcept
    {
        switch (s)
        {
            case SpectrogramModule::ColourScheme::DualAccent: return y2k::palette::PaletteId::dualAccent;
            case SpectrogramModule::ColourScheme::MiniMeter:  return y2k::palette::PaletteId::miniMeter;
            case SpectrogramModule::ColourScheme::Heat:       return y2k::palette::PaletteId::heat;
            case SpectrogramModule::ColourScheme::Magma:      return y2k::palette::PaletteId::magma;
            case SpectrogramModule::ColourScheme::Inferno:    return y2k::palette::PaletteId::inferno;
            case SpectrogramModule::ColourScheme::Plasma:     return y2k::palette::PaletteId::plasma;
            case SpectrogramModule::ColourScheme::Ice:        return y2k::palette::PaletteId::ice;
            case SpectrogramModule::ColourScheme::Viridis:    return y2k::palette::PaletteId::viridis;
            case SpectrogramModule::ColourScheme::Grey:       return y2k::palette::PaletteId::mono;
            case SpectrogramModule::ColourScheme::Theme:
            default:                                          return y2k::palette::PaletteId::theme;
        }
    }

    inline SpectrogramModule::ColourScheme fromPaletteId (y2k::palette::PaletteId p) noexcept
    {
        switch (p)
        {
            case y2k::palette::PaletteId::dualAccent: return SpectrogramModule::ColourScheme::DualAccent;
            case y2k::palette::PaletteId::miniMeter:  return SpectrogramModule::ColourScheme::MiniMeter;
            case y2k::palette::PaletteId::heat:       return SpectrogramModule::ColourScheme::Heat;
            case y2k::palette::PaletteId::magma:      return SpectrogramModule::ColourScheme::Magma;
            case y2k::palette::PaletteId::inferno:    return SpectrogramModule::ColourScheme::Inferno;
            case y2k::palette::PaletteId::plasma:     return SpectrogramModule::ColourScheme::Plasma;
            case y2k::palette::PaletteId::ice:        return SpectrogramModule::ColourScheme::Ice;
            case y2k::palette::PaletteId::viridis:    return SpectrogramModule::ColourScheme::Viridis;
            case y2k::palette::PaletteId::mono:       return SpectrogramModule::ColourScheme::Grey;
            default:                                  return SpectrogramModule::ColourScheme::Theme;
        }
    }
}

SpectrogramModule::SpectrogramModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::spectrogram), hub (h)
{
    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.addFrameListener (this);

    setMinSize     (96, 80);
    setDefaultSize (384, 224);
    setTitleText   ("Spectrogram");
    setControlPanelEnabled (true);

    invDbSpan_ = 1.0f / juce::jmax (1.0f, ceilDb - floorDb);

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        lastAppearanceGen_ = PinkXP::getAppearanceGeneration();
        lastFontGen_       = PinkXP::getFontGeneration();
        refreshSpectrogramColours();

        const bool themeDrivenPalette = (colourScheme == ColourScheme::Theme
                                      || colourScheme == ColourScheme::DualAccent);
        if (! themeDrivenPalette)
        {
            if (PinkXP::isThemeLivePreviewActive() && requestGlFrameOnly())
                return;
            buildGlSnapshot();
            repaint();
            return;
        }

        // 实时拖动调色期间仅刷新 GL 纹理色板，避免频繁整图软件重绘阻塞消息线程
        if (PinkXP::isThemeLivePreviewActive() && glDirectActive.load (std::memory_order_acquire))
        {
            rebuildPaletteLut();
            invalidateRingTexture();
            imageBufDirty_ = true;
            buildGlSnapshot();
            requestGlFrameOnly();
            return;
        }

        invalidateVisualGrading (true, false);
    });

    refreshSpectrogramColours();
    rebuildPaletteLut();
    lastAppearanceGen_ = PinkXP::getAppearanceGeneration();
    lastFontGen_       = PinkXP::getFontGeneration();
}

SpectrogramModule::~SpectrogramModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Spectrum);
}

float SpectrogramModule::activeMinFreqHz() const noexcept
{
    switch (freqRange)
    {
        case FreqRange::Music: return 30.0f;
        case FreqRange::Vocal: return 80.0f;
        case FreqRange::Bass:  return 20.0f;
        case FreqRange::Full:
        default:               return 20.0f;
    }
}

float SpectrogramModule::activeMaxFreqHz() const noexcept
{
    switch (freqRange)
    {
        case FreqRange::Music: return 12000.0f;
        case FreqRange::Vocal: return  8000.0f;
        case FreqRange::Bass:  return  1000.0f;
        case FreqRange::Full:
        default:               return 20000.0f;
    }
}

void SpectrogramModule::invalidateRingTexture() noexcept
{
    texCacheValid_     = false;
    lastBuiltWriteCol_ = -1;
    ringSeq_ += (juce::uint64) juce::jmax (1, cols) + 2u;
    if (ringSeq_ == 0)
        ringSeq_ = 1;
}

void SpectrogramModule::setCellPx (int px)
{
    const int clamped = juce::jlimit (1, 8, px);
    if (cellPx == clamped) return;
    cellPx = clamped;
    lastCanvasW = lastCanvasH = 0;
    invalidateRingTexture();
    imageBuf = juce::Image();
    imageBufDirty_ = true;
    repaint();
}

// ----------------------------------------------------------
// 持久化 + 控制面板
//   旧键（displayMode / speed / direction / colour / fftScale）完全兼容；
//   新键缺省时保留优雅默认值。
// ----------------------------------------------------------
juce::ValueTree SpectrogramModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("displayMode", (int) displayMode, nullptr);
    s.setProperty ("resolution",  (int) resolutionMode, nullptr);
    s.setProperty ("speed",       (double) pixelsPerSecond, nullptr);
    s.setProperty ("direction",   (int) direction, nullptr);
    s.setProperty ("colour",      (int) colourScheme, nullptr);
    y2k::palette::savePaletteId (s, "paletteId", toPaletteId (colourScheme));
    s.setProperty ("fftScale",    (int) fftScale, nullptr);
    s.setProperty ("floorDb",     (double) floorDb, nullptr);
    s.setProperty ("ceilDb",      (double) ceilDb, nullptr);
    s.setProperty ("gamma",       (double) contrastGamma, nullptr);
    s.setProperty ("slope",       (double) slopeDbPerOct, nullptr);
    s.setProperty ("timeSmooth",  (double) timeSmoothPct, nullptr);
    s.setProperty ("smooth",      smoothPixels, nullptr);
    s.setProperty ("pixelSize",   cellPx, nullptr);
    s.setProperty ("freqRange",   (int) freqRange, nullptr);
    s.setProperty ("showGrid",    showGrid, nullptr);
    s.setProperty ("showLabels",  showLabels, nullptr);
    return s;
}

void SpectrogramModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    bool gridInvalid    = false;
    bool paletteDirty   = false;
    bool tiltDirty      = false;
    bool gradingChanged = false;
    bool visualTouched  = false;

    if (state.hasProperty ("displayMode"))
    {
        const auto m = (DisplayMode) juce::jlimit (0, 2, (int) state.getProperty ("displayMode"));
        if (displayMode != m)
        {
            displayMode = m;
            std::fill (smoothColDb.begin(), smoothColDb.end(), kSilenceDb);
            visualTouched = true;
        }
    }
    if (state.hasProperty ("resolution"))
    {
        const auto rm = (ResolutionMode) juce::jlimit (0, 5, (int) state.getProperty ("resolution"));
        if (resolutionMode != rm)
        {
            resolutionMode = rm;
            lastMonoTotal_ = 0;
            std::fill (smoothColDb.begin(), smoothColDb.end(), kSilenceDb);
            visualTouched = true;
        }
    }
    if (state.hasProperty ("speed"))
        setScrollSpeed ((float) (double) state.getProperty ("speed"));
    if (state.hasProperty ("direction"))
    {
        const auto d = (Direction) juce::jlimit (0, 3, (int) state.getProperty ("direction"));
        if (direction != d) { direction = d; gridInvalid = true; }
    }
    {
        y2k::palette::PaletteId pid = y2k::palette::PaletteId::theme;
        if (y2k::palette::loadPaletteId (state, "paletteId", pid))
        {
            const auto c = fromPaletteId (pid);
            if (colourScheme != c) { colourScheme = c; paletteDirty = true; gradingChanged = true; }
        }
        else if (state.hasProperty ("colour"))
        {
            const auto c = (ColourScheme) juce::jlimit (0, 9, (int) state.getProperty ("colour"));
            if (colourScheme != c) { colourScheme = c; paletteDirty = true; gradingChanged = true; }
        }
    }
    if (state.hasProperty ("fftScale"))
    {
        const auto s = y2k::fscale::fromIndex ((int) state.getProperty ("fftScale"));
        if (fftScale != s) { fftScale = s; gridInvalid = true; tiltDirty = true; }
    }
    if (state.hasProperty ("floorDb"))
    {
        const float f = juce::jlimit (-110.0f, -30.0f, (float) (double) state.getProperty ("floorDb"));
        if (std::abs (floorDb - f) >= 1.0e-4f) { floorDb = f; gradingChanged = true; }
    }
    if (state.hasProperty ("ceilDb"))
    {
        const float c = juce::jlimit (-36.0f, 0.0f, (float) (double) state.getProperty ("ceilDb"));
        if (std::abs (ceilDb - c) >= 1.0e-4f) { ceilDb = c; gradingChanged = true; }
    }
    if (ceilDb < floorDb + 6.0f)
    {
        ceilDb  = juce::jlimit (-36.0f, 0.0f, floorDb + 6.0f);
        floorDb = juce::jmin (floorDb, ceilDb - 6.0f);
        gradingChanged = true;
    }
    if (state.hasProperty ("gamma"))
    {
        const float g = juce::jlimit (0.40f, 2.50f, (float) (double) state.getProperty ("gamma"));
        if (std::abs (contrastGamma - g) >= 1.0e-4f) { contrastGamma = g; paletteDirty = true; gradingChanged = true; }
    }
    if (state.hasProperty ("slope"))
    {
        const float sl = juce::jlimit (0.0f, 9.0f, (float) (double) state.getProperty ("slope"));
        if (std::abs (slopeDbPerOct - sl) >= 1.0e-4f) { slopeDbPerOct = sl; tiltDirty = true; gradingChanged = true; }
    }
    if (state.hasProperty ("timeSmooth"))
        setTimeSmooth ((float) (double) state.getProperty ("timeSmooth"));
    if (state.hasProperty ("smooth"))
    {
        const bool sm = (bool) state.getProperty ("smooth");
        if (smoothPixels != sm) { smoothPixels = sm; visualTouched = true; }
    }
    if (state.hasProperty ("pixelSize"))
    {
        const int px = juce::jlimit (1, 8, (int) state.getProperty ("pixelSize"));
        if (cellPx != px) { cellPx = px; gridInvalid = true; }
    }
    if (state.hasProperty ("freqRange"))
    {
        const auto fr = (FreqRange) juce::jlimit (0, 3, (int) state.getProperty ("freqRange"));
        if (freqRange != fr) { freqRange = fr; gridInvalid = true; tiltDirty = true; }
    }
    if (state.hasProperty ("showGrid"))
    {
        const bool sg = (bool) state.getProperty ("showGrid");
        if (showGrid != sg) { showGrid = sg; visualTouched = true; }
    }
    if (state.hasProperty ("showLabels"))
    {
        const bool sl = (bool) state.getProperty ("showLabels");
        if (showLabels != sl) { showLabels = sl; visualTouched = true; }
    }

    if (gridInvalid)
    {
        lastCanvasW = lastCanvasH = 0;
        invalidateRingTexture();
        imageBuf = juce::Image();
        imageBufDirty_ = true;
    }

    if (gradingChanged || paletteDirty || tiltDirty)
    {
        invalidateVisualGrading (paletteDirty, tiltDirty);
    }
    else if (gridInvalid || visualTouched)
    {
        buildGlSnapshot();
        repaint();
    }

    refreshControlPanel();
}

void SpectrogramModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // ---- 色彩与动态范围 ----
    out.push_back (ParamDef::choice ("colour", "Colours",
        y2k::palette::standardVizLabels(),
        "Theme adapts to the current skin; Dual Accent clashes Primary & Accent 2. "
        "MiniMeter, Heat, Magma, Inferno, Plasma, Ice, Viridis and Mono are unified studio colormaps.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("floorDb", "Floor", -110.0, -30.0, 2.0, " dB",
        "Noise floor cutoff. Raise it to keep quiet background clean and dark; lower it to reveal faint reverb tails.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("ceilDb", "Ceiling", -36.0, 0.0, 2.0, " dB",
        "Level that maps to peak brightness. Lowering Ceiling makes music harmonics glow brighter and richer.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("gamma", "Contrast", 0.40, 2.50, 0.05, "",
        "Brightness curve. Higher values sharpen contrast and darken faint haze; lower values lift quiet detail.")
        .in ("Colour"));
    out.push_back (ParamDef::slider ("slope", "Tilt", 0.0, 9.0, 0.5, " dB/oct",
        "Boosts higher frequencies around a 1 kHz pivot so hi-hats and upper harmonics shine evenly with bass.")
        .in ("Colour"));

    // ---- 清晰度与画质 ----
    out.push_back (ParamDef::choice ("shaper", "Sharpening",
        { "Classic", "Sharp", "Sharper" },
        "Classic: smooth raw FFT magnitude. Sharp: frequency reassignment blended with classic body for continuous note lines. "
        "Sharper: pure frequency reassignment that collapses tones into razor-thin particle beams.")
        .in ("Image"));
    out.push_back (ParamDef::choice ("resolution", "FFT mode",
        { "Multi-Res", "Multi-Res HQ", "Transient 1K", "Balanced 2K", "Harmonic 4K", "Deep 8K" },
        "Multi-Res: adaptive 5-band FFT (deep bass precision + crisp high-frequency melodies). "
        "Multi-Res HQ: 16K sub-bass for surgical bassline separation. "
        "1K-8K: fixed single-window waterfall presets from fast drum transients to dense harmonics.")
        .in ("Image"));
    out.push_back (ParamDef::slider ("timeSmooth", "Time smooth", 0.0, 80.0, 5.0, " %",
        "Smooths rapid horizontal flicker across columns while keeping note attacks crisp. 0% is raw frame-by-frame.")
        .in ("Image"));
    out.push_back (ParamDef::toggle ("smooth", "Smooth pixels",
        "ON uses silky linear filtering for a modern HD look. OFF uses sharp nearest-neighbour pixels for a Y2K retro look.")
        .in ("Image"));
    out.push_back (ParamDef::choice ("pixelSize", "Pixel size",
        { "1 px", "2 px", "3 px", "4 px" },
        "Grid cell size. 1 px gives maximum detail; larger cells create a chunky pixel-art waterfall.")
        .in ("Image"));

    // ---- 频率轴与标尺 ----
    out.push_back (ParamDef::choice ("fftScale", "FFT scale",
        { "Log", "Mel", "Linear" },
        "How frequency is laid out along the frequency axis. Log gives every octave equal room, "
        "Mel follows pitch perception, Linear gives equal Hz per pixel.")
        .in ("Axis"));
    out.push_back (ParamDef::choice ("freqRange", "Freq range",
        { "Full", "Music", "Vocal", "Bass" },
        "Zooms the frequency view: Full (20-20k Hz), Music (30-12k Hz), Vocal (80-8k Hz), or Bass (20-1k Hz).")
        .in ("Axis"));
    out.push_back (ParamDef::toggle ("showGrid", "Grid",
        "Overlay subtle reference lines along major frequency ticks.")
        .in ("Axis"));
    out.push_back (ParamDef::toggle ("showLabels", "Labels",
        "Show frequency ticks and older/newer direction hints. Turn OFF for a clean borderless waterfall.")
        .in ("Axis"));

    // ---- 滚动 ----
    out.push_back (ParamDef::choice ("direction", "Scroll direction",
        { "Leftwards", "Rightwards", "Upwards", "Downwards" },
        "Which way the picture moves. Leftwards: new sound enters on the right (classic). "
        "Upwards and Downwards turn the picture so time runs vertically and frequency runs left to right.")
        .in ("Scrolling"));
    out.push_back (ParamDef::slider ("speed", "Speed", 5.0, 120.0, 1.0, " px/s",
        "Scroll speed in pixels per second. Slower keeps a longer history on screen.")
        .in ("Scrolling"));
}

double SpectrogramModule::getParamValue (const juce::String& id) const
{
    if (id == "direction")  return (double) (int) direction;
    if (id == "speed")      return (double) pixelsPerSecond;
    if (id == "shaper")     return (double) (int) displayMode;
    if (id == "resolution") return (double) (int) resolutionMode;
    if (id == "colour")     return (double) y2k::palette::indexInRoster (
        y2k::palette::standardVizRoster().data(), y2k::palette::kStandardVizCount, toPaletteId (colourScheme), 0);
    if (id == "fftScale")   return (double) (int) fftScale;
    if (id == "floorDb")    return (double) floorDb;
    if (id == "ceilDb")     return (double) ceilDb;
    if (id == "gamma")      return (double) contrastGamma;
    if (id == "slope")      return (double) slopeDbPerOct;
    if (id == "timeSmooth") return (double) timeSmoothPct;
    if (id == "smooth")     return smoothPixels ? 1.0 : 0.0;
    if (id == "pixelSize")  return (double) juce::jlimit (0, 3, cellPx - 1);
    if (id == "freqRange")  return (double) (int) freqRange;
    if (id == "showGrid")   return showGrid ? 1.0 : 0.0;
    if (id == "showLabels") return showLabels ? 1.0 : 0.0;
    return 0.0;
}

void SpectrogramModule::setParamValue (const juce::String& id, double v)
{
    if      (id == "direction")  setDirection ((Direction) juce::jlimit (0, 3, juce::roundToInt (v)));
    else if (id == "speed")      setScrollSpeed ((float) v);
    else if (id == "shaper")     setDisplayMode ((DisplayMode) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "resolution") setResolutionMode ((ResolutionMode) juce::jlimit (0, 5, juce::roundToInt (v)));
    else if (id == "colour")     setColourScheme (fromPaletteId (y2k::palette::paletteAtRoster (
        y2k::palette::standardVizRoster().data(), y2k::palette::kStandardVizCount, juce::roundToInt (v))));
    else if (id == "fftScale")   setFftScale (y2k::fscale::fromIndex (juce::roundToInt (v)));
    else if (id == "floorDb")    setFloorDb ((float) v);
    else if (id == "ceilDb")     setCeilDb ((float) v);
    else if (id == "gamma")      setContrast ((float) v);
    else if (id == "slope")      setSlopeDbPerOct ((float) v);
    else if (id == "timeSmooth") setTimeSmooth ((float) v);
    else if (id == "smooth")     setSmoothPixels (v >= 0.5);
    else if (id == "pixelSize")  setCellPx (juce::jlimit (1, 4, juce::roundToInt (v) + 1));
    else if (id == "freqRange")  setFreqRange ((FreqRange) juce::jlimit (0, 3, juce::roundToInt (v)));
    else if (id == "showGrid")   setShowGrid (v >= 0.5);
    else if (id == "showLabels") setShowLabels (v >= 0.5);
}

void SpectrogramModule::setScrollSpeed (float pxPerSec)
{
    pixelsPerSecond = juce::jlimit (5.0f, 120.0f, pxPerSec);
}

void SpectrogramModule::setDirection (Direction d)
{
    if (direction == d) return;
    const bool orientationChanged = (isVertical() != (d == Direction::Up || d == Direction::Down));
    direction = d;
    if (orientationChanged)
        lastCanvasW = lastCanvasH = 0;
    invalidateRingTexture();
    imageBuf = juce::Image();
    imageBufDirty_ = true;
    buildGlSnapshot();
    repaint();
}

void SpectrogramModule::setFftScale (y2k::fscale::Scale s)
{
    if (fftScale == s) return;
    fftScale = s;
    lastCanvasW = lastCanvasH = 0;
    invalidateRingTexture();
    imageBuf = juce::Image();
    imageBufDirty_ = true;
    repaint();
}

void SpectrogramModule::setFreqRange (FreqRange r)
{
    if (freqRange == r) return;
    freqRange = r;
    lastCanvasW = lastCanvasH = 0;
    invalidateRingTexture();
    imageBuf = juce::Image();
    imageBufDirty_ = true;
    repaint();
}

void SpectrogramModule::setColourScheme (ColourScheme c)
{
    if (colourScheme == c) return;
    colourScheme = c;
    invalidateVisualGrading (true, false);
}

void SpectrogramModule::setFloorDb (float db)
{
    const float clamped = juce::jlimit (-110.0f, juce::jmin (-30.0f, ceilDb - 6.0f), db);
    if (std::abs (floorDb - clamped) < 1.0e-4f) return;
    floorDb = clamped;
    invalidateVisualGrading (false, false);
}

void SpectrogramModule::setCeilDb (float db)
{
    const float clamped = juce::jlimit (juce::jmax (-36.0f, floorDb + 6.0f), 0.0f, db);
    if (std::abs (ceilDb - clamped) < 1.0e-4f) return;
    ceilDb = clamped;
    invalidateVisualGrading (false, false);
}

void SpectrogramModule::setContrast (float g)
{
    const float clamped = juce::jlimit (0.40f, 2.50f, g);
    if (std::abs (contrastGamma - clamped) < 1.0e-4f) return;
    contrastGamma = clamped;
    invalidateVisualGrading (true, false);
}

void SpectrogramModule::setSlopeDbPerOct (float dbPerOct)
{
    const float clamped = juce::jlimit (0.0f, 9.0f, dbPerOct);
    if (std::abs (slopeDbPerOct - clamped) < 1.0e-4f) return;
    slopeDbPerOct = clamped;
    invalidateVisualGrading (false, true);
}

void SpectrogramModule::setTimeSmooth (float pct0To80)
{
    timeSmoothPct = juce::jlimit (0.0f, 80.0f, pct0To80);
}

void SpectrogramModule::setSmoothPixels (bool on)
{
    if (smoothPixels == on) return;
    smoothPixels = on;
    ringSeq_ += (juce::uint64) juce::jmax (1, cols) + 2u;
    if (ringSeq_ == 0)
        ringSeq_ = 1;
    buildGlSnapshot();
    repaint();
}

void SpectrogramModule::setShowGrid (bool on)
{
    if (showGrid == on) return;
    showGrid = on;
    repaint();
}

void SpectrogramModule::setShowLabels (bool on)
{
    if (showLabels == on) return;
    showLabels = on;
    repaint();
}

void SpectrogramModule::setDisplayMode (DisplayMode m)
{
    if (displayMode == m) return;
    displayMode = m;
    std::fill (smoothColDb.begin(), smoothColDb.end(), kSilenceDb);
    repaint();
}

void SpectrogramModule::setResolutionMode (ResolutionMode m)
{
    if (resolutionMode == m) return;
    resolutionMode = m;
    lastMonoTotal_ = 0;
    std::fill (smoothColDb.begin(), smoothColDb.end(), kSilenceDb);
    repaint();
}

void SpectrogramModule::invalidateVisualGrading (bool paletteDirty, bool tiltDirty)
{
    invDbSpan_ = 1.0f / juce::jmax (1.0f, ceilDb - floorDb);
    if (paletteDirty)
        rebuildPaletteLut();
    if (tiltDirty)
        rebuildRowTiltLut();
    invalidateRingTexture();
    imageBufDirty_ = true;
    // GL 直绘已接管时不重绘 CPU 软件位图（脱离/回退到软绘时由 ensureImage 按需重建）
    if (! glDirectActive.load (std::memory_order_acquire) && imageBuf.isValid())
        ensureImage(); // Re-check dimensions before a palette-triggered redraw.
    buildGlSnapshot();
    repaint();
}

// ----------------------------------------------------------
// 布局
// ----------------------------------------------------------
juce::Rectangle<int> SpectrogramModule::getCanvasBounds (juce::Rectangle<int> content) const
{
    return content;
}

// ----------------------------------------------------------
// Toybox：四方向十字声呐浮标（按住冻结时 0x 原地静止并柔淡退让）
// ----------------------------------------------------------
bool SpectrogramModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    const auto canvas = getToyCanvasBounds();
    if (! canvas.contains (panelPos))
        return false;
    out.kind = 1;
    out.rect = canvas.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void SpectrogramModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto canvas = getToyCanvasBounds();
    const float spd = getToyScrollPxPerSec();
    juce::Point<float> driftVel { -spd, 0.0f };
    switch (direction)
    {
        case Direction::Left:  driftVel = { -spd,  0.0f }; break;
        case Direction::Right: driftVel = {  spd,  0.0f }; break;
        case Direction::Up:    driftVel = {  0.0f, -spd }; break;
        case Direction::Down:  driftVel = {  0.0f,  spd }; break;
    }

    juce::Component::SafePointer<SpectrogramModule> safe (this);
    auto isFrozen = [safe]() -> bool
    {
        return safe != nullptr && safe->hold.active;
    };
    auto liveDisp = [safe]() -> juce::Point<float>
    {
        return (safe != nullptr) ? safe->getLiveWaterfallDisplacementPx()
                                 : juce::Point<float> {};
    };

    ctx.addModuleActorCapped (
        makeSpectrogramBuoyActor (hit.pos, canvas, driftVel,
                                  std::move (isFrozen), std::move (liveDisp)),
        6);
}

void SpectrogramModule::layoutContent (juce::Rectangle<int>)
{
}

void SpectrogramModule::resized()
{
    ModulePanel::resized();
}

// ----------------------------------------------------------
// 网格尺寸管理（存储原始 dB 值）
// ----------------------------------------------------------
void SpectrogramModule::ensureGrid (int canvasW, int canvasH)
{
    // 窗口边界实时拖拽缩放期保留现有网格与瀑布纹理（GL / CPU 绘制路径均已支持线性拉伸到 plot），
    // 避免每拖动 1px 就清空整个语谱瀑布并重新分配 gridData 与 imageBuf。
    if (PinkXP::isInteractiveWindowResizeActive()
        && rows > 0 && cols > 0
        && (int) gridData.size() == rows * cols)
        return;

    canvasW = juce::jmax (1, canvasW);
    canvasH = juce::jmax (1, canvasH);

    const int spanColsPx = isVertical() ? canvasH : canvasW;
    const int spanRowsPx = isVertical() ? canvasW : canvasH;
    int newCols = juce::jmax (1, spanColsPx / cellPx);
    int newRows = juce::jmax (1, spanRowsPx / cellPx);

    // 软件回退大窗口/全屏保护（如 Steam 单 GL 脱离大窗或纯 CPU 绘制）：
    //   面积 > 480k 逻辑像素时限制内部网格上限为 1280x640，将双倍环形位图从 30~65 MB 压至 <= 6.5 MB，
    //   并大幅降低每帧多分辨率 FFT 重分配行数；onFrame 按实际列数等比缩放推进速率以保持屏幕滚动速度与悬停时间读数完全不变。
    if (! wantsGlSnapshot()
        && ! glDirectActive.load (std::memory_order_acquire)
        && (juce::int64) canvasW * (juce::int64) canvasH > 480000)
    {
        newCols = juce::jmin (newCols, 1280);
        newRows = juce::jmin (newRows, 640);
    }

    if (canvasW == lastCanvasW && canvasH == lastCanvasH
        && newRows == rows && newCols == cols
        && (int) gridData.size() == rows * cols)
        return;

    // Layout may change between audio columns. Don't leave a smaller double
    // buffer accessible to theme callbacks before the next paint or sample.
    if (rows != newRows || cols != newCols)
        imageBuf = {};
    rows = newRows;
    cols = newCols;
    gridData.assign ((size_t) rows * (size_t) cols, kSilenceDb);
    colDbBuf.assign ((size_t) rows, kSilenceDb);
    smoothColDb.assign ((size_t) rows, kSilenceDb);
    writeCol = 0;

    lastCanvasW = canvasW;
    lastCanvasH = canvasH;
    invalidateRingTexture();
    imageBufDirty_ = true;

    rebuildRowTiltLut();
}

// ----------------------------------------------------------
// 色彩体系：8 套多段感知色阶 + LUT 预烘焙
// ----------------------------------------------------------
void SpectrogramModule::refreshSpectrogramColours()
{
    // 单一真相来源（SSOT）：内置预设与自定义主题统一取 PinkXP::getCurrentTheme()，
    //   避免自定义主题走 getCustomSecondary()(=desktop) 导致浅画布预设保存后反黑漂移。
    const auto& theme = PinkXP::getCurrentTheme();
    spectrogramBaseColour_   = theme.content;
    spectrogramAccentColour_ = theme.swatch;
}

bool SpectrogramModule::syncAppearanceIfChanged()
{
    const auto appGen  = PinkXP::getAppearanceGeneration();
    const auto fontGen = PinkXP::getFontGeneration();
    if (appGen == lastAppearanceGen_ && fontGen == lastFontGen_)
        return false;

    lastAppearanceGen_ = appGen;
    lastFontGen_       = fontGen;
    refreshSpectrogramColours();
    rebuildPaletteLut();
    invalidateRingTexture();
    imageBufDirty_     = true;
    return true;
}

bool SpectrogramModule::isDarkPalette() const noexcept
{
    if (colourScheme != ColourScheme::Theme && colourScheme != ColourScheme::DualAccent)
        return true;
    return spectrogramBaseColour_.getPerceivedBrightness() <= 0.55f;
}

juce::Colour SpectrogramModule::intensityToColour (float t) const noexcept
{
    t = juce::jlimit (0.0f, 1.0f, t);
    const bool lightBase = (colourScheme == ColourScheme::Theme || colourScheme == ColourScheme::DualAccent)
                         && (spectrogramBaseColour_.getPerceivedBrightness() > 0.55f);
    const auto base = y2k::palette::samplePalette (toPaletteId (colourScheme), t, lightBase);
    return PinkXP::isChromaKeySkin() ? PinkXP::chromaKeyFade (base, t) : base;
}

void SpectrogramModule::rebuildPaletteLut()
{
    for (int i = 0; i < 256; ++i)
    {
        const float lin = (float) i * (1.0f / 255.0f);
        const float curved = std::pow (lin, contrastGamma);
        paletteLut_[(size_t) i] = intensityToColour (curved).getARGB();
    }
}

void SpectrogramModule::rebuildRowTiltLut()
{
    rowTiltDb_.assign ((size_t) juce::jmax (0, rows), 0.0f);
    if (rows <= 0) return;

    const double sr      = hub.getSampleRate();
    const double nyquist = (sr > 0.0) ? sr * 0.5 : 24000.0;
    tiltSampleRate_      = sr;

    const double fMin = (double) activeMinFreqHz();
    const double fMax = juce::jmin ((double) activeMaxFreqHz(), nyquist * 0.95);
    if (fMax <= fMin || slopeDbPerOct <= 1.0e-5f)
        return;

    // r = 0 顶 = 高频，r = rows-1 底 = 低频
    const double denom = (double) juce::jmax (1, rows - 1);
    for (int r = 0; r < rows; ++r)
    {
        const double u = 1.0 - (double) r / denom;
        const double f = y2k::fscale::fromUnit (fftScale, u, fMin, fMax);
        rowTiltDb_[(size_t) r] = slopeDbPerOct * (float) std::log2 (juce::jmax (20.0, f) / 1000.0);
    }
}

// ----------------------------------------------------------
// 一帧 dB → 写入环形列
// ----------------------------------------------------------
void SpectrogramModule::pushColumn (const std::vector<float>& rowsDb)
{
    if (rows <= 0 || cols <= 0 || gridData.empty()) return;
    if ((int) rowsDb.size() != rows) return;

    // rowsDb 顺序为 低频(0) → 高频(rows-1)，写入翻转到 r=0 高频、r=rows-1 低频
    for (int i = 0; i < rows; ++i)
        set (rows - 1 - i, writeCol, rowsDb[(size_t) i]);

    writeCol = (writeCol + 1) % cols;
    if (++ringSeq_ == 0)
        ringSeq_ = 1;

    waterfallColsScrolled_ += 1.0;
    const auto plot = getCanvasBounds (getContentBounds()).reduced (2);
    const int spanColsPx = juce::jmax (1, isVertical() ? plot.getHeight() : plot.getWidth());
    const double stepPx = (double) spanColsPx / (double) juce::jmax (1, cols);
    switch (direction)
    {
        case Direction::Left:  waterfallDispPx_.x -= stepPx; break;
        case Direction::Right: waterfallDispPx_.x += stepPx; break;
        case Direction::Up:    waterfallDispPx_.y -= stepPx; break;
        case Direction::Down:  waterfallDispPx_.y += stepPx; break;
    }
}

// ----------------------------------------------------------
// onFrame
// ----------------------------------------------------------
void SpectrogramModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    if (! frame.has (AnalyserHub::Kind::Spectrum)) return;

    const bool appearanceChanged = syncAppearanceIfChanged();

    if (hold.active)
    {
        scrollPacer_.reset (true);
        lastMonoTotal_ = 0;
        if (appearanceChanged)
        {
            buildGlSnapshot();
            repaint();
        }
        return;
    }

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto plot   = canvas.reduced (2);
    ensureGrid (plot.getWidth(), plot.getHeight());
    if (rows <= 0) return;

    const double sr      = hub.getSampleRate();
    const double nyquist = (sr > 0.0) ? sr * 0.5 : 24000.0;
    if (std::abs (sr - tiltSampleRate_) > 1.0)
        rebuildRowTiltLut();

    const float fMin = activeMinFreqHz();
    const float fMax = juce::jmin (activeMaxFreqHz(), (float) (nyquist * 0.95));
    if (fMax <= fMin) return;

    // 1) 使用 VBlankPacer 同步的 frame.dtSec + ScrollPacer 锁帧推进列数，
    //    彻底消除消息线程墙钟抖动导致的变速卡顿与 2 Hz 亚像素明暗拍频闪烁。
    const float dtSec = juce::jlimit (0.001f, 0.1f, frame.dtSec);
    const int spanColsPx = juce::jmax (1, isVertical() ? plot.getHeight() : plot.getWidth());
    const float effPixelsPerSec = (cols > 0)
        ? (pixelsPerSecond * ((float) (cols * cellPx) / (float) spanColsPx))
        : pixelsPerSecond;
    int nCols = scrollPacer_.step (dtSec, effPixelsPerSec, cellPx);
    if (cols > 0 && nCols > cols) nCols = cols;
    if (nCols < 0) nCols = 0;

    const float relAlpha = juce::jlimit (0.0f, 0.80f, timeSmoothPct * 0.01f);
    const bool  needSample = (nCols > 0);

    // 2) 采样 + 多分辨率单帧解析重分配 + 写入历史列
    const bool glActive = glDirectActive.load (std::memory_order_acquire);
    if (glActive)
    {
        if (imageBuf.isValid())
            imageBuf = juce::Image();
    }
    else if (nCols > 0)
    {
        ensureImage();
    }

    if (needSample)
    {
        if ((int) colDbBuf.size() != rows)    colDbBuf.assign ((size_t) rows, kSilenceDb);
        if ((int) smoothColDb.size() != rows) smoothColDb.assign ((size_t) rows, kSilenceDb);

        const int reqWin = y2k::spectrogram::MultiResSpectrogramEngine::requiredWindowSamples (
            resolutionMode, sr, 0);
        const int maxCap = AnalyserHub::monoHistoryBufferSize;
        const int extraWanted = (nCols > 1)
            ? juce::jlimit (0, juce::jmax (0, maxCap - reqWin),
                            (int) std::ceil ((double) dtSec * ((sr > 0.0) ? sr : 48000.0)))
            : 0;
        const int snapLen = juce::jlimit (512, maxCap, reqWin + extraWanted);
        if ((int) monoSnapBuf_.size() < snapLen)
            monoSnapBuf_.resize ((size_t) maxCap, 0.0f);

        const juce::uint64 curTotal = hub.getMonoHistorySnapshot (monoSnapBuf_.data(), snapLen);
        int newSamples = 0;
        if (nCols > 1 && lastMonoTotal_ > 0 && curTotal >= lastMonoTotal_)
        {
            const juce::uint64 delta = curTotal - lastMonoTotal_;
            const juce::uint64 maxOff = (juce::uint64) juce::jmax (0, snapLen - reqWin);
            newSamples = (int) juce::jmin (delta, maxOff);
        }
        lastMonoTotal_ = curTotal;

        const bool needClassic = (displayMode == DisplayMode::Classic || displayMode == DisplayMode::Sharp);
        const bool needReass   = (displayMode == DisplayMode::Sharp   || displayMode == DisplayMode::Sharper);
        if (needReass)   rowMagBuf.resize (rows);
        if (needClassic) classicMagBuf.resize (rows);
        if (displayMode == DisplayMode::Sharp && (int) sharpBlendBuf.size() != rows)
            sharpBlendBuf.assign ((size_t) rows, 0.0f);

        auto analyzeAtOffset = [&] (int endOffsetSamples)
        {
            y2k::spectrogram::PrecomputedRawFft sharedMax {};
            const y2k::spectrogram::PrecomputedRawFft* sharedPtr = nullptr;
            if (endOffsetSamples == 0 && hub.getSharedRawMidFft (reqWin, sharedRawRe_, sharedRawIm_))
            {
                sharedMax.fftSize = reqWin;
                sharedMax.rawRe   = sharedRawRe_.data();
                sharedMax.rawIm   = sharedRawIm_.data();
                sharedPtr         = &sharedMax;
            }

            multiResEngine_.analyzeColumn (
                monoSnapBuf_.data(),
                snapLen,
                endOffsetSamples,
                sr,
                resolutionMode,
                0,
                rows,
                fMin,
                fMax,
                fftScale,
                needClassic,
                needReass,
                needClassic ? classicMagBuf.getRawDataPointer() : nullptr,
                needReass   ? rowMagBuf.getRawDataPointer()     : nullptr,
                sharedPtr);

            if (displayMode == DisplayMode::Classic)
            {
                const float* cPtr = classicMagBuf.getRawDataPointer();
                for (int i = 0; i < rows; ++i)
                    colDbBuf[(size_t) i] = juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, std::abs (cPtr[i])));
            }
            else if (displayMode == DisplayMode::Sharp)
            {
                // Sharp（默认）：丝滑 2px 聚焦乐音脊线 + 乐音光晕抑制（压暗 -20 dB）+ 宽带瞬态保留（-11 dB）
                y2k::spectrogram::blendSharpColumn (
                    rowMagBuf.getRawDataPointer(),
                    classicMagBuf.getRawDataPointer(),
                    rows,
                    sharpBlendBuf.data());
                for (int i = 0; i < rows; ++i)
                    colDbBuf[(size_t) i] = juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, sharpBlendBuf[(size_t) i]));
            }
            else
            {
                // Sharper：纯多分辨率解析重分配光束（高低频同时清晰、无全局门限吞高频）
                const float* rPtr = rowMagBuf.getRawDataPointer();
                for (int i = 0; i < rows; ++i)
                    colDbBuf[(size_t) i] = juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, std::abs (rPtr[i])));
            }

            // 非对称时间平滑（起音保持利落、拖尾滤除横向噪点颗粒）
            if (relAlpha > 0.001f)
            {
                const float atkAlpha = relAlpha * 0.45f;
                for (int i = 0; i < rows; ++i)
                {
                    const float cur = colDbBuf[(size_t) i];
                    const float prv = smoothColDb[(size_t) i];
                    const float a   = (cur > prv) ? atkAlpha : relAlpha;
                    smoothColDb[(size_t) i] = (prv <= -135.0f) ? cur : (prv * a + cur * (1.0f - a));
                }
            }
        };

        const auto& activeColDb = (relAlpha > 0.001f) ? smoothColDb : colDbBuf;

        // 每帧最多执行 4 次独立时间切片分析（高滚动速度下逐列精确对齐时间，偶发卡顿不雪崩）
        constexpr int kMaxDistinctSlices = 4;
        const int distinctSlices = juce::jmin (nCols, kMaxDistinctSlices);
        int lastSliceIdx = -1;

        for (int k = 0; k < nCols; ++k)
        {
            const int sliceIdx = (distinctSlices > 1) ? ((k * distinctSlices) / nCols) : 0;
            if (sliceIdx != lastSliceIdx)
            {
                const int endOffset = (distinctSlices > 1 && newSamples > 0)
                    ? (int) std::round ((double) (distinctSlices - 1 - sliceIdx)
                                        / (double) distinctSlices * (double) newSamples)
                    : 0;
                analyzeAtOffset (endOffset);
                lastSliceIdx = sliceIdx;
            }

            pushColumn (activeColDb);
            if (! glActive)
                writeLatestColumnToImage();
        }

        if (nCols >= cols)
            invalidateRingTexture();
        if (glActive)
            imageBufDirty_ = true;
    }

    // 本帧无新列且外观/滤镜/画布均已同步时直接跳过快照与重绘（GL 与软件浮窗统一零无效唤醒）
    if (wantsGlSnapshot())
    {
        if (glActive && ! appearanceChanged && nCols == 0
            && texCacheValid_ && lastBuiltWriteCol_ == writeCol
            && ringSeq_ != 0
            && glTexUploadedGen.load (std::memory_order_acquire) == ringSeq_
            && smoothPixels == lastUploadedLinear_)
            return;

        buildGlSnapshot();
        if (! requestGlFrameOnly())
            repaintFrameContent();
    }
    else
    {
        if (! appearanceChanged && nCols == 0 && ! imageBufDirty_)
            return;

        // 软件浮窗（如 Steam Overlay 单 GL 模式）下，列推进已由 VBlankPacer + ScrollPacer 严格锁帧，
        //   直接标脏画布并在 FloatingModuleWindow::flushPacedRepaint() 中同拍提交，彻底消除 30Hz 节流掉帧卡顿。
        const auto area = getFrameRepaintBounds();
        if (area.isEmpty())
            repaint();
        else
            repaint (area);
    }
}

// ----------------------------------------------------------
// GlDirectModuleBase 钩子（纹理通道）
// ----------------------------------------------------------
juce::Rectangle<int> SpectrogramModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return getCanvasBounds (contentBounds);
}

void SpectrogramModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    drawAxisLabels (g, canvas.reduced (2));
    if (hoverActive)
        drawHoverRuler (g, canvas);
}

void SpectrogramModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const bool chromaHidden = PinkXP::isChromaKeySkin() && ! PinkXP::isChromaRevealed (*this);
    if (! (chromaHidden && PinkXP::isTransparentBackdrop()))
    {
        g.setColour (chromaHidden
                         ? PinkXP::chromaKeyGreen()
                         : PinkXP::content);
        g.fillRect (contentBounds);
    }

    const auto canvas = getCanvasBounds (contentBounds);
    drawBackground (g, canvas);

    if (canvas.getWidth() <= 8 || canvas.getHeight() <= 8)
        return;

    const auto plot = canvas.reduced (2);
    if (plot.getWidth() <= 4 || plot.getHeight() <= 4) return;

    auto* self = const_cast<SpectrogramModule*> (this);
    self->syncAppearanceIfChanged();
    self->ensureGrid (plot.getWidth(), plot.getHeight());
    self->ensureImage();
    if (rows <= 0 || cols <= 0 || ! imageBuf.isValid()) return;

    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (plot);
        const int cw = plot.getWidth();
        const int ch = plot.getHeight();
        const bool forceLowResample = (! smoothPixels) || ((juce::int64) cw * (juce::int64) ch > 360000);
        g.setImageResamplingQuality (forceLowResample ? juce::Graphics::lowResamplingQuality
                                                      : juce::Graphics::mediumResamplingQuality);

        g.setOpacity (1.0f);
        if (direction == Direction::Left)
        {
            // 软件浮窗高速直通路径：imageBuf 已经是双拷贝环形图，[writeCol .. writeCol+cols) 天然连续，
            //   直接走轴对齐 drawImage（1:1 时为纯 memcpy 拷贝），比 drawImageTransformed 仿射重采样快 10~20×。
            g.drawImage (imageBuf,
                         plot.getX(), plot.getY(), cw, ch,
                         writeCol, 0, cols, rows,
                         false);
        }
        else
        {
            const float wc = (float) writeCol;
            const float px = (float) plot.getX(), py = (float) plot.getY();
            juce::AffineTransform xform;
            if (! isVertical())
            {
                const float sx = (float) cw / (float) cols;
                const float sy = (float) ch / (float) rows;
                xform = juce::AffineTransform (-sx, 0.0f, px + (wc + (float) cols) * sx,
                                               0.0f, sy, py);
            }
            else
            {
                const float sx = (float) cw / (float) rows;
                const float sy = (float) ch / (float) cols;
                if (direction == Direction::Up)
                    xform = juce::AffineTransform (0.0f, -sx, px + (float) rows * sx,
                                                   sy, 0.0f, py - wc * sy);
                else
                    xform = juce::AffineTransform (0.0f, -sx, px + (float) rows * sx,
                                                   -sy, 0.0f, py + (wc + (float) cols) * sy);
            }
            g.drawImageTransformed (imageBuf, xform, false);
        }
        PinkXP::Craft::drawCanvasFinishOverlay (g, plot);
    }

    drawAxisLabels (g, plot);
    if (hoverActive)
        drawHoverRuler (g, canvas);
}

void SpectrogramModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;

    syncAppearanceIfChanged();

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto plot   = canvas.reduced (2);
    if (plot.getWidth() <= 4 || plot.getHeight() <= 4)
        return;

    if (rows <= 0 || cols <= 0)
        ensureGrid (plot.getWidth(), plot.getHeight());
    if (rows <= 0 || cols <= 0)
        return;

    auto snap = beginGlSnapshot();
    snap->canvasLocal = canvas;
    snap->texLinear   = smoothPixels;

    if (isVertical())
    {
        // Up / Down 方向：使用展开纹理缓存（时间纵向，频率横向）
        const int  expectedW = rows;
        const int  expectedH = cols;
        const size_t expectedPix = (size_t) expectedW * (size_t) expectedH;

        const bool cacheHit = texCacheValid_
                           && lastBuiltDir_ == direction
                           && lastBuiltWriteCol_ == writeCol
                           && texCacheW_ == expectedW
                           && texCacheH_ == expectedH
                           && texPixelsCache_.size() == expectedPix;
        if (! cacheHit)
        {
            buildUnrolledTexture (texPixelsCache_, texCacheW_, texCacheH_);
            texCacheValid_     = true;
            lastBuiltDir_      = direction;
            lastBuiltWriteCol_ = writeCol;
        }

        snap->texW          = texCacheW_;
        snap->texH          = texCacheH_;
        snap->texTransposed = false;
        snap->texWrapRepeatT = false;
        snap->texScrollU    = 0.0f;
        snap->texWinW       = 1.0f;
        snap->texTargetRect = plot;
        snap->fxRect        = snap->texTargetRect;
        snap->texDataGen    = ringSeq_;

        const juce::uint64 uploaded = glTexUploadedGen.load (std::memory_order_acquire);
        const bool gpuUpToDate = glDirectActive.load (std::memory_order_acquire)
                              && (uploaded != 0)
                              && (uploaded == ringSeq_)
                              && (smoothPixels == lastUploadedLinear_);
        if (gpuUpToDate)
        {
            snap->texDirty = false;
        }
        else
        {
            snap->texDirty      = true;
            lastUploadedLinear_ = smoothPixels;
            snap->texPixels     = texPixelsCache_;
        }

        appendWellFrame (snap->vertices, canvas, PinkXP::content);
        snap->segments.push_back ({ 0, (int) (snap->vertices.size() / 6), Primitive::Triangles });
        publishGlSnapshot (std::move (snap));
        return;
    }

    // ---- Left / Right 方向：列主序环形纹理（texW = rows, texH = cols, GL_REPEAT）+ O(新增列) 增量上传 ----
    //   1. 彻底取消双倍宽全量 memcpy + 全图 glTexSubImage2D（每帧上传从 ~2-4 MB 降至 ~1-2 KB）；
    //   2. 严格对齐整列纹素中心，根治 GL_LINEAR 亚像素 sRGB 50% 亮度衰减引起的 ~2 Hz 全屏明暗闪烁，
    //      同时消除 (cols - 2)/cols 横向拉伸摩尔纹与接缝混色。
    snap->texW           = rows;
    snap->texH           = cols;
    snap->texTransposed  = true;
    snap->texWrapRepeatT = true;
    snap->texTargetRect  = plot;
    snap->fxRect         = snap->texTargetRect;

    const float invCols = 1.0f / (float) juce::jmax (1, cols);
    if (smoothPixels && cols >= 2)
    {
        const float spanCols = (float) (cols - 1);
        if (direction == Direction::Left)
        {
            snap->texScrollU = ((float) writeCol + 0.5f) * invCols;
            snap->texWinW    = spanCols * invCols;
        }
        else
        {
            snap->texScrollU = ((float) writeCol + spanCols + 0.5f) * invCols;
            snap->texWinW    = -spanCols * invCols;
        }
    }
    else
    {
        if (direction == Direction::Left)
        {
            snap->texScrollU = (float) writeCol * invCols;
            snap->texWinW    = 1.0f;
        }
        else
        {
            snap->texScrollU = ((float) writeCol + (float) cols) * invCols;
            snap->texWinW    = -1.0f;
        }
    }

    {
        const size_t totalPix = (size_t) rows * (size_t) cols;
        if ((lastBuiltDir_ != Direction::Left && lastBuiltDir_ != Direction::Right)
            || texCacheW_ != rows
            || texCacheH_ != cols
            || texPixelsCache_.size() != totalPix)
            texCacheValid_ = false;

        const juce::uint32* const lut      = paletteLut_.data();
        const float               scale255 = invDbSpan_ * 255.0f;
        const int                 tiltSize = (int) rowTiltDb_.size();
        const float* const        tiltPtr  = rowTiltDb_.data();

        auto rasterizeCol = [&] (int c)
        {
            juce::uint32* const dstCol = texPixelsCache_.data() + (size_t) c * (size_t) rows;
            for (int r = 0; r < rows; ++r)
            {
                const float rowOffset = ((r < tiltSize) ? tiltPtr[r] : 0.0f) - floorDb;
                const float t255 = (gridData[(size_t) (r * cols + c)] + rowOffset) * scale255;
                const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
                dstCol[r] = lut[idx];
            }
        };

        bool rebuiltFull = false;
        if (! texCacheValid_)
        {
            texPixelsCache_.resize (totalPix);
            for (int c = 0; c < cols; ++c)
                rasterizeCol (c);
            texCacheValid_     = true;
            texCacheW_         = rows;
            texCacheH_         = cols;
            lastBuiltDir_      = direction;
            lastBuiltWriteCol_ = writeCol;
            rebuiltFull        = true;
        }
        else
        {
            lastBuiltDir_ = direction;
            const int pending = (lastBuiltWriteCol_ < 0)
                                    ? cols
                                    : ((writeCol - lastBuiltWriteCol_ + cols) % cols);
            if (pending > 0)
            {
                for (int k = 0; k < pending; ++k)
                    rasterizeCol ((writeCol - 1 - k + cols) % cols);
            }
            lastBuiltWriteCol_ = writeCol;
        }

        const juce::uint64 uploaded = glTexUploadedGen.load (std::memory_order_acquire);
        const bool needFull = rebuiltFull
                           || (! glDirectActive.load (std::memory_order_acquire))
                           || (uploaded == 0)
                           || (ringSeq_ < uploaded)
                           || ((ringSeq_ - uploaded) >= (juce::uint64) cols)
                           || (smoothPixels != lastUploadedLinear_);

        snap->texDataGen = ringSeq_;
        if (needFull)
        {
            snap->texDirty      = true;
            lastUploadedLinear_ = smoothPixels;
            snap->texPixels     = texPixelsCache_;
        }
        else if (ringSeq_ > uploaded)
        {
            snap->texDirty = false;
            const int delta     = (int) (ringSeq_ - uploaded);
            const int count     = juce::jmin (cols, delta + 1);
            const int start     = (writeCol - count + cols) % cols;
            const int firstRun  = juce::jmin (count, cols - start);
            const int secondRun = count - firstRun;

            auto pushPatch = [&] (int rowStart, int rowCount)
            {
                if (rowCount <= 0) return;
                const size_t offset = (size_t) rowStart * (size_t) rows;
                const size_t nPix   = (size_t) rowCount * (size_t) rows;
                y2k::lab::pushRecycledTexRowPatch (*snap, rowStart, rowCount,
                                                   texPixelsCache_.data() + offset, nPix);
            };

            pushPatch (start, firstRun);
            if (secondRun > 0)
                pushPatch (0, secondRun);
        }
        else
        {
            snap->texDirty = false;
        }
    }

    // 透明模式下 appendWellFrame 不产出底板顶点（0 顶点占位段保活 Editor 纹理通道绘制）
    appendWellFrame (snap->vertices, canvas, PinkXP::content);
    snap->segments.push_back ({ 0, (int) (snap->vertices.size() / 6), Primitive::Triangles });
    publishGlSnapshot (std::move (snap));
}

void SpectrogramModule::buildUnrolledTexture (std::vector<juce::uint32>& out, int& outW, int& outH) const
{
    const bool vertical = isVertical();
    outW = vertical ? rows : cols;
    outH = vertical ? cols : rows;
    out.resize ((size_t) outW * (size_t) outH);

    const juce::uint32* const lut      = paletteLut_.data();
    const float               scale255 = invDbSpan_ * 255.0f;
    const int                 tiltSize = (int) rowTiltDb_.size();
    const float* const        tiltPtr  = rowTiltDb_.data();
    juce::uint32* const       dstBase  = out.data();

    for (int r = 0; r < rows; ++r)
    {
        const float rowOffset = ((r < tiltSize) ? tiltPtr[r] : 0.0f) - floorDb;
        const float* const srcRow = gridData.data() + (size_t) r * (size_t) cols;

        if (direction == Direction::Right)
        {
            juce::uint32* const dstRow = dstBase + (size_t) (rows - 1 - r) * (size_t) outW;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                const float t255 = (srcRow[c] + rowOffset) * scale255;
                const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
                dstRow[cols - 1 - tau] = lut[idx];
            }
        }
        else if (direction == Direction::Up)
        {
            const int x = rows - 1 - r;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                const float t255 = (srcRow[c] + rowOffset) * scale255;
                const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
                dstBase[(size_t) (cols - 1 - tau) * (size_t) outW + (size_t) x] = lut[idx];
            }
        }
        else // Direction::Down
        {
            const int x = rows - 1 - r;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                const float t255 = (srcRow[c] + rowOffset) * scale255;
                const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
                dstBase[(size_t) tau * (size_t) outW + (size_t) x] = lut[idx];
            }
        }
    }
}

void SpectrogramModule::hoverToFreqAndAge (juce::Rectangle<int> canvas, juce::Point<int> p,
                                           float& freqHz, float& secondsAgo) const
{
    const double sampleRate = hub.getSampleRate();
    const double nyquist    = (sampleRate > 0.0) ? sampleRate * 0.5 : 24000.0;
    const double fMin       = (double) activeMinFreqHz();
    const double fMax       = juce::jmin ((double) activeMaxFreqHz(), nyquist * 0.95);

    float freqT = 0.0f, ageFrac = 0.0f;
    switch (direction)
    {
        case Direction::Left:
            freqT   = 1.0f - (float) (p.y - canvas.getY()) / (float) juce::jmax (1, canvas.getHeight());
            ageFrac = (float) (canvas.getRight() - p.x) / (float) juce::jmax (1, canvas.getWidth());
            break;
        case Direction::Right:
            freqT   = 1.0f - (float) (p.y - canvas.getY()) / (float) juce::jmax (1, canvas.getHeight());
            ageFrac = (float) (p.x - canvas.getX()) / (float) juce::jmax (1, canvas.getWidth());
            break;
        case Direction::Up:
            freqT   = (float) (p.x - canvas.getX()) / (float) juce::jmax (1, canvas.getWidth());
            ageFrac = 1.0f - (float) (p.y - canvas.getY()) / (float) juce::jmax (1, canvas.getHeight());
            break;
        case Direction::Down:
            freqT   = (float) (p.x - canvas.getX()) / (float) juce::jmax (1, canvas.getWidth());
            ageFrac = (float) (p.y - canvas.getY()) / (float) juce::jmax (1, canvas.getHeight());
            break;
    }

    freqHz = (float) y2k::fscale::fromUnit (fftScale, juce::jlimit (0.0, 1.0, (double) freqT), fMin, fMax);
    const float spanPx = isVertical() ? (float) canvas.getHeight() : (float) canvas.getWidth();
    secondsAgo = juce::jlimit (0.0f, 1.0f, ageFrac) * spanPx / juce::jmax (1.0f, pixelsPerSecond);
}

void SpectrogramModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto pos    = e.getPosition();
    const bool inside = canvas.contains (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (canvas);
    }
}

void SpectrogramModule::mouseDrag (const juce::MouseEvent& e)
{
    ModulePanel::mouseDrag (e);
    if (isPanelChromePointerActive())
    {
        if (hoverActive)
        {
            hoverActive = false;
            repaintHover (getCanvasBounds (getContentBounds()));
        }
        return;
    }

    const auto canvas = getCanvasBounds (getContentBounds());
    const auto pos    = e.getPosition();
    const bool inside = canvas.contains (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (canvas);
    }
}

void SpectrogramModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

void SpectrogramModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);

    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;

    if (e.mods.isLeftButtonDown()
        && getCanvasBounds (getContentBounds()).contains (e.getPosition())
        && ! getControlDrawerBounds().contains (e.getPosition()))
    {
        hold.press();
        repaint();
    }
}

void SpectrogramModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);

    if (hold.active)
    {
        hold.release();
        repaint();
    }
}

void SpectrogramModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (hoverActive)
    {
        hoverActive = false;
        repaint (getCanvasBounds (getContentBounds()));
    }
}

void SpectrogramModule::drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (! hoverActive || ! canvas.contains (hoverPos))
        return;

    float freqHz = 0.0f, secondsAgo = 0.0f;
    hoverToFreqAndAge (canvas, hoverPos, freqHz, secondsAgo);

    juce::String readout = PinkXP::formatFreqHz (freqHz)
                         + "  " + juce::String (-secondsAgo, 1) + " s";

    // 悬停即显示当前频率坐标对应的音名
    const juce::String note = PinkXP::noteNameForHz (freqHz);
    if (note.isNotEmpty())
        readout += "  " + note;

    PinkXP::drawHoverRuler (g, canvas, hoverPos, readout);
}

// ----------------------------------------------------------
// 双拷贝环形 Image（CPU / 浮动态回退）
// ----------------------------------------------------------
void SpectrogramModule::ensureImage()
{
    if (rows <= 0 || cols <= 0) return;

    const int desiredW = cols * 2;
    if (! imageBuf.isValid()
        || imageBuf.getWidth()  != desiredW
        || imageBuf.getHeight() != rows)
    {
        imageBuf = juce::Image (juce::Image::ARGB, desiredW, rows, true, juce::SoftwareImageType());
        imageBufDirty_ = true;
    }
    if (imageBufDirty_)
    {
        redrawFullImage();
        imageBufDirty_ = false;
    }
}

void SpectrogramModule::redrawFullImage()
{
    if (rows <= 0 || cols <= 0 || imageBuf.getWidth() != 2 * cols || imageBuf.getHeight() != rows
        || gridData.size() != (size_t) rows * (size_t) cols) return;

    juce::Image::BitmapData bmp (imageBuf, juce::Image::BitmapData::readWrite);
    const juce::uint32* const lut      = paletteLut_.data();
    const float               scale255 = invDbSpan_ * 255.0f;
    const int                 tiltSize = (int) rowTiltDb_.size();
    const float* const        tiltPtr  = rowTiltDb_.data();

    for (int r = 0; r < rows; ++r)
    {
        auto* row = (juce::PixelARGB*) bmp.getLinePointer (r);
        const float rowOffset = ((r < tiltSize) ? tiltPtr[r] : 0.0f) - floorDb;
        const float* const srcRow = gridData.data() + (size_t) r * (size_t) cols;
        for (int c = 0; c < cols; ++c)
        {
            const float t255 = (srcRow[c] + rowOffset) * scale255;
            const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
            const juce::uint32 argb = lut[idx];
            juce::PixelARGB px ((juce::uint8) ((argb >> 24) & 0xff),
                                (juce::uint8) ((argb >> 16) & 0xff),
                                (juce::uint8) ((argb >>  8) & 0xff),
                                (juce::uint8) ( argb        & 0xff));
            px.premultiply();
            row[c]        = px;
            row[c + cols] = px;
        }
    }
}

void SpectrogramModule::writeLatestColumnToImage()
{
    if (rows <= 0 || cols <= 0 || imageBuf.getWidth() != 2 * cols || imageBuf.getHeight() != rows
        || gridData.size() != (size_t) rows * (size_t) cols) return;

    const int justWrittenCol = (writeCol - 1 + cols) % cols;
    juce::Image::BitmapData bmp (imageBuf, juce::Image::BitmapData::writeOnly);

    for (int r = 0; r < rows; ++r)
    {
        auto* row = (juce::PixelARGB*) bmp.getLinePointer (r);
        const juce::uint32 argb = dbRowToArgb (at (r, justWrittenCol), r);
        juce::PixelARGB px ((juce::uint8) ((argb >> 24) & 0xff),
                            (juce::uint8) ((argb >> 16) & 0xff),
                            (juce::uint8) ((argb >>  8) & 0xff),
                            (juce::uint8) ( argb        & 0xff));
        px.premultiply();
        row[justWrittenCol]        = px;
        row[justWrittenCol + cols] = px;
    }
}

void SpectrogramModule::drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::shouldHideModuleBackplate())
    {
        if (PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (PinkXP::chromaKeyGreen());
            g.fillRect (canvas);
        }
        return;
    }
    PinkXP::Craft::drawPanelWell (g, canvas, PinkXP::content, PinkXP::WellKind::canvas);
}

// ----------------------------------------------------------
// 参考网格 + 轴标签（根据当前 FreqRange / FFTScale / SkinTokens 自适应排布）
// ----------------------------------------------------------
void SpectrogramModule::drawAxisLabels (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::shouldHideModuleGuides())
        return;
    if (! showGrid && ! showLabels)
        return;

    const double sampleRate = hub.getSampleRate();
    const double nyquist    = (sampleRate > 0.0) ? sampleRate * 0.5 : 24000.0;
    const double fMin       = (double) activeMinFreqHz();
    const double fMax       = juce::jmin ((double) activeMaxFreqHz(), nyquist * 0.95);
    if (fMax <= fMin)
        return;

    struct Tick { float hz; const char* label; };
    static const Tick kLogTicks[] = {
        { 30.0f, "30" }, { 50.0f, "50" }, { 100.0f, "100" }, { 200.0f, "200" },
        { 500.0f, "500" }, { 1000.0f, "1k" }, { 2000.0f, "2k" }, { 5000.0f, "5k" },
        { 10000.0f, "10k" }, { 15000.0f, "15k" }
    };
    static const Tick kMelTicks[] = {
        { 100.0f, "100" }, { 250.0f, "250" }, { 500.0f, "500" }, { 1000.0f, "1k" },
        { 2000.0f, "2k" }, { 4000.0f, "4k" }, { 8000.0f, "8k" }, { 12000.0f, "12k" },
        { 16000.0f, "16k" }
    };
    static const Tick kLinBassTicks[] = {
        { 200.0f, "200" }, { 400.0f, "400" }, { 600.0f, "600" }, { 800.0f, "800" }
    };
    static const Tick kLinMidTicks[] = {
        { 2000.0f, "2k" }, { 4000.0f, "4k" }, { 6000.0f, "6k" }, { 8000.0f, "8k" }, { 10000.0f, "10k" }
    };
    static const Tick kLinFullTicks[] = {
        { 5000.0f, "5k" }, { 10000.0f, "10k" }, { 15000.0f, "15k" }
    };

    const Tick* ticks = kLogTicks;
    int numTicks = (int) std::size (kLogTicks);
    if (fftScale == y2k::fscale::Scale::mel)
    {
        ticks = kMelTicks;
        numTicks = (int) std::size (kMelTicks);
    }
    else if (fftScale == y2k::fscale::Scale::linear)
    {
        if (fMax <= 1200.0)       { ticks = kLinBassTicks; numTicks = (int) std::size (kLinBassTicks); }
        else if (fMax <= 12500.0) { ticks = kLinMidTicks;  numTicks = (int) std::size (kLinMidTicks); }
        else                      { ticks = kLinFullTicks; numTicks = (int) std::size (kLinFullTicks); }
    }

    const auto& tokens   = PinkXP::getSkinTokens();
    const bool  darkBg   = isDarkPalette();
    const bool  isModern = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio);
    const bool  isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool  isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool  isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool  isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const juce::Colour effCanvasBg = (colourScheme == ColourScheme::Theme)
                                         ? spectrogramBaseColour_
                                         : juce::Colour (0xff0c0a14);
    const juce::Colour gridBaseCol = isNeon
        ? (darkBg ? PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.30f)
                  : PinkXP::Craft::readableAccentOn (PinkXP::sel, effCanvasBg, 3.0f)).withAlpha (0.78f)
        : isCrt
            ? (darkBg ? PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.25f)
                      : PinkXP::Craft::readableAccentOn (PinkXP::sel, effCanvasBg, 3.0f)).withAlpha (0.76f)
            : darkBg
                ? (isChrome ? PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f).withAlpha (0.62f)
                   : isGlass ? juce::Colours::white.withAlpha (0.48f)
                             : juce::Colours::white.withAlpha (isModern ? 0.55f : 0.65f))
                : (isChrome ? PinkXP::dark.interpolatedWith (PinkXP::ink, 0.40f).withAlpha (0.60f)
                   : isGlass ? PinkXP::ink.withAlpha (0.48f)
                             : PinkXP::ink.withAlpha (isModern ? 0.55f : 0.65f));

    const auto badge = PinkXP::Craft::axisBadgeColours (effCanvasBg);
    const juce::Colour badgeFill   = badge.fill;
    const juce::Colour badgeBorder = badge.border;
    const juce::Colour badgeText   = badge.text;
    const float labelPt = isNeon ? 7.6f : (isCrt ? 8.5f : 9.0f);

    g.setFont (PinkXP::getAxisFont (labelPt, juce::Font::plain));
    const int minSpacingPx = isVertical() ? ((isCrt || isNeon) ? 38 : 32) : 18;
    int lastPosPx = -10000;
    juce::Rectangle<int> tickBounds;

    for (int li = 0; li < numTicks; ++li)
    {
        const auto& tk = ticks[li];
        if ((double) tk.hz <= fMin * 1.05 || (double) tk.hz >= fMax * 0.96)
            continue;

        const double t = y2k::fscale::toUnit (fftScale, (double) tk.hz, fMin, fMax);
        const int posPx = isVertical()
            ? canvas.getX() + (int) std::round (t * (double) canvas.getWidth())
            : canvas.getY() + (int) std::round ((1.0 - t) * (double) canvas.getHeight());

        if (std::abs (posPx - lastPosPx) < minSpacingPx)
            continue;
        lastPosPx = posPx;

        if (showGrid)
        {
            if (isVertical())
                PinkXP::Craft::drawGridLine (g, (float) posPx, (float) canvas.getY(),
                                             (float) posPx, (float) canvas.getBottom(), true, gridBaseCol);
            else
                PinkXP::Craft::drawGridLine (g, (float) canvas.getX(), (float) posPx,
                                             (float) canvas.getRight(), (float) posPx, true, gridBaseCol);
        }

        if (showLabels)
        {
            const auto img = PinkXP::cachedStaticText (
                g, tk.label, labelPt, juce::Font::plain, badgeText,
                juce::Colours::transparentBlack, true);
            const int minBw = (isCrt || isNeon) ? 32 : 26;
            const int bw = juce::jlimit (minBw, 44, img.isValid() ? (img.getWidth() + 8) : minBw);
            const int bh = 13;
            int bx = isVertical() ? (posPx - bw / 2) : (canvas.getX() + 2);
            int by = isVertical() ? (canvas.getY() + 2) : (posPx - bh / 2);
            bx = juce::jlimit (canvas.getX() + 1, juce::jmax (canvas.getX() + 1, canvas.getRight() - bw - 1), bx);
            by = juce::jlimit (canvas.getY() + 1, juce::jmax (canvas.getY() + 1, canvas.getBottom() - bh - 1), by);

            const juce::Rectangle<int> badgeRect (bx, by, bw, bh);
            tickBounds = tickBounds.getUnion (badgeRect);
            PinkXP::Craft::drawBadgePill (g, badgeRect, badgeFill, badgeBorder);

            if (img.isValid() && img.getWidth() <= bw - 4)
            {
                g.setOpacity (1.0f);
                img.drawAt (g, (float) (bx + (bw - img.getWidth()) / 2),
                            (float) (by + (bh - img.getHeight()) / 2));
            }
            else
            {
                g.setColour (badgeText);
                g.setFont (PinkXP::getAxisFont (labelPt, juce::Font::plain));
                g.drawFittedText (y2k::tr (tk.label), badgeRect.reduced (2, 0), juce::Justification::centred, 1, 0.70f);
            }
        }
    }

    if (! showLabels)
        return;

    // older / newer 方向提示（耦合 Craft::drawBadgePill）
    {
        const float dirPt = isNeon ? 7.8f : 8.5f;
        auto slot = [&] (juce::Rectangle<int> r, const juce::String& text)
        {
            PinkXP::Craft::drawBadgePill (g, r, badgeFill, badgeBorder);
            PinkXP::drawCachedSymbolText (g, text, r, juce::Justification::centred,
                                          dirPt, juce::Font::plain, badgeText);
        };
        const juce::String arrL  = juce::String::fromUTF8 ("\xe2\x86\x90 ");
        const juce::String arrR  = juce::String::fromUTF8 (" \xe2\x86\x92");
        const juce::String arrU  = juce::String::fromUTF8 ("\xe2\x86\x91 ");
        const juce::String arrD  = juce::String::fromUTF8 (" \xe2\x86\x93");

        // 词表收录的是默认方向的完整提示。先翻译，再按当前滚动方向重排箭头。
        const auto older = y2k::tr (arrL + "older").removeCharacters (arrL.trim()).trim();
        const auto newer = y2k::tr ("newer" + arrR).removeCharacters (arrR.trim()).trim();
        const int bh = 13;
        const int bw = juce::jmax ((isCrt || isNeon) ? 68 : 60,
                                    18 + 6 * juce::jmax (older.length(), newer.length()));

        const int by = canvas.getBottom() - bh - 2;
        const juce::Rectangle<int> end (canvas.getRight() - bw - 2, by, bw, bh);
        auto start = isVertical() ? end.withY (canvas.getY() + 2) : end.withX (canvas.getX() + 2);
        if (start.intersects (tickBounds))
            start = isVertical() ? start.withY (tickBounds.getBottom() + 2)
                                 : start.withX (tickBounds.getRight() + 2);

        // 超小视图优先保留频率刻度，不让方向标签互相遮挡。
        if (! canvas.contains (start) || ! canvas.contains (end)
            || start.expanded (1).intersects (end) || end.intersects (tickBounds))
            return;

        const bool olderFirst = direction == Direction::Left || direction == Direction::Up;
        slot (start, (isVertical() ? arrU : arrL) + (olderFirst ? older : newer));
        slot (end,   (olderFirst ? newer : older) + (isVertical() ? arrD : arrR));
    }
}
