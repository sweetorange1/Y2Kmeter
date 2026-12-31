#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <memory>
#include <vector>
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/FramePacing.h"

// ==========================================================
// DynamicsModule —— Pink XP 像素风动态范围监测（v3.1：动态模块）
//
//   合并了旧的 Dynamics / Dynamics Meters / Dynamics DR / Dynamics Crest：
//   同一路 Kind::Dynamics 分析结果，不同"项"开关与样式即可还原每一种旧外观。
//
//   项（控制面板里可开关）：
//     · 峰值柱 PK L/R     · RMS 柱 RMS L/R
//     · DR short-term     · DR integrated     · Crest 当前值
//     · Crest 历史曲线（跨度 1~35 s 可调）
//   样式：DR/Crest 读数 = 大数字（旧 Dynamics）/ 带进度条读数（旧 Dynamics DR）
//
//   布局（从左到右，只排启用的区段）：
//     柱组 | DR 读数 | Crest 历史
//   四项全开时与旧 Dynamics 逐像素相同（柱组 160 + DR 180 + 余量给历史）。
//
//   旧存档兼容：无 state 键时 = 旧 Dynamics 外观；退役类型经
//   resolveRetiredModuleType 注入种子（见 ModuleWorkspace.cpp）。
// ==========================================================

class DynamicsModule : public ModulePanel,
                       public AnalyserHub::FrameListener
{
public:
    explicit DynamicsModule(AnalyserHub& hub);
    ~DynamicsModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    // 鼠标悬停标尺：Crest 历史带内十字线 + 时间/crest 读数
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    // ---- 持久化 + 控制面板 ----
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    // ---- Toybox（v3.0.0）：综合路由（Meters/DR/Crest，§8.2）----
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

    enum class ReadoutStyle { bigDigits = 0, barReadout = 1, bandEnergy = 2 };

protected:
    void themeExclusiveChanged() override;
    void layoutContent(juce::Rectangle<int> contentBounds) override;
    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
    int petJamZone (juce::Point<float>, juce::Rectangle<float>&, float&) const;
   #endif
    // ---- 柱状表 ----
    struct MeterBar
    {
        juce::String label;
        float value     = -144.0f;
        float smoothed  = -144.0f;
        float peakHold  = -144.0f;
        float peakHoldMs = 0.0f;

        // v2.9：dtSec 驱动（120Hz 标定），帧率无关
        void update(float newVal, float dtSec)
        {
            if (! std::isfinite(newVal)) newVal = -144.0f;
            const float alpha = y2k::pacing::alphaForDt ((newVal > smoothed) ? 0.5f : 0.08f, dtSec);
            smoothed = smoothed + alpha * (newVal - smoothed);
            smoothed = juce::jlimit(-144.0f, 60.0f, smoothed);

            if (smoothed > peakHold)
            {
                peakHold = smoothed;
                peakHoldMs = 0.0f;
            }
            else
            {
                peakHoldMs += dtSec * 1000.0f;
                if (peakHoldMs > 2000.0f) peakHold -= y2k::pacing::stepForDt (0.05f, dtSec);
            }
            peakHold = juce::jmax(-144.0f, peakHold);
            value = newVal;
        }
    };

    // 三个 DR 读数行
    enum DrRow { rowShort = 0, rowInteg = 1, rowCrest = 2, numDrRows = 3 };

    struct Items
    {
        bool peak = true, rms = true;
        bool drShort = true, drInteg = true, crest = true;
        bool hist = true;
        int  barCount() const noexcept { return (peak ? 2 : 0) + (rms ? 2 : 0); }
        int  drCount()  const noexcept { return (drShort ? 1 : 0) + (drInteg ? 1 : 0) + (crest ? 1 : 0); }
        bool any() const noexcept { return peak || rms || drShort || drInteg || crest || hist; }
    };

    void drawMeterGroup(juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer = false) const;
    void drawDrBigDigits(juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer = false) const;
    void drawDrReadouts (juce::Graphics& g, juce::Rectangle<int> area) const;
    void drawCrestBand (juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer = false) const;
    struct BandState;
    void switchStyle (ReadoutStyle);
    void resetBands();
    void updateBands (const AnalyserHub::FrameSnapshot&);
    void drawBands (juce::Graphics&, juce::Rectangle<int>);
    void drawSingleBar (juce::Graphics& g, juce::Rectangle<int> area, const MeterBar& bar, bool isRmsBar, bool hasStaticLayer = false) const;

    void rebuildStaticLayerIfNeeded (juce::Rectangle<int> contentBounds, float scale);
    void invalidateStaticLayer() noexcept;
    int  itemsBitmask() const noexcept;

    bool drRowEnabled (int row) const noexcept;
    float drRowValue (int row) const noexcept;

    // dBFS → [0,1] 条高
    float dbToNorm(float db) const noexcept
    {
        return juce::jlimit(0.0f, 1.0f, juce::jmap(db, barFloorDb, 0.0f, 0.0f, 1.0f));
    }
    juce::Colour dbToColour(float db, bool isRmsBar = false) const;

    // ---- 成员 ----
    AnalyserHub& hub;

    Items items;
    ReadoutStyle readoutStyle = ReadoutStyle::bigDigits;
    std::unique_ptr<BandState> bands;
    int bandSpan = 4;
    std::array<float,3> bandFloors { -60.f, -60.f, -60.f };
    float bandLowHz = 200.f, bandHighHz = 2000.f;
    bool bandSlow = true, bandGrid = true;
    y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme;
    float histSpanSec = 1.0f;     // 默认 1 s = 旧 Dynamics 的实际窗口（120 格 × 1/120 s）
    float barFloorDb  = -60.0f;   // 柱状表底噪（-72 / -60 / -48 / -36 dB）
    bool  showPeakHold = true;    // 柱状表峰值保持线
    int   histStyle   = 0;        // 0=Filled, 1=Line
    float histMaxDb   = 30.0f;    // Crest 历史纵轴上限（15~40 dB）

    // 4 柱：PeakL, PeakR, RmsL, RmsR
    MeterBar bPeakL, bPeakR, bRmsL, bRmsR;

    // DR 值（平滑）
    float smoothedShortDR = 0.0f;
    float smoothedIntegDR = 0.0f;
    float smoothedCrest   = 0.0f;

    // 带进度条读数样式的动效（闪白 / 心跳）
    float flash[numDrRows] = { 0.0f, 0.0f, 0.0f };
    float prevDr[numDrRows] = { 0.0f, 0.0f, 0.0f };
    float pulsePhase = 0.0f;

    // DR 面板读数位图缓存（100ms 节流刷新；本地 SoftwareImageType 不污染全局 staticTextCache）
    mutable PinkXP::StaticText drValueCache_[3];
    mutable juce::String drValueText_[3];
    mutable double       drValueTime_[3]   = { 0.0, 0.0, 0.0 };
    mutable float        drValueScale_[3]  = { 0.0f, 0.0f, 0.0f };
    mutable juce::Colour drValueColour_[3];

    // 静态底图层缓存（面板底色 + 4 柱凹槽与暗格 + 柱标签 + DR 卡片外壳/分割线/标题/单位 + Crest 凹槽/标题/网格）
    juce::Image          staticLayer_;
    juce::Rectangle<int> staticLayerBounds_;
    float                staticLayerScale_         = 0.0f;
    juce::uint32         staticLayerAppearanceGen_ = 0;
    juce::uint32         staticLayerFontGen_       = 0;
    int                  staticLayerItemsMask_     = -1;
    int                  staticLayerStyle_         = -1;
    float                staticLayerFloorDb_       = 0.0f;
    float                staticLayerHistMaxDb_     = 0.0f;
    int                  staticLayerColorMode_     = -1;
    int                  silentCrestRun_           = 0;
    juce::uint64         settledSilentKey_         = 0;

    // Crest 历史：120 点/秒 × 35 s（旧 Dynamics 的 120 格同为 120 点/秒）
    static constexpr int   kHistRate   = 120;
    static constexpr float kMaxSpanSec = 35.0f;
    static constexpr int   crestHistLen = (int) (kHistRate * kMaxSpanSec);
    std::vector<float> crestHist;
    int   crestHistWrite = 0;
    float crestHistAccum = 0.0f;
    // 累计写入的样本总数（绝对序号）。绘制时列边界按它对齐，
    //   保证窗口滑动时同一列的样本集合不变（否则峰值会在相邻列之间跳 → 闪烁）。
    juce::int64 crestHistTotal = 0;

    // 布局缓存
    juce::Rectangle<int> areaMeters;
    juce::Rectangle<int> areaDr;
    juce::Rectangle<int> areaCrest;

    // ---- 鼠标悬停标尺 ----
    void drawHoverRuler(juce::Graphics& g);
    juce::Point<int> hoverPos;
    bool             hoverActive = false;

    int themeSubToken = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DynamicsModule)
};
