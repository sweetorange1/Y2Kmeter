#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include "source/ui/modules/ScatterAutoGain.h"
#include <memory>
#include <vector>
#include "source/ui/GlDirectModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/HoldSlowMo.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/OscHistory.h"
#include "source/analysis/OscilloscopeSync.h"
#include "source/analysis/BandSplit.h"
#include "source/ui/modules/OscilloscopeGeom.h"

// ==========================================================
// OscilloscopeModule —— Pink XP 像素风立体声示波器（v3.1：示波器模块）
//
//   合并了旧的 Oscilloscope / Oscilloscope Wave（含 oscilloscope_left / _right）：
//   同一路 Kind::Oscilloscope 的 2048 样本窗口，用「显示类型」+ 参数还原每一种旧外观。
//
//   显示类型（displayMode）：
//     · Waveform  —— 时域波形；声道 L / R / 双（waveChannel），配色跟随主题 chartRamp
//     · X-Y       —— 李萨如 XY（L→X，R→Y，点阵）
//     · Lissajous —— Mid/Side（旋转 45° 的 XY）
//   X-Y / Lissajous 可开启「频段染色」：L/R 各滤成低 / 中 / 高三路，三路各自的
//   点云按固定色叠画（低 = 红 #E60045 / 中 = 蓝紫 #665AFF / 高 = 青 #00FFFF，
//   同 MiniMeters Stereometer）；分频点可调（默认 200 / 2000 Hz，见 BandSplit.h）。
//   散点走持久残影通道，点大小 / 消失速度在控制面板可调。
//
//   v3.1 交互变化：
//     · 顶部工具栏（模式按钮 + Freeze 按钮）取消，整块内容区都是画布；
//     · 旧的 Freeze 按钮取消，改为「按住画布左键 = 慢放」：时间被拉长 50 倍，
//       曲线混向残影色，松手直接回到实时（参照频谱的子弹时间，见 HoldSlowMo.h）；
//     · 慢放期间从 OscHistory 读取更长的历史，所以画面是真的在慢速滚动，而不是定格。
//
//   旧存档兼容：displayMode 键不变；frozen 键被忽略（按未冻结加载）；
//   oscilloscope_wave 的 channelMode 键作为 waveChannel 的别名读取。
// ==========================================================

class OscilloscopeModule : public GlDirectModuleBase,
                           public AnalyserHub::FrameListener
{
public:
    explicit OscilloscopeModule(AnalyserHub& hub);
    ~OscilloscopeModule() override;

    // Phase F：Hub 分发器回调
    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    enum class DisplayMode  { waveform, xy, lissajous };
    enum class WaveSyncMode { pitch = 0, recent = 1 };
    enum class PitchCycle   { multi = 0, single = 1 };

    void setDisplayMode(DisplayMode m);
    DisplayMode getDisplayMode() const noexcept { return displayMode; }

    void setWaveSyncMode (WaveSyncMode m);
    WaveSyncMode getWaveSyncMode() const noexcept { return waveSyncMode; }

    void setPitchCycle (PitchCycle c);
    PitchCycle getPitchCycle() const noexcept { return pitchCycle; }

    // 按住慢放倍率范围（1x = 实时，50x = 经典默认，201 档 / holdFreeze = 完全静止）
    static constexpr float kMinHoldSlowdown       = 1.0f;
    static constexpr float kMaxHoldSlowdown       = 200.0f;
    static constexpr float kHoldFreezeSliderValue = 201.0f;

    float getHoldSlowdown() const noexcept      { return holdSlowdown; }
    bool  isHoldFreezeEnabled() const noexcept  { return holdFreeze; }
    bool  isHoldActive() const noexcept         { return hold.active; }

    // 按住慢放：按住画布（非标题栏 / 抽屉）左键开始，松手回到实时
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;

    // ---- Toybox：波形冲浪珠 / 散点轨道电子（零遮挡，随按住慢放自动子弹时间退让）----
    juce::Rectangle<int> getToyCanvasBounds() const { return getCanvasBounds (getContentBounds()); }
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;
    void onToyInteractionEnabledChanged (bool enabled) override;
    double lastToyPokeTime_ = 0.0;   // 轻量连点防抖

    // ---- 持久化 + 控制面板 ----
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState(const juce::ValueTree& state) override;
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

protected:
    void layoutContent(juce::Rectangle<int> contentBounds) override;
    void processFrameSnapshot (const AnalyserHub::FrameSnapshot& frame);
    void setHoldActiveForTest (bool active);
    double getHoldPlayPosForTest() const noexcept { return holdPlayPos; }
    const juce::Array<float>& getSnapshotLForTest() const noexcept { return snapshotL; }

    // ---- GlDirectModuleBase 钩子（v2.9.4 迁移自 v2.9.3 直渲染样板）----
    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    // 绿幕：保留示波器画布（波形 / XY 点云），网格 / 标尺环 / 图例不画
    juce::Rectangle<int> getChromaKeyCanvas() override { return getCanvasBounds (getContentBounds()); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
   #endif
    // 一个 XY 散点（GL 与 CPU 回退路径共用同一份几何/配色）
    // layer：频段染色时 0/1/2 = 低/中/高（CPU 回退按它分组合并绘制）
    struct XYPoint { float x, y, alpha; juce::Colour col; int layer = 0; };

    // 波形声道配色（glow / main）
    struct WaveColours { juce::Colour lGlow, lMain, rGlow, rMain; };

    // ---- 各模式绘制 ----
    void drawBackground(juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void drawWaveform  (juce::Graphics& g, juce::Rectangle<int> canvas);
    void drawXY        (juce::Graphics& g, juce::Rectangle<int> canvas, bool rotate45);

    void refreshWaveformTrace();
    bool usesTimeTrace() const noexcept { return isThemeExclusive() || displayMode == DisplayMode::waveform; }
    void themeExclusiveChanged() override
    {
        if (usesTimeTrace()) refreshWaveformTrace();
        trailNeedsClear = true;
        settledSilentKey_ = 0;
        invalidateStaticLayer();
        invalidateDynamicLayer();
        GlDirectModuleBase::themeExclusiveChanged();
    }
    int  getMultiWindowSamples() const noexcept;
    juce::String getWaveModeTag() const;

    void collectXYPoints (juce::Rectangle<int> canvas, bool rotate45, std::vector<XYPoint>& out) const;
    void appendWaveformChannelGl (std::vector<float>& vertices,
                                  const std::vector<float>& samples,
                                  double startOffset,
                                  double exactSpan,
                                  juce::Rectangle<int> inner,
                                  float cy,
                                  float halfH,
                                  float ampGain,
                                  juce::Colour mainCol,
                                  bool greenScreen,
                                  const PinkXP::SkinTokens& tokens);
    WaveColours waveColours() const;
    bool drawsL() const noexcept { return waveChannel == 0 || waveChannel == 2; }
    bool drawsR() const noexcept { return waveChannel == 1 || waveChannel == 2; }
    bool xyBandActive() const noexcept { return bandColour && ! usesTimeTrace(); }
    bool xyGradientActive() const noexcept
    {
        return displayMode != DisplayMode::waveform
            && ! bandColour
            && (scatterColor != y2k::palette::PaletteId::theme || PinkXP::Craft::hasDistinctAccent2());
    }
    void refreshBandSplit();

    void rebuildStaticLayerIfNeeded(juce::Rectangle<int> contentBounds);
    void drawStaticLayer(juce::Graphics& g, juce::Rectangle<int> contentBounds) const;
    void invalidateStaticLayer();

    // 方案 A：动态波形 / XY 点图缓存层
    void redrawDynamicLayerIfNeeded(juce::Rectangle<int> canvas);
    void invalidateDynamicLayer();
    bool snapshotChangedSinceLastDraw() const noexcept;

    juce::Rectangle<int> getCanvasBounds  (juce::Rectangle<int> content) const;

    // 慢放
    void beginHold (const AnalyserHub::FrameSnapshot& frame);
    void endHold();

    // ---- 成员 ----
    AnalyserHub& hub;

    // 参数（构造默认：Waveform + Pitch 音高同步 + Multi 多周期）
    DisplayMode  displayMode  = DisplayMode::waveform;
    WaveSyncMode waveSyncMode = WaveSyncMode::pitch;
    PitchCycle   pitchCycle   = PitchCycle::multi;
    int   waveChannel = 2;        // 0 L / 1 R / 2 双
    y2k::palette::PaletteId waveColor    = y2k::palette::PaletteId::theme;      // Waveform 色板
    y2k::palette::PaletteId scatterColor = y2k::palette::PaletteId::dualAccent; // X-Y / Lissajous 径向着色方案
    bool         bandColour    = false;                           // X-Y / Lissajous 独立三频分色开关
    juce::uint32 bandLowRgb24  = y2k::bands::kDefaultLowRgb24;    // 低频段颜色
    juce::uint32 bandMidRgb24  = y2k::bands::kDefaultMidRgb24;    // 中频段颜色
    juce::uint32 bandHighRgb24 = y2k::bands::kDefaultHighRgb24;   // 高频段颜色
    float crossLowHz  = y2k::bands::BandSplitter::kDefaultLowCross;    // 200 Hz（MiniMeters 默认）
    float crossHighHz = y2k::bands::BandSplitter::kDefaultHighCross;   // 2 kHz
    bool  autoGain    = true;     // X-Y / Lissajous 自动缩放
    bool  showRings   = true;     // X-Y / Lissajous 标尺环
    float dotSize     = 2.0f;     // 散点边长（px，1–6）
    float fadeSpeed   = 1.0f;     // 残影消失速度倍率（1.0 = 经典拖尾）
    float timeScale   = 0.50f;    // 时域窗口缩放（0.10..1.0；0.50 = 1024 样本 ≈ 21 ms @ 48 kHz）
    float waveGainDb  = 0.0f;     // 波形纵向增益（-12..+18 dB）
    float lineWidth   = 1.4f;     // 波形主线宽（1.0..4.0 px）
    bool  fillWave    = false;    // 波形到零线的半透明填充
    bool  showGrid    = true;     // 背景点阵 / 十字轴 / 分区虚线
    float scatterGainDb = 0.0f;   // X-Y / 李萨如关闭自动缩放时的手动增益（-12..+18 dB）
    float holdSlowdown  = HoldSlowMo::kSlowdown; // 按住慢放倍率（1x..200x，默认 50x）
    bool  holdFreeze    = false;                 // 按住完全静止（true 时完全冻结波形与散点）

    // 快照（UI 线程独占使用）：实时窗口，或慢放时从历史读出的窗口（供 X-Y / 李萨如与 Toybox）
    juce::Array<float> snapshotL;
    juce::Array<float> snapshotR;
    juce::int64 snapshotBaseIndex = 0;

    // 连续音高同步引擎 + 波形绘制缓冲（UI 线程独占使用）
    y2k::osc::OscilloscopeSync liveSync;
    std::uint64_t lastIngestedOscTotal = 0;
    bool          hasIngestedOsc       = false;

    std::unique_ptr<y2k::osc::OscilloscopeSync> holdSync;
    std::uint64_t holdSyncCursor = 0;
    double        holdEndExact   = 0.0;

    std::vector<float> waveTraceL;
    std::vector<float> waveTraceR;
    y2k::osc::OscilloscopeSync::TraceResult waveTraceInfo {};
    juce::uint64 waveTraceGen          = 0;
    juce::uint64 lastDrawnWaveTraceGen = 0;

    // 三频段分离结果（与 snapshot 同长；仅 xyBandActive 时有效）
    y2k::bands::BandSplitter splitter;
    std::vector<float> lowL, lowR, midL, midR, highL, highR;
    double splitterRate = 0.0;

    // 散点残影：累计 dt 用于按帧率无关的衰减（与 StereoField 同策略）
    static constexpr float kTrailDecayPerFrame = 0.92f;
    float trailDtAccumSec = 0.0f;
    bool  trailNeedsClear = true;   // 切换模式 / 开关染色 / 改分频后要求清一次 trail

    // 按住慢放
    HoldSlowMo hold;
    OscHistory history;
    bool   holdPendingStart = false;
    double holdPlayPos = 0.0;      // 读指针（绝对样本位置，窗口末端）
    std::vector<float> readBufL, readBufR;

    juce::Image staticLayer;
    juce::Rectangle<int> staticLayerContentBounds;
    juce::uint32 staticLayerAppearanceGen = 0;
    juce::uint32 staticLayerFontGen       = 0;
    int themeSubToken = -1;

    // 方案 A：动态层缓存
    juce::Image dynamicLayer;
    juce::Rectangle<int> dynamicLayerCanvasBounds; // 以 canvas 坐标系存
    juce::uint32 dynamicLayerAppearanceGen = 0;
    juce::uint32 dynamicLayerFontGen       = 0;
    bool        dynamicLayerDirty = true;

    // 粗粒度指纹：采样长度 + 首/中/尾元素 —— 用来判断 snapshot 是否真的变了
    int   lastDrawnSampleCount = -1;
    float lastDrawnFingerprint[6] { 0, 0, 0, 0, 0, 0 };
    DisplayMode lastDrawnMode = DisplayMode::waveform;

    // 可复用几何工作区（每帧零堆分配、单通道预计算一次供 Glow / Main / Core 共享）
    struct WaveJoinArc
    {
        float px = 0.0f, py = 0.0f;
        y2k::osc::Point2f dirs[5];   // 零三角函数二分单位法向（2 / 3 / 5 点）
        int dirCount = 0;
    };
    std::vector<y2k::osc::Point2f> waveRawPtsScratch_;
    std::vector<y2k::osc::Point2f> wavePtsScratch_;
    std::vector<y2k::osc::Point2f> waveTangentsScratch_;
    std::vector<y2k::osc::Point2f> waveNormalsScratch_;
    std::vector<WaveJoinArc>       waveJoinsScratch_;
    std::vector<XYPoint>           xyPtsScratch_;

    // XY / Lissajous 自动缩放（v1.8.5）
    y2k::meter::ScatterAutoGain zoom;
    float autoGainFactor              = 1.0f;    // 当前增益系数 [0.1, 10]
    float lastDrawnAutoGain           = 1.0f;    // 上次绘制时的 autoGainFactor，用于动态层脏标记

    // 大画布静态 GL 背景+点阵网格顶点前缀缓存（避免 2560x1440 Pixel XP 每帧重建 57,600 个点阵 quad）
    std::vector<float>   glStaticBgVerts_;
    juce::Rectangle<int> glStaticBgCanvas_;
    juce::uint32         glStaticBgAppGen_    = 0;
    juce::uint32         glStaticBgContentCol_= 0;
    bool                 glStaticBgShowGrid_  = false;
    bool                 glStaticBgChroma_    = false;

    // XY / Lissajous 静态 4x64 段标尺圆环顶点缓存（消除每帧 1,024 次 sin/cos 与线段裁剪）
    std::vector<float>   glStaticRingsVerts_;
    juce::Rectangle<int> glStaticRingsCanvas_;
    juce::uint32         glStaticRingsAppGen_ = 0;
    float                glStaticRingsGain_   = -1.0f;
    bool                 glStaticRingsShow_   = false;
    bool                 glStaticRingsChroma_ = false;

    // 稳态数字静音门控状态
    std::uint64_t        silentSamplesRun_    = 0;
    float                silentTrailDecaySec_ = 0.0f;
    juce::uint64         settledSilentKey_    = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OscilloscopeModule)
};
