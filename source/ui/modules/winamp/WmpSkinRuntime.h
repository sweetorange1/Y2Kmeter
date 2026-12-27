#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WmpSkin.h"
#include "source/ui/modules/winamp/WinampAudioEngine.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace y2k::winamp
{

// ============================================================================
// WmpSkinRuntime
//   Interactive, sandboxed runtime for Windows Media Player .wmz freeform skins.
//   - Executes embedded .js / JScript: expressions via JUCE 8's built-in QuickJS
//     (juce::JavascriptEngine) with a case-insensitive ES6 Proxy DOM bridge and
//     predefined WMP constants (osMediaOpen, psPlaying, etc.).
//   - Supports multi-view themes (e.g. Alienware Darkstar / Age of Mythology),
//     smooth moveTo() / alphaBlendTo() animations, mappingImage color-keyed
//     arbitrary-shape buttons, linear & custom positionImage arc sliders,
//     live spectrum/oscilloscope inside <EFFECTS>/<VIDEO>, embedded <PLAYLIST>,
//     and 10-band <EQUALIZERSETTINGS> bound directly to WinampAudioEngine.
// ============================================================================
class WmpSkinRuntime
{
public:
    struct Callbacks
    {
        std::function<void()> onRequestClose;
        std::function<void()> onRequestMinimize;
        std::function<void()> onRequestOpenPlaylistHub;
        std::function<void()> onBoundsChanged;
        std::function<void()> onNeedsRepaint;
        std::function<void()> onAudioStateMutated;
        std::function<void (const juce::String& url)> onExternalUrlBlocked;
    };

    WmpSkinRuntime (std::shared_ptr<WmpSkin> skin,
                    WinampAudioEngine& engine,
                    Callbacks callbacks);
    ~WmpSkinRuntime();

    bool isValid() const noexcept;
    const WmpSkin& getSkin() const noexcept { return *skin_; }

    // Logical unscaled bounding size of all currently visible open views
    juce::Point<int> getLogicalSize() const noexcept { return totalLogicalSize_; }

    // Advance animations, view timers, and WinampAudioEngine live bindings (call at ~30Hz)
    // Returns true if visuals or bounds changed.
    bool tick (double deltaSec);

    // Paint all visible open views & controls into g (scaled by renderScale)
    void paint (juce::Graphics& g,
                float renderScale,
                const std::array<float, 19>& visBars,
                const std::array<float, 19>& visPeaks,
                const std::array<juce::Colour, 16>& visRamp = {}, bool exclusive = false, float deckPhase = 0.f);

    // Pixel-accurate hit test against opaque skin pixels (false in transparent cutouts)
    bool hitTestPixel (juce::Point<int> localPx, float renderScale) const;

    // Does localPx land on an interactive control (button/slider/playlist) rather than draggable chassis?
    bool isInteractiveControlAt (juce::Point<int> localPx, float renderScale) const;

    // Mouse interaction (return true if consumed by a control; false means caller may drag the window)
    bool handleMouseMove (juce::Point<int> localPx, float renderScale);
    bool hasActiveAnimations() const noexcept;
    bool hasVisibleContinuousVisualizer() const noexcept;
    void handleMouseExit();
    bool handleMouseDown (juce::Point<int> localPx, float renderScale);
    bool handleMouseDrag (juce::Point<int> localPx, float renderScale);
    bool handleMouseUp   (juce::Point<int> localPx, float renderScale);
    bool handleMouseDoubleClick (juce::Point<int> localPx, float renderScale);
    bool handleMouseWheel (juce::Point<int> localPx, float renderScale, float wheelDeltaY);

    // Tooltip text for the element currently under localPx (empty if none)
    juce::String getTooltipAt (juce::Point<int> localPx, float renderScale) const;

    // Diagnostic / test inspection helpers
    int          getVisibleViewCount() const noexcept;
    juce::String getActiveViewId() const;
    bool         invokeScriptForTest (const juce::String& jsCode);
    juce::var    evaluateScriptForTest (const juce::String& jsExpr);
    const juce::String& getLastBlockedUrlForTest() const noexcept { return lastBlockedUrl_; }
    int                 getBlockedUrlCountForTest() const noexcept { return blockedUrlCount_; }
    juce::StringArray   getJsErrorsForTest() const;

private:
    std::array<juce::Colour, 16> effectsRamp_ {};
    bool exclusiveEffects_ = false;
    float deckPhase_ = 0.f;
    struct ElementInstance;
    struct ViewInstance;
    struct HitTarget;

    void initThemePreferences();
    ViewInstance* openViewById (const std::string& viewIdLower, bool replacePrimary);
    void closeViewById (const std::string& viewIdLower);
    void closeAllViews();
    const WmpXmlNode* findViewXmlById (const std::string& viewIdLower) const;

    void buildViewDom (ViewInstance& v, const WmpXmlNode& viewNode);
    int  buildElementRecursive (ViewInstance& v, const WmpXmlNode& xml, int parentIdx, int parentGroupIdx);
    void captureDesignGeometry (ViewInstance& v);
    void applyAlignmentLayout (ViewInstance& v);
    void setupViewJsEngine (ViewInstance& v);
    bool evaluateBindingsForView (ViewInstance& v, bool playerOnly);
    void layoutOpenViews();

    // Native JS bridge dispatchers (called via QuickJS native __wmp object)
    juce::var jsBridgeGet  (ViewInstance& v, const juce::String& handle, const juce::String& propLower);
    void      jsBridgeSet  (ViewInstance& v, const juce::String& handle, const juce::String& propLower, const juce::var& val);
    juce::var jsBridgeCall (ViewInstance& v, const juce::String& handle, const juce::String& methodLower, const juce::var& argsVar);

    void execElementScript (ViewInstance& v, int elemIdx, const juce::String& script);
    juce::var evalElementExpression (ViewInstance& v, int elemIdx, const juce::String& expr);
    bool isWmpActionAvailable (const juce::String& actionLower) const;
    void triggerBuiltinControlAction (ViewInstance& v, ElementInstance& el);
    void applySliderValue (ViewInstance& v, ElementInstance& el, double newVal, bool fromDragEnd);

    // Hit testing & coordinate transforms
    HitTarget findHitTarget (juce::Point<float> logicalPt, bool interactiveOnly) const;
    juce::Point<float> computeElementAbsPos (const ViewInstance& v, int elemIdx) const noexcept;
    juce::Rectangle<float> computeElementAbsRect (const ViewInstance& v, int elemIdx) const noexcept;
    bool isPointOpaqueInElement (const ViewInstance& v, const ElementInstance& el, juce::Point<float> localPt) const;
    bool shouldMaskTransparentViewEffects (const ViewInstance& v, int effElemIdx) const noexcept;
    bool isPointInViewGraphicSubviews (const ViewInstance& v, juce::Point<float> viewLocalPt) const;

    // Rendering & text measurement helpers
    juce::Image resolveElementFrame (const ElementInstance& el,
                                     const juce::String& imgName,
                                     const juce::String& transCol,
                                     const juce::String& clipImg = {},
                                     const juce::String& clipCol = {}) const;
    juce::Font makeElementTextFont (const ElementInstance& el, float sc) const;
    float measureElementTextWidth (const ElementInstance& el) const;
    bool isHiddenLocText (const ViewInstance& v, const ElementInstance& el) const noexcept;
    juce::Rectangle<float> computeEffectiveTextRect (const ViewInstance& v, const ElementInstance& el,
                                                     float absX, float absY) const;
    bool viewHasVisibleInteractiveControls (const ViewInstance& v) const noexcept;
    juce::String resolveDisplayTooltip (const juce::String& raw) const;

    void paintView (juce::Graphics& g, const ViewInstance& v, float sc,
                    const std::array<float, 19>& visBars,
                    const std::array<float, 19>& visPeaks) const;
    void paintElementTree (juce::Graphics& g, const ViewInstance& v, int elemIdx,
                           float parentAbsX, float parentAbsY, float parentAlpha, float sc,
                           const std::array<float, 19>& visBars,
                           const std::array<float, 19>& visPeaks,
                           bool paintWindowedPlaylistsPass) const;
    void paintEffectsCanvas (juce::Graphics& g, const ElementInstance& el, juce::Rectangle<float> dst,
                             float alpha,
                             const std::array<float, 19>& visBars,
                             const std::array<float, 19>& visPeaks) const;
    void paintEmbeddedPlaylist (juce::Graphics& g, const ElementInstance& el,
                                juce::Rectangle<float> dst, float sc) const;

    // Audio engine state tracking for firing WMP player events
    int  currentWmpPlayState() const noexcept;
    int  currentWmpOpenState() const noexcept;
    bool syncAudioEventsToViews();

    std::shared_ptr<WmpSkin> skin_;
    WinampAudioEngine&       engine_;
    Callbacks                callbacks_;

    std::unordered_map<std::string, juce::String> preferences_;
    std::vector<std::unique_ptr<ViewInstance>>    openViews_;
    std::vector<std::unique_ptr<ViewInstance>>    deferredDestroyViews_;
    std::string                                   primaryViewId_;
    juce::Point<int>                              totalLogicalSize_ { 275, 116 };
    int                                           jsCallDepth_          = 0;
    int                                           openViewDepth_        = 0;
    int                                           bridgeCallsThisExec_  = 0;
    int                                           openViewCallsThisExec_ = 0;

    // Extended WMP runtime properties (effects cycling, EQ extras, video settings)
    int          effectStyleIdx_     = 0;
    int          eqPresetIdx_        = 0;
    int          eqSpeakerSize_      = 1; // 0=Headphones, 1=Normal Speakers, 2=Large Speakers
    int          eqWowLevel_         = 0;
    int          eqTruBassLevel_     = 0;
    bool         eqCrossFade_        = false;
    int          eqCrossFadeWindow_  = 5000;
    bool         eqNormalization_    = false;
    int          videoZoom_          = 100;
    bool         videoStretchToFit_  = true;
    bool         videoShrinkToFit_   = true;
    int          videoBrightness_    = 0;
    int          videoContrast_      = 0;
    int          videoHue_           = 0;
    int          videoSaturation_    = 0;
    bool         showTitles_         = true;
    int          contrastMode_       = 0;
    bool         fullScreen_         = false;
    juce::String focusObjectId_;
    std::vector<juce::String> jsLoadErrors_;

    // External website launch blocker (never launches browser; notifies host only on direct user click)
    bool         inUserInteraction_ = false;
    juce::String lastBlockedUrl_;
    int          blockedUrlCount_   = 0;

    // Interaction state
    int    hoverViewIdx_   = -1;
    int    hoverElemIdx_   = -1;
    int    pressedViewIdx_ = -1;
    int    pressedElemIdx_ = -1;
    bool   draggingSlider_ = false;
    int    plScrollRow_    = 0;
    double marqueePhase_   = 0.0;
    int    tickCounter_    = 0;

    // Cached audio state to detect transitions & fire PlayState_onchange / OpenState_onchange / currentPlaylist_onChange
    int          lastPlayState_   = -1;
    int          lastOpenState_   = -1;
    int          lastTrackIndex_  = -2;
    int          lastTrackCount_  = -1;
    double       lastPosSec_      = -1.0;
    bool         muted_           = false;
    float        preMuteVolume_   = 0.85f;
    bool         reentrantLayout_ = false;
    bool         closing_         = false;

    // Persistent software scratch buffers (eliminates 30Hz multi-MB Image allocs in paintElementTree & paintEffectsCanvas)
    struct ClipBufScratchSlot
    {
        juce::Image img;
        uint32_t    lastUseSeq = 0;
        bool        inUse      = false;
    };
    mutable std::array<ClipBufScratchSlot, 8> clipBufPool_ {};
    mutable uint32_t                          clipBufUseSeq_ = 0;
    mutable juce::Image                       effectsOuterBufScratch_;
    mutable juce::Image                       effectsInnerBufScratch_;
    mutable std::vector<int>                  maskMxScratch_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WmpSkinRuntime)
};

} // namespace y2k::winamp
