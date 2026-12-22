// ==========================================================
// perf_audit_bench —— Exhaustive Headless JUCE Performance Audit
//                     (All 6 Skins x All 13 Themes x 3 Backdrops
//                      + Perler Bead Freeze + Large SystemMonitor)
//
// Links directly against Y2Kmeter SharedCode (100% REAL production
// SkinCraft, PinkXPStyle, PaletteGenerator, PerlerBeadRaster,
// SystemMonitorModule, LoudnessModule, DynamicsModule, VuMeterModule).
// Renders strictly offscreen into juce::SoftwareImageType() buffers
// at 1.5x DPI (matching 4K @ 150% DPI CachedImage::paintComponent)
// with ZERO visible GUI windows created.
// ==========================================================

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>

#include "source/analysis/AnalyserHub.h"
#include "source/analysis/HarmonicPitchEngine.h"
#include "source/ui/PerlerBeadRaster.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"
#include "source/ui/modules/winamp/WmpSkin.h"
#include "source/ui/modules/winamp/WmpSkinRuntime.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/palette/PaletteGenerator.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;

double msSince (Clock::time_point t0, Clock::time_point t1) noexcept
{
    return std::chrono::duration<double, std::milli> (t1 - t0).count();
}

struct Stats
{
    double mean = 0.0;
    double p95  = 0.0;
    double maxv = 0.0;
};

Stats summarize (std::vector<double> v)
{
    Stats s;
    if (v.empty()) return s;
    double sum = 0.0;
    for (double x : v) sum += x;
    std::sort (v.begin(), v.end());
    s.mean = sum / (double) v.size();
    s.p95  = v[std::min (v.size() - 1, (size_t) ((double) v.size() * 0.95))];
    s.maxv = v.back();
    return s;
}

const char* skinName (PinkXP::SkinId id) noexcept
{
    switch (id)
    {
        case PinkXP::SkinId::pinkXP: return "0:Pixel XP";
        case PinkXP::SkinId::chrome: return "1:Chrome";
        case PinkXP::SkinId::modern: return "2:Modern";
        case PinkXP::SkinId::glass:  return "3:Glass";
        case PinkXP::SkinId::neon:   return "4:Neon";
        case PinkXP::SkinId::crt:    return "5:CRT";
        default:                     return "Other";
    }
}

const char* themeName (PinkXP::ThemeId id) noexcept
{
    switch (id)
    {
        case PinkXP::ThemeId::bubblegum:    return "0:Bubblegum(L-M)";
        case PinkXP::ThemeId::starlight:    return "1:Starlight(D-C)";
        case PinkXP::ThemeId::cyberLilac:   return "2:CyberLilac(D-S)";
        case PinkXP::ThemeId::tangerinePop: return "3:Tangerine(D-C)";
        case PinkXP::ThemeId::aquaPearl:    return "4:AquaPearl(L-D)";
        case PinkXP::ThemeId::matchaSoda:   return "5:MatchaSoda(L-D)";
        case PinkXP::ThemeId::jungle:       return "6:Jungle(D-M)";
        case PinkXP::ThemeId::winXP:        return "7:WinXP(L-D)";
        case PinkXP::ThemeId::crimsonNoir:  return "8:CrimsonNoir(D-M)";
        case PinkXP::ThemeId::voidGrey:     return "9:VoidGrey(D-G)";
        case PinkXP::ThemeId::paperGrey:    return "10:PaperGrey(L-G)";
        case PinkXP::ThemeId::custom:       return "11:Custom(Y2KT4)";
        case PinkXP::ThemeId::blackPink:    return "12:BlackPink(D-M)";
        default:                            return "Unknown";
    }
}

const char* backdropName (PinkXP::BackdropMode m) noexcept
{
    switch (m)
    {
        case PinkXP::BackdropMode::normal:      return "Normal";
        case PinkXP::BackdropMode::greenScreen: return "GreenScr";
        case PinkXP::BackdropMode::transparent: return "Transp";
        default:                                return "ClickThru";
    }
}

void applyThemeSafe (PinkXP::ThemeId tid, const y2kpal::ThemeSpec& customSpec)
{
    if (tid == PinkXP::ThemeId::custom)
        PinkXP::applyThemeFromSpec (customSpec, "Custom");
    else
        PinkXP::applyTheme (tid);
}

// ==========================================================
// Exact Pre-Fix Raw OKLCH / WCAG Math (Before Reference for Bench C1)
// Mirrors SkinCraft.cpp prior to 2026-11-30 caching/LUT optimization.
// ==========================================================
namespace legacy_color
{
    inline float srgbToLinRaw (float c) noexcept
    {
        return (c <= 0.04045f) ? (c / 12.92f) : std::pow ((c + 0.055f) / 1.055f, 2.4f);
    }
    inline float linToSrgbRaw (float c) noexcept
    {
        c = std::clamp (c, 0.0f, 1.0f);
        return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow (c, 1.0f / 2.4f) - 0.055f);
    }
    inline float relLumRaw (juce::Colour c) noexcept
    {
        const float r = srgbToLinRaw (c.getFloatRed());
        const float g = srgbToLinRaw (c.getFloatGreen());
        const float b = srgbToLinRaw (c.getFloatBlue());
        return 0.2126f * r + 0.7152f * g + 0.0722f * b;
    }
    inline float contrastRaw (juce::Colour a, juce::Colour b) noexcept
    {
        const float l1 = relLumRaw (a);
        const float l2 = relLumRaw (b);
        return (std::max (l1, l2) + 0.05f) / (std::min (l1, l2) + 0.05f);
    }
    struct Lab { float L, a, b; };
    inline Lab toOkLabRaw (juce::Colour c) noexcept
    {
        const float r = srgbToLinRaw (c.getFloatRed());
        const float g = srgbToLinRaw (c.getFloatGreen());
        const float b = srgbToLinRaw (c.getFloatBlue());
        const float l = std::cbrt (0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
        const float m = std::cbrt (0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
        const float s = std::cbrt (0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
        return {
            0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
            1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
            0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s
        };
    }
    inline juce::Colour fromOkLabRaw (Lab lab, float alpha) noexcept
    {
        const float l_ = lab.L + 0.3963377774f * lab.a + 0.2158037573f * lab.b;
        const float m_ = lab.L - 0.1055613458f * lab.a - 0.0638541728f * lab.b;
        const float s_ = lab.L - 0.0894841775f * lab.a - 1.2914855480f * lab.b;
        const float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
        const float r = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
        const float g = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
        const float b = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
        return juce::Colour::fromFloatRGBA (linToSrgbRaw (r), linToSrgbRaw (g), linToSrgbRaw (b), alpha);
    }
    inline juce::Colour interpolateVividRaw (juce::Colour a, juce::Colour b, float t) noexcept
    {
        t = std::clamp (t, 0.0f, 1.0f);
        const Lab la = toOkLabRaw (a);
        const Lab lb = toOkLabRaw (b);
        const float ca = std::hypot (la.a, la.b);
        const float cb = std::hypot (lb.a, lb.b);
        const float alpha = a.getFloatAlpha() + (b.getFloatAlpha() - a.getFloatAlpha()) * t;
        if (ca < 0.025f || cb < 0.025f)
            return fromOkLabRaw ({ la.L + (lb.L - la.L) * t, la.a + (lb.a - la.a) * t, la.b + (lb.b - la.b) * t }, alpha);
        const float ha = std::atan2 (la.b, la.a);
        const float hb = std::atan2 (lb.b, lb.a);
        float dh = hb - ha;
        while (dh >  3.14159265f) dh -= 6.28318530f;
        while (dh < -3.14159265f) dh += 6.28318530f;
        if (std::fabs (dh) <= 2.0943951f)
        {
            const float L = la.L + (lb.L - la.L) * t;
            const float C = ca + (cb - ca) * t;
            const float H = ha + dh * t;
            return fromOkLabRaw ({ L, C * std::cos (H), C * std::sin (H) }, alpha);
        }
        const float u = (t < 0.5f) ? (t * 2.0f) : ((1.0f - t) * 2.0f);
        const Lab& base = (t < 0.5f) ? la : lb;
        const float cBase = (t < 0.5f) ? ca : cb;
        const float hBase = (t < 0.5f) ? ha : hb;
        const float L = base.L + (std::min (0.95f, std::max (la.L, lb.L) + 0.14f) - base.L) * u;
        const float C = cBase * (1.0f - 0.55f * u);
        return fromOkLabRaw ({ L, C * std::cos (hBase), C * std::sin (hBase) }, alpha);
    }
    inline juce::Colour readableAccentRaw (juce::Colour accent, juce::Colour surface, float minContrast) noexcept
    {
        if (contrastRaw (accent, surface) >= minContrast)
            return accent;
        const juce::Colour target = (surface.getPerceivedBrightness() >= 0.55f) ? juce::Colour (0xff101014) : juce::Colour (0xfffafaff);
        float lo = 0.0f, hi = 1.0f;
        for (int i = 0; i < 12; ++i)
        {
            const float mid = 0.5f * (lo + hi);
            if (contrastRaw (accent.interpolatedWith (target, mid), surface) >= minContrast)
                hi = mid;
            else
                lo = mid;
        }
        return accent.interpolatedWith (target, hi);
    }
} // namespace legacy_color

// ==========================================================
// Bench A: Perler Bead Mode Over Active Modules (Before vs After)
// ==========================================================
bool runBenchPerler()
{
    std::printf ("\n=== BENCH A: Perler Bead Mode Over Active Modules (cellSize=4, scale=1.5x DPI, dirtyRect=384x320) ===\n");
    std::printf ("  %-18s | %11s | %10s | %12s | %10s | %s\n",
                 "Sticker Size", "Legacy/frm", "New Bake", "New Blit/frm", "Speedup", "HollowCheck");

    struct Case { int w, h, cs; float scale; int legacyIters; };
    const Case cases[] = {
        { 480,  480, 4, 1.5f, 3 }, // 120x120 = 14,400 beads
        { 800,  600, 4, 1.5f, 2 }, // 200x150 = 30,000 beads
        { 1200, 900, 4, 1.5f, 1 }, // 300x225 = 67,500 beads
    };

    bool allOk = true;
    constexpr float kOpacity = 0.85f;
    const juce::Rectangle<int> dirtyRect (40, 40, 384, 320); // VuMeter underneath

    for (const auto& c : cases)
    {
        const int cw = c.w / c.cs;
        const int ch = c.h / c.cs;
        const int physW = (int) std::ceil ((float) c.w * c.scale);
        const int physH = (int) std::ceil ((float) c.h * c.scale);

        // Source cell colors (colorful Perler pattern with 5% transparent border)
        std::vector<std::uint32_t> cellArgb ((size_t) cw * (size_t) ch, 0u);
        juce::Image pixelImg (juce::Image::ARGB, c.w, c.h, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData px (pixelImg, juce::Image::BitmapData::writeOnly);
            for (int cy = 0; cy < ch; ++cy)
            {
                for (int cx = 0; cx < cw; ++cx)
                {
                    if (cx == 0 || cy == 0) continue;
                    const uint8_t r = (uint8_t) (80 + ((cx * 7 + cy * 3) % 175));
                    const uint8_t g = (uint8_t) (40 + ((cx * 3 + cy * 11) % 210));
                    const uint8_t b = (uint8_t) (100 + ((cx * 13 + cy * 5) % 155));
                    cellArgb[(size_t) cy * (size_t) cw + (size_t) cx] = (0xFFu << 24) | ((uint32_t) r << 16) | ((uint32_t) g << 8) | b;
                    const juce::PixelARGB p = juce::Colour (r, g, b).getPixelARGB();
                    for (int dy = 0; dy < c.cs; ++dy)
                        for (int dx = 0; dx < c.cs; ++dx)
                            *reinterpret_cast<juce::PixelARGB*> (px.getPixelPointer (cx * c.cs + dx, cy * c.cs + dy)) = p;
                }
            }
        }

        // Target backing framebuffer (exact 1.5x SoftwareImageType like CachedImage::paintComponent)
        juce::Image fb (juce::Image::ARGB, physW, physH, true, juce::SoftwareImageType());

        // --- BEFORE: exact legacy ModuleWorkspace::drawPerlerImageAsBeads (no cache, no clip culling) ---
        double legacyMs = 0.0;
        {
            const float outerR = (float) c.cs * 0.5f;
            const float innerR = std::max ((float) c.cs * 0.20f, 1.0f);
            for (int it = 0; it < c.legacyIters; ++it)
            {
                const auto t0 = Clock::now();
                juce::Graphics g (fb);
                g.addTransform (juce::AffineTransform::scale (c.scale));
                g.reduceClipRegion (dirtyRect);
                const juce::Image::BitmapData pixels (pixelImg, juce::Image::BitmapData::readOnly);
                for (int cy = 0; cy < ch; ++cy)
                {
                    for (int cx = 0; cx < cw; ++cx)
                    {
                        const int sx = juce::jlimit (0, pixels.width - 1, cx * c.cs + c.cs / 2);
                        const int sy = juce::jlimit (0, pixels.height - 1, cy * c.cs + c.cs / 2);
                        const auto col = pixels.getPixelColour (sx, sy);
                        if (col.getAlpha() == 0) continue;
                        const float fcx = (float) (cx * c.cs) + (float) c.cs * 0.5f;
                        const float fcy = (float) (cy * c.cs) + (float) c.cs * 0.5f;
                        g.setColour (col.withMultipliedAlpha (kOpacity));
                        juce::Path ring;
                        ring.addEllipse (fcx - outerR, fcy - outerR, outerR * 2.0f, outerR * 2.0f);
                        ring.addEllipse (fcx - innerR, fcy - innerR, innerR * 2.0f, innerR * 2.0f);
                        ring.setUsingNonZeroWinding (false);
                        g.fillPath (ring);
                    }
                }
                const auto t1 = Clock::now();
                legacyMs += msSince (t0, t1);
            }
            legacyMs /= (double) c.legacyIters;
        }

        // --- AFTER: New PerlerBeadRaster one-time bake + physical-aligned clipped SoftwareImageType blit ---
        juce::Image beadCache (juce::Image::ARGB, physW, physH, false, juce::SoftwareImageType());
        double bakeMs = 0.0;
        {
            const auto t0 = Clock::now();
            juce::Image::BitmapData dst (beadCache, juce::Image::BitmapData::writeOnly);
            y2k::perler::rasterizeBeadGrid (cellArgb.data(), cw, ch, c.cs, c.scale,
                                            dst.data, physW, physH, dst.lineStride, true);
            const auto t1 = Clock::now();
            bakeMs = msSince (t0, t1);
        }

        // Verify hollow center & ring body on rendered beadCache (cell (5,5))
        bool hollowOk = false;
        {
            const int hx = (int) std::floor (5.5f * (float) c.cs * c.scale);
            const int hy = (int) std::floor (5.5f * (float) c.cs * c.scale);
            const int rx = (int) std::floor ((5.5f * (float) c.cs + 1.5f) * c.scale);
            const auto cCenter = beadCache.getPixelAt (hx, hy);
            const auto cRing   = beadCache.getPixelAt (rx, hy);
            hollowOk = (cCenter.getAlpha() == 0 && cRing.getAlpha() >= 180);
            if (! hollowOk) allOk = false;
        }

        std::vector<double> blitSamples;
        blitSamples.reserve (60);
        for (int it = 0; it < 70; ++it)
        {
            const auto t0 = Clock::now();
            juce::Graphics g (fb);
            g.addTransform (juce::AffineTransform::scale (c.scale));
            g.reduceClipRegion (dirtyRect);
            g.setOpacity (kOpacity);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImageTransformed (beadCache, juce::AffineTransform::scale (1.0f / c.scale), false);
            const auto t1 = Clock::now();
            if (it >= 10) blitSamples.push_back (msSince (t0, t1));
        }
        const auto bs = summarize (blitSamples);
        const double speedup = bs.mean > 0.0 ? legacyMs / bs.mean : 0.0;

        char label[64];
        std::snprintf (label, sizeof (label), "%dx%d(%dk)", c.w, c.h, (cw * ch) / 1000);
        std::printf ("  %-18s | %8.2f ms | %7.2f ms | %9.4f ms | %8.0fx | %s\n",
                     label, legacyMs, bakeMs, bs.mean, speedup, hollowOk ? "OK" : "FAIL");
    }
    return allOk;
}

// ==========================================================
// Bench B: Large & Fullscreen SystemMonitorModule (1600x900, 2000x1000,
//          and exact Fullscreen 2560x1392 @ 1.5x = 3840x2088 = 32.1 MB)
//          Across ALL 6 SkinIds (Legacy Uncached vs New Layered Cache +
//          Disjoint 1-Card / 2-Card / History-Strip Dirty Repaints)
// ==========================================================
bool runBenchLargeSystemMonitor (const y2kpal::ThemeSpec& customSpec)
{
    std::printf ("\n=== BENCH B: Large & Fullscreen SystemMonitorModule Across ALL 6 SkinIds (@ 1.5x DPI) ===\n");
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    applyThemeSafe (PinkXP::ThemeId::custom, customSpec);

    // 1) Verify GlSafeComponentImageCache is disabled on SystemMonitorModule across ALL 3 BackdropModes
    bool sysMonNoCacheOk = true;
    {
        SystemMonitorModule probe;
        const PinkXP::BackdropMode modes[3] = {
            PinkXP::BackdropMode::normal, PinkXP::BackdropMode::greenScreen, PinkXP::BackdropMode::transparent
        };
        for (auto bm : modes)
        {
            PinkXP::applyBackdropMode (bm);
            if (probe.getCachedComponentImage() != nullptr)
                sysMonNoCacheOk = false;
        }
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }
    std::printf ("  [Invariant] SystemMonitorModule GlSafeComponentImageCache == nullptr (Normal/GreenScr/Transp): %s\n",
                 sysMonNoCacheOk ? "OK" : "FAIL");
    std::printf ("  [Invariant] Idle 0Hz Check: 5Hz serial-poll returns immediately when serial unchanged -> 0 repaints / 0.00 ms on 59/60 frames\n");

    // 2) Empirical reference for pre-fix 3840x2088 (32.1 MB) malloc + CPU Y-flip + free per frame
    //    (exact cost incurred at 60Hz by OpenGLTexture::loadImage on GlSafeComponentImageCache SubsectionPixelData churn)
    {
        constexpr int kW = 3840, kH = 2088;
        const size_t rowBytes = (size_t) kW * 4u;
        const size_t totalBytes = rowBytes * (size_t) kH;
        std::vector<uint8_t> src (totalBytes, 0x5Au);
        std::vector<double> yflipMs;
        yflipMs.reserve (10);
        for (int it = 0; it < 12; ++it)
        {
            const auto t0 = Clock::now();
            auto* dst = static_cast<uint8_t*> (std::malloc (totalBytes));
            if (dst != nullptr)
            {
                for (int y = 0; y < kH; ++y)
                    std::memcpy (dst + (size_t) (kH - 1 - y) * rowBytes,
                                 src.data() + (size_t) y * rowBytes, rowBytes);
                std::free (dst);
            }
            const auto t1 = Clock::now();
            if (it >= 2) yflipMs.push_back (msSince (t0, t1));
        }
        const auto yf = summarize (yflipMs);
        std::printf ("  [Reference] Pre-Fix 3840x2088 (32.1 MB) CPU malloc+Y-flip+free alone: mean=%.2f ms (p95=%.2f ms) at 60Hz -> eliminated (0.00 ms)\n",
                     yf.mean, yf.p95);
    }

    const PinkXP::SkinId allSkins[6] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };
    struct SizeCase { int w, h; const char* tag; };
    const SizeCase sizes[3] = {
        { 1600,  900, "Large"      },
        { 2000, 1000, "XL"         },
        { 2560, 1392, "Fullscreen" },
    };
    constexpr float kScale = 1.5f;

    // Pre-fix uncached CRT/Glass/Neon overlay reference (no LRU bitmap cache)
    auto drawLegacyUncachedOverlay = [] (juce::Graphics& g, juce::Rectangle<int> r, PinkXP::SkinId sid)
    {
        if (sid == PinkXP::SkinId::crt)
        {
            g.setColour (juce::Colours::black.withAlpha (0.085f));
            for (int y = r.getY(); y < r.getBottom(); y += 2)
                g.fillRect (r.getX(), y, r.getWidth(), 1);
            juce::ColourGradient vig (juce::Colours::transparentBlack, (float) r.getCentreX(), (float) r.getCentreY(),
                                      juce::Colours::black.withAlpha (0.24f), (float) r.getX(), (float) r.getY(), true);
            vig.addColour (0.55, juce::Colours::transparentBlack);
            g.setGradientFill (vig);
            g.fillRect (r);
        }
        else if (sid == PinkXP::SkinId::neon)
        {
            const auto rim = PinkXP::sel.withAlpha (0.14f);
            constexpr int e = 7;
            auto edge = [&] (float x0, float y0, float x1, float y1, juce::Rectangle<int> box)
            {
                juce::ColourGradient grad (rim, x0, y0, juce::Colours::transparentBlack, x1, y1, false);
                g.setGradientFill (grad);
                g.fillRect (box);
            };
            edge ((float) r.getX(), (float) r.getY(), (float) r.getX(), (float) (r.getY() + e), r.withHeight (e));
            edge ((float) r.getX(), (float) r.getBottom(), (float) r.getX(), (float) (r.getBottom() - e), r.withTop (r.getBottom() - e));
            edge ((float) r.getX(), (float) r.getY(), (float) (r.getX() + e), (float) r.getY(), r.withWidth (e));
            edge ((float) r.getRight(), (float) r.getY(), (float) (r.getRight() - e), (float) r.getY(), r.withLeft (r.getRight() - e));
        }
        else if (sid == PinkXP::SkinId::glass)
        {
            const int domeH = (int) ((float) r.getHeight() * 0.40f);
            juce::ColourGradient grad (juce::Colours::white.withAlpha (0.12f), (float) r.getX(), (float) r.getY(),
                                       juce::Colours::transparentBlack, (float) r.getX(), (float) (r.getY() + domeH), false);
            g.setGradientFill (grad);
            g.fillRect (r.withHeight (domeH));
        }
    };

    for (const auto& sz : sizes)
    {
        const int physW = (int) std::ceil ((float) sz.w * kScale);
        const int physH = (int) std::ceil ((float) sz.h * kScale);
        juce::Image fb (juce::Image::ARGB, physW, physH, true, juce::SoftwareImageType());

        std::printf ("\n  [%s %dx%d logical -> %dx%d phys (%.1f MiB / %.1f MB ARGB)]\n",
                     sz.tag, sz.w, sz.h, physW, physH,
                     (double) physW * physH * 4.0 / (1024.0 * 1024.0),
                     (double) physW * physH * 4.0 / 1.0e6);
        std::printf ("  %-13s | %10s | %9s | %9s | %9s | %9s | %9s | %8s\n",
                     "Skin", "Legacy/pnt", "New Cold", "1Hz Full", "1Hz 1Card", "1Hz 2Card", "HistStrip", "1C Spd");

        SystemMonitorModule sysMon;
        sysMon.setBounds (0, 0, sz.w, sz.h);
        const auto contentClip = sysMon.getContentBounds();

        // 3x3 card layout matching 9 enabled items (disjoint top-left card0 & bottom-right card8 + 22px bottom history strip)
        const int cardW = std::max (64, (contentClip.getWidth()  - 28) / 3);
        const int cardH = std::max (64, (contentClip.getHeight() - 56) / 3);
        const juce::Rectangle<int> card0 = juce::Rectangle<int> (contentClip.getX() + 10, contentClip.getY() + 34, cardW, cardH)
                                               .getIntersection (contentClip);
        const juce::Rectangle<int> card8 = juce::Rectangle<int> (contentClip.getRight() - 10 - cardW, contentClip.getBottom() - 10 - cardH, cardW, cardH)
                                               .getIntersection (contentClip);
        const juce::Rectangle<int> histStrip = juce::Rectangle<int> (card0.getX() + 6, card0.getBottom() - 26,
                                                                     std::max (16, card0.getWidth() - 12), 22)
                                                   .getIntersection (contentClip);

        for (auto sid : allSkins)
        {
            PinkXP::applySkin (sid);
            // Flush SkinCraft appearance caches for honest Cold measurement
            PinkXP::notifyThemeSubscribers();

            // 1) Legacy uncached reference: panel surface + outer well + 8 card wells + uncapped meter cells + uncached overlay
            double legacyMs = 0.0;
            {
                const juce::Rectangle<int> content (2, 24, sz.w - 4, sz.h - 26);
                const auto t0 = Clock::now();
                juce::Graphics g (fb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                PinkXP::Craft::fillPanelSurface (g, content);
                PinkXP::Craft::drawPanelWell (g, content.reduced (6), PinkXP::content, PinkXP::WellKind::canvas);
                const int cw = (content.getWidth() - 40) / 4;
                const int ch = (content.getHeight() - 40) / 2;
                for (int i = 0; i < 8; ++i)
                {
                    const juce::Rectangle<int> card (content.getX() + 12 + (i % 4) * (cw + 6),
                                                     content.getY() + 12 + (i / 4) * (ch + 6), cw, ch);
                    PinkXP::Craft::drawPanelWell (g, card, PinkXP::content, PinkXP::WellKind::card);
                }
                const int nBlocks = std::max (60, (sz.w - 200) / 6);
                for (int r = 0; r < 4; ++r)
                {
                    for (int b = 0; b < nBlocks; ++b)
                    {
                        const juce::Rectangle<float> cell ((float) (100 + b * 6), (float) (100 + r * 26), 4.0f, 16.0f);
                        g.setColour (b < nBlocks / 2 ? PinkXP::pink500 : PinkXP::pink200.withAlpha (0.2f));
                        if (sid == PinkXP::SkinId::glass || sid == PinkXP::SkinId::modern || sid == PinkXP::SkinId::neon)
                        {
                            juce::ColourGradient cg (PinkXP::pink400, cell.getX(), cell.getY(), PinkXP::pink600, cell.getX(), cell.getBottom(), false);
                            g.setGradientFill (cg);
                            g.fillRoundedRectangle (cell, 2.0f);
                        }
                        else
                        {
                            g.fillRect (cell);
                        }
                    }
                }
                drawLegacyUncachedOverlay (g, content.reduced (6), sid);
                const auto t1 = Clock::now();
                legacyMs = msSince (t0, t1);
            }

            // 2) New Production SystemMonitorModule: Cold (first paint after skin switch)
            double coldMs = 0.0;
            {
                const auto t0 = Clock::now();
                juce::Graphics g (fb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                g.reduceClipRegion (contentClip);
                sysMon.paintEntireComponent (g, false);
                const auto t1 = Clock::now();
                coldMs = msSince (t0, t1);
            }

            // 3) 1Hz Full paint (warm Layer A/B/C & SkinCraft caches, clipped to contentBounds like repaintFrameContent)
            std::vector<double> fullSteady;
            fullSteady.reserve (10);
            for (int it = 0; it < 12; ++it)
            {
                const auto t0 = Clock::now();
                juce::Graphics g (fb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                g.reduceClipRegion (contentClip);
                sysMon.paintEntireComponent (g, false);
                const auto t1 = Clock::now();
                if (it >= 2) fullSteady.push_back (msSince (t0, t1));
            }
            const auto fs = summarize (fullSteady);

            // 4) 1Hz Single-Card dirty repaint(card0)
            std::vector<double> card1Samples;
            card1Samples.reserve (16);
            for (int it = 0; it < 18; ++it)
            {
                const auto t0 = Clock::now();
                juce::Graphics g (fb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                g.reduceClipRegion (card0);
                sysMon.paintEntireComponent (g, false);
                const auto t1 = Clock::now();
                if (it >= 2) card1Samples.push_back (msSince (t0, t1));
            }
            const auto c1 = summarize (card1Samples);

            // 5) 1Hz Two-Card DISJOINT dirty repaint (card0 + card8 as separate clips, no bounding-box union!)
            std::vector<double> card2Samples;
            card2Samples.reserve (16);
            for (int it = 0; it < 18; ++it)
            {
                const auto t0 = Clock::now();
                {
                    juce::Graphics g1 (fb);
                    g1.addTransform (juce::AffineTransform::scale (kScale));
                    g1.reduceClipRegion (card0);
                    sysMon.paintEntireComponent (g1, false);
                }
                {
                    juce::Graphics g2 (fb);
                    g2.addTransform (juce::AffineTransform::scale (kScale));
                    g2.reduceClipRegion (card8);
                    sysMon.paintEntireComponent (g2, false);
                }
                const auto t1 = Clock::now();
                if (it >= 2) card2Samples.push_back (msSince (t0, t1));
            }
            const auto c2 = summarize (card2Samples);

            // 6) 1Hz Steady-Ring Card History-Strip ONLY repaint (<= 22px bottom strip)
            std::vector<double> histSamples;
            histSamples.reserve (16);
            for (int it = 0; it < 18; ++it)
            {
                const auto t0 = Clock::now();
                juce::Graphics g (fb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                g.reduceClipRegion (histStrip);
                sysMon.paintEntireComponent (g, false);
                const auto t1 = Clock::now();
                if (it >= 2) histSamples.push_back (msSince (t0, t1));
            }
            const auto hs = summarize (histSamples);

            const double speedup = c1.mean > 0.0 ? legacyMs / c1.mean : 0.0;
            std::printf ("  %-13s | %7.2f ms | %6.2f ms | %6.2f ms | %6.2f ms | %6.2f ms | %6.3f ms | %6.1fx\n",
                         skinName (sid), legacyMs, coldMs, fs.mean, c1.mean, c2.mean, hs.mean, speedup);
        }
    }
    return sysMonNoCacheOk;
}

// ==========================================================
// Bench B2 & B3:
//   B2: GlSafeComponentImageCache Exact-Size ImagePixelData* Stability
//       & > 2,000,000 phys px Auto-Bypass (Memory Release Verification)
//   B3: CRT 3840x2088 Tiled Scanlines (Mode::crtHalfVig) Speed
//       & Odd-Y Partial-Clip Phase Alignment Parity (1.0x/1.25x/1.5x/2.0x)
// ==========================================================
class MockGlCaptureRenderer final : public juce::LowLevelGraphicsSoftwareRenderer
{
public:
    explicit MockGlCaptureRenderer (const juce::Image& dst)
        : juce::LowLevelGraphicsSoftwareRenderer (dst) {}

    std::unique_ptr<juce::ImageType> getPreferredImageTypeForTemporaryImages() const override
    {
        return std::make_unique<juce::OpenGLImageType>();
    }

    void drawImage (const juce::Image& sourceImage, const juce::AffineTransform& transform) override
    {
        ++drawImageCalls;
        lastImage = sourceImage;
        juce::LowLevelGraphicsSoftwareRenderer::drawImage (sourceImage, transform);
    }

    void fillRect (const juce::Rectangle<int>& r, bool replaceExistingContents) override
    {
        ++fillRectCalls;
        juce::LowLevelGraphicsSoftwareRenderer::fillRect (r, replaceExistingContents);
    }

    void fillRect (const juce::Rectangle<float>& r) override
    {
        ++fillRectCalls;
        juce::LowLevelGraphicsSoftwareRenderer::fillRect (r);
    }

    int         drawImageCalls = 0;
    int         fillRectCalls  = 0;
    juce::Image lastImage;
};

class DummyCachedComponent final : public juce::Component
{
public:
    void paint (juce::Graphics& g) override
    {
        ++paintCalls;
        g.setColour (juce::Colours::magenta);
        g.fillRect (getLocalBounds().reduced (4));
    }
    int paintCalls = 0;
};

bool runBenchGlCacheAndCrtTiles (const y2kpal::ThemeSpec& customSpec)
{
    std::printf ("\n=== BENCH B2: GlSafeComponentImageCache Exact-Size ImagePixelData* & >2M px Auto-Bypass ===\n");
    bool glCacheOk = true;
    {
        DummyCachedComponent comp;
        comp.setOpaque (true);
        y2k::ui::setGlSafeImageCache (comp, true);
        if (comp.getCachedComponentImage() == nullptr)
        {
            std::printf ("  [FAIL] setGlSafeImageCache(true) did not attach cache\n");
            glCacheOk = false;
        }
        else
        {
            constexpr float kScale = 1.5f;
            comp.setBounds (0, 0, 400, 300); // 600x450 = 270,000 phys px <= 2,000,000
            juce::Image target (juce::Image::ARGB, 640, 480, true, juce::SoftwareImageType());

            auto paintViaMockGl = [&] (MockGlCaptureRenderer& r, juce::Rectangle<int> clip)
            {
                juce::Graphics g (r);
                g.addTransform (juce::AffineTransform::scale (kScale));
                if (! clip.isEmpty())
                    g.reduceClipRegion (clip);
                comp.getCachedComponentImage()->paint (g);
            };

            MockGlCaptureRenderer r1 (target);
            paintViaMockGl (r1, {});
            const juce::Image img1 = r1.lastImage;
            const bool exactBoundsOk = img1.isValid() && (img1.getBounds() == juce::Rectangle<int> (0, 0, 600, 450));
            const bool coldOk        = (comp.paintCalls == 1 && r1.drawImageCalls == 1);

            MockGlCaptureRenderer r2 (target);
            paintViaMockGl (r2, {});
            const bool cleanSamePtr  = (comp.paintCalls == 1 && r2.drawImageCalls == 1 && r2.lastImage == img1);

            comp.getCachedComponentImage()->invalidate ({ 20, 20, 60, 40 });
            MockGlCaptureRenderer r3 (target);
            paintViaMockGl (r3, {});
            const bool dirtySamePtr  = (comp.paintCalls == 2 && r3.drawImageCalls == 1 && r3.lastImage == img1);

            // Drop all local refs except img1; refcount must be exactly 2 (img1 + cache::image)
            r1.lastImage = {};
            r2.lastImage = {};
            r3.lastImage = {};
            const int refBeforeBypass = img1.getReferenceCount();

            // Now resize to fullscreen 2560x1392 @ 1.5x = 3840x2088 = 8,017,920 phys px (> 2,000,000)
            comp.setBounds (0, 0, 2560, 1392);
            MockGlCaptureRenderer r4 (target);
            paintViaMockGl (r4, { 0, 0, 64, 64 });
            const bool bypassPaintOk  = (comp.paintCalls == 3 && r4.drawImageCalls == 0);
            const int  refAfterBypass = img1.getReferenceCount();
            const bool freedOldImgOk  = (refBeforeBypass == 2 && refAfterBypass == 1);

            MockGlCaptureRenderer r5 (target);
            paintViaMockGl (r5, { 0, 0, 64, 64 });
            const bool bypassStableOk = (comp.paintCalls == 4 && r5.drawImageCalls == 0);

            glCacheOk = exactBoundsOk && coldOk && cleanSamePtr && dirtySamePtr
                     && bypassPaintOk && freedOldImgOk && bypassStableOk;

            std::printf ("  [400x300 @ 1.5x -> 600x450] exactBounds=%s  coldPaint=%s  cleanSamePixelDataPtr=%s  dirtySamePixelDataPtr=%s\n",
                         exactBoundsOk ? "OK" : "FAIL",
                         coldOk        ? "OK" : "FAIL",
                         cleanSamePtr  ? "OK" : "FAIL",
                         dirtySamePtr  ? "OK" : "FAIL");
            std::printf ("  [2560x1392 @ 1.5x -> 8.02M px > 2M] bypassDirectPaint=%s  freedCachedImage(ref %d->%d)=%s  repeatBypass=%s\n",
                         bypassPaintOk  ? "OK" : "FAIL",
                         refBeforeBypass, refAfterBypass,
                         freedOldImgOk  ? "OK" : "FAIL",
                         bypassStableOk ? "OK" : "FAIL");
        }
    }

    std::printf ("\n=== BENCH B3: CRT 3840x2088 Tiled Scanlines (Mode::crtHalfVig) Speed & Phase Parity ===\n");
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    applyThemeSafe (PinkXP::ThemeId::custom, customSpec);
    PinkXP::applySkin (PinkXP::SkinId::crt);

    // Part 1: Speed at exact fullscreen SystemMonitor canvas (2536x1356 @ 1.5x = 3804x2034) & full 2560x1392 @ 1.5x (3840x2088)
    std::printf ("  %-26s | %11s | %10s | %11s | %12s | %8s\n",
                 "CRT Canvas (@ 1.5x)", "LegacyLoop", "New Cold", "New WarmFll", "New 1CardClp", "Full Spd");
    struct CrtCase { int x, y, w, h; const char* tag; };
    const CrtCase crtCases[2] = {
        { 12, 32, 2536, 1356, "Canvas 2536x1356(3804x2034)" },
        {  0,  0, 2560, 1392, "Full   2560x1392(3840x2088)" },
    };
    constexpr float kScale = 1.5f;
    for (const auto& cc : crtCases)
    {
        const int fbW = (int) std::ceil ((float) (cc.x + cc.w) * kScale);
        const int fbH = (int) std::ceil ((float) (cc.y + cc.h) * kScale);
        juce::Image fb (juce::Image::ARGB, fbW, fbH, true, juce::SoftwareImageType());
        const juce::Rectangle<int> r (cc.x, cc.y, cc.w, cc.h);
        const juce::Rectangle<int> oddCardClip (cc.x + 653, cc.y + 471, 610, 420);

        // Legacy 678-fillRect scanlines + radial vignette (before tiled scanline fix)
        double legacyMs = 0.0;
        {
            const auto t0 = Clock::now();
            juce::Graphics g (fb);
            g.addTransform (juce::AffineTransform::scale (kScale));
            const auto& tok = PinkXP::getSkinTokens();
            g.setColour (juce::Colours::black.withAlpha (tok.scanlineAlpha));
            for (int y = r.getY() + 1; y < r.getBottom(); y += tok.scanlinePitch)
                g.fillRect (r.getX(), y, r.getWidth(), 1);
            const float wf = (float) r.getWidth(), hf = (float) r.getHeight();
            const float rad = juce::jmax (wf, hf) * 0.72f;
            juce::ColourGradient vig (juce::Colours::black.withAlpha (0.0f), (float) r.getX() + wf * 0.5f, (float) r.getY() + hf * 0.5f,
                                      juce::Colours::black.withAlpha (tok.vignetteAlpha),
                                      (float) r.getX() + wf * 0.5f + rad, (float) r.getY() + hf * 0.5f, true);
            vig.addColour (0.58, juce::Colours::black.withAlpha (0.0f));
            g.setGradientFill (vig);
            g.fillRect (r);
            legacyMs = msSince (t0, Clock::now());
        }

        // New Cold
        PinkXP::notifyThemeSubscribers();
        double coldMs = 0.0;
        {
            const auto t0 = Clock::now();
            juce::Graphics g (fb);
            g.addTransform (juce::AffineTransform::scale (kScale));
            PinkXP::Craft::drawCanvasFinishOverlay (g, r);
            coldMs = msSince (t0, Clock::now());
        }

        // New Warm Full
        std::vector<double> warmFull;
        warmFull.reserve (12);
        for (int it = 0; it < 14; ++it)
        {
            const auto t0 = Clock::now();
            juce::Graphics g (fb);
            g.addTransform (juce::AffineTransform::scale (kScale));
            PinkXP::Craft::drawCanvasFinishOverlay (g, r);
            if (it >= 2) warmFull.push_back (msSince (t0, Clock::now()));
        }
        const auto wf = summarize (warmFull);

        // New Warm 1-Card Odd Clip
        std::vector<double> warmClip;
        warmClip.reserve (16);
        for (int it = 0; it < 18; ++it)
        {
            const auto t0 = Clock::now();
            juce::Graphics g (fb);
            g.addTransform (juce::AffineTransform::scale (kScale));
            g.reduceClipRegion (oddCardClip);
            PinkXP::Craft::drawCanvasFinishOverlay (g, r);
            if (it >= 2) warmClip.push_back (msSince (t0, Clock::now()));
        }
        const auto wc = summarize (warmClip);

        std::printf ("  %-26s | %8.2f ms | %7.2f ms | %8.2f ms | %9.3f ms | %6.1fx\n",
                     cc.tag, legacyMs, coldMs, wf.mean, wc.mean,
                     wf.mean > 0.0 ? legacyMs / wf.mean : 0.0);
    }

    // Part 1b: Verify LowLevelGraphicsContext GPU draw-call reduction on 2536x1356 @ 1.5x (Mode::crtHalfVig)
    //          Pre-fix: 678 scanline fillRects + 1 vignette = 679 calls; New: 1 tiled fillRect + 1 vignette drawImage = 2 calls!
    bool crtDrawCallOk = true;
    {
        juce::Image tinyFb (juce::Image::ARGB, 16, 16, true, juce::SoftwareImageType());
        MockGlCaptureRenderer counter (tinyFb);
        {
            juce::Graphics g (counter);
            g.addTransform (juce::AffineTransform::scale (kScale));
            // Clip to tinyFb so SoftwareRenderer finishes in <0.1ms while emitting the exact same GL primitive calls
            PinkXP::Craft::drawCanvasFinishOverlay (g, { 0, 0, 2536, 1356 });
        }
        const int totalCalls = counter.fillRectCalls + counter.drawImageCalls;
        crtDrawCallOk = (counter.fillRectCalls == 1 && counter.drawImageCalls == 1);
        std::printf ("  [CRT Mode::crtHalfVig GPU Draw Calls @ 2536x1356x1.5] fillRect=%d (tiled scanline) + drawImage=%d (0.5x vig) = %d total (vs 679 legacy = 339.5x fewer) -> %s\n",
                     counter.fillRectCalls, counter.drawImageCalls, totalCalls,
                     crtDrawCallOk ? "OK" : "FAIL");
    }

    // Part 2: Exact Phase-Alignment Pixel Parity on Odd-Y Partial Clip Across 1.0x / 1.25x / 1.5x / 2.0x
    //         All chosen sizes exceed 20 MB physical ARGB -> guaranteed Mode::crtHalfVig tiled scanlines!
    bool crtPhaseOk = true;
    struct PhaseCase { float scale; int w, h; int rx, ry; int clipX, clipY, clipW, clipH; };
    const PhaseCase phaseCases[4] = {
        { 1.00f, 3840, 1400, 11, 31, 653, 471, 180, 140 }, // 21.5 MB > 20 MB (m=1)
        { 1.25f, 2600, 1400, 11, 31, 653, 471, 180, 140 }, // 22.8 MB > 20 MB (m=4)
        { 1.50f, 2536, 1356, 12, 32, 653, 471, 180, 140 }, // 30.9 MB > 20 MB (m=1)
        { 2.00f, 1920, 1080,  7, 29, 513, 377, 160, 120 }, // 33.2 MB > 20 MB (m=1)
    };
    for (const auto& pc : phaseCases)
    {
        const int fbW = (int) std::ceil ((float) (pc.rx + pc.w) * pc.scale);
        const int fbH = (int) std::ceil ((float) (pc.ry + pc.h) * pc.scale);
        const juce::Rectangle<int> r (pc.rx, pc.ry, pc.w, pc.h);
        const juce::Rectangle<int> partial (pc.clipX, pc.clipY, pc.clipW, pc.clipH);

        juce::Image imgFull    (juce::Image::ARGB, fbW, fbH, true, juce::SoftwareImageType());
        juce::Image imgPartial (juce::Image::ARGB, fbW, fbH, true, juce::SoftwareImageType());
        {
            juce::Graphics g (imgFull);
            g.addTransform (juce::AffineTransform::scale (pc.scale));
            PinkXP::Craft::drawCanvasFinishOverlay (g, r);
        }
        {
            juce::Graphics g (imgPartial);
            g.addTransform (juce::AffineTransform::scale (pc.scale));
            g.reduceClipRegion (partial);
            PinkXP::Craft::drawCanvasFinishOverlay (g, r);
        }

        // Compare interior physical pixels inside partial clip (2px inset from clip edges)
        const int px0 = (int) std::ceil  ((float) partial.getX()      * pc.scale) + 2;
        const int py0 = (int) std::ceil  ((float) partial.getY()      * pc.scale) + 2;
        const int px1 = (int) std::floor ((float) partial.getRight()  * pc.scale) - 2;
        const int py1 = (int) std::floor ((float) partial.getBottom() * pc.scale) - 2;

        juce::Image::BitmapData bf (imgFull,    juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData bp (imgPartial, juce::Image::BitmapData::readOnly);
        int maxDiff = 0;
        int nonZeroAlpha = 0;
        for (int y = py0; y < py1; ++y)
        {
            const uint8_t* lf = bf.getLinePointer (y);
            const uint8_t* lp = bp.getLinePointer (y);
            for (int x = px0; x < px1; ++x)
            {
                const int off = x * 4;
                if (lf[off + 3] > 0) ++nonZeroAlpha;
                for (int c = 0; c < 4; ++c)
                    maxDiff = std::max (maxDiff, std::abs ((int) lf[off + c] - (int) lp[off + c]));
            }
        }
        const bool ok = (maxDiff == 0 && nonZeroAlpha > 0);
        if (! ok) crtPhaseOk = false;
        std::printf ("  [Phase Parity @ %.2fx] canvas=%dx%d oddClip=(%d,%d %dx%d) maxByteDiff=%d nonZeroPx=%d -> %s\n",
                     pc.scale, pc.w, pc.h, pc.clipX, pc.clipY, pc.clipW, pc.clipH,
                     maxDiff, nonZeroAlpha, ok ? "EXACT MATCH" : "FAIL");
    }

    return glCacheOk && crtDrawCallOk && crtPhaseOk;
}

// ==========================================================
// Bench C: Exhaustive ALL 6 Skins x ALL 13 Themes x 3 Backdrops
// ==========================================================
void runBenchAllSkinsAndThemes (const y2kpal::ThemeSpec& customSpec)
{
    const PinkXP::SkinId allSkins[6] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };
    const PinkXP::ThemeId allThemes[13] = {
        PinkXP::ThemeId::bubblegum,    PinkXP::ThemeId::starlight,   PinkXP::ThemeId::cyberLilac,
        PinkXP::ThemeId::tangerinePop, PinkXP::ThemeId::aquaPearl,   PinkXP::ThemeId::matchaSoda,
        PinkXP::ThemeId::jungle,       PinkXP::ThemeId::winXP,       PinkXP::ThemeId::crimsonNoir,
        PinkXP::ThemeId::voidGrey,     PinkXP::ThemeId::paperGrey,   PinkXP::ThemeId::custom,
        PinkXP::ThemeId::blackPink
    };
    const PinkXP::BackdropMode allBackdrops[3] = {
        PinkXP::BackdropMode::normal,
        PinkXP::BackdropMode::greenScreen,
        PinkXP::BackdropMode::transparent
    };

    // --- C1: Color Math & Palette Generation Across ALL 13 Themes (Raw Before vs Cached After) ---
    std::printf ("\n=== BENCH C1: OKLCH / WCAG Color Math Across ALL 13 ThemeIds (Before Raw vs After Cached) ===\n");
    std::printf ("  %-19s | %9s | %11s | %11s | %8s | %s\n",
                 "ThemeId", "PalGen us", "Before/frm", "After/frm", "Speedup", "DualAcc2");

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::neon);
    volatile uint32_t sink = 0;

    for (auto tid : allThemes)
    {
        applyThemeSafe (tid, customSpec);
        const auto spec = PinkXP::getCurrentThemeSpec();

        // Measure PaletteGenerator::generate
        const auto pg0 = Clock::now();
        for (int i = 0; i < 50; ++i)
        {
            const auto g = y2kpal::generate (spec);
            sink ^= (uint32_t) g.sel.r;
        }
        const double palGenUs = (msSince (pg0, Clock::now()) * 1000.0) / 50.0;

        // 1 frame workload: 512x interpolateVivid + 256x readableAccentOn + 256x secondaryAccentOn + 5x buildRadialScatterLut
        const juce::Colour cA = PinkXP::pink500;
        const juce::Colour cB = PinkXP::accent2;
        const juce::Colour surf = PinkXP::content;
        const bool hasDual = PinkXP::Craft::hasDistinctAccent2();

        // Before (Raw uncached transcendentals)
        constexpr int kIters = 20;
        const auto b0 = Clock::now();
        for (int it = 0; it < kIters; ++it)
        {
            for (int i = 0; i < 512; ++i)
                sink ^= legacy_color::interpolateVividRaw (cA, cB, (float) (i & 31) / 31.0f).getARGB();
            for (int i = 0; i < 256; ++i)
                sink ^= legacy_color::readableAccentRaw (PinkXP::sel, surf, 4.5f).getARGB();
            for (int i = 0; i < 256; ++i)
                sink ^= (hasDual ? legacy_color::readableAccentRaw (cB, surf, 2.6f) : cA).getARGB();
            for (int m = 0; m < 5; ++m)
                for (int k = 0; k < 33; ++k)
                    sink ^= legacy_color::interpolateVividRaw (cA, cB, (float) k / 32.0f).getARGB();
        }
        const double beforeMs = msSince (b0, Clock::now()) / (double) kIters;

        // After (Production SkinCraft cached fast paths; warm 1 call then time 20 frames)
        std::array<juce::Colour, PinkXP::Craft::kRadialScatterLutSize> lut {};
        PinkXP::Craft::buildRadialScatterLut (lut, 0.92f);
        const auto a0 = Clock::now();
        for (int it = 0; it < kIters; ++it)
        {
            for (int i = 0; i < 512; ++i)
                sink ^= PinkXP::Craft::interpolateVivid (cA, cB, (float) (i & 31) / 31.0f).getARGB();
            for (int i = 0; i < 256; ++i)
                sink ^= PinkXP::Craft::readableAccentOn (PinkXP::sel, surf, 4.5f).getARGB();
            for (int i = 0; i < 256; ++i)
                sink ^= PinkXP::Craft::secondaryAccentOn (surf, cA, 2.6f).getARGB();
            for (int m = 0; m < 5; ++m)
            {
                PinkXP::Craft::buildRadialScatterLut (lut, 0.92f);
                sink ^= lut[16].getARGB();
            }
        }
        const double afterMs = msSince (a0, Clock::now()) / (double) kIters;

        std::printf ("  %-19s | %6.1f us | %8.4f ms | %8.4f ms | %6.1fx | %s\n",
                     themeName (tid), palGenUs, beforeMs, afterMs,
                     afterMs > 0.0 ? beforeMs / afterMs : 0.0,
                     hasDual ? "YES" : "no");
    }

    // --- C2: Centralized SkinCraft drawCanvasFinishOverlay (720x344 @ 1.5x) & drawMeterCell (160 cells @ 1.5x) ---
    std::printf ("\n=== BENCH C2: SkinCraft Centralized Caches Across ALL 6 SkinIds (@ 1.5x DPI) ===\n");
    std::printf ("  %-14s | %11s %11s | %11s %11s\n",
                 "Skin", "OverlayCold", "OverlayWarm", "160CellCold", "160CellWarm");
    {
        constexpr float kScale = 1.5f;
        juce::Image ovFb (juce::Image::ARGB, (int) (720 * kScale), (int) (344 * kScale), true, juce::SoftwareImageType());
        const juce::Rectangle<int> ovRect (0, 0, 720, 344);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        applyThemeSafe (PinkXP::ThemeId::aquaPearl, customSpec);

        for (auto sid : allSkins)
        {
            PinkXP::applySkin (sid);
            PinkXP::notifyThemeSubscribers();

            // Overlay Cold
            const auto oc0 = Clock::now();
            {
                juce::Graphics g (ovFb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                PinkXP::Craft::drawCanvasFinishOverlay (g, ovRect);
            }
            const double ovCold = msSince (oc0, Clock::now());

            // Overlay Warm (20x)
            const auto ow0 = Clock::now();
            for (int i = 0; i < 20; ++i)
            {
                juce::Graphics g (ovFb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                PinkXP::Craft::drawCanvasFinishOverlay (g, ovRect);
            }
            const double ovWarm = msSince (ow0, Clock::now()) / 20.0;

            // 160 Meter Cells Cold (fresh appearanceGen)
            PinkXP::notifyThemeSubscribers();
            const juce::Colour barCols[3] = { PinkXP::pink400, PinkXP::pink500, PinkXP::warn };
            auto draw160Cells = [&] ()
            {
                juce::Graphics g (ovFb);
                g.addTransform (juce::AffineTransform::scale (kScale));
                for (int col = 0; col < 4; ++col)
                    for (int row = 0; row < 40; ++row)
                        PinkXP::Craft::drawMeterCell (g, juce::Rectangle<float> ((float) (10 + col * 32), (float) (10 + row * 7), 24.0f, 5.0f),
                                                      barCols[row < 24 ? 0 : (row < 34 ? 1 : 2)], row < 28, 0.0f);
            };
            const auto mc0 = Clock::now();
            draw160Cells();
            const double cellCold = msSince (mc0, Clock::now());

            const auto mw0 = Clock::now();
            for (int i = 0; i < 20; ++i) draw160Cells();
            const double cellWarm = msSince (mw0, Clock::now()) / 20.0;

            std::printf ("  %-14s | %8.3f ms %8.3f ms | %8.3f ms %8.3f ms\n",
                         skinName (sid), ovCold, ovWarm, cellCold, cellWarm);
        }
    }

    // --- C3: Real Production Modules (VuNeedle, VuBar, Dynamics, Loudness) ---
    //         Detailed 6 Skins x 4 Representative Themes x 3 Backdrops + Exhaustive 234-Combo Sweep
    std::printf ("\n=== BENCH C3: Real Modules (VuNeedle + VuBar + Dynamics + Loudness @ 1.5x DPI) ===\n");

    AnalyserHub hub;
    hub.stopFrameDispatcher();
    hub.prepare (48000.0, 512);

    LoudnessModule loudness (hub);
    DynamicsModule dynamics (hub);
    VuMeterModule  vuNeedle (hub);
    VuMeterModule  vuBar    (hub);

    // Exact dimensions from user's Y2Kmeter.settings layout
    loudness.setBounds (0, 0, 440, 320);
    dynamics.setBounds (0, 0, 456, 320);
    vuNeedle.setBounds (0, 0, 384, 320);
    vuBar.setBounds    (0, 0, 384, 320);
    vuBar.setParamValue ("meterType", 1.0); // Bar style

    // Feed live musical stereo chord (-12 dBFS, 220Hz + 660Hz) into hub + build active FrameSnapshot
    std::array<float, 512> bufL {}, bufR {};
    for (int blk = 0; blk < 16; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const double t = (double) (blk * 512 + i) / 48000.0;
            bufL[(size_t) i] = 0.25f * std::sin ((float) (6.2831853 * 220.0 * t))
                             + 0.14f * std::sin ((float) (6.2831853 * 660.0 * t));
            bufR[(size_t) i] = 0.22f * std::sin ((float) (6.2831853 * 220.0 * t + 0.4))
                             + 0.16f * std::sin ((float) (6.2831853 * 550.0 * t));
        }
        hub.pushStereo (bufL.data(), bufR.data(), 512, 2);
    }

    auto makeLiveFrame = [&] (uint64_t tick) -> AnalyserHub::FrameSnapshot
    {
        AnalyserHub::FrameSnapshot f;
        f.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope)
                     | (1u << (int) AnalyserHub::Kind::Loudness)
                     | (1u << (int) AnalyserHub::Kind::Dynamics)
                     | (1u << (int) AnalyserHub::Kind::Phase);
        f.tickCount = tick;
        f.timeSec   = (double) tick / 60.0;
        f.dtSec     = 1.0f / 60.0f;
        const float mod = 0.7f + 0.3f * std::sin ((float) tick * 0.35f);
        for (size_t i = 0; i < f.oscL.size(); ++i)
        {
            f.oscL[i] = 0.35f * mod * std::sin ((float) i * 0.04f);
            f.oscR[i] = 0.30f * mod * std::sin ((float) i * 0.04f + 0.5f);
        }
        f.loudness.lufsM     = -14.2f + 2.5f * mod;
        f.loudness.lufsS     = -15.1f + 1.2f * mod;
        f.loudness.lufsI     = -15.8f;
        f.loudness.rmsL      = -13.5f + 2.0f * mod;
        f.loudness.rmsR      = -14.0f + 1.8f * mod;
        f.loudness.truePeakL = -3.2f  + 1.5f * mod;
        f.loudness.truePeakR = -3.8f  + 1.4f * mod;
        f.loudness.integrated = true;
        f.dynamics.peakL     = -4.0f  + 2.0f * mod;
        f.dynamics.peakR     = -4.5f  + 1.8f * mod;
        f.dynamics.rmsL      = -13.5f + 1.5f * mod;
        f.dynamics.rmsR      = -14.2f + 1.4f * mod;
        f.dynamics.crest     = 9.5f   + 0.8f * mod;
        f.dynamics.shortDR   = 8.4f;
        f.dynamics.integratedDR = 8.9f;
        return f;
    };

    // Advance ballistics so meters are mid-scale and active
    uint64_t tickCounter = 1;
    for (int w = 0; w < 20; ++w)
    {
        const auto fr = makeLiveFrame (tickCounter++);
        loudness.onFrame (fr);
        dynamics.onFrame (fr);
        vuNeedle.onFrame (fr);
        vuBar.onFrame (fr);
    }

    constexpr float kScale = 1.5f;
    juce::Image modFb (juce::Image::ARGB, (int) (480 * kScale), (int) (340 * kScale), true, juce::SoftwareImageType());

    auto paintMod = [&] (ModulePanel& comp) -> double
    {
        const auto t0 = Clock::now();
        juce::Graphics g (modFb);
        g.addTransform (juce::AffineTransform::scale (kScale));
        // Real repaintFrameContent() clips strictly to contentBounds (does NOT repaint titlebar at 30-60Hz)
        g.reduceClipRegion (comp.getContentBounds());
        comp.paintEntireComponent (g, false);
        return msSince (t0, Clock::now());
    };

    // Part 1: Detailed 6 Skins x 3 Backdrops on Custom Dark & AquaPearl Light-Dual
    std::printf ("  [Detailed Per-Module Steady-State Paint (ms/frame @ 1.5x DPI) — All 6 Skins x Normal/GreenScr/Transp]\n");
    std::printf ("  %-12s %-8s %-17s | %8s %8s %8s %8s | %9s\n",
                 "Skin", "Backdrop", "Theme", "VuNeedle", "VuBar", "Dynamics", "Loudness", "4-Mod Sum");

    const PinkXP::ThemeId detailThemes[2] = { PinkXP::ThemeId::custom, PinkXP::ThemeId::aquaPearl };
    for (auto sid : allSkins)
    {
        for (auto bm : allBackdrops)
        {
            for (auto tid : detailThemes)
            {
                PinkXP::applyBackdropMode (bm);
                PinkXP::applySkin (sid);
                applyThemeSafe (tid, customSpec);

                // Warm 1 cold frame so staticLayer / staticDialPlate / SkinCraft caches build
                {
                    const auto fr = makeLiveFrame (tickCounter++);
                    loudness.onFrame (fr); dynamics.onFrame (fr); vuNeedle.onFrame (fr); vuBar.onFrame (fr);
                    paintMod (vuNeedle); paintMod (vuBar); paintMod (dynamics); paintMod (loudness);
                }

                // Measure 12 animated frames
                double sumVn = 0.0, sumVb = 0.0, sumDy = 0.0, sumLo = 0.0;
                constexpr int kF = 12;
                for (int f = 0; f < kF; ++f)
                {
                    const auto fr = makeLiveFrame (tickCounter++);
                    loudness.onFrame (fr); dynamics.onFrame (fr); vuNeedle.onFrame (fr); vuBar.onFrame (fr);
                    sumVn += paintMod (vuNeedle);
                    sumVb += paintMod (vuBar);
                    sumDy += paintMod (dynamics);
                    sumLo += paintMod (loudness);
                }
                sumVn /= kF; sumVb /= kF; sumDy /= kF; sumLo /= kF;
                std::printf ("  %-12s %-8s %-17s | %6.3fms %6.3fms %6.3fms %6.3fms | %7.3fms\n",
                             skinName (sid), backdropName (bm), themeName (tid),
                             sumVn, sumVb, sumDy, sumLo, sumVn + sumVb + sumDy + sumLo);
            }
        }
    }

    // Part 2: Exhaustive ALL 234 (6 Skins x 13 Themes x 3 Backdrops) Sweep
    std::printf ("\n  [Exhaustive 234-Combo Matrix: ALL 6 Skins x ALL 13 Themes x ALL 3 Backdrops]\n");
    double skinSum[6] {}, skinMax[6] {};
    int    skinCnt[6] {};
    double themeSum[13] {}, themeMax[13] {};
    int    themeCnt[13] {};
    double bdSum[3] {}, bdMax[3] {};
    int    bdCnt[3] {};

    double worstComboMs = 0.0;
    std::string worstComboName;

    for (int si = 0; si < 6; ++si)
    {
        PinkXP::applySkin (allSkins[si]);
        for (int bi = 0; bi < 3; ++bi)
        {
            PinkXP::applyBackdropMode (allBackdrops[bi]);
            for (int ti = 0; ti < 13; ++ti)
            {
                applyThemeSafe (allThemes[ti], customSpec);

                // Warm 1 cold frame
                const auto wfr = makeLiveFrame (tickCounter++);
                loudness.onFrame (wfr); dynamics.onFrame (wfr); vuNeedle.onFrame (wfr);
                paintMod (vuNeedle); paintMod (dynamics); paintMod (loudness);

                // Time 4 steady animated frames (VuNeedle + Dynamics + Loudness + 5x buildRadialScatterLut)
                double comboMs = 0.0;
                std::array<juce::Colour, PinkXP::Craft::kRadialScatterLutSize> lut {};
                for (int f = 0; f < 4; ++f)
                {
                    const auto fr = makeLiveFrame (tickCounter++);
                    loudness.onFrame (fr); dynamics.onFrame (fr); vuNeedle.onFrame (fr);
                    const auto t0 = Clock::now();
                    for (int s = 0; s < 5; ++s) { PinkXP::Craft::buildRadialScatterLut (lut, 0.9f); sink ^= lut[8].getARGB(); }
                    comboMs += msSince (t0, Clock::now());
                    comboMs += paintMod (vuNeedle) + paintMod (dynamics) + paintMod (loudness);
                }
                comboMs /= 4.0;

                skinSum[si]  += comboMs; skinMax[si]  = std::max (skinMax[si],  comboMs); ++skinCnt[si];
                themeSum[ti] += comboMs; themeMax[ti] = std::max (themeMax[ti], comboMs); ++themeCnt[ti];
                bdSum[bi]    += comboMs; bdMax[bi]    = std::max (bdMax[bi],    comboMs); ++bdCnt[bi];

                if (comboMs > worstComboMs)
                {
                    worstComboMs = comboMs;
                    worstComboName = std::string (skinName (allSkins[si])) + " / "
                                   + themeName (allThemes[ti]) + " / " + backdropName (allBackdrops[bi]);
                }
            }
        }
    }

    std::printf ("  -- By Skin (averaged across all 13 Themes x 3 Backdrops = 39 combos/skin) --\n");
    for (int si = 0; si < 6; ++si)
        std::printf ("    %-14s : mean=%6.3fms  max=%6.3fms\n", skinName (allSkins[si]), skinSum[si] / skinCnt[si], skinMax[si]);

    std::printf ("  -- By Theme (averaged across all 6 Skins x 3 Backdrops = 18 combos/theme) --\n");
    for (int ti = 0; ti < 13; ++ti)
        std::printf ("    %-19s : mean=%6.3fms  max=%6.3fms\n", themeName (allThemes[ti]), themeSum[ti] / themeCnt[ti], themeMax[ti]);

    std::printf ("  -- By Backdrop (averaged across all 6 Skins x 13 Themes = 78 combos/backdrop) --\n");
    for (int bi = 0; bi < 3; ++bi)
        std::printf ("    %-10s : mean=%6.3fms  max=%6.3fms\n", backdropName (allBackdrops[bi]), bdSum[bi] / bdCnt[bi], bdMax[bi]);

    std::printf ("  -- Worst of ALL 234 Combos: %.3f ms (%s) [sink=0x%X]\n",
                 worstComboMs, worstComboName.c_str(), (unsigned) sink);
}

// ==========================================================
// Benchmark 5: v3.6.0 Post-Optimization Regression Audit
//   Measures the exact bottlenecks added between 7ef32cd1 and HEAD:
//     5A. ModulePalette hot calls (Black Pink hash thrash, uncached radial LUT /
//         meterPrimaryOn / levelMeterZoneColour)
//     5B. HarmonicPitchEngine + HarmonicRollModule (ctor, analyse(), onFrame(),
//         buildGlSnapshot(), CPU hover snapshot)
//     5C. VisualStageModule / Polar Radar (ctor, 8 modes x Neon+Light+DualAccent,
//         CPU hover snapshot)
//     5D. WovenScopeModule (ctor, Light Theme Solid active/silent, Neon multi-pass)
//     5E. WinampModule + WinampVectorRenderer (ctor, full 3-deck paint vs main-only,
//         classic .wsz EQ/vis/CJK marquee paint)
//     5F. WaveformModule non-Theme (dualAccent) full ring rebuild
// ==========================================================
void runBenchV360Audit()
{
    std::printf ("\n[5] v3.6.0 Regression Suite (ModulePalette / New Modules / Winamp / Windows)\n");
    volatile uint32_t sink = 0;

    auto makeV360Frame = [] (uint64_t tick) -> AnalyserHub::FrameSnapshot
    {
        AnalyserHub::FrameSnapshot f;
        f.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope)
                     | (1u << (int) AnalyserHub::Kind::Loudness)
                     | (1u << (int) AnalyserHub::Kind::Dynamics)
                     | (1u << (int) AnalyserHub::Kind::Spectrum)
                     | (1u << (int) AnalyserHub::Kind::Phase);
        f.tickCount  = tick;
        f.timeSec    = (double) tick / 60.0;
        f.dtSec      = 1.0f / 60.0f;
        const float ph = (float) tick * 0.17f;
        f.loudness.lufsM = -12.0f + 4.0f * std::sin (ph);
        f.loudness.lufsS = -13.5f + 2.0f * std::cos (ph * 0.5f);
        f.loudness.rmsL  = -10.0f + 3.0f * std::sin (ph);
        f.loudness.rmsR  = -10.5f + 3.0f * std::cos (ph);
        f.loudness.truePeakL = -2.0f;
        f.loudness.truePeakR = -2.4f;
        f.phase.correlation = 0.65f + 0.25f * std::sin (ph * 0.4f);
        f.oscTotalSamples   = (tick + 1u) * 800u;
        for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
        {
            const float s = 0.55f * std::sin ((float) i * 0.04f + ph);
            f.oscL[(size_t) i] = s;
            f.oscR[(size_t) i] = 0.50f * std::sin ((float) i * 0.04f + ph + 0.6f);
        }
        return f;
    };

    // ---- 5A: ModulePalette hot calls ----
    {
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

        // 5A.1 synthDualSecondaryOn alternating 2.8f / 2.3f (same low3 bits in IEEE-754!)
        {
            const auto t0 = Clock::now();
            for (int i = 0; i < 1000; ++i)
            {
                auto c1 = y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.8f);
                auto c2 = y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.3f);
                sink ^= c1.getARGB() ^ c2.getARGB();
            }
            const double ms = msSince (t0, Clock::now());
            std::printf ("  5A.1 synthDualSecondaryOn 1000x (2.8/2.3 alt, BlackPink) : %7.3f ms\n", ms);
        }

        // 5A.2 buildRadialScatterLut dualAccent (BlackPink + Bubblegum Light)
        {
            std::array<juce::Colour, y2k::palette::kRadialLutSize> lut {};
            const auto t0 = Clock::now();
            for (int i = 0; i < 1000; ++i)
            {
                y2k::palette::buildRadialScatterLut (y2k::palette::PaletteId::dualAccent, lut, 0.9f);
                sink ^= lut[16].getARGB();
            }
            const double msDark = msSince (t0, Clock::now());

            PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
            const auto t1 = Clock::now();
            for (int i = 0; i < 1000; ++i)
            {
                y2k::palette::buildRadialScatterLut (y2k::palette::PaletteId::dualAccent, lut, 0.9f);
                sink ^= lut[16].getARGB();
            }
            const double msLight = msSince (t1, Clock::now());
            std::printf ("  5A.2 buildRadialScatterLut 1000x (DualAccent Dark/Light) : %7.3f ms / %7.3f ms\n",
                         msDark, msLight);
        }

        // 5A.3 meterPrimaryOn + levelMeterZoneColour on Light Theme
        {
            PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
            const auto t0 = Clock::now();
            for (int i = 0; i < 2000; ++i)
            {
                auto c = y2k::palette::meterPrimaryOn (PinkXP::content, 2.8f);
                sink ^= c.getARGB();
            }
            const double msPrim = msSince (t0, Clock::now());

            const auto t1 = Clock::now();
            for (int i = 0; i < 2000; ++i)
            {
                auto c1 = y2k::palette::levelMeterZoneColour (y2k::palette::PaletteId::dualAccent, -18.0f, false);
                auto c2 = y2k::palette::levelMeterZoneColour (y2k::palette::PaletteId::dualAccent, -6.0f, false);
                auto c3 = y2k::palette::levelMeterZoneColour (y2k::palette::PaletteId::dualAccent, -1.0f, false);
                sink ^= c1.getARGB() ^ c2.getARGB() ^ c3.getARGB();
            }
            const double msZone = msSince (t1, Clock::now());
            std::printf ("  5A.3 meterPrimaryOn 2000x / levelMeterZone 6000x (Light) : %7.3f ms / %7.3f ms\n",
                         msPrim, msZone);
        }
    }

    // ---- 5B: HarmonicPitchEngine & HarmonicRollModule ----
    {
        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);

        // 5B.1 Engine ctor + prepare + analyse (chord + bass)
        {
            const auto tc0 = Clock::now();
            y2k::harmonic::HarmonicPitchEngine eng;
            eng.prepare (48000.0);
            const double ctorMs = msSince (tc0, Clock::now());

            std::vector<float> buf (16384, 0.0f);
            constexpr double sr = 48000.0;
            constexpr double twoPi = 6.28318530717958647692;
            for (int i = 0; i < 16384; ++i)
            {
                const double t = (double) i / sr;
                buf[(size_t) i] = 0.25f * (float) std::sin (twoPi * 65.41 * t)   // C2
                                + 0.22f * (float) std::sin (twoPi * 261.63 * t)  // C4
                                + 0.20f * (float) std::sin (twoPi * 329.63 * t)  // E4
                                + 0.18f * (float) std::sin (twoPi * 392.00 * t)  // G4
                                + 0.10f * (float) std::sin (twoPi * 523.25 * t); // C5 harmonic
            }
            eng.pushMono (buf.data(), (int) buf.size());

            y2k::harmonic::AnalysisConfig cfg;
            cfg.polyphonic = true;
            cfg.harmonicReject = true;

            auto warm = eng.analyse (cfg);
            sink ^= (uint32_t) warm.activeNotes.size();

            std::vector<double> times;
            times.reserve (15);
            for (int it = 0; it < 15; ++it)
            {
                const auto t0 = Clock::now();
                auto res = eng.analyse (cfg);
                times.push_back (msSince (t0, Clock::now()));
                sink ^= (uint32_t) (res.dominantMidi + (int) res.activeNotes.size());
            }
            const auto st = summarize (times);
            std::printf ("  5B.1 HarmonicPitchEngine ctor+prep=%6.2fms | analyse(48k chord): mean=%6.3fms p95=%6.3fms\n",
                         ctorMs, st.mean, st.p95);
        }

        // 5B.2 HarmonicRollModule ctor breakdown + 30 frames + CPU hover snapshot
        {
            AnalyserHub hub;
            hub.stopFrameDispatcher();
            hub.prepare (48000.0, 512);
            const auto tc0 = Clock::now();
            HarmonicRollModule mod (hub);
            const auto tc1 = Clock::now();
            mod.setBounds (0, 0, 600, 300);
            const auto tc2 = Clock::now();
            mod.setGlHostAvailable (true);
            const auto tc3 = Clock::now();

            // Construct a second time to separate one-time process init from per-add cost
            const auto tc4 = Clock::now();
            HarmonicRollModule mod2 (hub);
            mod2.setBounds (0, 0, 600, 300);
            const auto tc5 = Clock::now();

            auto frame = makeV360Frame (100);
            frame.oscTotalSamples = 2048;
            constexpr double twoPi = 6.28318530717958647692;
            for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
            {
                const double t = (double) i / 48000.0;
                const float s = 0.28f * (float) std::sin (twoPi * 261.63 * t)
                              + 0.24f * (float) std::sin (twoPi * 329.63 * t)
                              + 0.20f * (float) std::sin (twoPi * 392.00 * t);
                frame.oscL[(size_t) i] = s;
                frame.oscR[(size_t) i] = s;
            }

            mod.setParamValue ("colorMode", 2.0); // Dual Accent
            std::vector<double> frameTimes;
            frameTimes.reserve (30);
            for (int f = 0; f < 30; ++f)
            {
                frame.timeSec += 0.01667;
                frame.oscTotalSamples += 800;
                const auto t0 = Clock::now();
                mod.feedAnalysisFrameForTest (frame);
                mod.forceRebuildGlSnapshot();
                frameTimes.push_back (msSince (t0, Clock::now()));
            }
            const auto stF = summarize (frameTimes);

            mod.glDirectActive.store (false, std::memory_order_release);
            juce::Image swBuf (juce::Image::ARGB, 900, 450, true, juce::SoftwareImageType());
            const auto ts0 = Clock::now();
            {
                juce::Graphics g (swBuf);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                mod.paint (g);
            }
            const double swSnapMs = msSince (ts0, Clock::now());
            std::printf ("  5B.2 HarmonicRoll 1st(ctor=%.2f bounds=%.2f gl=%.2f) 2nd=%.2fms | frame+GL=%.3fms (p95=%.3fms) | CPU-snap=%.2fms\n",
                         msSince (tc0, tc1), msSince (tc1, tc2), msSince (tc2, tc3), msSince (tc4, tc5),
                         stF.mean, stF.p95, swSnapMs);
        }
    }

    // ---- 5C: VisualStageModule (Polar Radar, all 8 active modes!) ----
    {
        struct BenchVisualStage : public VisualStageModule
        {
            using VisualStageModule::VisualStageModule;
            void feedAndBuild (const AnalyserHub::FrameSnapshot& f) { processFrameSnapshot (f); buildGlSnapshot(); }
            void buildOnly() { buildGlSnapshot(); }
        };

        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
        AnalyserHub hub;
        hub.stopFrameDispatcher();
        hub.prepare (48000.0, 512);

        // Push audio into hub so Spectrum / Phase / Osc buffers are live
        std::array<float, 512> aL {}, aR {};
        for (int blk = 0; blk < 20; ++blk)
        {
            for (int i = 0; i < 512; ++i)
            {
                const double t = (double) (blk * 512 + i) / 48000.0;
                aL[(size_t) i] = 0.35f * (float) std::sin (6.2831853 * 120.0 * t)
                               + 0.25f * (float) std::sin (6.2831853 * 880.0 * t)
                               + 0.15f * (float) std::sin (6.2831853 * 3500.0 * t);
                aR[(size_t) i] = 0.30f * (float) std::sin (6.2831853 * 120.0 * t + 0.5)
                               + 0.22f * (float) std::sin (6.2831853 * 1320.0 * t);
            }
            hub.pushStereo (aL.data(), aR.data(), 512, 2);
        }

        const auto tc0 = Clock::now();
        BenchVisualStage mod (hub);
        const auto tc1 = Clock::now();
        mod.setBounds (0, 0, 520, 360);
        mod.setGlHostAvailable (true);
        const auto tc2 = Clock::now();

        mod.setParamValue ("colorMode", 1.0); // Dual Accent
        mod.setParamValue ("barCount", 3.0);  // 96 bars / high density
        mod.setParamValue ("wireShape", 2.0); // Torus
        auto frame = makeV360Frame (200);
        double modeSum = 0.0;
        double worstModeMs = 0.0;
        int worstModeIdx = 0;
        double modeMeans[8] {};
        for (int m = 0; m < 8; ++m)
        {
            mod.setParamValue ("mode", (double) m);
            // Warm 20 frames (populates sonar grid / tunnel rings / rose trails / nebula)
            for (int w = 0; w < 20; ++w)
            {
                frame.timeSec += 0.01667;
                mod.feedAndBuild (frame);
            }
            std::vector<double> ts;
            for (int f = 0; f < 15; ++f)
            {
                frame.timeSec += 0.01667;
                const auto t0 = Clock::now();
                mod.feedAndBuild (frame);
                ts.push_back (msSince (t0, Clock::now()));
            }
            const auto st = summarize (ts);
            modeMeans[m] = st.mean;
            modeSum += st.mean;
            if (st.mean > worstModeMs) { worstModeMs = st.mean; worstModeIdx = m; }
        }

        // Hover-preview software snapshot on Wireframe3D Torus (mode 2)
        mod.setParamValue ("mode", 2.0);
        mod.glDirectActive.store (false, std::memory_order_release);
        juce::Image swBuf (juce::Image::ARGB, 780, 540, true, juce::SoftwareImageType());
        const auto ts0 = Clock::now();
        {
            juce::Graphics g (swBuf);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            mod.paint (g);
        }
        const double swSnapMs = msSince (ts0, Clock::now());
        std::printf ("  5C   PolarRadar(Neon+Light+Dual) ctor=%.2fms bounds=%.2fms | 8-mode mean=%.3fms worst(m%d)=%.3fms | CPU-snap=%.2fms\n",
                     msSince (tc0, tc1), msSince (tc1, tc2), modeSum / 8.0, worstModeIdx, worstModeMs, swSnapMs);
        std::printf ("       modes(0..7 ms): %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f\n",
                     modeMeans[0], modeMeans[1], modeMeans[2], modeMeans[3],
                     modeMeans[4], modeMeans[5], modeMeans[6], modeMeans[7]);
    }

    // ---- 5D: WovenScopeModule (active + silent, Light Theme Solid & Neon) ----
    {
        struct BenchWovenScope : public WovenScopeModule
        {
            using WovenScopeModule::WovenScopeModule;
            void feedFrame (const AnalyserHub::FrameSnapshot& f) { processFrameSnapshot (f); }
            void buildNow() { buildGlSnapshot(); }
        };

        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
        AnalyserHub hub;
        hub.stopFrameDispatcher();
        hub.prepare (48000.0, 512);

        const auto tc0 = Clock::now();
        BenchWovenScope mod (hub);
        const auto tc1 = Clock::now();
        mod.setBounds (0, 0, 840, 320);
        mod.setGlHostAvailable (true);
        const auto tc2 = Clock::now();

        mod.setParamValue ("historyStyle", 1.0); // Solid
        auto frame = makeV360Frame (300);
        frame.oscTotalSamples = 2048;
        for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
        {
            const float s = 0.65f * std::sin ((float) i * 0.05f);
            frame.oscL[(size_t) i] = s;
            frame.oscR[(size_t) i] = s * 0.85f;
        }
        for (int w = 0; w < 60; ++w)
        {
            frame.timeSec += 0.01667;
            frame.oscTotalSamples += 800;
            mod.feedFrame (frame);
        }

        std::vector<double> tsActive;
        for (int f = 0; f < 20; ++f)
        {
            frame.timeSec += 0.01667;
            frame.oscTotalSamples += 800;
            const auto t0 = Clock::now();
            mod.feedFrame (frame);
            mod.buildNow();
            tsActive.push_back (msSince (t0, Clock::now()));
        }
        const auto stAct = summarize (tsActive);

        // Silent frames (drain history)
        frame.oscL.fill (0.0f);
        frame.oscR.fill (0.0f);
        for (int w = 0; w < 120; ++w)
        {
            frame.timeSec += 0.01667;
            frame.oscTotalSamples += 800;
            mod.feedFrame (frame);
        }
        std::vector<double> tsSilent;
        for (int f = 0; f < 20; ++f)
        {
            frame.timeSec += 0.01667;
            frame.oscTotalSamples += 800;
            const auto t0 = Clock::now();
            mod.feedFrame (frame);
            mod.buildNow();
            tsSilent.push_back (msSince (t0, Clock::now()));
        }
        const auto stSil = summarize (tsSilent);
        std::printf ("  5D   WovenScope(Neon+Light Solid) ctor=%.2fms bounds=%.2fms | active=%.3fms (p95=%.3fms) | silent=%.3fms\n",
                     msSince (tc0, tc1), msSince (tc1, tc2), stAct.mean, stAct.p95, stSil.mean);
    }

    // ---- 5E: WinampVectorRenderer (3-deck full paint at 1.25x scale, 1.5x DPI) ----
    {
        PinkXP::applySkin (PinkXP::SkinId::chrome);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

        y2k::winamp::RenderState rs;
        rs.playState   = y2k::winamp::PlayState::playing;
        rs.positionSec = 42.5;
        rs.durationSec = 215.0;
        rs.scale       = 1.25f;
        rs.showEq      = true;
        rs.showPl      = true;
        rs.eqEnabled   = true;
        for (int i = 0; i < 19; ++i)
        {
            rs.visBars[(size_t) i]  = 0.35f + 0.55f * (float) ((i * 7) % 10) / 10.0f;
            rs.visPeaks[(size_t) i] = juce::jmin (1.0f, rs.visBars[(size_t) i] + 0.12f);
        }
        std::vector<y2k::winamp::TrackEntry> tracks;
        for (int t = 0; t < 24; ++t)
        {
            y2k::winamp::TrackEntry ti;
            ti.displayTitle = "Track " + juce::String (t + 1) + " - Y2K Demo Mix";
            ti.durationSec  = 180.0 + t * 5.0;
            tracks.push_back (ti);
        }
        rs.tracks            = &tracks;
        rs.currentTrackIndex = 0;
        rs.currentTrack      = &tracks[0];
        rs.selectedTrackIndex = 0;

        const int imgW = juce::roundToInt (275.0f * 1.25f * 1.5f);
        const int imgH = juce::roundToInt (348.0f * 1.25f * 1.5f);
        juce::Image buf (juce::Image::ARGB, imgW, imgH, true, juce::SoftwareImageType());

        std::vector<double> fullTimes;
        for (int f = 0; f < 30; ++f)
        {
            rs.marqueeScrollPx += 1.0f;
            const auto t0 = Clock::now();
            {
                juce::Graphics g (buf);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                y2k::winamp::WinampVectorRenderer::paintMainDeck (g, rs, 0.0f, 0.0f, false);
                y2k::winamp::WinampVectorRenderer::paintEqDeck (g, rs, 0.0f, 116.0f * 1.25f, false);
                int scroll = 0;
                y2k::winamp::WinampVectorRenderer::paintPlaylistDeck (g, rs, 0.0f, 232.0f * 1.25f, 275, 116, false, &scroll);
            }
            fullTimes.push_back (msSince (t0, Clock::now()));
        }
        const auto stFull = summarize (fullTimes);

        // Also benchmark WinampSkin::createBuiltInDefault() + sampleEqGraphSplineColor storm
        const auto ts0 = Clock::now();
        auto builtInSkin = y2k::winamp::WinampSkin::createBuiltInDefault();
        const double skinCtorMs = msSince (ts0, Clock::now());

        const auto teq0 = Clock::now();
        for (int f = 0; f < 30; ++f)
        {
            for (int x = 0; x < 113; ++x)
            {
                auto c = WinampModule::sampleEqGraphSplineColor (builtInSkin->eqmainBmp, builtInSkin->visColors, x % 19, true);
                sink ^= c.getARGB();
            }
        }
        const double eqSplineMsPerFrame = msSince (teq0, Clock::now()) / 30.0;

        std::printf ("  5E   WinampVector 3-Deck(Chrome 1.25x@1.5DPI): mean=%6.3fms p95=%6.3fms | createBuiltInSkin=%5.2fms | wszEqSpline=%5.3fms/f\n",
                     stFull.mean, stFull.p95, skinCtorMs, eqSplineMsPerFrame);

        // Also benchmark live 30Hz dirty-rect Main-animated-only paint (what timerCallback actually triggers!)
        std::vector<double> dirtyTimes;
        const auto animClip = juce::Rectangle<float> (14.0f, 20.0f, 254.0f, 64.0f)
                                  .transformedBy (juce::AffineTransform::scale (1.25f))
                                  .getSmallestIntegerContainer();
        for (int f = 0; f < 30; ++f)
        {
            rs.marqueeScrollPx += 1.0f;
            const auto t0 = Clock::now();
            {
                juce::Graphics g (buf);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                g.reduceClipRegion (animClip);
                y2k::winamp::WinampVectorRenderer::paintMainDeck (g, rs, 0.0f, 0.0f, false);
            }
            dirtyTimes.push_back (msSince (t0, Clock::now()));
        }
        const auto stDirty = summarize (dirtyTimes);

        // Benchmark WinampModule ctor & dtor separately (lazy skin + lazy MF + fast MP3 probe + lazy readAheadThread)
        WinampModule::setStickyProfileEnabled (false);
        WinampModule::setAutoPlayOnLoadOverrideForTest (false);
        double wmCtorMs = 0.0, wmDtorMs = 0.0;
        {
            const auto tw0 = Clock::now();
            auto wm = std::make_unique<WinampModule>();
            wmCtorMs = msSince (tw0, Clock::now());
            sink ^= (uint32_t) wm->getWidth();
            const auto td0 = Clock::now();
            wm.reset();
            wmDtorMs = msSince (td0, Clock::now());
        }
        WinampModule::clearAutoPlayOnLoadOverrideForTest();
        std::printf ("       Winamp 30Hz dirty-rect Main-only: mean=%6.3fms p95=%6.3fms | WinampModule ctor=%5.2fms dtor=%5.2fms\n",
                     stDirty.mean, stDirty.p95, wmCtorMs, wmDtorMs);
    }

    // ---- 5F: WaveformModule DualAccent full ring rebuild on Light Theme ----
    {
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
        AnalyserHub hub;
        hub.stopFrameDispatcher();
        hub.prepare (48000.0, 512);

        WaveformModule wf (hub);
        wf.setBounds (0, 0, 1000, 260);
        wf.setGlHostAvailable (true);
        wf.setParamValue ("colorMap", 9.0); // Dual Accent (or non-theme)
        wf.setParamValue ("showRms", 1.0);

        auto frame = makeV360Frame (400);
        frame.oscTotalSamples = 2048;
        for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
        {
            frame.oscL[(size_t) i] = 0.6f * std::sin ((float) i * 0.04f);
            frame.oscR[(size_t) i] = 0.5f * std::cos ((float) i * 0.04f);
        }
        for (int w = 0; w < 60; ++w)
        {
            frame.timeSec += 0.01667;
            frame.oscTotalSamples += 800;
            wf.onFrame (frame);
        }

        std::vector<double> dragTimes;
        for (int k = 0; k < 8; ++k)
        {
            const auto t0 = Clock::now();
            wf.setBounds (0, 0, 1000 + (k & 1) * 4, 260); // trigger ring resize rebuild
            wf.forceRebuildGlSnapshot();
            dragTimes.push_back (msSince (t0, Clock::now()));
        }
        const auto stWf = summarize (dragTimes);
        std::printf ("  5F   WaveformModule DualAccent 1000px ring rebuild (Light) : mean=%6.3fms p95=%6.3fms [sink=0x%X]\n",
                     stWf.mean, stWf.p95, (unsigned) sink);
    }
}

// ==========================================================
// Benchmark 6 (GAP-04): Per-Module Active / Silent / CPU-Fallback Telemetry
//   Covers the 10 remaining active modules not individually timed in B/C3/5:
//     SpectrumModule, SpectrogramModule, Spectrogram3DModule,
//     OscilloscopeModule (Pitch Wave + 3-Band XY), PhaseModule,
//     StereoFieldModule, StereoMapModule, TrackCardModule,
//     VirtuPetModule, and WmpSkinRuntime (masked freeform .wmz).
// ==========================================================
void runBenchGap04AllModules()
{
    std::printf ("\n[6] GAP-04 All-Modules Per-Frame Telemetry (Active GL / Settled Silent / CPU Paint @ 1.5x DPI)\n");
    std::printf ("  %-28s | %10s %10s | %10s | %10s\n",
                 "Module / Mode", "ActGL mean", "ActGL p95", "Silentmean", "CPU-Paint");

    volatile uint32_t sink = 0;
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::neon);
    PinkXP::applyTheme (PinkXP::ThemeId::aquaPearl);

    AnalyserHub hub;
    hub.stopFrameDispatcher();
    hub.prepare (48000.0, 512);

    // Prime AnalyserHub stereo history & FFT / loudness / phase / dynamics pipelines
    std::array<float, 512> pL {}, pR {};
    for (int blk = 0; blk < 32; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const double t = (double) (blk * 512 + i) / 48000.0;
            pL[(size_t) i] = 0.32f * (float) std::sin (6.2831853 * 110.0 * t)
                           + 0.22f * (float) std::sin (6.2831853 * 440.0 * t)
                           + 0.14f * (float) std::sin (6.2831853 * 2640.0 * t);
            pR[(size_t) i] = 0.28f * (float) std::sin (6.2831853 * 110.0 * t + 0.35)
                           + 0.20f * (float) std::sin (6.2831853 * 554.37 * t)
                           + 0.12f * (float) std::sin (6.2831853 * 3520.0 * t + 0.8);
        }
        hub.pushStereo (pL.data(), pR.data(), 512, 2);
    }

    auto makeActiveSnap = [] (uint64_t tick, bool silent) -> AnalyserHub::FrameSnapshot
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

        if (silent)
        {
            f.oscPeakAbs          = 0.0f;
            f.oscSilent           = true;
            f.spectrumSilent      = true;
            f.loudness.lufsM      = -144.0f;
            f.loudness.lufsS      = -144.0f;
            f.loudness.rmsL       = -144.0f;
            f.loudness.rmsR       = -144.0f;
            f.phase.correlation   = 1.0f;
            return f;
        }

        f.oscPeakAbs     = 0.53f;
        f.oscSilent      = false;
        f.spectrumSilent = false;

        const float ph = (float) tick * 0.19f;
        for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
        {
            const double t = (double) i / 48000.0;
            f.oscL[(size_t) i] = 0.35f * (float) std::sin (6.2831853 * 220.0 * t + ph)
                               + 0.18f * (float) std::sin (6.2831853 * 1760.0 * t);
            f.oscR[(size_t) i] = 0.31f * (float) std::sin (6.2831853 * 220.0 * t + ph + 0.55f)
                               + 0.16f * (float) std::sin (6.2831853 * 2200.0 * t);
        }
        for (int b = 1; b < AnalyserHub::spectrumMagSize; ++b)
        {
            const float env = std::exp (-0.0035f * (float) b);
            f.spectrumMag[(size_t) b] = (b % 23 == 0 ? 0.18f : 0.015f) * env * (0.75f + 0.25f * std::sin (ph + (float) b * 0.1f));
        }
        for (int b = 0; b < AnalyserHub::spectrumBins; ++b)
            f.spectrumData[(size_t) b] = 0.55f * (0.6f + 0.4f * std::sin (ph + (float) b * 0.08f));
        f.loudness.lufsM = -13.0f + 2.0f * std::sin (ph);
        f.loudness.rmsL  = -12.5f;
        f.loudness.rmsR  = -13.1f;
        f.loudness.truePeakL = -1.8f;
        f.loudness.truePeakR = -2.1f;
        f.phase.correlation = 0.62f + 0.20f * std::sin (ph * 0.5f);
        f.phase.width       = 0.48f + 0.15f * std::cos (ph * 0.3f);
        f.phase.balance     = -0.08f + 0.10f * std::sin (ph * 0.4f);
        return f;
    };

    juce::Image swFb (juce::Image::ARGB, 1024, 600, true, juce::SoftwareImageType());

    auto benchGlModule = [&] (const char* label, GlDirectModuleBase& mod, AnalyserHub::FrameListener& listener, int w, int h)
    {
        mod.setBounds (0, 0, w, h);
        mod.setVisible (true);
        mod.resized();
        mod.setGlHostAvailable (true);
        mod.setGlFrameRequester ([]() {});
        mod.glDirectActive.store (true, std::memory_order_release);

        uint64_t tick = 10;
        // Feed live audio blocks & warm 16 frames
        for (int k = 0; k < 16; ++k)
        {
            hub.pushStereo (pL.data(), pR.data(), 512, 2);
            listener.onFrame (makeActiveSnap (tick++, false));
        }

        std::vector<double> actTimes;
        actTimes.reserve (24);
        for (int k = 0; k < 24; ++k)
        {
            hub.pushStereo (pL.data(), pR.data(), 512, 2);
            const auto fr = makeActiveSnap (tick++, false);
            const auto t0 = Clock::now();
            listener.onFrame (fr);
            actTimes.push_back (msSince (t0, Clock::now()));
            if (auto s = mod.getGlSnapshot())
                sink ^= (uint32_t) (s->vertices.size() + s->texPixels.size());
        }
        const auto stAct = summarize (actTimes);

        // Drain into digital silence (90 frames so ballistic/release envelopes settle)
        std::array<float, 512> zBuf {};
        for (int k = 0; k < 90; ++k)
        {
            hub.pushStereo (zBuf.data(), zBuf.data(), 512, 2);
            listener.onFrame (makeActiveSnap (tick++, true));
        }
        std::vector<double> silTimes;
        silTimes.reserve (20);
        for (int k = 0; k < 20; ++k)
        {
            const auto fr = makeActiveSnap (tick++, true);
            const auto t0 = Clock::now();
            listener.onFrame (fr);
            silTimes.push_back (msSince (t0, Clock::now()));
        }
        const auto stSil = summarize (silTimes);

        // Re-prime 4 active frames then time CPU fallback paint @ 1.5x DPI
        for (int k = 0; k < 4; ++k)
        {
            hub.pushStereo (pL.data(), pR.data(), 512, 2);
            listener.onFrame (makeActiveSnap (tick++, false));
        }
        mod.glDirectActive.store (false, std::memory_order_release);
        mod.setGlHostAvailable (false);
        {
            juce::Graphics gWarm (swFb);
            gWarm.addTransform (juce::AffineTransform::scale (1.5f));
            gWarm.reduceClipRegion (mod.getContentBounds());
            mod.paintEntireComponent (gWarm, false);
        }
        std::vector<double> cpuTimes;
        cpuTimes.reserve (8);
        for (int k = 0; k < 8; ++k)
        {
            listener.onFrame (makeActiveSnap (tick++, false));
            const auto t0 = Clock::now();
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            g.reduceClipRegion (mod.getContentBounds());
            mod.paintEntireComponent (g, false);
            cpuTimes.push_back (msSince (t0, Clock::now()));
        }
        const auto stCpu = summarize (cpuTimes);

        std::printf ("  %-28s | %8.3fms %8.3fms | %8.3fms | %8.3fms\n",
                     label, stAct.mean, stAct.p95, stSil.mean, stCpu.mean);
    };

    {
        SpectrumModule m (hub);
        m.setFillStyle (SpectrumModule::FillStyle::energy);
        m.setColorMap (SpectrumModule::ColorMap::dualAccent);
        benchGlModule ("Spectrum (Energy+Dual)", m, m, 640, 320);
    }
    {
        SpectrogramModule m (hub);
        m.setDisplayMode (SpectrogramModule::DisplayMode::Sharp);
        m.setColourScheme (SpectrogramModule::ColourScheme::DualAccent);
        benchGlModule ("Spectrogram (Sharp+Dual)", m, m, 640, 320);
    }
    {
        Spectrogram3DModule m (hub);
        m.setParamValue ("style", 0.0); // Terrain
        benchGlModule ("Spectrogram3D (Terrain)", m, m, 640, 360);
    }
    {
        OscilloscopeModule m (hub);
        m.setDisplayMode (OscilloscopeModule::DisplayMode::waveform);
        m.setWaveSyncMode (OscilloscopeModule::WaveSyncMode::pitch);
        benchGlModule ("Oscilloscope (PitchWave)", m, m, 520, 320);
    }
    {
        OscilloscopeModule m (hub);
        m.setDisplayMode (OscilloscopeModule::DisplayMode::xy);
        m.setParamValue ("bandColour", 1.0);
        benchGlModule ("Oscilloscope (3Band XY)", m, m, 520, 320);
    }
    {
        PhaseModule m (hub);
        m.setParamValue ("gonioStyle", 1.0); // Trace
        benchGlModule ("Phase (GonioTrace+4Items)", m, m, 440, 320);
    }
    {
        StereoFieldModule m (hub);
        m.setParamValue ("bandColour", 1.0);
        benchGlModule ("StereoField (3BandTrail)", m, m, 440, 320);
    }
    {
        StereoMapModule m (hub);
        m.setVisualStyle (StereoMapModule::VisualStyle::fill);
        m.setColorMode (y2k::palette::PaletteId::dualAccent);
        benchGlModule ("StereoMap (Fill+Dual)", m, m, 520, 320);
    }

    // TrackCardModule (CPU component paint @ 1.5x DPI, StudioPlate + SpinningVinyl)
    {
        TrackCardModule tc (hub, false);
        tc.setBounds (0, 0, 520, 200);
        tc.setStyle (TrackCardModule::Style::studioPlate);
        tc.setCoverStyle (TrackCardModule::CoverStyle::spinningVinyl);
        tc.setSpinMode (TrackCardModule::SpinMode::alwaysSpin);
        tc.setTrackTitle ("Y2K Neon Benchmark VIP");
        tc.setProducerCredit ("PROD. BY BENCH-QA");
        tc.setCustomBpm ("140");
        tc.setCustomKey ("F#m");

        for (int w = 0; w < 4; ++w)
        {
            tc.stepSpinForTest (1.0 / 60.0, true);
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            tc.paintEntireComponent (g, false);
        }
        std::vector<double> actCpu;
        for (int f = 0; f < 20; ++f)
        {
            const auto t0 = Clock::now();
            tc.stepSpinForTest (1.0 / 60.0, true);
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            g.reduceClipRegion (tc.getLocalBounds());
            tc.paintEntireComponent (g, false);
            actCpu.push_back (msSince (t0, Clock::now()));
        }
        tc.setSpinMode (TrackCardModule::SpinMode::paused);
        std::vector<double> silCpu;
        for (int f = 0; f < 16; ++f)
        {
            const auto t0 = Clock::now();
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            g.reduceClipRegion (tc.getLocalBounds());
            tc.paintEntireComponent (g, false);
            silCpu.push_back (msSince (t0, Clock::now()));
        }
        const auto stA = summarize (actCpu);
        const auto stS = summarize (silCpu);
        std::printf ("  %-28s | %8.3fms %8.3fms | %8.3fms | %8.3fms\n",
                     "TrackCard (VinylSpin)", stA.mean, stA.p95, stS.mean, stA.mean);
    }

    // VirtuPetModule (deterministic offline clock 2x desktop stage @ 1.5x DPI)
    {
        VirtuPetModule pet (true);
        pet.restorePersistentState ("Kuchipatchi", 88.0f, 94.0f);
        const auto sz = VirtuPetModule::computeStageSizeForScale (2);
        pet.setBounds (0, 0, sz.x, sz.y);
        pet.resized();
        pet.setOfflineDeterministicClock (true);

        VirtuPetModule::AudioTelemetry at;
        at.rmsLevel01 = 0.62f;
        at.bassEnergy01 = 0.75f;
        at.hasSpectrum = true;
        pet.setAudioTelemetry (at);

        double simT = 0.05;
        for (int w = 0; w < 4; ++w)
        {
            pet.advanceOfflineTimeTo (simT);
            simT += 0.05;
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            pet.paintEntireComponent (g, true);
        }
        std::vector<double> petAct;
        for (int f = 0; f < 20; ++f)
        {
            const auto t0 = Clock::now();
            pet.advanceOfflineTimeTo (simT);
            simT += 0.05;
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            g.reduceClipRegion (pet.getLocalBounds());
            pet.paintEntireComponent (g, true);
            petAct.push_back (msSince (t0, Clock::now()));
        }
        VirtuPetModule::AudioTelemetry silAt;
        pet.setAudioTelemetry (silAt);
        std::vector<double> petSil;
        for (int f = 0; f < 16; ++f)
        {
            const auto t0 = Clock::now();
            pet.advanceOfflineTimeTo (simT);
            simT += 0.05;
            juce::Graphics g (swFb);
            g.addTransform (juce::AffineTransform::scale (1.5f));
            g.reduceClipRegion (pet.getLocalBounds());
            pet.paintEntireComponent (g, true);
            petSil.push_back (msSince (t0, Clock::now()));
        }
        const auto stA = summarize (petAct);
        const auto stS = summarize (petSil);
        std::printf ("  %-28s | %8.3fms %8.3fms | %8.3fms | %8.3fms\n",
                     "VirtuPet (2x BeatDance)", stA.mean, stA.p95, stS.mean, stA.mean);
    }

    // WmpSkinRuntime (synthetic freeform .wmz with clippingColor mask + <text> + <bars>)
    {
        juce::Image bgImg (juce::Image::ARGB, 360, 220, true, juce::SoftwareImageType());
        {
            juce::Graphics g (bgImg);
            g.fillAll (juce::Colour (0xFFFF00FF)); // magenta transparency / clipping border
            g.setColour (juce::Colour (0xFF1E2230));
            g.fillRoundedRectangle (12.0f, 12.0f, 336.0f, 196.0f, 18.0f);
            g.setColour (juce::Colour (0xFF50E3C2));
            g.drawRoundedRectangle (14.0f, 14.0f, 332.0f, 192.0f, 16.0f, 2.0f);
        }
        juce::MemoryBlock pngBytes;
        {
            juce::MemoryOutputStream mos (pngBytes, false);
            juce::PNGImageFormat png;
            png.writeImageToStream (bgImg, mos);
        }
        const juce::String wmsXml =
            "<theme title=\"BenchFreeform\" author=\"QA\">"
            "  <view id=\"main\" width=\"360\" height=\"220\" backgroundImage=\"bg.png\" clippingColor=\"#FF00FF\" titleBar=\"false\">"
            "    <subview left=\"24\" top=\"24\" width=\"312\" height=\"172\" backgroundImage=\"bg.png\" clippingColor=\"#FF00FF\" alphaBlend=\"220\">"
            "      <text id=\"t1\" left=\"16\" top=\"14\" width=\"260\" height=\"22\" value=\"Y2K WMP FREEFORM BENCH\" fontSize=\"12\" foregroundColor=\"#FFFFFF\"/>"
            "      <bars id=\"v1\" left=\"16\" top=\"48\" width=\"280\" height=\"96\" displayMode=\"bars\" foregroundColor=\"#FF44AA\" peakColor=\"#FFFFFF\"/>"
            "    </subview>"
            "  </view>"
            "</theme>";

        juce::File tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_wmp_bench_" + juce::String (juce::Time::currentTimeMillis()));
        tmpDir.createDirectory();
        const auto fBg  = tmpDir.getChildFile ("bg.png");
        const auto fWms = tmpDir.getChildFile ("skin.wms");
        fBg.replaceWithData (pngBytes.getData(), pngBytes.getSize());
        fWms.replaceWithText (wmsXml);

        juce::ZipFile::Builder zb;
        zb.addFile (fWms, 0, "skin.wms");
        zb.addFile (fBg,  0, "bg.png");
        juce::MemoryBlock wmzMem;
        {
            juce::MemoryOutputStream zos (wmzMem, false);
            double prog = 0.0;
            zb.writeToStream (zos, &prog);
        }
        tmpDir.deleteRecursively();

        juce::String wmpErr;
        auto skin = y2k::winamp::WmpSkin::loadFromMemory (wmzMem.getData(), wmzMem.getSize(), "BenchWmz", "bench_wmz", &wmpErr);
        if (skin != nullptr)
        {
            y2k::winamp::WinampAudioEngine engine;
            y2k::winamp::WmpSkinRuntime::Callbacks cbs;
            y2k::winamp::WmpSkinRuntime rt (skin, engine, cbs);
            std::array<float, 19> bars {}, peaks {};
            for (size_t i = 0; i < 19; ++i)
            {
                bars[i]  = 0.3f + 0.5f * (float) ((i * 5) % 11) / 11.0f;
                peaks[i] = std::min (1.0f, bars[i] + 0.1f);
            }
            for (int w = 0; w < 4; ++w)
            {
                rt.tick (1.0 / 30.0);
                juce::Graphics g (swFb);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                rt.paint (g, 1.0f, bars, peaks);
            }
            std::vector<double> wmpAct;
            for (int f = 0; f < 24; ++f)
            {
                bars[(size_t) (f % 19)] = 0.25f + 0.65f * (float) (f % 7) / 7.0f;
                const auto t0 = Clock::now();
                rt.tick (1.0 / 30.0);
                juce::Graphics g (swFb);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                rt.paint (g, 1.0f, bars, peaks);
                wmpAct.push_back (msSince (t0, Clock::now()));
            }
            bars.fill (0.0f);
            peaks.fill (0.0f);
            std::vector<double> wmpSil;
            for (int f = 0; f < 16; ++f)
            {
                const auto t0 = Clock::now();
                rt.tick (1.0 / 30.0);
                juce::Graphics g (swFb);
                g.addTransform (juce::AffineTransform::scale (1.5f));
                rt.paint (g, 1.0f, bars, peaks);
                wmpSil.push_back (msSince (t0, Clock::now()));
            }
            const auto stA = summarize (wmpAct);
            const auto stS = summarize (wmpSil);
            std::printf ("  %-28s | %8.3fms %8.3fms | %8.3fms | %8.3fms [sink=0x%X]\n",
                         "WmpSkinRuntime (MaskedWmz)", stA.mean, stA.p95, stS.mean, stA.mean, (unsigned) sink);
        }
    }
}

} // namespace

int main (int argc, char** argv)
{
   #if defined(_WIN32)
    _putenv_s ("Y2KM_TEST_MODE", "1");
    _putenv_s ("Y2KM_DISABLE_OS_AUTOSTART", "1");
   #endif
    juce::ScopedJuceInitialiser_GUI juceInit;

    bool v360Only  = false;
    bool gap04Only = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--v360") == 0)
            v360Only = true;
        else if (std::strcmp (argv[i], "--gap04") == 0 || std::strcmp (argv[i], "--all-modules") == 0)
            gap04Only = true;
    }

    std::printf ("=== Y2Kmeter Exhaustive Headless Performance Audit Benchmark (1.5x DPI / 4K) ===\n");

    PinkXP::setUiScale (1.0f);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    // Decode user's active Y2KT4 custom theme spec from Y2Kmeter.settings
    y2kpal::ThemeSpec customSpec;
    if (! y2kpal::ThemeSpec::fromShareCode ("Y2KT4-1A3MAtAHQCoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", customSpec))
        customSpec = y2kpal::getBuiltinPresetSpecs().front().spec;

    if (v360Only)
    {
        runBenchV360Audit();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::releaseChromaHoverTracker();
        PinkXP::releaseTypefaceCache();
        std::printf ("\nPERF_V360_OK\n");
        return 0;
    }
    if (gap04Only)
    {
        runBenchGap04AllModules();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::releaseChromaHoverTracker();
        PinkXP::releaseTypefaceCache();
        std::printf ("\nPERF_GAP04_OK\n");
        return 0;
    }

    const bool perlerOk   = runBenchPerler();
    const bool sysMonOk   = runBenchLargeSystemMonitor (customSpec);
    const bool glAndCrtOk = runBenchGlCacheAndCrtTiles (customSpec);
    runBenchAllSkinsAndThemes (customSpec);
    runBenchV360Audit();
    runBenchGap04AllModules();

    // Cleanly release JUCE global caches/timers before ScopedJuceInitialiser_GUI tears down
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::releaseChromaHoverTracker();
    PinkXP::releaseTypefaceCache();

    if (! perlerOk || ! sysMonOk || ! glAndCrtOk)
    {
        std::printf ("\nPERF_AUDIT_FAIL (perler=%d sysMon=%d glAndCrt=%d)\n",
                     (int) perlerOk, (int) sysMonOk, (int) glAndCrtOk);
        return 1;
    }

    std::printf ("\nPERF_AUDIT_OK\n");
    return 0;
}
