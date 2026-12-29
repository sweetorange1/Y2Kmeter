// ==========================================================
// Y2KTrayController.h
//   Standalone 专属系统托盘控制器（头文件实现，不污染 VST3/AU）。
//
//   职责：
//     1) 封装 juce::SystemTrayIconComponent，提供跨平台（Win/macOS/Linux）
//        常驻托盘图标（Windows 优先从 EXE 资源 ID 1 加载多分辨率 icon.ico
//        精确匹配系统托盘 DPI 尺寸，失败回退 Y2KmeterAssets::logo_png 渐进缩图；
//        macOS 同步提供 2x Retina 菜单栏单色模板图标）。
//     2) 左键单击 / 双击：切换主窗口「隐藏到托盘 / 从托盘恢复」
//        （对 Windows 双击触发的 LBUTTONDOWN→LBUTTONDBLCLK 做了防抖，
//        避免双击时「刚恢复立刻又藏回去」）。
//     3) 右键菜单：使用 PinkXPLookAndFeel 风格 + y2k::tr 实时多语言翻译：
//          · Show Main Window / Hide to Tray（与当前主窗口状态同步）
//          · Launch Winamp / Close Winamp（单按钮随 Winamp 运行态切换；启动时在当前屏幕居中弹出）
//          · Steam Workshop（仅 Steam 版显示，快捷打开创意工坊界面）
//          · Always on Top（勾选态与主窗口置顶状态同步）
//          · ───
//          · Minimize to Tray（勾选态，持久化为 ui.minimizeToTray，默认 false）
//          · Close to Tray（勾选态，Windows 持久化为 ui.closeToTray 默认 true；
//                           macOS 持久化为 ui.macCloseToTray 默认 false）
//          · ───
//          · Quit Y2Kmeter（绕过 Close to Tray 执行真实退出）
//     4) 首次隐藏到托盘的一次性系统气泡提示（showInfoBubble）。
//
//   注意：
//     · 必须在 Y2KStandaloneApp::shutdown() 最先销毁本对象（早于 mainWindow /
//       pluginHolder），确保进程退出后系统托盘零残留幽灵图标。
//     · 整个托盘管线仅针对主窗口，绝不干预任何脱离态浮动模块（floatingWindows_）。
// ==========================================================

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <Y2KmeterAssets.h>
#include "AutostartHelper.h"
#include "MacAppLifecycle.h"
#include "PowerThrottleController.h"
#include "StandaloneClosePolicy.h"
#include "../ui/PinkXPStyle.h"
#include "../ui/BackdropMenuWidgets.h"
#include "../ui/WinWicImageLoader.h"
#include "../i18n/Localisation.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k
{

class Y2KTrayController final : public juce::SystemTrayIconComponent
{
public:
    enum class CloseButtonAction
    {
        ask = 0,
        minimizeToTray = 1,
        quit = 2
    };

    struct Callbacks
    {
        std::function<bool()>                                isMainWindowHidden;
        std::function<bool()>                                isAlwaysOnTop;
        std::function<bool()>                                isMinimizeToTrayEnabled;
        std::function<bool()>                                isAutostartEnabled;
        std::function<y2k::standalone::AutostartLaunchMode()> getAutostartLaunchMode;
        std::function<bool()>                                isSteamBuild;
        std::function<y2k::standalone::SteamAutostartMode()>  getSteamAutostartMode;
        std::function<bool()>                                isAutoPowerSaveEnabled;
        std::function<bool()>                                isWindowSizeLocked;
        std::function<CloseButtonAction()>                   getCloseButtonAction;
        std::function<y2k::standalone::CloseWithPetPref()>   getCloseWithPetPref;
        std::function<PinkXP::BackdropMode()>                getBackdropMode;
        std::function<bool()>                                isWinampActive;
        std::function<bool()>                                isVirtuPetActive;
        std::function<bool()>                                virtuPetNeedsRestore;
        std::function<bool()>                                isVirtuPetClickThrough;
        std::function<bool()>                                hasFloatingWindows;
        std::function<bool()>                                isPureMeterHidden;
        std::function<bool()>                                isWallpaperModeActive;

        std::function<void()>                                        onShowMainWindow;
        std::function<void()>                                        onExitPureMeterMode;
        std::function<void()>                                        onRestoreInterface;
        std::function<void(bool)>                                    onSetWallpaperMode;
        std::function<void()>                                        onOpenWallpaperConsole;
        std::function<void()>                                        onToggleVisibility;
        std::function<void()>                                        onBringToFront;
        std::function<void()>                                        onLaunchWinamp;
        std::function<void()>                                        onCloseWinamp;
        std::function<void()>                                        onRecallVirtuPet;
        std::function<void()>                                        onMinimiseVirtuPet;
        std::function<void()>                                        onShowVirtuPetFromTray;
        std::function<void()>                                        onOpenWorkshop;
        std::function<void()>                                        onOpenOnboardingWizard;
        std::function<void()>                                        onToggleWindowSizeLocked;
        std::function<void()>                                        onOpenObsGuide;
        std::function<void()>                                        onOpenShareCard;
        std::function<void()>                                        onOpenExportVideo;
        std::function<void()>                                        onToggleAlwaysOnTop;
        std::function<void(PinkXP::BackdropMode)>                    onSelectBackdropMode;
        std::function<void(float)>                                   onOpacityChanged;
        std::function<void()>                                        onToggleMinimizeToTray;
        std::function<void()>                                        onToggleAutostart;
        std::function<void(y2k::standalone::AutostartLaunchMode)>    onSelectAutostartLaunchMode;
        std::function<void(y2k::standalone::SteamAutostartMode)>     onSelectSteamAutostartMode;
        std::function<void()>                                        onToggleAutoPowerSave;
        std::function<void(CloseButtonAction)>                       onSelectCloseButtonAction;
        std::function<void(y2k::standalone::CloseWithPetPref)>       onSelectCloseWithPetPref;
        std::function<void()>                                        onPreviewSteamReviewBanner;
        std::function<void()>                                        onQuitRequested;
    };

    static constexpr bool shouldShowReviewBannerTestItem (bool hasCallback,
                                                          bool shiftHeld,
                                                          bool isDebugOrDiagBuild) noexcept
    {
        return hasCallback && (shiftHeld || isDebugOrDiagBuild);
    }

    explicit Y2KTrayController (Callbacks callbacks)
        : callbacks_ (std::move (callbacks))
    {
       #if JUCE_WINDOWS
        // 与主窗口一致，避免托盘隐藏消息窗口意外触碰 Direct2D 工厂
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #endif

       #if JUCE_MAC
        // macOS SystemTrayIconComponent::setIconImage 忽略首参（仅用模板图标），
        // 跳过 3000×3000 logo_png 解码与多级缩图以消除无谓启动开销。
        const juce::Image colourIcon;
        const auto templateIcon = buildMacTemplateTrayIcon();
       #else
        // Windows/Linux SystemTrayIconComponent::setIconImage 忽略第 2 个模板图标参数，
        // 跳过构建以彻底杜绝冷启动触发无谓位图分配或 Direct2D 渲染器初始化。
        const auto colourIcon   = buildColourTrayIcon();
        const juce::Image templateIcon;
       #endif

        setIconImage (colourIcon, templateIcon);
        // setIconTooltip 必须在 setIconImage 创建原生 pimpl 之后调用
        lastAppliedTooltip_ = "Y2Kmeter";
        setIconTooltip (lastAppliedTooltip_);
       #if JUCE_MAC
        // JUCE 8.0.12 在 macOS 上将 setIconTooltip() 留空，补设原生 NSStatusBarButton tooltip
        y2k::maclifecycle::setStatusItemTooltip (getNativeHandle(), "Y2Kmeter");
       #endif
    }

    ~Y2KTrayController() override
    {
        if (menuOpen_)
        {
            menuOpen_ = false;
            juce::PopupMenu::dismissAllActiveMenus();
        }
        setLookAndFeel (nullptr);
    }

    // 首次隐藏到托盘时展示一次性气泡提示（由调用方持久化 ui.trayHintShown）
    void showFirstHideHint()
    {
        showInfoBubble (
            y2k::tr ("Y2Kmeter minimized to tray"),
            y2k::tr ("Y2Kmeter is still running in the system tray. Click the tray icon to restore, or right-click for options."));
    }

    // 首次因 Winamp 运行而关闭主窗留驻托盘时展示一次性气泡提示（持久化 ui.winampTrayHintShown）
    void showWinampKeepAliveHint()
    {
        showInfoBubble (
            y2k::tr ("Y2Kmeter kept in system tray"),
            y2k::tr ("Winamp stays open while the main window is hidden. Click the tray icon to show the main window, or right-click to quit all."));
    }

    // 首次因桌面小宠物运行而关闭主窗留驻托盘时展示一次性气泡提示
    void showVirtuPetKeepAliveHint()
    {
        showInfoBubble (
            y2k::tr ("Y2Kmeter kept in system tray"),
            y2k::tr ("VirtuPet stays on your desktop while the main window is hidden. Click the tray icon to show the main window, or right-click to quit all."));
    }

    // 首次进入动态桌面壁纸模式时展示一次性气泡提示（持久化 ui.wallpaperHintShown）
    void showFirstWallpaperModeHint()
    {
        showInfoBubble (
            y2k::tr ("Y2Kmeter switched to Wallpaper Mode"),
            y2k::tr ("Y2Kmeter is now embedded behind your desktop icons. Click the tray icon to restore the window, or right-click for options."));
    }

    // 根据穿底态 / 壁纸态 / 窗口锁尺寸 / 托盘隐藏态 / Winamp / 桌宠 / 智能节能态动态更新托盘图标悬停提示
    void updateStatusTooltip (bool clickThroughActive,
                              bool mainWindowHidden,
                              bool winampActive,
                              y2k::standalone::PowerThrottleMode powerMode = y2k::standalone::PowerThrottleMode::normal,
                              bool windowSizeLocked = false,
                              bool virtuPetVisible = false,
                              bool virtuPetHiddenInTray = false,
                              bool wallpaperModeActive = false)
    {
        juce::String tip ("Y2Kmeter");
        if (wallpaperModeActive && ! mainWindowHidden)
        {
            tip = (powerMode == y2k::standalone::PowerThrottleMode::frozen)
                      ? y2k::tr ("Y2Kmeter (Wallpaper Paused for Fullscreen)")
                      : y2k::tr ("Y2Kmeter (Wallpaper Mode - Click to restore window)");
        }
        else if (clickThroughActive && ! mainWindowHidden)
            tip = y2k::tr ("Y2Kmeter (Click-Through - Ctrl+P to exit)");
        else if (windowSizeLocked && ! mainWindowHidden)
            tip = y2k::tr ("Y2Kmeter (Window Size Locked)");
        else if (mainWindowHidden && winampActive)
            tip = y2k::tr ("Y2Kmeter - Winamp running (Click to show main window)");
        else if (mainWindowHidden && virtuPetVisible)
            tip = y2k::tr ("Y2Kmeter - VirtuPet active (Click to show main window)");
        else if (mainWindowHidden && virtuPetHiddenInTray)
            tip = y2k::tr ("Y2Kmeter - Main & VirtuPet in tray (Click to show)");
        else if (mainWindowHidden)
            tip = y2k::tr ("Y2Kmeter - Click to show main window");
        else if (powerMode == y2k::standalone::PowerThrottleMode::frozen)
            tip = y2k::tr ("Y2Kmeter (Paused for Fullscreen)");
        else if (powerMode == y2k::standalone::PowerThrottleMode::silenceEco)
            tip = y2k::tr ("Y2Kmeter (Eco 15fps)");

        if (tip == lastAppliedTooltip_)
            return;
        lastAppliedTooltip_ = tip;

        setIconTooltip (tip);
       #if JUCE_MAC
        y2k::maclifecycle::setStatusItemTooltip (getNativeHandle(), tip.toRawUTF8());
       #endif
    }

    // 兼容旧接口：根据是否处于透明穿底模式动态更新托盘图标悬停提示
    void updateClickThroughTooltip (bool clickThroughActive)
    {
        updateStatusTooltip (clickThroughActive, false, false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            const bool shiftHeld = e.mods.isShiftDown()
                                || juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown();
            showContextMenu (shiftHeld);
            return;
        }

        if (e.mods.isLeftButtonDown())
        {
            const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
            const bool wallpaperNow  = callbacks_.isWallpaperModeActive ? callbacks_.isWallpaperModeActive() : false;
            if (wallpaperNow && callbacks_.onSetWallpaperMode)
            {
                lastLeftClickMs_       = nowMs;
                lastLeftActionWasShow_ = true;
                auto fn = callbacks_.onSetWallpaperMode;
                juce::MessageManager::callAsync ([fn]() { fn (false); });
                return;
            }

            const bool hiddenBefore  = callbacks_.isMainWindowHidden ? callbacks_.isMainWindowHidden() : false;
            lastLeftClickMs_         = nowMs;
            lastLeftActionWasShow_   = hiddenBefore;

            if (hiddenBefore && callbacks_.onShowMainWindow)
                callbacks_.onShowMainWindow();
            else if (callbacks_.onToggleVisibility)
                callbacks_.onToggleVisibility();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        // Windows 双击托盘图标会先发 WM_LBUTTONDOWN（已在 mouseDown 切换过一次），
        // 紧接着再发 WM_LBUTTONDBLCLK。短时间内收到双击时绝不能把刚恢复的窗口又藏回去，
        // 仅确保恢复的窗口保持置前；若是独立的双击消息（间隔 >= 600ms），正常切换/恢复。
        const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
        const bool withinDblClickWindow = (lastLeftClickMs_ != 0)
                                          && ((nowMs - lastLeftClickMs_) < 600u);
        if (withinDblClickWindow)
        {
            if (lastLeftActionWasShow_)
            {
                if (callbacks_.onShowMainWindow)
                    callbacks_.onShowMainWindow();
                else if (callbacks_.onBringToFront)
                    callbacks_.onBringToFront();
            }
            return;
        }

        const bool wallpaperNow = callbacks_.isWallpaperModeActive ? callbacks_.isWallpaperModeActive() : false;
        if (wallpaperNow && callbacks_.onSetWallpaperMode)
        {
            lastLeftClickMs_       = nowMs;
            lastLeftActionWasShow_ = true;
            auto fn = callbacks_.onSetWallpaperMode;
            juce::MessageManager::callAsync ([fn]() { fn (false); });
            return;
        }

        const bool hiddenBefore = callbacks_.isMainWindowHidden ? callbacks_.isMainWindowHidden() : false;
        lastLeftClickMs_        = nowMs;
        lastLeftActionWasShow_  = hiddenBefore;

        if (hiddenBefore && callbacks_.onShowMainWindow)
            callbacks_.onShowMainWindow();
        else if (callbacks_.onToggleVisibility)
            callbacks_.onToggleVisibility();
    }

private:
    enum MenuItemId
    {
        kMenuToggleVisibility        = 1,
        kMenuAlwaysOnTop             = 2,
        kMenuMinimizeToTray          = 3,
        kMenuQuit                    = 5,
        kMenuExitClickThrough        = 6,
        kMenuShowMainWindow          = 7,
        kMenuLaunchWinamp            = 8,
        kMenuCloseWinamp             = 9,
        kMenuOpenWorkshop            = 10,
        kMenuOpenOnboardingWizard    = 11,
        kMenuToggleAutostart         = 12,
        kMenuToggleAutoPowerSave     = 14,
        kMenuToggleWindowSizeLocked  = 16,
        kMenuOpenObsGuide            = 17,
        kMenuPreviewReviewBanner     = 18,
        kMenuOpenShareCard           = 19,
        kMenuOpenExportVideo         = 20,
        kMenuRecallVirtuPet          = 21,
        kMenuExitPureMeterMode       = 22,
        kMenuShowVirtuPet            = 23,
        kMenuMinimiseVirtuPet      = 24,
        kMenuExitWallpaperMode       = 25,
        kMenuEnterWallpaperMode      = 26,
        kMenuOpenWallpaperConsole    = 27,
        kMenuBackdropNormal          = 100,
        kMenuBackdropGreenScreen     = 101,
        kMenuBackdropTransparent     = 102,
        kMenuBackdropClickThrough    = 103,
        kMenuBackdropOpacitySlider   = 199,
        kMenuCloseActionAsk          = 200,
        kMenuCloseActionTray         = 201,
        kMenuCloseActionQuit         = 202,
        kMenuCloseWithPetAsk         = 205,
        kMenuCloseWithPetKeep        = 206,
        kMenuCloseWithPetStashBoth   = 207,
        kMenuCloseWithPetQuitAll     = 208,
        kMenuAutostartModeDesktop    = 210,
        kMenuAutostartModeTray       = 211,
        kMenuSteamAutostartResident  = 220,
        kMenuSteamAutostartClient    = 221
    };

    void showContextMenu (bool shiftHeld = false)
    {
        const bool isHidden       = callbacks_.isMainWindowHidden      ? callbacks_.isMainWindowHidden()      : false;
        const bool alwaysOnTop    = callbacks_.isAlwaysOnTop           ? callbacks_.isAlwaysOnTop()           : true;
        const bool minimizeToTray = callbacks_.isMinimizeToTrayEnabled ? callbacks_.isMinimizeToTrayEnabled() : false;
        const bool hasAutostart   = (bool) callbacks_.onToggleAutostart;
        const bool autostartOn    = callbacks_.isAutostartEnabled      ? callbacks_.isAutostartEnabled()      : false;
        const auto launchMode     = callbacks_.getAutostartLaunchMode  ? callbacks_.getAutostartLaunchMode()
                                                                       : y2k::standalone::AutostartLaunchMode::desktop;
        const bool steamBuild     = callbacks_.isSteamBuild            ? callbacks_.isSteamBuild()            : false;
        const auto steamMode      = callbacks_.getSteamAutostartMode   ? callbacks_.getSteamAutostartMode()
                                                                       : y2k::standalone::SteamAutostartMode::resident;
        const bool hasAutoPower   = (bool) callbacks_.onToggleAutoPowerSave;
        const bool autoPowerOn    = callbacks_.isAutoPowerSaveEnabled  ? callbacks_.isAutoPowerSaveEnabled()  : true;
        const auto closeAction    = callbacks_.getCloseButtonAction    ? callbacks_.getCloseButtonAction()    : CloseButtonAction::ask;
        const auto closeWithPet   = callbacks_.getCloseWithPetPref     ? callbacks_.getCloseWithPetPref()     : y2k::standalone::CloseWithPetPref::ask;
        const bool hasClosePetPref = (bool) callbacks_.onSelectCloseWithPetPref;
        const auto curBackdrop    = callbacks_.getBackdropMode         ? callbacks_.getBackdropMode()         : PinkXP::getBackdropMode();
        const bool winampActive   = callbacks_.isWinampActive          ? callbacks_.isWinampActive()          : false;
        const bool petActive      = callbacks_.isVirtuPetActive        ? callbacks_.isVirtuPetActive()        : false;
        const bool petNeedsRestore = petActive && callbacks_.virtuPetNeedsRestore && callbacks_.virtuPetNeedsRestore();
        const bool petClickThru   = callbacks_.isVirtuPetClickThrough  ? callbacks_.isVirtuPetClickThrough()  : false;
        const bool hasShowPet     = petActive && petNeedsRestore && (bool) callbacks_.onShowVirtuPetFromTray;
        const bool hasMinimisePet     = petActive && ! petNeedsRestore && (bool) callbacks_.onMinimiseVirtuPet;
        const bool hasRecallPet   = petActive && ! petNeedsRestore && (bool) callbacks_.onRecallVirtuPet;
        const bool hasFloating      = callbacks_.hasFloatingWindows      ? callbacks_.hasFloatingWindows()      : false;
        const bool hasWallpaperSupport = (bool) callbacks_.onSetWallpaperMode;
        const bool inWallpaperMode  = hasWallpaperSupport && callbacks_.isWallpaperModeActive && callbacks_.isWallpaperModeActive();
        const bool inPureMeterHidden = ! inWallpaperMode
                                    && (callbacks_.isPureMeterHidden ? callbacks_.isPureMeterHidden() : false);
        const bool hasExitPureMeter = inPureMeterHidden && (bool) callbacks_.onExitPureMeterMode;
        const bool inClickThrough = ! inWallpaperMode && (curBackdrop == PinkXP::BackdropMode::transparentClickThrough);
        const auto menuState       = y2k::standalone::evaluateTrayMenuState (! isHidden, winampActive, hasFloating);
        const bool closeWinampNow  = (menuState.winampMenuAction == y2k::standalone::TrayWinampMenuAction::close);
        const bool winampItemReady = closeWinampNow ? (bool) callbacks_.onCloseWinamp
                                                    : (bool) callbacks_.onLaunchWinamp;
        const bool hasWorkshopEntry = (bool) callbacks_.onOpenWorkshop;
        const bool hasWizardEntry   = (bool) callbacks_.onOpenOnboardingWizard;
        const bool hasSizeLock      = (bool) callbacks_.onToggleWindowSizeLocked;
        const bool sizeLockOn       = callbacks_.isWindowSizeLocked ? callbacks_.isWindowSizeLocked() : false;
        const bool hasObsGuide      = (bool) callbacks_.onOpenObsGuide;
        const bool hasShareCard     = (bool) callbacks_.onOpenShareCard;
        const bool hasExportVideo   = (bool) callbacks_.onOpenExportVideo;
       #if ! defined (NDEBUG) || defined (Y2K_DIAG_BUILD)
        constexpr bool kIsDebugOrDiag = true;
       #else
        constexpr bool kIsDebugOrDiag = false;
       #endif
        const bool showReviewPreview = shouldShowReviewBannerTestItem (
            (bool) callbacks_.onPreviewSteamReviewBanner, shiftHeld, kIsDebugOrDiag);

        const juce::String exitWallpaperLabel        = y2k::tr ("Exit Wallpaper Mode (Restore Window)");
        const juce::String enterWallpaperLabel       = y2k::tr ("Enter Wallpaper Mode");
        const juce::String openWpConsoleLabel        = y2k::tr ("Open Wallpaper Console");
        const juce::String exitClickThroughLabel     = y2k::tr ("Exit Click-Through (Ctrl+P)");
        const juce::String exitPureMeterLabel        = y2k::tr ("Exit Focus Mode");
        const juce::String showMainLabel             = y2k::tr ("Show Main Window");
        const juce::String hideTrayLabel             = y2k::tr ("Hide to Tray");
        const juce::String launchWinampLabel         = y2k::tr ("Launch Winamp");
        const juce::String closeWinampLabel          = y2k::tr ("Close Winamp");
        const juce::String winampMenuLabel           = closeWinampNow ? closeWinampLabel : launchWinampLabel;
        const juce::String workshopMenuLabel         = y2k::tr ("Workshop");
        const juce::String wizardMenuLabel           = y2k::tr ("Quick Setup Wizard...");
        const juce::String lockSizeMenuLabel         = y2k::tr ("Lock Window Size");
        const juce::String obsGuideMenuLabel         = y2k::tr ("OBS Capture Help...");
        const juce::String shareCardMenuLabel        = y2k::tr ("Desk Share Card");
        const juce::String exportVideoMenuLabel      = y2k::tr ("Export Video (MP4)...");
        const juce::String recallPetMenuLabel        = y2k::tr (petClickThru
                                                                    ? "Recall Taskbar Pet (Exit Click-Through)"
                                                                    : "Recall Taskbar Pet");
        const juce::String showPetMenuLabel          = y2k::tr ("Show VirtuPet");
        const juce::String minimisePetMenuLabel          = y2k::tr ("Minimise Pet");
        const juce::String alwaysOnTopLabel          = y2k::tr ("Always on Top");
        const juce::String backdropMenuLabel         = y2k::tr ("Backdrop Mode");
        const juce::String backdropNormalLabel       = y2k::tr ("Normal (Opaque)");
        const juce::String backdropGreenLabel        = y2k::tr ("Green Screen (#00FF00)");
        const juce::String backdropTransLabel        = y2k::tr ("Transparent Overlay");
        const juce::String backdropPassLabel         = y2k::tr ("Transparent Click-Through") + " (Ctrl+P)";
        const juce::String minimizeToTrayLabel       = y2k::tr ("Minimize to Tray");
        const juce::String autostartLabel            = y2k::tr ("Start at Login");
        const juce::String autostartEnableLabel      = y2k::tr ("Enable Start at Login");
        const juce::String autostartDesktopLabel     = y2k::tr ("Restore Desktop Layout (Recommended)");
        const juce::String autostartTrayLabel        = y2k::tr ("Start Minimized to Tray");
        const juce::String steamResidentLabel        = y2k::tr ("Steam: Silent Resident (Recommended)");
        const juce::String steamClientLabel          = y2k::tr ("Steam: Launch via Steam (Track Playtime & Achievements)");
        const juce::String autoPowerSaveLabel        = y2k::tr ("Smart Power Save (Game Freeze / Eco)");
        const juce::String closeButtonMenuLabel      = y2k::tr ("Close Button");
        const juce::String closeAskLabel             = y2k::tr ("Ask Every Time");
        const juce::String closeTrayLabel            = y2k::tr ("Hide to System Tray");
        const juce::String closeQuitLabel            = y2k::tr ("Quit Completely");
        const juce::String closeWithPetHeaderLabel   = y2k::tr ("When VirtuPet Is On Desktop");
        const juce::String closeWithPetKeepLabel     = y2k::tr ("Keep Pet on Desktop");
        const juce::String closeWithPetStashLabel    = y2k::tr ("Hide Both to Tray");
        const juce::String closeWithPetQuitLabel     = y2k::tr ("Quit All (With Pet)");
        const juce::String reviewPreviewLabel        = y2k::tr ("[Test: Preview Review Banner]");
        const juce::String quitLabel                 = y2k::tr (menuState.useExitAllQuitLabel
                                                                    ? "Quit Y2Kmeter (Exit All)"
                                                                    : "Quit Y2Kmeter");

        juce::PopupMenu menu;
        juce::Component::SafePointer<Y2KTrayController> safeThis (this);

        if (! inWallpaperMode && PinkXP::isInteractiveOverlay (curBackdrop) && callbacks_.onRestoreInterface)
        {
            menu.addItem (y2k::tr ("Restore Interface"), [safeThis]
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onRestoreInterface)
                        fn();
            });
            menu.addSeparator();
        }

       #if JUCE_MAC
        // macOS 使用原生菜单栏下拉（NSMenu）：必须通过 PopupMenu::Item::setAction 绑定回调
        if (hasExitPureMeter || inClickThrough || (hasRecallPet && petClickThru))
        {
            if (hasExitPureMeter)
            {
                juce::PopupMenu::Item item (exitPureMeterLabel);
                item.setAction ([safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onExitPureMeterMode)
                            juce::MessageManager::callAsync (std::move (fn));
                });
                menu.addItem (std::move (item));
            }
            if (inClickThrough)
            {
                juce::PopupMenu::Item item (exitClickThroughLabel);
                item.setAction ([safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onSelectBackdropMode)
                            fn (PinkXP::BackdropMode::normal);
                });
                menu.addItem (std::move (item));
            }
            if (hasRecallPet && petClickThru)
            {
                juce::PopupMenu::Item item (recallPetMenuLabel);
                item.setAction ([safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onRecallVirtuPet)
                            juce::MessageManager::callAsync (std::move (fn));
                });
                menu.addItem (std::move (item));
            }
            menu.addSeparator();
        }
        {
            juce::PopupMenu::Item item (menuState.shouldShowMainWindow ? showMainLabel : hideTrayLabel);
            item.setAction ([safeThis, shouldShow = menuState.shouldShowMainWindow]()
            {
                if (auto* self = safeThis.getComponent())
                {
                    if (shouldShow && self->callbacks_.onShowMainWindow)
                        self->callbacks_.onShowMainWindow();
                    else if (auto fn = self->callbacks_.onToggleVisibility)
                        fn();
                }
            });
            menu.addItem (std::move (item));
        }
        {
            juce::PopupMenu::Item item (winampMenuLabel);
            item.setEnabled (winampItemReady);
            if (winampItemReady)
            {
                item.setAction ([safeThis, closeWinampNow]()
                {
                    if (auto* self = safeThis.getComponent())
                    {
                        auto fn = closeWinampNow ? self->callbacks_.onCloseWinamp
                                                 : self->callbacks_.onLaunchWinamp;
                        if (fn)
                            juce::MessageManager::callAsync (std::move (fn));
                    }
                });
            }
            menu.addItem (std::move (item));
        }
        if (hasShowPet)
        {
            juce::PopupMenu::Item item (showPetMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onShowVirtuPetFromTray)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasRecallPet && ! petClickThru)
        {
            juce::PopupMenu::Item item (recallPetMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onRecallVirtuPet)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasMinimisePet)
        {
            juce::PopupMenu::Item item (minimisePetMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onMinimiseVirtuPet)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasWorkshopEntry)
        {
            juce::PopupMenu::Item item (workshopMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onOpenWorkshop)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasWizardEntry)
        {
            juce::PopupMenu::Item item (wizardMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onOpenOnboardingWizard)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasSizeLock)
        {
            juce::PopupMenu::Item item (lockSizeMenuLabel);
            item.setTicked (sizeLockOn);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onToggleWindowSizeLocked)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasObsGuide)
        {
            juce::PopupMenu::Item item (obsGuideMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onOpenObsGuide)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasShareCard)
        {
            juce::PopupMenu::Item item (shareCardMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onOpenShareCard)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasExportVideo)
        {
            juce::PopupMenu::Item item (exportVideoMenuLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onOpenExportVideo)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        {
            juce::PopupMenu::Item item (alwaysOnTopLabel);
            item.setTicked (alwaysOnTop);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onToggleAlwaysOnTop)
                        fn();
            });
            menu.addItem (std::move (item));
        }
        menu.addSeparator();
        // Direct top-level 4-Backdrop section (1-click switching, zero nested submenu hunting!)
        {
            menu.addSectionHeader (backdropMenuLabel);
            auto addModeItem = [&] (const juce::String& label, PinkXP::BackdropMode mode)
            {
                juce::PopupMenu::Item item (label);
                item.setTicked (curBackdrop == mode);
                item.setAction ([safeThis, mode]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onSelectBackdropMode)
                            fn (mode);
                });
                menu.addItem (std::move (item));
            };
            addModeItem (backdropNormalLabel, PinkXP::BackdropMode::normal);
            addModeItem (backdropGreenLabel,  PinkXP::BackdropMode::greenScreen);
            addModeItem (backdropTransLabel,  PinkXP::BackdropMode::transparent);
            addModeItem (backdropPassLabel,   PinkXP::BackdropMode::transparentClickThrough);

            // macOS 原生 NSMenu 不支持 PopupMenu::CustomComponent 滑条，提供精细透明度预设档位
            juce::PopupMenu opacitySub;
            static constexpr int kOpacityPresets[] = { 100, 85, 70, 55, 40, 25, 15 };
            const int curPct = (int) std::lround (PinkXP::getTransparentOpacity() * 100.0f);
            int nearestPreset = 100;
            int bestDiff = 999;
            for (int p : kOpacityPresets)
            {
                const int d = std::abs (curPct - p);
                if (d < bestDiff) { bestDiff = d; nearestPreset = p; }
            }
            for (int pct : kOpacityPresets)
            {
                juce::PopupMenu::Item item (juce::String (pct) + "%");
                item.setTicked (pct == nearestPreset);
                item.setAction ([safeThis, pct]()
                {
                    const float v = (float) pct * 0.01f;
                    PinkXP::setTransparentOpacity (v);
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onOpacityChanged)
                            fn (v);
                });
                opacitySub.addItem (std::move (item));
            }
            // macOS 原生 NSMenu 不支持 PopupMenu::CustomComponent，使用原生子菜单整合「透明/绿幕选项」（含透明度档位与保留元素）
            juce::PopupMenu visSub;
            visSub.addSubMenu (y2k::tr ("Opacity") + " (" + juce::String (curPct) + "%)", opacitySub);
            visSub.addSeparator();
            auto addNativeVisToggle = [&] (const char* labelKey, bool PinkXP::BackdropVisibility::* field)
            {
                juce::PopupMenu::Item item (y2k::tr (labelKey));
                item.setTicked (PinkXP::getBackdropVisibility().*field);
                item.setAction ([field]()
                {
                    auto v = PinkXP::getBackdropVisibility();
                    v.*field = ! (v.*field);
                    PinkXP::setBackdropVisibility (v);
                });
                visSub.addItem (std::move (item));
            };
            visSub.addSectionHeader (y2k::tr ("Window Chrome"));
            addNativeVisToggle ("Top Title Bar",                &PinkXP::BackdropVisibility::appTitleBar);
            addNativeVisToggle ("Bottom Toolbar",               &PinkXP::BackdropVisibility::bottomToolbar);
            addNativeVisToggle ("Canvas Background & Stickers", &PinkXP::BackdropVisibility::canvasBackdrop);
            visSub.addSeparator();
            visSub.addSectionHeader (y2k::tr ("Module Appearance"));
            addNativeVisToggle ("Module Title Bars & Controls", &PinkXP::BackdropVisibility::moduleChrome);
            addNativeVisToggle ("Module Panel Backplates",      &PinkXP::BackdropVisibility::moduleBackplate);
            addNativeVisToggle ("Chart Grids & Scale Labels",   &PinkXP::BackdropVisibility::moduleGuides);
            visSub.addSeparator();
            {
                juce::PopupMenu::Item resetItem (y2k::tr ("Reset to Clean Overlay"));
                resetItem.setEnabled (PinkXP::hasAnyBackdropVisibilityOverride());
                resetItem.setAction ([]() { PinkXP::resetBackdropVisibility(); });
                visSub.addItem (std::move (resetItem));
            }
            menu.addSubMenu (y2k::tr ("Transparent / Green Screen Options"), visSub, true,
                             std::unique_ptr<juce::Drawable>(),
                             y2k::ui::hasNonDefaultBackdropOptions());
        }
        menu.addSeparator();
        {
            juce::PopupMenu::Item item (minimizeToTrayLabel);
            item.setTicked (minimizeToTray);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onToggleMinimizeToTray)
                        fn();
            });
            menu.addItem (std::move (item));
        }
        if (hasAutostart)
        {
            juce::PopupMenu autostartSub;
            {
                juce::PopupMenu::Item item (autostartEnableLabel);
                item.setTicked (autostartOn);
                item.setAction ([safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onToggleAutostart)
                            fn();
                });
                autostartSub.addItem (std::move (item));
            }
            autostartSub.addSeparator();
            {
                juce::PopupMenu::Item item (autostartDesktopLabel);
                item.setTicked (launchMode == y2k::standalone::AutostartLaunchMode::desktop);
                item.setAction ([safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onSelectAutostartLaunchMode)
                            fn (y2k::standalone::AutostartLaunchMode::desktop);
                });
                autostartSub.addItem (std::move (item));
            }
            {
                juce::PopupMenu::Item item (autostartTrayLabel);
                item.setTicked (launchMode == y2k::standalone::AutostartLaunchMode::tray);
                item.setAction ([safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onSelectAutostartLaunchMode)
                            fn (y2k::standalone::AutostartLaunchMode::tray);
                });
                autostartSub.addItem (std::move (item));
            }
            if (steamBuild && callbacks_.onSelectSteamAutostartMode)
            {
                autostartSub.addSeparator();
                {
                    juce::PopupMenu::Item item (steamResidentLabel);
                    item.setTicked (steamMode == y2k::standalone::SteamAutostartMode::resident);
                    item.setAction ([safeThis]()
                    {
                        if (auto* self = safeThis.getComponent())
                            if (auto fn = self->callbacks_.onSelectSteamAutostartMode)
                                fn (y2k::standalone::SteamAutostartMode::resident);
                    });
                    autostartSub.addItem (std::move (item));
                }
                {
                    juce::PopupMenu::Item item (steamClientLabel);
                    item.setTicked (steamMode == y2k::standalone::SteamAutostartMode::steamClient);
                    item.setAction ([safeThis]()
                    {
                        if (auto* self = safeThis.getComponent())
                            if (auto fn = self->callbacks_.onSelectSteamAutostartMode)
                                fn (y2k::standalone::SteamAutostartMode::steamClient);
                    });
                    autostartSub.addItem (std::move (item));
                }
            }
            menu.addSubMenu (autostartLabel, autostartSub, true,
                             std::unique_ptr<juce::Drawable>(), autostartOn);
        }
        if (hasAutoPower)
        {
            juce::PopupMenu::Item item (autoPowerSaveLabel);
            item.setTicked (autoPowerOn);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onToggleAutoPowerSave)
                        fn();
            });
            menu.addItem (std::move (item));
        }
        if (showReviewPreview)
        {
            menu.addSeparator();
            juce::PopupMenu::Item item (reviewPreviewLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                    if (auto fn = self->callbacks_.onPreviewSteamReviewBanner)
                        juce::MessageManager::callAsync (std::move (fn));
            });
            menu.addItem (std::move (item));
        }
        if (hasClosePetPref)
        {
            juce::PopupMenu petCloseSub;
            auto addPetCloseItem = [&] (const juce::String& label, y2k::standalone::CloseWithPetPref pref)
            {
                juce::PopupMenu::Item item (label);
                item.setTicked (closeWithPet == pref);
                item.setAction ([safeThis, pref]()
                {
                    if (auto* self = safeThis.getComponent())
                        if (auto fn = self->callbacks_.onSelectCloseWithPetPref)
                            fn (pref);
                });
                petCloseSub.addItem (std::move (item));
            };
            addPetCloseItem (closeAskLabel,          y2k::standalone::CloseWithPetPref::ask);
            addPetCloseItem (closeWithPetKeepLabel,  y2k::standalone::CloseWithPetPref::keepPet);
            addPetCloseItem (closeWithPetStashLabel, y2k::standalone::CloseWithPetPref::stashBothToTray);
            addPetCloseItem (closeWithPetQuitLabel,  y2k::standalone::CloseWithPetPref::quitAll);
            menu.addSubMenu (closeWithPetHeaderLabel, petCloseSub);
        }
        // macOS：常规 [×] 固定为直接关闭，仅在有桌面宠物时提供关闭偏好
        juce::ignoreUnused (closeAction, closeButtonMenuLabel, closeTrayLabel, closeQuitLabel);
        menu.addSeparator();
        {
            juce::PopupMenu::Item item (quitLabel);
            item.setAction ([safeThis]()
            {
                if (auto* self = safeThis.getComponent())
                {
                    if (auto fn = self->callbacks_.onQuitRequested)
                        juce::MessageManager::callAsync (std::move (fn));
                }
            });
            menu.addItem (std::move (item));
        }

        showDropdownMenu (menu);
       #else
        // Windows / Linux：使用 PinkXPLookAndFeel 主题化弹出菜单。
        // 关键：不设置 withTargetComponent —— 这样 PinkXPLookAndFeel::getParentComponentForMenuOptions
        // 收到 nullptr 后返回 nullptr，菜单始终作为独立顶层窗口在鼠标处弹出，
        // 即使主窗口处于隐藏态、透明穿底态或伪全屏态也不会被主窗口吞掉。
        menu.setLookAndFeel (&getPinkXPLookAndFeel());
        if (inWallpaperMode || hasExitPureMeter || inClickThrough || (hasRecallPet && petClickThru))
        {
            if (inWallpaperMode)
            {
                if (callbacks_.onOpenWallpaperConsole)
                    menu.addItem (kMenuOpenWallpaperConsole, openWpConsoleLabel);
                menu.addItem (kMenuExitWallpaperMode, exitWallpaperLabel);
            }
            if (hasExitPureMeter)
                menu.addItem (kMenuExitPureMeterMode, exitPureMeterLabel);
            if (inClickThrough)
                menu.addItem (kMenuExitClickThrough, exitClickThroughLabel);
            if (hasRecallPet && petClickThru)
                menu.addItem (kMenuRecallVirtuPet, recallPetMenuLabel);
            menu.addSeparator();
        }
        if (menuState.shouldShowMainWindow)
            menu.addItem (kMenuShowMainWindow, showMainLabel);
        else
            menu.addItem (kMenuToggleVisibility, hideTrayLabel);
        if (! inWallpaperMode && hasWallpaperSupport)
            menu.addItem (kMenuEnterWallpaperMode, enterWallpaperLabel);
        menu.addItem (closeWinampNow ? kMenuCloseWinamp : kMenuLaunchWinamp,
                      winampMenuLabel, winampItemReady, false);
        if (hasShowPet)
            menu.addItem (kMenuShowVirtuPet, showPetMenuLabel);
        if (hasRecallPet && ! petClickThru)
            menu.addItem (kMenuRecallVirtuPet, recallPetMenuLabel);
        if (hasMinimisePet)
            menu.addItem (kMenuMinimiseVirtuPet, minimisePetMenuLabel);
        if (hasWorkshopEntry)
            menu.addItem (kMenuOpenWorkshop, workshopMenuLabel);
        if (hasWizardEntry)
            menu.addItem (kMenuOpenOnboardingWizard, wizardMenuLabel);
        if (hasSizeLock)
            menu.addItem (kMenuToggleWindowSizeLocked, lockSizeMenuLabel, true, sizeLockOn);
        if (hasObsGuide)
            menu.addItem (kMenuOpenObsGuide, obsGuideMenuLabel);
        if (hasShareCard)
            menu.addItem (kMenuOpenShareCard, shareCardMenuLabel);
        if (hasExportVideo)
            menu.addItem (kMenuOpenExportVideo, exportVideoMenuLabel);
        menu.addItem (kMenuAlwaysOnTop,      alwaysOnTopLabel,    true, alwaysOnTop);
        menu.addSeparator();
        // Direct top-level 4-Backdrop section + Opacity slider right beneath (Wallpaper Mode is decoupled!)
        menu.addSectionHeader (backdropMenuLabel);
        menu.addItem (kMenuBackdropNormal,       backdropNormalLabel, true, curBackdrop == PinkXP::BackdropMode::normal);
        menu.addItem (kMenuBackdropGreenScreen,  backdropGreenLabel,  true, curBackdrop == PinkXP::BackdropMode::greenScreen);
        menu.addItem (kMenuBackdropTransparent,  backdropTransLabel,  true, curBackdrop == PinkXP::BackdropMode::transparent);
        menu.addItem (kMenuBackdropClickThrough, backdropPassLabel,   true, curBackdrop == PinkXP::BackdropMode::transparentClickThrough);
        y2k::ui::addBackdropVisibilitySubMenu (menu, 9200,
                                               [safeThis] (float v)
                                               {
                                                   if (auto* self = safeThis.getComponent())
                                                       if (auto fn = self->callbacks_.onOpacityChanged)
                                                           fn (v);
                                               });
        menu.addSeparator();
        menu.addItem (kMenuMinimizeToTray,   minimizeToTrayLabel, true, minimizeToTray);
        if (hasAutostart)
        {
            juce::PopupMenu autostartSub;
            autostartSub.setLookAndFeel (&getPinkXPLookAndFeel());
            autostartSub.addItem (kMenuToggleAutostart,      autostartEnableLabel,  true, autostartOn);
            autostartSub.addSeparator();
            autostartSub.addItem (kMenuAutostartModeDesktop, autostartDesktopLabel, true,
                                  launchMode == y2k::standalone::AutostartLaunchMode::desktop);
            autostartSub.addItem (kMenuAutostartModeTray,    autostartTrayLabel,    true,
                                  launchMode == y2k::standalone::AutostartLaunchMode::tray);
            if (steamBuild && callbacks_.onSelectSteamAutostartMode)
            {
                autostartSub.addSeparator();
                autostartSub.addItem (kMenuSteamAutostartResident, steamResidentLabel, true,
                                      steamMode == y2k::standalone::SteamAutostartMode::resident);
                autostartSub.addItem (kMenuSteamAutostartClient,   steamClientLabel,   true,
                                      steamMode == y2k::standalone::SteamAutostartMode::steamClient);
            }
            menu.addSubMenu (autostartLabel, autostartSub, true,
                             std::unique_ptr<juce::Drawable>(), autostartOn);
        }
        if (hasAutoPower)
            menu.addItem (kMenuToggleAutoPowerSave, autoPowerSaveLabel, true, autoPowerOn);
        {
            juce::PopupMenu closeSub;
            closeSub.setLookAndFeel (&getPinkXPLookAndFeel());
            closeSub.addItem (kMenuCloseActionAsk,  closeAskLabel,  true, closeAction == CloseButtonAction::ask);
            closeSub.addItem (kMenuCloseActionTray, closeTrayLabel, true, closeAction == CloseButtonAction::minimizeToTray);
            closeSub.addItem (kMenuCloseActionQuit, closeQuitLabel, true, closeAction == CloseButtonAction::quit);
            if (hasClosePetPref)
            {
                closeSub.addSeparator();
                closeSub.addSectionHeader (closeWithPetHeaderLabel);
                closeSub.addItem (kMenuCloseWithPetAsk,       closeAskLabel,          true,
                                  closeWithPet == y2k::standalone::CloseWithPetPref::ask);
                closeSub.addItem (kMenuCloseWithPetKeep,      closeWithPetKeepLabel,  true,
                                  closeWithPet == y2k::standalone::CloseWithPetPref::keepPet);
                closeSub.addItem (kMenuCloseWithPetStashBoth, closeWithPetStashLabel, true,
                                  closeWithPet == y2k::standalone::CloseWithPetPref::stashBothToTray);
                closeSub.addItem (kMenuCloseWithPetQuitAll,   closeWithPetQuitLabel,  true,
                                  closeWithPet == y2k::standalone::CloseWithPetPref::quitAll);
            }
            menu.addSubMenu (closeButtonMenuLabel, closeSub);
        }
        if (showReviewPreview)
        {
            menu.addSeparator();
            menu.addItem (kMenuPreviewReviewBanner, reviewPreviewLabel);
        }
        menu.addSeparator();
        menu.addItem (kMenuQuit,             quitLabel);

        // The tray has no owner peer. Let PopupMenu resolve the physical
        // cursor display instead of re-selecting it from logical coordinates.
        auto options = juce::PopupMenu::Options()
                           .withMousePosition()
                           .withStandardItemHeight (juce::jmax (22, PinkXP::ui (24)));

        menuOpen_ = true;
        menu.showMenuAsync (options, [safeThis] (int result)
        {
            auto* self = safeThis.getComponent();
            if (self == nullptr)
                return;

            self->menuOpen_ = false;

            switch (result)
            {
                case kMenuExitWallpaperMode:
                    if (auto fn = self->callbacks_.onSetWallpaperMode)
                        juce::MessageManager::callAsync ([fn]() { fn (false); });
                    break;

                case kMenuEnterWallpaperMode:
                    if (auto fn = self->callbacks_.onSetWallpaperMode)
                        juce::MessageManager::callAsync ([fn]() { fn (true); });
                    break;

                case kMenuOpenWallpaperConsole:
                    if (auto fn = self->callbacks_.onOpenWallpaperConsole)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuExitPureMeterMode:
                    if (auto fn = self->callbacks_.onExitPureMeterMode)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuExitClickThrough:
                    if (auto fn = self->callbacks_.onSelectBackdropMode)
                        fn (PinkXP::BackdropMode::normal);
                    break;

                case kMenuRecallVirtuPet:
                    if (auto fn = self->callbacks_.onRecallVirtuPet)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuShowVirtuPet:
                    if (auto fn = self->callbacks_.onShowVirtuPetFromTray)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuMinimiseVirtuPet:
                    if (auto fn = self->callbacks_.onMinimiseVirtuPet)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuShowMainWindow:
                    if (auto fn = self->callbacks_.onShowMainWindow)
                        fn();
                    else if (auto fnToggle = self->callbacks_.onToggleVisibility)
                        fnToggle();
                    break;

                case kMenuToggleVisibility:
                    if (auto fn = self->callbacks_.onToggleVisibility)
                        fn();
                    break;

                case kMenuLaunchWinamp:
                    if (auto fn = self->callbacks_.onLaunchWinamp)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuCloseWinamp:
                    if (auto fn = self->callbacks_.onCloseWinamp)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuOpenWorkshop:
                    if (auto fn = self->callbacks_.onOpenWorkshop)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuOpenOnboardingWizard:
                    if (auto fn = self->callbacks_.onOpenOnboardingWizard)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuToggleWindowSizeLocked:
                    if (auto fn = self->callbacks_.onToggleWindowSizeLocked)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuOpenObsGuide:
                    if (auto fn = self->callbacks_.onOpenObsGuide)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuOpenShareCard:
                    if (auto fn = self->callbacks_.onOpenShareCard)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuOpenExportVideo:
                    if (auto fn = self->callbacks_.onOpenExportVideo)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuPreviewReviewBanner:
                    if (auto fn = self->callbacks_.onPreviewSteamReviewBanner)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                case kMenuAlwaysOnTop:
                    if (auto fn = self->callbacks_.onToggleAlwaysOnTop)
                        fn();
                    break;

                case kMenuBackdropNormal:
                    if (auto fn = self->callbacks_.onSelectBackdropMode)
                        fn (PinkXP::BackdropMode::normal);
                    break;

                case kMenuBackdropGreenScreen:
                    if (auto fn = self->callbacks_.onSelectBackdropMode)
                        fn (PinkXP::BackdropMode::greenScreen);
                    break;

                case kMenuBackdropTransparent:
                    if (auto fn = self->callbacks_.onSelectBackdropMode)
                        fn (PinkXP::BackdropMode::transparent);
                    break;

                case kMenuBackdropClickThrough:
                    if (auto fn = self->callbacks_.onSelectBackdropMode)
                        fn (PinkXP::BackdropMode::transparentClickThrough);
                    break;

                case kMenuMinimizeToTray:
                    if (auto fn = self->callbacks_.onToggleMinimizeToTray)
                        fn();
                    break;

                case kMenuToggleAutostart:
                    if (auto fn = self->callbacks_.onToggleAutostart)
                        fn();
                    break;

                case kMenuAutostartModeDesktop:
                    if (auto fn = self->callbacks_.onSelectAutostartLaunchMode)
                        fn (y2k::standalone::AutostartLaunchMode::desktop);
                    break;

                case kMenuAutostartModeTray:
                    if (auto fn = self->callbacks_.onSelectAutostartLaunchMode)
                        fn (y2k::standalone::AutostartLaunchMode::tray);
                    break;

                case kMenuSteamAutostartResident:
                    if (auto fn = self->callbacks_.onSelectSteamAutostartMode)
                        fn (y2k::standalone::SteamAutostartMode::resident);
                    break;

                case kMenuSteamAutostartClient:
                    if (auto fn = self->callbacks_.onSelectSteamAutostartMode)
                        fn (y2k::standalone::SteamAutostartMode::steamClient);
                    break;

                case kMenuToggleAutoPowerSave:
                    if (auto fn = self->callbacks_.onToggleAutoPowerSave)
                        fn();
                    break;

                case kMenuCloseActionAsk:
                    if (auto fn = self->callbacks_.onSelectCloseButtonAction)
                        fn (CloseButtonAction::ask);
                    break;

                case kMenuCloseActionTray:
                    if (auto fn = self->callbacks_.onSelectCloseButtonAction)
                        fn (CloseButtonAction::minimizeToTray);
                    break;

                case kMenuCloseActionQuit:
                    if (auto fn = self->callbacks_.onSelectCloseButtonAction)
                        fn (CloseButtonAction::quit);
                    break;

                case kMenuCloseWithPetAsk:
                    if (auto fn = self->callbacks_.onSelectCloseWithPetPref)
                        fn (y2k::standalone::CloseWithPetPref::ask);
                    break;

                case kMenuCloseWithPetKeep:
                    if (auto fn = self->callbacks_.onSelectCloseWithPetPref)
                        fn (y2k::standalone::CloseWithPetPref::keepPet);
                    break;

                case kMenuCloseWithPetStashBoth:
                    if (auto fn = self->callbacks_.onSelectCloseWithPetPref)
                        fn (y2k::standalone::CloseWithPetPref::stashBothToTray);
                    break;

                case kMenuCloseWithPetQuitAll:
                    if (auto fn = self->callbacks_.onSelectCloseWithPetPref)
                        fn (y2k::standalone::CloseWithPetPref::quitAll);
                    break;

                case kMenuQuit:
                    // 异步投递退出：让 PopupMenu 模态状态先彻底退栈，避免
                    // cancelAllModalComponents() 触发 100ms 重试，并杜绝回调内销毁 this 的 UAF。
                    if (auto fn = self->callbacks_.onQuitRequested)
                        juce::MessageManager::callAsync (std::move (fn));
                    break;

                default:
                    break;
            }
        });
       #endif
    }

   #if ! JUCE_MAC
    // ------------------------------------------------------
    // 纯 CPU SoftwareImageType 缩图辅助：严禁调用 juce::Image::rescaled()，
    // 因为 JUCE 8 Image::rescaled 默认实例化 NativeImageType（Windows 上会暗中拉起 Direct2D / DXGI）。
    // ------------------------------------------------------
    static juce::Image rescaleSoftwareArgb (const juce::Image& src,
                                            int dstW,
                                            int dstH,
                                            juce::Graphics::ResamplingQuality quality
                                                = juce::Graphics::highResamplingQuality)
    {
        if (! src.isValid() || dstW <= 0 || dstH <= 0)
            return {};

        if (src.getWidth() == dstW && src.getHeight() == dstH)
            return src;

        juce::Image dst (juce::Image::ARGB, dstW, dstH, true, juce::SoftwareImageType {});
        juce::Graphics g (dst);
        g.setImageResamplingQuality (quality);
        g.drawImage (src,
                     0, 0, dstW, dstH,
                     0, 0, src.getWidth(), src.getHeight());
        return dst;
    }

    // ------------------------------------------------------
    // 渐进高质量下采样：把 3000×3000 的 logo_png 逐级减半到目标尺寸，
    // 避免单步大幅缩图带来的锯齿与发糊。
    // ------------------------------------------------------
    static juce::Image downscaleProgressively (juce::Image src, int targetSize)
    {
        if (! src.isValid() || targetSize <= 0)
            return {};

        juce::Image cur = std::move (src);
        while (cur.getWidth() > targetSize * 2 || cur.getHeight() > targetSize * 2)
        {
            const int nextW = juce::jmax (targetSize, cur.getWidth()  / 2);
            const int nextH = juce::jmax (targetSize, cur.getHeight() / 2);
            cur = rescaleSoftwareArgb (cur, nextW, nextH, juce::Graphics::highResamplingQuality);
        }

        if (cur.getWidth() != targetSize || cur.getHeight() != targetSize)
            cur = rescaleSoftwareArgb (cur, targetSize, targetSize, juce::Graphics::highResamplingQuality);

        return cur;
    }

   #if JUCE_WINDOWS
    // ------------------------------------------------------
    // Windows HiDPI 托盘图标：直接从 EXE 内嵌的 icon.ico（资源 ID 1，
    // 含 16/24/32/48/64/128/256 多分辨率 32bpp 帧）按系统托盘精确像素
    // 尺寸提取，零 3000×3000 PNG 解码耗时，边缘与任务栏图标逐像素一致。
    // ------------------------------------------------------
    static juce::Image loadCrispWindowsExeIcon (int targetW, int targetH)
    {
        auto* hIcon = static_cast<HICON> (LoadImageW (
            GetModuleHandleW (nullptr),
            MAKEINTRESOURCEW (1),
            IMAGE_ICON,
            targetW,
            targetH,
            LR_DEFAULTCOLOR));

        if (hIcon == nullptr)
            return {};

        ICONINFO ii {};
        if (GetIconInfo (hIcon, &ii) == FALSE)
        {
            DestroyIcon (hIcon);
            return {};
        }

        juce::Image result;
        if (ii.hbmColor != nullptr)
        {
            BITMAP bm {};
            if (GetObjectW (ii.hbmColor, sizeof (bm), &bm) != 0
                && bm.bmWidth > 0 && bm.bmHeight > 0)
            {
                const int w = bm.bmWidth;
                const int h = bm.bmHeight;

                BITMAPINFO bmi {};
                bmi.bmiHeader.biSize        = sizeof (BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth       = w;
                bmi.bmiHeader.biHeight      = -h; // top-down
                bmi.bmiHeader.biPlanes      = 1;
                bmi.bmiHeader.biBitCount    = 32;
                bmi.bmiHeader.biCompression = BI_RGB;

                std::vector<uint8_t> pixels ((size_t) w * (size_t) h * 4u, 0u);
                if (HDC hdc = GetDC (nullptr))
                {
                    const int scanlines = GetDIBits (hdc, ii.hbmColor, 0, (UINT) h,
                                                     pixels.data(), &bmi, DIB_RGB_COLORS);
                    ReleaseDC (nullptr, hdc);

                    if (scanlines > 0)
                    {
                        bool anyAlpha = false;
                        for (size_t i = 3; i < pixels.size(); i += 4)
                        {
                            if (pixels[i] != 0)
                            {
                                anyAlpha = true;
                                break;
                            }
                        }

                        if (anyAlpha)
                        {
                            result = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
                            juce::Image::BitmapData bd (result, juce::Image::BitmapData::writeOnly);
                            for (int y = 0; y < h; ++y)
                            {
                                const uint8_t* row = pixels.data() + (size_t) y * (size_t) w * 4u;
                                for (int x = 0; x < w; ++x)
                                {
                                    const uint8_t b = row[(size_t) x * 4u + 0u];
                                    const uint8_t g = row[(size_t) x * 4u + 1u];
                                    const uint8_t r = row[(size_t) x * 4u + 2u];
                                    const uint8_t a = row[(size_t) x * 4u + 3u];
                                    bd.setPixelColour (x, y, juce::Colour::fromRGBA (r, g, b, a));
                                }
                            }
                        }
                    }
                }
            }
        }

        if (ii.hbmColor != nullptr) DeleteObject (ii.hbmColor);
        if (ii.hbmMask  != nullptr) DeleteObject (ii.hbmMask);
        DestroyIcon (hIcon);

        if (result.isValid() && (result.getWidth() != targetW || result.getHeight() != targetH))
            result = rescaleSoftwareArgb (result, targetW, targetH, juce::Graphics::highResamplingQuality);

        return result;
    }

    static int queryWindowsTrayIconPx()
    {
        int iconPx = GetSystemMetrics (SM_CXSMICON);

        using FnGetSystemMetricsForDpi = int (WINAPI*) (int, UINT);
        if (HMODULE user32 = GetModuleHandleW (L"user32.dll"))
        {
            if (auto fn = reinterpret_cast<FnGetSystemMetricsForDpi> (
                    GetProcAddress (user32, "GetSystemMetricsForDpi")))
            {
                double scale = 1.0;
                if (const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                    if (primary->scale > 0.1)
                        scale = primary->scale;

                const UINT dpi = (UINT) juce::jlimit (96, 480, juce::roundToInt (scale * 96.0));
                const int dpiPx = fn (SM_CXSMICON, dpi);
                if (dpiPx > 0)
                    iconPx = dpiPx;
            }
        }

        return juce::jlimit (16, 128, iconPx > 0 ? iconPx : 32);
    }
   #endif

    static juce::Image buildColourTrayIcon()
    {
       #if JUCE_WINDOWS
        const int targetPx = queryWindowsTrayIconPx();
        if (auto exeIcon = loadCrispWindowsExeIcon (targetPx, targetPx); exeIcon.isValid())
            return exeIcon;
       #else
        const int targetPx = 32;
       #endif

        // 回退路径（Linux / 无图标资源的测试可执行文件）：从内置 logo_png 渐进缩图（Windows 走纯 CPU WIC，零 Direct2D）
        auto decoded = y2k::winwic::decodeMemorySafe (Y2KmeterAssets::logo_png, (size_t) Y2KmeterAssets::logo_pngSize, 1024);
        if (decoded.isValid())
            return downscaleProgressively (std::move (decoded), targetPx);

        // 极端兜底：矢量绘制粉色小仪表图标，保证托盘图标永不为空（纯 CPU SoftwareImageType + 硬朗直角）
        juce::Image fallback (juce::Image::ARGB, targetPx, targetPx, true, juce::SoftwareImageType {});
        juce::Graphics g (fallback);
        const float s = (float) targetPx;
        g.setColour (PinkXP::pink500);
        g.fillRect (1, 1, juce::jmax (1, targetPx - 2), juce::jmax (1, targetPx - 2));
        g.setColour (juce::Colours::white);
        g.fillRect (s * 0.20f, s * 0.45f, s * 0.16f, s * 0.35f);
        g.fillRect (s * 0.42f, s * 0.22f, s * 0.16f, s * 0.58f);
        g.fillRect (s * 0.64f, s * 0.34f, s * 0.16f, s * 0.46f);
        return fallback;
    }
   #endif // ! JUCE_MAC

    // macOS 菜单栏单色模板图标（40×40 = 20pt @2x Retina，透明底 + 纯黑轮廓，
    // 由系统按浅色/深色菜单栏自动着色；避免实心方块图标在模板模式下变成整块纯黑）。
    static juce::Image buildMacTemplateTrayIcon()
    {
        constexpr int kSize = 40;
        juce::Image img (juce::Image::ARGB, kSize, kSize, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        g.setColour (juce::Colours::black);

        // 外框圆角矩形（2px 描边）+ 3 根经典电平柱
        g.drawRoundedRectangle (3.0f, 3.0f, (float) kSize - 6.0f, (float) kSize - 6.0f, 6.0f, 3.0f);
        g.fillRoundedRectangle ( 9.0f, 19.0f, 5.0f, 13.0f, 1.5f);
        g.fillRoundedRectangle (17.5f, 10.0f, 5.0f, 22.0f, 1.5f);
        g.fillRoundedRectangle (26.0f, 15.0f, 5.0f, 17.0f, 1.5f);
        return img;
    }

    Callbacks    callbacks_;
    juce::String lastAppliedTooltip_;
    bool         menuOpen_              = false;
    juce::uint32 lastLeftClickMs_       = 0;
    bool         lastLeftActionWasShow_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Y2KTrayController)
};

} // namespace y2k
