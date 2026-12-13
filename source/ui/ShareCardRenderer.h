#pragma once

// ============================================================================
// source/ui/ShareCardRenderer.h
//   P09 "3-Second Desk Share Card" Pure-CPU SoftwareImageType Compositor.
//
//   Charter & PRD v2.0 invariants:
//     · Strictly juce::SoftwareImageType (zero Direct2D, zero Image::rescaled);
//     · Strictly 0px corners, hard 2px borders, hard pixel offset shadows,
//       zero smooth gradients, zero Gaussian blur, PinkXP::getNoteFont();
//     · 3 aspect ratios:
//         - current       : framed exact-aspect fit + compact top editorial
//                           brand header strip (zero cropping of workspace!)
//         - landscape16x9 : exact 1920x1080 (Bilibili / Reddit / X)
//         - portrait3x4   : exact 1440x1920 (Xiaohongshu / Douyin photo post)
//     · Minimal bottom spec bar:
//         - Left fixed : "Y2K METER // FREE & OPEN-SOURCE"
//         - Right      : active skin / theme name + drawn pixel "STEAM" badge
//                        (ZERO Steamworks API calls/symbols, ZERO WS #ID!);
//     · Clean Transparent & Green Screen (#00FF00) compositing onto a crisp
//       theme-matched Y2K pixel-grid showcase canvas.
// ============================================================================

#include <JuceHeader.h>

#include "source/ui/PinkXPStyle.h"

#include <array>

namespace y2k::sharecard
{

enum class AspectRatio : int
{
    current       = 0,
    landscape16x9 = 1,
    portrait3x4   = 2
};

struct ShareCardWinampInfo
{
    bool         present = false;
    juce::String skinName;
    juce::String trackTitle;
    juce::Image  albumArt;
    juce::Image  deckSnapshot;
    bool         hasEq       = false;
    bool         hasPlaylist = false;
    bool         hasArtDeck  = false;
};

struct ShareCardMetadata
{
    juce::String                 skinDisplayName  { "Pink XP" };
    juce::String                 themeDisplayName { "Black Pink" };
    PinkXP::BackdropMode         sourceBackdrop   = PinkXP::BackdropMode::normal;
    bool                         includeSteamBadge = true;
    juce::StringArray            activeModuleNames;
    std::array<juce::Colour, 5>  paletteSwatches {};
    bool                         hasCustomPaletteSwatches = false;
    ShareCardWinampInfo          winamp;

    // Captures current style names, 5 signature palette swatches & backdrop mode read-only (zero global mutation).
    static ShareCardMetadata fromCurrentStyle();
};

struct ShareCardRenderResult
{
    juce::Image          image;
    juce::Rectangle<int> frameBounds;
    juce::Rectangle<int> specBarBounds;
    juce::Rectangle<int> steamBadgeBounds;
    juce::Rectangle<int> moduleRosterBounds;
    juce::Rectangle<int> winampSpotlightBounds;
    juce::Rectangle<int> headerStripBounds;
    juce::String         leftSpecText;
    juce::String         rightSpecText;
    bool                 usedLightMat = false;
};

// Pure-CPU bilinear/box software blit helper (zero Direct2D, zero Image::rescaled).
// When keyGreenScreen is true, pure chroma-key green (#00FF00) pixels are treated as transparent.
void blitImageSoftwareCrisp (juce::Image& dst,
                             juce::Rectangle<int> dstBounds,
                             const juce::Image& src,
                             bool alphaBlendOverDst,
                             bool keyGreenScreen);

// Compute deterministic output pixel dimensions for a given workspace image & aspect ratio.
juce::Point<int> computeOutputDimensions (juce::Point<int> sourceSize,
                                          AspectRatio ratio) noexcept;

// Render the complete framed Share Card purely on CPU (SoftwareImageType).
ShareCardRenderResult renderShareCard (const juce::Image& capturedWorkspace,
                                       AspectRatio ratio,
                                       const ShareCardMetadata& meta);

// Build default timestamped PNG filename: Y2Kmeter_ShareCard_YYYYMMDD_HHMMSS.png
juce::String makeDefaultShareCardFilename (juce::Time now = juce::Time::getCurrentTime());

} // namespace y2k::sharecard
