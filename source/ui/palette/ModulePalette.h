// ==========================================================
// ModulePalette.h -- Unified Single Source of Truth for Module Color Schemes
//
// Centralizes all visualizer, scope, scatter, and level-meter color schemes:
//   1. Semantic theme anchors (`meterPrimaryOn`, `meterSecondaryOn`, `synthDualSecondaryOn`)
//      always rooted on Role::Chart x Role::Accent2 (fixing Starlight / Matcha Soda
//      dual-accent collapse where titlebar `sel == accent2`).
//   2. Explicit `Dual Accent` mode works vividly on EVERY theme:
//      - Dual-accent / tri-role themes use exact Role::Chart x Role::Accent2.
//      - Chromatic Mono themes (Black Pink, Jungle, Bubblegum, Crimson Noir, Win XP)
//        synthesize a clean OKLCH split-complementary partner (+195 deg) matched to
//        active lightness/vibrance.
//      - Neutral greyscale themes (Void Grey, Paper Grey) stay crisp high-contrast
//        achromatic monochrome without random color pollution.
//      - Meanwhile `Theme` mode stays 100% pure single-hue on Mono themes.
//   3. One shared 256-entry OKLab/OKLCH LUT cache across all modules (zero copy-paste
//      RGB stop tables, dark/light polarity safe, O(1) per-pixel/vertex sampling).
//   4. Stable string IDs for forward-compatible serialization (`paletteId` property)
//      with lossless migration from every module's legacy integer/boolean state keys.
// ==========================================================
#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <cstdint>

namespace y2k::palette
{
    enum class PaletteId : int
    {
        theme      = 0,  // "theme"      : Faithful to active Y2K Theme (mono on Mono, subtle accent2 highlights on Dual)
        dualAccent = 1,  // "dual_accent": Full-body Chart <-> Accent2 vivid clash (auto-paired on Mono themes)
        miniMeter  = 2,  // "minimeter"  : Deep indigo -> violet -> neon magenta -> ice pink
        heat       = 3,  // "heat"       : Unified thermal ramp (obsidian -> crimson -> orange -> gold -> white)
        magma      = 4,  // "magma"      : Perceptually uniform Magma
        inferno    = 5,  // "inferno"    : Perceptually uniform Inferno
        plasma     = 6,  // "plasma"     : Perceptually uniform Plasma
        ice        = 7,  // "ice"        : Deep navy -> electric cyan -> arctic white
        viridis    = 8,  // "viridis"    : Perceptually uniform Viridis
        mono       = 9,  // "mono"       : Crisp OLED greyscale / studio white
        rainbow    = 10, // "rainbow"    : 12-tone chromatic / full spectral rainbow
        phosphor   = 11, // "phosphor"   : Classic CRT phosphor green
        studio     = 12, // "studio"     : Broadcast green -> amber -> red (or L/R cyan-orange on StereoMap)
        warmVu     = 13, // "warm_vu"    : Vintage warm amber VU lamp + red overload
        threeBand  = 14, // "three_band" : 3-band frequency split (red low / violet-blue mid / cyan high)
        pitch      = 15, // Pitch class, independent of the continuous rainbow ramp
        COUNT      = 16
    };

    static constexpr int kPaletteLutSize   = 256;
    static constexpr int kRadialLutSize    = 33;

    // ---- Serialization helpers ----
    const char* paletteIdToString (PaletteId id) noexcept;
    bool        paletteIdFromString (const juce::String& str, PaletteId& out) noexcept;
    bool        isThemeLinked (PaletteId id) noexcept;
    bool        prefersDarkCanvas (PaletteId id) noexcept;

    // ---- Curated module rosters (canonical display order + helper mapping) ----
    // Map between a UI choice index [0..count-1] and PaletteId safely.
    inline int indexInRoster (const PaletteId* roster, int count, PaletteId id, int fallback = 0) noexcept
    {
        for (int i = 0; i < count; ++i)
            if (roster[i] == id)
                return i;
        return fallback;
    }

    inline PaletteId paletteAtRoster (const PaletteId* roster, int count, int idx) noexcept
    {
        if (count <= 0)
            return PaletteId::theme;
        return roster[juce::jlimit (0, count - 1, idx)];
    }

    // ---- Surface & semantic theme anchor helpers ----
    bool isDarkSurface (juce::Colour surface) noexcept;

    // Primary meter anchor (strictly rooted on Role::Chart / PinkXP::chartAnchor, never titlebar sel).
    juce::Colour meterPrimaryOn (juce::Colour surface, float minContrast = 2.6f) noexcept;

    // Secondary meter anchor for explicit Dual Accent mode:
    //   - Dual-accent themes: exact Role::Accent2 (with light-canvas vibrant contrast guard).
    //   - Chromatic Mono themes: OKLCH +195 deg split-complementary vivid partner.
    //   - Pure greyscale themes (Void / Paper Grey): high-contrast achromatic silver/ink.
    juce::Colour synthDualSecondaryOn (juce::Colour surface, float minContrast = 2.6f) noexcept;

    // Unified secondary anchor:
    //   - forceDualAccent == true  -> synthDualSecondaryOn (always contrasts even on Mono themes).
    //   - forceDualAccent == false -> theme-faithful (exact accent2 on Dual themes; monoFallback on Mono).
    juce::Colour meterSecondaryOn (juce::Colour surface,
                                   bool forceDualAccent,
                                   juce::Colour monoFallback,
                                   float minContrast = 2.6f) noexcept;

    // Direct 2-pole vivid interpolation from Primary (t=0) to Secondary (t=1).
    // On Mono themes with forceDualAccent=true, transitions Primary -> synthesized partner.
    // On Mono themes with forceDualAccent=false, stays pure single-hue tonal ramp.
    juce::Colour sampleDualPole (float t,
                                 juce::Colour surface,
                                 bool forceDualAccent = true,
                                 float minContrast = 2.6f) noexcept;

    // ---- Cached 256-entry studio ramp LUT (O(1) hot-path lookup) ----
    const std::array<juce::Colour, kPaletteLutSize>& getPaletteLut (PaletteId id, bool lightCanvas) noexcept;

    // Sample any unified palette at normalized t in [0, 1] (0 = quiet/low, 1 = loud/high).
    // Both Dark and Light polarity are strictly monotonic in visual prominence:
    //   - Dark canvas: low t is dark/subtle, high t is bright/vivid.
    //   - Light canvas: low t is airy/pastel, high t is rich/saturated (never inverted!).
    juce::Colour samplePalette (PaletteId id, float t, bool lightCanvas) noexcept;

    // Unified highlight / contour line colour matching each palette & canvas polarity.
    juce::Colour contourColourFor (PaletteId id, bool darkCanvas) noexcept;

    // Unified secondary trace colour (Mid+Side side curve, L+R right curve, dual channel).
    juce::Colour secondaryTraceColourFor (PaletteId id, bool darkCanvas, juce::Colour surface) noexcept;

    // 12-semitone chromatic pitch colour (C=0..B=11), vibrant and readable on dark or light canvas.
    juce::Colour pitchClassColour (int pitchClass, bool darkCanvas, float alpha = 1.0f) noexcept;

    // Continuous MIDI note -> 12-tone chromatic colour (smooth across semitones or snapped).
    juce::Colour samplePitchChromatic (float midiNote, bool darkCanvas, float confidence = 1.0f) noexcept;

    // Radial scatter LUT (33 steps, center=0 -> rim=32) for Oscilloscope X-Y/Liss, StereoField, Phase Gonio.
    void buildRadialScatterLut (PaletteId id,
                                std::array<juce::Colour, kRadialLutSize>& outLut,
                                float alpha = 1.0f) noexcept;

    inline juce::Colour sampleRadialScatterLut (const std::array<juce::Colour, kRadialLutSize>& lut,
                                                float normalizedRadius) noexcept
    {
        const float r = juce::jlimit (0.0f, 1.0f, normalizedRadius);
        const int idx = juce::jlimit (0, kRadialLutSize - 1,
                                      juce::roundToInt (r * (float) (kRadialLutSize - 1)));
        return lut[(size_t) idx];
    }

    // Level-meter zone colour for Loudness / Dynamics / FineSplit meters (Theme / Dual Accent / Studio).
    //   - isLufs: warn threshold -9 LUFS, mid -14 LUFS
    //   - dBFS/dBTP: warn threshold -3 dBFS, mid -9 dBFS
    juce::Colour levelMeterZoneColour (PaletteId mode, float db, bool isLufs) noexcept;

    // Peak-hold cap / target line colour for Loudness / Dynamics / Phase Width / VU.
    juce::Colour levelMeterAccentCap (PaletteId mode, juce::Colour monoFallback) noexcept;

    // ---- Shared ValueTree persistence helpers (write paletteId + legacy fallback) ----
    void savePaletteId (juce::ValueTree& state, const juce::Identifier& propName, PaletteId id);
    bool loadPaletteId (const juce::ValueTree& state, const juce::Identifier& propName, PaletteId& out);

    // ---- RGB24 colour helpers (for custom 3-band / per-module colour parameters) ----
    inline juce::Colour rgb24ToColour (juce::uint32 rgb24, float alpha = 1.0f) noexcept
    {
        return juce::Colour (0xFF000000u | (rgb24 & 0xFFFFFFu)).withAlpha (juce::jlimit (0.0f, 1.0f, alpha));
    }

    inline juce::uint32 colourToRgb24 (juce::Colour c) noexcept
    {
        return c.getARGB() & 0xFFFFFFu;
    }

    inline juce::uint32 paramDoubleToRgb24 (double v) noexcept
    {
        if (! std::isfinite (v))
            return 0xFFFFFFu;
        const auto rounded = (juce::int64) std::llround (v);
        return (juce::uint32) juce::jlimit<juce::int64> (0, 0xFFFFFF, rounded);
    }

    juce::String rgb24ToHex (juce::uint32 rgb24);
    bool         parseRgb24Hex (const juce::String& text, juce::uint32& outRgb24) noexcept;
    void         saveRgb24 (juce::ValueTree& state, const juce::Identifier& propName, juce::uint32 rgb24);
    bool         loadRgb24 (const juce::ValueTree& state, const juce::Identifier& propName, juce::uint32& outRgb24);

    // Waveform, Woven Scope and Harmonic Roll used "rainbow" for pitch before
    // adopting the continuous ramp. A layout without this flag keeps its old meaning.
    inline void savePitchAwarePalette (juce::ValueTree& state, PaletteId id)
    {
        savePaletteId (state, "paletteId", id);
        if (id == PaletteId::rainbow)
            state.setProperty ("continuousRainbow", true, nullptr);
    }

    inline bool loadPitchAwarePalette (const juce::ValueTree& state, PaletteId& id)
    {
        if (! loadPaletteId (state, "paletteId", id)) return false;
        if (id == PaletteId::rainbow && ! (bool) state.getProperty ("continuousRainbow", false))
            id = PaletteId::pitch;
        return true;
    }

    // ---- Shared parameter choices helpers ----
    // Always append specialist modes after the shared choices. Persist IDs, not menu offsets.
    inline constexpr std::array standardIds {
        PaletteId::theme, PaletteId::dualAccent, PaletteId::miniMeter, PaletteId::heat,
        PaletteId::magma, PaletteId::inferno, PaletteId::plasma, PaletteId::ice,
        PaletteId::viridis, PaletteId::mono, PaletteId::rainbow
    };
    inline constexpr int kStandardVizCount = (int) standardIds.size();
    inline constexpr const auto& standardVizRoster() noexcept { return standardIds; }

    template <typename... Extra>
    constexpr auto withStandardIds (Extra... extra) noexcept
    {
        std::array<PaletteId, standardIds.size() + sizeof... (Extra)> result {};
        size_t i = 0;
        for (auto id : standardIds) result[i++] = id;
        ((result[i++] = extra), ...);
        return result;
    }

    inline juce::StringArray standardVizLabels (std::initializer_list<const char*> extras = {})
    {
        juce::StringArray labels { "Theme", "Dual Accent", "MiniMeter", "Heat", "Magma",
                                   "Inferno", "Plasma", "Ice", "Viridis", "Mono", "Rainbow" };
        for (auto label : extras) labels.add (label);
        return labels;
    }

    inline constexpr int kScatterCount = kStandardVizCount;
    inline constexpr const auto& scatterRoster() noexcept { return standardIds; }
    inline juce::StringArray scatterLabels() { return standardVizLabels(); }

    inline constexpr auto levelIds = withStandardIds (PaletteId::studio);
    inline constexpr int kLevelMeterCount = (int) levelIds.size();
    inline constexpr const auto& levelMeterRoster() noexcept { return levelIds; }
    inline juce::StringArray levelMeterLabels() { return standardVizLabels ({ "Studio" }); }
} // namespace y2k::palette
