#pragma once

// ==========================================================
// source/standalone/TaskbarBackdropIntegration.h
//   Windows Taskbar Icon Right-Click 4-Backdrop Integration +
//   Cross-platform CLI Arg Parsers (--backdrop=, --test-review-banner, --clear-jumplist)
//
//   1) Pure C++ CLI parsers & builders (100% hermetic unit-testable, zero OS side effects):
//      - parseBackdropCliArg(commandLine):
//          --backdrop=normal | green | transparent | clickthrough (handles optional trailing '/')
//      - hasTestReviewBannerCliArg(commandLine) / hasClearJumpListCliArg(commandLine)
//      - buildSteamJumpListBackdropUri(mode) -> "steam://run/4972120//--backdrop=<mode>/"
//      - buildJumpListTaskLaunchSpec(exeFile, mode, isSteamBuild)
//      - computeJumpListSignature(exePath, langCode, isSteamBuild)
//   2) Windows Taskbar Jump List (ICustomDestinationList / IShellLinkW / IPropertyStore):
//      - Deferred off-UI-thread via single joinable TaskbarJumpListWorker (ZERO .detach()!),
//        skipped completely when computeJumpListSignature matches persisted ui.jumpListSignature.
//      - Calls AddUserTasks directly (AppendCategory fails with DESTS_E_NO_MATCHING_ASSOC_HANDLER
//        for .exe IShellLinkW items on Win10/11).
//      - Cleared on uninstall via Y2Kmeter.exe --clear-jumplist -> DeleteList(nullptr).
//      - BOTH Steam and non-Steam Jump List tasks launch exeFile directly with --backdrop=<mode>:
//        * Running instance: hits JUCE MultipleInstanceHandler BEFORE initialise()/steam::restartRequested()
//          and forwards directly to anotherInstanceStarted() via WM_COPYDATA (UIPI-allowed).
//        * Steam cold start: saves 1-shot ui.pendingCliBackdrop before quitting for Steam relaunch.
//      - Strictly gated by allowOsShellMutation so headless/CTest runs NEVER touch Shell!
//   3) Windows Window System Menu (GetSystemMenu + WM_SYSCOMMAND) Guard:
//      - Uses comctl32.dll SetWindowSubclass / DefSubclassProc / RemoveWindowSubclass
//        (dynamic GetProcAddress, zero extra link libs, subclass ID 0x59324B4D 'Y2KM')
//        so out-of-order uninstall alongside AlwaysAboveMainGuard NEVER breaks the WndProc chain.
// ==========================================================

#include <juce_gui_basics/juce_gui_basics.h>
#include "../i18n/I18nTranslate.h"
#include "../ui/PinkXPStyle.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cwchar>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::standalone
{

inline constexpr const char* kKeyJumpListSignature  = "ui.jumpListSignature";
inline constexpr const char* kKeyPendingCliBackdrop  = "ui.pendingCliBackdrop";
inline constexpr const char* kKeyPendingCliWallpaper = "ui.pendingCliWallpaper";
inline constexpr const char* kClearJumpListFlag      = "--clear-jumplist";
inline constexpr const char* kExitWallpaperCliFlag   = "--exit-wallpaper";

inline juce::String backdropModeToCliValue (PinkXP::BackdropMode mode) noexcept
{
    switch (mode)
    {
        case PinkXP::BackdropMode::normal:                 return "normal";
        case PinkXP::BackdropMode::greenScreen:            return "green";
        case PinkXP::BackdropMode::transparent:            return "transparent";
        case PinkXP::BackdropMode::transparentClickThrough:return "clickthrough";
        default:                                           return "normal";
    }
}

inline std::optional<PinkXP::BackdropMode> parseBackdropCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);

    for (int i = 0; i < tokens.size(); ++i)
    {
        const auto tok = tokens[i].unquoted().trim();
        juce::String val;
        if (tok.startsWithIgnoreCase ("--backdrop="))
        {
            val = tok.substring (11).unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        }
        else if (tok.equalsIgnoreCase ("--backdrop") && i + 1 < tokens.size())
        {
            val = tokens[i + 1].unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        }
        else
        {
            continue;
        }

        if (val == "normal" || val == "default")
            return PinkXP::BackdropMode::normal;
        if (val == "green" || val == "greenscreen" || val == "chroma")
            return PinkXP::BackdropMode::greenScreen;
        if (val == "transparent" || val == "alpha")
            return PinkXP::BackdropMode::transparent;
        if (val == "clickthrough" || val == "click-through" || val == "transparent-clickthrough" || val == "passthrough")
            return PinkXP::BackdropMode::transparentClickThrough;
    }

    return std::nullopt;
}

inline bool hasWallpaperCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);

    for (int i = 0; i < tokens.size(); ++i)
    {
        const auto tok = tokens[i].unquoted().trim().trimCharactersAtEnd ("/");
        if (tok.equalsIgnoreCase ("--wallpaper") || tok.equalsIgnoreCase ("--desktop-wallpaper"))
            return true;

        juce::String val;
        if (tok.startsWithIgnoreCase ("--backdrop="))
            val = tok.substring (11).unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        else if (tok.equalsIgnoreCase ("--backdrop") && i + 1 < tokens.size())
            val = tokens[i + 1].unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        else
            continue;

        if (val == "wallpaper" || val == "desktop-wallpaper" || val == "live-wallpaper")
            return true;
    }

    return false;
}

inline bool hasExitWallpaperCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);

    for (int i = 0; i < tokens.size(); ++i)
    {
        const auto tok = tokens[i].unquoted().trim().trimCharactersAtEnd ("/");
        if (tok.equalsIgnoreCase (kExitWallpaperCliFlag)
            || tok.equalsIgnoreCase ("--restore-from-wallpaper"))
        {
            return true;
        }

        juce::String val;
        if (tok.startsWithIgnoreCase ("--backdrop="))
            val = tok.substring (11).unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        else if (tok.equalsIgnoreCase ("--backdrop") && i + 1 < tokens.size())
            val = tokens[i + 1].unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        else
            continue;

        if (val == "exit-wallpaper" || val == "restore-wallpaper")
            return true;
    }

    return false;
}

inline bool hasTestReviewBannerCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.equalsIgnoreCase ("--test-review-banner")
            || tok.equalsIgnoreCase ("--preview-review-banner"))
            return true;
    }
    return false;
}

inline bool hasTestShareCardCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.equalsIgnoreCase ("--test-share-card")
            || tok.equalsIgnoreCase ("--preview-share-card"))
            return true;
    }
    return false;
}

inline bool hasTestExportVideoCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.equalsIgnoreCase ("--test-export-video")
            || tok.equalsIgnoreCase ("--preview-export-video"))
            return true;
    }
    return false;
}

inline juce::String extractTestExportVideoOutDirCliArg (const juce::String& commandLine)
{
    static constexpr const char* kPrefix = "--test-export-video-out=";
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.startsWithIgnoreCase (kPrefix))
            return tok.substring ((int) std::strlen (kPrefix)).unquoted().trim();
    }
    return {};
}

inline bool hasClearJumpListCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        if (raw.unquoted().trim().equalsIgnoreCase (kClearJumpListFlag))
            return true;
    }
    return false;
}

// 1-shot Steam cold-start handoff: when Y2Kmeter.exe --backdrop=<mode> is launched directly
// on a Steam build while not yet running, steam::restartRequested() quits this process so Steam
// can relaunch it. Persist ui.pendingCliBackdrop before quitting, then consume & clear once.
inline void persistPendingCliBackdrop (juce::PropertiesFile& settings,
                                       PinkXP::BackdropMode mode)
{
    settings.setValue (kKeyPendingCliBackdrop, backdropModeToCliValue (mode));
    settings.saveIfNeeded();
}

inline std::optional<PinkXP::BackdropMode> consumePendingCliBackdrop (juce::PropertiesFile& settings)
{
    const bool hadKey = settings.containsKey (kKeyPendingCliBackdrop);
    const auto raw    = settings.getValue (kKeyPendingCliBackdrop, {}).trim();
    if (hadKey)
    {
        settings.removeValue (kKeyPendingCliBackdrop);
        settings.saveIfNeeded();
    }
    if (raw.isEmpty())
        return std::nullopt;
    return parseBackdropCliArg ("--backdrop=" + raw);
}

inline void persistPendingCliWallpaper (juce::PropertiesFile& settings)
{
    settings.setValue (kKeyPendingCliWallpaper, true);
    settings.saveIfNeeded();
}

inline bool consumePendingCliWallpaper (juce::PropertiesFile& settings)
{
    const bool hadKey = settings.containsKey (kKeyPendingCliWallpaper);
    const bool val    = settings.getBoolValue (kKeyPendingCliWallpaper, false);
    if (hadKey)
    {
        settings.removeValue (kKeyPendingCliWallpaper);
        settings.saveIfNeeded();
    }
    return val;
}

// 兼容保留：Steam URI 拼装工具函数
inline juce::String buildSteamJumpListBackdropUri (PinkXP::BackdropMode mode)
{
    return "steam://run/4972120//--backdrop=" + backdropModeToCliValue (mode) + "/";
}

struct JumpListTaskLaunchSpec
{
    juce::String targetPath;
    juce::String arguments;
    juce::String iconPath;
};

// Steam 与非 Steam 构建统一直接拉起 exeFile --backdrop=<mode>：
//   · 若实例正在运行：在 initialise()/steam::restartRequested() 之前即命中 JUCE MultipleInstanceHandler，
//     直接通过 WM_COPYDATA 转发至 anotherInstanceStarted() 瞬时切换背景（不再被 Steam "已运行"拦截丢参）；
//   · 若 Steam 冷启动：initialise() 落盘 1-shot ui.pendingCliBackdrop 后退出交棒给 Steam 拉起的真实例。
inline JumpListTaskLaunchSpec buildJumpListTaskLaunchSpec (const juce::File& exeFile,
                                                           PinkXP::BackdropMode mode,
                                                           bool isSteamBuild)
{
    juce::ignoreUnused (isSteamBuild);
    JumpListTaskLaunchSpec spec;
    spec.iconPath   = exeFile.getFullPathName();
    spec.targetPath = exeFile.getFullPathName();
    spec.arguments  = "--backdrop=" + backdropModeToCliValue (mode);
    return spec;
}

inline JumpListTaskLaunchSpec buildJumpListWallpaperTaskLaunchSpec (const juce::File& exeFile,
                                                                    bool isSteamBuild)
{
    juce::ignoreUnused (isSteamBuild);
    JumpListTaskLaunchSpec spec;
    spec.iconPath   = exeFile.getFullPathName();
    spec.targetPath = exeFile.getFullPathName();
    spec.arguments  = "--backdrop=wallpaper";
    return spec;
}

// 基于 exe 路径 + 语言代码 + 构建通道计算确定性 FNV-1a 64-bit 摘要；
// 与持久化 ui.jumpListSignature 一致时完全跳过 Jump List COM 写入。
// jl_v4: 新增第 5 项动态壁纸模式（--backdrop=wallpaper）任务后强制刷新旧缓存。
inline juce::String computeJumpListSignature (const juce::String& exePath,
                                              const juce::String& languageCode,
                                              bool isSteamBuild)
{
    const juce::String payload = "jl_v4|"
                               + exePath.trim().toLowerCase() + "|"
                               + languageCode.trim().toLowerCase() + "|"
                               + (isSteamBuild ? "steam" : "web");
    uint64_t h = 14695981039346656037ull;
    const auto utf8 = payload.toRawUTF8();
    for (size_t i = 0; utf8[i] != '\0'; ++i)
    {
        h ^= static_cast<uint64_t> (static_cast<unsigned char> (utf8[i]));
        h *= 1099511628211ull;
    }
    return juce::String::toHexString (static_cast<juce::int64> (h)).paddedLeft ('0', 16);
}

inline bool shouldSkipJumpListRegistration (const juce::String& persistedSignature,
                                            const juce::String& desiredSignature) noexcept
{
    return persistedSignature.isNotEmpty()
        && desiredSignature.isNotEmpty()
        && persistedSignature == desiredSignature;
}

struct JumpListLabels
{
    juce::String categoryTitle;
    juce::String normalTitle;
    juce::String greenTitle;
    juce::String transparentTitle;
    juce::String clickThroughTitle;
    juce::String wallpaperTitle;
};

// 必须在消息线程快照本地化文案，再交付后台线程执行 COM Shell IPC，杜绝跨线程读 i18n 映射表。
inline JumpListLabels snapshotJumpListLabelsOnMessageThread()
{
    JumpListLabels labels;
    labels.categoryTitle     = y2k::tr ("Backdrop Mode");
    labels.normalTitle       = y2k::tr ("Normal Backdrop");
    labels.greenTitle        = y2k::tr ("Green Screen (#00FF00)");
    labels.transparentTitle  = y2k::tr ("Transparent Backdrop");
    labels.clickThroughTitle = y2k::tr ("Transparent Click-Through");
    labels.wallpaperTitle    = y2k::tr ("Wallpaper Mode (Desktop Background)");
    return labels;
}

// ==========================================================
// Windows Taskbar Jump List Registrar & Cleaner (strictly opt-in OS write)
//   Implemented in TaskbarBackdropIntegration.cpp so Win7+ COM Shell
//   headers (ICustomDestinationList / PKEY_Title) compile cleanly
//   without colliding with JUCE's _WIN32_WINNT=0x0600 macro.
// ==========================================================
bool registerWindowsTaskbarJumpListWithLabels (const juce::File& exeFile,
                                               const JumpListLabels& labels,
                                               bool allowOsShellMutation,
                                               bool isSteamBuild = false);

bool registerWindowsTaskbarJumpList (const juce::File& exeFile,
                                     bool allowOsShellMutation,
                                     bool isSteamBuild = false);

bool clearWindowsTaskbarJumpList (bool allowOsShellMutation);

// 纯解析：判断 .url 快捷方式文本是否指向目标 Steam AppID（steam://rungameid/<id> 或 steam://run/<id>）
inline bool isSteamAppUrlShortcutContent (const juce::String& fileText,
                                          unsigned int targetAppId = 4972120u)
{
    if (fileText.isEmpty() || targetAppId == 0u)
        return false;

    const auto appIdStr   = juce::String (targetAppId);
    const auto prefixGame = "steam://rungameid/" + appIdStr;
    const auto prefixRun  = "steam://run/" + appIdStr;

    juce::StringArray lines;
    lines.addLines (fileText);
    for (const auto& rawLine : lines)
    {
        const auto line = rawLine.trim();
        if (! line.startsWithIgnoreCase ("URL="))
            continue;

        const auto url = line.substring (4).trim().unquoted().trim();
        auto matchesPrefix = [&url] (const juce::String& prefix) -> bool
        {
            if (! url.startsWithIgnoreCase (prefix))
                return false;
            if (url.length() == prefix.length())
                return true;
            const juce::juce_wchar next = url[prefix.length()];
            return next == '/' || next == '?' || next == '#';
        };

        if (matchesPrefix (prefixGame) || matchesPrefix (prefixRun))
            return true;
    }

    return false;
}

// 创建直指本地 Y2Kmeter.exe 的 Windows .lnk 快捷方式（零 UAC，严格受 allowOsShellMutation 门控）
bool createWindowsDirectShortcutLnk (const juce::File& lnkFile,
                                     const juce::File& exeFile,
                                     const juce::String& arguments = {},
                                     const juce::String& description = "Y2Kmeter",
                                     bool allowOsShellMutation = false);

// 扫描指定目录（顶层）内指向 targetAppId 的 Steam .url 快捷方式，先原子生成同名 .lnk，
// 验真落盘成功后再删除原 .url 并通知 Explorer 刷新；返回替换成功的数量。
int replaceSteamUrlShortcutsInDirectory (const juce::File& directory,
                                         const juce::File& exeFile,
                                         unsigned int targetAppId,
                                         bool allowOsShellMutation);

// 扫描当前用户桌面与开始菜单 Steam 目录，全自动静默将目标 AppID 的 .url 替换为直启 exe 的 .lnk。
int replaceDefaultWindowsSteamShortcuts (const juce::File& exeFile,
                                         unsigned int targetAppId,
                                         bool allowOsShellMutation);

// 返回 JUCE Windows 内部隐藏消息队列窗口（juce::juce_messageWindowHandle）及存活状态
void*        getWindowsJuceMessageWindowHandle() noexcept;
bool         isWindowsJuceMessageWindowAlive() noexcept;
juce::String getWindowsForegroundProcessExeName() noexcept;

// 纯判定：收到的 Win32 WM_CLOSE 是否属于 Steam 退出群发的强关信号（应拦截保留桌面主窗/浮窗）
//   · fromSysCommandClose（Alt+F4 / 系统菜单 SC_CLOSE）→ 恒 false（永不拦截用户主动关闭）；
//   · ! steamConnectedOrRecentlyDetached（未连 Steam 的独立模式）→ 恒 false；
//   · 前台属 explorer.exe（任务栏预览 × / 右键关闭）、taskmgr.exe、y2kmeter.exe → 恒 false；
//   · 其余裸 WM_CLOSE：若 Steam 刚断开/退出，或当前前台属 steam.exe / steamwebhelper.exe，
//     或右键 Steam 托盘菜单瞬态空焦点且 1.5s 内 Steam 刚在前台 → 返回 true（拦截保活）。
inline bool shouldBlockExternalSteamWmClose (bool fromSysCommandClose,
                                             bool steamConnectedOrRecentlyDetached,
                                             bool steamShuttingDownOrRecentlyDetached,
                                             const juce::String& foregroundExeName,
                                             bool steamWasRecentlyForeground = false) noexcept
{
    if (fromSysCommandClose || ! steamConnectedOrRecentlyDetached)
        return false;

    const auto fg = foregroundExeName.trim().toLowerCase();
    if (fg == "explorer.exe" || fg == "taskmgr.exe" || fg == "y2kmeter.exe")
        return false;

    if (steamShuttingDownOrRecentlyDetached)
        return true;

    if (fg == "steam.exe" || fg == "steamwebhelper.exe")
        return true;

    return fg.isEmpty() && steamWasRecentlyForeground;
}

// 允许 Explorer（中完整性）向当前进程窗口（含提权启动场景）投递 WM_COPYDATA，
// 确保 Jump List 二次拉起 exe 经由 JUCE MultipleInstanceHandler 必达 anotherInstanceStarted()。
bool allowWmCopyDataThroughUipiForWindow (void* rawHwnd) noexcept;
void allowWmCopyDataThroughUipiForCurrentProcess() noexcept;

// ==========================================================
// Off-UI-Thread Joinable Jump List Worker (ZERO .detach()!)
//   · 将 ICustomDestinationList COM IPC 移出 UI 线程，消除冷启动 / 切语言主线程卡顿；
//   · 连续快速切语言时自动合并仅保留最新一次任务；
//   · shutdown() 与析构严格唤醒并 join()，符合 L0-02A / L0-02B 零分离线程规范。
// ==========================================================
class TaskbarJumpListWorker final
{
public:
    TaskbarJumpListWorker() = default;
    ~TaskbarJumpListWorker() { shutdown(); }

    void enqueueUpdate (const juce::File& exeFile,
                        JumpListLabels labels,
                        bool allowOsShellMutation,
                        bool isSteamBuild,
                        juce::String signature,
                        std::function<void (const juce::String&)> onCommitted)
    {
        if (! allowOsShellMutation)
            return;

        std::lock_guard<std::mutex> lock (mutex_);
        if (stop_)
            return;

        pendingJob_ = Job {
            exeFile,
            std::move (labels),
            allowOsShellMutation,
            isSteamBuild,
            std::move (signature),
            std::move (onCommitted)
        };

        if (! worker_.joinable())
            worker_ = std::thread ([this] { runLoop(); });

        cv_.notify_one();
    }

    void enqueueSteamShortcutMigration (const juce::File& exeFile,
                                        unsigned int targetAppId,
                                        bool allowOsShellMutation,
                                        std::function<void (int)> onCompleted = {})
    {
        if (! allowOsShellMutation || targetAppId == 0u)
            return;

        std::lock_guard<std::mutex> lock (mutex_);
        if (stop_)
            return;

        pendingSteamShortcutJob_ = SteamShortcutJob {
            exeFile,
            targetAppId,
            allowOsShellMutation,
            std::move (onCompleted)
        };

        if (! worker_.joinable())
            worker_ = std::thread ([this] { runLoop(); });

        cv_.notify_one();
    }

    void shutdown() noexcept
    {
        {
            std::lock_guard<std::mutex> lock (mutex_);
            stop_ = true;
            pendingJob_.reset();
            pendingSteamShortcutJob_.reset();
        }
        cv_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }

private:
    struct Job
    {
        juce::File                                exeFile;
        JumpListLabels                            labels;
        bool                                      allowOsShellMutation = false;
        bool                                      isSteamBuild         = false;
        juce::String                              signature;
        std::function<void (const juce::String&)> onCommitted;
    };

    struct SteamShortcutJob
    {
        juce::File                exeFile;
        unsigned int              targetAppId          = 0u;
        bool                      allowOsShellMutation = false;
        std::function<void (int)> onCompleted;
    };

    void runLoop()
    {
        for (;;)
        {
            std::optional<Job>              jumpJob;
            std::optional<SteamShortcutJob> shortcutJob;
            {
                std::unique_lock<std::mutex> lock (mutex_);
                cv_.wait (lock, [this] { return stop_ || pendingJob_.has_value() || pendingSteamShortcutJob_.has_value(); });
                if (stop_)
                    break;
                if (pendingSteamShortcutJob_.has_value())
                {
                    shortcutJob = std::move (*pendingSteamShortcutJob_);
                    pendingSteamShortcutJob_.reset();
                }
                else if (pendingJob_.has_value())
                {
                    jumpJob = std::move (*pendingJob_);
                    pendingJob_.reset();
                }
            }

            if (shortcutJob.has_value())
            {
                const int replaced = replaceDefaultWindowsSteamShortcuts (
                    shortcutJob->exeFile, shortcutJob->targetAppId, shortcutJob->allowOsShellMutation);

                bool stoppingNow = false;
                {
                    std::lock_guard<std::mutex> lock (mutex_);
                    stoppingNow = stop_;
                }
                if (! stoppingNow && shortcutJob->onCompleted)
                    shortcutJob->onCompleted (replaced);
                continue;
            }

            if (jumpJob.has_value())
            {
                const bool ok = registerWindowsTaskbarJumpListWithLabels (
                    jumpJob->exeFile, jumpJob->labels, jumpJob->allowOsShellMutation, jumpJob->isSteamBuild);

                bool stoppingNow = false;
                {
                    std::lock_guard<std::mutex> lock (mutex_);
                    stoppingNow = stop_;
                }
                if (ok && ! stoppingNow && jumpJob->onCommitted)
                    jumpJob->onCommitted (jumpJob->signature);
            }
        }
    }

    std::mutex                      mutex_;
    std::condition_variable         cv_;
    std::optional<Job>              pendingJob_;
    std::optional<SteamShortcutJob> pendingSteamShortcutJob_;
    bool                            stop_ = false;
    std::thread                     worker_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TaskbarJumpListWorker)
};

// ==========================================================
// Windows Window System Menu (GetSystemMenu + WM_SYSCOMMAND) Guard
//   Uses comctl32.dll SetWindowSubclass / DefSubclassProc / RemoveWindowSubclass
//   (dynamic lookup, zero extra link libs) so it composes cleanly with
//   AlwaysAboveMainGuard regardless of attach/uninstall order!
// ==========================================================
class WindowSystemBackdropMenuGuard
{
public:
    // Custom WM_SYSCOMMAND IDs MUST be < 0xF000 with low 4 bits == 0
    static constexpr uint32_t kCmdNormal       = 0x7100u;
    static constexpr uint32_t kCmdGreenScreen  = 0x7110u;
    static constexpr uint32_t kCmdTransparent  = 0x7120u;
    static constexpr uint32_t kCmdClickThrough = 0x7130u;

    WindowSystemBackdropMenuGuard() = default;
    ~WindowSystemBackdropMenuGuard() { uninstall(); }

    void attach (juce::Component* topLevelWindow,
                 std::function<void (PinkXP::BackdropMode)> onSelectBackdrop,
                 std::function<void()> onToggleWallpaper = {})
    {
        uninstall();
        onSelect_          = std::move (onSelectBackdrop);
        onToggleWallpaper_ = std::move (onToggleWallpaper);

       #if JUCE_WINDOWS
        if (topLevelWindow == nullptr)
            return;
        auto* peer = topLevelWindow->getPeer();
        if (peer == nullptr)
            return;
        attachToRawHwnd (peer->getNativeHandle(), std::move (onSelect_), std::move (onToggleWallpaper_));
       #else
        juce::ignoreUnused (topLevelWindow);
       #endif
    }

    // 直接对原生 HWND 挂载（供生产与实机 HWND 组合单测复用）
    bool attachToRawHwnd (void* rawHwnd,
                          std::function<void (PinkXP::BackdropMode)> onSelectBackdrop,
                          std::function<void()> onToggleWallpaper = {})
    {
        uninstall();
        onSelect_          = std::move (onSelectBackdrop);
        onToggleWallpaper_ = std::move (onToggleWallpaper);

       #if JUCE_WINDOWS
        HWND hwnd = reinterpret_cast<HWND> (rawHwnd);
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return false;

        const auto& fns = subclassFns();
        if (! fns.valid())
            return false;

        addedSysMenuStyle_ = false;
        const LONG_PTR curStyle = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        if ((curStyle & WS_SYSMENU) == 0)
        {
            // Add WS_SYSMENU (strictly without WS_MAXIMIZEBOX / WS_CAPTION) so Windows
            // builds a live taskbar/Alt+Space system menu without enabling native Win32 maximize.
            ::SetWindowLongPtrW (hwnd, GWL_STYLE,
                                 (curStyle | (LONG_PTR) WS_SYSMENU) & ~((LONG_PTR) WS_MAXIMIZEBOX));
            ::SetWindowPos (hwnd, nullptr, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            addedSysMenuStyle_ = true;
        }
        installMenuItems (hwnd);

        if (fns.setSubclass (hwnd, &WindowSystemBackdropMenuGuard::subclassProc,
                             kSubclassId, reinterpret_cast<DWORD_PTR> (this)) == FALSE)
        {
            cleanupMenuAndStyle (hwnd);
            return false;
        }

        hwnd_ = reinterpret_cast<uintptr_t> (hwnd);
        syncCheckedMode (PinkXP::getBackdropMode());
        return true;
       #else
        juce::ignoreUnused (rawHwnd);
        return false;
       #endif
    }

    void uninstall() noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ != 0)
        {
            HWND hwnd = reinterpret_cast<HWND> (hwnd_);
            const auto& fns = subclassFns();
            if (::IsWindow (hwnd))
            {
                if (fns.removeSubclass != nullptr)
                    fns.removeSubclass (hwnd, &WindowSystemBackdropMenuGuard::subclassProc, kSubclassId);
                cleanupMenuAndStyle (hwnd);
            }
        }
        hwnd_              = 0;
        sepInserted_       = false;
        addedSysMenuStyle_ = false;
       #endif
        onSelect_          = nullptr;
        onToggleWallpaper_ = nullptr;
        wallpaperChecked_  = false;
    }

    void syncCheckedMode (PinkXP::BackdropMode mode, bool wallpaperActive = false) noexcept
    {
        juce::ignoreUnused (wallpaperActive);
       #if JUCE_WINDOWS
        if (hwnd_ == 0)
            return;
        HWND hwnd = reinterpret_cast<HWND> (hwnd_);
        if (! ::IsWindow (hwnd))
            return;
        if (HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE))
        {
            ::CheckMenuItem (sysMenu, kCmdNormal,       MF_BYCOMMAND | ((mode == PinkXP::BackdropMode::normal)                  ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem (sysMenu, kCmdGreenScreen,  MF_BYCOMMAND | ((mode == PinkXP::BackdropMode::greenScreen)             ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem (sysMenu, kCmdTransparent,  MF_BYCOMMAND | ((mode == PinkXP::BackdropMode::transparent)             ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem (sysMenu, kCmdClickThrough, MF_BYCOMMAND | ((mode == PinkXP::BackdropMode::transparentClickThrough) ? MF_CHECKED : MF_UNCHECKED));
        }
       #else
        juce::ignoreUnused (mode);
       #endif
    }

    void refreshLabels() noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ == 0)
            return;
        HWND hwnd = reinterpret_cast<HWND> (hwnd_);
        if (! ::IsWindow (hwnd))
            return;
        if (HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE))
        {
            const auto updateLabel = [sysMenu] (UINT id, const char* key)
            {
                const juce::String text = y2k::tr (key);
                MENUITEMINFOW mii {};
                mii.cbSize     = sizeof (mii);
                mii.fMask      = MIIM_STRING;
                mii.dwTypeData = const_cast<LPWSTR> (text.toWideCharPointer());
                ::SetMenuItemInfoW (sysMenu, id, FALSE, &mii);
            };
            updateLabel (kCmdNormal,       "Normal Backdrop");
            updateLabel (kCmdGreenScreen,  "Green Screen (#00FF00)");
            updateLabel (kCmdTransparent,  "Transparent Backdrop");
            updateLabel (kCmdClickThrough, "Transparent Click-Through");
            syncCheckedMode (PinkXP::getBackdropMode());
        }
       #endif
    }

    bool isAttached() const noexcept { return hwnd_ != 0; }

private:
   #if JUCE_WINDOWS
    static constexpr UINT_PTR kSubclassId = 0x59324B4Du; // "Y2KM" (distinct from Y2KA & Y2KP)

    using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using SetSubclassFn    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
    using RemoveSubclassFn = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);
    using DefSubclassFn    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);

    struct SubclassFns
    {
        SetSubclassFn    setSubclass    = nullptr;
        RemoveSubclassFn removeSubclass = nullptr;
        DefSubclassFn    defSubclass    = nullptr;

        bool valid() const noexcept
        {
            return setSubclass != nullptr && removeSubclass != nullptr && defSubclass != nullptr;
        }
    };

    static const SubclassFns& subclassFns() noexcept
    {
        static const SubclassFns fns = []()
        {
            SubclassFns out;
            HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                out.setSubclass    = reinterpret_cast<SetSubclassFn>    (::GetProcAddress (mod, "SetWindowSubclass"));
                out.removeSubclass = reinterpret_cast<RemoveSubclassFn> (::GetProcAddress (mod, "RemoveWindowSubclass"));
                out.defSubclass    = reinterpret_cast<DefSubclassFn>    (::GetProcAddress (mod, "DefSubclassProc"));
            }
            return out;
        }();
        return fns;
    }

    void installMenuItems (HWND hwnd) noexcept
    {
        HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE);
        if (sysMenu == nullptr)
            return;

        // Keep native Win32 maximize disabled on borderless Y2KMainWindow so PopupMenus are never occluded
        ::DeleteMenu (sysMenu, SC_MAXIMIZE, MF_BYCOMMAND);

        // Avoid duplicate insertion if re-attached
        ::DeleteMenu (sysMenu, kCmdNormal,       MF_BYCOMMAND);
        ::DeleteMenu (sysMenu, kCmdGreenScreen,  MF_BYCOMMAND);
        ::DeleteMenu (sysMenu, kCmdTransparent,  MF_BYCOMMAND);
        ::DeleteMenu (sysMenu, kCmdClickThrough, MF_BYCOMMAND);

        sepInserted_ = (::AppendMenuW (sysMenu, MF_SEPARATOR, 0, nullptr) != 0);
        ::AppendMenuW (sysMenu, MF_STRING, kCmdNormal,       y2k::tr ("Normal Backdrop").toWideCharPointer());
        ::AppendMenuW (sysMenu, MF_STRING, kCmdGreenScreen,  y2k::tr ("Green Screen (#00FF00)").toWideCharPointer());
        ::AppendMenuW (sysMenu, MF_STRING, kCmdTransparent,  y2k::tr ("Transparent Backdrop").toWideCharPointer());
        ::AppendMenuW (sysMenu, MF_STRING, kCmdClickThrough, y2k::tr ("Transparent Click-Through").toWideCharPointer());
    }

    void cleanupMenuAndStyle (HWND hwnd) noexcept
    {
        if (HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE))
        {
            ::DeleteMenu (sysMenu, kCmdNormal,       MF_BYCOMMAND);
            ::DeleteMenu (sysMenu, kCmdGreenScreen,  MF_BYCOMMAND);
            ::DeleteMenu (sysMenu, kCmdTransparent,  MF_BYCOMMAND);
            ::DeleteMenu (sysMenu, kCmdClickThrough, MF_BYCOMMAND);
            if (sepInserted_)
            {
                const int cnt = ::GetMenuItemCount (sysMenu);
                if (cnt > 0)
                {
                    MENUITEMINFOW mii {};
                    mii.cbSize = sizeof (mii);
                    mii.fMask  = MIIM_FTYPE;
                    if (::GetMenuItemInfoW (sysMenu, (UINT) (cnt - 1), TRUE, &mii)
                        && (mii.fType & MFT_SEPARATOR) != 0)
                        ::DeleteMenu (sysMenu, (UINT) (cnt - 1), MF_BYPOSITION);
                }
            }
        }
        if (addedSysMenuStyle_)
        {
            const LONG_PTR curStyle = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
            ::SetWindowLongPtrW (hwnd, GWL_STYLE, curStyle & ~((LONG_PTR) WS_SYSMENU));
        }
        sepInserted_       = false;
        addedSysMenuStyle_ = false;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR subclassId, DWORD_PTR refData)
    {
        auto* self = reinterpret_cast<WindowSystemBackdropMenuGuard*> (refData);
        const auto& fns = subclassFns();

        if (self != nullptr && msg == WM_SYSCOMMAND)
        {
            const UINT cmd = static_cast<UINT> (wParam & 0xFFF0u);
            if (cmd == SC_MAXIMIZE)
                return 0;

            std::optional<PinkXP::BackdropMode> chosen;
            if (cmd == kCmdNormal)            chosen = PinkXP::BackdropMode::normal;
            else if (cmd == kCmdGreenScreen)  chosen = PinkXP::BackdropMode::greenScreen;
            else if (cmd == kCmdTransparent)  chosen = PinkXP::BackdropMode::transparent;
            else if (cmd == kCmdClickThrough) chosen = PinkXP::BackdropMode::transparentClickThrough;

            if (chosen.has_value())
            {
                const auto mode = *chosen;
                auto cb = self->onSelect_;
                if (cb)
                    juce::MessageManager::callAsync ([cb = std::move (cb), mode] { cb (mode); });
                return 0;
            }
        }
        else if (msg == WM_NCDESTROY)
        {
            if (fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &WindowSystemBackdropMenuGuard::subclassProc, subclassId);
            if (self != nullptr)
            {
                self->hwnd_              = 0;
                self->sepInserted_       = false;
                self->addedSysMenuStyle_ = false;
            }
        }

        return (fns.defSubclass != nullptr)
                   ? fns.defSubclass (hwnd, msg, wParam, lParam)
                   : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    bool sepInserted_       = false;
    bool addedSysMenuStyle_ = false;
   #endif

    uintptr_t hwnd_ = 0;
    std::function<void (PinkXP::BackdropMode)> onSelect_;
    std::function<void()>                      onToggleWallpaper_;
    bool                                       wallpaperChecked_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowSystemBackdropMenuGuard)
};

// ==========================================================
// JUCE 隐藏消息队列窗口 WM_CLOSE 防护守卫（Steam 退出僵尸进程根治）：
//   · JUCE 在 Windows 上以 hWndParent=nullptr 创建顶层隐藏窗口 juce_messageWindowHandle，
//     其默认 messageWndProc 未处理 WM_CLOSE，会落入 DefWindowProc 并销毁自身。
//   · 当 Steam 客户端退出时，会通过 EnumWindows 向受管进程的全部顶层窗口群发 WM_CLOSE；
//     一旦 juce_messageWindowHandle 先被销毁，随后 mainWindow 调 quit() 投递的 QuitMessage
//     因 HWND 无效被静默丢弃，进程沦为持锁僵尸（Global\juceAppLock_Y2Kmeter），导致用户
//     此后双击桌面快捷方式永远无法打开新实例。
//   · 通过 comctl32 SetWindowSubclass 拦截 WM_CLOSE 返回 0，彻底免疫外部群发 WM_CLOSE 销毁。
// ==========================================================
class JuceMessageWindowCloseGuard
{
public:
    JuceMessageWindowCloseGuard() = default;
    ~JuceMessageWindowCloseGuard() { uninstall(); }

    bool attach() noexcept
    {
        return attachToRawHwnd (getWindowsJuceMessageWindowHandle());
    }

    bool attachToRawHwnd (void* rawHwnd) noexcept
    {
        uninstall();

       #if JUCE_WINDOWS
        HWND hwnd = reinterpret_cast<HWND> (rawHwnd);
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return false;

        const auto& fns = subclassFns();
        if (! fns.valid())
            return false;

        if (fns.setSubclass (hwnd, &JuceMessageWindowCloseGuard::subclassProc,
                             kSubclassId, reinterpret_cast<DWORD_PTR> (this)) == FALSE)
            return false;

        hwnd_ = reinterpret_cast<uintptr_t> (hwnd);
        return true;
       #else
        juce::ignoreUnused (rawHwnd);
        return false;
       #endif
    }

    void uninstall() noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ != 0)
        {
            HWND hwnd = reinterpret_cast<HWND> (hwnd_);
            const auto& fns = subclassFns();
            if (::IsWindow (hwnd) && fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &JuceMessageWindowCloseGuard::subclassProc, kSubclassId);
            hwnd_ = 0;
        }
       #endif
    }

    bool isAttached() const noexcept { return hwnd_ != 0; }

private:
   #if JUCE_WINDOWS
    static constexpr UINT_PTR kSubclassId = 0x59324B51u; // "Y2KQ"

    using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using SetSubclassFn    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
    using RemoveSubclassFn = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);
    using DefSubclassFn    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);

    struct SubclassFns
    {
        SetSubclassFn    setSubclass    = nullptr;
        RemoveSubclassFn removeSubclass = nullptr;
        DefSubclassFn    defSubclass    = nullptr;

        bool valid() const noexcept
        {
            return setSubclass != nullptr && removeSubclass != nullptr && defSubclass != nullptr;
        }
    };

    static const SubclassFns& subclassFns() noexcept
    {
        static const SubclassFns fns = []()
        {
            SubclassFns out;
            HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                out.setSubclass    = reinterpret_cast<SetSubclassFn>    (::GetProcAddress (mod, "SetWindowSubclass"));
                out.removeSubclass = reinterpret_cast<RemoveSubclassFn> (::GetProcAddress (mod, "RemoveWindowSubclass"));
                out.defSubclass    = reinterpret_cast<DefSubclassFn>    (::GetProcAddress (mod, "DefSubclassProc"));
            }
            return out;
        }();
        return fns;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR subclassId, DWORD_PTR refData)
    {
        auto* self = reinterpret_cast<JuceMessageWindowCloseGuard*> (refData);
        const auto& fns = subclassFns();

        if (msg == WM_CLOSE)
            return 0;

        if (msg == WM_NCDESTROY)
        {
            if (fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &JuceMessageWindowCloseGuard::subclassProc, subclassId);
            if (self != nullptr)
                self->hwnd_ = 0;
        }

        return (fns.defSubclass != nullptr)
                   ? fns.defSubclass (hwnd, msg, wParam, lParam)
                   : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }
   #endif

    uintptr_t hwnd_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JuceMessageWindowCloseGuard)
};

// ==========================================================
// Steam 退出保活窗口 WM_CLOSE 守卫（覆盖主窗 + Winamp / 桌宠 / 全部脱离浮窗）：
//   · 当用户从 Steam 启动 Y2Kmeter 后再退出 Steam，Steam 会向进程所有可见顶层窗口群发裸 WM_CLOSE；
//   · 本守卫仅在「连着 Steam 或刚断开 20s 内」+「非 SC_CLOSE（Alt+F4/系统菜单）」+「前台属 Steam 或
//     Steam 正在关机」时拦截该 WM_CLOSE 返回 0，使桌面主窗与全部浮窗留在桌面上继续独立运行；
//   · 点软件内像素 × / 托盘 Quit / Alt+F4 / 任务栏右键或预览 × / 任务管理器 / Windows 关机 100% 正常放行。
// ==========================================================
class SteamExitWindowCloseGuard
{
public:
    SteamExitWindowCloseGuard() = default;
    ~SteamExitWindowCloseGuard() { uninstallAll(); }

    void setSteamState (bool connectedOrRecentlyDetached,
                        bool shuttingDownOrRecentlyDetached,
                        bool sampleForegroundNow = true) noexcept
    {
        steamConnectedOrRecentlyDetached_    = connectedOrRecentlyDetached;
        steamShuttingDownOrRecentlyDetached_ = shuttingDownOrRecentlyDetached;

       #if JUCE_WINDOWS
        if (sampleForegroundNow && connectedOrRecentlyDetached)
        {
            const auto fg = queryForegroundExe();
            if (fg == "steam.exe" || fg == "steamwebhelper.exe")
                lastSteamForegroundTickMs_ = juce::Time::currentTimeMillis();
        }
       #else
        juce::ignoreUnused (sampleForegroundNow);
       #endif
    }

    void setForegroundExeProviderForTest (std::function<juce::String()> provider)
    {
        foregroundExeProvider_ = std::move (provider);
    }

    bool attachToRawHwnd (void* rawHwnd) noexcept
    {
       #if JUCE_WINDOWS
        HWND hwnd = reinterpret_cast<HWND> (rawHwnd);
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return false;

        const auto key = reinterpret_cast<uintptr_t> (hwnd);
        if (attachedHwnds_.contains (key))
            return true;

        const auto& fns = subclassFns();
        if (! fns.valid())
            return false;

        if (fns.setSubclass (hwnd, &SteamExitWindowCloseGuard::subclassProc,
                             kSubclassId, reinterpret_cast<DWORD_PTR> (this)) == FALSE)
            return false;

        attachedHwnds_.add (key);
        return true;
       #else
        juce::ignoreUnused (rawHwnd);
        return false;
       #endif
    }

    void syncDesktopTopLevelWindows() noexcept
    {
       #if JUCE_WINDOWS
        // 清理已销毁的旧 HWND 句柄
        for (int i = attachedHwnds_.size(); --i >= 0;)
        {
            HWND h = reinterpret_cast<HWND> (attachedHwnds_.getUnchecked (i));
            if (h == nullptr || ! ::IsWindow (h))
                attachedHwnds_.remove (i);
        }

        if (! steamConnectedOrRecentlyDetached_)
            return;

        auto& desktop = juce::Desktop::getInstance();
        const int count = desktop.getNumComponents();
        for (int i = 0; i < count; ++i)
        {
            if (auto* comp = desktop.getComponent (i))
                if (auto* peer = comp->getPeer())
                    attachToRawHwnd (peer->getNativeHandle());
        }
       #endif
    }

    void uninstallAll() noexcept
    {
       #if JUCE_WINDOWS
        const auto& fns = subclassFns();
        for (int i = attachedHwnds_.size(); --i >= 0;)
        {
            HWND hwnd = reinterpret_cast<HWND> (attachedHwnds_.getUnchecked (i));
            if (hwnd != nullptr && ::IsWindow (hwnd) && fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &SteamExitWindowCloseGuard::subclassProc, kSubclassId);
        }
        attachedHwnds_.clearQuick();
        lastSysCommandCloseHwnd_   = 0;
        lastSysCommandCloseTickMs_ = 0;
       #endif
    }

    int getAttachedCount() const noexcept { return attachedHwnds_.size(); }

private:
   #if JUCE_WINDOWS
    static constexpr UINT_PTR kSubclassId = 0x59324B52u; // "Y2KR"

    using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using SetSubclassFn    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
    using RemoveSubclassFn = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);
    using DefSubclassFn    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);

    struct SubclassFns
    {
        SetSubclassFn    setSubclass    = nullptr;
        RemoveSubclassFn removeSubclass = nullptr;
        DefSubclassFn    defSubclass    = nullptr;

        bool valid() const noexcept
        {
            return setSubclass != nullptr && removeSubclass != nullptr && defSubclass != nullptr;
        }
    };

    static const SubclassFns& subclassFns() noexcept
    {
        static const SubclassFns fns = []()
        {
            SubclassFns out;
            HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                out.setSubclass    = reinterpret_cast<SetSubclassFn>    (::GetProcAddress (mod, "SetWindowSubclass"));
                out.removeSubclass = reinterpret_cast<RemoveSubclassFn> (::GetProcAddress (mod, "RemoveWindowSubclass"));
                out.defSubclass    = reinterpret_cast<DefSubclassFn>    (::GetProcAddress (mod, "DefSubclassProc"));
            }
            return out;
        }();
        return fns;
    }

    juce::String queryForegroundExe() const noexcept
    {
        if (foregroundExeProvider_)
            return foregroundExeProvider_();
        HWND fg = ::GetForegroundWindow();
        if (fg == nullptr)
        {
            cachedFgHwnd_ = 0;
            cachedFgPid_  = 0;
            cachedFgExe_.clear();
            return {};
        }
        DWORD pid = 0;
        ::GetWindowThreadProcessId (fg, &pid);
        const auto fgKey = reinterpret_cast<uintptr_t> (fg);
        if (fgKey == cachedFgHwnd_ && pid == cachedFgPid_)
            return cachedFgExe_;
        cachedFgHwnd_ = fgKey;
        cachedFgPid_  = pid;
        cachedFgExe_  = getWindowsForegroundProcessExeName();
        return cachedFgExe_;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR subclassId, DWORD_PTR refData)
    {
        auto* self = reinterpret_cast<SteamExitWindowCloseGuard*> (refData);
        const auto& fns = subclassFns();

        if (self != nullptr && msg == WM_SYSCOMMAND)
        {
            if (static_cast<UINT> (wParam & 0xFFF0u) == SC_CLOSE)
            {
                self->lastSysCommandCloseHwnd_   = reinterpret_cast<uintptr_t> (hwnd);
                self->lastSysCommandCloseTickMs_ = juce::Time::currentTimeMillis();
            }
        }
        else if (self != nullptr && msg == WM_CLOSE)
        {
            const juce::int64 now = juce::Time::currentTimeMillis();
            const bool fromSysCommand = (self->lastSysCommandCloseHwnd_ == reinterpret_cast<uintptr_t> (hwnd))
                                     && (now >= self->lastSysCommandCloseTickMs_)
                                     && ((now - self->lastSysCommandCloseTickMs_) <= 500);
            self->lastSysCommandCloseHwnd_   = 0;
            self->lastSysCommandCloseTickMs_ = 0;

            const bool steamRecentlyFg = (self->lastSteamForegroundTickMs_ != 0)
                                      && (now >= self->lastSteamForegroundTickMs_)
                                      && ((now - self->lastSteamForegroundTickMs_) <= 1500);
            const auto fgExe = self->queryForegroundExe();

            if (shouldBlockExternalSteamWmClose (fromSysCommand,
                                                 self->steamConnectedOrRecentlyDetached_,
                                                 self->steamShuttingDownOrRecentlyDetached_,
                                                 fgExe,
                                                 steamRecentlyFg))
            {
                return 0;
            }
        }
        else if (msg == WM_NCDESTROY)
        {
            if (fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &SteamExitWindowCloseGuard::subclassProc, subclassId);
            if (self != nullptr)
                self->attachedHwnds_.removeFirstMatchingValue (reinterpret_cast<uintptr_t> (hwnd));
        }

        return (fns.defSubclass != nullptr)
                   ? fns.defSubclass (hwnd, msg, wParam, lParam)
                   : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    uintptr_t   lastSysCommandCloseHwnd_   = 0;
    juce::int64 lastSysCommandCloseTickMs_ = 0;
    juce::int64 lastSteamForegroundTickMs_ = 0;
    mutable uintptr_t    cachedFgHwnd_     = 0;
    mutable DWORD        cachedFgPid_      = 0;
    mutable juce::String cachedFgExe_;
   #endif

    juce::Array<uintptr_t>        attachedHwnds_;
    bool                          steamConnectedOrRecentlyDetached_    = false;
    bool                          steamShuttingDownOrRecentlyDetached_ = false;
    std::function<juce::String()> foregroundExeProvider_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SteamExitWindowCloseGuard)
};

} // namespace y2k::standalone
