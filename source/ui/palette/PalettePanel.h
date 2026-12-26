// ==========================================================
// PalettePanel.h —— 调色面板（替换旧 CustomThemePicker）
//
//   需求对应：
//     R2/R3   展开调色面板、实时作用于工作区、应用并保存/还原
//     R4      撤销/重做（≥20 步）+ A/B 对比
//     R5/R6   简单模式：色相环 + 明暗 + 氛围 + 和谐 + 随机 + 锁定
//     R7/R8/R9 高级区：语义角色行（hex + 吸管 + 自动/手动）+ 轻量取色器
//     R11-R14 我的主题（命名/重命名/删除/排序）、分享码、导入导出、
//             桌面纹理/标题图标选择、Reset
//     R15/R16 迷你预览卡 + 质量徽章
//     S6      16ms 节流实时预览
//
//   面板内所有控件走 PinkXP LookAndFeel（Y2K 像素风）。
// ==========================================================
#pragma once

#include <JuceHeader.h>
#include "source/ui/PinkXPAlertDialog.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/palette/ThemeSpec.h"
#include "source/ui/palette/PaletteGenerator.h"
#include <memory>
#include <vector>

// 前向声明（避免把整个 PinkXPStyle 拖进来）
namespace PinkXP
{
    class ThemeLibrary;
}

// ------------------------------------------------------------
// HueRing —— 色相环（R5）：环上颜色按"当前明暗/vibe 下的最佳 accent"渲染
// ------------------------------------------------------------
class HueRing : public juce::Component
{
public:
    HueRing();

    void paint(juce::Graphics& g) override;
    void resized() override {}
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

    void setHue(float h)               { hue_ = y2kpal::wrapHue(h); repaint(); }
    float getHue() const noexcept      { return hue_; }
    void setContext(float vibe, float neon, int brightness) noexcept
    {
        if (vibe != vibe_ || neon != neon_ || brightness != brightness_)
            ringDirty_ = true;   // 环颜色只随 vibe/neon/明暗变化，标脏待重建
        vibe_ = vibe;
        neon_ = neon;
        brightness_ = brightness;
        repaint();
    }

    std::function<void(float)> onHueChanged;          // 拖动中实时回调
    std::function<void()>      onHueDragStart;        // 按下瞬间
    std::function<void()>      onHueDragEnd;          // 松手（拖动结束提交点）

private:
    float hue_ = 330.0f;
    float vibe_ = 1.0f;
    float neon_ = 0.0f;
    int   brightness_ = 0;
    bool  dragging_ = false;
    uint32 lastDragRepaintMs_ = 0;

    // 环预渲染缓存 + 几何像素掩码：
    //   · 几何（x, y, hueIdx, alpha）只随物理像素尺寸变化，一次计算永久复用（零重复 sqrt/atan2）；
    //   · 每次 vibe/neon/明暗变化只需更新 360 色查表并按掩码回填像素（< 0.2ms）。
    struct RingPixel
    {
        uint16_t x;
        uint16_t y;
        uint16_t hueIdx;
        uint8_t  alpha;
    };
    juce::Image            ringImage_;
    std::vector<RingPixel> ringMask_;
    int                    maskW_ = 0;
    int                    maskH_ = 0;
    bool                   ringDirty_ = true;

    void rebuildRing(int w, int h, float scale);
};

// ------------------------------------------------------------
// MiniPreviewCard —— 面板内迷你预览卡（R15）
//   数据源是面板的 lastGen_（拖动期间也实时），而非 PinkXP 全局
//   （全局只在"提交主题"时更新，会导致拖动中预览卡不动）。
// ------------------------------------------------------------
class MiniPreviewCard : public juce::Component
{
public:
    void paint(juce::Graphics& g) override;

    void setGen(const y2kpal::GeneratedTheme* gen) noexcept { gen_ = gen; }

private:
    const y2kpal::GeneratedTheme* gen_ = nullptr;
};

// ------------------------------------------------------------
// SvHuePicker —— 轻量取色器（R9）：饱和度-明度方块 + 色相条，Y2K 像素风
// ------------------------------------------------------------
class SvHuePicker : public juce::Component
{
public:
    SvHuePicker();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

    void setColourToEdit(juce::Colour c);
    void setCurrentColour(juce::Colour c);
    juce::Colour getCurrentColour() const { return current_; }
    std::function<void()>             onDragStart;       // 按下进入实时预览态
    std::function<void(juce::Colour)> onColourChanged;   // 拖动中实时回调（同步联动主界面）
    std::function<void(juce::Colour)> onDragEnd;         // 松手（退出预览并提交终帧）
    std::function<void(juce::Colour)> onAccepted;        // 点 OK 时

private:
    enum class DragZone { none, sv, hue };
    juce::Rectangle<int> svRect_;
    juce::Rectangle<int> hueRect_;
    juce::Rectangle<int> okRect_;
    juce::Colour current_;
    float    hue_ = 0.0f, sat_ = 1.0f, val_ = 1.0f;
    bool     dragging_ = false;
    DragZone dragZone_ = DragZone::none;

    void updateFromMouse(juce::Point<int> p);
    void commitColour();
};

// ------------------------------------------------------------
// RoleRow —— 高级区单角色行（R7/R8）
// ------------------------------------------------------------
class RoleRow : public juce::Component
{
public:
    RoleRow();

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setup(int role,
               std::function<void(int, y2kpal::Rgb8)> onManualSet,
               std::function<void(int)> onAutoReset,
               std::function<void(int)> onPick);

    // 刷新行显示（来自 spec.overrides + 生成结果）
    void refresh(const y2kpal::ThemeSpec& spec, const y2kpal::GeneratedTheme& gen);

private:
    // 输入框配色的**唯一写入口**：构造时一次 + 每次 refresh() 一次。
    //   绝不能在 paint() 里调用（paint 期改子组件属性会触发 colourChanged→repaint，
    //   导致同一帧内文本重绘/重影，且各行更新时机不一致）。
    void applyRowColours(bool darkMode);

    int  role_ = 0;
    juce::Label nameLabel_;
    juce::TextButton swatchBtn_;      // 色块 + ▶（点击弹取色器）
    PinkXP::SafeTextEditor hexEditor_;
    juce::TextButton autoToggle_;     // Auto 开关（按下=自动，弹起=手动锁定）

    std::function<void(int, y2kpal::Rgb8)> onManualSet_;
    std::function<void(int)> onAutoReset_;
    std::function<void(int)> onPick_;

    bool updating_ = false;   // 防止 hex 解析回写死循环
    y2kpal::Rgb8 lastShown_ { 0xff, 0xff, 0xff };   // 最近一次刷新显示的颜色（Auto 关闭时锁定它）

    // 增量刷新缓存：避免每次主题颜色微调都对 TextEditor 重复 applyFontToAllText / applyColourToAllText
    bool         coloursApplied_      = false;
    bool         lastDarkMode_        = false;
    juce::uint32 lastAppliedFontGen_  = 0;
    juce::uint32 lastContentArgb_     = 0;
    juce::uint32 lastFaceArgb_        = 0;
    juce::uint32 lastShdwArgb_        = 0;
    juce::uint32 lastSelArgb_         = 0;

    // hex 输入框与 Auto 开关之间的纯展示色块（实时显示当前角色颜色）
    y2kpal::Rgb8 displayColour_ { 0xff, 0xff, 0xff };
    juce::Rectangle<int> swatchViewRect_;
};

// ------------------------------------------------------------
// MyThemesList —— 我的主题列表（R11）
// ------------------------------------------------------------
class MyThemesList : public juce::Component
{
public:
    MyThemesList();

    void paint(juce::Graphics& g) override;
    void resized() override {}
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;

    // 面板提供的动作
    std::function<void(int)> onApply;
    std::function<void(int)> onRename;
    std::function<void(int)> onDelete;
    std::function<void(int)> onMoveUp;
    std::function<void(int)> onMoveDown;

    int  rowHeight = 24;
    void refreshLayout();

private:
    int hitTestRow(juce::Point<int> p) const;
    juce::Rectangle<int> rowBounds(int index) const;
    int hoverRow_ = -1;

    struct RowSwatchCache
    {
        y2kpal::Rgb8 accent  { 0xff, 0xff, 0xff };
        y2kpal::Rgb8 desktop { 0x00, 0x00, 0x00 };
    };
    std::vector<RowSwatchCache> rowSwatchCache_;
};

// ------------------------------------------------------------
// PalettePanel —— 主面板
// ------------------------------------------------------------
class PalettePanel : public juce::Component,
                     public juce::Button::Listener,
                     public juce::Timer
{
public:
    PalettePanel();
    ~PalettePanel() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void timerCallback() override;
    void buttonStateChanged(juce::Button*) override;
    void buttonClicked(juce::Button*) override {}   // Button::Listener 纯虚，空实现
    bool keyPressed(const juce::KeyPress& key) override;

    // 标题栏 × 按钮：完全复刻 ModulePanel 的自绘样式（无 TextButton）
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    void show();
    void dismiss();
    bool isShowing() const noexcept { return visible_; }

    // ---- 全局调色历史快照（供 ThemeSwatchBar / My Themes / Random 一键恢复上一次配色，#16）----
    struct SavedPalette
    {
        bool              wasCustom    = false;
        int               themeId      = 0;
        y2kpal::ThemeSpec spec;
        juce::String      customName;
        bool              decorActive  = false;
        int               decorThemeId = 0;
        y2kpal::Pattern   decorPattern = y2kpal::Pattern::Checker;
        int               decorIcon    = -1;
    };
    static SavedPalette currentPalette();
    static bool samePalette (const SavedPalette&, const SavedPalette&);
    static void restorePalette (const SavedPalette&, bool clearMatchingUndo);
    // Embedded editing has its own Undo Palette stack until the parent closes.
    void useAppearanceHistory (bool enabled);
    static void capturePreviousPaletteSnapshot();
    static bool canUndoPreviousPalette() noexcept;
    static bool undoPreviousPalette();
    static void clearPreviousPaletteSnapshotForTest() noexcept;
    juce::Button& getUndoPaletteButtonForTest() noexcept { return undoPaletteBtn_; }
    HueRing*      getHueRingForTest() noexcept           { return hueRing_.get(); }

    // ---- 悬浮（独立桌面窗口）----
    //   主窗口被用户拉小后，面板高度可能超过窗口可用高度。此时由
    //   ModuleWorkspace 把面板提升为独立的临时桌面窗口（addToDesktop），
    //   使其可以延展到软件窗口之外，从而完整显示，并可按屏幕空间向上或
    //   向下展开。
    //   · mainWindow：主窗口顶层组件（用于外部点击关闭 + 检测主窗口移动）
    //   · 悬浮期间 LookAndFeel 会显式钉住当前像素风 LnF（脱离父链后否则会
    //     回退成系统默认外观）
    juce::Rectangle<int> floatingBoundsFor (juce::Rectangle<int> anchor, juce::Rectangle<int> workArea) const;
    void setFloating (bool shouldFloat, juce::Component* mainWindow = nullptr,
                      juce::Rectangle<int> bounds = {},
                      const y2k::ui::popup_guard::ResolvedSingleMonitor* monitor = nullptr);
    bool isFloating() const noexcept { return floating_; }

    std::function<void()> onClosed;         // 关闭时通知父组件
    std::function<void()> onHeightChanged;  // 面板高度变化（折叠展开）时通知父组件重定位
    std::function<void()> onOpenWorkshopPalette; // 仅 Steam Standalone 绑定：打开创意工坊配色/发布页

private:
    friend struct PalettePanelScrollTest;
    bool editingAppearance_ = false;
    std::vector<SavedPalette> appearanceHistory_;
    std::vector<SavedPalette>& editorHistory() noexcept;
    // ---- 打开面板时的快照（还原点，R3）----
    struct Snapshot
    {
        bool wasCustom = false;
        int  themeId = 0;
        y2kpal::ThemeSpec spec;
        juce::String customName;

        // 打开时的官方预设装饰覆盖（PinkXP::PresetDecor 的展开，避免头文件依赖 PinkXPStyle）
        bool            decorActive  = false;
        int             decorThemeId = 0;
        y2kpal::Pattern decorPattern = y2kpal::Pattern::Checker;
        int             decorIcon    = -1;
    };

    // ---- 控件 ----
    std::unique_ptr<HueRing> hueRing_;
    juce::TextButton modeDarkBtn_, modeLightBtn_;
    juce::Slider vibeSlider_, neonSlider_, tintSlider_;
    juce::Label vibeLabel_, neonLabel_, tintLabel_, modeLabel_, harmonyLabel_, patternLabel_, patternTintLabel_, iconLabel_, noteLabel_, badgeLabel_;
    juce::TextButton harmonyBtns_[5];
    juce::ComboBox patternCombo_, patternTintCombo_;
    juce::TextButton iconBtns_[y2kpal::kTitleIconCount];
    juce::ToggleButton followThemeIcon_;
    void refreshIconMode();
    juce::TextButton randomBtn_, compareBtn_, revertBtn_, saveBtn_, undoPaletteBtn_;
    MiniPreviewCard previewCard_;
    juce::TextButton advancedToggle_, myThemesToggle_;
    std::unique_ptr<RoleRow> roleRows_[y2kpal::kRoleCount];
    SvHuePicker svPicker_;
    juce::Point<int> pickerReturnPosition_;
    MyThemesList myThemesList_;
    std::unique_ptr<juce::Viewport> myThemesViewport_;
    juce::Label myThemesHint_;
    juce::TextButton copyCodeBtn_, pasteCodeBtn_, exportBtn_, importBtn_, workshopBtn_;

    // ---- 内嵌命名输入栏（插件模式下 JUCE_MODAL_LOOPS_PERMITTED=0，
    //   AlertWindow::runModalLoop 不可用，故命名/重命名走面板内嵌输入；
    //   独立极简 TextEditor LnF 阻断 PinkXP ASCII 像素字劫持，英文界面下输入中文主题名也不乱码）----
    struct NameEditorLookAndFeel final : public PinkXPLookAndFeel
    {
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override { return nullptr; }
    };
    NameEditorLookAndFeel nameEditorLnf_;
    juce::TextEditor nameEditor_;
    juce::TextButton nameOkBtn_, nameCancelBtn_;
    bool namePromptVisible_ = false;
    std::function<void(const juce::String&)> namePromptOnOk_;

    // ---- 面板内轻提示（toast，替代 JUCE 默认样式 AlertWindow 弹窗）----
    juce::Label toastLabel_;
    uint32 toastUntil_ = 0;

    // ---- 状态 ----
    y2kpal::ThemeSpec spec_;
    y2kpal::ThemeSpec hueAnchorSpec_;   // 色环拖动起点快照（消除连续帧 RGB8 量化漂移）
    y2kpal::ThemeSpec toneAnchorSpec_;  // Vibe/Neon/Tint 滑条锚点（支持经 Vibe=0 归灰再拉回无损复原原色相）
    y2kpal::GeneratedTheme lastGen_;
    Snapshot snapshot_;
    juce::String activeCustomName_ { "Custom" };
    bool visible_ = false;
    bool compareHeld_ = false;
    bool advancedOpen_ = false;
    bool myThemesOpen_ = false;
    int  pickingRole_ = -1;

    // 拖动状态：色环 / 滑条 / 高级取色器拖动期间走轻量实时预览（~24Hz 全局提交，
    // 色环本身与迷你预览卡保持 ~60Hz 跟手），松手退出预览并提交最终高精度帧，
    // 防止 60Hz 全窗高 DPI 位图重建与 GL 纹理上传导致拖动色环时帧率骤降。
    static constexpr uint32 kLiveApplyIntervalMs = 42u;
    bool   hueDragging_             = false;
    bool   sliderDragging_          = false;
    bool   liveDragActive_          = false;
    bool   liveApplyPending_        = false;
    bool   suppressThemeSubRefresh_ = false;
    bool   roleRowsDirty_           = true;
    uint32 lastLiveApplyMs_         = 0;

    void beginLiveDrag();
    void scheduleLiveApply();
    void flushLiveApply();
    void endLiveDrag(bool commitFinal = true);
    void syncNameEditorColours();

    void restoreSnapshotPreset();     // 对比 / 还原：恢复打开时的预设 + 其装饰覆盖

    // 标题栏 × 按钮 hover/pressed 状态（自绘，复刻 ModulePanel 样式）
    bool closeHovered_  = false;
    bool closePressed_  = false;
    juce::Rectangle<int> getCloseButtonBounds() const;

    // 主题库订阅
    int libToken_ = 0;
    int themeSubToken_ = -1;   ///< PinkXP 主题变更订阅（外部套用主题时刷新行配色）

    // 外部点击关闭监听
    class DismissListener;
    std::unique_ptr<DismissListener> dismissListener_;
    void attachDismissListener();
    void detachDismissListener();

    // 监听当前挂在哪里：内嵌态挂主窗口顶层组件，悬浮态挂 Desktop 全局监听
    //   （悬浮后本组件自成一个顶层窗口，收不到主窗口的鼠标事件）
    bool  dismissAttached_      = false;
    bool  dismissOnDesktop_     = false;
    juce::Component::SafePointer<juce::Component> dismissTargetComponent_;

    // ---- 悬浮态状态 ----
    bool floating_ = false;
    std::unique_ptr<juce::Viewport> floatingViewport_;
    bool floatingLookAndFeelPinned_ = false;   // 悬浮期间显式钉住 LookAndFeel
    juce::Component::SafePointer<juce::Component> floatingParent_;      // 归位用
    juce::Component::SafePointer<juce::Component> floatingMainWindow_;  // 主窗口（跟随检测）
    juce::Rectangle<int> floatingMainWindowBounds_;                     // 悬浮时的主窗口屏幕矩形

    // ---- 内部逻辑 ----
    void loadSpecIntoUi(const y2kpal::ThemeSpec& s);
    void applyCurrentSpec();                     // 实时预览（节流入口）
    void applySpecImmediately();                 // 立即应用
    void specChanged();                          // 参数变化统一入口：重新生成 + 节流应用
    void regenerateAndRefresh();                 // 重新生成 + 刷新角色行/徽章/预览
    void refreshRoleRows();
    void refreshBadge();
    void refreshUndoButtonState();
    void layoutUndoButton();
    void syncFromGlobalThemeIfExternal();
    void updatePanelHeight (const juce::Component* reveal = nullptr);
    void randomize();
    void enterCompare();
    void exitCompare();
    void revertToSnapshot();
    void saveCurrentAsUserTheme();
    void copyShareCode();
    void pasteShareCode();
    void exportCurrentToFile();
    void importFromFile();

    // 弹出内嵌命名栏（onOk 接收去空白后的名字）
    void promptForName(const juce::String& initial,
                       std::function<void(const juce::String&)> onOk);
    void closeNamePrompt(bool commit);

    // 自动生成一个未被占用的"My Palette N"名字（R11 保存/粘贴共用）
    juce::String nextAutoThemeName();

    // 某角色当前实际显示色（手动覆盖优先，否则取 lastGen_ 对应槽位）
    y2kpal::Rgb8 roleColourFor(int role) const;

    // 面板内轻提示（2 秒自动消失）
    void showToast(const juce::String& msg);

    std::unique_ptr<juce::FileChooser> activeFileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PalettePanel)
};
