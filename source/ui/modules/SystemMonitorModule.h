#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; struct MonitorRoomFixture; }
#endif

#include <JuceHeader.h>

#include "source/ui/ModuleWorkspace.h"
#include "source/system/SystemStats.h"

// ==========================================================
// SystemMonitorModule —— 电脑状态模块（CPU / GPU / 温度 / 内存 / 显存 / 磁盘 / 网络 / 电池）
//
//   · 数据来自 y2k::sys::Sampler（后台线程采集，进程内共享；模块只拷快照）。
//     模块不可见（最小化 / 不在屏幕上）时自动退订，采集线程随之空闲。
//   · 四种显示样式（控制面板「样式」）：
//       Cards   —— 分段环形表 + 数值 + 迷你历史曲线（默认）
//       Bars    —— 任务管理器式横条列表（LED 分段条），可展开每核占用
//       Graphs  —— 每项一块历史曲线图（时间跨度可调）
//       Compact —— 一行 / 多行紧凑读数，适合横条布局
//   · 每一项都可独立开关；温度单位、刷新间隔、按负载变色、信息条可调。
//   · 不依赖音频分析（不订阅 AnalyserHub），对音频线程零影响。
// ==========================================================
class SystemMonitorModule : public ModulePanel,
                            private juce::Timer
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
    friend struct y2k::petjam::MonitorRoomFixture;
   #endif

public:
    SystemMonitorModule();
    ~SystemMonitorModule() override;

    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;

    // ---- Toybox（v3.5）：PCB 电路走线脉冲 ----
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

protected:
    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }

private:
    enum Item
    {
        itemCpu = 0, itemCpuTemp, itemGpu, itemGpuTemp, itemRam,
        itemVram, itemDisk, itemNet, itemBattery, numItems
    };

    enum class Style { cards = 0, bars, graphs, compact };

    struct View
    {
        Item         item = itemCpu;
        juce::String label;       // 翻译键
        juce::String value;       // 主读数（数字，不翻译）
        juce::String sub;         // 副读数（可能含翻译键，绘制前已翻译）
        float        frac = -1.0f;   // 0..1，<0 = 不可用
        bool         available = false;
        juce::Colour colour;
        y2k::sys::Metric metric  = y2k::sys::Metric::cpu;
        bool         dualSeries = false;   // 网络：下行 + 上行两条曲线
    };

    void timerCallback() override;
    void updateSubscription();
    void syncBackdropMode();

    std::vector<View> buildViews() const;
    juce::Colour levelColour (Item item, float frac, float rawValue) const;
    juce::String formatTemp (float celsius) const;
    float        historyLo (const View& v) const;
    float        historyHi (const View& v) const;
    int          historySamples() const;

    void paintCards   (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<View>& views, bool hasStaticBackdrop);
    void paintBars    (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<View>& views, bool hasStaticBackdrop);
    void paintGraphs  (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<View>& views, bool hasStaticBackdrop);
    void paintCompact (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<View>& views);
    void paintInfoBar (juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticBackdrop);
    void paintCoreStrip (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour colour);
    void paintHistory (juce::Graphics& g, juce::Rectangle<int> area, const View& v, bool withGrid);

    juce::String buildInfoBarText() const;
    juce::uint64 computeCoreLoadHash() const noexcept;

    void rebuildStaticBackdropIfNeeded (juce::Rectangle<int> contentBounds, float scale,
                                        const std::vector<View>& views);
    void invalidateCaches() noexcept;
    juce::uint32 enabledBitmask() const noexcept;
    juce::uint32 wantedMetricsMask() const noexcept;
    juce::uint32 subBitmask (const std::vector<View>& views) const noexcept;

    struct CachedTextBox
    {
        juce::Image          image;
        juce::String         text;
        juce::Rectangle<int> sizeKey;   // (0, 0, r.w, r.h)
        int                  logicalW = 0; // 紧凑文本宽度（<= r.w），防止全屏 infoBar 超过 2048 物理像素上限
        float                scale    = 0.0f;
        float                maxH     = 0.0f;
        float                minH     = 0.0f;
        int                  flags    = 0;
        int                  justBits = 0;
        juce::Colour         colour;
        juce::uint32         fontGen  = 0;

        void reset() noexcept
        {
            image = {};
            text.clear();
            sizeKey = {};
            logicalW = 0;
            scale = 0.0f;
            fontGen = 0;
        }
    };

    struct CachedRingImg
    {
        juce::Image  image;
        int          boxW            = 0;
        int          boxH            = 0;
        float        localCx         = 0.0f;
        float        localCy         = 0.0f;
        float        radius          = 0.0f;
        float        thickness       = 0.0f;
        float        scale           = 0.0f;
        juce::uint32 appearanceGen   = 0;
        int          segments        = 0;
        int          quantFrac       = -2;
        juce::Colour colour;
        bool         available       = false;
        bool         skipStaticTrack = false;

        void reset() noexcept
        {
            image = {};
            boxW = 0;
            boxH = 0;
            scale = 0.0f;
            appearanceGen = 0;
            quantFrac = -2;
        }
    };

    void drawCachedFittedText (juce::Graphics& g, CachedTextBox& slot,
                               const juce::String& text, juce::Rectangle<int> r,
                               juce::Justification j, float maxH, float minH, int flags,
                               juce::Colour colour, const juce::String& widthTemplate = {});

    void drawCachedRing (juce::Graphics& g, CachedRingImg& slot,
                         juce::Point<float> c, float radius, float thickness,
                         float frac, bool available, juce::Colour colour,
                         int segments, bool skipStaticTrack);

    struct CachedHistoryImg
    {
        juce::Image          image;
        juce::Rectangle<int> sizeKey;
        float                scale         = 0.0f;
        juce::uint32         serial        = 0;
        juce::uint32         appearanceGen = 0;
        double               historySec    = 0.0;
        float                netScale      = 0.0f;
        juce::Colour         colour;
        bool                 withGrid      = false;
        bool                 dualSeries    = false;

        void reset() noexcept
        {
            image = {};
            sizeKey = {};
            scale = 0.0f;
            serial = 0;
            appearanceGen = 0;
        }
    };

    struct CachedCoreStripImg
    {
        juce::Image          image;
        juce::Rectangle<int> sizeKey;
        float                scale         = 0.0f;
        juce::uint32         serial        = 0;
        juce::uint32         appearanceGen = 0;
        juce::Colour         colour;
        bool                 colourByLoad  = true;

        void reset() noexcept
        {
            image = {};
            sizeKey = {};
            scale = 0.0f;
            serial = 0;
            appearanceGen = 0;
        }
    };

    struct CompactLayoutCache
    {
        bool                 valid       = false;
        int                  areaW       = 0;
        int                  areaH       = 0;
        juce::String         widthSignature;
        juce::uint32         fontGen     = 0;
        juce::uint32         enabledMask = 0;
        float                fh          = 10.0f;
        int                  lines       = 1;
        std::vector<int>     widths;
        std::vector<int>     labelWidths;
        std::vector<int>     lineOf;
        std::vector<juce::String> labels;
    };

    struct ItemVisualState
    {
        bool         available = false;
        int          quantFrac = -2;
        juce::String value;
        juce::String sub;
        juce::Colour colour;
    };

    static std::vector<juce::Rectangle<int>> gridTiles (juce::Rectangle<int> area, int count, int gap);
    static juce::String shortHardwareName (const juce::String& name);

    bool itemShown (Item i) const noexcept;

    juce::SharedResourcePointer<y2k::sys::Sampler> sampler;
    bool         subscribed          = false;
    juce::uint32 subscribedMask_     = 0;
    double       subscribedInterval_ = 0.0;

    y2k::sys::Snapshot snap;
    juce::uint32       lastSerial = 0;

    std::array<float, numItems> shownFrac {};   // 动画中的显示值（0..1）
    std::array<float, numItems> targetFrac {};  // 最新采样对应的目标值（<0 = 不可用）
    std::array<bool,  numItems> enabled {};

    Style  style        = Style::cards;
    bool   perCore      = true;
    bool   infoBar      = true;
    bool   colourByLoad = true;
    bool   fahrenheit   = false;
    double intervalSec  = 1.0;
    double historySec   = 60.0;

    // 网络曲线的自动量程（bytes/s，按最近历史峰值平滑，避免跳变）
    float netScale = 256.0f * 1024.0f;

    // 悬停命中与局部脏区映射：最近一次绘制的 [项目 → 区域]、每卡子区域与信息条区域
    std::vector<std::pair<Item, juce::Rectangle<int>>> hitTiles;
    std::array<juce::Rectangle<int>, numItems> cardTileRect_ {};
    std::array<juce::Rectangle<int>, numItems> cardRingRect_ {};
    std::array<juce::Rectangle<int>, numItems> cardHistoryRect_ {};
    std::array<bool, numItems>                 cardHistoryCoresOnly_ {};
    juce::Rectangle<int> lastCoreRowRect_;
    juce::Rectangle<int> lastInfoBarRect_;

    // 1Hz 差分脏区基线（无中间缓动帧；仅当某项视觉状态确实变化时按独立矩形局部重绘）
    bool                 hasPaintedDirtyBaseline_ = false;
    juce::Rectangle<int> lastPaintedBounds_;
    Style                lastPaintedStyle_        = Style::cards;
    juce::uint32         lastPaintedEnabledMask_  = 0;
    juce::uint32         lastPaintedSubMask_      = 0;
    bool                 lastPaintedHasCores_     = false;
    bool                 lastPaintedHasBattery_   = false;
    bool                 lastPaintedInfoBar_      = false;
    bool                 lastPaintedPerCore_      = false;
    std::array<ItemVisualState, numItems> lastItemVisual_ {};
    juce::String         lastInfoBarText_;
    juce::uint64         lastCoreHash_            = 0;

    // Layer A：整块静态外壳 + 卡片底框 + 标题/分割线 + 环形未亮轨道/玻璃穹顶 + 横条未亮底槽
    juce::Image          staticBackdropImage_;
    juce::Rectangle<int> staticBackdropBounds_;
    float                staticBackdropScale_         = 0.0f;
    juce::uint32         staticBackdropAppearanceGen_ = 0;
    juce::uint32         staticBackdropFontGen_       = 0;
    int                  staticBackdropStyle_         = -1;
    juce::uint32         staticBackdropEnabledMask_   = 0;
    juce::uint32         staticBackdropSubMask_       = 0;
    bool                 staticBackdropInfoBar_       = false;
    bool                 staticBackdropPerCore_       = false;
    bool                 staticBackdropHasCores_      = false;
    bool                 staticBackdropHasBattery_    = false;

    // Layer B：每项动态环形表、历史曲线 & 每核占用条缓存（均在 1Hz 变化时重建，GPU 常驻零上传）
    std::array<CachedRingImg, numItems>    ringCache_ {};
    std::array<CachedHistoryImg, numItems> historyCache_ {};
    CachedCoreStripImg                     coreStripCache_;

    // Layer C：每项主读数 / 副读数 / 信息条文本本地位图缓存（不污染全局 staticTextCache）
    std::array<CachedTextBox, numItems> valueTextCache_ {};
    std::array<CachedTextBox, numItems> subTextCache_ {};
    CachedTextBox                       infoBarTextCache_;
    CompactLayoutCache                  compactLayoutCache_;

    mutable std::vector<float> histA, histB;

    int themeSubToken     = -1;
    int chromaRevealToken = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SystemMonitorModule)
};
