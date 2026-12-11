#pragma once

#include <JuceHeader.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace y2k::winamp
{

// Standard Winamp 2.x logical dimensions
inline constexpr int kMainWidth  = 275;
inline constexpr int kMainHeight = 116;
inline constexpr int kEqWidth    = 275;
inline constexpr int kEqHeight   = 116;
inline constexpr int kPlWidth    = 275;
inline constexpr int kPlMinHeight = 116;
inline constexpr int kCoverWidth  = 116;
inline constexpr int kCoverHeight = 116;

// Decodes Windows BMP / OS2 BMP (1/4/8-bit palette, RLE4, RLE8, 16/24/32-bit, bitfields,
// top-down & bottom-up) directly into a SoftwareImageType ARGB juce::Image.
// Falls back to JUCE PNG/JPEG/GIF decoding if the stream is not a BMP.
juce::Image decodeSkinImageData (const void* data, size_t sizeBytes);

// Parses Winamp viscolor.txt (24 RGB entries: 0=bg, 1=dots, 2..17=spec top->bot, 18..22=osc, 23=peak)
std::array<juce::Colour, 24> parseVisColorText (const juce::String& text);

struct PlaylistColors
{
    juce::Colour normal     { 0xFF00FF66 };
    juce::Colour current    { 0xFFFFFFFF };
    juce::Colour normalBg   { 0xFF0A0A14 };
    juce::Colour selectedBg { 0xFF881868 };
    juce::String fontName   { "Arial" };
};

// Parses Winamp pledit.txt [Text] colors
PlaylistColors parsePleditText (const juce::String& text);

// Parses Winamp region.txt section (e.g. "Normal" or "Equalizer") into a clip Path
juce::Path parseRegionSection (const juce::String& text, const juce::String& sectionName);

// ============================================================================
// WinampSkin
//   Holds all decoded Winamp 2.x sprite sheets, viscolor palette, playlist colors,
//   and optional region.txt non-rectangular window clip paths.
//   Every juce::Image is guaranteed SoftwareImageType (GL/macOS safe).
// ============================================================================
struct WinampSkin
{
    juce::String skinName  { "iisaac Y2K Classic" };
    juce::String sourceId  { "builtin" }; // "builtin", local file path, or museum md5

    // Core sprite sheets
    juce::Image mainBmp;
    juce::Image titlebarBmp;
    juce::Image cbuttonsBmp;
    juce::Image shufrepBmp;
    juce::Image posbarBmp;
    juce::Image volumeBmp;
    juce::Image balanceBmp;
    juce::Image monosterBmp;
    juce::Image playpausBmp;
    juce::Image numbersBmp;
    juce::Image textBmp;
    juce::Image eqmainBmp;
    juce::Image pleditBmp;

    bool hasCustomMain     = false; // true iff loaded from .wsz/.zip with its own main.bmp/png
    bool hasCustomEq       = false; // true iff archive supplied eqmain.bmp/png (false => render HD built-in vector EQ)
    bool hasCustomPlaylist = false; // true iff archive supplied pledit.bmp/png (false => render HD built-in vector Playlist)
    bool hasNumbersMinus   = false; // true if nums_ex.bmp (width >= 108) provided minus sign
    bool hasMainRegion      = false;
    bool hasMainShadeRegion = false;
    bool hasEqRegion        = false;
    bool hasEqShadeRegion   = false;

    std::array<juce::Colour, 24> visColors {};
    PlaylistColors               pleditColors {};
    juce::Path                   mainRegionPath;
    juce::Path                   mainShadeRegionPath;
    juce::Path                   eqRegionPath;
    juce::Path                   eqShadeRegionPath;

    // Precomputed per-skin derived values (computed ONCE on skin load -> zero per-frame getPixelAt)
    std::array<juce::Colour, 19> eqSplineColorsOn {};
    juce::Colour                 eqSplineColorOff { 0xFF808080 };
    juce::Colour                 textBmpFgColour  { 0xFF4CFF88 };
    bool                         hasBakedMainShadeColon  = false;
    bool                         hasBakedPlTimeColon     = false;
    bool                         hasDistinctWorkLedGreen = false;
    bool                         hasDistinctWorkLedRed   = false;
    juce::Image                  visBgDotImg; // 76x16 SoftwareImageType pre-baked vis backdrop + dot grid

    void precomputeDerivedFields();

    // Fast thumbnail extractor: reads ONLY main.bmp/main.png from a .wsz/.zip archive
    // without allocating createBuiltInDefault() or decoding the other 11 sheets.
    static juce::Image extractMainBitmapOnly (const juce::File& wszFile);

    // Draw a sprite slice with nearest-neighbor pixel crispness
    static void blitSprite (juce::Graphics& g,
                            const juce::Image& sheet,
                            juce::Rectangle<int> src,
                            juce::Rectangle<int> dst);

    // Render ASCII text using text.bmp (5x6 bitmap font)
    void drawBitmapText (juce::Graphics& g,
                         const juce::String& asciiText,
                         int destX, int destY,
                         int maxChars) const;

    // Render 9x13 time digits using numbers.bmp
    void drawTimeDigits (juce::Graphics& g,
                         int totalSeconds,
                         bool negative,
                         bool showBlank) const;

    // Create the original built-in "iisaac Y2K Classic" skin (100% original art, zero copyright issues)
    static std::shared_ptr<WinampSkin> createBuiltInDefault();

    // Load a standard Winamp 2.x .wsz or .zip skin from disk or memory.
    // Missing optional sheets automatically fall back to the built-in skin.
    static std::shared_ptr<WinampSkin> loadFromFile (const juce::File& wszFile,
                                                     juce::String* errorOut = nullptr);
    static std::shared_ptr<WinampSkin> loadFromMemory (const void* zipBytes,
                                                       size_t sizeBytes,
                                                       const juce::String& displayName,
                                                       const juce::String& sourceId,
                                                       juce::String* errorOut = nullptr);
};

} // namespace y2k::winamp
