#pragma once

#include <JuceHeader.h>
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/modules/winamp/WinampDockLayout.h"
#include "source/ui/modules/winamp/WinampMediaSources.h"
#include "source/ui/modules/winamp/WinampPlaylistHub.h"
#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/ui/modules/winamp/WinampSkinBrowser.h"
#include "source/ui/modules/winamp/WinampSkinMuseum.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"

#include <array>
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
public:
    WinampModule();
    ~WinampModule() override;

    // Frameless custom-chrome + permanently detached always-on-top floating window opt-in
    bool usesCustomFramelessChrome() const noexcept override { return true; }
    bool requiresAlwaysFloating() const noexcept override    { return true; }
    bool hitTest (int x, int y) override;

    // Persistence (missing key = keep default)
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    // Hover help tooltips
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;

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

    // Read-only / test inspection helpers
    const y2k::winamp::WinampDockLayout& getDockLayout() const noexcept { return dockLayout_; }
    float getRenderScale() const noexcept;
    int   getScalePresetIndex() const noexcept { return (int) scalePreset_; }
    void  setScalePresetIndex (int idx, bool recordUndo = false);
    static int computeDefaultScalePresetIndexForDisplay (juce::Rectangle<int> logicalTotalArea,
                                                         double displayScaleFactor) noexcept;
    static int computeDefaultScalePresetIndexForCurrentDisplay() noexcept;
    void  setSkinMaskEnabled (bool enabled, bool notifyUser = true);
    bool  isSkinMaskEnabled() const noexcept { return skinMaskEnabled_; }
    bool  areAllVisibleDecksShaded() const noexcept;
    void  toggleAllDecksShadeWithUndo();
    void  syncBoundsToCurrentLayout (bool anchorMain = true);
    void  toggleCompactCollapseForTest() { toggleCompactCollapse(); }
    void  resetAllSettingsAndPlaylist();

    // Playlists & Global Radio Hub + Radio Cache Buffer
    void  openPlaylistHub (int initialTab = 0);
    void  setRadioBufferSeconds (float seconds, bool notifyUser = true);
    float getRadioBufferSeconds() const noexcept { return engine_.getRadioBufferSeconds(); }
    void  setRadioTelemetryOverrideForTest (const y2k::winamp::RadioStreamMetadata& meta);
    y2k::winamp::WinampAudioEngine& getAudioEngineForTest() noexcept { return engine_; }
    bool  isDeckUsingBuiltInVectorForTest (y2k::winamp::DeckId deck) const noexcept { return isDeckUsingBuiltInVector (deck); }

    // Sticky profile persistence across delete / re-insert (%APPDATA%\Y2Kmeter\winamp_profile.settings,
    // synced automatically by Steam Auto-Cloud *.settings rule with seamless legacy .xml migration).
    // Tests can override the profile file path or disable persistence for isolation.
    static void       setStickyProfileEnabled (bool enabled) noexcept;
    static void       setStickyProfileFileOverride (const juce::File& file);
    static juce::File getStickyProfileFile();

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
    void applyScalePreset (ScalePreset nextPreset, bool recordUndo);
    void setDeckVisibleWithUndo (DeckId deck, bool visible);
    void toggleDeckShadeWithUndo (DeckId deck);
    void toggleCompactCollapse();
    void resetMagneticLayoutWithUndo();
    void resetAllSettingsAndPlaylistWithUndo();
    void saveStickyProfile() const;
    void loadStickyProfileIfPresent();
    void deleteStickyProfile() const;

    void beginUndoGesture();
    void commitInlineLayoutChange (const juce::String& actionLabel);
    void notifyUserStateChanged();

    // Classic .wsz bitmap skin painters (in deck-local Winamp logical coordinates)
    y2k::winamp::RenderState buildRenderState() const;
    void paintWszMainDeck        (juce::Graphics& g, bool shaded);
    void paintWszEqDeck          (juce::Graphics& g, bool shaded);
    void paintWszPlaylistDeck    (juce::Graphics& g, int logicalW, int logicalH, bool shaded);
    void paintWszMiniVisualizer  (juce::Graphics& g);
    void paintWszMarqueeText     (juce::Graphics& g);
    void paintMagneticSnapSeams  (juce::Graphics& g);

    // Actions & popups
    void openSkinBrowser();
    void rollRandomSkinDirect();
    void applySkinFile (const juce::File& wszFile, const juce::String& displayName);
    void resetToBuiltInSkin();
    void showMainPopupMenu (juce::Rectangle<int> anchorScreenRect);
    void showEqPresetsMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlAddMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlRemMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlSelMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlMiscMenu (juce::Rectangle<int> anchorScreenRect);
    void showPlListMenu (juce::Rectangle<int> anchorScreenRect);
    void launchAddAudioFilesDialog();
    void launchAddFolderDialog();
    void launchLoadPlaylistDialog();
    void launchSavePlaylistDialog();
    void launchOpenRadioUrlDialog();

    void setMarqueeStatus (const juce::String& text, double holdSec = 2.0);
    void handleSliderDrag (HitZone zone, DeckId deck, juce::Point<float> deckLocal);
    void ensurePlaylistSelectionVisible (int visibleRows);
    int  currentPlaylistVisibleRows() const noexcept;
    void updateCursorForHit (const ClusterHit& hit);
    void updateTimerCadence();
    void syncBackdropMode();

    void timerCallback() override;

    // Engine, magnetic layout & skin state
    y2k::winamp::WinampAudioEngine              engine_;
    y2k::winamp::WinampDockLayout               dockLayout_;
    std::shared_ptr<y2k::winamp::WinampSkin>    skin_;
    juce::String                                activeSkinPath_;
    std::unique_ptr<y2k::winamp::WinampSkinMuseumClient>  museumClient_;
    std::unique_ptr<y2k::winamp::WinampSkinBrowserWindow> skinBrowser_;
    y2k::winamp::WinampPlaylistLibrary          playlistLibrary_;
    std::unique_ptr<y2k::winamp::WinampMediaSourceClient> mediaSourceClient_;
    std::unique_ptr<y2k::winamp::WinampPlaylistHubWindow> playlistHub_;
    std::unique_ptr<juce::FileChooser>          fileChooser_;
    std::unique_ptr<juce::AlertWindow>          radioUrlDialog_;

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
    VisMode     visMode_          = VisMode::spectrum;
    ScalePreset scalePreset_      = ScalePreset::x125;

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
    juce::ComponentDragger floatingWindowDragger_;
    juce::Point<int>       dragStartMouseScreen_    { 0, 0 };
    juce::Point<int>       dragStartMouseInParent_  { 0, 0 };
    juce::Point<int>       sessionStartHostTopLeft_ { 0, 0 };
    juce::Rectangle<int>   sessionStartHostBounds_  {};
    bool                   sessionMutatedLayout_    = false;

    // Visualizer & marquee animation state
    std::array<float, 19> visBars_  {};
    std::array<float, 19> visPeaks_ {};
    std::array<float, 76> visScope_ {};
    float     marqueeScrollPx_     = 0.0f;
    double    lastTickSec_         = 0.0;
    juce::String transientMarquee_;
    double    transientMarqueeUntilSec_ = 0.0;

    int themeToken_        = -1;
    int chromaRevealToken_ = -1;
    int langToken_         = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampModule)
};
