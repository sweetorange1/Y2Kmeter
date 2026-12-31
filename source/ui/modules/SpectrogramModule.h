#pragma once

#include <JuceHeader.h>
#include <array>
#include <vector>
#include "source/ui/GlDirectModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/HoldSlowMo.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/MultiResSpectrogramEngine.h"

// ==========================================================
// SpectrogramModule —— 高可调实时频谱瀑布图（v3.5 视觉重构版）
//
//   核心特性：
//     * 订阅 AnalyserHub::Kind::Spectrum（复用 SpectrumModule 同一路 FFT 快照），
//       后端音频线程零新增计算。
//     * gridData 存原始 dB，使得调色盘 / 底噪门限（Floor）/ 峰值上限（Ceiling）/
//       对比度（Contrast）/ 高频倾斜（Tilt）都能**实时重绘整屏历史**（含冻结态）。
//     * 3 档清晰度：Classic（平滑原谱）/ Sharp（频率重分配叠加经典底衬）/
//       Sharper（纯频率重分配粒子束，低频 bassline 完全收束）+ 可调时间平滑（Time smooth）。
//     * 8 套色谱（增强多段 Theme / Heat / Grey / Ice / Magma / Inferno / Plasma / Viridis）、
//       平滑插值（GL_LINEAR）与像素块粒度（1..4 px）自由切换，兼顾专业高清与 Y2K 像素风。
//     * 4 档频率视野（Full / Music / Vocal / Bass）+ 可开关参考网格与刻度标签；
//       悬停即显示频率 + 相对时间 + 音名，按住画布冻结画面。
// ==========================================================

class SpectrogramModule : public GlDirectModuleBase,
                          public AnalyserHub::FrameListener
{
public:
    explicit SpectrogramModule (AnalyserHub& hub);
    ~SpectrogramModule() override;

    // AnalyserHub::FrameListener
    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    // 鼠标悬停标尺：仪表区域内十字线 + 频率 / 时间 / 音名读数
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    // ---- 按住冻结：按住画布左键 → 停止推进新列（画面完全静止），松手继续滚动 ----
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    bool isHoldActive() const noexcept { return hold.active; }

    // 像素块粒度（1 = 精细高清，2..4 = 复古像素块）
    void  setCellPx (int px);
    int   getCellPx() const noexcept { return cellPx; }

    // ---- 显示模式（Classic / Sharp / Sharper）----
    enum class DisplayMode : int { Classic = 0, Sharp = 1, Sharper = 2 };
    void        setDisplayMode (DisplayMode m);
    DisplayMode getDisplayMode() const noexcept { return displayMode; }

    // ---- 等高线地形渲染模式（默认 Off：原有存档 100% 保持原貌）----
    enum class ContourMode : int
    {
        Off          = 0,
        TopoDither   = 1, // 网点地形：半调点阵 + 4x4 Bayer 有序抖动 + 双阶等高线 + 瞬态峰顶高亮
        ContourLines = 2, // 纯等高线：纯净底色/透明底 + 锐利声学等高线环
        Terraced     = 3, // 阶梯色带：零渐变海报化色阶平台 + 等高线描边
        PaperTerraces = 4,
        NeonCoil      = 5,
        MercuryRelief = 6,
        ZebraExposure = 7
    };
    void        setContourMode (ContourMode m);
    ContourMode getContourMode() const noexcept { return contourMode; }

    // ---- 声道视图（默认 Mono；L/R Mirror 默认低频居中，反序后高频居中）----
    enum class ChannelView : int
    {
        Mono     = 0,
        LrMirror = 1,
        LrSplit  = 2
    };
    void        setChannelView (ChannelView v);
    ChannelView getChannelView() const noexcept { return channelView; }

    // ---- 分辨率模式（Multi-Res 5 频段 / Multi-Res HQ 16K 低频 / 1K..8K 单窗瀑布图预设）----
    using ResolutionMode = y2k::spectrogram::ResolutionMode;
    void           setResolutionMode (ResolutionMode m);
    ResolutionMode getResolutionMode() const noexcept { return resolutionMode; }

    // 滚动方向：Left（默认）新数据从右侧进入；Up/Down 时间纵向、频率横向
    enum class Direction : int { Left = 0, Right = 1, Up = 2, Down = 3 };

    // 颜色色谱（0..7 保持旧存档索引兼容；8..9 为新增统一色谱）
    enum class ColourScheme : int
    {
        Theme      = 0,
        Heat       = 1,
        Grey       = 2,
        Ice        = 3,
        Magma      = 4,
        Inferno    = 5,
        Plasma     = 6,
        Viridis    = 7,
        DualAccent = 8,
        MiniMeter  = 9,
        Rainbow    = 10
    };

    // 频率视野预设：全频 / 音乐主频 / 人声 / 低频重低音
    enum class FreqRange : int
    {
        Full  = 0,   // 20 Hz - 20 kHz
        Music = 1,   // 30 Hz - 12 kHz
        Vocal = 2,   // 80 Hz - 8 kHz
        Bass  = 3    // 20 Hz - 1 kHz
    };

    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    // ---- 控制面板参数 ----
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    void setDirection     (Direction d);
    void setColourScheme  (ColourScheme c);
    void setFftScale      (y2k::fscale::Scale s);
    void setScrollSpeed   (float pxPerSec);
    void setFloorDb       (float db);
    void setCeilDb        (float db);
    void setContrast      (float g);
    void setSlopeDbPerOct (float dbPerOct);
    void setTimeSmooth    (float pct0To80);
    void setSmoothPixels  (bool on);
    void setFreqRange     (FreqRange r);
    void setShowGrid      (bool on);
    void setShowLabels    (bool on);
    void setContourLevels (int levels);
    int  getContourLevels() const noexcept { return contourLevels; }
    void setTimeWarp      (float pct0To100);
    float getTimeWarp() const noexcept { return timeWarpPct; }
    void setShowBeatGrid  (bool on);
    bool isShowBeatGrid() const noexcept { return showBeatGrid; }

    // ---- Toybox ----
    juce::Rectangle<int> getToyCanvasBounds() const { return getCanvasBounds (getContentBounds()); }
    float getToyScrollPxPerSec() const { return pixelsPerSecond; }
    juce::Point<float> getLiveWaterfallDisplacementPx() const noexcept
    {
        return { static_cast<float> (waterfallDispPx_.x),
                 static_cast<float> (waterfallDispPx_.y) };
    }
    double getWaterfallColsScrolled() const noexcept { return waterfallColsScrolled_; }
#if defined(Y2K_PETJAM_INTEGRATED)
    Direction petJamDirection() const noexcept { return direction; }
    // Message-thread sampling of the displayed ring. Age zero = newest.
    float petJamLevel (float age, float row) const noexcept
    {
        if (rows < 1 || cols < 1 || gridData.size() != (size_t) rows * (size_t) cols)
            return 0.f;
        const float lag = warpAgeFromNewestU (1.f - age);
        const int c = (writeCol + cols - 1 - juce::roundToInt (lag * (cols - 1))) % cols;
        const int r = displayRow (juce::roundToInt (juce::jlimit (0.f, 1.f, row) * (rows - 1)));
        return sampleRingElevation (r, c);
    }
#endif
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;
    void onToyInteractionEnabledChanged (bool enabled) override;

protected:
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    void resized() override;

    // ---- GlDirectModuleBase 钩子（纹理通道）----
    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getCanvasBounds (getContentBounds()); }

private:
    static constexpr float kSilenceDb = -144.0f;

    juce::Rectangle<int> getCanvasBounds (juce::Rectangle<int> content) const;

    float activeMinFreqHz() const noexcept;
    float activeMaxFreqHz() const noexcept;

    void ensureGrid (int canvasW, int canvasH);
    void pushTopDownColumn (const std::vector<float>& topDownDb,
                            juce::uint8 transient255 = 0,
                            juce::uint8 beatMeta = 0);
    void writeLatestColumnToImage();
    void ensureImage();
    void redrawFullImage();
    void ensureWarpedImage();

    // 重建 256 级调色 LUT（含 Contrast 幂曲线、等高线/网点调色表与绿幕抠像）及每行频率倾斜补偿表
    void rebuildPaletteLut();
    void rebuildRowTiltLut();
    void invalidateRingTexture() noexcept;
    void invalidateVisualGrading (bool paletteDirty = true, bool tiltDirty = true);   // 调色/量程/倾斜改变：保留历史，按需重绘整屏
    void syncBeatAnalysisSubscription() noexcept;

    bool  isTimeWarped() const noexcept { return timeWarpPct > 0.05f; }
    static bool isCellMatrixWaterfallStyle (int style) noexcept;
    bool  usesScreenAnchoredGrid() const noexcept;
    void themeExclusiveChanged() override;
    int waterfallStyle_ = -1;
    bool  usesTerrain() const noexcept { return contourMode != ContourMode::Off; }
    bool  usesCustomCellShading() const noexcept { return waterfallStyle_ >= 0 || usesTerrain() || showBeatGrid; }

    struct CellShadeContext
    {
        float       hDither       = 0.0f;
        juce::uint8 trDither      = 0;
        float       hStyle        = 0.0f;
        float       dHdtStyle     = 0.0f;
        float       dHdfStyle     = 0.0f;
        juce::uint8 trStyle       = 0;
        float       lagCompress   = 1.0f;
        bool        hasDitherCell = false;
        bool        hasStyleCell  = false;
    };

    juce::uint32 shadeWaterfall (float h, float dHdt, float dHdf, int x, int y,
                                 juce::uint8 transient,
                                 const CellShadeContext& ctx) const noexcept;
    void  drawThemeExclusiveOverlay (juce::Graphics& g, juce::Rectangle<int> plot) const;
    bool  effectiveTexLinear() const noexcept;
    float warpAgeFromNewestU (float u01) const noexcept;
    double rowToFreqUnit (int r) const noexcept;
    int   displayRow (int r) const noexcept;
    int   freqNeighborRow (int r) const noexcept;
    int   freqOppositeRow (int r) const noexcept;
    void  rowChannelBand (int r, int& outBandLo, int& outBandHi) const noexcept;
    float rawDbToElevation (float rawDb, int r) const noexcept;
    float sampleRingElevation (int r, int c) const noexcept;
    float sampleRingElevation2D (int r, int c, int oldestCol, int newestCol) const noexcept;
    juce::uint32 shadeSpectrogramCell (int r,
                                       float h,
                                       float dHdtScreen,
                                       float dHdtAcoustic,
                                       float dHdf,
                                       int ditherX,
                                       int ditherY,
                                       juce::uint8 transient255,
                                       juce::uint8 beatMeta,
                                       const CellShadeContext& ctx) const noexcept;
    juce::uint32 ringCellToArgb (int r, int c) const noexcept;

    struct WarpTap
    {
        int   weightOffset = 0;
        int   weightCount  = 0;
        int   startLag     = 0;
        float centerLag    = 0.0f;
        float lagWidth     = 1.0f;
        int   beatLo       = 0;
        int   beatHi       = -1;
    };
    void ensureWarpTable() const;
    void buildWarpedGridPixels (std::vector<juce::uint32>& out,
                                int& outW,
                                int& outH,
                                bool transposedHorizontal) const;

    juce::Colour intensityToColour (float t) const noexcept;
    inline juce::uint32 dbRowToArgb (float rawDb, int r) const noexcept
    {
        const float tilt = (r >= 0 && r < (int) rowTiltDb_.size()) ? rowTiltDb_[(size_t) r] : 0.0f;
        const float t = juce::jlimit (0.0f, 1.0f, (rawDb + tilt - floorDb) * invDbSpan_);
        const int idx = juce::jlimit (0, 255, (int) (t * 255.0f + 0.5f));
        return paletteLut_[(size_t) idx];
    }

    bool isDarkPalette() const noexcept;

    void drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void drawAxisLabels (juce::Graphics& g, juce::Rectangle<int> canvas) const;

    inline float at (int r, int c) const noexcept
    {
        return gridData[(size_t) (r * cols + c)];
    }
    inline void set (int r, int c, float v) noexcept
    {
        gridData[(size_t) (r * cols + c)] = v;
    }

    void buildUnrolledTexture (std::vector<juce::uint32>& out, int& outW, int& outH) const;
    void hoverToFreqAndAge (juce::Rectangle<int> canvas, juce::Point<int> p,
                            float& freqHz, float& secondsAgo, char* outChannelTag = nullptr) const;

    void refreshSpectrogramColours();
    bool syncAppearanceIfChanged();
    void drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas);

    // ---- 成员 ----
    AnalyserHub& hub;

    int cellPx = 1;
    int rows   = 0;
    int cols   = 0;

    // 行×列 原始 dB 历史网格（r=0 顶=高频，r=rows-1 底=低频），无信号初始化为 kSilenceDb
    std::vector<float> gridData;
    int writeCol = 0;

    juce::Image imageBuf;
    bool imageBufDirty_ = true;
    juce::Image warpedImageBuf_;
    bool warpedImageDirty_ = true;
    int lastCanvasW = 0;
    int lastCanvasH = 0;
    bool lastGridWarped_ = false;

    // 每帧复用工作缓冲（零堆分配）
    juce::Array<float> rowMagBuf;
    juce::Array<float> classicMagBuf;
    std::vector<float> sharpBlendBuf;
    juce::Array<float> rowMagBufR_;
    juce::Array<float> classicMagBufR_;
    std::vector<float> sharpBlendBufR_;
    std::vector<float> contourWorkMag_;
    std::vector<float> colDbBuf;
    std::vector<float> smoothColDb;     // Time smooth 状态（按 r = 0..rows-1 顶到底对齐）
    std::vector<float> monoSnapBuf_;    // 连续单声道历史快照缓冲（32768 样本复用）
    std::vector<float> stereoSnapL_;    // 连续左声道历史快照缓冲（仅 L/R 视图按需分配）
    std::vector<float> stereoSnapR_;    // 连续右声道历史快照缓冲（仅 L/R 视图按需分配）
    std::vector<float> sharedRawRe_;    // 从 AnalyserHub 共享缓存借用的主窗实数 FFT Re
    std::vector<float> sharedRawIm_;    // 从 AnalyserHub 共享缓存借用的主窗实数 FFT Im
    juce::uint64       lastMonoTotal_ = 0;
    y2k::spectrogram::MultiResSpectrogramEngine multiResEngine_;
    y2k::spectrogram::ScrollPacer               scrollPacer_;

    // 每列同步元数据（瞬态冲击强度 0..255、节拍/小节脉冲标记 0/1/2、单调列序号防环形网点跳相）
    std::vector<juce::uint8>  colTransient_;
    std::vector<juce::uint8>  colBeatMeta_;
    std::vector<juce::uint32> colSerial_;
    juce::uint32              nextColSerial_ = 0;

    // 节拍同步追踪器（仅 showBeatGrid 开启时订阅 MusicAnalysis，结合低频瞬态锁相）
    bool   beatHubRetained_  = false;
    float  prevBassMeanDb_   = kSilenceDb;
    float  prevFullMeanDb_   = kSilenceDb;
    double beatPhaseSec_     = 0.0;
    double sinceLastBeatSec_ = 10.0;
    int    beatCounter_      = 0;

    // 256 级 ARGB 查表 + 1024 级幂次高程查表 + 等高线/网点调色表 + 每行高频倾斜补偿（dB）
    std::array<juce::uint32, 256> paletteLut_ {};
    std::array<juce::uint32, 256> waterfallLut_ {}; // rawDbToElevation already applied gamma
    std::array<juce::uint32, 256> waterfallAltLut_ {}; // secondary theme exclusive ramp (caustics/bleed/iridescence)
    std::array<float, 1024>       gammaLut_ {};
    juce::uint32                  topoBgArgb_         = 0xff000000u;
    juce::uint32                  contourLoArgb_      = 0xffffffffu;
    juce::uint32                  contourHiArgb_      = 0xffffffffu;
    juce::uint32                  transientCrestArgb_ = 0xffffffffu;
    juce::uint32                  beatLineArgb_       = 0xffffffffu;
    juce::uint32                  barLineArgb_        = 0xffffffffu;
    juce::uint32                  exBgArgb_           = 0xff000000u;
    juce::uint32                  exGridArgb_         = 0xff202020u;
    juce::uint32                  exMidArgb_          = 0xff808080u;
    juce::uint32                  exHiArgb_           = 0xffffffffu;
    juce::uint32                  exAccentArgb_       = 0xffff4080u;
    juce::uint32                  exShadowArgb_       = 0xff000000u;
    bool                          exDarkCanvas_       = true;
    bool                          exChromaKey_        = false;
    std::array<juce::uint32, 9>   terraceFillArgb_ {};
    std::array<juce::uint32, 9>   terraceBaseArgb_ {};
    std::array<juce::uint32, 9>   contourTintArgb_ {};
    std::vector<float>            rowTiltDb_;
    double                        tiltSampleRate_ = 0.0;
    float                         invDbSpan_ = 1.0f / 76.0f;

    // 时间拉伸（Time Warp）预计算采样表与展开帧工作缓冲
    mutable std::vector<WarpTap>      warpTable_;
    mutable std::vector<float>        warpWeights_;
    mutable int                       warpTableCols_ = 0;
    mutable float                     warpTablePct_  = -1.0f;
    mutable std::vector<float>        warpedRowElevScratch_;
    mutable std::vector<float>        warpedRowLagScratch_;
    mutable std::vector<float>        warpedRawElev_;
    mutable std::vector<float>        warpedSmoothElev_;
    mutable std::vector<juce::uint8>  warpedTransient_;
    mutable std::vector<juce::uint8>  warpedBeatMeta_;
    mutable std::vector<double>       elevSat_;
    mutable std::vector<int>          trPrefix_;

    // GL 增量纹理像素缓存（Left/Right 列主序环形纹理 + texRowPatches；Up/Down 展开缓存共用）
    std::vector<juce::uint32> texPixelsCache_;
    bool         texCacheValid_      = false;
    int          lastBuiltWriteCol_  = -1;
    int          texCacheW_          = 0;
    int          texCacheH_          = 0;
    Direction    lastBuiltDir_       = Direction::Left;
    juce::uint64 ringSeq_            = 1;     // 单调纹理代次（每写入一列 +1，全量刷新时步进 cols+2；永不为 0）
    bool         lastUploadedLinear_ = true;  // 最近一次触发上传时的 smoothPixels 状态

    // 滚动速度（由 VBlank 同步的 frame.dtSec + ScrollPacer 锁帧推进）
    float               pixelsPerSecond        = 60.0f;
    double              waterfallColsScrolled_ = 0.0;
    juce::Point<double> waterfallDispPx_       { 0.0, 0.0 };

    // ---- 用户可调参数 ----
    Direction          direction      = Direction::Left;
    bool               reverseFreq    = false;
    ColourScheme       colourScheme   = ColourScheme::Theme;
    DisplayMode        displayMode    = DisplayMode::Sharp;
    ResolutionMode     resolutionMode = ResolutionMode::multiRes;
    y2k::fscale::Scale fftScale       = y2k::fscale::Scale::log;
    FreqRange          freqRange      = FreqRange::Full;

    float floorDb       = -84.0f;   // 底噪门限（-110 .. -30 dB）
    float ceilDb        =  -8.0f;   // 峰值上限（-36 .. 0 dB）
    float contrastGamma =   1.15f;  // 对比度幂曲线（0.40 .. 2.50）
    float slopeDbPerOct =   3.0f;   // 高频倾斜补偿（0.0 .. 9.0 dB/oct，1 kHz 为支点）
    float  timeSmoothPct =  15.0f;   // 时间平滑（0 .. 80 %）
    bool   smoothPixels  =  true;    // GL_LINEAR / 中等采样平滑
    bool   showGrid      =  true;    // 细频率参考线
    bool   showLabels    =  true;    // 刻度标签与 older/newer 提示

    // 新增可选效果参数（默认全部关闭/单声道，保证既有存档外观 100% 零改动）
    ContourMode contourMode   = ContourMode::Off;
    int         contourLevels = 3;      // 等高线阶数（2 .. 8）
    ChannelView channelView   = ChannelView::Mono;
    float       timeWarpPct   = 0.0f;   // 指数近端时间拉伸（0 .. 100 %）
    bool        showBeatGrid  = false;  // 同步滚动节拍/小节脉冲线

    bool isVertical() const noexcept { return direction == Direction::Up || direction == Direction::Down; }

    int themeSubToken = -1;
    juce::uint32 lastAppearanceGen_ = 0;
    juce::uint32 lastFontGen_       = 0;
    juce::Colour spectrogramBaseColour_;
    juce::Colour spectrogramAccentColour_;

    // 鼠标悬停标尺
    juce::Point<int> hoverPos;
    bool             hoverActive = false;

    // 按住冻结
    HoldSlowMo hold;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramModule)
};
