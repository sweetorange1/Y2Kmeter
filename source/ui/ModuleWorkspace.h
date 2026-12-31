#ifndef PBEQ_MODULE_WORKSPACE_H_INCLUDED
#define PBEQ_MODULE_WORKSPACE_H_INCLUDED

#include <JuceHeader.h>
#include <unordered_map>
#include "source/ui/LanguageDropdownBox.h"
#include "source/ui/NavigationFocus.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PresetAccordionPopup.h"

// ============================================================
// 为绕过 MSVC 同进程多文件编译时 include guard 串扰问题，
// 将 ModuleType / ModulePanel / ModuleWorkspace 合并到同一个头文件。
// 实现分别写在 ModulePanel.cpp 与 ModuleWorkspace.cpp 中。
// ============================================================

class ModuleWorkspace; // 前向声明（给 ModulePanel 的回调使用）

// Toybox（v3.0.0）前向声明：ModulePanel 只持 unique_ptr / 引用，不引入 ToyKit 完整头
struct ToyHit;
struct ToyContext;
class ToyDirector;
class ModuleToyState;

enum class ModuleType
{
    // 枚举序数从 1 起（保持既有各模块枚举值 1..25 不变，兼容性能计数表）。
    loudness = 1,
    oscilloscope,
    spectrum,
    phase,
    dynamics,

    // 细粒度拆分模块
    lufsRealtime,
    truePeak,
    oscilloscopeWave,
    phaseCorrelation,
    phaseBalance,
    dynamicsMeters,
    dynamicsDr,
    dynamicsCrest,

    // 持续滚动瀑布波形（复用 Oscilloscope 原始样本，后端零新增计算）
    waveform,

    // 模拟 VU 指针表（复用 Loudness 路的 RMS L/R，后端零新增计算）
    vuMeter,

    // 像素式实时频谱瀑布图（复用 Spectrum 路的 FFT 幅度，后端零新增计算）
    spectrogram,

    // 3D 频谱瀑布图（45° 俯视三维曲面效果，复用 Spectrum 路 FFT 幅度）
    spectrogram3d,

    // 声相指示（半圆雷达，复用 Oscilloscope 立体声样本，幅度驱动声像位置）
    stereoField,

    // 立体声频谱声像图（按频率对比 L/R，纵轴显示声像偏向）
    stereoMap,

    // VirtuPet 小宠物模块（独立模块，不走拖图逻辑）
    virtuPet,

    // Milkdrop WebGL 可视化模块（WebView 嵌入 Butterchurn 引擎）
    milkdrop,

    // 实时 BPM + 调性（v3.1）：后台线程分析 AnalyserHub 同一路 PCM
    tempoKey,

    // v2.9.9 补充：录音机（红点按钮录制 pre-gain 原始输入，32-bit float WAV）
    recorder,

    // v3.3：电脑状态（CPU / GPU / 温度 / 内存 / 显存 / 磁盘 / 网络 / 电池），
    //   数据来自 source/system/SystemStats 后台采集线程，不订阅 AnalyserHub
    systemMonitor,

    // v3.3：小工具（计算器 / 取色器 / 秒表 / 倒计时 / 音频换算 / 时钟 / 便签）
    utility,

    // 编织示波器（一体式滚动波形历史 + 可叠加多股编织示波器）
    wovenScope,

    // Experimental Module Lab candidates (branch exp/new-modules-lab)
    harmonicRoll,   // 27: Musical pitch piano roll / Circle of Fifths chroma wheel / tuner
    visualStage,    // 28: Unified multi-scene visual playground (Polar / Deck / Beat / Glyph)

    // Classic Winamp 2.x local music player with .wsz online skin store + magnetic Cover/ART deck (Standalone only)
    winampPlayer,   // 29

    // P05: Producer / DAW Screen-Recording Track Card nameplate (Standalone + VST3/AU)
    trackCard,      // 30
    liquidChrome,   // 31
    stereoSpeakers  // 32
};

juce::String getModuleDisplayName(ModuleType t);

// 类型 ↔ 字符串（用于布局持久化）
juce::String moduleTypeToString(ModuleType t);
ModuleType   stringToModuleType(const juce::String& s, bool* ok = nullptr);
inline bool  moduleTypeRequiresAlwaysFloating (ModuleType t) noexcept
{
    return t == ModuleType::winampPlayer || t == ModuleType::virtuPet;
}

// ------------------------------------------------------------
// ThemeSwatchBar —— 参考 Win XP 画图底部调色板样式的主题选择器
//   The swatches and the separate appearance selector reflect independent settings.
// ------------------------------------------------------------
class ThemeSwatchBar : public y2k::ui::NavigationControl<juce::Component>,
                       public juce::SettableTooltipClient
{
public:
    ThemeSwatchBar();
    ~ThemeSwatchBar() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    // The preview chip, colour label and selected palette name open the same editor.
    std::function<void()> onPreviewClicked;
    std::function<void()> onPreferredWidthChanged;
    void showStyleOptions (juce::Component* previewButton = nullptr, bool styleOnly = false);
    void refreshLabels();
    int getPreferredWidth (int barHeight) const;
    bool keyPressed (const juce::KeyPress&) override;
    int getVisibleSwatchCountForTest() const noexcept { return swatchCount_; }
    int getVisibleUserSwatchCountForTest() const noexcept { return userSwatchCount_; }
    bool isOverflowButtonVisibleForTest() const noexcept { return ! overflowRect_.isEmpty(); }
    juce::Rectangle<int> getChipBoundsForTest() const noexcept { return chip_; }
    juce::Rectangle<int> getNameBoundsForTest() const noexcept { return name_; }
    juce::Rectangle<int> getSwatchBoundsForTest (int index) const noexcept
    {
        return (index >= 0 && index < swatchCount_) ? swatches_[(size_t) index] : juce::Rectangle<int>();
    }
    juce::Rectangle<int> getUserSwatchBoundsForTest (int index) const noexcept
    {
        return (index >= 0 && index < userSwatchCount_) ? userSwatches_[(size_t) index] : juce::Rectangle<int>();
    }
    juce::Rectangle<int> getUserDividerBoundsForTest() const noexcept { return userDivider_; }
    juce::Rectangle<int> getOverflowBoundsForTest() const noexcept { return overflowRect_; }
    juce::Rectangle<int> getStyleBoundsForTest() const noexcept
    {
        return style_.isVisible() ? style_.getBounds() : juce::Rectangle<int>();
    }

private:
    static constexpr int kMaxVisibleUserSwatches = 6;
    static constexpr int kHitUserBase = 100;
    static constexpr int kHitOverflow = 200;

    int hitAt (juce::Point<int>) const;
    void showPresetOverflowMenu (juce::Rectangle<int> anchorLocal = {});
    struct StyleButton final : public y2k::ui::NavigationControl<juce::TextButton>
    {
        void paintButton (juce::Graphics&, bool, bool) override;
        void mouseDown (const juce::MouseEvent&) override;
    } style_;
    juce::Rectangle<int> chip_, name_, userDivider_, overflowRect_;
    std::array<juce::Rectangle<int>, 12> swatches_;
    std::array<juce::Rectangle<int>, kMaxVisibleUserSwatches> userSwatches_;
    int swatchCount_ = 0;
    int userSwatchCount_ = 0;
    int totalUserThemes_ = 0;
    int hoverHit_ = -2;
    int libToken_ = -1;
    int lastPreferredW_ = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ThemeSwatchBar)
};

// ------------------------------------------------------------
// HideChromeButton —— 隐藏/显示"白色底框+底部控制区"的按钮
//   - 显示态（chrome 可见）：按钮常驻 toolbar 右侧，完全不透明
//   - 隐藏态（chrome 隐藏）：鼠标离开按钮 → 半透明；悬停 → 不透明
// ------------------------------------------------------------
class HideChromeButton : public juce::Button
{
public:
    HideChromeButton();
    ~HideChromeButton() override = default;

    // dimWhenIdle=true 时：鼠标离开变半透明；鼠标悬停/按下变不透明
    // dimWhenIdle=false：始终完全不透明
    void setDimWhenIdle(bool shouldDim);
    bool getDimWhenIdle() const noexcept { return dimWhenIdle; }

    // 纯仪表隐藏态激活时高亮展示（用于浮层工具栏一眼辨识退出按钮）
    void setPureMeterActive (bool active) noexcept { if (pureMeterActive_ == active) return; pureMeterActive_ = active; repaint(); }
    bool isPureMeterActive() const noexcept { return pureMeterActive_; }

    void paintButton(juce::Graphics& g, bool isMouseOver, bool isButtonDown) override;

    void mouseEnter(const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

private:
    void updateAlpha();

    bool dimWhenIdle = false;
    bool pureMeterActive_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HideChromeButton)
};

// ------------------------------------------------------------
// 退役模块类型 → 存活模块类型 + 外观种子（v3.1 参数系统重构）
//   · 8 个被合并的 ModuleType 枚举值保留（枚举只追加不重排），但不再有对应的
//     ModulePanel 实现，也不再进"添加模块"菜单、不再被写出；
//   · 旧存档 / 旧预设里的退役类型字符串经 stringToModuleType 仍解析成退役枚举，
//     再由 Editor::createModule 调用本函数换成存活类型，并把 seed 作为"初始参数"
//     喂给 restoreModuleSpecificState —— 这样合并后的模块能用参数还原旧外观。
//   · 非退役类型原样返回，seed 保持无效。
// ------------------------------------------------------------
ModuleType resolveRetiredModuleType (ModuleType t, juce::ValueTree& seedOut);
bool       isRetiredModuleType (ModuleType t) noexcept;

// ------------------------------------------------------------
// ParamDef —— 模块控制面板里的一个参数（v3.1）
//   模块只需声明参数表 + 提供 getParamValue / setParamValue，面板控件、
//   布局、悬停提示、窄模块下的排布全部由 ModuleControlDrawer 统一生成。
//   值一律用 double 传递：choice = 选项下标，toggle = 0/1，slider = 实际值，
//   colour = 24-bit 0x00RRGGBB 整数。
// ------------------------------------------------------------
struct ParamDef
{
    enum class Kind { choice, toggle, slider, colour, text };

    juce::String id;                 // 稳定标识（同时用作存档键，改名即破坏兼容）
    juce::String label;              // 英文原文，显示时经 y2k::tr
    Kind         kind = Kind::toggle;
    juce::StringArray choices;       // choice：选项原文（经 y2k::tr）
    double minV = 0.0, maxV = 1.0, step = 0.0;
    double skewMid = 0.0;            // slider：>0 时把该值放在行程中点
    juce::uint32 defaultRgb = 0xFFFFFFu; // colour：默认 24-bit RGB（供恢复默认按钮使用）
    juce::String suffix;             // slider 数值后缀（如 " px/s"）
    juce::String placeholder;        // text：空内容占位提示（经 y2k::tr）
    int          maxLength = 80;     // text：最大字符数限制
    juce::String group;              // 分组标题（与上一项不同时画一条标题）
    juce::String tip;                // 悬停提示正文
    std::function<bool()> visibleIf; // 为空 = 恒可见
    std::function<juce::String(double)> valueToText; // slider：自定义显示文本（如最慢档显示 Freeze）
    std::function<double(const juce::String&)> textToValue; // slider：自定义解析文本

    static ParamDef choice (const juce::String& id, const juce::String& label,
                            const juce::StringArray& options, const juce::String& tip = {})
    {
        ParamDef d; d.id = id; d.label = label; d.kind = Kind::choice;
        d.choices = options; d.maxV = (double) juce::jmax (0, options.size() - 1);
        d.step = 1.0; d.tip = tip; return d;
    }
    static ParamDef toggle (const juce::String& id, const juce::String& label,
                            const juce::String& tip = {})
    {
        ParamDef d; d.id = id; d.label = label; d.kind = Kind::toggle; d.tip = tip; return d;
    }
    static ParamDef slider (const juce::String& id, const juce::String& label,
                            double lo, double hi, double step, const juce::String& suffix = {},
                            const juce::String& tip = {}, double skewMid = 0.0)
    {
        ParamDef d; d.id = id; d.label = label; d.kind = Kind::slider;
        d.minV = lo; d.maxV = hi; d.step = step; d.suffix = suffix; d.tip = tip;
        d.skewMid = skewMid; return d;
    }
    static ParamDef colour (const juce::String& id, const juce::String& label,
                            juce::uint32 defaultRgb24, const juce::String& tip = {})
    {
        ParamDef d; d.id = id; d.label = label; d.kind = Kind::colour;
        d.minV = 0.0; d.maxV = (double) 0xFFFFFFu; d.step = 1.0;
        d.defaultRgb = (defaultRgb24 & 0xFFFFFFu);
        d.tip = tip; return d;
    }
    static ParamDef text (const juce::String& id, const juce::String& label,
                          const juce::String& placeholder = {}, int maxLength = 80,
                          const juce::String& tip = {})
    {
        ParamDef d; d.id = id; d.label = label; d.kind = Kind::text;
        d.placeholder = placeholder; d.maxLength = juce::jlimit (4, 240, maxLength);
        d.tip = tip; return d;
    }

    ParamDef& in (const juce::String& g)              { group = g; return *this; }
    ParamDef& when (std::function<bool()> f)          { visibleIf = std::move (f); return *this; }
    ParamDef& format (std::function<juce::String(double)> toText,
                      std::function<double(const juce::String&)> fromText = {})
    {
        valueToText = std::move (toText);
        textToValue = std::move (fromText);
        return *this;
    }
};

class ModuleControlDrawer; // 定义见 ModulePanel 之后

// ------------------------------------------------------------
// 低频组件的整组件位图缓存（v3.4.x 性能，实现见 ModulePanel.cpp）
//   Editor GL 合成下，任何组件 repaint 都会让其矩形内的所有组件按 z 序重画。
//   低频组件（电脑状态、计算器、悬停提示……）一旦叠在每帧刷新的模块上，
//   就会被"陪着"每帧整块重画。挂上缓存后只有它自己失效的区域才重画进缓存，
//   被连带重绘时只需一次贴图。
//   · 仅 GL 合成目标启用；浮动窗口（CoreGraphics / Direct2D）照原路径绘制；
//   · 缓存是设备分辨率的软件 Image，不持有任何 GL 资源（GL 上下文重建安全）。
//   只适合自身刷新率低（≤ 约 20Hz）的组件；每帧自绘的组件挂上反而更慢。
// ------------------------------------------------------------
namespace y2k::ui
{
    void setGlSafeImageCache (juce::Component& c, bool enabled);
}

// ------------------------------------------------------------
// ModulePanel —— 所有分析模块的 Pink XP 像素窗口基类
// ------------------------------------------------------------
class ModulePanel : public juce::Component
{
public:
    explicit ModulePanel(ModuleType type);
    ~ModulePanel() override;

    // Local accent control for panels without a signal-specific palette.
    juce::Colour moduleAccent (juce::Colour themeColour, float t = 0.7f) const;
    void addAccentMenu (juce::PopupMenu&);
    ModuleType   getModuleType() const noexcept { return moduleType; }
    // The final entry of the primary style selector. The original enum remains
    // unchanged so old layouts and the rest of the parameter set keep their meaning.
    bool isThemeExclusive() const noexcept { return themeExclusive_; }
    void setThemeExclusive (bool enabled);
    // Layout generation owns undo. Change only the primary style, leaving metering and user data alone.
    void randomiseBaseStyle (juce::Random& rng, bool exclusive);
    virtual void themeExclusiveChanged() {}
    juce::String getModuleId()   const noexcept { return moduleId; }
    void setModuleId(const juce::String& id) { moduleId = id; }

    juce::String getTitleText() const { return titleText; }
    void setTitleText(const juce::String& s);

    // ---- 模块特定状态的序列化/反序列化（v1.8.4 持久化修复）----
    // 每个模块覆写 saveModuleSpecificState() 返回自己需要持久化的状态
    // （如 displayMode / channelMode / peakHoldEnabled 等），
    // restoreModuleSpecificState() 从存档恢复。
    // 默认实现返回空/无操作 → 不持久化任何状态 = 兼容旧行为及旧存档。
    virtual juce::ValueTree saveModuleSpecificState() const    { return {}; }
    virtual void restoreModuleSpecificState(const juce::ValueTree& state) { juce::ignoreUnused(state); }

    // 统一持久化入口（自动合入模块公共交互设置 toyInteract / toyEmojiBurst）
    juce::ValueTree savePersistentState() const;
    void            restorePersistentState (const juce::ValueTree& state);
    void            appendCommonStateTo    (juce::ValueTree& state) const;
    void            restoreCommonStateFrom (const juce::ValueTree& state);

    // ---- 模块控制面板（v3.1 参数系统）----
    //   标题栏的齿轮按钮点开后，在内容区顶部以"覆盖式抽屉"展开参数面板：
    //   · 抽屉盖在内容之上，不改变画布尺寸（Spectrogram 等改尺寸会清历史）；
    //   · 展开状态不进存档，加载后一律收起 = 只剩仪表内容；
    //   · 派生类在构造里 setControlPanelEnabled(true)，并覆写下面三个函数：
    //       buildParamDefs  —— 声明参数表（id 同时是存档键）
    //       getParamValue   —— 读当前值（choice=下标，toggle=0/1，slider=实际值）
    //       setParamValue   —— 写值（模块自己负责存档/重绘/订阅变更）
    //   · 参数在模块外部被改动（restore / 预设）后调用 refreshControlPanel() 同步控件。
    bool hasControlPanel() const noexcept { return controlPanelEnabled_ && ! bareMode_; }
    bool isControlPanelOpen() const noexcept { return controlPanelOpen_; }
    void setControlPanelOpen (bool open);
    void refreshControlPanel();
    // v3.5：撤回 / 重做定位反馈 —— 当撤回/重做作用于本模块内部设置或控制器，
    //       且对应选项面板当前未展开/未聚焦时，自动打开让用户一眼看到改回了什么。
    virtual void revealUndoTarget (const juce::String& focusHint);

    // 点空白处自动收起：关闭所有打开的抽屉。
    //   source / posInSource 是这次鼠标按下落在哪个组件、组件内坐标
    //   （点为 null 时无条件全关）；点在某个抽屉内部或某个齿轮按钮上时不关。
    static void closeOpenControlDrawers (const juce::Component* source,
                                         juce::Point<int>       posInSource);

    // 抽屉当前遮挡本面板的区域（模块本地坐标；外部展开或收起时为空）。
    juce::Rectangle<int> getControlDrawerBounds() const;

    // 供外部点击关闭判定：组件 c 是否就是本模块的设置面板或其子控件
    bool isComponentInControlDrawer (const juce::Component* c) const noexcept;

    // 外部弹出式设置面板的 3 级智能落位纯几何算法（工作区外部 → 桌面临时窗口 → 全屏角落兜底）
    struct ControlDrawerPlacement
    {
        enum class Host { workspace, desktop, insideOwner };
        Host                 host = Host::insideOwner;
        juce::Rectangle<int> bounds;   // workspace 本地 / 屏幕 / owner 本地坐标
    };

    static ControlDrawerPlacement computeControlDrawerPlacement (
        bool isFloating,
        juce::Rectangle<int> ownerInWorkspace,
        juce::Rectangle<int> workspaceCanvas,
        const std::vector<juce::Rectangle<int>>& otherModulesInWorkspace,
        juce::Rectangle<int> ownerOnScreen,
        juce::Rectangle<int> screenWorkArea,
        juce::Rectangle<int> ownerContentLocal,
        int prefW, int minW, int maxW, int gap, int minH,
        const std::function<int(int)>& heightForWidth);

    // 窗口/工作区尺寸变化时，重新定位所有已打开的外部设置面板
    static void relayoutOpenControlDrawers();

    // 返回当前打开的窗口内设置面板在 target 坐标系下的矩形（用于 ToyOverlay 避让裁剪）
    static juce::Rectangle<int> getOpenInWindowDrawerBoundsIn (const juce::Component& target);

    static constexpr const char* kParamToyInteract   = "toyInteract";
    static constexpr const char* kParamToyEmojiBurst = "toyEmojiBurst";

    virtual void         buildParamDefs (std::vector<ParamDef>& out) const { juce::ignoreUnused (out); }
    virtual double       getParamValue  (const juce::String& id) const     { juce::ignoreUnused (id); return 0.0; }
    virtual void         setParamValue  (const juce::String& id, double v) { juce::ignoreUnused (id, v); }
    virtual juce::String getParamText   (const juce::String& id) const     { juce::ignoreUnused (id); return {}; }
    virtual void         setParamText   (const juce::String& id, const juce::String& text) { juce::ignoreUnused (id, text); }

    // 控制抽屉统一调用：自动追加全模块通用的「Interact（互动）」页签参数
    void         buildFullParamDefs (std::vector<ParamDef>& out) const;
    double       getFullParamValue  (const juce::String& id) const;
    void         setFullParamValue  (const juce::String& id, double v);
    juce::String getFullParamText   (const juce::String& id) const;
    void         setFullParamText   (const juce::String& id, const juce::String& text);

    // v3.7.3：模块设置面板统一「还原默认」与「美学智能随机」接口 + 双击内容区快捷打开守卫
    void         captureFactoryParamDefaultsIfNeeded();
    virtual void resetToDefaultSettings();
    virtual void randomizeSettings (juce::Random& rng);
    void         randomizeSettings();
    virtual bool canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const
    {
        juce::ignoreUnused (panelPos);
        return true;
    }
    virtual void onResetExtraDefaults() {}
    ModuleControlDrawer* getControlDrawerForTest() const noexcept { return controlDrawer_.get(); }

    // 模块级互动开关（默认开启 Toybox 互动、默认关闭点击弹 Emoji；随布局/预设持久化；壁纸模式下全局静默禁用互动）
    bool isToyInteractionEnabled() const noexcept { return toyInteractionEnabled_ && ! PinkXP::isWallpaperRuntimeActive(); }
    void setToyInteractionEnabled (bool enabled);
    bool isToyEmojiBurstEnabled() const noexcept { return toyEmojiBurstEnabled_; }
    void setToyEmojiBurstEnabled (bool enabled);

    // 下发当前插件 CPU 占用率（[0..1]），UI 线程调用；
    //   改变足够大时会触发右下角小字区域的局部 repaint。
    void setCpuLoad (float load01) noexcept;

    // ---- Toybox（v3.0.0）模块内互动接口（§11.2）----
    //   toyAccepts：命中点是否落在内容区（默认排除标题栏/边缘/关闭/弹出按钮）。
    //   toyHitTest：命中元素（默认无 → 走通用兜底 §8.5）。
    //   toyPoke   ：执行玩法（默认空实现，旧模块零改动可编译）。
    virtual bool toyAccepts (juce::Point<int> panelPos) const;
    virtual bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const;
    virtual void toyPoke    (const ToyHit& hit, ToyContext& ctx);
    virtual bool paintsToyOverlayInChildView() const noexcept { return false; }
    virtual void invalidateToyDirtyRect (juce::Rectangle<int> area) { repaint (area); }

    // 模块内互动状态（懒创建 unique_ptr；仅被点击过的面板才分配，§7）
    std::unique_ptr<ModuleToyState> toyState;

    // 内容区（供 Toybox 裁剪 / 命中，公开只读）
    juce::Rectangle<int> getContentBounds() const;

    // ---- 悬停提示（HoverHelp，见 source/ui/HoverHelp.h）----
    //   Y2KTooltipWindow 发现鼠标落在本面板（或其没有自带文案的子组件）上时，
    //   以面板本地坐标调用本函数取说明文字。
    //   · text：文案（"标题\n正文"），为空表示此处不显示提示；
    //   · contentZone：true = 仪表内容区 —— 需鼠标静止一会儿才出现、移动即收起，
    //     避免挡住频谱 / 波形等模块自己的悬停读数。
    //   默认实现：关闭 / 弹出按钮 → 按钮说明；标题栏 → 模块说明 + 操作提示；
    //   其余 → 模块说明（contentZone）。自绘按钮的模块（Milkdrop / Recorder /
    //   VirtuPet）覆写后先判自己的按钮，未命中再回落到基类。
    struct HoverHelp
    {
        juce::String text;
        bool contentZone = false;
    };
    virtual HoverHelp getHoverHelp (juce::Point<int> localPos) const;

    // 该模块是否自己用原生窗口绘制悬停提示（目前仅 macOS Milkdrop：控制栏是
    //   独立顶层 NSWindow 且覆盖整个内容区，Editor 的提示窗口在它上面既会被
    //   遮挡也不会被 JUCE 的定时器刷新）。返回 true 时 Y2KTooltipWindow 不再
    //   为它出提示，改由模块自己轮询绘制。
    virtual bool usesNativeOverlayTips() const { return false; }

    // 统一拦截模块 repaint 请求（用于性能计数）
    void repaint();
    void repaint(juce::Rectangle<int> area);
    // 清除跨父容器迁移 / GL 接管切换时的待重绘合并守卫，避免 repaint 被吞 120ms
    void resetRepaintCoalescing() noexcept;
    void forceRepaintImmediate();

    // 逐帧数据刷新专用重绘（onFrame / 弹道推进等高频路径使用）：
    //   只失效 getFrameRepaintBounds() 返回的"随帧变化"区域，外壳 / 标题栏 /
    //   按钮等静态 chrome 不再每帧重新光栅化（mac 上标题栏文字逐帧塑形 +
    //   逐 glyph 绘制曾是 GL 线程 CPU 的最大热点）。
    //   结构性变化（尺寸 / 主题 / 标题 / 按钮状态）仍应调用 repaint()。
    void repaintFrameContent();

    // 悬停标尺等"跟随鼠标"的高频局部重绘入口：
    //   鼠标事件频率由硬件回报率决定（高回报率鼠标拖拽可达数百 Hz），浮动态下
    //   每次都会触发消息线程上的 CPU 软件光栅化。此入口只失效传入区域，并在
    //   浮动态按 floatingRepaintHz 与逐帧重绘共享同一个预算（嵌入态下等价于
    //   repaint(area)，行为不变）。
    void repaintHover (juce::Rectangle<int> area);

    // 浮动态重绘上限（Hz）：
    //   无独立 GL 的软件浮窗（如 Steam Overlay 单 GL 兼容模式）下，悬停事件已独立走
    //   hoverRepaintThrottled() 限流，逐帧刷新提至 60 Hz 以对齐主流 60/120 Hz 屏幕 VBlank，
    //   避免旧 30 Hz (33 ms) 与 60 Hz 整数毫秒截断打拍造成 20/30 FPS 明显卡顿。
    static constexpr int floatingRepaintHz = 60;

    // 模块是否处于"可见且在父容器可视区域内"状态（用于 onFrame/重绘裁剪）
    bool isVisuallyActiveInWorkspace() const noexcept;

    void setMinSize(int w, int h) noexcept { minW = w; minH = h; }
    int  getMinWidth()  const noexcept { return minW; }
    int  getMinHeight() const noexcept { return minH; }

    // ------------------------------------------------------------------
    // 每个模块的"默认大小"（用于首次加入到 Workspace / 拖入预览 / 预设 1
    // 默认布局 seed）。派生类在构造里调用 setDefaultSize(w,h) 给出自己
    // 期望的出生尺寸；若不调用则沿用下方默认值（320×220，与历史行为一致）。
    // 这个尺寸与 minSize 是独立的两个概念：
    //   · minSize  = 用户能把模块缩到多小（统一 50×50）
    //   · default  = 模块刚生成时的开局尺寸（每个模块各自按网格给定）
    // ------------------------------------------------------------------
    void setDefaultSize (int w, int h) noexcept { defaultW = w; defaultH = h; }
    int  getDefaultWidth()  const noexcept { return defaultW; }
    int  getDefaultHeight() const noexcept { return defaultH; }

    // 弹出/停靠状态管理（由 ModuleWorkspace / FloatingModuleWindow 调用）
    // v2.9.4：改为 virtual —— GlDirectModuleBase 浮动态需复位 GL 接管标志
    virtual void setFloating(bool floating);
    bool isFloating() const noexcept { return isFloating_; }
    // 是否由用户主动点击脱离按钮脱离（true = 主动脱离，拖入主界面仅吸附不自动停靠；
    //   false = 拖出画布自动脱离，拖回主界面松手自动切回非脱离态）
    void setManuallyDetached (bool manual) noexcept { manuallyDetached_ = manual; }
    bool isManuallyDetached() const noexcept { return manuallyDetached_; }
    bool shouldAutoDockOnWorkspaceDrop() const noexcept
    {
        return isFloating_ && ! manuallyDetached_ && ! requiresAlwaysFloating();
    }
    void setFloatingGlHosted(bool hosted) noexcept { floatingGlHosted_ = hosted; }
    bool isFloatingGlHosted() const noexcept { return floatingGlHosted_; }
    void setFloatingLayoutLocked(bool locked) noexcept;
    bool isFloatingLayoutLocked() const noexcept { return floatingLayoutLocked_; }
    void setPopOutEnabled(bool enabled) noexcept;
    bool isPopOutEnabled() const noexcept { return popOutEnabled_; }

    // 裸模式：隐藏卡片外壳（标题栏/边框/关闭/弹出按钮），内容区铺满整个面板。
    // 仅 milkdrop-only 插件变体使用。
    void setBareMode (bool bare) noexcept
    {
        if (bareMode_ == bare) return;
        bareMode_ = bare;
        syncPanelBackdropState (false);
        repaint();
    }
    bool isBareMode() const noexcept { return bareMode_; }

    // 纯仪表隐藏模式（由控制台最右侧 Hide/Show 按钮驱动）：
    //   · 隐藏模块卡片外框、标题栏及关闭/弹出/齿轮按钮；
    //   · 内部仪表内容区放大铺满整个面板（getContentBounds() == getLocalBounds()），覆盖原标题栏；
    //   · 自动收起已展开的控制抽屉并中止进行中的拖拽/缩放，配合锁定禁止调整模块大小。
    void setMeterOnlyMode (bool enabled);
    bool isMeterOnlyMode() const noexcept { return meterOnlyMode_; }
    bool isPanelChromeHidden() const noexcept
    {
        return bareMode_ || meterOnlyMode_ || usesCustomFramelessChrome();
    }

    // 自定义无框外壳模式（如独立 Winamp 多子窗磁吸模块）：
    //   · 跳过通用 ModulePanel 卡片边框/标题栏/绿幕实色遮罩，内容区即全组件区域；
    //   · 保持 hasControlPanel() 与外部设置抽屉完整可用（不同于仅限 milkdrop-only 的 bareMode_）；
    //   · 工作区保留精确集群像素宽高 (w, h)，并尊重子类 L 形 / region.txt 的 hitTest()。
    virtual bool usesCustomFramelessChrome() const noexcept { return false; }

    // 永久脱离（独立置顶浮窗）模式（如 Winamp 播放器）：
    //   · 添加/恢复时一律以置顶独立浮窗形态存在，绝不嵌入主工作区 canvas；
    //   · 禁止任何入口停靠回工作区（防止用户切回非脱离态后找不到窗口无法停播音乐）。
    virtual bool requiresAlwaysFloating() const noexcept { return false; }
    virtual void setDockedInLayout (bool) noexcept {}

    // ------------------------------------------------------------------
    // 软件绘制目标标志（macOS 崩溃修复）
    //   某些流程会把整个组件树渲染到一张"软件 Image"里 —— 典型场景是添加
    //   模块菜单的 hover 预览（Component::createComponentSnapshot）。此时
    //   paint() 依然运行在 GL 渲染线程上、OpenGLContext::getCurrentContext()
    //   也非空，但真正的绘制目标是 CoreGraphics 软光栅上下文。
    //   OpenGLImageType 的 Image 无法被这条路消费：juce_CoreGraphicsContext_mac.mm
    //   会把 OpenGL 纹理 Image 的 BitmapData（负 lineStride + 末行指针）直接
    //   交给 CFDataCreate 整块拷贝 → macOS 下必然越界读（_platform_memmove
    //   崩溃）。Windows 的软件光栅器按行取值，所以没有这个现象。
    //   调用方在进入这类离屏软件绘制前置位，模块据此回避 GL 纹理 Image。
    // ------------------------------------------------------------------
    void setSoftwarePaintTarget(bool isSoftware) noexcept { softwarePaintTarget_ = isSoftware; }
    bool isSoftwarePaintTarget() const noexcept { return softwarePaintTarget_; }

    // ---- v3.0.1 诊断：组件重绘 / 合成计数（只在消息线程读写）----
    //   用来定位"GL 内容（Milkdrop 视频）永久压住组件"这一类问题：
    //   GL 每帧都会写后缓冲，但 JUCE 只有在存在组件脏区时才重新合成组件层。
    struct DiagPaintCounters
    {
        juce::uint32 paints    = 0;   // paintOverChildren 真正执行（= 组件层被合成）
        juce::uint32 issued    = 0;   // 真正向 JUCE 请求了重绘
        juce::uint32 coalesced = 0;   // 被合并守卫丢弃
        juce::uint32 skipped   = 0;   // 因不可见 / 不在工作区被跳过
        double       paintMs   = 0.0; // 窗口内 paint()+子组件 累计耗时（仅诊断开启时）
    };
    DiagPaintCounters diagTakePaintCounters() noexcept;

    std::function<void(ModulePanel&)> onBoundsChangedByUser;
    std::function<void(ModulePanel&)> onBoundsWheelResized; // Ctrl + 滚轮快捷缩放（合并单步撤回）
    std::function<void(ModulePanel&)> onBoundsDragging;   // 拖拽过程中持续回调（吸附预览用）
    // 嵌入态拖拽标题栏时鼠标完全移出工作区模块显示区 → 请求无缝自动脱离为独立浮窗
    //   参数：(panel, grabOffsetInPanel, mouseScreenPos)
    std::function<void(ModulePanel&, juce::Point<int>, juce::Point<int>)> onDragOutDetachRequested;
    // 浮动态拖拽标题栏移动中 / 松手结束 → 驱动主工作区吸附预览、吸附落位或自动停靠回工作区
    std::function<void(ModulePanel&, juce::Point<int>)> onFloatingDragMove;
    std::function<void(ModulePanel&, juce::Point<int>)> onFloatingDragEnd;
    std::function<void(ModulePanel&)> onCloseClicked;
    // v3.5：模块即将改变外部/异步状态（如 MilkDrop 预设/着色/效果）前调用，供 workspace 捕获精确的变更前快照
    std::function<void(ModulePanel&)> onWillChangeParamByUser;
    // v3.1：用户通过控制面板改了某个参数（workspace 订阅 → 触发布局存档与撤回记录）
    std::function<void(ModulePanel&)> onParamChangedByUser;
    // v3.5：连续滑块拖拽结束 → 通知 workspace 断开撤回合并窗口，确保下一次拖动单独成步
    std::function<void(ModulePanel&)> onParamGestureEnded;
    void setLastChangedParamCoalesceKey (const juce::String& key) { lastChangedParamCoalesceKey_ = key; }
    const juce::String& getLastChangedParamCoalesceKey() const noexcept { return lastChangedParamCoalesceKey_; }
    void setLastChangedParamActionLabel (const juce::String& label) { lastChangedParamActionLabel_ = label; }
    const juce::String& getLastChangedParamActionLabel() const noexcept { return lastChangedParamActionLabel_; }
    void setLastChangedParamFocusHint (const juce::String& hint) { lastChangedParamFocusHint_ = hint; }
    const juce::String& getLastChangedParamFocusHint() const noexcept { return lastChangedParamFocusHint_; }
    std::function<void(ModulePanel&)> onBroughtToFront;
    std::function<void(juce::PopupMenu&)> onPopulateBackdropMenu; // Winamp and VirtuPet own their context menus.
    std::function<void(ModulePanel&, juce::Point<int> localPos)> onRightClick;  // 右键模块任意位置 → 弹出添加菜单
    std::function<void(ModulePanel&)> onPopOutClicked;  // 弹出/停靠按钮被点击
    // v3.0.1：抬头（标题栏空白区）双击
    //   · 嵌入式 → 工作区内最大化 / 恢复（不覆盖其它模块）
    //   · 浮动态 → 浮动窗口伪全屏 / 恢复（由 Editor 接管）
    std::function<void(ModulePanel&)> onTitleDoubleClicked;

    void paint(juce::Graphics& g) override;
    // CPU 小字绘制在所有子组件之上（部分模块的子组件会填满整个
    // 内容区，paint() 里绘制的文本会被子组件后续绘制覆盖）。
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void moved() override;
    void parentHierarchyChanged() override;
    void childrenChanged() override;
    void mouseEnter(const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    // Ctrl + 滚轮快捷缩放当前模块（Winamp 可覆写改为连续缩放渲染倍率；默认等比缩放窗口边界）
    virtual bool handleCtrlWheelResize (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel);

    // Alt + 左键拖动任意模块（等价于拖动标题栏）状态查询与测试钩子
    //   testOverride: 0 = 真实硬件键；1 = 强制按下；-1 = 强制抬起
    bool isAltMoveDragging() const noexcept { return altMoveDragging_; }
    static void setAltDragTestOverride (int mode) noexcept;
    static void setCtrlWheelTestOverride (int mode) noexcept;
    static bool isCtrlWheelModifierDown (juce::ModifierKeys mods) noexcept;

    // 统一边缘缩放 / 外壳指针状态查询（单源真理，供派生模块与 ToyDirector 避让边界缩放热区）：
    //   · isResizeEdgePoint：当前坐标是否命中有效的模块边界缩放热区（与 mouseMove/mouseDown 口径 100% 一致）；
    //   · isPanelChromePointerActive：基类 ModulePanel 是否已接管本次按下/拖拽（边缘缩放、标题栏/Alt 移动或标题栏按钮）。
    bool isResizeEdgePoint (juce::Point<int> localPos) const noexcept;
    bool isPanelChromePointerActive() const noexcept;

protected:
    virtual void paintContent(juce::Graphics& g, juce::Rectangle<int> contentBounds);
    virtual void layoutContent(juce::Rectangle<int> contentBounds) { juce::ignoreUnused(contentBounds); }

    // v2.9.3：外壳（drawRaised）填充色。GL 直渲染接管内容区的模块（如
    //   Spectrogram3D）覆写返回 transparentBlack，组件缓存的内容区保持透明，
    //   透出 FBO 0 上 GL 直画的内容（与 MilkdropModule 覆写 paint() 同理，
    //   只是用钩子避免整段复制标题栏/按钮绘制代码）。
    //   实现位于 ModulePanel.cpp。
    virtual juce::Colour getShellFillColour() const;

    // 非抠像/非透明外壳下，paintContent() 是否用不透明像素 100% 铺满 contentBounds：
    //   返回 true 时，ModulePanel::paint() 会自动挖除或整段跳过 contentBounds 背后的
    //   PinkXP::drawRaised 渐变底板（消除 Chrome/Glass/Modern 大面板的双重全区过绘）。
    virtual bool contentCoversBoundsOpaquely (juce::Rectangle<int> contentBounds) const noexcept;

    // repaintFrameContent() 的失效区域：默认整个内容区；GL 直渲染模块接管后
    //   仅为画布（overlay 绘制范围），见 GlDirectModuleBase。
    virtual juce::Rectangle<int> getFrameRepaintBounds();

    // 绿幕风格（PinkXP::isChromaKeySkin）下保留的"数据画布"（模块本地坐标）：
    //   未悬停时画布以外一律盖成纯绿；返回空 = 本模块不支持绿幕，整块纯绿。
    //   支持的模块（Milkdrop / 示波器 / 波形 / 频谱 / 语谱图 / 3D 语谱 / 响度）
    //   覆写返回自己的画布，并在画布内自行把背景画成纯绿、跳过网格 / 刻度 / 图例。
    virtual juce::Rectangle<int> getChromaKeyCanvas() { return {}; }

public:
    // 供 ModuleWorkspace 遮挡剔除查询的公开只读入口（转发到受保护的虚钩子）。
    bool coversContentBoundsOpaquely (juce::Rectangle<int> contentBounds) const noexcept
    {
        return contentCoversBoundsOpaquely (contentBounds);
    }
    void clearLiveResizeSprites() noexcept;

    juce::Rectangle<int> getTitleBarBoundsForTest() const      { return getTitleBarBounds(); }
    juce::Rectangle<int> getCloseButtonBoundsForTest() const   { return getCloseButtonBounds(); }
    juce::Rectangle<int> getPopOutButtonBoundsForTest() const  { return getPopOutButtonBounds(); }
    juce::Rectangle<int> getControlButtonBoundsForTest() const { return getControlButtonBounds(); }

protected:
    juce::Rectangle<int> getCloseButtonBounds() const;
    juce::Rectangle<int> getPopOutButtonBounds() const;  // 弹出/停靠按钮边界
    virtual juce::Rectangle<int> getControlButtonBounds() const; // 控制面板（齿轮）按钮边界
    juce::Rectangle<int> getTitleBarBounds()   const;

    // 与 ModulePanel::mouseDown 一致的置顶逻辑（供自管鼠标交互的无框模块复用）
    void bringModuleToFront();
    bool isLayoutLockedInHost() const noexcept;

    // 派生类在构造里调用：声明本模块有控制面板（标题栏出现齿轮按钮）
    virtual void onAccentPaletteChanged (int) {}
    void setControlPanelEnabled (bool enabled) noexcept;

    // 派生类可覆写：关闭模块互动时立刻中止正在进行的按住慢放/冻结/弹琴/拖拽等交互
    virtual void onToyInteractionEnabledChanged (bool enabled) { juce::ignoreUnused (enabled); }

    // 派生类可覆写：切换纯仪表隐藏模式时隐藏/恢复内部非仪表控件并立即刷新缓存/GL 快照
    virtual void onMeterOnlyModeChanged (bool enabled) { juce::ignoreUnused (enabled); }

    juce::String titleText;  // 模块标题文字（protected，子类 paint() 可读取）

    // 按钮状态标志（protected，子类自定义 paint 时需读取 hover/press 状态）
    bool closeButtonHovered = false;
    bool closeButtonPressed = false;
    bool popOutButtonHovered_ = false;
    bool popOutButtonPressed_ = false;
    bool controlButtonHovered_ = false;
    bool controlButtonPressed_ = false;

private:
    enum class Edge { none, left, right, top, bottom, topLeft, topRight, bottomLeft, bottomRight };

    Edge detectEdge(juce::Point<int> pos) const;
    void updateCursorFor(Edge e);
    void layoutControlDrawer();
    void syncAltDragShieldOrderAndBounds();
    void clearTitleButtonHoverStates();
    void startMoveDragSession (const juce::MouseEvent& panelEvent, bool fromAltDrag);
    void beginAltMoveDrag (const juce::MouseEvent& panelEvent);

    // Alt + 左键全局抓取层：仅在按住 Alt（或正在进行 Alt 拖动）时响应 hitTest，
    //   拦截一切内部子控件与派生类交互，直接以与标题栏完全一致的方式移动模块。
    class AltDragShield;
    std::unique_ptr<AltDragShield> altDragShield_;
    bool reorderingAltDragShield_ = false;
    bool altMoveDragging_         = false;

    // ------------------------------------------------------------
    // bug1：点击模块"内部"也要置顶
    //   · 只点外框 / 标题栏时事件落在面板自己身上 → mouseDown 里的
    //     toFront + onBroughtToFront 正常执行；
    //   · 点到内部子组件（小工具模块的计算器按钮 / 便签输入框、Milkdrop
    //     控制栏、抽屉控件……）时事件被子组件吃掉，面板收不到 mouseDown，
    //     于是模块不会被提到最前，也不会通知 workspace 取消图片聚焦 /
    //     重排贴纸与 VirtuPet。
    //   · 这里给面板挂一个"深层鼠标监听"（wantsEventsForAllNestedChildComponents）：
    //     凡是落在本面板子组件上的按下，都补一次置顶；面板自身的点击由
    //     mouseDown 处理，监听里显式跳过，避免重复执行。
    //   · 只用 toFront(false)：子组件（例如便签 TextEditor）需要保留键盘焦点。
    // ------------------------------------------------------------
    struct ChildClickToFront : public juce::MouseListener
    {
        explicit ChildClickToFront (ModulePanel& p) noexcept : panel (p) {}
        void mouseDown (const juce::MouseEvent& e) override;
        void mouseDoubleClick (const juce::MouseEvent& e) override;
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
        ModulePanel& panel;
    };

    void bringToFrontFromChildClick();
    bool tryHandleCtrlWheelEvent (const juce::MouseEvent& e,
                                  const juce::MouseWheelDetails& wheel,
                                  bool fromChildListener);

    ChildClickToFront childClickToFront { *this };

    // Ctrl + 滚轮事件去重（避免面板自身 mouseWheelMove 与深层监听器重复触发）与连续缩放会话
    bool                 directWheelHandledPendingListener_ = false;
    juce::Time           lastHandledDirectWheelTime_;
    juce::Component*     lastHandledDirectWheelOrigin_      = nullptr;
    juce::Rectangle<int> wheelResizeExpectedBounds_;
    double               wheelResizeExactW_                 = 0.0;
    double               wheelResizeExactH_                 = 0.0;
    juce::uint32         wheelResizeLastMs_                 = 0;

    bool controlPanelEnabled_   = false;
    bool controlPanelOpen_      = false;
    bool toyInteractionEnabled_ = true;
    bool toyEmojiBurstEnabled_  = false;
    juce::String lastChangedParamCoalesceKey_;
    juce::String lastChangedParamActionLabel_;
    juce::String lastChangedParamFocusHint_;
    std::unique_ptr<ModuleControlDrawer> controlDrawer_;

    struct FactoryDefaultParam
    {
        juce::String id;
        double       value = 0.0;
    };
    std::vector<FactoryDefaultParam> factoryParamDefaults_;
    bool                             factoryDefaultsCaptured_ = false;

    bool usesAccentPalette() const noexcept;
    int accentPaletteIndex_ = 0;
    bool themeExclusive_ = false;
    ModuleType   moduleType;
    juce::String moduleId;

    // 模块最小尺寸默认 6464（= 1 个大格 / 88 个小方格，每小方格 8 像素）。
    //    之前默认 160120 会在 HorizontalStrip 预设下把窗口的可用 canvas
    //     撑得比实际给出的 slot 还大，导致模块越过底部 toolbar，把
    //     Hide / Source / FPS / ThemeBar 等控件盖住。
    //    统一降到 6464 后，任何子模块只要自己不再显式 setMinSize 到更大，
    //     都能被缩到一个大格；牺牲是极小尺寸下文字会挤压甚至溢出，
    //     这是用户明确接受的代价（换取"永远不遮挡 toolbar"的确定性）。
    int minW = 64;
    int minH = 64;

    // 默认出生尺寸（每个派生模块通过 setDefaultSize 覆盖）。
    // 320×220 是历史上 Workspace 使用的共享默认值，此处作为
    // "派生类没显式声明" 时的后备兜底。
    int defaultW = 320;
    int defaultH = 220;

    static constexpr int closeButtonSize = 16;
    static constexpr int popOutButtonSize = 16;
    static constexpr int edgeHotSize     = 8;

protected:
    bool floatingDragMoved_ = false;
    juce::Rectangle<int> floatingDragStartHostBounds_;
    juce::Point<int> dragGrabOffsetInPanel_;

private:
    bool bareMode_ = false;        // 裸模式：隐藏卡片外壳（milkdrop-only 变体）
    bool meterOnlyMode_ = false;   // 纯仪表隐藏模式：隐藏模块外框与抬头，仪表内容放大铺满整块面板
    bool softwarePaintTarget_ = false; // 当前绘制目标是软件 Image（快照/预览），禁用 GL 纹理 Image
    bool isFloating_ = false;      // 当前是否处于浮动窗口态
    ModuleWorkspace* hostWorkspace_ = nullptr; // parentHierarchyChanged 时缓存的父工作区（零 RTTI）
    bool manuallyDetached_ = false; // 是否由用户点击脱离按钮主动脱离
    bool floatingLayoutLocked_ = false; // 浮动窗口态下由 Editor 下发的全局布局锁定状态
    bool popOutEnabled_ = true;    // 弹出按钮是否可用（插件模式下由 workspace 关闭）

    // 浮动窗口拖拽器（模块脱离到独立窗口后，标题栏拖拽 = 移动顶层窗口）
    juce::ComponentDragger floatingWindowDragger_;

    // 右下角 CPU 小字（单位：%，已从 [0..1] 乘 100）
    float cpuPercent = 0.0f;
    juce::Rectangle<int> getCpuLabelBounds() const;

    bool pendingFullRepaint = false;
    bool pendingAreaRepaint = false;
    juce::Rectangle<int> pendingRepaintArea;
    // 上一次"待重绘"标记的发起时刻（ms）。用于自愈：
    //   若 JUCE 丢弃了那一次 damage（最小化/恢复、窗口被遮挡、DPI 切换、移动窗口
    //   等），标记会永久停在 true，此后所有 repaint() 都被合并掉 —— 该模块矩形内
    //   再也不会重新合成组件层，GL 内容（Milkdrop 视频 / GL 直渲染）就会"永远
    //   压在所有组件之上"，且表现为永久性。见 ModulePanel::repaint()。
    juce::uint32 pendingRepaintStampMs = 0;

    // 浮动态重绘限流时间戳（仅无 GL 回退态生效；独立 GL 浮窗由 floatingGlHosted_ 解除 30Hz 限流）
    juce::uint32 lastFloatingRepaintMs = 0;
    bool floatingGlHosted_ = false;
    bool floatingRepaintThrottled() noexcept;

    // 悬停标尺局部重绘限流（与 floatingRepaintThrottled 解耦，避免影响逐帧刷新）
    juce::uint32 lastHoverRepaintMs_ = 0;
    bool hoverRepaintThrottled() noexcept;

    // 悬停重绘被限流时的"补齐"状态：快速拖拽停下后必须在节流窗口结束时补一次，
    //   否则十字线/读数会停在上一帧的位置（最后一次鼠标事件被丢弃）。
    juce::Rectangle<int> pendingHoverArea_;
    bool hoverCatchUpScheduled_ = false;

    // 诊断计数（见 DiagPaintCounters）
    juce::uint32 diagPaints = 0, diagIssued = 0, diagCoalesced = 0, diagSkipped = 0;
    double diagPaintStartMs = 0.0, diagPaintMsAccum = 0.0;   // paint()+子组件 耗时累计（仅诊断开启时）

    enum class DragMode { none, move, resize };
    DragMode dragMode = DragMode::none;
    Edge     resizeEdge = Edge::none;
    bool     isDraggingFloatingWindow_ = false;  // 浮动态：是否从标题栏启动了窗口拖拽

    juce::Point<int>     dragStartMouse;
    juce::Rectangle<int> dragStartBounds;

    struct PanelChromaState;
    std::unique_ptr<PanelChromaState> chromaState_;
    void syncPanelBackdropState (bool forceRepaint);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ModulePanel)
};

// ------------------------------------------------------------
// PalettePanel —— 调色面板（调色板重构，替换旧 CustomThemePicker）
//   完整类定义在 source/ui/palette/PalettePanel.h；这里仅前向声明，
//   ModuleWorkspace 用 unique_ptr 持有，避免把面板实现拖进公共头。
// ------------------------------------------------------------
class PalettePanel;

// ------------------------------------------------------------
// ModuleWorkspace —— 模块拖拽/停靠/吸附工作区
// ------------------------------------------------------------
class ModuleWorkspace : public juce::Component,
                        public juce::FileDragAndDropTarget
{
public:
    ModuleWorkspace();
    ~ModuleWorkspace() override;

    using ModuleFactory = std::function<std::unique_ptr<ModulePanel>(ModuleType)>;
    void setModuleFactory(ModuleFactory f) { factory = std::move(f); }

    void setAvailableModuleTypes(juce::Array<ModuleType> types) { availableTypes = std::move(types); }
    const juce::Array<ModuleType>& getAvailableModuleTypesForTest() const noexcept { return availableTypes; }

    ModulePanel& addModule(std::unique_ptr<ModulePanel> panel, bool autoPosition = true);
    ModulePanel* addModuleByType(ModuleType t);

    void removeModule(ModulePanel& panel);

    // ======================================================
    // 模块弹出 / 停靠（Standalone 模式下将模块脱离到独立浮动窗口）
    //   · popOutModule：从 OwnedArray 中取出（不 delete），返回裸指针给调用方；
    //     同时保存模块在 workspace 中的原始位置，供后续 dockModule 还原。
    //   · dockModule：将之前弹出的模块重新加入 OwnedArray 并恢复原始位置。
    //   · popOutEnabled：控制所有模块标题栏弹出按钮的可见性（插件模式下设为 false）。
    // ======================================================
    void setPopOutEnabled (bool enabled);
    bool isPopOutEnabled() const noexcept { return popOutEnabled_; }
    void setPluginHostMode (bool isHost) noexcept { pluginHostMode_ = isHost; }
    bool isPluginHostMode() const noexcept { return pluginHostMode_; }
    ModulePanel* popOutModule (ModulePanel& panel, bool manuallyDetached = true);
    void dockModule (ModulePanel& panel, juce::Rectangle<int> savedBounds);

    // 脱离态模块追踪数据结构：moduleId → (moduleType, 脱离前的 workspace 内 bounds)
    // 脱离态模块独立于布局槽（normal / stick Top / stick Bottom）管理：
    //   · 不写进任何布局槽，切换 stick / 切换布局槽都不会重建或丢失它们；
    //   · 单独存档（saveFloatingModulesTree），重启后按记录恢复浮动窗口。
    struct FloatingState {
      ModuleType type;
      juce::Rectangle<int> bounds;       // 脱离前 workspace 内坐标（dock 回位用）
      juce::Rectangle<int> screenBounds; // 浮动窗口实际屏幕坐标（独立存档用）
      juce::ValueTree moduleState;       // 脱离态模块的业务状态（模式/参数/预设等）
      bool manuallyDetached = true;      // true=主动按钮脱离；false=拖出自动脱离（拖回画布自动停靠）
      bool alwaysOnTop      = true;      // 脱离模块默认自动置顶；用户可通过该浮窗右键菜单独立关闭/开启
    };

    // 获取当前处于脱离态的模块信息（moduleId → type+bounds）
    // 供 Editor 在运行期重建 / 同步浮动窗口使用。
    std::map<juce::String, juce::Rectangle<int>> getFloatingModuleStates() const noexcept {
        std::map<juce::String, juce::Rectangle<int>> result;
        for (const auto& [id, state] : floatingModuleStates_)
            result[id] = state.bounds;
        return result;
    }
    const std::map<juce::String, FloatingState>& getFloatingModuleStatesRaw() const noexcept { return floatingModuleStates_; }

    // 覆盖式写回脱离态记录（供导出 / 导入存档时整体替换使用）。
    void restoreFloatingModuleStates (const std::map<juce::String, FloatingState>& states) noexcept
    {
        floatingModuleStates_ = states;
    }

    // 补登记一个脱离态（stick 期间新脱离的模块不在备份布局里，退出时需要补上）
    void addFloatingState (const juce::String& id, ModuleType type,
                           juce::Rectangle<int> bounds, juce::Rectangle<int> screenBounds,
                           juce::ValueTree state, bool manuallyDetached = true,
                           bool alwaysOnTop = true)
    {
        floatingModuleStates_[id] = { type, bounds, screenBounds, state, manuallyDetached, alwaysOnTop };
    }
    void setFloatingModuleStates(const std::map<juce::String, juce::Rectangle<int>>& states) {
        floatingModuleStates_.clear();
        for (const auto& [id, bounds] : states)
            floatingModuleStates_[id] = { ModuleType::spectrum, bounds, {}, {}, true, true };
    }

    // 更新脱离态模块的浮动窗口屏幕位置，供 FloatingModuleWindow::handleAsyncUpdate 调用
    // 保证运行期记录的是用户调整后的实际窗口位置，而非脱离时刻的旧坐标
    void updateFloatingStateScreenBounds(const juce::String& id, juce::Rectangle<int> screenBounds)
    {
        auto it = floatingModuleStates_.find(id);
        if (it != floatingModuleStates_.end() && it->second.screenBounds != screenBounds)
        {
            it->second.screenBounds = screenBounds;
            notifyLayoutChanged();
        }
    }

    void updateFloatingStateModuleState(const juce::String& id, const juce::ValueTree& moduleState)
    {
        auto it = floatingModuleStates_.find(id);
        if (it != floatingModuleStates_.end())
            it->second.moduleState = moduleState;
    }

    void updateFloatingStateAlwaysOnTop(const juce::String& id, bool onTop)
    {
        auto it = floatingModuleStates_.find(id);
        if (it != floatingModuleStates_.end() && it->second.alwaysOnTop != onTop)
        {
            it->second.alwaysOnTop = onTop;
            notifyLayoutChanged();
        }
    }

    void removeFloatingState(const juce::String& id)
    {
        if (floatingModuleStates_.erase(id) > 0)
            notifyLayoutChanged();
    }

    // 模块弹出请求回调（参数：待弹出的模块裸指针 + 弹出前的 workspace 内 bounds）
    //   由 Editor 订阅来创建 FloatingModuleWindow 并接管模块生命周期。
    std::function<void(ModulePanel*, juce::Rectangle<int>)> onModulePopOutRequested;
    // 嵌入态模块拖出画布自动脱离请求回调（参数：模块指针、模块内抓取偏移、当前鼠标屏幕坐标）
    std::function<void(ModulePanel*, juce::Point<int>, juce::Point<int>)> onModuleDragOutDetachRequested;

    int getNumModules() const noexcept { return modules.size(); }
    ModulePanel* getModule(int idx) const noexcept { return modules[idx]; }

    // 悬停提示：按屏幕坐标取 z-order 最上层的可见模块。
    //   不依赖 JUCE 的"鼠标下组件"——macOS 上 Milkdrop 的控制栏是独立的子
    //   NSWindow，鼠标落在它上面时主窗口收不到鼠标事件，命中结果会一直停在
    //   上一个模块 / 控件上（表现为"悬停 A 的按钮却显示 B 的说明"）。
    ModulePanel* getModuleAtScreenPoint (juce::Point<int> screenPos) const;

    // ==========================================================
    // v3.0.1：抬头双击最大化（嵌入式）
    //   · 模块当前**没有**压住其它模块时：在不覆盖任何模块的前提下，向四边
    //     扩张到最大（贪心四向扩张，结果吸附 8px 网格）；
    //   · 模块已经压住别的模块时：直接占满整个 canvas（模块显示区）；
    //   · 再次双击同一个模块 → 回到双击前的 bounds。
    //   · 布局锁定时禁止进入最大化，但**允许**从最大化恢复。
    // ==========================================================
    void toggleModuleMaximize (ModulePanel& panel);
    bool isModuleMaximized (const ModulePanel& panel) const noexcept
    {
        return maximizedPanel.getComponent() == &panel;
    }
    bool hasOpaqueMaximizedModuleCovering (const ModulePanel& panel) const noexcept;

    // 浮动态模块的抬头双击（由 Editor 接管 → 让对应浮动窗口伪全屏）
    std::function<void(ModulePanel&)> onFloatingTitleDoubleClicked;

    // ---- v3.0.1 诊断（消息线程）----
    //   z-order 描述（下 → 上），用于判断"图片到底在 Milkdrop 上面还是下面"；
    //   paint 统计，读取并清零各模块的重绘/合成计数。
    juce::String diagDescribeZOrder() const;
    juce::String diagTakePaintStats();
    // 工作区 paint() 的执行次数（≈ 组件层被合成的次数，比 Editor::paint 更可靠：
    //   Editor 的自身绘制会被"不图子组件"（模块）遮挡裁剪掉，导致读数偏小）
    juce::uint32 diagGetPaintTicks() const noexcept { return diagPaintTicks; }

    // 清空所有模块（含 OwnedArray 自动 delete）与拼豆贴画。
    //   · 用于布局预设切换：先清空再由外部重新填充。
    //   · 不触发 onLayoutChanged 回调，避免中间态把"空布局"写回 Processor。
    void clearAllModules();
    // Canvas-only commands leave floating windows, the pet and stickers alone.
    bool replaceCanvasModules (bool randomFill, juce::Random& rng);
    std::function<bool()> canReplaceCanvas;
    std::function<void()> onCanvasReplaced;

    void autoLayout();
    void resolveCanvasRowOverlaps (bool forceAllRows = false);

    // ======================================================
    // Phase E —— 布局持久化 + 吸附指示 + 外部订阅
    // ======================================================

    // 保存 / 加载布局到 ValueTree
    // 布局（各槽）只包含 canvas 内的模块；脱离态模块不写进任何槽。
    //   · 槽位切换（含 stick T/B）因此不会重建 / 丢失浮动模块；
    //   · 脱离态模块由下面的 saveFloatingModulesTree 单独存档；
    //   · preferNormalUnstretchedBounds=true（默认）：纯仪表隐藏态下持久化回写规范常规坐标，
    //     避免退出重启时二次纵向拉伸；导出 MP4 / 上传创意工坊等所见即所得场景传 false。
    juce::ValueTree saveLayoutTree (bool preferNormalUnstretchedBounds = true) const;

    // importLegacyFloating：仅用于导入旧版"裸布局文件"（PBEQ_Layout 里还带着
    //   floating 节点）。正常槽位加载应传 false —— 浮动记录由独立存档维护，
    //   不能跟着布局槽走，否则会复活已删除的模块。
    // preserveVirtuPet：运行期切换布局/口令/工坊/导入预设/Stick 切槽传 true，
    //   确保虚拟宠物完全与布局解耦（不删除已有桌宠、不添加或迁移传入布局里的桌宠）；
    //   仅冷启动恢复本机存档时传 false。
    bool            loadLayoutFromTree(const juce::ValueTree& tree,
                                       bool importLegacyFloating = false,
                                       bool preserveVirtuPet = false);

    // XML 便捷接口（用于 Processor::getStateInformation）
    juce::String saveLayoutAsXml (bool preferNormalUnstretchedBounds = true) const;
    bool         loadLayoutFromXml(const juce::String& xmlString,
                                   bool importLegacyFloating = false,
                                   bool preserveVirtuPet = false);

    // 脱离态模块独立存档：与布局槽解耦，任何槽的保存/加载都不碰这份记录。
    //   · 根节点 PBEQ_FloatingModules，子节点复用 <Module floating="true" ...>；
    //   · 删除 / 停靠浮动模块后会被下一次 persist 同步（removeFloatingState 会
    //     触发 onLayoutChanged）；
    //   · includeVirtuPet=false / preserveVirtuPet=true 供布局分享、口令、工坊与撤回快照使用。
    juce::ValueTree saveFloatingModulesTree (bool includeVirtuPet = true) const;
    juce::String    saveFloatingModulesAsXml() const;
    void            loadFloatingModulesFromTree (const juce::ValueTree& tree,
                                                 bool preserveVirtuPet = false);
    void            loadFloatingModulesFromXml (const juce::String& xmlString,
                                                bool preserveVirtuPet = false);

    // 用户操作布局（添加/删除/移动/缩放）后回调，由 Editor 订阅 → 写回 Processor
    std::function<void()> onLayoutChanged;

    // 隐藏/显示全部非仪表界面（右上角 Hide/Show 按钮驱动，也可外部调用）：
    //   · syncPureMeterMode=true（默认）：隐藏顶部抬头、底部控制台及所有模块内部抬头/外框，
    //     放大模块内部仪表覆盖抬头并锁定所有模块大小；
    //   · syncPureMeterMode=false：仅隐藏工作区底部控制台（供离屏视频导出等保持原模块外壳）。
    void setChromeVisible (bool shouldBeVisible, bool syncPureMeterMode = true);
    bool isChromeVisible() const noexcept { return chromeVisible; }
    bool isPureMeterMode() const noexcept { return pureMeterMode_; }
    bool isGridOverlayVisible() const noexcept { return gridOverlayVisible; }
    void setGridOverlayVisible (bool visible);
    static constexpr int toolbarHeight = 34;
    static constexpr int compactToolbarHeight = 28;
    int getToolbarHeightPx() const;
    bool dismissAudioPanel();
    void toggleFocusMode() { if (hideBtn.onClick) hideBtn.onClick(); }
    void openBackdropMenu (juce::Component& anchor) { themeBar.showStyleOptions (&anchor); }
    void showStyleOptionsAt (juce::Component& anchor) { themeBar.showStyleOptions (&anchor, true); }
    juce::String getMeasuredFpsDisplay() const { return fpsLabel.getText(); }
    std::function<void(juce::Component&)> onSettingsRequested;
    bool isToolbarShown()  const noexcept { return ! minimalMode_ && (chromeVisible || toolbarOverlayRevealed); }

    // 极简模式（milkdrop-only 插件变体）：隐藏底部 toolbar、canvas 满铺。
    // 不触发 onChromeVisibleChanged（避免 auto-hide 状态机副作用）。
    void setMinimalMode(bool minimal) noexcept { if (minimalMode_ == minimal) return; minimalMode_ = minimal; resized(); repaint(); }
    bool isMinimalMode() const noexcept { return minimalMode_; }

    // ======================================================
    // 布局锁定态（v1.8.3 新增；纯仪表隐藏态自动生效）
    //   · 锁定后：模块 tile 不可拖动/缩放/Ctrl+滚轮缩放/Alt+拖动/双击最大化/关闭/弹出；
    //     拼豆贴画不可拖动/缩放/删除/拖入新图片；空白区右键不弹"添加模块"菜单，双击不新增模块。
    //   · 纯仪表隐藏模式（pureMeterMode_=true）下 isLayoutLocked() 恒返回 true，
    //     退出纯仪表模式后立即恢复解锁，不污染 Processor 持久化的 layoutLocked。
    // ======================================================
    void setLayoutLocked (bool locked) noexcept { layoutLocked = locked; }
    bool isLayoutLocked() const noexcept { return layoutLocked || pureMeterMode_; }
    bool isExplicitLayoutLocked() const noexcept { return layoutLocked; }

    // chrome 可见性变化回调（例如 Editor 订阅 → 顶部 TitleBar 隐藏、窗口收缩与浮窗同步）
    std::function<void(bool visible)> onChromeVisibleChanged;

    // Windows Standalone 动态壁纸模式查询与切换回调（仅 Windows Standalone 订阅；VST3/AU/macOS 保持为空）
    std::function<bool()>                     isWallpaperModeActiveQuery;
    std::function<void(bool)>                 onWallpaperModeRequested;
    std::function<void(PinkXP::BackdropMode)> onBackdropModeSelectedFromUi;
    std::function<void()> onRestoreInterface;
    bool addRestoreInterfaceItem (juce::PopupMenu& menu) const;
    void showRestoreInterfaceMenu (juce::Point<int> screenPos);

    // 纯仪表隐藏态下右键任意位置回调（由 Editor 订阅 → 在鼠标点击处弹出含解除隐藏/删除脱离模块/导出视频菜单）
    std::function<void(juce::Point<int> screenPos, ModulePanel* sourcePanel)> onPureMeterContextMenuRequested;
    // 常规态下右键脱离态浮动模块回调（由 Editor 订阅 → 提供删除此模块/导出视频菜单）
    std::function<void(juce::Point<int> screenPos, ModulePanel* sourcePanel)> onFloatingModuleContextMenuRequested;
    void showPureMeterContextMenu (juce::Point<int> screenPos, ModulePanel* sourcePanel = nullptr);
    void showFloatingModuleContextMenu (juce::Point<int> screenPos, ModulePanel& sourcePanel);

    // 鼠标进入 workspace 回调（v1.8.6：auto-hide 模式下鼠标悬停暂显 chrome）
    std::function<void()> onMouseEntered;
    // 鼠标在 workspace 内移动回调（每次 mouseMove 都触发，比 mouseEnter 更可靠）
    std::function<void()> onMouseMoved;
    // 鼠标离开 workspace 回调（v1.8.6：auto-hide 模式下用于检测真正离开窗口；
    //   参数为事件发生时的鼠标屏幕坐标，比 Desktop::getMainMouseSource() 更可靠）
    std::function<void(juce::Point<int> mouseScreenPos)> onMouseExited;

    // v1.8.6：auto-hide 模式下按钮始终显示 "Show"（点击退出纯仪表隐藏模式）
    void setAutoHideActive (bool active)
    {
        autoHideActive = active;
        const bool showExit = (! chromeVisible || autoHideActive);
        hideBtn.setButtonText (showExit ? "Show" : "Focus");
        hideBtn.setPureMeterActive (showExit);
    }
    bool isAutoHideActive() const noexcept { return autoHideActive; }

    // 纯仪表隐藏态右上角单颗极简「显示/Show」唤醒按钮（不弹出顶栏、不弹出底栏）
    void setCornerShowButtonRevealed (bool revealed);
    bool isCornerShowButtonRevealed() const noexcept { return cornerShowRevealed_; }
    juce::Rectangle<int> getCornerShowButtonBounds() const noexcept;
    juce::Rectangle<int> getCornerShowHotspotBounds() const noexcept;

    // 纯仪表隐藏态鼠标悬停防迷路退出提示（由 Editor 30Hz 悬停状态机驱动，0 空闲重绘）
    void  setPureMeterHoverHintAlpha (float alpha);
    float getPureMeterHoverHintAlpha() const noexcept { return pureMeterHoverHintAlpha_; }
    bool  isPureMeterHoverHintVisibleForTest() const noexcept { return pureMeterHoverHintAlpha_ > 0.01f; }
    bool  isPureMeterVerticalStretchActiveForTest() const noexcept { return pureMeterStretch_.active; }

    // 测试辅助：只读查询 Hide 按钮与工具栏锁定控件状态
    HideChromeButton& getHideButtonForTest() noexcept { return hideBtn; }
    juce::TextButton& getStickButtonForTest() noexcept { return stickBtn; }
    juce::TextButton& getWallpaperButtonForTest() noexcept { return wallpaperBtn; }
    juce::ComboBox&   getLayoutPresetDropdownForTest() noexcept { return layoutPresetBox; }
   #if defined(Y2K_PETJAM_INTEGRATED)
    juce::Component* getPetStorageButtonForTest() noexcept { return &petStorageBtn_; }
   #endif
    y2k::ui::PresetAccordionState buildPresetAccordionStateForTest() const { return buildPresetAccordionState(); }
    bool isLayoutPresetControlEnabledForTest() const noexcept { return layoutPresetBox.isEnabled(); }
    bool isToolbarBackdropVisibleForTest() const noexcept { return toolbarBackdrop != nullptr && toolbarBackdrop->isVisible(); }

    // v2.8.2：Hide 态悬停浮层。
    //   · revealed=true：底部工具栏以浮层形式盖在模块之上显示（canvas 不变，模块不移动）；
    //   · revealed=false：工具栏完全隐藏。
    //   · 只在 chromeVisible=false（Hide 态）下有意义；常驻态忽略。
    void setToolbarOverlayRevealed (bool revealed);
    bool isToolbarOverlayRevealed() const noexcept { return toolbarOverlayRevealed; }
    // 把浮层工具栏重新提到所有模块之上（模块被点击时会 toFront 自己，需要周期性纠正）
    void raiseToolbarOverlay();

    // ======================================================
    // Chrome 切换过渡期（transition）控制
    //   · Editor 在执行 Hide/Show 前调 beginChromeTransition()，切换完成后调 endChromeTransition()
    //   · 期间 resized() 末尾的"模块越界 clamp"被完全跳过，避免中间态 canvas
    //     暂时变小（Show 路径：workspace.chromeVisible 先翻转→canvas 裁出 toolbar
    //     但窗口尺寸还未放大）导致模块高度被永久夹小的 bug。
    //   · Editor 调完 endChromeTransition 后会主动触发一次 resized()，
    //     最终态的 clamp（若真的需要）仍会在那时正常执行。
    // ======================================================
    void beginChromeTransition() noexcept { chromeTransitionActive = true; }
    void endChromeTransition()   noexcept { chromeTransitionActive = false; }
    bool isChromeTransitionActive() const noexcept { return chromeTransitionActive; }

    // ======================================================
    // 启动期窗口/全屏恢复保护（防止过渡小画布把大屏/全屏模块永久夹进左上角）
    //   · Standalone 启动在 Editor 构造（默认 960×640）→ restoreMainWindowBounds →
    //     addToDesktop → callAsync(restorePseudoFullScreen + setChromeVisible) 期间，
    //     画布尚未到达最终尺寸；期间置 true 跳过 resized() 的模块越界夹紧与最大化重算。
    //   · 恢复完成后置 false 并触发一次最终 resized()。
    // ======================================================
    void setStartupRestorePending (bool pending) noexcept { startupRestorePending_ = pending; }
    bool isStartupRestorePending() const noexcept { return startupRestorePending_; }
    void setBackdropWindowTransitionPending (bool pending) noexcept { backdropWindowTransitionPending_ = pending; }

    // 仅重排底部工具栏与画布缓存/浮层，不执行模块越界夹紧，也不关闭已展开的调色工作台。
    //   供主题/皮肤切换、异步字体加载完成、语言切换、工具栏显隐/溢出开关等
    //   "画布尺寸未变、仅工具栏字宽或按钮集合变化"的路径调用。
    void relayoutToolbarOnly();

    // ======================================================
    // 音频信号来源下拉框（底部工具栏中部，主题栏与 Hide 之间）
    // ======================================================
    struct AudioSourceItem
    {
        juce::String displayName;    // 显示给用户看的名字
        juce::String sourceId;       // 稳定 ID（回调携带，用于宿主 App 识别）；
                                     //   空串 = 不可选的提示行（灰显，如 "No apps are playing audio"）
        bool         isLoopback = false; // 走回环采集（整机输出 / 定向程序）；false = 硬件输入设备
        juce::StringArray submenuPath;   // 所在子菜单的路径，逐级一个名字；空 = 顶层条目。
                                         //   如 { "App Audio Capture" } 或 { "App Audio Capture", "All Apps" }。
                                         //   同一个子菜单的条目必须相邻
        bool         separatorBefore = false; // 在该条目（或该子菜单首项）之前插一条分隔线
    };

    // 音源面板三个按钮各自弹出的菜单（submenuPath 的第一级；同时是翻译键）。
    //   宿主没给前两个菜单填条目时（macOS / Linux 不分设备），对应按钮直接选默认设备。
    static constexpr const char* kOutputSourceMenu = "Output";
    static constexpr const char* kMicSourceMenu    = "Microphone";
    static constexpr const char* kAppSourceMenu    = "App Audio Capture";

    // 由 Editor/Standalone App 调用来填充下拉项
    //   · 调用时会保留当前选择（若 sourceId 仍存在则不触发回调）
    void setAudioSourceItems (const juce::Array<AudioSourceItem>& items,
                              const juce::String& selectedSourceId = {});

    // 取当前选中的 sourceId（空串表示未选择）
    juce::String getSelectedAudioSourceId() const;

    // 用户在下拉里选择后的回调（sourceId 为 setAudioSourceItems 时提供的 ID）
    std::function<void(const juce::String& sourceId, bool isLoopback)> onAudioSourceChanged;

    // 仅在展开菜单时刷新对应列表。旧版完整下拉框用空串请求全部条目。
    std::function<void(const juce::String& menuName)> onAudioSourceListRequested;

    // 控制"信号源"下拉 + 前缀标签 + 其左侧分隔线的可见性。
    //   · 用于 VST3 / AU 等插件模式：宿主 DAW 直接给音频，不需要选择信号源，
    //     Editor 构造时会调 setAudioSourceUiVisible(false)。
    //   · false 时 resized() 跳过 Source 区的布局（不占宽、不画分隔线 #2），
    //     剩余空间自动让给 themeBar。
    //   · 默认 true（Standalone 模式保持原行为）。
    void setAudioSourceUiVisible (bool shouldBeVisible);

    // 控制"布局预设"下拉 + Grid 按钮左侧分隔线的可见性。
    //   · 用于 VST3 / AU 等插件模式：宿主窗口由 DAW 决定大小，切换布局预设
    //     （尤其是"横向铺满屏幕"这类改变顶层窗口尺寸/位置的预设）对宿主无意义
    //     且会打架；Editor 构造时会调 setLayoutPresetUiVisible(false) 关闭。
    //   · false 时 resized() 跳过布局预设区（不占宽、不画分隔线 Layout），
    //     剩余空间让给 themeBar；Grid 按钮不受影响保留。
    //   · 默认 true（Standalone 模式保持原行为）。
    void setLayoutPresetUiVisible (bool shouldBeVisible);

    // stick 模式状态（Windows 专属）：切换底部 toolbar 的 stick 按钮组显示。
    //   · 未激活：显示 "STICK" 按钮；激活：显示 "X"（退出）+ 当前边按钮（点击选 顶/底/左/右）。
    //   · edge：当前驻留边（0=顶 T / 1=底 B / 2=左 L / 3=右 R）——决定预设下拉显示横条还是竖条。
    //   · 由 Editor 在 enter / exit / 切边 / 启动恢复里调用。
    void setStickActive (bool active, int edge = 0);

    // stick 按钮组是否出现在工具栏（默认 true）。
    //   · 插件宿主模式（VST3 / AU）必须设为 false：stick 依赖 SHAppBarMessage 把
    //     顶层窗口注册成 AppBar，在 DAW 里注册的会是宿主窗口（等于劫持宿主），
    //     而且窗口几何完全归宿主管理，无法保证条状驻留。
    void setStickUiVisible (bool shouldBeVisible);

    // 控制预设下拉框内"本地保存 / 载入预设"两个条目的可见性（与内置布局列表解耦）。
    //   · 用于 VST3 / AU 等插件模式：DAW 里我们仍然要让用户能保存/载入 .settings
    //     预设文件（与 Standalone 互通），但内置布局列表会改顶层窗口尺寸不适合显示。
    //     此开关允许在 setLayoutPresetUiVisible(false) 后保留预设下拉框，且下拉内
    //     仅展示本地保存/载入预设两个条目。
    //   · setWorkshopUiVisible(true) 控制是否在同一预设下拉框内展示"分享到创意工坊 /
    //     从创意工坊下载预设"两项，以及是否显示调色板弹窗内的创意工坊入口。
    void setSaveLoadUiVisible (bool shouldBeVisible);
    void setWorkshopUiVisible (bool shouldBeVisible);


    //   · 点击可在 30 / 60 / 120 / no limit（不限制）之间循环切换（默认 120）
    //   · 回调由 Editor 订阅，真正修改 AnalyserHub 的 FrameDispatcher 频率
    //   · 旁边显示实时帧率（由 Editor 统计后通过 setMeasuredFps 下发）
    // ======================================================
    int  getFpsLimit() const noexcept { return fpsLimit; }
    void setFpsLimit (int hz);                 // 外部可调用（例如恢复上次设置），
                                               // 有效值：30 / 60 / 120 / 0（0=无上限）
    void setMeasuredFps (float fps);           // Editor 每秒更新一次显示
    // P02 智能节能状态覆盖（例如 "ECO 15fps" / "PAUSED"；传空字符串恢复正常帧率显示）
    void setPowerStatusOverride (const juce::String& statusText);

    // 用户点击 FPS 按钮切换后的回调
    std::function<void(int hz)> onFpsLimitChanged;

    // ======================================================
    // FFT size 档位（反馈 #7 第二轮）—— 底部控制台全局档位
    //   · 点击循环 1024/2048/4096/8192/16384
    //   · 回调由 Editor 订阅，真正修改 AnalyserHub 的主路 FFT
    // ======================================================
    int  getFftSize() const noexcept { return fftSize; }
    void setFftSize (int size);                 // 外部可调用（例如恢复上次设置）
    std::function<void(int size)> onFftSizeChanged;

    // ======================================================
    // 输入增益（toolbar 的 gain 按钮 + 上方弹出控制条）
    //   · 范围：-10 dB ~ +36 dB，默认 0 dB
    //   · setInputGainDb 会同步刷新按钮提示与滑条位置
    // ======================================================
    void  setInputGainDb (float db);
    float getInputGainDb() const noexcept { return inputGainDb; }

    // 用户拖动 gain 控制条后的回调（Editor 订阅后下发到处理链）
    std::function<void(float db)> onInputGainChanged;

    // ======================================================
    // 布局预设下拉（v3.5 全新多场景布局预设，全部基于现行 17 套存活模块设计）
    //   · 日常与桌面：Default Workspace / Compact Mini Bar / Desktop Companion /
    //                 Top Dock Bar / Bottom Dock Bar
    //   · 混音与音频分析：Mixing Console / Mastering & Broadcast /
    //                    Vocal & Podcast / DJ & Beat Analysis
    //   · 视觉与直播：Stream / OBS Overlay / Music Visualizer (MV) / Pure MilkDrop
    //   · 全屏指挥台：Full: Deep Analysis / Full: All-in-One Studio
    //   · Windows Stick 吸附专用条状预设：Bar: Classic / Bar: Mixing /
    //                                     Bar: Visuals / Bar: Desk Companion
    // ======================================================
    enum class LayoutPreset
    {
        // ---- 日常与桌面 ----
        defaultGrid        = 1,  // 默认工作区（频谱与语谱并排，响度通栏，独立版 & DAW 通用）
        horizontalFull     = 2,  // 顶部任务条（铺满屏幕宽 × 250px，贴顶）
        horizontalBottom   = 3,  // 底部任务条（铺满屏幕宽 × 250px，贴底）
        compactMiniBar     = 4,  // 紧凑迷你条（960×248 精简浮动条）
        desktopCompanion   = 5,  // 桌面状态伴侣（系统监控 + 时钟 + 便签 + 频谱/VU/波形 + MilkDrop）

        // ---- 混音与音频分析 ----
        mixingConsole      = 6,  // 混音工作台（双行均衡监听：频谱/语谱/波形 + 响度/VU/相位/声像/动态）
        masteringBroadcast = 7,  // 母带与广播响度（LUFS 大字 + 动态 DR/Crest + VU 条 + 相位 + 单声道兼容）
        vocalPodcast       = 8,  // 人声与播客录制（齿音波形 + 频谱 + 录音机 + 响度 + 复古 VU + 调性 + 秒表）
        djBeatLive         = 9,  // DJ 节拍与调性（BPM/调性 + 双声道波形 + 双针 VU + 柱状频谱 + 雷达 + 3D 语谱）

        // ---- 视觉与直播 ----
        streamOverlay      = 10, // 直播 / OBS 挂件（1200×280 极简横排，适配绿幕 / 透明模式）
        musicVisualizerMv  = 11, // 音乐视觉 MV（全屏：顶部精简仪表条 + 下方超大 MilkDrop 舞台）
        onlyMilkdrop       = 12, // 沉浸 MilkDrop（全屏单模块最大化 MilkDrop）

        // ---- 全屏指挥台 ----
        fullDeepAnalysis     = 13, // 全屏：频谱与声场精析（12 模块工程级声学分析墙）
        fullAllInOne         = 14, // 全屏：全模块工作台（17 块无缝密排覆盖全部 16 类功能模块）

        // ---- stick 驻留态专用条状变体（15~17，与 Classic 共同构成 4 套吸附条）----
        stickBarMixing       = 15, // 条：混音分析（语谱 + 响度 + VU + 相位 + 频谱 + 声像 + 波形）
        stickBarVisuals      = 16, // 条：视觉律动（语谱 + VU + 宽幅 MilkDrop + 频谱 + 调性 + 波形）
        stickBarDesk         = 17, // 条：桌面伴侣（系统监控 + 时钟 + VU + 频谱 + 调性 + 波形）

        // ---- 更多全屏多模块指挥台（18~21，覆盖全部/几乎全部功能模块的不同排布架构）----
        fullCenterStage      = 18, // 全屏：中央舞台全模块（16 块：居中 MilkDrop + 频谱主塔，左右计量/声场翼）
        fullStudioMasterWall = 19, // 全屏：母带全景监听墙（17 块：全工程分析与双声像/双示波无干扰专业墙）
        fullCyberCockpit     = 20, // 全屏：赛博驾驶舱全模块（17 块：左半大视觉瀑布墙 + 右半四行遥测驾驶舱）
        fullProducerDeskWall = 21, // 全屏：制作人桌面全能墙（18 块：顶部大横幅 + 中部视觉舞台 + 底部工具录音坞）

        // Experimental Module Lab showcase preset (Polar Stage & Transcriber)
        labShowcase          = 22,

        // ---- 竖向侧栏 / 左・右 Stick 吸附专用预设 + 新增横向吸附预设 ----
        verticalLeft         = 23, // 左侧任务栏（360px × 屏幕高，贴左）
        verticalRight        = 24, // 右侧任务栏（360px × 屏幕高，贴右）
        stickBarTranscriber  = 25, // 横条：扒谱调音（扒谱 + 极光雷达 + 频谱 + 调性 + VU）
        stickBarPolar        = 26, // 横条：极光雷达（双极光雷达 + 频谱 + 扒谱 + 编织示波 + VU）
        stickSideTranscriber = 27, // 侧栏：扒谱调音（竖排扒谱 + 极光雷达 + 频谱 + VU）
        stickSidePolar       = 28, // 侧栏：极光雷达（双极光雷达 + 频谱 + 编织示波 + VU）
        stickSideMixing      = 29, // 侧栏：混音分析（频谱 + 响度 + 动态 + 相位 + 声像 + VU）
        stickSideDesk        = 30, // 侧栏：桌面伴侣（电脑状态 + 时钟 + 极光雷达 + 频谱 + 便签）

        // ---- 新增常规 & 全屏多模块场景（融入扒谱 / 极光雷达 / 编织示波器）----
        transcriberStudio    = 31, // 扒谱编曲工作室（1440×800：大扒谱 + 调性 + 录音 + 频谱 + 编织示波 + VU）
        beatPitchLab         = 32, // 律动扒谱实验室（1400×780：扒谱 + 极光雷达 + 频谱 + 调性 + VU）
        streamPolarPitch     = 33, // 直播：极光与扒谱（1280×300：极光雷达 + 扒谱 + 频谱 + VU，适配绿幕/透明）
        polarRadarStage      = 34, // 极光雷达沉浸舞台（全屏：中央大极光 + 四侧雷达 + 底部扒谱仪表条）
        fullTranscriberPolar = 35, // 全屏：扒谱极光全能墙（大扒谱 + 双极光雷达 + 编织示波 + 完整分析 + MilkDrop）

        // ---- P06: 9:16 竖屏工程录屏套框 & 满屏竖屏舞台（零桌宠、零齿音）----
        verticalCyberBeat           = 36, // 9:16 赛博竖屏 Beat 套框
        verticalCrtUnderground      = 37, // 9:16 CRT 地下复古录屏框
        verticalMinimalVocal        = 38, // 9:16 极简人声混音竖屏框
        verticalFullBleedBeatMv     = 39, // 9:16 满屏 Beat MV 舞台
        verticalMilkdropShorts      = 40, // 9:16 MilkDrop 竖屏舞台

        // ---- 社区精选 & Steam Workshop 灵感布局预设（严格仅改布局，绝不改动配色/皮肤）----
        organicMusicDesk            = 41, // 有机音乐美学桌搭
        cyberRadioCockpit           = 42, // 赛博电台驾驶舱
        winampRetroDeck             = 43, // Winamp 复古听歌台
        dawAbletonClassic           = 44, // DAW：Ableton 经典双排
        dawFlStudioStrip            = 45, // DAW：FL 极简监测条
        liquidChromeMastering       = 46, // 液态铬母带控制台
        cybergothVisualWall         = 47, // 暗黑赛博视觉墙
        crtPhosphorTerminal         = 48, // CRT 磷光终端台
        dawScreenRecStudio          = 49, // 工程录屏制作台
        fullRetroOsCommandDeck      = 50, // 全屏：Win98 复古控制台
        stickSideFocusedTranscriber = 51, // 侧栏：极简扒谱

        // ---- 扩充布局预设库（52..100：日常/混音/9:16 竖屏/视觉直播/全屏/吸附条全维度翻倍）----
        // 日常与桌面（52..61）
        lofiStudyDesk               = 52,
        minimalAnalogClock          = 53,
        hiFiRackStack               = 54,
        coffeeShopRadio             = 55,
        midnightCoderDesk           = 56,
        dualVuShowcase              = 57,
        cassetteTapePlayer          = 58,
        ultraSlimMiniMeter          = 59,
        systemTelemetryHud          = 60,
        squareDesktopWidget         = 61,

        // 混音与音频分析（62..71）
        subBassInspector            = 62,
        stereoWidthClinic           = 63,
        transientPunchLab           = 64,
        edmClubMaster               = 65,
        acousticJazzSuite           = 66,
        filmScoringConsole          = 67,
        podcastVoiceChain           = 68,
        guitarBassTunerRig          = 69,
        synthSoundDesign            = 70,
        dawLogicProStrip            = 71,

        // 9:16 竖屏录屏与短视频舞台（72..77）
        verticalLofiVinyl           = 72,
        verticalDjBooth             = 73,
        verticalProducerBreakdown   = 74,
        verticalPolarKaleidoscope   = 75,
        verticalWovenSynthMv        = 76,
        verticalWinampShorts        = 77,

        // 视觉与直播（78..87）
        youtubeTypeBeatMv           = 78,
        soundcloudBannerStage       = 79,
        squareAlbumCoverMv          = 80,
        vtuberCornerHud             = 81,
        twitchBottomRibbon          = 82,
        milkdropDualDeck            = 83,
        spectral3dGallery           = 84,
        wovenNeonStage              = 85,
        beatmakerLiveStream         = 86,
        minimalMilkdropBar          = 87,

        // 全屏指挥台（88..94）
        fullMilkdropCinema          = 88,
        fullMasteringLab            = 89,
        fullBeatmakerWall           = 90,
        fullDualVisualStage         = 91,
        fullBroadcastControl        = 92,
        fullSoundDesignerWall       = 93,
        fullLofiRadioLounge         = 94,

        // Stick 横条 & 侧栏扩展（95..100）
        stickBarBeatmaker           = 95,
        stickBarMastering           = 96,
        stickBarRadio               = 97,
        stickSideBeatmaker          = 98,
        stickSideMastering          = 99,
        stickSideVisuals            = 100,

        fullModuleTestBench         = 101
    };
    std::function<void(LayoutPreset)> onLayoutPresetChanged;
    void setActiveLayoutPresetId (int presetId) noexcept;
    int  getActiveLayoutPresetId() const noexcept        { return activeLayoutPresetId_; }

    // #10: Pre-preset layout restore callbacks & actionable floating restore banner
    std::function<bool()> onCanRestorePrePresetLayout;
    std::function<void()> onRestorePrePresetLayoutClicked;
    std::function<void()> onUserEditedLayout;
    void showPresetRestoreBanner (const juce::String& switchedToName);
    void showShortCodeImportBanner (const juce::String& previewSummary, const juce::String& canonicalToken);
    void hidePresetRestoreBanner();
    bool isPresetRestoreBannerVisible() const noexcept;
    juce::Rectangle<int> visiblePresetBannerBounds() const;
    bool isShortCodeImportBannerVisible() const noexcept;
    void setHideRestoreBannerForCapture (bool hide) noexcept;

    // stick 驻留态：把"当前条状预设"的名字回写到下拉 placeholder。
    //   · 只在 stick 态生效（非驻留态下拉本来就显示完整预设列表）；
    //   · Editor 在 applyLayoutPreset 成功后调用，用户下次打开下拉就能看到
    //     当前选用的横条 / 侧栏预设名称。
    void setStickPresetLabel (const juce::String& label);

    // ======================================================
    // 预设导出 / 导入回调（预设下拉框"保存预设到本地 / 载入本地预设"触发）
    //   · onSavePresetRequested(juce::File dest)：用户在保存预设弹出的 FileChooser
    //     中选定目标文件，Workspace 会把 File 原样回调给外层；外层（Y2KStandaloneApp
    //     或插件 Editor）负责把当前 settings 写到目标路径。
    //   · onLoadPresetRequested(juce::File src)：用户在载入预设弹出的 FileChooser
    //     中选定源文件，Workspace 会把 File 原样回调给外层；外层负责载入并应用。
    //   · 空 File 表示用户取消了 FileChooser（外层可忽略）。
    // ======================================================
    std::function<void(juce::File)> onSavePresetRequested;
    std::function<void(juce::File)> onLoadPresetRequested;

    // Steam Workshop 入口回调（仅 Steam Standalone 可见）
    //   · onWorkshopClicked：从创意工坊下载预设（打开 Explore 发现工坊页）
    //   · onWorkshopPublishClicked：分享到创意工坊（打开 + Publish 发布页，整套方案）
    //   · onPaletteWorkshopClicked：调色板内的创意工坊按钮（打开 + Publish，纯配色）
    std::function<void()> onWorkshopClicked;
    std::function<void()> onWorkshopPublishClicked;
    std::function<void()> onPaletteWorkshopClicked;

    // 5 秒首启场景 4 选 1 快速向导回调（仅 Standalone 预设下拉可见）
    std::function<void()> onOnboardingWizardClicked;

    // P06: Plain-language OBS Capture Help dialog callback (Standalone preset popup)
    std::function<void()> onOpenObsGuideClicked;
    std::function<void()> onTitleBackdropRequested;

    // P09: 3-Second Desk Share Card dialog callback (Standalone & VST3 preset popup / canvas menu / More overflow bar)
    std::function<void()> onOpenShareCardClicked;
   #if defined(Y2K_PETJAM_INTEGRATED)
    std::function<void (juce::Component&)> onOpenPetStorage;
   #endif
    std::function<void()> onCopyDeskShortCodeClicked;
    std::function<void()> onPasteDeskShortCodeClicked;
    std::function<void (const juce::String&)> onApplyShortCodeBannerClicked;
    std::function<void (const juce::String&)> onDismissShortCodeBannerClicked;
    // P08: WYSIWYG Beat Visual MV Exporter dialog callback (Standalone preset popup / canvas menu / system tray)
    std::function<void()> onOpenExportVideoClicked;
    juce::StringArray     getActiveModuleDisplayNames() const;
    juce::Rectangle<int>  getShareTriggerBounds() const noexcept;
    juce::PopupMenu       buildFooterMenu (bool workshop, bool share, bool pluginView = false) const;
    void                  performFooterAction (int id, juce::Component& anchor);

    // Single-Expand Accordion Preset Popup state builder & trigger (exposed for tests & UI)
    y2k::ui::PresetAccordionState buildPresetAccordionState() const;
    void                          openPresetAccordionPopup();
    void                          closePresetAccordionPopup();
    void                          handlePresetAccordionAction (int id);
    void                          stepLayoutPreset (int delta);
    enum class StyleOrigin { title, footer };
    std::function<void(StyleOrigin)> onStyleStripRequested;
    // The appearance editor previews in place. Only Apply creates an undo step.
    void                          beginAppearancePreview();
    bool                          appearanceColoursOrStyleChanged() const;
    void                          restoreAppearanceColoursAndStyle();
    void                          endAppearancePreview (bool commit);
    bool                          appearancePaletteOpen() const noexcept { return isPalettePanelShowing(); }
    std::function<bool()>         isAppearanceExportBusy;
    bool isArrangementBlocked() const
    {
        return stickActive || hideRestoreBannerForCapture_ || backdropWindowTransitionPending_
            || hasDragPreview || canvasFileDrag_ || addMenuOpen_
            || (isAppearanceExportBusy && isAppearanceExportBusy());
    }
    void finishArrangementChange() { captureResizeReference(); notifyLayoutChanged(); repaint(); }
    void                          showStyleOptions (juce::Component& previewButton);
    bool                          previewVisualStyle (int menuItemId);
    bool                          previewVisualPalette (PinkXP::ThemeId id);
    void                          setQuickStylePicker (juce::Component& picker);
    void                          finishVisualPreview();
    bool                          selectVisualStyle (int menuItemId);
    bool                          canRestoreVisualStyle() const noexcept;
    juce::Rectangle<int>          getPresetTriggerBounds() const noexcept { return layoutPresetBox.getBounds(); }

    // 新手引导聚光灯目标查询（返回 ModuleWorkspace 本地坐标，自动兜底非空矩形）
    enum class OnboardingSpotlightTarget
    {
        canvas = 0,
        themeAndSkin,
        audioSource,
        presetsAndStick,
        stickControl,
        hideChrome,
        exportVideo
    };
    juce::Rectangle<int> getOnboardingSpotlightBounds (OnboardingSpotlightTarget target) const;

    // 供新手引导一键展开/收起调色工作室，并查询其工作区坐标以扩大聚光灯高亮
    void                 openPaletteForOnboarding();
    void                 closePaletteForOnboarding();
    juce::Rectangle<int> getOpenPaletteBounds() const;

    // stick 模式回调（Windows 专属）：STICK 按钮进入 / X 退出 / 4 边菜单选择（0=顶 1=底 2=左 3=右）
    std::function<void()>    onStickClicked;
    std::function<void()>    onStickExitClicked;
    std::function<void(int)> onStickEdgeSelected;

    // 模块添加回调：每当 addModule() 成功添加一个模块时触发
    //   · 参数为已添加模块的引用（面板已挂载、已 makeVisible）
    //   · 供 Editor 层订阅（如新手引导检测 VirtuPet 模块已添加）
    std::function<void(ModulePanel&)> onModuleAdded;

    // Standalone 主窗口拖入音频/歌单文件回调（VST3/AU 保持为空；不受 L 布局锁限制）
    std::function<bool(const juce::File&)>        canHandleDroppedAudioFile;
    std::function<void(const juce::StringArray&)> onAudioFilesDropped;

    // 弹出"添加模块"右键菜单（供外部如 TutorialOverlay 触发）
    //   anchorScreenPos: 屏幕坐标，菜单弹出锚点
    //   placeAtCanvasPos: canvas 内坐标，新模块放置位置（-1,-1 表示自动找空位）
    //   enabledOnlyTypes: 非空时仅这些类型可点击，其余置灰（供新手引导等限制场景）
    //   onMenuClosed: 菜单关闭（无选择或取消）时回调，nullptr 表示不关心
    void showAddMenu(juce::Point<int> anchorScreenPos,
                     juce::Point<int> placeAtCanvasPos = { -1, -1 },
                     const juce::Array<ModuleType>& enabledOnlyTypes = {},
                     std::function<void()> onMenuClosed = nullptr,
                     ModulePanel* sourcePanel = nullptr);

    // 被 ModulePanel 在 drag 过程中调用，更新吸附预览线
    void updateDragPreview(ModulePanel& movingPanel);
    // 脱离态模块（主动脱离 / Winamp / 拖回自动停靠）在主工作区上方拖动时：
    //   · computeSnappedExternalRect：按 8px 网格 + 画布边界 + 嵌入模块 + 其它浮窗做吸附计算；
    //   · updateExternalDragPreview：在主工作区上实时绘制对齐辅助线与目标吸附框。
    juce::Rectangle<int> computeSnappedExternalRect (
        juce::Rectangle<int> localRect,
        bool preserveExactSize,
        bool clampToCanvas,
        const std::vector<juce::Rectangle<int>>& extraNeighbours,
        juce::Array<int>& outVGuides,
        juce::Array<int>& outHGuides) const;
    juce::Rectangle<int> updateExternalDragPreview (
        juce::Rectangle<int> localRect,
        bool preserveExactSize,
        bool clampToCanvas,
        bool autoDockHighlight,
        const std::vector<juce::Rectangle<int>>& extraNeighbours = {});
    void clearDragPreview();

    // 仅重绘拖拽预览相关脏区（预览框 + 指示线），避免整画布重绘
    void repaintDragPreviewPieces(juce::Rectangle<int> preview,
                                  const juce::Array<int>& vGuides,
                                  const juce::Array<int>& hGuides);

    void paint(juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics& g) override;
    void resized() override;

    // P7：将 canvas 底色的 drawSunken + 网格点阵 + Grid 叠加线烘焙到离屏 Image 缓存，
    //   避免每帧 paint() 中 ~13000 次 fillRect(1,1) 的循环绘制。
    void rebuildCanvasBgCacheIfNeeded();

    // 双击 / 右键空白区 → 弹出 "添加模块" 菜单
    void mouseDown       (const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;

    // ======================================================
    // Hit-test 挖洞：Editor 在 chrome 隐藏态下为"悬浮关闭按钮/可点击标题文字"
    //   指定一组矩形（workspace 坐标系），这些区域的鼠标事件不会被本组件消化，
    //   而是冒泡给父组件（Editor）处理。
    //   · 仅当空矩形数组时恢复默认 hit-test 行为。
    //   · 注意：任何落在模块子组件（ModulePanel）内部的事件，JUCE 会先派发给模块；
    //     只有落在 workspace 空白处 + 挖洞范围时才会冒泡到 Editor，从而自然地满足
    //     "模块可以遮挡并屏蔽顶部按钮"的用户需求。
    // ======================================================
    void setHitTestHoles (const juce::Array<juce::Rectangle<int>>& holes);
    // Hide 浮层标题栏条带：落在该矩形内的鼠标事件无条件交给父组件（Editor）
    void setOverlayPassThroughRect (juce::Rectangle<int> r) noexcept { overlayPassThroughRect = r; }
    bool hitTest (int x, int y) override;

    // ======================================================
    // 文件拖放（FileDragAndDropTarget） —— 拖入图片生成"拼豆像素画"
    //   · 仅接收常见图片格式（png/jpg/jpeg/bmp/gif）
    //   · 落入后自动：① 按像素块降采样 ② 使用每格原图平均色
    //                ③ 作为一张"贴画"绘制到 canvas 底图上（模块/网格线之下，被模块遮挡）
    //   · 允许多张图片叠放；用户可以像拖模块一样拖动它们（左键按住拖动）
    //   · 点击图片进入"聚焦"态：绘制选中框 + 8 个缩放手柄 + 右上角 ×；
    //     拖动手柄缩放网格数（像素块尺寸不变），松开后重新生成像素画；
    //     聚焦态下按 Delete / 单击 × 则删除该图片。
    // ======================================================
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped           (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter          (const juce::StringArray& files, int x, int y) override;
    void fileDragMove           (const juce::StringArray& files, int x, int y) override;
    void fileDragExit           (const juce::StringArray& files) override;

    // 清空所有拼豆贴画（外部可调用；目前未提供 UI 按钮，保留给未来使用）
    void clearPerlerImages();
    int  getNumPerlerImages() const noexcept;
    const juce::Image& getHoverPreviewImageForTest (ModuleType t) { return getHoverPreviewImage (t); }
    juce::Rectangle<int> getAddPreviewBoundsForTest() const noexcept
    {
        return hoverPreviewActive ? hoverPreviewBounds_ : juce::Rectangle<int>();
    }
    // 导出当前画布拼豆贴画的 (sourcePath, quantizedPixelImage) 供创意工坊安全打包（不含本地路径落盘）
    std::vector<std::pair<juce::String, juce::Image>> exportPerlerSnapshots() const;

    // 把索引 idx 对应的 PerlerImageLayer 子组件的 bounds 同步到当前
    //   PerlerImage 的 getBounds()，并 repaint 它自己。任何修改图片
    //   topLeft / pixelImage 的路径都必须调用一次此方法以保证 z-order
    //   容器里的子组件位置和渲染与数据一致。
    void syncPerlerLayerBounds (int idx);

    // 鼠标事件：在已有 mouseDown/mouseDoubleClick 的基础上，新增 mouseDrag/mouseUp
    //   · 用于实现"点击空白 → 命中拼豆图片 → 拖动移动"的交互
    //   · 若没命中图片则走原有的"空白区右键弹添加菜单"逻辑
    void mouseDrag       (const juce::MouseEvent& e) override;
    void mouseUp         (const juce::MouseEvent& e) override;
    // 聚焦图片时：监听鼠标移动以更新 × 按钮 hover 态 + 光标
    void mouseMove       (const juce::MouseEvent& e) override;
    void mouseEnter      (const juce::MouseEvent& e) override;
    void mouseExit       (const juce::MouseEvent& e) override;

    // ==================================================================
    // canvas / toolbar 区域查询（public）
    //   · 外层 PluginEditor 在 applyLayoutPreset 时需要根据扣除了 toolbar 的
    //     "有效作画区域"计算模块位置，避免直接用 getLocalBounds() 导致模块
    //     从 y=0 一直铺到 workspace 底部，把底部 toolbar 的 Hide/Source/FPS 等
    //     控件整个盖住（之前就出现过这种预设 2 模块遮挡控制台的 bug）。
    // ==================================================================
    juce::Rectangle<int> getCanvasArea()  const;
    juce::Rectangle<int> getToolbarArea() const;
    // 判定 workspace 局部坐标点是否落在底部工具栏或其附属展开浮层（More 溢出条 / Gain 滑条 / 内嵌调色面板）内
    bool isPointInToolbarOverlay (juce::Point<int> wsLocal) const noexcept;
    // 判定 workspace 局部坐标点是否命中任意可交互画布元素（工具栏/浮层/模块/贴画/恢复条/确认遮罩）
    bool isPointOnInteractiveCanvasItem (juce::Point<int> wsLocal) const noexcept;
    // 是否正在画布内拖拽/调节滑条或打开瞬态面板（透明覆层空白缝隙穿透守卫用）
    bool hasActiveCanvasDragOrOverlay() const noexcept;

    // ======================================================
    // Toybox（v3.0.0）画布 / 工具栏接入
    // ======================================================
    // 画布空白点判定：在 canvas 内、且不在任何模块 / 拼豆贴画 / hit-test 洞上。
    bool isEmptyCanvasPoint (juce::Point<int> canvasPos) const;
    // 命中组件是否为工具栏 FPS 标签（FPS 玩笑彩蛋用）。
    bool isFpsLabel (juce::Component* c) const noexcept;
    juce::Label* getFpsLabel() noexcept { return &fpsLabel; }

    // Toybox 当前档位（1=Chill / 2=Normal / 3=Party），由 Editor 在档位自动
    //   变化时同步；用于「非 Off 档禁用双击添加模块菜单」的判断。
    //   TOY 切换按钮已删除，档位改由 ToyDirector 按连续互动次数自动升级。
    void setToyLevel (int level);
    int  getToyLevel() const noexcept { return toyLevel; }
    // Editor 下发的 ToyDirector（供 hookPanel 在几何变化时取消 actor）。
    void setToyDirector (ToyDirector* d) noexcept { toyDirector = d; }

    // 点击已置顶模块时的无操作 z-order 守卫与聚焦视觉清理
    bool isModuleTopmostAmongModules (const ModulePanel& panel) const noexcept;
    void clearOtherFocusVisuals (const ModulePanel& except);

    // 收集工作区内需要遮挡 GL ToyBox 粒子的覆盖层矩形（映射到 targetSpace 坐标系）
    void collectToyExclusionRects (const juce::Component& targetSpace,
                                   std::vector<juce::Rectangle<int>>& out) const;

    // 窗口边界实时拖拽缩放结束结算：提交延迟的 Undo 基线与布局持久化、重建高清底纹与波形/语谱缓冲
    void onInteractiveWindowResizeEnded();
    void setExplicitSwResizeActive (bool active) noexcept;
    bool isExplicitSwResizeActive() const noexcept { return explicitSwResizeActive_; }
    bool hasOpaqueBottomToolbar() const noexcept;

    static constexpr int getGridSize() noexcept { return gridSize; }

private:
    static constexpr int gridSize       = 8;
    static constexpr int margin         = 0;   // 0 = 模块可以紧贴窗口边框

    // 极简模式（milkdrop-only 插件变体）：隐藏 toolbar、canvas 满铺。
    bool minimalMode_ = false;
    // 注：原先这里还有 defaultModuleW/H 两个 workspace 级常量，现已废弃。
    //   每个模块的"初始大小"由派生类在构造里调用 ModulePanel::setDefaultSize
    //   自行声明，Workspace 通过 panel->getDefaultWidth/Height 或
    //   getDefaultSizeForType(ModuleType) 取值，避免一刀切。

    juce::Rectangle<int> snapRect(juce::Rectangle<int> r) const;
    void snapToGrid(ModulePanel& panel);

    // Phase E —— 边缘/邻居吸附：对 r 结合 except 之外的已有模块（及可选外部浮窗）做吸附对齐，并把
    // 命中的对齐坐标填入 outGuides（水平线 Y 坐标 / 竖直线 X 坐标）
    juce::Rectangle<int> snapToNeighbours(juce::Rectangle<int> r,
                                          const ModulePanel* except,
                                          juce::Array<int>& outVGuides,
                                          juce::Array<int>& outHGuides,
                                          const std::vector<juce::Rectangle<int>>& extraNeighbours = {}) const;

    void notifyLayoutChanged();

    // 调色面板定位（懒创建：首次点击调色板预览方块时才构造；超出窗口时提升为独立桌面窗口）
    void ensurePalettePanel();
    void updatePalettePanelPlacement();

    juce::Rectangle<int> findNextSlot(int w, int h) const;

    void hookPanel(ModulePanel& panel);

    // 把拼豆图片层抬到所有模块之上（图片=贴纸语义；详见实现处注释）
    void raisePerlerLayersAboveModules();

    // 诊断：工作区 paint 次数（见 diagGetPaintTicks）
    juce::uint32 diagPaintTicks = 0;

    juce::OwnedArray<ModulePanel> modules;

    // ---- v3.0.1：抬头双击最大化状态 ----
    //   SafePointer：模块被删除（关闭 / 切换预设 clearAllModules）后自动置空。
    juce::Component::SafePointer<ModulePanel> maximizedPanel;
    juce::Rectangle<int> maximizedRestoreBounds;   // 双击前的原始 bounds（存档也用它）
    juce::Point<int>     maximizedAppliedSize;     // 应用最大化后的尺寸（用于识别"用户是否真的缩放过"）
    juce::Point<int>     maximizedCanvasSize;      // 最大化时的 canvas 尺寸（画布没变时 reapply 不动模块）
    juce::Rectangle<int> computeMaximizedBoundsFor (ModulePanel& panel) const;
    void reapplyMaximizeIfNeeded();

    // 模块弹出功能开关（Standalone=true，插件模式=false）
    bool popOutEnabled_ = true;
    bool pluginHostMode_ = false;
    std::unique_ptr<juce::FileChooser> activeFileChooser_;

    // 脱离态模块追踪：moduleId → (moduleType, 脱离前的 workspace 内 bounds)
    // 仅运行期使用：popOutModule 写入，dockModule 移除；不参与布局存档。
    std::map<juce::String, FloatingState> floatingModuleStates_;

    // 底部工具栏里的主题选择器（XP 画图调色板样式）
    ThemeSwatchBar themeBar;

    // 调色面板（点击预览方块/"+"时在左下角展开；调色板重构，替换旧双色取色器）
    std::unique_ptr<PalettePanel> palettePanel;

    // 弹出前给一次"刷新条目"机会的 ComboBox（JUCE 的 ComboBox 没有 about-to-show 回调；
    //   鼠标 / 键盘两条触发路径最终都走 showPopup()，在这里拦一次最稳）。
    class RefreshingComboBox : public juce::ComboBox
    {
    public:
        std::function<void()> onAboutToShowPopup;

        void showPopup() override
        {
            if (onAboutToShowPopup)
                onAboutToShowPopup();
            juce::ComboBox::showPopup();
        }
    };

    // 底部工具栏里的音频信号源下拉（位于主题栏与 Hide 按钮之间）
    RefreshingComboBox             audioSourceBox;
    juce::Array<AudioSourceItem>   audioSourceItems;
    juce::Label                    audioSourceLabel;    // "Source:" 前缀标签

    // 独立版显示音源与增益，插件版只显示增益。
    bool                           audioSourceUiVisible = true;

    // 内置预设只在独立版显示，插件保留本地保存和读取。
    bool                           layoutPresetUiVisible = true;

    bool                           saveLoadUiVisible     = true;
    bool                           workshopUiVisible     = false;



    // 右上角的 Hide/Show 按钮（隐藏白色底框 + 控制区）
    HideChromeButton hideBtn;
    struct FooterActionButton : public y2k::ui::NavigationControl<juce::TextButton>
    {
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    FooterActionButton toolbarOverflowBtn, shareCardBtn, workshopBtn_, pluginViewBtn_;
   #if defined(Y2K_PETJAM_INTEGRATED)
    FooterActionButton petStorageBtn_;
   #endif
    void showFooterActions (juce::Component&, bool workshop, bool share, bool pluginView);
    void layoutFooter();
    bool             chromeVisible = true;
    bool             pureMeterMode_ = false; // 纯仪表隐藏模式：隐藏所有模块抬头/外框并锁定模块大小

    // 布局锁定态（v1.8.3）：true = 一切拖动/resize 交互均早退。由 Editor 在
    //   锁定按钮切换时同步下发。本标志不参与 workspace 自己的 XML 序列化（
    //   避免与旧 layout XML 无此字段的兼容性问题），而是由 Processor 统一持久化。
    bool             layoutLocked = false;
    bool             autoHideActive = false;  // v1.8.6：auto-hide 模式下按钮始终显示 "Show"

    // 隐藏态浮层：纯仪表模式下已废除顶栏/底栏悬停浮现，仅保留右上角单颗极简 Show 唤醒按钮
    bool             toolbarOverlayRevealed = false;
    bool             cornerShowRevealed_    = false;
    juce::uint32     lastPureMeterMenuMs_   = 0;
    juce::Rectangle<int> overlayPassThroughRect;

    // 底部工具栏的背景板：绘制凸起面板 + 分隔线，并吞掉落在工具栏条带上的鼠标事件，
    //   防止点穿到下方模块。正常态与 Hide 浮层态只要工具栏可见即处于模块之上。
    struct ToolbarOverlayBackdrop : public juce::Component
    {
        explicit ToolbarOverlayBackdrop (ModuleWorkspace& o) : owner (o) { setInterceptsMouseClicks (true, false); }
        void paint (juce::Graphics& g) override;
        ModuleWorkspace& owner;
    };
    std::unique_ptr<ToolbarOverlayBackdrop> toolbarBackdrop;

    void paintToolbarBackground (juce::Graphics& g, juce::Rectangle<int> tb);

    // Chrome 切换过渡期标志（由 beginChromeTransition/endChromeTransition 设置）
    //   · true 期间，resized() 末尾的"模块越界 clamp"会被跳过，
    //     避免 Show 过程中 canvas 暂时比窗口实际尺寸小导致模块被永久夹小。
    bool             chromeTransitionActive = false;

    // 启动恢复保护标志（Standalone 窗口/全屏/chrome 几何完全就绪前跳过模块 clamp）
    bool             startupRestorePending_ = false;
    bool             backdropWindowTransitionPending_ = false;
    // 工具栏局部重排计数（>0 期间 resized() 仅重排工具栏与浮层，
    //   跳过模块越界 clamp 与"窗口尺寸变化关闭调色工作台"逻辑）
    int              moduleClampSuppressDepth_ = 0;

    // FPS 限制按钮 + 实时 FPS 标签（右上角，Hide 按钮左侧）
    //   · 按钮文案循环："30FPS" → "60FPS" → "120FPS" → "no limit"（中文：不限制）
    juce::TextButton fpsBtn;
    juce::Label      fpsLabel;
    int              fpsLimit = 120; // 30 / 60 / 120 / 0（0=无上限）
    juce::String     powerStatusOverride_;

    // 界面语言选择下拉框（FPS 区右侧、分割线之后）
    //   · 折叠态显示当前语言自称（English / 简体中文 / 繁體中文 / 日本語 / 한국어 ...）
    //   · 展开态弹出全部语言列表（code + 自称），切换由 y2k::i18n::setLanguage 广播
    y2k::ui::LanguageDropdownBox langBox;
public:
    // 语言切换后由 Editor 调用：刷新语言下拉框选中项并重排工具栏
    void refreshLanguageUi();
    juce::ComboBox& getLanguageDropdownForTest() noexcept { return langBox; }
private:

    // 兼容旧存档属性（底部全局 FFT Size 控件已移除，各频谱模块现均使用各自独立的 FFT 规则）
    int              fftSize = 2048;

    int              toyLevel = 1;   // ToyLevel::Chill
    ToyDirector*     toyDirector = nullptr;

    // FPS 按钮专用的 mini LookAndFeel：仅重写 getTextButtonFont 把 "30FPS" / "60FPS"
    //   / "120FPS" / "∞FPS" 渲染得比全局按钮字号更小一点。
    //   具体类型在 .cpp 里定义（轻量封装 juce::LookAndFeel_V4），这里用 pimpl
    //   前向指针避免把实现细节暴露到头文件。
    std::unique_ptr<juce::LookAndFeel> fpsMiniLnf;

    // 输入增益：gain 按钮（位于 hide 左侧）+ 上方弹出控制条
    struct AudioButton final : public y2k::ui::NavigationControl<juce::TextButton>
    {
        explicit AudioButton (ModuleWorkspace& parent) : owner (parent) {}
        void paintButton (juce::Graphics&, bool, bool) override;
        ModuleWorkspace& owner;
    };
    AudioButton      gainBtn { *this };
    juce::String selectedSourceLabel() const;
    juce::String gainReadout() const;
    void refreshAudioReadout();
    void requestAudioSource (const juce::String& id);
    int  firstSourceInMenu (const juce::String& menuName) const;   // audioSourceItems 下标；没有这个菜单 = -1
    void showSourceMenu (juce::Component& anchor, const juce::String& menuName);
    void positionAudioPanel();
    juce::Slider     gainSlider;
    bool             gainPopupVisible = false;
    float            inputGainDb      = 0.0f;

    // 拖动中标志。
    //   · 拖拽期间禁止对 gainSlider 做 setVisible(false) / setBounds()：
    //     JUCE 的鼠标拖拽一旦遇到组件被隐藏或移动，捕获状态会残留，
    //     表现为整个界面不再响应鼠标（Hide 态下 30Hz 悬停轮询收起浮层时
    //     正好会触发这条路径，是"拖 gain 卡死"的根因）。
    bool             gainSliderDragging = false;
    bool             gainDragDirty_     = false;
    juce::ValueTree  gainDragPreChangeTree_;

    // gain 弹出控制条的底板：凸起面板 + 0dB 参考线 + 右侧 dB 数值。
    //   · 用独立子组件承载，而不是在 paintOverChildren() 里手绘：
    //     旧做法把底板画在 paintOverChildren（层级在子组件之上），因此必须
    //     再手动把 slider 重画一遍盖回去，且入口条件写的是 chromeVisible ——
    //     Hide 浮层态下 chromeVisible 恒为 false，底板整段被跳过，
    //     于是只剩轨道和控制头，边框与轮廓全部丢失。
    //   · 改为子组件后，层级由 z-order 保证，常驻态 / Hide 浮层态行为一致。
    struct GainPopupBackdrop : public juce::Component
    {
        explicit GainPopupBackdrop (ModuleWorkspace&);
        void paint (juce::Graphics& g) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        int desiredHeight() const;
        void sync();
        struct Choice : public y2k::ui::NavigationControl<juce::TextButton>
        {
            void paintButton (juce::Graphics&, bool, bool) override;
            juce::String label, detail;
            bool opensMenu = false;   // 程序采集整行展开，设备另有独立按钮
        };
        Choice outputBtn, micBtn, appsBtn;
        struct DeviceMenuButton : public y2k::ui::NavigationControl<juce::TextButton>
        {
            void paintButton (juce::Graphics&, bool, bool) override;
        };
        DeviceMenuButton outputMenuBtn, micMenuBtn;
        PinkXP::TitleBarCloseButton closeBtn;
        juce::TextButton resetBtn, permissionsBtn, retryBtn;
        juce::Rectangle<int> gainRow, meterRow, sourceHint;
        bool external = false;
        ModuleWorkspace& owner;
    };
    std::unique_ptr<GainPopupBackdrop> gainPopupBackdrop;

    // 弹窗底板矩形（含右侧数值区），供 resized() 与 setGainPopupVisible() 共用
    void closeFloatingAudioPanel();

public:
    // Hide 浮层态下 Editor 的 30Hz 悬停轮询需要知道"用户正按着 gain 滑块"或"调色工作台正展开"，
    //   否则可能在拖拽中途或鼠标移入悬浮调色工作台时误收起浮层并关闭弹窗。
    bool isGainSliderDragging() const noexcept { return gainSliderDragging; }
    bool isPalettePanelShowing() const noexcept;
    // 切入透明穿底模式时收起全部残留浮层（调色工作室 / More 溢出条 / Gain 弹窗 / 模块设置抽屉）
    void dismissTransientOverlays();
private:

    // ------------------------------------------------------------
    // gainPopup 全局点击外部关闭监听器
    //   · popup 打开时 attach 到 juce::Desktop 的全局 MouseListener
    //   · 任何 mouseDown 若落点不在 gainSlider 的屏幕矩形内即关闭 popup
    //   · 关闭或析构时 detach，避免悬空回调
    // ------------------------------------------------------------
    class GainPopupDismissListener : public juce::MouseListener, public juce::ComponentListener
    {
    public:
        explicit GainPopupDismissListener (ModuleWorkspace& ownerRef) : owner (ownerRef) {}
        void componentMovedOrResized (juce::Component&, bool, bool) override;
        void componentVisibilityChanged (juce::Component&) override;
        void mouseDown (const juce::MouseEvent& e) override;
    private:
        ModuleWorkspace& owner;
    };
    GainPopupDismissListener gainPopupDismissListener { *this };
    bool gainPopupListenerAttached = false;

    // ------------------------------------------------------------
    // 下拉框点击探针（仅诊断日志用）：记录 ComboBox mouseDown 时刻，
    //   与 PinkXPLookAndFeel::getOptionsForComboBoxPopupMenu 里的
    //   showPopup 时间戳做差，测"点击 → 弹菜单"的延迟（排查卡顿）。
    // ------------------------------------------------------------
    class ComboPopupProbe : public juce::MouseListener
    {
    public:
        explicit ComboPopupProbe (const juce::String& name) : name_ (name) {}
        void mouseDown (const juce::MouseEvent& e) override;
    private:
        juce::String name_;
    };
    ComboPopupProbe layoutPresetProbe { "layoutPreset" };
    ComboPopupProbe audioSourceProbe  { "audioSource" };

    // P3-1：记录 popup 打开时挂 MouseListener 的宿主（topLevelComponent）。
    //   析构 / setGainPopupVisible(false) 里需要用同一个指针 detach，
    //   不能 getTopLevelComponent() 现查 —— 因为那时父级可能已被拆除。
    juce::Component::SafePointer<juce::Component> gainPopupListenerHost;

    // 切换 popup 可见性（封装：负责 attach/detach 全局监听器 + 同步 gainSlider 可见性）
    void setGainPopupVisible (bool shouldBeVisible);

    // 主题订阅 token：切换主题时重新 setColour(fpsLabel) 以跟随 PinkXP::ink
    //   （暗色主题下 ink 是浅色，必须在主题切换后刷新缓存过的 Label colour，
    //    否则 fpsLabel 一直显示构造时的深色文字，在黑底上看不清。）
    int themeSubToken = -1;
    int          lastThemeLayoutSkin_     = -1;
    int          lastThemeLayoutBackdrop_ = -1;
    juce::uint32 lastThemeLayoutFontGen_  = 0;

    // Alignment lines are a persisted canvas preference, independent of snapping.
    bool             gridOverlayVisible = false;

    // P7 · 画布背景缓存（性能优化）：
    //   · 将 canvas 的 drawSunken + 网格点阵 + Grid 叠加线烘焙到离屏 Image，
    //     每帧 paint() 只需一次 drawImageAt，避免 ~13000 次 fillRect(1,1)。
    //   · resize / Grid toggle / 主题切换时标脏重建。
    //   · 缓存键：尺寸 + gridOverlayVisible + 当前主题 ID。
    juce::Image canvasBgCache;
    bool        canvasBgCacheDirty   = true;
    int         canvasBgCacheKey     = -1;   // themeId*100 + (custom 时的明暗)，见 rebuildCanvasBgCacheIfNeeded
    mutable juce::uint32 dropHintFontGen_ = 0;
    mutable juce::uint32 dropHintLangGen_ = 0;
    mutable int          dropHintCachedW_ = 0;

    // 预设：沿用 ComboBox 的键盘与辅助功能，按钮启动手风琴菜单。
    class AccordionTriggerBox final : public y2k::ui::NavigationControl<juce::ComboBox>
    {
    public:
        std::function<void()> onShowAccordionPopup;
        void paint (juce::Graphics&) override;
        void showPopup() override
        {
            if (onShowAccordionPopup)
            {
                onShowAccordionPopup();
                return;
            }
            juce::ComboBox::showPopup();
        }
        void mouseDown (const juce::MouseEvent& e) override
        {
            clearNavigationFocus();
            if (e.mods.isLeftButtonDown() && isEnabled() && onShowAccordionPopup)
            {
                onShowAccordionPopup();
                return;
            }
            juce::ComboBox::mouseDown (e);
        }
    };
    AccordionTriggerBox                           layoutPresetBox;
    std::unique_ptr<y2k::ui::PresetAccordionPopup> presetAccordionPopup_;
    // 防「关闭后立刻重开」：点击 preset 触发按钮时，弹窗可能先因失焦/外部点击被关闭，
    // 随后同一次点击又命中触发按钮 -> 150ms 内忽略重开请求，保证再次点击 = 干净关闭。
    juce::uint32                                   lastPresetPopupDismissMs_ = 0;
    static constexpr juce::uint32                  kPresetPopupReopenDebounceMs = 150;

    // 预设下拉动作项 ID（与 LayoutPreset 枚举 1..35 严格隔离）
    static constexpr int kPresetActionBase             = 1000;
    static constexpr int kPresetActionSaveLocal        = 1001;
    static constexpr int kPresetActionLoadLocal        = 1002;
    static constexpr int kPresetActionWorkshopPublish  = 1003;
    static constexpr int kPresetActionWorkshopDownload = 1004;
    static constexpr int kPresetActionOnboardingWizard = 1005;
    static constexpr int kPresetActionObsGuide         = 1007;
    static constexpr int kPresetActionShareCard        = 1008;
    static constexpr int kPresetActionExportVideo      = 1009;
    static constexpr int kPresetActionRestorePrePreset = 1010;
    static constexpr int kPresetActionCopyShortCode    = 1011;
    static constexpr int kPresetActionPasteShortCode   = 1012;
    static constexpr int kPresetActionAddModule        = 1013;
    static constexpr int kPresetActionTitleBackdrop    = 1014;
    static constexpr int kPresetActionFillCanvas       = 1015;
    static constexpr int kPresetActionClearCanvas      = 1016;
    static constexpr int kPresetActionUndoCanvas       = 1017;
    bool canUndoCanvasCommand() const;
    static constexpr int kPresetActionBackdropNormal       = 1020;
    static constexpr int kPresetActionBackdropGreenScreen  = 1021;
    static constexpr int kPresetActionBackdropTransparent  = 1022;
    static constexpr int kPresetActionBackdropClickThrough = 1023;
    static constexpr int kPresetActionBackdropOptions      = 1024;

    int              activeLayoutPresetId_ = -1;
    juce::File       lastPresetDirectory_;

    // stick 驻留态下拉的 placeholder 文本（= 当前条状预设名，由 Editor 回写）
    juce::String     stickPresetLabel { "Bar: Classic" };

    // 预设下拉是否至少含有一组可用功能（内置布局 / 本地预设 / 创意工坊）
    bool isPresetDropdownAvailable() const noexcept
    {
        return layoutPresetUiVisible || saveLoadUiVisible || workshopUiVisible;
    }

    // 重建预设下拉条目与悬停说明：
    //   · 顶部按可见性放入：保存预设到本地 / 载入本地预设 / 分享到创意工坊 / 从创意工坊下载预设
    //   · 下方在 layoutPresetUiVisible==true 时放入全部内置布局（普通态）或条状/侧栏布局（stick 态）
    void rebuildLayoutPresetItems();
    void updatePresetBoxTooltip();
    void launchSavePresetChooser();
    void launchLoadPresetChooser();

    // stick 模式按钮（Windows 专属：AppBar 硬 stick 驻留）与同层级独立壁纸模式按钮（位于 [吸附] 与 [布局预设 v] 之间）
    //   · STICK：进入 stick（未激活时显示）
    //   · X：退出 stick；T/B：顶/底切换（激活时显示，STICK 隐藏）
    //   · Wallpaper：一键切入动态桌面壁纸模式并呼出独立控制台弹窗 / 小悬浮球
    juce::TextButton stickBtn;
    juce::TextButton stickExitBtn;
    juce::ComboBox   stickToggleBtn;
    juce::TextButton wallpaperBtn;
    bool             stickActive    = false;
    int              stickEdge      = 0;      // 0=顶(T), 1=底(B), 2=左(L), 3=右(R)
    bool             stickUiVisible = true;   // false = 插件宿主模式，整组不显示也不占位

    class CanvasAddButton;
    std::unique_ptr<CanvasAddButton> canvasAddButton_;
    enum class AddPlacement { atPoint, fillAtPoint, fillLargest };
    void showAddMenu (AddPlacement placement, juce::Point<int> anchorScreenPos, juce::Point<int> canvasPos,
                      const juce::Array<ModuleType>& enabledOnlyTypes = {},
                      std::function<void()> onMenuClosed = nullptr,
                      ModulePanel* sourcePanel = nullptr);
    bool addMenuOpen_ = false, canvasFileDrag_ = false;
    bool canAddType (ModuleType t) const;
    ModulePanel& insertModule (std::unique_ptr<ModulePanel> panel, bool autoPosition, bool floatIfRequired);
    std::vector<juce::Rectangle<int>> canvasObstacles (bool forButton) const;
    void collectCanvasObstacles (bool forButton, std::vector<juce::Rectangle<int>>& result) const;
    void layoutAddPreview (ModuleType t);
    void commitCanvasAdd (ModuleType t, juce::Rectangle<int> expected,
                          const std::function<void()>& onCancel,
                          ModulePanel* source, juce::Point<int> localPoint);
    // 添加模块菜单（双击 / 右键空白区）hover 预览状态
    //   · 当用户在 PopupMenu 里悬停在某一模块名上时，在 canvas 的 hoverPreviewPos
    //     处绘制一个半透明的"模块占位框"（标题栏 + 模块名），给用户一个
    //     "放下去后大概长这样"的直觉提示。
    //   · 一旦菜单关闭（用户选中 / 取消）就清空，不残留在画面上。
    bool          hoverPreviewActive = false;
    // 兜底类型（菜单刚弹出、还没 hover 任何一项时用它算预览框尺寸）。
    ModuleType    hoverPreviewType   = ModuleType::spectrum;
    juce::Point<int> hoverPreviewPos { 0, 0 };
    bool fillAvailableSpace_ = false; // Canvas Add and Presets share fitted previews. Context menus stack freely.
    juce::Rectangle<int> hoverPreviewBounds_;
    std::unordered_map<int, juce::Point<int>> hoverMinSize_;

    // hover 预览 —— 每个 ModuleType 缓存一张"空态快照"（含完整子组件），
    //   首次 hover 时通过 factory 创建临时 ModulePanel → createComponentSnapshot
    //   渲染成 Image，之后直接半透明贴图，避免反复构造模块实例。
    //   主题切换后缓存全部失效（新主题的配色下必须重新渲染）。
    std::unordered_map<int, juce::Image> hoverPreviewCache;
    int hoverPreviewCacheThemeTag = -1;

    // hover 预览 —— 每个 ModuleType 的"默认大小"缓存（随 factory 懒查询）
    //   · getDefaultSizeForType 会 factory 构造一个临时 ModulePanel，读取其
    //     setDefaultSize 声明的 getDefaultWidth/Height 并缓存，之后 paintOverChildren
    //     / 脏区计算 / 预览快照等场景直接命中缓存。
    //   · 主题切换不影响默认尺寸，故此缓存不随主题切换失效。
    std::unordered_map<int, juce::Point<int>> hoverPreviewSizeCache;

    // 取（必要时在消息线程构造）指定 type 的纯软件预览快照。
    //   严禁在 OpenGL 渲染线程调用 factory 或 Direct2D createComponentSnapshot。
    const juce::Image& getHoverPreviewImage (ModuleType t);
    const juce::Image& findCachedHoverPreviewImage (ModuleType t) const noexcept;
    bool buildingHoverPreview_ = false;

    // 取指定 type 的"默认大小"（纯静态查表 + 缓存，绝不在绘制线程调用 factory）。
    juce::Point<int> getDefaultSizeForType (ModuleType t);

public:
    // 供 Editor::createModule() 识别当前是否处于菜单悬停预览构造期，
    //   跳过 Milkdrop 全局置位/预设扫描与 Winamp 磁盘配置读写/自动播放。
    bool isBuildingHoverPreview() const noexcept { return buildingHoverPreview_; }

    // 内部使用：AddMenuItemComponent 在 hover 变化时调用，更新预览状态并触发重绘。
    //   · t 为当前被高亮的模块类型；active=false 表示 hover 离开（菜单关闭/切别项前）
    void setAddMenuHoverPreview (bool active, ModuleType t);

private:

    // Toolbar 各控制区之间的竖线分隔符 X 坐标列表（由 resized() 统一写入，paint 时统一绘制）
    std::vector<int> toolbarDividerXs;

    ModuleFactory factory;
    // 添加模块菜单里按本表顺序列出；**不在本表里的类型 = 产品里不可添加**。
    //
    //   ⚠️ 本表默认是空的，真正的清单由 Editor 在构造时用
    //   setAvailableModuleTypes() 下发（见 PluginEditor.cpp，那里是唯一事实来源）。
    juce::Array<ModuleType> availableTypes;

    int nextIdCounter = 1;

    // Phase E —— 吸附指示（由 ModulePanel drag 时写入）
    juce::Rectangle<int> dragPreview;
    juce::Array<int>     dragPreviewVGuides; // 竖线 X 坐标
    juce::Array<int>     dragPreviewHGuides; // 横线 Y 坐标
    bool                 hasDragPreview = false;
    bool                 dragPreviewAutoDock_ = false;
    bool                 dragPreviewExternal_ = false;

    // 正在从 ValueTree 批量恢复布局，此期间静默通知避免递归
    bool suspendNotifications = false;

    // ======================================================
    // P4：onLayoutChanged 抑动合并（debounce）
    //   · notifyLayoutChanged() 在拼豆 cellSize/opacity 滑块拖动末尾、perler
    //     拖动/缩放每一次调整、批量导入等路径会被短时间内多次调用。每次
    //     都会触发 onLayoutChanged → saveLayoutAsXml()（遍历所有 Module +
    //     Perler，构造 ValueTree 再序列化成字符串），在 10+ 模块下单次就
    //     能达到毫秒级，连发时 macOS 上拖动会有明显卡顿。
    //   · 方案：把"真正的派发"延后到一个 16ms（~1 帧）单发计时器里。短时
    //     间内多次 notify 只会保留 1 次派发，用户感知是"松开后一瞬完成"。
    //   · flushPendingLayoutChange() 在析构/关键同步时立即触发待决派发，
    //     避免窗口关闭时漏写最后一次布局。
    // ======================================================
    struct LayoutChangeCoalescer : public juce::Timer
    {
        explicit LayoutChangeCoalescer (ModuleWorkspace& o) : owner (o) {}
        void timerCallback() override
        {
            stopTimer();
            owner.dispatchLayoutChangeNow();
        }
        ModuleWorkspace& owner;
    };
    LayoutChangeCoalescer layoutChangeCoalescer { *this };
    bool layoutChangePending = false;

    // 真正把通知派发给 onLayoutChanged（由 coalescer 或 flush 路径调用）
    void dispatchLayoutChangeNow();

public:
    // 窗口关闭/关键同步（如 Editor 在保存状态前）时：若有待决通知，立即 flush
    void flushPendingLayoutChange();

    // ======================================================
    // v3.5 全局撤回 / 重做（Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y）
    //   · 覆盖：删除/添加模块、移动/缩放/最大化、所有模块设置修改（连续滑块自动合并为 1 步）、
    //           切换布局预设、网格开关、输入增益、贴画增删移动缩放编辑。
    //   · 就地智能差量恢复：仍存活的同 ID 模块不销毁重建（保持实时缓冲与已打开设置面板不关），
    //     只补建被删模块、移除新增模块，并仅对发生变化的模块调用 restoreModuleSpecificState。
    // ======================================================
    bool canUndo() const noexcept { return ! undoStack_.empty() || wheelResizeUndoPending_; }
    bool canRedo() const noexcept { return ! redoStack_.empty(); }
    int  getUndoDepth() const noexcept
    {
        int d = (int) undoStack_.size();
        if (wheelResizeUndoPending_ && (undoStack_.empty() || undoStack_.back().coalesceKey != wheelResizeUndoKey_))
            ++d;
        return d;
    }
    int  getRedoDepth() const noexcept { return (int) redoStack_.size(); }
    bool undo();
    bool redo();
    void resetUndoHistory();
    void breakUndoCoalesce() noexcept;
    void beginUndoTransaction (const juce::String& description,
                               bool structural = true,
                               bool captureWindow = false);
    void endUndoTransaction();

    // 可选：由宿主 Editor 挂载，在涉及窗口几何变更的撤回事务（如切换布局预设）里
    //       一并保存并恢复主窗口尺寸/位置/全屏状态与尺寸约束。
    std::function<juce::ValueTree()>            onCaptureHostWindowState;
    std::function<void(const juce::ValueTree&)> onRestoreHostWindowState;

    struct ScopedUndoTransaction
    {
        ScopedUndoTransaction (ModuleWorkspace& ws,
                               const juce::String& desc,
                               bool structural = true,
                               bool captureWindow = false)
            : workspace (ws) { workspace.beginUndoTransaction (desc, structural, captureWindow); }
        ~ScopedUndoTransaction() { workspace.endUndoTransaction(); }
        ModuleWorkspace& workspace;
        JUCE_DECLARE_NON_COPYABLE (ScopedUndoTransaction)
    };

    // 统一键盘路由：若焦点在 TextEditor 上则让行；否则识别 Ctrl/Cmd+Z（撤回）与 Ctrl/Cmd+Shift+Z / Ctrl+Y（重做）
    bool handleUndoRedoKeyPress (const juce::KeyPress& key);

    // 顶部居中短暂浮层提示（Pink XP 风格，自动淡出；0 空闲开销）
    void showStatusToast (const juce::String& text, juce::uint32 holdMs = kToastHoldMs);
    void clearStatusToast();
    bool isStatusToastActive() const noexcept;
    juce::String getLastToastText() const noexcept { return toastText_; }
    bool isGainPopupVisible() const noexcept { return gainPopupVisible; }

private:
    struct AppearanceSnapshot;
    std::shared_ptr<const AppearanceSnapshot> appearancePreview_;
    void restoreAppearance (const AppearanceSnapshot&, bool restoreArrangement);

    struct UndoEntry
    {
        std::shared_ptr<const AppearanceSnapshot> beforeAppearance, afterAppearance;
        juce::ValueTree beforeTree;
        juce::ValueTree afterTree;
        juce::ValueTree beforeWindowState;
        juce::ValueTree afterWindowState;
        juce::String    description;
        juce::String    coalesceKey;
        juce::String    targetModuleId;   // 非空 = 作用于单个模块的内容/参数改动（撤回/重做时自动定位展开）
        juce::String    targetFocusHint;  // 选项/子面板定位提示（如 "drawer:..."、"effects"、"workspace:inputGain"）
        juce::uint32    timestampMs = 0;
        bool            structural  = true;
        bool            canvasCommand = false;
    };

    static constexpr size_t kMaxUndoSteps = 64;
    std::vector<UndoEntry>  undoStack_;
    std::vector<UndoEntry>  redoStack_;
    juce::ValueTree         undoBaselineTree_;
    juce::ValueTree         pendingPreChangeTree_;
    bool                    undoSuspended_ = false;
    int                     undoTransactionDepth_ = 0;
    juce::ValueTree         undoTransactionBefore_;
    juce::ValueTree         undoTransactionBeforeWindow_;
    juce::String            undoTransactionDesc_;
    bool                    undoTransactionStructural_ = true;
    bool                    undoTransactionCaptureWindow_ = false;

    void recordUndoStep (const juce::ValueTree& before,
                         const juce::ValueTree& after,
                         const juce::String& description,
                         const juce::String& coalesceKey,
                         bool structural,
                         const juce::ValueTree& beforeWindow = {},
                         const juce::ValueTree& afterWindow  = {},
                         const juce::String& targetModuleId  = {},
                         const juce::String& targetFocusHint = {});
    void commitUndoFromBaseline (const juce::String& description,
                                 const juce::String& coalesceKey = {},
                                 bool structural = true,
                                 const juce::String& targetModuleId  = {},
                                 const juce::String& targetFocusHint = {});
    void flushPendingWheelResizeUndo();
    struct WheelResizeUndoTimer final : public juce::Timer
    {
        explicit WheelResizeUndoTimer (ModuleWorkspace& o) noexcept : owner (o) {}
        void timerCallback() override
        {
            stopTimer();
            owner.flushPendingWheelResizeUndo();
        }
        ModuleWorkspace& owner;
    };
    WheelResizeUndoTimer wheelResizeUndoTimer_ { *this };
    bool                 wheelResizeUndoPending_ = false;
    juce::String         wheelResizeUndoDesc_;
    juce::String         wheelResizeUndoKey_;
    juce::String         wheelResizeUndoModuleId_;
    void syncUndoBaseline();
    void restoreSnapshotInPlace (const juce::ValueTree& targetTree);
    void revealUndoTarget (const UndoEntry& entry);

    // 短暂浮层提示状态（撤回 / 重做 / 纯仪表退出提示）
    juce::String         toastText_;
    juce::uint32         toastStartMs_ = 0;
    juce::uint32         toastHoldMs_  = kToastHoldMs;
    juce::Rectangle<int> lastToastBounds_;
    static constexpr juce::uint32 kToastHoldMs = 1200;
    static constexpr juce::uint32 kToastFadeMs = 350;
    struct ToastTimer : public juce::Timer
    {
        explicit ToastTimer (ModuleWorkspace& o) : owner (o) {}
        void timerCallback() override;
        ModuleWorkspace& owner;
    };
    ToastTimer toastTimer_ { *this };
    void drawStatusToast (juce::Graphics& g);
    void drawPureMeterHoverHint (juce::Graphics& g);
    float                pureMeterHoverHintAlpha_ = 0.0f;
    juce::Rectangle<int> lastPureMeterHoverHintBounds_;

    class PresetRestoreBanner;
    std::unique_ptr<PresetRestoreBanner> presetRestoreBanner_;
    juce::Component::SafePointer<juce::Component> quickStylePicker_;
    struct PresetRestoreBannerTimer final : public juce::Timer
    {
        explicit PresetRestoreBannerTimer (ModuleWorkspace& o) noexcept : owner (o) {}
        void timerCallback() override
        {
            if (owner.isPresetBannerHovered())
            {
                startTimer (2000);
                return;
            }
            stopTimer();
            owner.hidePresetRestoreBanner();
        }
        ModuleWorkspace& owner;
    };
    PresetRestoreBannerTimer presetRestoreBannerTimer_ { *this };
    bool hideRestoreBannerForCapture_ = false;
    bool committingTransaction_       = false;
    bool isPresetBannerHovered() const noexcept;
    void layoutPresetRestoreBanner();
    PresetRestoreBanner& ensureRestoreBanner();
    void discardStyleVisit() noexcept;
    void presentRestoreBanner (int timeoutMs);
    // Editor 在 chrome 隐藏态下指定的 hit-test 挖洞矩形（workspace 坐标系）
    //   · 落在这些矩形内的鼠标事件会被忽略（本组件 hitTest 返回 false），
    //     从而冒泡到父组件（Editor）去处理"浮动关闭按钮/标题文字点击"等顶部交互。
    //   · 空数组 = 无挖洞，默认响应所有像素（与 JUCE Component 默认行为一致）。
    juce::Array<juce::Rectangle<int>> hitTestHoles;

    // ======================================================
    // 拼豆像素画（PerlerImage） —— 拖入图片后的"画布贴画"
    //   · 每张贴画 = 一张像素化（每个 cell 10×10）+ 144 色量化后的 Image
    //   · 从 v2 起：每张贴画对应一个 PerlerImageLayer 子 Component，与 ModulePanel
    //     平级参与 JUCE 的 z-order；模块与图片之间按"后添加的在上"或显式 toFront
    //     的顺序互相遮挡。点击图片聚焦 → 调 layer->toFront(true) 让它冒到最上层。
    //   · 聚焦装饰（删除按钮 / cellSize 滑条 / PerlerBeads 复选框 / 缩放手柄）
    //     仍由 ModuleWorkspace::paintOverChildren 绘制在所有子组件之上 —— 因为
    //     它们只在"当前聚焦图片"周围出现，而聚焦图片已经 toFront 到最上，装饰
    //     不会视觉穿透到别的模块上。
    //   · 通过 mouseDown/mouseDrag/mouseUp 支持左键拖动（layer 鼠标穿透，
    //     事件直达 workspace，由 workspace 统一处理）
    // ======================================================
    struct PerlerImage
    {
        juce::Image    pixelImage;              // 已像素化 + 量化后的位图（cellsW*cellSize × cellsH*cellSize）
        juce::Point<int> topLeft { 0, 0 };      // canvas 坐标系左上角
        int            cellsW   = 0;            // 网格宽（列数）
        int            cellsH   = 0;            // 网格高（行数）
        int            cellSize = 10;           // 每个块的屏幕像素（固定 10）

        // 源图绝对路径（用于下次打开重建；空串 → 仅在内存存活，不持久化）
        juce::String   sourcePath;

        // "PerlerBeads" 渲染模式开关：
        //   · false（默认）→ 按原样绘制 pixelImage（实心方块贴画）
        //   · true          → 把每个像素块渲染为一个小圆环（镂空
        //                    "珠子"视觉；颜色仍取 pixelImage 的 cell 颜色）
        //   该 flag 会被序列化到布局存档中，跨会话保留。
        bool           perlerBeadsMode = false;

        // 图片的全局透明度（0.0 = 完全透明；1.0 = 完全不透明，默认）
        //   · 由聚焦态图片右侧的"透明度"滑条控制
        //   · 同时作用于像素贴画模式与 PerlerBeads 圆环模式
        //   · 序列化到 XML（属性名 perlerOpacity）；兼容旧档默认回退 1.0
        float          opacity = 1.0f;

        // 圆环模式离屏预烘焙缓存（SoftwareImageType，按物理像素缩放 1:1 烘焙）：
        //   避免每帧重建 cellsW × cellsH 个 juce::Path 导致主线程假死；
        //   pixelImage/cellSize/尺寸变化或关闭圆环模式时失效并释放。
        mutable juce::Image beadsCacheImage;
        mutable int         beadsCacheCellsW   = 0;
        mutable int         beadsCacheCellsH   = 0;
        mutable int         beadsCacheCellSize = 0;
        mutable float       beadsCacheScale    = 0.0f;

        void invalidateBeadsCache() const noexcept
        {
            beadsCacheImage    = {};
            beadsCacheCellsW   = 0;
            beadsCacheCellsH   = 0;
            beadsCacheCellSize = 0;
            beadsCacheScale    = 0.0f;
        }

        juce::Rectangle<int> getBounds() const noexcept
        {
            return { topLeft.x, topLeft.y,
                     pixelImage.getWidth(), pixelImage.getHeight() };
        }
    };

    // 前置声明：PerlerImageLayer 定义在 .cpp 里（私有实现，仅负责绘制单张图片）
    class PerlerImageLayer;

    // 纯仪表隐藏态纵向拉伸备份：窗口尺寸保持不变时，隐藏顶栏 + 底栏释放出的竖直空间
    // 按常规画布高度 → 隐藏画布高度等比拉伸全部模块，退出隐藏时按原坐标 100% 无损还原。
    struct PureMeterStretchBackup
    {
        bool active        = false;
        int  normalCanvasY = 0;
        int  normalCanvasH = 0;
        std::unordered_map<const ModulePanel*, juce::Rectangle<int>> moduleBounds;
        std::unordered_map<const PerlerImage*, juce::Point<int>>     perlerTopLefts;
    };
    PureMeterStretchBackup pureMeterStretch_;
    void capturePureMeterStretchBackup (juce::Rectangle<int> normalCanvas);
    void applyPureMeterVerticalStretch();
    void restorePureMeterVerticalStretch (juce::Rectangle<int> previousHiddenCanvas);
    void clearPureMeterStretchBackup() noexcept;

    // 窗口边界拖拽智能自适应参考快照（无损双向共缝缩放，消除漂移与乱飞）
    struct ResizeReferenceState
    {
        bool                 valid = false;
        juce::Rectangle<int> refCanvas;
        juce::Rectangle<int> lastAppliedCanvas;
        std::unordered_map<const ModulePanel*, juce::Rectangle<int>> refBounds;
        std::unordered_map<const ModulePanel*, juce::Rectangle<int>> lastAppliedBounds;
    };
    ResizeReferenceState resizeRef_;
    bool                 deferredResizeCommitPending_ = false;
    bool                 explicitSwResizeActive_      = false;
    void captureResizeReference();
    void invalidateResizeReference() noexcept;
    void adaptModulesToCanvasResize();

    // 工具栏文案实测宽度缓存：避免拖拽窗口每像素重复调用 ~12 次 HarfBuzz / GlyphArrangement 塑形
    struct ToolbarMetricsCache
    {
        bool         valid            = false;
        juce::uint32 appearanceGen    = 0;
        juce::uint32 fontGen          = 0;
        juce::uint32 langGen          = 0;
        int          btnH             = 0;
        int          presetW = 0, shareW = 0, shopW = 0, viewW = 0;
    };
    ToolbarMetricsCache toolbarMetricsCache_;

    juce::OwnedArray<PerlerImage>     perlerImages;
    // 平行数组：每个索引 i 对应 perlerImages[i] 的子 Component。
    //   · OwnedArray 保证 workspace 析构时自动销毁所有 layer Component
    //   · 所有涉及 perlerImages 增/删/重排的位置都必须同步维护这个数组，
    //     即 perlerLayers[i] 永远与 perlerImages[i] 对应同一张图片
    juce::OwnedArray<juce::Component> perlerLayers;

    // 聚焦态：当前被选中的图片索引（-1 = 未选中）
    int                 focusedPerlerIdx     = -1;

    // 删除按钮 hover/press 状态（与 ModulePanel 风格一致）
    bool                deleteBtnHovered     = false;
    bool                deleteBtnPressed     = false;

    // 图片拖动态（左键按住命中图片后进入）
    int                 draggingPerlerIdx    = -1;   // 正在拖动的图片索引（-1 = 未拖）
    juce::Point<int>    perlerDragOffset;            // 鼠标落点到图片左上角的偏移
    juce::Rectangle<int> perlerDragStartRect;        // 拖动起始时的矩形（用于 repaint 脏区）

    // 缩放手柄（顶点 8 个：上中/下中/左中/右中 + 四个角）
    enum class ResizeHandle
    {
        none,
        topLeft,    top,    topRight,
        left,               right,
        bottomLeft, bottom, bottomRight
    };

    // 缩放拖动态
    int                  resizingPerlerIdx  = -1;    // 正在缩放的图片索引
    ResizeHandle         activeResizeHandle = ResizeHandle::none;
    juce::Rectangle<int> resizeStartRect;            // 起始矩形（平移框用，不含量化）
    int                  resizeStartCellsW  = 0;
    int                  resizeStartCellsH  = 0;
    juce::Point<int>     resizeAnchorPos;            // 锤点固定的对角（画布坐标）
    juce::Rectangle<int> resizePreviewRect;          // 拖动中的预览框（临时，没量化）
    int                  resizePreviewCellsW = 0;
    int                  resizePreviewCellsH = 0;
    // 缩放拖动覆盖的最大脏区（合并历次 preview，用于彻底清除底图残留）
    juce::Rectangle<int> resizeDirtyUnion;

    // cellSize 竖直滑块拖动态
    int                  cellSizeDraggingIdx = -1;   // -1 = 未拖动 cellSize 滑块

    // Bug4：拖动 cellSize 滑块过程中只记录"目标 cellSize"，mouseUp 时才真正 rebuild。
    //   · 拖动时 paint() 用 pendingCellSize 绘制拇指位置，给用户即时反馈
    //   · -1 = 无待处理值（非拖动态）
    int                  pendingCellSize      = -1;

    // opacity 竖直滑块拖动态（图片右侧）
    //   · 与 cellSize 滑块对称；拖动过程中直接更新 PerlerImage::opacity
    //     + repaint（opacity 只影响绘制，改值代价低，不需要 "pending" 缓存）
    //   · -1 = 未在拖动 opacity 滑块
    int                  opacityDraggingIdx   = -1;

    // 聚焦框的几何帮助函数。handleSize 固定 8px。
    static constexpr int handleSize     = 8;
    static constexpr int deleteBtnSize  = 18;  // 与 ModulePanel 右上角 × 按钮同尺寸

    // 默认初始 cellSize（拖入图片时使用）；聚焦态可经左侧滑块在 [1..15] 内切换
    static constexpr int defaultCellSize = 4;
    static constexpr int minCellSize     = 1;
    static constexpr int maxCellSize     = 15;

    // 聚焦态图片左侧的 cellSize 竖直滑块（样式 Pink XP 像素凹槽 + 凸起拇指）
    static constexpr int cellSizeSliderW     = 14;   // 滑槽宽度
    static constexpr int cellSizeSliderGap   = 6;    // 滑块到图片左边的间距
    static constexpr int cellSizeSliderThumb = 10;   // 拇指高度

    juce::Rectangle<int> getHandleRect  (juce::Rectangle<int> imgBounds, ResizeHandle h) const;
    juce::Rectangle<int> getDeleteBtnRect (juce::Rectangle<int> imgBounds) const;
    ResizeHandle         hitTestHandle (juce::Rectangle<int> imgBounds, juce::Point<int> p) const;

    // 聚焦态左侧 cellSize 滑块几何
    juce::Rectangle<int> getCellSizeSliderBounds (juce::Rectangle<int> imgBounds) const;
    juce::Rectangle<int> getCellSizeThumbBounds  (juce::Rectangle<int> imgBounds, int cellSize) const;
    // 根据滑槽内的 y 坐标反算 cellSize（会 clamp 到 [minCellSize..maxCellSize]）
    int                  cellSizeFromSliderY     (juce::Rectangle<int> imgBounds, int y) const;

    // 聚焦态图片"右侧"opacity 滑块几何（样式与左侧 cellSize 滑块对称）
    //   · 语义：上 = 完全不透明 (1.0)，下 = 完全透明 (0.0)
    //   · 只在 focusedPerlerIdx >= 0 且对应图片存在时绘制 / hit-test
    juce::Rectangle<int> getOpacitySliderBounds  (juce::Rectangle<int> imgBounds) const;
    juce::Rectangle<int> getOpacityThumbBounds   (juce::Rectangle<int> imgBounds, float opacity) const;
    // 根据滑槽内的 y 坐标反算 opacity（会 clamp 到 [0, 1]）
    float                opacityFromSliderY      (juce::Rectangle<int> imgBounds, int y) const;

    // 聚焦态装饰外包框（图片 + 四周所有装饰：左 cellSize 滑条 / 右 opacity
    // 滑条 / 上手柄+× / 下 PerlerBeads 复选框）。用于：
    //   · 聚焦图片时把 layer 子组件 bounds 扩大到此区域，使所有装饰区的
    //     鼠标事件都能被 layer 拦截（而不会冒泡到下方被遮挡的模块上）
    //   · repaint 脏区计算统一
    juce::Rectangle<int> getDecoratedBounds      (juce::Rectangle<int> imgBounds) const;

    // 聚焦态图片下方的 "PerlerBeads" 复选框几何（整行可点击 = 方框 + 文字）
    //   · 仅在 focusedPerlerIdx >= 0 时可见/可交互
    //   · 返回矩形为整行命中区；内部方框位于行首
    juce::Rectangle<int> getPerlerBeadsCheckboxBounds (juce::Rectangle<int> imgBounds) const;
    juce::Rectangle<int> getPerlerBeadsCheckboxBoxRect (juce::Rectangle<int> imgBounds) const;

    // 聚焦态复选框尺寸常量
    static constexpr int perlerBeadsRowH      = 18;   // 整行高度
    static constexpr int perlerBeadsBoxSize   = 14;   // 内部方框尺寸
    static constexpr int perlerBeadsRowGap    =  6;   // 图片底部到复选框顶部的间距

    // 把一张拼豆贴画按 "圆环模式" 渲染到画布（替代 drawImageAt）：
    //   · 每个 cell 读取 pixelImage 的中心像素颜色作为该圆环颜色
    //   · 圆环外径 ≈ cellSize/2，内径 ≈ cellSize * 0.2（中空珠子比例）
    //   · alpha==0 的 cell 跳过，保留贴画原始透明区域
    void drawPerlerImageAsBeads (juce::Graphics& g, const PerlerImage& img, float opacity = 1.0f) const;

    // 对指定原图执行：1) 按 cellSize×cellSize 平均降采样；2) 直接使用每格原图平均色；
    //   3) 返回"最终贴画"的 juce::Image（尺寸 = cellsW*cellSize × cellsH*cellSize）。
    //   · maxCellsOnLongSide 用于限制长边格子数（避免超大图卡顿）
    static juce::Image buildPerlerImage (const juce::Image& source,
                                         int cellSize,
                                         int maxCellsOnLongSide,
                                         int& outCellsW,
                                         int& outCellsH);

    // 按指定格子数量化（聚焦态缩放后使用；返回的 Image 尺寸 = targetCellsW*cellSize × targetCellsH*cellSize）
    static juce::Image buildPerlerImageFixed (const juce::Image& source,
                                              int cellSize,
                                              int targetCellsW,
                                              int targetCellsH);

    // 根据 canvas 坐标返回命中图片的索引（从最前 z-order 开始找，-1 = 未命中）
    int hitTestPerlerImageAt (juce::Point<int> p) const;

    // 加载并加入一张图片（file → buildPerlerImage → append）；失败返回 false
    //   fixedCellsW/H > 0 时：按指定格子数量化（用于从持久化恢复）
    //   topLeftOverride 非 nullptr 时：直接使用该位置作为左上角（用于恢复）；否则以 dropCanvasPos 为中心居中放置
    bool addPerlerImageFromFile (const juce::File& file,
                                 juce::Point<int> dropCanvasPos,
                                 int fixedCellsW = 0,
                                 int fixedCellsH = 0,
                                 const juce::Point<int>* topLeftOverride = nullptr,
                                 int forcedCellSize = 0);



    // 对指定图片重新按新格子数量化（缩放手柄松开时调用）
    //   · 优先用 sourcePath 重新加载原图重量化；源图不可用则基于当前 pixelImage 降级量化
    void rebuildPerlerImage (int idx, int newCellsW, int newCellsH);

    // 重载：同时修改 cellSize（聚焦态左侧像素大小滑块拖动时调用）
    //   · newCellSize 范围 [1..15]
    //   · 网格数 cellsW/cellsH 保持不变，仅像素尺寸变化；贴画屏幕像素尺寸同比缩放
    void rebuildPerlerImageCellSize (int idx, int newCellSize);

    // 删除当前聚焦图片（由 Delete 键 / 右上角 × 触发）
    void deleteFocusedPerlerImage();

    // 刷新鼠标指针形状（根据聚焦图片 + 当前鼠标位置下的 handle）
    void updatePerlerCursorFor (juce::Point<int> canvasPos);

    // 键盘：监听 Delete 删除聚焦图片
    bool keyPressed (const juce::KeyPress& key) override;



    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ModuleWorkspace)
};

#endif // PBEQ_MODULE_WORKSPACE_H_INCLUDED
