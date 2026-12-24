#pragma once

#include "source/ui/MilkdropPresetIndex.h"
#include "source/ui/MilkdropPresetTagTable.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <mutex>
#include <numeric>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// ============================================================================
// MilkdropPresetTags.h — Pure C++17 18-Tag Content Classifier & Filter Engine
//
//   Zero JUCE dependencies (safe in any C++17 / Objective-C++ TU & unit test).
//   Provides:
//     1) 18 style tags + two independent exclusions in 6 visual groups
//     2) O(log N) zero-I/O lookup for all 9,921 shipped `.milk` presets via
//        `kShippedPresetTagTable` (64-bit FNV-1a normalized filename hash)
//     3) Fast zero-regex pure-C++17 `.milk` content parser (`classifyPresetContent`)
//        reuses offline projectM measurements for identical content, with a
//        cached source-based fallback for unmeasured `.milk` files
//     4) `ALL` (intersection) & `ANY` (union) multi-tag filter evaluation and
//        wrap-around / deduplicated-random filtered navigation helpers
// ============================================================================
namespace y2k::milkdrop
{

enum class PresetTagId : std::uint8_t
{
    // Group 0: Symmetry & Fractal (对称与分形)
    kCentrosymmetric = 0,
    kAxialMirror     = 1,
    kKaleidoscope    = 2,
    kFractal         = 3,

    // Group 1: Space & Geometry (空间与几何)
    kTunnelVortex    = 4,
    kSpatial3D       = 5,
    kGridLattice     = 6,
    kGeometricShapes = 7,

    // Group 2: Visual Motif (视觉母题)
    kWaveformScope   = 8,
    kParticlesCosmic = 9,
    kLiquidPlasma    = 10,
    kTrailsEcho      = 11,

    // Group 3: Motion & Energy (律动与能量)
    kBeatIntense     = 12,
    kAmbientCalm     = 13,
    kGlitchAcid      = 14,

    // Group 4: Color & Era (色彩与世代)
    kVibrantMultiHue = 15,
    kMonoMinimal     = 16,
    kClassicMD1      = 17,

    kFlashes         = 18,
    kFastColours     = 19,
    kCount           = 20
};

inline constexpr int           kPresetTagCount      = static_cast<int> (PresetTagId::kCount);
inline constexpr int           kPresetGroupCount    = kFilterGroupCount;
inline constexpr int           kPresetTagGroupCount = kPresetGroupCount;
inline constexpr std::uint32_t kAllPresetTagsMask   = (1u << kPresetTagCount) - 1u;
inline constexpr std::uint32_t kPresetFilterMask   = kAllPresetTagsMask | kReviewExcluded;

constexpr std::uint32_t tagBit (PresetTagId id) noexcept
{
    return 1u << static_cast<std::uint8_t> (id);
}

static_assert (kPresetTagCount == kFilterChipCount
               && (kAllPresetTagsMask & kReviewExcluded) == 0u
               && tagBit (PresetTagId::kFlashes) == kExcludeFlashes
               && tagBit (PresetTagId::kFastColours) == kExcludeFastColours);

struct PresetTagMeta
{
    PresetTagId id;
    int         groupIndex;   // Stable ID, independent of display order
    const char* slug;         // Stable serialization / test identifier
    const char* displayName;  // English source UI label (passed to y2k::tr)
    const char* helpSummary;  // English source tooltip body (passed to y2k::tr)
};

struct PresetTagGroupMeta
{
    int         groupIndex;
    const char* displayName;  // English source group title (passed to y2k::tr)
    int         firstTagIndex;
    int         tagCount;
};

inline constexpr std::array<PresetTagGroupMeta, kPresetGroupCount> kPresetTagGroups {{
    { 5, "Reduce flashes",   18, 2 },
    { 0, "Symmetry & Fractal", 0,  4 },
    { 1, "Space & Geometry",   4,  4 },
    { 2, "Visual Motif",       8,  4 },
    { 3, "Motion & Energy",    12, 3 },
    { 4, "Color & Era",        15, 3 },
}};

inline constexpr std::array<PresetTagMeta, kPresetTagCount> kPresetTagDefs {{
    // Group 0: Symmetry & Fractal
    { PresetTagId::kCentrosymmetric, 0, "centrosymmetric", "Centro / Radial",
      "180-degree central point symmetry, radial rings and polar mandalas." },
    { PresetTagId::kAxialMirror,     0, "axial_mirror",    "Axial Mirror",
      "Left-right or top-bottom bilateral mirror reflection." },
    { PresetTagId::kKaleidoscope,    0, "kaleidoscope",    "Kaleidoscope",
      "Multi-sector angular mirror folding and prismatic wedges." },
    { PresetTagId::kFractal,         0, "fractal",         "Fractal",
      "Self-similar recursive folds, Julia and Mandelbrot complex planes." },

    // Group 1: Space & Geometry
    { PresetTagId::kTunnelVortex,    1, "tunnel_vortex",   "Tunnel / Vortex",
      "Deep zoom tunnels, wormholes and rotating spiral vortices." },
    { PresetTagId::kSpatial3D,       1, "spatial_3d",      "3D Space",
      "3D perspective projection, raymarched forms and spatial matrices." },
    { PresetTagId::kGridLattice,     1, "grid_lattice",    "Grid / Matrix",
      "Tiled UV grids, pixel mosaics, checkerboards and circuit lattices." },
    { PresetTagId::kGeometricShapes, 1, "polygons",        "Polygons",
      "Crisp multi-sided geometric polygons and structured shapes." },

    // Group 2: Visual Motif
    { PresetTagId::kWaveformScope,   2, "waveform",        "Waveform",
      "Prominent oscilloscope ribbons, audio curves and laser lines." },
    { PresetTagId::kParticlesCosmic, 2, "particles",       "Particles",
      "Point-sprite starfields, sparks, cosmic dust and nebulae." },
    { PresetTagId::kLiquidPlasma,    2, "liquid_plasma",   "Liquid / Plasma",
      "Organic fluid advection, reaction-diffusion, smoke and molten plasma." },
    { PresetTagId::kTrailsEcho,      2, "trails_echo",     "Trails / Echo",
      "Long feedback persistence, motion trails and video echo." },

    // Group 3: Motion & Energy
    { PresetTagId::kBeatIntense,     3, "high_energy",     "High Energy",
      "Strong bass and beat-reactive kinetic cuts and surges." },
    { PresetTagId::kAmbientCalm,     3, "ambient",         "Ambient",
      "Gentle low-velocity drift and smooth hypnotic motion." },
    { PresetTagId::kGlitchAcid,      3, "glitch_acid",     "Glitch / Acid",
      "Solarize, invert, chromatic RGB split and cyber strobe distortion." },

    // Group 4: Color & Era
    { PresetTagId::kVibrantMultiHue, 4, "neon_rgb",        "Neon / RGB",
      "High-saturation electric neon glow and multi-hue rainbow cycling." },
    { PresetTagId::kMonoMinimal,     4, "mono_dark",       "Mono / Dark",
      "Monochrome, noir shadow contrast and minimal dark palettes." },
    { PresetTagId::kClassicMD1,      4, "classic_md1",     "Classic MD1",
      "Classic equation-only MilkDrop 1 era presets without HLSL pixel shaders." },

    { PresetTagId::kFlashes, 5, "exclude_flashes", "Skip bright flashes",
      "Skip presets likely to flash white or pulse sharply. Estimates can miss flashes." },
    { PresetTagId::kFastColours, 5, "exclude_fast_colour", "Skip rapid colors",
      "Skip likely rapid color changes, even in ANY mode. Detection is approximate." },
}};

inline int countActiveTagBits (std::uint32_t mask) noexcept
{
    mask &= kAllPresetTagsMask;
    int count = 0;
    while (mask != 0u)
    {
        mask &= (mask - 1u);
        ++count;
    }
    return count;
}

inline bool presetMatchesFlashFilter (std::uint32_t presetRisks, std::uint32_t filterMask) noexcept
{
    const bool hasSelectedRisk = (presetRisks & filterMask & kDefaultExclusions) != 0u;
    return (filterMask & kReviewExcluded) != 0u ? hasSelectedRisk : ! hasSelectedRisk;
}

inline bool presetMatchesTagFilter (std::uint32_t presetTags,
                                    std::uint32_t activeFilterMask,
                                    bool          matchAll) noexcept
{
    if (! presetMatchesFlashFilter (presetTags, activeFilterMask))
        return false;
    // Review the entire set rejected by the enabled flash rules.
    if ((activeFilterMask & kReviewExcluded) != 0u)
        return true;
    const std::uint32_t active = activeFilterMask & kAllPresetTagsMask & ~kDefaultExclusions;
    if (active == 0u)
        return true;

    if (matchAll)
        return (presetTags & active) == active;

    return (presetTags & active) != 0u;
}

// Extract basename after last '/' or '\\'
inline std::string_view extractPresetFileNameView (std::string_view pathOrName) noexcept
{
    const auto slash = pathOrName.find_last_of ("/\\");
    return (slash == std::string_view::npos) ? pathOrName : pathOrName.substr (slash + 1u);
}

// 64-bit FNV-1a over ASCII-lowercased filename bytes (matches offline table generator 1:1)
inline std::uint64_t hashPresetFileNameLower (std::string_view pathOrName) noexcept
{
    const std::string_view base = extractPresetFileNameView (pathOrName);
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (unsigned char b : base)
    {
        if (b >= 'A' && b <= 'Z')
            b = static_cast<unsigned char> (b + 32u);
        h ^= static_cast<std::uint64_t> (b);
        h *= 0x100000001B3ull;
    }
    return h;
}

inline std::uint32_t lookupShippedPresetTags (std::string_view pathOrName) noexcept
{
    const std::string_view base = extractPresetFileNameView (pathOrName);
    if (base.empty())
        return 0u;

    const std::uint64_t targetHash = hashPresetFileNameLower (base);
    const auto* begin = kShippedPresetTagTable;
    const auto* end   = kShippedPresetTagTable + kShippedPresetTagCount;
    const auto* it    = std::lower_bound (begin, end, targetHash,
                                          [] (const ShippedPresetTagEntry& e, std::uint64_t h) noexcept
                                          {
                                              return e.nameHash < h;
                                          });
    if (it != end && it->nameHash == targetHash)
        return it->tagMask;

    return 0u;
}

namespace detail
{

// The name index remains the zero-I/O path. For imported or renamed files
// match content instead, ignoring UTF-8 BOM and Windows/Unix line endings.
inline std::uint64_t hashPresetContent (std::string_view text) noexcept
{
    if (text.substr (0, 3) == "\xef\xbb\xbf")
        text.remove_prefix (3);
    std::uint64_t hash = 0xCBF29CE484222325ull;
    for (unsigned char c : text)
        if (c != '\r')
            hash = (hash ^ c) * 0x100000001B3ull;
    return hash;
}

inline const ShippedPresetTagEntry* findShippedContent (std::string_view text)
{
    // Build this small secondary index only on the first custom preset.
    static_assert (kShippedPresetTagCount <= 65536);
    static const auto order = []
    {
        std::array<std::uint16_t, kShippedPresetTagCount> rows {};
        std::iota (rows.begin(), rows.end(), 0);
        std::sort (rows.begin(), rows.end(), [] (auto a, auto b)
        {
            return kShippedPresetTagTable[a].contentHash < kShippedPresetTagTable[b].contentHash;
        });
        return rows;
    }();
    const auto hash = hashPresetContent (text);
    const auto it = std::lower_bound (order.begin(), order.end(), hash, [] (auto row, auto target)
    {
        return kShippedPresetTagTable[row].contentHash < target;
    });
    return it != order.end() && kShippedPresetTagTable[*it].contentHash == hash
        ? &kShippedPresetTagTable[*it] : nullptr;
}

inline bool isTagWordChar (char c) noexcept
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c == '_');
}

inline std::string_view trimAsciiView (std::string_view sv) noexcept
{
    while (! sv.empty() && static_cast<unsigned char> (sv.front()) <= 32u)
        sv.remove_prefix (1u);
    while (! sv.empty() && static_cast<unsigned char> (sv.back()) <= 32u)
        sv.remove_suffix (1u);
    return sv;
}

inline bool containsSubstr (std::string_view hay, std::string_view needle) noexcept
{
    return ! needle.empty() && hay.find (needle) != std::string_view::npos;
}

inline int countSubstr (std::string_view hay, std::string_view needle) noexcept
{
    if (needle.empty())
        return 0;
    int cnt = 0;
    std::size_t pos = 0;
    while ((pos = hay.find (needle, pos)) != std::string_view::npos)
    {
        ++cnt;
        pos += needle.size();
    }
    return cnt;
}

inline bool hasWord (std::string_view hayLower, std::string_view word) noexcept
{
    if (word.empty())
        return false;
    std::size_t pos = 0;
    while ((pos = hayLower.find (word, pos)) != std::string_view::npos)
    {
        const bool beforeOk = (pos == 0u) || (! isTagWordChar (hayLower[pos - 1u]));
        const bool afterOk  = (pos + word.size() >= hayLower.size())
                           || (! isTagWordChar (hayLower[pos + word.size()]));
        if (beforeOk && afterOk)
            return true;
        ++pos;
    }
    return false;
}

inline bool hasWordPrefix (std::string_view hayLower, std::string_view prefix) noexcept
{
    if (prefix.empty())
        return false;
    std::size_t pos = 0;
    while ((pos = hayLower.find (prefix, pos)) != std::string_view::npos)
    {
        if (pos == 0u || (! isTagWordChar (hayLower[pos - 1u])))
            return true;
        ++pos;
    }
    return false;
}

inline int countWord (std::string_view hayLower, std::string_view word) noexcept
{
    if (word.empty())
        return 0;
    int cnt = 0;
    std::size_t pos = 0;
    while ((pos = hayLower.find (word, pos)) != std::string_view::npos)
    {
        const bool beforeOk = (pos == 0u) || (! isTagWordChar (hayLower[pos - 1u]));
        const bool afterOk  = (pos + word.size() >= hayLower.size())
                           || (! isTagWordChar (hayLower[pos + word.size()]));
        if (beforeOk && afterOk)
            ++cnt;
        pos += word.size();
    }
    return cnt;
}

template <std::size_t N>
inline bool hasAnyWordPrefix (std::string_view hayLower,
                              const std::array<std::string_view, N>& prefixes) noexcept
{
    for (const auto p : prefixes)
        if (hasWordPrefix (hayLower, p))
            return true;
    return false;
}

inline bool tryParseStrictFloat (std::string_view s, double& outVal) noexcept
{
    s = trimAsciiView (s);
    const std::size_t n = s.size();
    if (n == 0u || n > 60u)
        return false;

    std::size_t i = 0u;
    bool neg = false;
    if (s[i] == '+' || s[i] == '-')
    {
        neg = (s[i] == '-');
        ++i;
        if (i >= n)
            return false;
    }

    double intPart = 0.0;
    std::size_t digitCount = 0u;
    while (i < n && s[i] >= '0' && s[i] <= '9')
    {
        intPart = intPart * 10.0 + static_cast<double> (s[i] - '0');
        ++digitCount;
        ++i;
    }

    double fracPart = 0.0;
    double fracScale = 1.0;
    if (i < n && s[i] == '.')
    {
        ++i;
        while (i < n && s[i] >= '0' && s[i] <= '9')
        {
            fracPart = fracPart * 10.0 + static_cast<double> (s[i] - '0');
            fracScale *= 10.0;
            ++digitCount;
            ++i;
        }
    }

    if (digitCount == 0u)
        return false;

    double val = intPart + (fracPart / fracScale);

    if (i < n && (s[i] == 'e' || s[i] == 'E'))
    {
        ++i;
        bool expNeg = false;
        if (i < n && (s[i] == '+' || s[i] == '-'))
        {
            expNeg = (s[i] == '-');
            ++i;
        }
        std::size_t expDigits = 0u;
        int expVal = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9')
        {
            if (expVal < 1000)
                expVal = expVal * 10 + static_cast<int> (s[i] - '0');
            ++expDigits;
            ++i;
        }
        if (expDigits == 0u)
            return false;
        val *= std::pow (10.0, expNeg ? -static_cast<double> (expVal) : static_cast<double> (expVal));
    }

    if (i != n || ! std::isfinite (val))
        return false;

    outVal = neg ? -val : val;
    return true;
}

#if defined(_WIN32)
inline std::wstring utf8ToWide (std::string_view utf8)
{
    std::wstring out;
    out.reserve (utf8.size());
    std::size_t i = 0;
    while (i < utf8.size())
    {
        std::uint32_t cp = 0;
        const unsigned char b0 = static_cast<unsigned char> (utf8[i]);
        if (b0 < 0x80u)
        {
            cp = b0;
            ++i;
        }
        else if ((b0 & 0xE0u) == 0xC0u && i + 1u < utf8.size())
        {
            cp = ((b0 & 0x1Fu) << 6) | (static_cast<unsigned char> (utf8[i + 1u]) & 0x3Fu);
            i += 2u;
        }
        else if ((b0 & 0xF0u) == 0xE0u && i + 2u < utf8.size())
        {
            cp = ((b0 & 0x0Fu) << 12)
               | ((static_cast<unsigned char> (utf8[i + 1u]) & 0x3Fu) << 6)
               |  (static_cast<unsigned char> (utf8[i + 2u]) & 0x3Fu);
            i += 3u;
        }
        else if ((b0 & 0xF8u) == 0xF0u && i + 3u < utf8.size())
        {
            cp = ((b0 & 0x07u) << 18)
               | ((static_cast<unsigned char> (utf8[i + 1u]) & 0x3Fu) << 12)
               | ((static_cast<unsigned char> (utf8[i + 2u]) & 0x3Fu) << 6)
               |  (static_cast<unsigned char> (utf8[i + 3u]) & 0x3Fu);
            i += 4u;
        }
        else
        {
            cp = b0;
            ++i;
        }

        if (cp <= 0xFFFFu)
        {
            out.push_back (static_cast<wchar_t> (cp));
        }
        else if (cp <= 0x10FFFFu)
        {
            cp -= 0x10000u;
            out.push_back (static_cast<wchar_t> (0xD800u + (cp >> 10)));
            out.push_back (static_cast<wchar_t> (0xDC00u + (cp & 0x3FFu)));
        }
    }
    return out;
}
#endif

inline bool readTextFileBounded (std::string_view fullPathUtf8, std::string& outText)
{
    outText.clear();
    if (fullPathUtf8.empty())
        return false;

#if defined(_WIN32)
    std::ifstream ifs (std::filesystem::path (utf8ToWide (fullPathUtf8)), std::ios::binary);
#else
    std::ifstream ifs (std::string (fullPathUtf8), std::ios::binary);
#endif
    if (! ifs.is_open())
        return false;

    constexpr std::size_t kMaxMilkBytes = 512u * 1024u;
    outText.resize (kMaxMilkBytes);
    ifs.read (outText.data(), static_cast<std::streamsize> (kMaxMilkBytes));
    const auto got = static_cast<std::size_t> (ifs.gcount());
    outText.resize (got);
    return got > 0u;
}

// A warp shader can change rapidly from frame to frame without an explicit
// time or beat expression. Flag amplified inverted colour feedback when the
// composite shader also uses the feedback to blend towards overbright white.
inline bool hasInvertedFeedbackFlash (std::string_view code) noexcept
{
    using View = std::string_view;
    const auto hasShaderAssignment = [code] (View shader, View assignment, auto matches)
    {
        for (auto pos = code.find (assignment); pos != View::npos; pos = code.find (assignment, pos + 1))
        {
            if (pos != 0 && isTagWordChar (code[pos - 1]))
                continue;
            const auto previousLine = code.rfind ('\n', pos);
            const auto lineStart = previousLine == View::npos ? 0 : previousLine + 1;
            if (code.substr (lineStart, shader.size()) != shader)
                continue;
            const auto start = pos + assignment.size();
            const auto end = code.find_first_of (";\n}", start);
            if (matches (code.substr (start, end == View::npos ? end : end - start)))
                return true;
        }
        return false;
    };

    const bool invertedWarp = hasShaderAssignment ("warp_", "ret=cross(", [] (View rhs)
    {
        constexpr View invertedRet = "-ret)*";
        const auto inversion = rhs.find (invertedRet);
        if (inversion == View::npos)
            return false;
        const auto comma = rhs.rfind (',', inversion);
        double white = 0.0, gain = 0.0;
        return comma != View::npos
            && tryParseStrictFloat (rhs.substr (comma + 1, inversion - comma - 1), white) && white == 1.0
            && tryParseStrictFloat (rhs.substr (inversion + invertedRet.size()), gain) && gain > 1.0;
    });
    return invertedWarp && hasShaderAssignment ("comp_", "ret=lerp(ret,", [] (View rhs)
    {
        const auto comma = rhs.find (',');
        double white = 0.0;
        if (comma == View::npos || ! tryParseStrictFloat (rhs.substr (0, comma), white) || white < 1.5)
            return false;
        const auto weight = rhs.substr (comma + 1);
        return weight.rfind ("getpixel(", 0) == 0 || weight.rfind ("tex2d(sampler_main,", 0) == 0
            || weight.rfind ("tex2d(sampler_pc_main,", 0) == 0;
    });
}

struct FlashRiskInputs
{
    double waveAlpha = 1.0;
    double outerBorderSize = 0.0;
    double innerBorderSize = 0.0;
    double outerBorderAlpha = 0.0;
    double innerBorderAlpha = 0.0;
    double motionAlpha = 0.0;
    bool motionEnabled = false;
    bool warpEnabled = true;
    bool compEnabled = true;
    std::array<bool, 4> shapeEnabled {};
    std::array<bool, 4> waveEnabled {};
    std::array<double, 4> shapeRadius {};
};

// Fallback only for content without a rendered classification. File names,
// static tone mapping and rapidly changing texture coordinates alone do not
// describe a flash or a change in colour.
inline std::uint32_t estimateUnmeasuredRisks (std::string_view code, const FlashRiskInputs& input)
{
    using View = std::string_view;
    const auto oneOf = [] (View value, std::initializer_list<View> choices)
    {
        for (const auto choice : choices)
            if (value == choice)
                return true;
        return false;
    };
    const auto startsWith = [] (View value, View prefix) { return value.rfind (prefix, 0) == 0; };
    const auto skipCall = [] (View expression, std::size_t opening)
    {
        int depth = 0;
        for (auto i = opening; i < expression.size(); ++i)
        {
            if (expression[i] == '(') ++depth;
            if (expression[i] == ')' && --depth == 0) return i + 1;
        }
        return expression.size();
    };
    const auto splitArguments = [] (View args)
    {
        std::array<View, 3> parts {};
        std::size_t from = 0;
        unsigned used = 0;
        int depth = 0;
        for (std::size_t i = 0; i < args.size() && used < parts.size() - 1; ++i)
        {
            if (args[i] == '(') ++depth;
            if (args[i] == ')') --depth;
            if (args[i] == ',' && depth == 0)
            {
                parts[used++] = args.substr (from, i - from);
                from = i + 1;
            }
        }
        parts[used] = args.substr (from);
        return parts;
    };
    const auto hasChromaticVector = [&] (View expression)
    {
        for (auto start = expression.find ("float3("); start != View::npos;
             start = expression.find ("float3(", start + 7))
        {
            constexpr std::size_t prefixLength = 7;
            const auto end = skipCall (expression, start + prefixLength - 1);
            if (end <= start + prefixLength || expression[end - 1] != ')')
                continue;
            const auto channels = splitArguments (expression.substr (start + prefixLength, end - start - prefixLength - 1));
            const auto sameChannel = [] (View lhs, View rhs)
            {
                double a = 0.0, b = 0.0;
                return lhs == rhs || (tryParseStrictFloat (lhs, a) && tryParseStrictFloat (rhs, b) && a == b);
            };
            if (! channels[1].empty() && (channels[2].empty() || ! sameChannel (channels[0], channels[1])
                                                             || ! sameChannel (channels[0], channels[2])))
                return true;
        }
        return false;
    };
    const auto fastClock = [] (View expr, std::size_t begin, std::size_t end)
    {
        constexpr double minAngularRate = 18.85; // Three cycles per second.
        const auto digit = [] (char c) { return (c >= '0' && c <= '9') || c == '.'; };
        double factor = 0.0;
        if (begin > 1 && expr[begin - 1] == '*')
        {
            auto start = begin - 1;
            while (start > 0 && digit (expr[start - 1])) --start;
            if (tryParseStrictFloat (expr.substr (start, begin - 1 - start), factor) && factor >= minAngularRate)
                return true;
        }
        if (end + 1 < expr.size() && (expr[end] == '*' || expr[end] == '/'))
        {
            auto stop = end + 1;
            while (stop < expr.size() && digit (expr[stop])) ++stop;
            return tryParseStrictFloat (expr.substr (end + 1, stop - end - 1), factor)
                && (expr[end] == '*' ? factor >= minAngularRate : factor > 0.0 && factor <= 1.0 / minAngularRate);
        }
        return false;
    };
    const auto qRegister = [] (View name) -> unsigned
    {
        if (name.size() < 2 || name.size() > 3 || name.front() != 'q') return 0;
        unsigned index = 0;
        for (char c : name.substr (1))
        {
            if (c < '0' || c > '9') return 0;
            index = index * 10 + (unsigned) (c - '0');
        }
        return index <= 32 ? index : 0;
    };

    std::array<bool, 33> rapidQ {};
    std::array<std::vector<std::string>, 3> rapidNames;
    const auto isRapid = [&] (View expr, const std::vector<std::string>& aliases,
                              bool screenOutput = false, bool followAliases = true)
    {
        bool audio = false;
        bool step = expr.find_first_of ("?<>%") != View::npos;
        bool frame = false;
        int depth = 0;
        for (std::size_t i = 0; i < expr.size();)
        {
            if (! isTagWordChar (expr[i]))
            {
                if (expr[i] == '(') ++depth;
                if (expr[i] == ')' && depth > 0) --depth;
                ++i;
                continue;
            }
            const auto start = i;
            while (i < expr.size() && isTagWordChar (expr[i])) ++i;
            const View word = expr.substr (start, i - start);
            if (i < expr.size() && expr[i] == '('
                && (startsWith (word, "tex2d") || startsWith (word, "tex3d")
                    || oneOf (word, { "getpixel", "getblur1", "getblur2", "getblur3" })))
            {
                i = skipCall (expr, i);
                continue;
            }
            if ((followAliases && (rapidQ[qRegister (word)] || std::find (aliases.begin(), aliases.end(), word) != aliases.end()))
                || word == "rand_frame" || word == "frame_rand"
                || (word == "rand" && i < expr.size() && expr[i] == '(')
                || (word == "time" && fastClock (expr, start, i)))
                return true;
            const bool audioBand = oneOf (word, { "bass", "bass_att", "mid", "mid_att", "treb", "treb_att" });
            // Band-driven gamma/exponent adjustments can be almost colourless.
            // Only count large, direct gain terms here, not nested parameters.
            if (screenOutput && depth == 0 && audioBand && (start == 0 || expr[start - 1] == '+' || expr[start - 1] == '-')
                && i + 1 < expr.size() && expr[i] == '*')
            {
                auto stop = i + 1;
                while (stop < expr.size() && ((expr[stop] >= '0' && expr[stop] <= '9') || expr[stop] == '.')) ++stop;
                double gain = 0.0;
                if (tryParseStrictFloat (expr.substr (i + 1, stop - i - 1), gain) && gain >= 0.5)
                    return true;
            }
            audio |= audioBand || word == "beat" || word == "onset";
            step |= oneOf (word, { "if", "above", "below", "equal", "step", "sign", "floor", "int", "frac", "fmod", "mod" });
            frame |= word == "frame";
        }
        return step && (audio || frame);
    };
    const auto rapidAssignment = [&] (View target, View value, const std::vector<std::string>& aliases)
    {
        if (startsWith (value, "if(") && value.back() == ')' && skipCall (value, 2) == value.size())
        {
            const auto parts = splitArguments (value.substr (3, value.size() - 4));
            // A random draw kept in the same variable until the next trigger
            // changes only as often as its trigger, not at the render rate.
            if (parts[1] == target || parts[2] == target)
                return isRapid (parts[0], aliases);
        }
        // Decaying envelopes and local distance masks can follow a fast
        // signal for a long time without switching the whole output.
        if ((hasWord (value, target) && value.find ('*') != View::npos)
            || (hasWord (value, "length") && hasWordPrefix (value, "uv")))
            return false;
        return isRapid (value, aliases);
    };

    const bool checkFeedback = input.warpEnabled && input.compEnabled && code.find ("ret=cross(") != View::npos;
    std::string feedbackCode;
    struct ShaderOutputState
    {
        bool fastBranch = false;
        unsigned offsets = 0;
        unsigned inversions = 0;
    };
    std::array<ShaderOutputState, 2> shaderStates {};
    bool flash = false;
    bool colours = false;
    bool blockComment = false;
    while (! code.empty() && ! (flash && colours))
    {
        const auto lineEnd = code.find ('\n');
        View line = code.substr (0, lineEnd);
        code.remove_prefix (lineEnd == View::npos ? code.size() : lineEnd + 1);
        const auto keyEnd = line.find ('=');
        if (keyEnd == View::npos)
            continue;
        const auto key = line.substr (0, keyEnd);
        line.remove_prefix (keyEnd + 1);

        const bool frame = startsWith (key, "per_frame_") && ! startsWith (key, "per_frame_init_");
        const bool warp = input.warpEnabled && startsWith (key, "warp_");
        const bool comp = input.compEnabled && startsWith (key, "comp_");
        const int objectIndex = key.size() > 7 ? (startsWith (key, "shape_") ? key[6] : key[5]) - '0' : -1;
        const bool validIndex = objectIndex >= 0 && objectIndex < 4;
        const bool shape = validIndex && startsWith (key, "shape_") && key.find ("_per_frame") != View::npos
                           && input.shapeEnabled[(std::size_t) objectIndex] && input.shapeRadius[(std::size_t) objectIndex] >= 0.15;
        const bool wave = validIndex && startsWith (key, "wave_") && key.find ("_per_") != View::npos
                          && input.waveEnabled[(std::size_t) objectIndex];
        if (! frame && ! warp && ! comp && ! shape && ! wave)
            continue;
        auto& stageNames = rapidNames[comp ? 2u : (warp ? 1u : 0u)];
        auto& shaderState = shaderStates[comp ? 1u : 0u];

        // Keep the assignment stage from the numbered key on every statement.
        // Skip commented code, even when a block spans multiple numbered lines.
        std::string uncommented;
        if (blockComment || line.find ("/*") != View::npos)
        {
            while (! line.empty())
            {
                const auto comment = line.find (blockComment ? "*/" : "/*");
                if (! blockComment) uncommented.append (line.substr (0, comment));
                if (comment == View::npos) break;
                blockComment = ! blockComment;
                line.remove_prefix (comment + 2);
            }
            line = uncommented;
        }
        if (checkFeedback && (warp || comp))
        {
            feedbackCode.append (key);
            feedbackCode.push_back ('=');
            feedbackCode.append (line);
            feedbackCode.push_back ('\n');
        }
        while (! line.empty())
        {
            const auto end = line.find (';');
            const auto statement = line.substr (0, end);
            line.remove_prefix (end == View::npos ? line.size() : end + 1);
            bool fastCondition = false;
            if (warp || comp)
            {
                if (statement.find ('}') != View::npos)
                {
                    shaderState.fastBranch = false;
                    shaderState.offsets = 0;
                }
                const auto start = statement.find ("if(");
                if (start != View::npos)
                {
                    const auto close = skipCall (statement, start + 2);
                    const auto condition = statement.substr (start + 3, close - start - 4);
                    fastCondition = isRapid (condition, stageNames);
                    if (close < statement.size() && statement[close] == '{')
                    {
                        shaderState.fastBranch = fastCondition;
                        shaderState.offsets = 0;
                    }
                }
            }
            auto eq = statement.find ('=');
            while (eq != View::npos && ((eq > 0 && oneOf (statement.substr (eq - 1, 1), { "<", ">", "=", "!" }))
                                       || (eq + 1 < statement.size() && statement[eq + 1] == '=')))
                eq = statement.find ('=', eq + 1);
            if (eq == View::npos || eq == 0)
                continue;
            auto lhs = statement.substr (0, eq);
            const auto rhs = statement.substr (eq + 1);
            if (oneOf (lhs.substr (lhs.size() - 1), { "+", "-", "*", "/" }))
                lhs.remove_suffix (1);
            const auto left = lhs.find_last_not_of ("abcdefghijklmnopqrstuvwxyz0123456789_.");
            lhs.remove_prefix (left == View::npos ? 0 : left + 1);
            if (warp || comp)
            {
                for (const auto type : { "float4", "float3", "float2", "float", "half4", "half3", "half2", "half", "bool", "int" })
                    if (startsWith (lhs, type) && lhs.size() > View (type).size())
                    {
                        lhs.remove_prefix (View (type).size());
                        break;
                    }
            }

            const bool shaderOutput = (warp || comp) && (lhs == "ret" || startsWith (lhs, "ret."));
            const bool switchesTone = frame && oneOf (lhs, { "invert", "solarize", "brighten", "darken" });
            const bool localRgb = (shape || wave) && oneOf (lhs, { "r", "g", "b", "r2", "g2", "b2" });
            const bool frameRgb = frame && (
                (input.waveAlpha > 0.08 && oneOf (lhs, { "wave_r", "wave_g", "wave_b" }))
                || (input.outerBorderAlpha > 0.08 && input.outerBorderSize >= 0.075 && oneOf (lhs, { "ob_r", "ob_g", "ob_b" }))
                || (input.innerBorderAlpha > 0.08 && input.innerBorderSize >= 0.075 && oneOf (lhs, { "ib_r", "ib_g", "ib_b" }))
                || (input.motionEnabled && input.motionAlpha > 0.08 && oneOf (lhs, { "mv_r", "mv_g", "mv_b" })));
            const auto value = rhs.substr (0, rhs.find ('}'));
            if (! shaderOutput && ! switchesTone && ! localRgb && ! frameRgb)
            {
                if ((frame || warp || comp) && ! lhs.empty() && lhs.find ('.') == View::npos)
                {
                    const bool rapid = rapidAssignment (lhs, value, stageNames);
                    const auto target = frame ? qRegister (lhs) : 0;
                    if (target != 0)
                        rapidQ[target] = rapid;
                    else
                    {
                        const auto found = std::find (stageNames.begin(), stageNames.end(), lhs);
                        if (rapid && found == stageNames.end()) stageNames.emplace_back (lhs);
                        if (! rapid && found != stageNames.end()) stageNames.erase (found);
                    }
                }
                continue;
            }
            const bool invertedFeedback = warp && lhs == "ret" && oneOf (value, { "1-ret", "1.0-ret" });
            const bool toggles = switchesTone && ((startsWith (value, "1-") && value.substr (2) == lhs)
                               || (startsWith (value, "bnot(") && value.size() == lhs.size() + 6
                                   && value.substr (5, lhs.size()) == lhs && value.back() == ')'));
            flash |= invertedFeedback || toggles;
            const bool gated = (warp || comp) && (fastCondition || shaderState.fastBranch);
            if (gated && shaderOutput && lhs.size() == 5 && startsWith (lhs, "ret."))
            {
                const auto coord = View ("xyz").find (lhs.back());
                const auto rgb = View ("rgb").find (lhs.back());
                const auto component = coord != View::npos ? coord : rgb;
                if (component != View::npos)
                {
                    double offset = 0.0;
                    const bool strongOffset = shaderState.fastBranch && startsWith (value, lhs)
                        && tryParseStrictFloat (value.substr (lhs.size()), offset) && std::abs (offset) >= 0.35;
                    if (strongOffset)
                    {
                        shaderState.offsets |= 1u << component;
                        flash |= shaderState.offsets == 7u;
                        continue;
                    }
                    const auto minus = value.find ('-');
                    double gain = 0.0;
                    if (minus != View::npos && tryParseStrictFloat (value.substr (0, minus), gain) && gain >= 0.5
                        && startsWith (value.substr (minus + 1), "ret"))
                    {
                        shaderState.inversions |= 1u << component;
                        flash |= shaderState.inversions == 7u;
                    }
                }
            }
            // A gated intermediate affecting a line or particle says little
            // about area. Require direct modulation for these local outputs.
            if (! gated && ! isRapid (value, stageNames, shaderOutput, ! (frameRgb || localRgb)))
                continue;
            const bool shaderRgb = shaderOutput && (lhs != "ret" || hasChromaticVector (value)
                                  || hasWord (value, "hue_shader") || hasWord (value, "hsv2rgb"));
            flash |= switchesTone || (shaderOutput && ! shaderRgb);
            colours |= frameRgb || localRgb || shaderRgb;
        }
    }
    flash |= checkFeedback && hasInvertedFeedbackFlash (feedbackCode);
    return (flash ? kExcludeFlashes : 0u) | (colours ? kExcludeFastColours : 0u);
}

inline std::uint32_t analysePreset (std::string_view fileNameOrPath,
                                    std::string_view rawText,
                                    const ShippedPresetTagEntry* indexed)
{
    std::string stem;
    {
        std::string_view base = extractPresetFileNameView (fileNameOrPath);
        if (base.size() >= 5u)
        {
            const std::string_view tail = base.substr (base.size() - 5u);
            if ((tail[0] == '.')
                && (asciiToLower (tail[1]) == 'm')
                && (asciiToLower (tail[2]) == 'i')
                && (asciiToLower (tail[3]) == 'l')
                && (asciiToLower (tail[4]) == 'k'))
            {
                base.remove_suffix (5u);
            }
        }
        stem.reserve (base.size());
        for (char c : base)
            stem.push_back (asciiToLower (c));
    }

    struct KnownScalars
    {
        double fVideoEchoAlpha       = 0.0;
        int    nVideoEchoOrientation = 0;
        double fVideoEchoZoom        = 1.0;
        double zoom                  = 1.0;
        double rot                   = 0.0;
        double warp                  = 0.0;
        double fDecay                = 0.98;
        int    bWaveDots             = 0;
        double fWaveAlpha            = 0.0;
        double fWaveScale            = 1.0;
        int    bMotionVectorsOn      = 0;
        double mvA                   = 0.0;
        int    bSolarize             = 0;
        int    bInvert               = 0;
        int    bBrighten             = 0;
        int    bDarken               = 0;
        int    bDarkenCenter         = 0;
        int    shapeEnabled[4]       { 0, 0, 0, 0 };
        int    shapeSides[4]         { 4, 4, 4, 4 };
        double shapeRad[4]           { 0.1, 0.1, 0.1, 0.1 };
        int    waveEnabled[4]        { 0, 0, 0, 0 };
        int    waveUseDots[4]        { 0, 0, 0, 0 };
    } sc;

    FlashRiskInputs flashInput;

    bool hasWarpShader = false;
    bool hasCompShader = false;

    std::string codeLow;
    codeLow.reserve (rawText.size());

    std::size_t pos = 0;
    while (pos < rawText.size())
    {
        std::size_t eol = rawText.find ('\n', pos);
        if (eol == std::string_view::npos)
            eol = rawText.size();

        std::string_view line = trimAsciiView (rawText.substr (pos, eol - pos));
        pos = eol + 1u;

        if (line.empty() || (line.size() >= 2u && line[0] == '/' && line[1] == '/'))
            continue;

        std::string lowLine;
        lowLine.reserve (line.size());
        for (char c : line)
            lowLine.push_back (asciiToLower (c));

        if (lowLine.rfind ("warp_1=", 0u) == 0u)
            hasWarpShader = true;
        else if (lowLine.rfind ("comp_1=", 0u) == 0u)
            hasCompShader = true;

        const std::size_t commentPos = lowLine.find ("//");
        std::string_view cleanView (lowLine);
        if (commentPos != std::string::npos)
        {
            cleanView = trimAsciiView (cleanView.substr (0u, commentPos));
            if (cleanView.empty())
                continue;
        }

        const std::size_t eq = cleanView.find ('=');
        if (eq != std::string_view::npos && eq > 0u)
        {
            const std::string_view k = trimAsciiView (cleanView.substr (0u, eq));
            const std::string_view v = trimAsciiView (cleanView.substr (eq + 1u));
            double num = 0.0;
            if (tryParseStrictFloat (v, num))
            {
                if (k == "fvideoechoalpha")            sc.fVideoEchoAlpha = num;
                else if (k == "nvideoechoorientation") sc.nVideoEchoOrientation = static_cast<int> (num);
                else if (k == "fvideoechozoom")        sc.fVideoEchoZoom = num;
                else if (k == "zoom")                  sc.zoom = num;
                else if (k == "rot")                   sc.rot = num;
                else if (k == "warp")                  sc.warp = num;
                else if (k == "fdecay")                sc.fDecay = num;
                else if (k == "bwavedots")             sc.bWaveDots = static_cast<int> (num);
                else if (k == "fwavealpha")            sc.fWaveAlpha = flashInput.waveAlpha = num;
                else if (k == "fwavescale")            sc.fWaveScale = num;
                else if (k == "bmotionvectorson")      sc.bMotionVectorsOn = static_cast<int> (num);
                else if (k == "mv_a")                  sc.mvA = num;
                else if (k == "bsolarize")             sc.bSolarize = static_cast<int> (num);
                else if (k == "binvert")               sc.bInvert = static_cast<int> (num);
                else if (k == "bbrighten")             sc.bBrighten = static_cast<int> (num);
                else if (k == "bdarken")               sc.bDarken = static_cast<int> (num);
                else if (k == "bdarkencenter")         sc.bDarkenCenter = static_cast<int> (num);
                else if (k == "ob_size")               flashInput.outerBorderSize = num;
                else if (k == "ib_size")               flashInput.innerBorderSize = num;
                else if (k == "ob_a")                  flashInput.outerBorderAlpha = num;
                else if (k == "ib_a")                  flashInput.innerBorderAlpha = num;
                else if (k == "psversion_warp")        flashInput.warpEnabled = num != 0.0;
                else if (k == "psversion_comp")        flashInput.compEnabled = num != 0.0;
                else if (k.size() >= 13u && k.rfind ("shapecode_", 0u) == 0u
                         && k[10] >= '0' && k[10] <= '3' && k[11] == '_')
                {
                    const int idx = k[10] - '0';
                    const std::string_view prop = k.substr (12u);
                    if (prop == "enabled")    sc.shapeEnabled[idx] = static_cast<int> (num);
                    else if (prop == "sides") sc.shapeSides[idx]   = static_cast<int> (num);
                    else if (prop == "rad")   sc.shapeRad[idx]     = num;
                }
                else if (k.size() >= 12u && k.rfind ("wavecode_", 0u) == 0u
                         && k[9] >= '0' && k[9] <= '3' && k[10] == '_')
                {
                    const int idx = k[9] - '0';
                    const std::string_view prop = k.substr (11u);
                    if (prop == "enabled")      sc.waveEnabled[idx] = static_cast<int> (num);
                    else if (prop == "usedots") sc.waveUseDots[idx] = static_cast<int> (num);
                }
                continue;
            }
        }

        if (! codeLow.empty())
            codeLow.push_back ('\n');
        codeLow.append (cleanView.data(), cleanView.size());
    }

    std::string compact;
    compact.reserve (codeLow.size());
    for (char c : codeLow)
        if (c != ' ' && c != '\t')
            compact.push_back (c);

    std::uint32_t mask = 0u;

    // --- 0: Centrosymmetric (中心对称) ---
    bool centro = (sc.nVideoEchoOrientation == 3
                   && sc.fVideoEchoAlpha >= 0.32
                   && sc.fVideoEchoZoom >= 0.84 && sc.fVideoEchoZoom <= 1.20);
    if (! centro)
    {
        static constexpr std::array<std::string_view, 14> kCentroPats {{
            "1-uv)", "1.0-uv)", "1.-uv)", ",1-uv", ",1.0-uv", "getpixel(1-uv",
            "ang*2)", "ang*4)", "ang*6)", "ang*8)", "2*ang)", "4*ang)", "6*ang)", "8*ang)"
        }};
        for (const auto pat : kCentroPats)
            if (containsSubstr (compact, pat)) { centro = true; break; }
    }
    if (! centro)
    {
        static constexpr std::array<std::string_view, 9> kCentroKw {{
            "radial", "mandala", "centr", "rosette", "pinwheel", "sunburst", "flower", "lotus", "iris"
        }};
        centro = hasAnyWordPrefix (stem, kCentroKw);
    }
    if (centro)
        mask |= tagBit (PresetTagId::kCentrosymmetric);

    // --- 1: AxialMirror (轴对称) ---
    const bool axialX = containsSubstr (compact, "abs(uv.x-0.5)")
                     || containsSubstr (compact, "abs(uv.x-.5)")
                     || containsSubstr (compact, "abs(x-0.5)")
                     || containsSubstr (compact, "abs(x-.5)")
                     || containsSubstr (compact, "uv.x=1-uv.x")
                     || containsSubstr (compact, "uv.x=1.0-uv.x")
                     || containsSubstr (compact, "min(uv.x,1-uv.x)");
    const bool axialY = containsSubstr (compact, "abs(uv.y-0.5)")
                     || containsSubstr (compact, "abs(uv.y-.5)")
                     || containsSubstr (compact, "abs(y-0.5)")
                     || containsSubstr (compact, "abs(y-.5)")
                     || containsSubstr (compact, "uv.y=1-uv.y")
                     || containsSubstr (compact, "uv.y=1.0-uv.y")
                     || containsSubstr (compact, "min(uv.y,1-uv.y)");
    bool axial = (((sc.nVideoEchoOrientation == 1 || sc.nVideoEchoOrientation == 2) && sc.fVideoEchoAlpha >= 0.32)
                  || axialX || axialY
                  || containsSubstr (compact, "abs(uv-0.5)")
                  || containsSubstr (compact, "abs(uv-.5)"));
    if (! axial)
    {
        static constexpr std::array<std::string_view, 7> kAxialKw {{
            "mirror", "symmetr", "reflect", "bilateral", "rorschach", "butterfly", "twin"
        }};
        axial = hasAnyWordPrefix (stem, kAxialKw);
    }
    if (axial)
        mask |= tagBit (PresetTagId::kAxialMirror);

    // --- 2: Kaleidoscope (万花筒) ---
    bool kaleid = ((axialX && axialY)
                   || containsSubstr (compact, "fmod(ang")
                   || containsSubstr (compact, "mod(ang")
                   || containsSubstr (compact, "frac(ang")
                   || containsSubstr (compact, "*fins)")
                   || containsSubstr (compact, "/fins)")
                   || containsSubstr (compact, "asin(sin(ang")
                   || containsSubstr (compact, "acos(cos(ang")
                   || containsSubstr (compact, "float2(cos(ang2),sin(ang2))"));
    if (! kaleid && containsSubstr (compact, "atan2(")
        && (containsSubstr (compact, "abs(") || containsSubstr (compact, "frac(")))
    {
        static constexpr std::array<std::string_view, 8> kNFolds {{
            "*3)", "*5)", "*6)", "*7)", "*8)", "*9)", "*10)", "*12)"
        }};
        for (const auto nf : kNFolds)
            if (containsSubstr (compact, nf)) { kaleid = true; break; }
    }
    if (! kaleid)
    {
        static constexpr std::array<std::string_view, 5> kKaleidKw {{
            "kaleid", "mandala", "octagon", "rosette", "stained"
        }};
        kaleid = hasAnyWordPrefix (stem, kKaleidKw);
    }
    if (kaleid)
        mask |= tagBit (PresetTagId::kKaleidoscope);

    // --- 3: Fractal (分形结构) ---
    bool fractal = (hasWord (codeLow, "cmul") || hasWord (codeLow, "cdiv") || hasWord (codeLow, "csqr")
                    || countSubstr (compact, "abs(uv*2-1)") >= 2
                    || countSubstr (compact, "abs(uv*2.0-1.0)") >= 2
                    || containsSubstr (compact, ".x*z.x-z.y*z.y")
                    || containsSubstr (compact, "uv.x*uv.x-uv.y*uv.y")
                    || containsSubstr (compact, "for(int")
                    || containsSubstr (compact, "for(float"));
    if (! fractal)
    {
        static constexpr std::array<std::string_view, 7> kFracKw {{
            "fractal", "mandel", "julia", "sierp", "kleinian", "apollonian", "multibrot"
        }};
        fractal = hasAnyWordPrefix (stem, kFracKw) || hasWord (stem, "ifs") || hasWord (stem, "koch");
    }
    if (fractal)
        mask |= tagBit (PresetTagId::kFractal);

    // --- 4: TunnelVortex (隧道漩涡) ---
    bool tunnel = (sc.zoom >= 1.045 || sc.zoom <= 0.955
                   || (std::fabs (sc.rot) >= 0.065 && std::fabs (sc.zoom - 1.0) >= 0.015)
                   || containsSubstr (compact, "1/(rad")
                   || containsSubstr (compact, "1.0/(rad")
                   || containsSubstr (compact, "1./(rad")
                   || containsSubstr (compact, "log(rad"));
    if (! tunnel)
    {
        static constexpr std::array<std::string_view, 9> kTunnelKw {{
            "tunnel", "vortex", "wormhole", "spiral", "hyperspace", "whirl", "funnel", "cyclone", "maelstrom"
        }};
        tunnel = hasAnyWordPrefix (stem, kTunnelKw);
    }
    if (tunnel)
        mask |= tagBit (PresetTagId::kTunnelVortex);

    // --- 5: Spatial3D (3D 空间) ---
    bool sp3d = (containsSubstr (compact, "float3x3")
                 || containsSubstr (codeLow, "raymarch")
                 || containsSubstr (compact, "cross(")
                 || containsSubstr (compact, "normalize(float3(")
                 || (countSubstr (compact, "/(z+")
                     + countSubstr (compact, "/(1+z")
                     + countSubstr (compact, "/z;")) >= 1);
    if (! sp3d)
    {
        static constexpr std::array<std::string_view, 9> k3dKw {{
            "cube", "sphere", "torus", "terrain", "horizon", "corridor", "landscape", "mountain", "spacecraft"
        }};
        sp3d = hasAnyWordPrefix (stem, k3dKw)
            || hasWord (stem, "3d") || hasWord (stem, "room") || hasWord (stem, "city");
    }
    if (sp3d)
        mask |= tagBit (PresetTagId::kSpatial3D);

    // --- 6: GridLattice (网格矩阵) ---
    bool grid = (containsSubstr (compact, "floor(uv*")
                 || containsSubstr (compact, "round(uv*")
                 || containsSubstr (compact, "frac(uv*4")
                 || containsSubstr (compact, "frac(uv*5")
                 || containsSubstr (compact, "frac(uv*6")
                 || containsSubstr (compact, "frac(uv*8")
                 || containsSubstr (compact, "frac(uv*1")
                 || containsSubstr (compact, "frac(uv*2")
                 || containsSubstr (compact, "frac(uv*3"));
    if (! grid)
    {
        static constexpr std::array<std::string_view, 12> kGridKw {{
            "grid", "lattice", "matrix", "mosaic", "checker", "chess",
            "pixel", "circuit", "maze", "mesh", "tile", "tiled"
        }};
        grid = hasAnyWordPrefix (stem, kGridKw);
    }
    if (grid)
        mask |= tagBit (PresetTagId::kGridLattice);

    int polyShapes = 0, dotShapes = 0;
    for (int si = 0; si < 4; ++si)
    {
        if (sc.shapeEnabled[si] == 1)
        {
            if (sc.shapeRad[si] <= 0.045 && sc.shapeSides[si] >= 12)
                ++dotShapes;
            else if (sc.shapeSides[si] >= 3 && sc.shapeSides[si] <= 14 && sc.shapeRad[si] >= 0.05)
                ++polyShapes;
        }
    }

    int lineWaves = 0, dotWaves = 0;
    for (int wi = 0; wi < 4; ++wi)
    {
        if (sc.waveEnabled[wi] == 1)
        {
            if (sc.waveUseDots[wi] == 1)
                ++dotWaves;
            else
                ++lineWaves;
        }
    }

    // --- 7: GeometricShapes (几何多边形) ---
    bool poly = (polyShapes >= 2);
    if (! poly)
    {
        static constexpr std::array<std::string_view, 8> kPolyKw {{
            "poly", "triangle", "square", "hexagon", "octagon", "diamond", "pentagon", "prism"
        }};
        poly = hasAnyWordPrefix (stem, kPolyKw);
    }
    if (poly)
        mask |= tagBit (PresetTagId::kGeometricShapes);

    // --- 8: WaveformScope (示波波形) ---
    const bool mainWaveLine = (sc.bWaveDots == 0 && sc.fWaveAlpha >= 0.65 && sc.fWaveScale >= 1.15);
    bool wave = (lineWaves >= 2 || mainWaveLine);
    if (! wave)
    {
        static constexpr std::array<std::string_view, 8> kWaveKw {{
            "wave", "scope", "oscill", "laser", "ribbon", "wire", "spectrum", "spline"
        }};
        wave = hasAnyWordPrefix (stem, kWaveKw);
    }
    if (wave)
        mask |= tagBit (PresetTagId::kWaveformScope);

    // --- 9: ParticlesCosmic (粒子星云) ---
    const bool mainWaveDots = (sc.bWaveDots == 1 && sc.fWaveAlpha >= 0.25);
    bool cosmic = (dotWaves >= 1 || dotShapes >= 2 || mainWaveDots);
    if (! cosmic)
    {
        static constexpr std::array<std::string_view, 18> kCosmicKw {{
            "star", "galaxy", "galaxies", "nebula", "cosmic", "cosmos", "particle", "spark",
            "dust", "swarm", "firefl", "meteor", "comet", "universe", "astro", "supernova",
            "constellation", "solar"
        }};
        cosmic = hasAnyWordPrefix (stem, kCosmicKw);
    }
    if (cosmic)
        mask |= tagBit (PresetTagId::kParticlesCosmic);

    // --- 10: LiquidPlasma (流体等离子) ---
    bool liquid = (containsSubstr (compact, "getblur3(")
                   || (containsSubstr (compact, "getblur1(uv+") && containsSubstr (compact, "-getblur1("))
                   || sc.warp >= 0.45);
    if (! liquid)
    {
        static constexpr std::array<std::string_view, 18> kLiquidKw {{
            "liquid", "fluid", "water", "ocean", "plasma", "smoke", "flame", "lava", "magma",
            "cloud", "slime", "reaction", "diffusion", "turing", "melt", "viscous", "mercury", "ripple"
        }};
        liquid = hasAnyWordPrefix (stem, kLiquidKw)
              || hasWord (stem, "fire") || hasWord (stem, "sea")
              || hasWord (stem, "oil")  || hasWord (stem, "ink");
    }
    if (liquid)
        mask |= tagBit (PresetTagId::kLiquidPlasma);

    // --- 11: TrailsEcho (拖尾残影) ---
    const bool mvOn = (sc.bMotionVectorsOn == 1 && sc.mvA >= 0.35);
    if (sc.fDecay >= 0.994 || sc.fVideoEchoAlpha >= 0.48 || mvOn)
        mask |= tagBit (PresetTagId::kTrailsEcho);

    // --- 12: BeatIntense (重拍高能) ---
    const int nAudio = countWord (codeLow, "bass_att")
                     + countWord (codeLow, "treb_att")
                     + countWord (codeLow, "mid_att")
                     + countWord (codeLow, "bass")
                     + countWord (codeLow, "treb")
                     + countWord (codeLow, "vol");
    bool beat = (containsSubstr (compact, "above(bass_att,1.")
                 || containsSubstr (compact, "above(treb_att,1.")
                 || containsSubstr (compact, "bass_att>1.2")
                 || containsSubstr (compact, "bass_att>1.3")
                 || containsSubstr (compact, "bass_att>1.4")
                 || containsSubstr (compact, "bass_att>1.5")
                 || containsSubstr (compact, "treb_att>1.2")
                 || containsSubstr (compact, "treb_att>1.3")
                 || containsSubstr (compact, "beat=above(")
                 || containsSubstr (compact, "beat=if(")
                 || nAudio >= 14);
    if (! beat)
    {
        static constexpr std::array<std::string_view, 12> kBeatKw {{
            "beat", "bass", "rave", "techno", "hardcore", "punch",
            "kick", "hyper", "frenzy", "chaos", "explod", "blast"
        }};
        beat = hasAnyWordPrefix (stem, kBeatKw) || hasWord (stem, "drop");
    }
    if (beat)
        mask |= tagBit (PresetTagId::kBeatIntense);

    // --- 14: GlitchAcid (迷幻故障) ---
    bool glitch = (sc.bSolarize == 1
                   || sc.bInvert == 1
                   || (containsSubstr (compact, ").r;")
                       && containsSubstr (compact, ").b;")
                       && containsSubstr (compact, "sampler_main")));
    if (! glitch)
    {
        static constexpr std::array<std::string_view, 13> kGlitchKw {{
            "glitch", "strobe", "cyber", "digital", "corrupt", "static", "vhs", "crt",
            "scanline", "flicker", "distort", "acid", "trip"
        }};
        glitch = hasAnyWordPrefix (stem, kGlitchKw);
    }
    if (glitch)
        mask |= tagBit (PresetTagId::kGlitchAcid);

    // --- 13: AmbientCalm (舒缓催眠) ---
    const bool isHighEnergy = (mask & (tagBit (PresetTagId::kBeatIntense) | tagBit (PresetTagId::kGlitchAcid))) != 0u;
    bool ambient = (! isHighEnergy
                    && std::fabs (sc.zoom - 1.0) <= 0.012
                    && std::fabs (sc.rot) <= 0.02
                    && sc.warp <= 0.12);
    if (! ambient)
    {
        static constexpr std::array<std::string_view, 18> kAmbKw {{
            "ambient", "calm", "dream", "gentle", "slow", "soft", "chill", "meditat",
            "hypno", "tranquil", "serene", "float", "drift", "sleep", "breeze", "peace",
            "lullaby", "ethereal"
        }};
        ambient = hasAnyWordPrefix (stem, kAmbKw) || hasWord (stem, "zen");
    }
    if (ambient)
        mask |= tagBit (PresetTagId::kAmbientCalm);

    // --- 15: VibrantMultiHue (霓虹多彩) ---
    bool neon = (sc.bBrighten == 1
                 || (containsSubstr (compact, "+float3(") && containsSubstr (compact, "sin(")));
    if (! neon)
    {
        static constexpr std::array<std::string_view, 13> kNeonKw {{
            "neon", "rainbow", "psychedel", "prism", "vibrant", "fluorescen", "electric",
            "color", "colour", "chromatic", "rgb", "technicolor", "glow"
        }};
        neon = hasAnyWordPrefix (stem, kNeonKw);
    }
    if (neon)
        mask |= tagBit (PresetTagId::kVibrantMultiHue);

    // --- 16: MonoMinimal (单色暗调) ---
    const bool bothDark = (sc.bDarken == 1 && (sc.bDarkenCenter == 1 || sc.fDecay <= 0.95));
    bool mono = (bothDark
                 || containsSubstr (compact, "ret=lum(")
                 || containsSubstr (compact, "ret=dot(ret,float3("));
    if (! mono)
    {
        static constexpr std::array<std::string_view, 13> kMonoKw {{
            "mono", "noir", "dark", "shadow", "void", "abyss", "grey", "gray",
            "silhouette", "goth", "nightmare", "eclipse", "minimal"
        }};
        mono = hasAnyWordPrefix (stem, kMonoKw)
            || containsSubstr (stem, "b&w")
            || containsSubstr (stem, "black and white");
    }
    if (mono)
        mask |= tagBit (PresetTagId::kMonoMinimal);

    // --- 17: ClassicMD1 (初代经典) ---
    if (! hasWarpShader && ! hasCompShader)
        mask |= tagBit (PresetTagId::kClassicMD1);

    // Guarantee 100% coverage (>= 1 tag)
    if (mask == 0u)
    {
        if (nAudio >= 6)
            mask |= tagBit (PresetTagId::kBeatIntense);
        else if (sc.fDecay >= 0.985)
            mask |= tagBit (PresetTagId::kTrailsEcho);
        else
            mask |= tagBit (PresetTagId::kAmbientCalm);
    }

    if (indexed != nullptr)
        return mask | (indexed->tagMask & kDefaultExclusions);

    flashInput.motionEnabled = sc.bMotionVectorsOn != 0;
    flashInput.motionAlpha = sc.mvA;
    for (std::size_t i = 0; i < flashInput.shapeEnabled.size(); ++i)
    {
        flashInput.shapeEnabled[i] = sc.shapeEnabled[i] != 0;
        flashInput.shapeRadius[i] = sc.shapeRad[i];
        flashInput.waveEnabled[i] = sc.waveEnabled[i] != 0;
    }
    return mask | estimateUnmeasuredRisks (compact, flashInput);
}

} // namespace detail

inline std::uint32_t classifyPresetContent (std::string_view fileNameOrPath,
                                            std::string_view rawText)
{
    return detail::analysePreset (fileNameOrPath, rawText, detail::findShippedContent (rawText));
}

// Thread-safe runtime cache for user/custom `.milk` presets not in `kShippedPresetTagTable`
inline std::uint32_t resolvePresetTagsForPath (std::string_view fullPathUtf8)
{
    if (fullPathUtf8.empty())
        return 0u;

    if (const std::uint32_t shipped = lookupShippedPresetTags (fullPathUtf8); shipped != 0u)
        return shipped;

    std::string normKey;
    normKey.reserve (fullPathUtf8.size());
    for (char c : fullPathUtf8)
        normKey.push_back (normalizePathChar (c));

    static std::mutex sCacheMutex;
    static std::unordered_map<std::string, std::uint32_t> sCustomCache;
    {
        std::lock_guard<std::mutex> lk (sCacheMutex);
        if (auto it = sCustomCache.find (normKey); it != sCustomCache.end())
            return it->second;
    }

    std::string fileText;
    if (! detail::readTextFileBounded (fullPathUtf8, fileText))
        return kDefaultExclusions; // No usable data. Do not cache transient failures.
    const std::uint32_t computed = classifyPresetContent (fullPathUtf8, fileText);

    {
        std::lock_guard<std::mutex> lk (sCacheMutex);
        if (sCustomCache.size() > 4096u)
            sCustomCache.clear();
        sCustomCache[normKey] = computed;
    }
    return computed;
}

// Filtered navigation helpers over a tag-mask array `tags[0..N-1]`
inline int countFilteredPresets (const std::vector<std::uint32_t>& tags,
                                 std::uint32_t                     filterMask,
                                 bool                              matchAll) noexcept
{
    const std::uint32_t active = filterMask & kPresetFilterMask;
    if (active == 0u)
        return static_cast<int> (tags.size());

    int cnt = 0;
    for (std::uint32_t t : tags)
        if (presetMatchesTagFilter (t, active, matchAll))
            ++cnt;
    return cnt;
}

// Returns 0-based position within the filtered subset `[0..M-1]`, or `-1` if `rawIndex` does not match
inline int rawIndexToFilteredPosition (const std::vector<std::uint32_t>& tags,
                                       int                               rawIndex,
                                       std::uint32_t                     filterMask,
                                       bool                              matchAll) noexcept
{
    const int n = static_cast<int> (tags.size());
    if (rawIndex < 0 || rawIndex >= n)
        return -1;

    const std::uint32_t active = filterMask & kPresetFilterMask;
    if (active == 0u)
        return rawIndex;

    if (! presetMatchesTagFilter (tags[static_cast<std::size_t> (rawIndex)], active, matchAll))
        return -1;

    int pos = 0;
    for (int i = 0; i < rawIndex; ++i)
        if (presetMatchesTagFilter (tags[static_cast<std::size_t> (i)], active, matchAll))
            ++pos;
    return pos;
}

// Maps 0-based filtered slot `[0..M-1]` -> raw index `[0..N-1]`, or `-1` if no presets match
inline int filteredPositionToRawIndex (const std::vector<std::uint32_t>& tags,
                                       int                               filteredSlot,
                                       std::uint32_t                     filterMask,
                                       bool                              matchAll) noexcept
{
    const int n = static_cast<int> (tags.size());
    if (n <= 0)
        return -1;

    const std::uint32_t active = filterMask & kPresetFilterMask;
    if (active == 0u)
        return (filteredSlot < 0) ? 0 : ((filteredSlot >= n) ? (n - 1) : filteredSlot);

    int seen = 0;
    int lastMatch = -1;
    for (int i = 0; i < n; ++i)
    {
        if (presetMatchesTagFilter (tags[static_cast<std::size_t> (i)], active, matchAll))
        {
            lastMatch = i;
            if (seen == filteredSlot)
                return i;
            ++seen;
        }
    }
    return (filteredSlot < 0 && lastMatch >= 0) ? filteredPositionToRawIndex (tags, 0, active, matchAll)
                                                : lastMatch;
}

// Step `delta` (+1 / -1 / arbitrary) strictly within matching presets; returns `-1` if 0 presets match
inline int stepFilteredPresetIndex (const std::vector<std::uint32_t>& tags,
                                    int                               currentRawIndex,
                                    int                               delta,
                                    std::uint32_t                     filterMask,
                                    bool                              matchAll) noexcept
{
    const int n = static_cast<int> (tags.size());
    if (n <= 0)
        return -1;

    const std::uint32_t active = filterMask & kPresetFilterMask;
    if (active == 0u)
        return wrapPresetIndex (currentRawIndex, delta, n);

    // Collect count & current/next slot in 2 lightweight O(N) passes (zero heap allocation!)
    int matchCount = 0;
    int firstMatch = -1;
    int currentPos = -1;
    int firstAfterCurrent = -1;
    int lastBeforeCurrent = -1;

    for (int i = 0; i < n; ++i)
    {
        if (! presetMatchesTagFilter (tags[static_cast<std::size_t> (i)], active, matchAll))
            continue;

        if (firstMatch < 0)
            firstMatch = i;
        if (i == currentRawIndex)
            currentPos = matchCount;
        else if (i < currentRawIndex)
            lastBeforeCurrent = matchCount;
        else if (firstAfterCurrent < 0 && i > currentRawIndex)
            firstAfterCurrent = matchCount;

        ++matchCount;
    }

    if (matchCount <= 0)
        return -1;
    if (delta == 0)
        return (currentPos >= 0) ? currentRawIndex : firstMatch;

    int targetSlot = 0;
    if (currentPos >= 0)
    {
        targetSlot = wrapPresetIndex (currentPos, delta, matchCount);
    }
    else if (delta > 0)
    {
        const int baseSlot = (firstAfterCurrent >= 0) ? firstAfterCurrent : 0;
        targetSlot = wrapPresetIndex (baseSlot, delta - 1, matchCount);
    }
    else
    {
        const int baseSlot = (lastBeforeCurrent >= 0) ? lastBeforeCurrent : (matchCount - 1);
        targetSlot = wrapPresetIndex (baseSlot, delta + 1, matchCount);
    }

    return filteredPositionToRawIndex (tags, targetSlot, active, matchAll);
}

// Pick uniform deduplicated random matching preset; returns `-1` if 0 presets match
inline int pickRandomFilteredPresetIndex (const std::vector<std::uint32_t>& tags,
                                          int                               currentRawIndex,
                                          std::uint32_t                     filterMask,
                                          bool                              matchAll,
                                          std::size_t                       randomSeed) noexcept
{
    const int n = static_cast<int> (tags.size());
    if (n <= 0)
        return -1;

    const std::uint32_t active = filterMask & kPresetFilterMask;
    if (active == 0u)
    {
        if (n == 1)
            return 0;
        const bool validCur = (currentRawIndex >= 0 && currentRawIndex < n);
        const int span = validCur ? (n - 1) : n;
        int next = static_cast<int> (randomSeed % static_cast<std::size_t> (span));
        if (validCur && next >= currentRawIndex)
            ++next;
        return next;
    }

    int matchCount = 0;
    int currentPos = -1;
    int onlyMatch  = -1;
    for (int i = 0; i < n; ++i)
    {
        if (! presetMatchesTagFilter (tags[static_cast<std::size_t> (i)], active, matchAll))
            continue;
        onlyMatch = i;
        if (i == currentRawIndex)
            currentPos = matchCount;
        ++matchCount;
    }

    if (matchCount <= 0)
        return -1;
    if (matchCount == 1)
        return onlyMatch;

    const bool validCur = (currentPos >= 0);
    const int span = validCur ? (matchCount - 1) : matchCount;
    int targetSlot = static_cast<int> (randomSeed % static_cast<std::size_t> (span));
    if (validCur && targetSlot >= currentPos)
        ++targetSlot;

    return filteredPositionToRawIndex (tags, targetSlot, active, matchAll);
}

} // namespace y2k::milkdrop
