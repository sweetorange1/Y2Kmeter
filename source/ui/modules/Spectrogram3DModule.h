#pragma once

#include <JuceHeader.h>
#include <vector>
#include "source/ui/GlDirectModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/FreqScale.h"

// ==========================================================
// Spectrogram3DModule —— Pink XP 像素风"3D 频谱瀑布图"
// (v1.9.4 P7: depthPalettes migrated to std::vector)
//
// 功能概述：
//   * 订阅 AnalyserHub::Kind::Spectrum（复用 SpectrumModule 同一路
//     FFT 幅度快照）—— 后端音频线程零新增计算。
//   * 视觉效果：斜四十五度俯视观察频谱瀑布。新一帧 FFT 数据出现在
//     画面"前方"（右下），旧数据随时间向远后方（左上）消退。
//     每个频率点的幅度映射为高度，形成类似三维曲面图的立体效果。
//   * 深度方向绘制 historyLength 层时间切片，由后向前（远→近）
//     逐层 fillPath，实现正确的画家算法遮挡关系。
//   * 颜色跟随当前主题：低幅度→深色，高幅度→亮色（pink 单色渐变）。
//     深度方向叠加 fade-out：旧切片逐渐向背景色过渡。
//   * 右侧 SPEED 滑条控制瀑布滚动速度（像素/秒），与 UI 帧率解耦。
//
// 数据源：AnalyserHub::getSpectrumMagnitudesBlended（v2.9.6 单路 FFT，size 用户可选）
// ==========================================================

class Spectrogram3DModule : public GlDirectModuleBase,
                             public AnalyserHub::FrameListener
{
public:
    explicit Spectrogram3DModule (AnalyserHub& hub);
    ~Spectrogram3DModule() override;

    // AnalyserHub::FrameListener
    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    // 鼠标悬停标尺：仪表区域内十字线 + 频率读数
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    enum class FftMode : int
    {
        multiRes   = 0, // 自适应地形多分辨率（低频立体山峰 + 前排高频鼓点锐利刀脊）
        ridges1k   = 1, // 1024：紧凑节奏切片山脊
        balanced2k = 2, // 2048：经典均衡 3D 瀑布
        peaks8k    = 3  // 8192：高耸窄泛音尖塔
    };
    FftMode getFftMode() const noexcept { return fftMode; }
    AnalyserHub::FftSpec activeFftSpec() const noexcept;

    // v2.9.3：持久化着色模式；v3.1：另存 colourMode / depthDir / speed（缺键保持默认 = 旧外观）
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    // ---- 控制面板（v3.1）----
    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    // ---- Toybox（v3.0.0）：火山与旗帜（§8.3）----
    juce::Rectangle<int> getToyCanvasBounds() const { return getCanvasBounds (getContentBounds()); }
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

protected:
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    void resized() override;

    // ---- GlDirectModuleBase 钩子（v2.9.4 迁移自 v2.9.3 直渲染样板）----
    void buildGlSnapshot() override;                                // UI 线程：顶点流
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;   // 轴标签 + 悬停标尺
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override; // 离屏 Image 旧路径
    // 绿幕：保留 3D 画布（低能量条带与远处层在色板里融进纯绿）
    juce::Rectangle<int> getChromaKeyCanvas() override { return getCanvasBounds (getContentBounds()); }

private:
    // ---- 布局 ----
    juce::Rectangle<int> getCanvasBounds (juce::Rectangle<int> content) const;

    // ---- 环形历史缓冲 ----
    void ensureHistory (int newLength);
    void pushFrame (const juce::Array<float>& mags);

    // ---- 投影与坐标 ----
    // 根据当前 canvas 尺寸计算 isometric 投影参数（自适配缩放）
    void recomputeProjection (int canvasW, int canvasH);

    // 强度 t∈[0,1] → 山峰颜色（按 useThemeColours 选择热力图或主题色阶）
    juce::Colour valueToColour (float t) const noexcept;

    // 蓝→红固定热力图（低=深蓝，高=红），不依赖主题
    static juce::Colour heatValueToColour (float t) noexcept;

    // 主题色阶（低=深色主题色，高=亮色主题色），跟随当前颜色预设
    static juce::Colour themeValueToColour (float t) noexcept;

    // 频率 → 屏幕 X（等距线性映射）
    float freqToScreenX (int binIndex, int totalBins) const;

    // 绘制底衬 / 轴标签
    void drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void drawAxisLabels (juce::Graphics& g, juce::Rectangle<int> canvas) const;

    // 将 3D 视图渲染到离屏 Image（内部使用 Image-local 坐标）
    void renderToImage (juce::Rectangle<int> canvas);

    // P3 性能优化：预计算辅助表
    void buildMagLut();                        // 4096 级 mag → 色板下标 LUT
    void rebuildDepthPalettes (int nRows);      // 逐层深度 fade 色板（visibleRows×256）

    // ---- 成员 ----
    AnalyserHub& hub;

    // 环形历史缓冲：每行是一个时间切片（numBins 个频率点的线性幅度）
    std::vector<std::vector<float>> historyRing;

    int  numBins    = 128;          // 频率 bin 数量
    int  historyLen = 0;            // 当前历史长度（= historyRing.size()）
    int  writeIdx   = 0;            // 环形写入指针
    int  frameCount = 0;            // 已写入的总帧数（用于判断是否填满）

    // ---- 投影参数（由 recomputeProjection 按 canvas 大小计算）----
    float projOriginX  = 0.0f;      // 最新切片左下角 X
    float projOriginY  = 0.0f;      // 最新切片左下角 Y
    float projSlantX   = 0.0f;      // 每层深度向右的偏移（px）
    float projSlantY   = 0.0f;      // 每层深度向上的偏移（px）
    float projBinWidth = 0.0f;      // 每频率 bin 的屏幕宽度（px）
    float projMaxH     = 0.0f;      // 最大幅度对应的视觉高度（px）

    // ---- 滚动速度解耦 ----
    float  pixelsPerSecond  = 60.0f;  // 默认 60 px/s
    double lastFrameMs      = 0.0;
    double lastPushMs       = 0.0;    // v2.9.2：滚动更新门控（~30Hz）
    float  columnAccumulator = 0.0f;

    // ---- 控制面板参数（v3.1 / v3.5 扩展）----
    //   colourMode : 0 Theme / 1 Heat / 2 Grey(Mono) / 3 Ice / 4 Magma / 5 Inferno / 6 Plasma / 7 Viridis / 8 DualAccent / 9 MiniMeter
    //   depthDir   : 0 Back-right / 1 Back-left
    //   freqRange  : 0 Full (20-20k) / 1 Music (30-12k) / 2 Vocal (80-8k) / 3 Bass (20-1k)
    int  colourMode   = 0;
    int  depthDir     = 0;
    int  freqRange    = 0;
    FftMode fftMode   = FftMode::multiRes;
    y2k::fscale::Scale fftScale = y2k::fscale::Scale::log;
    float floorDb     = -90.0f;
    float ceilDb      =   0.0f;
    float slopeDbPerOct = 0.0f;
    float depthFadePct  = 65.0f;
    float heightScale   = 1.0f;
    bool  showRidges    = true;
    bool  showLabels    = true;

    bool useThemeColours() const noexcept { return colourMode == 0 || colourMode == 8; }
    float activeMinFreqHz() const noexcept;
    float activeMaxFreqHz() const noexcept;
    void  rebuildBinTiltGain();
    std::vector<float> binTiltGain_;
    double tiltSampleRate_ = 0.0;
    static constexpr int sliderPanelW = 0;   // v3.1：右侧控制条取消，画布 = 整个内容区

    int themeSubToken = -1;

    // 画布尺寸缓存（判断是否需要重新计算投影）
    int lastCanvasW = -1;
    int lastCanvasH = -1;
    int lastCachedFrameCount = -1;

    // repaint 节流（P1）：最短重绘间隔 20ms（~50fps）


    // ---- 离屏 Image 缓存（P2 性能优化）----
    //   将 3D 视图渲染到离屏 Image，paintContent 只需一次 drawImageAt。
    //   macOS 上 CoreGraphics 软光栅场景下，单次位图 blit 远快于
    //   逐层 38,100 次 fillRect + 300 次 strokePath 的分散绘制；
    //   Windows+OpenGL 场景下也减少了纹理状态切换开销。
    // ---- P4 动态分辨率缓存 ----
    //   canvas 对角线 ≤ 900px → 1:1 渲染；超出则反比降分辨率（下限 35%），
    //   大幅减少大窗口下 fillRect 的总像素写入量，维持帧率稳定。
    juce::Image cached3DImage;
    bool        imageCacheDirty = true;
    // cached3DImage 是否为 GL 纹理 Image（OpenGLImageType）。
    //   只有绘制目标是 GL 时才允许为 true —— OpenGL 纹理 Image 被
    //   CoreGraphics（软件 Image 目标）消费会越界读崩溃，macOS 必现。
    bool        cachedGlImage    = false;
    float       cachedRenderScale = 0.0f;
    int         cachedCanvasW = -1;
    int         cachedCanvasH = -1;
    juce::uint32 cachedAppearanceGen_  = 0;
    juce::uint32 cachedFontGen_        = 0;
    juce::uint32 paletteAppearanceGen_ = 0;

    // ---- P3 预计算加速表 ----
    // magToIdx: 4096 级线性幅度 → 256 级色板下标 (uint8_t)。
    //   消除每帧 19,200 次 gainToDecibels (log10) + jlimit + lround。
    std::array<uint8_t, 4096> magToIdx {};

    static constexpr int   kPaletteLevels = 256;

    // 缓冲区复用
    juce::Array<float> rowMagBuf;

    // 显示参数
    static constexpr float minFreqHz = 20.0f;
    static constexpr float maxFreqHz = 20000.0f;
    static constexpr float minDb     = -90.0f;
    static constexpr float maxDb     = 0.0f;
    static constexpr int   defaultHistoryLen = 300;  // 环形缓冲总容量（远大于可见层数，旧层滚出屏幕后延迟覆盖）
    static constexpr int   visibleRows      = 100;  // 屏幕可见层数：100层填充150视觉层（33%降耗时），投影计算只考虑这些，其余在画布外

    // depthPalettes: visibleRows×256 色板，已叠加深度 fade。
    //   消除每帧 19,050 次 interpolatedWith。
    //   注意：使用 std::vector 而非 std::array 以避免构造函数成员初始化阶段
    //   一次性构造 38,400 个 juce::Colour 导致 MSVC 下可能的访问冲突。
    std::vector<std::array<juce::Colour, kPaletteLevels>> depthPalettes;
    int  depthPalettesRows  = 0;    // 当前 depthPalettes 对应的有效行数
    bool depthPalettesDirty = true;
    void* glImageContext    = nullptr; // v2.9.2：cached3DImage 所属 GL 上下文（变化时重建）

    // ---- 鼠标悬停标尺 ----
    void drawHoverRuler(juce::Graphics& g, juce::Rectangle<int> canvas);
    juce::Point<int> hoverPos;
    bool             hoverActive = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Spectrogram3DModule)
};