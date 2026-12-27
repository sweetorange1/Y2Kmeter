// ==========================================================
// ModulePalette.cpp -- Unified Single Source of Truth for Module Color Schemes
// ==========================================================
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/palette/OkLchUtils.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace y2k::palette
{
    namespace
    {
        struct Stop
        {
            float        pos;
            juce::Colour col;
        };

        inline float clamp01 (float x) noexcept
        {
            return juce::jlimit (0.0f, 1.0f, x);
        }

        inline y2kpal::Rgb8 toRgb8 (juce::Colour c) noexcept
        {
            return { c.getRed(), c.getGreen(), c.getBlue() };
        }

        inline juce::Colour colourFromRgb8 (const y2kpal::Rgb8& c, float alpha = 1.0f) noexcept
        {
            return juce::Colour (c.r, c.g, c.b).withAlpha (clamp01 (alpha));
        }

        inline juce::Colour sampleStopsOkLab (const Stop* stops, int count, float t, bool vivid = false) noexcept
        {
            if (count <= 0)
                return PinkXP::chartAnchor;
            t = clamp01 (t);
            if (t <= stops[0].pos)
                return stops[0].col;
            for (int i = 0; i < count - 1; ++i)
            {
                if (t <= stops[i + 1].pos)
                {
                    const float span = stops[i + 1].pos - stops[i].pos;
                    const float u    = (span > 1.0e-5f) ? clamp01 ((t - stops[i].pos) / span) : 0.0f;
                    return vivid ? PinkXP::Craft::interpolateVivid (stops[i].col, stops[i + 1].col, u)
                                 : PinkXP::interpolateOkLab (stops[i].col, stops[i + 1].col, u);
                }
            }
            return stops[count - 1].col;
        }

        inline uint32_t mixHash32 (uint32_t h) noexcept
        {
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            h ^= h >> 16;
            return h;
        }

        // Light-surface vibrant contrast adjustment (mirrors SkinCraft::secondaryAccentOn
        // so pastel colors stay jewel-clean and never turn muddy brown).
        // 64-slot thread_local cache keyed on (fgRgb, bgRgb, cBits) eliminates per-frame
        // WCAG binary-search std::pow storms across all meters and visualizers.
        inline juce::Colour adaptColourForSurface (juce::Colour col, juce::Colour surface, float minContrast) noexcept
        {
            const float origA = col.getFloatAlpha();
            const uint32_t fgRgb = col.getARGB() & 0x00ffffffu;
            const uint32_t bgRgb = surface.getARGB() & 0x00ffffffu;
            uint32_t cBits = 0;
            std::memcpy (&cBits, &minContrast, sizeof (cBits));

            struct AdaptSlot
            {
                uint32_t fgRgb = 0xffffffffu;
                uint32_t bgRgb = 0xffffffffu;
                uint32_t cBits = 0;
                bool     valid = false;
                juce::Colour rgb;
            };
            thread_local AdaptSlot cache[64];

            const uint32_t h = mixHash32 ((fgRgb * 2654435761u) ^ (bgRgb * 2246822519u) ^ (cBits * 3266489917u));
            auto& slot = cache[h & 63u];
            if (slot.valid && slot.fgRgb == fgRgb && slot.bgRgb == bgRgb && slot.cBits == cBits)
                return slot.rgb.withAlpha (origA);

            const auto fg = col.withAlpha (1.0f);
            const auto bg = surface.withAlpha (1.0f);
            const bool darkBg = (bg.getPerceivedBrightness() < 0.48f);

            juce::Colour outRgb = fg;
            const auto fgRgb8 = toRgb8 (fg);
            const auto bgRgb8 = toRgb8 (bg);
            if (y2kpal::wcagContrast (fgRgb8, bgRgb8) < minContrast)
            {
                bool solved = false;
                if (! darkBg)
                {
                    auto evalVibrant = [&] (float m) noexcept -> juce::Colour
                    {
                        const float p = 1.0f + 1.65f * m;
                        const float s = 1.0f - 0.18f * m;
                        const float r = clamp01 (std::pow (fg.getFloatRed(),   p) * s);
                        const float g = clamp01 (std::pow (fg.getFloatGreen(), p) * s);
                        const float b = clamp01 (std::pow (fg.getFloatBlue(),  p) * s);
                        return juce::Colour::fromFloatRGBA (r, g, b, 1.0f);
                    };

                    const bool isGraphic = (minContrast < 3.3f);
                    const float maxM = isGraphic ? 0.68f : 1.0f;
                    if (y2kpal::wcagContrast (toRgb8 (evalVibrant (maxM)), bgRgb8) >= minContrast)
                    {
                        float lo = 0.0f, hi = maxM;
                        juce::Colour best = evalVibrant (maxM);
                        for (int it = 0; it < 10; ++it)
                        {
                            const float mid = 0.5f * (lo + hi);
                            const auto cand = evalVibrant (mid);
                            if (y2kpal::wcagContrast (toRgb8 (cand), bgRgb8) >= minContrast)
                            {
                                best = cand;
                                hi = mid;
                            }
                            else
                            {
                                lo = mid;
                            }
                        }
                        outRgb = best;
                        solved = true;
                    }
                    else if (isGraphic)
                    {
                        outRgb = evalVibrant (maxM);
                        solved = true;
                    }
                }

                if (! solved)
                    outRgb = PinkXP::Craft::readableAccentOn (fg, bg, minContrast).withAlpha (1.0f);
            }

            slot.fgRgb = fgRgb;
            slot.bgRgb = bgRgb;
            slot.cBits = cBits;
            slot.rgb   = outRgb;
            slot.valid = true;
            return outRgb.withAlpha (origA);
        }

        inline uint32_t paletteSignature() noexcept
        {
            return PinkXP::content.getARGB()
                 ^ (PinkXP::chartAnchor.getARGB()  * 2654435761u)
                 ^ (PinkXP::accent2.getARGB()      * 2246822519u)
                 ^ (PinkXP::sel.getARGB()          * 3266489917u)
                 ^ (PinkXP::chartRamp[2].getARGB() * 668265263u)
                 ^ (PinkXP::chartRamp[5].getARGB() * 374761393u)
                 ^ (PinkXP::hl.getARGB()           * 1274126177u);
        }

        juce::Colour evalFixedStudioStop (PaletteId id, float t, bool lightCanvas) noexcept
        {
            switch (id)
            {
                case PaletteId::miniMeter:
                {
                    static const Stop stops[7] = {
                        { 0.00f, juce::Colour (0xff070112) },
                        { 0.20f, juce::Colour (0xff200338) },
                        { 0.42f, juce::Colour (0xff5f0375) },
                        { 0.62f, juce::Colour (0xffba008d) },
                        { 0.78f, juce::Colour (0xffff0096) },
                        { 0.92f, juce::Colour (0xffff42bc) },
                        { 1.00f, juce::Colour (0xffffaae6) },
                    };
                    return sampleStopsOkLab (stops, 7, t);
                }
                case PaletteId::heat:
                {
                    static const Stop stops[6] = {
                        { 0.00f, juce::Colour (0xff070308) },
                        { 0.22f, juce::Colour (0xff5c0a24) },
                        { 0.48f, juce::Colour (0xffd4261c) },
                        { 0.72f, juce::Colour (0xfff98e14) },
                        { 0.88f, juce::Colour (0xffffd540) },
                        { 1.00f, juce::Colour (0xfffffde7) },
                    };
                    return sampleStopsOkLab (stops, 6, t);
                }
                case PaletteId::magma:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff05040d) },
                        { 0.26f, juce::Colour (0xff3b0f70) },
                        { 0.54f, juce::Colour (0xffb63679) },
                        { 0.80f, juce::Colour (0xfffb8861) },
                        { 1.00f, juce::Colour (0xfffcfdbf) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::inferno:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff04030c) },
                        { 0.26f, juce::Colour (0xff420a68) },
                        { 0.54f, juce::Colour (0xffbc3754) },
                        { 0.80f, juce::Colour (0xfff98e09) },
                        { 1.00f, juce::Colour (0xfffcffa4) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::plasma:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff0d0887) },
                        { 0.26f, juce::Colour (0xff6a00a8) },
                        { 0.54f, juce::Colour (0xffcb4679) },
                        { 0.80f, juce::Colour (0xfff89540) },
                        { 1.00f, juce::Colour (0xfff0f921) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::ice:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff030816) },
                        { 0.26f, juce::Colour (0xff0d2f6b) },
                        { 0.54f, juce::Colour (0xff1888c8) },
                        { 0.80f, juce::Colour (0xff6be2f8) },
                        { 1.00f, juce::Colour (0xfff2fcff) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::viridis:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff0b0d1f) },
                        { 0.26f, juce::Colour (0xff3b528b) },
                        { 0.54f, juce::Colour (0xff21918c) },
                        { 0.80f, juce::Colour (0xff5ec962) },
                        { 1.00f, juce::Colour (0xfffde725) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::mono:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff0e1016) },
                        { 0.26f, juce::Colour (0xff465062) },
                        { 0.54f, juce::Colour (0xff98a6bc) },
                        { 0.80f, juce::Colour (0xffdce6f5) },
                        { 1.00f, juce::Colour (0xffffffff) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::pitch:
                case PaletteId::rainbow:
                {
                    if (lightCanvas)
                    {
                        static const Stop stops[7] = {
                            { 0.00f, juce::Colour (0xffc81e52) },
                            { 0.18f, juce::Colour (0xffd85a08) },
                            { 0.36f, juce::Colour (0xff9e8800) },
                            { 0.54f, juce::Colour (0xff0c9652) },
                            { 0.72f, juce::Colour (0xff0878be) },
                            { 0.86f, juce::Colour (0xff5c32d0) },
                            { 1.00f, juce::Colour (0xffc41890) },
                        };
                        return sampleStopsOkLab (stops, 7, t);
                    }
                    static const Stop stops[7] = {
                        { 0.00f, juce::Colour (0xff120826) },
                        { 0.18f, juce::Colour (0xff271680) },
                        { 0.36f, juce::Colour (0xff0e6bd6) },
                        { 0.54f, juce::Colour (0xff06c4b0) },
                        { 0.72f, juce::Colour (0xff6be846) },
                        { 0.86f, juce::Colour (0xffffcc24) },
                        { 1.00f, juce::Colour (0xffff3888) },
                    };
                    return sampleStopsOkLab (stops, 7, t);
                }
                case PaletteId::phosphor:
                {
                    static const Stop stops[5] = {
                        { 0.00f, juce::Colour (0xff041208) },
                        { 0.28f, juce::Colour (0xff0b4a1e) },
                        { 0.58f, juce::Colour (0xff1dc850) },
                        { 0.84f, juce::Colour (0xff56ff84) },
                        { 1.00f, juce::Colour (0xffd8ffe4) },
                    };
                    return sampleStopsOkLab (stops, 5, t);
                }
                case PaletteId::studio:
                {
                    static const Stop darkStops[5] = {
                        { 0.00f, juce::Colour (0xff0d5c32) },
                        { 0.38f, juce::Colour (0xff22c664) },
                        { 0.68f, juce::Colour (0xff9ad928) },
                        { 0.84f, juce::Colour (0xfff4ae20) },
                        { 1.00f, juce::Colour (0xffe8263a) },
                    };
                    static const Stop lightStops[5] = {
                        { 0.00f, juce::Colour (0xff167f44) },
                        { 0.38f, juce::Colour (0xff1ea654) },
                        { 0.68f, juce::Colour (0xff82b614) },
                        { 0.84f, juce::Colour (0xffdf9010) },
                        { 1.00f, juce::Colour (0xffd61e32) },
                    };
                    return sampleStopsOkLab (lightCanvas ? lightStops : darkStops, 5, t);
                }
                case PaletteId::warmVu:
                {
                    static const Stop darkStops[5] = {
                        { 0.00f, juce::Colour (0xff58340a) },
                        { 0.32f, juce::Colour (0xffa26614) },
                        { 0.64f, juce::Colour (0xffd89624) },
                        { 0.84f, juce::Colour (0xffffd068) },
                        { 1.00f, juce::Colour (0xffe03228) },
                    };
                    static const Stop lightStops[5] = {
                        { 0.00f, juce::Colour (0xff633b0c) },
                        { 0.32f, juce::Colour (0xff9e6212) },
                        { 0.64f, juce::Colour (0xffc98820) },
                        { 0.84f, juce::Colour (0xffe29e2a) },
                        { 1.00f, juce::Colour (0xffc9241c) },
                    };
                    return sampleStopsOkLab (lightCanvas ? lightStops : darkStops, 5, t);
                }
                default:
                    break;
            }
            return PinkXP::sampleChartRamp (t);
        }
    } // namespace

    const char* paletteIdToString (PaletteId id) noexcept
    {
        switch (id)
        {
            case PaletteId::theme:      return "theme";
            case PaletteId::dualAccent: return "dual_accent";
            case PaletteId::miniMeter:  return "minimeter";
            case PaletteId::heat:       return "heat";
            case PaletteId::magma:      return "magma";
            case PaletteId::inferno:    return "inferno";
            case PaletteId::plasma:     return "plasma";
            case PaletteId::ice:        return "ice";
            case PaletteId::viridis:    return "viridis";
            case PaletteId::mono:       return "mono";
            case PaletteId::rainbow:    return "rainbow";
            case PaletteId::pitch:      return "pitch";
            case PaletteId::phosphor:   return "phosphor";
            case PaletteId::studio:     return "studio";
            case PaletteId::warmVu:     return "warm_vu";
            case PaletteId::threeBand:  return "three_band";
            default:                    return "theme";
        }
    }

    bool paletteIdFromString (const juce::String& str, PaletteId& out) noexcept
    {
        const auto s = str.trim().toLowerCase();
        if (s == "theme")       { out = PaletteId::theme;      return true; }
        if (s == "dual_accent") { out = PaletteId::dualAccent; return true; }
        if (s == "minimeter")   { out = PaletteId::miniMeter;  return true; }
        if (s == "heat")        { out = PaletteId::heat;       return true; }
        if (s == "magma")       { out = PaletteId::magma;      return true; }
        if (s == "inferno")     { out = PaletteId::inferno;    return true; }
        if (s == "plasma")      { out = PaletteId::plasma;     return true; }
        if (s == "ice")         { out = PaletteId::ice;        return true; }
        if (s == "viridis")     { out = PaletteId::viridis;    return true; }
        if (s == "mono" || s == "grey") { out = PaletteId::mono; return true; }
        if (s == "rainbow") { out = PaletteId::rainbow; return true; }
        if (s == "pitch" || s == "chromatic") { out = PaletteId::pitch; return true; }
        if (s == "phosphor")    { out = PaletteId::phosphor;   return true; }
        if (s == "studio")      { out = PaletteId::studio;     return true; }
        if (s == "warm_vu")     { out = PaletteId::warmVu;     return true; }
        if (s == "three_band")  { out = PaletteId::threeBand;  return true; }
        return false;
    }

    bool isThemeLinked (PaletteId id) noexcept
    {
        return id == PaletteId::theme
            || id == PaletteId::dualAccent
            || id == PaletteId::threeBand;
    }

    bool prefersDarkCanvas (PaletteId id) noexcept
    {
        switch (id)
        {
            case PaletteId::miniMeter:
            case PaletteId::heat:
            case PaletteId::magma:
            case PaletteId::inferno:
            case PaletteId::plasma:
            case PaletteId::ice:
            case PaletteId::viridis:
            case PaletteId::mono:
            case PaletteId::phosphor:
                return true;
            default:
                return false;
        }
    }

    bool isDarkSurface (juce::Colour surface) noexcept
    {
        return surface.getPerceivedBrightness() < 0.50f;
    }

    juce::Colour meterPrimaryOn (juce::Colour surface, float minContrast) noexcept
    {
        struct PrimarySlot
        {
            uint32_t gen   = 0;
            uint32_t sig   = 0;
            uint32_t bgRgb = 0xffffffffu;
            uint32_t cBits = 0;
            bool     valid = false;
            juce::Colour col;
        };
        thread_local PrimarySlot slots[32];

        const uint32_t gen   = PinkXP::getAppearanceGeneration();
        const uint32_t sig   = paletteSignature();
        const uint32_t bgRgb = surface.getARGB() & 0x00ffffffu;
        uint32_t cBits = 0;
        std::memcpy (&cBits, &minContrast, sizeof (cBits));

        const uint32_t h = mixHash32 ((bgRgb * 2654435761u) ^ (cBits * 2246822519u) ^ (gen * 3266489917u));
        auto& slot = slots[h & 31u];
        if (slot.valid && slot.gen == gen && slot.sig == sig && slot.bgRgb == bgRgb && slot.cBits == cBits)
            return slot.col;

        const bool dark = isDarkSurface (surface);
        // Strictly rooted on Role::Chart (PinkXP::chartAnchor / chartRamp), never titlebar PinkXP::sel.
        juce::Colour base = PinkXP::chartAnchor.isTransparent()
                                ? (dark ? PinkXP::chartRamp[5] : PinkXP::chartRamp[4])
                                : PinkXP::chartAnchor;
        const auto result = adaptColourForSurface (base, surface, minContrast);

        slot.gen   = gen;
        slot.sig   = sig;
        slot.bgRgb = bgRgb;
        slot.cBits = cBits;
        slot.col   = result;
        slot.valid = true;
        return result;
    }

    juce::Colour synthDualSecondaryOn (juce::Colour surface, float minContrast) noexcept
    {
        // Fast path: active theme already has a distinct Role::Accent2 (Starlight, Cyber Lilac,
        // Tangerine Pop, Aqua Pearl, Matcha Soda, or any custom Harmony A/C/S/T theme).
        if (PinkXP::Craft::hasDistinctAccent2())
            return PinkXP::Craft::secondaryAccentOn (surface, PinkXP::accent2, minContrast);

        // Cached synthesis for Mono / Neutral themes so clicking "Dual Accent" always delivers
        // an instant, curated Y2K dual-tone contrast on every preset (including default Black Pink!).
        // 32 slots + full 32-bit avalanche mix prevents IEEE-754 low-bit collisions (e.g. 2.3f vs 2.8f).
        struct CacheSlot
        {
            uint32_t gen = 0;
            uint32_t sig = 0;
            uint32_t bgRgb = 0xffffffffu;
            uint32_t cBits = 0;
            bool     valid = false;
            juce::Colour col;
        };
        thread_local CacheSlot slots[32];

        const uint32_t gen = PinkXP::getAppearanceGeneration();
        const uint32_t sig = paletteSignature();
        const uint32_t bgRgb = surface.getARGB() & 0x00ffffffu;
        uint32_t cBits = 0;
        std::memcpy (&cBits, &minContrast, sizeof (cBits));
        const unsigned slotIdx = mixHash32 ((bgRgb * 2654435761u) ^ (cBits * 2246822519u) ^ (gen * 3266489917u)) & 31u;
        auto& slot = slots[slotIdx];
        if (slot.valid && slot.gen == gen && slot.sig == sig && slot.bgRgb == bgRgb && slot.cBits == cBits)
            return slot.col;

        const bool dark = isDarkSurface (surface);
        const auto primaryCol = PinkXP::chartAnchor.isTransparent()
                                    ? (dark ? PinkXP::chartRamp[5] : PinkXP::chartRamp[4])
                                    : PinkXP::chartAnchor;
        const y2kpal::OkLch pO = y2kpal::rgbToOkLch (toRgb8 (primaryCol));

        juce::Colour result;
        if (pO.C < 0.025f)
        {
            // Pure achromatic themes (Void Grey / Paper Grey): preserve crisp monochrome identity
            // with high-contrast bright chalk vs deep charcoal (zero unintended color tint).
            result = dark ? juce::Colour (0xfff2f2f2) : juce::Colour (0xff222222);
        }
        else
        {
            // Split-complementary +195 deg (-165 deg) in OKLCH:
            //   Black Pink (354 deg)   -> Electric Cyan/Mint (~189 deg)
            //   Bubblegum (350 deg)    -> Cotton-Candy Sky Aqua (~185 deg)
            //   Jungle (141.5 deg)     -> Neon Cyber Magenta (~336.5 deg)
            //   Win XP Luna (252 deg)  -> Warm Luna Gold (~87 deg)
            //   Crimson Noir (22 deg)  -> Ice Steel Blue (~217 deg)
            const float targetH = y2kpal::wrapHue (pO.H + 195.0f);
            const auto  srcCusp = y2kpal::findGamutCusp (pO.H);
            const auto  dstCusp = y2kpal::findGamutCusp (targetH);
            const float srcMaxC = std::max (0.025f, y2kpal::maxChromaAt (pO.L, pO.H));
            const float relC    = clamp01 (pO.C / srcMaxC);

            float targetL;
            if (dark)
            {
                const float baseL = std::max (0.72f, pO.L);
                targetL = y2kpal::lerpFloat (baseL, std::min (0.91f, dstCusp.L), 0.55f);
            }
            else
            {
                // Keep light-theme partner jewel-clear and readable on bright paper/pastel canvas
                const float loL = 0.62f;
                const float hiL = 0.78f;
                const float cuspNorm = clamp01 ((dstCusp.L - 0.58f) / 0.34f);
                targetL = juce::jlimit (loL, hiL, y2kpal::lerpFloat (0.66f, 0.76f, cuspNorm)
                                                   + 0.25f * (pO.L - srcCusp.L));
            }
            const float dstMaxC = y2kpal::maxChromaAt (targetL, targetH);
            const float targetC = dstMaxC * juce::jlimit (0.72f, 0.98f, std::pow (relC, 0.55f) * 0.94f);
            const auto  rawRgb  = y2kpal::okLchToRgb8 (y2kpal::gamutClamp ({ targetL, targetC, targetH }));
            result = adaptColourForSurface (colourFromRgb8 (rawRgb), surface, minContrast);
        }

        slot.gen   = gen;
        slot.sig   = sig;
        slot.bgRgb = bgRgb;
        slot.cBits = cBits;
        slot.col   = result;
        slot.valid = true;
        return result;
    }

    juce::Colour meterSecondaryOn (juce::Colour surface,
                                   bool forceDualAccent,
                                   juce::Colour monoFallback,
                                   float minContrast) noexcept
    {
        if (forceDualAccent)
            return synthDualSecondaryOn (surface, minContrast);
        return PinkXP::Craft::secondaryAccentOn (surface, monoFallback, minContrast);
    }

    juce::Colour sampleDualPole (float t,
                                 juce::Colour surface,
                                 bool forceDualAccent,
                                 float minContrast) noexcept
    {
        const float u = clamp01 (t);
        const bool dark = isDarkSurface (surface);
        const auto a = meterPrimaryOn (surface, minContrast);

        if (! forceDualAccent && ! PinkXP::Craft::hasDistinctAccent2())
        {
            const auto b = dark ? PinkXP::Craft::adaptiveNeonCore (PinkXP::chartRamp[7], 0.22f)
                                : PinkXP::chartRamp[7];
            return PinkXP::interpolateOkLab (a, b, u);
        }

        const auto b = synthDualSecondaryOn (surface, minContrast);
        // For pure greyscale Mono themes, shift primary slightly softer so A->B reads clearly.
        if (! PinkXP::Craft::hasDistinctAccent2() && a.getSaturation() < 0.08f)
        {
            const auto greyA = dark ? juce::Colour (0xff5c6678) : juce::Colour (0xff8a94a4);
            return PinkXP::interpolateOkLab (greyA, b, u);
        }

        auto c = PinkXP::Craft::interpolateVivid (a, b, u);
        if (dark && u > 0.82f)
            c = PinkXP::Craft::adaptiveNeonCore (c, (u - 0.82f) * 1.6f);
        return c;
    }

    const std::array<juce::Colour, kPaletteLutSize>& getPaletteLut (PaletteId id, bool lightCanvas) noexcept
    {
        const int pid = juce::jlimit (0, (int) PaletteId::COUNT - 1, (int) id);
        const int pol = lightCanvas ? 1 : 0;

        struct LutEntry
        {
            bool     valid = false;
            uint32_t gen   = 0;
            uint32_t sig   = 0;
            std::array<juce::Colour, kPaletteLutSize> lut {};
        };
        thread_local LutEntry cache[(int) PaletteId::COUNT][2];

        auto& entry = cache[pid][pol];
        const bool themeDep = (id == PaletteId::theme || id == PaletteId::dualAccent);
        const uint32_t gen  = themeDep ? PinkXP::getAppearanceGeneration() : 1u;
        const uint32_t sig  = themeDep ? paletteSignature() : 1u;

        if (entry.valid && entry.gen == gen && entry.sig == sig)
            return entry.lut;

        if (id == PaletteId::theme)
        {
            const bool hasSec = PinkXP::Craft::hasDistinctAccent2();
            if (lightCanvas)
            {
                const auto c0 = PinkXP::content.interpolatedWith (PinkXP::chartRamp[1], 0.48f);
                const auto c1 = PinkXP::chartRamp[2];
                const auto c2 = PinkXP::chartRamp[3];
                const auto c3 = PinkXP::chartRamp[5];
                const auto topPeak = hasSec
                                         ? PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::chartRamp[7], 2.3f)
                                         : PinkXP::chartRamp[7];
                const Stop stops[5] = {
                    { 0.00f, c0 },
                    { 0.28f, c1 },
                    { 0.56f, c2 },
                    { 0.80f, c3 },
                    { 1.00f, topPeak },
                };
                for (int i = 0; i < kPaletteLutSize; ++i)
                    entry.lut[(size_t) i] = sampleStopsOkLab (stops, 5, (float) i / 255.0f, hasSec);
            }
            else
            {
                const auto c0 = PinkXP::interpolateOkLab (juce::Colour (0xff07050c), PinkXP::content, 0.45f);
                const auto c1 = PinkXP::interpolateOkLab (PinkXP::content, PinkXP::chartRamp[3], 0.62f);
                const auto c2 = PinkXP::chartRamp[5];
                const auto c3 = hasSec ? PinkXP::chartRamp[6]
                                       : PinkXP::interpolateOkLab (PinkXP::chartRamp[6], PinkXP::chartAnchor, 0.45f);
                const auto c4 = hasSec
                                    ? PinkXP::Craft::adaptiveNeonCore (
                                          PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::accent2, 2.8f), 0.28f)
                                    : PinkXP::Craft::adaptiveNeonCore (PinkXP::chartRamp[7], 0.28f);
                const Stop stops[5] = {
                    { 0.00f, c0 },
                    { 0.26f, c1 },
                    { 0.56f, c2 },
                    { 0.80f, c3 },
                    { 1.00f, c4 },
                };
                for (int i = 0; i < kPaletteLutSize; ++i)
                    entry.lut[(size_t) i] = sampleStopsOkLab (stops, 5, (float) i / 255.0f, hasSec);
            }
        }
        else if (id == PaletteId::dualAccent)
        {
            const auto primary   = meterPrimaryOn (PinkXP::content, lightCanvas ? 2.3f : 2.8f);
            const auto secondary = synthDualSecondaryOn (PinkXP::content, lightCanvas ? 2.4f : 2.9f);
            const bool isGrey    = (! PinkXP::Craft::hasDistinctAccent2() && primary.getSaturation() < 0.08f);

            if (lightCanvas)
            {
                const auto c0   = PinkXP::content.interpolatedWith (primary, 0.24f);
                const auto c1   = PinkXP::content.interpolatedWith (primary, 0.68f);
                const auto c2   = isGrey ? juce::Colour (0xff7c8696) : primary;
                const auto c3   = secondary;
                const auto c4   = isGrey ? juce::Colour (0xff141820)
                                         : secondary.withMultipliedBrightness (0.86f).withMultipliedSaturation (1.10f);
                const Stop stops[5] = {
                    { 0.00f, c0 },
                    { 0.22f, c1 },
                    { 0.48f, c2 },
                    { 0.82f, c3 },
                    { 1.00f, c4 },
                };
                for (int i = 0; i < kPaletteLutSize; ++i)
                {
                    const float t = (float) i / 255.0f;
                    // Vivid dual bridge specifically across the Primary -> Secondary band [0.48, 0.82]
                    if (t >= 0.48f && t <= 0.82f && ! isGrey)
                        entry.lut[(size_t) i] = PinkXP::Craft::interpolateVivid (c2, c3, (t - 0.48f) / 0.34f);
                    else
                        entry.lut[(size_t) i] = sampleStopsOkLab (stops, 5, t, false);
                }
            }
            else
            {
                const auto c0 = PinkXP::interpolateOkLab (juce::Colour (0xff07050c), PinkXP::content, 0.45f);
                const auto c1 = PinkXP::interpolateOkLab (PinkXP::content, primary, 0.64f);
                const auto c2 = isGrey ? juce::Colour (0xff5c6678) : primary;
                const auto c3 = secondary;
                const auto c4 = PinkXP::Craft::adaptiveNeonCore (secondary, 0.32f);
                const Stop stops[5] = {
                    { 0.00f, c0 },
                    { 0.22f, c1 },
                    { 0.46f, c2 },
                    { 0.82f, c3 },
                    { 1.00f, c4 },
                };
                for (int i = 0; i < kPaletteLutSize; ++i)
                {
                    const float t = (float) i / 255.0f;
                    if (t >= 0.46f && t <= 0.82f && ! isGrey)
                        entry.lut[(size_t) i] = PinkXP::Craft::interpolateVivid (c2, c3, (t - 0.46f) / 0.36f);
                    else
                        entry.lut[(size_t) i] = sampleStopsOkLab (stops, 5, t, false);
                }
            }
        }
        else
        {
            for (int i = 0; i < kPaletteLutSize; ++i)
                entry.lut[(size_t) i] = evalFixedStudioStop (id, (float) i / 255.0f, lightCanvas);
        }

        entry.gen   = gen;
        entry.sig   = sig;
        entry.valid = true;
        return entry.lut;
    }

    juce::Colour samplePalette (PaletteId id, float t, bool lightCanvas) noexcept
    {
        const auto& lut = getPaletteLut (id, lightCanvas);
        const int idx = juce::jlimit (0, kPaletteLutSize - 1,
                                      juce::roundToInt (clamp01 (t) * (float) (kPaletteLutSize - 1)));
        return lut[(size_t) idx];
    }

    juce::Colour contourColourFor (PaletteId id, bool darkCanvas) noexcept
    {
        switch (id)
        {
            case PaletteId::theme:
                return darkCanvas
                           ? PinkXP::Craft::adaptiveNeonCore (PinkXP::chartRamp[6], 0.46f)
                           : PinkXP::Craft::readableAccentOn (PinkXP::chartRamp[5], PinkXP::content, 3.0f);
            case PaletteId::dualAccent:
            {
                const auto sec = synthDualSecondaryOn (PinkXP::content, darkCanvas ? 3.0f : 3.0f);
                return darkCanvas ? PinkXP::Craft::adaptiveNeonCore (sec, 0.34f)
                                  : PinkXP::Craft::readableAccentOn (sec, PinkXP::content, 3.2f);
            }
            case PaletteId::miniMeter: return juce::Colour (0xffd2e0fc);
            case PaletteId::heat:
            case PaletteId::magma:
            case PaletteId::inferno:   return juce::Colour (0xfffef2cf);
            case PaletteId::plasma:    return juce::Colour (0xfff5f8ca);
            case PaletteId::ice:       return juce::Colour (0xffe8faff);
            case PaletteId::viridis:   return juce::Colour (0xfff4ffca);
            case PaletteId::mono:      return juce::Colour (0xffffffff);
            case PaletteId::rainbow:   return darkCanvas ? juce::Colour (0xfff0f4ff) : PinkXP::ink;
            case PaletteId::phosphor:  return juce::Colour (0xffd8ffe4);
            case PaletteId::studio:    return darkCanvas ? juce::Colour (0xfff6efe2) : juce::Colour (0xff1c2420);
            case PaletteId::warmVu:    return darkCanvas ? juce::Colour (0xffffe2b0) : juce::Colour (0xff26150a);
            default:                   return darkCanvas ? juce::Colour (0xffeef4ff) : PinkXP::ink;
        }
    }

    juce::Colour secondaryTraceColourFor (PaletteId id, bool darkCanvas, juce::Colour surface) noexcept
    {
        if (id == PaletteId::dualAccent)
            return synthDualSecondaryOn (surface, darkCanvas ? 2.8f : 2.6f);

        if (id == PaletteId::theme)
        {
            const float minC = darkCanvas ? 2.8f : 2.5f;
            if (PinkXP::Craft::hasDistinctAccent2())
                return PinkXP::Craft::secondaryAccentOn (surface, PinkXP::accent2, minC);

            const auto monoFallback = darkCanvas
                                          ? PinkXP::interpolateOkLab (PinkXP::chartRamp[5], PinkXP::hl, 0.25f)
                                          : PinkXP::interpolateOkLab (PinkXP::chartRamp[6], PinkXP::ink, 0.22f);
            return PinkXP::Craft::secondaryAccentOn (surface, monoFallback, minC);
        }

        return samplePalette (id, 0.88f, ! darkCanvas);
    }

    juce::Colour pitchClassColour (int pitchClass, bool darkCanvas, float alpha) noexcept
    {
        const int idx = ((pitchClass % 12) + 12) % 12;
        static constexpr juce::uint32 kPitchRgb[12] = {
            0xFFFF3366u, // C  - Hot Rose
            0xFFFF6633u, // C# - Vermilion
            0xFFFFAA00u, // D  - Amber
            0xFFD4FF00u, // D# - Acid Lime
            0xFF28EE66u, // E  - Emerald
            0xFF00F0B8u, // F  - Mint Cyan
            0xFF00D4FFu, // F# - Electric Cyan
            0xFF3388FFu, // G  - Cobalt
            0xFF7755FFu, // G# - Electric Indigo
            0xFFBB44FFu, // A  - Cyber Violet
            0xFFFF33CCu, // A# - Neon Magenta
            0xFFFF2288u  // B  - Crimson Pink
        };
        auto c = juce::Colour (kPitchRgb[idx]);
        if (! darkCanvas)
            c = c.withMultipliedBrightness (0.76f).withMultipliedSaturation (1.06f);
        return c.withMultipliedAlpha (clamp01 (alpha));
    }

    juce::Colour samplePitchChromatic (float midiNote, bool darkCanvas, float confidence) noexcept
    {
        struct PitchChromaticTable
        {
            uint32_t       gen = 0;
            juce::Colour   pitchCols[2][12];
            y2kpal::OkLab  neutralLab[2];
        };
        thread_local PitchChromaticTable tbl;

        const uint32_t gen = PinkXP::getAppearanceGeneration();
        if (tbl.gen != gen)
        {
            for (int d = 0; d < 2; ++d)
            {
                const bool isDark = (d == 1);
                for (int pc = 0; pc < 12; ++pc)
                    tbl.pitchCols[d][pc] = pitchClassColour (pc, isDark);

                const auto nCol = isDark ? PinkXP::sampleChartRamp (0.58f) : PinkXP::sampleChartRamp (0.45f);
                PinkXP::colourToOkLabCached (nCol, tbl.neutralLab[d].L, tbl.neutralLab[d].a, tbl.neutralLab[d].b);
            }
            tbl.gen = gen;
        }

        const int dIdx = darkCanvas ? 1 : 0;
        const float wrapped = std::fmod (std::fmod (midiNote, 12.0f) + 12.0f, 12.0f);
        const int i0 = ((int) std::floor (wrapped)) % 12;
        const int i1 = (i0 + 1) % 12;
        const float frac = wrapped - std::floor (wrapped);
        const auto vivid = PinkXP::Craft::interpolateVivid (tbl.pitchCols[dIdx][i0], tbl.pitchCols[dIdx][i1], frac);
        const float w = clamp01 ((confidence - 0.05f) / 0.40f);
        const float blend = 0.38f + 0.62f * w;
        if (blend >= 1.0f)
            return vivid.withAlpha ((juce::uint8) 0xff);

        // 直接计算瞬态 vivid 的 OkLab，避免连续 24-bit 音高过渡色污染全局 64 槽 okLabOfCached
        const auto vLab = y2kpal::linearToOkLab (y2kpal::rgbToLinear (
                              y2kpal::fromRgb8 ({ vivid.getRed(), vivid.getGreen(), vivid.getBlue() })));
        const auto& nLab = tbl.neutralLab[dIdx];
        const auto lin = y2kpal::okLabToLinear ({
            nLab.L + (vLab.L - nLab.L) * blend,
            nLab.a + (vLab.a - nLab.a) * blend,
            nLab.b + (vLab.b - nLab.b) * blend
        });
        return juce::Colour (PinkXP::linearToSrgb8Fast (lin.r),
                             PinkXP::linearToSrgb8Fast (lin.g),
                             PinkXP::linearToSrgb8Fast (lin.b));
    }

    void buildRadialScatterLut (PaletteId id,
                                std::array<juce::Colour, kRadialLutSize>& outLut,
                                float alpha) noexcept
    {
        const float a = clamp01 (alpha);
        const uint8_t aByte = (uint8_t) juce::jlimit (0, 255, juce::roundToInt (a * 255.0f));
        const uint32_t gen = PinkXP::getAppearanceGeneration();
        const uint32_t sig = paletteSignature();
        const uint32_t pid = (uint32_t) id;

        struct RadialCacheSlot
        {
            uint32_t gen   = 0;
            uint32_t sig   = 0;
            uint32_t pid   = 0xffffffffu;
            uint8_t  aByte = 0;
            bool     valid = false;
            std::array<juce::Colour, kRadialLutSize> lut {};
        };
        thread_local RadialCacheSlot cache[16];

        const uint32_t h = mixHash32 ((pid * 2654435761u) ^ ((uint32_t) aByte * 2246822519u) ^ (gen * 3266489917u));
        auto& slot = cache[h & 15u];
        if (slot.valid && slot.gen == gen && slot.sig == sig && slot.pid == pid && slot.aByte == aByte)
        {
            outLut = slot.lut;
            return;
        }

        const bool darkCanvas = isDarkSurface (PinkXP::content);

        if (id == PaletteId::theme)
        {
            // Pure Theme radial depth: chartRamp center -> richer outer ring (no forced clash on Mono;
            // faithful subtle depth on all themes).
            const auto centerCol = (darkCanvas ? PinkXP::chartRamp[4] : PinkXP::chartRamp[3]).withAlpha (a);
            const auto outerCol  = PinkXP::Craft::hasDistinctAccent2()
                                       ? PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::chartRamp[6], darkCanvas ? 2.8f : 2.1f).withAlpha (a)
                                       : (darkCanvas ? PinkXP::Craft::adaptiveNeonCore (PinkXP::chartRamp[6], 0.22f)
                                                     : PinkXP::chartRamp[6]).withAlpha (a);
            const bool dual = PinkXP::Craft::hasDistinctAccent2();
            constexpr int last = kRadialLutSize - 1;
            for (int k = 0; k < kRadialLutSize; ++k)
            {
                const float rawR = (float) k / (float) last;
                const float t = clamp01 ((rawR - 0.12f) / 0.80f);
                slot.lut[(size_t) k] = dual ? PinkXP::Craft::interpolateVivid (centerCol, outerCol, t)
                                            : PinkXP::interpolateOkLab (centerCol, outerCol, t);
            }
        }
        else if (id == PaletteId::dualAccent)
        {
            const auto centerCol = meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.2f).withAlpha (a);
            const auto outerCol  = synthDualSecondaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.2f).withAlpha (a);
            const bool isGrey    = (! PinkXP::Craft::hasDistinctAccent2() && centerCol.getSaturation() < 0.08f);
            const auto effCenter = isGrey ? (darkCanvas ? juce::Colour (0xff6e6e6e) : juce::Colour (0xff8c8c8c)).withAlpha (a)
                                          : centerCol;
            constexpr int last = kRadialLutSize - 1;
            for (int k = 0; k < kRadialLutSize; ++k)
            {
                const float rawR = (float) k / (float) last;
                const float t = clamp01 ((rawR - 0.08f) / 0.82f);
                slot.lut[(size_t) k] = isGrey ? PinkXP::interpolateOkLab (effCenter, outerCol, t)
                                              : PinkXP::Craft::interpolateVivid (effCenter, outerCol, t);
            }
        }
        else
        {
            // Studio colormaps (MiniMeter, Heat, Magma, Plasma, Ice, etc.):
            // Map center -> rich mid-body (t=0.38) and outer rim -> blazing peak (t=0.98) so dots stay vivid.
            constexpr int last = kRadialLutSize - 1;
            for (int k = 0; k < kRadialLutSize; ++k)
            {
                const float rawR = (float) k / (float) last;
                const float t = 0.34f + 0.64f * rawR;
                slot.lut[(size_t) k] = samplePalette (id, t, ! darkCanvas).withAlpha (a);
            }
        }

        slot.gen   = gen;
        slot.sig   = sig;
        slot.pid   = pid;
        slot.aByte = aByte;
        slot.valid = true;
        outLut     = slot.lut;
    }

    juce::Colour levelMeterZoneColour (PaletteId mode, float db, bool isLufs) noexcept
    {
        if (mode != PaletteId::studio && ! isThemeLinked (mode))
        {
            const auto position = isLufs ? (db + 54.0f) / 48.0f : (db + 48.0f) / 48.0f;
            return samplePalette (mode, 0.20f + 0.78f * clamp01 (position), ! isDarkSurface (PinkXP::content));
        }
        const float hiThresh  = isLufs ? -9.0f  : -3.0f;
        const float midThresh = isLufs ? -14.0f : -9.0f;
        const int zoneIdx = (db > hiThresh) ? 2 : ((db > midThresh) ? 1 : 0);

        const int modeKey = (mode == PaletteId::studio) ? 0
                          : (mode == PaletteId::dualAccent ? 1 : 2);

        struct ZoneCacheEntry
        {
            uint32_t gen   = 0;
            uint32_t sig   = 0;
            bool     valid = false;
            juce::Colour cols[3];
        };
        thread_local ZoneCacheEntry cache[3];

        const uint32_t gen = PinkXP::getAppearanceGeneration();
        const uint32_t sig = paletteSignature();
        auto& entry = cache[modeKey];
        if (entry.valid && entry.gen == gen && entry.sig == sig)
            return entry.cols[zoneIdx];

        const bool dark = isDarkSurface (PinkXP::content);

        if (modeKey == 0) // studio
        {
            entry.cols[0] = dark ? juce::Colour (0xff26c864) : juce::Colour (0xff1ca050);
            entry.cols[1] = dark ? juce::Colour (0xfff4ae20) : juce::Colour (0xffd8880c);
            entry.cols[2] = dark ? juce::Colour (0xffe8263a) : juce::Colour (0xffd61e32);
        }
        else if (modeKey == 1) // dualAccent
        {
            const auto prim = meterPrimaryOn (PinkXP::content, dark ? 2.6f : 2.3f);
            const auto sec  = synthDualSecondaryOn (PinkXP::content, dark ? 2.8f : 2.4f);
            entry.cols[0] = dark ? PinkXP::interpolateOkLab (PinkXP::content, prim, 0.68f)
                                 : PinkXP::interpolateOkLab (PinkXP::content, prim, 0.56f);
            entry.cols[1] = PinkXP::Craft::interpolateVivid (prim, sec, 0.36f);
            entry.cols[2] = sec;
        }
        else // theme (default, backward compatible)
        {
            entry.cols[0] = PinkXP::pink200;
            entry.cols[1] = PinkXP::pink500;
            if (! PinkXP::Craft::hasDistinctAccent2())
            {
                entry.cols[2] = PinkXP::sel;
            }
            else
            {
                float dh = std::abs (PinkXP::sel.getHue() - PinkXP::pink500.getHue());
                if (dh > 0.5f) dh = 1.0f - dh;
                const bool selAlreadyContrasting = (PinkXP::sel.getSaturation() >= 0.14f
                                                    && PinkXP::pink500.getSaturation() >= 0.10f
                                                    && dh >= 0.08f);
                entry.cols[2] = selAlreadyContrasting
                                    ? PinkXP::sel
                                    : PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 2.1f);
            }
        }

        entry.gen   = gen;
        entry.sig   = sig;
        entry.valid = true;
        return entry.cols[zoneIdx];
    }

    juce::Colour levelMeterAccentCap (PaletteId mode, juce::Colour monoFallback) noexcept
    {
        const bool dark = isDarkSurface (PinkXP::content);
        if (mode == PaletteId::studio)
            return dark ? juce::Colour (0xffff6068) : juce::Colour (0xffd61e32);
        if (mode == PaletteId::dualAccent)
            return synthDualSecondaryOn (PinkXP::content, dark ? 2.8f : 2.4f);
        if (! isThemeLinked (mode))
            return samplePalette (mode, 0.95f, ! dark);
        return PinkXP::Craft::secondaryAccentOn (PinkXP::content, monoFallback, dark ? 2.6f : 2.3f);
    }

    void savePaletteId (juce::ValueTree& state, const juce::Identifier& propName, PaletteId id)
    {
        state.setProperty (propName, juce::String (paletteIdToString (id)), nullptr);
    }

    bool loadPaletteId (const juce::ValueTree& state, const juce::Identifier& propName, PaletteId& out)
    {
        if (! state.hasProperty (propName))
            return false;
        return paletteIdFromString (state.getProperty (propName).toString(), out);
    }

    juce::String rgb24ToHex (juce::uint32 rgb24)
    {
        char buf[16];
        std::snprintf (buf, sizeof (buf), "#%06X", (unsigned int) (rgb24 & 0xFFFFFFu));
        return juce::String (buf);
    }

    bool parseRgb24Hex (const juce::String& text, juce::uint32& outRgb24) noexcept
    {
        auto s = text.trim();
        if (s.startsWithChar ('#'))
            s = s.substring (1);
        else if (s.startsWithIgnoreCase ("0x"))
            s = s.substring (2);
        s = s.trim();
        if (s.length() != 6)
            return false;
        juce::uint32 val = 0;
        for (int i = 0; i < 6; ++i)
        {
            const juce::juce_wchar ch = s[i];
            juce::uint32 nib = 0;
            if      (ch >= '0' && ch <= '9') nib = (juce::uint32) (ch - '0');
            else if (ch >= 'a' && ch <= 'f') nib = (juce::uint32) (ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') nib = (juce::uint32) (ch - 'A' + 10);
            else return false;
            val = (val << 4) | nib;
        }
        outRgb24 = val & 0xFFFFFFu;
        return true;
    }

    void saveRgb24 (juce::ValueTree& state, const juce::Identifier& propName, juce::uint32 rgb24)
    {
        state.setProperty (propName, rgb24ToHex (rgb24), nullptr);
    }

    bool loadRgb24 (const juce::ValueTree& state, const juce::Identifier& propName, juce::uint32& outRgb24)
    {
        if (! state.hasProperty (propName))
            return false;
        const auto var = state.getProperty (propName);
        if (var.isString())
            return parseRgb24Hex (var.toString(), outRgb24);
        if (var.isInt() || var.isInt64() || var.isDouble())
        {
            outRgb24 = (juce::uint32) ((juce::int64) var) & 0xFFFFFFu;
            return true;
        }
        return false;
    }
} // namespace y2k::palette
