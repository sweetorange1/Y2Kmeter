#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/modules/winamp/WinampDockLayout.h"
#include "source/ui/modules/winamp/WinampSkin.h"

#include <array>
#include <vector>

namespace y2k::winamp
{

// ============================================================================
// Shared Winamp Logical Geometry Constants & Enums
//   Single source of truth shared between WinampVectorRenderer and WinampModule
//   hit-testing so Normal, Shade, and dynamic-size Playlist rects never drift.
//   (kShadeHeight is defined in WinampDockLayout.h.)
// ============================================================================
inline constexpr int kPlRowHeight    = 13;
inline constexpr int kPlTitleHeight  = 20;
inline constexpr int kPlBottomHeight = 38;

enum class VisMode
{
    spectrum     = 0,
    oscilloscope = 1,
    off          = 2
};

enum class CoverArtMode
{
    pixelCover    = 0,
    spinningVinyl = 1
};

enum class HitZone
{
    none = 0,

    // Main deck (normal 275x116 & shade 275x14)
    mainTitleBar,
    mainMenu,
    mainMin,
    mainShade,
    mainClose,
    mainVis,
    mainTime,
    mainMarquee,
    mainVolume,
    mainBalance,
    mainEqToggle,
    mainPlToggle,
    mainArtToggle,
    mainSeek,
    btnPrev,
    btnPlay,
    btnPause,
    btnStop,
    btnNext,
    btnEject,
    btnShuffle,
    btnRepeat,
    btnSkinStore,
    clutterO,
    clutterA,
    clutterI,
    clutterD,
    clutterV,

    // Equalizer deck (normal 275x116 & shade 275x14)
    eqTitleBar,
    eqShade,
    eqClose,
    eqOn,
    eqAuto,
    eqPresets,
    eqPreamp,
    eqBand0,
    eqBand1,
    eqBand2,
    eqBand3,
    eqBand4,
    eqBand5,
    eqBand6,
    eqBand7,
    eqBand8,
    eqBand9,
    eqShadeVol,
    eqShadeBal,

    // Playlist deck (normal WxH & shade Wx14)
    plTitleBar,
    plShade,
    plClose,
    plListArea,
    plScrollbar,
    plAdd,
    plRem,
    plSel,
    plMisc,
    plListMenu,
    plResizeGrip,

    // Album Cover / ART magnetic 4th deck (116x116 normal & 116x14 shade)
    coverTitleBar,
    coverShade,
    coverClose,
    coverArtArea,
    coverModeToggle
};

// ============================================================================
// RenderState
//   Stateless snapshot populated by WinampModule on paint and passed into
//   WinampVectorRenderer::paintMainDeck / paintEqDeck / paintPlaylistDeck.
// ============================================================================
struct RenderState
{
    // Playback & transport
    PlayState playState            = PlayState::stopped;
    double    positionSec          = 0.0;
    double    durationSec          = 0.0;
    bool      isDraggingSeek       = false;
    double    seekDragNorm         = 0.0;
    float     volume               = 0.85f;   // [0..1]
    float     balance              = 0.0f;    // [-1..+1]
    bool      shuffle              = false;
    bool      repeat               = true;
    bool      showRemaining        = false;

    // Deck states & focus
    bool      showEq               = true;
    bool      showPl               = true;
    bool      showCover            = false;
    bool      activeFocus          = true;
    bool      showTitleSticker     = true;

    // Cover / ART 4th deck snapshot (works for both local Winamp tracks & SMTC/macOS follow)
    CoverArtMode   coverArtMode       = CoverArtMode::pixelCover;
    juce::Image    coverArtwork;
    juce::String   coverTitle;
    juce::String   coverArtist;
    juce::String   coverSourceBadge;
    float          coverVinylAngleRad = 0.0f;
    bool           coverPlaying       = false;
    bool           coverUseWszTint    = false;
    PlaylistColors coverWszColors     {};

    // Current track & playlist snapshot
    int                            currentTrackIndex  = -1;
    const TrackEntry*              currentTrack       = nullptr;
    const std::vector<TrackEntry>* tracks             = nullptr;
    int                            selectedTrackIndex = -1;
    int                            playlistScrollRow  = 0;

    // Live internet radio status & cache telemetry
    RadioStreamStatus              radioStatus            = RadioStreamStatus::idle;
    juce::String                   radioLiveTitle;
    float                          radioDownloadSpeedKBps = 0.0f;
    float                          radioBufferedSec       = 0.0f;
    float                          radioBufferProgress01  = 0.0f;

    // Visualizer snapshot
    VisMode               visMode  = VisMode::spectrum;
    std::array<float, 19> visBars  {};
    std::array<float, 19> visPeaks {};
    std::array<float, 76> visScope {};
    std::array<juce::Colour, 16> visRamp {}; // Transparent = original skin LCD colours

    // Marquee
    juce::String transientMarquee;            // non-empty while active status text should display
    juce::String externalFollowMarquee;       // P03: system SMTC follow ticker when Winamp local audio is idle
    juce::String systemFollowRowLabel;        // Issue 6: dynamic label for dedicated [SYS] playlist entry
    bool         followSystemActive = false;  // Issue 6: true when Follow System Playing is active
    float        marqueeScrollPx   = 0.0f;    // logical px scroll offset

    // Equalizer snapshot
    bool                            eqEnabled                   = false;
    bool                            eqAuto                      = false;
    bool                            eqUnavailableForSystemAudio = false;
    float                           preampDb                    = 0.0f;
    std::array<float, kEqBandCount> eqBandsDb {};

    // Interaction feedback
    HitZone pressedZone            = HitZone::none;
    HitZone hoveredZone            = HitZone::none;

    // Logical Winamp px -> JUCE component px scale (1x, 1.25x, 1.5x, 2x, 4K...)
    float   scale                  = 1.0f;
};

// ============================================================================
// WinampVectorRenderer
//   Stateless High-DPI Native Vector Built-in Winamp Skin Renderer:
//   - Razor-sharp native vector primitives at any scale (zero bitmap stretch).
//   - 100% Orthogonal across BOTH Color Themes (all 12+ presets + Palette Studio
//     60Hz live custom colors, Dark AND Light) AND ALL 6 Visual Skins
//     (pinkXP, chrome, modern, glass, neon, crt) via PinkXP::SkinTokens / Craft.
//   - Cleanly respects PinkXP::isChromaKeySkin() / isGreenScreenBackdrop() /
//     isTransparentBackdrop() (zero green halo bleed, zero stray backdrop).
//   - Renders Main (275x116 / 275x14), EQ (275x116 / 275x14), and arbitrarily
//     wide & tall Playlist (WxH / Wx14) at arbitrary component-space (ox, oy).
// ============================================================================
class WinampVectorRenderer
{
public:
    // Paint Main Deck at exact unrounded component-space pixel origin (ox, oy).
    // Logical size: 275x116 (normal) or 275x14 (shaded).
    static void paintMainDeck (juce::Graphics& g,
                               const RenderState& state,
                               float ox, float oy,
                               bool shaded = false);

    // Paint Equalizer Deck at exact unrounded component-space pixel origin (ox, oy).
    // Logical size: 275x116 (normal) or 275x14 (shaded).
    static void paintEqDeck (juce::Graphics& g,
                             const RenderState& state,
                             float ox, float oy,
                             bool shaded = false);

    // Paint Playlist Deck at exact unrounded component-space pixel origin (ox, oy).
    // Logical size: logicalW x logicalH (normal, W >= 275, H >= 116)
    // or logicalW x 14 (shaded, W >= 275).
    // If outClampedScrollRow != nullptr, writes back the clamped scroll row.
    static void paintPlaylistDeck (juce::Graphics& g,
                                   const RenderState& state,
                                   float ox, float oy,
                                   int logicalW, int logicalH,
                                   bool shaded = false,
                                   int* outClampedScrollRow = nullptr);

    // Paint Cover / ART 4th magnetic mini-deck at exact unrounded component-space pixel origin (ox, oy).
    // Logical size: 116x116 (normal) or 116x14 (shaded). Works across all 6 skins & .wsz tinting.
    static void paintCoverDeck (juce::Graphics& g,
                                const RenderState& state,
                                float ox, float oy,
                                bool shaded = false);

    // Paint outer shadow / neon bloom for one sub-deck rect (call for all decks
    // before painting deck bodies so docked neighbors seamlessly cover shared seams).
    // Automatically no-op in Green Screen / Transparent backdrop modes.
    static void paintDeckShadow (juce::Graphics& g,
                                 float ox, float oy,
                                 int logicalW, int logicalH,
                                 float scale,
                                 int offsetPx = 4);

    // ---- Shared Logical Hit-Test & Geometry Helpers (1:1 with painted layout) ----

    // Hit-test a point in deck-local logical coordinates:
    //   Main:     [0..275) x [0..116) normal, or [0..275) x [0..14) shaded
    //   EQ:       [0..275) x [0..116) normal, or [0..275) x [0..14) shaded
    //   Playlist: [0..logicalW) x [0..logicalH) normal, or [0..logicalW) x [0..14) shaded
    static HitZone hitTestMainLocal     (juce::Point<float> localPt, bool shaded) noexcept;
    static HitZone hitTestEqLocal       (juce::Point<float> localPt, bool shaded) noexcept;
    static HitZone hitTestPlaylistLocal (juce::Point<float> localPt,
                                         int logicalW, int logicalH,
                                         bool shaded) noexcept;
    static HitZone hitTestCoverLocal    (juce::Point<float> localPt, bool shaded) noexcept;

    // Logical slider conversion helpers (shared by normal decks & EQ/Main shade bars)
    static int    eqThumbYFromDb        (float db) noexcept;
    static float  eqDbFromLocalY        (float localY) noexcept;
    static float  mainVolumeFromLocalX  (float localX, bool eqShadeBar = false) noexcept;
    static float  mainBalanceFromLocalX (float localX, bool eqShadeBar = false) noexcept;
    static double seekNormFromLocalX    (float localX, bool mainShadeBar = false) noexcept;

    // Visible playlist row count for given logical playlist height and render scale
    static int playlistVisibleRows (int logicalH, float scale) noexcept;

    // Logical local rect for a playlist bottom action button (useful for anchoring PopupMenus)
    static juce::Rectangle<float> playlistActionButtonRect (HitZone zone,
                                                            int logicalW,
                                                            int logicalH) noexcept;

    // CJK-safe, live-typeface UI text font helper shared with WinampModule (.wsz fallback / overlays)
    static juce::Font makeUiTextFont (float logicalPt, float scale, bool bold = false);
};

} // namespace y2k::winamp
