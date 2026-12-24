#pragma once

// ==========================================================
// source/ui/OnboardingFlow.h
//   「5 秒首启场景 4 选 1」向导 + 四赛道定制新手引导覆盖层。
//
//   职责拆分：
//     1) 纯 C++ 状态机与文案/布局几何求解（零 OS 依赖，供单测直接验证）：
//          · Scenario（musicDesk / pixelPet / proAudio / streamOverlay）
//          · StepDescriptor（每条赛道 3 步定制交互引导与专属动作）
//          · computeCoachBubbleBounds（自适应全屏/标准窗/280px 矮条，零截断）
//     2) OnboardingChooserContent / OnboardingChooserDialog：
//          · 2×2 像素风场景卡片选择器（自绘 1-bit 像素图标，零 Emoji 缺字）
//          · 标题栏内置实时中/英切换与跳过；支持按键 1-4 秒选、Esc 跳过
//          · 独立顶层 DocumentWindow（Windows 强制 Software 引擎规避 AMD D2D）
//     3) OnboardingCoachOverlay：
//          · 按需创建/销毁（遵循 docs/ui-features.md §3，零常驻事件干扰）
//          · 聚光灯镂空 + Y2K 硬 2px 像素气泡 + 进度格 + 赛道专属一键动作按钮
//          · 随时支持「换场景 / 下一步 / 跳过 / 切语言」，彻底消除旧版卡死路径
//
//   美学红线（00-宪章.md / L0-08A）：
//     严格 0px 直角、硬 2px 边框、零圆角柔化、零渐变、硬偏移阴影。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/HoverHelp.h"
#include "source/ui/LanguageDropdownBox.h"
#include "source/ui/PinkXPStyle.h"

#include <array>
#include <functional>

namespace y2k::onboarding
{

enum class Scenario : int
{
    none          = 0,
    musicDesk     = 1,  // 听歌 / 副屏桌搭（按需打开复古音乐播放器 + 皮肤商店 + MilkDrop + 创意工坊）
    pixelPet      = 2,  // 电子宠物伴侣（VirtuPet 领养 + 听歌孵化 + 透明穿底陪伴）
    proAudio      = 3,  // 专业混音 / 编曲扒谱（混音工作台 + 齿轮参数 + 定向音频采集 + 扒谱）
    streamOverlay = 4,  // 主播直播 / OBS 挂件（VU/频谱/波形/极坐标声环 + 绿幕开/关引导 + 定向音源 + 隐藏边框）
    dawRecording  = 5   // 制作工程录屏（Track Card 歌曲信息铭牌 + 频谱 + 示波器 + 响度/调性 + 极净透明录屏）
};

inline constexpr int kScenarioCount = 5;

enum class SpotlightKind : int
{
    fullCanvas      = 0,
    moduleBounds    = 1,
    themeAndSkin    = 2,
    audioSource     = 3,
    presetsAndStick = 4,
    hideChrome      = 5,
    stickControl    = 6,
    exportVideo     = 7
};

enum class ActionKind : int
{
    none                 = 0,
    openRetroPlayer      = 1,
    openPalette          = 2,
    openWorkshop         = 3,
    adoptVirtuPet        = 4,
    openModuleGear       = 5,
    switchToTranscriber  = 6,
    toggleStickMode      = 7,
    openExportVideo      = 8
};

struct StepDescriptor
{
    Scenario      scenario                     = Scenario::none;
    int           stepIndex                    = 0;
    int           totalSteps                   = 3;
    SpotlightKind spotlight                    = SpotlightKind::fullCanvas;
    ActionKind    action                       = ActionKind::none;
    bool          allowCanvasRightClickForPet  = false;
    bool          preferSideOfSpotlight        = false;
    const char*   titleKey                     = "";
    const char*   bodyKey                      = "";
    const char*   actionButtonKey              = "";
};

// ---- 纯状态机与文案目录查询（零 GUI 依赖，可离线单测）----
Scenario scenarioFromInt (int raw) noexcept;
int      getStepCount (Scenario s) noexcept;
bool     isStickModeSupportedOnPlatform() noexcept;
bool     defaultAutostartForScenario (Scenario s) noexcept;

// 首启向导触发判定（零 OS 依赖）：
//   · 若显式存在 ui.firstRunCompleted 键 -> 严格以该值为准；
//   · 若不存在该键但已有老版本存档（filterState / ui.themeId / window.w / schemaVersion）
//     -> 一律视为存量升级老用户，返回 true，绝不打扰老用户；
//   · 纯净新装 -> 跟随 processorTutorialCompleted（新装默认 false）。
bool     resolveFirstRunCompleted (bool hasFirstRunKey,
                                   bool firstRunKeyValue,
                                   bool hadExistingUserSettings,
                                   bool processorTutorialCompleted) noexcept;

const char* scenarioTitleKey    (Scenario s) noexcept;
const char* scenarioSubtitleKey (Scenario s) noexcept;
std::array<const char*, 3> scenarioTagKeys (Scenario s, bool isSteamBuild) noexcept;

StepDescriptor getStepDescriptor (Scenario s,
                                  int stepIndex,
                                  bool isSteamBuild,
                                  bool petMenuOpen = false,
                                  PinkXP::BackdropMode activeBackdrop = PinkXP::BackdropMode::normal,
                                  bool stickActive = false,
                                  bool chromeHidden = false) noexcept;

// 计算引导气泡落位：保证永不遮挡目标（条件允许时）且永不溢出 editorBounds。
juce::Rectangle<int> computeCoachBubbleBounds (juce::Rectangle<int> editorBounds,
                                               juce::Rectangle<int> spotlight,
                                               int bubbleW,
                                               int bubbleH,
                                               bool preferSideOfSpotlight) noexcept;

// 在给定矩形内绘制 Crisp 1-bit 像素风格场景图标（不依赖任何 Unicode Emoji 字形）
void drawScenarioPixelIcon (juce::Graphics& g,
                            juce::Rectangle<int> area,
                            Scenario scenario,
                            bool highlighted);

// 在卡片内绘制硬边框像素风迷你工作区预览图（纯整数 fillRect/drawRect，零圆角零渐变）
void drawScenarioMiniPreview (juce::Graphics& g,
                              juce::Rectangle<int> area,
                              Scenario scenario,
                              bool highlighted);

// ==========================================================
// OnboardingChooserContent —— 4 选 1 场景卡片主视图组件
//   可嵌入顶层 OnboardingChooserDialog，也可在离线单测中直接离屏快照渲染。
// ==========================================================
class OnboardingChooserContent final : public juce::Component,
                                       public juce::TooltipClient
{
public:
    explicit OnboardingChooserContent (bool isSteamBuild, bool showAutostartOption = true);
    ~OnboardingChooserContent() override;

    juce::Point<int> computeRequiredSize() const;
    void refreshLanguageAndTheme();

    bool isAutostartChecked() const noexcept { return autostartChecked_; }
    bool isAutostartUserOverridden() const noexcept { return autostartUserOverridden_; }
    bool isAutostartOptionVisible() const noexcept { return showAutostartOption_; }
    void setInitialAutostartState (bool enabled, bool userOverridden = false);

    // 供顶层窗口挂载标题栏拖拽
    std::function<void (const juce::MouseEvent&)> onTitleDragStart;
    std::function<void (const juce::MouseEvent&)> onTitleDragMove;

    // 核心回调（调用前均拷贝至栈局部变量，安全支持回调内销毁本对象）
    std::function<void (Scenario)>       onScenarioChosen;
    std::function<void (Scenario, bool)> onScenarioChosenWithAutostart;
    std::function<void ()>               onWorkshopChosen;
    std::function<void ()>               onSkipChosen;
    std::function<void ()>               onLanguageCycled;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;
    juce::String getTooltip() override;

    // 测试/自动化辅助：获取各卡片与按钮矩形
    int                  getCardCount() const noexcept { return kScenarioCount; }
    int                  getFocusedCardIndexForTest() const noexcept { return focusedCard_; }
    int                  countVisibleTagsOnCardForTest (int index) const;
    juce::Rectangle<int> getCardBounds (int index) const;
    juce::Rectangle<int> getAutostartRowBounds() const;
    juce::Rectangle<int> getAutostartHitBounds() const;
    juce::Rectangle<int> getWorkshopButtonBounds() const;
    juce::Rectangle<int> getSkipButtonBounds() const;
    juce::Rectangle<int> getLangButtonBounds() const;
    juce::Rectangle<int> getCloseButtonBounds() const;
    juce::ComboBox&      getLanguageComboForTest() noexcept { return langCombo_; }
    void enableReturnToStyles (std::function<void()> callback);

private:
    juce::TextButton styleBack_;
    y2k::ui::LanguageDropdownBox langCombo_;
    bool isSteamBuild_             = false;
    bool showAutostartOption_      = true;
    bool autostartChecked_         = true;
    bool autostartUserOverridden_  = false;
    int  hoveredCard_              = -1;   // 0..4
    int  focusedCard_              = 0;    // 键盘焦点 0..4
    int  lastTopRowCol_            = 0;    // 记忆上排 0..2 列位，保证 Up/Down 导航对称（1 -> 3 -> 1）
    int  pressedCard_              = -1;
    bool autostartHovered_         = false;
    bool workshopHovered_          = false;
    bool skipHovered_              = false;
    bool langHovered_              = false;
    bool closeHovered_             = false;
    bool draggingTitleBar_         = false;

    juce::Rectangle<int> getTitleBarBounds() const;
    juce::Rectangle<int> getHeaderBounds() const;
    juce::Rectangle<int> getCardsGridBounds() const;
    juce::Rectangle<int> getFooterBounds() const;

    void syncContextAutostartForIndex (int cardIndex);
    void invokeChoose (Scenario s);
    void invokeWorkshop();
    void invokeSkip();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OnboardingChooserContent)
};

// ==========================================================
// OnboardingChooserDialog —— 居中顶层 4 选 1 场景选择窗口
//   参考 CloseActionDialog：无原生标题栏、硬 2px 边框、Windows 软件渲染引擎、
//   按当前语言与显示器工作区自适应尺寸并居中弹出。
// ==========================================================
class OnboardingChooserDialog final : public juce::DocumentWindow
{
public:
    OnboardingChooserDialog (juce::Rectangle<int> anchorScreenBounds,
                             bool isSteamBuild,
                             std::function<void (Scenario)> onScenarioChosen,
                             std::function<void ()> onSkipChosen,
                             std::function<void ()> onWorkshopChosen = {},
                             std::function<void (bool)> onAutostartApply = {},
                             bool showAutostartOption = true);
    ~OnboardingChooserDialog() override;

    void refreshLanguageAndTheme();

    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds);
    void finish (std::function<void()> destination);
    bool initialAutostart_ = false;

    OnboardingChooserContent*      content_ = nullptr;
    std::unique_ptr<Y2KTooltipWindow> tooltipWindow_;
    juce::Rectangle<int>           anchorScreenBounds_;
    juce::ComponentDragger         dragger_;
    std::function<void (Scenario)> onScenarioChosen_;
    std::function<void ()>         onSkipChosen_;
    std::function<void ()>         onWorkshopChosen_;
    std::function<void (bool)>     onAutostartApply_;
    bool                           finished_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OnboardingChooserDialog)
};

// ==========================================================
// OnboardingCoachOverlay —— 四赛道交互式聚光灯引导覆盖层
//   按需创建并加入 PluginEditor，结束后立即移出并销毁。
// ==========================================================
class OnboardingCoachOverlay final : public juce::Component
{
public:
    OnboardingCoachOverlay();
    ~OnboardingCoachOverlay() override;

    void showStep (const StepDescriptor& desc, const juce::Rectangle<int>& spotlightAreaInEditor);
    void updateSpotlight (const juce::Rectangle<int>& spotlightAreaInEditor);
    void setPassThroughArea (const juce::Rectangle<int>& passThroughInEditor);
    void updateDescriptor (const StepDescriptor& desc);
    void hide();
    void refreshLanguageAndTheme();

    bool isStepActive() const noexcept { return active_; }
    juce::Rectangle<int> getHighlightArea() const noexcept { return highlightArea_; }
    juce::Rectangle<int> getPassThroughArea() const noexcept { return passThroughArea_; }
    const StepDescriptor& getCurrentDescriptor() const noexcept { return descriptor_; }

    // 回调（全部在触发前拷贝到局部栈变量，允许回调内销毁本覆盖层）
    std::function<void (juce::Point<int> clickPos)> onRightClickHighlight;
    std::function<void (ActionKind)>                onActionRequested;
    std::function<void ()>                          onNextRequested;
    std::function<void ()>                          onChangeModeRequested;
    std::function<void ()>                          onSkipRequested;

    bool hitTest (int x, int y) override;
    void resized() override;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;

    // 便于视觉与单元测试检查气泡位置与语言下拉框
    juce::Rectangle<int> getBubbleBounds() const;
    juce::ComboBox&      getLanguageComboForTest() noexcept { return langCombo_; }

private:
    y2k::ui::LanguageDropdownBox langCombo_;
    void layoutLangCombo();
    bool                 active_             = false;
    StepDescriptor       descriptor_;
    juce::Rectangle<int> highlightArea_;
    juce::Rectangle<int> passThroughArea_;

    bool confirmSkipVisible_ = false;
    int  hoveredControl_     = 0;   // 0=none, 1=close, 2=lang, 3=modes, 4=action, 5=next, 6=confirmCancel, 7=confirmSkip

    juce::Point<int>     computeBubbleSize (int maxW, int maxH) const;
    juce::Rectangle<int> getCloseButtonBounds() const;
    juce::Rectangle<int> getLangButtonBounds() const;
    juce::Rectangle<int> getModesButtonBounds() const;
    juce::Rectangle<int> getNextButtonBounds() const;
    juce::Rectangle<int> getActionButtonBounds() const;

    juce::Rectangle<int> getConfirmDialogBounds() const;
    juce::Rectangle<int> getConfirmBtnBounds (int idx) const;

    void drawSpotlight (juce::Graphics& g) const;
    void drawSpeechBubble (juce::Graphics& g) const;
    void drawConfirmSkipDialog (juce::Graphics& g) const;

    int hitTestControl (juce::Point<int> pos) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OnboardingCoachOverlay)
};

} // namespace y2k::onboarding
