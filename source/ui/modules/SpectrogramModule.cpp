#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumScale.h"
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
            case SpectrogramModule::ColourScheme::Rainbow:       return y2k::palette::PaletteId::rainbow;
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
            case y2k::palette::PaletteId::rainbow:       return SpectrogramModule::ColourScheme::Rainbow;
            default:                                  return SpectrogramModule::ColourScheme::Theme;
        }
    }

    constexpr juce::uint8 kBayer4x4[4][4] =
    {
        {  0,  8,  2, 10 },
        { 12,  4, 14,  6 },
        {  3, 11,  1,  9 },
        { 15,  7, 13,  5 }
    };

    inline juce::uint32 blendArgbFast (juce::uint32 a, juce::uint32 b, int w256) noexcept
    {
        const int w = juce::jlimit (0, 256, w256);
        const int iw = 256 - w;
        const juce::uint32 aa = ((a >> 24) & 0xffu);
        const juce::uint32 ba = ((b >> 24) & 0xffu);
        const juce::uint32 oa = (aa * (juce::uint32) iw + ba * (juce::uint32) w) >> 8;
        const juce::uint32 or_ = (((a >> 16) & 0xffu) * (juce::uint32) iw + ((b >> 16) & 0xffu) * (juce::uint32) w) >> 8;
        const juce::uint32 og  = (((a >>  8) & 0xffu) * (juce::uint32) iw + ((b >>  8) & 0xffu) * (juce::uint32) w) >> 8;
        const juce::uint32 ob  = (( a        & 0xffu) * (juce::uint32) iw + ( b        & 0xffu) * (juce::uint32) w) >> 8;
        return (oa << 24) | (or_ << 16) | (og << 8) | ob;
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
        if (! themeDrivenPalette && ! isThemeExclusive())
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
    if (beatHubRetained_)
    {
        hub.release (AnalyserHub::Kind::MusicAnalysis);
        beatHubRetained_ = false;
    }
    hub.release (AnalyserHub::Kind::Spectrum);
}

void SpectrogramModule::syncBeatAnalysisSubscription() noexcept
{
    if (showBeatGrid && ! beatHubRetained_)
    {
        hub.retain (AnalyserHub::Kind::MusicAnalysis);
        beatHubRetained_ = true;
    }
    else if (! showBeatGrid && beatHubRetained_)
    {
        hub.release (AnalyserHub::Kind::MusicAnalysis);
        beatHubRetained_ = false;
    }
}

bool SpectrogramModule::effectiveTexLinear() const noexcept
{
    if (contourMode == ContourMode::TopoDither || contourMode == ContourMode::Terraced
        || contourMode == ContourMode::PaperTerraces || contourMode == ContourMode::ZebraExposure)
        return false;
    if (contourMode == ContourMode::ContourLines)
        return smoothPixels && (cellPx == 1);
    return smoothPixels;
}

float SpectrogramModule::warpAgeFromNewestU (float u01) const noexcept
{
    const float u = juce::jlimit (0.0f, 1.0f, u01);
    if (! isTimeWarped())
        return 1.0f - u;

    const float w     = juce::jlimit (0.0f, 1.0f, timeWarpPct * 0.01f);
    const float k     = 1.35f + 4.85f * w;
    const float denom = std::exp (k) - 1.0f;
    return (denom > 1.0e-5f)
               ? juce::jlimit (0.0f, 1.0f, (std::exp (k * (1.0f - u)) - 1.0f) / denom)
               : (1.0f - u);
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
    warpedImageDirty_  = true;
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
    s.setProperty ("freqRange",     (int) freqRange, nullptr);
    s.setProperty ("showGrid",      showGrid, nullptr);
    s.setProperty ("showLabels",    showLabels, nullptr);
    s.setProperty ("contourMode",   (int) contourMode, nullptr);
    s.setProperty ("contourLevels", contourLevels, nullptr);
    s.setProperty ("channelView",   (int) channelView, nullptr);
    s.setProperty ("timeWarp",      (double) timeWarpPct, nullptr);
    s.setProperty ("beatGrid",      showBeatGrid, nullptr);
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
            const auto c = (ColourScheme) juce::jlimit (0, 10, (int) state.getProperty ("colour"));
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

    // 新增可选参数：旧存档缺键时严格回到默认关闭/单声道态，保证既有预设与用户存档效果 100% 零改动
    {
        const auto cm = state.hasProperty ("contourMode")
                            ? (ContourMode) juce::jlimit (0, (int) ContourMode::ZebraExposure, (int) state.getProperty ("contourMode"))
                            : ContourMode::Off;
        if (contourMode != cm)
        {
            contourMode = cm;
            paletteDirty = true;
            gradingChanged = true;
        }
    }
    {
        const int cl = state.hasProperty ("contourLevels")
                           ? juce::jlimit (2, 8, (int) state.getProperty ("contourLevels"))
                           : 3;
        if (contourLevels != cl)
        {
            contourLevels = cl;
            paletteDirty = true;
            gradingChanged = true;
        }
    }
    {
        const auto cv = state.hasProperty ("channelView")
                            ? (ChannelView) juce::jlimit (0, 2, (int) state.getProperty ("channelView"))
                            : ChannelView::Mono;
        if (channelView != cv)
        {
            channelView = cv;
            gridInvalid = true;
            tiltDirty   = true;
        }
    }
    {
        const float tw = state.hasProperty ("timeWarp")
                             ? juce::jlimit (0.0f, 100.0f, (float) (double) state.getProperty ("timeWarp"))
                             : 0.0f;
        if (std::abs (timeWarpPct - tw) >= 1.0e-4f)
        {
            timeWarpPct = tw;
            warpTableCols_ = 0;
            gradingChanged = true;
        }
    }
    {
        const bool bg = state.hasProperty ("beatGrid") ? (bool) state.getProperty ("beatGrid") : false;
        if (showBeatGrid != bg)
        {
            showBeatGrid = bg;
            syncBeatAnalysisSubscription();
            gradingChanged = true;
        }
    }

    if (gridInvalid)
    {
        lastCanvasW = lastCanvasH = 0;
        invalidateRingTexture();
        imageBuf = juce::Image();
        warpedImageBuf_ = juce::Image();
        imageBufDirty_ = true;
        warpedImageDirty_ = true;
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

    // ---- 等高线与地形特效（默认全部关闭，零影响原有存档）----
    out.push_back (ParamDef::choice ("contourMode", "Contour style",
        { "Off", "Topo Dither", "Contour Lines", "Terraced", "Paper Terraces", "Neon Coil", "Mercury Relief", "Zebra Exposure" },
        "Off keeps the waterfall continuous. Choose dots, lines, steps, paper, neon, mercury or zebra stripes. Contours work with both Standard and Theme exclusive.")
        .in ("Contour"));
    out.push_back (ParamDef::slider ("contourLevels", "Contour levels", 2.0, 8.0, 1.0, "",
        "Number of topographic elevation rings and terraces sliced between Floor and Ceiling.")
        .in ("Contour")
        .when ([this] { return usesTerrain(); }));
    out.push_back (ParamDef::choice ("channelView", "Channel view",
        { "L+R Merged", "L/R Mirror", "L/R Split" },
        "L+R Merged sums L+R across the full height. L/R Mirror unfolds Left up and Right down from a shared bass equator. L/R Split stacks Left above Right.")
        .in ("Contour"));
    out.push_back (ParamDef::slider ("timeWarp", "Time warp", 0.0, 100.0, 5.0, " %",
        "Exponential acoustic fisheye along the time axis: stretches recent beats wide to reveal transient island shapes while compressing older history.")
        .in ("Contour"));
    out.push_back (ParamDef::toggle ("beatGrid", "Beat markers",
        "Stamp scrolling beat and bar pulse markers directly into the waterfall timeline.")
        .in ("Contour"));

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
    if (id == "showGrid")      return showGrid ? 1.0 : 0.0;
    if (id == "showLabels")    return showLabels ? 1.0 : 0.0;
    if (id == "contourMode")   return (double) (int) contourMode;
    if (id == "contourLevels") return (double) contourLevels;
    if (id == "channelView")   return (double) (int) channelView;
    if (id == "timeWarp")      return (double) timeWarpPct;
    if (id == "beatGrid")      return showBeatGrid ? 1.0 : 0.0;
    return 0.0;
}

void SpectrogramModule::setParamValue (const juce::String& id, double v)
{
    if      (id == "direction")     setDirection ((Direction) juce::jlimit (0, 3, juce::roundToInt (v)));
    else if (id == "speed")         setScrollSpeed ((float) v);
    else if (id == "shaper")        setDisplayMode ((DisplayMode) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "resolution")    setResolutionMode ((ResolutionMode) juce::jlimit (0, 5, juce::roundToInt (v)));
    else if (id == "colour")        setColourScheme (fromPaletteId (y2k::palette::paletteAtRoster (
        y2k::palette::standardVizRoster().data(), y2k::palette::kStandardVizCount, juce::roundToInt (v))));
    else if (id == "fftScale")      setFftScale (y2k::fscale::fromIndex (juce::roundToInt (v)));
    else if (id == "floorDb")       setFloorDb ((float) v);
    else if (id == "ceilDb")        setCeilDb ((float) v);
    else if (id == "gamma")         setContrast ((float) v);
    else if (id == "slope")         setSlopeDbPerOct ((float) v);
    else if (id == "timeSmooth")    setTimeSmooth ((float) v);
    else if (id == "smooth")        setSmoothPixels (v >= 0.5);
    else if (id == "pixelSize")     setCellPx (juce::jlimit (1, 4, juce::roundToInt (v) + 1));
    else if (id == "freqRange")     setFreqRange ((FreqRange) juce::jlimit (0, 3, juce::roundToInt (v)));
    else if (id == "showGrid")      setShowGrid (v >= 0.5);
    else if (id == "showLabels")    setShowLabels (v >= 0.5);
    else if (id == "contourMode")   setContourMode ((ContourMode) juce::jlimit (0, (int) ContourMode::ZebraExposure, juce::roundToInt (v)));
    else if (id == "contourLevels") setContourLevels (juce::jlimit (2, 8, juce::roundToInt (v)));
    else if (id == "channelView")   setChannelView ((ChannelView) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "timeWarp")      setTimeWarp ((float) v);
    else if (id == "beatGrid")      setShowBeatGrid (v >= 0.5);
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

void SpectrogramModule::themeExclusiveChanged()
{
    // Keep the raw dB ring. Regrade the entire waterfall, including warped history.
    invalidateVisualGrading (true, false);
}

void SpectrogramModule::setContourMode (ContourMode m)
{
    if (contourMode == m) return;
    contourMode = m;
    invalidateVisualGrading (true, false);
    refreshControlPanel();
}

void SpectrogramModule::setContourLevels (int levels)
{
    const int clamped = juce::jlimit (2, 8, levels);
    if (contourLevels == clamped) return;
    contourLevels = clamped;
    invalidateVisualGrading (true, false);
}

void SpectrogramModule::setChannelView (ChannelView v)
{
    if (channelView == v) return;
    channelView = v;
    lastCanvasW = lastCanvasH = 0;
    lastMonoTotal_ = 0;
    std::fill (smoothColDb.begin(), smoothColDb.end(), kSilenceDb);
    invalidateRingTexture();
    imageBuf = juce::Image();
    warpedImageBuf_ = juce::Image();
    imageBufDirty_ = true;
    warpedImageDirty_ = true;
    rebuildRowTiltLut();
    buildGlSnapshot();
    repaint();
}

void SpectrogramModule::setTimeWarp (float pct0To100)
{
    const float clamped = juce::jlimit (0.0f, 100.0f, pct0To100);
    if (std::abs (timeWarpPct - clamped) < 1.0e-4f) return;
    timeWarpPct = clamped;
    warpTableCols_ = 0;
    invalidateRingTexture();
    imageBufDirty_ = true;
    warpedImageDirty_ = true;
    if (! glDirectActive.load (std::memory_order_acquire))
    {
        if (isTimeWarped())
            ensureWarpedImage();
        else if (rows > 0 && cols > 0)
            ensureImage();
    }
    buildGlSnapshot();
    repaint();
}

void SpectrogramModule::setShowBeatGrid (bool on)
{
    if (showBeatGrid == on) return;
    showBeatGrid = on;
    syncBeatAnalysisSubscription();
    invalidateVisualGrading (false, false);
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
    warpedImageDirty_ = true;
    // GL 直绘已接管时不重绘 CPU 软件位图（脱离/回退到软绘时由 ensureImage / ensureWarpedImage 按需重建）
    if (! glDirectActive.load (std::memory_order_acquire))
    {
        if (isTimeWarped())
        {
            if (warpedImageBuf_.isValid())
                ensureWarpedImage();
        }
        else if (imageBuf.isValid())
        {
            ensureImage(); // Re-check dimensions before a palette-triggered redraw.
        }
    }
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
    const bool warpedNow = isTimeWarped();

    // 时间拉伸（Time Warp）需每帧按非线性年龄重采样整屏历史：在超大窗/4K 全屏下限制展开网格至 960x540，
    //   保持 60/120Hz 稳态 CPU < 0.8ms，同时与 FoxScope 1024x256 地形密度相当。
    if (warpedNow && (juce::int64) canvasW * (juce::int64) canvasH > 480000)
    {
        newCols = juce::jmin (newCols, 960);
        newRows = juce::jmin (newRows, 540);
    }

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

    if (newRows == rows && newCols == cols && (int) gridData.size() == rows * cols)
    {
        if (canvasW == lastCanvasW && canvasH == lastCanvasH && warpedNow == lastGridWarped_)
            return;

        // 网格行列数未变（如切换 Time Warp 开关或微调 1~2px 外框）：完整保留现有语谱瀑布历史，零黑屏重置
        lastCanvasW = canvasW;
        lastCanvasH = canvasH;
        lastGridWarped_ = warpedNow;
        warpTableCols_ = 0;
        invalidateRingTexture();
        imageBufDirty_ = true;
        warpedImageDirty_ = true;
        return;
    }

    // Layout may change between audio columns. Don't leave a smaller double
    // buffer accessible to theme callbacks before the next paint or sample.
    if (rows != newRows || cols != newCols)
    {
        imageBuf = {};
        warpedImageBuf_ = {};
    }
    rows = newRows;
    cols = newCols;
    gridData.assign ((size_t) rows * (size_t) cols, kSilenceDb);
    colDbBuf.assign ((size_t) rows, kSilenceDb);
    smoothColDb.assign ((size_t) rows, kSilenceDb);
    colTransient_.assign ((size_t) cols, 0);
    colBeatMeta_.assign ((size_t) cols, 0);
    colSerial_.assign ((size_t) cols, 0);
    nextColSerial_ = 0;
    warpTableCols_ = 0;
    writeCol = 0;

    lastCanvasW = canvasW;
    lastCanvasH = canvasH;
    lastGridWarped_ = warpedNow;
    invalidateRingTexture();
    imageBufDirty_ = true;
    warpedImageDirty_ = true;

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
    waterfallStyle_ = isThemeExclusive() ? y2k::exclusive::index() : -1;
    for (int i = 0; i < 256; ++i)
    {
        const float lin = (float) i * (1.0f / 255.0f);
        const float curved = std::pow (lin, contrastGamma);
        paletteLut_[(size_t) i] = intensityToColour (curved).getARGB();
        if (waterfallStyle_ >= 0)
            waterfallLut_[(size_t) i] = intensityToColour (lin).getARGB();
    }

    for (int i = 0; i < 1024; ++i)
        gammaLut_[(size_t) i] = std::pow ((float) i * (1.0f / 1023.0f), contrastGamma);

    const auto pid       = toPaletteId (colourScheme);
    const bool lightBase = (colourScheme == ColourScheme::Theme || colourScheme == ColourScheme::DualAccent)
                        && (spectrogramBaseColour_.getPerceivedBrightness() > 0.55f);
    const bool darkBg    = ! lightBase;
    const bool keyed     = PinkXP::isChromaKeySkin();
    const bool transKey  = keyed && PinkXP::isTransparentBackdrop();

    // A secondary ink in the middle of the ribbon leaves the calibrated
    // floor, peak and custom studio colour maps untouched. Derive it from the
    // selected colour so the same material survives palette changes.
    if (waterfallStyle_ >= 0 && colourScheme == ColourScheme::Theme && ! keyed)
    {
        const auto ink = PinkXP::chartRamp[5];
        if (ink.getSaturation() >= .08f)
        {
            // Signed hue offsets in turns. An achromatic reflection on
            // metallic skins, chromatic bloom on neon, surf and video.
            static constexpr std::array<float, 18> offset {
                .05f, .04f, -.054f, 0.f, .04f, 0.f, -.08f, .15f, 0.f,
                .085f, -.087f, .071f, -.05f, -.037f, 0.f, -.092f, -.11f, -.08f };
            const bool metal = waterfallStyle_ == 3 || waterfallStyle_ == 4;
            const auto hue = ink.withRotatedHue (offset[(size_t) waterfallStyle_]);
            const auto tint = hue.withSaturation (metal ? .12f : juce::jmin (.95f, ink.getSaturation() * 1.45f));
            const float mix = waterfallStyle_ == 5 || waterfallStyle_ == 14 ? .16f : .65f;
            for (int i = 1; i < 255; ++i)
            {
                const auto source = juce::Colour (waterfallLut_[(size_t) i]);
                const float t = (float) i / 255.f;
                const float weight = mix * 4.f * t * (1.f - t);
                waterfallLut_[(size_t) i] = source.interpolatedWith (
                    tint.withBrightness (source.getBrightness()), weight).getARGB();
            }
        }
    }

    const juce::Colour bgCol = keyed
                                   ? (transKey ? juce::Colours::transparentBlack : PinkXP::chromaKeyGreen())
                                   : y2k::palette::samplePalette (pid, 0.0f, lightBase);
    topoBgArgb_ = bgCol.getARGB();

    const int nLvls = juce::jlimit (2, 8, contourLevels);
    terraceFillArgb_.fill (topoBgArgb_);
    terraceBaseArgb_.fill (topoBgArgb_);
    contourTintArgb_.fill (topoBgArgb_);

    for (int k = 1; k <= nLvls; ++k)
    {
        const float u = (float) k / (float) nLvls;
        const float samplePos = juce::jlimit (0.0f, 1.0f, 0.34f + 0.52f * u);
        const juce::Colour fillC = y2k::palette::samplePalette (pid, samplePos, lightBase);
        terraceFillArgb_[(size_t) k] = fillC.getARGB();

        if (k == 1)
        {
            terraceBaseArgb_[(size_t) k] = topoBgArgb_;
        }
        else if (keyed)
        {
            terraceBaseArgb_[(size_t) k] = y2k::palette::samplePalette (pid, 0.16f + 0.18f * u, lightBase).getARGB();
        }
        else
        {
            terraceBaseArgb_[(size_t) k] = bgCol.interpolatedWith (fillC, 0.20f + 0.14f * u).getARGB();
        }

        if (keyed)
            contourTintArgb_[(size_t) k] = transKey ? fillC.withAlpha (0.18f * u).getARGB() : topoBgArgb_;
        else
            contourTintArgb_[(size_t) k] = bgCol.interpolatedWith (fillC, 0.16f * u).getARGB();
    }

    const juce::Colour rawPeak = y2k::palette::samplePalette (pid, 0.96f, lightBase);
    const juce::Colour rawMid  = y2k::palette::samplePalette (pid, 0.72f, lightBase);
    const juce::Colour hiCol   = darkBg ? rawPeak.interpolatedWith (juce::Colours::white, 0.46f)
                                        : rawPeak.interpolatedWith (PinkXP::ink, 0.42f);
    const juce::Colour loCol   = keyed ? rawMid.interpolatedWith (hiCol, 0.25f)
                                       : bgCol.interpolatedWith (hiCol, 0.76f);
    contourHiArgb_ = hiCol.getARGB();
    contourLoArgb_ = loCol.getARGB();

    if (colourScheme == ColourScheme::DualAccent || colourScheme == ColourScheme::Theme)
    {
        const juce::Colour refBg = darkBg ? juce::Colour (0xff0a0912) : spectrogramBaseColour_;
        const juce::Colour sec   = y2k::palette::synthDualSecondaryOn (refBg, 2.8f);
        transientCrestArgb_ = sec.interpolatedWith (darkBg ? juce::Colours::white : PinkXP::ink, 0.22f).getARGB();
    }
    else
    {
        transientCrestArgb_ = rawPeak.interpolatedWith (darkBg ? juce::Colours::white : PinkXP::ink, 0.56f).getARGB();
    }

    barLineArgb_  = hiCol.getARGB();
    beatLineArgb_ = loCol.getARGB();
}

double SpectrogramModule::rowToFreqUnit (int r) const noexcept
{
    if (rows <= 1)
        return 0.0;

    if (channelView == ChannelView::Mono || rows < 4)
        return 1.0 - (double) juce::jlimit (0, rows - 1, r) / (double) (rows - 1);

    const int half = rows / 2;
    const int rem  = rows - half;
    const int cr   = juce::jlimit (0, rows - 1, r);

    if (cr < half)
        return 1.0 - (double) cr / (double) juce::jmax (1, half - 1);

    if (channelView == ChannelView::LrMirror)
        return (double) (cr - half) / (double) juce::jmax (1, rem - 1);

    return 1.0 - (double) (cr - half) / (double) juce::jmax (1, rem - 1);
}

void SpectrogramModule::rowChannelBand (int r, int& outBandLo, int& outBandHi) const noexcept
{
    if (channelView == ChannelView::Mono || rows < 4)
    {
        outBandLo = 0;
        outBandHi = juce::jmax (0, rows - 1);
        return;
    }

    const int half = rows / 2;
    if (r < half)
    {
        outBandLo = 0;
        outBandHi = half - 1;
    }
    else
    {
        outBandLo = half;
        outBandHi = rows - 1;
    }
}

int SpectrogramModule::freqNeighborRow (int r) const noexcept
{
    if (rows <= 1)
        return 0;

    if (channelView == ChannelView::Mono || rows < 4)
        return juce::jmax (0, r - 1);

    const int half = rows / 2;
    if (r < half)
        return juce::jmax (0, r - 1);

    if (channelView == ChannelView::LrMirror)
        return juce::jmin (rows - 1, r + 1);

    return juce::jmax (half, r - 1);
}

float SpectrogramModule::rawDbToElevation (float rawDb, int r) const noexcept
{
    const float tilt = (r >= 0 && r < (int) rowTiltDb_.size()) ? rowTiltDb_[(size_t) r] : 0.0f;
    const float lin  = juce::jlimit (0.0f, 1.0f, (rawDb + tilt - floorDb) * invDbSpan_);
    const int   idx  = juce::jlimit (0, 1023, (int) (lin * 1023.0f + 0.5f));
    return gammaLut_[(size_t) idx];
}

float SpectrogramModule::sampleRingElevation (int r, int c) const noexcept
{
    if (! usesTerrain())
        return rawDbToElevation (at (r, c), r);

    int lo = 0, hi = rows - 1;
    rowChannelBand (r, lo, hi);
    const int rM = juce::jmax (lo, r - 1);
    const int rP = juce::jmin (hi, r + 1);
    return 0.25f * rawDbToElevation (at (rM, c), rM)
         + 0.50f * rawDbToElevation (at (r,  c), r)
         + 0.25f * rawDbToElevation (at (rP, c), rP);
}

// Colour a continuous time/frequency sample without changing its position, the
// FFT, the attack/release envelope or the raw history. x follows the source
// column and all highlights follow measured harmonics or attacks.
juce::uint32 SpectrogramModule::shadeWaterfall (float h, float prev, float neighbour,
                                              int x, int y, juce::uint8 transient) const noexcept
{
    const int u = juce::jlimit (0, 255, (int) (h * 255.f + 0.5f));
    if (u < 8) return waterfallLut_[(size_t) u];

    const int edge = juce::jlimit (-100, 100, (int) ((h - neighbour) * 425.f));
    const int top = juce::jmax (0, edge), bottom = juce::jmax (0, -edge);
    const int attack = juce::jlimit (0, 100, (int) ((h - prev) * 400.f));
    const int release = juce::jlimit (0, 100, (int) ((prev - h) * 320.f));
    const int pulse = transient * u / 255;
    // Signal-weighted specular lobe. Never introduce a mark in a silent bin.
    const auto gleam = [u] (int at) { return juce::jmax (0, 128 - 3 * std::abs (u - at)); };
    int value = u, core = 0, accent = 0;
    switch (waterfallStyle_)
    {
        case 0: // Pixel ribbon with staggered brick joints.
            value = (u + 2 * ((u + 12) & ~31)) / 3;
            if (((x + (y & 4)) & 7) == 7 || (y & 3) == 3) value -= u / 5;
            core = top; accent = attack * 2;
            break;
        case 1: // Desktop progress track, raised segments.
            value += edge / 2;
            if ((x & 15) == 15) value -= u / 3;
            core = top + ((x & 15) == 0 ? u / 3 : 0);
            accent = (x & 15) > 10 ? attack : bottom;
            break;
        case 2: // Luna gel, broad coloured base and a soft overhead reflection.
            value += u * (255 - u) / 570;
            core = top + gleam (167) / 2; accent = bottom + release / 2;
            break;
        case 3: // Brushed metal, opposing glints along the grain.
            value += edge / 2 - attack / 4;
            core = gleam (143) + gleam (221) + top; accent = bottom;
            break;
        case 4: // Mercury: dark horizon between a reflected sky and a silver foot.
            value += (gleam (113) - gleam (166)) / 3;
            core = bottom + gleam (203); accent = top + gleam (105) / 2;
            break;
        case 5: // Paper and ink. Tapered pooling at the leading edge, no grain.
            value = u * (190 + u / 2) / 256 + attack / 3;
            core = top / 2 + attack; accent = release / 3;
            break;
        case 6: // Glass, separated light and refracted rims.
            value -= u * (255 - u) / 840;
            core = top * 2 + attack; accent = bottom * 2 + release;
            break;
        case 7: // Neon tubing: colour in the halo, a fine white-hot core.
            value += u * (255 - u) / 980;
            core = juce::jmax (0, (u - 153) * 3) + top;
            accent = gleam (108) + bottom;
            break;
        case 8: // CRT phosphor persists on trailing edges.
            value += release / 2 - ((y & 3) == 3 ? u / 4 : 0);
            core = attack + top / 2; accent = release;
            break;
        case 9: // MiniDisc: paired optical tracks and a bright recording head.
            value += (y & 1) ? -u / 10 : u / 12;
            core = 2 * attack + pulse / 2; accent = gleam (142) + bottom;
            break;
        case 10: // Karaoke: a two-ink wipe, with an underline on the low side.
            value += bottom / 2;
            accent = juce::jlimit (0, 192, 110 + attack - release * 3 - top);
            core = 2 * bottom + release;
            break;
        case 11: // Surf: bright foam rides the crest. The trough is tinted, not filled.
            value += edge / 2 + u * (255 - u) / 670;
            core = 2 * top + attack + pulse / 2 + juce::jmax (0, u - 155);
            accent = bottom + gleam (106) / 2;
            break;
        case 12: // Purikura: hand-stitched trim along the outside of the ribbon.
            value += u / 12;
            core = top + ((x & 15) < 10 ? top + bottom : 0);
            accent = (x & 15) < 10 ? bottom * 2 : top + attack;
            break;
        case 13: // Torn admission ticket, perforations only on the attack.
            value = u - u / 8 + attack;
            core = (y & 7) < 5 ? attack * 2 : 0;
            accent = ((x + y) & 31) < 16 ? gleam (167) + attack : bottom;
            break;
        case 14: // Handset LCD: primary signal stays continuous under the cell mask.
            value = (u + 2 * ((u + 24) / 48 * 48)) / 3;
            if ((x & 3) == 3 || (y & 3) == 3) value -= u / 3;
            core = top / 2;
            break;
        case 15: // Air Pop, separate inner highlight and coloured lower meniscus.
            value += u * (255 - u) / 520;
            core = (top * 3 + gleam (180)) / 2; accent = bottom + gleam (115);
            break;
        case 16: // MiniDV: colour delay at moving boundaries, no frame noise.
            value += (attack - release) / 3;
            accent = 2 * release + bottom; core = attack + top;
            break;
        case 17: // Redline: facets cut only across the hot part of a harmonic.
            value += attack / 2;
            if (u > 138 && ((x + y * 2) & 31) < 11) core = (u - 138) * 2;
            accent = juce::jmax (0, (u - 126) * 2) + attack;
            break;
    }
    const int limit = juce::jmin (u / 2, 52);
    auto colour = waterfallLut_[(size_t) juce::jlimit (u - limit, juce::jmin (255, u + limit), value)];
    if (accent > 0)
        colour = blendArgbFast (colour, transientCrestArgb_, juce::jmin (accent, u - 8, 162));
    if (core > 0)
        colour = blendArgbFast (colour, contourHiArgb_, juce::jmin (core, u - 8, 224));
    return colour;
}

juce::uint32 SpectrogramModule::shadeSpectrogramCell (int r,
                                                      float h,
                                                      float hTimePrev,
                                                      float hFreqNeighbor,
                                                      int ditherX,
                                                      int ditherY,
                                                      juce::uint8 transient255,
                                                      juce::uint8 beatMeta) const noexcept
{
    juce::uint32 argb = topoBgArgb_;

    if (! usesTerrain())
    {
        const int idx = juce::jlimit (0, 255, (int) (juce::jlimit (0.0f, 1.0f, h) * 255.0f + 0.5f));
        argb = waterfallStyle_ >= 0
            ? shadeWaterfall (h, hTimePrev, hFreqNeighbor, ditherX, ditherY, transient255)
            : paletteLut_[(size_t) idx];
    }
    else
    {
        const int   nLvls   = juce::jlimit (2, 8, contourLevels);
        const float step    = 0.96f / (float) (nLvls + 1);
        const float invStep = 1.0f / step;
        auto tierOf = [nLvls, invStep] (float val) noexcept -> int
        {
            return (val < 1.0e-5f) ? 0 : juce::jlimit (0, nLvls, (int) (val * invStep));
        };

        const int  tier  = tierOf (h);
        const int  tierT = tierOf (hTimePrev);
        const int  tierF = tierOf (hFreqNeighbor);
        const bool isIso = (tier != tierT) || (tier != tierF);
        const int  maxCross = juce::jmax (tier, juce::jmax (tierT, tierF));

        // Four favourite print finishes from the original skin-specific terrain.
        // Their contours are now available in every skin, in either display style.
        if (contourMode >= ContourMode::PaperTerraces)
        {
            const int u = juce::jlimit (0, 255, (int) (255.f * h + .5f));
            const int slope = juce::jlimit (-64, 64, (int) ((h - hFreqNeighbor) * 310.f));
            const int hit = juce::jlimit (0, 48, (int) ((h - hTimePrev) * 260.f));
            const int crest = juce::jmax (0, slope), drop = juce::jmax (0, -slope);
            const int band = tier * 230 / nLvls;
            const int rim = isIso && u > 90 ? 32 : 0;
            int value = u, glint = 0, accent = 0;
            switch (contourMode)
            {
                case ContourMode::PaperTerraces:
                    value = (u + band * 2) / 3;
                    glint = 2 * rim;
                    accent = rim + hit;
                    break;
                case ContourMode::NeonCoil:
                    value = (u * 4 + band) / 6 + std::abs (slope) / 2;
                    glint = 3 * rim + crest;
                    accent = isIso ? 2 * drop + hit : 0;
                    break;
                case ContourMode::MercuryRelief:
                    value += (hit - slope) / 2;
                    glint = drop + hit + rim;
                    accent = crest * 2 + hit;
                    break;
                case ContourMode::ZebraExposure:
                {
                    const bool stripe = tier == nLvls && ((ditherX + ditherY) & 15) < 6;
                    value += (hit - drop) / 2;
                    glint = rim + hit + (stripe ? 82 : 0);
                    accent = stripe ? transient255 / 2 + hit * 2 : 0;
                    break;
                }
                default: break;
            }
            const int delta = juce::jmin (42, u / 3);
            argb = paletteLut_[(size_t) juce::jlimit (u - delta, juce::jmin (255, u + delta), value)];
            if (glint > 0 && u > 28)
                argb = blendArgbFast (argb, contourHiArgb_, juce::jmin (glint + glint / 2, u - 28));
            if (accent > 0 && u > 54)
                argb = blendArgbFast (argb, transientCrestArgb_, juce::jmin (accent, u - 54, 165));
        }
        else if (isIso)
        {
            argb = (maxCross >= 2) ? contourHiArgb_ : contourLoArgb_;
        }
        else if (tier <= 0)
        {
            argb = topoBgArgb_;
        }
        else if (contourMode == ContourMode::ContourLines)
        {
            argb = contourTintArgb_[(size_t) tier];
        }
        else if (contourMode == ContourMode::Terraced)
        {
            argb = terraceFillArgb_[(size_t) tier];
        }
        else // ContourMode::TopoDither
        {
            const float localT = juce::jlimit (0.0f, 1.0f, (h - (float) tier * step) * invStep);
            const int   dx4    = ditherX & 3;
            const int   dy4    = ditherY & 3;
            const int   bayer  = (int) kBayer4x4[dy4][dx4];

            if (tier == nLvls)
            {
                juce::uint32 core = terraceFillArgb_[(size_t) nLvls];
                if (localT > 0.35f && (int) ((localT - 0.35f) * 24.0f) > bayer)
                    core = blendArgbFast (core, contourHiArgb_, 108);
                if (transient255 > 118 && h > 0.56f)
                    core = blendArgbFast (core, transientCrestArgb_,
                                          juce::jlimit (0, 152, ((int) transient255 - 118) * 152 / 137));
                argb = core;
            }
            else if (tier >= (nLvls + 1) / 2)
            {
                const int  thresh16  = juce::jlimit (2, 15, 3 + (int) (localT * 12.5f));
                const bool anchorDot = (dx4 == 1 && dy4 == 1);
                const bool lit       = anchorDot || (bayer < thresh16);
                argb = lit ? terraceFillArgb_[(size_t) tier] : terraceBaseArgb_[(size_t) tier];
            }
            else
            {
                const bool dotA  = (dx4 == 0 && dy4 == 0);
                const bool dotB  = (localT > 0.34f) && (dx4 == 2 && dy4 == 2);
                const bool cross = (localT > 0.68f) && ((dx4 == 0 && dy4 == 1) || (dx4 == 1 && dy4 == 0));
                const bool lit   = dotA || dotB || cross;
                argb = lit ? terraceFillArgb_[(size_t) tier] : terraceBaseArgb_[(size_t) tier];
            }
        }
        // Keep isolines and cutouts intact when a contour is layered on a themed waterfall.
        if (waterfallStyle_ >= 0 && ! isIso && argb != topoBgArgb_)
        {
            const auto surface = shadeWaterfall (h, hTimePrev, hFreqNeighbor, ditherX, ditherY, transient255);
            argb = blendArgbFast (argb, surface, contourMode == ContourMode::ContourLines ? 42 : 100);
        }
    }

    if (showBeatGrid && beatMeta != 0 && rows > 4)
    {
        const bool isBar      = (beatMeta >= 2);
        const int  edgeNotch  = isBar ? 4 : 2;
        const juce::uint32 ln = isBar ? barLineArgb_ : beatLineArgb_;
        const bool atOuterEdge = (r < edgeNotch) || (r >= rows - edgeNotch);
        const bool atCenterEq  = (channelView != ChannelView::Mono)
                              && (std::abs (r - rows / 2) <= (isBar ? 3 : 1));

        if (atOuterEdge || atCenterEq)
        {
            argb = ln;
        }
        else if (PinkXP::isChromaKeySkin())
        {
            const bool activeTerrain = ((argb >> 24) > 0x18u)
                                    && (! PinkXP::isGreenScreenBackdrop() || argb != PinkXP::chromaKeyGreen().getARGB());
            if (activeTerrain && (isBar ? ((r & 3) < 2) : ((r % 6) == 0)))
                argb = blendArgbFast (argb, ln, isBar ? 120 : 76);
        }
        else if (isBar ? ((r & 3) < 2) : ((r % 6) == 0))
        {
            argb = blendArgbFast (argb, ln, isBar ? 104 : 58);
        }
    }

    return argb;
}

juce::uint32 SpectrogramModule::ringCellToArgb (int r, int c) const noexcept
{
    if (! usesCustomCellShading())
        return dbRowToArgb (at (r, c), r);

    const int cPrev  = (c == writeCol) ? c : ((c - 1 + cols) % cols);
    const int rFreq  = freqNeighborRow (r);
    const float h    = sampleRingElevation (r, c);
    const float hT   = (cPrev == c) ? h : sampleRingElevation (r, cPrev);
    const float hF   = (rFreq == r) ? h : sampleRingElevation (rFreq, c);
    const int   dx   = (c < (int) colSerial_.size()) ? (int) (colSerial_[(size_t) c] & 0xffffu) : c;
    const auto  tr   = (c < (int) colTransient_.size()) ? colTransient_[(size_t) c] : (juce::uint8) 0;
    const auto  bm   = (c < (int) colBeatMeta_.size())  ? colBeatMeta_[(size_t) c]  : (juce::uint8) 0;
    return shadeSpectrogramCell (r, h, hT, hF, dx, r, tr, bm);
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

    for (int r = 0; r < rows; ++r)
    {
        const double u = rowToFreqUnit (r);
        const double f = y2k::fscale::fromUnit (fftScale, u, fMin, fMax);
        rowTiltDb_[(size_t) r] = slopeDbPerOct * (float) std::log2 (juce::jmax (20.0, f) / 1000.0);
    }
}

// ----------------------------------------------------------
// 一帧 dB（已按 r=0 顶 → r=rows-1 底排好）→ 写入环形列
// ----------------------------------------------------------
void SpectrogramModule::pushTopDownColumn (const std::vector<float>& topDownDb,
                                           juce::uint8 transient255,
                                           juce::uint8 beatMeta)
{
    if (rows <= 0 || cols <= 0 || gridData.empty()) return;
    if ((int) topDownDb.size() != rows) return;

    if ((int) colTransient_.size() != cols) colTransient_.assign ((size_t) cols, 0);
    if ((int) colBeatMeta_.size()  != cols) colBeatMeta_.assign ((size_t) cols, 0);
    if ((int) colSerial_.size()    != cols) colSerial_.assign ((size_t) cols, 0);

    for (int r = 0; r < rows; ++r)
        set (r, writeCol, topDownDb[(size_t) r]);

    colTransient_[(size_t) writeCol] = transient255;
    colBeatMeta_[(size_t) writeCol]  = beatMeta;
    colSerial_[(size_t) writeCol]    = nextColSerial_++;

    writeCol = (writeCol + 1) % cols;
    if (++ringSeq_ == 0)
        ringSeq_ = 1;
    warpedImageDirty_ = true;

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
    const bool glActive   = glDirectActive.load (std::memory_order_acquire);
    const bool timeWarped = isTimeWarped();
    if (glActive)
    {
        if (imageBuf.isValid())
            imageBuf = juce::Image();
        if (warpedImageBuf_.isValid())
            warpedImageBuf_ = juce::Image();
    }
    else if (nCols > 0 && ! timeWarped)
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

        const bool useStereo = (channelView != ChannelView::Mono) && (rows >= 4);
        juce::uint64 curTotal = 0;
        if (useStereo)
        {
            if ((int) stereoSnapL_.size() < snapLen) stereoSnapL_.resize ((size_t) maxCap, 0.0f);
            if ((int) stereoSnapR_.size() < snapLen) stereoSnapR_.resize ((size_t) maxCap, 0.0f);
            curTotal = hub.getStereoHistorySnapshot (stereoSnapL_.data(), stereoSnapR_.data(), snapLen);
        }
        else
        {
            if ((int) monoSnapBuf_.size() < snapLen)
                monoSnapBuf_.resize ((size_t) maxCap, 0.0f);
            curTotal = hub.getMonoHistorySnapshot (monoSnapBuf_.data(), snapLen);
        }

        int newSamples = 0;
        if (nCols > 1 && lastMonoTotal_ > 0 && curTotal >= lastMonoTotal_)
        {
            const juce::uint64 delta = curTotal - lastMonoTotal_;
            const juce::uint64 maxOff = (juce::uint64) juce::jmax (0, snapLen - reqWin);
            newSamples = (int) juce::jmin (delta, maxOff);
        }
        lastMonoTotal_ = curTotal;

        const bool contourActive = (usesTerrain());
        const bool needClassic   = contourActive || (displayMode == DisplayMode::Classic || displayMode == DisplayMode::Sharp);
        const bool needReass     = (displayMode == DisplayMode::Sharp || displayMode == DisplayMode::Sharper);
        const float effRelAlpha  = contourActive ? juce::jmax (relAlpha, 0.44f) : relAlpha;
        const float effAtkAlpha  = contourActive ? (effRelAlpha * 0.32f) : (effRelAlpha * 0.45f);

        auto synthesizeBandMagToDb = [&] (const float* cPtr,
                                          const float* rPtr,
                                          float* scratchPtr,
                                          int bandRows,
                                          auto writeRowDb)
        {
            if (! contourActive)
            {
                if (displayMode == DisplayMode::Classic)
                {
                    for (int i = 0; i < bandRows; ++i)
                        writeRowDb (i, juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, std::abs (cPtr[i]))));
                }
                else if (displayMode == DisplayMode::Sharp)
                {
                    y2k::spectrogram::blendSharpColumn (rPtr, cPtr, bandRows, scratchPtr);
                    for (int i = 0; i < bandRows; ++i)
                        writeRowDb (i, juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, scratchPtr[i])));
                }
                else
                {
                    for (int i = 0; i < bandRows; ++i)
                        writeRowDb (i, juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, std::abs (rPtr[i]))));
                }
                return;
            }

            // 等高线模式：融合饱满 Classic 能量山体与谐波脊线，并做 5 抽头频域柔化以形成闭合地形环
            if ((int) contourWorkMag_.size() < bandRows)
                contourWorkMag_.resize ((size_t) bandRows, 0.0f);

            if (displayMode == DisplayMode::Classic)
            {
                for (int i = 0; i < bandRows; ++i)
                    contourWorkMag_[(size_t) i] = std::abs (cPtr[i]);
            }
            else if (displayMode == DisplayMode::Sharp)
            {
                y2k::spectrogram::blendSharpColumn (rPtr, cPtr, bandRows, scratchPtr);
                for (int i = 0; i < bandRows; ++i)
                {
                    const float cm = std::abs (cPtr[i]);
                    const float sm = scratchPtr[i];
                    contourWorkMag_[(size_t) i] = std::sqrt (0.62f * cm * cm + 0.50f * sm * sm);
                }
            }
            else
            {
                for (int i = 0; i < bandRows; ++i)
                {
                    const float cm = std::abs (cPtr[i]);
                    const float rm = std::abs (rPtr[i]);
                    contourWorkMag_[(size_t) i] = std::sqrt (0.22f * cm * cm + 0.85f * rm * rm);
                }
            }

            for (int i = 0; i < bandRows; ++i)
            {
                const float m0 = contourWorkMag_[(size_t) i];
                const float mL1 = (i >= 1) ? contourWorkMag_[(size_t) (i - 1)] : m0;
                const float mR1 = (i + 1 < bandRows) ? contourWorkMag_[(size_t) (i + 1)] : m0;
                const float mL2 = (i >= 2) ? contourWorkMag_[(size_t) (i - 2)] : mL1;
                const float mR2 = (i + 2 < bandRows) ? contourWorkMag_[(size_t) (i + 2)] : mR1;
                const float smoothM = (mL2 + 2.0f * mL1 + 3.0f * m0 + 2.0f * mR1 + mR2) * (1.0f / 9.0f);
                writeRowDb (i, juce::Decibels::gainToDecibels (juce::jmax (1.0e-7f, smoothM)));
            }
        };

        // 每帧最多执行 4 次独立时间切片分析（高滚动速度下逐列精确对齐时间，偶发卡顿不雪崩）
        constexpr int kMaxDistinctSlices = 4;
        const int distinctSlices = juce::jmin (nCols, kMaxDistinctSlices);
        const double sliceDtSec  = (double) dtSec / (double) juce::jmax (1, distinctSlices);
        juce::uint8 sliceTransient255 = 0;
        juce::uint8 sliceBeatMeta     = 0;

        auto analyzeAtOffset = [&] (int endOffsetSamples)
        {
            float bassSumDb = 0.0f;
            int   bassCount = 0;
            float fullSumDb = 0.0f;
            int   fullCount = 0;

            if (! useStereo)
            {
                if (needReass)   rowMagBuf.resize (rows);
                if (needClassic) classicMagBuf.resize (rows);
                if (displayMode == DisplayMode::Sharp && (int) sharpBlendBuf.size() < rows)
                    sharpBlendBuf.assign ((size_t) rows, 0.0f);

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
                    monoSnapBuf_.data(), snapLen, endOffsetSamples, sr,
                    resolutionMode, 0, rows, fMin, fMax, fftScale,
                    needClassic, needReass,
                    needClassic ? classicMagBuf.getRawDataPointer() : nullptr,
                    needReass   ? rowMagBuf.getRawDataPointer()     : nullptr,
                    sharedPtr);

                const int bassCut = juce::jmax (1, rows / 4);
                synthesizeBandMagToDb (
                    needClassic ? classicMagBuf.getRawDataPointer() : nullptr,
                    needReass   ? rowMagBuf.getRawDataPointer()     : nullptr,
                    sharpBlendBuf.data(),
                    rows,
                    [&] (int i, float dbVal)
                    {
                        colDbBuf[(size_t) (rows - 1 - i)] = dbVal;
                        if (i < bassCut) { bassSumDb += dbVal; ++bassCount; }
                        fullSumDb += dbVal;
                        ++fullCount;
                    });
            }
            else
            {
                const int half = rows / 2;
                const int rem  = rows - half;
                if (needReass)   { rowMagBuf.resize (half);       rowMagBufR_.resize (rem); }
                if (needClassic) { classicMagBuf.resize (half);   classicMagBufR_.resize (rem); }
                if (displayMode == DisplayMode::Sharp)
                {
                    if ((int) sharpBlendBuf.size() < half)  sharpBlendBuf.assign ((size_t) half, 0.0f);
                    if ((int) sharpBlendBufR_.size() < rem) sharpBlendBufR_.assign ((size_t) rem, 0.0f);
                }

                multiResEngine_.analyzeColumn (
                    stereoSnapL_.data(), snapLen, endOffsetSamples, sr,
                    resolutionMode, 0, half, fMin, fMax, fftScale,
                    needClassic, needReass,
                    needClassic ? classicMagBuf.getRawDataPointer() : nullptr,
                    needReass   ? rowMagBuf.getRawDataPointer()     : nullptr,
                    nullptr);

                multiResEngine_.analyzeColumn (
                    stereoSnapR_.data(), snapLen, endOffsetSamples, sr,
                    resolutionMode, 0, rem, fMin, fMax, fftScale,
                    needClassic, needReass,
                    needClassic ? classicMagBufR_.getRawDataPointer() : nullptr,
                    needReass   ? rowMagBufR_.getRawDataPointer()     : nullptr,
                    nullptr);

                const int bassCutL = juce::jmax (1, half / 4);
                synthesizeBandMagToDb (
                    needClassic ? classicMagBuf.getRawDataPointer() : nullptr,
                    needReass   ? rowMagBuf.getRawDataPointer()     : nullptr,
                    sharpBlendBuf.data(),
                    half,
                    [&] (int i, float dbVal)
                    {
                        colDbBuf[(size_t) (half - 1 - i)] = dbVal;
                        if (i < bassCutL) { bassSumDb += dbVal; ++bassCount; }
                        fullSumDb += dbVal;
                        ++fullCount;
                    });

                const int bassCutR = juce::jmax (1, rem / 4);
                const bool mirrorR = (channelView == ChannelView::LrMirror);
                synthesizeBandMagToDb (
                    needClassic ? classicMagBufR_.getRawDataPointer() : nullptr,
                    needReass   ? rowMagBufR_.getRawDataPointer()     : nullptr,
                    sharpBlendBufR_.data(),
                    rem,
                    [&] (int i, float dbVal)
                    {
                        const int dstR = mirrorR ? (half + i) : (rows - 1 - i);
                        colDbBuf[(size_t) dstR] = dbVal;
                        if (i < bassCutR) { bassSumDb += dbVal; ++bassCount; }
                        fullSumDb += dbVal;
                        ++fullCount;
                    });
            }

            // 瞬态冲击与节拍脉冲跟踪（零堆分配）
            const float bassMean = (bassCount > 0) ? (bassSumDb / (float) bassCount) : kSilenceDb;
            const float fullMean = (fullCount > 0) ? (fullSumDb / (float) fullCount) : kSilenceDb;
            const float bassRise = (prevBassMeanDb_ > -125.0f) ? juce::jmax (0.0f, bassMean - prevBassMeanDb_) : 0.0f;
            const float fullRise = (prevFullMeanDb_ > -125.0f) ? juce::jmax (0.0f, fullMean - prevFullMeanDb_) : 0.0f;
            prevBassMeanDb_ = (prevBassMeanDb_ <= -125.0f) ? bassMean : (prevBassMeanDb_ * 0.72f + bassMean * 0.28f);
            prevFullMeanDb_ = (prevFullMeanDb_ <= -125.0f) ? fullMean : (prevFullMeanDb_ * 0.72f + fullMean * 0.28f);

            const float tr01 = juce::jlimit (0.0f, 1.0f, bassRise * 0.085f + fullRise * 0.045f - 0.14f);
            sliceTransient255 = (juce::uint8) juce::jlimit (0, 255, (int) (tr01 * 255.0f + 0.5f));

            sliceBeatMeta = 0;
            if (showBeatGrid)
            {
                sinceLastBeatSec_ += sliceDtSec;
                const bool audible   = (bassMean > floorDb + 8.0f) || (fullMean > floorDb + 10.0f);
                const bool kickOnset = audible && (bassRise >= 4.0f || (bassRise + fullRise * 0.6f) >= 5.4f);

                if (frame.musicAnalysis.bpmValid
                    && frame.musicAnalysis.bpm >= 45.0f
                    && frame.musicAnalysis.bpm <= 220.0f)
                {
                    const double period = 60.0 / (double) frame.musicAnalysis.bpm;
                    beatPhaseSec_ += sliceDtSec;
                    if (kickOnset && sinceLastBeatSec_ >= period * 0.62)
                        beatPhaseSec_ = juce::jmax (beatPhaseSec_, period);

                    if (beatPhaseSec_ >= period)
                    {
                        beatPhaseSec_ = std::fmod (beatPhaseSec_, period);
                        if (audible && sinceLastBeatSec_ >= 0.18)
                        {
                            sliceBeatMeta     = (beatCounter_ == 0) ? (juce::uint8) 2 : (juce::uint8) 1;
                            beatCounter_      = (beatCounter_ + 1) & 3;
                            sinceLastBeatSec_ = 0.0;
                        }
                    }
                }
                else if (kickOnset && sinceLastBeatSec_ >= 0.28)
                {
                    sliceBeatMeta     = (beatCounter_ == 0) ? (juce::uint8) 2 : (juce::uint8) 1;
                    beatCounter_      = (beatCounter_ + 1) & 3;
                    sinceLastBeatSec_ = 0.0;
                }
            }

            // 非对称时间平滑（起音保持利落、拖尾滤除横向噪点颗粒）
            if (effRelAlpha > 0.001f)
            {
                for (int r = 0; r < rows; ++r)
                {
                    const float cur = colDbBuf[(size_t) r];
                    const float prv = smoothColDb[(size_t) r];
                    const float a   = (cur > prv) ? effAtkAlpha : effRelAlpha;
                    smoothColDb[(size_t) r] = (prv <= -135.0f) ? cur : (prv * a + cur * (1.0f - a));
                }
            }
        };

        const auto& activeColDb = (effRelAlpha > 0.001f) ? smoothColDb : colDbBuf;

        int  lastSliceIdx = -1;
        bool sliceBeatEmitted = false;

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
                sliceBeatEmitted = false;
            }

            const juce::uint8 beatForCol = (! sliceBeatEmitted) ? sliceBeatMeta : (juce::uint8) 0;
            sliceBeatEmitted = true;
            pushTopDownColumn (activeColDb, sliceTransient255, beatForCol);
            if (! glActive && ! timeWarped)
                writeLatestColumnToImage();
        }

        if (nCols >= cols || timeWarped)
            texCacheValid_ = false;
        if (nCols >= cols)
            invalidateRingTexture();
        if (glActive)
            imageBufDirty_ = true;
        warpedImageDirty_ = true;
    }

    const bool effLinear = effectiveTexLinear();

    // 本帧无新列且外观/滤镜/画布均已同步时直接跳过快照与重绘（GL 与软件浮窗统一零无效唤醒）
    if (wantsGlSnapshot())
    {
        if (glActive && ! appearanceChanged && nCols == 0
            && texCacheValid_ && lastBuiltWriteCol_ == writeCol
            && ringSeq_ != 0
            && glTexUploadedGen.load (std::memory_order_acquire) == ringSeq_
            && effLinear == lastUploadedLinear_)
            return;

        buildGlSnapshot();
        if (! requestGlFrameOnly())
            repaintFrameContent();
    }
    else
    {
        const bool cpuDirty = timeWarped ? warpedImageDirty_ : imageBufDirty_;
        if (! appearanceChanged && nCols == 0 && ! cpuDirty)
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
    if (rows <= 0 || cols <= 0) return;

    const bool effLinear = effectiveTexLinear();

    if (isTimeWarped())
    {
        self->ensureWarpedImage();
        if (! warpedImageBuf_.isValid())
            return;

        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (plot);
        const int cw = plot.getWidth();
        const int ch = plot.getHeight();
        const bool forceLowResample = (! effLinear) || ((juce::int64) cw * (juce::int64) ch > 360000);
        g.setImageResamplingQuality (forceLowResample ? juce::Graphics::lowResamplingQuality
                                                      : juce::Graphics::mediumResamplingQuality);
        g.setOpacity (1.0f);
        g.drawImage (warpedImageBuf_,
                     plot.getX(), plot.getY(), cw, ch,
                     0, 0, warpedImageBuf_.getWidth(), warpedImageBuf_.getHeight(),
                     false);
        PinkXP::Craft::drawCanvasFinishOverlay (g, plot);
    }
    else
    {
        self->ensureImage();
        if (! imageBuf.isValid()) return;

        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (plot);
        const int cw = plot.getWidth();
        const int ch = plot.getHeight();
        const bool forceLowResample = (! effLinear) || ((juce::int64) cw * (juce::int64) ch > 360000);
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

    const bool effLinear  = effectiveTexLinear();
    const bool timeWarped = isTimeWarped();

    auto snap = beginGlSnapshot();
    snap->canvasLocal = canvas;
    snap->texLinear   = effLinear;

    if (isVertical() || timeWarped)
    {
        // Up / Down 方向或启用 Time Warp 非线性时间轴：构建完整展开纹理缓存
        const bool transposedHoriz = (! isVertical()) && timeWarped;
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
            if (timeWarped)
                buildWarpedGridPixels (texPixelsCache_, texCacheW_, texCacheH_, transposedHoriz);
            else
                buildUnrolledTexture (texPixelsCache_, texCacheW_, texCacheH_);
            texCacheValid_     = true;
            lastBuiltDir_      = direction;
            lastBuiltWriteCol_ = writeCol;
        }

        snap->texW           = texCacheW_;
        snap->texH           = texCacheH_;
        snap->texTransposed  = transposedHoriz;
        snap->texWrapRepeatT = false;
        if (transposedHoriz && effLinear && cols >= 2)
        {
            const float invCols = 1.0f / (float) cols;
            snap->texScrollU = 0.5f * invCols;
            snap->texWinW    = (float) (cols - 1) * invCols;
        }
        else
        {
            snap->texScrollU = 0.0f;
            snap->texWinW    = 1.0f;
        }
        snap->texTargetRect = plot;
        snap->fxRect        = snap->texTargetRect;
        snap->texDataGen    = ringSeq_;

        const juce::uint64 uploaded = glTexUploadedGen.load (std::memory_order_acquire);
        const bool gpuUpToDate = glDirectActive.load (std::memory_order_acquire)
                              && (uploaded != 0)
                              && (uploaded == ringSeq_)
                              && (effLinear == lastUploadedLinear_);
        if (gpuUpToDate)
        {
            snap->texDirty = false;
        }
        else
        {
            snap->texDirty      = true;
            lastUploadedLinear_ = effLinear;
            snap->texPixels     = texPixelsCache_;
        }

        appendWellFrame (snap->vertices, canvas, PinkXP::content);
        snap->segments.push_back ({ 0, (int) (snap->vertices.size() / 6), Primitive::Triangles });
        publishGlSnapshot (std::move (snap));
        return;
    }

    // ---- Left / Right 方向（线性时间轴）：列主序环形纹理（texW = rows, texH = cols, GL_REPEAT）+ O(新增列) 增量上传 ----
    snap->texW           = rows;
    snap->texH           = cols;
    snap->texTransposed  = true;
    snap->texWrapRepeatT = true;
    snap->texTargetRect  = plot;
    snap->fxRect         = snap->texTargetRect;

    const float invCols = 1.0f / (float) juce::jmax (1, cols);
    if (effLinear && cols >= 2)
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

        const bool customShade           = usesCustomCellShading();
        const juce::uint32* const lut    = paletteLut_.data();
        const float               scale255 = invDbSpan_ * 255.0f;
        const int                 tiltSize = (int) rowTiltDb_.size();
        const float* const        tiltPtr  = rowTiltDb_.data();

        auto rasterizeCol = [&] (int c)
        {
            juce::uint32* const dstCol = texPixelsCache_.data() + (size_t) c * (size_t) rows;
            if (! customShade)
            {
                for (int r = 0; r < rows; ++r)
                {
                    const float rowOffset = ((r < tiltSize) ? tiltPtr[r] : 0.0f) - floorDb;
                    const float t255 = (gridData[(size_t) (r * cols + c)] + rowOffset) * scale255;
                    const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
                    dstCol[r] = lut[idx];
                }
            }
            else
            {
                for (int r = 0; r < rows; ++r)
                    dstCol[r] = ringCellToArgb (r, c);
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
                           || (effLinear != lastUploadedLinear_);

        snap->texDataGen = ringSeq_;
        if (needFull)
        {
            snap->texDirty      = true;
            lastUploadedLinear_ = effLinear;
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

void SpectrogramModule::ensureWarpTable() const
{
    if (cols <= 0)
        return;

    if (warpTableCols_ == cols && std::abs (warpTablePct_ - timeWarpPct) < 1.0e-4f
        && (int) warpTable_.size() == cols)
        return;

    warpTable_.resize ((size_t) cols);
    warpTableCols_ = cols;
    warpTablePct_  = timeWarpPct;

    const float denom = (float) juce::jmax (1, cols - 1);
    for (int q = 0; q < cols; ++q)
    {
        const float u   = (cols > 1) ? ((float) q / denom) : 1.0f;
        const float lag = warpAgeFromNewestU (u) * denom;

        WarpTap tap;
        tap.lag0 = juce::jlimit (0, cols - 1, (int) std::floor (lag));
        tap.lag1 = juce::jmin (cols - 1, tap.lag0 + 1);
        tap.frac = juce::jlimit (0.0f, 1.0f, lag - (float) tap.lag0);

        const float uOlder = (cols > 1) ? juce::jlimit (0.0f, 1.0f, ((float) q - 0.5f) / denom) : 0.0f;
        const float uNewer = (cols > 1) ? juce::jlimit (0.0f, 1.0f, ((float) q + 0.5f) / denom) : 1.0f;
        const float lagOlder = (q == 0)        ? denom : (warpAgeFromNewestU (uOlder) * denom);
        const float lagNewer = (q == cols - 1) ? 0.0f  : (warpAgeFromNewestU (uNewer) * denom);

        tap.spanLo = juce::jlimit (0, cols - 1, (int) std::floor (lagNewer));
        tap.spanHi = juce::jlimit (tap.spanLo, juce::jmin (cols - 1, tap.spanLo + 5), (int) std::ceil (lagOlder));

        // 严格不相交整数历史滞后区间，确保拉伸端节拍线恒为 1 列锐线、压缩端永不漏拍
        tap.beatLo = (q == cols - 1) ? 0 : juce::jmin (cols, (int) std::floor (lagNewer) + 1);
        tap.beatHi = (q == 0)        ? (cols - 1) : juce::jlimit (-1, cols - 1, (int) std::floor (lagOlder));

        warpTable_[(size_t) q] = tap;
    }
}

void SpectrogramModule::buildWarpedGridPixels (std::vector<juce::uint32>& out,
                                               int& outW,
                                               int& outH,
                                               bool transposedHorizontal) const
{
    if (rows <= 0 || cols <= 0 || gridData.size() != (size_t) rows * (size_t) cols)
    {
        outW = outH = 0;
        out.clear();
        return;
    }

    ensureWarpTable();

    const size_t totalPix = (size_t) rows * (size_t) cols;
    warpedRawElev_.resize (totalPix);
    warpedTransient_.resize ((size_t) cols);
    warpedBeatMeta_.resize ((size_t) cols);

    const int newestCol = (writeCol - 1 + cols) % cols;
    const int trSize    = (int) colTransient_.size();
    const int bmSize    = (int) colBeatMeta_.size();

    for (int q = 0; q < cols; ++q)
    {
        const auto& tap = warpTable_[(size_t) q];
        const int c0 = (newestCol - tap.lag0 + cols) % cols;
        const int c1 = (newestCol - tap.lag1 + cols) % cols;
        const float t0 = (c0 < trSize) ? (float) colTransient_[(size_t) c0] : 0.0f;
        const float t1 = (c1 < trSize) ? (float) colTransient_[(size_t) c1] : 0.0f;
        float trVal = t0 + (t1 - t0) * tap.frac;
        for (int L = tap.spanLo; L <= tap.spanHi; ++L)
        {
            const int cL = (newestCol - L + cols) % cols;
            if (cL < trSize)
                trVal = juce::jmax (trVal, (float) colTransient_[(size_t) cL]);
        }
        warpedTransient_[(size_t) q] = (juce::uint8) juce::jlimit (0, 255, (int) (trVal + 0.5f));

        juce::uint8 beatMax = 0;
        if (showBeatGrid && tap.beatLo <= tap.beatHi && bmSize == cols)
        {
            const int hiCap = juce::jmin (cols - 1, juce::jmin (tap.beatHi, tap.beatLo + 24));
            for (int L = juce::jmax (0, tap.beatLo); L <= hiCap; ++L)
            {
                const int cL = (newestCol - L + cols) % cols;
                beatMax = juce::jmax (beatMax, colBeatMeta_[(size_t) cL]);
            }
        }
        warpedBeatMeta_[(size_t) q] = beatMax;
    }

    for (int r = 0; r < rows; ++r)
    {
        const float* const srcRow = gridData.data() + (size_t) r * (size_t) cols;
        float* const       dstRow = warpedRawElev_.data() + (size_t) r * (size_t) cols;

        for (int q = 0; q < cols; ++q)
        {
            const auto& tap = warpTable_[(size_t) q];
            if (tap.spanHi <= tap.spanLo + 1)
            {
                const int c0 = (newestCol - tap.lag0 + cols) % cols;
                const int c1 = (newestCol - tap.lag1 + cols) % cols;
                const float e0 = rawDbToElevation (srcRow[c0], r);
                const float e1 = rawDbToElevation (srcRow[c1], r);
                dstRow[q] = e0 + (e1 - e0) * tap.frac;
            }
            else
            {
                float sumE = 0.0f, maxE = 0.0f;
                int cnt = 0;
                for (int L = tap.spanLo; L <= tap.spanHi; ++L)
                {
                    const int cL = (newestCol - L + cols) % cols;
                    const float e = rawDbToElevation (srcRow[cL], r);
                    sumE += e;
                    maxE  = juce::jmax (maxE, e);
                    ++cnt;
                }
                const float avgE = (cnt > 0) ? (sumE / (float) cnt) : 0.0f;
                dstRow[q] = 0.58f * avgE + 0.42f * maxE;
            }
        }
    }

    const float* elevGrid = warpedRawElev_.data();
    if (usesTerrain())
    {
        warpedSmoothElev_.resize (totalPix);
        for (int r = 0; r < rows; ++r)
        {
            int lo = 0, hi = rows - 1;
            rowChannelBand (r, lo, hi);
            const int rM = juce::jmax (lo, r - 1);
            const int rP = juce::jmin (hi, r + 1);
            const float* rowM = warpedRawElev_.data() + (size_t) rM * (size_t) cols;
            const float* row0 = warpedRawElev_.data() + (size_t) r  * (size_t) cols;
            const float* rowP = warpedRawElev_.data() + (size_t) rP * (size_t) cols;
            float*       dst  = warpedSmoothElev_.data() + (size_t) r * (size_t) cols;
            for (int q = 0; q < cols; ++q)
                dst[q] = 0.25f * rowM[q] + 0.50f * row0[q] + 0.25f * rowP[q];
        }
        elevGrid = warpedSmoothElev_.data();
    }

    outW = rows;
    outH = cols;
    out.resize (totalPix);
    juce::uint32* const dstBase = out.data();

    for (int r = 0; r < rows; ++r)
    {
        const int rFreq = freqNeighborRow (r);
        const float* const curRow  = elevGrid + (size_t) r     * (size_t) cols;
        const float* const freqRow = elevGrid + (size_t) rFreq * (size_t) cols;

        for (int q = 0; q < cols; ++q)
        {
            const float h  = curRow[q];
            const float hT = (q > 0) ? curRow[q - 1] : h;
            const float hF = freqRow[q];
            const int dispQ = waterfallStyle_ >= 0 || contourMode == ContourMode::ZebraExposure
                ? (int) ((nextColSerial_ - 1u - (juce::uint32) warpTable_[(size_t) q].lag0) & 0xffffu)
                : (direction == Direction::Left || direction == Direction::Up) ? q : (cols - 1 - q);
            const juce::uint32 argb = shadeSpectrogramCell (
                r, h, hT, hF, dispQ, r, warpedTransient_[(size_t) q], warpedBeatMeta_[(size_t) q]);

            if (transposedHorizontal)
            {
                const int colX = (direction == Direction::Left) ? q : (cols - 1 - q);
                dstBase[(size_t) colX * (size_t) rows + (size_t) r] = argb;
            }
            else
            {
                const int x = rows - 1 - r;
                const int uvRow = (direction == Direction::Up) ? (cols - 1 - q) : q;
                dstBase[(size_t) uvRow * (size_t) outW + (size_t) x] = argb;
            }
        }
    }
}

void SpectrogramModule::ensureWarpedImage()
{
    if (rows <= 0 || cols <= 0 || gridData.size() != (size_t) rows * (size_t) cols)
        return;

    const bool vertical = isVertical();
    const int desiredW = vertical ? rows : cols;
    const int desiredH = vertical ? cols : rows;

    if (! warpedImageBuf_.isValid()
        || warpedImageBuf_.getWidth()  != desiredW
        || warpedImageBuf_.getHeight() != desiredH)
    {
        warpedImageBuf_ = juce::Image (juce::Image::ARGB, desiredW, desiredH, true, juce::SoftwareImageType());
        warpedImageDirty_ = true;
    }

    if (! warpedImageDirty_)
        return;

    warpedImageDirty_ = false;
    std::vector<juce::uint32> scratch;
    int tw = 0, th = 0;
    buildWarpedGridPixels (scratch, tw, th, ! vertical);
    if (scratch.size() != (size_t) rows * (size_t) cols)
        return;

    juce::Image::BitmapData bmp (warpedImageBuf_, juce::Image::BitmapData::writeOnly);
    if (! vertical)
    {
        // scratch 为列主序 colX * rows + r（colX=0..cols-1 从左到右，r=0..rows-1 从顶到底）
        for (int r = 0; r < rows; ++r)
        {
            auto* row = (juce::PixelARGB*) bmp.getLinePointer (r);
            for (int colX = 0; colX < cols; ++colX)
            {
                const juce::uint32 argb = scratch[(size_t) colX * (size_t) rows + (size_t) r];
                juce::PixelARGB px ((juce::uint8) ((argb >> 24) & 0xff),
                                    (juce::uint8) ((argb >> 16) & 0xff),
                                    (juce::uint8) ((argb >>  8) & 0xff),
                                    (juce::uint8) ( argb        & 0xff));
                px.premultiply();
                row[colX] = px;
            }
        }
    }
    else
    {
        // scratch 为 GL 纵向 UV 行序（uvRow=cols-1 为画面顶部，uvRow=0 为画面底部）
        for (int y = 0; y < cols; ++y)
        {
            auto* row = (juce::PixelARGB*) bmp.getLinePointer (y);
            const int uvRow = cols - 1 - y;
            const juce::uint32* src = scratch.data() + (size_t) uvRow * (size_t) rows;
            for (int x = 0; x < rows; ++x)
            {
                const juce::uint32 argb = src[x];
                juce::PixelARGB px ((juce::uint8) ((argb >> 24) & 0xff),
                                    (juce::uint8) ((argb >> 16) & 0xff),
                                    (juce::uint8) ((argb >>  8) & 0xff),
                                    (juce::uint8) ( argb        & 0xff));
                px.premultiply();
                row[x] = px;
            }
        }
    }
}

void SpectrogramModule::buildUnrolledTexture (std::vector<juce::uint32>& out, int& outW, int& outH) const
{
    const bool vertical = isVertical();
    outW = vertical ? rows : cols;
    outH = vertical ? cols : rows;
    out.resize ((size_t) outW * (size_t) outH);

    const bool                customShade = usesCustomCellShading();
    const juce::uint32* const lut         = paletteLut_.data();
    const float               scale255    = invDbSpan_ * 255.0f;
    const int                 tiltSize    = (int) rowTiltDb_.size();
    const float* const        tiltPtr     = rowTiltDb_.data();
    juce::uint32* const       dstBase     = out.data();

    for (int r = 0; r < rows; ++r)
    {
        const float rowOffset = ((r < tiltSize) ? tiltPtr[r] : 0.0f) - floorDb;
        const float* const srcRow = gridData.data() + (size_t) r * (size_t) cols;

        auto cellArgb = [&] (int c) noexcept -> juce::uint32
        {
            if (customShade)
                return ringCellToArgb (r, c);
            const float t255 = (srcRow[c] + rowOffset) * scale255;
            const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
            return lut[idx];
        };

        if (direction == Direction::Right)
        {
            juce::uint32* const dstRow = dstBase + (size_t) (rows - 1 - r) * (size_t) outW;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                dstRow[cols - 1 - tau] = cellArgb (c);
            }
        }
        else if (direction == Direction::Up)
        {
            const int x = rows - 1 - r;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                dstBase[(size_t) (cols - 1 - tau) * (size_t) outW + (size_t) x] = cellArgb (c);
            }
        }
        else // Direction::Down
        {
            const int x = rows - 1 - r;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                dstBase[(size_t) tau * (size_t) outW + (size_t) x] = cellArgb (c);
            }
        }
    }
}

void SpectrogramModule::hoverToFreqAndAge (juce::Rectangle<int> canvas, juce::Point<int> p,
                                           float& freqHz, float& secondsAgo, char* outChannelTag) const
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

    freqT = juce::jlimit (0.0f, 1.0f, freqT);
    char chTag = 0;
    if (channelView == ChannelView::LrMirror && rows >= 4)
    {
        if (freqT >= 0.5f)
        {
            chTag = 'L';
            freqT = (freqT - 0.5f) * 2.0f;
        }
        else
        {
            chTag = 'R';
            freqT = (0.5f - freqT) * 2.0f;
        }
    }
    else if (channelView == ChannelView::LrSplit && rows >= 4)
    {
        if (freqT >= 0.5f)
        {
            chTag = 'L';
            freqT = (freqT - 0.5f) * 2.0f;
        }
        else
        {
            chTag = 'R';
            freqT = freqT * 2.0f;
        }
    }
    if (outChannelTag != nullptr)
        *outChannelTag = chTag;

    freqHz = (float) y2k::fscale::fromUnit (fftScale, juce::jlimit (0.0, 1.0, (double) freqT), fMin, fMax);
    const float spanPx     = isVertical() ? (float) canvas.getHeight() : (float) canvas.getWidth();
    const float linearAge  = juce::jlimit (0.0f, 1.0f, ageFrac);
    const float effAgeFrac = isTimeWarped() ? warpAgeFromNewestU (1.0f - linearAge) : linearAge;
    secondsAgo = effAgeFrac * spanPx / juce::jmax (1.0f, pixelsPerSecond);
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
    char chTag = 0;
    hoverToFreqAndAge (canvas, hoverPos, freqHz, secondsAgo, &chTag);

    juce::String readout;
    if (chTag != 0)
        readout << juce::String::charToString ((juce::juce_wchar) chTag) << "  ";

    readout << PinkXP::formatFreqHz (freqHz)
            << "  " << juce::String (-secondsAgo, 1) << " s";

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
    const bool                customShade = usesCustomCellShading();
    const juce::uint32* const lut         = paletteLut_.data();
    const float               scale255    = invDbSpan_ * 255.0f;
    const int                 tiltSize    = (int) rowTiltDb_.size();
    const float* const        tiltPtr     = rowTiltDb_.data();

    for (int r = 0; r < rows; ++r)
    {
        auto* row = (juce::PixelARGB*) bmp.getLinePointer (r);
        const float rowOffset = ((r < tiltSize) ? tiltPtr[r] : 0.0f) - floorDb;
        const float* const srcRow = gridData.data() + (size_t) r * (size_t) cols;
        for (int c = 0; c < cols; ++c)
        {
            juce::uint32 argb = 0;
            if (customShade)
            {
                argb = ringCellToArgb (r, c);
            }
            else
            {
                const float t255 = (srcRow[c] + rowOffset) * scale255;
                const int idx = (t255 <= 0.0f) ? 0 : (t255 >= 255.0f ? 255 : (int) (t255 + 0.5f));
                argb = lut[idx];
            }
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
    const bool customShade   = usesCustomCellShading();
    juce::Image::BitmapData bmp (imageBuf, juce::Image::BitmapData::writeOnly);

    for (int r = 0; r < rows; ++r)
    {
        auto* row = (juce::PixelARGB*) bmp.getLinePointer (r);
        const juce::uint32 argb = customShade ? ringCellToArgb (r, justWrittenCol)
                                              : dbRowToArgb (at (r, justWrittenCol), r);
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
    const bool deviceGrid = PinkXP::Millennium::Scale::enabled();
    const juce::Colour gridBaseCol = deviceGrid
        ? PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, effCanvasBg, 3.0f).withAlpha (.68f)
        : isNeon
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
    const float labelPt = PinkXP::hasTrioDisplayRim (PinkXP::getCurrentSkin()) ? 11.5f
                        : isNeon ? 7.6f : (isCrt ? 8.5f : 9.0f);

    g.setFont (PinkXP::getAxisFont (labelPt, juce::Font::plain));
    const int minSpacingPx = isVertical() ? ((isCrt || isNeon) ? 38 : 32) : 18;
    juce::Rectangle<int> tickBounds;

    auto drawTickAt = [&] (int posPx, const char* labelText)
    {
        if (showGrid)
        {
            if (isVertical())
                PinkXP::Craft::drawGridLine (g, (float) posPx, (float) canvas.getY(),
                                             (float) posPx, (float) canvas.getBottom(), true, gridBaseCol);
            else
                PinkXP::Craft::drawGridLine (g, (float) canvas.getX(), (float) posPx,
                                             (float) canvas.getRight(), (float) posPx, true, gridBaseCol);
        }

        if (showLabels && labelText != nullptr)
        {
            const auto img = PinkXP::cachedStaticText (
                g, labelText, labelPt, juce::Font::plain, badgeText,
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
                g.drawFittedText (y2k::tr (labelText), badgeRect.reduced (2, 0), juce::Justification::centred, 1, 0.70f);
            }
        }
    };

    if (channelView == ChannelView::Mono || rows < 4)
    {
        int lastPosPx = -10000;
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
            if (! isVertical() && posPx > canvas.getBottom() - 22)
                continue;
            if (isVertical() && posPx > canvas.getRight() - 76)
                continue;
            lastPosPx = posPx;
            drawTickAt (posPx, tk.label);
        }
    }
    else
    {
        // L/R Mirror 或 L/R Split：绘制中轴分界线 + 上下/左右两半频段刻度与 L/R 声道角标
        const int midPx = isVertical()
            ? (canvas.getX() + canvas.getWidth() / 2)
            : (canvas.getY() + canvas.getHeight() / 2);

        if (showGrid)
        {
            const juce::Colour divCol = gridBaseCol.withAlpha (juce::jmin (1.0f, gridBaseCol.getFloatAlpha() * 1.32f));
            if (isVertical())
                PinkXP::Craft::drawGridLine (g, (float) midPx, (float) canvas.getY(),
                                             (float) midPx, (float) canvas.getBottom(), true, divCol);
            else
                PinkXP::Craft::drawGridLine (g, (float) canvas.getX(), (float) midPx,
                                             (float) canvas.getRight(), (float) midPx, true, divCol);
        }

        const int spanPx = isVertical() ? canvas.getWidth() : canvas.getHeight();
        const double halfSpan = 0.5 * (double) spanPx;

        for (int side = 0; side < 2; ++side)
        {
            int lastPosPx = -10000;
            for (int li = 0; li < numTicks; ++li)
            {
                const auto& tk = ticks[li];
                if ((double) tk.hz <= fMin * 1.05 || (double) tk.hz >= fMax * 0.96)
                    continue;

                const double t = y2k::fscale::toUnit (fftScale, (double) tk.hz, fMin, fMax);
                double normPos = 0.0; // 0 = top/left, 1 = bottom/right
                if (! isVertical())
                {
                    if (side == 0)
                        normPos = 0.5 * (1.0 - t); // L: top(0)=fMax -> mid(0.5)=fMin
                    else if (channelView == ChannelView::LrMirror)
                        normPos = 0.5 + 0.5 * t;   // R mirror: mid(0.5)=fMin -> bottom(1)=fMax
                    else
                        normPos = 0.5 + 0.5 * (1.0 - t); // R split: mid(0.5)=fMax -> bottom(1)=fMin
                }
                else
                {
                    if (side == 0)
                        normPos = 0.5 + 0.5 * t;   // L: mid(0.5)=fMin -> right(1)=fMax
                    else if (channelView == ChannelView::LrMirror)
                        normPos = 0.5 * (1.0 - t); // R mirror: left(0)=fMax -> mid(0.5)=fMin
                    else
                        normPos = 0.5 * t;         // R split: left(0)=fMin -> mid(0.5)=fMax
                }

                const int posPx = (isVertical() ? canvas.getX() : canvas.getY())
                                + (int) std::round (normPos * (double) spanPx);
                if (std::abs (posPx - midPx) < 12 || std::abs (posPx - lastPosPx) < minSpacingPx)
                    continue;
                if (! isVertical() && posPx > canvas.getBottom() - 22)
                    continue;
                if (isVertical() && posPx > canvas.getRight() - 76)
                    continue;
                if (halfSpan < 48.0)
                    continue;

                lastPosPx = posPx;
                drawTickAt (posPx, tk.label);
            }
        }

        if (showLabels && spanPx >= 64)
        {
            const int chW = 18, chH = 13;
            auto drawChBadge = [&] (juce::Rectangle<int> rc, const char* chTxt)
            {
                PinkXP::Craft::drawBadgePill (g, rc, badgeFill, badgeBorder);
                PinkXP::drawCachedSymbolText (g, chTxt, rc, juce::Justification::centred,
                                              labelPt, juce::Font::bold, badgeText);
            };
            if (! isVertical())
            {
                const int rx = canvas.getRight() - chW - 2;
                drawChBadge ({ rx, canvas.getY() + 2, chW, chH }, "L");
                drawChBadge ({ rx, midPx + 2,         chW, chH }, "R");
            }
            else
            {
                const int by = canvas.getY() + 17;
                drawChBadge ({ midPx + 2,            by, chW, chH }, "L");
                drawChBadge ({ canvas.getX() + 2,    by, chW, chH }, "R");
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
        const auto older = y2k::tr (juce::String::fromUTF8 ("← older")).removeCharacters (arrL.trim()).trim();
        const auto newer = y2k::tr (juce::String::fromUTF8 ("newer →")).removeCharacters (arrR.trim()).trim();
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
