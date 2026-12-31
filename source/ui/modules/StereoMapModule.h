#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include <vector>
#include "source/ui/GlDirectModule.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/FreqScale.h"

// ==========================================================
// StereoMapModule
//   Compare L/R spectrum and map per-frequency stereo position:
//   * top   = left channel stronger
//   * center= balanced
//   * bottom= right channel stronger
//
//   v2.9.x 新增第二个显示模式（顶部按钮切换）：
//   * PAN  ：纵轴 ±1 声像位置（上面描述的语义）
//   * MONO ：单声道保留量（**上下颠倒**）：顶边 = 100%（没有抵消），
//            底边 = 50%（抵消达到满幅标定 kCancelFullScale）。
//            曲线 / 填充从顶部基线向下生长 —— 抵消越严重，图形越低。
//            数据取 Hub 的 mid 路（L+R）/2 频谱与 L/R 两路做比值。
//   工具条右侧有一行随模式切换的说明文字（PAN：上=左 / 下=右；
//   MONO：上=干净 / 下=单声道相位损失）。
// ==========================================================
class StereoMapModule : public GlDirectModuleBase,
                        public AnalyserHub::FrameListener
{
public:
    // ---- 显示模式 ----
    enum class Mode
    {
        pan = 0,      // 逐频段 L/R 声像（上 L / 中 C / 下 R）
        cancel = 1    // 逐频段 mono 兼容度（上 = 干净 / 下 = 严重抵消）
    };

    enum class VisualStyle
    {
        curve = 0,    // 默认曲线（PAN 与 MONO 均为干净折线 + 节点，无面积填充）
        fill  = 1,    // 饱满带状填充（从基线到曲线的半透明带状填充 + 轮廓线）
        bars  = 2     // 分频段竖柱
    };

    enum class FreqRange
    {
        full  = 0,
        music = 1,
        vocal = 2,
        bass  = 3
    };

    enum class FftMode : int
    {
        multiRes  = 0, // 相位匹配多频段（低频单声道相位高精度 + 高频敏捷声像追踪）
        fastPan1k = 1, // 1024：极速自动声像/乒乓延迟追踪
        studio2k  = 2, // 2048：经典工作室声像与单声道兼容窗
        subMono8k = 3  // 8192：超低频单声道抵消与重叠乐器精细隔离
    };

    explicit StereoMapModule (AnalyserHub& hub);
    ~StereoMapModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void setMode (Mode m);
    Mode getMode() const noexcept { return mode; }
    bool isBulletTimeActive() const noexcept { return bulletTimeActive; }

    // 模式 + FFT scale 写入布局存档（mode: "pan" / "cancel"；fftScale: 0 Log / 1 Mel / 2 Linear）
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    // ---- 控制面板（v3.1）：原顶部 PAN/MONO 按钮 + FFT scale ----
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;
    void setFftScale    (y2k::fscale::Scale s);
    void setFftMode     (FftMode m);
    FftMode getFftMode() const noexcept { return fftMode; }
    AnalyserHub::FftSpec activeFftSpec() const noexcept;
    void setVisualStyle (VisualStyle s);
    void setFreqRange   (FreqRange r);
    void setSmoothing   (float mult);
    void setPeakHold    (bool on);
    void setCancelScalePct (float pct);
    void setShowGrid    (bool on);
    void setShowLabels  (bool on);
    void setColorMode   (y2k::palette::PaletteId mode);

    // 鼠标悬停标尺：绘图区内十字线 + 频率/纵轴坐标读数
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;   // 按住拖动时读数也要跟随鼠标
    void mouseExit (const juce::MouseEvent& e) override;

    // ---- 按住子弹时间（与 Spectrum 一致）：只拖慢回落沿 ----
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;

    // ---- Toybox：点击绘图区 → 该频段的声像 / 抵消读数气泡 ----
    //   ToyHit / ToyContext 由 ModuleWorkspace.h 前向声明，实现文件引入 ToyKit.h。
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;
    void onToyInteractionEnabledChanged (bool enabled) override;

protected:
    void layoutContent (juce::Rectangle<int> contentBounds) override;

    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    // 绿幕：保留立体声频谱图画布（曲线 / 带状填充 / 竖柱），凹槽 / 网格 / 标签不画
    juce::Rectangle<int> getChromaKeyCanvas() override { return canvasBounds(); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
   #endif
    friend struct StereoMapRenderTest;
    void setPlotOrientation (int direction, bool reverse);
    void computeStereoMap (float dtSec);
    void drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void drawCurve (juce::Graphics& g, juce::Rectangle<int> plot) const;
    bool prepareLiveTrace (juce::Rectangle<int> plot) const;

    // 悬停标尺 / 点击读数
    void drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas);
    juce::String makeCoordReadout (juce::Point<int> pos, juce::Rectangle<int> plot) const;
    juce::String makeDataReadout (float x, juce::Rectangle<int> plot) const;
    int  bandIndexForX (float x, juce::Rectangle<int> plot) const;

    // 频率轴（按 fftScale 与 freqRange）
    float activeMinFreqHz() const noexcept;
    float activeMaxFreqHz() const noexcept;
    float freqAt (float norm01) const noexcept;
    float normFromFreq (float freqHz) const noexcept;
    void gridFreqs (std::vector<float>& lines, std::vector<float>& labels) const;
    static float xForNorm (float norm01, juce::Rectangle<int> plot) noexcept;
    static float normForX (float x, juce::Rectangle<int> plot) noexcept;
    static float panForY (float y, juce::Rectangle<int> plot) noexcept;
    float compatForY (float y, juce::Rectangle<int> plot) const noexcept;
    float cancelToDisplay (float cancel) const noexcept;
    static juce::String formatPan (float pan);
    static juce::String formatPercent (float v);

    // v3.1：顶部工具条取消，画布 = 整个内容区（留 2px 边距）
    static juce::Rectangle<int> canvasFromContent (juce::Rectangle<int> contentBounds) noexcept;
    juce::Rectangle<int> canvasBounds() const;
    juce::Rectangle<int> getPlotBounds (juce::Rectangle<int> canvas) const;

    AnalyserHub& hub;

    juce::Array<float> magsL;
    juce::Array<float> magsR;
    juce::Array<float> magsM;          // mid = (L+R)/2 路（mono 抵消用）

    std::vector<float> panByBand;
    std::vector<float> strengthByBand;
    std::vector<float> levelDbByBand;  // 平滑后的原始电平（dBFS），仅用于读数
    std::vector<float> cancelByBand;   // 0 = mono 兼容 / 1 = 完全抵消（真实值，绘制时再放大）
    std::vector<float> peakPanByBand;     // 峰值保持声像包络（按绝对偏移保持）
    std::vector<float> peakCancelByBand;  // 峰值保持最大抵消量

    Mode mode = Mode::pan;
    FftMode fftMode = FftMode::multiRes;
    y2k::fscale::Scale fftScale = y2k::fscale::Scale::log;   // 构造默认 = 旧外观
    VisualStyle visualStyle = VisualStyle::curve;
    FreqRange   freqRange   = FreqRange::full;
    int   displayDirection  = 0;       // Direction of L (Pan) or 100% (Mono check)
    bool  reverseFrequency  = false;
    float smoothingScale    = 1.0f;    // 响应速度倍率（0.2..3.0）
    bool  peakHoldEnabled   = false;   // 峰值保持包络线
    float cancelFullScale   = 0.50f;   // MONO 满幅标定（0.20..1.00，默认 50%）
    bool  showGrid          = true;
    bool  showLabels        = true;
    y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme;

    // 鼠标悬停态（标尺）
    juce::Point<int> hoverPos;
    bool             hoverActive = false;

    // 按住子弹时间：只把下降沿（回落）的时间拉长 kBulletTimeSlowdown 倍，
    //   上升沿保持实时（与 SpectrumModule 的语义一致）
    bool bulletTimeActive = false;
    static constexpr float kBulletTimeSlowdown = 50.0f;

    int cachedBandCount = 0;
    int themeSubToken   = -1;
    bool settledSilent_ = false;

    // Persistent per-frame scratch buffers (0 heap allocations in computeStereoMap / buildGlSnapshot)
    std::vector<float> targetPanScratch_;
    std::vector<float> targetStrengthScratch_;
    std::vector<float> targetLevelDbScratch_;
    std::vector<float> targetCancelScratch_;
    std::vector<float> smoothPanScratch_;
    std::vector<float> smoothCancelScratch_;
    mutable std::vector<float> gridLinesScratch_;
    mutable std::vector<float> gridLabelsScratch_;
    std::vector<juce::Point<float>> pkPtsScratch_;
    mutable std::vector<juce::Point<float>> livePoints_;
    mutable std::vector<juce::Colour> liveColours_, liveFill_;
    mutable juce::ColourGradient liveGradient_;
    std::vector<float>              toyCurveScratch_;

    // Precomputed static per-band frequency/visibility/gate coefficients
    struct BandStaticCoeff
    {
        float visDb          = 0.0f;
        float floorDb        = -90.0f;
        float expStrength    = 1.0f;
        float expLevelAct    = 1.05f;
        float gate           = 0.006f;
        float invOneMinusGate = 1.0f;
        float expRelAct      = 0.85f;
        float actFloorMul    = 0.42f;
        float panBoost       = 1.02f;
        float strengthFloor  = 0.32f;
    };
    std::vector<BandStaticCoeff> bandCoeffs_;
    int                bandCoeffsCount_ = 0;
    float              bandCoeffsFLo_   = 0.0f;
    float              bandCoeffsFHi_   = 0.0f;
    y2k::fscale::Scale bandCoeffsScale_ = y2k::fscale::Scale::log;

    // Static GL background + grid vertex prefix cache
    std::vector<float>   glStaticBgVerts_;
    juce::Rectangle<int> glStaticBgCanvas_;
    juce::uint32         glStaticBgAppGen_    = 0;
    bool                 glStaticBgGrid_      = false;
    bool                 glStaticBgLabels_    = false;
    bool                 glStaticBgChroma_    = false;
    Mode                 glStaticBgMode_      = Mode::pan;
    y2k::palette::PaletteId glStaticBgColor_  = y2k::palette::PaletteId::theme;
    y2k::fscale::Scale   glStaticBgScale_     = y2k::fscale::Scale::log;
    FreqRange            glStaticBgFreqRange_ = FreqRange::full;
    bool                 glStaticBgDirty_     = true;

    // MONO 模式的满幅标定：真实抵消量达到这个比例时曲线就顶到天花板。
    //   0.5 = "抵消一半就满"。调小 → 更敏感（更容易顶满），调大 → 更迟钝。
    static constexpr float kCancelFullScale = 0.5f;

    static constexpr float kMinFreq = 20.0f;
    static constexpr float kMaxFreq = 20000.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoMapModule)
};
