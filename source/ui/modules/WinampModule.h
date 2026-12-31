#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; }
#endif

#include <JuceHeader.h>
#include "source/ui/ModuleWorkspace.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/modules/winamp/WinampDockLayout.h"
#include "source/ui/modules/winamp/WinampMediaSources.h"
#include "source/ui/modules/winamp/WinampPlaylistHub.h"
#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/ui/modules/winamp/WinampSkinBrowser.h"
#include "source/ui/modules/winamp/WinampSkinMuseum.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"
#include "source/ui/modules/winamp/WmpSkinRuntime.h"

#include <array>
#include <functional>
#include <memory>

// ============================================================================
// WinampModule (Standalone-only frameless magnetic multi-deck Winamp 2.x player)
//   - Frameless multi-deck cluster: Main (275x116) + 10-band EQ (275x116) +
//     resizable Playlist (275+25k x 116+29m), each supporting 14px Shade Mode
//   - Webamp-style magnetic docking with strict connected-graph invariant
//     (never disconnected, never overlapping, L-shape click-through hitTest)
//   - Built-in High-DPI vector skin orthogonal across all 6 visual skins &
//     all dark/light/custom themes via WinampVectorRenderer
//   - Full .wsz skin support (wide/tall pledit.bmp tiling, shade bars,
//     viscolor.txt, pledit.txt, region.txt polygon mask, online Skin Museum)
//   - Standalone-only output playback automatically feeds Y2Kmeter Loopback meters
// ============================================================================
class WinampModule : public ModulePanel,
                     public juce::FileDragAndDropTarget,
                     private juce::Timer
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
   #endif

public:
    WinampModule();
    ~WinampModule() override;

    // Frameless custom-chrome + permanently detached always-on-top floating window opt-in
    bool usesCustomFramelessChrome() const noexcept override { return true; }
    bool requiresAlwaysFloating() const noexcept override    { return ! dockedInLayout_; }
    void setDockedInLayout (bool docked) noexcept override   { dockedInLayout_ = docked; }
    bool isDockedInLayout() const noexcept                   { return dockedInLayout_; }
    void setFloatingFocusMode (bool active) noexcept          { floatingFocusMode_ = active; }
    bool hitTest (int x, int y) override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;

    // Persistence (missing key = keep default)
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    // Hover help tooltips & Toybox click effects
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;
    bool toyAccepts (juce::Point<int> panelPos) const override;
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

    // Drag & drop audio files, folders, playlists (.m3u/.pls), or .wsz skins
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit  (const juce::StringArray& files) override;
    void filesDropped  (const juce::StringArray& files, int x, int y) override;

    // Keyboard & mouse interaction
    bool keyPressed (const juce::KeyPress& key) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool handleCtrlWheelResize (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    // Free continuous render scale range (50% - 300%)
    static constexpr float kMinRenderScale = 0.50f;
    static constexpr float kMaxRenderScale = 3.00f;
    static constexpr float kWheelScaleStep = 0.05f;

    // Read-only / test inspection helpers
    const y2k::winamp::WinampDockLayout& getDockLayout() const noexcept { return dockLayout_; }
    static float quantizeRenderScale (float raw) noexcept;
    static float scaleForPresetIndex (int idx) noexcept;
    static int   nearestScalePresetIndex (float scale) noexcept;
    float getRenderScale() const noexcept { return renderScale_; }
    void  setRenderScale (float nextScale, bool recordUndo = false, bool coalesceUndo = false);
    int   getScalePresetIndex() const noexcept { return nearestScalePresetIndex (renderScale_); }
    void  setScalePresetIndex (int idx, bool recordUndo = false);
    static int computeDefaultScalePresetIndexForDisplay (juce::Rectangle<int> logicalTotalArea,
                                                         double displayScaleFactor) noexcept;
    static int computeDefaultScalePresetIndexForCurrentDisplay() noexcept;
    void  setSkinMaskEnabled (bool enabled, bool notifyUser = true);
    bool  isSkinMaskEnabled() const noexcept { return skinMaskEnabled_; }
    bool  areAllVisibleDecksShaded() const noexcept;
    void  toggleAllDecksShadeWithUndo();
    void  syncBoundsToCurrentLayout (bool anchorMain = true);
    // Pure unit-testable interaction, OS-minimize, and Classic sprite placement helpers
    enum class ClassicDragTarget
    {
        none = 0,
        moveEntireCluster,
        redockSubDeck,
        resizePlaylist,
        control
    };

    enum class MinimizeTargetAction
    {
        none = 0,
        minimizeFloatingHostWindow,
        minimizeTopLevelHostWindow
    };

    struct ClassicMonosterSprites
    {
        juce::Rectangle<int> monoSrc;
        juce::Rectangle<int> monoDst;
        juce::Rectangle<int> stereoSrc;
        juce::Rectangle<int> stereoDst;
    };

    static constexpr ClassicDragTarget decideClassicMouseDownTarget (y2k::winamp::DeckId deck,
                                                                     y2k::winamp::HitZone zone,
                                                                     bool altDown,
                                                                     bool layoutLocked,
                                                                     bool moveAsUnit = false) noexcept
    {
        if (deck == y2k::winamp::DeckId::none)
            return ClassicDragTarget::none;

        // Alt + Left-Drag on ANY Winamp deck (Main, EQ, or Playlist) always moves the
        // entire Winamp assembly together as a rigid cluster (bypassing controls & sub-deck detach).
        if (altDown || zone == y2k::winamp::HitZone::mainTitleBar)
            return layoutLocked && ! moveAsUnit ? ClassicDragTarget::none : ClassicDragTarget::moveEntireCluster;

        if (zone == y2k::winamp::HitZone::eqTitleBar
            || zone == y2k::winamp::HitZone::plTitleBar
            || zone == y2k::winamp::HitZone::coverTitleBar)
        {
            if (moveAsUnit) return ClassicDragTarget::moveEntireCluster;
            return layoutLocked ? ClassicDragTarget::none : ClassicDragTarget::redockSubDeck;
        }

        if (zone == y2k::winamp::HitZone::plResizeGrip)
            return layoutLocked ? ClassicDragTarget::none : ClassicDragTarget::resizePlaylist;

        return ClassicDragTarget::control;
    }

    static constexpr juce::Point<int> computeGroupDragTopLeft (juce::Point<int> dragStartOrigin,
                                                               juce::Point<int> dragStartCursor,
                                                               juce::Point<int> currentCursor) noexcept
    {
        return {
            dragStartOrigin.x + (currentCursor.x - dragStartCursor.x),
            dragStartOrigin.y + (currentCursor.y - dragStartCursor.y)
        };
    }

    static constexpr MinimizeTargetAction decideMinimizeAction (bool hasTopLevelHost,
                                                                bool hostHasNativePeer,
                                                                bool isFloatingHost) noexcept
    {
        if (! hasTopLevelHost || ! hostHasNativePeer)
            return MinimizeTargetAction::none;
        return isFloatingHost ? MinimizeTargetAction::minimizeFloatingHostWindow
                              : MinimizeTargetAction::minimizeTopLevelHostWindow;
    }

    static inline ClassicMonosterSprites computeClassicMonosterSprites (bool isMono,
                                                                        bool isStereo) noexcept
    {
        // Per Winamp 2.x / Webamp specification (monoster.bmp = 56..58 x 24):
        //   - Sheet layout: STEREO is on the left (x=0, w=29), MONO is on the right (x=29, w=27)
        //   - Main deck dst: MONO sits on the left (212, 41, 27x12), STEREO sits on the right (239, 41, 29x12)
        return {
            { 29, isMono   ? 0 : 12, 27, 12 },
            { 212, 41, 27, 12 },
            { 0,  isStereo ? 0 : 12, 29, 12 },
            { 239, 41, 29, 12 }
        };
    }

    static inline juce::Rectangle<int> computeClassicClutterbarSrcRect (y2k::winamp::HitZone pressedZone,
                                                                        int titlebarWidth,
                                                                        int titlebarHeight) noexcept
    {
        // Per Winamp 2.x titlebar.bmp (344x87): normal clutterbar sits at (304, 0, 8x43),
        // while pressed O/A/I/D/V slices sit at y=44 across x = 304, 312, 320, 328, 336.
        if (titlebarWidth >= 344 && titlebarHeight >= 87)
        {
            switch (pressedZone)
            {
                case y2k::winamp::HitZone::clutterO: return { 304, 44, 8, 43 };
                case y2k::winamp::HitZone::clutterA: return { 312, 44, 8, 43 };
                case y2k::winamp::HitZone::clutterI: return { 320, 44, 8, 43 };
                case y2k::winamp::HitZone::clutterD: return { 328, 44, 8, 43 };
                case y2k::winamp::HitZone::clutterV: return { 336, 44, 8, 43 };
                default: break;
            }
        }
        return { 304, 0, 8, 43 };
    }

    static inline juce::Rectangle<int> computeClassicPlayPausWorkLedSrcRect (y2k::winamp::PlayState playState,
                                                                             y2k::winamp::RadioStreamStatus radioStatus,
                                                                             int playpausWidth) noexcept
    {
        // Per Winamp 2.x playpaus.bmp (42x9): (36, 0, 3x9) is the green working LED and
        // (39, 0, 3x9) is the red not-working/buffering LED, overlaid at Main (24, 28, 3x9).
        if (playState != y2k::winamp::PlayState::playing)
            return {};
        const bool isBuffering = (radioStatus == y2k::winamp::RadioStreamStatus::connecting
                                  || radioStatus == y2k::winamp::RadioStreamStatus::buffering);
        if (isBuffering && playpausWidth >= 42)
            return { 39, 0, 3, 9 };
        if (playpausWidth >= 39)
            return { 36, 0, 3, 9 };
        return {};
    }

    // Sample Classic EQ graph spline color from eqmain.bmp's official (115, 294, 1x19)
    // vertical color gradient strip, falling back cleanly to viscolor.txt if absent/transparent.
    static juce::Colour sampleEqGraphSplineColor (const juce::Image& eqmainBmp,
                                                  const std::array<juce::Colour, 24>& visColors,
                                                  int row0to18,
                                                  bool eqEnabled) noexcept;

    // P03 / Issue 6 / 3-Directive Refinement:
    //   Playlist [SYS] entry is the SINGLE automatic source of truth for Follow System Playing.
    void         setFollowSystemPlaying (bool enabled);
    bool         isFollowSystemPlaying() const noexcept { return followSystemPlaying_; }
    bool         isActivelyFollowingSystemMedia() const noexcept;
    juce::String buildFollowSystemMarqueeText() const;
    juce::String buildSystemFollowPlaylistRowText() const;
    int          findSystemFollowPlaylistIndex() const noexcept;
    bool         hasSystemFollowPlaylistEntry() const noexcept { return findSystemFollowPlaylistIndex() >= 0; }
    bool         addSystemFollowEntryToPlaylist();
    void         activatePlaylistTrack (int idx);
    bool         removePlaylistTrackAt (int idx);
    void         syncFollowSystemWithPlaylistEntry (bool allowAutoOpenCover = false, bool showStatusMarquee = false);
    void         populateMainPopupMenuForTest (juce::PopupMenu& menu) const;
    bool         hasUserRemovedSystemFollowEntryForTest() const noexcept { return userRemovedSystemFollowEntry_; }
    bool         dispatchFollowSystemTransportForTest (y2k::winamp::HitZone zone);

    // Directive 1: Reset Winamp to original built-in default vector skin when switching to a layout preset
    // containing Winamp (prevents shaped .wsz/.wmz skin clipping without deleting playlist or changing app theme)
    void         resetToBuiltInDefaultSkinForLayoutPreset (juce::Rectangle<int> targetTileBounds = {});

    // Directive 3: External audio active probe (AnalyserHub RMS > -52 dBFS OR active playing SMTC session)
    // Used on first-add & Reset All to skip bundled demo auto-play and follow system playback instead.
    static void  setExternalAudioActiveProbe (std::function<bool()> probe);
    static void  setExternalAudioActiveOverrideForTest (std::optional<bool> activeOverride) noexcept;
    static bool  isExternalAudioCurrentlyPlaying();

    // Issue 3 & Issue 4: P08 Offline Video Export state clone/step + P09 ShareCard Winamp snapshot
    struct OfflineExportState
    {
        juce::ValueTree  moduleState;
        juce::String     activeSkinDisplayName;
        juce::String     activeTrackTitle;
        juce::String     coverArtist;
        juce::String     coverSourceBadge;
        juce::Image      coverArtwork;
        bool             hasEq       = true;
        bool             hasPlaylist = true;
        bool             hasArtDeck  = false;
        juce::Point<int> logicalClusterSize;
    };
    OfflineExportState       captureOfflineExportState() const;
    juce::Image              captureSoftwareDeckSnapshot() const;
    y2k::winamp::RenderState buildRenderStateForTest() const { return buildRenderState(); }
    void               applyOfflineExportState (const OfflineExportState& st);
    void               stepOfflineExportFrame (double dtSec,
                                               const float* pcmL,
                                               const float* pcmR,
                                               int numSamples,
                                               double elapsedSec);
    void         setShowCoverDeck (bool visible, bool recordUndo = false);
    bool         isCoverDeckVisible() const noexcept { return dockLayout_.isDeckVisible (y2k::winamp::DeckId::cover); }
    y2k::media::SystemMediaSnapshot titlePlaybackSnapshot() const;
    bool changeTitlePlayback (const y2k::media::SystemMediaSnapshot& expected,
                              y2k::media::TransportCommand command = y2k::media::TransportCommand::playPause);
    bool followFromTitle();

    bool         tryGetPlayingLocalTrackForPet (juce::String& titleOut, juce::String& artistOut) const
    {
        if (engine_.getPlayState() != y2k::winamp::PlayState::playing)
            return false;
        if (const auto* t = engine_.getCurrentTrack())
        {
            if (t->isSystemFollow())
                return false;
            titleOut = t->liveStreamTitle.isNotEmpty() ? t->liveStreamTitle : t->displayTitle;
            artistOut.clear();
            return titleOut.isNotEmpty();
        }
        return false;
    }
    void         setCoverArtMode (y2k::winamp::CoverArtMode mode);
    y2k::winamp::CoverArtMode getCoverArtMode() const noexcept { return coverArtMode_; }
    static juce::String resolveSourceBadge (const juce::String& rawSourceApp, bool isLocalStream);
    static juce::Image  extractEmbeddedCoverFromAudioBytes (const void* data, size_t sizeBytes);

    // Pure live-radio play-action guard & status toast helpers (unit-testable without timers/peers)
    static constexpr double kDefaultStatusToastDurationSec = 2.6;
    static constexpr double kStatusToastFadeOutSec         = 0.45;

    static constexpr bool shouldPlayActionRestartAudio (bool isLiveStream,
                                                        y2k::winamp::PlayState playState) noexcept
    {
        // Classic Winamp restarts a local track on Play while already playing,
        // but restarting an active live HTTP radio stream tears down & re-buffers it.
        return ! (isLiveStream && playState == y2k::winamp::PlayState::playing);
    }

    static constexpr int resolvePlaylistRightClickDeleteIndex (int currentSelectedIdx,
                                                               int clickedRowIdx,
                                                               int trackCount) noexcept
    {
        if (trackCount <= 0)
            return -1;
        if (currentSelectedIdx >= 0 && currentSelectedIdx < trackCount)
            return currentSelectedIdx;
        if (clickedRowIdx >= 0 && clickedRowIdx < trackCount)
            return clickedRowIdx;
        return -1;
    }

    static constexpr bool shouldAutoPlayOnLoad (bool autoPlayAllowed,
                                                int trackCount,
                                                bool alreadyPlaying,
                                                bool externalSeedReceived) noexcept
    {
        return autoPlayAllowed
            && ! externalSeedReceived
            && ! alreadyPlaying
            && trackCount > 0;
    }

    static inline float computeStatusToastAlpha (double elapsedSec,
                                                 double totalDurationSec = kDefaultStatusToastDurationSec,
                                                 double fadeOutSec       = kStatusToastFadeOutSec) noexcept
    {
        if (totalDurationSec <= 0.0 || elapsedSec < 0.0 || elapsedSec >= totalDurationSec)
            return 0.0f;
        const double fadeStart = juce::jmax (0.0, totalDurationSec - juce::jmax (0.0, fadeOutSec));
        if (elapsedSec <= fadeStart || fadeOutSec <= 0.0)
            return 1.0f;
        return (float) juce::jlimit (0.0, 1.0, (totalDurationSec - elapsedSec) / fadeOutSec);
    }

    static juce::Rectangle<int> computeStatusToastBounds (juce::Rectangle<int> hostBounds,
                                                          int desiredTextWidthPx,
                                                          float renderScale) noexcept;

    // Status toast & blocked external-URL feedback (test inspection hooks)
    void triggerExternalUrlBlockedForTest (const juce::String& url = "http://example.com");
    bool isStatusToastVisibleForTest() const noexcept;
    juce::String getStatusToastTextForTest() const;
    juce::String getLastBlockedUrlForTest() const { return lastBlockedUrl_; }
    int getBlockedUrlToastCountForTest() const noexcept { return blockedUrlToastCount_; }
    juce::Rectangle<int> getStatusToastBoundsForTest() const;
    void dismissStatusToastForTest() { dismissStatusToast(); }

    // Standard OS window minimize (taskbar on Windows, Dock on macOS) without collapsing decks or stopping audio
    void  minimizeWinampWindow();
    int   getMinimizeRequestCountForTest() const noexcept { return minimizeRequestCount_; }
    void  resetMinimizeRequestCountForTest() noexcept { minimizeRequestCount_ = 0; }
    void  setMinimizeHookForTest (std::function<void()> hook) { testMinimizeHook_ = std::move (hook); }

    void  toggleCompactCollapseForTest() { toggleCompactCollapse(); }
    void  resetAllSettingsAndPlaylist();
    bool  isSubDeckDragProxyActiveForTest() const noexcept { return subDeckProxyActive_; }
    juce::Point<int> computeAnchoredHostTopLeftForTest (juce::Point<int> fixedMainScreenPx) const noexcept;

    // Playlists & Global Radio Hub + Radio Cache Buffer
    void  openPlaylistHub (int initialTab = 0);
    void  setRadioBufferSeconds (float seconds, bool notifyUser = true);
    float getRadioBufferSeconds() const noexcept { return engine_.getRadioBufferSeconds(); }
    void  setRadioTelemetryOverrideForTest (const y2k::winamp::RadioStreamMetadata& meta);
    y2k::winamp::WinampAudioEngine& getAudioEngineForTest() noexcept { return engine_; }
    bool  isDeckUsingBuiltInVectorForTest (y2k::winamp::DeckId deck) const noexcept { return isDeckUsingBuiltInVector (deck); }
    bool  isUsingWmpFreeformSkin() const noexcept { return wmpRuntime_ != nullptr && wmpRuntime_->isValid(); }
    y2k::winamp::WmpSkinRuntime* getWmpRuntimeForTest() noexcept { return wmpRuntime_.get(); }
    bool  applySkinFileForTest (const juce::File& file, const juce::String& displayName = {});
    void  resetToBuiltInSkinForTest() { resetToBuiltInSkin(); }

    // Main-window / external audio file drop import (returns number of valid tracks added)
    int importDroppedAudioFiles (const juce::StringArray& files, bool isFreshFirstLoad);

    // Scope only the synchronous creation of a deck requested by the welcome
    // screen. Existing profiles load normally, without scheduling transport.
    struct ScopedWelcomeLaunch
    {
        ScopedWelcomeLaunch() noexcept;
        ~ScopedWelcomeLaunch() noexcept;
        JUCE_DECLARE_NON_COPYABLE (ScopedWelcomeLaunch)
    };
    static juce::String getWelcomeAudioWildcard() { return y2k::winamp::WinampAudioEngine::getAudioFileWildcard(); }
    bool playWelcomeFile (const juce::File& file);

    // RAII guard for hover-preview construction: skips disk profile I/O, starter playlist,
    // autoplay timers, and destructor profile writes so menu hover never touches disk or WASAPI.
    struct ScopedPreviewMode
    {
        ScopedPreviewMode() noexcept;
        ~ScopedPreviewMode() noexcept;
        JUCE_DECLARE_NON_COPYABLE (ScopedPreviewMode)
    };

    // Sticky profile persistence across delete / re-insert (%APPDATA%\Y2Kmeter\winamp_profile.settings,
    // synced automatically by Steam Auto-Cloud *.settings rule with seamless legacy .xml migration).
    // Tests can override the profile file path or disable persistence for isolation.
    static void       setStickyProfileEnabled (bool enabled) noexcept;
    static void       setStickyProfileFileOverride (const juce::File& file);
    static juce::File getStickyProfileFile();
    static bool       hasSavedStickyProfile();

    // Auto-play on load & dialog test hooks
    static void setAutoPlayOnLoadOverrideForTest (bool enabled) noexcept;
    void setStartupPlaybackHookForTest (std::function<void (int, bool)> hook) { startupPlaybackHook_ = std::move (hook); }
    static void clearAutoPlayOnLoadOverrideForTest() noexcept;
    static bool isAutoPlayOnLoadEffective() noexcept;
    static void setSuppressDialogsForTest (bool suppress) noexcept;

    int  getSelectedTrackIndexForTest() const noexcept { return selectedTrackIdx_; }
    void setSelectedTrackIndexForTest (int idx) noexcept { selectedTrackIdx_ = idx; }
    bool deleteSelectedTrackForTest();
    const juce::StringArray& getLastUnsupportedAudioFilesForTest() const noexcept { return lastUnsupportedAudioFiles_; }
    int  getUnsupportedAudioAlertCountForTest() const noexcept { return unsupportedAudioAlertCount_; }
    bool isRadioUrlDialogOpenForTest() const noexcept;
    void openRadioUrlDialogForTest() { launchOpenRadioUrlDialog(); }
    void closeRadioUrlDialogForTest();
    juce::String getTransientMarqueeForTest() const { return transientMarquee_; }
    juce::Point<int> getDeckLocalPointForTest (y2k::winamp::DeckId deck, float localX, float localY) const;

protected:
    void paintContent  (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override;
    juce::Rectangle<int> getControlButtonBounds() const override { return {}; }

private:
    using DeckId       = y2k::winamp::DeckId;
    using HitZone      = y2k::winamp::HitZone;
    using VisMode      = y2k::winamp::VisMode;
    using LayoutChange = y2k::winamp::LayoutChange;

    enum class ScalePreset
    {
        x1   = 0,
        x125 = 1,
        x15  = 2,
        x2   = 3
    };

    enum class InteractionMode
    {
        none = 0,
        control,
        dragMainCluster,
        dragSubDeck,
        resizePlaylist
    };

    enum class ResizeAxis
    {
        none = 0,
        both,
        widthOnly,
        heightOnly
    };

    struct ClusterHit
    {
        DeckId             deck       = DeckId::none;
        HitZone            zone       = HitZone::none;
        ResizeAxis         resizeAxis = ResizeAxis::none;
        juce::Point<float> deckLocal  { 0.0f, 0.0f };
    };

    bool             isUsingBuiltInSkin() const noexcept;
    bool             isDeckUsingBuiltInVector (DeckId deck) const noexcept;
    juce::Point<int> computeClusterPixelSize() const noexcept;
    ClusterHit       hitTestCluster (juce::Point<int> localPos) const noexcept;
    juce::Rectangle<int> screenRectForDeckLocal (DeckId deck, float lx, float ly,
                                                 float lw, float lh) const noexcept;

    void syncBoundsToDockLayout (const LayoutChange& change, bool useSessionAnchor);
    void beginFloatingSubDeckDragProxy (DeckId deck);
    void updateFloatingSubDeckDragProxyPosition();
    void finishFloatingSubDeckDragProxy();
    void uncloakHostAndDismissOverlay();
    void paintSingleDeckAndSeamsForOverlay (juce::Graphics& g, DeckId deck, int padPx);
    void paintFullClusterForOverlay (juce::Graphics& g);
    class ScaleSliderMenuItem;
    struct WheelScaleTimer final : public juce::Timer
    {
        explicit WheelScaleTimer (WinampModule& o) noexcept : owner (o) {}
        void timerCallback() override { owner.onWheelScaleTimerTick(); }
        WinampModule& owner;
    };
    struct StickySaveTimer final : public juce::Timer
    {
        explicit StickySaveTimer (WinampModule& o) noexcept : owner (o) {}
        void timerCallback() override
        {
            stopTimer();
            owner.saveStickyProfile();
        }
        WinampModule& owner;
    };

    void applyRenderScale (float nextScale,
                           bool recordUndo,
                           bool coalesceUndo = false,
                           const juce::Point<int>* zoomAnchorLocalPx = nullptr,
                           bool keepFloatingOriginFixed = false);
    void stepRenderScaleByWheel (const juce::MouseWheelDetails& wheel,
                                 bool animateIfVisible = true);
    void onWheelScaleTimerTick();
    void flushWheelScaleGesture (bool commitUndo);
    void cancelWheelScaleAnimation() noexcept;
    void applyScalePreset (ScalePreset nextPreset, bool recordUndo);
    void setDeckVisibleWithUndo (DeckId deck, bool visible);
    void toggleDeckShadeWithUndo (DeckId deck);
    void toggleCompactCollapse();
    void resetMagneticLayoutWithUndo();
    void resetAllSettingsAndPlaylistWithUndo();
    void saveStickyProfile() const;
    void scheduleStickyProfileSave();
    bool loadStickyProfileIfPresent();
    void deleteStickyProfile() const;
    void scheduleAutoPlayOnLoad();

    void beginUndoGesture();
    void commitInlineLayoutChange (const juce::String& actionLabel,
                                   const juce::String& coalesceKey = {});
    void notifyUserStateChanged();

    // Classic .wsz bitmap skin painters (in deck-local Winamp logical coordinates)
    y2k::winamp::RenderState buildRenderState() const;
    void paintWszMainDeck        (juce::Graphics& g, bool shaded);
    void paintWszEqDeck          (juce::Graphics& g, bool shaded);
    void paintWszPlaylistDeck    (juce::Graphics& g, int logicalW, int logicalH, bool shaded);
    void paintWszMiniVisualizer  (juce::Graphics& g);
    void selectVisualizer (int choice);
    void paintExclusiveVis (juce::Graphics& g, float x, float y, float scale) const;
    void paintWszMarqueeText     (juce::Graphics& g);
    void paintMagneticSnapSeams  (juce::Graphics& g);

    // Actions & popups
    void openSkinBrowser();
    void rollRandomSkinDirect();
    bool loadWmpSkinInternal (const juce::File& wmzFile, const juce::String& displayName);
    void syncWmpRuntimeBounds();
    void applySkinFile (const juce::File& wszFile, const juce::String& displayName);
    void resetToBuiltInSkin();
    void showMainPopupMenu (juce::Rectangle<int> anchorScreenRect, bool includeDeleteSelectedTrack = false);
    void showEqPresetsMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlAddMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlRemMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlSelMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlMiscMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlListMenu (juce::Rectangle<int> anchorScreenRect);
    void launchAddAudioFilesDialog (juce::Rectangle<int> anchorScreenRect);
    void launchAddFolderDialog (juce::Rectangle<int> anchorScreenRect);
    void launchLoadPlaylistDialog();
    void launchSavePlaylistDialog();
    void launchOpenRadioUrlDialog (juce::Rectangle<int> anchorScreenRect = {});
    void showUnsupportedAudioAlert (const juce::StringArray& unsupportedFiles,
                                    juce::Rectangle<int> anchorScreenRect = {});
    int  playlistTrackIndexAtLocalPos (juce::Point<int> localPos, const ClusterHit& hit) const noexcept;

    void setMarqueeStatus (const juce::String& text, double holdSec = 2.0);
    bool showEqUnavailableForSystemAudioNotice();
    void handleExternalUrlBlocked (const juce::String& url);
    void showStatusToast (const juce::String& text, double durationSec = kDefaultStatusToastDurationSec);
    void dismissStatusToast();
    bool isStatusToastActive (double nowSec) const noexcept;
    bool isStatusToastActiveNow() const noexcept;
    juce::Rectangle<int> computeCurrentStatusToastBounds (juce::Rectangle<int> hostBounds) const;
    void paintStatusToast (juce::Graphics& g, juce::Rectangle<int> contentBounds) const;
    void handleSliderDrag (HitZone zone, DeckId deck, juce::Point<float> deckLocal);
    void ensurePlaylistSelectionVisible (int visibleRows);
    int  currentPlaylistVisibleRows() const noexcept;
    void refreshLocalArtworkCacheForCurrentTrack();
    const y2k::media::SystemMediaSnapshot& getCachedSystemMediaSnapshot() const;
    void repaintHoverTransition (HitZone oldZone, HitZone newZone);
    void updateCursorForHit (const ClusterHit& hit);
    void updateTimerCadence();
    void syncBackdropMode();

    void setFollowSystemPlayingInternal (bool enabled, bool allowAutoOpenCover, bool showStatusMarquee);
    void populateMainPopupMenuItems (juce::PopupMenu& menu, bool isWmp, bool locked) const;
    void timerCallback() override;

    // Engine, magnetic layout & skin state
    y2k::winamp::WinampAudioEngine              engine_;
    inline static std::atomic<uint64_t> nextTitlePlayerId_ { 1 };
    const uint64_t titlePlayerId_ = nextTitlePlayerId_.fetch_add (1);
    int previousTitleIndex_ = -1;
    y2k::winamp::PlayState previousTitleState_ = y2k::winamp::PlayState::stopped;
    double lastTransportTime_ = 0.0;
    y2k::winamp::WinampDockLayout               dockLayout_;
    std::shared_ptr<y2k::winamp::WinampSkin>    skin_;
    std::unique_ptr<y2k::winamp::WmpSkinRuntime> wmpRuntime_;
    bool                                        wmpDraggingControl_ = false;
    juce::String                                activeSkinPath_;
    std::unique_ptr<y2k::winamp::WinampSkinMuseumClient>  museumClient_;
    std::unique_ptr<y2k::winamp::WinampSkinBrowserWindow> skinBrowser_;
    y2k::winamp::WinampPlaylistLibrary          playlistLibrary_;
    std::unique_ptr<y2k::winamp::WinampMediaSourceClient> mediaSourceClient_;
    std::unique_ptr<y2k::winamp::WinampPlaylistHubWindow> playlistHub_;
    class RadioUrlDialog;
    class UnsupportedAudioDialog;
    std::unique_ptr<juce::FileChooser>          fileChooser_;
    std::unique_ptr<RadioUrlDialog>             radioUrlDialog_;
    std::unique_ptr<UnsupportedAudioDialog>     unsupportedAudioDialog_;

    // Test-only radio telemetry override (for headless visual QA)
    bool                                        hasRadioTelemetryOverride_ = false;
    y2k::winamp::RadioStreamMetadata            radioTelemetryOverride_;

    // UI options (persisted)
    bool        prevShowEq_       = true;
    bool        prevShowPl_       = true;
    juce::ValueTree compactSavedLayout_;
    bool        restoringState_   = false;
    bool        showRemaining_    = false;
    bool        skinMaskEnabled_  = true;
    VisMode     visMode_               = VisMode::spectrum;
    float       renderScale_           = 1.25f;
    float       wheelTargetScale_      = 1.25f;
    float       wheelScaleGestureStart_= 1.25f;
    float       wheelScaleRemainder_   = 0.0f;
    juce::uint32 wheelScaleLastMs_     = 0;
    bool        wheelScaleAnimating_   = false;
    bool        wheelScaleGestureActive_ = false;
    WheelScaleTimer wheelScaleTimer_   { *this };

    // Transient interaction state
    InteractionMode interactionMode_ = InteractionMode::none;
    ResizeAxis      activeResizeAxis_ = ResizeAxis::none;
    DeckId          pressedDeck_      = DeckId::none;
    HitZone         pressedZone_      = HitZone::none;
    HitZone         hoveredZone_      = HitZone::none;
    bool            isDraggingSeek_   = false;
    bool            seekDragInShade_  = false;
    double          seekDragNorm_     = 0.0;
    bool            fileDragOver_     = false;
    int             selectedTrackIdx_ = -1;
    int             plScrollRow_      = 0;

    // Drag / resize session tracking (screen coords immune to host origin shift)
    class SubDeckDragOverlay;
    juce::ComponentDragger floatingWindowDragger_;
    juce::Point<int>       dragStartMouseScreen_      { 0, 0 };
    juce::Point<int>       dragStartMouseInParent_    { 0, 0 };
    juce::Point<int>       sessionStartHostTopLeft_   { 0, 0 };
    juce::Point<int>       sessionStartMainLogical_   { 0, 0 };
    juce::Point<int>       sessionFixedMainScreenPx_  { 0, 0 };
    juce::Rectangle<int>   sessionStartHostBounds_    {};
    bool                   sessionMutatedLayout_      = false;
    bool                   subDeckProxyActive_        = false;
    DeckId                 subDeckProxyDeck_          = DeckId::none;
    int                    overlayDismissGen_         = 0;
    std::unique_ptr<SubDeckDragOverlay> subDeckOverlay_;
    juce::Component::SafePointer<juce::Component> cloakedHostTop_;

    // Visualizer & marquee animation state
    std::array<float, 19> visBars_  {};
    std::array<float, 19> visPeaks_ {};
    std::array<float, 76> visScope_ {};
    std::array<float, 19> deckBars_ {};
    float deckPhase_ = 0.f;
    void stepExclusiveDeck (float dt);
    float     marqueeScrollPx_     = 0.0f;
    double    lastTickSec_         = 0.0;
    juce::String transientMarquee_;
    double    transientMarqueeUntilSec_ = 0.0;

    int themeToken_        = -1;
    int chromaRevealToken_ = -1;
    int langToken_         = -1;

    int                   minimizeRequestCount_ = 0;
    std::function<void()> testMinimizeHook_;

    // Non-blocking Y2K status toast (e.g. blocked external website launches from WMP skins)
    juce::String statusToastText_;
    double       statusToastStartSec_    = 0.0;
    double       statusToastDurationSec_ = kDefaultStatusToastDurationSec;
    juce::String lastBlockedUrl_;
    int          blockedUrlToastCount_   = 0;

    bool              externalSeedReceived_       = false;
    bool              uncommittedWelcomeLaunch_   = false;
    juce::StringArray lastUnsupportedAudioFiles_;
    int               unsupportedAudioAlertCount_ = 0;

    StickySaveTimer   stickySaveTimer_   { *this };
    int               lastPlTimeDispSec_ = -1;
    bool              lastPlTimeNeg_     = false;
    uint32_t          lastPlRadioSig_    = 0;
    bool              hadActiveToast_      = false;
    bool              previewOnly_                   = false;
    bool              dockedInLayout_                = false;
    bool              floatingFocusMode_             = false;
    bool moveAsUnitInFocus() const noexcept { return floatingFocusMode_ && isFloating(); }
    bool              followSystemPlaying_                 = false;
    bool              explicitTitleFollow_                 = false;
    bool              userRemovedSystemFollowEntry_        = false;
    // The slot is empty for the ordinary edition and for preview renderers.
    juce::File        steamDemoPath_;
    // Unset for legacy queues and ordinary profiles with no Steam history.
    std::optional<bool> userRemovedSteamDemo_;
    bool              steamDemoInQueue_ = false;
    int               observedQueueSize_ = -1;
    void              observeSteamDemoQueue (bool userEdit);
    void              playStartupTrack (int index);
    std::function<void (int, bool)> startupPlaybackHook_;
    bool              skipInitialAutoPlayForExternalAudio_ = false;
    bool              offlineExportStepping_         = false;
    double            offlineExportElapsedSec_       = 0.0;
    double            offlineExportDurationSec_      = 0.0;
    juce::String      offlineExportTrackTitle_;
    juce::String      offlineExportCoverArtist_;
    juce::String      offlineExportSourceBadge_;
    juce::Image       offlineExportCoverArtwork_;
    y2k::winamp::CoverArtMode coverArtMode_ = y2k::winamp::CoverArtMode::pixelCover;
    float             coverVinylAngleRad_  = 0.0f;
    double            coverLastRepaintSec_ = 0.0;
    uint64_t          lastSysMediaSig_     = 0;
    mutable uint32_t  cachedSysMediaSerial_ = 0;
    mutable y2k::media::SystemMediaSnapshot cachedSysMediaSnap_ {};
    juce::String      cachedLocalArtworkPath_;
    juce::Image       cachedLocalArtwork_;
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> systemMediaSub_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampModule)
};
