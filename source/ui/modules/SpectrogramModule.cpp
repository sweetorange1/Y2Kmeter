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

    // Clustered circular print halftone screen (B1 Rave brutalist risograph)
    constexpr juce::uint8 kHalftone4x4[4][4] =
    {
        { 12,  5,  6, 13 },
        {  4,  0,  1,  7 },
        { 11,  3,  2,  8 },
        { 15, 10,  9, 14 }
    };

    // 6x6 glossy candy bubble cell height & top-left specular crescent (Air Pop)
    // 0 = rim/outside, 1..4 = dome height, 9 = glossy white highlight crescent
    constexpr juce::uint8 kBubble6x6[6][6] =
    {
        { 0, 1, 2, 2, 1, 0 },
        { 1, 9, 9, 4, 3, 1 },
        { 2, 9, 4, 4, 3, 2 },
        { 2, 4, 4, 3, 2, 2 },
        { 1, 3, 3, 2, 1, 1 },
        { 0, 1, 2, 2, 1, 0 }
    };

    inline float smoothstep01 (float edge0, float edge1, float x) noexcept
    {
        const float denom = edge1 - edge0;
        const float t = (denom > 1.0e-6f) ? juce::jlimit (0.0f, 1.0f, (x - edge0) / denom)
                                          : (x >= edge1 ? 1.0f : 0.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    // C2-continuous Cubic B-spline kernel (M4): exact linear ramp reproduction at scale=1,
    // strictly non-negative (zero ringing), and sinc^4 (>53 dB) anti-aliasing on compressed Fisheye lags.
    inline float cubicBSpline (float u) noexcept
    {
        const float a = std::abs (u);
        if (a < 1.0f)
            return (4.0f - 6.0f * a * a + 3.0f * a * a * a) * (1.0f / 6.0f);
        if (a < 2.0f)
        {
            const float t = 2.0f - a;
            return (t * t * t) * (1.0f / 6.0f);
        }
        return 0.0f;
    }

    inline int triWave16 (int v) noexcept
    {
        const int m = v & 15;
        return (m < 8) ? m : (15 - m); // 0..7 smooth triangle wave
    }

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

    // Scale RGB channels by factor256 / 256 while preserving alpha (0..512)
    inline juce::uint32 scaleRgbArgbFast (juce::uint32 argb, int factor256) noexcept
    {
        const int f = juce::jlimit (0, 512, factor256);
        const juce::uint32 a = argb & 0xff000000u;
        const juce::uint32 r = juce::jmin (255u, (((argb >> 16) & 0xffu) * (juce::uint32) f) >> 8);
        const juce::uint32 g = juce::jmin (255u, (((argb >>  8) & 0xffu) * (juce::uint32) f) >> 8);
        const juce::uint32 b = juce::jmin (255u, (( argb        & 0xffu) * (juce::uint32) f) >> 8);
        return a | (r << 16) | (g << 8) | b;
    }

    inline juce::Colour makeGradient4 (float t,
                                       juce::Colour c0, juce::Colour c1,
                                       juce::Colour c2, juce::Colour c3) noexcept
    {
        const float u = juce::jlimit (0.0f, 1.0f, t);
        if (u < 0.3333f) return c0.interpolatedWith (c1, u * 3.0f);
        if (u < 0.6667f) return c1.interpolatedWith (c2, (u - 0.3333f) * 3.0f);
        return c2.interpolatedWith (c3, (u - 0.6667f) * 3.0f);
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

bool SpectrogramModule::isCellMatrixWaterfallStyle (int style) noexcept
{
    return style == 0 || style == 1 || style == 13 || style == 14 || style == 15 || style == 17;
}

bool SpectrogramModule::usesScreenAnchoredGrid() const noexcept
{
    if (isTimeWarped())
        return true;
    if (contourMode == ContourMode::TopoDither || contourMode == ContourMode::ZebraExposure)
        return true;
    if (waterfallStyle_ >= 0)
    {
        switch (waterfallStyle_)
        {
            case 2:  // Luna Desktop (y-only)
            case 3:  // Mirror Silver (y-only)
            case 4:  // Liquid Mercury (y-only)
            case 10: // Midnight VCD (y-only)
                return false;
            default:
                return true; // All horizontal-pattern Theme Exclusive styles anchor to screen coordinates
        }
    }
    return false;
}

bool SpectrogramModule::effectiveTexLinear() const noexcept
{
    if (contourMode == ContourMode::TopoDither || contourMode == ContourMode::ZebraExposure)
        return false;
    // Pixel-grid / halftone / dot-matrix LCD / Win95 beveled-tile Theme Exclusive styles stay razor crisp
    if (waterfallStyle_ == 0 || waterfallStyle_ == 1 || waterfallStyle_ == 13 || waterfallStyle_ == 14)
        return false;
    if (contourMode == ContourMode::ContourLines || contourMode == ContourMode::Terraced
        || contourMode == ContourMode::PaperTerraces)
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
    s.setProperty ("freqOrder",   (int) reverseFreq, nullptr);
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
    const bool reversed = (int) state.getProperty ("freqOrder", 0) > 0;
    if (reverseFreq != reversed)
    {
        reverseFreq = reversed;
        gradingChanged = true;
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
        "Merge both channels, mirror them around a shared frequency axis, or show them separately. Frequency order applies within each channel.")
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
        "Smooth rapid changes over time while keeping attacks crisp. At 0%, each frame is shown as is.")
        .in ("Image"));
    out.push_back (ParamDef::toggle ("smooth", "Smooth pixels",
        "ON uses silky linear filtering for a modern HD look. OFF uses sharp nearest-neighbour pixels for a Y2K retro look.")
        .in ("Image"));
    out.push_back (ParamDef::choice ("pixelSize", "Pixel size",
        { "1 px", "2 px", "3 px", "4 px" },
        "Grid cell size. 1 px gives maximum detail; larger cells create a chunky pixel-art waterfall.")
        .in ("Image"));

    // ---- 频率轴与标尺 ----
    out.push_back (ParamDef::choice ("freqOrder", "Frequency order",
        { "Low to high", "High to low" },
        "Choose whether frequencies rise or fall from left to right or bottom to top.")
        .in ("Axis"));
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
        "Set the scroll direction. New sound enters from the opposite side.")
        .in ("Scrolling"));
    out.push_back (ParamDef::slider ("speed", "Speed", 5.0, 120.0, 1.0, " px/s",
        "Scroll speed in pixels per second. Slower keeps a longer history on screen.")
        .in ("Scrolling"));
}

double SpectrogramModule::getParamValue (const juce::String& id) const
{
    if (id == "direction")  return (double) (int) direction;
    if (id == "freqOrder")  return reverseFreq ? 1.0 : 0.0;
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
    else if (id == "freqOrder")
    {
        if (reverseFreq == (v >= 0.5)) return;
        reverseFreq = v >= 0.5;
        invalidateVisualGrading (false, false);
    }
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
        if (usesScreenAnchoredGrid())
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
        if (usesScreenAnchoredGrid())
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
    const bool screenGridNow = usesScreenAnchoredGrid();

    // 屏幕锚定网格（Time Warp / 像素抖动地形 / 主题限定纹理）每帧构建整屏帧缓存：在超大窗/4K 下限制上限至 960x540，
    //   保持 60/120Hz 稳态 CPU < 0.8ms，同时与 FoxScope 1024x256 地形密度相当。
    if (screenGridNow && (juce::int64) canvasW * (juce::int64) canvasH > 480000)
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
        if (canvasW == lastCanvasW && canvasH == lastCanvasH && screenGridNow == lastGridWarped_)
            return;

        // 网格行列数未变（如切换 Time Warp / 主题限定 / 抖动地形或微调 1~2px 外框）：完整保留现有语谱瀑布历史，零黑屏重置
        lastCanvasW = canvasW;
        lastCanvasH = canvasH;
        lastGridWarped_ = screenGridNow;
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
    lastGridWarped_ = screenGridNow;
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
    waterfallStyle_ = isThemeExclusive() ? juce::jlimit (0, 17, y2k::exclusive::index()) : -1;
    for (int i = 0; i < 256; ++i)
    {
        const float lin = (float) i * (1.0f / 255.0f);
        const float curved = std::pow (lin, contrastGamma);
        paletteLut_[(size_t) i] = intensityToColour (curved).getARGB();
        if (waterfallStyle_ >= 0)
        {
            waterfallLut_[(size_t) i]    = intensityToColour (lin).getARGB();
            waterfallAltLut_[(size_t) i] = waterfallLut_[(size_t) i];
        }
    }

    for (int i = 0; i < 1024; ++i)
        gammaLut_[(size_t) i] = std::pow ((float) i * (1.0f / 1023.0f), contrastGamma);

    const auto pid       = toPaletteId (colourScheme);
    const bool lightBase = (colourScheme == ColourScheme::Theme || colourScheme == ColourScheme::DualAccent)
                        && (spectrogramBaseColour_.getPerceivedBrightness() > 0.55f);
    const bool darkBg    = ! lightBase;
    const bool keyed     = PinkXP::isChromaKeySkin();
    const bool transKey  = keyed && PinkXP::isTransparentBackdrop();

    exDarkCanvas_ = darkBg;
    exChromaKey_  = keyed;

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

    // ---- 18 Theme Exclusive material LUTs & auxiliary inks ----
    // Derived from active PinkXP theme roles so custom Palette Studio edits stay coherent,
    // while each of the 18 styles gets its own unmistakable optical & structural soul.
    if (waterfallStyle_ >= 0)
    {
        const juce::Colour liveChart  = PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, bgCol, 2.3f);
        const juce::Colour liveSel    = PinkXP::Craft::readableAccentOn (PinkXP::sel, bgCol, 2.3f);
        const juce::Colour liveAcc2   = PinkXP::Craft::secondaryAccentOn (bgCol, liveSel.withRotatedHue (0.14f), 2.3f);
        const juce::Colour liveInk    = PinkXP::readableInkOn (bgCol);
        const juce::Colour pureWhite  = juce::Colours::white;
        const juce::Colour deepInk    = darkBg ? juce::Colour (0xff05060b) : PinkXP::dark.interpolatedWith (liveInk, 0.5f);

        exBgArgb_     = bgCol.getARGB();
        exGridArgb_   = bgCol.interpolatedWith (liveChart, darkBg ? 0.16f : 0.14f).getARGB();
        exMidArgb_    = bgCol.interpolatedWith (liveChart, 0.52f).getARGB();
        exHiArgb_     = (darkBg ? pureWhite : pureWhite.interpolatedWith (PinkXP::hl, 0.35f)).getARGB();
        exAccentArgb_ = liveAcc2.getARGB();
        exShadowArgb_ = deepInk.getARGB();

        auto bakeRamp = [&] (std::array<juce::uint32, 256>& dst,
                             juce::Colour c0, juce::Colour c1,
                             juce::Colour c2, juce::Colour c3)
        {
            for (int i = 0; i < 256; ++i)
            {
                const float t = (float) i * (1.0f / 255.0f);
                auto col = makeGradient4 (t, c0, c1, c2, c3);
                if (keyed)
                    col = PinkXP::chromaKeyFade (col, t);
                dst[(size_t) i] = col.getARGB();
            }
        };

        const bool customizeMainLut = (colourScheme == ColourScheme::Theme && ! keyed);

        switch (waterfallStyle_)
        {
            case 0: // Pixel Classic: 8-bit arcade cabinet neon-pink / violet / hot-white blocks
            {
                const auto cLo = bgCol.interpolatedWith (liveChart.withRotatedHue (-0.09f), 0.42f);
                const auto cHi = liveChart.interpolatedWith (pureWhite, 0.72f);
                const auto cSpk = liveChart.withRotatedHue (0.42f).withSaturation (0.92f).withBrightness (0.98f);
                exGridArgb_   = bgCol.interpolatedWith (liveChart, 0.24f).getARGB();
                exAccentArgb_ = cSpk.getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exShadowArgb_ = bgCol.darker (0.65f).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, cLo, liveChart.withSaturation (juce::jmin (1.0f, liveChart.getSaturation() * 1.2f)), cHi);
                bakeRamp (waterfallAltLut_, bgCol, cSpk.darker (0.45f), cSpk, pureWhite);
                break;
            }
            case 1: // Classic Desktop (Win95/98): embossed 3D raised heat tiles (teal -> navy -> hot accent)
            {
                const auto tileLo  = bgCol.interpolatedWith (liveChart, 0.28f);
                const auto tileMid = liveChart;
                const auto tileHi  = liveSel.interpolatedWith (liveInk, 0.12f);
                exGridArgb_   = bgCol.interpolatedWith (PinkXP::shdw, 0.22f).getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exShadowArgb_ = PinkXP::dark.interpolatedWith (juce::Colour (0xff202830), 0.35f).getARGB();
                exAccentArgb_ = liveSel.getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, tileLo, tileMid, tileHi);
                bakeRamp (waterfallAltLut_, bgCol, PinkXP::face, liveSel, tileHi);
                break;
            }
            case 2: // Luna Desktop (WinXP): glossy aqua gel ribbons + overhead sky sheen
            {
                const auto aquaLo  = bgCol.interpolatedWith (liveChart.withRotatedHue (-0.04f), 0.34f);
                const auto aquaMid = liveChart.interpolatedWith (liveSel, 0.45f);
                const auto aquaHi  = liveSel.interpolatedWith (juce::Colour (0xff00b4ff), 0.38f);
                exGridArgb_   = bgCol.interpolatedWith (liveChart, 0.12f).getARGB();
                exHiArgb_     = juce::Colour (0xfff5fcff).getARGB();
                exAccentArgb_ = liveAcc2.getARGB();
                exShadowArgb_ = liveSel.darker (0.45f).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, aquaLo, aquaMid, aquaHi);
                bakeRamp (waterfallAltLut_, bgCol, liveAcc2.interpolatedWith (bgCol, 0.55f), liveAcc2, pureWhite);
                break;
            }
            case 3: // Mirror Silver: machined brushed chrome specular ridges
            {
                const auto chromeBase = bgCol.interpolatedWith (juce::Colour (0xff788ca4), 0.38f);
                const auto chromeDark = liveChart.interpolatedWith (juce::Colour (0xff1c2d42), 0.45f);
                const auto chromeSpec = pureWhite;
                exGridArgb_   = bgCol.interpolatedWith (juce::Colour (0xff64768c), 0.18f).getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exShadowArgb_ = chromeDark.getARGB();
                exAccentArgb_ = liveAcc2.interpolatedWith (juce::Colour (0xff6a5cff), 0.35f).getARGB();
                if (customizeMainLut)
                {
                    // Classic dual-lobe chrome reflection curve (bright silver -> dark reflection trough -> dazzling mirror white!)
                    for (int i = 0; i < 256; ++i)
                    {
                        const float t = (float) i / 255.0f;
                        juce::Colour col;
                        if (t < 0.36f)
                            col = bgCol.interpolatedWith (chromeBase, t / 0.36f);
                        else if (t < 0.62f)
                            col = chromeBase.interpolatedWith (chromeDark, (t - 0.36f) / 0.26f);
                        else if (t < 0.84f)
                            col = chromeDark.interpolatedWith (liveChart.interpolatedWith (chromeSpec, 0.65f), (t - 0.62f) / 0.22f);
                        else
                            col = liveChart.interpolatedWith (chromeSpec, 0.65f).interpolatedWith (chromeSpec, (t - 0.84f) / 0.16f);
                        waterfallLut_[(size_t) i] = col.getARGB();
                    }
                }
                bakeRamp (waterfallAltLut_, bgCol, liveAcc2.interpolatedWith (bgCol, 0.4f), liveAcc2, pureWhite);
                break;
            }
            case 4: // Liquid Mercury: fluid molten silver contour ripples + acid-lime transient rim
            {
                const auto pool   = bgCol;
                const auto pewter = bgCol.interpolatedWith (liveChart, 0.48f);
                const auto silver = liveSel.interpolatedWith (pureWhite, 0.72f);
                const auto lime   = liveAcc2;
                exGridArgb_   = bgCol.interpolatedWith (liveChart, 0.14f).getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exShadowArgb_ = juce::Colour (0xff060812).getARGB();
                exAccentArgb_ = lime.getARGB();
                if (customizeMainLut)
                {
                    for (int i = 0; i < 256; ++i)
                    {
                        const float t = (float) i / 255.0f;
                        juce::Colour col;
                        if (t < 0.34f)
                            col = pool.interpolatedWith (pewter, t / 0.34f);
                        else if (t < 0.56f)
                            col = pewter.interpolatedWith (juce::Colour (0xff121728), (t - 0.34f) / 0.22f);
                        else if (t < 0.84f)
                            col = juce::Colour (0xff121728).interpolatedWith (silver, (t - 0.56f) / 0.28f);
                        else
                            col = silver.interpolatedWith (pureWhite, (t - 0.84f) / 0.16f);
                        waterfallLut_[(size_t) i] = col.getARGB();
                    }
                }
                bakeRamp (waterfallAltLut_, pool, lime.darker (0.55f), lime, pureWhite);
                break;
            }
            case 5: // Paper White: minimalist architectural topographic ink sheet + vermilion peak marks
            {
                const auto wash1 = bgCol.interpolatedWith (liveInk, 0.18f);
                const auto wash2 = bgCol.interpolatedWith (liveInk, 0.54f);
                const auto sumi  = liveInk;
                exGridArgb_   = bgCol.interpolatedWith (liveInk, 0.13f).getARGB();
                exHiArgb_     = bgCol.brighter (0.08f).getARGB();
                exShadowArgb_ = sumi.getARGB();
                exAccentArgb_ = liveAcc2.getARGB(); // architectural vermilion
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, wash1, wash2, sumi);
                bakeRamp (waterfallAltLut_, bgCol, liveAcc2.interpolatedWith (bgCol, 0.45f), liveAcc2, liveAcc2.darker (0.25f));
                break;
            }
            case 6: // Liquid Glass: translucent crystal prism & rose/aqua caustic refractions
            {
                const auto glassLo  = bgCol.interpolatedWith (liveChart, 0.38f);
                const auto glassMid = liveChart.interpolatedWith (liveSel, 0.42f);
                const auto glassHi  = liveSel.interpolatedWith (pureWhite, 0.72f);
                exGridArgb_   = bgCol.interpolatedWith (liveChart, 0.16f).getARGB();
                exHiArgb_     = liveSel.interpolatedWith (pureWhite, 0.62f).getARGB();
                exAccentArgb_ = liveAcc2.getARGB(); // aqua caustic
                exShadowArgb_ = bgCol.darker (0.5f).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, glassLo, glassMid, glassHi);
                bakeRamp (waterfallAltLut_, bgCol, liveAcc2.darker (0.4f), liveAcc2, pureWhite);
                break;
            }
            case 7: // Neon Cyber: glowing laser scan grid + incandescent white-hot neon core
            {
                const auto gridCol = bgCol.interpolatedWith (liveChart, 0.26f);
                const auto glowLo  = bgCol.interpolatedWith (liveSel, 0.46f);
                const auto glowMid = liveSel.withSaturation (juce::jmin (1.0f, liveSel.getSaturation() * 1.25f));
                const auto coreHot = pureWhite;
                exGridArgb_   = gridCol.getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exAccentArgb_ = liveAcc2.withSaturation (juce::jmin (1.0f, liveAcc2.getSaturation() * 1.2f)).getARGB();
                exShadowArgb_ = juce::Colour (0xff04030a).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, glowLo, glowMid, coreHot);
                bakeRamp (waterfallAltLut_, bgCol, liveAcc2.darker (0.4f), liveAcc2, pureWhite);
                break;
            }
            case 8: // CRT Terminal: phosphor beam bloom + aperture grille + scanlines
            {
                const auto phos = liveChart.withSaturation (juce::jmin (1.0f, liveChart.getSaturation() * 1.15f));
                const auto phosLo = bgCol.interpolatedWith (phos, 0.32f);
                const auto phosHot = phos.interpolatedWith (pureWhite, 0.78f);
                exGridArgb_   = bgCol.interpolatedWith (phos, 0.18f).getARGB();
                exHiArgb_     = phosHot.getARGB();
                exAccentArgb_ = phos.getARGB();
                exShadowArgb_ = juce::Colour (0xff030704).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, phosLo, phos, phosHot);
                bakeRamp (waterfallAltLut_, bgCol, phos.darker (0.5f), phos, pureWhite);
                break;
            }
            case 9: // Blueberry MD: iridescent optical disc grooves (cyan <-> lavender <-> lime diffraction)
            {
                const auto grooveLo = bgCol.interpolatedWith (liveChart, 0.30f);
                const auto discMid  = liveChart;
                const auto discIr   = liveSel;
                const auto laserHi  = pureWhite;
                exGridArgb_   = bgCol.interpolatedWith (liveSel, 0.22f).getARGB();
                exHiArgb_     = liveChart.interpolatedWith (pureWhite, 0.72f).getARGB();
                exAccentArgb_ = liveAcc2.getARGB(); // lime diffraction glint
                exShadowArgb_ = bgCol.darker (0.45f).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, grooveLo, discMid, laserHi);
                bakeRamp (waterfallAltLut_, bgCol, discIr.darker (0.25f), discIr.interpolatedWith (liveAcc2, 0.45f), pureWhite);
                break;
            }
            case 10: // Midnight VCD: royal-blue VCR backdrop + yellow-gold / emerald VHS chroma bleed
            {
                const auto vcdBg   = bgCol;
                const auto vcdGrn  = liveSel;   // #47ff91 emerald
                const auto vcdYel  = liveChart; // #fff23c OSD yellow
                const auto vcdHot  = pureWhite;
                exGridArgb_   = bgCol.interpolatedWith (vcdGrn, 0.18f).getARGB();
                exHiArgb_     = vcdYel.interpolatedWith (pureWhite, 0.65f).getARGB();
                exAccentArgb_ = vcdGrn.getARGB();
                exShadowArgb_ = bgCol.darker (0.45f).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, vcdBg, vcdBg.interpolatedWith (vcdGrn, 0.55f), vcdYel, vcdHot);
                bakeRamp (waterfallAltLut_, vcdBg, vcdGrn.darker (0.3f), vcdGrn, vcdYel);
                break;
            }
            case 11: // Dolphin Deck: bioluminescent aqua caustics + seafoam crests + coral sparks
            {
                const auto abyss  = bgCol;
                const auto pelagic = bgCol.interpolatedWith (liveChart, 0.35f);
                const auto aqua   = liveChart;
                const auto foam   = pureWhite;
                exGridArgb_   = bgCol.interpolatedWith (aqua, 0.26f).getARGB();
                exHiArgb_     = aqua.interpolatedWith (pureWhite, 0.75f).getARGB();
                exAccentArgb_ = liveAcc2.getARGB(); // coral bioluminescence
                exShadowArgb_ = juce::Colour (0xff03070e).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, abyss, pelagic, aqua, foam);
                bakeRamp (waterfallAltLut_, abyss, liveAcc2.darker (0.4f), liveAcc2, foam);
                break;
            }
            case 12: // Shibuya Purikura: cream paper + strawberry-berry candy bands + mint lace & glitter
            {
                const auto blush  = bgCol.interpolatedWith (liveSel, 0.30f);
                const auto berry  = liveSel;
                const auto deepPk = liveChart.interpolatedWith (liveInk, 0.18f);
                exGridArgb_   = bgCol.interpolatedWith (liveSel, 0.16f).getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exAccentArgb_ = liveAcc2.getARGB(); // pastel mint trim
                exShadowArgb_ = liveInk.getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, bgCol, blush, berry, deepPk);
                bakeRamp (waterfallAltLut_, bgCol, liveAcc2.interpolatedWith (bgCol, 0.5f), liveAcc2, pureWhite);
                break;
            }
            case 13: // B1 Rave: acid-lime flyer stock + jet-black brutalist halftone + hyper-orange peaks
            {
                const auto stock  = bgCol;
                const auto midInk = bgCol.interpolatedWith (liveInk, 0.55f);
                const auto jetInk = customizeMainLut ? liveInk : juce::Colour (waterfallLut_[200]);
                const auto orange = customizeMainLut ? liveAcc2 : juce::Colour (waterfallLut_[250]);
                exGridArgb_   = bgCol.interpolatedWith (jetInk, 0.18f).getARGB();
                exHiArgb_     = stock.getARGB();
                exShadowArgb_ = jetInk.getARGB();
                exAccentArgb_ = orange.getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, stock, midInk, jetInk, orange);
                bakeRamp (waterfallAltLut_, stock, orange.interpolatedWith (stock, 0.45f), orange, orange.darker (0.15f));
                break;
            }
            case 14: // Flip Phone: sage-green dot-matrix LCD with 4 authentic monochrome ink levels
            {
                const auto lcdGap  = bgCol;
                const auto lcdInk  = customizeMainLut ? liveInk : juce::Colour (waterfallLut_[225]);
                const auto lcdOff  = bgCol.interpolatedWith (lcdInk, 0.09f);
                const auto lcdMid  = bgCol.interpolatedWith (lcdInk, 0.48f);
                exBgArgb_     = lcdGap.getARGB();
                exGridArgb_   = lcdOff.getARGB();
                exMidArgb_    = lcdMid.getARGB();
                exHiArgb_     = lcdGap.brighter (0.08f).getARGB();
                exShadowArgb_ = lcdInk.getARGB();
                exAccentArgb_ = lcdInk.getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, lcdGap, lcdOff.interpolatedWith (lcdMid, 0.5f), lcdMid, lcdInk);
                bakeRamp (waterfallAltLut_, lcdGap, lcdMid, lcdInk, lcdInk);
                break;
            }
            case 15: // Air Pop: bright mint-aqua sky + glossy 3D candy bubbles + bubblegum pink bounce
            {
                const auto sky    = bgCol;
                const auto mint   = liveAcc2;
                const auto teal   = liveChart;
                const auto candy  = liveSel;
                exGridArgb_   = bgCol.interpolatedWith (mint, 0.16f).getARGB();
                exHiArgb_     = pureWhite.getARGB();
                exAccentArgb_ = candy.getARGB();
                exShadowArgb_ = teal.darker (0.28f).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, sky, mint.interpolatedWith (sky, 0.35f), teal, candy);
                bakeRamp (waterfallAltLut_, sky, candy.interpolatedWith (sky, 0.45f), candy, pureWhite);
                break;
            }
            case 16: // Mini DV: camcorder EVF matte + cyan-to-amber thermal + 45-deg overexposure zebra
            {
                const auto evfBg  = bgCol;
                const auto slate  = bgCol.interpolatedWith (liveChart, 0.36f);
                const auto cyan   = liveChart;
                const auto amber  = liveSel;
                exGridArgb_   = bgCol.interpolatedWith (cyan, 0.14f).getARGB();
                exHiArgb_     = juce::Colour (0xfff6fbff).getARGB();
                exAccentArgb_ = amber.getARGB();
                exShadowArgb_ = juce::Colour (0xff070b0e).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, evfBg, slate, cyan, amber);
                bakeRamp (waterfallAltLut_, evfBg, amber.darker (0.35f), amber, pureWhite);
                break;
            }
            case 17: // Redline 02: carbon-fiber dash + JDM tachometer gold -> blistering redline crimson
            {
                const auto carbon = bgCol;
                const auto bronze = bgCol.interpolatedWith (liveChart, 0.36f);
                const auto gold   = liveChart;
                const auto red    = liveSel;
                exGridArgb_   = bgCol.interpolatedWith (pureWhite, 0.07f).getARGB();
                exHiArgb_     = gold.interpolatedWith (pureWhite, 0.72f).getARGB();
                exAccentArgb_ = red.getARGB();
                exShadowArgb_ = juce::Colour (0xff0c0b10).getARGB();
                if (customizeMainLut)
                    bakeRamp (waterfallLut_, carbon, bronze, gold, red);
                bakeRamp (waterfallAltLut_, carbon, red.darker (0.3f), red, pureWhite);
                break;
            }
            default: break;
        }
    }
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

// Flip each channel at rasterization, preserving its slot, history, tilt and smoothing state.
int SpectrogramModule::displayRow (int r) const noexcept
{
    if (! reverseFreq) return r;
    int lo, hi;
    rowChannelBand (r, lo, hi);
    return lo + hi - r;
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

int SpectrogramModule::freqOppositeRow (int r) const noexcept
{
    if (rows <= 1)
        return 0;

    if (channelView == ChannelView::Mono || rows < 4)
        return juce::jmin (rows - 1, r + 1);

    const int half = rows / 2;
    if (r < half)
        return juce::jmin (half - 1, r + 1);

    if (channelView == ChannelView::LrMirror)
        return juce::jmax (half, r - 1);

    return juce::jmin (rows - 1, r + 1);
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

// Separable 2D binomial kernel [0.25, 0.50, 0.25]_freq x [0.25, 0.50, 0.25]_time.
// Exact zero frequency response at 2-frame alternating Nyquist strobe while preserving smooth slopes.
float SpectrogramModule::sampleRingElevation2D (int r, int c, int oldestCol, int newestCol) const noexcept
{
    if (! usesTerrain())
        return rawDbToElevation (at (r, c), r);

    const int cOld = (c == oldestCol) ? c : ((c - 1 + cols) % cols);
    const int cNew = (c == newestCol) ? c : ((c + 1) % cols);
    return 0.25f * sampleRingElevation (r, cOld)
         + 0.50f * sampleRingElevation (r, c)
         + 0.25f * sampleRingElevation (r, cNew);
}

// 18-theme signature structural, material, quantization, and audio-coupled spectrogram shader.
// Runs identically in GL texture and CPU fallback paths with zero per-pixel heap allocations.
juce::uint32 SpectrogramModule::shadeWaterfall (float h, float dHdt, float dHdf,
                                                int x, int y, juce::uint8 transient,
                                                const CellShadeContext& ctx) const noexcept
{
    const float       hEff    = ctx.hasStyleCell ? ctx.hStyle    : h;
    const float       dHdtEff = ctx.hasStyleCell ? ctx.dHdtStyle : dHdt;
    const float       dHdfEff = ctx.hasStyleCell ? ctx.dHdfStyle : dHdf;
    const juce::uint8 trEff   = ctx.hasStyleCell ? ctx.trStyle   : transient;

    const float uEffF = juce::jlimit (0.0f, 255.0f, hEff * 255.0f);
    const int   u     = (int) (uEffF + 0.5f);

    // Chroma-key / transparent backdrop: keep silent pixels strictly keyed
    if (exChromaKey_ && u < 6)
        return topoBgArgb_;

    // Flip Phone (style 14) is a stationary 4x4 monochrome STN LCD panel whose unlit ghost cells
    // transition continuously into all 4 ink contrast tiers with zero hard threshold cliff.
    if (waterfallStyle_ == 14)
    {
        const int bx = x & 3, by = y & 3;
        if (bx == 3 || by == 3)
            return exChromaKey_ ? topoBgArgb_ : exBgArgb_;

        const float inkW = 23.0f
                         + 45.0f * smoothstep01 (10.0f,  30.0f, uEffF)
                         + 64.0f * smoothstep01 (46.0f,  74.0f, uEffF)
                         + 64.0f * smoothstep01 (104.0f, 134.0f, uEffF)
                         + 60.0f * smoothstep01 (164.0f, 194.0f, uEffF);
        juce::uint32 col = blendArgbFast (exBgArgb_, exShadowArgb_, (int) (inkW + 0.5f));
        if (bx == 2 || by == 2)
        {
            const float edgeSoft = smoothstep01 (38.0f, 82.0f, uEffF);
            if (edgeSoft > 0.01f)
                col = blendArgbFast (col, exBgArgb_, (int) (edgeSoft * 32.0f + 0.5f));
        }
        if (exChromaKey_)
        {
            const float actKey = smoothstep01 (6.0f, 24.0f, uEffF);
            if (actKey < 0.999f)
                col = blendArgbFast (topoBgArgb_, col, (int) (actKey * 256.0f + 0.5f));
        }
        return col;
    }

    auto computeSilentBed = [&] () noexcept -> juce::uint32
    {
        if (exChromaKey_)
            return topoBgArgb_;

        switch (waterfallStyle_)
        {
            case 0: // Pixel Classic: stationary 8x8 arcade dot matrix on dark CRT void
                return (((x & 7) == 0) && ((y & 7) == 0))
                    ? blendArgbFast (exBgArgb_, exGridArgb_, 135)
                    : exBgArgb_;

            case 1: // Classic Desktop: stationary 12x12 Win95 recessed graph-paper grid
                return (((x % 12) == 0) || ((y % 12) == 0))
                    ? exGridArgb_
                    : exBgArgb_;

            case 2: // Luna Desktop: airy XP sky with soft horizontal glossy gel bands
            {
                const int band = (y & 15) < 2 ? 42 : (((y >> 4) & 1) ? 16 : 0);
                return band > 0 ? blendArgbFast (exBgArgb_, exGridArgb_, band) : exBgArgb_;
            }

            case 3: // Mirror Silver: anisotropic horizontal brushed-aluminum micro-grain (y-only -> zero flicker)
            {
                const int grain = ((y * 37) ^ (y >> 1)) & 7;
                return (grain >= 5) ? blendArgbFast (exBgArgb_, exHiArgb_, 48)
                     : (grain <= 1) ? blendArgbFast (exBgArgb_, exGridArgb_, 64)
                                    : exBgArgb_;
            }

            case 4: // Liquid Mercury: deep obsidian metallic pool with subtle vertical horizon sheen
            {
                const int sheen = triWave16 (y >> 2) * 5;
                return sheen > 0 ? blendArgbFast (exBgArgb_, exGridArgb_, sheen) : exBgArgb_;
            }

            case 5: // Paper White: stationary warm cotton rag drafting sheet with 16x16 crosshair dots + subtle fiber
            {
                const int gx = x & 15, gy = y & 15;
                if ((gx == 0 && gy <= 1) || (gy == 0 && gx <= 1))
                    return blendArgbFast (exBgArgb_, exGridArgb_, 165);
                const int fiber = ((x * 17 + y * 31) & 7);
                return (fiber == 0) ? blendArgbFast (exBgArgb_, exGridArgb_, 22) : exBgArgb_;
            }

            case 6: // Liquid Glass: stationary diagonal prism refraction ribbons in midnight crystal
            {
                const int wave = triWave16 ((x + y * 2) >> 3);
                return (wave >= 5) ? blendArgbFast (exBgArgb_, exGridArgb_, (wave - 4) * 20) : exBgArgb_;
            }

            case 7: // Neon Cyber: stationary glowing synthwave laser scan grid + bright intersection nodes
            {
                const bool gx = (x & 15) == 0;
                const bool gy = (y & 15) == 0;
                if (gx && gy) return blendArgbFast (exBgArgb_, exAccentArgb_, 120);
                if (gx || gy) return blendArgbFast (exBgArgb_, exGridArgb_, 105);
                return exBgArgb_;
            }

            case 8: // CRT Terminal: stationary phosphor graticule dots + faint scanline glass dark
            {
                const bool tick = (((x & 15) == 0) && ((y & 7) == 0)) || (((y & 15) == 0) && ((x & 7) == 0));
                if (tick) return blendArgbFast (exBgArgb_, exGridArgb_, 150);
                return (y & 1) ? scaleRgbArgbFast (exBgArgb_, 208) : exBgArgb_;
            }

            case 9: // Blueberry MD: stationary fine horizontal optical disc tracks + index grooves
            {
                if ((y & 15) == 0) return blendArgbFast (exBgArgb_, exGridArgb_, 115);
                return (y & 1) ? scaleRgbArgbFast (exBgArgb_, 222)
                               : blendArgbFast (exBgArgb_, exGridArgb_, 38);
            }

            case 10: // Midnight VCD: iconic cobalt VCR blue screen + subtle interlaced scanlines
                return (y & 1) ? scaleRgbArgbFast (exBgArgb_, 234) : exBgArgb_;

            case 11: // Dolphin Deck: stationary underwater diamond caustic lattice on abyssal ocean floor
            {
                const int ca = std::abs (((x + y) & 15) - 8);
                const int cb = std::abs (((x - y + 6) & 15) - 8);
                const int web = juce::jmax (0, 6 - juce::jmin (ca, cb) * 2);
                return web > 0 ? blendArgbFast (exBgArgb_, exGridArgb_, web * 18) : exBgArgb_;
            }

            case 12: // Shibuya Purikura: stationary warm cream photo paper with dainty pastel polka dots
            {
                const int gx = x & 15, gy = y & 15;
                if (gx == 4 && gy == 4)   return blendArgbFast (exBgArgb_, exGridArgb_, 140);
                if (gx == 12 && gy == 12) return blendArgbFast (exBgArgb_, exAccentArgb_, 48);
                return exBgArgb_;
            }

            case 13: // B1 Rave: stationary acid-lime flyer stock with brutalist crop-grid micro-marks
            {
                const int gx = x % 24, gy = y % 24;
                if ((gx == 0 && gy <= 2) || (gy == 0 && gx <= 2))
                    return blendArgbFast (exBgArgb_, exShadowArgb_, 92);
                return exBgArgb_;
            }

            case 15: // Air Pop: stationary airy ice-mint sky with faint soft bubble-grid sparkle points
            {
                const int gx = x % 18, gy = y % 18;
                if (gx == 9 && gy == 9) return blendArgbFast (exBgArgb_, exHiArgb_, 160);
                if (gx == 0 && gy == 0) return blendArgbFast (exBgArgb_, exGridArgb_, 60);
                return exBgArgb_;
            }

            case 16: // Mini DV: matte camcorder EVF scan bed with subtle interlaced field lines
                return (y & 1) ? scaleRgbArgbFast (exBgArgb_, 236) : exBgArgb_;

            case 17: // Redline 02: stationary dark woven carbon-fiber cockpit dash texture
            {
                const int weaveA = (x + y) & 3;
                const int weaveB = (x - y) & 3;
                if (weaveA == 0) return exGridArgb_;
                if (weaveB == 0) return exShadowArgb_;
                return exBgArgb_;
            }

            default:
                return waterfallLut_[(size_t) u];
        }
    };

    if (u < 6)
        return computeSilentBed();

    const int edge    = juce::jlimit (-128, 128, (int) (dHdfEff * 520.0f));
    const int top     = juce::jmax (0, edge);
    const int bottom  = juce::jmax (0, -edge);
    const int attack  = juce::jlimit (0, 128, (int) (dHdtEff * 520.0f));
    const int release = juce::jlimit (0, 128, (int) (-dHdtEff * 420.0f));
    const int pulse   = ((int) trEff * u) >> 8;

    juce::uint32 col = waterfallLut_[(size_t) u];
    float bedFadeHi = 24.0f;

    // ---- Active Signal Material & Structural Shaders (u >= 6) ----
    switch (waterfallStyle_)
    {
        case 0: // Pixel Classic: stationary 4x4 arcade pixel blocks + block-coherent Bayer + attack sparks
        {
            const int bx = x & 3, by = y & 3;
            const int bayerCell = (int) kBayer4x4[(y >> 2) & 3][(x >> 2) & 3];
            const float sStep = juce::jlimit (0.0f, 6.0f, (uEffF * 6.0f + (float) bayerCell * 6.0f) * (1.0f / 255.0f));
            const float fl = std::floor (sStep);
            const float smoothStep = fl + smoothstep01 (0.55f, 1.0f, sStep - fl);
            const int lutI = juce::jlimit (18, 255, (int) (smoothStep * 42.0f + 0.5f));
            col = waterfallLut_[(size_t) lutI];
            if (bx == 3 || by == 3)
                col = blendArgbFast (col, exShadowArgb_, 115);
            else if (bx == 0 && by == 0)
            {
                const float hiAmt = smoothstep01 (72.0f, 196.0f, uEffF + (float) top);
                if (hiAmt > 0.01f)
                    col = blendArgbFast (col, exHiArgb_, (int) (hiAmt * 185.0f + 0.5f));
            }
            const float atkAmt = smoothstep01 (12.0f, 52.0f, (float) attack) * smoothstep01 (38.0f, 84.0f, uEffF);
            if (atkAmt > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (atkAmt * 165.0f + 0.5f));
            bedFadeHi = 28.0f;
            break;
        }

        case 1: // Classic Desktop: stationary Win95 6x6 3D embossed bevel heat tiles (zero strobing)
        {
            const int bx = x % 6, by = y % 6;
            const float sStep = juce::jlimit (0.0f, 5.0f, hEff * 5.0f);
            const float fl = std::floor (sStep);
            const float smoothStep = fl + smoothstep01 (0.55f, 1.0f, sStep - fl);
            const int lutI = juce::jlimit (32, 255, (int) (26.0f + smoothStep * 45.8f + 0.5f));
            col = waterfallLut_[(size_t) lutI];
            if (by == 0 || bx == 0)
                col = blendArgbFast (col, exHiArgb_, 192);
            else if (by == 5 || bx == 5)
                col = blendArgbFast (col, exShadowArgb_, 152);
            else if (bx == 1 || by == 1)
            {
                const float innerHi = smoothstep01 (145.0f, 200.0f, uEffF);
                if (innerHi > 0.01f)
                    col = blendArgbFast (col, exAccentArgb_, (int) (innerHi * 95.0f + 0.5f));
            }
            if (bx >= 1 && bx <= 4 && by >= 1 && by <= 4)
            {
                const float atkHi = smoothstep01 (14.0f, 56.0f, (float) attack);
                if (atkHi > 0.01f)
                    col = blendArgbFast (col, exHiArgb_, (int) (atkHi * 105.0f + 0.5f));
            }
            bedFadeHi = 34.0f;
            break;
        }

        case 2: // Luna Desktop: glossy XP aqua gel tubes with overhead sky-white sheen + emerald meniscus
        {
            const int by = y & 7;
            const int boosted = juce::jlimit (0, 255, u + (u * (255 - u)) / 520);
            col = waterfallLut_[(size_t) boosted];
            if (by <= 1)
                col = blendArgbFast (col, exHiArgb_, juce::jmin (205, 88 + (u >> 1) + top));
            else if (by == 2)
                col = blendArgbFast (col, exHiArgb_, juce::jmin (96, 28 + (u >> 2)));
            else if (by >= 6)
                col = blendArgbFast (col, exAccentArgb_, juce::jmin (128, 42 + (u >> 2) + bottom));
            const float topRim = smoothstep01 (4.0f, 44.0f, (float) top);
            if (topRim > 0.01f)
                col = blendArgbFast (col, exHiArgb_, (int) (topRim * (float) juce::jmin (150, 90 + attack) + 0.5f));
            break;
        }

        case 3: // Mirror Silver: anisotropic brushed chrome ridges + dual specular highlight lobes
        {
            const int grain = (((y * 37) ^ (y >> 1)) & 7) - 3; // -3..+4 horizontal brush streak
            const int v = juce::jlimit (8, 255, u + (edge >> 1) + grain * 5);
            col = waterfallLut_[(size_t) v];
            const int specA = juce::jmax (0, 148 - 4 * std::abs (u - 165));
            const int specB = juce::jmax (0, 185 - 4 * std::abs (u - 232));
            if (specA + specB + top > 0)
                col = blendArgbFast (col, exHiArgb_, juce::jmin (228, specA + specB + top));
            const float botRim = smoothstep01 (4.0f, 44.0f, (float) bottom);
            if (botRim > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (botRim * (float) juce::jmin (135, 96 + (u >> 3)) + 0.5f));
            break;
        }

        case 4: // Liquid Mercury: molten liquid-metal environment-mapped ripples + acid-lime transient rim
        {
            const int ripple = (triWave16 ((u * 3) >> 4) - 3) * 11;
            const int v = juce::jlimit (8, 255, u + ripple + ((top - bottom) >> 1));
            col = waterfallLut_[(size_t) v];
            const int skyGlint = juce::jmax (0, 168 - 4 * std::abs (u - 196)) + bottom;
            if (skyGlint > 0)
                col = blendArgbFast (col, exHiArgb_, juce::jmin (224, skyGlint));
            const float limeGate = smoothstep01 (24.0f, 56.0f, uEffF);
            const int limeRim = juce::jmax (0, 96 - 4 * std::abs (u - 118)) + top + attack + pulse;
            if (limeRim > 8 && limeGate > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, juce::jmin (185, (int) ((float) limeRim * limeGate)));
            break;
        }

        case 5: // Paper White: architectural stepped ink washes + crisp drafting contour lines + vermilion peaks
        {
            const float s = (float) u * (5.0f / 255.0f);
            const float fl = std::floor (s);
            const float fr = s - fl;
            const float smoothS = fl + smoothstep01 (0.80f, 1.0f, fr);
            const int washIdx = juce::jlimit (12, 236, (int) (smoothS * 47.0f + 0.5f));
            col = waterfallLut_[(size_t) washIdx];

            const float distStep = std::abs (s - std::floor (s + 0.5f));
            const float grad = std::hypot (dHdtEff, dHdfEff) * 5.0f;
            if (grad > 0.03f && s >= 0.45f)
            {
                const float pxD = distStep / juce::jmax (0.14f, grad);
                const float lineCov = (1.0f - smoothstep01 (0.28f, 0.85f, pxD)) * smoothstep01 (0.03f, 0.10f, grad);
                if (lineCov > 0.01f)
                    col = blendArgbFast (col, exShadowArgb_, (int) (lineCov * 215.0f));
            }
            const float verm = smoothstep01 (168.0f, 224.0f, uEffF + (float) attack);
            if (verm > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (verm * 220.0f));
            break;
        }

        case 6: // Liquid Glass: hollow translucent crystal + rose upper refraction & aqua lower caustics
        {
            const int hollow = juce::jlimit (8, 255, u - (u * (255 - u)) / 420);
            col = waterfallLut_[(size_t) hollow];
            const int causticWave = triWave16 ((x + y * 2) >> 2);
            const float caustGate = smoothstep01 (28.0f, 68.0f, uEffF);
            if (causticWave >= 5 && caustGate > 0.01f)
                col = blendArgbFast (col, waterfallAltLut_[(size_t) u],
                                     (int) ((float) ((causticWave - 4) * 32) * caustGate));
            const float hiPrism = smoothstep01 (4.0f, 52.0f, (float) (top * 2 + attack + juce::jmax (0, (u - 190) * 2)));
            if (hiPrism > 0.01f)
                col = blendArgbFast (col, exHiArgb_, (int) (hiPrism * 224.0f + 0.5f));
            const float loPrism = smoothstep01 (4.0f, 52.0f, (float) (bottom * 2 + release));
            if (loPrism > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (loPrism * 206.0f + 0.5f));
            break;
        }

        case 7: // Neon Cyber: laser scan grid underneath + incandescent white-hot neon tube core
        {
            const int boosted = juce::jlimit (8, 255, u + (u * (255 - u)) / 640);
            col = waterfallLut_[(size_t) boosted];
            if ((y & 3) == 0)
            {
                const float scanFade = 1.0f - smoothstep01 (145.0f, 195.0f, uEffF);
                if (scanFade > 0.01f)
                    col = blendArgbFast (col, exAccentArgb_, (int) ((float) juce::jmin (96, 26 + (u >> 2)) * scanFade));
            }
            const float botGlow = smoothstep01 (4.0f, 44.0f, (float) bottom);
            if (botGlow > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (botGlow * (float) juce::jmin (185, 130 + (u >> 3)) + 0.5f));
            const int hotCore = juce::jmax (0, (u - 146) * 3) + top + (attack >> 1);
            if (hotCore > 0)
                col = blendArgbFast (col, exHiArgb_, juce::jmin (240, hotCore));
            break;
        }

        case 8: // CRT Terminal: strong phosphor scanlines + stationary aperture grille + beam bloom
        {
            const int persist = juce::jlimit (8, 255, u + (release * 2) / 3 + (attack >> 1));
            col = waterfallLut_[(size_t) persist];
            if ((y & 1) == 1)
            {
                const int bloom = juce::jlimit (0, 108, juce::jmax (0, (u - 145) * 108 / 110));
                col = scaleRgbArgbFast (col, 146 + bloom);
            }
            else if ((x % 3) == 0)
            {
                const float triadAmt = smoothstep01 (36.0f, 96.0f, uEffF);
                if (triadAmt > 0.01f)
                    col = blendArgbFast (col, exHiArgb_, (int) (triadAmt * (float) juce::jmin (72, u >> 2)));
            }
            const int beamHot = attack + juce::jmax (0, (u - 172) * 2) + (top >> 1);
            if (beamHot > 0)
                col = blendArgbFast (col, exHiArgb_, juce::jmin (225, beamHot));
            break;
        }

        case 9: // Blueberry MD: iridescent optical disc grooves + stationary pit specular glints
        {
            const int trackDelta = (y & 1) ? -(u / 5) : (u / 8);
            const int v = juce::jlimit (8, 255, u + trackDelta);
            const int iridPhase = triWave16 (((y >> 2) + (u >> 4) + (edge >> 4)));
            const int iridMix   = juce::jlimit (0, 210, iridPhase * 28);
            col = blendArgbFast (waterfallLut_[(size_t) v], waterfallAltLut_[(size_t) v], iridMix);
            if ((y & 1) == 0 && ((x + (y & 2)) & 7) == 0)
            {
                const float pitAmt = smoothstep01 (48.0f, 96.0f, uEffF);
                if (pitAmt > 0.01f)
                    col = blendArgbFast (col, exHiArgb_, (int) (pitAmt * (float) juce::jmin (145, u >> 1)));
            }
            const float glintAmt = smoothstep01 (6.0f, 48.0f, (float) (attack + pulse));
            if (glintAmt > 0.01f)
                col = blendArgbFast (col, exHiArgb_, (int) (glintAmt * 210.0f + 0.5f));
            break;
        }

        case 10: // Midnight VCD: cobalt VCR screen + horizontal VHS emerald/yellow chroma bleed
        {
            const int v = juce::jlimit (8, 255, u + (bottom >> 1));
            col = waterfallLut_[(size_t) v];
            const float relBleed = smoothstep01 (4.0f, 46.0f, (float) release);
            if (relBleed > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (relBleed * 205.0f + 0.5f));
            const float atkBleed = smoothstep01 (4.0f, 46.0f, (float) (attack + top));
            if (atkBleed > 0.01f)
                col = blendArgbFast (col, exHiArgb_, (int) (atkBleed * 220.0f + 0.5f));
            if ((y & 1) == 1)
                col = scaleRgbArgbFast (col, 216);
            break;
        }

        case 11: // Dolphin Deck: bioluminescent stationary aqua caustics + seafoam crests + coral sparks
        {
            const int ca = std::abs (((x + y) & 15) - 8);
            const int cb = std::abs (((x - y + 6) & 15) - 8);
            const int caustic = juce::jmax (0, 7 - juce::jmin (ca, cb) * 2);
            const int v = juce::jlimit (8, 255, u + caustic * 7 + (edge >> 1));
            col = waterfallLut_[(size_t) v];
            const float foamAmt = smoothstep01 (6.0f, 84.0f, (float) (top * 2 + juce::jmax (0, (u - 164) * 2) + caustic * 12));
            if (foamAmt > 0.01f)
                col = blendArgbFast (col, exHiArgb_, (int) (foamAmt * 228.0f + 0.5f));
            const float coralAmt = smoothstep01 (20.0f, 84.0f, (float) (pulse + attack + (bottom >> 1)))
                                 * smoothstep01 (40.0f, 80.0f, uEffF);
            if (coralAmt > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (coralAmt * 195.0f + 0.5f));
            break;
        }

        case 12: // Shibuya Purikura: stationary candy gingham + smooth mint lace trim + smooth pixel glitter diamonds
        {
            const int v = juce::jlimit (12, 255, u);
            col = waterfallLut_[(size_t) v];
            if (((x + y) & 7) < 2)
            {
                const float stripeFade = 1.0f - smoothstep01 (155.0f, 200.0f, uEffF);
                if (stripeFade > 0.01f)
                    col = blendArgbFast (col, exHiArgb_, (int) (64.0f * stripeFade));
            }
            const float topLace = smoothstep01 (4.0f, 44.0f, (float) top);
            if (topLace > 0.01f)
                col = blendArgbFast (col, exHiArgb_, (int) (topLace * 224.0f + 0.5f));
            const float botLace = smoothstep01 (4.0f, 44.0f, (float) bottom);
            if (botLace > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (botLace * 204.0f + 0.5f));
            const float glitAmt = smoothstep01 (122.0f, 182.0f, uEffF);
            if (glitAmt > 0.01f)
            {
                const int gx = x & 7, gy = y & 7;
                const bool diamond = (gx == 3 && gy >= 2 && gy <= 4) || (gy == 3 && gx >= 2 && gx <= 4);
                if (diamond)
                    col = blendArgbFast (col, exHiArgb_, (int) (glitAmt * 225.0f + 0.5f));
            }
            break;
        }

        case 13: // B1 Rave: stationary 4x4 clustered circular halftone screen + smooth hyper-orange overprint
        {
            const float dotPos  = (float) kHalftone4x4[y & 3][x & 3] + 0.5f;
            const float inkCovF = juce::jlimit (0.0f, 17.5f, hEff * 18.0f);
            const float dotCov  = smoothstep01 (dotPos - 1.65f, dotPos + 1.65f, inkCovF);
            col = blendArgbFast (exBgArgb_, exShadowArgb_, (int) (dotCov * 256.0f + 0.5f));

            const float orangeAmt = smoothstep01 (150.0f, 208.0f,
                                                  uEffF + (float) attack * 0.50f + (float) pulse * 0.30f);
            if (orangeAmt > 0.01f)
            {
                const float orangeDot = smoothstep01 (dotPos - 1.65f, dotPos + 1.65f,
                                                      juce::jmax (0.0f, inkCovF - 2.0f));
                const juce::uint32 hiOrange = blendArgbFast (blendArgbFast (exBgArgb_, exAccentArgb_, 170),
                                                             exAccentArgb_,
                                                             (int) (orangeDot * 256.0f + 0.5f));
                col = blendArgbFast (col, hiOrange, (int) (orangeAmt * 256.0f + 0.5f));
            }
            bedFadeHi = 28.0f;
            break;
        }

        case 15: // Air Pop: stationary glossy 3D 6x6 inflated candy bubbles with smooth inflation
        {
            const int bx = x % 6, by = y % 6;
            const int cellH = (int) kBubble6x6[by][bx];
            const juce::uint32 haloCol = blendArgbFast (exBgArgb_, waterfallLut_[(size_t) (u >> 1)],
                                                        juce::jmin (110, u >> 1));
            if (cellH == 0)
            {
                col = haloCol;
            }
            else
            {
                juce::uint32 bubbleCol;
                if (cellH == 9)
                {
                    bubbleCol = blendArgbFast (waterfallLut_[(size_t) u], exHiArgb_, juce::jmin (242, 145 + (u >> 1)));
                }
                else
                {
                    bubbleCol = waterfallLut_[(size_t) juce::jlimit (36, 255, u + cellH * 14)];
                    const float pinkAmt = (by >= 4 ? 0.42f : 0.0f) + 0.58f * smoothstep01 (132.0f, 196.0f, uEffF);
                    if (pinkAmt > 0.01f)
                        bubbleCol = blendArgbFast (bubbleCol, exAccentArgb_,
                                                   (int) (juce::jmin (1.0f, pinkAmt) * 175.0f + 0.5f));
                }
                const float heightVal = (cellH == 9) ? 4.2f : (float) cellH;
                const float minNeeded = 3.45f - 2.95f * hEff;
                const float domeCov   = smoothstep01 (minNeeded - 0.55f, minNeeded + 0.55f, heightVal);
                col = blendArgbFast (haloCol, bubbleCol, (int) (domeCov * 256.0f + 0.5f));
            }
            bedFadeHi = 30.0f;
            break;
        }

        case 16: // Mini DV: camcorder EVF thermal + stationary smooth 45-deg overexposure zebra hatching
        {
            const int v = juce::jlimit (8, 255, u + ((attack - release) >> 2));
            col = waterfallLut_[(size_t) v];
            const float zebraAmt = smoothstep01 (144.0f, 184.0f, uEffF + (float) (attack >> 1));
            if (zebraAmt > 0.01f)
            {
                const bool stripe = (((x + y) & 7) < 3);
                const juce::uint32 zCol = stripe ? exHiArgb_ : exShadowArgb_;
                col = blendArgbFast (col, zCol, (int) (zebraAmt * (stripe ? 215.0f : 145.0f)));
            }
            const float atkAmt = smoothstep01 (10.0f, 56.0f, (float) attack);
            if (atkAmt > 0.01f)
                col = blendArgbFast (col, exAccentArgb_, (int) (atkAmt * 145.0f + 0.5f));
            if ((y & 1) == 1)
                col = scaleRgbArgbFast (col, 224);
            break;
        }

        case 17: // Redline 02: stationary JDM segmented 8x4 RPM LED bars + smooth redline crimson peak flash
        {
            const bool hGap = ((y & 3) == 3);
            const bool sGap = (((x + (y >> 1)) & 7) == 7);
            if (hGap || sGap)
            {
                col = blendArgbFast (exShadowArgb_, waterfallLut_[(size_t) (u >> 2)], 48);
            }
            else
            {
                const int v = juce::jlimit (8, 255, u + (attack >> 2));
                col = waterfallLut_[(size_t) v];
                const float redAmt = smoothstep01 (132.0f, 186.0f, uEffF + (float) attack * 0.45f);
                if (redAmt > 0.01f)
                    col = blendArgbFast (col, exAccentArgb_, (int) (redAmt * 220.0f + 0.5f));
                const float shiftAmt = smoothstep01 (184.0f, 226.0f, uEffF + (float) attack * 0.75f);
                if (shiftAmt > 0.01f)
                    col = blendArgbFast (col, exHiArgb_, (int) (shiftAmt * 205.0f + 0.5f));
            }
            bedFadeHi = 28.0f;
            break;
        }

        default:
            col = waterfallLut_[(size_t) u];
            break;
    }

    const float act = smoothstep01 (6.0f, bedFadeHi, uEffF);
    if (act < 0.999f)
        col = blendArgbFast (computeSilentBed(), col, (int) (act * 256.0f + 0.5f));
    return col;
}

juce::uint32 SpectrogramModule::shadeSpectrogramCell (int r,
                                                      float h,
                                                      float dHdtScreen,
                                                      float dHdtAcoustic,
                                                      float dHdf,
                                                      int ditherX,
                                                      int ditherY,
                                                      juce::uint8 transient255,
                                                      juce::uint8 beatMeta,
                                                      const CellShadeContext& ctx) const noexcept
{
    juce::uint32 argb = topoBgArgb_;

    if (! usesTerrain())
    {
        const int idx = juce::jlimit (0, 255, (int) (juce::jlimit (0.0f, 1.0f, h) * 255.0f + 0.5f));
        argb = waterfallStyle_ >= 0
            ? shadeWaterfall (h, dHdtAcoustic, dHdf, ditherX, ditherY, transient255, ctx)
            : paletteLut_[(size_t) idx];
    }
    else
    {
        // ---- Flicker-free gradient-normalized sub-pixel anti-aliased iso-contours ----
        const int   nLvls   = juce::jlimit (2, 8, contourLevels);
        const float step    = 0.96f / (float) (nLvls + 1);
        const float invStep = 1.0f / step;

        const float s        = juce::jmax (0.0f, h * invStep);
        const int   nearestK = juce::jlimit (1, nLvls, (int) std::floor (s + 0.5f));
        const float signedD  = s - (float) nearestK; // symmetric [-0.5, +0.5] across contour boundary k
        const float distTier = std::abs (signedD);

        // Screen-space gradient in tier units per pixel -> uniform contour width across Fisheye & Linear
        const float gradT   = std::abs (dHdtScreen) * invStep;
        const float gradF   = std::abs (dHdf)       * invStep;
        const float rawGrad = std::hypot (gradT, gradF);

        // Gate suppresses noise puddles on flat plateaus hovering near k*step
        const float slopeGate = smoothstep01 (0.016f, 0.075f, rawGrad);
        const float effGrad   = juce::jmax (0.14f, rawGrad);
        const float pxDist    = distTier / effGrad;
        // Energy-conserving anti-aliasing when compressed Fisheye slopes pack >1 contour per pixel
        const float aaFade    = (rawGrad > 0.72f)
                                    ? juce::jlimit (0.18f, 1.0f, 0.72f / rawGrad)
                                    : 1.0f;
        // Compression-aware anti-aliasing & temporal-only damping on compressed Fisheye left-edge:
        // preserves crisp horizontal sustained-note contours (gradT ~= 0) while eliminating slow-scroll
        // beat-dot & compressed wavy-contour shimmer!
        const float compFactor = smoothstep01 (0.92f, 1.60f, ctx.lagCompress);
        float compAtten = 1.0f;
        if (compFactor > 0.001f && rawGrad > 1.0e-5f)
        {
            const float temporalMotion = smoothstep01 (0.018f, 0.11f, gradT);
            compAtten = 1.0f - 0.96f * compFactor * temporalMotion;
        }

        const bool  isTopoDither = (contourMode == ContourMode::TopoDither);
        float topoIsoAtten = 1.0f;
        if (isTopoDither)
        {
            // TopoDither ("双阶等高线"): keep crisp dual-tier topographic rims (outer base k=1 & peak crest k=nLvls)
            // instead of stacking 4-8 white lines across Bayer gaps. Use exact per-frame tier crossing rate
            // max(gradT, |dHdtAcoustic|*invStep) so stretched Fisheye right-side motion is damped identically to Linear!
            const bool isDualTier = (nearestK == 1 || nearestK == nLvls);
            if (! isDualTier)
                topoIsoAtten = 0.0f;
            else
            {
                const float frameTierRate = juce::jmax (gradT, std::abs (dHdtAcoustic) * invStep);
                topoIsoAtten = 1.0f - 0.94f * smoothstep01 (0.025f, 0.13f, frameTierRate);
            }
        }

        const float pxInner      = (isTopoDither ? 0.20f : 0.34f) - 0.14f * compFactor;
        const float pxOuter      = (isTopoDither ? 1.38f : 1.04f) + 0.78f * compFactor;
        const float isoCov       = slopeGate * aaFade * compAtten * topoIsoAtten
                                 * (1.0f - smoothstep01 (pxInner, pxOuter, pxDist));
        const float isoMaxAlpha  = isTopoDither ? (nearestK >= nLvls ? 148.0f : 108.0f) : 256.0f;
        const int   isoW256      = (int) (isoCov * isoMaxAlpha + 0.5f);

        // C1-continuous symmetric tier crossfade centered on every contour boundary k = 1..nLvls:
        // guarantees zero 50% color step discontinuity as elevation glides across any contour ring!
        const float halfW      = juce::jlimit (0.06f + 0.18f * compFactor, 0.48f,
                                               (0.55f + 0.38f * compFactor) * effGrad);
        const float blendHi    = smoothstep01 (-halfW, halfW, signedD);
        const int   blendHi256 = (int) (blendHi * 256.0f + 0.5f);

        if (contourMode >= ContourMode::PaperTerraces)
        {
            const int u = juce::jlimit (0, 255, (int) (255.0f * h + 0.5f));
            const int slope = juce::jlimit (-64, 64, (int) (dHdf * 310.0f));
            const int hit   = juce::jlimit (0, 48, (int) (dHdtAcoustic * 260.0f));
            const int crest = juce::jmax (0, slope);
            const int drop  = juce::jmax (0, -slope);

            // C1-continuous anti-aliased terrace elevation aligned symmetrically with iso-contour rings
            const float smoothS = juce::jlimit (0.0f, (float) nLvls,
                                                (float) (nearestK - 1) + blendHi);
            const int band = (int) (smoothS * (230.0f / (float) nLvls) + 0.5f);

            const float rimSmooth = isoCov * smoothstep01 (54.0f, 118.0f, (float) u);
            const int rim = (int) (rimSmooth * 40.0f + 0.5f);

            int value = u, glint = 0, accent = 0;
            switch (contourMode)
            {
                case ContourMode::PaperTerraces:
                    value  = (u + band * 2) / 3;
                    glint  = 2 * rim;
                    accent = rim + hit;
                    break;
                case ContourMode::NeonCoil:
                    value  = (u * 4 + band) / 6 + std::abs (slope) / 2;
                    glint  = 3 * rim + crest;
                    accent = (int) (isoCov * (float) (2 * drop + hit) + 0.5f);
                    break;
                case ContourMode::MercuryRelief:
                    value += (hit - slope) / 2;
                    glint  = drop + hit + rim;
                    accent = crest * 2 + hit;
                    break;
                case ContourMode::ZebraExposure:
                {
                    const float topZone = smoothstep01 ((float) nLvls - 0.28f, (float) nLvls + 0.12f, s);
                    const bool  stripe  = (((ditherX + ditherY) & 15) < 6);
                    const float zWeight = stripe ? topZone : 0.0f;
                    value += (hit - drop) / 2;
                    glint  = rim + hit + (int) (zWeight * 86.0f + 0.5f);
                    accent = (int) (zWeight * (float) (transient255 / 2 + hit * 2) + 0.5f);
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
        else
        {
            if (contourMode == ContourMode::ContourLines)
            {
                argb = blendArgbFast (contourTintArgb_[(size_t) (nearestK - 1)],
                                      contourTintArgb_[(size_t) nearestK],
                                      blendHi256);
            }
            else if (contourMode == ContourMode::Terraced)
            {
                argb = blendArgbFast (terraceFillArgb_[(size_t) (nearestK - 1)],
                                      terraceFillArgb_[(size_t) nearestK],
                                      blendHi256);
            }
            else // ContourMode::TopoDither: stationary 4x4 Bayer halftone screen + cell-pooled monotonic density
            {
                // Drive BOTH tier colors and Bayer dot density from cell-pooled hDither so every
                // stationary 4x4 dither cell glides as a coherent unit with zero internal boiling!
                const float       hCell      = ctx.hasDitherCell ? ctx.hDither  : h;
                const juce::uint8 trCell     = ctx.hasDitherCell ? ctx.trDither : transient255;
                const float       sCell      = juce::jmax (0.0f, hCell * invStep);
                const int         cellK      = juce::jlimit (1, nLvls, (int) std::floor (sCell + 0.5f));
                const float       cellSigned = sCell - (float) cellK;
                const float       cellBlend  = smoothstep01 (-0.34f, 0.34f, cellSigned);
                const int         cellB256   = (int) (cellBlend * 256.0f + 0.5f);

                const juce::uint32 baseCol = blendArgbFast (terraceBaseArgb_[(size_t) (cellK - 1)],
                                                            terraceBaseArgb_[(size_t) cellK],
                                                            cellB256);
                const juce::uint32 fillCol = blendArgbFast (terraceFillArgb_[(size_t) (cellK - 1)],
                                                            terraceFillArgb_[(size_t) cellK],
                                                            cellB256);

                if (baseCol == topoBgArgb_ && fillCol == topoBgArgb_)
                {
                    argb = topoBgArgb_;
                }
                else
                {
                    const int   dx4      = ditherX & 3;
                    const int   dy4      = ditherY & 3;
                    const float bayerPos = (float) kBayer4x4[dy4][dx4] + 0.5f; // 0.5 .. 15.5

                    // Single monotonic Bayer fill density across all elevation tiers with smooth dot transition:
                    // 13 of 16 dots stay razor-sharp binary while boundary dots glide instead of popping!
                    const float dotDensity = juce::jlimit (
                        0.0f, 1.0f, 0.18f + 0.82f * smoothstep01 (0.70f, (float) nLvls + 0.25f, sCell));
                    const float dotCov = smoothstep01 (bayerPos - 1.50f, bayerPos + 1.50f, dotDensity * 16.0f);
                    argb = blendArgbFast (baseCol, fillCol, (int) (dotCov * 256.0f + 0.5f));

                    // Smooth Bayer crest sparkle & transient glow on peak hills
                    const float peakT = smoothstep01 ((float) nLvls - 0.15f, (float) nLvls + 0.85f, sCell);
                    if (peakT > 0.01f)
                    {
                        const float hiDot = smoothstep01 (bayerPos - 1.50f, bayerPos + 1.50f, peakT * 14.0f);
                        if (hiDot > 0.01f)
                            argb = blendArgbFast (argb, contourHiArgb_, (int) (hiDot * 100.0f + 0.5f));
                    }
                    const float trAmt = smoothstep01 (118.0f, 232.0f, (float) trCell)
                                      * smoothstep01 (0.48f, 0.72f, hCell);
                    if (trAmt > 0.01f)
                        argb = blendArgbFast (argb, transientCrestArgb_, (int) (trAmt * 136.0f + 0.5f));
                }
            }

            // Blend theme exclusive surface texture into non-contour fill before stamping crisp AA isoline
            if (waterfallStyle_ >= 0 && (argb != topoBgArgb_ || ! exChromaKey_))
            {
                const auto surface = shadeWaterfall (h, dHdtAcoustic, dHdf, ditherX, ditherY, transient255, ctx);
                const int mixW = (argb == topoBgArgb_)
                                     ? 72
                                     : (contourMode == ContourMode::ContourLines ? 58 : 112);
                argb = blendArgbFast (argb, surface, mixW);
            }

            // Stamp smooth anti-aliased iso-contour line on top (zero 2-state flicker!)
            if (isoW256 > 0)
            {
                juce::uint32 isoCol = (nearestK >= 2) ? contourHiArgb_ : contourLoArgb_;
                if (isTopoDither)
                    isoCol = blendArgbFast (terraceFillArgb_[(size_t) nearestK], isoCol,
                                            (nearestK >= nLvls) ? 140 : 96);
                argb = blendArgbFast (argb, isoCol, isoW256);
            }
        }

        // For print contour modes (PaperTerraces..ZebraExposure), blend theme exclusive material smoothly
        if (waterfallStyle_ >= 0 && contourMode >= ContourMode::PaperTerraces && (h >= 0.03f || ! exChromaKey_))
        {
            const auto surface = shadeWaterfall (h, dHdtAcoustic, dHdf, ditherX, ditherY, transient255, ctx);
            const int bodyMix = juce::jmax (24, 118 - (isoW256 >> 1));
            argb = blendArgbFast (argb, surface, bodyMix);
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

    const int oldestCol = writeCol;
    const int newestCol = (writeCol - 1 + cols) % cols;
    const int cOld      = (c == oldestCol) ? c : ((c - 1 + cols) % cols);
    const int cNew      = (c == newestCol) ? c : ((c + 1) % cols);
    const int rAbove    = freqNeighborRow (r);
    const int rBelow    = freqOppositeRow (r);

    const float h       = sampleRingElevation2D (r, c, oldestCol, newestCol);
    const float hTPrev  = (cOld == c)   ? h : sampleRingElevation2D (r, cOld, oldestCol, newestCol);
    const float hTNext  = (cNew == c)   ? h : sampleRingElevation2D (r, cNew, oldestCol, newestCol);
    const float hFAbove = (rAbove == r) ? h : sampleRingElevation2D (rAbove, c, oldestCol, newestCol);
    const float hFBelow = (rBelow == r) ? h : sampleRingElevation2D (rBelow, c, oldestCol, newestCol);

    // Symmetric central differences eliminate 1-sided directional phase bias
    const float dHdt = (cOld == c) ? (hTNext - h)
                     : (cNew == c) ? (h - hTPrev)
                                   : 0.5f * (hTNext - hTPrev);
    const float dHdf = (rAbove == r) ? (hFBelow - h)
                     : (rBelow == r) ? (h - hFAbove)
                                     : 0.5f * (hFBelow - hFAbove);

    const int  dx = (c < (int) colSerial_.size()) ? (int) (colSerial_[(size_t) c] & 0xffffu) : c;
    const auto tr = (c < (int) colTransient_.size()) ? colTransient_[(size_t) c] : (juce::uint8) 0;
    const auto bm = (c < (int) colBeatMeta_.size())  ? colBeatMeta_[(size_t) c]  : (juce::uint8) 0;
    const CellShadeContext defaultCtx;
    return shadeSpectrogramCell (r, h, dHdt, dHdt, dHdf, dx, r, tr, bm, defaultCtx);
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
    const bool screenGrid = usesScreenAnchoredGrid();
    if (glActive)
    {
        if (imageBuf.isValid())
            imageBuf = juce::Image();
        if (warpedImageBuf_.isValid())
            warpedImageBuf_ = juce::Image();
    }
    else if (nCols > 0 && ! screenGrid)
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
            if (! glActive && ! screenGrid)
                writeLatestColumnToImage();
        }

        if (nCols >= cols || screenGrid)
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
        const bool cpuDirty = screenGrid ? warpedImageDirty_ : imageBufDirty_;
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
    const auto plot = canvas.reduced (2);
    if (waterfallStyle_ >= 0 && plot.getWidth() > 8 && plot.getHeight() > 8)
        drawThemeExclusiveOverlay (g, plot);
    drawAxisLabels (g, plot);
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

    if (usesScreenAnchoredGrid())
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

    if (waterfallStyle_ >= 0)
        drawThemeExclusiveOverlay (g, plot);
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
    const bool screenGrid = usesScreenAnchoredGrid();

    auto snap = beginGlSnapshot();
    snap->canvasLocal = canvas;
    snap->texLinear   = effLinear;

    if (isVertical() || screenGrid)
    {
        // Up / Down 方向或屏幕锚定网格（Time Warp / TopoDither / ZebraExposure / 水平纹理主题限定）：
        // 构建静态 UV（texScrollU=0, texWinW=1）完整展开帧，彻底消除纹理滚动拍频与非 1:1 拉伸闪烁
        const bool transposedHoriz = (! isVertical()) && screenGrid;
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
            if (screenGrid)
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
        // GL_CLAMP_TO_EDGE never wraps across seams: keep exact 1:1 texel-center mapping
        // to avoid sub-pixel phase beat on contour lines and warped textures.
        snap->texScrollU = 0.0f;
        snap->texWinW    = 1.0f;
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
    const bool needHalfTexelSeamInset = effLinear && cols >= 2 && plot.getWidth() > cols;
    if (needHalfTexelSeamInset)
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
                    dstCol[displayRow (r)] = lut[idx];
                }
            }
            else
            {
                for (int r = 0; r < rows; ++r)
                    dstCol[displayRow (r)] = ringCellToArgb (r, c);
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
                // When 2D smoothing / symmetric gradients are active, also refresh the 2 preceding
                // columns whose newer neighbors just finalized so incremental updates match full redraws.
                const int refreshCols = juce::jmin (cols, pending + (customShade ? 2 : 0));
                for (int k = 0; k < refreshCols; ++k)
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
            const int count     = juce::jmin (cols, delta + (customShade ? 3 : 1));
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
        && (int) warpTable_.size() == cols && ! warpWeights_.empty())
        return;

    warpTable_.resize ((size_t) cols);
    warpWeights_.clear();
    warpWeights_.reserve ((size_t) cols * 8u);
    warpTableCols_ = cols;
    warpTablePct_  = timeWarpPct;

    const float denom = (float) juce::jmax (1, cols - 1);
    constexpr int kMaxWarpTaps = 64;
    float localW[kMaxWarpTaps];

    for (int q = 0; q < cols; ++q)
    {
        const float u   = (cols > 1) ? ((float) q / denom) : 1.0f;
        const float lag = warpAgeFromNewestU (u) * denom;

        const float uOlder   = (cols > 1) ? juce::jlimit (0.0f, 1.0f, ((float) q - 0.5f) / denom) : 0.0f;
        const float uNewer   = (cols > 1) ? juce::jlimit (0.0f, 1.0f, ((float) q + 0.5f) / denom) : 1.0f;
        const float lagOlder = (q == 0)        ? denom : (warpAgeFromNewestU (uOlder) * denom);
        const float lagNewer = (q == cols - 1) ? 0.0f  : (warpAgeFromNewestU (uNewer) * denom);

        WarpTap tap;
        tap.centerLag    = lag;
        tap.lagWidth     = juce::jmax (0.05f, lagOlder - lagNewer);
        tap.weightOffset = (int) warpWeights_.size();

        if (cols == 1)
        {
            tap.startLag    = 0;
            tap.weightCount = 1;
            warpWeights_.push_back (1.0f);
        }
        else
        {
            // True band-limited C2 Cubic B-spline anti-aliasing kernel (sinc^4, >53 dB stopband):
            // - Stretched right side (lagWidth <= 0.85): s = 1.0 reproduces linear ramps identically (zero kinks).
            // - Compressed left side (lagWidth > 0.85): s = 1 + 3.60*(lagWidth-0.85) cleanly band-limits short beat
            //   dots & vibrato ripples so compressed far-left contours glide smoothly with zero popping!
            const float scale  = (tap.lagWidth <= 0.85f) ? 1.0f : (1.0f + 3.60f * (tap.lagWidth - 0.85f));
            const float radius = 2.0f * scale;
            const float invS   = 1.0f / scale;

            int iMin = juce::jlimit (0, cols - 1, (int) std::floor (lag - radius) + 1);
            int iMax = juce::jlimit (iMin, cols - 1, (int) std::ceil (lag + radius) - 1);
            if (iMax - iMin + 1 > kMaxWarpTaps)
            {
                const int mid = juce::jlimit (0, cols - 1, (int) std::round (lag));
                iMin = juce::jlimit (0, cols - 1, mid - (kMaxWarpTaps / 2));
                iMax = juce::jmin (cols - 1, iMin + kMaxWarpTaps - 1);
                iMin = juce::jmax (0, iMax - kMaxWarpTaps + 1);
            }

            const int count = iMax - iMin + 1;
            float sumW = 0.0f;
            for (int k = 0; k < count; ++k)
            {
                const float w = cubicBSpline (((float) (iMin + k) - lag) * invS);
                localW[k] = w;
                sumW += w;
            }

            tap.startLag    = iMin;
            tap.weightCount = count;
            if (sumW > 1.0e-6f)
            {
                const float invSum = 1.0f / sumW;
                for (int k = 0; k < count; ++k)
                    warpWeights_.push_back (localW[k] * invSum);
            }
            else
            {
                const float invC = 1.0f / (float) count;
                for (int k = 0; k < count; ++k)
                    warpWeights_.push_back (invC);
            }
        }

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

    const bool warped = isTimeWarped();
    if (warped)
        ensureWarpTable();

    const size_t totalPix = (size_t) rows * (size_t) cols;
    warpedRawElev_.resize (totalPix);
    warpedTransient_.resize ((size_t) cols);
    warpedBeatMeta_.resize ((size_t) cols);

    const int newestCol = (writeCol - 1 + cols) % cols;
    const int trSize    = (int) colTransient_.size();
    const int bmSize    = (int) colBeatMeta_.size();
    const bool applyRingTimePrefilter = usesTerrain() || (waterfallStyle_ >= 0);

    warpedRowElevScratch_.resize ((size_t) cols);
    warpedRowLagScratch_.resize ((size_t) cols);

    if (warped)
    {
        for (int q = 0; q < cols; ++q)
        {
            const auto& tap = warpTable_[(size_t) q];
            const float* const wPtr = warpWeights_.data() + tap.weightOffset;
            float trVal = 0.0f;
            for (int k = 0; k < tap.weightCount; ++k)
            {
                int c = newestCol - (tap.startLag + k);
                if (c < 0) c += cols;
                if (c < trSize)
                    trVal += wPtr[k] * (float) colTransient_[(size_t) c];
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
            float* const       rowE   = warpedRowElevScratch_.data();
            float* const       rowLag = warpedRowLagScratch_.data();

            for (int c = 0; c < cols; ++c)
                rowE[c] = rawDbToElevation (srcRow[c], r);

            // Linearize in lag order (L = 0 newest .. cols-1 oldest) so pre-filter & B-spline
            // dot-product run branch-free and auto-vectorize cleanly!
            const int headRun = newestCol + 1;
            for (int L = 0; L < headRun; ++L)
                rowLag[L] = rowE[newestCol - L];
            for (int L = headRun; L < cols; ++L)
                rowLag[L] = rowE[newestCol + cols - L];

            const float* lagSrc = rowLag;
            if (applyRingTimePrefilter && cols >= 4)
            {
                // 7-tap ring-time binomial [1,6,15,20,15,6,1]/64 (sigma=1.22 ring cols ~= 20 ms):
                // kills 2..4-col chord-beating & FFT noise ripples even on the stretched Fisheye right!
                for (int L = 0; L < cols; ++L)
                {
                    const float lM3 = rowLag[juce::jmax (0, L - 3)];
                    const float lM2 = rowLag[juce::jmax (0, L - 2)];
                    const float lM1 = rowLag[juce::jmax (0, L - 1)];
                    const float l0  = rowLag[L];
                    const float lP1 = rowLag[juce::jmin (cols - 1, L + 1)];
                    const float lP2 = rowLag[juce::jmin (cols - 1, L + 2)];
                    const float lP3 = rowLag[juce::jmin (cols - 1, L + 3)];
                    rowE[L] = (lM3 + 6.0f * lM2 + 15.0f * lM1 + 20.0f * l0
                             + 15.0f * lP1 + 6.0f * lP2 + lP3) * (1.0f / 64.0f);
                }
                lagSrc = rowE;
            }

            for (int q = 0; q < cols; ++q)
            {
                const auto& tap = warpTable_[(size_t) q];
                const float* const wPtr   = warpWeights_.data() + tap.weightOffset;
                const float* const lagPtr = lagSrc + tap.startLag;
                float acc = 0.0f;
                for (int k = 0; k < tap.weightCount; ++k)
                    acc += wPtr[k] * lagPtr[k];
                dstRow[q] = acc;
            }
        }
    }
    else
    {
        // Fast linear screen-anchored unroll (q = 0 oldest = writeCol .. q = cols-1 newest)
        const int firstRun = cols - writeCol;
        if (trSize == cols)
        {
            for (int q = 0; q < firstRun; ++q)
                warpedTransient_[(size_t) q] = colTransient_[(size_t) (writeCol + q)];
            for (int q = firstRun; q < cols; ++q)
                warpedTransient_[(size_t) q] = colTransient_[(size_t) (q - firstRun)];
            if (applyRingTimePrefilter && cols >= 3)
            {
                // Light [1, 2, 1]/4 transient smoothing eliminates single-column attack flashes
                int prev = (int) warpedTransient_[0];
                for (int q = 1; q < cols - 1; ++q)
                {
                    const int cur  = (int) warpedTransient_[(size_t) q];
                    const int next = (int) warpedTransient_[(size_t) (q + 1)];
                    warpedTransient_[(size_t) q] = (juce::uint8) ((prev + 2 * cur + next + 2) >> 2);
                    prev = cur;
                }
            }
        }
        else
        {
            std::fill (warpedTransient_.begin(), warpedTransient_.end(), (juce::uint8) 0);
        }

        if (showBeatGrid && bmSize == cols)
        {
            for (int q = 0; q < firstRun; ++q)
                warpedBeatMeta_[(size_t) q] = colBeatMeta_[(size_t) (writeCol + q)];
            for (int q = firstRun; q < cols; ++q)
                warpedBeatMeta_[(size_t) q] = colBeatMeta_[(size_t) (q - firstRun)];
        }
        else
        {
            std::fill (warpedBeatMeta_.begin(), warpedBeatMeta_.end(), (juce::uint8) 0);
        }

        for (int r = 0; r < rows; ++r)
        {
            const float* const srcRow = gridData.data() + (size_t) r * (size_t) cols;
            float* const       dstRow = warpedRawElev_.data() + (size_t) r * (size_t) cols;
            if (applyRingTimePrefilter && cols >= 4)
            {
                float* const rowLin = warpedRowLagScratch_.data();
                for (int q = 0; q < firstRun; ++q)
                    rowLin[q] = rawDbToElevation (srcRow[writeCol + q], r);
                for (int q = firstRun; q < cols; ++q)
                    rowLin[q] = rawDbToElevation (srcRow[q - firstRun], r);

                for (int q = 0; q < cols; ++q)
                {
                    const float lM3 = rowLin[juce::jmax (0, q - 3)];
                    const float lM2 = rowLin[juce::jmax (0, q - 2)];
                    const float lM1 = rowLin[juce::jmax (0, q - 1)];
                    const float l0  = rowLin[q];
                    const float lP1 = rowLin[juce::jmin (cols - 1, q + 1)];
                    const float lP2 = rowLin[juce::jmin (cols - 1, q + 2)];
                    const float lP3 = rowLin[juce::jmin (cols - 1, q + 3)];
                    dstRow[q] = (lM3 + 6.0f * lM2 + 15.0f * lM1 + 20.0f * l0
                               + 15.0f * lP1 + 6.0f * lP2 + lP3) * (1.0f / 64.0f);
                }
            }
            else
            {
                for (int q = 0; q < firstRun; ++q)
                    dstRow[q] = rawDbToElevation (srcRow[writeCol + q], r);
                for (int q = firstRun; q < cols; ++q)
                    dstRow[q] = rawDbToElevation (srcRow[q - firstRun], r);
            }
        }
    }

    const float* elevGrid = warpedRawElev_.data();
    if (usesTerrain() || waterfallStyle_ >= 0)
    {
        // Separable 2D binomial pre-filter [0.25, 0.50, 0.25]_freq x [0.25, 0.50, 0.25]_time:
        // kills 2-state Nyquist contour strobe & 1px vertical edge sign-flips across all modes!
        // Halftone screens (TopoDither / B1 Rave) run extra passes to match their bold 4x4 halftone scale.
        warpedSmoothElev_.resize (totalPix);
        const int basePasses = (contourMode == ContourMode::TopoDither) ? 3
                             : (waterfallStyle_ == 13 ? 2 : 1);
        for (int pass = 0; pass < basePasses; ++pass)
        {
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
            for (int r = 0; r < rows; ++r)
            {
                const float* src = warpedSmoothElev_.data() + (size_t) r * (size_t) cols;
                float*       dst = warpedRawElev_.data()    + (size_t) r * (size_t) cols;
                if (cols == 1)
                {
                    dst[0] = src[0];
                }
                else
                {
                    dst[0] = 0.75f * src[0] + 0.25f * src[1];
                    for (int q = 1; q < cols - 1; ++q)
                        dst[q] = 0.25f * src[q - 1] + 0.50f * src[q] + 0.25f * src[q + 1];
                    dst[cols - 1] = 0.25f * src[cols - 2] + 0.75f * src[cols - 1];
                }
            }
        }

        // Compression-adaptive 3-pass 2D binomial smoothing on compressed Fisheye left-edge columns
        // (lagWidth > 0.95): smoothly stabilizes slow-scrolling compressed history while leaving the
        // stretched right side 100% crisp.
        if (warped && cols > 2 && warpTable_[0].lagWidth > 0.95f)
        {
            int compEndQ = 0;
            while (compEndQ + 1 < cols && warpTable_[(size_t) (compEndQ + 1)].lagWidth > 0.95f)
                ++compEndQ;
            const int vertEndQ = juce::jmin (cols - 1, compEndQ + 1);

            for (int pass = 0; pass < 3; ++pass)
            {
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
                    for (int q = 0; q <= vertEndQ; ++q)
                        dst[q] = 0.25f * rowM[q] + 0.50f * row0[q] + 0.25f * rowP[q];
                }
                for (int r = 0; r < rows; ++r)
                {
                    const float* src = warpedSmoothElev_.data() + (size_t) r * (size_t) cols;
                    float*       dst = warpedRawElev_.data()    + (size_t) r * (size_t) cols;
                    for (int q = 0; q <= compEndQ; ++q)
                    {
                        const float s2 = (q == 0)
                                             ? (0.75f * src[0] + 0.25f * src[1])
                                             : (0.25f * src[q - 1] + 0.50f * src[q] + 0.25f * src[q + 1]);
                        const float compW = smoothstep01 (0.95f, 1.95f, warpTable_[(size_t) q].lagWidth);
                        dst[q] += compW * (s2 - dst[q]);
                    }
                }
            }
        }
        elevGrid = warpedRawElev_.data();
    }

    const bool needDitherCell = (contourMode == ContourMode::TopoDither);
    const bool needStyleCell  = isCellMatrixWaterfallStyle (waterfallStyle_);
    const bool needSat        = needDitherCell || needStyleCell;
    const int  styleCellW     = (waterfallStyle_ == 17) ? 8
                              : ((waterfallStyle_ == 1 || waterfallStyle_ == 15) ? 6 : 4);
    const int  styleCellH     = (waterfallStyle_ == 1 || waterfallStyle_ == 15) ? 6 : 4;
    const int  satStride      = cols + 1;

    if (needSat)
    {
        // Build O(1) double-precision 2D summed-area table + 1D transient prefix sum for coherent
        // stationary physical-matrix cells (4x4 Bayer / LCD / Halftone / Arcade, 6x6 Win95 / Bubbles)
        elevSat_.resize ((size_t) (rows + 1) * (size_t) satStride);
        std::fill_n (elevSat_.data(), satStride, 0.0);
        for (int r = 0; r < rows; ++r)
        {
            const float* const  src = elevGrid + (size_t) r * (size_t) cols;
            const double* const up  = elevSat_.data() + (size_t) r * (size_t) satStride;
            double* const       cur = elevSat_.data() + (size_t) (r + 1) * (size_t) satStride;
            cur[0] = 0.0;
            double rowSum = 0.0;
            for (int q = 0; q < cols; ++q)
            {
                rowSum += (double) src[q];
                cur[q + 1] = up[q + 1] + rowSum;
            }
        }

        trPrefix_.resize ((size_t) (cols + 1));
        trPrefix_[0] = 0;
        for (int q = 0; q < cols; ++q)
            trPrefix_[(size_t) (q + 1)] = trPrefix_[(size_t) q] + (int) warpedTransient_[(size_t) q];
    }

    auto querySatMean = [&] (int r0, int r1, int q0, int q1) noexcept -> float
    {
        r0 = juce::jlimit (0, rows - 1, r0);
        r1 = juce::jlimit (r0, rows - 1, r1);
        q0 = juce::jlimit (0, cols - 1, q0);
        q1 = juce::jlimit (q0, cols - 1, q1);
        const double* const rowTop = elevSat_.data() + (size_t) r0       * (size_t) satStride;
        const double* const rowBot = elevSat_.data() + (size_t) (r1 + 1) * (size_t) satStride;
        const double sum  = rowBot[q1 + 1] - rowBot[q0] - rowTop[q1 + 1] + rowTop[q0];
        const double area = (double) ((r1 - r0 + 1) * (q1 - q0 + 1));
        return (float) (sum / area);
    };

    const bool flipDispQ = ! (direction == Direction::Left || direction == Direction::Up);

    outW = rows;
    outH = cols;
    out.resize (totalPix);
    juce::uint32* const dstBase = out.data();

    for (int r = 0; r < rows; ++r)
    {
        int bandLo = 0, bandHi = rows - 1;
        rowChannelBand (r, bandLo, bandHi);
        const int destRow = displayRow (r);
        const bool mirroredBottom = (channelView == ChannelView::LrMirror && rows >= 4 && r >= rows / 2);

        const int rAbove = freqNeighborRow (r);
        const int rBelow = freqOppositeRow (r);
        const float* const curRow   = elevGrid + (size_t) r      * (size_t) cols;
        const float* const aboveRow = elevGrid + (size_t) rAbove * (size_t) cols;
        const float* const belowRow = elevGrid + (size_t) rBelow * (size_t) cols;

        const int ditherHaloPad = warped ? 3 : 2;
        const int ditherRLo     = juce::jmax (bandLo, (r / 4) * 4);
        const int ditherRHi     = juce::jmin (bandHi, ditherRLo + 3);
        const int ditherRLoHalo = juce::jmax (bandLo, ditherRLo - ditherHaloPad);
        const int ditherRHiHalo = juce::jmin (bandHi, ditherRHi + ditherHaloPad);

        const int styleRLo     = juce::jmax (bandLo, (r / styleCellH) * styleCellH);
        const int styleRHi     = juce::jmin (bandHi, styleRLo + styleCellH - 1);
        const int styleHaloPad = (waterfallStyle_ == 13) ? (warped ? 3 : 2) : 1;
        const int styleRLoHalo = juce::jmax (bandLo, styleRLo - styleHaloPad);
        const int styleRHiHalo = juce::jmin (bandHi, styleRHi + styleHaloPad);

        int         lastDitherCellX = -1;
        float       cachedHDither   = 0.0f;
        juce::uint8 cachedTrDither  = 0;

        int         lastStyleCellX  = -1;
        float       cachedHStyle    = 0.0f;
        float       cachedDHdtStyle = 0.0f;
        float       cachedDHdfStyle = 0.0f;
        juce::uint8 cachedTrStyle   = 0;

        for (int q = 0; q < cols; ++q)
        {
            const float h       = curRow[q];
            const float hTPrev  = (q > 0)        ? curRow[q - 1] : h;
            const float hTNext  = (q + 1 < cols) ? curRow[q + 1] : h;
            const float hFAbove = aboveRow[q];
            const float hFBelow = belowRow[q];

            const float dHdtScreen = (q == 0)        ? (hTNext - h)
                                   : (q == cols - 1) ? (h - hTPrev)
                                                     : 0.5f * (hTNext - hTPrev);
            const float lagWidth     = warped ? warpTable_[(size_t) q].lagWidth : 1.0f;
            const float lagSpan      = juce::jmax (0.35f, lagWidth);
            const float dHdtAcoustic = juce::jlimit (-1.0f, 1.0f, dHdtScreen / lagSpan);
            const float dHdf = (rAbove == r) ? (hFBelow - h)
                             : (rBelow == r) ? (h - hFAbove)
                                             : 0.5f * (hFBelow - hFAbove);

            // Screen-space column index anchors dither, halftone, LCD, Win95 tile, zebra,
            // and all Theme Exclusive surface matrices solidly in display coordinates!
            const int dispQ = flipDispQ ? (cols - 1 - q) : q;

            CellShadeContext ctx;
            ctx.lagCompress = lagWidth;

            if (needDitherCell)
            {
                const int cellX = dispQ >> 2;
                if (cellX != lastDitherCellX)
                {
                    lastDitherCellX = cellX;
                    const int bx0 = cellX << 2;
                    const int bx1 = juce::jmin (cols - 1, bx0 + 3);
                    const int qLo = flipDispQ ? (cols - 1 - bx1) : bx0;
                    const int qHi = flipDispQ ? (cols - 1 - bx0) : bx1;
                    const float mCore = querySatMean (ditherRLo, ditherRHi, qLo, qHi);
                    const float mHalo = querySatMean (ditherRLoHalo, ditherRHiHalo,
                                                      juce::jmax (0, qLo - ditherHaloPad),
                                                      juce::jmin (cols - 1, qHi + ditherHaloPad));
                    cachedHDither  = 0.45f * mCore + 0.55f * mHalo;
                    const int trSum = trPrefix_[(size_t) (qHi + 1)] - trPrefix_[(size_t) qLo];
                    cachedTrDither = (juce::uint8) juce::jlimit (0, 255, trSum / juce::jmax (1, qHi - qLo + 1));
                }
                ctx.hDither       = cachedHDither;
                ctx.trDither      = cachedTrDither;
                ctx.hasDitherCell = true;
            }

            if (needStyleCell)
            {
                const int cellX = dispQ / styleCellW;
                if (cellX != lastStyleCellX)
                {
                    lastStyleCellX = cellX;
                    const int bx0 = cellX * styleCellW;
                    const int bx1 = juce::jmin (cols - 1, bx0 + styleCellW - 1);
                    const int qLo = flipDispQ ? (cols - 1 - bx1) : bx0;
                    const int qHi = flipDispQ ? (cols - 1 - bx0) : bx1;
                    const float mCore = querySatMean (styleRLo, styleRHi, qLo, qHi);
                    const float mHalo = querySatMean (styleRLoHalo, styleRHiHalo,
                                                      juce::jmax (0, qLo - styleHaloPad),
                                                      juce::jmin (cols - 1, qHi + styleHaloPad));
                    const float coreW = (waterfallStyle_ == 13) ? 0.45f : 0.55f;
                    cachedHStyle = coreW * mCore + (1.0f - coreW) * mHalo;

                    const float hOlder = (qLo > 0)
                                             ? querySatMean (styleRLo, styleRHi,
                                                             juce::jmax (0, qLo - styleCellW), qLo - 1)
                                             : mCore;
                    const float hNewer = (qHi + 1 < cols)
                                             ? querySatMean (styleRLo, styleRHi,
                                                             qHi + 1, juce::jmin (cols - 1, qHi + styleCellW))
                                             : mCore;
                    cachedDHdtStyle = juce::jlimit (
                        -1.0f, 1.0f,
                        0.5f * (hNewer - hOlder) / juce::jmax (1.0f, 0.5f * (float) styleCellW * lagSpan));

                    const float hUp = (styleRLo > bandLo)
                                          ? querySatMean (juce::jmax (bandLo, styleRLo - styleCellH),
                                                          styleRLo - 1, qLo, qHi)
                                          : mCore;
                    const float hDn = (styleRHi < bandHi)
                                          ? querySatMean (styleRHi + 1,
                                                          juce::jmin (bandHi, styleRHi + styleCellH), qLo, qHi)
                                          : mCore;
                    const float rawDf = 0.5f * (hDn - hUp) / juce::jmax (1.0f, 0.5f * (float) styleCellH);
                    cachedDHdfStyle   = juce::jlimit (-1.0f, 1.0f, mirroredBottom ? -rawDf : rawDf);

                    const int trSum = trPrefix_[(size_t) (qHi + 1)] - trPrefix_[(size_t) qLo];
                    cachedTrStyle   = (juce::uint8) juce::jlimit (0, 255, trSum / juce::jmax (1, qHi - qLo + 1));
                }
                ctx.hStyle       = cachedHStyle;
                ctx.dHdtStyle    = cachedDHdtStyle;
                ctx.dHdfStyle    = cachedDHdfStyle;
                ctx.trStyle      = cachedTrStyle;
                ctx.hasStyleCell = true;
            }

            const juce::uint32 argb = shadeSpectrogramCell (
                r, h, dHdtScreen, dHdtAcoustic, dHdf, dispQ, r,
                warpedTransient_[(size_t) q], warpedBeatMeta_[(size_t) q], ctx);

            if (transposedHorizontal)
            {
                const int colX = (direction == Direction::Left) ? q : (cols - 1 - q);
                dstBase[(size_t) colX * (size_t) rows + (size_t) destRow] = argb;
            }
            else
            {
                const int x = rows - 1 - destRow;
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

        const int x = rows - 1 - displayRow (r);
        if (direction == Direction::Right)
        {
            juce::uint32* const dstRow = dstBase + (size_t) x * (size_t) outW;
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                dstRow[cols - 1 - tau] = cellArgb (c);
            }
        }
        else if (direction == Direction::Up)
        {
            for (int tau = 0; tau < cols; ++tau)
            {
                const int c = (writeCol + tau) % cols;
                dstBase[(size_t) (cols - 1 - tau) * (size_t) outW + (size_t) x] = cellArgb (c);
            }
        }
        else // Direction::Down
        {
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

    if (reverseFreq)
        freqT = 1.0f - freqT;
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
    hoverToFreqAndAge (canvas.reduced (2), hoverPos, freqHz, secondsAgo, &chTag);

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
        auto* row = (juce::PixelARGB*) bmp.getLinePointer (displayRow (r));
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
    const int nUpdate = customShade ? juce::jmin (cols, 3) : 1;
    juce::Image::BitmapData bmp (imageBuf, juce::Image::BitmapData::writeOnly);

    for (int r = 0; r < rows; ++r)
    {
        auto* row = (juce::PixelARGB*) bmp.getLinePointer (displayRow (r));
        for (int k = 0; k < nUpdate; ++k)
        {
            const int c = (justWrittenCol - k + cols) % cols;
            const juce::uint32 argb = customShade ? ringCellToArgb (r, c)
                                                  : dbRowToArgb (at (r, c), r);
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
// 18-Theme Exclusive Spectrogram Overlay / Reticle / HUD Craft
//   Runs identically in GL overlay and CPU fallback paths; skipped in chroma-key
//   or guide-hidden modes. Never overlaps frequency pills or older/newer badges.
// ----------------------------------------------------------
void SpectrogramModule::drawThemeExclusiveOverlay (juce::Graphics& g, juce::Rectangle<int> plot) const
{
    if (waterfallStyle_ < 0 || PinkXP::isChromaKeySkin() || PinkXP::shouldHideModuleGuides())
        return;

    const int w = plot.getWidth();
    const int h = plot.getHeight();
    if (w < 40 || h < 28)
        return;

    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (plot);

    const int x0 = plot.getX();
    const int y0 = plot.getY();
    const int x1 = plot.getRight();
    const int y1 = plot.getBottom();
    const bool hasLrBadge = (channelView != ChannelView::Mono && ! isVertical());
    const int hudRightInset = hasLrBadge ? 24 : 5;

    const juce::Colour cBg     (exBgArgb_);
    const juce::Colour cHi     (exHiArgb_);
    const juce::Colour cAccent (exAccentArgb_);
    const juce::Colour cShadow (exShadowArgb_);
    const juce::Colour cInk    = PinkXP::readableInkOn (cBg);
    const juce::Colour cChart  = PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, cBg, 3.0f);

    auto drawCorners = [&] (int arm, int thick, juce::Colour col, int inset = 2)
    {
        g.setColour (col);
        const int lx = x0 + inset, rx = x1 - inset;
        const int ty = y0 + inset, by = y1 - inset;
        g.fillRect (lx, ty, arm, thick);
        g.fillRect (lx, ty, thick, arm);
        g.fillRect (rx - arm, ty, arm, thick);
        g.fillRect (rx - thick, ty, thick, arm);
        g.fillRect (lx, by - thick, arm, thick);
        g.fillRect (lx, by - arm, thick, arm);
        g.fillRect (rx - arm, by - thick, arm, thick);
        g.fillRect (rx - thick, by - arm, thick, arm);
    };

    auto drawMicroTag = [&] (const char* txt, juce::Colour fillCol, juce::Colour borderCol, juce::Colour textCol)
    {
        if (w < 96) return;
        const int tw = juce::jlimit (36, 72, (int) std::strlen (txt) * 6 + 10);
        const int th = 12;
        const juce::Rectangle<int> tag (x1 - hudRightInset - tw, y0 + 3, tw, th);
        g.setColour (fillCol);
        g.fillRect (tag);
        g.setColour (borderCol);
        PinkXP::fillRectOutline1Px (g, tag, borderCol);
        g.setColour (textCol);
        g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
        g.drawText (txt, tag, juce::Justification::centred, false);
    };

    switch (waterfallStyle_)
    {
        case 0: // Pixel Classic: crisp 8-bit arcade L-brackets + stepped top/bottom ruler pips
        {
            drawCorners (8, 2, cChart.withAlpha (0.85f), 2);
            g.setColour (cAccent.withAlpha (0.65f));
            for (int px = x0 + 18; px < x1 - 18; px += 16)
            {
                const int tickH = ((px - x0) % 32 == 18) ? 4 : 2;
                g.fillRect (px, y0 + 1, 2, tickH);
                g.fillRect (px, y1 - 1 - tickH, 2, tickH);
            }
            break;
        }

        case 1: // Classic Desktop (Win95): recessed 1px inner bevel + crisp pixel ruler strip along top
        {
            g.setColour (cShadow.withAlpha (0.55f));
            g.fillRect (x0, y0, w, 1);
            g.fillRect (x0, y0, 1, h);
            g.setColour (cHi.withAlpha (0.85f));
            g.fillRect (x0, y1 - 1, w, 1);
            g.fillRect (x1 - 1, y0, 1, h);
            g.setColour (cInk.withAlpha (0.52f));
            for (int px = x0 + 12; px < x1 - 8; px += 12)
            {
                const int th = ((px - x0) % 36 == 0) ? 5 : 3;
                g.fillRect (px, y0 + 1, 1, th);
            }
            drawMicroTag ("WIN95", PinkXP::face.withAlpha (0.90f), cShadow.withAlpha (0.75f), cInk);
            break;
        }

        case 2: // Luna Desktop (WinXP): glossy overhead glass sheen band + aqua pill rim
        {
            const int sheenH = juce::jlimit (10, 28, h / 6);
            juce::ColourGradient gloss (cHi.withAlpha (0.44f), (float) x0, (float) y0,
                                        cHi.withAlpha (0.0f),  (float) x0, (float) (y0 + sheenH), false);
            g.setGradientFill (gloss);
            g.fillRect (x0, y0, w, sheenH);
            PinkXP::fillRectOutline1Px (g, plot.reduced (1), cChart.withAlpha (0.48f));
            g.setColour (cAccent.withAlpha (0.70f));
            g.fillRect (x0 + 3, y1 - 3, w - 6, 2);
            break;
        }

        case 3: // Mirror Silver: brushed chrome diagonal glare + precision vernier ticks
        {
            juce::Path glare;
            glare.startNewSubPath ((float) (x0 + w * 0.58f), (float) y0);
            glare.lineTo ((float) (x0 + w * 0.72f), (float) y0);
            glare.lineTo ((float) (x0 + w * 0.44f), (float) y1);
            glare.lineTo ((float) (x0 + w * 0.30f), (float) y1);
            glare.closeSubPath();
            g.setColour (cHi.withAlpha (0.14f));
            g.fillPath (glare);
            PinkXP::fillRectOutline1Px (g, plot, cShadow.withAlpha (0.52f));
            PinkXP::fillRectOutline1Px (g, plot.reduced (1), cHi.withAlpha (0.78f));
            g.setColour (cShadow.withAlpha (0.60f));
            for (int px = x0 + 8; px < x1 - 8; px += 8)
            {
                const int th = ((px - x0) % 32 == 0) ? 5 : 2;
                g.fillRect (px, y0 + 2, 1, th);
                g.fillRect (px, y1 - 2 - th, 1, th);
            }
            break;
        }

        case 4: // Liquid Mercury: metallic inner horizon frame + acid-lime corner telemetry pips
        {
            PinkXP::fillRectOutline1Px (g, plot.reduced (1), cHi.withAlpha (0.34f));
            g.setColour (cHi.withAlpha (0.16f));
            g.fillRect (x0 + 2, y0 + 2, w - 4, 2);
            g.setColour (cAccent.withAlpha (0.88f));
            const int pip = 3;
            g.fillRect (x0 + 4, y0 + 4, pip, pip);
            g.fillRect (x1 - 4 - pip, y0 + 4, pip, pip);
            g.fillRect (x0 + 4, y1 - 4 - pip, pip, pip);
            g.fillRect (x1 - 4 - pip, y1 - 4 - pip, pip, pip);
            drawMicroTag ("HG-LIQ", cBg.withAlpha (0.78f), cAccent.withAlpha (0.75f), cAccent);
            break;
        }

        case 5: // Paper White: architectural drafting border + corner crop marks + vermilion dot
        {
            PinkXP::fillRectOutline1Px (g, plot.reduced (3), cInk.withAlpha (0.36f));
            g.setColour (cInk.withAlpha (0.68f));
            const int cx[2] = { x0 + 7, x1 - 8 };
            const int cy[2] = { y0 + 7, y1 - 8 };
            for (int px : cx)
                for (int py : cy)
                {
                    g.fillRect (px - 3, py, 7, 1);
                    g.fillRect (px, py - 3, 1, 7);
                }
            // Signature architectural vermilion registration dot
            g.setColour (cAccent);
            g.fillEllipse ((float) (x1 - hudRightInset - 8), (float) (y0 + 6), 6.0f, 6.0f);
            break;
        }

        case 6: // Liquid Glass: prismatic dual-chromatic rim (rose top/left + aqua bottom/right) + top sheen
        {
            g.setColour (cHi.withAlpha (0.62f));
            g.fillRect (x0 + 1, y0 + 1, w - 2, 1);
            g.fillRect (x0 + 1, y0 + 1, 1, h - 2);
            g.setColour (cAccent.withAlpha (0.62f));
            g.fillRect (x0 + 1, y1 - 2, w - 2, 1);
            g.fillRect (x1 - 2, y0 + 1, 1, h - 2);
            juce::ColourGradient glassGlow (cHi.withAlpha (0.18f), (float) x0, (float) y0,
                                            cAccent.withAlpha (0.0f), (float) x0, (float) (y0 + h / 4), false);
            g.setGradientFill (glassGlow);
            g.fillRect (x0 + 2, y0 + 2, w - 4, h / 4);
            break;
        }

        case 7: // Neon Cyber: dual-pass glowing laser target brackets + top/bottom scan rails
        {
            drawCorners (11, 3, cChart.withAlpha (0.30f), 2);
            drawCorners (10, 1, cHi.withAlpha (0.90f), 3);
            g.setColour (cAccent.withAlpha (0.55f));
            g.fillRect (x0 + 16, y0 + 2, w - 32, 1);
            g.fillRect (x0 + 16, y1 - 3, w - 32, 1);
            drawMicroTag ("CYBER", cBg.withAlpha (0.80f), cAccent.withAlpha (0.85f), cHi);
            break;
        }

        case 8: // CRT Terminal: phosphor bezel vignette edges + calibration cross-ticks
        {
            g.setColour (juce::Colours::black.withAlpha (0.42f));
            PinkXP::fillRectOutline1Px (g, plot, juce::Colours::black.withAlpha (0.65f));
            PinkXP::fillRectOutline1Px (g, plot.reduced (1), juce::Colours::black.withAlpha (0.35f));
            g.setColour (cChart.withAlpha (0.68f));
            const int midY = y0 + h / 2;
            const int midX = x0 + w / 2;
            g.fillRect (midX - 5, y0 + 3, 11, 1);
            g.fillRect (midX, y0 + 2, 1, 5);
            g.fillRect (midX - 5, y1 - 4, 11, 1);
            g.fillRect (midX, y1 - 7, 1, 5);
            g.fillRect (x1 - 7, midY, 5, 1);
            drawCorners (7, 1, cChart.withAlpha (0.72f), 3);
            break;
        }

        case 9: // Blueberry MD: optical disc track index rail + MD TOC micro-tag
        {
            g.setColour (cChart.withAlpha (0.55f));
            for (int px = x0 + 8; px < x1 - 8; px += 10)
            {
                const bool major = ((px - x0) % 40 == 8);
                g.fillRect (px, y0 + 2, major ? 4 : 2, major ? 3 : 2);
            }
            g.setColour (cAccent.withAlpha (0.55f));
            g.fillRect (x0 + 4, y1 - 3, w - 8, 1);
            drawMicroTag ("MD TOC", cBg.withAlpha (0.84f), cChart.withAlpha (0.80f), cChart);
            break;
        }

        case 10: // Midnight VCD: VCR/VCD glowing OSD corner cues + VCD SP tag + head-switch line
        {
            drawCorners (9, 2, cHi.withAlpha (0.82f), 3);
            // Authentic VHS/VCD bottom head-switching tracking hairline
            g.setColour (cAccent.withAlpha (0.52f));
            for (int px = x0 + 4; px < x1 - 4; px += 8)
                g.fillRect (px, y1 - 4, 5, 1);
            drawMicroTag ("VCD SP", cBg.withAlpha (0.86f), cAccent.withAlpha (0.85f), cHi);
            break;
        }

        case 11: // Dolphin Deck: bioluminescent sonar corner arcs + right depth-gauge scale + coral beacon
        {
            const float r = 10.0f;
            g.setColour (cChart.withAlpha (0.68f));
            juce::Path arcTL, arcBR;
            arcTL.addCentredArc ((float) (x0 + 3), (float) (y0 + 3), r, r, 0.0f,
                                 juce::MathConstants<float>::halfPi, juce::MathConstants<float>::pi, true);
            arcBR.addCentredArc ((float) (x1 - 3), (float) (y1 - 3), r, r, 0.0f,
                                 -juce::MathConstants<float>::halfPi, 0.0f, true);
            g.strokePath (arcTL, juce::PathStrokeType (1.4f));
            g.strokePath (arcBR, juce::PathStrokeType (1.4f));
            // Right-edge depth gauge ticks
            for (int py = y0 + 18; py < y1 - 18; py += 12)
            {
                const int len = ((py - y0) % 24 == 18) ? 5 : 3;
                g.fillRect (x1 - 2 - len, py, len, 1);
            }
            // Coral sonar ping dot top-right
            g.setColour (cAccent.withAlpha (0.92f));
            g.fillEllipse ((float) (x1 - hudRightInset - 7), (float) (y0 + 5), 5.0f, 5.0f);
            break;
        }

        case 12: // Shibuya Purikura: handcrafted scalloped pastel sticker-lace rim + tiny star & heart charm!
        {
            // Scalloped white + pastel berry sticker-lace edging along top & bottom
            const int step = 10;
            for (int px = x0 + 5; px < x1 - 5; px += step)
            {
                g.setColour (cHi.withAlpha (0.88f));
                g.fillEllipse ((float) (px - 3), (float) (y0 - 2), 7.0f, 6.0f);
                g.fillEllipse ((float) (px - 3), (float) (y1 - 4), 7.0f, 6.0f);
                g.setColour (cAccent.withAlpha (0.72f));
                g.fillRect (px, y0 + 2, 1, 1);
                g.fillRect (px, y1 - 3, 1, 1);
            }
            // Cute pixel 4-point sparkle + mini berry heart in top-right corner
            const int sx = x1 - hudRightInset - 14;
            const int sy = y0 + 6;
            g.setColour (cHi);
            g.fillRect (sx + 2, sy, 1, 5);
            g.fillRect (sx, sy + 2, 5, 1);
            g.setColour (PinkXP::sel);
            const int hx = sx + 7, hy = sy;
            g.fillRect (hx,     hy + 1, 2, 2);
            g.fillRect (hx + 3, hy + 1, 2, 2);
            g.fillRect (hx + 1, hy + 2, 3, 2);
            g.fillRect (hx + 2, hy + 4, 1, 1);
            break;
        }

        case 13: // B1 Rave: brutalist heavy crop marks + ticket perforation dots + B1 stamp
        {
            drawCorners (10, 2, cShadow.withAlpha (0.92f), 2);
            // Perforated admission-ticket cut line along right edge
            g.setColour (cShadow.withAlpha (0.78f));
            for (int py = y0 + 18; py < y1 - 18; py += 6)
                g.fillRect (x1 - 4, py, 2, 3);
            drawMicroTag ("B1 //", cShadow.withAlpha (0.94f), cAccent, cBg);
            break;
        }

        case 14: // Flip Phone: crisp 1px LCD bezel + authentic monochrome signal bars & battery icon
        {
            PinkXP::fillRectOutline1Px (g, plot.reduced (1), cShadow.withAlpha (0.68f));
            if (w >= 90)
            {
                const int bx = x1 - hudRightInset - 28;
                const int by = y0 + 4;
                g.setColour (cBg.withAlpha (0.88f));
                g.fillRect (bx - 2, by - 1, 30, 10);
                g.setColour (cShadow);
                // 4 ascending monochrome pixel signal bars
                for (int b = 0; b < 4; ++b)
                {
                    const int bh = 2 + b * 2;
                    g.fillRect (bx + b * 3, by + (8 - bh), 2, bh);
                }
                // Crisp pixel battery icon
                const int batX = bx + 15;
                g.drawRect (batX, by + 1, 10, 6, 1);
                g.fillRect (batX + 10, by + 3, 2, 2);
                g.fillRect (batX + 2, by + 3, 2, 2);
                g.fillRect (batX + 5, by + 3, 2, 2);
            }
            break;
        }

        case 15: // Air Pop: glossy bubble dome sheen + cute floating iridescent bubble rings
        {
            const int sheenH = juce::jlimit (8, 22, h / 7);
            juce::ColourGradient sheen (cHi.withAlpha (0.52f), (float) x0, (float) y0,
                                        cHi.withAlpha (0.0f),  (float) x0, (float) (y0 + sheenH), false);
            g.setGradientFill (sheen);
            g.fillRect (x0, y0, w, sheenH);
            // Cute floating glossy bubble rings in top-right corner
            const int bx = x1 - hudRightInset - 14;
            const int by = y0 + 5;
            g.setColour (cHi.withAlpha (0.85f));
            g.drawEllipse ((float) bx, (float) by, 9.0f, 9.0f, 1.2f);
            g.fillEllipse ((float) (bx + 2), (float) (by + 2), 2.5f, 2.5f);
            g.setColour (cAccent.withAlpha (0.72f));
            g.drawEllipse ((float) (bx + 8), (float) (by + 7), 5.5f, 5.5f, 1.0f);
            break;
        }

        case 16: // Mini DV: camcorder EVF framing brackets + center '+' crosshair + REC/ZEBRA HUD
        {
            drawCorners (11, 2, cHi.withAlpha (0.82f), 4);
            // Subtle center EVF '+' reticle
            const int mx = x0 + w / 2;
            const int my = y0 + h / 2;
            g.setColour (cHi.withAlpha (0.48f));
            g.fillRect (mx - 6, my, 4, 1);
            g.fillRect (mx + 3, my, 4, 1);
            g.fillRect (mx, my - 6, 1, 4);
            g.fillRect (mx, my + 3, 1, 4);
            // Top-right EVF REC badge
            if (w >= 110)
            {
                const int tw = 46, th = 12;
                const juce::Rectangle<int> tag (x1 - hudRightInset - tw, y0 + 5, tw, th);
                g.setColour (cBg.withAlpha (0.82f));
                g.fillRect (tag);
                g.setColour (juce::Colour (0xffff3b30));
                g.fillEllipse ((float) (tag.getX() + 4), (float) (tag.getY() + 3), 6.0f, 6.0f);
                g.setColour (cHi);
                g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
                g.drawText ("REC", tag.withTrimmedLeft (11), juce::Justification::centredLeft, false);
            }
            break;
        }

        case 17: // Redline 02: JDM tachometer RPM top scale transitioning gold -> redline crimson + chevrons
        {
            const int redStart = x0 + (w * 72) / 100;
            for (int px = x0 + 6; px < x1 - 6; px += 8)
            {
                const bool inRed = (px >= redStart);
                const bool major = ((px - x0) % 24 == 6);
                g.setColour ((inRed ? cAccent : cChart).withAlpha (inRed ? 0.92f : 0.65f));
                g.fillRect (px, y0 + 1, major ? 3 : 2, major ? 5 : 3);
            }
            // Redline danger bar under right 28% of top edge
            g.setColour (cAccent.withAlpha (0.85f));
            g.fillRect (redStart, y0 + 1, juce::jmax (4, x1 - 4 - redStart), 2);
            drawMicroTag ("RPM x1K", cBg.withAlpha (0.86f), cAccent.withAlpha (0.90f), cAccent);
            break;
        }

        default: break;
    }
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

    auto tickUnit = [&] (float hz)
    {
        const double t = y2k::fscale::toUnit (fftScale, (double) hz, fMin, fMax);
        return reverseFreq ? 1.0 - t : t;
    };

    if (channelView == ChannelView::Mono || rows < 4)
    {
        int lastPosPx = -10000;
        for (int li = 0; li < numTicks; ++li)
        {
            const auto& tk = ticks[li];
            if ((double) tk.hz <= fMin * 1.05 || (double) tk.hz >= fMax * 0.96)
                continue;

            const double t = tickUnit (tk.hz);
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

                const double t = tickUnit (tk.hz);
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
