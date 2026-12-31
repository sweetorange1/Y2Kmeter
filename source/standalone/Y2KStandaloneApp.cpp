// ==========================================================
// Y2KStandaloneApp.cpp
//   自定义 Standalone 入口，替换 JUCE 默认的 StandaloneFilterApp / StandaloneFilterWindow，
//   目的：摆脱 JUCE 自带的 Options 菜单栏 + 原生标题栏，改为完全无边框的 Y2K 风格窗口。
//
//   工作原理：
//     1) CMake 定义 JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
//        → juce_audio_plugin_client_Standalone.cpp 不再编译它的默认 App/Window
//        → 但仍然保留 JUCE_CREATE_APPLICATION_DEFINE 等宏依赖（见下方）
//     2) 我们自己实现一个 juce::JUCEApplication，并用 START_JUCE_APPLICATION 注册为入口
//     3) 内部复用官方的 StandalonePluginHolder —— 它负责：
//          · 实例化 Y2KmeterAudioProcessor（通过 createPluginFilter）
//          · 打开 AudioDeviceManager
//          · 把 processor 接到 AudioProcessorPlayer → 实现实时音频
//     4) 我们自己创建一个 DocumentWindow（setUsingNativeTitleBar(false) + titleBarHeight=0）
//        把 processor->createEditor() 返回的 Editor 作为 contentOwned 放进去
//        → 由 Editor 内部的 Y2K 关闭按钮 + 标题区拖拽来控制窗口
// ==========================================================

#include <juce_core/system/juce_TargetPlatform.h>

#if JucePlugin_Build_Standalone && JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP

#include <juce_audio_plugin_client/detail/juce_CheckSettingMacros.h>
#include <juce_audio_plugin_client/detail/juce_IncludeSystemHeaders.h>
#include <juce_audio_plugin_client/detail/juce_IncludeModuleHeaders.h>
#include <juce_audio_plugin_client/detail/juce_PluginUtilities.h>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

// JUCE 的 juce_IncludeModuleHeaders.h 会向本 TU 泄漏"类型名宏"，且不会自己清理：
//   #define Component juce::Component     （无平台条件，所有平台都定义）
//   #if JUCE_MAC
//    #define Point juce::Point
//   #endif
// 它们会把后续项目头文件里本来就写全限定名的 juce::Component / juce::Point
// 二次展开成 juce::juce::Component / juce::juce::Point —— MSVC 报
// C2039 "juce": 不是 "juce" 的成员（例：PinkXPStyle.h 的 juce::Component*）。
// JUCE 里只有 plugin client 自己的实现依赖这两个宏，我们一律写全限定名，
// 因此在包含项目自己的头文件之前把它们还原。
#undef Point
#undef Component

// 我们需要直接访问 Y2KmeterAudioProcessorEditor（填音频源下拉 + 订阅回调）
#include "../../PluginEditor.h"
#include "../ui/ModuleWorkspace.h"
#include "../../PluginProcessor.h"
#include "../analysis/AnalyserHub.h"
#include "../perf/PerformanceCounterSystem.h"
#include "../diag/Y2KDiagLog.h"
#include "../Y2KLogging.h"
#include "../PetJamProfile.h"

// 主题持久化：从 settings 读取/写回 PinkXP 全局主题 id
#include "../ui/PinkXPStyle.h"
#include "../ui/PinkXPAlertDialog.h"
#include "../ui/UpdateDialog.h"
#include "../ui/GlobalSettings.h"
#include "../i18n/Localisation.h"
#include "../ui/palette/ThemeLibrary.h"

// 网络遥测 + 自动更新检查
#include "../network/TelemetryClient.h"
#include "../network/UpdateChecker.h"

// Steam（仅 Steam 版 exe 注册了后端；默认构建里所有调用都是空实现）
//   · Y2KSteam.h 自身不含任何 Steamworks 头 → 默认构建零依赖
//   · Y2KAchievements.h 集中管理成就触发与跨会话累计值
#include "../steam/Y2KSteam.h"
#include "../steam/Y2KAchievements.h"
#include "../steam/Y2KWorkshop.h"
#include "../preset/Y2KWorkshopWeb.h"
#include "../export/OfflineVideoExporter.h"
#include "../cli/AiVideoCli.h"

// WASAPI Loopback 采集器（捕捉系统混音输出 / 定向程序输出）
#include "WasapiLoopbackCapture.h"
// 定向程序采集的目标枚举（Source 下拉里的程序列表；非 Windows 为空实现）
#include "AppAudioTargets.h"
// Standalone 专属系统托盘控制器与纯策略判定（头文件实现，不污染 VST3/AU）
#include "Y2KTrayController.h"
#include "StandaloneClosePolicy.h"
#include "AutostartHelper.h"
#include "PowerThrottleController.h"
#include "TaskbarBackdropIntegration.h"
#include "WindowsWallpaperHost.h"
#if JUCE_WINDOWS
 #include "WallpaperConsoleWindow.h"
#endif
#include "../ui/ObsGuideDialog.h"
#include "../system/SystemMediaInfo.h"
#include "../ui/OnboardingFlow.h"
#include "../ui/SteamReviewBanner.h"
// 透明穿底模式独立提示对话框、关闭确认对话框与全局 Ctrl+P 快捷键
#include "ClickThroughNoticeDialog.h"
#include "CloseActionDialog.h"
#include "GlobalClickThroughHotkey.h"
#include "../ui/WindowClickThrough.h"
#include "../ui/WindowsFullScreenGuard.h"
#include "../ui/SingleMonitorPopupGuard.h"
#include "../ui/WinBorderlessEdgeResizer.h"
// macOS Standalone AppKit 生命周期辅助（Dock 重开唤醒主窗 + 原生菜单栏 tooltip；非 macOS 为空实现）
#include "MacAppLifecycle.h"

#include <atomic>
#include <cstdint>
#include <memory>

#if JUCE_WINDOWS
 #include <dwmapi.h>
#endif

// macOS 桌面音频采集器（ScreenCaptureKit）+ 音频调试转储器
// 这两个头文件本身也由 CMakeLists 仅在 APPLE 分支加入 target_sources，
// 在 Windows 构建中不被编译；这里用 #if JUCE_MAC 再做一层保护。
#if JUCE_MAC
 #include "MacDesktopAudioCapture.h"
 #include "AudioDumpRecorder.h"
#endif

namespace y2k
{

// ----------------------------------------------------------
// Y2KMainWindow
//   无原生标题栏、无边框；内容直接是 AudioProcessorEditor。
//   关闭请求统一走 JUCEApplication::quit()。
// ----------------------------------------------------------
class Y2KMainWindow  : public juce::DocumentWindow
{
public:
    Y2KMainWindow (const juce::String& name, juce::Colour bg)
        : juce::DocumentWindow (name,
                                bg,
#if JUCE_MAC
                                juce::DocumentWindow::minimiseButton,
                                // macOS：无边框窗口（setUsingNativeTitleBar(false) → Borderless）
                                // 默认不带 NSWindowStyleMaskMiniaturizable 样式位，导致自定义
                                // 最小化按钮调 setMinimised(true) 时 [window miniaturize:] 空操作。
                                // 显式声明 minimiseButton 只追加该样式位（titleBarHeight=0 下原生
                                // 按钮不可见），让最小化真正生效。
#else
                                0,  // Windows：无原生标题栏按钮（去掉 minimiseButton 以防止 WS_SYSMENU
                                    // 在 Windows 上产生系统菜单区域，该区域会响应双击为最大化，
                                    // 最大化后主窗口铺满屏幕导致 PopupMenu 不可见）
#endif
                                false /*addToDesktop*/)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setResizable (true, false);
        setDropShadowEnabled (false);
        setWantsKeyboardFocus (true);

       #if JUCE_WINDOWS
        winEdgeResizer_ = std::make_unique<y2k::winresize::BorderlessEdgeResizer> (*this, 5, 12);
        juce::Component::addAndMakeVisible (winEdgeResizer_.get());
       #endif
    }

    ~Y2KMainWindow() override
    {
       #if JUCE_WINDOWS
        winEdgeResizer_.reset();
       #endif
    }

   #if JUCE_WINDOWS
    y2k::winresize::BorderlessEdgeResizer* getWinEdgeResizer() noexcept { return winEdgeResizer_.get(); }

    int getDesktopWindowStyleFlags() const override
    {
        // Windows 无边框 WS_POPUP (setDropShadowEnabled(false)) 不含 WS_THICKFRAME：
        // 剥离 windowIsResizable 避免 JUCE WM_NCHITTEST 拦截四边拖拽后被 DefWindowProc 静默丢弃，
        // 改由全透明 8 向 BorderlessEdgeResizer 接管（0 边框、0 Win11 圆角、不破坏 DWM 透明）。
        return juce::DocumentWindow::getDesktopWindowStyleFlags() & ~juce::ComponentPeer::windowIsResizable;
    }

    void resized() override
    {
        juce::DocumentWindow::resized();
        if (winEdgeResizer_ != nullptr)
        {
            const auto local = getLocalBounds();
            if (winEdgeResizer_->getBounds() != local)
                winEdgeResizer_->setBounds (local);
            if (getIndexOfChildComponent (winEdgeResizer_.get()) != getNumChildComponents() - 1)
                winEdgeResizer_->toFront (false);
        }
    }
   #endif

    // 关闭请求钩子：由 Y2KStandaloneApp 挂载以支持「关闭时最小化到托盘（ui.closeToTray）」；
    // 未挂载时直接走 JUCEApplicationBase::systemRequestedQuit()。
    std::function<void()> onCloseButtonPressed;

    // 最小化状态变化钩子（macOS：从原生全屏最小化后，还原时重新进入原生全屏）
    std::function<void (bool isNowMinimised)> onMinimisationChanged;

    // 窗口重新获得前台焦点钩子（零轮询剪贴板桌搭短口令自动检测）
    std::function<void()> onWindowActivated;

    void activeWindowStatusChanged() override
    {
        juce::DocumentWindow::activeWindowStatusChanged();
        if (isActiveWindow() && onWindowActivated)
            onWindowActivated();
    }

    void minimisationStateChanged (bool isNowMinimised) override
    {
        juce::DocumentWindow::minimisationStateChanged (isNowMinimised);
        if (onMinimisationChanged)
            onMinimisationChanged (isNowMinimised);
    }

    // 用户点击系统任务栏"关闭"/ Alt+F4 / Editor 上的关闭按钮最终都会走这里
    void closeButtonPressed() override
    {
        if (onCloseButtonPressed)
        {
            onCloseButtonPressed();
            return;
        }

        if (auto* app = juce::JUCEApplicationBase::getInstance())
            app->systemRequestedQuit();
    }

    // 重写以消除 ResizableWindow 默认的 4px 边框：本窗口是无边框设计，
    // 所有 UI chrome 由 Editor 内部的 PinkXP 标题栏 + 关闭按钮自行绘制。
    juce::BorderSize<int> getBorderThickness() const override
    {
        return {};
    }

private:
   #if JUCE_WINDOWS
    std::unique_ptr<y2k::winresize::BorderlessEdgeResizer> winEdgeResizer_;
   #endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Y2KMainWindow)
};

// ----------------------------------------------------------
// Y2KStandaloneApp
//   自定义 JUCEApplication：
//     - 构造 StandalonePluginHolder（复用 JUCE 的音频设备/播放管线）
//     - 创建 Y2KMainWindow 并把 Editor setContentOwned 进去
// ----------------------------------------------------------
class Y2KStandaloneApp  : public juce::JUCEApplication,
                         public juce::ChangeListener,
                         public juce::Timer   // 200ms 心跳：Steam 回调泵（RunCallbacks）
{
public:
    static bool supportsLoginLaunch()
    {
       #if defined(Y2K_LIVE_VISUAL_PREVIEW) || defined(Y2K_PETJAM_INTEGRATED)
        return false;
       #else
        return y2k::standalone::isAutostartPlatformSupported();
       #endif
    }

    Y2KStandaloneApp()
    {
        juce::PropertiesFile::Options options;
        options.applicationName = getApplicationName();
       #if (defined(Y2K_LIVE_VISUAL_PREVIEW) || defined(Y2K_PETJAM_INTEGRATED)) && JUCE_WINDOWS
        // Keep the preview from changing the installed program's startup registration.
        ::SetEnvironmentVariableW(L"Y2KM_DISABLE_OS_AUTOSTART", L"1");
        _wputenv_s(L"Y2KM_DISABLE_OS_AUTOSTART",L"1");
       #endif
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
       #if defined(Y2K_PETJAM_INTEGRATED)
        options.folderName          = y2k::profile::previewFolder();
       #elif JUCE_LINUX || JUCE_BSD
        options.folderName          = "~/.config";
       #else
        options.folderName          = "";
       #endif

        appProperties.setStorageParameters (options);
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    bool prepareRoomProfile()
    {
        const auto& options = appProperties.getStorageParameters();
        if (options.getDefaultFile().existsAsFile())
            return true;

        // Import the newest workspace once. Write its settings last, so a
        // failed sidecar copy can be retried without replacing any pets.
        const auto qa = y2k::profile::isQa();
        const auto root = y2k::profile::appDataRoot();
        for (const int revision : { 31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12 })
        {
            const auto id = juce::String (revision);
            const auto old = root.getSiblingFile ("Y2Kmeter_Rooms_R" + id + (qa ? "_QA" : ""));
            const auto prefsFile = old.getChildFile ("Y2Kmeter Rooms R" + id + (qa ? " QA.settings" : ".settings"));
            if (! prefsFile.existsAsFile()) continue;
            const auto xml = juce::XmlDocument::parse (prefsFile);
            if (! xml || ! xml->hasTagName ("PROPERTIES"))
                return false;
            const auto copyOnce = [] (const juce::File& src, const juce::File& dst)
            {
                if (dst.existsAsFile()) return true;
                if (dst.getParentDirectory().createDirectory().failed()) return false;
                juce::TemporaryFile temp (dst);
                return src.copyFileTo (temp.getFile()) && ! dst.exists() && temp.overwriteTargetFileWithTemporary();
            };
            for (const auto* name : { "pet-room.json", "pet-wallet.json", "Y2Kmeter/virtupet_dex.xml",
                                      "Y2Kmeter/module_sticky_backup.settings", "Y2Kmeter/winamp_profile.settings" })
            {
                const auto src = old.getChildFile (name);
                if (src.existsAsFile() && ! copyOnce (src, root.getChildFile (name))) return false;
            }
            return copyOnce (prefsFile, options.getDefaultFile());
        }

        if (! qa)
        {
            auto previous = y2k::profile::appDataRoot().getSiblingFile ("Y2Kmeter_Rooms_R11")
                .getChildFile ("Y2Kmeter Rooms R11.settings");
            if (! previous.existsAsFile())
                previous = y2k::profile::appDataRoot().getSiblingFile ("Y2Kmeter_Rooms_R10")
                    .getChildFile ("Y2Kmeter Rooms R10.settings");
            if (! previous.existsAsFile())
                previous = y2k::profile::appDataRoot().getSiblingFile ("Y2Kmeter_Rooms_R9")
                    .getChildFile ("Y2Kmeter Rooms R9.settings");
            if (! previous.existsAsFile())
                previous = y2k::profile::appDataRoot().getSiblingFile ("Y2Kmeter_Rooms_R8")
                    .getChildFile ("Y2Kmeter Rooms R8.settings");
            if (! previous.existsAsFile())
                previous = y2k::profile::appDataRoot().getSiblingFile ("Y2Kmeter_Rooms_R7")
                    .getChildFile ("Y2Kmeter Rooms R7.settings");
            if (! previous.existsAsFile())
                previous = y2k::profile::appDataRoot().getSiblingFile ("Y2Kmeter_Rooms_R6")
                    .getChildFile ("Y2Kmeter Rooms R6.settings");
            if (auto xml = juce::XmlDocument::parse (previous))
                if (auto* prefs = appProperties.getUserSettings())
                    for (auto* entry : xml->getChildWithTagNameIterator ("VALUE"))
                    {
                        const auto key = entry->getStringAttribute ("name");
                        if (key == "filterState" || key == "ui.themeId" || key == "window.w" || key == "window.h")
                            prefs->setValue (key, entry->getStringAttribute ("val"));
                    }
        }
        return true;
    }
   #endif

    const juce::String getApplicationName() override {
       #if defined(Y2K_PETJAM_INTEGRATED)
        // JUCE also uses this name for its single-instance lock and IPC.
        return y2k::profile::isQa() ? "Y2Kmeter Rooms R32 QA" : "Y2Kmeter Rooms R32";
       #elif defined(Y2K_LIVE_VISUAL_PREVIEW)
        return "Y2Kmeter Live Visuals";
       #else
        return juce::CharPointer_UTF8 (JucePlugin_Name);
       #endif
    }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }

    bool moreThanOneInstanceAllowed() override
    {
        const auto params = getCommandLineParameterArray();

        // Headless AI CLI subcommands (schema/presets/validate/preview/render/help/--version):
        // allow concurrent execution alongside a live desktop Y2Kmeter instance without lock contention.
        if (y2k::cli::isCliCommand (params))
            return true;

        // P02 Round 2：--autostart-steam 仅作为轻量无锁交棒助手（不碰音频/GL/存档），
        // 严禁抢占全局 juceAppLock_Y2Kmeter，彻底杜绝 Steam 重启/冷启自杀竞态！
        if (params.contains (y2k::standalone::kAutostartSteamFlag))
            return true;

        // 导入预设触发的「自重启」会带 --y2k-restart-wait 启动新实例并立刻退出旧实例：
        // 在 JUCE 抢占单实例锁之前短暂等待旧实例完成 shutdown() 释放锁，避免新实例误判退出。
        if (params.contains ("--y2k-restart-wait"))
        {
            juce::InterProcessLock probeLock ("juceAppLock_" + getApplicationName());
            for (int attempt = 0; attempt < 100; ++attempt) // 最多等待 5 秒
            {
                if (probeLock.enter (0))
                {
                    probeLock.exit();
                    break;
                }
                juce::Thread::sleep (50);
            }
        }
        return false;
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        if (shuttingDown_ || bootAborted || mainWindow == nullptr)
            return;

        recordDailyUserInteraction();

       #if JUCE_WINDOWS
        if (y2k::standalone::hasExitWallpaperCliArg (commandLine))
        {
            if (wallpaperModeActive_)
            {
                setWallpaperModeActive (false);
            }
            else
            {
                syncDesktopWallpaperContextMenu (false);
                if (hiddenInTray_ || mainWindow->isMinimised())
                    restoreMainWindowFromTray();
                else
                    bringMainWindowToForeground();
            }
            return;
        }

        if (y2k::standalone::hasWallpaperCliArg (commandLine))
        {
            setWallpaperModeActive (true);
            return;
        }
       #endif

        if (const auto cliBackdrop = y2k::standalone::parseBackdropCliArg (commandLine))
        {
            applyBackdropModeFromExternalTrigger (*cliBackdrop);
            return;
        }

        if (y2k::standalone::hasTestReviewBannerCliArg (commandLine))
        {
            if (hiddenInTray_ || mainWindow->isMinimised())
                restoreMainWindowFromTray();
            if (cachedEditor != nullptr)
                cachedEditor->showSteamReviewBanner (true);
            bringMainWindowToForeground();
            return;
        }

        if (y2k::standalone::hasTestExportVideoCliArg (commandLine))
        {
            const bool neededRestore = hiddenInTray_ || mainWindow->isMinimised();
            if (neededRestore)
                restoreMainWindowFromTray();
            bringMainWindowToForeground();
            if (cachedEditor != nullptr)
                cachedEditor->openExportVideoDialog();
            return;
        }

        if (y2k::standalone::hasTestShareCardCliArg (commandLine))
        {
            const bool neededRestore = hiddenInTray_ || mainWindow->isMinimised();
            if (neededRestore)
                restoreMainWindowFromTray();
            bringMainWindowToForeground();
            if (neededRestore)
            {
                auto alive = aliveFlag_;
                juce::Timer::callAfterDelay (150, [this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire) || shuttingDown_ || cachedEditor == nullptr)
                        return;
                    cachedEditor->openShareCardDialog();
                });
            }
            else if (cachedEditor != nullptr)
            {
                cachedEditor->openShareCardDialog();
            }
            return;
        }

        if (hiddenInTray_)
        {
            restoreMainWindowFromTray();
            return;
        }

       #if JUCE_WINDOWS
        if (wallpaperModeActive_)
        {
            setWallpaperModeActive (false);
            return;
        }
       #endif

        if (mainWindow->isMinimised())
            mainWindow->setMinimised (false);
        mainWindow->setVisible (true);
        if (cachedEditor != nullptr)
            cachedEditor->setAlwaysOnTopActive (cachedEditor->isAlwaysOnTopActive());
        bringMainWindowToForeground();
    }

    // --------------------------------------------------
    // 启动
    // --------------------------------------------------
    void initialise (const juce::String& commandLine) override
    {
        // 0) Headless AI CLI mode: run synchronously with zero windows, zero Steam, zero %APPDATA% writes.
        {
            const auto cliArgs = getCommandLineParameterArray();
            if (y2k::cli::isCliCommand (cliArgs))
            {
                cliMode_    = true;
                bootAborted = true;
                const int rc = y2k::cli::runCli (cliArgs);
                setApplicationReturnValue (rc);
                quit();
                return;
            }
        }

        // 0) 运行时诊断日志：必须放在所有东西之前 —— 现场"一打开就卡死"
        //    时，只有在此之前创建的日志文件才能留下证据。
        //    未开启（默认）时这里只做一次原子判定，无任何文件操作。
        y2k::diag::ensureInitialised();
        y2k::diag::setThreadTag ("UI");
        y2k::diag::setPhase ("App::initialise");
        Y2K_DIAGC ("BOOT", "Y2KStandaloneApp::initialise begin");

        // 0.01) 保护 JUCE 隐藏消息队列窗口免受外部群发 WM_CLOSE（如 Steam 退出）销毁，
        //       防止 QuitMessage / WM_COPYDATA 永久失效导致持锁僵尸进程。
        juceMessageWindowCloseGuard_.attach();

        // 0.03) 卸载清理模式（--clear-jumplist）：清理 Windows 任务栏 Jump List 后静默退出
        //       不创建窗口、不触碰 settings、不初始化 Steam（由 Inno [UninstallRun] 调用）。
        if (y2k::standalone::hasClearJumpListCliArg (commandLine))
        {
            Y2K_DIAGC ("BOOT", "--clear-jumplist requested (uninstall cleanup)");
            bootAborted = true;
            const bool allowShell = ! y2k::standalone::detail::isAutostartDryRunMode();
            y2k::standalone::clearWindowsTaskbarJumpList (allowShell);
           #if JUCE_WINDOWS
            y2k::standalone::unregisterDesktopWallpaperExitContextMenu (allowShell);
           #endif
            setApplicationReturnValue (0);
            quit();
            return;
        }

       #if defined(Y2K_PETJAM_INTEGRATED)
        if (! prepareRoomProfile())
        {
            bootAborted = true;
            setApplicationReturnValue (1);
            juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, getApplicationName(),
                juce::String::fromUTF8 ("无法复制旧版存档。原存档已保留，请检查磁盘空间和读写权限后重试。"),
                nullptr, juce::ModalCallbackFunction::create ([this] (int) { quit(); }));
            return;
        }
       #endif

       #if JUCE_WINDOWS
        // 0.035) 孤立桌面右键「退出壁纸模式」清理兜底：若此前进程被强杀导致注册表残留而当前无运行实例，
        //        点击桌面右键菜单时直接清除注册表项、复位 ui.wallpaperMode=false 并刷新静态壁纸后静默退出。
        if (y2k::standalone::hasExitWallpaperCliArg (commandLine))
        {
            bootAborted = true;
            const bool allowShell = ! y2k::standalone::detail::isAutostartDryRunMode();
            y2k::standalone::unregisterDesktopWallpaperExitContextMenu (allowShell);
            if (auto* settings = appProperties.getUserSettings())
            {
                settings->setValue ("ui.wallpaperMode", false);
                settings->saveIfNeeded();
            }
            y2k::standalone::refreshWindowsDesktopStaticWallpaper();
            setApplicationReturnValue (0);
            quit();
            return;
        }
       #endif

        // 0.04) 识别开机自启与免 Steam 启动参数（--autostart / --autostart-steam / --no-steam）：
        //       · --autostart：无感独立常驻（默认推荐），跳过 SteamAPI，绝不强拉 Steam 客户端、
        //         不霸占好友「正在游戏」状态也不锁死家庭共享；
        //       · --no-steam：显式免 Steam 启动（不触发自启收托盘或禁用焦点）；
        //       · --autostart-steam：随 Steam 启动模式，非阻塞等待/拉起 steam://rungameid/4972120
        //         后静默退出当前引导进程（零窗口闪烁、零 CMD 黑框、零设置污染）。
        launchedViaAutostart_      = y2k::standalone::hasAutostartCommandLineFlag (commandLine);
        launchedViaAutostartSteam_ = y2k::standalone::hasAutostartSteamCommandLineFlag (commandLine);
        launchedWithNoSteam_       = y2k::standalone::hasNoSteamCommandLineFlag (commandLine);
        const auto startupCliBackdrop      = y2k::standalone::parseBackdropCliArg (commandLine);
        const bool startupCliWallpaper     = y2k::standalone::hasWallpaperCliArg (commandLine);
        const bool startupTestReviewBanner = y2k::standalone::hasTestReviewBannerCliArg (commandLine);
        const bool startupTestShareCard    = y2k::standalone::hasTestShareCardCliArg (commandLine);
        const bool startupTestExportVideo  = y2k::standalone::hasTestExportVideoCliArg (commandLine);
        const auto startupExportVideoOut   = y2k::standalone::extractTestExportVideoOutDirCliArg (commandLine);

        // P08 Zero-Pollution Headless CLI Self-Test (--test-export-video-out=<dir>):
        // exports a deterministic 2s 60fps 16:9 demo MP4 without touching real %APPDATA% settings.
        if (startupExportVideoOut.isNotEmpty())
        {
            bootAborted = true;
            juce::File outDir (startupExportVideoOut);
            outDir.createDirectory();
            y2k::video_export::OfflineExportSpec spec;
            spec.format       = y2k::video_export::VideoExportFormat::landscape16x9;
            spec.fps          = 60;
            spec.audio        = y2k::video_export::generateBuiltInDemoTrack (2.0);
            spec.trimStartSec = 0.0;
            spec.trimEndSec   = 2.0;
            spec.outputFile   = outDir.getChildFile ("Y2Kmeter_CLI_SelfTest_16x9_60fps.mp4");
            y2k::video_export::OfflineVideoExporter exporter;
            const auto prog = exporter.runBlocking (spec);
            setApplicationReturnValue (prog.completed ? 0 : 1);
            quit();
            return;
        }

        if (launchedViaAutostartSteam_ && y2k::steam::backendLinked())
        {
            Y2K_DIAGC ("BOOT", "Autostart-Steam lock-free handoff helper started");
            bootAborted = true;
            steamHandoffWaitLockRelease_ = y2k::standalone::hasWaitLockReleaseCommandLineFlag (commandLine);
            steamHandoffElapsedMs_       = 0;
            handleSteamAutostartHandoffTick();
            if (! shuttingDown_)
                steamHandoffTimer_.startTimer (150);
            return;
        }

        // 0.05) Steam 初始化（仅 Steam 版 exe 里有后端）
        //   · 默认构建 / VST3：backendLinked() == false → initialise() 立刻返回
        //     false，不产生任何 Steam 调用，也没有任何 Steam DLL 依赖（C1）。
        //   · v3.7.1 免 Steam 直启策略：直接双击 exe / 桌面 .lnk / 任务栏固定图标 / --autostart / --no-steam
        //     均跳过 Steam 初始化（不拉起 Steam、不占正在游戏、关 Steam 不牵连退出）；
        //     仅由 Steam 客户端拉起（SteamAppId/SteamGameId == 4972120）或开发目录存在 steam_appid.txt
        //     时才连接 SteamAPI_Init()。
        const bool steamReady = y2k::steam::initialise (launchedViaAutostart_ || launchedWithNoSteam_);
        if (! steamReady && y2k::steam::restartRequested())
        {
            Y2K_DIAGC ("BOOT", "Steam requested restart via client -> quit this process");
            // 若本次冷启动是由任务栏 Jump List 携带 --backdrop=<mode> 触发，落盘一次性交棒键，
            // 让 Steam 拉起的真实例在启动时立刻进入对应背景模式。
            if (startupCliWallpaper)
            {
                if (auto* settings = appProperties.getUserSettings())
                    y2k::standalone::persistPendingCliWallpaper (*settings);
            }
            else if (startupCliBackdrop.has_value())
            {
                if (auto* settings = appProperties.getUserSettings())
                    y2k::standalone::persistPendingCliBackdrop (*settings, *startupCliBackdrop);
            }
            // 标记"初始化被中止"：此时窗口 / Editor / processor 都还不存在，
            //   shutdown() 里那条 persistAllSettings() 会访问 cachedEditor，
            //   必须跳过（什么都不该写，本次进程本来就要被新实例取代）。
            bootAborted = true;
            setApplicationReturnValue (0);
            quit();
            return;
        }
        Y2K_DIAGC ("BOOT", juce::String ("steam backend=")
                               + (y2k::steam::backendLinked() ? "1" : "0")
                               + " ready=" + (steamReady ? "1" : "0"));

       #ifdef Y2K_ENABLE_LOGGING
        // 0.5) 挂载运行时日志文件：Windows GUI 程序无控制台，stderr 不可见，
        //      把所有 Y2K_LOG 输出落盘到 exe 目录下的固定 txt，
        //      便于在 RelWithDebInfo 构建中定位 Milkdrop 等模块的运行时问题。
        //      每次启动覆盖旧日志。仅在 Y2K_ENABLE_LOGGING 下编译。
        {
            const auto logFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                     .getParentDirectory()
                                     .getChildFile ("Y2Kmeter_debug.log");
            logFile.deleteFile();  // 覆盖旧日志，避免无限增长
            runtimeFileLogger = std::make_unique<juce::FileLogger> (logFile,
                                                                     "Y2Kmeter debug log",
                                                                     0);
            juce::Logger::setCurrentLogger (runtimeFileLogger.get());
            Y2K_LOG ("[Y2KStandaloneApp] runtime log file=" + logFile.getFullPathName());
        }
       #endif

        // 1) 创建音频 + 插件宿主
        Y2K_LOG ("[boot] creating pluginHolder...");
       #if JUCE_WINDOWS || JUCE_MAC
        // The Mac Standalone also starts with zero channels. Opening a saved
        // input device here would request microphone access before we even
        // know whether the user wants system audio.
        // Windows Standalone 三路音频源（系统输出回环 / 定向程序回环 / 默认麦克风输入）均由
        //   WasapiLoopbackCapture 后台常驻 Pro-Audio 线程统一承载，无需在 UI 主线程由 JUCE
        //   AudioDeviceManager 同步执行 1400+ 次 WASAPI IsFormatSupported 探测与输出流开闭。
        //   若存档中含有跨平台 Steam Auto-Cloud 同步的 audioSetup（供 macOS 使用），先暂存保护。
        preservedCloudAudioSetupXml_ = getUserSettings().getXmlValue ("audioSetup");
        if (preservedCloudAudioSetupXml_ != nullptr)
            getUserSettings().removeValue ("audioSetup");

        pluginHolder = std::make_unique<juce::StandalonePluginHolder> (
            appProperties.getUserSettings(),   // 设置持久化（filterState 等）
            false,                             // takeOwnershipOfSettings
            juce::String{},                    // preferredDefaultDeviceName
            nullptr,                           // preferredSetupOptions
            juce::Array<juce::StandalonePluginHolder::PluginInOuts> { juce::StandalonePluginHolder::PluginInOuts { 0, 0 } },
            false                              // shouldAutoOpenMidiDevices
        );

        if (preservedCloudAudioSetupXml_ != nullptr)
            getUserSettings().setValue ("audioSetup", preservedCloudAudioSetupXml_.get());

        pluginHolder->deviceManager.closeAudioDevice();
        holderCallbackDetached = true;
        if (auto* bootProc = pluginHolder->processor.get())
            bootProc->prepareToPlay (48000.0, 480);
       #else
        pluginHolder = std::make_unique<juce::StandalonePluginHolder> (
            appProperties.getUserSettings(),   // 设置持久化
            false,                             // takeOwnershipOfSettings
            juce::String{},                    // preferredDefaultDeviceName
            nullptr,                           // preferredSetupOptions
            juce::Array<juce::StandalonePluginHolder::PluginInOuts>{},
            false                              // shouldAutoOpenMidiDevices
        );
       #endif
        Y2K_LOG ("[boot] pluginHolder created");

        // 1.0) 关键：关闭 JUCE Standalone 默认的"静音输入"开关
        //      StandalonePluginHolder 为了"防新手把麦克风 → 扬声器的反馈"，首次启动时把
        //      shouldMuteInput 默认置 true（桌面端 isInterAppAudioConnected() == false → !false = true）。
        //      后果：即便你选了任何输入设备，JUCE audio callback 在 line 563 会把
        //      inputChannelData 硬替换成零 buffer → processBlock 始终收到全 0 →
        //      AnalyserHub 没有信号，所有模块像死的一样。
        //      我们这边 Processor 已经在 processBlock 里强制清空输出 buffer（杜绝回放），
        //      不再需要这层"保险"，所以这里强制关掉。
        //      同时显式写原子 muteInput（shouldMuteInput 是 UI Value，通过 valueChanged
        //      异步写 muteInput；在第一次回调到来前我们直接写原子位以绝后患）。
        pluginHolder->shouldMuteInput.setValue (false);
        pluginHolder->muteInput.store (false);

        // 1.05) 云存档安全网：校验 settings 里的 audioSetup
        //       Auto-Cloud 会把 %APPDATA%\Y2Kmeter\*.settings 从别的机器同步过来，
        //       其中的 audioOutputDeviceName 是**具体设备名**（如「扬声器 (Volt 1)」），
        //       目标机器很可能没有该设备。
        //       JUCE 自身在打开失败时会回退到默认设备（不会弹窗、不会崩），
        //       但回退后的真实设备名不会立刻写回 settings —— 崩溃 / 强杀后
        //       下次启动又要再回退一遍。这里在设备已打开之后对账并静默修正。
        //       ★ 对非云存档用户同样有收益：换声卡 / 拔设备后不再静默失声。
        reconcileAudioSetupAfterRestore();

        // 1.06) 成就会话：读入跨会话累计值（运行时长 / 见过的预设），
        //       并补一次"初次启动"成就（unlock 幂等，离线没记上的会在下次补上）。
        y2k::ach::attach (getUserSettings());
        y2k::ach::reportFirstBoot();

        // 1.07) 检测首启状态、系统自启动真实态与 Steam 独立启动日（老用户温和邀评资格，非 Steam 静默跳过）
        {
            auto& s = getUserSettings();
           #if defined(Y2K_PETJAM_INTEGRATED)
            s.setValue ("ui.firstRunCompleted", true);
           #endif
            const bool hasFirstRunKey = s.containsKey ("ui.firstRunCompleted");
            const bool firstRunKeyVal = s.getBoolValue ("ui.firstRunCompleted", false);
            const bool hadExistingUserSettings = s.containsKey ("filterState")
                                              || s.containsKey ("ui.themeId")
                                              || s.containsKey ("window.w")
                                              || s.containsKey ("settings.schemaVersion");
            firstRunCompleted_ = y2k::onboarding::resolveFirstRunCompleted (
                hasFirstRunKey, firstRunKeyVal, hadExistingUserSettings, false);
            if (! hasFirstRunKey && firstRunCompleted_)
            {
                // 存量老用户升级迁移：立刻落盘 ui.firstRunCompleted=true，永不被首启向导误弹打扰
                s.setValue ("ui.firstRunCompleted", true);
                s.saveIfNeeded();
            }

            autostartLaunchMode_ = y2k::standalone::autostartLaunchModeFromString (
                s.getValue (y2k::standalone::kKeyAutostartLaunchMode, "desktop"));
            steamAutostartMode_ = y2k::standalone::steamAutostartModeFromString (
                s.getValue (y2k::standalone::kKeySteamAutostartMode, "resident"));
            autostartUserOptOut_       = s.getBoolValue (y2k::standalone::kKeyAutostartUserOptOut, false);
            autostartInstallerApplied_ = s.getBoolValue (y2k::standalone::kKeyAutostartInstallerApplied, false);
            jumpListSignature_         = s.getValue (y2k::standalone::kKeyJumpListSignature, {});
            autoPowerSave_    = s.getBoolValue ("ui.autoPowerSave", true);
            windowSizeLocked_ = s.getBoolValue ("ui.windowSizeLocked", false);

            // 清理已退役的旧键（Auto-Wake / 桌面贴底模式 / 重型 OBS 扩展），防止老配置残留
            bool cleanedRetired = false;
            for (const char* retiredKey : { "ui.pinToDesktop",
                                            "ui.autoWakeOnMusic", "ui.autoWakeTimeoutSec",
                                            "ui.obsOverlayMode", "ui.obsPreferredBackdrop",
                                            "ui.obsPreferredResolution", "ui.obsLocalExportEnabled",
                                            "ui.obsWebSocketEnabled", "ui.obsWebSocketPort" })
            {
                if (s.containsKey (retiredKey))
                {
                    s.removeValue (retiredKey);
                    cleanedRetired = true;
                }
            }
            if (cleanedRetired)
                s.saveIfNeeded();

            if (supportsLoginLaunch())
            {
                const bool currentOsEnabled        = y2k::standalone::isLaunchAtLoginEnabled();
                const bool defaultAutostartAllowed = y2k::standalone::isDefaultAutostartAllowedByMachineRegistry();
                const auto effectiveSteamMode      = y2k::steam::backendLinked()
                                                         ? steamAutostartMode_
                                                         : y2k::standalone::SteamAutostartMode::resident;
                const auto action = y2k::standalone::resolveStartupAutostartAction (
                    defaultAutostartAllowed, autostartUserOptOut_, autostartInstallerApplied_, currentOsEnabled);

                if (action == y2k::standalone::StartupAutostartAction::enableForUser)
                {
                    autostartEnabled_ = y2k::standalone::setLaunchAtLoginEnabled (true, effectiveSteamMode);
                    autostartInstallerApplied_ = true;
                    s.setValue (y2k::standalone::kKeyAutostartInstallerApplied, true);
                    s.setValue ("ui.autostartEnabled", autostartEnabled_);
                    s.saveIfNeeded();
                }
                else if (! defaultAutostartAllowed && ! autostartInstallerApplied_)
                {
                    autostartInstallerApplied_ = true;
                    s.setValue (y2k::standalone::kKeyAutostartInstallerApplied, true);
                    s.saveIfNeeded();
                    autostartEnabled_ = currentOsEnabled;
                }
                else if (action == y2k::standalone::StartupAutostartAction::disableForUser)
                {
                    const bool removed = y2k::standalone::setLaunchAtLoginEnabled (false, effectiveSteamMode);
                    autostartEnabled_ = ! removed && y2k::standalone::isLaunchAtLoginEnabled();
                    s.setValue ("ui.autostartEnabled", autostartEnabled_);
                    s.saveIfNeeded();
                }
                else
                {
                    autostartEnabled_ = currentOsEnabled;
                    if (autostartEnabled_ && ! y2k::standalone::detail::isAutostartDryRunMode())
                        y2k::standalone::setLaunchAtLoginEnabled (true, effectiveSteamMode);
                }
            }
            else
            {
                autostartEnabled_ = false;
            }

            if (y2k::steam::backendLinked())
            {
                const auto today = y2k::review::formatLocalCalendarDay (juce::Time::getCurrentTime());
                steamDistinctActiveDays_ = y2k::review::recordStandaloneLaunchCalendarDay (s, today);
                lastRecordedSteamDay_    = today;
                steamReviewPromptShown_  = s.getBoolValue (y2k::review::kKeyReviewPromptShown, false);
                s.saveIfNeeded();
            }
        }

        // 1.1) 防止 processor 的输出回路造成反馈：Holder 默认把 processor 的输出直接送回
        //      默认扬声器。我们用 muteInput=true 让 Holder 静音"送进 processor 的输入"，
        //      同时 Processor::processBlock 里也已显式清空所有输出 buffer → 双保险：
        //      扬声器/耳机不会再接收到 processor 产生的任何声音（防止 loopback 模式下的循环）。
        //      注：这里 shouldMuteInput 影响的是"喂给 processor 的 input buffer"，
        //         我们真正依赖的其实是 Processor::processBlock 的输出清零；muteInput 同时
        //         开启可避免 AudioDeviceManager 的硬件输入被 Player 回灌到 processor。
        //         —— 但普通模式下我们仍要走硬件输入 → 不能全局 mute。
        //      折中：保持 shouldMuteInput=false（默认），依赖 Processor 输出清零来断反馈。

        // 1.15) 恢复上次选择的 UI 主题（PinkXP ThemeId）
        //       · 必须在 createEditor() 之前应用：否则 Editor 构造里所有子组件会先
        //         用默认 blackPink 配色构建一遍，再被主题订阅回调刷新——中间会有一
        //         帧明显的"先粉后变色"，且部分缓存（LookAndFeel ColourScheme 等）
        //         以构造时的配色固化后需要额外 sendLookAndFeelChange 才能彻底刷新。
        //       · settings 里存整数（强转 ThemeId），缺键/越界兜底为 blackPink。
        //       · ThemeId 枚举的数值顺序不会被动（新主题追加到末尾），因此存值稳定。
        //       · 调色板重构：先恢复"我的主题库"，再恢复当前主题；
        //         custom 优先按新格式（ui.customSpec 分享码）完整恢复，
        //         旧存档回退双色迁移（R20）。
        {
            Y2K_LOG ("[boot] 1.15 theme restore begin");

            // 颜色存档独立（v2.9.9 补充）：
            //   ① 先读用户级的独立主题库文件（Y2Kmeter.themeLibrary.xml）——
            //      这是用户自己创建的颜色主题的家，与任何 .settings 存档无关；
            //   ② 再把当前 settings 里的 ui.themeLibrary **合并**进来 ——
            //      Load 进来的存档若带额外主题，一并加入；若不带，则用户已有
            //      主题原样保留（旧版本用户第一次升级也靠这一步完成迁移）。
            auto& themeLib = PinkXP::ThemeLibrary::instance();
            themeLib.ensureLoadedFromLibraryFile();
            themeLib.mergeFromSettings (&getUserSettings());
            Y2K_LOG ("[boot] themeLib loaded (" + juce::String (themeLib.size()) + " themes)");

            const int savedThemeRaw = getUserSettings()
                .getIntValue ("ui.themeId", (int) PinkXP::ThemeId::blackPink);
            Y2K_LOG ("[boot] savedThemeRaw=" + juce::String (savedThemeRaw));

            if (savedThemeRaw == (int) PinkXP::ThemeId::custom)
            {
                auto& s = getUserSettings();

                // 新格式：完整 ThemeSpec 分享码 + 名字
                const juce::String specCode = s.getValue ("ui.customSpec", {});
                Y2K_LOG ("[boot] customSpec=" + (specCode.isEmpty() ? juce::String("<empty>") : specCode));
                y2kpal::ThemeSpec spec;
                if (specCode.isNotEmpty() &&
                    y2kpal::ThemeSpec::fromShareCode (specCode.toStdString(), spec))
                {
                    const juce::String name =
                        s.getValue ("ui.customThemeName", "Custom");
                    PinkXP::applyThemeFromSpec (spec, name);
                    Y2K_LOG ("[boot] custom theme restored from spec");
                }
                else
                {
                    // 旧存档迁移：双色 fit 成 ThemeSpec（内部走 OKLCH 生成器）
                    const juce::Colour primary =
                        juce::Colour::fromString (s.getValue ("ui.customPrimary", "ffec4d85"));
                    const juce::Colour secondary =
                        juce::Colour::fromString (s.getValue ("ui.customSecondary", "ffffffff"));
                    Y2K_LOG ("[boot] migrating legacy custom: " + primary.toString() + "/" + secondary.toString());
                    PinkXP::applyCustomTheme (primary, secondary);
                    Y2K_LOG ("[boot] legacy custom migrated");
                }
            }
            else
            {
                const auto& themes = PinkXP::getAllThemes();
                PinkXP::ThemeId targetId = PinkXP::ThemeId::blackPink;
                for (const auto& t : themes)
                {
                    if ((int) t.id == savedThemeRaw) { targetId = t.id; break; }
                }

                // 官方预设的装饰覆盖（桌面纹理 / 标题图标；缺键 / -1 = 预设原样）
                {
                    auto& s = getUserSettings();
                    const int pat = s.getIntValue ("ui.presetPattern", -1);
                    PinkXP::restorePresetDecor (targetId, pat, s.getIntValue ("ui.presetIcon", -1));
                }

                PinkXP::applyTheme (targetId);
                Y2K_LOG ("[boot] preset theme applied");
            }

            // 视觉风格 + 背景模式（100% 正交；兼容旧存档 ui.skinId=7 遗留绿幕值）
            {
                auto& s = getUserSettings();
                const int  rawSkin     = s.getIntValue ("ui.skinId", (int) PinkXP::SkinId::pixelClassic);
                PinkXP::restoreThemeIconMode (s.getIntValue ("ui.followThemeIcon", -1), true);
                PinkXP::restoreSavedSkin (rawSkin, s.getIntValue ("ui.pixelVariant", 0),
                                          s.getIntValue ("ui.metalVariant", 0));
                // 背景模式不落盘：每次启动一律回到基础默认模式（非绿幕 Normal），
                //   旧存档残留的 ui.backdropMode 直接忽略，并在下次 persistAllSettings() 时被清除。
                PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
                const double savedOpacity = s.getDoubleValue ("ui.transparentOpacity", 1.0);
                PinkXP::setTransparentOpacity ((float) savedOpacity);
                clickThroughDialogMuted_ = s.getBoolValue ("ui.clickThroughHintMuted", false);
                clickThroughHintDue_     = s.getBoolValue ("ui.clickThroughHintDue", false);

                // 7 天未打开软件检测：即使之前勾选了「不再提示」，超过 7 天未启动时下次进入透明穿底仍会再次提醒
                const juce::int64 nowMs = juce::Time::currentTimeMillis();
                const juce::int64 prevActiveMs = s.getValue ("ui.lastActiveTimestampMs", {}).getLargeIntValue();
                if (prevActiveMs > 0 && nowMs > prevActiveMs
                    && (nowMs - prevActiveMs) >= kClickThroughReappearAfterMs)
                {
                    if (clickThroughDialogMuted_)
                    {
                        clickThroughHintDue_ = true;
                        s.setValue ("ui.clickThroughHintDue", true);
                    }
                }
                lastActiveTimestampMs_ = nowMs;
                s.setValue ("ui.lastActiveTimestampMs", juce::String (lastActiveTimestampMs_));
                s.saveIfNeeded();
            }
            Y2K_LOG ("[boot] 1.15 theme restore done");
            const bool pendingCliWallpaper = y2k::standalone::consumePendingCliWallpaper (getUserSettings());
            const auto pendingCliBackdrop  = y2k::standalone::consumePendingCliBackdrop (getUserSettings());
            const auto effectiveStartupBackdrop = startupCliBackdrop.has_value()
                                                      ? startupCliBackdrop
                                                      : pendingCliBackdrop;
            const bool savedWallpaperPref = getUserSettings().getBoolValue ("ui.wallpaperMode", false);
            startupEnterWallpaperMode_ = (startupCliWallpaper || pendingCliWallpaper)
                                      || (savedWallpaperPref && ! effectiveStartupBackdrop.has_value());
           #if JUCE_WINDOWS
            if (! startupEnterWallpaperMode_)
                y2k::standalone::unregisterDesktopWallpaperExitContextMenu (
                    ! y2k::standalone::detail::isAutostartDryRunMode());
           #endif
            if (! startupEnterWallpaperMode_ && effectiveStartupBackdrop.has_value())
                PinkXP::applyBackdropMode (*effectiveStartupBackdrop);
        }

        // 1.2) 关键：在 createEditor 之前把上一次保存的 plugin state 恢复到 Processor。
        //      StandalonePluginHolder::reloadPluginState() 会读 settings 里的 "filterState"
        //      并调 processor->setStateInformation() → 反序列化 savedLayoutXml。
        //      只有这样 Editor 构造里的 loadInitialModules() 才能读到 savedLayoutXml，
        //      走"恢复上次布局"分支而不是默认瀑布布局。
        pluginHolder->reloadPluginState();

        // 2) 构建无边框窗口
        //    · Windows：始终保持 mainWindow->setOpaque(true)（不走慢速 CPU UpdateLayeredWindow），
        //      透明 / 透明穿底模式通过 DirectComposition (WGL_NV_DX_interop + DXGI_ALPHA_MODE_PREMULTIPLIED)
        //      + DwmEnableBlurBehindWindow 实现 60-240 FPS 硬件 OpenGL 真透明且彻底根治各显卡驱动黑底；
        //    · macOS：透明模式在 addToDesktop 前置 non-opaque + transparentBlack 走 CoreAnimation 透明。
        const bool bootTransparent = PinkXP::isTransparentBackdrop();
        mainWindow = std::make_unique<Y2KMainWindow> (
            getApplicationName(),
            bootTransparent ? juce::Colours::transparentBlack : juce::Colours::black);
       #if JUCE_WINDOWS
        mainWindow->setOpaque (true);
       #else
        mainWindow->setOpaque (! bootTransparent);
       #endif

        // 3) 取插件自己的 Editor 作为窗口内容
        //    关键：使用 setContentNonOwned —— 由本 App 管理 editor 的生命周期。
        //    因为 AudioProcessorEditor 析构时会断言 processor.getActiveEditor() != this，
        //    必须在 delete editor 之前显式调用 processor->editorBeingDeleted(editor)
        //    让 processor 清掉它内部的 activeEditor 指针。
        if (auto* proc = pluginHolder->processor.get())
        {
            Y2K_DIAGC ("BOOT", "createEditorIfNeeded begin (含 GL 上下文 attach)");
            const double diagEditorStartMs = juce::Time::getMillisecondCounterHiRes();
            auto* createdEditor = proc->createEditorIfNeeded();
            Y2K_DIAGC ("BOOT", juce::String ("createEditorIfNeeded done | ")
                                   + juce::String (juce::Time::getMillisecondCounterHiRes() - diagEditorStartMs, 1)
                                   + "ms ok=" + (createdEditor != nullptr ? "1" : "0"));

            if (auto* editor = createdEditor)
            {
                Y2K_DIAGC ("BOOT", juce::String ("editor bounds=")
                                       + juce::String (editor->getWidth()) + "x"
                                       + juce::String (editor->getHeight()));
                pluginEditor.reset (editor);
                mainWindow->setContentNonOwned (editor, /*resizeToFit*/ true);

                // 4) 先提供默认音源及已保存的选择，延迟到打开子菜单再枚举设备或程序。
                if (auto* y2kEditor = dynamic_cast<Y2KmeterAudioProcessorEditor*> (editor))
                {
                    cachedEditor = y2kEditor;
                    // 启动几何恢复保护：在 restoreMainWindowBounds / addToDesktop /
                    //   callAsync(restorePseudoFullScreen + setChromeVisible) 全部落地之前，
                    //   禁止 workspace 把大屏/全屏布局按过渡小画布（如 preFullScreenBounds
                    //   或默认 960×640）夹紧到左上角。
                    cachedEditor->beginStartupWindowRestore();
                    populateAudioSources (*y2kEditor);

                    y2kEditor->onAudioSourceChanged = [this](const juce::String& sourceId, bool)
                    {
                       #if JUCE_MAC
                        if (sourceId == "mac:settings" || sourceId == "mac:retry")
                        {
                            if (sourceId == "mac:settings")
                            {
                                macAccess.watch();
                                juce::URL ("x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture")
                                    .launchInDefaultBrowser();
                            }
                            else
                            {
                                handleAudioSourceChanged ("loopback:default");
                            }
                            if (cachedEditor != nullptr)
                                syncDropdownToCurrentDevice (*cachedEditor);
                            return;
                        }
                       #endif
                        handleAudioSourceChanged (sourceId);
                        // The combined panel leaves the previous selection intact until this callback.
                        if (cachedEditor != nullptr)
                            syncDropdownToCurrentDevice (*cachedEditor);
                    };

                    // 设备和程序的查询都可能阻塞消息线程。只刷新将要显示的列表。
                    y2kEditor->onAudioSourceListRequested = [this](const juce::String& menuName)
                    {
                        if (menuName.isEmpty() || menuName == kAppSubmenuName)
                            appTargets = appaudio::listCapturableApps();
                        if (menuName.isEmpty() || menuName == ModuleWorkspace::kMicSourceMenu)
                            inputDevices = WasapiLoopbackCapture::listEndpoints (true);
                        if (menuName.isEmpty() || menuName == ModuleWorkspace::kOutputSourceMenu)
                            outputDevices = WasapiLoopbackCapture::listEndpoints (false);
                        if (cachedEditor != nullptr)
                            populateAudioSources (*cachedEditor);
                    };

                    // 预设 Save/Load —— 由 ModuleWorkspace 的 Save/Load 按钮触发，
                    //   Editor 透传过来。真正的 settings 文件读写只能在 Standalone App
                    //   这边做（PropertiesFile 的 storage 参数归这里持有）。
                    y2kEditor->onSaveSettingsRequested = [this](juce::File dest)
                    {
                        handleExportSettings (dest);
                    };
                    y2kEditor->onLoadSettingsRequested = [this](juce::File src)
                    {
                        handleImportSettings (src);
                    };

                    // 系统托盘钩子（仅 Standalone 挂载；VST3/AU 保持为空）
                    y2kEditor->onMinimizeRequested = [this]()
                    {
                        hideMainWindowToTray();
                    };
                    y2kEditor->onCloseRequested = [this]()
                    {
                        handleWindowCloseRequested();
                    };
                    y2kEditor->onShowMainWindowRequested = [this]()
                    {
                        restoreMainWindowFromTray();
                    };
                    y2kEditor->configureSystemSettings = [this] (GlobalSettings& panel)
                    {
                        connectDesktopSettings (panel);
                    };
                    y2kEditor->isMinimizeToTrayEnabled = [this]()
                    {
                        return minimizeToTray_;
                    };
                    y2kEditor->isCloseToTrayEnabled = [this]()
                    {
                        return closeToTray_;
                    };
                    y2kEditor->isClosePromptEnabled = [this]()
                    {
                        return ! closePromptMuted_;
                    };
                    y2kEditor->onFloatingWindowsChanged = [this](int count)
                    {
                        handleFloatingWindowsChanged (count);
                    };
                    y2kEditor->onVirtuPetTrayStateChanged = [this] (bool hiddenToTray)
                    {
                        if (shuttingDown_)
                            return;
                        if (hiddenToTray)
                        {
                            pendingClosePromptAfterFloatingExit_ = false;
                        }
                        else
                        {
                            virtuPetHiddenTogetherWithMain_ = false;
                        }
                        refreshTrayTooltip();
                    };
                    y2kEditor->onMilkdropPresenceChanged = [this]()
                    {
                        handlePowerThrottleTick();
                    };
                    y2kEditor->onCtrlPShortcutPressed = [this]()
                    {
                        handleCtrlPToggleClickThrough (false);
                    };
                    y2kEditor->onUserInteractionExitPowerSave = [this]()
                    {
                        if (shuttingDown_)
                            return;
                        powerThrottleController_.reset();
                        refreshTrayTooltip();
                    };
                   #if JUCE_WINDOWS
                    y2kEditor->isWallpaperModeQuery = [this]()
                    {
                        return wallpaperModeActive_;
                    };
                    y2kEditor->onWallpaperModeRequested = [this] (bool wantWallpaper)
                    {
                        recordDailyUserInteraction();
                        setWallpaperModeActive (wantWallpaper);
                    };
                    y2kEditor->onSelectBackdropFromEditorUi = [this] (PinkXP::BackdropMode mode)
                    {
                        recordDailyUserInteraction();
                        if (wallpaperModeActive_)
                            setWallpaperModeActive (false, mode);
                        else
                            PinkXP::applyBackdropMode (mode);
                    };
                   #endif
                    if (supportsLoginLaunch())
                    {
                        y2kEditor->onAutostartPreferenceChanged = [this] (bool enabled)
                        {
                            setAutostartPreference (enabled);
                        };
                    }
                    y2kEditor->onOnboardingCompletedOrSkipped = [this]()
                    {
                        if (shuttingDown_)
                            return;
                        firstRunCompleted_ = true;
                        auto& s = getUserSettings();
                        s.setValue ("ui.firstRunCompleted", true);
                        s.saveIfNeeded();
                        evaluateSteamReviewBannerEligibility();
                    };
                    y2kEditor->onSteamReviewBannerAction = [this] (bool clickedReview)
                    {
                        handleSteamReviewBannerAction (clickedReview);
                    };
                    y2kEditor->onRelaunchViaSteamRequested = [this]()
                    {
                        if (shuttingDown_)
                            return;
                        // 先启动无锁交棒助手（等待本进程完全退出释放 juceAppLock_Y2Kmeter 后再触发 steam://），
                        // 彻底消灭单实例锁自杀竞态！
                        const auto exePath = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                                 .getFullPathName();
                        if (! y2k::standalone::spawnDetachedSteamHandoffHelper (exePath, /*waitLockRelease=*/true))
                            y2k::standalone::launchViaSteamClientUri();
                        requestRealQuit();
                    };
                    y2kEditor->setWindowSizeLocked (windowSizeLocked_);
                    y2kEditor->onWindowSizeLockedChanged = [this] (bool locked)
                    {
                        if (shuttingDown_)
                            return;
                        windowSizeLocked_ = locked;
                        auto& s = getUserSettings();
                        s.setValue ("ui.windowSizeLocked", windowSizeLocked_);
                        s.saveIfNeeded();
                        if (windowSizeLocked_)
                        {
                            // OBS 采集锁定时立刻解除节能冻结/降帧，防止采集黑屏或掉帧
                            resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
                        }
                        refreshTrayTooltip();
                    };
                    mainWindow->onCloseButtonPressed = [this]()
                    {
                        handleWindowCloseRequested();
                    };
                   #if JUCE_WINDOWS
                    if (auto* resizer = mainWindow->getWinEdgeResizer())
                    {
                        resizer->getAllowedEdgesMask = [this]() -> int
                        {
                            if (shuttingDown_ || cachedEditor == nullptr)
                                return y2k::winresize::kNone;
                            if (cachedEditor->isPseudoFullScreen()
                                || cachedEditor->isWindowSizeLocked()
                                || cachedEditor->isUserResizeGateBlockedForTest())
                                return y2k::winresize::kNone;
                            if (cachedEditor->isStickModeActive())
                            {
                                // Stick 吸附条仅允许拖动内侧自由边（顶吸附拖底边 / 底吸附拖顶边 / 左吸附拖右边 / 右吸附拖左边）
                                switch (cachedEditor->getStickEdgeForResize())
                                {
                                    case 0:  return y2k::winresize::kBottom;
                                    case 1:  return y2k::winresize::kTop;
                                    case 2:  return y2k::winresize::kRight;
                                    case 3:  return y2k::winresize::kLeft;
                                    default: return y2k::winresize::kNone;
                                }
                            }
                            return y2k::winresize::kAll;
                        };
                        resizer->isPointExcluded = [this] (juce::Point<int> ptInMainWindow) -> bool
                        {
                            if (cachedEditor == nullptr)
                                return false;
                            const auto ptInEditor = cachedEditor->getLocalPoint (mainWindow.get(), ptInMainWindow);
                            return cachedEditor->isPointOnWindowChromeButton (ptInEditor);
                        };
                        resizer->onResizeStarted = [this]()
                        {
                            if (! shuttingDown_ && cachedEditor != nullptr)
                            {
                                resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
                                cachedEditor->beginInteractiveWindowResize();
                            }
                        };
                        resizer->onResizeEnded = [this]()
                        {
                            if (! shuttingDown_ && cachedEditor != nullptr)
                                cachedEditor->endInteractiveWindowResize();
                        };
                        y2kEditor->onBeforeVBlankFlushResize = [this]() -> bool
                        {
                            if (shuttingDown_ || mainWindow == nullptr)
                                return false;
                            if (auto* r = mainWindow->getWinEdgeResizer())
                                return r->flushPendingDragResize();
                            return false;
                        };
                        y2kEditor->onExternalVBlankPacingChanged = [this] (bool active)
                        {
                            if (shuttingDown_ || mainWindow == nullptr)
                                return;
                            if (auto* r = mainWindow->getWinEdgeResizer())
                                r->setExternalVBlankPacing (active);
                        };
                        if (auto* y2kProc = dynamic_cast<Y2KmeterAudioProcessor*> (proc))
                            resizer->setExternalVBlankPacing (y2kProc->getAnalyserHub().isUsingExternalFrameClock());
                    }
                   #endif
                   #if JUCE_MAC
                    y2kEditor->onWindowGeometryChangeRequested = [this]()
                    {
                        pseudoFsForBackdrop_ = false;
                        cancelBackdropFullScreenTransition();
                    };
                    y2kEditor->onMinimiseToDockRequested = [this]()
                    {
                        minimiseMainWindowToDock();
                    };
                    mainWindow->onMinimisationChanged = [this] (bool isNowMinimised)
                    {
                        handleMainWindowMinimisationChanged (isNowMinimised);
                        refreshTrayTooltip();
                    };
                   #else
                    mainWindow->onMinimisationChanged = [this] (bool isNowMinimised)
                    {
                        if (! isNowMinimised && ! shuttingDown_)
                        {
                            auto alive = aliveFlag_;
                            juce::MessageManager::callAsync ([this, alive]()
                            {
                                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                                    return;
                                syncBackdropWindowMode (false, /*forceReapply=*/true);
                                if (cachedEditor != nullptr)
                                {
                                    cachedEditor->repaint();
                                    cachedEditor->RequestGlFrame();
                                }
                            });
                        }
                        refreshTrayTooltip();
                    };
                    #endif

                    mainWindow->onWindowActivated = [this]()
                    {
                        if (! shuttingDown_ && cachedEditor != nullptr)
                        {
                            resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
                            refreshTrayTooltip();
                            cachedEditor->checkClipboardForDeskShortCode();
                        }
                    };

                    minimizeToTray_   = getUserSettings().getBoolValue ("ui.minimizeToTray",   false);
                    closeToTray_      = getUserSettings().getBoolValue (kCloseToTrayKey,       kCloseToTrayDefault);
                    closePromptMuted_ = getUserSettings().getBoolValue ("ui.closePromptMuted", false);
                   #if JUCE_MAC || defined(Y2K_PETJAM_INTEGRATED)
                    // macOS 和 PetJam 体验版直接关闭，不弹收起提示。
                    closeToTray_      = false;
                    closePromptMuted_ = true;
                   #endif
                    trayHintShown_         = getUserSettings().getBoolValue ("ui.trayHintShown",         false);
                    winampTrayHintShown_   = getUserSettings().getBoolValue ("ui.winampTrayHintShown",   false);
                    wallpaperHintShown_    = getUserSettings().getBoolValue ("ui.wallpaperHintShown",    false);
                    closeWithPetPref_      = y2k::standalone::closeWithPetPrefFromString (
                        getUserSettings().getValue ("ui.closeWithPetAction", "ask").toStdString());

                    // 监听 AudioDeviceManager 变化（包括外部 Options 面板、
                    //   热插拔等）→ 自动刷新下拉框内容与选中项
                    if (pluginHolder != nullptr)
                        pluginHolder->deviceManager.addChangeListener (this);

                   #if ! JUCE_WINDOWS
                    // 非 Windows 下的 "Output" 语义通过"虚拟回环输入设备"实现
                    // （BlackHole / Loopback / Soundflower / VB-Cable ...）
                    // 读取上次命中的设备名，切换时优先复用。
                    lastVirtualLoopbackInputName = getUserSettings().getValue ("audio.virtualLoopbackInputName", {});
                   #endif

                    // 4.1) 恢复上次的 audio source（默认 "loopback:default"）
                    //   · "app:<exe>" = 定向程序采集（仅 Windows）。程序此刻没在运行也照常恢复：
                    //     采集器会等它启动。其他平台读到这种值时按"系统输出"处理。
                    //   · "input:device:<端点 ID>" / "loopback:device:<端点 ID>" = 指定的设备（仅 Windows）。
                    //     设备不在时等待它出现。其他平台不把 Windows 端点替换成本机麦克风。
                   #if JUCE_WINDOWS
                    appaudio::prewarmCapturableAppsAsync();
                   #endif
                    const auto savedSource = getUserSettings()
                        .getValue ("audio.sourceId", "loopback:default");
                    rememberedAppExe         = appExeFromSourceId (savedSource);
                    rememberedAppDisplayName = rememberedAppExe.isNotEmpty()
                                                   ? getUserSettings().getValue ("audio.appDisplayName", {})
                                                   : juce::String();
                    rememberedDeviceId       = deviceIdFromSourceId (savedSource);
                    rememberedDeviceName     = rememberedDeviceId.isNotEmpty()
                                                   ? getUserSettings().getValue ("audio.deviceDisplayName", {})
                                                   : juce::String();
                    handleAudioSourceChanged (savedSource);
                    syncDropdownToCurrentDevice (*y2kEditor);

                    // 4.2) 【已移到下面 mainWindow->setVisible(true) 之后】
                    //      原因：setChromeVisible 走"标准 Hide 路径"需要 editor.isShowing()=true，
                    //      而此处 mainWindow 还没 setVisible(true)。
                    //      改到下方统一在窗口可见后执行，确保 Hide 收缩窗口、Show 还原窗口
                    //      这一对操作在整个生命周期里都走同一条路径，严格幂等。

                    // 4.3) 恢复"固定置顶"（pin）按钮状态（默认 true — 首次启动就置顶）
                    //     · 用 setAlwaysOnTopActive 统一接口，内部会显式强推一次
                    //       setAlwaysOnTop(false)→setAlwaysOnTop(true) 绕开 JUCE 的
                    //       flag 早退，保证按钮视觉态与系统 HWND_TOPMOST 真实一致。
                    //     · 此时 editor 尚未 setVisible(true)，顶层是 mainWindow，
                    //       getTopLevelComponent() 能返回到 Y2KMainWindow。
                    const bool savedAlwaysOnTop = getUserSettings()
                        .getBoolValue ("ui.alwaysOnTop", true);
                    y2kEditor->setAlwaysOnTopActive (savedAlwaysOnTop);

                    // 4.4) 恢复 FPS 限制档位（默认 120）
                    const int savedFpsLimit = getUserSettings()
                        .getIntValue ("ui.fpsLimit", 120);
                    y2kEditor->RestoreFpsLimit (savedFpsLimit);

                    // 4.5) 恢复 FFT size 档位（默认 2048，反馈 #7）
                    const int savedFftSize = getUserSettings()
                        .getIntValue ("ui.fftSize", 2048);
                    y2kEditor->RestoreFftSize (savedFftSize);

                    // 4.5) Toybox 档位不再从 ui.toyLevel 恢复：改为连续互动自动升级，
                    //     启动时恒为 Chill，3 s 无互动自动降回 Chill。

                    // 4.5) 恢复 Milkdrop 预设索引。即使预设尚未加载
                    //     （GL 上下文异步初始化），也直接入队跳转请求；
                    //     newOpenGLContextCreated() 会在初始化时检查
                    //     是否有待处理跳转，避免闪一帧预设 0。
                    const int savedMilkdropPreset = getUserSettings()
                        .getIntValue ("milkdrop.currentPreset", -1);
                    if (savedMilkdropPreset >= 0)
                    {
                        y2kEditor->RequestMilkdropPresetJump (savedMilkdropPreset);
                    }
                }
            }
        }

        // 5) 恢复窗口 bounds（v2.9.9 补充：只要存档存在就尽量恢复，不再因
        //    "屏幕拓扑变了 / 交集不足 50%" 直接丢弃几何 —— 拔屏后夹回最近屏）
        //    注意：此时持久化的 bounds 始终是"show 态等效尺寸"——
        //    saveMainWindowBounds 在退出时如果窗口处于 hide 态，会先把尺寸
        //    反算成 show 态（h+=62, 贴底时 y-=62）再写入，保证重启恢复
        //    的窗口永远对应"show 态"。随后 setChromeVisible(false) 会用
        //    标准 Hide 路径在该 show 态尺寸上收缩一次，得到正确的 hide 态。
        //    伪全屏（window.fullscreen）不在这里恢复：需要 peer 就绪后按
        //    物理像素贴合，见下方 callAsync 里的 restorePseudoFullScreen()。
        //    若不存在历史 bounds（首次启动），默认贴到当前屏幕 userArea 顶部，
        //    与默认 horizontal bar(t) 预设的定位语义保持一致（不再居中）。
       #if defined(Y2K_LIVE_VISUAL_PREVIEW)
        if (! getUserSettings().getBoolValue ("liveVisuals.demoLayout", false))
        {
            const auto* screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto area = screen != nullptr ? screen->userArea : juce::Rectangle<int> (0, 0, 1280, 720);
            mainWindow->setBounds (area.withSizeKeepingCentre (juce::jmin (1210, area.getWidth()),
                                                                juce::jmin (738, area.getHeight())));
        }
        else
       #endif
        if (! restoreMainWindowBounds())
        {
            const auto& displays = juce::Desktop::getInstance().getDisplays();
            const auto userArea  = displays.getPrimaryDisplay() != nullptr
                ? displays.getPrimaryDisplay()->userArea
                : juce::Rectangle<int> (0, 0, 1280, 720);

           #if defined(Y2K_PETJAM_INTEGRATED)
            mainWindow->setBounds (userArea.withSizeKeepingCentre (juce::jmin (1210, userArea.getWidth()),
                                                                    juce::jmin (606, userArea.getHeight())));
           #else
            auto b = mainWindow->getBounds();
            const int w = juce::jmin (b.getWidth(),  userArea.getWidth());
            const int h = juce::jmin (b.getHeight(), userArea.getHeight());
            mainWindow->setBounds (userArea.getX(), userArea.getY(), w, h);
           #endif
        }

        // 6) 窗口显示。
        //
        //    addToDesktop() 必须在 initialise() 中同步执行（不能 defer 到 callAsync）：
        //    addToDesktop 创建原生 HWND → peer 可用 → parentHierarchyChanged 触发
        //    → renderingEngineConfigured 检测到 peer → 强制切 Software 渲染器 →
        //    AMD atidxx64.dll Direct2D 死锁被从根上规避。
        //
        //    setVisible(true) 紧接其后：窗口立即显示，底色为纯黑（见上方"构建无
        //    边框窗口"部分），与 Editor 首帧渲染的暗黑背景无缝衔接，用户感知不到
        //    任何闪屏。之所以不再"等 paint() 回调再 setVisible"——因为 paint()
        //    需要窗口可见才会被系统调度，等它等于死等。
        //
        //    chromeVisible 恢复通过 callAsync 延迟：setChromeVisible 内部依赖
        //    editor.isShowing() 和 canResizeWindow 的标准路径，必须在窗口可见后执行。
        Y2K_DIAGC ("BOOT", "mainWindow.addToDesktop begin");
        {
            const bool wantTransparent = PinkXP::isTransparentBackdrop();
            mainWindow->setBackgroundColour (wantTransparent ? juce::Colours::transparentBlack
                                                             : juce::Colours::black);
           #if JUCE_WINDOWS
            mainWindow->setOpaque (true);
            if (cachedEditor != nullptr)
                cachedEditor->setTransparentGlComposition (wantTransparent);
           #else
            mainWindow->setOpaque (! wantTransparent);
            if (wantTransparent)
                mainWindow->setAlpha (juce::jlimit (0.15f, 1.0f, PinkXP::getTransparentOpacity()));
            if (cachedEditor != nullptr && wantTransparent)
                cachedEditor->setOpaque (false);
           #endif
            lastAppliedTransparentBackdrop_ = wantTransparent;
            lastAppliedClickThrough_        = wantTransparent && PinkXP::isClickThroughBackdrop();
        }
        mainWindow->addToDesktop();
       #if JUCE_WINDOWS
        // 放行 Explorer → 当前进程（含 JUCE 隐藏 HWND_MESSAGE 窗口与主窗）的 WM_COPYDATA，
        // 彻底规避 UIPI 拦截 Jump List 二次拉起 --backdrop= 参数的问题。
        y2k::standalone::allowWmCopyDataThroughUipiForCurrentProcess();
        y2k::standalone::allowWmCopyDataThroughUipiForWindow (mainWindow->getWindowHandle());
        if (auto* bootPeer = mainWindow->getPeer())
            if (bootPeer->getAvailableRenderingEngines().size() > 1)
                bootPeer->setCurrentRenderingEngine (0); // 0 = Software Renderer（规避 AMD D2D 死锁）
        if (juce::SystemStats::getEnvironmentVariable ("Y2KM_SIMULATE_SCREEN", {}).isEmpty())
            y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (reinterpret_cast<HWND> (mainWindow->getWindowHandle()));
        if (PinkXP::isTransparentBackdrop())
        {
            auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle());
            if (PinkXP::isClickThroughBackdrop())
                y2k::winutil::applyWindowsClickThrough (hwnd, true, true);
            else
                y2k::winutil::applyWindowsDwmTransparency (hwnd, true);
        }
       #elif JUCE_MAC
        if (PinkXP::isTransparentBackdrop())
        {
            y2k::winutil::applyNativeWindowOpacity (mainWindow->getWindowHandle(),
                                                    true, PinkXP::getTransparentOpacity());
            if (PinkXP::isClickThroughBackdrop())
                y2k::winutil::applyNativeClickThrough (mainWindow->getWindowHandle(), true, true);
        }
       #endif
        const bool startHiddenInTray = launchedViaAutostart_
                                    && (autostartLaunchMode_ == y2k::standalone::AutostartLaunchMode::tray);
        if (startHiddenInTray)
        {
            const auto bootBounds = mainWindow->getBounds();
            if (bootBounds.getWidth() >= 64 && bootBounds.getHeight() >= 32)
            {
                preTrayMainWindowBounds_ = bootBounds;
                preTrayBoundsValid_      = true;
            }
            hiddenInTray_ = true;
            if (cachedEditor != nullptr)
            {
                const bool hasFloating    = hasVisibleFloatingWindows();
                const bool companionAlive = isWinampModuleLoaded() || isVirtuPetVisibleOnDesktop();
                const bool recorderTaking = isAudioRecorderTaking();
                const bool fullStandby    = ! hasFloating && ! companionAlive;
                cachedEditor->setMainWindowTrayState (true, fullStandby);
                if (y2k::standalone::shouldSuspendAudioInTray (hasFloating, companionAlive, recorderTaking))
                    suspendAudioCaptureForTray();
            }
            Y2K_DIAGC ("BOOT", "Autostart tray mode -> started silently in system tray");
        }
        else
        {
            // --autostart 静默桌面自启：绝不抢占用户开机前台焦点（短暂套用 WS_EX_NOACTIVATE 后即还原）
           #if JUCE_WINDOWS
            HWND bootHwnd = launchedViaAutostart_
                                ? reinterpret_cast<HWND> (mainWindow->getWindowHandle())
                                : nullptr;
            LONG_PTR prevBootEx = 0;
            const bool guardNoActivateBoot = (bootHwnd != nullptr && ::IsWindow (bootHwnd));
            if (guardNoActivateBoot)
            {
                prevBootEx = ::GetWindowLongPtrW (bootHwnd, GWL_EXSTYLE);
                ::SetWindowLongPtrW (bootHwnd, GWL_EXSTYLE, prevBootEx | (LONG_PTR) WS_EX_NOACTIVATE);
            }
            mainWindow->setVisible (true);
            if (guardNoActivateBoot)
            {
                y2k::winutil::showWindowNoActivate (bootHwnd);
                ::SetWindowLongPtrW (bootHwnd, GWL_EXSTYLE, prevBootEx);
            }
           #else
            mainWindow->setVisible (true);
           #endif
            if (cachedEditor != nullptr)
            {
                cachedEditor->enforceAlwaysFloatingAboveMain();
            }
            Y2K_DIAGC ("BOOT", "mainWindow visible (首帧 GL 渲染即将开始)");
        }
        initialised_ = true;

        // 6.2) Standalone 常驻系统托盘图标（窗口与 Editor 初始化完毕后创建，bootAborted 已提前返回）
        if (! bootAborted)
        {
           #if JUCE_MAC
            // macOS：注册空 MenuBarModel，确保 JUCE 初始化 JuceMainMenuHandler::instance
            // 且 currentModel != nullptr，使菜单栏图标右键 showDropdownMenu() 与回调生效
            // （getMenuBarNames() 为空，保持原生 Apple 应用菜单，不新增多余顶部菜单）。
            macMenuBarModel_ = std::make_unique<EmptyMacMenuBarModel>();
            juce::MenuBarModel::setMacMainMenu (macMenuBarModel_.get());

            // macOS：拦截 Dock 图标 / Spotlight / Finder 点击事件（applicationShouldHandleReopen），
            // 确保主窗口藏入菜单栏托盘后点击 Dock 图标可立即恢复并置前。
            {
                // 跟踪原生全屏进入/退出动画与系统息屏/会话离席通知
                y2k::maclifecycle::installFullScreenTransitionTracker();
                y2k::maclifecycle::installPowerSleepObservers();

                auto alive = aliveFlag_;
                y2k::maclifecycle::installDockReopenHandler ([this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire)
                        || shuttingDown_ || bootAborted || mainWindow == nullptr)
                        return;
                    recordDailyUserInteraction();
                    restoreMainWindowFromTray();
                });
            }
           #endif

            ensureTrayControllerCreated();
            refreshTrayTooltip();
            attachSystemBackdropMenu();
            syncSteamExitWindowCloseGuard();
            scheduleSteamDesktopShortcutMigration();
            scheduleTaskbarJumpListSyncIfNeeded (/*deferred=*/true);
            langSubToken_ = y2k::i18n::subscribe ([this]()
            {
                if (shuttingDown_)
                    return;
                systemBackdropMenuGuard_.refreshLabels();
                scheduleTaskbarJumpListSyncIfNeeded (/*deferred=*/false);
                refreshTrayTooltip();
               #if JUCE_WINDOWS
                if (wallpaperModeActive_)
                    syncDesktopWallpaperContextMenu (true);
               #endif
            });
        }

        // 运行时监听背景模式切换（Normal / GreenScreen / Transparent / TransparentClickThrough）：
        //   · Windows / macOS 统一通过 callAsync 切换 peer（不透明 GL ↔ 原生逐像素透明），
        //     避免在菜单/按钮回调栈帧内同步销毁 HWND；透明↔透明穿底则原地瞬时切换点击穿透。
        //   · 进入透明穿底时自动置顶、注册全局 Ctrl+P、更新托盘提示并弹出独立说明对话框。
        backdropThemeSubToken_ = PinkXP::subscribeThemeChanged ([this]()
        {
            if (shuttingDown_ || mainWindow == nullptr)
                return;
            systemBackdropMenuGuard_.syncCheckedMode (PinkXP::getBackdropMode(), wallpaperModeActive_);
            if (wallpaperModeActive_)
                return;
            if (PinkXP::isTransparentBackdrop() == lastAppliedTransparentBackdrop_
                && PinkXP::isClickThroughBackdrop() == lastAppliedClickThrough_)
                return;

            handleClickThroughLifecycleTransition();

           #if JUCE_WINDOWS
            syncBackdropWindowMode();
           #else
            auto alive = aliveFlag_;
            juce::MessageManager::callAsync ([this, alive]()
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;
                syncBackdropWindowMode();
            });
           #endif
        });

        wallpaperOptionsSubToken_ = PinkXP::subscribeWallpaperOptionsChanged (
            [this] (const PinkXP::WallpaperOptions& opts)
            {
                if (shuttingDown_ || bootAborted)
                    return;
               #if JUCE_WINDOWS
                if (wallpaperModeActive_ && opts.backdropStyle != PinkXP::WallpaperBackdropStyle::themeBackdrop)
                    refreshSystemWallpaperCapture (/*forceReload=*/false);
               #else
                juce::ignoreUnused (opts);
               #endif
            });

        // Cold-boot directly into click-through (e.g. --backdrop=clickthrough):
        // register the global Ctrl+P exit hotkey and auto-pin without popping the modal notice.
        if (PinkXP::isClickThroughBackdrop())
        {
            suppressNextClickThroughDialog_ = true;
            handleClickThroughLifecycleTransition();
        }

        // 6.5) 动态频率心跳（Steam 官方要求 RunCallbacks 至少 1Hz）：
        //      正常态以 1000ms (1Hz) 驱动，消除空闲 5Hz 消息线程唤醒；
        //      进入 frozen / silenceEco / 桌宠全屏隐身态时自动升至 200ms (5Hz) 保证 <= 200ms 瞬时唤醒。
       #if JUCE_MAC
        startTimer (200);
       #else
        startTimer (1000);
       #endif

       #if ! defined(Y2K_PETJAM_INTEGRATED)
        // 6.6) P01 Round 2：统一使用独立非云端 Y2Kmeter.telemetry（与 VST3/AU 共享同一 UUID，
        //      绝不写入受 Steam Auto-Cloud 同步的 Y2Kmeter.settings；首次升级一次性无损迁移旧 UUID）
        {
            auto telProps = y2k::network::TelemetryClient::OpenTelemetryPropertiesFile();
            y2k::network::TelemetryClient::MigrateLegacyTelemetryFromSettings (telProps.get(), &getUserSettings());
            const auto clientId = y2k::network::TelemetryClient::GetOrCreateClientId (telProps.get());
            const auto persistedDay = y2k::network::TelemetryClient::GetLastPingUtcDay (telProps.get(), false);
            const auto persistedChannel = y2k::network::TelemetryClient::GetLastPingChannel (telProps.get());
            const auto sessionSalt = static_cast<uint64_t> (juce::Random::getSystemRandom().nextInt64());
            dailyActivityScheduler_.initialize (
                clientId, persistedDay, juce::Time::currentTimeMillis(), sessionSalt, persistedChannel);
            dailyTelemetryTimer_.startTimer (60 * 1000);
        }
       #endif

        if (cachedEditor != nullptr)
        {
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEditor (cachedEditor);
            auto alive = aliveFlag_;
            juce::MessageManager::callAsync([this, alive, safeEditor, startupTestReviewBanner, startupTestShareCard, startupTestExportVideo]() {
                if (! alive->load (std::memory_order_acquire)
                    || shuttingDown_ || safeEditor == nullptr || cachedEditor == nullptr)
                    return;

                // ★ v2.9.9 补充：先恢复伪全屏，再恢复 chrome 可见性。
                //   顺序不能反：setChromeVisible(false) 会按 Hide 路径把窗口
                //   高度收缩 chromeH；若先收缩再进全屏，preFullScreenBounds
                //   记下的就是"hide 态"尺寸，下次落盘/恢复会逐次少一个
                //   chrome 高度（窗口越开越矮）。先全屏时 canResizeWindow 为
                //   false，Hide 不会动几何，与运行时"全屏下点 Hide"完全一致。
                const auto& s = getUserSettings();
                if (! hiddenInTray_)
                {
                    if (s.getBoolValue ("window.fullscreen", false))
                        cachedEditor->restorePseudoFullScreen();

                    const bool savedChrome = s.getBoolValue("ui.chromeVisible", true);
                    cachedEditor->setChromeVisible(savedChrome);
                    cachedEditor->enforceAlwaysFloatingAboveMain();
                }

               #if JUCE_MAC
                // macOS 原生全屏恢复：必须在窗口上屏（peer 就绪）之后执行；
                //   延后 350ms 等待首帧 GL / 布局恢复完成后发起 setFullScreen(true)，
                //   并轮询等待系统 Spaces 全屏动画真正进入 isFullScreen()==true（最长 2.5s 兜底）
                //   后再解除启动几何保护，避免过渡小尺寸把模块夹紧。
                if (! hiddenInTray_ && ! pendingHideAfterFullScreenExit_
                    && (s.getBoolValue ("window.nativeFullScreen", false)
                        || s.getBoolValue ("window.fullscreen", false)))
                {
                    juce::Component::SafePointer<juce::ResizableWindow> safeWindow (mainWindow.get());
                    juce::Timer::callAfterDelay (350, [this, alive, safeWindow, safeEditor]()
                    {
                        if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                            return;

                        if (hiddenInTray_ || pendingHideAfterFullScreenExit_ || safeWindow == nullptr)
                        {
                            if (safeEditor != nullptr)
                                safeEditor->endStartupWindowRestore();
                            return;
                        }

                        if (! safeWindow->isFullScreen())
                            safeWindow->setFullScreen (true);

                        pollForNativeFullScreenState (true, 2500, nullptr, [safeEditor]()
                        {
                            if (safeEditor != nullptr)
                                safeEditor->endStartupWindowRestore();
                        });
                    });
                    return;
                }
               #endif

                // 窗口 / 伪全屏 / chrome 几何已全部到达最终态：解除启动恢复保护并跑一次最终 resized()。
                cachedEditor->endStartupWindowRestore();

               #if JUCE_WINDOWS
                if (startupEnterWallpaperMode_ && ! hiddenInTray_)
                {
                    startupEnterWallpaperMode_ = false;
                    setWallpaperModeActive (true, std::nullopt, /*fromStartupRestore=*/true);
                }
               #endif

               #if defined(Y2K_LIVE_VISUAL_PREVIEW)
                // The preview has a private profile. Only seed the canvas once, preserving later edits.
                if (! getUserSettings().getBoolValue ("liveVisuals.demoLayout", false)
                    && ! hiddenInTray_ && ! wallpaperModeActive_)
                {
                    if (auto* ws = cachedEditor->getWorkspace())
                    {
                        const auto a = ws->getCanvasArea();
                        if (a.getWidth() >= 400 && a.getHeight() >= 280)
                        {
                            ws->clearAllModules();
                            const int w = (a.getWidth() - 4) / 2;
                            const int h = (a.getHeight() - 4) * 3 / 5;
                            if (auto* liquid = ws->addModuleByType (ModuleType::liquidChrome))
                                liquid->setBounds (a.getX(), a.getY(), w, h);
                            if (auto* speakers = ws->addModuleByType (ModuleType::stereoSpeakers))
                                speakers->setBounds (a.getX() + w + 4, a.getY(), a.getWidth() - w - 4, h);
                            if (auto* bands = ws->addModuleByType (ModuleType::dynamics))
                            {
                                bands->setParamValue ("style", 2.0);
                                bands->setParamValue ("colorMode", 1.0); // Pair the outer bands with the speaker lamps.
                                bands->setBounds (a.withTrimmedTop (h + 4));
                            }
                            ws->finishArrangementChange();
                            ws->resetUndoHistory();
                            firstRunCompleted_ = true;
                            getUserSettings().setValue ("ui.firstRunCompleted", true);
                            getUserSettings().setValue ("liveVisuals.demoLayout", true);
                        }
                    }
                }
               #endif
                // 首次启动 Standalone（未完成引导）：弹出「5 秒首启场景 5 选 1」向导（壁纸模式下不弹不可点击的引导框）
                if (! hiddenInTray_ && ! wallpaperModeActive_ && ! firstRunCompleted_)
                    cachedEditor->startFirstRunOnboardingIfNeeded();

                if (startupTestReviewBanner && ! hiddenInTray_ && ! wallpaperModeActive_)
                    cachedEditor->showSteamReviewBanner (true);
                else if (! wallpaperModeActive_)
                    evaluateSteamReviewBannerEligibility();

                if (startupTestShareCard && ! hiddenInTray_)
                {
                    juce::Timer::callAfterDelay (450, [this, alive, safeEditor]()
                    {
                        if (! alive->load (std::memory_order_acquire) || shuttingDown_ || safeEditor == nullptr)
                            return;
                        safeEditor->openShareCardDialog();
                    });
                }
                else if (startupTestExportVideo && ! hiddenInTray_)
                {
                    juce::Timer::callAfterDelay (450, [this, alive, safeEditor]()
                    {
                        if (! alive->load (std::memory_order_acquire) || shuttingDown_ || safeEditor == nullptr)
                            return;
                        safeEditor->openExportVideoDialog();
                    });
                }
            });
        }

       #if ! defined(Y2K_PETJAM_INTEGRATED)
        // 异步触发遥测 + 更新检查（延迟 3 秒，避免与首帧渲染争抢资源）
        //   · 授权状态由安装包写入注册表，LoadFromRegistry() 读取；
        //   · 默认未授权（不发送数据），仅安装时勾选同意后才启用。
        {
            y2k::network::TelemetryClient::GetInstance().LoadFromRegistry();

            auto alive = aliveFlag_;
            juce::Timer::callAfterDelay(3000, [this, alive]() {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;

                auto& settings = getUserSettings();
                const bool isPlugin = false;
                const auto channel = resolveStandaloneChannel();

                // 1) 启动心跳：严格遵守真实活跃门禁（静默托盘无声启动不抢发，交由 60s 定时器等待真实活跃）；
                //    仅在 HTTP 2xx 成功后由回调更新调度器并落盘 Y2Kmeter.telemetry（不触碰 Y2Kmeter.settings）。
                const bool mainVisible = (mainWindow != nullptr
                                          && mainWindow->isVisible()
                                          && ! mainWindow->isMinimised()
                                          && ! hiddenInTray_);
                const bool floatingVisible = hasVisibleFloatingWindows();
                const bool hasStartupActivity = mainVisible || floatingVisible
                                                || dailyActivityScheduler_.hadRealActivityToday();
                if (hasStartupActivity)
                {
                    auto telProps = y2k::network::TelemetryClient::OpenTelemetryPropertiesFile();
                    y2k::network::TelemetryClient::GetInstance()
                        .SendStartupPing (telProps.get(), isPlugin, channel,
                            [this, alive] (const juce::String& day, const juce::String& ch)
                            {
                                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                                    return;
                                dailyActivityScheduler_.markPingSentForDay (day, ch);
                            });
                }

                // 2) 异步检查更新
#if JUCE_WINDOWS
                const juce::String platform = "win-x64";
#elif JUCE_MAC
                const juce::String platform = "macos";
#elif JUCE_LINUX
                const juce::String platform = "linux";
#else
                const juce::String platform = "unknown";
#endif
                Y2K_LOG("[UpdateCheck] SENDING version=" + juce::String(JucePlugin_VersionString) + " platform=" + platform);
                y2k::network::CheckForUpdatesAsync(
                    juce::String(JucePlugin_VersionString),
                    platform,
                    &settings,
                    [alive, &settings](const y2k::network::UpdateInfo& info) {
                        if (! alive->load (std::memory_order_acquire))
                            return;
                        Y2K_LOG("[UpdateCheck] callback: has_update=" + juce::String(info.has_update ? "1" : "0")
                            + " latest=" + info.latest_version);
                        if (info.has_update) {
                            Y2K_LOG("[UpdateCheck] calling ShowUpdateDialog");
                            y2k::network::ShowUpdateDialog(
                                info, &settings);
                        }
                    });
            });
        }
       #endif
    }

    // --------------------------------------------------
    // 退出
    // --------------------------------------------------
    void shutdown() override
    {
        if (cliMode_)
            return;

        shuttingDown_ = true;
        if (aliveFlag_ != nullptr)
            aliveFlag_->store (false, std::memory_order_release);

       #if JUCE_MAC
        if (trayHideFsCancel_ != nullptr)
        {
            trayHideFsCancel_->store (true, std::memory_order_release);
            trayHideFsCancel_.reset();
        }
        cancelBackdropFullScreenTransition();
        cancelPendingMinimiseFromFullScreen();
        pendingHideAfterFullScreenExit_ = false;
        pendingHideKeptAliveForWinamp_  = false;
        y2k::maclifecycle::uninstallDockReopenHandler();
        y2k::maclifecycle::uninstallPowerSleepObservers();
       #endif

        steamHandoffTimer_.stopTimer();

       #if JUCE_WINDOWS
        syncDesktopWallpaperContextMenu (false);
       #endif

        // 最先注销全局热键、关闭穿底提示窗与关闭确认框、销毁托盘图标，确保退出零残留
        pendingClosePromptAfterFloatingExit_ = false;
        clickThroughHotkey_.unregisterHotkey();
        clickThroughDialog_.reset();
        closeActionDialog_.reset();
       #if JUCE_WINDOWS
        wallpaperConsole_.reset();
       #endif
        y2k::ui::PinkXPAlertDialog::closeAll();
        y2k::ui::UpdateDialog::CloseAll();
        systemBackdropMenuGuard_.uninstall();
        steamExitWindowCloseGuard_.uninstallAll();
        jumpListWorker_.shutdown();
        trayController_.reset();

       #if JUCE_MAC
        if (macMenuBarModel_ != nullptr)
        {
            if (juce::MenuBarModel::getMacMainMenu() == macMenuBarModel_.get())
                juce::MenuBarModel::setMacMainMenu (nullptr);
            macMenuBarModel_.reset();
        }
       #endif

        if (langSubToken_ >= 0)
        {
            y2k::i18n::unsubscribe (langSubToken_);
            langSubToken_ = -1;
        }
        if (backdropThemeSubToken_ >= 0)
        {
            PinkXP::unsubscribeThemeChanged (backdropThemeSubToken_);
            backdropThemeSubToken_ = -1;
        }
        if (wallpaperOptionsSubToken_ >= 0)
        {
            PinkXP::unsubscribeWallpaperOptionsChanged (wallpaperOptionsSubToken_);
            wallpaperOptionsSubToken_ = -1;
        }

        // -3) 停掉心跳与系统媒体监听（确保退程前安全回收 MTA 线程，零静默残留）
        y2k::media::SystemMediaService::getInstance().Shutdown();
        dailyTelemetryTimer_.stopTimer();
        stopTimer();

        // 若是「单实例拦截直接退出的第二实例」（initialise() 从未执行），绝不能碰 settings /
        //   cachedEditor / Steam / diag —— 直接安全返回，避免清空用户存档或空指针解引用。
        if (! initialised_)
        {
            alreadyPersisted = true;
            if (bootAborted)
            {
                y2k::steam::shutdown();
                Y2K_DIAGC ("BOOT", "Y2KStandaloneApp::shutdown (bootAborted)");
                y2k::diag::shutdown();
            }
            return;
        }

        // -2) 先把所有可持久化的 UI/音频状态写入 settings
        //     persistAllSettings 带幂等守卫：若 requestRealQuit 已经跑过一次，
        //     这里就是 no-op；否则（例如直接 quit 路径）兜底保存一次。
        //     绝对不能在这里只 sanitize 不 save —— 否则会把上一次写好的 filterState
        //     擦掉却没人补写，导致下次启动恢复到默认布局。
        //     bootAborted（Steam 要求重启 / 初始化中途退出）时窗口与 Editor
        //     都不存在，跳过保存，避免访问空指针。
        if (bootAborted)
            alreadyPersisted = true;
        else
        {
           #if JUCE_WINDOWS
            teardownWallpaperForApplicationExit();
           #endif
            persistAllSettings();
        }

        // 兜底释放 Stick AppBar 系统工作区并还原桌面图标位置（必须在 clearContentComponent 摘除 Editor 前执行；
        // 若 requestRealQuit 已提前执行过，此处幂等零开销返回）。
        if (! bootAborted && cachedEditor != nullptr)
            cachedEditor->releaseStickAppBarForApplicationExit (false);

        // -2.1) 成就累计值（运行时长 / 见过的预设）写回 settings。
        //       必须早于下面的 appProperties.saveIfNeeded()，否则本次进度丢失。
        y2k::ach::detach();
        appProperties.saveIfNeeded();

        // -1) 停掉采集线程（退出阶段同步 join 确保 processor/AnalyserHub 析构前采集线程已 100% 终止）
        stopLoopbackCapture();
       #if JUCE_WINDOWS
        if (loopback != nullptr)
            loopback->stopAndJoin();
        appaudio::shutdownCapturableAppsPrewarmer();
       #endif

       #if JUCE_MAC
        // macOS 专属：停掉 ScreenCaptureKit 桌面采集 + 落地音频转储摘要
        stopMacDesktopAudioCapture();
        AudioDumpRecorder::instance().flushSummary();
       #endif

        // 0) 先取消对 AudioDeviceManager 的监听（它可能比 this 先析构）
        if (pluginHolder != nullptr)
            pluginHolder->deviceManager.removeChangeListener (this);
        cachedEditor = nullptr;

        // 1) 先让窗口不再持有 editor 的引用（setContentNonOwned 不拥有，这里只是解绑显示）
        if (mainWindow != nullptr)
            mainWindow->clearContentComponent();

        // 2) 在 delete editor 之前，通知 processor 清空 activeEditor 指针
        //    否则会触发 jassert(processor.getActiveEditor() != this)
        if (pluginEditor != nullptr && pluginHolder != nullptr && pluginHolder->processor != nullptr)
            pluginHolder->processor->editorBeingDeleted (pluginEditor.get());

        pluginEditor = nullptr;   // 此时 delete editor 安全

        // 3) 关窗口
        mainWindow = nullptr;

        // 4) 停止音频 + 销毁 processor
        pluginHolder = nullptr;
       #if JUCE_WINDOWS || JUCE_MAC
        if (preservedCloudAudioSetupXml_ != nullptr)
            getUserSettings().setValue ("audioSetup", preservedCloudAudioSetupXml_.get());
       #endif

        appProperties.saveIfNeeded();

       #ifdef Y2K_ENABLE_LOGGING
        // 5) 卸载运行时日志 logger（在写完所有日志后再清理）
        juce::Logger::setCurrentLogger (nullptr);
        runtimeFileLogger.reset();
       #endif

        // 5.2) 干净收尾后台遥测与版本检查网络流，防止退出期悬空连接或线程竞态
        y2k::network::ShutdownUpdateChecker();
        y2k::workshop_web::shutdown();
        y2k::network::TelemetryClient::GetInstance().Shutdown();

        // 5.5) Steam 收尾：必须在所有 Steam 调用结束之后（成就 / 云均已停工）。
        //      未初始化时是安全的 no-op，非 Steam 构建里同样安全。
        y2k::steam::shutdown();

        // 6) 诊断日志收尾：写 session end + 刷盘。放在最后，
        //    前面的析构过程（GL 资源/编辑器销毁）也会被完整记录下来。
        juceMessageWindowCloseGuard_.uninstall();
        Y2K_DIAGC ("BOOT", "Y2KStandaloneApp::shutdown complete");
        y2k::diag::shutdown();
    }

    void systemRequestedQuit() override
    {
        requestRealQuit();
    }

private:
    // ----------------------------------------------------
    // settings 便捷访问
    // ----------------------------------------------------
    juce::PropertiesFile& getUserSettings()
    {
        // PropertiesFile 保证在 setStorageParameters 后始终返回有效指针
        return *appProperties.getUserSettings();
    }

    // ----------------------------------------------------
    // P01：渠道标识解析（严守 STEAM_OVERVIEW.md 五条隔离不变量，仅调 Y2KSteam 门面）
    // ----------------------------------------------------
    static const char* resolveStandaloneChannel() noexcept
    {
        if (! y2k::steam::backendLinked())
            return y2k::network::channels::kWebStandalone;
        return y2k::steam::available()
                   ? y2k::network::channels::kSteamActive
                   : y2k::network::channels::kSteamResident;
    }

    void resetPowerThrottleToNormalNow (bool markActiveInput = true)
    {
        powerThrottleController_.reset();
        if (cachedEditor != nullptr)
        {
            if (markActiveInput)
                cachedEditor->noteUserInteraction (true);
            if (cachedEditor->getPowerThrottleMode() != y2k::standalone::PowerThrottleMode::normal)
            {
                cachedEditor->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::normal,
                                                    y2k::standalone::kPowerDefaultEcoFps);
            }
        }
    }

    void recordDailyUserInteraction()
    {
        if (shuttingDown_ || bootAborted)
            return;
        dailyActivityScheduler_.recordUserInteraction (juce::Time::currentTimeMillis());
        if (initialised_ && ! hiddenInTray_)
        {
            resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
            refreshTrayTooltip();
        }
    }

    bool pollSustainedAudioActivityFromHub()
    {
        if (pluginHolder == nullptr || pluginHolder->processor == nullptr)
            return false;
        if (auto* proc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get()))
            return proc->getAnalyserHub().consumeSustainedAudioActivity();
        return false;
    }

    void handleDailyTelemetryTick()
    {
        if (shuttingDown_ || bootAborted || ! initialised_)
            return;

        const auto nowMs = juce::Time::currentTimeMillis();
        const bool mainVisible = (mainWindow != nullptr
                                  && mainWindow->isVisible()
                                  && ! mainWindow->isMinimised()
                                  && ! hiddenInTray_);
        const bool floatingVisible = hasVisibleFloatingWindows();
        const bool isWindowVisible = mainVisible || floatingVisible;
        const bool hadSustainedAudio = pollSustainedAudioActivityFromHub();
        const auto channel = resolveStandaloneChannel();

        if (! dailyActivityScheduler_.evaluateTick (nowMs, isWindowVisible, hadSustainedAudio, channel))
            return;

        auto telProps = y2k::network::TelemetryClient::OpenTelemetryPropertiesFile();
        auto alive = aliveFlag_;
        y2k::network::TelemetryClient::GetInstance()
            .SendDailyActivePing (telProps.get(), /*isPlugin=*/false, channel,
                [this, alive] (const juce::String& day, const juce::String& ch)
                {
                    if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                        return;
                    dailyActivityScheduler_.markPingSentForDay (day, ch);
                });
    }

    // ----------------------------------------------------
    // 200ms 心跳
    //   · y2k::steam::tick()：Steam 回调泵（成就弹窗 / 云状态刷新）。
    //     非 Steam 构建里是空实现，等于什么都不做。
    //   · 官方要求 RunCallbacks 至少 1Hz；200ms 留足余量。
    //   · 每 5 拍（~1Hz）顺带无锁消费一次音频线程 3s 非静音活跃标志，避免跨零点前 1 秒的信号漏到次日。
    // ----------------------------------------------------
    void handleSteamAutostartHandoffTick()
    {
        if (shuttingDown_)
        {
            steamHandoffTimer_.stopTimer();
            return;
        }

        bool singleInstanceLockFree = true;
        if (steamHandoffWaitLockRelease_)
        {
            juce::InterProcessLock probeLock ("juceAppLock_" + getApplicationName());
            if (probeLock.enter (0))
            {
                singleInstanceLockFree = true;
                probeLock.exit();
            }
            else
            {
                singleInstanceLockFree = false;
            }
        }

        const bool steamReady = singleInstanceLockFree && y2k::standalone::isSteamClientRunningNow();
        const auto step = y2k::standalone::evaluateSteamHandoffStep (
            steamHandoffWaitLockRelease_,
            singleInstanceLockFree,
            steamReady,
            steamHandoffElapsedMs_,
            y2k::standalone::kSteamLockReleaseWaitTimeoutMs,
            y2k::standalone::kSteamColdBootWaitTimeoutMs);

        if (step.readyToLaunch)
        {
            steamHandoffTimer_.stopTimer();
            y2k::standalone::launchViaSteamClientUri();
            setApplicationReturnValue (0);
            shuttingDown_ = true;
            quit();
            return;
        }

        if (step.shouldAbort)
        {
            steamHandoffTimer_.stopTimer();
            setApplicationReturnValue (0);
            shuttingDown_ = true;
            quit();
            return;
        }

        steamHandoffElapsedMs_ += 150;
    }

    float readLatestInputRmsDbLockFree() const noexcept
    {
        if (pluginHolder == nullptr || pluginHolder->processor == nullptr)
            return -144.0f;
        if (auto* proc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get()))
            return proc->getAnalyserHub().getLatestInputRmsDb();
        return -144.0f;
    }

    void handlePowerThrottleTick()
    {
        if (shuttingDown_ || bootAborted || ! initialised_ || hiddenInTray_ || cachedEditor == nullptr)
            return;

        // OBS / 直播采集自动保护（Challenge 2）：
        //   · 窗口尺寸锁定 / 绿幕 #00FF00 / （真透明 且 检测到主流直播软件 5s 节流运行中）-> 自动保护防冻结/防降帧；
        //   · 普通桌面无推流软件透明陪伴态仍保留 P02 智能节能。
        const double nowSec      = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const bool isGreen       = PinkXP::isGreenScreenBackdrop();
        const bool isTransparent = PinkXP::isOsWindowTransparentBackdrop();
        const bool broadcasterRunning = (! windowSizeLocked_ && ! isGreen && isTransparent)
                                            ? broadcasterMonitor_.isBroadcasterRunning (nowSec)
                                            : false;
        const bool videoExportRunning = cachedEditor->isMilkdropExportBusy();
        const bool captureProtected = videoExportRunning
                                   || y2k::standalone::computeCaptureProtected (
                                          windowSizeLocked_, isGreen, isTransparent, broadcasterRunning);

        y2k::standalone::PowerThrottleInput in;
        in.autoPowerSaveEnabled   = autoPowerSave_;
        in.captureProtected       = captureProtected;
        in.hasActiveMilkdrop      = cachedEditor->hasActiveMilkdropModule();
        in.latestAudioRmsDb       = readLatestInputRmsDbLockFree();
        in.nowSeconds             = nowSec;
        in.lastInteractionSeconds = cachedEditor->getLastUiInteractionTimeSec();
        in.lastActiveInputSeconds = cachedEditor->getLastActiveUiInputTimeSec();
        in.appProcessIsForeground = juce::Process::isForegroundProcess();
        in.userRequestedFps       = cachedEditor->GetUserRequestedFpsLimit();
        in.ecoFps                 = y2k::standalone::kPowerDefaultEcoFps;

        if (autoPowerSave_ && ! captureProtected)
        {
           #if JUCE_WINDOWS
            // 全屏 D3D 游戏切换有时会被 Windows 剥离后台窗口的 WS_EX_TOPMOST 位（而 Editor 的 alwaysOnTopActive 仍为 true）；
            // 一旦玩家按 Alt+Tab 切出到非置顶普通窗口，立即补回置顶位，既恢复用户固定的置顶层级，也防止被最大化普通窗口误判遮挡。
            if (! wallpaperModeActive_ && mainWindow != nullptr && mainWindow->isVisible() && ! mainWindow->isMinimised()
                && cachedEditor->isAlwaysOnTopActive())
            {
                if (auto* mainHwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle()))
                {
                    if (::IsWindow (mainHwnd) && ((::GetWindowLongPtrW (mainHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0))
                    {
                        HWND fg = ::GetForegroundWindow();
                        const bool fgIsExternalTopmost = (fg != nullptr && fg != mainHwnd
                                                          && ((::GetWindowLongPtrW (fg, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0));
                        if (! fgIsExternalTopmost)
                            cachedEditor->setAlwaysOnTopActive (true);
                    }
                }
            }
           #endif

            std::vector<void*> visibleHandles;
            if (mainWindow != nullptr && mainWindow->isVisible() && ! mainWindow->isMinimised())
                if (void* mainH = mainWindow->getWindowHandle())
                    visibleHandles.push_back (mainH);

            const auto floatHandles = cachedEditor->getVisibleFloatingMeterWindowHandles();
            visibleHandles.insert (visibleHandles.end(), floatHandles.begin(), floatHandles.end());

            if (visibleHandles.empty())
            {
                const auto probe = y2k::standalone::probeOsPowerOcclusion (
                    mainWindow != nullptr ? mainWindow->getWindowHandle() : nullptr,
                    /*respectOwnZOrderAboveForeground=*/true);
                in.fullscreenOccluded   = probe.fullscreenOccluded;
                in.screenLockedOrAsleep = probe.screenLockedOrAsleep;
            }
            else
            {
                bool allOccluded = true;
                bool anyLocked   = false;
                for (void* h : visibleHandles)
                {
                    const bool respectZ = ! wallpaperModeActive_;
                    const auto probe = y2k::standalone::probeOsPowerOcclusion (
                        h, /*respectOwnZOrderAboveForeground=*/respectZ);
                    if (probe.screenLockedOrAsleep)
                        anyLocked = true;
                    if (! probe.fullscreenOccluded)
                        allOccluded = false;
                }
                in.fullscreenOccluded   = allOccluded;
                in.screenLockedOrAsleep = anyLocked;
            }
        }

        const auto dec = powerThrottleController_.evaluate (in);
        if (dec.changed || cachedEditor->getPowerThrottleMode() != dec.mode)
        {
            cachedEditor->setPowerThrottleMode (dec.mode, in.ecoFps);
            refreshTrayTooltip();
        }

        // 桌宠全屏游戏 / 全屏视频 / 锁屏自动隐身（独立按桌宠所在显示器探测，多屏互不干扰；退全屏立刻无缝恢复）
        if (cachedEditor->hasActiveVirtuPet() && ! cachedEditor->isVirtuPetHiddenInTray() && ! cachedEditor->isVirtuPetMinimised())
        {
            if (cachedEditor->isVirtuPetAutoHideFullscreenEnabled())
            {
                const auto petProbe = y2k::standalone::probeOsPowerOcclusion (
                    cachedEditor->getVirtuPetWindowHandle(),
                    /*respectOwnZOrderAboveForeground=*/false);
                cachedEditor->setVirtuPetHiddenByFullscreen (petProbe.fullscreenOccluded || petProbe.screenLockedOrAsleep);
            }
            else
            {
                cachedEditor->setVirtuPetHiddenByFullscreen (false);
            }
        }
    }

    void syncSteamExitWindowCloseGuard() noexcept
    {
       #if JUCE_WINDOWS
        if (shuttingDown_ || bootAborted || ! y2k::steam::backendLinked())
            return;

        const juce::int64 nowMs = juce::Time::currentTimeMillis();
        const bool steamAvail   = y2k::steam::available();
        if (steamAvail)
        {
            steamEverConnectedThisSession_ = true;
            steamDisconnectedTimestampMs_  = 0;
        }
        else if (steamEverConnectedThisSession_ && steamDisconnectedTimestampMs_ == 0)
        {
            steamDisconnectedTimestampMs_ = nowMs;
        }

        const bool recentlyDetached = (steamDisconnectedTimestampMs_ > 0)
                                   && (nowMs >= steamDisconnectedTimestampMs_)
                                   && ((nowMs - steamDisconnectedTimestampMs_) <= 20000);
        const bool connectedOrRecent = steamAvail || recentlyDetached;

        steamExitWindowCloseGuard_.setSteamState (connectedOrRecent, recentlyDetached, /*sampleForegroundNow=*/true);
        if (connectedOrRecent)
            steamExitWindowCloseGuard_.syncDesktopTopLevelWindows();
       #endif
    }

    void timerCallback() override
    {
        y2k::steam::tick();
        y2k::ach::onSteamTick();
        syncSteamExitWindowCloseGuard();

        // 非正常态（frozen / silenceEco / 桌宠因全屏隐身）以 5Hz 轮询，保证恢复播放/退全屏 <= 200ms 瞬时唤醒；
        // 常规态降回 1Hz（1000ms），满足 Steam RunCallbacks >= 1Hz 要求并省去 80% 空闲定时器唤醒。
        const bool fastPowerPoll = (powerThrottleController_.currentMode() != y2k::standalone::PowerThrottleMode::normal)
                                || (cachedEditor != nullptr
                                    && cachedEditor->isVirtuPetHiddenByFullscreen()
                                    && ! cachedEditor->isVirtuPetHiddenInTray());
       #if JUCE_MAC
        constexpr int kNormalTimerMs = 200;
       #else
        constexpr int kNormalTimerMs = 1000;
       #endif
        const int curIntervalMs  = getTimerInterval();
        const int wantIntervalMs = fastPowerPoll ? 200 : kNormalTimerMs;
        if (curIntervalMs != wantIntervalMs)
            startTimer (wantIntervalMs);

        if (fastPowerPoll)
            handlePowerThrottleTick();

        const int subTickStep = (curIntervalMs >= 900) ? 5 : 1;
        audioActivityPollSubTick_ += subTickStep;
        if (audioActivityPollSubTick_ >= 5)
        {
            audioActivityPollSubTick_ = 0;
           #if JUCE_MAC
            if (! shuttingDown_ && ! bootAborted && ! audioSuspendedForTray_
                && selectedAudioSourceId_ == "loopback:default")
                pollMacOutput();
           #endif
            if (! fastPowerPoll)
                handlePowerThrottleTick();

           #if JUCE_WINDOWS
            // Reuse the worker's device/process watch without enumerating on the UI timer.
            if (!shuttingDown_ && !bootAborted && !audioSuspendedForTray_
                && cachedEditor != nullptr && loopback != nullptr
                && loopback->isWaitingForTarget() != shownWaitingForTarget_)
                populateAudioSources (*cachedEditor);
            pollWallpaperHealthTick();
           #endif

            if (! shuttingDown_ && ! bootAborted && pollSustainedAudioActivityFromHub())
                dailyActivityScheduler_.recordSustainedAudioActivity (juce::Time::currentTimeMillis());

            if (y2k::steam::backendLinked())
            {
                const bool windowVisibleNow = ! hiddenInTray_
                                           && ! wallpaperModeActive_
                                           && mainWindow != nullptr
                                           && mainWindow->isVisible()
                                           && ! mainWindow->isMinimised()
                                           && (powerThrottleController_.currentMode()
                                               != y2k::standalone::PowerThrottleMode::frozen);
                if (windowVisibleNow)
                {
                    reviewSessionVisibleSeconds_ = juce::jmin (3600.0, reviewSessionVisibleSeconds_ + 1.0);
                    // 跨本地自然日同步推进独立活跃天数（避免常驻不关机用户天数停在 1）
                    const auto today = y2k::review::formatLocalCalendarDay (juce::Time::getCurrentTime());
                    if (today.isNotEmpty() && today != lastRecordedSteamDay_)
                    {
                        auto& s = getUserSettings();
                        steamDistinctActiveDays_ = y2k::review::recordStandaloneLaunchCalendarDay (s, today);
                        lastRecordedSteamDay_    = today;
                        s.saveIfNeeded();
                    }
                }
                if (! steamReviewPromptShown_)
                    evaluateSteamReviewBannerEligibility();
            }
        }
       #if JUCE_MAC
        guardTransparentBackdropAgainstNativeFullScreen();
       #endif
    }

    // ----------------------------------------------------
    // 云存档安全网：audioSetup 设备存在性校验
    //
    //   Auto-Cloud 同步过来的 settings 里，audioOutputDeviceName /
    //   audioInputDeviceName 是**源机器**的具体设备名。目标机器没有该设备时：
    //     1) JUCE StandalonePluginHolder 打开设备会失败（不弹窗），随后
    //        initialise(..., selectDefaultDeviceOnFailure=true) 回退到默认设备；
    //     2) 但回退结果不会立刻写回 settings —— 崩溃/强杀后下次启动又走一遍。
    //   这里在设备已经打开之后与 settings 对账：
    //     · 名字/类型对得上 → 什么都不做；
    //     · 对不上 → 把实际设备名、设备类型、通道掩码写回去（静默，无提示）。
    //   对非云存档用户同样受益：换声卡 / 拔掉 USB 声卡后不再需要手动重选。
    // ----------------------------------------------------
    void reconcileAudioSetupAfterRestore()
    {
        if (pluginHolder == nullptr)
            return;

        auto* settings = appProperties.getUserSettings();
        if (settings == nullptr)
            return;

        auto xml = settings->getXmlValue ("audioSetup");
        if (xml == nullptr)
            return;

        auto& adm  = pluginHolder->deviceManager;
        const auto live = adm.getAudioDeviceSetup();

        // 一个设备都没打开 → 保留原存档，等用户下次带设备启动再说。
        if (live.outputDeviceName.isEmpty() && live.inputDeviceName.isEmpty())
            return;

        const juce::String savedOut  = xml->getStringAttribute ("audioOutputDeviceName");
        const juce::String savedIn   = xml->getStringAttribute ("audioInputDeviceName");
        const juce::String savedType = xml->getStringAttribute ("deviceType");

        bool repaired = false;

        if (savedOut.isNotEmpty() && live.outputDeviceName.isNotEmpty()
            && live.outputDeviceName != savedOut)
        {
            xml->setAttribute ("audioOutputDeviceName", live.outputDeviceName);
            repaired = true;
        }

        if (savedIn.isNotEmpty() && live.inputDeviceName.isNotEmpty()
            && live.inputDeviceName != savedIn)
        {
            xml->setAttribute ("audioInputDeviceName", live.inputDeviceName);
            repaired = true;
        }

        if (auto* dev = adm.getCurrentAudioDevice())
        {
            const auto typeName = dev->getTypeName();
            if (typeName.isNotEmpty() && typeName != savedType)
            {
                xml->setAttribute ("deviceType", typeName);
                repaired = true;
            }
        }

        if (! repaired)
            return;

        // 通道掩码按"实际打开的设备"重写，避免下次启动又因旧设备的通道数不匹配
        //   再回退一次（例如源机器 8 通道声卡 → 目标机器 2 通道板载）。
        if (! live.useDefaultOutputChannels)
            xml->setAttribute ("audioDeviceOutChans", live.outputChannels.toString (2));
        if (! live.useDefaultInputChannels)
            xml->setAttribute ("audioDeviceInChans", live.inputChannels.toString (2));

        settings->setValue ("audioSetup", xml.get());
        settings->saveIfNeeded();

        Y2K_DIAGC ("AUDIO", "audioSetup repaired -> out='" + live.outputDeviceName
                                + "' in='" + live.inputDeviceName + "'");
        Y2K_LOG ("[audio] audioSetup repaired after restore: out="
                     + live.outputDeviceName + " in=" + live.inputDeviceName);
    }

    // ----------------------------------------------------
    // 恢复主窗口 bounds：
    //   读 settings 里的 window.{x,y,w,h}，若四项存在则尽量恢复；
    //   只有"四项缺失 / 数值明显损坏 / 显示器表为空"才返回 false 让调用方兜底。
    //   · 窗口几何永不因"屏幕变了"而丢弃：拔屏 / 改分辨率 / 主副屏互换时
    //     夹到离窗口最近的显示器工作区（v2.9.9 补充）。
    //   · 伪全屏状态由 window.fullscreen 单独承载，不在这里处理 —— 需要在
    //     窗口上屏（peer 就绪）后由 Editor::restorePseudoFullScreen() 恢复。
    // ----------------------------------------------------
    bool restoreMainWindowBounds()
    {
        if (mainWindow == nullptr) return false;

        auto& s = getUserSettings();
        if (! (s.containsKey ("window.x") && s.containsKey ("window.y")
            && s.containsKey ("window.w") && s.containsKey ("window.h")))
            return false;

        const int x = s.getIntValue ("window.x",  0);
        const int y = s.getIntValue ("window.y",  0);
        const int w = s.getIntValue ("window.w", -1);
        const int h = s.getIntValue ("window.h", -1);

        // 基础合法性检查：只拒绝"明显损坏"的值（0 / 负数 / 极端值）。
        //   v2.9.9 补充：下限从 320×240 放宽到 64×32 —— stick 条、compact 预设
        //   可能低于旧阈值，旧逻辑会把完全合法的存档当损坏直接丢弃。
        if (w < 64 || h < 32 || w > 32768 || h > 32768) return false;

       #if JUCE_MAC
        // bug3：本次启动会进入原生全屏时，不按存档的小窗口尺寸恢复 ——
        //   旧存档里可能留着"进全屏前"的尺寸（甚至是残缺的条状高度），
        //   先恢复成小窗口再进全屏会让布局/画面闪一下，且全屏下几何无意义。
        //   全屏尺寸由系统的 setFullScreen 决定（restorePseudoFullScreen 之后）。
        if (s.getBoolValue ("window.nativeFullScreen", false))
            return false;
       #endif

        juce::Rectangle<int> target (x, y, w, h);

        const auto& disp = juce::Desktop::getInstance().getDisplays();

        // ---------------------------------------------------------------
        // 选"落点显示器"：
        //   1) 优先取与 target 交集最大者（正常情况就是窗口所在屏）；
        //   2) 与所有屏都没有交集（拔掉副屏 / 改分辨率 / 主副屏互换）时，
        //      取"离窗口中心最近"的屏。
        //
        //   ★ v2.9.9 补充：旧实现是"交集不足 50% 直接 return false"，这是
        //     "无法还原上次窗口"的第二大来源 —— 一份完全合法的存档被判定
        //     为无效，回落到默认位置，且下次退出会把默认位置写回存档，
        //     原几何永久丢失。现在改为"只夹取、不放弃"。
        // ---------------------------------------------------------------
        const juce::Displays::Display* best = nullptr;
        int bestArea = 0;
        for (const auto& d : disp.displays)
        {
            const auto inter = d.userArea.getIntersection (target);
            const int  a     = inter.getWidth() * inter.getHeight();
            if (a > bestArea) { bestArea = a; best = &d; }
        }

        if (best == nullptr)
        {
            // 完全不在任何显示器上：按"窗口中心到工作区最近点"的平方距离取最近屏。
            //   注意不能用 getDisplayForRect —— 无交集时它的回退不是"最近屏"。
            const auto centre = target.getCentre();
            juce::int64 bestDist = (juce::int64) 1 << 62;

            for (const auto& d : disp.displays)
            {
                const auto ua = d.userArea;
                if (ua.isEmpty())
                    continue;

                const juce::Point<int> nearest (juce::jlimit (ua.getX(), ua.getRight(),  centre.x),
                                                juce::jlimit (ua.getY(), ua.getBottom(), centre.y));
                const juce::int64 dx = (juce::int64) nearest.x - (juce::int64) centre.x;
                const juce::int64 dy = (juce::int64) nearest.y - (juce::int64) centre.y;
                const juce::int64 dist = dx * dx + dy * dy;

                if (dist < bestDist)
                {
                    bestDist = dist;
                    best     = &d;
                }
            }
        }

        if (best == nullptr) return false;   // 显示器表为空（理论上到不了）

        // ---------------------------------------------------------------
        // 防御性收缩 / 越界夹取：
        //   · 正常窗口（完全在 userArea 内）逐轴夹取后坐标不变；
        //   · 老存档里"伪最大化覆盖任务栏"的窗口自动缩回工作区
        //     （否则任务栏被盖 + PopupMenu / ComboBox 不可见）；
        //   · 拔屏后残留的窗口被拉回最近的屏，而不是回落到默认位置；
        //   · 全程只用 setBounds，不会触发 juce::ResizableWindow::setFullScreen
        //     / Windows SW_SHOWMAXIMIZED。
        // ---------------------------------------------------------------
        {
            const auto ua = best->userArea;
            const int w2 = juce::jmin (target.getWidth(),  ua.getWidth());
            const int h2 = juce::jmin (target.getHeight(), ua.getHeight());
            const int x2 = juce::jlimit (ua.getX(), ua.getRight()  - w2, target.getX());
            const int y2 = juce::jlimit (ua.getY(), ua.getBottom() - h2, target.getY());
            target = { x2, y2, w2, h2 };
        }

        // 先放宽 Editor constrainer（含 min/max），避免 compact 存档在 setBounds
        //   时被默认最小高度夹高（如 horizontal bar 的条状窗口）。
        if (cachedEditor != nullptr)
            cachedEditor->prepareConstrainerForWindowRestore (target.getWidth(), target.getHeight());

        mainWindow->setBounds (target);

        // v2.x 修复：若恢复出的窗口尺寸超过编辑器 constrainer 上限（1600×1100，
        //   例如上次退出时窗口是伪全屏/userArea 尺寸），放宽编辑器 constrainer 使其
        //   能容纳当前尺寸，否则 Hide/Show 切 chrome 会经 setBoundsConstrained 把
        //   编辑器夹回 1600 宽，窗口跟着被压小（与双击伪全屏同源的问题）。
        if (cachedEditor != nullptr)
            cachedEditor->relaxConstrainerForWindowSize (target.getWidth(), target.getHeight());

        return true;
    }

    // 关闭前保存窗口 bounds 到 settings
    //
    // ★ 关键幂等化（2026-05）：持久化的 window.{x,y,w,h} 始终写入"show 态等效尺寸"。
    //   如果退出时窗口处于 hide 态（chromeVisible=false），先把尺寸反算回 show 态：
    //     · 贴顶 hide 态（窗口中心位于屏幕上半）：顶边 y 不变，高度 +62 → 底边下移 62
    //     · 贴底 hide 态（窗口中心位于屏幕下半）：底边不变，顶边 y -= 62，高度 +62
    //   这样启动时 restoreMainWindowBounds 恢复的永远是"show 态窗口"，随后
    //   setChromeVisible(savedChrome=false) 会走标准 Hide 路径在该 show 态窗口上
    //   做一次 -62 收缩，得到与运行时点 Hide 完全等价的 hide 态。
    //   首次用户点 Show 时即可走主路径直接 setBounds(savedTopBoundsBeforeHide)
    //   严格幂等回到启动时恢复的 show 态窗口，彻底消除"重开后 Hide→Show 尺寸变化"的 bug。
    void saveMainWindowBounds()
    {
        if (mainWindow == nullptr) return;

        // ★ v2.9.9 补充：删除"最小化就不保存"的早退。
        //   JUCE 的 ComponentPeer::handleMovedOrResized() 在窗口最小化时
        //   （isMinimised() 为真）不会把原生窗口矩形同步回 Component，因此
        //   mainWindow->getBounds() 此时仍然是"最小化前的正常 bounds" ——
        //   正是要落盘的值。旧早退会让"最小化后从任务栏关闭"跳过写入，
        //   叠加当时 sanitize 先删 key 的行为，直接丢光整份窗口存档。
       #if JUCE_MAC
        // macOS 原生全屏：getBounds() 返回的是全屏矩形，落盘会得到
        //   "铺满整屏但不是全屏"的坏存档，且是幂等覆盖（一旦写入就回不去）。
        //   这里直接跳过窗口几何写入，保留进入全屏前的合法存档；
        //   Windows 的伪全屏有自己的 preFullScreenBounds 路径，不受影响。
        //
        //   ★ 另存 window.nativeFullScreen：旧版本只跳过几何、不记录状态，
        //     导致"全屏中直接退出"后重启永远回到小窗口（用户看到的正是
        //     布局按全屏铺好后下边被裁掉一截）。启动时由 initialise() 在
        //     窗口上屏后按该值重新进入原生全屏。
        const bool minimisedFromNativeFs = wasNativeFullScreenBeforeMinimise_ && ! hiddenInTray_;
        const bool backdropPseudoFs = cachedEditor != nullptr && cachedEditor->isPseudoFullScreen();
        const bool backdropTransitionFs = backdropLayoutHold_ && backdropRestoreFullScreen_
                                          && ! backdropFullScreenBounds_.isEmpty();
        const bool wasNativeFullScreen = mainWindow->isFullScreen()
            || ((hiddenInTray_ || pendingHideAfterFullScreenExit_) && wasNativeFullScreenBeforeTray_)
            || minimisedFromNativeFs
            || backdropPseudoFs
            || backdropTransitionFs;
        getUserSettings().setValue ("window.nativeFullScreen", wasNativeFullScreen ? 1 : 0);

        // ★ bug3 修复：全屏中退出时，模块布局是按"整屏 canvas"存的，几何也必须存
        //   同一尺寸 —— 旧实现只跳过几何写入、保留上一次的普通窗口尺寸，重启后
        //   先按小窗口恢复布局（所有模块被挤到上方 / 露不全），再进全屏。
        //   现在把当前（全屏）几何一并落盘：重启→恢复同尺寸窗口→布局坐标一致
        //   → 350ms 后进入原生全屏，画面与退出前完全一致。
        //   注意：全屏态不做下面的 hide 反算（全屏下 setAutoHideMode 不收缩窗口）。
        if (wasNativeFullScreen)
        {
            const auto b = backdropTransitionFs ? backdropFullScreenBounds_
                               : ((mainWindow->isFullScreen() || backdropPseudoFs) && mainWindow->isVisible())
                                     ? mainWindow->getBounds()
                                     : (minimisedFromNativeFs && preMinimiseFsBoundsValid_)
                                           ? preMinimiseFsBounds_
                                           : (preTrayBoundsValid_ ? preTrayMainWindowBounds_ : mainWindow->getBounds());
            if (b.getWidth() >= 64 && b.getHeight() >= 32)
            {
                auto& s = getUserSettings();
                s.removeValue ("window.x");
                s.removeValue ("window.y");
                s.removeValue ("window.w");
                s.removeValue ("window.h");
                s.setValue ("window.x", b.getX());
                s.setValue ("window.y", b.getY());
                s.setValue ("window.w", b.getWidth());
                s.setValue ("window.h", b.getHeight());
            }
            getUserSettings().setValue ("window.fullscreen", 0);
            return;
        }
       #endif

        // 若窗口已经被 hide（shutdown 阶段的二次调用），跳过 —— 真正的 save
        //   已经在 requestRealQuit() 里做过了。注意：若是从托盘直接点"Quit Y2Kmeter"
        //   退出（hiddenInTray_ == true），改用进托盘前快照的有效 bounds，保证窗口位置、
        //   伪全屏（preFullScreenBounds + window.fullscreen）与 Hide-Chrome 状态完整落盘。
        juce::Rectangle<int> b;
        if (wallpaperModeActive_ && preWallpaperBoundsValid_)
        {
            b = preWallpaperMainWindowBounds_;
        }
        else if (mainWindow->isVisible())
        {
            b = mainWindow->getBounds();
        }
        else if (hiddenInTray_ && preTrayBoundsValid_)
        {
            b = preTrayMainWindowBounds_;
        }
        else
        {
            return;
        }

        // 兜底有效性检查：极小 / 负数尺寸（存档损坏或平台异常）不写入，
        //   避免把一份坏几何覆盖到原本正确的存档上。
        if (b.getWidth() < 64 || b.getHeight() < 32) return;

        // 伪全屏中退出：落盘"进入伪全屏前"的 bounds。
        //   否则下次启动会恢复成一个铺满整块屏、但不处于全屏态的普通窗口
        //   （VJ 场景里"演出结束直接关软件"非常常见）。此时也跳过下面的 hide 反算：
        //   全屏态下 setAutoHideMode 并不会真的收缩窗口，反算会多算出 chrome 高度。
        bool leavingFromPseudoFullScreen = false;

        const bool effectivePseudoFull = wallpaperModeActive_
                                             ? preWallpaperPseudoFs_
                                             : (cachedEditor != nullptr && cachedEditor->isPseudoFullScreen());
        if (effectivePseudoFull && cachedEditor != nullptr)
        {
            const auto pre = cachedEditor->getPreFullScreenBounds();
            if (! pre.isEmpty())
            {
                b = pre;
                leavingFromPseudoFullScreen = true;
            }
        }

        // v3.7：Hide 态不再收缩/拉伸顶层窗口高度（整窗几何与 Show 态严格一致，释放的顶栏/底栏空间
        //   由 ModuleWorkspace 内部等比纵向拉伸模块填满），因此此处直接落盘当前窗口几何，无需再 +kChromeShrink 反算。
        juce::ignoreUnused (leavingFromPseudoFullScreen);

        auto& s = getUserSettings();
        // 先显式 remove，再 setValue —— 等价于"用当前值覆盖"，彻底剔除任何
        //   由老版本留下的同名脏值（例如 Win32 下极少数情况下 PropertyFile
        //   把同一 key 写成了格式错误的字符串，再读时会得到 0）。
        s.removeValue ("window.x");
        s.removeValue ("window.y");
        s.removeValue ("window.w");
        s.removeValue ("window.h");
        s.setValue ("window.x", b.getX());
        s.setValue ("window.y", b.getY());
        s.setValue ("window.w", b.getWidth());
        s.setValue ("window.h", b.getHeight());

        // ★ v2.9.9 补充：伪全屏状态一并落盘。
        //   旧版本只写"进入全屏前"的 bounds、不写状态位，导致"全屏中直接关
        //   软件"后下次启动永远回不到全屏（用户感知为"全屏没进存档"）。
        //   恢复动作由 initialise() 在窗口上屏后的 callAsync 里调用
        //   Editor::restorePseudoFullScreen() —— 必须等 peer 就绪，
        //   Windows 伪全屏要按物理像素贴合当前显示器工作区。
        s.setValue ("window.fullscreen", effectivePseudoFull ? 1 : 0);
    }

    // ----------------------------------------------------
    // 清洗 settings：删除已被本版本淘汰的老 key + 清空本版本管理的所有 key，
    //   然后由 saveUiAndAudioState / savePluginState / saveMainWindowBounds
    //   用当前值重写一遍。这样每次关闭得到的 settings 都是一份干净的"本版本
    //   标准快照"，不会被老版本可能留下的脏数据 / 格式变更 / 残留字段影响。
    //
    //   注：JUCE 内部 StandalonePluginHolder 维护的 "audioSetup" 等字段是
    //   该框架自行管理的，我们**不碰**，避免重置用户的音频设备选择。
    // ----------------------------------------------------
    void sanitizeLegacySettings()
    {
        auto& s = getUserSettings();

        // ---- 1) 清除任何本版本已经不再使用（但可能在老版本存在）的旧 key ----
        //        将来版本如果需要淘汰新的 key，在下面追加 s.removeValue("...") 即可。
        //        MSVC 不支持零长度数组，所以这里用直列 removeValue 语句的形式（即
        //        使目前没有需要清的老 key，也不会产生任何运行时开销 —— PropertyFile
        //        对不存在的 key 调 removeValue 是 no-op）。
        //        示例：
        //          s.removeValue ("ui.oldFoo");
        //          s.removeValue ("audio.oldBar");
        //
        // 成就精简（16 → 7）后，"置顶时长"不再有对应成就：
        //   把老存档里残留的累计键清掉（幂等；不存在时是 no-op，
        //   不影响「长跑选手 / 深潜」仍在使用的 runtimeSeconds / presetCount）。
        s.removeValue ("steam.topmostSeconds");

        // P01 Round 2：遥测标识已统一迁移至独立非云端 Y2Kmeter.telemetry（不入 Steam Auto-Cloud，
        //   也不随 handleExportSettings() 导出克隆）；清理老版 Y2Kmeter.settings 中残留的 telemetry.* 键。
        s.removeValue ("telemetry.clientId");
        s.removeValue ("telemetry.lastPingUtcDay");
        s.removeValue ("telemetry.lastPingChannel");
        s.removeValue ("telemetry.lastPluginPingUtcDay");

        // 已退役的旧功能键：静默清理
        s.removeValue ("ui.pinToDesktop");
        s.removeValue (y2k::standalone::kKeyPendingCliBackdrop);
        s.removeValue (y2k::standalone::kKeyPendingCliWallpaper);
        s.removeValue ("ui.autoWakeOnMusic");
        s.removeValue ("ui.autoWakeTimeoutSec");
        s.removeValue ("ui.obsOverlayMode");
        s.removeValue ("ui.obsPreferredBackdrop");
        s.removeValue ("ui.obsPreferredResolution");
        s.removeValue ("ui.obsLocalExportEnabled");
        s.removeValue ("ui.obsWebSocketEnabled");
        s.removeValue ("ui.obsWebSocketPort");

       #if JUCE_MAC
        // macOS 的 Close-to-Tray 改用独立键 ui.macCloseToTray（默认 false，× 即退出）；
        //   清掉旧版写入的 ui.closeToTray（其默认 true 会让 × 只把窗口藏进菜单栏）。
        s.removeValue ("ui.closeToTray");
       #endif

        // ---- 2) 清除本版本管理的 key —— 随后会由保存函数写入最新值 ----
        //   ★ v2.9.9 补充：window.* / window.fullscreen 已从本名单移出。
        //     原因：本函数先删、saveMainWindowBounds 后写，而后者在
        //     "窗口不可见"时会早退。一旦早退，窗口几何就被永久删除，
        //     下次启动只能回落到默认位置 —— 这正是"偶发无法还原上次
        //     窗口"的根因（最小化后从任务栏关闭是最常见触发路径）。
        //     现在改为：这里不碰窗口几何；saveMainWindowBounds 成功时
        //     按"先 remove 再 set"逐键覆盖（等价于清空重写），失败时
        //     自然保留上一次的合法存档。
        const char* const managedKeys[] = {
            "settings.schemaVersion",
            "ui.chromeVisible",
            "ui.alwaysOnTop",
            "ui.autoPowerSave",
            "ui.windowSizeLocked",
            "ui.minimizeToTray",
            kCloseToTrayKey,
            "ui.closePromptMuted",
            "ui.trayHintShown",
            "ui.winampTrayHintShown",
            "ui.wallpaperHintShown",
            "ui.wallpaperMode",
            "ui.firstRunCompleted",
            "ui.autostartEnabled",
            y2k::standalone::kKeyAutostartUserOptOut,
            y2k::standalone::kKeyAutostartInstallerApplied,
            y2k::standalone::kKeyJumpListSignature,
            y2k::standalone::kKeyAutostartLaunchMode,
            y2k::standalone::kKeySteamAutostartMode,
            "ui.fpsLimit",
            "ui.fftSize",
            "ui.toyLevel",
            "ui.themeId",
            "ui.skinId",
            "ui.followThemeIcon",
            "ui.pixelVariant",
            "ui.metalVariant",
            "ui.backdropMode",
            "ui.transparentOpacity",
            "ui.clickThroughHintMuted",
            "ui.clickThroughHintDue",
            "ui.lastActiveTimestampMs",
            "audio.sourceId",
            "audio.appDisplayName",
            "audio.deviceDisplayName",
            "milkdrop.currentPreset",
            "filterState",     // 插件状态（模块/布局 XML）— 保证用当前值重写
            // 调色板重构（R22）：主题相关键纳入保护式重写，
            //   启动/退出路径不会被丢弃（custom 键仅在 custom 激活时重写）。
            "ui.customPrimary",
            "ui.customSecondary",
            "ui.customSpec",
            "ui.customThemeName",
            "ui.presetPattern",
            "ui.presetIcon",
            "ui.themeLibrary"
        };
        for (auto* k : managedKeys)
            s.removeValue (k);

        // ---- 3) 写入本版本 schema 标记（未来可据此识别老存档，做迁移/丢弃）
        s.setValue ("settings.schemaVersion", 1);
    }

    // ----------------------------------------------------
    // 把所有需要持久化的设置一次性落盘。带"已执行过"守卫 —— 无论走
    // systemRequestedQuit（用户点 ×）还是 shutdown（JUCE 应用退出）
    // 还是两条都走，本函数里的完整序列只会发生一次，保证：
    //   sanitize（清掉所有本版本管理的 key + 可能的老版本脏数据）
    //     → 窗口 bounds / UI / 音频源 / 主题 重写
    //     → plugin state（模块/布局 XML）重写
    //     → 立刻 saveIfNeeded 刷盘
    // 是一组"原子的覆盖写入"，绝不会出现"sanitize 跑了两次却只 save 一次
    // filterState"这种中间态 —— 那正是上个版本导致"每次重开回到默认状态"的 bug。
    // ----------------------------------------------------
    void persistAllSettings()
    {
        if (alreadyPersisted) return;
        alreadyPersisted = true;

        flushCurrentStateToDisk();
    }

    // 不带幂等守卫的"立刻把当前运行时状态刷到磁盘" —— 用于 Save 预设等需要
    // 在程序仍在运行时把 settings 文件拷贝出去的场景。调完后用户还可以继续
    // 操作，随后的正常关闭路径仍能再刷一次。
    void flushCurrentStateToDisk()
    {
        if (cachedEditor != nullptr)
            cachedEditor->flushLayoutAndFloatingStatesToProcessor();

        sanitizeLegacySettings();
        saveMainWindowBounds();
        saveUiAndAudioState();

        if (pluginHolder != nullptr && pluginHolder->processor != nullptr)
            pluginHolder->savePluginState();

        appProperties.saveIfNeeded();
    }

    // ----------------------------------------------------
    // 预设导出：把当前 settings 文件"另存为"到用户指定路径
    //   · 完全静默 —— 不弹任何 AlertWindow（用户要求）。
    //   · 失败时仅通过 DBG 输出日志；成功时不做任何可见反馈。
    //   · 步骤：先把当前运行时状态刷到物理文件 → File::copyFileTo。
    // ----------------------------------------------------
    void handleExportSettings (juce::File dest)
    {
        if (dest == juce::File{}) return;

        // 1) 先把当前运行时状态全部落到 PropertiesFile 的物理文件，
        //    保证导出快照包含用户所有未落盘的最新修改
        flushCurrentStateToDisk();

        // 2) 拿到 PropertiesFile 的实际磁盘文件
        auto* props = appProperties.getUserSettings();
        const juce::File src = (props != nullptr ? props->getFile() : juce::File{});
        if (src == juce::File{} || ! src.existsAsFile())
        {
            DBG ("handleExportSettings: settings file does not exist on disk yet");
            return;
        }

        // 3) 复制到目标路径（父目录不存在则自动创建；同名覆盖由 FileChooser
        //    的 warnAboutOverwriting 确认过，这里直接覆盖）
        dest.getParentDirectory().createDirectory();
        const bool ok = src.copyFileTo (dest);
        if (! ok)
            DBG ("handleExportSettings: copy failed -> " + dest.getFullPathName());
        else if (cachedEditor != nullptr && cachedEditor->getWorkspace() != nullptr)
            cachedEditor->getWorkspace()->showStatusToast (y2k::trf ("Saved local preset: {0}", dest.getFileName()));
    }

    // ----------------------------------------------------
    // #09 预设热导入（零进程重启、<10ms 内存级热切换）：
    //   · 100% 兼容所有历史版本与当前版本的 .settings（含旧版双色自定义主题、旧版 skinId=7、
    //     退役模块迁移、五槽 Stick、脱离浮窗、贴画、MilkDrop 视觉状态），同时支持 .y2kpalette 与 .y2kpreset；
    //   · 绝不覆盖本机音频设备（audioSetup / audio.sourceId）、开机自启配置或 Steam 累计统计；
    //   · 自动接入 #10「恢复原布局」快照与 Ctrl+Z 全局撤回链。
    // ----------------------------------------------------
    void handleImportSettings (juce::File src)
    {
        if (src == juce::File{} || (! src.existsAsFile() && ! src.isDirectory()))
        {
            DBG ("handleImportSettings: selected file does not exist");
            return;
        }

        if (cachedEditor == nullptr)
            return;

        auto* props = appProperties.getUserSettings();
        const juce::File currentSettingsFile = (props != nullptr ? props->getFile() : juce::File{});
        if (currentSettingsFile != juce::File{} && src == currentSettingsFile)
        {
            if (auto* ws = cachedEditor->getWorkspace())
                ws->showStatusToast (y2k::tr ("Already using current active settings"));
            return;
        }

        juce::String err;
        if (cachedEditor->hotLoadLocalArchiveFile (src, err))
        {
            syncBackdropWindowMode (false, /*forceReapply=*/true);
            flushCurrentStateToDisk();
            refreshTrayTooltip();
        }
        else if (err.isNotEmpty())
        {
            y2k::ui::PinkXPAlertDialog::showAsync (
                y2k::ui::PinkAlertIcon::warning,
                y2k::tr ("Load Local Preset"),
                err,
                { y2k::tr ("OK") },
                {},
                false,
                mainWindow != nullptr ? mainWindow->getScreenBounds() : juce::Rectangle<int> {});
        }
    }

    // 关闭前保存 UI（chrome 可见性 + 固定置顶状态）与音频源（上次选择的 sourceId）
    void saveUiAndAudioState()
    {
        auto& s = getUserSettings();

        if (cachedEditor != nullptr)
        {
            const bool persistChrome = wallpaperModeActive_
                                           ? preWallpaperChromeVisible_
                                           : cachedEditor->isChromeVisible();
            s.setValue ("ui.chromeVisible", persistChrome);
            // 保存"固定置顶"状态：若当前是因透明穿底或壁纸模式覆盖，还原写入用户进入前的真实偏好
            const bool persistOnTop = wallpaperModeActive_
                                          ? preWallpaperAlwaysOnTop_
                                          : (autoPinnedForClickThrough_
                                                 ? alwaysOnTopBeforeClickThrough_
                                                 : cachedEditor->isAlwaysOnTopActive());
            s.setValue ("ui.alwaysOnTop", persistOnTop);
        }

        const bool persistWallpaperMode = wallpaperModeActive_ || persistWallpaperModeOnExit_;
        s.setValue ("ui.wallpaperMode",          persistWallpaperMode);
        s.setValue ("ui.wallpaperHintShown",     wallpaperHintShown_);

        // 系统托盘偏好：最小化/关闭行为、关闭提醒、首次托盘气泡提示、穿底提示与最近活跃时间戳
        s.setValue ("ui.autoPowerSave",          autoPowerSave_);
        s.setValue ("ui.windowSizeLocked",       windowSizeLocked_);
        s.setValue ("ui.minimizeToTray",         minimizeToTray_);
        s.setValue (kCloseToTrayKey,             closeToTray_);
        s.setValue ("ui.closePromptMuted",       closePromptMuted_);
        s.setValue ("ui.closeWithPetAction",
                    y2k::standalone::closeWithPetPrefToString (closeWithPetPref_));
        s.setValue ("ui.trayHintShown",          trayHintShown_);
        s.setValue ("ui.winampTrayHintShown",    winampTrayHintShown_);
        s.setValue ("ui.firstRunCompleted",      firstRunCompleted_);
        s.setValue ("ui.autostartEnabled",       autostartEnabled_);
        s.setValue (y2k::standalone::kKeyAutostartUserOptOut,       autostartUserOptOut_);
        s.setValue (y2k::standalone::kKeyAutostartInstallerApplied, autostartInstallerApplied_);
        if (jumpListSignature_.isNotEmpty())
            s.setValue (y2k::standalone::kKeyJumpListSignature, jumpListSignature_);
        s.setValue (y2k::standalone::kKeyAutostartLaunchMode,
                    y2k::standalone::autostartLaunchModeToString (autostartLaunchMode_));
        s.setValue (y2k::standalone::kKeySteamAutostartMode,
                    y2k::standalone::steamAutostartModeToString (steamAutostartMode_));
        s.setValue ("ui.clickThroughHintMuted", clickThroughDialogMuted_);
        s.setValue ("ui.clickThroughHintDue",   clickThroughHintDue_);
        lastActiveTimestampMs_ = juce::Time::currentTimeMillis();
        s.setValue ("ui.lastActiveTimestampMs", juce::String (lastActiveTimestampMs_));

        // getCurrentSourceId 已经封装了 loopback vs mic vs 定向程序、默认设备 vs 指定设备 的判定
        s.setValue ("audio.sourceId", getCurrentSourceId());
        // 定向程序采集：连同显示名一起记住 —— 下次启动时程序可能还没开，
        //   没法再从 exe 读版本信息，下拉里要有个像样的名字可显示。
        s.setValue ("audio.appDisplayName",
                    currentAppExe().isNotEmpty() ? currentAppDisplayName() : juce::String());
        s.setValue ("audio.deviceDisplayName",
                    currentDeviceId().isNotEmpty() ? currentDeviceDisplayName() : juce::String());

       #if ! JUCE_WINDOWS
        // 非 Windows：Output 语义走"虚拟回环输入设备"。记住上次命中的名字，
        // 方便下次切换时优先复用，避免把用户选过的 BlackHole/Loopback 挪位。
        s.setValue ("audio.virtualLoopbackInputName", lastVirtualLoopbackInputName);
       #endif

        // 保存当前 UI 主题（PinkXP ThemeId，存整数枚举值）——下次启动时由
        //   initialise() 里的 1.15) 分支读取并 applyTheme 恢复。
        //   · 主题在运行时被 ThemeSwatchBar::mouseDown → PinkXP::applyTheme 修改；
        //     这里只是在退出前快照一次 gCurrentThemeId。
        s.setValue ("ui.themeId",            (int) PinkXP::getCurrentThemeId());
        s.setValue ("ui.skinId",             (int) PinkXP::getCurrentSkin());
        s.setValue ("ui.followThemeIcon", PinkXP::followsThemeIcon() ? 1 : 0);
        s.setValue ("ui.pixelVariant", PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP));
        s.setValue ("ui.metalVariant", PinkXP::getSkinVariant (PinkXP::SkinId::chrome));
        // 背景模式不落盘（ui.backdropMode 已在 managedKeys 中清除），重启一律回到基础默认模式
        s.setValue ("ui.transparentOpacity", (double) PinkXP::getTransparentOpacity());

        // 官方预设的装饰覆盖（调色工作室在预设下改的桌面纹理 / 标题图标）
        {
            const auto decor = PinkXP::getPresetDecor();
            const bool keep  = decor.active && ! PinkXP::isCustomThemeActive()
                            && decor.id == PinkXP::getCurrentThemeId();
            s.setValue ("ui.presetPattern", keep ? (int) decor.pattern : -1);
            s.setValue ("ui.presetIcon",    keep ? decor.titleIconIndex : -1);
        }

        // 若当前为自定义主题，保存：
        //   · 旧键双色（向后兼容降级）
        //   · 新格式完整 ThemeSpec 分享码 + 主题名（调色板重构 R18）
        if (PinkXP::isCustomThemeActive())
        {
            s.setValue ("ui.customPrimary",
                        PinkXP::getCustomPrimary().toString());
            s.setValue ("ui.customSecondary",
                        PinkXP::getCustomSecondary().toString());
            s.setValue ("ui.customSpec",
                        juce::String (PinkXP::getCurrentThemeSpec().shareCode()));
            s.setValue ("ui.customThemeName", PinkXP::getCustomThemeName());
        }

        // 我的主题库（调色板重构 R18：ui.themeLibrary）
        PinkXP::ThemeLibrary::instance().persistToSettings(&getUserSettings());

        if (cachedEditor != nullptr)
        {
            // 保存 FPS 限制档位（30/60/120/0=无上限）
            s.setValue ("ui.fpsLimit", (int) cachedEditor->GetUserRequestedFpsLimit());

            // 保存 FFT size 档位（1024/2048/4096/8192/16384，反馈 #7）
            s.setValue ("ui.fftSize", (int) cachedEditor->GetUserRequestedFftSize());

            // 记录最后一次 Toybox 档位（1/2/3；仅用于诊断，启动时不再恢复）
            s.setValue ("ui.toyLevel", (int) cachedEditor->getToyLevel());

            // 保存当前 Milkdrop 预设索引（-1 表示尚未加载）
            s.setValue ("milkdrop.currentPreset", cachedEditor->GetMilkdropCurrentPresetIndex());
        }
    }

    // ----------------------------------------------------
    // 音频源下拉：只暴露"语义化"的选项，避免把 N 个后端 × M 块物理设备的
    // 笛卡尔积全部罗列出来造成困扰。
    //
    //   1) Microphone Input      —— 系统当前默认的输入设备（麦克风/声卡输入）
    //                              sourceId = "input:default"
    //   2) System Output (Loopback) —— 系统默认渲染端点的混音输出（WASAPI loopback）
    //                              sourceId = "loopback:default"
    //      Windows 上 1) 2) 各是一个子菜单：第一项 "Default (设备名)" 跟随系统默认设备，
    //      其后每个设备一项，只采那一个设备：
    //                              sourceId = "input:device:<端点 ID>" / "loopback:device:<端点 ID>"
    //      · 当前选的设备即使被拔掉 / 不在列表里也保留一项（此时采集器在等它回来）。
    //   3) 定向程序（仅 Windows 10 2004+）—— 收在 "App Audio Capture" 子菜单里，
    //      每个**此刻正在出声**的程序一项（音频会话处于 Active 状态），
    //      只采那个程序（含子进程）的声音，同 OBS 的 Application Audio Capture。
    //      · 一个都没有时放一行灰显提示，子菜单不会凭空消失；
    //      · 列表最后是 "All Apps" 二级子菜单：其余没在出声的程序
    //        （有会话但静音的 + 只有窗口的），暂停中的播放器在这里选；
    //                              sourceId = "app:<exe 文件名>"，如 "app:chrome.exe"
    //      · 列表来自 appTargets（下拉弹出前重新枚举，见 onAudioSourceListRequested）；
    //      · 当前正在采集的程序即使已退出 / 不在列表里也保留一项，
    //        否则下拉框没东西可选中（此时采集器在等它重新启动）。
    //
    // 切换逻辑见 handleAudioSourceChanged()。
    // ----------------------------------------------------
    void populateAudioSources (Y2KmeterAudioProcessorEditor& editor)
    {
        juce::Array<Y2KmeterAudioProcessorEditor::AudioSourceEntry> items;

        shownWaitingForTarget_ = loopback != nullptr && loopback->isWaitingForTarget();

       #if JUCE_WINDOWS
        // 选项 1 / 2：输入设备子菜单、播放设备子菜单
        addDeviceSources (items, inputDevices,  false);
        addDeviceSources (items, outputDevices, true);
       #else
        // 选项 1：麦克风输入（系统默认输入设备）
        items.add ({ "Microphone",
                     "input:default",
                     false });
       #endif

        // 选项 2：系统输出回环（扬声器/耳机里正在播放的一切）
       #if JUCE_MAC
        const bool needsAccess = macAccess.isWaiting()
                              || (macStreamFailed && macDesktopCapture != nullptr && macDesktopCapture->wasAccessDenied());
        items.add ({ needsAccess ? y2k::tr ("Output (permission needed)") : y2k::tr ("Output"),
                     "loopback:default", true });
        if (selectedAudioSourceId_ == "loopback:default" && (needsAccess || macStreamFailed))
        {
            if (needsAccess)
                items.add ({ y2k::tr ("Open System Settings"), "mac:settings", true, {}, true });
            items.add ({ y2k::tr ("Retry"), "mac:retry", true });
        }
       #elif ! JUCE_WINDOWS
        items.add ({ "Output", "loopback:default", true });
       #endif

        // 选项 3..N：定向程序 —— 收进 "App Audio Capture" 子菜单：
        //   · 正在出声的程序直接列在子菜单里；
        //   · 其余程序收在子菜单末尾的 "All Apps" 二级子菜单里。
        //   同一个子菜单的条目必须连续添加（见 ModuleWorkspace 的 addAudioSourceMenuItems）。
        const juce::StringArray appMenu  { kAppSubmenuName };
        const juce::StringArray restMenu { kAppSubmenuName, kAllAppsSubmenuName };
        const juce::String      currentExe = currentAppExe();
        const auto waitingPrefix = shownWaitingForTarget_ ? y2k::tr ("Waiting for app") + " - " : juce::String();

        auto addApp = [&] (const appaudio::AppAudioTarget& app, const juce::StringArray& menu, bool sepBefore = false)
        {
            // 当前目标沿用 currentExe 的大小写，保证与 getCurrentSourceId() 逐字相等
            const bool isCurrent = app.exeName.equalsIgnoreCase (currentExe);
            items.add ({ (isCurrent ? waitingPrefix : juce::String()) + clipDisplayName (app.displayName),
                         makeAppSourceId (isCurrent ? currentExe : app.exeName),
                         true,
                         menu,
                         sepBefore });
        };

        int numDirectItems = 0;
        for (const auto& app : appTargets)
        {
            if (app.isActive)
            {
                addApp (app, appMenu);
                ++numDirectItems;
            }
        }

        if (currentExe.isNotEmpty() && findAppTarget (currentExe) == nullptr)
        {
            // 当前目标已退出（采集器在等它回来）：哪个列表里都没有，单独保留一项
            items.add ({ waitingPrefix + clipDisplayName (currentAppDisplayName()),
                         makeAppSourceId (currentExe),
                         true,
                         appMenu });
            ++numDirectItems;
        }

        if (numDirectItems == 0 && appaudio::isProcessLoopbackSupported())
        {
            // 系统支持、但此刻没有任何程序在出声：留一行灰显提示（sourceId 为空 = 不可选）
            items.add ({ "No apps are playing audio",
                         juce::String(),
                         true,
                         appMenu });
        }

        bool firstInactive = true;
        for (const auto& app : appTargets)
        {
            if (! app.isActive)
            {
                // 活跃程序区与 "All Apps" 二级子菜单之间加一条视觉分隔线
                addApp (app, restMenu, firstInactive);
                firstInactive = false;
            }
        }

        editor.setAudioSourceItems (items, getCurrentSourceId());
    }

   #if JUCE_WINDOWS
    // 一类设备的子菜单："Default (设备名)" + 每个设备一项 + 当前选的设备不在表里时单独保留的一项
    void addDeviceSources (juce::Array<Y2KmeterAudioProcessorEditor::AudioSourceEntry>& items,
                           const juce::Array<WasapiLoopbackCapture::EndpointInfo>&      devices,
                           bool                                                         isOutput) const
    {
        const juce::StringArray menu { isOutput ? ModuleWorkspace::kOutputSourceMenu : ModuleWorkspace::kMicSourceMenu };
        const juce::String      prefix     = isOutput ? kOutputDevicePrefix : kInputDevicePrefix;
        const juce::String      currentId  = selectedAudioSourceId_.startsWith (prefix) ? currentDeviceId() : juce::String();
        bool                    hasCurrent = currentId.isEmpty();

        // 缩短长名称后再区分重名项。序号只用于菜单显示，存档仍按端点 ID 选择。
        juce::StringArray names;
        int defaultIndex = -1;
        for (const auto& device : devices)
        {
            if (device.isDefault)
                defaultIndex = names.size();
            names.add (clipDisplayName (device.name));
        }
        names.appendNumbersToDuplicates (true, true);

        // 设备名嵌在中间，显示层的整串翻译对不上，这里就按当前界面语言拼好
        items.add ({ defaultIndex < 0 ? y2k::tr ("Default")
                                     : y2k::trf ("Default ({0})", names[defaultIndex]),
                     isOutput ? "loopback:default" : "input:default",
                     isOutput,
                     menu });

        auto addDevice = [&] (const juce::String& id, const juce::String& name, bool isCurrent, bool sepBefore)
        {
            const auto waiting = isCurrent && shownWaitingForTarget_ ? y2k::tr ("Waiting for device") + " - "
                                                                     : juce::String();
            items.add ({ waiting + name, prefix + id, isOutput, menu, sepBefore });
        };

        for (int i = 0; i < devices.size(); ++i)
        {
            const auto& device = devices.getReference (i);
            const bool isCurrent = device.id == currentId;
            hasCurrent = hasCurrent || isCurrent;
            addDevice (device.id, names[i], isCurrent, i == 0);
        }

        if (! hasCurrent)
            addDevice (currentId, clipDisplayName (currentDeviceDisplayName()), true, devices.isEmpty());
    }
   #endif

    // 指定设备的 sourceId（"input:device:<端点 ID>" / "loopback:device:<端点 ID>"）→ 端点 ID；
    //   不是这种 sourceId 时返回空串（= 跟随默认设备 / 定向程序）。
    static juce::String deviceIdFromSourceId (const juce::String& sourceId)
    {
        for (const char* prefix : { kInputDevicePrefix, kOutputDevicePrefix })
            if (sourceId.startsWith (prefix))
                return sourceId.fromFirstOccurrenceOf (prefix, false, false).trim();
        return {};
    }

    // Only an explicit input selection may start the microphone.
    static bool isInputSourceId (const juce::String& sourceId)
    {
       #if JUCE_WINDOWS
        if (sourceId.startsWith (kInputDevicePrefix))
            return deviceIdFromSourceId (sourceId).isNotEmpty();
       #endif
        return sourceId == "input:default";
    }

    juce::String currentDeviceId() const { return deviceIdFromSourceId (selectedAudioSourceId_); }

    // 当前指定设备的显示名：列表里有就用列表的，其次用记住的，最后退回端点 ID
    juce::String currentDeviceDisplayName() const
    {
        const auto id = currentDeviceId();
        for (const auto* devices : { &inputDevices, &outputDevices })
            for (const auto& device : *devices)
                if (device.id == id)
                    return device.name;

        return rememberedDeviceName.isNotEmpty() && id == rememberedDeviceId ? rememberedDeviceName : id;
    }

    // "app:<exe>" 形式的 sourceId（定向程序采集）的构造 / 反解。
    //   反解：不是这种 sourceId 时返回空串（= 没有定向目标）。
    static juce::String makeAppSourceId (const juce::String& exeName)
    {
        return kAppSourcePrefix + exeName;
    }

    static juce::String appExeFromSourceId (const juce::String& sourceId)
    {
        return sourceId.startsWith (kAppSourcePrefix)
                   ? sourceId.fromFirstOccurrenceOf (kAppSourcePrefix, false, false).trim()
                   : juce::String();
    }

    // The requested source survives device loss, an unavailable application and tray standby.
    juce::String currentAppExe() const
    {
        return appExeFromSourceId (selectedAudioSourceId_);
    }

    const appaudio::AppAudioTarget* findAppTarget (const juce::String& exeName) const
    {
        for (const auto& app : appTargets)
            if (app.exeName.equalsIgnoreCase (exeName))
                return &app;
        return nullptr;
    }

    // 当前目标的显示名：列表里有就用列表的，其次用与当前 exe 匹配的记住值，最后退回 exe 去扩展名
    juce::String currentAppDisplayName() const
    {
        const juce::String exe = currentAppExe();
        if (const auto* app = findAppTarget (exe))
            return app->displayName;

        return (rememberedAppDisplayName.isNotEmpty() && exe.equalsIgnoreCase (rememberedAppExe))
                   ? rememberedAppDisplayName
                   : appaudio::fallbackDisplayName (exe);
    }

    // 版本资源里的描述、声卡的设备名偶尔很长，下拉菜单里截一下
    static juce::String clipDisplayName (const juce::String& name)
    {
        constexpr int maxChars = 40;
        return name.length() > maxChars ? name.substring (0, maxChars - 3).trimEnd() + "..."
                                        : name;
    }

    juce::String getCurrentSourceId() const { return selectedAudioSourceId_; }

    // ----------------------------------------------------
    // 用户在下拉里选择了一个音频源：
    //   · "loopback:default" → 启动 WasapiLoopbackCapture 捕捉默认渲染端点；
    //                         同时关闭 AudioDeviceManager 的物理设备（避免双路 push）
    //   · "input:default"    → 停掉 Loopback（若在跑），打开系统默认输入设备
    //                         （让 AudioDeviceManager 自己挑当前 deviceType 下的默认）
    //   · "loopback:device:<端点 ID>" / "input:device:<端点 ID>"
    //                        → （仅 Windows）只采指定的播放 / 输入设备，不在就等它回来；
    //   · "app:<exe>"        → （仅 Windows）同一个采集器改成进程级回环，只采该程序；
    //                         连接失败后保留用户选择，绝不扩大采集范围。
    // ----------------------------------------------------
    void handleAudioSourceChanged (const juce::String& sourceId)
    {
        DBG (juce::String ("[Y2K] Audio source changed -> ") + sourceId);
        audioSuspendedForTray_ = false;

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordEvent(
            y2k::perf::FunctionId::lowFreqAudioSourceSwitch,
            y2k::perf::Partition::dataCommunication,
            y2k::perf::ThreadRole::ui,
            1);
#endif

        if (pluginHolder == nullptr) return;

        const bool isLoopback = ! isInputSourceId (sourceId);
        selectedAudioSourceId_ = isLoopback ? "loopback:default" : "input:default";
       #if JUCE_WINDOWS
        const juce::String deviceId = deviceIdFromSourceId (sourceId);
        if (const auto exe = appExeFromSourceId (sourceId); exe.isNotEmpty())
            selectedAudioSourceId_ = makeAppSourceId (exe);
        else if (deviceId.isNotEmpty())
            selectedAudioSourceId_ = (isLoopback ? kOutputDevicePrefix : kInputDevicePrefix) + deviceId;

        // 趁设备还在列表里记住它的名字：被拔掉、下次启动时没插，都还有个像样的名字可显示
        const auto deviceName = deviceId.isNotEmpty() ? currentDeviceDisplayName() : juce::String();
        rememberedDeviceId   = deviceId;
        rememberedDeviceName = deviceName;
       #endif

        // 节拍 / 调性：输入源切换（麦克风 ↔ 系统 Loopback）后，
        //   旧的 onset / chroma 窗口和 BPM 候选都来自另一个信号源，
        //   必须整体作废，否则新源开头会沿用旧结果。
        if (auto* proc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get()))
            proc->getAnalyserHub().resetMusicAnalysis();

        if (isLoopback)
        {
           #if JUCE_WINDOWS
            // 按来源选择默认播放设备、指定播放设备或程序（含子进程）。
            const juce::String appExe = appExeFromSourceId (sourceId);

            // 提前同步显示名记忆（与 exe 配对）：保证非阻塞返回后 getCurrentSourceId() 与下拉框立刻一致
            if (appExe.isEmpty())
            {
                rememberedAppExe.clear();
                rememberedAppDisplayName.clear();
            }
            else if (const auto* app = findAppTarget (appExe))
            {
                rememberedAppExe         = appExe;
                rememberedAppDisplayName = app->displayName;
            }
            else if (! appExe.equalsIgnoreCase (rememberedAppExe))
            {
                rememberedAppExe         = appExe;
                rememberedAppDisplayName.clear();
            }

            const auto mode = appExe.isEmpty()
                                  ? WasapiLoopbackCapture::CaptureMode::systemLoopback
                                  : WasapiLoopbackCapture::CaptureMode::processLoopback;
            const juce::String target = appExe.isEmpty() ? deviceId : appExe;
            if (startWindowsAudioCapture (mode, target, /*silentErrors=*/false))
            {
                DBG ("[Y2K] WASAPI Loopback capture scheduled asynchronously.");
                return;
            }

            handleWindowsCaptureStartFailure (mode,
                                              target,
                                              WasapiLoopbackCapture::ErrorCode::unsupportedOs,
                                              loopback != nullptr ? loopback->getLastError() : y2k::tr ("(unknown)"),
                                              /*silentErrors=*/false);
            return;
           #elif JUCE_MAC
            // Keep the selected source while the system prompt is pending.
            stopLoopbackCapture();
            detachHolderCallback();
            macAccess.watch();
            updateMacOutput (mainWindow != nullptr && mainWindow->isShowing()
                             && juce::Process::isForegroundProcess());
            if (cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
            return;
           #else
            // Linux / 其他：通过"虚拟回环输入设备"（BlackHole/Loopback/...）实现 Output
            stopLoopbackCapture();
            detachHolderCallback();
            virtualLoopbackInputActive.store (false, std::memory_order_release);
            if (enablePreferredVirtualLoopbackInput())
            {
                DBG ("[Y2K] Virtual loopback input enabled.");
                return;
            }

            y2k::ui::PinkXPAlertDialog::showAsync (
                y2k::ui::PinkAlertIcon::warning,
                y2k::tr ("System Loopback unavailable"),
                y2k::tr ("No virtual loopback input device available."),
                { y2k::tr ("OK") });

            if (cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
            return;
           #endif
        }

       #if JUCE_WINDOWS
        // Windows "Microphone Input"：统一走 WasapiLoopbackCapture 后台常驻 Pro-Audio 线程采集 eCapture 端点（默认或指定），
        //   <0.1ms 无阻塞完成切换，彻底消除 JUCE AudioDeviceManager 在 UI 主线程同步开关 WASAPI 设备的卡顿。
        virtualLoopbackInputActive.store (false, std::memory_order_release);
        if (! startWindowsAudioCapture (WasapiLoopbackCapture::CaptureMode::defaultInput,
                                        deviceId,
                                        /*silentErrors=*/false))
        {
            handleWindowsCaptureStartFailure (WasapiLoopbackCapture::CaptureMode::defaultInput,
                                              deviceId,
                                              WasapiLoopbackCapture::ErrorCode::openFailed,
                                              loopback != nullptr ? loopback->getLastError() : y2k::tr ("(unknown)"),
                                              /*silentErrors=*/false);
        }
       #else
        // "Microphone Input"（非 Windows）→ 先停 Loopback，再启用默认输入设备
        stopLoopbackCapture();
       #if JUCE_MAC
        stopMacDesktopAudioCapture();
       #endif
        virtualLoopbackInputActive.store (false, std::memory_order_release);
        enableDefaultInput();
       #endif
    }

    // ----------------------------------------------------
    // 打开系统默认输入设备（当前 deviceType 下）——
    //   · 必须**显式**把 deviceType 下的默认输入设备名写进 setup.inputDeviceName
    //     否则 JUCE 的 setAudioDeviceSetup 在 inputDeviceName.isEmpty() 时会主动
    //     channels.clear()（见 juce_AudioDeviceManager::updateSetupChannels），
    //     导致我们指定的 stereo bitmask 被抹掉 → 设备确实打开了但 active input channels = 0
    //     → processBlock 收到全 0 → 模块一动不动。
    //   · 通道 bitmask 先试 stereo；若物理设备只有 1 路输入则退化回 mono。
    // ----------------------------------------------------
    void enableDefaultInput()
    {
        if (pluginHolder == nullptr) return;
        auto& adm = pluginHolder->deviceManager;

        // 如果刚才是 Loopback 模式，audio device 可能已被 closeAudioDevice() 关掉；
        // 这里先确保 holder callback 已恢复
        attachHolderCallback();

        // 1) 解析当前 deviceType 下的"默认输入设备名"
        juce::String defaultInputName;
        if (auto* type = adm.getCurrentDeviceTypeObject())
        {
            type->scanForDevices();
            const auto names = type->getDeviceNames (true /*wantInputNames*/);
            const int  idx   = type->getDefaultDeviceIndex (true);
            if (juce::isPositiveAndBelow (idx, names.size()))
                defaultInputName = names[idx];
            else if (! names.isEmpty())
                defaultInputName = names[0];   // 兜底：取列表第一个
        }

        if (defaultInputName.isEmpty())
        {
            DBG ("[Y2K] enableDefaultInput: no input device available for current deviceType");
            y2k::ui::PinkXPAlertDialog::showAsync (
                y2k::ui::PinkAlertIcon::warning,
                y2k::tr ("Audio input error"),
                y2k::tr ("No input device available.\n"
                         "Please connect a microphone / audio interface, "
                         "or enable 'Stereo Mix' in Windows Sound settings."),
                { y2k::tr ("OK") });
            return;
        }

        // 2) 把设备名 + 通道 bitmask 写进 setup
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        adm.getAudioDeviceSetup (setup);
        setup.inputDeviceName         = defaultInputName;
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setRange (0, 2, true);   // 前 2 ch（stereo）

        auto err = adm.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty())
        {
            // 有些设备（例如 mono 麦克风）不支持 2 bit 通道 mask → 退回 1 ch
            DBG (juce::String ("[Y2K] enableDefaultInput stereo failed: ") + err + "; retrying mono");
            setup.inputChannels.clear();
            setup.inputChannels.setRange (0, 1, true);
            err = adm.setAudioDeviceSetup (setup, true);
        }
        if (err.isNotEmpty())
        {
            // 再退一步：彻底让 JUCE 自己挑（useDefaultInputChannels=true）
            DBG (juce::String ("[Y2K] enableDefaultInput mono failed: ") + err + "; retrying with default channels");
            setup.useDefaultInputChannels = true;
            setup.inputChannels.clear();
            err = adm.setAudioDeviceSetup (setup, true);
        }
        if (err.isNotEmpty())
        {
            DBG (juce::String ("[Y2K] Failed to enable default input: ") + err);
            y2k::ui::PinkXPAlertDialog::showAsync (
                y2k::ui::PinkAlertIcon::warning,
                y2k::tr ("Audio input error"),
                y2k::tr ("Failed to open the default input device:") + "\n" + err,
                { y2k::tr ("OK") });
            return;
        }

        // 3) 双保险：再次确保 muteInput 未被偷偷置位
        pluginHolder->shouldMuteInput.setValue (false);
        pluginHolder->muteInput.store (false);

        // 4) 调试日志 —— 确认 active input channels > 0
        if (auto* dev = adm.getCurrentAudioDevice())
        {
            const int nin = dev->getActiveInputChannels().countNumberOfSetBits();
            DBG (juce::String ("[Y2K] Default input device = ") + dev->getName()
                  + ", active in channels = " + juce::String (nin)
                  + ", sr="                    + juce::String (dev->getCurrentSampleRate())
                  + ", buf="                   + juce::String (dev->getCurrentBufferSizeSamples()));

            if (nin <= 0)
            {
                DBG ("[Y2K] WARNING: input channels is 0 after open — device opened but no audio will flow.");
            }
        }
    }

    // 关闭 AudioDeviceManager 的硬件输入（仅清 inputChannels / inputDeviceName，不动输出）
    void disableHardwareInput()
    {
        if (pluginHolder == nullptr) return;
        auto& adm = pluginHolder->deviceManager;

        juce::AudioDeviceManager::AudioDeviceSetup setup;
        adm.getAudioDeviceSetup (setup);
        if (setup.inputDeviceName.isEmpty() && setup.inputChannels.isZero())
            return; // 已经没有输入

        setup.inputDeviceName.clear();
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();

        const auto err = adm.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty())
            DBG (juce::String ("[Y2K] disableHardwareInput err: ") + err);
    }

    // ----------------------------------------------------
    // 断开 / 恢复 pluginHolder 参与的 audio callback 流
    //   · 为什么必须做：StandalonePluginHolder 在构造时调用
    //     deviceManager.addAudioCallback(this)，即使我们 disableHardwareInput() 清空了
    //     input endpoint，只要 output endpoint 还活着，device callback 就会继续被调，
    //     里面会把零输入喂给 processBlock → analyserHub->pushStereo。
    //     同一时刻 WASAPI loopback 后台线程也在 pushStereo，两个线程并发写
    //     LoudnessMeter 的 deque 必定 UAF。
    //   · 为什么不用 removeAudioCallback(pluginHolder.get())：
    //     StandalonePluginHolder : private AudioIODeviceCallback，外部无法做 upcast。
    //   · 采用等价手段：关闭 / 重启 AudioDeviceManager 的物理设备。
    //     closeAudioDevice() 会停止所有已注册 AudioIOCallback 的调用，且线程安全；
    //     restartLastAudioDevice() 按最后一次 setup 恢复。
    // ----------------------------------------------------
    void detachHolderCallback()
    {
        if (pluginHolder == nullptr || holderCallbackDetached) return;
        pluginHolder->deviceManager.closeAudioDevice();
        holderCallbackDetached = true;
    }

    void attachHolderCallback()
    {
        if (pluginHolder == nullptr || ! holderCallbackDetached) return;
       #if JUCE_MAC
        if (! pluginHolder->channelConfiguration.isEmpty())
        {
            // First microphone selection. Restore JUCE's normal processor
            // channel counts and saved device setup only at this point.
            pluginHolder->channelConfiguration.clear();
            pluginHolder->reloadAudioDeviceState (true, {}, nullptr);
            preservedCloudAudioSetupXml_.reset();
            reconcileAudioSetupAfterRestore();
        }
        else
       #endif
            pluginHolder->deviceManager.restartLastAudioDevice();
        holderCallbackDetached = false;
    }

    // ----------------------------------------------------
    // Windows WASAPI 三合一非阻塞采集切换（播放端点回环 / 定向程序回环 / 麦克风输入）
    //   target：定向程序的 exe 名，或指定设备的端点 ID；空 = 跟随系统默认设备
    //   · UI 线程耗时 < 0.1 ms：SpinLock 瞬时切断旧回调 + Win32 事件 0 ms 唤醒常驻后台线程热切换；
    //   · 单一常驻后台线程串行推送 AnalyserHub，零并发 pushStereo / prepare 竞态；
    //   · 保留物理单声道(1) / 立体声(2) 通道计权，避免单声道麦克风 LUFS +3.01 dB 偏差。
    // ----------------------------------------------------
   #if JUCE_WINDOWS
    void handleWindowsCaptureStartFailure (WasapiLoopbackCapture::CaptureMode failedMode,
                                           const juce::String&                target,
                                           WasapiLoopbackCapture::ErrorCode   code,
                                           const juce::String&                errMsg,
                                           bool                               silentErrors)
    {
        const juce::String errorDetail = errMsg.isNotEmpty() ? errMsg : y2k::tr ("(unknown)");

        if (failedMode == WasapiLoopbackCapture::CaptureMode::processLoopback)
        {
            if (! silentErrors)
            {
                y2k::ui::PinkXPAlertDialog::showAsync (
                    y2k::ui::PinkAlertIcon::warning,
                    y2k::tr ("Application audio capture error"),
                    y2k::tr ("Failed to capture audio from this app:") + "\n"
                        + target + "\n" + errorDetail,
                    { y2k::tr ("OK") });
            }
            if (cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
            return;
        }

        if (failedMode == WasapiLoopbackCapture::CaptureMode::systemLoopback)
        {
            if (! silentErrors)
            {
                y2k::ui::PinkXPAlertDialog::showAsync (
                    y2k::ui::PinkAlertIcon::warning,
                    y2k::tr ("System Loopback error"),
                    (target.isEmpty() ? y2k::tr ("Failed to start system output loopback:")
                                      : y2k::tr ("Failed to capture audio from this playback device:")
                                            + "\n" + currentDeviceDisplayName()) + "\n"
                        + errorDetail,
                    { y2k::tr ("OK") });
            }
            if (cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
            return;
        }

        // defaultInput（麦克风输入）启动失败：提示用户（后台线程仍以 0% CPU 自动监听新麦克风接入）
        loopbackActive.store (false, std::memory_order_release);
        if (! silentErrors)
        {
            if (code == WasapiLoopbackCapture::ErrorCode::noEndpoint)
            {
                y2k::ui::PinkXPAlertDialog::showAsync (
                    y2k::ui::PinkAlertIcon::warning,
                    y2k::tr ("Audio input error"),
                    y2k::tr ("No input device available.\n"
                             "Please connect a microphone / audio interface, "
                             "or enable 'Stereo Mix' in Windows Sound settings."),
                    { y2k::tr ("OK") });
            }
            else
            {
                y2k::ui::PinkXPAlertDialog::showAsync (
                    y2k::ui::PinkAlertIcon::warning,
                    y2k::tr ("Audio input error"),
                    (target.isEmpty() ? y2k::tr ("Failed to open the default input device:")
                                      : y2k::tr ("Failed to open this input device:")
                                            + "\n" + currentDeviceDisplayName()) + "\n" + errorDetail,
                    { y2k::tr ("OK") });
            }
        }

        if (cachedEditor != nullptr)
            syncDropdownToCurrentDevice (*cachedEditor);
    }

    bool startWindowsAudioCapture (WasapiLoopbackCapture::CaptureMode mode,
                                   const juce::String&                target,
                                   bool                               silentErrors)
    {
        if (pluginHolder == nullptr || pluginHolder->processor == nullptr)
            return false;

        if (loopback == nullptr)
            loopback = std::make_unique<WasapiLoopbackCapture>();

        auto* y2kProc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get());
        if (y2kProc == nullptr)
            return false;

        const bool wantLoopbackFlag = (mode != WasapiLoopbackCapture::CaptureMode::defaultInput);

        // 已经在以同一模式采集同一目标：什么都不用动
        if (loopback->isRunning()
            && loopback->getCaptureMode() == mode
            && loopback->getCaptureTarget().equalsIgnoreCase (target))
        {
            loopbackActive.store (wantLoopbackFlag, std::memory_order_release);
            return true;
        }

        const std::uint64_t switchGen = ++audioSwitchGeneration_;

        // 1) 非阻塞停掉旧流（SpinLock 立即切断旧回调 + Win32 事件 0ms 唤醒后台线程收尾）
        loopback->stop();
        loopback->setCaptureMode (mode, target);

        // 2) 确保 JUCE AudioDeviceManager 物理设备关闭，杜绝双线程并发写 AnalyserHub
        detachHolderCallback();

        // 3) 重置采样率缓存 → 新流第一帧在后台采集线程串行做一次 prepare
        loopbackLastSampleRate.store (0.0, std::memory_order_release);

        loopback->onAudio = {};
        loopback->onAudioWithChannels = [y2kProc, this] (const float* L,
                                                         const float* R,
                                                         int          n,
                                                         double       sr,
                                                         int          sourceChannels)
        {
            y2k::diag::heartbeat (y2k::diag::Channel::Audio);

            const double cached = loopbackLastSampleRate.load (std::memory_order_acquire);
            if (std::abs (cached - sr) > 0.5)
            {
                const int blk = juce::jmax (64, (int) (sr * 0.01));
                y2kProc->getAnalyserHub().prepare (sr, blk);
                loopbackLastSampleRate.store (sr, std::memory_order_release);
                Y2K_DIAG ("AUDIO", "wasapi capture format sr=" + juce::String (sr, 0)
                                       + " ch=" + juce::String (sourceChannels)
                                       + " block=" + juce::String (blk)
                                       + " callbackFrames=" + juce::String (n));
            }

            y2kProc->getAnalyserHub().getRecorder().pushRaw (L, R, n, sr);

            if (! y2kProc->isAnalysisActive())
                return;

            y2kProc->consumePendingLoudnessReset();

            const int pushCh    = (sourceChannels <= 1 ? 1 : 2);
            const double t0     = juce::Time::getMillisecondCounterHiRes();
            const float gainLin = y2kProc->getAnalysisInputGainLinear();
            if (std::abs (gainLin - 1.0f) < 0.0001f)
            {
                y2kProc->getAnalyserHub().pushStereo (L, R, n, pushCh);
            }
            else
            {
                if (loopbackGainScratch.getNumSamples() < n)
                    loopbackGainScratch.setSize (2, n, false, false, true);

                loopbackGainScratch.copyFrom (0, 0, L, n);
                loopbackGainScratch.copyFrom (1, 0, R, n);
                loopbackGainScratch.applyGain (0, 0, n, gainLin);
                loopbackGainScratch.applyGain (1, 0, n, gainLin);

                y2kProc->getAnalyserHub().pushStereo (loopbackGainScratch.getReadPointer (0),
                                                      loopbackGainScratch.getReadPointer (1),
                                                      n,
                                                      pushCh);
            }
            const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - t0;
            y2kProc->registerLoopbackRenderTime (elapsedMs, n, sr);
        };

        auto alive = aliveFlag_;
        loopback->onError = [this, alive, switchGen, mode, target, silentErrors]
                            (WasapiLoopbackCapture::ErrorCode code, const juce::String& errMsg)
        {
            juce::MessageManager::callAsync (
                [this, alive, switchGen, mode, target, silentErrors, code, errMsg]()
                {
                    if (! alive->load (std::memory_order_acquire)
                        || shuttingDown_
                        || audioSuspendedForTray_
                        || switchGen != audioSwitchGeneration_)
                        return;

                    handleWindowsCaptureStartFailure (mode, target, code, errMsg,
                                                      silentErrors);
                });
        };

        const juce::String targetLabel = (mode == WasapiLoopbackCapture::CaptureMode::defaultInput)
                                             ? "mic " + target
                                             : (target.isEmpty() ? juce::String ("output") : target);
        juce::ignoreUnused (targetLabel);

        if (! loopback->start())
        {
            y2k::diag::setChannelActive (y2k::diag::Channel::Audio, false);
            loopbackActive.store (false, std::memory_order_release);
            Y2K_DIAGC ("AUDIO", "wasapi capture start FAILED (target=" + targetLabel + "): " + loopback->getLastError());
            return false;
        }

        Y2K_DIAGC ("AUDIO", "wasapi capture start scheduled (target=" + targetLabel + ")");
        y2k::diag::setChannelActive (y2k::diag::Channel::Audio, true);
        loopbackActive.store (wantLoopbackFlag, std::memory_order_release);
        return true;
    }
   #endif

    bool startLoopbackCapture (const juce::String& targetExe = {})
    {
       #if JUCE_WINDOWS
        const auto mode = targetExe.isEmpty()
                              ? WasapiLoopbackCapture::CaptureMode::systemLoopback
                              : WasapiLoopbackCapture::CaptureMode::processLoopback;
        return startWindowsAudioCapture (mode, targetExe, /*silentErrors=*/false);
       #else
        juce::ignoreUnused (targetExe);
        return false;
       #endif
    }

    void stopLoopbackCapture()
    {
       #if JUCE_WINDOWS
        ++audioSwitchGeneration_;
       #endif
        if (loopback != nullptr)
        {
            Y2K_DIAGC ("AUDIO", "loopback stop begin");
            loopback->stop();   // SpinLock 瞬时切断回调 + Win32 事件唤醒后台线程异步收尾
        }
        y2k::diag::setChannelActive (y2k::diag::Channel::Audio, false);
        loopbackActive.store (false, std::memory_order_release);
        loopbackLastSampleRate.store (0.0, std::memory_order_release);
    }

    // ======================================================
    // 以下方法仅在 non-Windows 平台编译 —— Windows 构建不产生任何符号
    // ======================================================
   #if ! JUCE_WINDOWS
    // ----------------------------------------------------
    // 非 Windows 下挑选"虚拟回环输入设备"：常见 BlackHole / Loopback /
    // Soundflower / Monitor / VB-Cable ... 关键词匹配；找不到再启发式
    // 排除"看起来像物理麦克风"的条目。
    // ----------------------------------------------------
    juce::String findPreferredVirtualLoopbackInputName() const
    {
        if (pluginHolder == nullptr) return {};
        auto& adm = const_cast<juce::AudioDeviceManager&> (pluginHolder->deviceManager);

        juce::StringArray inputNames;
        if (auto* type = adm.getCurrentDeviceTypeObject())
        {
            type->scanForDevices();
            inputNames = type->getDeviceNames (true /*wantInputNames*/);
        }
        if (inputNames.isEmpty())
            return {};

        auto hasInputName = [&inputNames] (const juce::String& name)
        {
            for (const auto& n : inputNames)
                if (n == name)
                    return true;
            return false;
        };

        // 1) 优先复用上一次成功命中的设备
        if (lastVirtualLoopbackInputName.isNotEmpty() && hasInputName (lastVirtualLoopbackInputName))
            return lastVirtualLoopbackInputName;

        // 2) 按主流软件常见关键词匹配
        const juce::StringArray preferredKeywords {
            "blackhole", "loopback", "soundflower", "monitor", "vb-cable", "cable output", "ishowu",
            "background music", "sound siphon", "audiomovers", "virtual"
        };
        for (const auto& name : inputNames)
            for (const auto& key : preferredKeywords)
                if (name.containsIgnoreCase (key))
                    return name;

        // 3) 兜底：排除常见物理麦克风关键词
        const juce::StringArray likelyPhysicalMicKeywords {
            "microphone", "mic", "built-in", "macbook", "airpods", "headset", "webcam", "camera", "line in",
            "内建", "麦克风", "耳机", "摄像"
        };
        for (const auto& name : inputNames)
        {
            bool looksPhysicalMic = false;
            for (const auto& k : likelyPhysicalMicKeywords)
            {
                if (name.containsIgnoreCase (k))
                {
                    looksPhysicalMic = true;
                    break;
                }
            }
            if (! looksPhysicalMic)
                return name;
        }
        return {};
    }

    // 非 Windows：启用命中的虚拟回环输入设备作为 Output 源
    bool enablePreferredVirtualLoopbackInput()
    {
        if (pluginHolder == nullptr) return false;
        auto& adm = pluginHolder->deviceManager;

        const juce::String picked = findPreferredVirtualLoopbackInputName();
        if (picked.isEmpty())
            return false;

        juce::AudioDeviceManager::AudioDeviceSetup setup;
        adm.getAudioDeviceSetup (setup);
        setup.inputDeviceName         = picked;
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setRange (0, 2, true);   // 先尝试 stereo

        auto err = adm.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty())
        {
            setup.inputChannels.clear();
            setup.inputChannels.setRange (0, 1, true); // mono 兜底
            err = adm.setAudioDeviceSetup (setup, true);
        }
        if (err.isNotEmpty())
        {
            setup.useDefaultInputChannels = true;       // 再兜底交给系统
            setup.inputChannels.clear();
            err = adm.setAudioDeviceSetup (setup, true);
        }
        if (err.isNotEmpty())
        {
            DBG (juce::String ("[Y2K] Failed to enable virtual loopback input: ") + err);
            adm.closeAudioDevice();
            return false;
        }

        holderCallbackDetached = false;
        pluginHolder->shouldMuteInput.setValue (false);
        pluginHolder->muteInput.store (false);

        lastVirtualLoopbackInputName = picked;
        virtualLoopbackInputActive.store (true, std::memory_order_release);

        DBG (juce::String ("[Y2K] Virtual loopback input device = ") + picked);
        return true;
    }
   #endif // ! JUCE_WINDOWS

   #if JUCE_MAC
    // ----------------------------------------------------
    // macOS：基于 ScreenCaptureKit 的桌面音频采集 —— 启停
    //   · 不依赖 BlackHole 等第三方；需要用户授予"屏幕录制"权限。
    //   · 数据到达后直接喂给 processor 的 AnalyserHub，并计入 loopback 渲染耗时。
    // ----------------------------------------------------
    void pollMacOutput()
    {
        // A sleep/wake rebuild may have failed or permission was revoked.
        if (loopbackActive.load (std::memory_order_acquire) && macDesktopCapture != nullptr
            && ! macDesktopCapture->isRunning())
        {
            loopbackActive.store (false, std::memory_order_release);
            handleMacStreamFailure();
            if (cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
        }

        const bool front = mainWindow != nullptr && mainWindow->isShowing() && juce::Process::isForegroundProcess();
        if (macAccess.shouldCheck (front))
        {
            updateMacOutput (true);
            if (! macAccess.isWaiting() && cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
        }
    }

    void handleMacStreamFailure()
    {
        macStreamFailed = true;
        if (macDesktopCapture == nullptr)
            return;
        const auto detail = macDesktopCapture->getLastError();
        Y2K_DIAGC ("AUDIO", "Mac system output failed: " + detail);
        // A declined system prompt must never trigger a second app dialog.
        if (macDesktopCapture->wasAccessDenied())
        {
            if (MacDesktopAudioCapture::accessStatus() == MacCaptureAccess::Status::missing)
                macAccess.watch();
            return;
        }
        if (cachedEditor != nullptr && cachedEditor->getWorkspace() != nullptr)
            cachedEditor->getWorkspace()->showStatusToast (detail);
    }

    void updateMacOutput (bool allowPrompt)
    {
        using Action = MacCaptureAccess::Action;
        macStreamFailed = false;
        switch (macAccess.check (MacDesktopAudioCapture::accessStatus(), allowPrompt))
        {
            case Action::request:
                MacDesktopAudioCapture::requestAccess();
                return; // Check again on the app timer, even if the API returned false.
            case Action::wait:
                return;
            case Action::unavailable:
                if (cachedEditor != nullptr && cachedEditor->getWorkspace() != nullptr)
                    cachedEditor->getWorkspace()->showStatusToast (y2k::tr ("Desktop audio capture requires macOS 13.0 or newer."));
                return;
            case Action::start:
                if (! startMacDesktopAudioCapture())
                    handleMacStreamFailure();
                return;
        }
    }

    bool startMacDesktopAudioCapture()
    {
        if (pluginHolder == nullptr || pluginHolder->processor == nullptr)
            return false;

        if (macDesktopCapture == nullptr)
            macDesktopCapture = std::make_unique<MacDesktopAudioCapture>();

        // 已经在采集：严禁在采样队列运行期间改写 onAudio（std::function 非线程安全）
        if (macDesktopCapture->isRunning())
        {
            loopbackActive.store (true, std::memory_order_release);
            virtualLoopbackInputActive.store (false, std::memory_order_release);
            return true;
        }

        auto* y2kProc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get());
        if (y2kProc == nullptr) return false;

        // 先断开 holder callback，确保 SCK 采集期间仅此一路在写 AnalyserHub
        detachHolderCallback();
        loopbackLastSampleRate.store (0.0, std::memory_order_release);

        macDesktopCapture->onAudio = [y2kProc, this] (const float* L, const float* R, int n, double sr)
        {
            const double cached = loopbackLastSampleRate.load (std::memory_order_acquire);
            if (std::abs (cached - sr) > 0.5)
            {
                const int blk = juce::jmax (64, (int) (sr * 0.01));
                y2kProc->getAnalyserHub().prepare (sr, blk);
                loopbackLastSampleRate.store (sr, std::memory_order_release);
            }

            auto& dump = AudioDumpRecorder::instance();
            if (dump.isEnabled())
                dump.push (AudioDumpRecorder::Route::output, L, R, n, sr);

            // 录音机：pre-gain 原始采集数据（忽略用户 gain、不受界面可见性影响）
            y2kProc->getAnalyserHub().getRecorder().pushRaw (L, R, n, sr);

            if (! y2kProc->isAnalysisActive()) return;

            // 前置增益变更后需要重算 LUFS-I；SCK 采集期间 processBlock 不运行，
            //   因此在这里显式消费一次挂起的重置请求。
            y2kProc->consumePendingLoudnessReset();

            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const float gainLin = y2kProc->getAnalysisInputGainLinear();
            if (std::abs (gainLin - 1.0f) < 0.0001f)
            {
                y2kProc->getAnalyserHub().pushStereo (L, R, n);
            }
            else
            {
                // 应用与 processBlock 完全一致的前置增益（仅作用于分析链路，
                //   不改变系统实际输出音量）。
                if (macGainScratch.getNumSamples() < n)
                    macGainScratch.setSize (2, n, false, false, true);

                macGainScratch.copyFrom (0, 0, L, n);
                macGainScratch.copyFrom (1, 0, R, n);
                macGainScratch.applyGain (0, 0, n, gainLin);
                macGainScratch.applyGain (1, 0, n, gainLin);

                y2kProc->getAnalyserHub().pushStereo (macGainScratch.getReadPointer (0),
                                                      macGainScratch.getReadPointer (1),
                                                      n);
            }
            const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - t0;
            y2kProc->registerLoopbackRenderTime (elapsedMs, n, sr);
        };

        if (! macDesktopCapture->start())
            return false;

        loopbackActive.store (true, std::memory_order_release);
        virtualLoopbackInputActive.store (false, std::memory_order_release);
        return true;
    }

    void stopMacDesktopAudioCapture()
    {
        macAccess.cancel();
        macStreamFailed = false;
        if (macDesktopCapture != nullptr)
        {
            // 必须先 stop()（同步排空 sampleHandlerQueue）再清空 onAudio，杜绝并发数据竞争
            macDesktopCapture->stop();
            macDesktopCapture->onAudio = {};
        }
        loopbackActive.store (false, std::memory_order_release);
        loopbackLastSampleRate.store (0.0, std::memory_order_release);
    }
   #else
    // Windows / Linux：macOS 桌面采集不可用，提供空实现以便调用处无需到处加 #if
    bool startMacDesktopAudioCapture() { return false; }
    void stopMacDesktopAudioCapture()  {}
   #endif // JUCE_MAC

    // 根据 AudioDeviceManager 当前状态，把下拉框选择回到"真实正在使用的输入设备"
    void syncDropdownToCurrentDevice (Y2KmeterAudioProcessorEditor& editor)
    {
        // 重新 populate 一次（它会以 getCurrentSourceId() 做 selected），
        // 这样设备列表与选中项同时刷新
        populateAudioSources (editor);
    }

    // AudioDeviceManager → ChangeBroadcaster → 我们：外部/热插拔导致设备状态变化时
    // 自动刷新下拉框
    void changeListenerCallback (juce::ChangeBroadcaster* src) override
    {
        if (audioSuspendedForTray_ || shuttingDown_) return;
        if (pluginHolder == nullptr || cachedEditor == nullptr) return;
        if (src != &pluginHolder->deviceManager) return;
        syncDropdownToCurrentDevice (*cachedEditor);
    }

    // ----------------------------------------------------
    // 系统托盘控制、主窗口隐藏/恢复、智能音频待机与单实例置前
    //   ★ 严格隔离原则：整个托盘管线只作用于 mainWindow（主窗口），
    //     绝不隐藏、移动、禁用、断开 GL 或改变任何脱离态浮动窗口（floatingWindows_）。
    //   ★ 音频待机策略：
    //       · 无脱离态浮窗 && 未处于手动录音中 → 暂停 WASAPI/SCK/AudioDeviceManager 采集 +
    //         暂停 AnalyserHub 帧泵与 Editor 定时器（接近 0% CPU / 0% GPU）；
    //       · 存在脱离态浮窗 → 保持音频采集与 AnalyserHub 帧泵全速运行，确保浮窗实时活跃；
    //       · 主窗口已在托盘中时，若用户关闭最后一个脱离态浮窗 → handleFloatingWindowsChanged(0)
    //         立即切入全待机暂停音频采集与帧泵。
    // ----------------------------------------------------
    bool isAudioRecorderTaking() const noexcept
    {
        if (pluginHolder == nullptr || pluginHolder->processor == nullptr)
            return false;
        if (auto* y2kProc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get()))
            return y2kProc->getAnalyserHub().getRecorder().isTaking();
        return false;
    }

    bool isWinampModuleLoaded() const noexcept
    {
        return cachedEditor != nullptr && cachedEditor->hasActiveWinampModule();
    }

    bool isVirtuPetActive() const noexcept
    {
        return cachedEditor != nullptr && cachedEditor->hasActiveVirtuPet();
    }

    bool isVirtuPetHiddenInTray() const noexcept
    {
        return cachedEditor != nullptr && cachedEditor->isVirtuPetHiddenInTray();
    }

    bool isVirtuPetVisibleOnDesktop() const noexcept
    {
        return cachedEditor != nullptr && cachedEditor->isVirtuPetVisibleOnDesktop();
    }

    bool hasVisibleFloatingWindows() const noexcept
    {
        return cachedEditor != nullptr && cachedEditor->hasVisibleFloatingWindows();
    }

    bool isMainWindowHiddenOrMinimised() const noexcept
    {
        bool pendingMacHide = false;
       #if JUCE_MAC
        pendingMacHide = pendingHideAfterFullScreenExit_;
       #endif
        const bool minimised = (mainWindow != nullptr && mainWindow->isMinimised());
        return y2k::standalone::shouldRestoreMainWindowOnTrayActivate (hiddenInTray_, pendingMacHide, minimised);
    }

    void attachSystemBackdropMenu()
    {
        if (shuttingDown_ || bootAborted || mainWindow == nullptr)
            return;
        auto alive = aliveFlag_;
        systemBackdropMenuGuard_.attach (
            mainWindow.get(),
            [this, alive] (PinkXP::BackdropMode mode)
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;
                recordDailyUserInteraction();
                applyBackdropModeFromExternalTrigger (mode);
            });
    }

    void scheduleSteamDesktopShortcutMigration()
    {
       #if JUCE_WINDOWS
        if (shuttingDown_ || bootAborted || y2k::standalone::detail::isAutostartDryRunMode())
            return;
        if (! y2k::steam::backendLinked())
            return;

        const auto exeFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        if (! exeFile.existsAsFile())
            return;

        // 开发期构建目录存在 steam_appid.txt：绝不覆盖开发者桌面上的正式 Steam 快捷方式
        if (exeFile.getSiblingFile ("steam_appid.txt").existsAsFile())
            return;

        jumpListWorker_.enqueueSteamShortcutMigration (
            exeFile,
            y2k::standalone::kSteamMainAppId,
            /*allowOsShellMutation=*/true,
            [] (int replaced)
            {
                if (replaced > 0)
                    Y2K_DIAGC ("BOOT", "Migrated Steam .url shortcut(s) to direct .lnk: count=" + juce::String (replaced));
            });
       #endif
    }

    void scheduleTaskbarJumpListSyncIfNeeded (bool deferred)
    {
       #if JUCE_WINDOWS
        if (shuttingDown_ || bootAborted || y2k::standalone::detail::isAutostartDryRunMode())
            return;
        if (mainWindow == nullptr || ! mainWindow->isOnDesktop())
            return;

        const auto exeFile      = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        const auto langCode     = y2k::i18n::getCurrentLanguage().code;
        const bool isSteamBuild = y2k::steam::backendLinked();
        const auto desiredSig   = y2k::standalone::computeJumpListSignature (
            exeFile.getFullPathName(), langCode, isSteamBuild);

        if (y2k::standalone::shouldSkipJumpListRegistration (jumpListSignature_, desiredSig))
            return;

        auto labels = y2k::standalone::snapshotJumpListLabelsOnMessageThread();
        auto alive  = aliveFlag_;
        auto submit = [this, alive, exeFile, labels = std::move (labels), isSteamBuild, desiredSig]() mutable
        {
            if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                return;
            jumpListWorker_.enqueueUpdate (
                exeFile,
                std::move (labels),
                /*allowOsShellMutation=*/true,
                isSteamBuild,
                desiredSig,
                [this, alive] (const juce::String& committedSig)
                {
                    juce::MessageManager::callAsync ([this, alive, committedSig]()
                    {
                        if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                            return;
                        jumpListSignature_ = committedSig;
                        auto& s = getUserSettings();
                        s.setValue (y2k::standalone::kKeyJumpListSignature, jumpListSignature_);
                        s.saveIfNeeded();
                    });
                });
        };

        if (deferred)
            juce::Timer::callAfterDelay (2500, std::move (submit));
        else
            submit();
       #else
        juce::ignoreUnused (deferred);
       #endif
    }

    void connectDesktopSettings (GlobalSettings& panel)
    {
        using Close = y2k::standalone::CloseActionPref;
        using Pet = y2k::standalone::CloseWithPetPref;
        using Launch = y2k::standalone::AutostartLaunchMode;
        using Steam = y2k::standalone::SteamAutostartMode;
        GlobalSettings::DesktopOptions options;
       #if ! JUCE_MAC
        // macOS always closes the main window directly (same policy as the menu).
        options.close.read = [this] { return y2k::standalone::resolveCloseActionPref (false, closePromptMuted_, closeToTray_); };
        options.close.write = [this] (Close pref)
        {
            recordDailyUserInteraction();
            using Action = Y2KTrayController::CloseButtonAction;
            setCloseButtonActionPreference (pref == Close::ask ? Action::ask
                                          : pref == Close::minimizeToTray ? Action::minimizeToTray : Action::quit);
        };
       #endif
        options.closeWithPet.read = [this] { return closeWithPetPref_; };
        options.closeWithPet.write = [this] (Pet pref)
        {
            recordDailyUserInteraction();
            setCloseWithPetPrefPreference (pref);
        };
        options.minimizeToTray.read = [this] { return minimizeToTray_; };
        options.minimizeToTray.write = [this] (bool enabled)
        {
            recordDailyUserInteraction();
            if (enabled != minimizeToTray_) toggleMinimizeToTrayPreference();
        };
        options.powerSaving.read = [this] { return autoPowerSave_; };
        options.powerSaving.write = [this] (bool enabled)
        {
            recordDailyUserInteraction();
            if (enabled != autoPowerSave_) toggleAutoPowerSavePreference();
        };
        if (supportsLoginLaunch())
        {
            options.autostart.read = [this] { return autostartEnabled_; };
            options.autostart.write = [this] (bool enabled)
            {
                recordDailyUserInteraction();
                if (enabled != autostartEnabled_) setAutostartPreference (enabled);
            };
            options.startInTray.read = [this] { return autostartLaunchMode_ == Launch::tray; };
            options.startInTray.write = [this] (bool tray)
            {
                recordDailyUserInteraction();
                setAutostartLaunchModePreference (tray ? Launch::tray : Launch::desktop);
            };
            if (y2k::steam::backendLinked())
            {
                options.viaSteam.read = [this] { return steamAutostartMode_ == Steam::steamClient; };
                options.viaSteam.write = [this] (bool steam)
                {
                    recordDailyUserInteraction();
                    setSteamAutostartModePreference (steam ? Steam::steamClient : Steam::resident);
                };
            }
        }
        panel.setDesktopOptions (std::move (options));
    }

    void ensureTrayControllerCreated()
    {
        if (trayController_ != nullptr || shuttingDown_ || bootAborted)
            return;

        Y2KTrayController::Callbacks trayCb;
        // 若主窗口隐藏在托盘或最小化到任务栏，托盘顶项展示 "Show Main Window"，单击/双击直接还原置前
        trayCb.isMainWindowHidden        = [this]() { return isMainWindowHiddenOrMinimised(); };
        trayCb.isAlwaysOnTop             = [this]() { return cachedEditor != nullptr ? cachedEditor->isAlwaysOnTopActive() : true; };
        trayCb.isMinimizeToTrayEnabled   = [this]() { return minimizeToTray_; };
        trayCb.isAutoPowerSaveEnabled    = [this]() { return autoPowerSave_; };
        trayCb.isWindowSizeLocked        = [this]() { return windowSizeLocked_; };
        trayCb.getCloseButtonAction      = [this]()
        {
            if (! closePromptMuted_)
                return Y2KTrayController::CloseButtonAction::ask;
            return closeToTray_ ? Y2KTrayController::CloseButtonAction::minimizeToTray
                                : Y2KTrayController::CloseButtonAction::quit;
        };
        trayCb.getCloseWithPetPref       = [this]() { return closeWithPetPref_; };
        trayCb.getBackdropMode           = []()     { return PinkXP::getBackdropMode(); };
        trayCb.isWinampActive            = [this]() { return isWinampModuleLoaded(); };
        trayCb.isVirtuPetActive          = [this]() { return cachedEditor != nullptr && cachedEditor->hasActiveVirtuPet(); };
        trayCb.virtuPetNeedsRestore      = [this]()
        {
            return cachedEditor != nullptr && (cachedEditor->isVirtuPetHiddenInTray() || cachedEditor->isVirtuPetMinimised());
        };
        trayCb.isVirtuPetClickThrough    = [this]() { return cachedEditor != nullptr && cachedEditor->isVirtuPetClickThroughActive(); };
        trayCb.hasFloatingWindows        = [this]() { return hasVisibleFloatingWindows(); };
        trayCb.isPureMeterHidden         = [this]() { return cachedEditor != nullptr && ! cachedEditor->isChromeVisible(); };
       #if JUCE_WINDOWS
        trayCb.isWallpaperModeActive     = [this]() { return wallpaperModeActive_; };
        trayCb.onSetWallpaperMode        = [this] (bool want)
        {
            recordDailyUserInteraction();
            setWallpaperModeActive (want);
        };
        trayCb.onOpenWallpaperConsole    = [this]()
        {
            recordDailyUserInteraction();
            if (! wallpaperModeActive_)
            {
                setWallpaperModeActive (true);
                openOrRestoreWallpaperConsoleUi (/*forceExpanded=*/true, /*fromStartupRestore=*/false);
            }
            else
            {
                openOrRestoreWallpaperConsoleUi (/*forceExpanded=*/true, /*fromStartupRestore=*/false);
            }
        };
       #endif
        trayCb.onShowMainWindow          = [this]()
        {
            recordDailyUserInteraction();
           #if JUCE_WINDOWS
            if (wallpaperModeActive_)
            {
                setWallpaperModeActive (false);
                return;
            }
           #endif
            restoreMainWindowFromTray();
        };
        trayCb.onRestoreInterface = [this]()
        {
            if (shuttingDown_ || cachedEditor == nullptr || cachedEditor->isMilkdropExportBusy())
                return;
            recordDailyUserInteraction();
            if (hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised()))
                restoreMainWindowFromTray();
            cachedEditor->restoreInterface();
            bringMainWindowToForeground();
        };
        trayCb.onExitPureMeterMode       = [this]()
        {
            recordDailyUserInteraction();
            if (hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised()))
                restoreMainWindowFromTray();
            if (cachedEditor != nullptr)
                cachedEditor->setChromeVisible (true);
            bringMainWindowToForeground();
        };
        trayCb.onToggleVisibility        = [this]() { recordDailyUserInteraction(); toggleMainWindowTrayVisibility(); };
        trayCb.onBringToFront            = [this]() { recordDailyUserInteraction(); bringMainWindowToForeground(); };
        trayCb.onLaunchWinamp            = [this]() { recordDailyUserInteraction(); launchWinampFromTray(); };
        trayCb.onCloseWinamp             = [this]() { recordDailyUserInteraction(); closeWinampFromTray(); };
        trayCb.onRecallVirtuPet          = [this]()
        {
            recordDailyUserInteraction();
            if (cachedEditor != nullptr)
                cachedEditor->recallVirtuPetToTaskbar();
        };
        trayCb.onMinimiseVirtuPet        = [this]()
        {
            recordDailyUserInteraction();
            if (cachedEditor != nullptr)
                cachedEditor->minimiseVirtuPet();
        };
        trayCb.onShowVirtuPetFromTray    = [this]()
        {
            recordDailyUserInteraction();
            if (cachedEditor != nullptr)
                cachedEditor->showVirtuPetFromTray();
        };
        y2k::workshop_web::ensureRegistered();
        if (y2k::steam::workshop::anyWorkshopBackendLinked())
            trayCb.onOpenWorkshop        = [this]()
            {
                recordDailyUserInteraction();
               #if JUCE_WINDOWS
                if (wallpaperModeActive_)
                    setWallpaperModeActive (false);
               #endif
                openWorkshopFromTray();
            };
        trayCb.onOpenOnboardingWizard    = [this]()
        {
            recordDailyUserInteraction();
           #if JUCE_WINDOWS
            if (wallpaperModeActive_)
                setWallpaperModeActive (false);
           #endif
            openOnboardingWizardFromTray();
        };
        trayCb.onToggleWindowSizeLocked  = [this]()
        {
            recordDailyUserInteraction();
            if (cachedEditor != nullptr)
                cachedEditor->setWindowSizeLocked (! windowSizeLocked_);
        };
        trayCb.onOpenObsGuide            = [this]()
        {
            recordDailyUserInteraction();
           #if JUCE_WINDOWS
            if (wallpaperModeActive_)
                setWallpaperModeActive (false);
           #endif
            if (hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised()))
                restoreMainWindowFromTray();
            if (cachedEditor != nullptr)
                cachedEditor->openObsGuideDialog();
        };
        trayCb.onOpenShareCard           = [this]()
        {
            recordDailyUserInteraction();
           #if JUCE_WINDOWS
            if (wallpaperModeActive_)
                setWallpaperModeActive (false);
           #endif
            const bool neededRestore = hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised());
            if (neededRestore)
            {
                restoreMainWindowFromTray();
                auto alive = aliveFlag_;
                juce::Timer::callAfterDelay (150, [this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire) || shuttingDown_ || cachedEditor == nullptr)
                        return;
                    cachedEditor->openShareCardDialog();
                });
            }
            else if (cachedEditor != nullptr)
            {
                cachedEditor->openShareCardDialog();
            }
        };
        trayCb.onOpenExportVideo         = [this]()
        {
            recordDailyUserInteraction();
           #if JUCE_WINDOWS
            if (wallpaperModeActive_)
                setWallpaperModeActive (false);
           #endif
            if (hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised()))
                restoreMainWindowFromTray();
            if (cachedEditor != nullptr)
                cachedEditor->openExportVideoDialog();
        };
        trayCb.onToggleAlwaysOnTop       = [this]() { recordDailyUserInteraction(); toggleAlwaysOnTopFromTray(); };
        trayCb.onSelectBackdropMode      = [this] (PinkXP::BackdropMode mode) { recordDailyUserInteraction(); selectBackdropModeFromTray (mode); };
        trayCb.onOpacityChanged          = [this] (float v)
        {
            if (shuttingDown_)
                return;
            recordDailyUserInteraction();
            PinkXP::setTransparentOpacity (v);
            getUserSettings().setValue ("ui.transparentOpacity", (double) PinkXP::getTransparentOpacity());
           #if ! JUCE_WINDOWS
            if (mainWindow != nullptr && PinkXP::isTransparentBackdrop())
                y2k::winutil::applyNativeWindowOpacity (mainWindow->getWindowHandle(),
                                                        true, PinkXP::getTransparentOpacity());
           #endif
            if (cachedEditor != nullptr)
            {
                cachedEditor->repaint();
                cachedEditor->RequestGlFrame();
            }
        };
        trayCb.onToggleMinimizeToTray    = [this]() { recordDailyUserInteraction(); toggleMinimizeToTrayPreference(); };
        if (supportsLoginLaunch())
        {
            trayCb.isAutostartEnabled          = [this]() { return autostartEnabled_; };
            trayCb.onToggleAutostart           = [this]() { recordDailyUserInteraction(); toggleAutostartPreference(); };
            trayCb.getAutostartLaunchMode      = [this]() { return autostartLaunchMode_; };
            trayCb.onSelectAutostartLaunchMode = [this] (y2k::standalone::AutostartLaunchMode mode)
            {
                recordDailyUserInteraction();
                setAutostartLaunchModePreference (mode);
            };
            trayCb.isSteamBuild                = []() { return y2k::steam::backendLinked(); };
            trayCb.getSteamAutostartMode       = [this]() { return steamAutostartMode_; };
            trayCb.onSelectSteamAutostartMode  = [this] (y2k::standalone::SteamAutostartMode mode)
            {
                recordDailyUserInteraction();
                setSteamAutostartModePreference (mode);
            };
        }
        trayCb.onToggleAutoPowerSave = [this]()
        {
            recordDailyUserInteraction();
            toggleAutoPowerSavePreference();
        };
        trayCb.onSelectCloseButtonAction = [this] (Y2KTrayController::CloseButtonAction action)
        {
            recordDailyUserInteraction();
            setCloseButtonActionPreference (action);
        };
        trayCb.onSelectCloseWithPetPref  = [this] (y2k::standalone::CloseWithPetPref pref)
        {
            recordDailyUserInteraction();
            setCloseWithPetPrefPreference (pref);
        };
        trayCb.onPreviewSteamReviewBanner = [this]()
        {
            recordDailyUserInteraction();
            if (hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised()))
                restoreMainWindowFromTray();
            if (cachedEditor != nullptr)
                cachedEditor->showSteamReviewBanner (true);
            bringMainWindowToForeground();
        };
        trayCb.onQuitRequested           = [this]() { requestRealQuit(); };
        trayController_ = std::make_unique<Y2KTrayController> (std::move (trayCb));
    }

    void refreshTrayTooltip()
    {
        if (trayController_ == nullptr || shuttingDown_)
            return;
        trayController_->updateStatusTooltip (PinkXP::isClickThroughBackdrop(),
                                              isMainWindowHiddenOrMinimised(),
                                              isWinampModuleLoaded(),
                                              powerThrottleController_.currentMode(),
                                              windowSizeLocked_,
                                              isVirtuPetVisibleOnDesktop(),
                                              isVirtuPetHiddenInTray(),
                                              wallpaperModeActive_);
    }

    void bringMainWindowToForeground()
    {
        if (mainWindow == nullptr)
            return;

       #if JUCE_WINDOWS
        if (auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle()))
        {
            if (IsIconic (hwnd))
                ShowWindow (hwnd, SW_RESTORE);
            else
                ShowWindow (hwnd, SW_SHOW);

            const HWND  fg        = GetForegroundWindow();
            const bool  fgAlive   = (fg != nullptr && ! IsHungAppWindow (fg));
            const DWORD fgThread  = fgAlive ? GetWindowThreadProcessId (fg, nullptr) : 0;
            const DWORD curThread = GetCurrentThreadId();
            const bool  attached  = (fgThread != 0 && fgThread != curThread)
                                    && (AttachThreadInput (fgThread, curThread, TRUE) != FALSE);

            BringWindowToTop (hwnd);
            SetForegroundWindow (hwnd);
            SetActiveWindow (hwnd);

            if (attached)
                AttachThreadInput (fgThread, curThread, FALSE);
        }
       #elif JUCE_MAC
        juce::Process::makeForegroundProcess();
       #endif

        mainWindow->toFront (true);
        if (cachedEditor != nullptr)
            cachedEditor->enforceAlwaysFloatingAboveMain();
    }

    void suspendAudioCaptureForTray()
    {
        if (audioSuspendedForTray_ || pluginHolder == nullptr)
            return;

        audioSuspendedForTray_      = true;

        if (auto* y2kProc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get()))
            y2kProc->setAnalysisActive (false);

        // Windows WASAPI 采集（含整机回环 / 定向程序 / 默认麦克风）：非阻塞停止采集线程，保持 AudioDeviceManager 关闭
       #if JUCE_WINDOWS
        ++audioSwitchGeneration_;
       #endif
        if (loopback != nullptr && loopback->isRunning())
        {
            Y2K_DIAGC ("AUDIO", "tray standby: stopping WASAPI capture");
            loopback->stop();
        }
        y2k::diag::setChannelActive (y2k::diag::Channel::Audio, false);
        loopbackActive.store (false, std::memory_order_release);
        loopbackLastSampleRate.store (0.0, std::memory_order_release);

       #if JUCE_MAC
        if (macDesktopCapture != nullptr && macDesktopCapture->isRunning())
        {
            // 必须先 stop()（同步排空 sampleHandlerQueue）再清空 onAudio，杜绝并发数据竞争
            macDesktopCapture->stop();
            macDesktopCapture->onAudio = {};
        }
       #endif

        // 硬件输入 / 非 Windows 虚拟回环：关闭 AudioDeviceManager 物理设备以停止音频回调线程
        detachHolderCallback();
    }

    void resumeAudioCaptureFromTray()
    {
        if (! audioSuspendedForTray_)
            return;

        const bool wasLoopback = ! isInputSourceId (selectedAudioSourceId_);
        audioSuspendedForTray_ = false;

        if (pluginHolder == nullptr)
            return;

        if (auto* y2kProc = dynamic_cast<Y2KmeterAudioProcessor*> (pluginHolder->processor.get()))
            y2kProc->setAnalysisActive (true);

       #if JUCE_WINDOWS
        if (wasLoopback)
        {
            const auto appExe = currentAppExe();
            const auto mode = appExe.isEmpty()
                                  ? WasapiLoopbackCapture::CaptureMode::systemLoopback
                                  : WasapiLoopbackCapture::CaptureMode::processLoopback;
            const auto target = appExe.isEmpty() ? currentDeviceId() : appExe;
            if (! startWindowsAudioCapture (mode, target, /*silentErrors=*/true))
            {
                handleWindowsCaptureStartFailure (mode,
                                                  target,
                                                  WasapiLoopbackCapture::ErrorCode::openFailed,
                                                  loopback != nullptr ? loopback->getLastError() : juce::String(),
                                                  /*silentErrors=*/true);
            }
        }
        else
        {
            startWindowsAudioCapture (WasapiLoopbackCapture::CaptureMode::defaultInput,
                                      currentDeviceId(),
                                      /*silentErrors=*/true);
        }
        return;
       #elif JUCE_MAC
        if (wasLoopback)
        {
            macAccess.watch();
            updateMacOutput (false);
            if (cachedEditor != nullptr)
                syncDropdownToCurrentDevice (*cachedEditor);
            return;
        }
       #else
        if (wasLoopback)
        {
            enablePreferredVirtualLoopbackInput();
            return;
        }
       #endif

        attachHolderCallback();
        pluginHolder->shouldMuteInput.setValue (false);
        pluginHolder->muteInput.store (false);
    }

   #if JUCE_MAC
    // macOS 原生全屏动画轮询器：每 50ms 检查 mainWindow->isFullScreen() 是否达到目标态，
    // 到达或超时（默认 2.5s）后执行 onDone；通过 aliveFlag_ 与 cancelToken 杜绝 UAF 与取消竞态。
    void pollForNativeFullScreenState (bool wantFullScreen,
                                       int timeoutMs,
                                       std::shared_ptr<std::atomic<bool>> cancelToken,
                                       std::function<void()> onDone)
    {
        pollMainWindowUntil ([this, wantFullScreen]() { return isMainWindowFullScreenSettled (wantFullScreen); },
                             timeoutMs, std::move (cancelToken), std::move (onDone));
    }

    // 主窗口是否处于原生全屏进入/退出动画中（AppKit 在动画开始时即切换 styleMask，
    // 仅靠 isFullScreen() 会在动画中途误判到达目标态）
    bool isMainWindowInFullScreenTransition() const
    {
        return mainWindow != nullptr
            && y2k::maclifecycle::isWindowInFullScreenTransition (mainWindow->getWindowHandle());
    }

    bool isMainWindowFullScreenSettled (bool wantFullScreen) const
    {
        return mainWindow != nullptr
            && mainWindow->isFullScreen() == wantFullScreen
            && ! isMainWindowInFullScreenTransition();
    }

    // 退出原生全屏并等待 windowDidExitFullScreen 之后再执行 onDone。
    //   动画期间调用 orderOut（setVisible(false)）/ miniaturize 会被 AppKit 静默忽略，
    //   表现为「窗口缩回小窗但未隐藏、Editor 已进入托盘待机导致画面卡死」。
    //   若请求时恰逢另一段全屏动画（AppKit 会忽略 toggle），先等其结束再补发一次退出。
    void exitNativeFullScreenThen (std::shared_ptr<std::atomic<bool>> cancel,
                                   std::function<void()> onDone,
                                   int retriesLeft = 1)
    {
        if (shuttingDown_ || mainWindow == nullptr)
            return;

        auto alive = aliveFlag_;

        if (isMainWindowInFullScreenTransition())
        {
            pollMainWindowUntil ([this]() { return ! isMainWindowInFullScreenTransition(); },
                                 3500, cancel,
                                 [this, alive, cancel, onDone = std::move (onDone), retriesLeft]() mutable
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_ || mainWindow == nullptr)
                    return;
                if (mainWindow->isFullScreen() && retriesLeft > 0)
                {
                    exitNativeFullScreenThen (cancel, std::move (onDone), retriesLeft - 1);
                    return;
                }
                if (onDone)
                    onDone();
            });
            return;
        }

        if (mainWindow->isFullScreen())
            mainWindow->setFullScreen (false);

        pollForNativeFullScreenState (false, 2500, std::move (cancel), std::move (onDone));
    }

    void pollMainWindowUntil (std::function<bool()> condition,
                              int timeoutMs,
                              std::shared_ptr<std::atomic<bool>> cancelToken,
                              std::function<void()> onDone)
    {
        if (shuttingDown_ || mainWindow == nullptr)
            return;

        if (condition())
        {
            if (onDone)
                onDone();
            return;
        }

        struct PollCtx : std::enable_shared_from_this<PollCtx>
        {
            Y2KStandaloneApp*                  app = nullptr;
            std::shared_ptr<std::atomic<bool>> alive;
            std::shared_ptr<std::atomic<bool>> cancel;
            std::function<bool()>              cond;
            double                             deadlineMs = 0.0;
            std::function<void()>              done;

            void step()
            {
                if (alive == nullptr || ! alive->load (std::memory_order_acquire))
                    return;
                if (cancel != nullptr && cancel->load (std::memory_order_acquire))
                    return;
                if (app == nullptr || app->shuttingDown_ || app->mainWindow == nullptr)
                    return;

                const bool reached  = cond();
                const bool timedOut = (juce::Time::getMillisecondCounterHiRes() >= deadlineMs);
                if (reached || timedOut)
                {
                    if (auto fn = std::move (done))
                        fn();
                    return;
                }

                auto self = shared_from_this();
                juce::Timer::callAfterDelay (50, [self]() { self->step(); });
            }
        };

        auto ctx = std::make_shared<PollCtx>();
        ctx->app        = this;
        ctx->alive      = aliveFlag_;
        ctx->cancel     = std::move (cancelToken);
        ctx->cond       = std::move (condition);
        ctx->deadlineMs = juce::Time::getMillisecondCounterHiRes() + (double) timeoutMs;
        ctx->done       = std::move (onDone);

        juce::Timer::callAfterDelay (50, [ctx]() { ctx->step(); });
    }

    // 标题栏 [-]（未启用 Minimize to Tray）：AppKit 在原生全屏中会忽略 miniaturize:，
    // 因此先退出全屏、等动画结束再最小化到 Dock，并记录标记以便还原时重新进入原生全屏。
    void minimiseMainWindowToDock()
    {
        if (shuttingDown_ || mainWindow == nullptr)
            return;
        if (hiddenInTray_ || pendingHideAfterFullScreenExit_ || minimiseFsCancel_ != nullptr)
            return;

        cancelBackdropFullScreenTransition (true);
        const bool inTransition = isMainWindowInFullScreenTransition();
        if (! mainWindow->isFullScreen() && ! inTransition)
        {
            mainWindow->setMinimised (true);
            return;
        }

        if (mainWindow->isFullScreen() && ! inTransition)
        {
            const auto fsBounds = mainWindow->getBounds();
            if (fsBounds.getWidth() >= 64 && fsBounds.getHeight() >= 32)
            {
                preMinimiseFsBounds_      = fsBounds;
                preMinimiseFsBoundsValid_ = true;
            }
        }
        wasNativeFullScreenBeforeMinimise_ = mainWindow->isFullScreen();

        auto cancel = std::make_shared<std::atomic<bool>> (false);
        minimiseFsCancel_ = cancel;

        exitNativeFullScreenThen (cancel, [this]()
        {
            minimiseFsCancel_.reset();
            if (shuttingDown_ || mainWindow == nullptr || hiddenInTray_)
                return;
            mainWindow->setMinimised (true);
        });
    }

    void cancelPendingMinimiseFromFullScreen()
    {
        if (minimiseFsCancel_ != nullptr)
        {
            minimiseFsCancel_->store (true, std::memory_order_release);
            minimiseFsCancel_.reset();
        }
    }

    void handleMainWindowMinimisationChanged (bool isNowMinimised)
    {
        if (isNowMinimised || shuttingDown_ || ! wasNativeFullScreenBeforeMinimise_)
            return;

        wasNativeFullScreenBeforeMinimise_ = false;
        preMinimiseFsBoundsValid_          = false;

        // 等 deminiaturize 动画收尾后再重进原生全屏（动画中 toggleFullScreen 会被忽略）
        auto alive = aliveFlag_;
        juce::Component::SafePointer<juce::ResizableWindow> safeWindow (mainWindow.get());
        juce::Timer::callAfterDelay (150, [this, alive, safeWindow]()
        {
            if (! alive->load (std::memory_order_acquire) || shuttingDown_ || hiddenInTray_
                || pendingHideAfterFullScreenExit_ || safeWindow == nullptr)
                return;
            if (safeWindow->isMinimised() || safeWindow->isFullScreen() || isMainWindowInFullScreenTransition())
                return;
            enterMainWindowFullScreenBackdropSafe();
        });
    }

    // 进入主窗口「全屏」的统一入口（透明 / 透明穿底保护）：
    //   macOS 原生全屏是独立 Space，背后没有任何其他程序可透出，透明背景下会显示为纯黑。
    //   因此透明背景下改用伪全屏（铺满当前显示器 userArea，让开菜单栏与 Dock），
    //   并记录 pseudoFsForBackdrop_，离开透明背景时自动还原为原生全屏；其余情况走原生全屏。
    void enterMainWindowFullScreenBackdropSafe()
    {
        if (shuttingDown_ || mainWindow == nullptr)
            return;

        if (PinkXP::isTransparentBackdrop())
        {
            if (cachedEditor != nullptr && ! mainWindow->isFullScreen() && ! cachedEditor->isPseudoFullScreen())
            {
                cachedEditor->setPseudoFullScreenDirect (true);
                pseudoFsForBackdrop_ = cachedEditor->isPseudoFullScreen();
            }
            return;
        }

        if (! mainWindow->isFullScreen())
            mainWindow->setFullScreen (true);
    }

    void cancelBackdropFullScreenTransition (bool preserveFullScreen = false)
    {
        if (backdropFsCancel_ != nullptr)
        {
            backdropFsCancel_->store (true, std::memory_order_release);
            backdropFsCancel_.reset();
        }
        if (backdropLayoutHold_)
            backdropRestoreFullScreen_ = preserveFullScreen;
    }

    void transitionMainWindowFullScreenForBackdrop (bool exitNative)
    {
        if (backdropFsCancel_ != nullptr || cachedEditor == nullptr)
            return;

        auto cancel = std::make_shared<std::atomic<bool>> (false);
        backdropFsCancel_ = cancel;
        backdropFullScreenBounds_ = mainWindow->getBounds();
        backdropLayoutHold_ = true;
        backdropRestoreFullScreen_ = true;
        cachedEditor->setBackdropWindowTransitionPending (true);
        auto alive = aliveFlag_;
        auto complete = [this, alive, cancel]()
        {
            if (! alive->load (std::memory_order_acquire) || cancel->load (std::memory_order_acquire))
                return;
            if (shuttingDown_ || hiddenInTray_ || pendingHideAfterFullScreenExit_
                || ! isMainWindowFullScreenSettled (false) || mainWindow->isMinimised())
            {
                cancelBackdropFullScreenTransition();
                return;
            }

            syncBackdropWindowMode (true);
            enterMainWindowFullScreenBackdropSafe();
            const bool wantNative = ! PinkXP::isTransparentBackdrop();
            pollForNativeFullScreenState (wantNative, 3500, cancel, [this, alive, cancel]()
            {
                if (! alive->load (std::memory_order_acquire) || cancel->load (std::memory_order_acquire))
                    return;
                cancelBackdropFullScreenTransition();
                syncBackdropWindowMode();
            });
        };

        if (exitNative)
            exitNativeFullScreenThen (cancel, std::move (complete));
        else
        {
            cachedEditor->setPseudoFullScreenDirect (false);
            juce::MessageManager::callAsync (std::move (complete));
        }
    }

    void guardTransparentBackdropAgainstNativeFullScreen()
    {
        if (shuttingDown_ || bootAborted || mainWindow == nullptr || cachedEditor == nullptr)
            return;
        if (hiddenInTray_ || pendingHideAfterFullScreenExit_ || syncingBackdropPeer_ || mainWindow->isMinimised())
            return;
        if (backdropFsCancel_ != nullptr || trayHideFsCancel_ != nullptr || minimiseFsCancel_ != nullptr)
            return;

        if (backdropLayoutHold_ && ! isMainWindowInFullScreenTransition())
        {
            if (backdropRestoreFullScreen_)
                enterMainWindowFullScreenBackdropSafe();
            if (isMainWindowInFullScreenTransition())
                return;
            backdropLayoutHold_ = false;
            backdropRestoreFullScreen_ = false;
            backdropFullScreenBounds_ = {};
            cachedEditor->setBackdropWindowTransitionPending (false);
        }

        syncBackdropWindowMode();
        if (PinkXP::isTransparentBackdrop() && lastAppliedTransparentBackdrop_
            && mainWindow->isFullScreen() && ! isMainWindowInFullScreenTransition())
            transitionMainWindowFullScreenForBackdrop (true);
    }
   #endif

    void hideMainWindowToTray (bool keptAliveForWinamp = false)
    {
        if (shuttingDown_ || hiddenInTray_ || mainWindow == nullptr || cachedEditor == nullptr)
            return;

        // 兜底确保系统托盘图标存在且可见，即使之前的关闭偏好曾是「彻底退出」
        ensureTrayControllerCreated();

        closeActionDialog_.reset();
        {
            lastActiveTimestampMs_ = juce::Time::currentTimeMillis();
            auto& s = getUserSettings();
            s.setValue ("ui.lastActiveTimestampMs", juce::String (lastActiveTimestampMs_));
            s.saveIfNeeded();
        }

       #if JUCE_MAC
        if (pendingHideAfterFullScreenExit_)
            return;

        const bool wasExitingForBackdrop = (backdropFsCancel_ != nullptr);
        cancelBackdropFullScreenTransition (true);

        // 若正处于「全屏 → 最小化」流程中，改为藏入托盘，并继承"还原时重进全屏"的标记与几何
        const bool wasMinimisingFromFs = wasNativeFullScreenBeforeMinimise_;
        cancelPendingMinimiseFromFullScreen();
        if (wasMinimisingFromFs && preMinimiseFsBoundsValid_)
        {
            preTrayMainWindowBounds_ = preMinimiseFsBounds_;
            preTrayBoundsValid_      = true;
        }
        wasNativeFullScreenBeforeMinimise_ = false;
        preMinimiseFsBoundsValid_          = false;

        // macOS 原生全屏：直接 [window orderOut:nil] 会在 Mission Control 遗留黑屏空 Space，
        // 且全屏动画期间 orderOut 会被 AppKit 忽略（窗口缩回小窗但不隐藏、画面卡死）；
        // 必须先退出原生全屏并等待 windowDidExitFullScreen，再隐藏主窗口；同时记录标志
        // 以便恢复时重进全屏，以及在托盘内直接 Quit 时保留 window.nativeFullScreen=1。
        const bool inTransition = isMainWindowInFullScreenTransition();
        if (mainWindow->isFullScreen() || inTransition)
        {
            if (mainWindow->isFullScreen() && ! inTransition)
            {
                const auto fsBounds = mainWindow->getBounds();
                if (fsBounds.getWidth() >= 64 && fsBounds.getHeight() >= 32)
                {
                    preTrayMainWindowBounds_ = fsBounds;
                    preTrayBoundsValid_      = true;
                }
            }

            wasNativeFullScreenBeforeTray_  = mainWindow->isFullScreen() || wasExitingForBackdrop || wasMinimisingFromFs;
            pendingHideAfterFullScreenExit_ = true;
            pendingHideKeptAliveForWinamp_  = keptAliveForWinamp;

            if (trayHideFsCancel_ != nullptr)
                trayHideFsCancel_->store (true, std::memory_order_release);
            auto cancel = std::make_shared<std::atomic<bool>> (false);
            trayHideFsCancel_ = cancel;

            exitNativeFullScreenThen (cancel, [this]()
            {
                const bool keepForWinamp        = pendingHideKeptAliveForWinamp_;
                pendingHideAfterFullScreenExit_ = false;
                pendingHideKeptAliveForWinamp_  = false;
                trayHideFsCancel_.reset();
                finishHideMainWindowToTray (keepForWinamp);
            });
            return;
        }
        wasNativeFullScreenBeforeTray_ = wasExitingForBackdrop || wasMinimisingFromFs;
       #endif

        finishHideMainWindowToTray (keptAliveForWinamp);
    }

    void finishHideMainWindowToTray (bool keptAliveForWinamp = false)
    {
        if (shuttingDown_ || hiddenInTray_ || mainWindow == nullptr || cachedEditor == nullptr)
            return;

        ensureTrayControllerCreated();

        // 隐藏前快照有效几何（含常规窗口 / Hide-Chrome / 伪全屏），确保在托盘中直接 Quit 时
        // saveMainWindowBounds() 落盘正确坐标与 window.fullscreen，绝不写入隐藏态脏数据。
        if (! preTrayBoundsValid_)
        {
            const auto curBounds = mainWindow->getBounds();
            if (curBounds.getWidth() >= 64 && curBounds.getHeight() >= 32)
            {
                preTrayMainWindowBounds_ = curBounds;
                preTrayBoundsValid_      = true;
            }
        }

        const bool hasFloating    = hasVisibleFloatingWindows();
        const bool winampActive   = isWinampModuleLoaded();
        const bool petActive      = isVirtuPetVisibleOnDesktop();
        const bool companionAlive = winampActive || petActive;
        const bool recorderTaking = isAudioRecorderTaking();
        const bool fullStandby    = ! hasFloating && ! companionAlive;

        hiddenInTray_ = true;

        // 1) 挂起主窗口侧状态（释放 Stick AppBar、停 chrome 轮询；无浮窗时停帧泵，有浮窗/Winamp/桌宠时切内部泵保活）
        cachedEditor->setMainWindowTrayState (true, fullStandby);

        // 2) 智能音频待机：仅在没有任何脱离浮窗、无 Winamp/桌宠 且未处于手动录音时暂停音频采集线程/设备
        if (y2k::standalone::shouldSuspendAudioInTray (hasFloating, companionAlive, recorderTaking))
            suspendAudioCaptureForTray();

        // 3) 仅隐藏主窗口（JUCE 自动卸载 Editor::openGLContext 归零主窗口 GPU；
        //    所有 floatingWindows_ 均为独立无主顶层 HWND，完全不受影响）
        mainWindow->setVisible (false);

        // 保持 Winamp / 桌宠 等永久脱离态窗口的置顶状态不受主窗口隐藏影响，并刷新托盘提示文案
        cachedEditor->enforceAlwaysFloatingAboveMain();
        refreshTrayTooltip();

        // 4) 首次隐藏到托盘：展示一次性系统气泡提示并立即持久化
        if (keptAliveForWinamp && ! winampTrayHintShown_)
        {
            winampTrayHintShown_ = true;
            trayHintShown_       = true;
            auto& s = getUserSettings();
            s.setValue ("ui.winampTrayHintShown", true);
            s.setValue ("ui.trayHintShown",       true);
            s.saveIfNeeded();

            if (trayController_ != nullptr)
            {
                if (winampActive)
                    trayController_->showWinampKeepAliveHint();
                else
                    trayController_->showVirtuPetKeepAliveHint();
            }
        }
        else if (! trayHintShown_)
        {
            trayHintShown_ = true;
            auto& s = getUserSettings();
            s.setValue ("ui.trayHintShown", true);
            s.saveIfNeeded();

            if (trayController_ != nullptr)
                trayController_->showFirstHideHint();
        }
    }

    void restoreMainWindowFromTray()
    {
        if (shuttingDown_ || mainWindow == nullptr)
            return;

        pendingClosePromptAfterFloatingExit_ = false;
        closeActionDialog_.reset();

       #if JUCE_MAC
        // 若正在等待退出原生全屏以隐藏到托盘，用户中途点击恢复则立即取消隐藏并重进全屏
        if (pendingHideAfterFullScreenExit_)
        {
            pendingHideAfterFullScreenExit_ = false;
            pendingHideKeptAliveForWinamp_  = false;
            if (trayHideFsCancel_ != nullptr)
            {
                trayHideFsCancel_->store (true, std::memory_order_release);
                trayHideFsCancel_.reset();
            }
            const bool reenterFs = wasNativeFullScreenBeforeTray_;
            wasNativeFullScreenBeforeTray_ = false;
            preTrayBoundsValid_ = false;

            if (mainWindow->isMinimised())
                mainWindow->setMinimised (false);
            mainWindow->setVisible (true);
            if (cachedEditor != nullptr)
            {
                cachedEditor->setAlwaysOnTopActive (cachedEditor->isAlwaysOnTopActive());
                if (virtuPetHiddenTogetherWithMain_ && cachedEditor->isVirtuPetHiddenInTray())
                    cachedEditor->showVirtuPetFromTray();
            }
            virtuPetHiddenTogetherWithMain_ = false;
            bringMainWindowToForeground();
            refreshTrayTooltip();
            if (reenterFs)
            {
                // 退出动画可能仍在进行（toggleFullScreen 会被忽略）：等动画结束后再重进全屏
                auto alive = aliveFlag_;
                pollMainWindowUntil ([this]() { return ! isMainWindowInFullScreenTransition(); },
                                     3500, nullptr, [this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire) || shuttingDown_ || mainWindow == nullptr
                        || hiddenInTray_ || pendingHideAfterFullScreenExit_)
                        return;
                    if (! mainWindow->isFullScreen())
                        enterMainWindowFullScreenBackdropSafe();
                });
            }
            return;
        }
       #endif

        if (! hiddenInTray_)
        {
            if (mainWindow->isMinimised())
                mainWindow->setMinimised (false);
            mainWindow->setVisible (true);
            if (cachedEditor != nullptr)
            {
                cachedEditor->setAlwaysOnTopActive (cachedEditor->isAlwaysOnTopActive());
                if (virtuPetHiddenTogetherWithMain_ && cachedEditor->isVirtuPetHiddenInTray())
                    cachedEditor->showVirtuPetFromTray();
            }
            virtuPetHiddenTogetherWithMain_ = false;
            bringMainWindowToForeground();
            refreshTrayTooltip();
            return;
        }

        const bool shouldRestorePet = y2k::standalone::shouldRestoreVirtuPetWithMainFromTray (
            /*mainWasHiddenInTray=*/true,
            isVirtuPetHiddenInTray(),
            hasVisibleFloatingWindows(),
            isWinampModuleLoaded(),
            virtuPetHiddenTogetherWithMain_);
        virtuPetHiddenTogetherWithMain_ = false;
        hiddenInTray_ = false;

        // 长期收起在托盘后重新唤醒：若间隔已满 7 天，同样重置穿底提示待展示标记
        {
            const juce::int64 nowMs = juce::Time::currentTimeMillis();
            auto& s = getUserSettings();
            if (lastActiveTimestampMs_ > 0 && nowMs > lastActiveTimestampMs_
                && (nowMs - lastActiveTimestampMs_) >= kClickThroughReappearAfterMs)
            {
                if (clickThroughDialogMuted_)
                {
                    clickThroughHintDue_ = true;
                    s.setValue ("ui.clickThroughHintDue", true);
                }
            }
            lastActiveTimestampMs_ = nowMs;
            s.setValue ("ui.lastActiveTimestampMs", juce::String (lastActiveTimestampMs_));
            s.saveIfNeeded();
        }

        // 1) 先恢复音频采集（若曾因无浮窗待机暂停）
        resumeAudioCaptureFromTray();

        // 2) 显示主窗口（Windows 始终保持 setOpaque(true) 与硬件 OpenGL DirectComposition 透明，绝不走慢速 UpdateLayeredWindow）
       #if JUCE_WINDOWS
        if (! mainWindow->isOpaque())
            mainWindow->setOpaque (true);
        mainWindow->setVisible (true);
       #else
        mainWindow->setVisible (true);
       #endif
        if (mainWindow->isMinimised())
            mainWindow->setMinimised (false);

        // 3) 恢复透明 / 透明穿底状态
       #if JUCE_WINDOWS
        if (PinkXP::isTransparentBackdrop())
        {
            const bool wantClickThrough = PinkXP::isClickThroughBackdrop();
            mainWindow->setColour (juce::ResizableWindow::backgroundColourId,
                                   juce::Colours::transparentBlack);
            if (cachedEditor != nullptr)
                cachedEditor->setTransparentGlComposition (true);
            auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle());
            if (juce::SystemStats::getEnvironmentVariable ("Y2KM_SIMULATE_SCREEN", {}).isEmpty())
                y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd);
            if (wantClickThrough)
                y2k::winutil::applyWindowsClickThrough (hwnd, true, true);
            else if (lastAppliedClickThrough_)
                y2k::winutil::applyWindowsClickThrough (hwnd, false, true);
            else
                y2k::winutil::applyWindowsDwmTransparency (hwnd, true);
            lastAppliedTransparentBackdrop_ = true;
            lastAppliedClickThrough_        = wantClickThrough;
        }
        else if (lastAppliedTransparentBackdrop_ || lastAppliedClickThrough_)
        {
            syncBackdropWindowMode();
        }
       #else
        if (PinkXP::isTransparentBackdrop() != lastAppliedTransparentBackdrop_
            || PinkXP::isClickThroughBackdrop() != lastAppliedClickThrough_)
        {
            syncBackdropWindowMode();
        }
        else if (PinkXP::isTransparentBackdrop())
        {
            y2k::winutil::applyNativeClickThrough (mainWindow->getWindowHandle(),
                                                   PinkXP::isClickThroughBackdrop(), true);
            y2k::winutil::applyNativeWindowOpacity (mainWindow->getWindowHandle(),
                                                    true, PinkXP::getTransparentOpacity());
        }
       #endif

        // 4) 恢复 Editor 定时器、FrameDispatcher、Stick AppBar、嵌入态 GL 快照与 Milkdrop 预设
        resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
        if (cachedEditor != nullptr)
        {
            cachedEditor->setMainWindowTrayState (false, false);
            cachedEditor->setAlwaysOnTopActive (cachedEditor->isAlwaysOnTopActive());
            if (shouldRestorePet && cachedEditor->isVirtuPetHiddenInTray())
                cachedEditor->showVirtuPetFromTray();
        }

        // 5) 置前并获取前台焦点
        bringMainWindowToForeground();
        refreshTrayTooltip();

       #if JUCE_MAC
        // 若进入托盘前处于 macOS 原生全屏，在窗口恢复上屏后的下一帧重新进入原生全屏
        if (wasNativeFullScreenBeforeTray_)
        {
            wasNativeFullScreenBeforeTray_ = false;
            auto alive = aliveFlag_;
            juce::Component::SafePointer<juce::ResizableWindow> safeWindow (mainWindow.get());
            juce::MessageManager::callAsync ([this, alive, safeWindow]()
            {
                if (! alive->load (std::memory_order_acquire)
                    || shuttingDown_ || hiddenInTray_ || pendingHideAfterFullScreenExit_)
                    return;
                if (safeWindow != nullptr && ! safeWindow->isFullScreen())
                    enterMainWindowFullScreenBackdropSafe();
            });
        }
       #endif

        preTrayBoundsValid_ = false;
    }

    void toggleMainWindowTrayVisibility()
    {
        if (shuttingDown_)
            return;

        // 若主窗口隐藏在托盘中，或当前最小化到了任务栏，点击托盘图标一律还原并置前，
        // 避免把已最小化到任务栏的窗口再次隐藏掉。
        if (isMainWindowHiddenOrMinimised())
            restoreMainWindowFromTray();
        else
            hideMainWindowToTray();
    }

    void launchWinampFromTray()
    {
        if (shuttingDown_ || bootAborted || cachedEditor == nullptr)
            return;

        if (launchingWinampFromTray_)
            return;

        struct ScopeReset
        {
            bool& flag;
            ~ScopeReset() { flag = false; }
        };
        launchingWinampFromTray_ = true;
        ScopeReset reset { launchingWinampFromTray_ };
        juce::ignoreUnused (reset);

        const bool isMainVisible = ! isMainWindowHiddenOrMinimised();
        const bool winampActive  = isWinampModuleLoaded();
        const auto action        = y2k::standalone::decideTrayWinampLaunchAction (isMainVisible, winampActive);

        if (action == y2k::standalone::TrayWinampLaunchAction::noOpAlreadyActive)
        {
            refreshTrayTooltip();
            return;
        }

        const bool centerOnActiveDisplay =
            y2k::standalone::shouldCenterWinampOnTrayLaunch (action);

        const bool poppedOut = cachedEditor->launchWinampFromTray (centerOnActiveDisplay);

        if (hiddenInTray_ && isWinampModuleLoaded())
        {
            // 确保隐藏态下从托盘启动 Winamp 时立刻脱离全待机，保持音频引擎与帧泵活跃
            if (audioSuspendedForTray_)
                resumeAudioCaptureFromTray();
            if (cachedEditor->isTrayFullStandbyActive())
                cachedEditor->setMainWindowTrayState (true, false);

            // 仅在独立浮窗弹出异常失败时兜底唤起主窗口，避免用户看不到新开的 Winamp
            if (! poppedOut && ! cachedEditor->hasFloatingWinampWindow())
                restoreMainWindowFromTray();
        }
        else if (! poppedOut && ! isMainVisible && isWinampModuleLoaded() && ! cachedEditor->hasFloatingWinampWindow())
        {
            restoreMainWindowFromTray();
        }

        refreshTrayTooltip();
    }

    void closeWinampFromTray()
    {
        if (shuttingDown_ || bootAborted || cachedEditor == nullptr)
            return;

        if (closingWinampFromTray_)
            return;

        struct ScopeReset
        {
            bool& flag;
            ~ScopeReset() { flag = false; }
        };
        closingWinampFromTray_ = true;
        ScopeReset reset { closingWinampFromTray_ };
        juce::ignoreUnused (reset);

        if (! y2k::standalone::shouldCloseWinampFromTray (isWinampModuleLoaded()))
        {
            refreshTrayTooltip();
            return;
        }

        cachedEditor->closeWinampFromTray();

        // 防御性确保：主窗口藏在托盘且关闭 Winamp 后已无任何可见浮窗时立刻切入全待机（零残留音频，托盘图标保持存活）
        if (hiddenInTray_ && ! isWinampModuleLoaded() && ! isVirtuPetVisibleOnDesktop() && ! hasVisibleFloatingWindows())
        {
            cachedEditor->setMainWindowTrayState (true, true);
            if (y2k::standalone::shouldSuspendAudioInTray (false, false, isAudioRecorderTaking()))
                suspendAudioCaptureForTray();
        }

        refreshTrayTooltip();
    }

    void openWorkshopFromTray()
    {
        if (shuttingDown_ || bootAborted || cachedEditor == nullptr)
            return;
        if (! y2k::steam::workshop::anyWorkshopBackendLinked())
            return;

        cachedEditor->openWorkshopWindow (0 /*Explore*/, 0 /*Full Setup*/);
    }

    void openOnboardingWizardFromTray()
    {
        if (shuttingDown_ || bootAborted || cachedEditor == nullptr)
            return;

       #if JUCE_WINDOWS
        if (wallpaperModeActive_)
            setWallpaperModeActive (false);
       #endif

        if (hiddenInTray_ || (mainWindow != nullptr && mainWindow->isMinimised()))
            restoreMainWindowFromTray();

        cachedEditor->openOnboardingWizard();
    }

    void toggleAlwaysOnTopFromTray()
    {
        if (shuttingDown_ || cachedEditor == nullptr)
            return;

        // 用户在穿底态下手动切换了置顶开关：尊重手动选择，退出穿底时不再覆盖回旧态
        autoPinnedForClickThrough_ = false;
        cachedEditor->setAlwaysOnTopActive (! cachedEditor->isAlwaysOnTopActive());
    }

    // 统一处理外部触发的背景模式切换（任务栏 Jump List / 任务栏右键系统菜单 / 系统托盘菜单）：
    //   1) 无论切到哪种模式（包括 Normal），只要窗口在托盘隐藏或最小化，先完整还原；
    //   2) 应用 PinkXP::applyBackdropMode + 同步系统菜单勾选态；
    //   3) 异步 callAsync 强制补刷 syncBackdropWindowMode(..., /*forceReapply=*/true) + 重绘，
    //      根治最小化恢复瞬间 SC_RESTORE 尚未完成时 isShowing()==false 导致 DWM 透明被跳过的问题。
    void applyBackdropModeFromExternalTrigger (PinkXP::BackdropMode mode)
    {
        if (shuttingDown_ || bootAborted || mainWindow == nullptr)
            return;
        if (cachedEditor != nullptr && cachedEditor->isMilkdropExportBusy())
            return;

       #if JUCE_WINDOWS
        if (wallpaperModeActive_)
        {
            setWallpaperModeActive (false, mode);
            return;
        }
       #endif

        if (hiddenInTray_ || mainWindow->isMinimised())
            restoreMainWindowFromTray();

        PinkXP::applyBackdropMode (mode);
        systemBackdropMenuGuard_.syncCheckedMode (mode);
        bringMainWindowToForeground();
        refreshTrayTooltip();

        auto alive = aliveFlag_;
        juce::MessageManager::callAsync ([this, alive]()
        {
            if (! alive->load (std::memory_order_acquire) || shuttingDown_ || mainWindow == nullptr)
                return;
            if (mainWindow->isMinimised())
                mainWindow->setMinimised (false);
            if (! mainWindow->isVisible())
                mainWindow->setVisible (true);
            syncBackdropWindowMode (false, /*forceReapply=*/true);
            if (cachedEditor != nullptr)
            {
                cachedEditor->repaint();
                cachedEditor->RequestGlFrame();
            }
            refreshTrayTooltip();
        });
    }

    void selectBackdropModeFromTray (PinkXP::BackdropMode mode)
    {
        applyBackdropModeFromExternalTrigger (mode);
    }

   #if JUCE_WINDOWS
    void setWallpaperModeActive (bool enable,
                                 std::optional<PinkXP::BackdropMode> overrideExitBackdrop = std::nullopt,
                                 bool fromStartupRestore = false)
    {
        if (shuttingDown_ || bootAborted || mainWindow == nullptr || cachedEditor == nullptr)
            return;
        if (cachedEditor->isMilkdropExportBusy())
            return;
        if (wallpaperTransitionBusy_)
            return;

        struct BusyGuard
        {
            bool& flag;
            ~BusyGuard() { flag = false; }
        };
        wallpaperTransitionBusy_ = true;
        BusyGuard guard { wallpaperTransitionBusy_ };
        juce::ignoreUnused (guard);

        if (enable)
        {
            if (wallpaperModeActive_)
            {
                if (! fromStartupRestore)
                    openOrRestoreWallpaperConsoleUi (/*forceExpanded=*/true, /*fromStartupRestore=*/false);
                return;
            }

            // 先同步关闭任何尚未淡出的 JUCE 弹出菜单窗口（WS_EX_TOPMOST），防止菜单在 SetParent 后 50ms 销毁时把激活焦点回传给 Progman
            juce::PopupMenu::dismissAllActiveMenus();

            if (hiddenInTray_ || mainWindow->isMinimised())
                restoreMainWindowFromTray();

            auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle());
            if (hwnd == nullptr || ! ::IsWindow (hwnd))
                return;

            // 1) 快照进入壁纸模式前的全部真实状态（用于退出壁纸或关软件落盘时 100% 无损复原）
            preWallpaperBackdropMode_  = PinkXP::getBackdropMode();
            preWallpaperChromeVisible_ = cachedEditor->isChromeVisible();
            preWallpaperAlwaysOnTop_   = autoPinnedForClickThrough_
                                             ? alwaysOnTopBeforeClickThrough_
                                             : cachedEditor->isAlwaysOnTopActive();
            preWallpaperPseudoFs_      = cachedEditor->isPseudoFullScreen();
            preWallpaperLogicalSize_   = { juce::jmax (64, cachedEditor->getWidth()),
                                           juce::jmax (32, cachedEditor->getHeight()) };

            const auto curBounds = mainWindow->getBounds();
            if (curBounds.getWidth() >= 64 && curBounds.getHeight() >= 32)
            {
                preWallpaperMainWindowBounds_ = curBounds;
                preWallpaperBoundsValid_      = true;
            }

            y2k::standalone::WallpaperRectPx winPx {};
            y2k::standalone::WallpaperRectPx monTotalPx {};
            y2k::standalone::WallpaperRectPx monWorkPx {};
            {
                RECT wr {};
                if (::GetWindowRect (hwnd, &wr))
                    winPx = { (int) wr.left, (int) wr.top, (int) (wr.right - wr.left), (int) (wr.bottom - wr.top) };
                if (HMONITOR hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST))
                {
                    MONITORINFO mi {};
                    mi.cbSize = sizeof (mi);
                    if (::GetMonitorInfoW (hMon, &mi))
                    {
                        monTotalPx = { (int) mi.rcMonitor.left, (int) mi.rcMonitor.top,
                                       (int) (mi.rcMonitor.right - mi.rcMonitor.left),
                                       (int) (mi.rcMonitor.bottom - mi.rcMonitor.top) };
                        monWorkPx  = { (int) mi.rcWork.left, (int) mi.rcWork.top,
                                       (int) (mi.rcWork.right - mi.rcWork.left),
                                       (int) (mi.rcWork.bottom - mi.rcWork.top) };
                    }
                }
            }

            const bool wasStick = cachedEditor->isStickModeActive();
            preWallpaperWasFullScreen_ = ! wasStick
                                      && y2k::standalone::isWindowEffectivelyFullScreenOnMonitor (
                                             winPx, monTotalPx, monWorkPx, preWallpaperPseudoFs_);

            if (wasStick)
                cachedEditor->setStickSuspendedForWallpaper (true);

            // 2) 若原先在透明穿底/绿幕/透明模式，先退回不透明 Normal 底板（不覆盖 preWallpaperBackdropMode_）
            if (clickThroughLifecycleActive_)
            {
                clickThroughHotkey_.unregisterHotkey();
                clickThroughDialog_.reset();
                clickThroughLifecycleActive_ = false;
                autoPinnedForClickThrough_   = false;
            }
            if (PinkXP::getBackdropMode() != PinkXP::BackdropMode::normal)
                PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            syncBackdropWindowMode (false, /*forceReapply=*/true);

            // 3) 非全屏尺寸：在原窗口尺寸下先开启 Pure-Meter Hide（使仪表仅做 Hide 自身的纵向填满，绝不随全屏放大！）
            wallpaperModeActive_ = true;
            cachedEditor->setWallpaperModeVisualState (true, preWallpaperWasFullScreen_, preWallpaperLogicalSize_);
            if (! preWallpaperWasFullScreen_ && cachedEditor->isChromeVisible())
                cachedEditor->setChromeVisible (false);

            // 4) 卸载主窗 OpenGL -> 取消 JUCE 置顶位 -> 放宽窗口尺寸上限 -> SetParent 嵌入桌面图标下方 -> 铺满目标显示器 rcMonitor
            cachedEditor->setMainOpenGlAttachedForParentSwitch (false);
            mainWindow->setAlwaysOnTop (false);
            systemBackdropMenuGuard_.uninstall();

            cachedEditor->setResizeLimits (64, 32, 32768, 32768);
            mainWindow->setResizeLimits (64, 32, 32768, 32768);

            y2k::standalone::WallpaperRectPx attachedMonPx {};
            if (! wallpaperHost_.attach (hwnd, &attachedMonPx))
            {
                y2k::ui::popup_guard::unbindWallpaperEmbeddedWindow (*mainWindow);
                wallpaperModeActive_ = false;
                cachedEditor->setWallpaperModeVisualState (false, false, {});
                if (preWallpaperChromeVisible_ && ! cachedEditor->isChromeVisible())
                    cachedEditor->setChromeVisible (true);
                cachedEditor->setStickSuspendedForWallpaper (false);
                attachSystemBackdropMenu();
                cachedEditor->setMainOpenGlAttachedForParentSwitch (true);
                return;
            }

            syncEditorLogicalSizeToAttachedWallpaper (hwnd, attachedMonPx);
            refreshSystemWallpaperCapture (/*forceReload=*/true);

            // 5) 进入前本就是全屏：此时 Editor 已铺满整屏 rcMonitor，再开启 Pure-Meter Hide 100% 满屏展开
            if (preWallpaperWasFullScreen_ && cachedEditor->isChromeVisible())
                cachedEditor->setChromeVisible (false);

            cachedEditor->resized();
            cachedEditor->setMainOpenGlAttachedForParentSwitch (true);
            cachedEditor->embedFloatingModulesIntoWallpaperHost (wallpaperHost_);
            wallpaperHost_.enforceVisibilityAndZOrder();
            cachedEditor->enforceAlwaysFloatingAboveMain();
            cachedEditor->repaint();
            cachedEditor->RequestGlFrame();

            // 延时二次压底守卫：覆盖弹出菜单异步收尾与 Stick 桌面图标 +160ms/+440ms 恢复回调，确保 Progman 始终稳居 HWND_BOTTOM
            {
                auto alive = aliveFlag_;
                for (int delayMs : { 80, 260, 520 })
                {
                    juce::Timer::callAfterDelay (delayMs, [this, alive]()
                    {
                        if (! alive->load (std::memory_order_acquire) || shuttingDown_ || ! wallpaperModeActive_)
                            return;
                        wallpaperHost_.enforceVisibilityAndZOrder();
                        if (wallpaperConsole_ != nullptr && wallpaperConsole_->isVisible())
                            wallpaperConsole_->enforceTopmostZOrder();
                    });
                }
            }

            ensureTrayControllerCreated();
            syncDesktopWallpaperContextMenu (true);
            resetPowerThrottleToNormalNow (/*markActiveInput=*/false);
            handlePowerThrottleTick();
            refreshTrayTooltip();

            {
                auto& s = getUserSettings();
                s.setValue ("ui.wallpaperMode", true);
                s.saveIfNeeded();
            }
            saveMainWindowBounds();
            openOrRestoreWallpaperConsoleUi (/*forceExpanded=*/false, fromStartupRestore);
            return;
        }

        // ---- 退出动态桌面壁纸模式，精确还原原窗口 ----
        if (wallpaperConsole_ != nullptr)
            wallpaperConsole_->closeFloatingUi();

        if (! wallpaperModeActive_)
        {
            if (overrideExitBackdrop.has_value())
                applyBackdropModeFromExternalTrigger (*overrideExitBackdrop);
            return;
        }

        auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle());
        cachedEditor->setMainOpenGlAttachedForParentSwitch (false);

        wallpaperModeActive_ = false;
        wallpaperSysCaptureLoaded_ = false;
        syncDesktopWallpaperContextMenu (false);
        cachedEditor->restoreFloatingModulesFromWallpaperHost (wallpaperHost_, /*restoreSavedWindowRect=*/true);
        wallpaperHost_.detach (/*restoreSavedWindowRect=*/true, /*refreshStaticWallpaper=*/true);
        y2k::ui::popup_guard::unbindWallpaperEmbeddedWindow (*mainWindow);

        cachedEditor->setWallpaperModeVisualState (false, false, {});

        if (preWallpaperBoundsValid_ && ! preWallpaperPseudoFs_)
            mainWindow->setBounds (preWallpaperMainWindowBounds_);

        if (hwnd != nullptr && ::IsWindow (hwnd))
        {
            RECT cr {};
            if (::GetClientRect (hwnd, &cr) && cr.right > cr.left && cr.bottom > cr.top)
            {
                double scale = 1.0;
                if (auto* peer = mainWindow->getPeer())
                    scale = juce::jmax (0.5, peer->getPlatformScaleFactor());
                const int lw = juce::jmax (64, juce::roundToInt ((double) (cr.right - cr.left) / scale));
                const int lh = juce::jmax (32, juce::roundToInt ((double) (cr.bottom - cr.top) / scale));
                if (cachedEditor->getWidth() != lw || cachedEditor->getHeight() != lh)
                    cachedEditor->setSize (lw, lh);
            }
        }

        if (preWallpaperChromeVisible_)
        {
            if (! cachedEditor->isChromeVisible())
                cachedEditor->setChromeVisible (true);
        }
        else
        {
            // 进入壁纸前本来就在常规 Hide 模式：重新挂载常规 Hide 的悬停唤醒轮询
            if (cachedEditor->isChromeVisible())
                cachedEditor->setChromeVisible (false);
            else
                cachedEditor->setMainWindowTrayState (false, false);
        }

        cachedEditor->setStickSuspendedForWallpaper (false);
        cachedEditor->relaxConstrainerForWindowSize (cachedEditor->getWidth(), cachedEditor->getHeight());
        cachedEditor->setAlwaysOnTopActive (preWallpaperAlwaysOnTop_);
        attachSystemBackdropMenu();
        cachedEditor->setMainOpenGlAttachedForParentSwitch (true);

        const auto targetBackdrop = overrideExitBackdrop.value_or (preWallpaperBackdropMode_);
        PinkXP::applyBackdropMode (targetBackdrop);
        handleClickThroughLifecycleTransition();
        syncBackdropWindowMode (false, /*forceReapply=*/true);
        systemBackdropMenuGuard_.syncCheckedMode (targetBackdrop, false);

        {
            auto& s = getUserSettings();
            s.setValue ("ui.wallpaperMode", false);
            s.saveIfNeeded();
        }

        resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
        bringMainWindowToForeground();
        cachedEditor->enforceAlwaysFloatingAboveMain();
        cachedEditor->repaint();
        cachedEditor->RequestGlFrame();
        refreshTrayTooltip();
    }

    void syncEditorLogicalSizeToAttachedWallpaper (HWND hwnd,
                                                   const y2k::standalone::WallpaperRectPx& monPx)
    {
        if (cachedEditor == nullptr || mainWindow == nullptr || monPx.isEmpty())
            return;

        const double scale = juce::jmax (
            0.5,
            y2k::ui::popup_guard::bindWallpaperEmbeddedWindowToMonitor (
                *mainWindow,
                reinterpret_cast<void*> (wallpaperHost_.targetMonitorHandle()),
                { monPx.x, monPx.y, monPx.w, monPx.h }));
        juce::ignoreUnused (hwnd);

        const int logicalW = juce::jmax (64, juce::roundToInt ((double) monPx.w / scale));
        const int logicalH = juce::jmax (32, juce::roundToInt ((double) monPx.h / scale));
        if (cachedEditor->getWidth() != logicalW || cachedEditor->getHeight() != logicalH)
            cachedEditor->setSize (logicalW, logicalH);
        wallpaperHost_.enforceVisibilityAndZOrder();
        cachedEditor->resized();
    }

    void syncDesktopWallpaperContextMenu (bool active)
    {
        const bool allowShell = ! y2k::standalone::detail::isAutostartDryRunMode();
        if (active)
        {
            const auto exeFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
            y2k::standalone::registerDesktopWallpaperExitContextMenu (
                exeFile,
                y2k::tr ("Exit Y2Kmeter Wallpaper Mode"),
                allowShell);

            if (allowShell)
            {
                auto alive = aliveFlag_;
                wallpaperModernMenuCompanion_.start (
                    wallpaperHost_.targetMonitorHandle(),
                    []() { return y2k::tr ("Exit Y2Kmeter Wallpaper Mode"); },
                    [this, alive]()
                    {
                        if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                            return;
                        setWallpaperModeActive (false);
                    });
            }
        }
        else
        {
            wallpaperModernMenuCompanion_.stop();
            y2k::standalone::unregisterDesktopWallpaperExitContextMenu (allowShell);
        }
    }

    void openOrRestoreWallpaperConsoleUi (bool forceExpanded, bool fromStartupRestore)
    {
        if (shuttingDown_ || bootAborted || y2k::standalone::detail::isAutostartDryRunMode())
            return;

        if (wallpaperConsole_ == nullptr)
        {
            auto alive = aliveFlag_;
            y2k::standalone::WallpaperConsoleWindow::Callbacks cb;
            cb.onExitWallpaperRequested = [this, alive]()
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;
                recordDailyUserInteraction();
                setWallpaperModeActive (false);
            };
            cb.onOrbPositionChanged = [this, alive] (juce::Point<int> pt)
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;
                auto& s = getUserSettings();
                s.setValue ("ui.wallpaperOrbX", pt.x);
                s.setValue ("ui.wallpaperOrbY", pt.y);
                s.saveIfNeeded();
            };
            cb.onAppearanceChanged = [this, alive]()
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;
                recordDailyUserInteraction();
                saveUiAndAudioState();
                appProperties.saveIfNeeded();
            };
            wallpaperConsole_ = std::make_unique<y2k::standalone::WallpaperConsoleWindow> (std::move (cb));
        }

        auto& s = getUserSettings();
        const juce::Point<int> savedOrbPos (s.getIntValue ("ui.wallpaperOrbX", 0),
                                            s.getIntValue ("ui.wallpaperOrbY", 0));
        if (! savedOrbPos.isOrigin())
            wallpaperConsole_->setSavedOrbPosition (savedOrbPos);

        void* targetMonH = reinterpret_cast<void*> (wallpaperHost_.targetMonitorHandle());
        const auto resolvedMon = y2k::ui::popup_guard::resolveSingleMonitor (mainWindow.get(), {}, targetMonH);
        const juce::Rectangle<int> workArea = resolvedMon.logicalWorkArea;

        if (fromStartupRestore && ! forceExpanded)
        {
            wallpaperConsole_->minimizeToFloatingOrb (savedOrbPos, workArea, /*animate=*/false, targetMonH);
            return;
        }

        // 每次手动进入壁纸模式默认打开选项弹框；关闭弹框时由弹框缩小引导动画变为悬浮球
        juce::ignoreUnused (forceExpanded);
        wallpaperConsole_->showExpandedConsole (workArea, targetMonH);
    }

    void teardownWallpaperForApplicationExit()
    {
        if (wallpaperConsole_ != nullptr)
            wallpaperConsole_->closeFloatingUi();

        if (! wallpaperModeActive_)
            return;

        persistWallpaperModeOnExit_ = true;

        if (mainWindow != nullptr)
        {
            if (auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle()))
            {
                if (::IsWindow (hwnd))
                    ::ShowWindow (hwnd, SW_HIDE);
            }
        }

        if (cachedEditor != nullptr)
            cachedEditor->setMainOpenGlAttachedForParentSwitch (false);

        wallpaperModeActive_ = false;
        wallpaperSysCaptureLoaded_ = false;
        syncDesktopWallpaperContextMenu (false);
        if (cachedEditor != nullptr)
            cachedEditor->restoreFloatingModulesFromWallpaperHost (wallpaperHost_, /*restoreSavedWindowRect=*/false);
        wallpaperHost_.detach (/*restoreSavedWindowRect=*/false, /*refreshStaticWallpaper=*/true);
        if (mainWindow != nullptr)
            y2k::ui::popup_guard::unbindWallpaperEmbeddedWindow (*mainWindow);

        if (cachedEditor != nullptr)
        {
            cachedEditor->setWallpaperModeVisualState (false, false, {});
            if (preWallpaperBoundsValid_ && ! preWallpaperPseudoFs_ && mainWindow != nullptr)
                mainWindow->setBounds (preWallpaperMainWindowBounds_);
            if (preWallpaperChromeVisible_ && ! cachedEditor->isChromeVisible())
                cachedEditor->setChromeVisible (true);
        }
    }

    void refreshSystemWallpaperCapture (bool forceReload)
    {
        if (cachedEditor == nullptr || ! wallpaperHost_.isAttached())
            return;

        const auto monH  = wallpaperHost_.targetMonitorHandle();
        const auto monPx = wallpaperHost_.targetMonitorRectPx();
        if (monPx.isEmpty())
            return;

        if (! forceReload && wallpaperSysCaptureLoaded_
            && lastWallpaperCaptureMonitor_ == monH
            && lastWallpaperCaptureMonPx_   == monPx)
        {
            if (lastWallpaperCapturePath_.isNotEmpty())
            {
                const juce::File f (lastWallpaperCapturePath_);
                if (f.existsAsFile() && f.getLastModificationTime().toMilliseconds() == lastWallpaperCaptureMtimeMs_)
                    return;
            }
        }

        const auto cap = y2k::standalone::captureWindowsDesktopWallpaperForMonitor (monH, monPx);
        lastWallpaperCaptureMonitor_ = monH;
        lastWallpaperCaptureMonPx_   = monPx;
        lastWallpaperCapturePath_    = cap.sourcePath;
        lastWallpaperCaptureMtimeMs_ = cap.fileModTimeMs;
        wallpaperSysCaptureLoaded_   = true;
        cachedEditor->setWallpaperSystemCapture (cap, monPx);
    }

    void pollWallpaperHealthTick()
    {
        if (! wallpaperModeActive_ || wallpaperTransitionBusy_ || shuttingDown_ || bootAborted
            || mainWindow == nullptr || cachedEditor == nullptr)
            return;

        y2k::standalone::WallpaperRectPx updatedMonPx {};
        const auto status = wallpaperHost_.checkAndHeal (&updatedMonPx);

        if (status == y2k::standalone::WindowsWallpaperHost::HealStatus::hwndDestroyed)
        {
            // Explorer 崩溃退出时连带销毁了子级 HWND：重建顶层 peer 并在新 Progman 就绪后无缝重挂壁纸层
            if (::FindWindowW (L"Progman", nullptr) == nullptr)
                return;

            cachedEditor->restoreFloatingModulesFromWallpaperHost (wallpaperHost_, /*restoreSavedWindowRect=*/false);
            cachedEditor->setMainOpenGlAttachedForParentSwitch (false);
            y2k::ui::popup_guard::unbindWallpaperEmbeddedWindow (*mainWindow);
            mainWindow->removeFromDesktop();
            mainWindow->addToDesktop (mainWindow->getDesktopWindowStyleFlags());
            if (auto* peer = mainWindow->getPeer())
                peer->setCurrentRenderingEngine (0);
            mainWindow->setVisible (true);
            if (auto* newHwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle()))
            {
                y2k::standalone::WallpaperRectPx reattachedMonPx {};
                if (wallpaperHost_.attach (newHwnd, &reattachedMonPx))
                {
                    syncEditorLogicalSizeToAttachedWallpaper (newHwnd, reattachedMonPx);
                    refreshSystemWallpaperCapture (/*forceReload=*/true);
                }
            }
            cachedEditor->setMainOpenGlAttachedForParentSwitch (true);
            cachedEditor->embedFloatingModulesIntoWallpaperHost (wallpaperHost_);
            wallpaperHost_.enforceVisibilityAndZOrder();
            return;
        }

        if (! updatedMonPx.isEmpty())
        {
            if (auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle()))
                syncEditorLogicalSizeToAttachedWallpaper (hwnd, updatedMonPx);
            refreshSystemWallpaperCapture (/*forceReload=*/true);
            cachedEditor->embedFloatingModulesIntoWallpaperHost (wallpaperHost_);
            cachedEditor->repaint();
            cachedEditor->RequestGlFrame();
            return;
        }

        cachedEditor->embedFloatingModulesIntoWallpaperHost (wallpaperHost_);
        if (powerThrottleController_.currentMode() == y2k::standalone::PowerThrottleMode::frozen)
        {
            // 全屏遮挡/锁屏冻结期间暂停跨进程 Explorer COM IDesktopWallpaper 轮询；置满计数确保唤醒首拍立刻复核
            wallpaperCaptureWatchTicks_ = 3;
            return;
        }
        if (PinkXP::isWallpaperOriginalBackdrop() && (++wallpaperCaptureWatchTicks_ >= 3))
        {
            wallpaperCaptureWatchTicks_ = 0;
            // 先走零解码元数据探测（COM IDesktopWallpaper / 文件时间戳），仅当壁纸路径或修改时间真变时才解码 4K 位图！
            const auto meta = y2k::standalone::probeWindowsDesktopWallpaperMetadataForMonitor (
                wallpaperHost_.targetMonitorHandle(), wallpaperHost_.targetMonitorRectPx());
            if (! wallpaperSysCaptureLoaded_
                || meta.sourcePath != lastWallpaperCapturePath_
                || meta.fileModTimeMs != lastWallpaperCaptureMtimeMs_)
            {
                const auto fullCap = y2k::standalone::captureWindowsDesktopWallpaperForMonitor (
                    wallpaperHost_.targetMonitorHandle(), wallpaperHost_.targetMonitorRectPx());
                lastWallpaperCapturePath_    = fullCap.sourcePath;
                lastWallpaperCaptureMtimeMs_ = fullCap.fileModTimeMs;
                wallpaperSysCaptureLoaded_   = true;
                cachedEditor->setWallpaperSystemCapture (fullCap, wallpaperHost_.targetMonitorRectPx());
            }
        }
    }
   #endif

    void handleCtrlPToggleClickThrough (bool fromGlobalHotkey)
    {
        if (shuttingDown_)
            return;
        if (cachedEditor != nullptr && cachedEditor->isMilkdropExportBusy())
            return;

        const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
        if (lastCtrlPToggleMs_ != 0 && (nowMs - lastCtrlPToggleMs_) < 120u)
            return;
        lastCtrlPToggleMs_ = nowMs;

        if (PinkXP::isClickThroughBackdrop())
        {
            // Ctrl+P 降级切回非绿幕模式，并主动置前获焦，确保再次按 Ctrl+P 可立刻切回透明穿底
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            auto alive = aliveFlag_;
            juce::MessageManager::callAsync ([this, alive]()
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_ || hiddenInTray_)
                    return;
                bringMainWindowToForeground();
                if (mainWindow != nullptr)
                    mainWindow->grabKeyboardFocus();
            });
            return;
        }

        juce::ignoreUnused (fromGlobalHotkey);
        // 再次按 Ctrl+P 快速切回透明穿底（本会话已展示过提示弹窗则静默免打扰）
        if (clickThroughDialogShownThisSession_)
            suppressNextClickThroughDialog_ = true;
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparentClickThrough);
    }

    void handleClickThroughLifecycleTransition()
    {
        const bool wantClickThrough = PinkXP::isClickThroughBackdrop();
        if (wantClickThrough == clickThroughLifecycleActive_)
            return;

        clickThroughLifecycleActive_ = wantClickThrough;

        refreshTrayTooltip();

        if (wantClickThrough)
        {
            const bool suppressDialog = suppressNextClickThroughDialog_;
            suppressNextClickThroughDialog_ = false;

            // 1) 进入透明穿底模式自动开启窗口置顶（防止点击下方程序后立刻被盖住）
            if (cachedEditor != nullptr)
            {
                alwaysOnTopBeforeClickThrough_ = cachedEditor->isAlwaysOnTopActive();
                if (! alwaysOnTopBeforeClickThrough_)
                {
                    autoPinnedForClickThrough_ = true;
                    cachedEditor->setAlwaysOnTopActive (true);
                }
                else
                {
                    autoPinnedForClickThrough_ = false;
                }
            }

            // 2) 仅在穿底激活期间注册系统级全局 Ctrl+P，按下后立刻降级切回非绿幕模式
            auto alive = aliveFlag_;
            clickThroughHotkey_.registerHotkey ([this, alive]()
            {
                if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                    return;
                recordDailyUserInteraction();
                if (PinkXP::isClickThroughBackdrop())
                    handleCtrlPToggleClickThrough (true);
            });

            // 3) 异步弹出独立不穿透提示对话框，告知用户按 Ctrl+P 或右键系统托盘图标可切回
            //    若超过 7 天未打开软件（clickThroughHintDue_），即使之前勾选了「不再提示」也会再次弹出。
            if ((! clickThroughDialogMuted_ || clickThroughHintDue_) && ! suppressDialog)
            {
                clickThroughDialogShownThisSession_ = true;
                if (clickThroughHintDue_)
                {
                    clickThroughHintDue_ = false;
                    auto& s = getUserSettings();
                    s.setValue ("ui.clickThroughHintDue", false);
                    s.saveIfNeeded();
                }
                juce::MessageManager::callAsync ([this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire)
                        || shuttingDown_
                        || ! PinkXP::isClickThroughBackdrop())
                        return;
                    showClickThroughNoticeDialog();
                });
            }
        }
        else
        {
            suppressNextClickThroughDialog_ = false;

            // 退出透明穿底：释放全局 Ctrl+P、关闭提示窗、按需还原进入前的置顶态
            clickThroughHotkey_.unregisterHotkey();
            clickThroughDialog_.reset();

            if (autoPinnedForClickThrough_)
            {
                autoPinnedForClickThrough_ = false;
                if (cachedEditor != nullptr)
                    cachedEditor->setAlwaysOnTopActive (alwaysOnTopBeforeClickThrough_);
            }
        }
    }

    void showClickThroughNoticeDialog()
    {
        if (clickThroughDialog_ != nullptr)
        {
            clickThroughDialog_->toFront (true);
            return;
        }

        const auto anchor = (mainWindow != nullptr) ? mainWindow->getScreenBounds() : juce::Rectangle<int>();
        auto alive = aliveFlag_;
        clickThroughDialog_ = std::make_unique<ClickThroughNoticeDialog> (
            anchor,
            [this, alive] (bool dontShowAgain)
            {
                if (! alive->load (std::memory_order_acquire))
                    return;

                if (dontShowAgain != clickThroughDialogMuted_ || clickThroughHintDue_)
                {
                    clickThroughDialogMuted_ = dontShowAgain;
                    clickThroughHintDue_     = false;
                    auto& s = getUserSettings();
                    s.setValue ("ui.clickThroughHintMuted", clickThroughDialogMuted_);
                    s.setValue ("ui.clickThroughHintDue",   false);
                    s.saveIfNeeded();
                }

                // 异步销毁，避免在按钮 onClick / keyPressed 栈内自毁 DialogWindow
                juce::MessageManager::callAsync ([this, alive]()
                {
                    if (alive->load (std::memory_order_acquire))
                        clickThroughDialog_.reset();
                });
            },
            [this, alive]()
            {
                if (alive->load (std::memory_order_acquire))
                    handleCtrlPToggleClickThrough (false);
            },
            clickThroughDialogMuted_, PinkXP::BackdropMode::transparentClickThrough, nullptr,
            cachedEditor != nullptr && cachedEditor->isPureMeterLocked());
    }

    void toggleMinimizeToTrayPreference()
    {
        if (shuttingDown_)
            return;

        minimizeToTray_ = ! minimizeToTray_;
        auto& s = getUserSettings();
        s.setValue ("ui.minimizeToTray", minimizeToTray_);
        s.saveIfNeeded();
    }

    void setAutostartPreference (bool enabled)
    {
        if (shuttingDown_ || ! supportsLoginLaunch())
            return;

        const auto effectiveSteamMode = y2k::steam::backendLinked()
                                            ? steamAutostartMode_
                                            : y2k::standalone::SteamAutostartMode::resident;
        if (y2k::standalone::setLaunchAtLoginEnabled (enabled, effectiveSteamMode))
            autostartEnabled_ = enabled;
        else
            autostartEnabled_ = y2k::standalone::isLaunchAtLoginEnabled();

        // 显式记录用户意愿：手动关闭后持久化 ui.autostartUserOptOut=true，升级重装永不静默复开
        autostartUserOptOut_       = ! enabled;
        autostartInstallerApplied_ = true;

        auto& s = getUserSettings();
        s.setValue ("ui.autostartEnabled", autostartEnabled_);
        s.setValue (y2k::standalone::kKeyAutostartUserOptOut,       autostartUserOptOut_);
        s.setValue (y2k::standalone::kKeyAutostartInstallerApplied, autostartInstallerApplied_);
        s.saveIfNeeded();
    }

    void setAutostartLaunchModePreference (y2k::standalone::AutostartLaunchMode mode)
    {
        if (shuttingDown_)
            return;
        autostartLaunchMode_ = mode;
        auto& s = getUserSettings();
        s.setValue (y2k::standalone::kKeyAutostartLaunchMode,
                    y2k::standalone::autostartLaunchModeToString (autostartLaunchMode_));
        s.saveIfNeeded();
    }

    void setSteamAutostartModePreference (y2k::standalone::SteamAutostartMode mode)
    {
        if (shuttingDown_)
            return;
        // Commit only after the active login entry accepts the new arguments.
        // If the OS denies the write both the tray and the panel retain the old mode.
        if (autostartEnabled_ && supportsLoginLaunch())
        {
            const auto effectiveMode = y2k::steam::backendLinked()
                                           ? mode
                                           : y2k::standalone::SteamAutostartMode::resident;
            if (! y2k::standalone::setLaunchAtLoginEnabled (true, effectiveMode))
                return;
        }
        steamAutostartMode_ = mode;
        auto& s = getUserSettings();
        s.setValue (y2k::standalone::kKeySteamAutostartMode,
                    y2k::standalone::steamAutostartModeToString (steamAutostartMode_));
        s.saveIfNeeded();
    }

    void toggleAutoPowerSavePreference()
    {
        if (shuttingDown_)
            return;
        autoPowerSave_ = ! autoPowerSave_;
        auto& s = getUserSettings();
        s.setValue ("ui.autoPowerSave", autoPowerSave_);
        s.saveIfNeeded();

        if (! autoPowerSave_)
        {
            resetPowerThrottleToNormalNow (/*markActiveInput=*/true);
            refreshTrayTooltip();
        }
    }

    void toggleAutostartPreference()
    {
        setAutostartPreference (! autostartEnabled_);
    }

    void evaluateSteamReviewBannerEligibility()
    {
        if (shuttingDown_ || bootAborted || cachedEditor == nullptr)
            return;

        y2k::review::ReviewPromptEligibility elig;
        elig.steamBackendLinked    = y2k::steam::backendLinked();
        elig.isPluginHost          = false;
        elig.reviewPromptShown     = steamReviewPromptShown_;
        elig.runtimeSeconds        = y2k::ach::getCumulativeRuntimeSeconds();
        elig.distinctActiveDays    = steamDistinctActiveDays_;
        elig.editorHeight          = cachedEditor->getHeight();
        elig.sessionVisibleSeconds = reviewSessionVisibleSeconds_;
        elig.onboardingActive      = cachedEditor->isOnboardingActive();
        elig.isFullscreen          = cachedEditor->isPseudoFullScreen()
                                  || (mainWindow != nullptr && mainWindow->isFullScreen());
        elig.isClickThrough        = PinkXP::isClickThroughBackdrop();
        elig.isHiddenInTray        = hiddenInTray_;
        elig.isMinimised           = (mainWindow != nullptr && mainWindow->isMinimised());
        elig.isChromeHidden        = ! cachedEditor->isChromeVisible();

        if (y2k::review::shouldShowReviewBanner (elig))
        {
            if (! cachedEditor->isSteamReviewBannerVisible())
                cachedEditor->showSteamReviewBanner();
        }
        else if (cachedEditor->isSteamReviewBannerVisible())
        {
            // 临时避让敏感状态（全屏/穿底/引导/隐藏边框等），不置 reviewPromptShown
            cachedEditor->hideSteamReviewBanner();
        }
    }

    void handleSteamReviewBannerAction (bool clickedReview)
    {
        if (shuttingDown_)
            return;

        steamReviewPromptShown_ = true;
        auto& s = getUserSettings();
        s.setValue (y2k::review::kKeyReviewPromptShown, true);
        s.saveIfNeeded();

        if (clickedReview && y2k::steam::backendLinked())
            y2k::review::openSteamReviewUrl (y2k::review::kSteamReviewPageUrl);
    }

    void setCloseButtonActionPreference (Y2KTrayController::CloseButtonAction action)
    {
        if (shuttingDown_)
            return;

       #if JUCE_MAC
        // macOS：[×] 固定为直接关闭，不提供关闭行为偏好
        juce::ignoreUnused (action);
       #else
        switch (action)
        {
            case Y2KTrayController::CloseButtonAction::ask:
                closePromptMuted_ = false;
                break;

            case Y2KTrayController::CloseButtonAction::minimizeToTray:
                closePromptMuted_ = true;
                closeToTray_      = true;
                break;

            case Y2KTrayController::CloseButtonAction::quit:
                closePromptMuted_ = true;
                closeToTray_      = false;
                break;
        }

        auto& s = getUserSettings();
        s.setValue ("ui.closePromptMuted", closePromptMuted_);
        s.setValue (kCloseToTrayKey,       closeToTray_);
        s.saveIfNeeded();
       #endif
    }

    void setCloseWithPetPrefPreference (y2k::standalone::CloseWithPetPref pref)
    {
        if (shuttingDown_)
            return;

        closeWithPetPref_ = pref;
        auto& s = getUserSettings();
        s.setValue ("ui.closeWithPetAction",
                    y2k::standalone::closeWithPetPrefToString (closeWithPetPref_));
        s.saveIfNeeded();
    }

    void handleWindowCloseRequested()
    {
        if (shuttingDown_)
            return;

       #if defined(Y2K_PETJAM_INTEGRATED)
        // A loaded player or floating pet would normally keep the process alive.
        requestRealQuit();
       #else
        y2k::standalone::MainWindowClosePolicyInput policyIn;
       #if JUCE_MAC
        policyIn.isMacOs = true;
       #else
        policyIn.isMacOs = false;
       #endif
        policyIn.winampActive     = isWinampModuleLoaded();
        policyIn.virtuPetActive   = isVirtuPetActive() && ! isVirtuPetHiddenInTray();
        policyIn.closePromptMuted = closePromptMuted_;
        policyIn.closeToTray      = closeToTray_;
        policyIn.closeWithPetPref = closeWithPetPref_;

        switch (y2k::standalone::decideMainWindowCloseAction (policyIn))
        {
            case y2k::standalone::MainWindowCloseDecision::hideToTrayKeepWinamp:
                // 若仅因 Winamp 保活（无桌宠），保留待续关闭意图：待 Winamp 关闭时补弹确认或按偏好退出；
                // 若是用户主动选择了「仅隐藏主窗、保留桌面宠物」，直接隐藏主窗并保留桌宠。
                if (policyIn.winampActive && ! policyIn.virtuPetActive)
                    pendingClosePromptAfterFloatingExit_ = true;
                hideMainWindowToTray (true);
                return;

            case y2k::standalone::MainWindowCloseDecision::askUserWithVirtuPet:
                showCloseActionDialog (false, CloseActionDialog::Mode::withVirtuPet);
                return;

            case y2k::standalone::MainWindowCloseDecision::hideMainAndPetToTray:
                if (cachedEditor != nullptr)
                    cachedEditor->hideVirtuPetToTray();
                virtuPetHiddenTogetherWithMain_ = true;
                hideMainWindowToTray (false);
                return;

            case y2k::standalone::MainWindowCloseDecision::askUser:
                showCloseActionDialog (false, CloseActionDialog::Mode::standard);
                return;

            case y2k::standalone::MainWindowCloseDecision::hideToTray:
                hideMainWindowToTray (false);
                return;

            case y2k::standalone::MainWindowCloseDecision::quitApplication:
                requestRealQuit();
                return;
        }
       #endif
    }

    void showCloseActionDialog (bool restoreMainOnCancel = false,
                                CloseActionDialog::Mode mode = CloseActionDialog::Mode::standard)
    {
        if (closeActionDialog_ != nullptr)
        {
            closeActionDialog_->toFront (true);
            return;
        }

        juce::Rectangle<int> anchor;
        if (hiddenInTray_)
        {
            const auto mousePos = juce::Desktop::getInstance()
                                      .getMainMouseSource()
                                      .getScreenPosition()
                                      .roundToInt();
            anchor = { mousePos.x, mousePos.y, 1, 1 };
        }
        else if (mainWindow != nullptr)
        {
            anchor = mainWindow->getScreenBounds();
        }
        auto alive = aliveFlag_;
        closeActionDialog_ = std::make_unique<CloseActionDialog> (
            anchor,
            [this, alive, restoreMainOnCancel, mode] (CloseActionDialog::Choice choice, bool rememberChoice)
            {
                if (! alive->load (std::memory_order_acquire))
                    return;

                // 异步销毁弹窗再执行后续动作，避免在按钮 onClick / keyPressed 栈内自毁 DialogWindow
                juce::MessageManager::callAsync ([this, alive, choice, rememberChoice, restoreMainOnCancel, mode]()
                {
                    if (! alive->load (std::memory_order_acquire))
                        return;

                    closeActionDialog_.reset();

                    if (shuttingDown_)
                        return;

                    if (choice == CloseActionDialog::Choice::cancel)
                    {
                        if (restoreMainOnCancel && hiddenInTray_)
                            restoreMainWindowFromTray();
                        return;
                    }

                    if (mode == CloseActionDialog::Mode::withVirtuPet)
                    {
                        if (rememberChoice)
                        {
                            const auto pref = (choice == CloseActionDialog::Choice::minimizeToTray)
                                                  ? y2k::standalone::CloseWithPetPref::keepPet
                                              : (choice == CloseActionDialog::Choice::hideBothToTray)
                                                  ? y2k::standalone::CloseWithPetPref::stashBothToTray
                                                  : y2k::standalone::CloseWithPetPref::quitAll;
                            setCloseWithPetPrefPreference (pref);
                        }

                        if (choice == CloseActionDialog::Choice::minimizeToTray)
                        {
                            if (! hiddenInTray_)
                                hideMainWindowToTray (true);
                        }
                        else if (choice == CloseActionDialog::Choice::hideBothToTray)
                        {
                            if (cachedEditor != nullptr)
                                cachedEditor->hideVirtuPetToTray();
                            virtuPetHiddenTogetherWithMain_ = true;
                            if (! hiddenInTray_)
                                hideMainWindowToTray (false);
                        }
                        else
                        {
                            requestRealQuit();
                        }
                        return;
                    }

                    const bool hideToTray = (choice == CloseActionDialog::Choice::minimizeToTray);
                    if (rememberChoice)
                    {
                        closeToTray_      = hideToTray;
                        closePromptMuted_ = true;
                        auto& s = getUserSettings();
                        s.setValue (kCloseToTrayKey,       closeToTray_);
                        s.setValue ("ui.closePromptMuted", true);
                        s.saveIfNeeded();
                    }

                    if (hideToTray)
                    {
                        if (! hiddenInTray_)
                            hideMainWindowToTray();
                        else if (cachedEditor != nullptr && ! isWinampModuleLoaded()
                                 && ! isVirtuPetVisibleOnDesktop() && ! hasVisibleFloatingWindows())
                        {
                            cachedEditor->setMainWindowTrayState (true, true);
                            if (y2k::standalone::shouldSuspendAudioInTray (false, false, isAudioRecorderTaking()))
                                suspendAudioCaptureForTray();
                            refreshTrayTooltip();
                        }
                    }
                    else
                    {
                        requestRealQuit();
                    }
                });
            },
            mode,
            isWinampModuleLoaded());
    }

    void handleFloatingWindowsChanged (int floatingCount)
    {
        if (shuttingDown_)
            return;

        syncSteamExitWindowCloseGuard();
        refreshTrayTooltip();

        if (! hiddenInTray_ || cachedEditor == nullptr)
            return;

        const bool companionAlive = isWinampModuleLoaded() || isVirtuPetVisibleOnDesktop();
        const bool hasFloating    = (floatingCount > 0);

        // 主窗口已在托盘中，用户关闭/停靠/收起了最后一个可见脱离浮窗（含 Winamp / 桌宠）→ 立刻切入全待机（0% CPU / 0% GPU），
        // 同时保持系统托盘图标存活；若此前是因为关闭主窗口而被 Winamp 保活，则补执行对称关闭确认/退出策略。
        if (! hasFloating && ! companionAlive)
        {
            cachedEditor->setMainWindowTrayState (true, true);
            if (y2k::standalone::shouldSuspendAudioInTray (false, false, isAudioRecorderTaking()))
                suspendAudioCaptureForTray();

            const bool hadPendingClose = pendingClosePromptAfterFloatingExit_;
            pendingClosePromptAfterFloatingExit_ = false;

           #if JUCE_MAC
            constexpr bool kIsMac = true;
           #else
            constexpr bool kIsMac = false;
           #endif
            const auto pref   = y2k::standalone::resolveCloseActionPref (kIsMac, closePromptMuted_, closeToTray_);
            const auto action = y2k::standalone::decideLastFloatingClosedWhileMainHidden (pref, hadPendingClose);

            if (action == y2k::standalone::LastFloatingClosedAction::quitImmediately)
            {
                auto alive = aliveFlag_;
                juce::MessageManager::callAsync ([this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                        return;
                    if (! hiddenInTray_ || isWinampModuleLoaded() || isVirtuPetVisibleOnDesktop()
                        || hasVisibleFloatingWindows())
                        return;
                    requestRealQuit();
                });
            }
            else if (action == y2k::standalone::LastFloatingClosedAction::promptCloseOrTray)
            {
                auto alive = aliveFlag_;
                juce::MessageManager::callAsync ([this, alive]()
                {
                    if (! alive->load (std::memory_order_acquire) || shuttingDown_)
                        return;
                    if (! hiddenInTray_ || isWinampModuleLoaded() || isVirtuPetVisibleOnDesktop()
                        || hasVisibleFloatingWindows())
                        return;
                    showCloseActionDialog (/*restoreMainOnCancel=*/true);
                });
            }
        }
        else if (audioSuspendedForTray_ || cachedEditor->isTrayFullStandbyActive())
        {
            // 防御性兜底：若隐藏态下新增了浮窗（如托盘启动 Winamp），立即恢复采集与帧泵
            if (audioSuspendedForTray_)
                resumeAudioCaptureFromTray();
            if (cachedEditor->isTrayFullStandbyActive())
                cachedEditor->setMainWindowTrayState (true, false);
        }
    }

    void requestRealQuit()
    {
        if (bootAborted)
        {
            quit();
            return;
        }

        // 用户点 × 或托盘 "Quit Y2Kmeter" 时的体验优化：立刻持久化、销毁托盘图标并隐藏主窗，
        // 把 WASAPI closeAudioDevice() / 线程 join 等耗时留给 shutdown() 后台完成。
        //
        // 1) 一次性把所有持久化项写入 settings（带幂等守卫）——
        //    必须在 setVisible(false) 之前；若主窗已在托盘隐藏态，saveMainWindowBounds()
        //    会自动使用 preTrayMainWindowBounds_，保证坐标/全屏/Hide-Chrome 绝不丢失。
       #if JUCE_WINDOWS
        teardownWallpaperForApplicationExit();
       #endif
        persistAllSettings();

       #if JUCE_MAC
        if (trayHideFsCancel_ != nullptr)
        {
            trayHideFsCancel_->store (true, std::memory_order_release);
            trayHideFsCancel_.reset();
        }
        cancelBackdropFullScreenTransition();
        cancelPendingMinimiseFromFullScreen();
        pendingHideAfterFullScreenExit_ = false;
        pendingHideKeptAliveForWinamp_  = false;
       #endif

        // 2) 立刻注销全局热键、关闭穿底提示窗与关闭确认框、销毁托盘图标，避免慢速清理期间出现幽灵残留
        pendingClosePromptAfterFloatingExit_ = false;
        clickThroughHotkey_.unregisterHotkey();
        clickThroughDialog_.reset();
        closeActionDialog_.reset();
       #if JUCE_WINDOWS
        wallpaperConsole_.reset();
       #endif
        y2k::ui::PinkXPAlertDialog::closeAll();
        y2k::ui::UpdateDialog::CloseAll();
        systemBackdropMenuGuard_.uninstall();
        steamExitWindowCloseGuard_.uninstallAll();
        jumpListWorker_.shutdown();
        trayController_.reset();

        // 2.5) 若退出时仍处于 Stick 模式，先释放系统 AppBar 工作区并同步还原桌面图标位置
        //      （此时 persistAllSettings 已把 stickActive=true 安全落盘，下次启动仍按用户习惯恢复 Stick）。
        if (cachedEditor != nullptr)
            cachedEditor->releaseStickAppBarForApplicationExit (false);

        // 3) 立刻隐藏主窗口 / 移出 alwaysOnTop，感官 0 延迟
        if (mainWindow != nullptr)
        {
            mainWindow->setAlwaysOnTop (false);
            mainWindow->setVisible (false);
        }

        // 4) 走标准退出流程（有模态窗口先关模态，100ms 后重试一次）
        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            juce::Timer::callAfterDelay (100, []()
            {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            });
        }
        else
        {
            quit();
           #if JUCE_WINDOWS
            if (! y2k::standalone::isWindowsJuceMessageWindowAlive())
                ::PostQuitMessage (0);
           #endif
        }
    }

    // ----------------------------------------------------
    // 运行时同步顶层窗口的 OS 逐像素透明状态：
    //   · Windows：普通/绿幕走不透明 HWND + 硬件 OpenGL（60-120 FPS）；
    //     进入透明 / 透明穿底时摘除 OpenGL 并切换为原生 WS_EX_LAYERED + Software UpdateLayeredWindow，
    //     彻底免疫 NVIDIA「优先在 DXGI 交换链上分层」/ AMD / Intel / 双显卡笔记本 WGL+DWM 黑底问题；
    //     透明 ↔ 透明穿底之间零重建原地切换 WS_EX_TRANSPARENT。
    //   · macOS  ：通过 NSWindow non-opaque + transparentBlack 配合 CoreAnimation 透明。
    // ----------------------------------------------------
    void syncBackdropWindowMode (bool duringFullScreenTransition = false,
                                 bool forceReapply = false)
    {
        if (shuttingDown_ || syncingBackdropPeer_ || mainWindow == nullptr || ! mainWindow->isShowing())
            return;
       #if JUCE_MAC
        if (backdropFsCancel_ != nullptr && ! duringFullScreenTransition)
            return;
       #else
        juce::ignoreUnused (duringFullScreenTransition);
       #endif

        const bool wantTransparent  = PinkXP::isTransparentBackdrop();
        const bool wantClickThrough = PinkXP::isClickThroughBackdrop();

       #if JUCE_WINDOWS
        if (! forceReapply
            && wantTransparent == lastAppliedTransparentBackdrop_
            && (wantTransparent && wantClickThrough) == lastAppliedClickThrough_)
            return;

        struct ReentrancyGuard
        {
            bool& flag;
            ~ReentrancyGuard() { flag = false; }
        };
        syncingBackdropPeer_ = true;
        ReentrancyGuard guard { syncingBackdropPeer_ };
        juce::ignoreUnused (guard);

        // Windows 始终保持 OpenGLContext 挂载与 setOpaque(true)（零 HWND 重建、零 CPU UpdateLayeredWindow）：
        //   透明 / 透明穿底通过 DirectComposition (DXGI_ALPHA_MODE_PREMULTIPLIED) + WGL_NV_DX_interop
        //   维持 60-240 FPS 满帧率硬件加速并彻底免疫各显卡驱动黑底。
        mainWindow->setColour (juce::ResizableWindow::backgroundColourId,
                               wantTransparent ? juce::Colours::transparentBlack
                                               : juce::Colours::black);
        if (! mainWindow->isOpaque())
            mainWindow->setOpaque (true);

        if (cachedEditor != nullptr)
            cachedEditor->setTransparentGlComposition (wantTransparent);

        auto* hwnd = reinterpret_cast<HWND> (mainWindow->getWindowHandle());
        if (wantTransparent && juce::SystemStats::getEnvironmentVariable ("Y2KM_SIMULATE_SCREEN", {}).isEmpty())
            y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd);

        if (cachedEditor != nullptr && PinkXP::getBackdropMode() != PinkXP::BackdropMode::transparent)
            cachedEditor->resetTransparentGapPassThrough();

        const bool effectiveClickThrough = wantTransparent && wantClickThrough;
        const bool needStripStaleLayered = (! effectiveClickThrough
                                            && y2k::winutil::hasWindowsLayeredOrTransparentExStyle (hwnd));
        if (forceReapply || effectiveClickThrough != lastAppliedClickThrough_ || needStripStaleLayered)
            y2k::winutil::applyWindowsClickThrough (hwnd, effectiveClickThrough, wantTransparent);
        else
            y2k::winutil::applyWindowsDwmTransparency (hwnd, wantTransparent);

        lastAppliedTransparentBackdrop_ = wantTransparent;
        lastAppliedClickThrough_        = effectiveClickThrough;
        mainWindow->repaint();
        if (cachedEditor != nullptr)
        {
            cachedEditor->repaint();
            cachedEditor->RequestGlFrame();
        }
       #else
        juce::ignoreUnused (forceReapply);
        auto* curPeer = mainWindow->getPeer();
        const bool peerIsSemi = (curPeer != nullptr)
                             && ((curPeer->getStyleFlags() & juce::ComponentPeer::windowIsSemiTransparent) != 0);

        // 仅在透明 <-> 透明穿底之间切换时无需销毁重建 NSWindow，直接瞬时翻转 ignoresMouseEvents
        if (wantTransparent == lastAppliedTransparentBackdrop_ && peerIsSemi == wantTransparent)
        {
            if (wantClickThrough != lastAppliedClickThrough_)
            {
                y2k::winutil::applyNativeClickThrough (mainWindow->getWindowHandle(),
                                                       wantClickThrough, wantTransparent);
                y2k::winutil::applyNativeWindowOpacity (mainWindow->getWindowHandle(),
                                                        wantTransparent, PinkXP::getTransparentOpacity());
                lastAppliedClickThrough_ = wantClickThrough;
            }
            return;
        }

       #if JUCE_MAC
        // macOS 原生全屏期间严禁对处于 NSWindowStyleMaskFullScreen 的 NSWindow 调用 removeFromDesktop()，
        // 否则会残留黑屏空 Space。先退出原生全屏并等待动画结束后再重建 peer。
        //   透明 / 透明穿底保护：原生全屏是独立 Space，背后没有其他程序可透出（显示为纯黑），
        //   因此进入透明背景时不再重进原生全屏，而是临时切换为伪全屏（让开菜单栏与 Dock）；
        //   离开透明背景后由下方逻辑自动还原原生全屏。
        if (peerIsSemi != wantTransparent
            && (mainWindow->isFullScreen() || isMainWindowInFullScreenTransition()))
        {
            transitionMainWindowFullScreenForBackdrop (true);
            return;
        }
       #endif

        struct ReentrancyGuard
        {
            bool& flag;
            ~ReentrancyGuard() { flag = false; }
        };
        syncingBackdropPeer_ = true;
        ReentrancyGuard guard { syncingBackdropPeer_ };
        juce::ignoreUnused (guard);

        const auto savedBounds = mainWindow->getBounds();
        const bool savedOnTop  = (cachedEditor != nullptr)
                                     ? cachedEditor->isAlwaysOnTopActive()
                                     : mainWindow->isAlwaysOnTop();

        if (wantTransparent)
        {
            if (cachedEditor != nullptr)
                cachedEditor->setOpenGlEnabledForBackdrop (false);

            mainWindow->setOpaque (false);
            mainWindow->setBackgroundColour (juce::Colours::transparentBlack);
            if (cachedEditor != nullptr)
                cachedEditor->setOpaque (false);

            if (! peerIsSemi)
            {
                mainWindow->removeFromDesktop();
                mainWindow->addToDesktop (mainWindow->getDesktopWindowStyleFlags());
                mainWindow->setBounds (savedBounds);
                mainWindow->setVisible (true);
                if (cachedEditor != nullptr)
                    cachedEditor->setAlwaysOnTopActive (savedOnTop);
                else
                    mainWindow->setAlwaysOnTop (savedOnTop);
            }
        }
        else
        {
            mainWindow->setOpaque (true);
            mainWindow->setBackgroundColour (juce::Colours::black);
            if (cachedEditor != nullptr)
                cachedEditor->setOpaque (true);

            if (peerIsSemi)
            {
                mainWindow->removeFromDesktop();
                mainWindow->addToDesktop (mainWindow->getDesktopWindowStyleFlags());
                mainWindow->setBounds (savedBounds);
                mainWindow->setVisible (true);
                if (cachedEditor != nullptr)
                    cachedEditor->setAlwaysOnTopActive (savedOnTop);
                else
                    mainWindow->setAlwaysOnTop (savedOnTop);
            }

            if (cachedEditor != nullptr)
                cachedEditor->setOpenGlEnabledForBackdrop (true);
        }

        y2k::winutil::applyNativeClickThrough (mainWindow->getWindowHandle(),
                                               wantClickThrough, wantTransparent);
        y2k::winutil::applyNativeWindowOpacity (mainWindow->getWindowHandle(),
                                                wantTransparent, PinkXP::getTransparentOpacity());

        lastAppliedTransparentBackdrop_ = wantTransparent;
        lastAppliedClickThrough_        = wantClickThrough;
        mainWindow->repaint();
        if (cachedEditor != nullptr)
            cachedEditor->repaint();

       #if JUCE_MAC
        // 离开透明背景：若当前伪全屏是透明保护临时替换原生全屏得来的，退出伪全屏并还原原生全屏
        if (! wantTransparent && pseudoFsForBackdrop_ && backdropFsCancel_ == nullptr)
        {
            pseudoFsForBackdrop_ = false;
            if (cachedEditor != nullptr && cachedEditor->isPseudoFullScreen() && ! mainWindow->isFullScreen())
                transitionMainWindowFullScreenForBackdrop (false);
        }
       #endif
       #endif
    }

    // ----------------------------------------------------
    // 成员字段
    // ----------------------------------------------------
    juce::ApplicationProperties                     appProperties;
    std::unique_ptr<juce::StandalonePluginHolder>   pluginHolder;
    std::unique_ptr<Y2KMainWindow>                  mainWindow;
    // 独立持有 editor —— 与 DocumentWindow 解耦生命周期，
    // 以便在 delete 之前显式调用 processor->editorBeingDeleted()。
    std::unique_ptr<juce::AudioProcessorEditor>     pluginEditor;

   #ifdef Y2K_ENABLE_LOGGING
    // 运行时日志：Windows GUI 程序没有控制台，std::cerr / stderr 都不可见，
    //   因此把 juce::Logger 输出落盘到 exe 目录下的 Y2Kmeter_debug.log，
    //   便于排查 Milkdrop 等模块的运行时问题（见 initialise / shutdown）。
    //   仅在 Y2K_ENABLE_LOGGING（RelWithDebInfo）下编译。
    std::unique_ptr<juce::FileLogger>               runtimeFileLogger;
   #endif

    // 裸指针缓存 —— 指向 pluginEditor.get() 动态转型后的具体类型
    //   · 用于 ChangeListener 回调里刷新下拉框；不拥有生命周期
    Y2KmeterAudioProcessorEditor*                   cachedEditor = nullptr;

    juce::String                                    selectedAudioSourceId_ { "loopback:default" };
    bool                                            shownWaitingForTarget_ = false;
    // WASAPI 采集器 —— Windows 下统一承载 Output（整机回环）、定向程序回环与 Microphone（默认录音端点）
    std::unique_ptr<WasapiLoopbackCapture>          loopback;
    std::atomic<bool>                               loopbackActive { false };
    std::atomic<double>                             loopbackLastSampleRate { 0.0 };
   #if JUCE_WINDOWS
    std::uint64_t                                   audioSwitchGeneration_ = 0;
   #endif
   #if JUCE_WINDOWS || JUCE_MAC
    std::unique_ptr<juce::XmlElement>               preservedCloudAudioSetupXml_;
   #endif

    // 定向程序采集（Application Audio Capture，仅 Windows）。以下均只在消息线程访问。
    //   当前目标 exe 不单独存：以采集器为准，见 currentAppExe()。
    //   · appTargets               —— Source 下拉里的程序列表缓存（下拉弹出前刷新）
    //   · rememberedAppDisplayName —— 当前目标的显示名。程序没在运行、读不到版本信息时
    //     用它显示；随 settings 持久化（audio.appDisplayName）
    static constexpr const char* kAppSourcePrefix = "app:";
    static constexpr const char* kAppSubmenuName  = ModuleWorkspace::kAppSourceMenu; // Source 下拉里的子菜单名（翻译键）
    static constexpr const char* kAllAppsSubmenuName = "All Apps";         // 其下"没在出声的程序"二级子菜单名（翻译键）
    juce::Array<appaudio::AppAudioTarget>           appTargets;
    juce::String                                    rememberedAppExe;
    juce::String                                    rememberedAppDisplayName;

    // 指定输入 / 播放设备（仅 Windows）。以下均只在消息线程访问。
    //   · inputDevices / outputDevices —— 设备列表缓存（各自的菜单弹出前刷新）
    //   · rememberedDevice*            —— 当前指定设备的 ID 与名字。设备不在时用它显示；
    //     名字随 settings 持久化（audio.deviceDisplayName）
    static constexpr const char* kInputDevicePrefix  = "input:device:";
    static constexpr const char* kOutputDevicePrefix = "loopback:device:";
    juce::Array<WasapiLoopbackCapture::EndpointInfo> inputDevices;
    juce::Array<WasapiLoopbackCapture::EndpointInfo> outputDevices;
    juce::String                                    rememberedDeviceId;
    juce::String                                    rememberedDeviceName;

    // WASAPI 采集线程应用前置增益用的临时缓冲（与 macGainScratch 同思路）。
    //   只在采集线程内访问，预分配后避免逐块堆分配。
    juce::AudioBuffer<float>                        loopbackGainScratch;

   #if JUCE_MAC
    // macOS：基于 ScreenCaptureKit 的桌面音频采集（替代 WASAPI loopback）
    std::unique_ptr<MacDesktopAudioCapture>         macDesktopCapture;
    MacCaptureAccess                               macAccess;
    bool                                           macStreamFailed = false;

    // SCK 采集线程应用前置增益用的临时缓冲。
    //   只在 gain != 1.0 时使用；预分配后在采样率/块长变化时才扩容，
    //   避免在每个采集块里做堆分配。仅采集线程访问，无需加锁。
    juce::AudioBuffer<float>                        macGainScratch;
   #endif

    // 非 Windows 的 "Output" 语义通过虚拟回环输入设备实现。
    std::atomic<bool>                               virtualLoopbackInputActive { false };
    juce::String                                    lastVirtualLoopbackInputName;

    // 标记 pluginHolder 当前是否已从 deviceManager 的 audio callback 列表里摘除
    //   · Loopback 运行期间 = true（避免 AnalyserHub 被两路线程并发 push 引发 UAF）
    //   · 其他时间 = false
    bool                                            holderCallbackDetached = false;

    // 关闭流程可能有两个入口都会走到 save：systemRequestedQuit → shutdown。
    // persistAllSettings 必须恰好跑一次，否则第二次会在第一次 save 好的
    // 基础上再 sanitize 一遍 filterState，而 pluginHolder 可能已经被析构
    // → 没人把 filterState 写回，settings 里就只剩空值，下次启动回到默认布局。
    bool                                            alreadyPersisted = false;

    // initialise() 中途退出（Steam 要求通过客户端重启）时置位：
    //   此时窗口 / Editor / processor 都没建起来，shutdown() 不能再做状态快照。
    bool                                            bootAborted = false;
    bool                                            cliMode_    = false;

    // 背景模式运行时透明 / 透明穿底 peer 同步状态
    int                                             backdropThemeSubToken_ = -1;
    int                                             wallpaperOptionsSubToken_ = -1;
    bool                                            lastAppliedTransparentBackdrop_ = false;
    bool                                            lastAppliedClickThrough_        = false;
    bool                                            clickThroughLifecycleActive_    = false;
    bool                                            autoPinnedForClickThrough_          = false;
    bool                                            alwaysOnTopBeforeClickThrough_      = true;
    static constexpr juce::int64                    kClickThroughReappearAfterMs        = 7LL * 24LL * 60LL * 60LL * 1000LL;
    bool                                            clickThroughDialogMuted_            = false;
    bool                                            clickThroughHintDue_                = false;
    bool                                            clickThroughDialogShownThisSession_ = false;
    bool                                            suppressNextClickThroughDialog_     = false;
    juce::int64                                     lastActiveTimestampMs_              = 0;
    juce::uint32                                    lastCtrlPToggleMs_                  = 0;
    bool                                            syncingBackdropPeer_ = false;
    bool                                            shuttingDown_ = false;
    GlobalClickThroughHotkey                        clickThroughHotkey_;
    std::unique_ptr<ClickThroughNoticeDialog>       clickThroughDialog_;
    std::unique_ptr<CloseActionDialog>              closeActionDialog_;

    // 单实例初始化完成标志：被单实例检查拦截退出的第二实例从未跑过 initialise()，
    // shutdown() 据此跳过 persistAllSettings()，防止清空存档或访问空指针。
    bool                                            initialised_ = false;

    // 系统托盘状态与智能音频待机缓存
    //   · Windows：[-] 最小化到任务栏，[×] 默认最小化到托盘（ui.closeToTray，默认 true）
    //   · macOS  ：[-] 最小化到 Dock，  [×] 默认直接退出（ui.macCloseToTray，默认 false），
    //              遵循 macOS 单窗口应用习惯；用户可在菜单栏图标菜单中改为 Close to Tray。
   #if JUCE_MAC
    static constexpr const char*                    kCloseToTrayKey     = "ui.macCloseToTray";
    static constexpr bool                           kCloseToTrayDefault = false;
   #else
    static constexpr const char*                    kCloseToTrayKey     = "ui.closeToTray";
    static constexpr bool                           kCloseToTrayDefault = true;
   #endif
    bool                                            hiddenInTray_     = false;
    bool                                            virtuPetHiddenTogetherWithMain_ = false;
    bool                                            pendingClosePromptAfterFloatingExit_ = false;
    bool                                            launchingWinampFromTray_ = false;
    bool                                            closingWinampFromTray_   = false;
    bool                                            minimizeToTray_   = false;
    bool                                            closeToTray_      = kCloseToTrayDefault;
    bool                                            closePromptMuted_ = false;
    y2k::standalone::CloseWithPetPref               closeWithPetPref_ = y2k::standalone::CloseWithPetPref::ask;
    bool                                            trayHintShown_         = false;
    bool                                            winampTrayHintShown_   = false;
    bool                                            firstRunCompleted_   = false;
    bool                                            autostartEnabled_          = false;
    bool                                            autostartUserOptOut_       = false;
    bool                                            autostartInstallerApplied_ = false;
    juce::String                                    jumpListSignature_;
    bool                                            launchedViaAutostart_      = false;
    bool                                            launchedViaAutostartSteam_ = false;
    bool                                            launchedWithNoSteam_       = false;
    y2k::standalone::AutostartLaunchMode            autostartLaunchMode_       = y2k::standalone::AutostartLaunchMode::desktop;
    y2k::standalone::SteamAutostartMode             steamAutostartMode_        = y2k::standalone::SteamAutostartMode::resident;
    bool                                            autoPowerSave_             = true;
    bool                                            windowSizeLocked_          = false;
    y2k::standalone::PowerThrottleController        powerThrottleController_;
    y2k::standalone::BroadcasterProcessMonitor      broadcasterMonitor_;

    class SteamHandoffTimer final : public juce::Timer
    {
    public:
        explicit SteamHandoffTimer (Y2KStandaloneApp& owner) : owner_ (owner) {}
        void timerCallback() override { owner_.handleSteamAutostartHandoffTick(); }
    private:
        Y2KStandaloneApp& owner_;
    };
    SteamHandoffTimer                               steamHandoffTimer_ { *this };
    bool                                            steamHandoffWaitLockRelease_ = false;
    int                                             steamHandoffElapsedMs_       = 0;
    bool                                            steamReviewPromptShown_ = false;
    int                                             steamDistinctActiveDays_ = 0;
    juce::String                                    lastRecordedSteamDay_;
    double                                          reviewSessionVisibleSeconds_ = 0.0;
    int                                             reviewCheckTickCounter_  = 0;
    bool                                            preTrayBoundsValid_ = false;
    juce::Rectangle<int>                            preTrayMainWindowBounds_;

    bool                                            wallpaperModeActive_          = false;
    bool                                            wallpaperTransitionBusy_      = false;
    bool                                            startupEnterWallpaperMode_    = false;
    bool                                            persistWallpaperModeOnExit_   = false;
    bool                                            wallpaperHintShown_           = false;
    bool                                            preWallpaperBoundsValid_      = false;
    bool                                            preWallpaperWasFullScreen_    = false;
    bool                                            preWallpaperChromeVisible_    = true;
    bool                                            preWallpaperAlwaysOnTop_      = true;
    bool                                            preWallpaperPseudoFs_         = false;
    PinkXP::BackdropMode                            preWallpaperBackdropMode_     = PinkXP::BackdropMode::normal;
    juce::Point<int>                                preWallpaperLogicalSize_      { 960, 640 };
    juce::Rectangle<int>                            preWallpaperMainWindowBounds_;
   #if JUCE_WINDOWS
    y2k::standalone::WindowsWallpaperHost                   wallpaperHost_;
    y2k::standalone::DesktopWallpaperModernMenuCompanion    wallpaperModernMenuCompanion_;
    bool                                                    wallpaperSysCaptureLoaded_   = false;
    uintptr_t                                               lastWallpaperCaptureMonitor_ = 0;
    y2k::standalone::WallpaperRectPx                        lastWallpaperCaptureMonPx_   {};
    juce::String                                            lastWallpaperCapturePath_;
    juce::int64                                             lastWallpaperCaptureMtimeMs_ = 0;
    int                                                     wallpaperCaptureWatchTicks_  = 0;
    std::unique_ptr<y2k::standalone::WallpaperConsoleWindow> wallpaperConsole_;
   #endif

    bool                                            audioSuspendedForTray_     = false;

    // 生命周期守卫：供异步 callAsync / Timer 回调安全判定 Y2KStandaloneApp 是否仍存活
    std::shared_ptr<std::atomic<bool>>              aliveFlag_ = std::make_shared<std::atomic<bool>> (true);

    // P01：跨 UTC 日真实活跃门禁 + 60 秒低频定时器（防常驻用户漏记与 00:00 UTC 雪崩）
    class DailyTelemetryTimer final : public juce::Timer
    {
    public:
        explicit DailyTelemetryTimer (Y2KStandaloneApp& owner) : owner_ (owner) {}
        void timerCallback() override { owner_.handleDailyTelemetryTick(); }
    private:
        Y2KStandaloneApp& owner_;
    };
    y2k::network::DailyActivityScheduler            dailyActivityScheduler_;
    DailyTelemetryTimer                             dailyTelemetryTimer_ { *this };
    int                                             audioActivityPollSubTick_ = 0;

   #if JUCE_MAC
    // macOS 空菜单栏模型：确保 JuceMainMenuHandler::instance 与 currentModel 非空，
    // 让菜单栏图标右键 showDropdownMenu() 正常工作且保持默认 Apple 应用菜单。
    struct EmptyMacMenuBarModel final : public juce::MenuBarModel
    {
        juce::StringArray getMenuBarNames() override { return {}; }
        juce::PopupMenu   getMenuForIndex (int, const juce::String&) override { return {}; }
        void              menuItemSelected (int, int) override {}
    };
    std::unique_ptr<EmptyMacMenuBarModel>           macMenuBarModel_;

    bool                                            wasNativeFullScreenBeforeTray_  = false;
    bool                                            pendingHideAfterFullScreenExit_ = false;
    bool                                            pendingHideKeptAliveForWinamp_  = false;
    std::shared_ptr<std::atomic<bool>>              trayHideFsCancel_;
    std::shared_ptr<std::atomic<bool>>              backdropFsCancel_;
    // 透明 / 透明穿底保护：原生全屏已被临时替换为伪全屏（离开透明背景时还原原生全屏）
    bool                                            pseudoFsForBackdrop_ = false;
    bool                                            backdropLayoutHold_ = false;
    bool                                            backdropRestoreFullScreen_ = false;
    juce::Rectangle<int>                            backdropFullScreenBounds_;

    // 原生全屏下点 [-]：先退出全屏再 miniaturize；从 Dock 还原时重新进入原生全屏
    bool                                            wasNativeFullScreenBeforeMinimise_ = false;
    bool                                            preMinimiseFsBoundsValid_          = false;
    juce::Rectangle<int>                            preMinimiseFsBounds_;
    std::shared_ptr<std::atomic<bool>>              minimiseFsCancel_;
   #endif

    // 声明在末尾（反向析构最先销毁，与 shutdown() 开头显式 reset 形成双保险，绝无幽灵图标）
    int                                             langSubToken_ = -1;
    y2k::standalone::WindowSystemBackdropMenuGuard  systemBackdropMenuGuard_;
    y2k::standalone::JuceMessageWindowCloseGuard    juceMessageWindowCloseGuard_;
    y2k::standalone::SteamExitWindowCloseGuard      steamExitWindowCloseGuard_;
    bool                                            steamEverConnectedThisSession_ = false;
    juce::int64                                     steamDisconnectedTimestampMs_  = 0;
    y2k::standalone::TaskbarJumpListWorker          jumpListWorker_;
    std::unique_ptr<Y2KTrayController>              trayController_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Y2KStandaloneApp)
};

} // namespace y2k

// ----------------------------------------------------------
// 与 juce_audio_plugin_client_Standalone.cpp 的约定：
//   当 JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1 时，JUCE 期望外部提供
//   juce::JUCEApplicationBase* juce_CreateApplication();
//   以及 main()/WinMain()（由下面的 JUCE_MAIN_FUNCTION_DEFINITION 宏生成）
// ----------------------------------------------------------
// 注意：WinMain / main 不要在这里生成！
//   JUCE 官方的 juce_audio_plugin_client_Standalone.cpp 在
//   JUCE_USE_CUSTOM_PLUGIN_STANDALONE_ENTRYPOINT=0 时已经自带一份 JUCE_MAIN_FUNCTION_DEFINITION
//   它展开出来的 WinMain 会自动调用 juce_CreateApplication()。
//   如果我们这里再展开一次，会导致 LNK2005: WinMain 重定义。
//   因此本文件只负责提供 juce_CreateApplication() 的实现。
juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication()   { return new y2k::Y2KStandaloneApp(); }

#endif // JucePlugin_Build_Standalone && JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP
