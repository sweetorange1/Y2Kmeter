#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/analysis/BandSplit.h"
#include "source/analysis/OscilloscopeSync.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/HoldSlowMo.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/OscilloscopeGeom.h"

// ==========================================================
// WovenScopeModule -- Integrated Woven Oscilloscope + Waveform History
//
//   Left/Right unified canvas:
//     - History side: flicker-free integer-pixel aligned scrolling waveform
//                     (Bars: absolute column-group rigid lock + vertical energy gradient + tip cap;
//                      Solid: continuous seamless vertical-gradient envelope + luminous ridge contour)
//     - Scope side  : up to 3 stackable weave layers (Trail / Band / Cycle / Stereo)
//                     rendered as continuous mitered smooth ribbons with per-vertex
//                     amplitude energy coloring & luminous optical core filaments
//     - Seam zone   : Crisp / Smooth / LoomHead (spindle-tapered feathered scan beam)
//                     + direct mouse drag split
//     - Color maps  : Aligned with Spectrum / Spectrogram / Waveform studio palettes
//                     (Theme, MiniMeter, Magma, Inferno, Plasma, Ice, Viridis, Mono, Pitch)
//     - Render IR   : shared geometry drives both logical-FBO GL direct rendering and
//                     CPU fallback (ensuring parity on macOS transparent & hover preview)
// ==========================================================

class WovenScopeModule : public GlDirectModuleBase,
                         public AnalyserHub::FrameListener
{
public:
    enum class StylePreset
    {
        custom       = 0,
        silkRibbon   = 1,
        cyberLoom    = 2,
        dnaHelix     = 3,
        studioOled   = 4,
        thermalBraid = 5
    };

    enum class ColorMap
    {
        theme      = 0,
        miniMeter  = 1,
        magma      = 2,
        inferno    = 3,
        plasma     = 4,
        ice        = 5,
        viridis    = 6,
        mono       = 7,
        pitch      = 8,
        dualAccent = 9,
        heat       = 10,
        rainbow    = 11
    };

    enum class LayerMode
    {
        off    = 0,
        trail  = 1,
        band   = 2,
        cycle  = 3,
        stereo = 4
    };

    enum class SyncMode
    {
        flow  = 0,
        pitch = 1
    };

    enum class HistoryStyle
    {
        bars  = 0,
        solid = 1
    };

    enum class HistoryShape
    {
        symmetric    = 0,
        symmetricRms = 1,
        rawWave      = 2
    };

    enum class SeamStyle
    {
        crisp    = 0,
        smooth   = 1,
        loomHead = 2
    };

    struct WeaveLayerSlot
    {
        LayerMode mode    = LayerMode::off;
        float     scale   = 1.0f;  // Time window / cadence multiplier (0.40..2.20)
        float     opacity = 1.0f;  // Layer weight (0.10..1.00)
        bool      invertY = false; // Legacy per-layer mirror override
    };

    static constexpr int   kNumLayers              = 3;
    static constexpr int   kNumStylePresets        = 6; // custom + 5 curated presets
    static constexpr int   kNumColorMaps           = 12;
    static constexpr int   kPaletteLutSize         = 256;
    static constexpr int   kPitchLutSteps          = 64;
    static constexpr int   kPitchConfSteps         = 16;
    static constexpr int   kRawRingSize            = 16384; // ~341 ms @ 48 kHz
    static constexpr int   kRawRingMask            = kRawRingSize - 1;
    static constexpr int   kHistoryCapacity        = 4096;  // Covers ultrawide / 4K layouts
    static constexpr int   kPendingColCap          = 256;
    static constexpr int   kBarPitchPx             = 3;
    static constexpr int   kPitchTrailCapacity     = 12;
    static constexpr float kMinPixelsPerSecond     = 20.0f;
    static constexpr float kMaxPixelsPerSecond     = 600.0f;
    static constexpr float kDefaultPixelsPerSecond = 120.0f;

    explicit WovenScopeModule (AnalyserHub& hub);
    ~WovenScopeModule() override;

    // AnalyserHub frame callback (UI thread)
    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    // Mouse interaction: drag seam to adjust Split Ratio, double-click seam to reset 50%,
    // press-and-hold elsewhere on canvas to freeze synchronously (HoldSlowMo).
    void mouseMove        (const juce::MouseEvent& e) override;
    void mouseExit        (const juce::MouseEvent& e) override;
    void mouseDown        (const juce::MouseEvent& e) override;
    void mouseDrag        (const juce::MouseEvent& e) override;
    void mouseUp          (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void onToyInteractionEnabledChanged (bool enabled) override;
    bool toyAccepts (juce::Point<int> panelPos) const override;
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

    // Persistence & control drawer
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    // Lightweight state accessors
    StylePreset    getStylePreset()  const noexcept { return stylePreset; }
    ColorMap       getColorMap()     const noexcept { return colorMap; }
    HistoryStyle   getHistoryStyle() const noexcept { return historyStyle; }
    SeamStyle      getSeamStyle()    const noexcept { return seamStyle; }
    SyncMode       getSyncMode()     const noexcept { return syncMode; }
    bool           getWeaveSymmetry()const noexcept { return weaveSymmetry; }
    bool           isHoldActive()    const noexcept { return hold.active; }
    bool           isDraggingSeam()  const noexcept { return draggingSeam; }
    WeaveLayerSlot getLayerSlot (int idx) const noexcept
    {
        return (idx >= 0 && idx < kNumLayers) ? layers[(size_t) idx] : WeaveLayerSlot {};
    }
    bool usesStudioDarkCanvas() const noexcept
    {
        return colorMap != ColorMap::theme
            && colorMap != ColorMap::dualAccent
            && colorMap != ColorMap::pitch;
    }

    // Setters
    void applyStylePreset  (StylePreset preset, bool notify = true);
    void setColorMap       (ColorMap m);
    void setDarkHalo       (bool b);
    void setLayerMode      (int idx, LayerMode m);
    void setLayerScale     (int idx, float s);
    void setLayerOpacity   (int idx, float o);
    void setLayerInvert    (int idx, bool inv);
    void setWeaveSymmetry  (bool b);
    void setSyncMode       (SyncMode m);
    void setStrandCount    (int count);
    void setSmoothness     (float s);
    void setLineWidth      (float w);
    void setScopeHeight    (float h);
    void setScopeTimeMs    (float ms);
    void setGlowIntensity  (float g);
    void setHistoryStyle   (HistoryStyle s);
    void setHistoryShape   (HistoryShape s);
    void setPixelsPerSec   (float pxPerSec);
    void setSymmetric      (bool b);
    void setShowRms        (bool b);
    void setFloorDb        (float db);
    void setSeamStyle      (SeamStyle s);
    void setSplitRatio     (float r);
    void setMirror         (bool b);
    void setSeamWidth      (float px);
    void setLoomNeedleWidth(float px);
    void setSeamGlow       (bool b);
    void setEdgeFade       (bool b);
    void setShowGrid       (bool b);
    void setAutoGain       (bool b);
    void setGainDb         (float db);

protected:
    void processFrameSnapshot (const AnalyserHub::FrameSnapshot& frame);
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getCanvasBounds (getContentBounds()); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
   #endif
    struct HistoryColumn
    {
        float minVal    = 0.0f;
        float maxVal    = 0.0f;
        float rms       = 0.0f;
        float peakAbs   = 0.0f;
        float pitchNote = 60.0f;
        float pitchConf = 0.0f;
    };

    struct PitchTrailFrame
    {
        std::vector<float> mono;
        std::vector<float> left;
        std::vector<float> right;
        double             spanSamples = 0.0;
    };

    struct LayoutGeom
    {
        juce::Rectangle<int>   canvas;
        juce::Rectangle<float> inner, stage;
        juce::Rectangle<float> historyRect;
        juce::Rectangle<float> scopeRect;
        float                  splitX      = 0.0f;
        float                  midY        = 0.0f;
        float                  halfH       = 1.0f;
        float                  seamHalfW   = 0.0f;
        bool                   valid       = false;
    };

    struct HistoryBarIR
    {
        float        x = 0.0f;
        float        w = 1.0f;
        float        topY = 0.0f;
        float        botY = 0.0f;
        float        rmsTopY = 0.0f;
        float        rmsBotY = 0.0f;
        juce::Colour baseColour;
        juce::Colour peakColour;
        juce::Colour tipColour;
        juce::Colour coreColour;
        juce::Colour glowColour;
        float        alpha = 1.0f;
        float        energy = 0.0f;
        bool         hasRms = false;
    };

    struct SolidColIR
    {
        float        x = 0.0f;
        float        topY = 0.0f;
        float        botY = 0.0f;
        float        rmsTopY = 0.0f;
        float        rmsBotY = 0.0f;
        juce::Colour baseColour;
        juce::Colour peakColour;
        juce::Colour contourColour;
        juce::Colour coreColour;
        float        alpha = 0.0f;
        float        energy = 0.0f;
        bool         hasRms = false;
        bool         active = false;
    };

    struct StrandPointIR
    {
        float x = 0.0f;
        float y = 0.0f;
        float a = 1.0f;      // per-vertex alpha multiplier (edge fade + seam morph)
        float energy = 0.0f; // normalized instantaneous wave deflection (0..1)
    };

    struct StrandIR
    {
        std::vector<StrandPointIR> pts;
        std::vector<float>         filtered;
        std::uint64_t               filteredAt = 0;
        std::vector<float>         miterX;
        std::vector<float>         miterY;
        juce::Colour               lowColour;
        juce::Colour               highColour;
        juce::Colour               glowColour;
        juce::Colour               coreColour;
        float                      width     = 1.6f;
        float                      glowWidth = 4.0f;
        float                      alpha     = 1.0f;
        float                      coreAlpha = 0.0f;
        bool                       darkHalo  = false;
    };

    struct SeamBeamIR
    {
        float        x         = 0.0f;
        float        midY      = 0.0f;
        float        topY      = 0.0f;
        float        botY      = 0.0f;
        float        glowHalfW = 0.0f;
        float        coreHalfW = 0.0f;
        float        energy    = 0.0f;
        juce::Colour glowColour;
        juce::Colour coreColour;
        juce::Colour glintColour;
        bool         showGlow   = false;
        bool         showNeedle = false;
    };

    struct FrameColourCache
    {
        bool         darkCanvas = true;
        bool         studioDark = false;
        bool         dualAccent = false;
        juce::Colour contourCol;
        juce::Colour gridMajorCol;
        juce::Colour gridMinorCol;
        juce::Colour baseAccentCol;
        juce::Colour secondaryCol;
    };

    struct StrandPaletteSpec
    {
        juce::Colour lowCol;
        juce::Colour highCol;
        juce::Colour glowCol;
        juce::Colour coreCol;
        float        coreAlpha = 0.0f;
    };

    struct WovenRenderIR
    {
        LayoutGeom                 geom;
        std::vector<HistoryBarIR>  bars;
        std::vector<SolidColIR>    solidCols; // Ordered strictly left-to-right for continuous strip rendering
        std::vector<StrandIR>      strands;
        int                        activeStrands = 0;
        SeamBeamIR                 seam;
        float                      baselineAlpha = 0.0f;
        juce::Colour               baselineColour;
        juce::Colour               gridMajorColour;
        juce::Colour               gridMinorColour;
        juce::Colour               hintColour;
        juce::Colour               bgColour;
        float                      effectiveGlow = 0.0f;
        bool                       useDarkCanvas = false;
        bool                       transparentBg = false;
        bool                       greenScreenBg = false;
        bool                       showDarkHalo  = false;
    };

    juce::Rectangle<int> getCanvasBounds (juce::Rectangle<int> content) const;
    LayoutGeom           computeLayout   (juce::Rectangle<int> canvas) const;
    bool                 isOverSeam      (juce::Point<int> pos) const;
    bool                 anyBandLayerActive() const noexcept;
    bool                 anyStrandCountLayerActive() const noexcept;

    void updateSpectrumRetention();
    void ensureBandRingBuffers();
    void updateSamplesPerColumn();
    void resetAccumulator();
    void clearPendingColumns();
    void queueHistoryColumn (const HistoryColumn& col);
    int  drainPendingColumns (int maxColumns);
    int  columnBudgetForDt (float dtSec) const;
    void pushHistorySample (float l, float r, float step);

    float computeEffectiveGain() const noexcept;
    static float softShape (float v) noexcept;

    // Palette & colour resolution (aligned with Spectrum / Spectrogram / Waveform)
    std::uint64_t computeThemeColourKey() const noexcept;
    void          ensurePaletteLuts() const;
    juce::Colour  samplePalette (float t) const noexcept;
    juce::Colour  samplePitchPalette (float noteNumber, float confidence, float energy01) const noexcept;
    juce::Colour  resolveStudioBgColour() const noexcept;
    juce::Colour  resolveContourColour (bool darkCanvas) const noexcept;
    void          updateFrameColourCache (FrameColourCache& cache) const;
    void          resolveHistoryColours (const FrameColourCache& cache, float energy01,
                                         float pitchNote, float pitchConf,
                                         juce::Colour& outBase, juce::Colour& outPeak,
                                         juce::Colour& outContour, juce::Colour& outCore) const;
    StrandPaletteSpec resolveTrailStrandPalette (const FrameColourCache& cache, int layerIdx,
                                                 float ageNorm, bool isLead,
                                                 float pitchNote, float pitchConf) const;
    StrandPaletteSpec resolveBandStrandPalette  (const FrameColourCache& cache, int bandIdx,
                                                 float pitchNote, float pitchConf) const;
    StrandPaletteSpec resolveStereoStrandPalette(const FrameColourCache& cache, bool isRight,
                                                 bool isEcho, float pitchNote, float pitchConf) const;

    void extractRingSegment (const std::vector<float>& ring, double startAbs, double spanSamples,
                             int outCount, std::vector<float>& outBuf) const;
    void extractScopeSegment (double startAbs, double spanSamples,
                              int outCount, int channelMode,
                              std::vector<float>& outBuf) const;
    void applySmoothing (std::vector<float>& samples, float amount) const;
    void buildLayerStrands (int layerIdx, const LayoutGeom& geom, const FrameColourCache& colCache,
                            float effectiveGain, float energyScale,
                            float effGlow, WovenRenderIR& ir);
    void themeExclusiveChanged() override
    {
        for (auto& strand : renderIR_.strands) strand.filtered.clear();
        motionEnv_ = {};
        motionFast_ = {};
        motionSlow_ = {};
        motionHit_ = {};
        motionStereo_ = {};
        motionStereoWidth_ = 0.0f;
        motionActivity_ = 0.0f;
        poleLow_ = {};
        poleMid_ = {};
        markVisualDirtyAndRequestFrame();
    }
    void emitLoom (std::vector<float>&) const;
    std::array<float, 3> motionEnv_  {};
    std::array<float, 3> motionFast_ {};
    std::array<float, 3> motionSlow_ {};
    std::array<float, 3> motionHit_  {};
    std::array<float, 2> motionStereo_ {};
    float                motionStereoWidth_ = 0.0f;
    float                motionActivity_    = 0.0f;
    std::array<float, 2> poleLow_ {}, poleMid_ {};
    double motionTime_ = 0.0;
    float motionDt_ = 1.f / 60.f;
    void rebuildRenderIR (juce::Rectangle<int> canvas);

    enum class StrandPass { halo, glow, body, core };
    static void computeStrandMiters (StrandIR& strand);
    void emitStrandGl (std::vector<float>& verts, const StrandIR& strand,
                       StrandPass pass, const juce::Rectangle<float>& clipRect) const;
    void emitSolidHistoryGl (std::vector<float>& verts, const juce::Rectangle<float>& clipRect,
                             float effGlow) const;
    void emitSeamGl (std::vector<float>& verts, const SeamBeamIR& sm,
                     const juce::Rectangle<float>& clipRect, bool needlePass) const;
    void appendClampedQuad (std::vector<float>& verts,
                            float x0, float y0, float x1, float y1,
                            juce::Colour c, const juce::Rectangle<float>& clipRect) const;
    void markVisualDirtyAndRequestFrame();

    // ---- Hub & timing ----
    AnalyserHub&  hub;
    double        cachedSampleRate = 48000.0;
    bool          spectrumRetained = false;
    int           themeSubToken    = -1;

    // ---- Style parameters (serialized) ----
    StylePreset  stylePreset     = StylePreset::silkRibbon;
    ColorMap     colorMap        = ColorMap::theme;
    bool         darkHalo        = true;

    std::array<WeaveLayerSlot, kNumLayers> layers {{
        { LayerMode::trail, 1.00f, 1.00f, false },
        { LayerMode::trail, 1.28f, 0.58f, false },
        { LayerMode::off,   0.72f, 0.60f, false }
    }};
    bool         weaveSymmetry   = false; // Mirror alternate layer/strands vertically for helix braiding

    SyncMode     syncMode        = SyncMode::flow;
    int          strandCount     = 3;       // 2..6
    float        smoothness      = 0.62f;   // 0..1
    float        lineWidth       = 1.8f;    // 1.0..4.0 px
    float        scopeHeight     = 0.92f;   // 0.25..1.50 x vertical height relative to history
    float        scopeTimeMs     = 20.0f;   // 6.0..60.0 ms base horizontal time span
    float        glowIntensity   = 0.56f;   // 0..1 (also drives seam glow)

    HistoryStyle historyStyle    = HistoryStyle::solid;
    float        pixelsPerSecond = kDefaultPixelsPerSecond;
    bool         symmetric       = true;
    bool         showRms         = true;
    float        floorDb         = -72.0f;

    SeamStyle    seamStyle       = SeamStyle::smooth;
    float        splitRatio      = 0.50f;   // 0.20..0.80
    bool         mirror          = false;   // false: History Left / Scope Right
    float        seamWidth       = 40.0f;   // 12..72 px (Smooth mode)
    float        loomNeedleWidth = 2.0f;    // 0.5..8.0 px (Loom Head mode)
    bool         seamGlow        = true;
    bool         edgeFade        = true;
    bool         showGrid        = false;

    bool         autoGain        = false;   // Default OFF: keeps historical peaks rigid & accurate
    float        gainDb          = 0.0f;

    bool         applyingPreset_ = false;

    // ---- Precomputed Palette LUTs (rebuilt lazily on theme/colormap change) ----
    mutable std::array<juce::Colour, kPaletteLutSize> paletteLut_ {};
    mutable std::array<juce::Colour, kPaletteLutSize> lightContourLut_ {};
    mutable std::array<std::array<juce::Colour, kPitchConfSteps>, kPitchLutSteps> pitchLut_ {};
    mutable ColorMap      lutColorMap_  = ColorMap::theme;
    mutable std::uint64_t lutThemeKey_  = 0;
    mutable bool          lutValid_     = false;
    mutable bool          pitchLutDark_ = true;

    // ---- Signal state (UI thread only) ----
    // Use std::vector for 100KB+ ring buffers per docs/build-toolchain.md (section 6)
    std::vector<float> rawRingL;
    std::vector<float> rawRingR;
    std::uint64_t rawWriteTotal    = 0;
    std::uint64_t lastOscTotal     = 0;
    bool          oscTotalValid    = false;

    // Continuous streaming 3-band ring buffers (lazily allocated only when a Band layer is active)
    std::vector<float> bandLowRing_;
    std::vector<float> bandMidRing_;
    std::vector<float> bandHighRing_;
    std::uint64_t      bandWriteTotal_ = 0;

    // Sanitized per-frame scratch buffers for liveSync / bandSplitter
    std::vector<float> sanitizedL_;
    std::vector<float> sanitizedR_;

    // History columns ring buffer + burst-smoothing pending queue
    std::vector<HistoryColumn>               historyCols;
    int                                      historyWriteIdx  = 0;
    int                                      historyValidCols = 0;
    std::uint64_t                            totalHistoryCols_ = 0;
    std::array<HistoryColumn, kPendingColCap> pendingCols_;
    int                                      pendingHead_     = 0;
    int                                      pendingCount_    = 0;
    float                                    samplesPerColumn       = 400.0f;
    float                                    samplesUntilNextColumn = 400.0f;
    float                                    accMin   =  1.0f;
    float                                    accMax   = -1.0f;
    float                                    accSumSq =  0.0f;
    int                                      accCount =  0;

    float         currentPitchNote = 60.0f;
    float         currentPitchConf = 0.0f;

    // Auto gain + silence tracking + instantaneous seam envelope
    float         autoGainEnv      = 0.22f;
    float         instantEnv       = 0.0f;
    float         silenceTimerSec  = 0.0f;

    // Reusable analysis helpers (liveSync_ allocated lazily only when Pitch sync / Cycle layer active)
    y2k::osc::OscilloscopeSync& ensureLiveSync();
    std::unique_ptr<y2k::osc::OscilloscopeSync> liveSync_;
    y2k::bands::BandSplitter   bandSplitter;
    double                     splitterSampleRate = 0.0;
    std::vector<float>         bandLowL, bandLowR, bandMidL, bandMidR, bandHighL, bandHighR;

    // Pitch-mode trail history
    std::array<PitchTrailFrame, kPitchTrailCapacity> pitchTrailRing;
    int pitchTrailWriteIdx = 0;
    int pitchTrailCount    = 0;
    std::vector<float> syncBufL, syncBufR;
    std::vector<float> scratchWave;
    mutable std::vector<float> scratchSmoothTmp;
    mutable std::vector<float> ridgeHalfScratch_;
    std::uint64_t silentSamplesRun_ = 0;
    int  silentPitchTrailRun_ = 0;
    bool hadActiveHistoryCols_ = true;
    bool steadySilentSnapshotPublished_ = false;

    // ---- Interaction ----
    HoldSlowMo hold;
    bool       draggingSeam = false;
    bool       hoveringSeam = false;

    // ---- Shared Render IR ----
    WovenRenderIR renderIR_;
    bool          irDirty_ = true;
    std::uint64_t renderIRGen_ = 0;

    // Cached full GL vertex snapshot when settled in steady-state digital silence
    std::vector<float>   glSilentCachedVerts_;
    std::uint64_t        glSilentCachedIrGen_  = 0;
    juce::Rectangle<int> glSilentCachedCanvas_;
    juce::uint32         glSilentCachedAppGen_ = 0;
    uint8_t              glSilentCachedFlags_  = 0xFFu;

    // Static GL background + dotted grid vertex prefix cache (avoids rebuilding 57,600 dot quads/frame at 2560x1440)
    std::vector<float>   glStaticBgVerts_;
    juce::Rectangle<int> glStaticBgCanvas_;
    float                glStaticBgSplitX_    = -1.0f;
    juce::uint32         glStaticBgAppGen_    = 0;
    juce::uint32         glStaticBgCol_       = 0;
    juce::uint32         glStaticGridMajCol_  = 0;
    juce::uint32         glStaticGridMinCol_  = 0;
    juce::uint32         glStaticBaseCol_     = 0;
    float                glStaticBaseAlpha_   = -1.0f;
    uint8_t              glStaticFlags_       = 0xFFu;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WovenScopeModule)
};
