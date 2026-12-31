#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include "source/ui/modules/ScatterAutoGain.h"
#include "source/ui/modules/ExclusiveStereoField.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/BandSplit.h"

// ==========================================================
// StereoFieldModule —— Pink XP 像素风"声相指示"（半圆雷达）
//
// 功能概述：
//   * 订阅 AnalyserHub::Kind::Oscilloscope（复用 Oscilloscope 同一路
//     立体声 2048 样本）—— 后端音频线程零新增计算。
//   * 视觉：半圆形雷达（圆心在底部，圆弧朝上）。将立体声样本映射到
//     半圆内的"声像位置"：
//        电平 peak = max(|L|, |R|)            → 决定径向距离（越响越靠外）
//        平衡 balance = (|R| - |L|) / (|L|+|R|) → 决定方向（偏左/偏右）
//     因此：
//        纯左声道 → 恒在左水平线（直径线左端，9 点方向）
//        纯右声道 → 恒在右水平线（直径线右端，3 点方向）
//        居中单声道 → 恒在顶部垂线上
//     采用幅度（极性无关）而非瞬时样本，保证"纯左/纯右"不随信号正负
//     半周左右摆动，符合声像指示（stereo position）的语义。
//   * 渐隐残影：新样本点累积到离屏 trail 图像，每帧按固定系数衰减 alpha，
//     旧点逐渐变淡直至趋向模块底色（而非瞬时消失）。
//   * 自动缩放（对齐 OscilloscopeModule 的 X-Y / Lissajous 做法）：
//     · 每帧统计径向驱动量 max(|L|,|R|) 的峰值，累积到 1 s 周期
//     · 每秒结算一次：gain = 0.90 / 周期峰值 → 峰值落在半径的 90%
//     · 与上一周期差 < 10% 不更新（死区），gain 限幅 [0.1, 10]
//     · **背景半圆 / 能量环几何保持固定**（雷达轮廓不跳动），
//       只让散点半径乘 gain，并把能量环的 dB 标签按当前 gain 换算成
//       真实电平（gain=1 时即原来的 -12 / -6 / -2.5 / 0 dB）
//
// 数据源：AnalyserHub::getLatestFrame() → frame.oscL / frame.oscR
// ==========================================================

class StereoFieldModule : public GlDirectModuleBase,
                          public AnalyserHub::FrameListener
{
public:
    explicit StereoFieldModule (AnalyserHub& hub);
    ~StereoFieldModule() override;

    // AnalyserHub::FrameListener
    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    // ---- 鼠标悬停辅助线（反馈 #10）：十字线 + 声像/电平读数 ----
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    // ---- Toybox（v3.0.0）：入侵者（§8.3）----
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

    // ---- 持久化 + 控制面板（v3.1）----
    //   dotSize（px）· fadeSpeed（1 = 旧版衰减速度，越大点消失越快）
    //   bandColour（三路点云各自一条残影：低 = 红 / 中 = 蓝紫 / 高 = 青，同 MiniMeters）
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;
    void   themeExclusiveChanged() override;

protected:
    // ---- GlDirectModuleBase 钩子（v2.9.5 迁移，trail 累积通道）----
    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    // 绿幕：保留声相雷达画布（散点残影），半圆框 / 能量环 / 45°线 / 刻度标签不画
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds().reduced (2); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
   #endif
    // 雷达几何参数（圆心X / 底线Y / 半径 / 侧边留白 / 动态字号）
    struct RadarGeometry
    {
        int   cx            = 0;
        int   baseY         = 0;
        int   radius        = 0;
        int   sideMargin    = 0;
        float labelFontSize = 9.0f;
    };

    // 计算雷达几何：左右各固定预留 10px 侧边留白（让直径端点贴近仪表区边界），
    // 并依据模块尺寸推导标签字号（小模块字号小、大模块字号大）。
    static RadarGeometry computeRadarGeometry (const juce::Rectangle<int>& plot);

    // 绘制半圆底衬（圆弧、直径线、45° 参考线、同心标尺环、
    // 能量 dB 刻度、L/C/R 声像方位刻度）
    void drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const;

    // 更新残影：1) 衰减旧点 alpha  2) 绘制当前快照的新点
    void updateTrail (juce::Rectangle<int> canvas);
    void invalidateTrail();

    // ---- 自动缩放（参考 OscilloscopeModule 的 X-Y / Lissajous）----
    //   · 逐帧累积 max(|L|,|R|) 的峰值，每 1 s 结算一次增益
    //   · gain = kAutoGainTarget / 周期峰值，限幅 [0.1, 10]，10% 死区防抖

    static constexpr float kAutoGainTarget   = 0.90f;   // 峰值落点（占半径比例）

    y2k::meter::ScatterAutoGain zoom;
    float  autoGainFactor           = 1.0f;   // 当前增益 [0.1, 10]

    // 悬停十字辅助线 + 读数框（反馈 #10）
    void drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas);
    juce::Point<int> hoverPos;
    bool             hoverActive = false;

    AnalyserHub& hub;

    // 快照（UI 线程独占使用）
    juce::Array<float> snapshotL;
    juce::Array<float> snapshotR;

    // 渐隐残影离屏图像（ARGB 预乘；每帧 multiplyAlpha 衰减）
    //   三频段染色时每层一张（低 / 中 / 高各自一条轨迹，颜色不互相污染）；
    //   未染色时只用第 0 层。
    static constexpr int kTrailLayers = 3;
    juce::Image trailImage[kTrailLayers];
    bool  trailNeedsUpdate = true;

    int    themeSubToken = -1;

    // 每帧 alpha 衰减系数（越大尾巴越长；1.0 = 永不消失）
    //   v2.9：该值按 60Hz 标定（旧版 15ms 节流下的实际刷新率），实际衰减
    //   = pow(kDecayPerFrame, 累计 dt × 60)，残影时长与帧率无关。
    //   v3.1：再乘 fadeSpeed 作指数（pow(0.92, dt×60×fadeSpeed)），fadeSpeed=1 即旧行为。
    static constexpr float kDecayPerFrame = 0.92f;
    float trailDtAccumSec    = 0.0f;
    float cpuTrailDtAccumSec = 0.0f;

    // ---- 控制面板参数（构造默认 = 旧外观）----
    float dotSize    = 2.0f;     // 点边长（px），旧版固定 2×2
    float fadeSpeed  = 1.0f;     // 点消失速度倍率
    bool  autoGain   = true;     // 自动缩放开关（关闭后按 manualGainDb 固定）
    float manualGainDb = 0.0f;   // 手动缩放增益（-12..+18 dB，仅 autoGain=OFF）
    int   dotShape   = 0;        // 0 Square（像素方块）/ 1 Glow（核心+柔光晕）/ 2 Radar Fan（能量扇雷达）
    int   fanFillStyle    = 0;   // 0 Dual Layer / 1 Tri-Band / 2 Outline / 3 Ribbon
    int   fanPointerStyle = 0;   // 0 Needle / 1 Arrow / 2 Beacon / 3 Bracket / 4 Minimal
    bool  fanPeakArc      = true;// Radar Fan 外沿峰值保持包络与角度刻度
    bool  showRings  = true;     // 同心能量环与 45° 参考线
    bool  showLabels = true;     // L/C/R 与能量环 dB 文字标签
    y2k::palette::PaletteId scatterColor = y2k::palette::PaletteId::dualAccent; // 径向着色方案（Theme / Dual Accent / Studio）
    bool         bandColour    = false;                           // 独立三频分色开关
    juce::uint32 bandLowRgb24  = y2k::bands::kDefaultLowRgb24;    // 低频段颜色
    juce::uint32 bandMidRgb24  = y2k::bands::kDefaultMidRgb24;    // 中频段颜色
    juce::uint32 bandHighRgb24 = y2k::bands::kDefaultHighRgb24;   // 高频段颜色
    float crossLowHz  = y2k::bands::BandSplitter::kDefaultLowCross;    // 200 Hz
    float crossHighHz = y2k::bands::BandSplitter::kDefaultHighCross;   // 2 kHz

    bool isBandActive() const noexcept
    {
        return bandColour || (! isThemeExclusive() && dotShape == 2 && fanFillStyle == 1);
    }
    bool usesPerPointColour() const noexcept
    {
        return bandColour
            || scatterColor != y2k::palette::PaletteId::theme
            || PinkXP::Craft::hasDistinctAccent2();
    }

    // 一个待绘的点（GL 与 CPU 回退共用同一份几何 / 配色）
    //   layer = 写进哪一层残影（三频段染色时 0/1/2 对应低/中/高）
    struct Pt { float x, y; juce::Colour col; int layer = 0; };
    void collectPoints (const juce::Rectangle<int>& plot, std::vector<Pt>& out) const;
    void collectPolarPoints (std::vector<y2k::exclusive::stereofield::PolarPoint>& out) const;
    void updateRadarFanPeaks (float dtSec);
    void refreshBandSplit();

    y2k::bands::BandSplitter splitter;
    std::vector<float> lowL, lowR, midL, midR, highL, highR;
    double splitterRate = 0.0;
    bool   trailNeedsClear = true;   // 切模式 / 改染色 / 改分频后要求清一次 trail

    // Persistent point scratch + static GL radar background cache (0 per-frame heap allocs / 530 trig save)
    std::vector<Pt>      ptsScratch_;
    std::vector<y2k::exclusive::stereofield::PolarPoint> polarPtsScratch_;
    std::array<float, 73> fanPeakBins_ {};
    float                 fanSmoothedAngle_  = juce::MathConstants<float>::halfPi;
    float                 fanSmoothedSpread_ = 0.25f;
    bool                  fanHasAngle_       = false;
    y2k::exclusive::stereofield::AnimState exclusiveAnim_;
    std::vector<float>   glStaticBgVerts_;
    juce::Rectangle<int> glStaticBgCanvas_;
    juce::uint32         glStaticBgAppGen_ = 0;
    bool                 glStaticBgRings_  = false;
    bool                 glStaticBgChroma_ = false;
    float                silentTrailDecaySec_ = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoFieldModule)
};
