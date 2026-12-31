#pragma once

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>
#include "PluginProcessor.h"
#include "projectM-4/types.h"  // projectm_handle
#include "source/ui/VBlankPacer.h"
#include "source/ui/MilkdropPresetIndex.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/system/SystemMediaInfo.h"
#include <memory>
#include <thread>

// 前向声明（把 ModuleWorkspace/ModulePanel/ModuleType 的头文件下沉到 .cpp，
// 以规避 MSVC 多文件编译时 include guard 串扰的问题）
class ModuleWorkspace;
#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { class PetJamHost; }
#endif
class WindowTools;
class GlobalSettings;
class AppearancePanel;
class ModulePanel;
namespace PinkXP::Metal { class Glint; }
enum class ModuleType;
class MilkdropTintPass;  // 整体染色后处理着色器，完整定义在 MilkdropModule.h
class GlDirectRenderer;  // 跨宿主共享 GL 直渲染管线，完整定义在 source/ui/GlDirectRenderer.h
class ToyDirector;       // Toybox 点击互动主管（完整定义在 source/ui/toys/ToyKit.h）
class Y2KTooltipWindow;  // 悬停提示窗口（完整定义在 source/ui/HoverHelp.h）
namespace y2ktoy { class GlToyRenderer; }
namespace y2k::ui { class GlOpacityPass; class GlWallpaperBackdropPass; }  // Direct OpenGL 批渲染 ToyBox（source/ui/toys/GlToyRenderer.h）
namespace y2k::winutil { class AlwaysAboveMainZOrderGuard; }  // 永久脱离态模块（Winamp）始终盖住主窗口守卫
namespace y2k::workshop_ui { class WorkshopBrowserWindow; enum class InitialTab : int; }
class WinampModule;
namespace y2k::onboarding { enum class Scenario : int; class OnboardingChooserDialog; class OnboardingCoachOverlay; class WelcomePanel; }
namespace y2k::review { class SteamReviewBanner; }
namespace y2k::network { class PluginTelemetrySession; }
namespace y2k { class ClickThroughNoticeDialog; }
namespace y2k::ui { class SteamResidentHandoffDialog; class ShortCodeInputDialog; }
namespace y2k::standalone { enum class PowerThrottleMode : int; struct WallpaperRectPx; struct SystemWallpaperCaptureResult; class WindowsWallpaperHost; }
namespace y2k::preset { enum class VerticalFramePresetId : int; struct DecodedShortCode; }
namespace y2k::obs { struct ObsGuideState; class ObsGuideDialog; }
namespace y2k::sharecard { class ShareCardDialog; }
namespace y2k::video_export { class ExportVideoDialog; }
namespace y2k::winresize { class BorderlessEdgeResizer; }
namespace y2k::stickicons { class WinStickAppBarController; }
namespace PinkXP { enum class BackdropMode : int; }

// ==========================================================
// Y2KmeterAudioProcessorEditor —— 多模块框架版
// 顶层职责：
//   1. Pink XP 像素风外壳（桌面棋盘格 + 凸起主窗口 + 玫瑰粉标题栏）
//   2. 内嵌 ModuleWorkspace，承载所有可拖拽/停靠的分析模块
//   3. 注入模块工厂（类型 -> 具体 ModulePanel 派生类）
// 历史 getCustomFont 静态接口保留，内部转发到 PinkXP::getFont。
// ==========================================================

class Y2KmeterAudioProcessorEditor : public juce::AudioProcessorEditor,
                                     public juce::OpenGLRenderer,
                                     public juce::TooltipClient,
                                     private juce::Timer
{
public:
    std::atomic<int> milkdropAccentIndex { 0 };
    // TooltipClient：标题栏自绘按钮（× / 置顶 / 最小化 / L / 标题文字）的悬停提示，
    //   按当前 hover 状态返回对应说明（详见 source/ui/HoverHelp.h）。
    juce::String getTooltip() override;

    // workspace 只在本头文件前置声明（完整定义在 .cpp）：悬停提示需要按屏幕
    //   坐标定位模块时由此取用（调用方自行 include ModuleWorkspace.h）。
    ModuleWorkspace* getWorkspace() const noexcept { return workspace.get(); }

    // ==============================================================
    // OpenGLRenderer —— projectM & GPU 模块在 Editor 上下文中渲染
    //   · newOpenGLContextCreated: GLEW init → 扫描预设/纹理路径 → create handle
    //   · renderOpenGL: projectM帧 + 未来 GPU 模块 → Editor CachedImage FBO
    //   · openGLContextClosing: destroy handle → reload DLL
    // ==============================================================
    void newOpenGLContextCreated() override;
    void renderOpenGL() override;
    // Win 性能优化（JUCE 补丁，仅 Windows）：持消息锁之前调用，锁外完成 projectM 预渲染与预设切换
    void renderOpenGLPreLock() override;
    // ToyBox GPU 批渲染钩子（JUCE 补丁 0010）：在 drawComponentBuffer() 之后、锁外、swap() 之前执行
    void renderOpenGLPostComponentBuffer() override;
    void openGLContextClosing() override;

    // 只销毁 Editor 侧 Milkdrop 渲染资源（projectM handle + FBO + 染色后处理），
    // 不触碰 GlDirectModule 直渲染模块的 VBO/FBO/shader。供 Milkdrop 脱离
    // （SuspendMilkdropEditorRendererForFloating）时挂起 Editor renderer 使用。
    // 必须在 GL 线程上调用。
    void destroyMilkdropEditorResources (bool preserveSelection = false);

    // ---- projectM 桥接 API（供 MilkdropModule 调用）----
    // PCM 推送（UI 线程安全，内部加锁）
    void PushMilkdropPcm(const float* interleaved_lr, unsigned int frame_count);
    // 预设切换请求（原子，renderOpenGL 消费）
    void RequestMilkdropPresetDelta(int delta);
    void RequestMilkdropPresetJump(int index);
    bool RequestMilkdropPresetByFileName(const juce::String& fileName);
    void RequestMilkdropPresetRandom();
    // 渲染缩放（循环 1→2→4→1，来自 MilkdropModule Overlay 的 [1:n] 按钮）
    void RequestMilkdropRenderScale();
    int  GetMilkdropRenderScale() const noexcept { return milkdrop_render_scale_; }
    // 实际生效的降采样档位 = max(手动档, 自适应档)。
    //   自适应档来自画质阶梯：先降 projectM 网格尺寸（CPU per_pixel 解释执行是主因），
    //   网格到底仍慢才继续降 FBO 分辨率（1/2、1/4）。
    int  GetEffectiveMilkdropRenderScale() const noexcept
    { return juce::jmax (milkdrop_render_scale_, milkdrop_auto_render_scale_); }

    // ---- Milkdrop 收藏库（like library）桥接 ----
    // 当前是否浏览收藏库（全局共享，仅一个 Milkdrop 模块）。
    bool IsMilkdropUseLikeLibrary() const noexcept { return milkdrop_use_like_library_.load(); }
    // UI 线程调用：请求切换预设库（内置库 ↔ 收藏库）。GL 线程在 renderOpenGL 中
    // 消费该请求，重扫预设列表并加载切换后库的第一个预设。
    void RequestMilkdropToggleLibrary();
    // 仅翻转收藏库状态并持久化，不触发 Editor GL 线程消费。
    // 供浮动态 / macOS（GLView 本地渲染路径）使用：GLView 用自己的请求标志重扫，
    // 避免 Editor 的 toggle 标志在挂起期间残留、dock 回嵌入态时被误消费。
    void ToggleMilkdropLibraryState();
    // 直接设置收藏库状态并持久化（供删空收藏库后回退到内置库等场景使用）。
    void SetMilkdropUseLikeLibrary(bool use_like);
    // 取消收藏当前预设后请求重扫预设列表（嵌入态；renderOpenGL 消费）。
    // 当前浏览收藏库时，删除当前预设后列表少一项，需重扫并切换到下一个预设；
    // 若收藏库因此被删空，则自动回退到内置库。
    void RequestMilkdropUnlinkReload();
    // 收藏库是否至少含一个 .milk 预设（决定切换按钮是否显示）。
    bool HasMilkdropLikedPresets() const;
    // 当前预设的完整文件路径（嵌入态专用，UI 线程安全）。
    juce::String GetMilkdropCurrentPresetFilePath() const;
    // 诊断
    bool IsMilkdropRenderReady() const noexcept
    {
        return milkdrop_render_ready_.load (std::memory_order_acquire);
    }
    juce::String GetMilkdropError() const;
    int  GetMilkdropCurrentPresetIndex() const noexcept;
    int  GetMilkdropTotalPresets() const noexcept;
    juce::String GetMilkdropCurrentPresetName() const;
    int64_t GetMilkdropLastPresetSwitchTimeMs() const noexcept;

    // ---- Milkdrop 18-Tag Content Filter Bridge ----
    void     SetMilkdropPresetFilter (uint32_t tagMask, bool matchAll);
    uint32_t GetMilkdropPresetFilterMask() const noexcept { return milkdrop_filter_mask_.load (std::memory_order_acquire); }
    bool     IsMilkdropPresetFilterMatchAll() const noexcept { return milkdrop_filter_match_all_.load (std::memory_order_acquire); }
    int      GetMilkdropFilteredPresetCount() const;
    int      GetMilkdropCurrentFilteredPosition() const;
    int      ResolveMilkdropFilteredSlotToRawIndex (int filteredSlot) const;
    uint32_t GetMilkdropCurrentPresetTags() const;
    int      StepMilkdropFilteredPresetIndex (int fromRawIndex, int delta) const;
    int      PickRandomMilkdropFilteredPresetIndex (int fromRawIndex) const;
    // 浮动窗口共享帧：renderOpenGL 抓取离线 FBO → 浮动 MilkdropModule 读取绘制
    const juce::Image& GetMilkdropSharedFrame() const noexcept { return milkdrop_shared_frame_; }
    juce::Image copyMilkdropSharedFrame()
    {
        std::lock_guard<std::mutex> lk (milkdrop_shared_frame_mutex_);
        return milkdrop_shared_frame_.isValid() ? milkdrop_shared_frame_.createCopy() : juce::Image();
    }
    // 浮动态 Milkdrop 使用自身 native OpenGL surface 渲染时，临时释放 Editor
    // 持有的 projectM handle，避免 Windows/GLEW 下跨上下文多 handle 崩溃。
    void SuspendMilkdropEditorRendererForFloating();
    void ResumeMilkdropEditorRendererAfterFloating();
    bool HasFloatingMilkdrop() const noexcept { return floating_milkdrop_count_ > 0; }
    bool IsMilkdropRendererSuspended() const noexcept { return milkdrop_renderer_suspended_.load (std::memory_order_acquire); }

    // 请求 Editor GL 出帧（只驱动 renderOpenGL，不标脏组件层）。
    //   · Editor 的 OpenGLContext 是 setContinuousRepainting(false)：只有组件层
    //     出现脏区时才会出帧。整屏只有 Milkdrop（其它模块一个都没有）时，
    //     唯一的重绘来源是 GLView 的 30Hz 兜底 Timer → 帧率被钉死在 30fps。
    //   · 这里用 OpenGLContext::triggerRepaint() 直接要一帧：GL 线程会跑
    //     renderOpenGL（projectM + 直渲染模块），而组件层因为没有脏区不会
    //     重新光栅化（paintComponent 的 invalid 为空）。
    void RequestGlFrame();

    // 整体视觉状态（master output colors 染色 + bright/invert/shadows 等效果），
    // 全局共享（所有 Milkdrop 模块同一状态）。UI 线程调用 SetMilkdropVisualState 写，
    // GL 线程调用 GetMilkdropVisualState 读（内部加锁）；写时同步回 Processor 以便持久化。
    void SetMilkdropVisualState(const MilkdropVisualState& state);
    MilkdropVisualState GetMilkdropVisualState() const;

    // 简单波形样式覆盖（wave_mode/x/y/r/g/b/a/mystery/usedots/...），全局共享。
    // UI 线程写、GL 线程读（内部加锁），写时同步回 Processor 以便持久化。
    void SetMilkdropWaveState(const MilkdropWaveState& state);
    MilkdropWaveState GetMilkdropWaveState() const;

    // 把当前渲染状态（visual/wave/auto）回写到宿主参数。
    //   public 供 MilkdropModule 在 UI 修改 auto 轮播状态后调用，使宿主参数
    //   跟随 UI 状态，避免 10Hz pull 反向覆盖。Standalone 下为空操作。详见 .cpp。
    void pushMilkdropAutomationParams();

    Y2KmeterAudioProcessorEditor(Y2KmeterAudioProcessor&);
    ~Y2KmeterAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void childrenChanged() override;

    // 鼠标事件：右上角关闭按钮 + 空白区域拖拽窗口（仅 Standalone 模式生效）
    void mouseMove  (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit  (const juce::MouseEvent&) override;
    void mouseDown  (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp   (const juce::MouseEvent&) override;
    // 双击标题栏空白区（非按钮、非标题文字热区）→ 切换顶层窗口全屏 / 还原
    //   · 仅在 Standalone 且非 chrome 隐藏态下生效；插件宿主模式忽略。
    void mouseDoubleClick (const juce::MouseEvent&) override;

    // 键盘快捷键（v2.5.7）：加载 Milkdrop 模块时，← → 切预设，空格随机预设。
    //   仅在软件有焦点且当前存在 Milkdrop 模块（嵌入态或脱离态）时生效，
    //   否则返回 false 让事件继续传播，避免干扰其他键盘交互。
    bool keyPressed(const juce::KeyPress& key) override;

    // 兼容旧接口：返回自定义字体
    static juce::Font getCustomFont(float height, int styleFlags = juce::Font::plain);

    // ======================================================
    // 音频源下拉（对外 API —— 供 Standalone App 对接）
    //   · AudioSourceItem 结构体别名直接转自 ModuleWorkspace，避免重复声明
    //   · 通过 Editor 转交给 Workspace 的下拉框
    // ======================================================
    struct AudioSourceEntry
    {
        juce::String displayName;
        juce::String sourceId;
        bool         isLoopback = false;
        juce::StringArray submenuPath;      // 所在子菜单的路径（逐级一个名字）；空 = 顶层条目
        bool         separatorBefore = false; // 该项（或其所属子菜单入口）前插一条分隔线
    };

    void setAudioSourceItems (const juce::Array<AudioSourceEntry>& items,
                              const juce::String& selectedSourceId = {});

    // 订阅下拉切换（sourceId 为添加时传入的 ID）
    std::function<void(const juce::String& sourceId, bool isLoopback)> onAudioSourceChanged;

    // 仅刷新即将展开的子菜单。旧版整张音源菜单传空串。
    std::function<void(const juce::String& menuName)> onAudioSourceListRequested;

    // ======================================================
    // 预设 Save/Load 透传回调（由 ModuleWorkspace 的 Save/Load 按钮触发）
    //   · Editor 本身不处理 settings 文件读写 —— 仅把 workspace 的
    //     onSavePresetRequested/onLoadPresetRequested 转发到这两个回调。
    //   · Standalone App 在 createEditor 后订阅这两个回调来真正执行：
    //       save  = 把当前 PropertiesFile 物理文件另存到用户选定路径
    //       load  = 把选定文件覆盖到 PropertiesFile 物理位置并重启 App
    //   · VST3/AU 插件模式下 workspace 的预设 UI 已被隐藏，这两个回调
    //     不会被触发；Standalone App 订阅与否对插件模式无副作用。
    // ======================================================
    std::function<void(juce::File dest)> onSaveSettingsRequested;
    std::function<void(juce::File src)>  onLoadSettingsRequested;

    // ======================================================
    // Standalone 系统托盘钩子与主窗口挂起接口（仅 Standalone 订阅；VST3/AU 保持为空）
    //   · onMinimizeRequested      : 开启「最小化时隐藏到托盘」后点击标题栏 [-] 隐藏主窗口到托盘
    //   · onCloseRequested         : 点击标题栏 [×] / 隐藏态悬浮 [×] 时走 Close-to-Tray 或真实退出
    //   · isMinimizeToTrayEnabled  : 查询当前 ui.minimizeToTray 状态（默认 false；驱动行为与悬停提示）
    //   · isCloseToTrayEnabled     : 查询当前 Close-to-Tray 状态（Windows 默认 true / macOS 默认 false；驱动悬停提示）
    //   · onMinimiseToDockRequested: 未启用「最小化到托盘」时的标准最小化（macOS 订阅：原生全屏下
    //                                须先退出全屏再 miniaturize，否则 AppKit 静默忽略）；为空时直接 peer->setMinimised
    //   · onFloatingWindowsChanged : 脱离态浮窗数量变化（弹出/停靠/关闭）时通知 Standalone，
    //                                供「主窗在托盘中且最后一个浮窗关闭」时立即转入全待机（停音频+泵）
    //   · setMainWindowTrayState   : 同步主窗口托盘挂起状态（绝不隐藏/移动/断开任何 floatingWindows_）
    // ======================================================
    std::function<void()>    onMinimizeRequested;
    std::function<void()>    onCloseRequested;
    std::function<void()>    onShowMainWindowRequested;
    std::function<bool()>    isMinimizeToTrayEnabled;
    std::function<bool()>    isCloseToTrayEnabled;
    std::function<bool()>    isClosePromptEnabled;
    std::function<void()>    onMinimiseToDockRequested;
    std::function<void(int)> onFloatingWindowsChanged;
    std::function<void(bool)> onVirtuPetTrayStateChanged;
    std::function<void()>    onCtrlPShortcutPressed;
    std::function<bool()>    isWallpaperModeQuery;
    std::function<void(bool)> onWallpaperModeRequested;
    std::function<void(PinkXP::BackdropMode)> onSelectBackdropFromEditorUi;
    std::function<void(bool)> onAutostartPreferenceChanged;
    std::function<void(GlobalSettings&)> configureSystemSettings;
    std::function<void()>    onOnboardingCompletedOrSkipped;
    std::function<void(bool)> onSteamReviewBannerAction;
    std::function<void()>    onRelaunchViaSteamRequested;
    std::function<void(bool)> onWindowSizeLockedChanged;
    std::function<void()>    onMilkdropPresenceChanged;

    bool hasFloatingWindows() const noexcept     { return ! floatingWindows_.empty(); }
    int  getFloatingWindowCount() const noexcept { return (int) floatingWindows_.size(); }
    int  getVisibleFloatingWindowCount() const noexcept;
    bool hasVisibleFloatingWindows() const noexcept { return getVisibleFloatingWindowCount() > 0; }
    ModulePanel* getFloatingModuleForTest (int index) const noexcept;
    void         closeFloatingModuleForTest (ModulePanel* panel) { closeFloatingModule (panel); }
    bool hasActiveWinampModule() const noexcept;
    bool hasFloatingWinampWindow() const noexcept;
    bool hasActiveVirtuPet() const noexcept;
    bool isVirtuPetHiddenInTray() const noexcept { return virtuPetHiddenInTray_; }
    bool isVirtuPetVisibleOnDesktop() const noexcept;
    bool isVirtuPetMinimised() const noexcept;
    void minimiseVirtuPet();
    void restoreMinimisedVirtuPet();
    // Only the main window's explicit "Hide Both" action uses the tray.
    void hideVirtuPetToTray();
    void showVirtuPetFromTray();
    bool isVirtuPetClickThroughActive() const noexcept;
    bool isVirtuPetAutoHideFullscreenEnabled() const noexcept;
    void* getVirtuPetWindowHandle() const noexcept;
    std::vector<void*> getVisibleFloatingMeterWindowHandles() const;
    void setVirtuPetHiddenByFullscreen (bool hidden);
    bool isVirtuPetHiddenByFullscreen() const noexcept { return virtuPetHiddenByFullscreen_; }
    void recallVirtuPetToTaskbar();
    ModulePanel* findVirtuPetModuleForTest() const noexcept;
    bool hasActiveMilkdropModule() const noexcept;
    bool launchWinampFromTray (bool preferActiveDisplayCenter = true);
    bool closeWinampFromTray();
    void openWorkshopWindow (int initialTab = 0, int initialPublishKind = 0);
    juce::String copyCurrentDeskShortCode (bool writeOsClipboard = true);
    void openShortCodeInputDialog (const juce::String& initialText = {});
    bool applyDeskShortCodeText (const juce::String& rawText, juce::String* outError = nullptr);
    bool checkClipboardForDeskShortCode (const juce::String& overrideClipboardText = {});
    // 5 秒首启场景 4 选 1 向导与四赛道新手引导（仅 Standalone 生效）
    void startFirstRunOnboardingIfNeeded();
    void openOnboardingWizard();
    void applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario scenario);
    bool isOnboardingActive() const noexcept;
    // Steam 老用户温和邀评非模态底条（previewMode=true 时仅预览，关闭/点击绝不写 steam.reviewPromptShown）
    void showSteamReviewBanner (bool previewMode = false);
    void hideSteamReviewBanner();
    bool isSteamReviewBannerVisible() const noexcept;
    bool isSteamReviewBannerPreviewMode() const noexcept { return steamReviewBannerPreviewMode_; }
    juce::Rectangle<int> getSteamReviewBannerBounds() const noexcept;

    // P06: 精简版 9:16 竖屏录屏套框 + 窗口锁尺寸 + 白话 OBS 采集帮助弹窗（仅 Standalone 生效，不污染 VST3/AU）
    void applyVerticalFramePreset (y2k::preset::VerticalFramePresetId id);
    void applyLayoutPresetById (int presetId) { applyLayoutPreset (presetId); }
    void setWindowSizeLocked (bool locked);
    bool isWindowSizeLocked() const noexcept { return windowSizeLocked_; }
    void openObsGuideDialog();
    void closeObsGuideDialog();
    bool isObsGuideDialogOpen() const noexcept;
    void openShareCardDialog();
    void closeShareCardDialog();
    bool isShareCardDialogOpen() const noexcept;
    juce::Rectangle<int> getShareCardCaptureCropLogical() const;
    juce::Image          captureShareCardWorkspaceCpu();
    void requestShareCardWorkspaceCapture (std::function<void (juce::Image)> onCaptured);
    y2k::sharecard::ShareCardDialog* getShareCardDialogForTest() const noexcept { return shareCardDialog_.get(); }
    void openExportVideoDialog();
    void closeExportVideoDialog();
    bool isExportVideoDialogOpen() const noexcept;
    void openExportVideoDialogWithAudio (const juce::File& audioFile);
    y2k::video_export::ExportVideoDialog* getExportVideoDialogForTest() const noexcept { return exportVideoDialog_.get(); }
    juce::String getActivePresetDisplayName() const noexcept { return activePresetDisplayName_; }
    void handleAudioFilesDroppedOnMainWindow (const juce::StringArray& audioFiles);
    bool isMainWindowHiddenInTray() const noexcept { return mainWindowHiddenInTray_; }
    bool isTrayFullStandbyActive() const noexcept  { return trayFullStandbyActive_; }
    void setMainWindowTrayState (bool hiddenInTray, bool fullStandby);

    // Standalone 退程 / 系统注销关机收尾：释放 Stick AppBar 系统工作区并同步还原桌面图标位置
    // （不修改已落盘的 stickActive 会话标记，仅向 Windows 归还 rcWork 与桌面图标坐标）。
    void releaseStickAppBarForApplicationExit (bool isOsSessionEnding = false);

    // ======================================================
    // 持久化辅助接口（Standalone App 在 save/restore 时使用）
    //   · chrome（顶部标题栏 + 底部 Toolbar）可见性
    //   · alwaysOnTop（抬头右侧"固定"按钮的当前状态）
    // ======================================================
    bool isChromeVisible() const;
    void setChromeVisible (bool shouldBeVisible);
    void restoreInterface();
    bool hasAutoHideAnchorBottom() const noexcept { return hideAnchorKnown; }
    bool isAutoHideAnchorBottom() const noexcept { return hideAnchorBottom; }
    bool isStickModeActive() const noexcept
    {
       #if JUCE_WINDOWS
        return stickActive;
       #else
        return false;
       #endif
    }
    bool isVerticalStickActive() const noexcept
    {
       #if JUCE_WINDOWS
        return stickActive && Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge);
       #else
        return false;
       #endif
    }
    int getStickEdgeForResize() const noexcept
    {
       #if JUCE_WINDOWS
        return (int) stickEdge;
       #else
        return 0;
       #endif
    }
    // 判定给定 Editor 本地坐标是否落在顶部标题栏右上角按钮或纯仪表右上角 Show 按钮上（用于 Windows 边界拖拽避让）
    bool isPointOnWindowChromeButton (juce::Point<int> posInEditor) const noexcept;

    // 窗口边界实时拖拽缩放会话（Windows BorderlessEdgeResizer 显式起止，macOS/VST3 连续 resized 自动接入）
    void beginInteractiveWindowResize();
    void endInteractiveWindowResize();
    bool isInteractiveWindowResizeSessionActive() const noexcept
    {
        return explicitInteractiveResizeActive_ || autoInteractiveResizeActive_;
    }

    // Windows Standalone VBlank 合帧回调：在每个 VBlank 起点落盘挂起的窗口边界拖拽目标矩形
    std::function<bool()>     onBeforeVBlankFlushResize;
    std::function<void(bool)> onExternalVBlankPacingChanged;

    // 伪全屏（双击抬头 / 全屏预设）状态与"进入前"的窗口 bounds。
    //   退出时若正处于伪全屏，App 侧应当落盘进入全屏前的 bounds，
    //   否则下次启动会得到一个"铺满整屏但不是全屏"的普通窗口。
    bool isPseudoFullScreen() const noexcept { return pseudoFullScreen; }
    const juce::Rectangle<int>& getPreFullScreenBounds() const noexcept { return preFullScreenBounds; }

    // 启动恢复伪全屏（v2.9.9 补充）：Standalone 读到 window.fullscreen=1 后，
    //   在窗口上屏（peer 就绪）后的 callAsync 里调用。已处于伪全屏 / 插件模式
    //   / stick 会话恢复中时直接 no-op；几何走 toggleFakeFullScreen 的进入
    //   分支，因此 preFullScreenBounds 记录的是"刚恢复出来的普通窗口"尺寸，
    //   退出全屏 / 退出程序时落盘严格幂等。
    void restorePseudoFullScreen();

    // 直接进入 / 退出伪全屏几何（铺满当前显示器 userArea），绕过 macOS 的原生全屏路由。
    //   macOS 透明 / 透明穿底背景保护使用：原生全屏 Space 背后无其他程序可透出（纯黑），
    //   Standalone 在进入透明背景时把原生全屏临时替换为伪全屏（让开菜单栏与 Dock）。
    //   插件宿主模式或顶层窗口仍处于原生全屏时为 no-op。
    void setPseudoFullScreenDirect (bool shouldBePseudoFullScreen);
    void setBackdropWindowTransitionPending (bool pending);
    std::function<void()> onWindowGeometryChangeRequested;

    // Standalone 启动几何恢复保护窗口：
    //   · beginStartupWindowRestore：在 restoreMainWindowBounds / addToDesktop /
    //     callAsync(restorePseudoFullScreen + setChromeVisible) 之前调用，暂停
    //     workspace 的模块越界夹紧，防止窗口到达全屏尺寸前把模块永久挤进左上角；
    //   · endStartupWindowRestore：最终窗口/全屏/chrome 几何就绪后解除保护并跑一次
    //     最终 resized()（Windows stick 会话恢复中会延后到 restoreSavedStickSession 收尾）。
    void beginStartupWindowRestore() noexcept;
    void endStartupWindowRestore();

    // 当窗口被程序性设置成超过编辑器 constrainer 上限的尺寸（如启动时恢复历史
    //   bounds、双击伪全屏）时，把 constrainer 的 max 放宽到能容纳 w×h（min 不变）。
    //   否则后续任何 setResizeLimits 都会经 setBoundsConstrained 把编辑器夹回 1600，
    //   再经 ResizableWindow 的 resizeToFitContent 反噬把窗口一并压小。
    void relaxConstrainerForWindowSize (int w, int h);

    // 启动恢复窗口 bounds 前调用：同时放宽 constrainer 的 min/max，确保
    //   compact 预设（如 horizontal bar）的低高度不会被默认 minH=420 夹高。
    void prepareConstrainerForWindowRestore (int w, int h);

    bool isAlwaysOnTopActive() const noexcept { return alwaysOnTopActive; }
    // 设置"固定置顶"状态。内部会：
    //   · 同步按钮视觉态（alwaysOnTopActive）
    //   · 若处于 Standalone 且顶层窗口可用，则对顶层窗口调用 setAlwaysOnTop
    //     （为绕开 JUCE Component::setAlwaysOnTop 的"flag 未变则 no-op"早退，
    //      强制先 false 再 true 推一次，确保系统层级真的切到 TOPMOST）
    //   · 重绘标题栏以刷新按钮按下/抬起外观
    void setAlwaysOnTopActive (bool shouldBeOnTop);

    // P02 智能节能模式（normal / silenceEco / frozen）与最近 UI 交互时间（秒）
    void setPowerThrottleMode (y2k::standalone::PowerThrottleMode mode, int ecoFps = 15);
    y2k::standalone::PowerThrottleMode getPowerThrottleMode() const noexcept { return powerThrottleMode_; }
    double getLastUiInteractionTimeSec() const noexcept;
    double getLastActiveUiInputTimeSec() const noexcept;
    void markUiInteractionNow() noexcept;
    void noteUserInteraction (bool isActiveInput) noexcept;
    std::function<void()> onUserInteractionExitPowerSave;
    bool isMouseInsideWindow() const noexcept { return mouseInsideEditor || isMouseOver (true); }
    juce::MouseListener& getUiInteractionListenerForTest() noexcept { return uiInteractionListener_; }

    // P02 Steam 无感独立常驻模式下点击创意工坊时的友好交棒弹窗
    void showSteamResidentHandoffDialog();

    // 同步/校正所有永久脱离态模块（如 Winamp）的 OS 级 Z 序，保证无论主窗口是否开启置顶按钮，
    // 永久脱离态窗口都始终盖住主窗口本体（且不抢主窗口焦点、不影响主窗口缩进托盘）。
    void enforceAlwaysFloatingAboveMain();

    // 背景模式运行时控制 Editor OpenGLContext 摘挂（Standalone Transparent Overlay 需先摘除 GL，
    //   避免子 GL HWND 遮断 Win32 WS_EX_LAYERED 逐像素透明，使 GL 直渲染模块自动回退 CPU 路径）
    void setOpenGlEnabledForBackdrop (bool enabled);
    void setTransparentGlComposition (bool enabled) noexcept;
    bool isEditorGlAttached() const noexcept { return openGLContext.isAttached(); }
    bool isTransparentGlCompositionEnabled() const noexcept { return openGLContext.isTransparentCompositionEnabled(); }
    int  effectiveRequestedFpsLimit() const noexcept;
    // Windows 顶层 HWND 重建（普通 ↔ 透明 WS_EX_LAYERED）前后挂起/恢复 Stick AppBar，防止旧 HWND 泄漏桌面占位条
    void suspendStickAppBarForPeerRebuild();
    void resumeStickAppBarAfterPeerRebuild();
    // Windows 透明覆层空白画布缝隙跨进程点击穿透复位（切换背景模式或离开透明前调用）
    void resetTransparentGapPassThrough();

    // Windows Standalone 动态壁纸模式（嵌入桌面图标下方 + 自动 Pure-Meter Hide + 非全屏居中 16:9 垫板底纹 / 保留原桌面壁纸叠加）
    bool isWallpaperModeActive() const noexcept { return wallpaperModeActive_; }
    bool isWallpaperEffectivelyFullScreen() const noexcept;
    bool isWallpaperStageCentered() const noexcept { return wallpaperModeActive_ && ! isWallpaperEffectivelyFullScreen(); }
    juce::Rectangle<int> getWallpaperStageBoundsLogical() const noexcept;
    void setWallpaperModeVisualState (bool active,
                                      bool wasFullScreenBeforeWallpaper,
                                      juce::Point<int> preWallpaperLogicalSize);
    void setWallpaperSystemCapture (const y2k::standalone::SystemWallpaperCaptureResult& capture,
                                    const y2k::standalone::WallpaperRectPx& monitorRectPx);
    float getEffectiveWallpaperMeterAlpha() const noexcept { return wallpaperEffectiveMeterAlpha_.load (std::memory_order_acquire); }
    float getEffectiveWallpaperBackdropGain() const noexcept { return wallpaperEffectiveBackdropGain_.load (std::memory_order_acquire); }
    void getWallpaperGlBackdropSnapshot (juce::Image& outImage, uint64_t& outGen) const noexcept;
    void tickWallpaperSilenceFade (double nowSec);
    void embedFloatingModulesIntoWallpaperHost (y2k::standalone::WindowsWallpaperHost& host);
    void restoreFloatingModulesFromWallpaperHost (y2k::standalone::WindowsWallpaperHost& host,
                                                  bool restoreSavedWindowRect = true);
    bool isFloatingModuleWallpaperEmbeddedForTest (const ModulePanel* panel) const noexcept;
    void setMainOpenGlAttachedForParentSwitch (bool attached);
    void setStickSuspendedForWallpaper (bool suspended);

    // 从持久化恢复 FPS 限制值（Standalone 启动时调用）
    void RestoreFpsLimit (int hz);

    // 返回用户选择的 FPS 限制档位（30/60/120/0，0=无上限）
    int  GetUserRequestedFpsLimit() const noexcept { return userRequestedFpsLimit; }

    // 从持久化恢复 FFT size 档位（反馈 #7，Standalone 启动时调用）
    void RestoreFftSize (int size);
    // 返回控制台当前的 FFT size 档位
    int  GetUserRequestedFftSize() const noexcept;

    // ======================================================
    // Toybox 档位（1=Chill / 2=Normal / 3=Party；Off 已下线）
    //   · 现行档位由 ToyDirector 按连续互动次数自动升级 / 3 s 超时降回 Chill，
    //     不再有工具栏切换按钮；setToyLevel 仅作为同步入口（钳制到 1..3）。
    //   · getToyLevel：读取当前档位（供 Standalone 退出时记录 ui.toyLevel）。
    // ======================================================
    void setToyLevel (int level);
    int  getToyLevel() const noexcept;

    // 是否插件宿主模式（VST3/AU 等，宿主提供 playhead）；Standalone 返回 false。
    //   · Milkdrop BPM 同步自动切换模式仅在此为 true 时显示入口。
    bool isPluginHostMode() const noexcept { return isPluginHost; }

    // 转发 Processor 的宿主播放位置快照（供 Milkdrop BPM 同步模式读取）。
    HostPlayheadSnapshot getHostPlayheadSnapshot() const noexcept;

    // 将 layoutLocked 同步到 workspace / 顶层窗口的 setResizable / Processor 持久化。
    //   · initial 为 true 时代表从持久化引入初值，不回写 Processor（避免未变同步）。
    void applyLayoutLocked (bool locked, bool initial = false);
    bool isLayoutLocked() const noexcept { return layoutLocked; }
    bool isPureMeterLocked() const noexcept;
    void showPureMeterContextMenu (juce::Point<int> screenPos, ModulePanel* sourcePanel = nullptr);
    void showFloatingModuleContextMenu (juce::Point<int> screenPos, ModulePanel& sourcePanel);
    juce::PopupMenu::Options buildContextMenuOptionsAt (juce::Point<int> screenPos, ModulePanel* sourcePanel = nullptr);
    juce::PopupMenu          buildPureMeterContextMenu (ModulePanel* sourcePanel = nullptr) const;
    juce::PopupMenu          buildFloatingModuleContextMenu (ModulePanel& sourcePanel) const;
    bool isChromeRevealedForTest() const noexcept { return chromeRevealed; }
    bool isChromeHiddenOverlayVisibleForTest() const noexcept;
    bool isUserResizeGateBlockedForTest() const noexcept;
    bool isFloatingModulePowerFrozenForTest (const ModulePanel* panel) const noexcept;

private:
    // 初始化字体、LookAndFeel、ModuleWorkspace
    void initLookAndFeel();
    void initWorkspace();           // 兼容旧调用；内部转发到 loadInitialModules
    void loadInitialModules();      // 加载默认模块（XP 风层叠瀑布）或恢复保存布局

    // 应用布局预设：
    //   presetId = 1 (defaultGrid)        = 默认布局（十个默认模块 + 默认窗口 960×640）
    //   presetId = 2 (horizontalFull)     = 横向铺满当前屏幕宽度（贴屏幕顶部）
    // 应用布局预设（v3.5 全新多场景布局体系，覆盖日常桌面/混音母带/人声播客/DJ/直播/MV/全屏指挥台）
    //   · 由 ModuleWorkspace::onLayoutPresetChanged 触发（参数用 int 承载枚举值，
    //     以避免在此头文件里 include 完整的 ModuleWorkspace.h）
    void applyLayoutPreset (int presetId);

    // 全屏预设仅窗口尺寸不同，模块创建、停靠和参数与普通预设共用一条路径。
    void resizeToFullScreenForPreset();

    // bug4：目标预设不是全屏磁贴预设、而窗口正处于 mac 原生全屏时，先退出全屏再应用。
    //   macOS 的退出全屏动画是异步的（窗口几何在动画结束时才由系统恢复），
    //   所以这里轮询等待 isFullScreen() 变 false，再重新走 applyLayoutPreset。
    static void continueLayoutPresetAfterFullScreenExit (
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self,
        int presetId, int triesLeft);

    // stick 模式是否激活（Windows 专属；非 Windows 恒 false，paint 无需 #if 即可判断）
    bool isStickActive() const noexcept { return stickActive; }

    // ---- 布局五槽（v2.8.5 / v3.5.6）----
    // 当前活动槽：0 = 非 stick / 1 = stick 顶(T) / 2 = stick 底(B) / 3 = stick 左(L) / 4 = stick 右(R)。
    //   所有"保存当前布局"的调用都必须走 persistCurrentLayoutToProcessor()，
    //   否则 stick 期间的改动会写进非 stick 槽，把用户常驻布局污染掉。
    int  activeLayoutSlot() const noexcept;
    void persistCurrentLayoutToProcessor();

    // 把"当前实际 stick 状态"写回 Processor。
    //   用于导入存档后校正：存档里的 stickActive 描述的是导出方当时的状态，
    //   直接保留会让本机下次启动莫名进入 stick。
    void syncStickSessionFlagToProcessor();

#if JUCE_WINDOWS
    // ---- stick 模式（Windows 专属：AppBar 硬 stick 驻留，支持顶/底/左/右四边）----
    //   进入：备份当前布局 + 窗口 bounds → 切到上次驻留边 → AppBar 驻留
    //         （SHAppBarMessage 缩小屏幕工作区，其他窗口被挤走）→ 隐藏最小化/置顶按钮
    //   退出：取消 AppBar → 恢复备份布局 + 窗口 bounds → 恢复按钮
    //   切边：通过四边菜单在 顶 / 底 / 左 / 右 之间切换，四槽各自独立保存布局与厚度。
    void enterStickMode();
    void exitStickMode();
    void setStickEdge (Y2KmeterAudioProcessor::StickEdge newEdge);

    // 启动时恢复上次的 stick 会话（窗口上屏后由 timerCallback 调用一次）。
    //   · 存档里有 stickActive=true 时，loadInitialModules 已先装载对应 stick 槽；
    //     这里补做窗口几何 + AppBar 驻留 + 按钮组切换。
    void restoreSavedStickSession();
    // 从存档加载指定 stick 槽（1=顶 / 2=底 / 3=左 / 4=右）；槽为空或解析失败返回 false。
    bool loadSavedStickSlotLayout (int slot);

    // 不重建模块布局，只把窗口搬到指定边的条状几何（T/B=屏宽×高，L/R=宽×屏高）。
    void applyStickBarGeometry (Y2KmeterAudioProcessor::StickEdge edge, int targetThickness);
    // 按当前驻留边锁定固定轴（T/B 锁宽放高，L/R 锁高放宽）。
    void applyStickResizeLocks();

    // 存档用的 stick 厚度（T/B 为 show 态等效高度；L/R 为当前宽度）。
    int  stickEditorThicknessForSave() const noexcept;

    bool pendingStickRestore = false;   // 启动待恢复 stick 会话
    Y2KmeterAudioProcessor::StickEdge pendingStickEdge = Y2KmeterAudioProcessor::StickEdge::top;

    // 驻留期间窗口厚度被改变（T/B 拖高度 / L/R 拖宽度）后，延时重新 SETPOS，
    // 让系统工作区占位与窗口实际厚度保持一致；否则会出现空档/压住其他窗口。
    void updateStickDockGeometry();
#endif

    // 把顶层窗口调整到目标尺寸（居中于当前屏幕 userArea），处理 resizeLimits
    // 放开/锁定、standalone setBounds（含边框）与插件 setSize 的差异，并反推
    // overhead 使 canvas 高度对齐到 8px 网格。返回对齐后的 canvas 区域。
    juce::Rectangle<int> resizeToTargetCanvas (int targetW, int targetH);

    // 在 canvas 从 rowY 起、高 rowH 的横向条内，按加权宽度比例（ratios 为
    // nullptr 时均分）摆放 count 个模块，宽度对齐 8px 网格并占满 canvas 宽度。
    // 返回该行模块的实际底部 Y（供调用方在其下方继续布局）。
    int placeModuleRow (juce::Rectangle<int> canvas, int rowY, int rowH,
                        const ModuleType* order, int count, const float* ratios);

    // 按默认层叠瀑布布局加载十个默认模块（loadInitialModules 的"默认分支"提取）
    //   · 不检查 savedXml，只做填充；由调用方负责先清空 workspace
    void seedDefaultModules();

    // 顶部抬头：Y2K 风格标题栏（参考 XP 应用窗口顶栏）
    juce::Rectangle<int> getTitleBarBounds() const;

    // 标题栏左侧"可点击标题文字"区域（含软件名 + 版本号），点击后跳转官网
    juce::Rectangle<int> getTitleTextBounds() const;

    // 打开官网（iisaacbeats.cn）并解锁「艾萨克百货大楼」成就。
    //   三处标题点击（插件宿主 / chrome 隐藏态 / 常规态）统一走这里，
    //   避免将来新增入口时漏掉埋点。
    //   注：VST3 宿主里 y2k::ach 从未 attach()，内部是 no-op，不会误解锁。
    void openWebsiteFromTitleClick();

    // 右上角四个按钮的几何（从右到左：关闭 × / 固定 ★ / 最小化 _ / 锁定 ⮌ ）
    //   样式完全复用 ModulePanel 的 × 按钮（drawRaised + pink200 hover）
    juce::Rectangle<int> getCloseButtonBounds()    const;
    juce::Rectangle<int> getPinButtonBounds()      const; // 固定（置顶）
    juce::Rectangle<int> getMinimiseButtonBounds() const; // 最小化
    juce::Rectangle<int> getLockButtonBounds()     const; // 布局锁定（v1.8.3 新增）

    // chrome 隐藏态下独立悬浮在右上角的"小关闭浮标"
    //   · 不参与标题栏的按钮组（pin / minimise 在隐藏态下不显示）
    //   · 鼠标未悬停时半透明（与底部 Hide 按钮的 dim-when-idle 语义一致）
    juce::Rectangle<int> getFloatingCloseButtonBounds() const;

    // 根据当前窗口所在显示器（或主显示器）的 userArea 计算并应用 UI 密度缩放。
    //   低分辨率屏幕会得到 <1.0 的缩放，让标题栏 / 工具栏 / 模块 chrome 更紧凑，
    //   为音频仪表显示区让出更多空间。缩放因子变化时触发一次 resized() 重新布局。
    void updateUiScaleForCurrentDisplay();
    void moved() override;

    // 显示器拓扑兜底（Windows）：拔屏 / 改分辨率 / 任务栏出现消失之后，
    //   · 窗口若已完全离开所有显示器 → 拉回最近的显示器工作区；
    //   · 伪全屏若目标屏工作区变了 → 按新工作区重新贴合。
    //   由 timerCallback 以 10Hz 调用（纯 Win32 矩形比较，开销可忽略）。
    void ensureWindowOnScreen();

    // ---- 宿主自动化参数双向同步（pull：宿主 → 渲染）----
    //   在 timerCallback 里以 10Hz 轮询，检测参数变化并应用到 Milkdrop 状态。
    //   仅插件宿主形态生效（Standalone 无宿主参数，直接返回）。详见 .cpp。
    void pullMilkdropAutomationParams();

    // 只把宿主的 color/effects/tweak/wave 参数应用到渲染状态（不含 auto/preset、
    // 不刷新 UI 控件）。由参数 listener 在宿主改动参数时立即调用，避免 10Hz
    // pull 采样造成的"阶梯式"视觉变化（手动拖动是逐事件高频，宿主 automation
    // 则是逐音频块高频，10Hz 采样会漏掉中间值）。
    // 返回是否有状态发生变化（供 10Hz pull 据此决定是否 refreshStateFromEditor）。
    bool applyVisualAndWaveFromHostParams();

    void handleCloseClicked();
    void handlePinClicked();       // 切换 alwaysOnTop
    void handleMinimiseClicked();  // 最小化顶层窗口
    void handleLockClicked();      // 切换布局锁定（v1.8.3）

    // 伪全屏切换（v2.5.8：修复 setFullScreen 覆盖任务栏 + PopupMenu 不可见）
    //   · 背景：Y2KMainWindow 是无原生标题栏 DocumentWindow；JUCE 在 Windows 上
    //     setFullScreen(true) = ShowWindow(SW_SHOWMAXIMIZED)；对无 WS_CAPTION 的
    //     窗口而言，此调用会把窗口撑到 monitor 物理边界（覆盖任务栏），并且此时
    //     顶层是 alwaysOnTop=true，PopupMenu / ComboBox 弹窗与主窗口平级 topmost，
    //     会被主窗口 Z 序压住导致"看不见弹出内容"。
    //   · 修复：手动把顶层窗口 setBounds 到 Displays::getDisplayForRect().userArea
    //     （即当前显示器的"工作区"，Windows 已自动扣除任务栏），并暂时把 resize
    //     limits 放宽。退出时把 bounds 与 resize limits 都还原。
    //   · 与 layoutLocked 兼容：进入伪全屏前若已锁定，则临时放开 resize limits；
    //     退出后重新 apply。
    void toggleFakeFullScreen();
    // 伪全屏几何本体（进入：铺满 userArea 并放宽 limits；退出：还原 bounds 与 limits）
    void togglePseudoFullScreenGeometry();

    // chrome 隐藏态下同步 workspace 的 hit-test 挖洞矩形
    //   · 在"浮动关闭按钮 + 标题文字"位置告诉 workspace"此区域事件别吃"，
    //     事件会冒泡回 Editor，我们在 mouseMove/Down/Up 中自行处理。
    //   · 如果模块当前覆盖了这些区域，JUCE 会优先派发给模块子组件，
    //     满足"模块可以遮挡浮层并独占鼠标"的用户需求。
    void updateWorkspaceHitTestHoles();

    // 把标题栏 / 关闭按钮按 chromeAlpha 进行半透明绘制（Hide 按钮隐藏 chrome 时触发）
    float getChromeAlpha() const;

    // 给所有模块统一下发 CPU 占用：仅依赖 Editor 的一个内部 Timer，
    //   避免 N 个模块各自每帧查一次 getCpuLoad()。
    void timerCallback() override;

    // 保持 FrameDispatcher 与用户设定上限一致。
    //   · 采用"封顶"语义：未触及上限前不做干预，超出上限时 FrameDispatcher 即起限制作用。
    //   · 插件（VST3/AU）与 Standalone 统一逻辑，不再区分宿主模式。
    void applyAdaptiveFrameRate (float measuredFps);

    // 模块工厂
    std::unique_ptr<ModulePanel> createModule(ModuleType type);

    // ======================================================
    // VST3 / AU 等插件模式下的预设 Save/Load 实现
    //   · Standalone 模式下这两个方法不会被调用（onSave/LoadSettingsRequested 由
    //     Y2KStandaloneApp 自己订阅做 PropertiesFile 物理拷贝 + 重启）。
    //   · 插件模式下 Editor 就地处理，不重启宿主；详见构造函数里的说明。
    //   · saveStateAsSettingsFile：把 Processor::getStateInformation 的 binary
    //     base64 化成 Standalone 兼容的 <PROPERTIES> XML 写入目标文件；
    //   · loadStateFromSettingsFile：容错读取三种格式（Standalone .settings、
    //     裸 PBEQ_State XML、裸 PBEQ_Layout XML），把布局还原到当前 processor。
    // ======================================================
    void saveStateAsSettingsFile  (const juce::File& dest);
    void loadStateFromSettingsFile (const juce::File& src);

    // 桌面背景缓存：drawDesktop() 较重，主题/尺寸变化时重建一次，paint() 只贴图。
    void invalidateDesktopCache() noexcept;
    void rebuildDesktopCacheIfNeeded();

    // 字体 typeface（每个 Editor 实例持有一份；避免 static 存储期
    // 与插件 DLL 生命周期错配导致宿主卸载插件时崩溃）
    juce::Typeface::Ptr customTypeface;

    // Workspace artwork follows the visual skin independently of the colour palette.
    int workspaceLogoSkin_ = -1;
    juce::Image logoImage;

    juce::Image desktopCacheImage;
    juce::Rectangle<int> desktopCacheBounds;
    bool desktopCacheIncludeLogo = true;
    bool desktopCacheDirty = true;

    bool                 wallpaperModeActive_            = false;
    bool                 wallpaperWasFullScreen_         = false;
    juce::Point<int>     wallpaperPreLogicalSize_        {};
    bool                 stickSuspendedForWallpaper_     = false;
    juce::Image          wallpaperMatCacheImage_;
    juce::Rectangle<int> wallpaperMatCacheEditorBounds_;
    juce::Rectangle<int> wallpaperMatCacheStageBounds_;
    uint64_t             wallpaperMatCacheAppearanceGen_ = 0;
    uint64_t             wallpaperMatCacheSysGen_        = 0;
    int                  wallpaperMatCacheStyle_         = -1;
    int                  wallpaperMatCacheFilter_        = -1;
    int                  wallpaperMatCacheDimPct_        = -1;
    int                  wallpaperMatCacheSatPct_        = -1;
    int                  wallpaperMatCacheFltIntPct_     = -1;
    bool                 wallpaperMatCacheDirty_         = true;
    juce::Image          wallpaperSysRawImage_;
    juce::Colour         wallpaperSysBgCol_              { 0xff0b0810 };
    int                  wallpaperSysFitMode_            = 0;
    juce::Rectangle<int> wallpaperMonitorPxRect_         {};
    juce::Rectangle<int> wallpaperVirtualScreenPxRect_   {};
    uint64_t             wallpaperSysGen_                = 0;
    juce::Image          wallpaperSysFittedImage_;
    juce::Point<int>     wallpaperSysFittedSize_         {};
    uint64_t             wallpaperSysFittedGen_          = 0;
    mutable juce::SpinLock wallpaperGlImageLock_;
    juce::Image          wallpaperGlImage_;
    uint64_t             wallpaperGlImageGen_            = 0;
    float                wallpaperSilenceAlpha_          = 1.0f;
    float                wallpaperSilenceHoldSec_        = 0.0f;
    double               lastWallpaperFadeSec_           = 0.0;
    std::atomic<float>   wallpaperEffectiveMeterAlpha_   { 1.0f };
    float                wallpaperAudioPulseGain_        = 1.0f;
    std::atomic<float>   wallpaperEffectiveBackdropGain_ { 1.0f };
    void                 rebuildWallpaperMatCacheIfNeeded();
    void                 handleWallpaperOptionsChanged();

    Y2KmeterAudioProcessor& processor;

    // pull 期间置位，抑制 SetMilkdropVisualState 内部触发的 push，
    // 避免 pull 中途用"尚未更新的状态"回滚宿主刚写入的参数。
    bool pullingParams_ = false;
    // 预设切换开关的上一次轮询值，用于检测宿主 off→on 上升沿（触发一次动作）。
    bool lastPresetNext_   = false;
    bool lastPresetPrev_   = false;
    bool lastPresetRandom_ = false;
    // 上一次已回写到 md_preset_index 的渲染索引（-1 = 尚未同步）。
    //   timerCallback 检测渲染索引变化 → push 回写参数（持久化当前预设）。
    int lastSyncedPresetIndex_ = -1;

    // 宿主参数变化监听器：宿主（automation/MIDI CC）改参数时，APVTS 可能在**音频
    // 线程**回调 parameterChanged（VST3 宿主在音频线程 setNormalized）。这里用
    // AsyncUpdater 把工作转到消息线程（触发即合并，每帧最多一次），既消除 10Hz
    // pull 采样造成的阶梯，又避免在音频线程触碰 UI / 非原子状态。
    class HostParamListener : public juce::AudioProcessorValueTreeState::Listener,
                              private juce::AsyncUpdater
    {
    public:
        explicit HostParamListener (Y2KmeterAudioProcessorEditor& e) : editor_ (e) {}
        ~HostParamListener() override { cancelPendingUpdate(); }
        void parameterChanged (const juce::String&, float) override
        {
            triggerAsyncUpdate();
        }
        void handleAsyncUpdate() override
        {
            const bool wasPulling = editor_.pullingParams_;
            editor_.pullingParams_ = true;
            editor_.applyVisualAndWaveFromHostParams();
            editor_.pullingParams_ = wasPulling;
        }
    private:
        Y2KmeterAudioProcessorEditor& editor_;
    };
    std::unique_ptr<HostParamListener> hostParamListener_;

    // true = 被 DAW 宿主加载的插件模式（VST3 / AU / AAX / LV2 等）；
    // false = Standalone 模式。
    //   · 插件模式下：宿主提供音窗口边框，因此**不画**自画伪标题栏、不接管
    //     窗口拖拽 / 关闭 / 置顶 / 最小化按钮；底部 toolbar 里的"信号源"下拉
    //     也隐藏（宿主直接给音频，不需要选择设备）。
    //   · 由构造函数一次性根据 processor.wrapperType 初始化后不再变化。
    const bool isPluginHost;

    // pimpl ：头里只用前向声明的指针，完整类型只在 .cpp 中可见
    std::unique_ptr<ModuleWorkspace> workspace;
#if defined(Y2K_PETJAM_INTEGRATED)
    std::unique_ptr<y2k::petjam::PetJamHost> petJam_;
#endif
    std::unique_ptr<WindowTools> windowTools;
    std::unique_ptr<GlobalSettings> globalSettings;
    std::unique_ptr<AppearancePanel> appearancePanel;
    bool showTitleTrack = false, brandPressed = false;
    juce::uint32 lastTitlePoll = 0;
    void layoutTitleTools();
    void refreshTitlePlayback();
    bool compactWindowControls() const;
    juce::Rectangle<int> getBrandHotspot() const;

    // 主题变更订阅 token
    int themeSubToken = 0;
    // 抠像 / 透明模式悬停显露变更订阅 token（同步顶部 chrome 浮层显隐）
    int chromaRevealSubToken = 0;
    // 透明模式 / 透明穿底模式整体透明度变更订阅 token（轻量仅刷帧，不失效位图缓存）
    int opacitySubToken = 0;
    int wallpaperOptionsSubToken_ = 0;
    void syncEditorChromeAlpha();

    // 界面语言切换（y2k::i18n）：换字体 → 广播主题刷新（各模块失效文字缓存）
    //   → 控件重取 LookAndFeel 字体 → 工具栏重排 → 全量重绘。运行时生效、无需重启。
    int languageSubToken = 0;
    void applyLanguageChange();

    // —— 顶部标题栏 + 右上角三个按钮（样式与 ModulePanel 的 × 一致）——
    static constexpr int closeButtonSize    = 18;   // 按钮尺寸（嵌入标题栏右侧）
    static constexpr int closeButtonMargin  = 4;    // 最右按钮距标题栏右边缘
    static constexpr int titleButtonGap     = 3;    // 三个按钮之间的水平间距
    std::unique_ptr<PinkXP::Metal::Glint> titleGlint_;
    bool closeButtonHovered   = false;
    bool closeButtonPressed   = false;
    bool pinButtonHovered     = false;
    bool pinButtonPressed     = false;
    bool minButtonHovered     = false;
    bool minButtonPressed     = false;
    bool lockButtonHovered    = false;   // v1.8.3
    bool lockButtonPressed    = false;
    bool alwaysOnTopActive    = true;  // 固定按钮当前状态：默认启用（置顶不被遮挡）
    bool layoutLocked         = false; // v1.8.3：布局锁定态（抱锁后不可拖动/resize）

    std::unique_ptr<y2k::ui::SteamResidentHandoffDialog> steamResidentHandoffDialog_;
    y2k::standalone::PowerThrottleMode powerThrottleMode_ = static_cast<y2k::standalone::PowerThrottleMode> (0);
    int powerEcoFps_ = 15;
    std::atomic<double> lastUiInteractionSec_   { 0.0 };
    std::atomic<double> lastActiveUiInputSec_   { -100.0 };
    bool                globalMouseHookActive_  = false;
    bool                reenteringPowerWake_    = false;

    // P02 全局进程级用户交互监听：覆盖主窗、所有脱离浮窗（含 Winamp/桌宠）、布局预设下拉框、右键菜单、
    // 壁纸控制台/悬浮球、创意工坊、导出视频等全部顶层窗口与子控件；用户一旦互动立即 0ms 唤醒退出节能模式。
    class UiInteractionMouseListener final : public juce::MouseListener
    {
    public:
        explicit UiInteractionMouseListener (Y2KmeterAudioProcessorEditor& owner) : owner_ (owner) {}
        void mouseMove (const juce::MouseEvent& e) override
        {
            if (owner_.shouldIgnorePassiveWallpaperMouse (e.eventComponent))
                return;
            owner_.noteUserInteraction (false);
        }
        void mouseEnter (const juce::MouseEvent& e) override
        {
            if (owner_.shouldIgnorePassiveWallpaperMouse (e.eventComponent))
                return;
            owner_.noteUserInteraction (false);
        }
        void mouseDown      (const juce::MouseEvent&) override { owner_.noteUserInteraction (true); }
        void mouseDrag      (const juce::MouseEvent&) override { owner_.noteUserInteraction (true); }
        void mouseUp        (const juce::MouseEvent&) override { owner_.noteUserInteraction (true); }
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override
        {
            owner_.noteUserInteraction (true);
        }
    private:
        Y2KmeterAudioProcessorEditor& owner_;
    };
    class UiInteractionKeyListener final : public juce::KeyListener
    {
    public:
        explicit UiInteractionKeyListener (Y2KmeterAudioProcessorEditor& owner) : owner_ (owner) {}
        bool keyPressed (const juce::KeyPress&, juce::Component*) override
        {
            owner_.noteUserInteraction (true);
            return false;
        }
    private:
        Y2KmeterAudioProcessorEditor& owner_;
    };
    bool shouldIgnorePassiveWallpaperMouse (const juce::Component* comp) const noexcept;
    UiInteractionMouseListener uiInteractionListener_    { *this };
    UiInteractionKeyListener   uiKeyInteractionListener_ { *this };

    // stick 模式是否激活（Windows 专属；非 Windows 恒 false，供 paint 判断隐藏按钮）
    bool stickActive = false;

    // Standalone 系统托盘挂起状态（仅针对主窗口，绝不影响 floatingWindows_）：
    //   · mainWindowHiddenInTray_ : 主窗口当前隐藏在托盘中
    //   · trayFullStandbyActive_  : 无任何脱离态浮窗时同步暂停音频分析/帧泵/主定时器（0% CPU/GPU）
    //   · preTrayMilkdropPresetIndex_ : 进托盘前记录嵌入态 Milkdrop 预设索引，防止 GL 卸载后丢失
    bool mainWindowHiddenInTray_     = false;
    bool trayFullStandbyActive_      = false;
    bool windowSizeLocked_           = false;
    int  preTrayMilkdropPresetIndex_ = -1;
    void notifyFloatingWindowsChanged();

#if JUCE_WINDOWS
    // ---- stick 模式状态（Windows 专属，支持顶/底/左/右四边）----
    bool                              stickSuspendedForTray_        = false; // 主窗口藏入托盘时临时释放 AppBar 桌面占位，恢复时重贴边
    bool                              stickSuspendedForPeerRebuild_ = false; // 主窗口切换透明 peer 重建 HWND 前后暂释/重贴 AppBar
    bool                              stickSuspendedForBackdrop_    = false; // 透明背景期间不注册 AppBar，避免挤动桌面图标与 Godot 等挂机游戏
    Y2KmeterAudioProcessor::StickEdge stickEdge = Y2KmeterAudioProcessor::StickEdge::top;
    juce::ValueTree      stickBackupLayout;            // 进入 stick 前的模块布局备份
    juce::ValueTree      stickBackupHostWindowState;   // 进入 stick 前完整窗口几何/伪全屏快照
    juce::Rectangle<int> stickBackupWindowBounds;      // 进入 stick 前的窗口 bounds 备份
    bool                 stickBackupWasFullScreen = false; // 跨重启退出 stick 时的全屏还原标记
    // 驻留态窗口的物理厚度（px）：T/B 为高度，L/R 为宽度
    int stickDockedThicknessPx  = 0;
    int stickPendingThicknessPx = 0;
    int stickStableTicks        = 0;
    // AppBar 最终提交的物理矩形（px）；窗口若被 JUCE/系统挪走，timer 会据此搬回去
    juce::Rectangle<int> stickDockRectPx;
    // stick 期间把顶层 constrainer 的"最小可见量"清零：否则任何 setBoundsConstrained /
    //   边框拖拽都会把窗口夹进 userArea（= 被自己占位压缩后的工作区）→ 窗口被推下去。
    int  stickSavedOnscreenTop = 0, stickSavedOnscreenLeft = 0,
         stickSavedOnscreenBottom = 0, stickSavedOnscreenRight = 0;
    bool stickOnscreenSaved = false;
    void redockStickAfterGeometryChange();
    void syncStickBackdropAppBarMode();
    void setStickOnscreenRelaxed (bool relaxed);

    std::unique_ptr<y2k::stickicons::WinStickAppBarController> winStickAppBar_;
    bool stickStartupJournalChecked_ = false;
    void ensureStickStartupJournalChecked (bool willDockNow);
    bool dockStickWindowWithIconGuard (juce::Component* window,
                                       Y2KmeterAudioProcessor::StickEdge edge,
                                       bool reserveWorkArea,
                                       juce::Rectangle<int>* outDockedRectPx = nullptr);
    void undockStickAppBarTemporarily();
    void releaseStickAppBarAndRestoreIconsLive();
#endif

    // v2.8.2：L 只是交互闸门，不再保存/改写 resizeLimits（旧 savedLock* / pendingLockApplyOnAttach 已移除）
    bool initialAlwaysOnTopApplied = false; // 首次 visibilityChanged 时把默认置顶应用到顶层窗口的一次性 flag

    // 伪全屏状态（v2.5.8）
    //   · pseudoFullScreen: 当前是否处于"伪最大化"（用户 double-click 标题栏触发）
    //   · preFullScreenBounds: 进入前顶层窗口 bounds，用于退出时还原
    bool                 pseudoFullScreen = false;
    bool                 applyingPseudoFullScreenGeometry_ = false;
    bool                 peerRebuildInProgress_ = false;
    juce::Rectangle<int> pseudoFullScreenBounds; // 进入伪全屏后顶层窗口的目标逻辑 bounds
    juce::Rectangle<int> preFullScreenBounds;
    juce::Rectangle<int> preFullScreenRectPx;   // Windows：进入前的物理矩形（退出时优先用它还原）
    juce::Rectangle<int> pseudoFullScreenRectPx; // Windows：本次伪全屏提交的物理矩形（拓扑变化时用来判断是否需要重新贴合）
    juce::Rectangle<int> pseudoFullScreenWorkPx; // Windows：计算 pseudoFullScreenRectPx 时对应的原始 rcWork（避免稳态轮询重复查任务栏）
    int                  pseudoFullScreenEdgeCheckTicks = 0;
    uint32_t             screenGuardTick_               = 0;
    void*                uiScaleMemoHwnd_               = nullptr;
    juce::Rectangle<int> uiScaleMemoWinPx_              {};
    uint64_t             uiScaleMemoDispSig_            = 0;
    juce::Rectangle<int> uiScaleMemoArea_               {};
    void checkManualResizeExitFromPseudoFullScreen() noexcept;

    // Windows 下强制关闭 Direct2D 渲染器的一次性 flag。
    //   背景：JUCE 8 默认在 Windows 上启用 Direct2D。VST3 DLL 被宿主
    //   FreeLibrary 卸载时，CRT 在持有 loader lock 的上下文里开始执行
    //   atexit 析构链；其中 JUCE 的 SharedResourcePointer<DxgiAdapters> 静态
    //   缓存会释放 ID3D11Device，触发 AMD 的 atidxx64.dll::CDevice::DestroyDriverInstance
    //   内部 Sleep 等 GPU fence——因 loader lock导致驱动 worker thread 无法推进，
    //   主线程无限 Sleep → FL Studio 刷新删除插件时卡死。
    //   解法：首次顶层 peer 可用时把渲染引擎切到软光栅/GDI（0 = software renderer），
    //   避免 DLL 生命周期内初始化 Direct2D 全局资源。
    bool renderingEngineConfigured = false;

    // Editor 析构流程已启动——用于在 resized() 中拒绝把析构末端
    //   宿主/JUCE 塞来的极小尺寸（实测 FL Studio 关闭插件窗口时曾传入 ~175×85）
    //   回写到 Processor.savedEditorSize，从而避免下次打开窗口恢复到异常小尺寸。
    std::atomic<bool> editorBeingDestructed { false };
    bool titleTextHovered     = false; // 左侧标题文字 hover 态（hover 时显示下划线 + 手型光标）

    // 标题文字实际绘制的总像素宽度（由 paint() 计算后回写，供 mouseMove / mouseDown
    //   做精确的命中测试，避免把整条 titleTextBounds 都当作可点击热区）
    mutable int cachedTitleTextW = 0;

    // =====================================================================
    // 窗口行为模型（v2.8.2 重构）
    //   三个概念相互独立、职责单一：
    //   ① L（layoutLocked）：纯"交互闸门"——禁止拖动/缩放窗口、禁止编辑模块。
    //      不再改 resizeLimits、不再移动/缩放窗口；切换 L 永远不会让窗口跳动。
    //   ② Hide（autoHideMode）：标题栏 + 工具栏收起。
    //      · 进入/退出时顶层窗口几何**严格保持不变**，释放出的顶栏 + 底栏高度由
    //        workspace 对所有模块做等比纵向拉伸填满（退出时 100% 无损还原原坐标）。
    //      · 纯仪表隐藏态下悬停窗口时，顶部居中显示防迷路退出提示（静止 3s 或离窗淡出，
    //        再次移动光标立即重新提示），右上角热区保留单颗 Show 按钮。
    //   ③ Stick：AppBar 驻留，仅在几何真正改变（进入/退出/切边/用户拖高度）时重新提交占位，
    //      Hide/Show 切换与悬停均不改变窗口尺寸与占位。
    // =====================================================================
    bool chromeDim = false;            // 标题栏不占位（== autoHideMode 的布局表现）
    bool mouseInsideEditor = false;

    bool autoHideMode   = false;       // Hide 已开启（持久化为 ui.chromeVisible=false）
    bool chromeRevealed = false;       // Hide 下鼠标悬停 → chrome 浮层显示中（纯仪表态恒 false）
    bool revealArmed    = false;       // Hide 刚开启时需鼠标先离开右上角热区一次才允许浮现 Show
    juce::uint32 revealLastInsideMs = 0;
    bool hideAnchorKnown = false;      // 兼容保留（Hide 已保持窗口几何不变）
    bool hideAnchorBottom = false;

    // 纯仪表隐藏态「鼠标悬停退出提示」状态字段（与 y2k::winfs::PureMeterHoverHintState 一一对应）
    bool         hoverHintVisible_         = false;
    bool         hoverHintArmed_           = false;
    bool         hoverHintWasInside_       = false;
    bool         hoverHintHasLastCursor_   = false;
    int          hoverHintLastCursorX_     = 0;
    int          hoverHintLastCursorY_     = 0;
    juce::uint32 hoverHintLastActivityMs_  = 0;
    juce::uint32 hoverHintLeaveStartMs_    = 0;
    bool         hoverHintLeaving_         = false;
    float        hoverHintLeaveStartAlpha_ = 0.0f;
    float        hoverHintAlpha_           = 0.0f;
    void resetPureMeterHoverHintState (bool seedInsideWindow) noexcept;

    // =====================================================================
    // 统一窗口尺寸约束单一事实源（v3.5.6）：
    //   · VST3 / AU 插件模式：恒定 50×50 .. 8192×8192
    //   · Standalone Stick 吸附模式：T/B 锁宽放高（Show 120 / Hide 64 .. 65%屏高），
    //     L/R 锁高放宽（240 .. 65%屏宽）
    //   · Standalone 其余全部模式（所有预设 / 全屏磁贴预设 / 普通窗）：
    //     统一为 Show 240×120 / Hide 240×64 .. 32768×32768，彻底消除不同预设下最小/最大尺寸漂移
    // =====================================================================
    static constexpr int kPluginMinW         = 50;
    static constexpr int kPluginMinH         = 50;
    static constexpr int kPluginMaxW         = 8192;
    static constexpr int kPluginMaxH         = 8192;
    static constexpr int kStandaloneMinW     = 240;
    static constexpr int kStandaloneMinH     = 120;
    static constexpr int kStandaloneMinHHide = 64;
    static constexpr int kStandaloneMaxDim   = 32768;

    void relaxWindowResizeLimits();
    void syncWindowResizeLimits();

    // Hide 悬停检测：仅在 Hide 期间以 30Hz 轮询鼠标位置（无需任何 MouseListener）
    struct LambdaTimer : public juce::Timer
    {
        std::function<void()> callback;
        void timerCallback() override { if (callback) callback(); }
    };
    LambdaTimer chromeRevealPoller;
   #if JUCE_WINDOWS
    LambdaTimer transparentGapPoller_;
    bool        transparentGapPassThroughActive_ = false;
    void        syncTransparentGapPollerState();
    void        updateTransparentGapPassThrough();
   #endif

    // 标题栏是否可交互：chrome 常驻，或 Hide 下浮层正在显示
    bool isTitleBarInteractive() const noexcept { return ! chromeDim || chromeRevealed; }

    void setAutoHideMode (bool shouldHide);
    void setChromeRevealed (bool shouldReveal);
    void updateChromeReveal();
    int  getChromeHeightPx() const noexcept;
    void drawTitleBar (juce::Graphics& g);

    // L 闸门：启用/禁用顶层窗口边框 + Editor 右下角的缩放手柄（不碰 resizeLimits）
    void applyUserResizeGate();

    // —— 无边框窗口拖拽支持（仅在 Standalone 下起作用，VST3 宿主中无害）——
    //   拖拽只允许从标题栏发起（而不是任意空白区）
    juce::ComponentDragger  windowDragger;
    bool                    draggingWindow = false;

    // Windows 专用：物理像素拖拽 / 吸附（见 PluginEditor.cpp 里的 y2k*Px 工具）
    //   混合 DPI 多屏下 JUCE 的逻辑坐标在中缝两侧不连续，拖窗与吸附一律改走
    //   GetCursorPos / GetWindowRect / MonitorFromPoint 的物理像素。
    bool                 winDragPxActive = false;

    // —— FPS 统计（通过内部 FrameListener 辅助类订阅 AnalyserHub）——
    //   为绕开 MSVC include guard 串扰问题，把 AnalyserHub 完整头封装在 .cpp
    //   中，这里只前向声明 + std::unique_ptr pimpl。
    class FpsFrameListener;
    std::unique_ptr<FpsFrameListener> fpsListener;

    // —— Chrome 隐藏态浮层（顶层 child，z-order 高于 workspace）——
    //   chrome 隐藏时负责：① 底图上打印软件名/版本号/官网文字；
    //                     ② 右上角悬浮半透明关闭按钮（hover 时恢复不透明并可点击）。
    //   通过独立 Component 实现，避免 workspace（setInterceptsMouseClicks true）
    //   覆盖掉 Editor 上的鼠标事件。
    class ChromeHiddenOverlay;
    std::unique_ptr<ChromeHiddenOverlay> chromeHiddenOverlay;

    // —— 悬停提示窗口（HoverHelp）——
    //   作为 Editor 子组件存在（插件宿主内不开原生窗口；随 Editor 的 GL 合成绘制，
    //   伪全屏下也不会被主窗口表面压住）。析构开头最先 reset。
    std::unique_ptr<Y2KTooltipWindow> tooltipWindow;

    std::atomic<juce::int64> frameCounter { 0 };
    juce::int64              lastFrameCounterSample = 0;
    double                   lastFpsTimeMs          = 0.0;

    // 成就 #3（深潜）：Milkdrop 当前预设的采样节拍。
    //   10Hz 定时器下每 3 次（≈300ms）取一次当前预设路径，内部按文件名去重；
    //   嵌入态与浮动态都走 GetMilkdropCurrentPresetFilePath()，覆盖两条渲染路径。
    int                      achPresetPollTicks     = 0;

    // —— v2.9 真实出帧统计 ——
    //   frameCounter 统计的是"分发次数"，GL 线程跟不上时多个 repaint 会被合并成
    //   一帧，分发数仍是 120 但屏幕实际只换了更少的帧。glFrameCounter 在
    //   renderOpenGL()（GL 线程，每次真正出帧一次）里 +1，FPS 标签以它为准。
    std::atomic<juce::int64> glFrameCounter { 0 };
    juce::int64              lastGlFrameCounterSample = 0;



    // —— 诊断（v3.0.x）：出帧流判定 ——
    //   只有"最近确实在出帧"时才监视 GL 卡死：窗口静止 / 空工作区 / 最小化等
    //   本来就不会重绘的场景不能被误报成卡死。
    juce::int64 diagLastGlCounter         = -1;
    double      diagGlCounterChangeWallMs = 0.0;

    // —— v3.5 VBlankPacer 帧时钟（自适应刷新率识别 + 1:1 透传 + 兜底 Timer）——
    //   VBlankAttachment 在 UI 线程按显示器 vblank 回调；
    //   由 y2k::pacing::VBlankPacer 统一完成：
    //     · 中位数平滑检测实际显示器刷新率（59.95Hz / 60Hz / 120Hz / 144Hz / 32Hz RDP）；
    //     · userCap >= monitorHz - 1.5Hz 或 userCap == 0 时 1:1 原生 VBlank 透传（零拍频）；
    //     · userCap < monitorHz 时用无漂移分数信用累加器实现任意比例分频（如 144→60/120）；
    //     · 兜底 Timer 在任何模式（含无上限）均以 1.35× 宽限在 VBlank 被吞时补帧；
    //     · 每次帧分发末尾统一 flushPacedRepaint()，把帧内所有 repaint 合并为 1 次 GL 唤醒。
    void onDisplayVBlank (double timestampSec);
    void updateFrameClockWatchdog();
    void performFrameDispatch (bool fromVBlank, double vblankSec, double nowWallMs);
    bool tryDispatchFromVBlank (double nowWallMs, double timestampSec);
    void tryDispatchFromFallbackTimer (double nowWallMs);
    void flushResizeOnlyRepaints();
    void updateFramePacingFallbackTimer();
    void syncExternalFramePacing (bool active);
    void syncToyExpectedFps();

    class AutoResizeSettleTimer final : public juce::Timer
    {
    public:
        explicit AutoResizeSettleTimer (Y2KmeterAudioProcessorEditor& e) noexcept : owner (e) {}
        void timerCallback() override
        {
            stopTimer();
            owner.settleAutoInteractiveWindowResize();
        }
    private:
        Y2KmeterAudioProcessorEditor& owner;
    };
    void notifyImplicitWindowResizeTick();
    void settleAutoInteractiveWindowResize();
    void finishInteractiveWindowResizeVisuals();

    bool                  explicitInteractiveResizeActive_ = false;
    bool                  autoInteractiveResizeActive_     = false;
    bool                  glSwapIntervalZeroForResize_     = false;
    bool                  titleMetricsValid_               = false;
    juce::uint32          titleMetricsAppGen_              = 0;
    juce::uint32          titleMetricsFontGen_             = 0;
    juce::uint32          titleMetricsLangGen_             = 0;
    int                   titleMetricsSkin_                = -1;
    float                 titleMetricsUiScale_             = 0.0f;
    int                   titleMetricsNameW_               = 0;
    int                   titleMetricsVerBaseW_            = 0;
    int                   titleMetricsVerW_                = 0;
    int                   titleMetricsUrlW_                = 0;
    int                   titleMetricsNameDy_              = 0;
    int                   titleMetricsVerDy_               = 0;
    int                   titleMetricsUrlDy_               = 0;
    juce::Image           liveTitleTextSprite_;
    int                   liveTitleTextSpriteH_            = 0;
    juce::uint32          liveTitleTextSpriteInk_          = 0;
    juce::Point<int>      lastResizeSize_                  { 0, 0 };
    double                lastImplicitResizeMs_            = 0.0;
    AutoResizeSettleTimer autoResizeSettleTimer_           { *this };
    std::unique_ptr<juce::VBlankAttachment> vblankAttachment;

    class FramePacingFallbackTimer;
    std::unique_ptr<FramePacingFallbackTimer> framePacingFallback;

    double                   vblankLastWallMs       = 0.0;   // 上一次 vblank 回调的墙钟（250ms 看门狗用）
    double                   vblankLastSec          = 0.0;   // 上一次 vblank 事件时间戳（计算 dtMs 用）
    y2k::pacing::VBlankPacer vblankPacer_;
    double                   lastSyncedExpectedFps_ = 0.0;
    int                      activeFallbackTimerMs_ = 0;

    // FPS 上限控制状态：
    //   · userRequestedFpsLimit —— 用户通过 UI 按钮设定的目标上限
    //     （0=无上限，30/60/120=有上限），默认 120。
    //   · activeDispatchHz     —— 下发到 AnalyserHub FrameDispatcher 的实际频率，
    //     始终等于 userRequestedFpsLimit（0 对 120）。采用"封顶"语义：
    //     未触及上限时系统自由运行，仅超出时才被 FrameDispatcher 的频率限制。
    int                      userRequestedFpsLimit  = 120;
    int                      activeDispatchHz       = 120;

    // VirtuPet 信号保活：仅当工作区存在 VirtuPet 模块时，
    // 才临时 retain(Loudness + Spectrum + Phase) 及 SMTC 订阅；无 VirtuPet 时立刻 release。
    bool virtuPetSignalRetained = false;
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> virtuPetMediaSub_;
    double       virtuPetMediaPollAccumSec_ = 0.0;
    juce::String virtuPetLastTrackKey_;
    double       virtuPetLastTrackPosSec_   = 0.0;
    bool         virtuPetLastTrackPlaying_  = false;

    // —— GPU 合成层（统一迁移绘制到 GPU，Standalone + VST3 共用）——
    //   · 在 Editor 构造末尾 attachTo(*this)，析构最开始 detach()。
    //   · attach 后 JUCE 会把所有子组件的 paint() 命令翻译成 OpenGL 批次，
    //     底层把软光栅的 fillCGRect / drawGlyphs / fillPath 全部交给 GPU 执行。
    //   · 插件宿主（VST3/AU）下也安全：JUCE 会为 Editor 的顶层 NSView/HWND 自动
    //     创建一个子 GL 子层，不会影响宿主窗口其余部分；DAW 卸载 Editor 时
    //     detach 会清理 GL 资源。
    // ================================================================
    // Toybox（v3.0.0）点击解压互动主管。
    //   · 声明位置在 openGLContext 之前（§11.2）：反向析构时 toyDirector
    //     在 openGLContext 之后、workspace 之前销毁。
    //   · 完整类型只在 .cpp 中可见（pimpl，避免把 AnalyserHub 拖进本头）。
    // ================================================================
    std::unique_ptr<ToyDirector> toyDirector;

    // Direct OpenGL 批渲染 ToyBox（声明在 openGLContext 之前：反向析构时先 detach GL
    //   并执行 openGLContextClosing() → glToyRenderer_->releaseResources()，再销毁本对象）
    std::unique_ptr<y2ktoy::GlToyRenderer> glToyRenderer_;
    // 透明 / 透明穿底模式整帧透明度 GPU 后处理（同样须早于 openGLContext 声明）
    std::unique_ptr<y2k::ui::GlOpacityPass>           glOpacityPass_;
    std::unique_ptr<y2k::ui::GlWallpaperBackdropPass> glWallpaperBackdropPass_;

    //   · 本成员**必须**在类的末尾（所有子组件之后）声明，保证析构时最先执行
    //     （反向声明顺序），而我们在 ~Editor 起始处已显式 detach 一次兜底。
    juce::OpenGLContext openGLContext;

    // —— v2.9.3 Spectrogram3D GL 直渲染 ——
    //   renderOpenGL 里用 VBO 直接画 S3D 条带 + 轮廓 + 凹陷背景，绕开 JUCE 的
    //   CPU 路径光栅化；组件缓存里 plot 区域保持透明（模块 paintContent 配合）。
    //   shader 编译失败时 s3dGlReady=false，模块自动回退旧软件渲染路径。
    // v2.9.3：按组件树 z 序统一绘制 GL 直渲染内容（Milkdrop projectM blit +
    //   Spectrogram3D 条带）—— 重叠区域由 z 序决定遮挡（聚焦模块覆盖另一个）。
    //   milkdropReady=false 时只画 S3D（Milkdrop 未就绪或挂起）。
    void renderGlDirectModulesZOrdered (float dpiScale, int editorLogicalHeight,
                                        int editorPhysHeight,
                                        bool milkdropReady, unsigned int milkdropBlitSourceFbo);
    // Win 性能优化：projectM 渲染 + 染色后处理（GL 线程；可在锁外预渲染里调用）
    unsigned int renderMilkdropFrameCore (int fboW, int fboH, bool forceRender);
    // 自适应降采样：按 projectM 单帧实测耗时升降画质档位（GL 线程）
    void updateMilkdropAutoRenderScale (double projectMFrameMs);
    void applyMilkdropQualityLevel (int level, double measuredMs);
    // 导出帧耗时 → 导出期网格档位（GL 线程，只改 mesh，不动 live 画质档位）
    void updateMilkdropExportQuality (double frameMs, int exportFps);
    // Editor 侧 GL 直渲染管线（与 FloatingModuleWindow 共享同一套 GlDirectRenderer 实现）
    std::unique_ptr<GlDirectRenderer> glDirectRenderer_;
    std::vector<juce::uint64>         liveGlKeysScratch_;
    bool                              wallpaperSilentZeroFpsSettled_ = false;

    // ================================================================
    // 模块浮动窗口（Standalone 模式下的模块弹出/脱离功能，v3.5 全量迁移至 OpenGL）
    //   · FloatingModuleWindow 封装独立 DocumentWindow + 专属 OpenGLContext +
    //     GlDirectRenderer，所有脱离模块（除自带 GLView 的 Milkdrop 外）与停靠态
    //     共享 100% 一致的 GPU 渲染管线、后处理与满帧率刷新。
    //   · 关闭浮动窗口时先安全 detach GL 上下文，再将模块 dock 回 workspace。
    // ================================================================
    class FloatingModuleWindow : public juce::DocumentWindow,
                                 public juce::OpenGLRenderer,
                                 private juce::AsyncUpdater
    {
    public:
        FloatingModuleWindow(const juce::String& name,
                             ModulePanel& module,
                             juce::Rectangle<int> savedBounds,
                             std::function<void(ModulePanel&, juce::Rectangle<int>)> onDock,
                             Y2KmeterAudioProcessorEditor* editor);
        ~FloatingModuleWindow() override;
       #if defined(Y2K_PETJAM_INTEGRATED)
        void setRoomResident (bool);
        bool isRoomResident() const noexcept { return roomResident_; }
        void setVisible (bool show) override { juce::DocumentWindow::setVisible (show && ! roomResident_); }
       #endif
        void paint (juce::Graphics& g) override;
        void paintOverChildren (juce::Graphics& g) override;
        void closeButtonPressed() override;
        void resized() override;
        void minimisationStateChanged (bool isNowMinimised) override;
        juce::BorderSize<int> getBorderThickness() const override;
       #if JUCE_WINDOWS
        int getDesktopWindowStyleFlags() const override;
       #endif
        juce::Rectangle<int> getSavedBounds() const noexcept { return savedBounds_; }
        ModulePanel& getModulePanel() const noexcept { return module_; }
        void setLayoutLocked(bool locked);
        bool isFloatingAlwaysOnTop() const noexcept { return floatingAlwaysOnTop_; }
        void setFloatingAlwaysOnTop (bool shouldBeOnTop);
        bool isIconicOrMinimised() const noexcept;
        bool tryGetPersistableScreenBounds (juce::Rectangle<int>& outBounds) const noexcept;

        void attachHostedModule();
        void detachHostedModule();
        ModulePanel* getHostedModule() const noexcept { return moduleAttached_ ? &module_ : nullptr; }

        // OpenGLRenderer（独立浮窗 GPU 合成 + GlDirectRenderer 直绘）
        void newOpenGLContextCreated() override;
        void renderOpenGL() override;
        void renderOpenGLPostComponentBuffer() override;
        void openGLContextClosing() override;

        // 浮窗 GL 生命周期与背景模式同步
        void attachGlContextIfEligible();
        void detachGlContext (bool targetHostHasGl = false, bool hideNativeWindow = true);
        void requestGlFrame();
        void setExternalFramePacing (bool shouldPace);
        void flushPacedRepaint();
        void setPowerFrozen (bool frozen) noexcept;
        bool isPowerFrozen() const noexcept { return powerFrozen_.load (std::memory_order_acquire); }
        void syncBackdropTransparency (bool syncGl = true);
        void syncTransparentOpacity();
        void setOpenGlEnabledForBackdrop (bool enabled);
        void beginCloakUntilFirstGlFrame();
        void cancelCloakReveal (bool uncloakNow = true);
        void setGlHostVisible (bool visible) { glHost_.setVisible (visible); }
        bool usesNativeLayeredAlpha() const noexcept;
        bool isGlAttached() const noexcept { return glContext_.isAttached(); }
        bool isSwapChainFreeCompositionEnabled() const noexcept { return glContext_.isSwapChainFreeCompositionEnabled(); }
        bool isTransparentCompositionEnabled() const noexcept { return glContext_.isTransparentCompositionEnabled(); }
        juce::int64 getGlFrameCount() const noexcept { return glFrameCounter_.load (std::memory_order_relaxed); }

        // v3.0.1：抬头双击 → 伪全屏 / 恢复
        //   Windows：铺满当前显示器 userArea（已扣任务栏，不覆盖任务栏）；
        //   macOS：走原生 setFullScreen（独立 Space，覆盖菜单栏/Dock）。
        void togglePseudoFullScreen (bool fromBackdrop = false);
        bool isPseudoFullScreen() const noexcept { return pseudoFullScreen_; }
       #if JUCE_WINDOWS
        void ensureWindowOnScreenWin();
       #endif

        // 浮动窗口的缩放限制 = 模块自身的最小尺寸（与嵌入态完全一致）。
        //   之前浮动窗口直接用 JUCE 默认 constrainer（最小 0），用户可以把它拖得比
        //   嵌入态更小；这里统一成 ModulePanel::getMinWidth()/getMinHeight()。
        void applyModuleResizeLimits();

        // 主题切换后刷新浮动窗口：窗口背景色是构造时的快照，且它不在 Editor 的
        //   组件子树里，收不到 Editor 的 repaint，需要显式更新 + 重绘。
        void refreshThemeColours();
        juce::ValueTree saveModuleSpecificState() const;

        // 键盘事件：浮动 Milkdrop 窗口需要将 ← → 空格转发给 Editor，
        // 否则浮动窗口吞掉键盘焦点后 Editor 收不到按键事件。
        bool keyPressed(const juce::KeyPress& key) override;

        // 取消 resize/move 触发的 pending async update（关闭窗口前调用）
        void cancelAsyncUpdates() { cancelPendingUpdate(); }
        void setExportBusyLocked (bool locked);
        bool isWallpaperEmbedded() const noexcept { return wallpaperEmbedded_; }
        void prepareForWallpaperEmbed (bool embed, juce::Rectangle<float> uvRect);
        void finishWallpaperEmbedTransition (bool embedded);
        void onWallpaperBackdropOrAlphaUpdated (float effAlpha);

    private:
        // 子级 GL 宿主容器（与 Y2KMainWindow → Editor 同构）：
        //   OpenGLContext 必须挂在 DocumentWindow 的子组件而非顶层 peer 自身；
        //   否则 Windows WM_PAINT 进入 ComponentPeer::handlePaint → paintEntireComponent
        //   会直接绕过 CachedComponentImage，把 module_ 经软件 GDI 画出 paintLegacyContent()！
        class GlHostComponent final : public juce::Component
        {
        public:
            explicit GlHostComponent (FloatingModuleWindow& owner) : owner_ (owner)
            {
                setOpaque (false);
            }
            void resized() override;
        private:
            FloatingModuleWindow& owner_;
        };

        struct CloakRevealTimer final : public juce::Timer
        {
            explicit CloakRevealTimer (FloatingModuleWindow& owner) : owner_ (owner) {}
            void timerCallback() override { owner_.tryRevealAfterFirstGlFrame (true); }
            FloatingModuleWindow& owner_;
        };

        void handleAsyncUpdate() override;
        void tryRevealAfterFirstGlFrame (bool fromTimer = false);

        ModulePanel& module_;
        juce::Component::SafePointer<ModulePanel> moduleSafe_;
        bool                 toyListenerAttached_ = false;
       #if defined(Y2K_PETJAM_INTEGRATED)
        bool roomResident_ = false, peerBeforeRoom_ = false;
       #endif
        juce::Rectangle<int> savedBounds_;
        std::function<void(ModulePanel&, juce::Rectangle<int>)> onDock_;
        Y2KmeterAudioProcessorEditor* editor_;  // 用于 Milkdrop resize 时触发 GL 重绘 / dock 时恢复请求器
        bool floatingLockLimitsValid_ = false;
        int floatingLockMinW_ = 0;
        int floatingLockMinH_ = 0;
        int floatingLockMaxW_ = 0;
        int floatingLockMaxH_ = 0;

        // v3.0.1：伪全屏状态（双击抬头切换）
        bool                 pseudoFullScreen_ = false;
        bool                 applyingPseudoFullScreen_ = false;
        juce::Rectangle<int> pseudoFullScreenBounds_;
        juce::Rectangle<int> preFullScreenBounds_;
       #if JUCE_WINDOWS
        juce::Rectangle<int> preFullScreenRectPx_;
        juce::Rectangle<int> pseudoFullScreenRectPx_;
        juce::Rectangle<int> pseudoFullScreenWorkPx_;
        int                  pseudoFullScreenEdgeCheckTicks_ = 0;
       #endif
        void checkManualResizeExitFromPseudoFullScreen() noexcept;

        // macOS 透明 / 透明穿底保护：原生全屏被临时替换为伪全屏（离开透明后还原原生全屏）
        bool                 pseudoFsForBackdrop_   = false;
        // macOS：正在等待退出原生全屏以完成背景模式 peer 重建（期间跳过重复同步）
        bool                 backdropFsExitPending_ = false;
       #if JUCE_MAC
        bool                 backdropFullScreenWanted_ = false;
        uint64_t             backdropFullScreenGeneration_ = 0;
        void continueBackdropSyncAfterFullScreenExit (bool syncGl, int triesLeft);
       #endif

        // 子级 GL 宿主容器（先于 tooltip_ 与 glContext_ 声明，保证反向析构时最后销毁）
        GlHostComponent      glHost_ { *this };
        bool                 moduleAttached_ = false;
        bool                 glSwapIntervalZeroForResize_ = false;
       #if JUCE_WINDOWS
        std::unique_ptr<y2k::winresize::BorderlessEdgeResizer> winEdgeResizer_;
        bool                 floatingInteractiveResizing_ = false;
       #endif

        // 浮窗是独立的顶层 peer，Editor 的提示窗口管不到这里 —— 每个浮动窗口
        //   自带一个（挂在 glHost_ 内，随浮窗 OpenGL 管线一并合成，不被子 GL HWND 遮挡）。
        std::unique_ptr<Y2KTooltipWindow> tooltip_;
        std::unique_ptr<juce::Component>  exportLockShield_;
        bool                              exportBusyLocked_ = false;

        // Windows DWM 首帧遮罩：在首帧 GL SwapBuffers + 子 GL HWND 可见前隐身，消除弹出瞬间闪屏
        CloakRevealTimer     cloakRevealTimer_ { *this };
        bool                 cloakedUntilFirstGl_ = false;
        juce::uint32         cloakStartMs_ = 0;
        int                  cloakRetryCount_ = 0;
        int                  cloakTimerTicks_ = 0;

        // 浮窗专属 GL 直渲染管线与 OpenGLContext（glContext_ 声明在末尾以保证反向析构优先销毁）
        std::unique_ptr<GlDirectRenderer>                 glDirectRenderer_;
        std::unique_ptr<y2k::ui::GlOpacityPass>           glOpacityPass_;
        std::unique_ptr<y2k::ui::GlWallpaperBackdropPass> glWallpaperBackdropPass_;
        bool                              wallpaperEmbedded_     = false;
        juce::Rectangle<float>            wallpaperUvRect_       { 0.0f, 0.0f, 1.0f, 1.0f };
        juce::Rectangle<int>              preWallpaperLogicalBounds_;
        juce::Rectangle<int>              preWallpaperScreenPx_;
        bool                              glEnabledForModule_    = false;
        bool                              floatingAlwaysOnTop_   = true;
        bool                              transparentDwmApplied_ = false;
        bool                              clickThroughApplied_   = false;
       #if JUCE_MAC
        LambdaTimer petMousePoller_;
        void updatePetMousePassThrough();
       #endif
        bool                              syncingBackdropPeer_   = false;
        std::atomic<bool>                 glClosing_ { false };
        std::atomic<bool>                 glPreserveActiveOnClose_ { false };
        std::atomic<bool>                 powerFrozen_ { false };
        std::atomic<bool>                 externalFramePacingActive_ { false };
        std::atomic<bool>                 firstGlFrameRendered_ { false };
        bool                              flushingSoftwareRepaint_ = false;
        std::atomic<juce::int64>          glFrameCounter_ { 0 };
        juce::OpenGLContext               glContext_;
    };

    // v3.0.1：找到 panel 所属的浮动窗口并切换其伪全屏
    void toggleFloatingModuleFullScreen (ModulePanel& panel);
    // 统一浮窗停靠 / 关闭入口（由点击回调经 callAsync 异步调用，杜绝 WM_LBUTTONUP 重入与闭包自毁 UAF）
    void dockFloatingModule  (ModulePanel* panel, juce::Rectangle<int> savedBounds);
    void closeFloatingModule (ModulePanel* panel);

    // 拖出画布自动脱离 + 浮窗跨工作区吸附 / 拖回自动停靠
    void beginDragOutAutoDetach (ModulePanel* panel,
                                 juce::Point<int> grabOffsetInPanel,
                                 juce::Point<int> mouseScreenPos);
    void handleFloatingModuleDragging (ModulePanel* panel, juce::Point<int> mouseScreenPos);
    void handleFloatingModuleDragEnd  (ModulePanel* panel, juce::Point<int> mouseScreenPos);
    void stopFloatingDragContinuation (bool commitEnd);
    FloatingModuleWindow* findFloatingWindowFor (const ModulePanel* panel) const noexcept;
    bool shouldLockFloatingWindow (const FloatingModuleWindow& wnd) const noexcept;
    std::vector<juce::Rectangle<int>> collectOtherFloatingRectsInWorkspace (const ModulePanel* except) const;

    struct FloatingDragContinuationTimer final : public juce::Timer
    {
        explicit FloatingDragContinuationTimer (Y2KmeterAudioProcessorEditor& ownerRef) : owner (ownerRef) {}
        void timerCallback() override;
        Y2KmeterAudioProcessorEditor& owner;
    };
    FloatingDragContinuationTimer                      dragContTimer_ { *this };
    juce::Component::SafePointer<FloatingModuleWindow> dragContWindow_;
    juce::Point<int>                                   dragContGrabOffset_;
    juce::Point<int>                                   dragContLastScreenPos_;
    bool                                               hasPendingPopOutScreenTopLeft_ = false;
    juce::Point<int>                                   pendingPopOutScreenTopLeft_;
    bool                                               centerNextPopOutOnActiveDisplay_ = false;
    bool                                               launchingWinampFromTray_ = false;
    bool                                               closingWinampFromTray_ = false;
    void applyVirtuPetVisibilityState();
    bool                                               virtuPetHiddenByFullscreen_ = false;
    bool                                               virtuPetHiddenInTray_ = false;

    std::vector<std::unique_ptr<FloatingModuleWindow>> floatingWindows_;
    std::unique_ptr<y2k::winutil::AlwaysAboveMainZOrderGuard> alwaysAboveMainGuard_;

    // 将当前所有浮动窗口的真实屏幕 bounds 同步到 ModuleWorkspace 的持久化状态。
    void syncFloatingWindowStatesToWorkspace();

    // 由 workspace 的脱离态记录重建浮动窗口（启动恢复 / 退出 stick 恢复备份布局）。
    //   已存在同 moduleId 的浮动窗口会跳过，避免重复实例化。
    void restoreFloatingWindowsFromWorkspace();

    // 用 Processor 里的独立存档替换 workspace 的脱离态记录（不创建窗口）。
    //   用于导入 settings / 工程状态后重新对齐浮动模块。
    void reloadFloatingModuleRecordsFromProcessor (bool preserveVirtuPet = true);

    // ================================================================
    // v3.7：5 秒首启场景 4 选 1 向导 + 四赛道定制新手引导（仅 Standalone）
    //   · onboardingChooser_: 顶层居中 4 选 1 场景选择窗口（按需创建/销毁）
    //   · tutorialOverlay:    Editor 内聚光灯引导覆盖层（按需创建/销毁，零常驻干扰）
    // ================================================================
    y2k::onboarding::Scenario onboardingScenario_      = static_cast<y2k::onboarding::Scenario> (0);
    int                       onboardingStepIndex_     = -1;
    bool                      onboardingPetMenuOpen_   = false;
    bool                      applyingOnboardingSetup_ = false;

    std::unique_ptr<y2k::onboarding::OnboardingChooserDialog> onboardingChooser_;
    std::unique_ptr<y2k::onboarding::WelcomePanel> welcome_;
    bool retainWelcomePlayer_ = false;
    void showWelcome (bool asSetup, bool startWithSound, bool fromTitle = false);
    void showWelcomeScenes();
    bool playWelcomeAudio (const juce::File&);
    void changeWelcomeSource (const juce::String&);
    std::pair<WinampModule*, FloatingModuleWindow*> findActiveWinamp() const;
    std::unique_ptr<y2k::onboarding::OnboardingCoachOverlay>  tutorialOverlay;
    std::unique_ptr<y2k::review::SteamReviewBanner>           steamReviewBanner_;
    bool                                                      steamReviewBannerPreviewMode_ = false;

    // 新手引导流程控制
    void resizeStandaloneHostToStandardCanvas (int targetW, int targetH);
    void refreshOnboardingCoachDescriptor();
    void applyPixelPetCompanionLayout();
    void applyDawRecordingLayout();
    void positionVirtuPetInOpenPlayground (ModulePanel& petPanel);
    void showOnboardingStep (int stepIndex);
    void advanceOnboardingStep();
    void handleOnboardingAction (int actionKindInt);
    juce::Rectangle<int> resolveOnboardingSpotlightArea() const;
    void updateOnboardingSpotlightGeometry();
    void completeTutorial();                        // 完成引导，标记 tutorialCompleted
    void skipTutorial();                            // 跳过引导，标记 tutorialCompleted
    void dismissOnboardingChooser();                // 仅销毁 4 选 1 窗口
    void dismissTutorialOverlay();                  // 仅隐藏并销毁聚光灯覆盖层
    void checkOnboardingProgress();                 // 10Hz timer 轮询：动态追踪与自动推进

    // ==============================================================
    // projectM 状态（由 Editor GL 上下文持有）
    // ==============================================================
    projectm_handle        milkdrop_pm_handle_ = nullptr;
    // ⚠ 跨线程：GL 线程写（newOpenGLContextCreated / destroyMilkdropEditorResources），
    //   消息线程读（MilkdropModule::paintContent → GLView::IsRenderReady）。
    //   必须是 atomic —— 裸 bool 的数据竞争是 UB，Release（/GL+/LTCG）与
    //   RelWithDebInfo 的表现会因此不同（现场：Release 黑屏、诊断包正常）。
    std::atomic<bool>      milkdrop_render_ready_{ false };
    // 同上前提：GL 线程写、消息线程读（GetMilkdropError），由 milkdrop_state_mutex_ 保护。
    std::string            milkdrop_error_;

    // v2.3 GPU: projectM 渲染到独立 offscreen FBO → glBlitFramebuffer 搬运到
    //   各模块正确位置。关键：使用 openglRenderFrameFbo(fbo_id) 让 projectM
    //   渲染到独立 FBO（非 FBO 0），消除同一 FBO 上 blit 源/目重叠的未定义行为。
    //   分辨率控制：内部降采样渲染 → GL_LINEAR 上采样填满，产生模糊降功耗效果。
    GLuint milkdrop_render_fbo_   = 0;
    GLuint milkdrop_render_tex_   = 0;
    int    milkdrop_render_scale_ = 1;  // 1=全分辨率, 2=半分辨率, 4=1/4分辨率
    // 自适应降采样（GL 线程独占读写）。实测单帧耗时持续超预算就降一档，
    //   长期富余再升回来；带滞回 + 切换后冷却，避免来回抖。
    int    milkdrop_quality_level_     = 0;   ///< 画质阶梯档位（0=最清晰，见 cpp 内表）
    int    milkdrop_auto_render_scale_ = 1;   ///< 当前档位对应的 FBO 降采样（1 / 2 / 4）
    int    milkdrop_export_quality_level_ = -1;///< 导出会话自己的档位（-1=未初始化，按 live 档位起步）
    double milkdrop_export_ms_ema_     = 0.0; ///< 导出帧耗时指数平滑（ms）
    int    milkdrop_export_grace_      = 0;
    int    milkdrop_export_slow_       = 0;
    int    milkdrop_export_fast_       = 0;
    double milkdrop_render_ms_ema_     = 0.0; ///< projectM 单帧耗时指数平滑（ms）
    int    milkdrop_scale_grace_       = 0;   ///< 切档后跳过的采样帧数（网格/FBO 重建会尖峰）
    int    milkdrop_slow_frames_       = 0;   ///< 连续超预算帧数
    int    milkdrop_fast_frames_       = 0;   ///< 连续富余帧数
    int    milkdrop_last_fbo_w_   = 0;
    int    milkdrop_last_fbo_h_   = 0;
    double milkdrop_last_render_sec_ = 0.0;  // 上次 projectM 渲染时刻（60fps 节流）
    double milkdrop_next_render_sec_ = 0.0;  // Win 性能优化：下一次 projectM 渲染的到期时刻（相位累加节流）

    // Win 性能优化：projectM 渲染 + 染色后处理的锁外预渲染（JUCE 补丁 renderOpenGLPreLock，
    //   仅 Windows 调用）。全部只在 GL 线程读写。
    unsigned int milkdrop_pre_blit_fbo_ = 0;    ///< 预渲染产出的 blit 源 FBO
    bool         milkdrop_pre_done_     = false;///< 本帧是否已在锁外渲染过
    int          milkdrop_pre_w_ = 0, milkdrop_pre_h_ = 0;  ///< 预渲染使用的 FBO 尺寸（上一帧持锁阶段测得）
    double       milkdrop_pre_ms_       = 0.0;  ///< 预渲染耗时（仅诊断开启时累计，计入帧统计）

    // 整体染色后处理（master output colors）：projectM 渲染到 milkdrop_render_fbo_ 后，
    // 若染色增益非 (1,1,1)，先经着色器采样到 milkdrop_post_fbo_，再 blit 到各模块。
    std::unique_ptr<MilkdropTintPass> milkdrop_tint_pass_;
    GLuint milkdrop_post_fbo_ = 0;   ///< 染色后处理输出 FBO
    GLuint milkdrop_post_tex_ = 0;   ///< 染色后处理输出纹理
    int    milkdrop_post_w_   = 0;   ///< 当前 post FBO 宽度
    int    milkdrop_post_h_   = 0;   ///< 当前 post FBO 高度
    // v2.9.9：后处理与 projectM 同节流（projectM 被 60fps 节流跳过时，render FBO
    //   内容与上一帧逐像素相同，后处理结果也相同 → 直接复用 post FBO）。
    bool     milkdrop_post_valid_ = false;   ///< post FBO 内容是否与当前 render FBO 匹配
    uint32_t milkdrop_tint_applied_version_ = 0xFFFFFFFFu;  ///< 上次后处理对应的视觉状态版本
    // 视觉状态版本号：UI 每次 SetMilkdropVisualState 自增，GL 线程据此判断
    //   "状态变了必须立即重算"，不依赖逐字段比较。
    std::atomic<uint32_t> milkdrop_visual_version_ { 0 };

    // 全局视觉状态（UI 线程写，GL 线程读，mutex 保护）
    mutable std::mutex milkdrop_visual_mutex_;
    MilkdropVisualState milkdrop_visual_state_;

    // 简单波形样式覆盖（UI 线程写，GL 线程读，mutex 保护）
    mutable std::mutex milkdrop_wave_mutex_;
    MilkdropWaveState milkdrop_wave_state_;

    // 浮动窗口共享帧：renderOpenGL 抓取离线 FBO 内容 → 浮动 Milkdrop 读取
    juce::Image       milkdrop_shared_frame_;
    std::mutex        milkdrop_shared_frame_mutex_;
    std::atomic<bool> milkdrop_shared_repaint_pending_ { false };
    int               floating_milkdrop_count_ = 0;  // 浮动 Milkdrop 窗口计数
    std::unique_ptr<uint8_t[]> milkdrop_capture_buf_;      // 预分配 glReadPixels 缓冲区
    int                        milkdrop_capture_buf_size_ = 0;

    // 预设
    //   ⚠ 跨线程：milkdrop_preset_paths_ 由 GL 线程重扫，消息线程会读它
    //     （预设名 / 总数 / 收藏按钮），无保护时可能读到"清空到一半"的 StringArray。
    //     统一用 milkdrop_state_mutex_ 保护，只通过 MilkdropPresetCount /
    //     MilkdropPresetPathAt 访问（锁内只做拷贝，绝不在锁里调 projectM 或读磁盘）。
    //   milkdrop_current_preset_ 本身只在 GL 线程读写；给 UI 的镜像是
    //     milkdrop_current_preset_ui_（原子）。
    mutable std::mutex     milkdrop_state_mutex_;
    juce::StringArray      milkdrop_preset_paths_;
    std::vector<uint32_t>  milkdrop_preset_tags_;
    std::atomic<uint32_t>  milkdrop_filter_mask_{ y2k::milkdrop::kDefaultExclusions };
    uint32_t milkdrop_loaded_risks_ = 0u; // GL thread only
    std::atomic<bool> milkdrop_recheck_filter_ { false };
    std::atomic<bool>      milkdrop_filter_match_all_{ true };
    bool                   milkdrop_scanned_use_like_ = false;
    juce::String           milkdrop_loaded_preset_path_;
    bool                   milkdrop_loaded_like_ = false; // GL thread, library of the loaded path
    int                    milkdrop_current_preset_ = -1;
    std::atomic<int>       milkdrop_current_preset_ui_{ -1 };

    // 异步预设扫描 + 按需 projectM 懒初始化（消除启动首帧 ~80-155ms GL 线程阻塞）
    std::atomic<bool>      milkdrop_gl_context_ready_{ false };
    std::atomic<bool>      milkdrop_has_module_in_editor_{ false };
    std::atomic<bool>      milkdrop_presets_ready_{ false };
    std::atomic<bool>      milkdrop_needs_reconcile_{ false };
    std::atomic<bool>      milkdrop_scan_shutdown_{ false };
    std::atomic<bool>      milkdrop_scan_cancel_{ false };
    std::atomic<uint64_t>  milkdrop_scan_generation_{ 0 };
    // 仅由 startMilkdropPresetScanAsync / stopMilkdropPresetScanThread 持有（worker 线程绝不获取），
    // 因此持锁 join() 绝不会死锁，且彻底消除跨线程并发 assign joinable std::thread 的竞态。
    std::mutex             milkdrop_scan_lifecycle_mutex_;
    std::thread            milkdrop_scan_thread_;
    std::atomic<bool>      milkdrop_scan_in_flight_{ false };
    bool                   milkdrop_scan_target_like_ = false;
    // GL 线程私有：首帧快速路径下暂存的启动保存预设索引（仅在扫描期间无用户切换操作时兜底恢复）
    int                    milkdrop_startup_jump_fallback_ = -1;

    bool         hasEmbeddedMilkdropModule() const;
    struct MilkdropAsyncExportSlot
    {
        std::mutex            mtx;
        std::atomic<int>      state       { 0 }; // 0=idle, 1=pending, 2=ready, 3=failed
        std::atomic<uint64_t> activeReqId { 0 };
        uint64_t              reqId       { 0 };
        std::vector<float>    reqPcm;
        int                   reqNumFrames { 0 };
        int                   reqWidth    { 0 };
        int                   reqHeight   { 0 };
        int                   reqFps      { 60 };
        std::vector<uint8_t>  rgbaPixels;
        int                   width       { 0 };
        int                   height      { 0 };
    };
    bool         submitMilkdropExportFrameAsync (const float* pcmInterleaved, int numFrames, int width, int height, int exportFps);
    int          pollMilkdropExportFrameAsync (juce::Image& outImage);
    void         cancelMilkdropExportFrameAsync();
    void         processPendingMilkdropExportOnGl();
    void         beginMilkdropExportSession();
    void         endMilkdropExportSession();
    void         notifyMilkdropExportStateChanged();
public:
    bool         isMilkdropExportBusy() const noexcept { return milkdrop_export_active_.load (std::memory_order_acquire); }
    static bool  computeMilkdropExportRenderSizeForTest (bool hasFboApi, int reqW, int reqH, int physW, int physH, int& outW, int& outH) noexcept;
    bool         isFloatingModuleGlAttachedForTest (const ModulePanel* panel) const noexcept;
    bool         isFloatingModuleSwapChainFreeForTest (const ModulePanel* panel) const noexcept;
    juce::int64  getFloatingModuleGlFrameCountForTest (const ModulePanel* panel) const noexcept;
    juce::DocumentWindow* getFloatingWindowForModuleForTest (const ModulePanel* panel) const noexcept;
private:
    std::shared_ptr<MilkdropAsyncExportSlot> milkdrop_export_slot_ { std::make_shared<MilkdropAsyncExportSlot>() };
    std::atomic<bool>      milkdrop_export_active_{ false };
    unsigned int           milkdrop_export_fbo_      = 0;
    unsigned int           milkdrop_export_tex_      = 0;
    int                    milkdrop_export_w_        = 0;
    int                    milkdrop_export_h_        = 0;
    unsigned int           milkdrop_export_post_fbo_ = 0;
    unsigned int           milkdrop_export_post_tex_ = 0;
    int                    milkdrop_export_post_w_   = 0;
    int                    milkdrop_export_post_h_   = 0;
    int                    milkdrop_export_fps_      = 0;
    bool                   milkdrop_export_preset_locked_ = false;
    unsigned int           milkdrop_export_last_blit_fbo_ = 0;
    // Item 2: Non-intrusive one-shot live MilkDrop snapshot for ExportVideoDialog idle WYSIWYG preview
    // (reads from live blit_source_fbo without locking or freezing live MilkDrop!)
    std::atomic<bool>      milkdrop_preview_capture_pending_   { false };
    std::atomic<bool>      milkdrop_preview_capture_in_flight_ { false };
    mutable std::mutex     milkdrop_preview_snapshot_mutex_;
    juce::Image            milkdrop_live_preview_snapshot_;
    juce::Image            getCachedLiveMilkdropSnapshot();
    void                   requestLiveMilkdropPreviewSnapshot();
    void         startMilkdropPresetScanAsync (bool useLike, bool forceRestart = false);
    void         stopMilkdropPresetScanThread();
    void         initMilkdropEditorResources();
    juce::String findFastInitialMilkdropPresetPath (bool useLike, int preferredIndex) const;
    bool         loadMilkdropPresetPathInternal (const juce::String& path, int displayIdx, int displayTotal);

    // 预设表的加锁访问（禁止在持锁期间调用 projectM / 做磁盘 IO）
    int          MilkdropPresetCount() const;
    juce::String MilkdropPresetPathAt (int index) const;
    void         SetMilkdropError (const std::string& e);

    // ---- 黑帧自愈（把"必须重建模块才恢复"变成"最多几秒自动恢复"）----
    //   触发条件（全部满足才动手，避免误伤"本来就很暗的预设"）：
    //     · projectM 已就绪且有有效预设；· 收到过真实 PCM（排除纯静音黑屏）；
    //     · blit 源 FBO 连续多次采样**全黑**（maxLuma == 0，不是"很暗"）；
    //   恢复阶梯：① 作废 post FBO（重跑染色 pass）→ ② 重载当前预设 → ③ 重建离屏 FBO。
    //   全部只在 GL 线程执行，最多每 6s 尝试一级。
    int    milkdrop_blackStreak_      = 0;      ///< 连续"全黑"采样次数
    int    milkdrop_selfHealStage_    = 0;      ///< 已用到的恢复级别（0=尚未恢复）
    int    milkdrop_selfHealCount_    = 0;      ///< 累计自愈次数（诊断）
    double milkdrop_lastHealMs_       = 0.0;    ///< 上次自愈时刻（限流用）
    double milkdrop_lastLumaProbeMs_  = 0.0;    ///< 上次亮度采样时刻（限流用）
    double milkdrop_last_init_fail_ms_ = 0.0;   ///< 多实例/缺失库初始化失败退避时间戳（防 120Hz 刷屏）
    std::atomic<int>       milkdrop_requested_preset_delta_{ 0 };
    std::atomic<bool>      milkdrop_requested_preset_random_{ false };
    std::atomic<int>       milkdrop_requested_preset_jump_{ -1 };
    std::atomic<bool>      milkdrop_has_requested_filename_{ false };
    juce::String           milkdrop_requested_preset_filename_;
    std::atomic<int64_t>   milkdrop_last_preset_switch_ms_{ 0 };
    // 收藏库（like library）：当前是否浏览收藏库（全局共享，仅一个 Milkdrop 模块）。
    // UI 线程写、GL 线程读（RescanMilkdropPresetPaths），用 atomic 消除数据竞争；
    // 切换请求经独立原子标志异步消费。
    std::atomic<bool>      milkdrop_use_like_library_{ false };
    std::atomic<bool>      milkdrop_requested_library_toggle_{ false };
    // 双向索引记忆：切换库时记录各自库的当前预设索引（-1 = 未记录，用 0 兜底）。
    // 仅在 GL 线程消费切换请求时读写，无跨线程竞争。
    int                    milkdrop_builtin_preset_index_ = -1;
    int                    milkdrop_like_preset_index_ = -1;
    // 取消收藏触发的重扫请求（renderOpenGL 消费）。
    std::atomic<bool>      milkdrop_requested_rescan_{ false };
    // 宿主自动化修改 md_wave_* 参数触发的当前预设 wave 文本重载请求（GL 线程锁外消费）。
    std::atomic<bool>      milkdrop_requested_wave_reload_{ false };
    // 脱离态（floating）期间置 true，阻止 Editor::newOpenGLContextCreated 异步
    // 创建 Editor projectM handle。Windows 下 libprojectM/GLEW 依赖进程全局指针表，
    // 若 Editor handle 与 GLView 的本地 handle 同时存在会互相干扰（表现为预设
    // shader 编译失败回退 Idle）。挂起期间跳过创建，dock 回来时再恢复。
    std::atomic<bool>      milkdrop_renderer_suspended_{ false };
    void LoadMilkdropPresetInternal();
    // 消费所有 Milkdrop 预设/库切换请求（GL 线程调用，无 MessageManager::Lock 依赖，可在 renderOpenGLPreLock 锁外执行）
    bool processPendingMilkdropPresetRequests();
    // 黑帧自愈（GL 线程，renderMilkdropFrameCore 尾部调用）。
    //   返回 true = 本帧应改用 projectM 原始 render FBO（染色后处理已作废）。
    bool milkdropTickBlackFrameSelfHeal (unsigned int blitSourceFbo, int fboW, int fboH);
    static juce::File FindMilkdropAssetsDir(const juce::String& subdir);
    // 重扫预设目录（根据 milkdrop_use_like_library_ 选择内置库或收藏库）。
    // 必须在 GL 线程调用（或 projectM handle 尚未创建的初始化阶段）。
    void RescanMilkdropPresetPaths();
    // PCM 缓冲（UI 线程写，GL 线程读）
    std::mutex             milkdrop_pcm_mutex_;
    std::vector<float>     milkdrop_pending_pcm_;
    unsigned int           milkdrop_pending_frames_ = 0;
    std::vector<float>     milkdrop_last_real_pcm_;
    unsigned int           milkdrop_last_real_frames_ = 0;
    bool                   milkdrop_has_ever_received_pcm_ = false;

    // Standalone 顶层窗口级撤回快捷键监听：删掉模块后焦点可能退回 Y2KMainWindow，
    //   挂在顶层窗口上可确保 Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y 始终可达（TextEditor 聚焦时自动让行）。
    class TopLevelUndoKeyListener : public juce::KeyListener
    {
    public:
        explicit TopLevelUndoKeyListener (Y2KmeterAudioProcessorEditor& e) : editor_ (e) {}
        bool keyPressed (const juce::KeyPress& key, juce::Component* originatingComponent) override;
    private:
        Y2KmeterAudioProcessorEditor& editor_;
    };
    TopLevelUndoKeyListener topLevelUndoKeyListener_ { *this };
    juce::Component::SafePointer<juce::Component> topLevelUndoKeyHost_;
    void syncTopLevelUndoKeyListener();

    // ---- Steam Workshop 窗口、应用前快照与 GL 单帧截图回读 ----
    std::unique_ptr<y2k::workshop_ui::WorkshopBrowserWindow> workshopWindow_;
    void queuePresetBackdropNotice (PinkXP::BackdropMode mode);
    std::unique_ptr<y2k::ClickThroughNoticeDialog> presetBackdropNotice_;
    uint64_t workshopApplyGeneration_ = 0; // Last user selection wins across downloads, edits and undo.
    std::unique_ptr<y2k::ui::ShortCodeInputDialog>           shortCodeInputDialog_;
    y2k::preset::WorkspaceUndoSnapshot                       workshopPreApplySnapshot_;
    std::unique_ptr<y2k::obs::ObsGuideDialog>                obsGuideDialog_;
    std::unique_ptr<y2k::sharecard::ShareCardDialog>         shareCardDialog_;
    juce::StringArray                                        dismissedShortCodeDigests_;
    std::unique_ptr<y2k::video_export::ExportVideoDialog>    exportVideoDialog_;
    std::unique_ptr<juce::Component>                         videoExportBusyShield_;
    bool                                                     exportClickThroughSuspended_       = false;
    bool                                                     exportSuspendedFromBackdrop_       = false;
    bool                                                     exportSuspendedRawHwndTransparent_ = false;
    bool                                                     exportSuspendedRawHwndWasLayered_  = false;
    void                                                     setVideoExportBusyLockVisual (bool locked);
public:
    bool isVideoExportBusyLockedForTest() const noexcept
    {
        return videoExportBusyShield_ != nullptr && videoExportBusyShield_->isVisible();
    }
    bool isExportClickThroughSuspendedForTest() const noexcept
    {
        return exportClickThroughSuspended_;
    }
    void setVideoExportBusySessionForTest (bool active)
    {
        if (active) beginMilkdropExportSession();
        else        endMilkdropExportSession();
    }
private:
    juce::String                                             activePresetDisplayName_ { "Default Workspace" };
    juce::String                                             activeVerticalPresetSlug_;
    y2k::preset::WorkspaceUndoSnapshot                       prePresetUserSnapshot_;
    int                                                      prePresetActivePresetId_ = -1;
    juce::String                                             prePresetDisplayName_;
    juce::String                                             prePresetVerticalSlug_;
    juce::String                                             workshopPreApplyVerticalSlug_;
    bool                                                     inPresetBrowseChain_     = false;
    int                                                      activeLayoutPresetId_    = -1;
    bool                                                     initialLayoutLoadActive_ = false;
public:
    void         setActiveWorkshopItemId (const juce::String& id);
    juce::String getActiveWorkshopItemId() const;
    void         capturePrePresetSnapshotBeforeSwitch();
    bool         hasPrePresetLayoutSnapshot() const noexcept { return prePresetUserSnapshot_.valid; }
    bool         restorePrePresetLayout();
    int          getActiveLayoutPresetId() const noexcept { return activeLayoutPresetId_; }
    juce::String getActiveLayoutPresetSlug() const noexcept { return activeVerticalPresetSlug_; }
    bool         hotLoadLocalArchiveFile (const juce::File& src, juce::String& outError);
    bool         exportLocalSettingsFileFromEditor (const juce::File& dest, juce::String& outError);
    void         flushLayoutAndFloatingStatesToProcessor();
    bool         isFloatingModuleAlwaysOnTop (const ModulePanel* panel) const noexcept;
    void         setFloatingModuleAlwaysOnTop (ModulePanel* panel, bool shouldBeOnTop);
    juce::Rectangle<int> getLockButtonBoundsForTest() const { return getLockButtonBounds(); }
private:
    std::atomic<bool>                                        workshopCapturePending_ { false };
    std::atomic<uint64_t>                                    workshopCaptureGen_     { 0 };
    std::mutex                                               workshopCaptureMutex_;
    std::function<void (juce::Image)>                        workshopCaptureCallback_;
    std::atomic<bool>                                        shareCardCapturePending_ { false };
    std::atomic<uint64_t>                                    shareCardCaptureGen_     { 0 };
    std::mutex                                               shareCardCaptureMutex_;
    std::function<void (juce::Image)>                        shareCardCaptureCallback_;
    juce::Rectangle<int>                                     shareCardCaptureCropLogical_;
    juce::Point<int>                                         shareCardCaptureEditorSize_;
    y2k::preset::ThemeSnippet                                captureCurrentThemeSnippet() const;
    void                                                     applyThemeSnippet (const y2k::preset::ThemeSnippet& theme);
    void                                                     capturePreApplySnapshotIfEmpty();

    // 布局预设切换等改变主窗口尺寸的撤回事务：一并捕获与还原窗口几何/全屏/约束（及可选的浮窗快照）
    juce::ValueTree captureHostWindowState (bool includeFloatingAndModes = false);
    void            restoreHostWindowState (const juce::ValueTree& state);
    void            applyRestoredHostWindowGeometry (const juce::ValueTree& state);
   #if JUCE_MAC
    uint64_t        hostWindowRestoreGen_ = 0;
    bool            macFsRestoreHoldActive_ = false;
    static void     continueRestoreHostWindowStateAfterFullScreen (
                        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self,
                        juce::ValueTree state,
                        bool wantFs,
                        uint64_t gen,
                        int triesLeft);
    // macOS 原生全屏（独立 Space）下应用"非全屏"工坊预设：先退出全屏，动画结束后再继续应用。
    static void     continueWorkshopPresetApplyAfterFullScreenExit (
                        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self,
                        y2k::preset::PresetPackage pkg,
                        y2k::preset::ApplyOptions opts,
                        uint64_t gen,
                        int triesLeft);
   #endif

    // ---- Steam Workshop 浏览器与热应用 ----
    juce::String getBuiltInMilkdropPresetFileNameIfApplicable() const;
    void closeAllFloatingWindowsForLayoutSwap (bool preserveVirtuPet = true);
    void ensureMainWindowVisibleForWorkshop();
    juce::Rectangle<int> getWorkshopLogicalWorkArea();
    void applyWorkshopWindowModes (bool wantStick, int stickEdgeInt, int stickThickness,
                                   bool wantChromeHidden, int refCanvasW, int refCanvasH);
    void applyWorkshopAdaptiveWindowGeometry (const y2k::preset::AdaptiveWindowPlan& plan,
                                              bool wantChromeHidden);
public:
    y2k::preset::PresetPackage captureCurrentWorkshopPreset (y2k::preset::PresetKind kind,
                                                             const juce::String& title,
                                                             bool includeStickers);
    bool applyWorkshopPresetPackage (const y2k::preset::PresetPackage& pkg,
                                     juce::String& outError,
                                     y2k::preset::ApplyOptions opts = {});
    bool applyDecodedDeskShortCode (const y2k::preset::DecodedShortCode& decoded,
                                    juce::String* outError = nullptr);
    bool applyCloudWorkshopPointer (bool isSteamSource, uint64_t itemId, juce::String* outError = nullptr);
    bool revertWorkshopPreApplySnapshot();

private:
    void requestWorkshopWorkspacePreview (std::function<void (juce::Image)> onCaptured);

    // P01：仅插件模式（VST3/AU）在打开 Editor 时按 UTC 日最多触发 1 次的安全遥测会话，
    //   在 ~Y2KmeterAudioProcessorEditor() 中立即取消并安全 join，杜绝 FreeLibrary 死锁。
    std::unique_ptr<y2k::network::PluginTelemetrySession> pluginTelemetrySession_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Y2KmeterAudioProcessorEditor)
};
