#pragma once

// ==========================================================
// source/standalone/AutostartHelper.h
//   Standalone 专属「开机自动启动 + Steam 双轨自启」系统级封装（零 UAC，零插件污染）。
//
//   平台实现：
//     · Windows：HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run
//                值名 "Y2Kmeter"
//                - 无感独立常驻（默认推荐）："\"<exeFullPath>\" --autostart"
//                - 随 Steam 启动（可选）：   "\"<exeFullPath>\" --autostart-steam"
//                绝不生成 .bat，绝不闪黑 CMD 窗口。
//     · macOS  ：~/Library/LaunchAgents/cn.iisaacbeats.y2kmeter.plist
//                ProgramArguments 附带 "--autostart" 或 "--autostart-steam"。
//     · 其他平台：安全降级返回 false（不虚报成功）。
//
//   测试隔离：
//     当环境变量 Y2KM_DISABLE_OS_AUTOSTART 或 Y2KM_TEST_MODE 非空时，
//     跳过真实注册表 / LaunchAgents 写入，仅在内存中记录状态，保证自动测试
//     与离屏截图永不污染本机真实开机启动项。
// ==========================================================

#include <juce_core/juce_core.h>
#include "MacAppLifecycle.h"

#include <atomic>
#include <cwchar>
#include <functional>
#include <string>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
#endif

namespace y2k::standalone
{

enum class AutostartLaunchMode : int
{
    desktop = 0, // 静默贴墙显示上次布局（默认推荐）
    tray    = 1  // 静默收进系统托盘
};

enum class SteamAutostartMode : int
{
    resident    = 0, // 无感独立常驻（--autostart：跳过 SteamAPI，不拉起 Steam、不霸占正在游戏）
    steamClient = 1  // 随 Steam 启动（--autostart-steam：等待/拉起 steam://rungameid/4972120 累计时长与成就）
};

inline constexpr const char* kAutostartFlag          = "--autostart";
inline constexpr const char* kAutostartSteamFlag     = "--autostart-steam";
inline constexpr const char* kNoSteamFlag            = "--no-steam";
inline constexpr const char* kWaitLockReleaseFlag    = "--wait-lock-release";
inline constexpr unsigned int kSteamMainAppId        = 4972120u;
inline constexpr const char* kSteamRunGameIdUri      = "steam://rungameid/4972120";
inline constexpr const char* kKeyAutostartLaunchMode       = "ui.autostartLaunchMode";
inline constexpr const char* kKeySteamAutostartMode        = "ui.steamAutostartMode";
inline constexpr const char* kKeyAutostartUserOptOut       = "ui.autostartUserOptOut";
inline constexpr const char* kKeyAutostartInstallerApplied = "ui.autostartInstallerApplied";
inline constexpr int         kSteamColdBootWaitTimeoutMs    = 60000;
inline constexpr int         kSteamLockReleaseWaitTimeoutMs = 15000;

enum class StartupAutostartAction : int
{
    keepCurrent    = 0, // 保持当前 OS 注册表状态不变
    enableForUser  = 1, // 在真实用户上下文首次应用安装包默认开启
    disableForUser = 2  // 用户已显式关闭（ui.autostartUserOptOut=true），清理残留项
};

// 纯状态判定（Challenge 3）：
//   · ui.autostartUserOptOut == true 永远最高优先级（重装/升级绝不静默重新打开自启）；
//   · 未 opt-out 且尚未应用过安装包默认且 HKLM\...\InstallAutostart==1 -> 在真实用户上下文一次性写入 HKCU Run；
//   · 其他情况一律 keepCurrent。
inline StartupAutostartAction resolveStartupAutostartAction (
    bool installerRequested,
    bool userOptOut,
    bool installerAlreadyApplied,
    bool currentOsEnabled) noexcept
{
    if (userOptOut)
        return currentOsEnabled ? StartupAutostartAction::disableForUser
                                : StartupAutostartAction::keepCurrent;

    if (installerRequested && ! installerAlreadyApplied && ! currentOsEnabled)
        return StartupAutostartAction::enableForUser;

    return StartupAutostartAction::keepCurrent;
}

inline juce::String autostartLaunchModeToString (AutostartLaunchMode mode)
{
    return (mode == AutostartLaunchMode::tray) ? "tray" : "desktop";
}

inline AutostartLaunchMode autostartLaunchModeFromString (const juce::String& raw)
{
    return raw.trim().equalsIgnoreCase ("tray")
               ? AutostartLaunchMode::tray
               : AutostartLaunchMode::desktop;
}

inline juce::String steamAutostartModeToString (SteamAutostartMode mode)
{
    return (mode == SteamAutostartMode::steamClient) ? "steam_client" : "resident";
}

inline SteamAutostartMode steamAutostartModeFromString (const juce::String& raw)
{
    return raw.trim().equalsIgnoreCase ("steam_client")
               ? SteamAutostartMode::steamClient
               : SteamAutostartMode::resident;
}

inline const char* autostartArgForMode (SteamAutostartMode mode) noexcept
{
    return (mode == SteamAutostartMode::steamClient) ? kAutostartSteamFlag : kAutostartFlag;
}

inline juce::String buildWindowsAutostartCommand (const juce::String& exePath,
                                                  SteamAutostartMode mode = SteamAutostartMode::resident)
{
    const auto trimmed = exePath.trim();
    if (trimmed.isEmpty())
        return {};
    return "\"" + trimmed + "\" " + autostartArgForMode (mode);
}

inline bool hasCommandLineFlagExact (const juce::String& commandLine, const char* targetFlag)
{
    if (commandLine.isEmpty() || targetFlag == nullptr || targetFlag[0] == '\0')
        return false;

    const auto tokens = juce::StringArray::fromTokens (commandLine, true);
    for (const auto& rawTok : tokens)
    {
        const auto tok = rawTok.unquoted().trim();
        if (tok.equalsIgnoreCase (targetFlag))
            return true;
    }
    return false;
}

inline bool hasAutostartCommandLineFlag (const juce::String& commandLine)
{
    return hasCommandLineFlagExact (commandLine, kAutostartFlag);
}

inline bool hasAutostartSteamCommandLineFlag (const juce::String& commandLine)
{
    return hasCommandLineFlagExact (commandLine, kAutostartSteamFlag);
}

inline bool hasNoSteamCommandLineFlag (const juce::String& commandLine)
{
    return hasCommandLineFlagExact (commandLine, kNoSteamFlag);
}

inline bool hasWaitLockReleaseCommandLineFlag (const juce::String& commandLine)
{
    return hasCommandLineFlagExact (commandLine, kWaitLockReleaseFlag);
}

// 纯判定（v3.7.1 免 Steam 直启策略）：
//   · explicitSkipSteam（--autostart / --no-steam）→ 恒 false；
//   · hasDevSteamAppIdFile（开发构建目录存在 steam_appid.txt）→ true；
//   · steamAppIdEnv / steamGameIdEnv 精确匹配目标 AppID（由 Steam 客户端拉起注入）→ true；
//   · 其余直接双击 exe / 桌面 .lnk / 任务栏固定图标启动 → false（不唤起 Steam、不占正在游戏）。
inline bool shouldConnectSteamOnStartup (bool explicitSkipSteam,
                                         const juce::String& steamAppIdEnv,
                                         const juce::String& steamGameIdEnv,
                                         bool hasDevSteamAppIdFile,
                                         unsigned int targetAppId = kSteamMainAppId) noexcept
{
    if (explicitSkipSteam || targetAppId == 0u)
        return false;

    if (hasDevSteamAppIdFile)
        return true;

    const auto expected = juce::String (targetAppId);
    return steamAppIdEnv.trim() == expected || steamGameIdEnv.trim() == expected;
}

inline juce::String buildSteamHandoffHelperArguments (bool waitLockRelease)
{
    return waitLockRelease
               ? (juce::String (kAutostartSteamFlag) + " " + kWaitLockReleaseFlag)
               : juce::String (kAutostartSteamFlag);
}

inline bool isWindowsSteamActiveProcessReady (std::uint32_t pid,
                                              bool pidAlive,
                                              std::uint32_t activeUser) noexcept
{
    return pid != 0u && pidAlive && activeUser != 0u;
}

struct SteamHandoffStepResult
{
    bool readyToLaunch = false;
    bool shouldAbort   = false;
};

// 纯状态机步进（无阻塞）：
//   1) 若需等待旧实例释放单实例锁（[Relaunch via Steam]），锁未释放前严禁触发 steam://，
//      避免新实例撞锁静默退出（15s 兜底放弃避免孤儿助手常驻）；
//   2) 锁释放后（或冷启动 --autostart-steam），等待 Steam 客户端登录就绪（ActiveUser!=0），
//      冷启动宽容窗口 60s（兼容 Steam 更新与登录），超时后降级发起 URI 交棒。
inline SteamHandoffStepResult evaluateSteamHandoffStep (
    bool waitLockRelease,
    bool singleInstanceLockFree,
    bool steamClientReady,
    int  elapsedMs,
    int  maxWaitLockMs  = kSteamLockReleaseWaitTimeoutMs,
    int  maxWaitSteamMs = kSteamColdBootWaitTimeoutMs) noexcept
{
    SteamHandoffStepResult out;
    if (waitLockRelease && ! singleInstanceLockFree)
    {
        if (elapsedMs >= maxWaitLockMs)
            out.shouldAbort = true;
        return out;
    }

    if (steamClientReady || elapsedMs >= maxWaitSteamMs)
        out.readyToLaunch = true;

    return out;
}

inline bool isAutostartPlatformSupported() noexcept
{
   #if JUCE_WINDOWS || JUCE_MAC
    return true;
   #else
    return false;
   #endif
}

namespace detail
{
    inline std::atomic<bool>& dryRunState() noexcept
    {
        static std::atomic<bool> state { false };
        return state;
    }

    inline std::atomic<int>& dryRunSteamMode() noexcept
    {
        static std::atomic<int> mode { (int) SteamAutostartMode::resident };
        return mode;
    }

    inline bool isAutostartDryRunMode() noexcept
    {
        return juce::SystemStats::getEnvironmentVariable ("Y2KM_DISABLE_OS_AUTOSTART", {}).isNotEmpty()
            || juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", {}).isNotEmpty();
    }

   #if JUCE_MAC
    inline juce::File getMacLaunchAgentPlistFile()
    {
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory)
            .getChildFile ("Library")
            .getChildFile ("LaunchAgents")
            .getChildFile ("cn.iisaacbeats.y2kmeter.plist");
    }
   #endif

    inline juce::String escapeXmlText (const juce::String& s)
    {
        return s.replace ("&", "&amp;")
                .replace ("<", "&lt;")
                .replace (">", "&gt;")
                .replace ("\"", "&quot;")
                .replace ("'", "&apos;");
    }

    inline bool syncMacLaunchAgent (const juce::File& plistFile, const juce::String& exePath,
                                    SteamAutostartMode mode)
    {
        if (exePath.isEmpty())
            return false;

        const juce::String xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
            "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            "<plist version=\"1.0\">\n"
            "<dict>\n"
            "    <key>Label</key>\n"
            "    <string>cn.iisaacbeats.y2kmeter</string>\n"
            "    <key>ProgramArguments</key>\n"
            "    <array>\n"
            "        <string>" + escapeXmlText (exePath) + "</string>\n"
            "        <string>" + juce::String (autostartArgForMode (mode)) + "</string>\n"
            "    </array>\n"
            "    <key>RunAtLoad</key>\n"
            "    <true/>\n"
            "    <key>KeepAlive</key>\n"
            "    <false/>\n"
            "</dict>\n"
            "</plist>\n";
        // Replacing an unchanged LaunchAgent can trigger another background item notification.
        if (plistFile.existsAsFile() && plistFile.loadFileAsString() == xml)
            return true;

        if (plistFile.getParentDirectory().createDirectory().failed())
            return false;
        return plistFile.replaceWithText (xml, false, false, "\n");
    }
} // namespace detail

inline SteamAutostartMode getDryRunSteamAutostartMode() noexcept
{
    return static_cast<SteamAutostartMode> (detail::dryRunSteamMode().load (std::memory_order_acquire));
}

// 只读查询本机安装器是否显式取消了开机自启（HKLM\Software\iisaacbeats.cn\Y2Kmeter\InstallAutostart == 0）。
//   · v3.7.3 起软件全渠道（Steam / 便携版 / macOS / 安装包默认）首次启动均默认开启开机自启；
//   · 仅当 Windows 安装向导中用户主动取消勾选了自启任务（写入 InstallAutostart=0）时返回 false；
//   · 测试/Dry-Run 模式下绝不触碰真实 HKLM，返回 true。
inline bool isDefaultAutostartAllowedByMachineRegistry() noexcept
{
    if (detail::isAutostartDryRunMode())
        return true;

   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    const LONG res = ::RegOpenKeyExW (
        HKEY_LOCAL_MACHINE,
        L"Software\\iisaacbeats.cn\\Y2Kmeter",
        0,
        KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        &hKey);
    if (res != ERROR_SUCCESS || hKey == nullptr)
        return true;

    DWORD val = 1;
    DWORD size = sizeof (val);
    DWORD type = 0;
    const bool explicitlyDisabled =
        (::RegQueryValueExW (hKey, L"InstallAutostart", nullptr, &type,
                             reinterpret_cast<BYTE*> (&val), &size) == ERROR_SUCCESS)
        && (type == REG_DWORD)
        && (val == 0);
    ::RegCloseKey (hKey);
    return ! explicitlyDisabled;
   #else
    return true;
   #endif
}

// 只读查询安装器写入的每机器默认自启意图（HKLM\Software\iisaacbeats.cn\Y2Kmeter\InstallAutostart）。
//   · 测试/Dry-Run 模式下恒返回 false（绝不触碰或依赖本机真实 HKLM）。
//   · 仅用于真实用户首次启动一次性同步，受 ui.autostartUserOptOut 严格压制。
inline bool readInstallerAutostartDefaultFromMachineRegistry() noexcept
{
    if (detail::isAutostartDryRunMode())
        return false;

   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    const LONG res = ::RegOpenKeyExW (
        HKEY_LOCAL_MACHINE,
        L"Software\\iisaacbeats.cn\\Y2Kmeter",
        0,
        KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        &hKey);
    if (res != ERROR_SUCCESS || hKey == nullptr)
        return false;

    DWORD val = 0;
    DWORD size = sizeof (val);
    DWORD type = 0;
    const bool ok = (::RegQueryValueExW (hKey, L"InstallAutostart", nullptr, &type,
                                         reinterpret_cast<BYTE*> (&val), &size) == ERROR_SUCCESS)
                 && (type == REG_DWORD)
                 && (val != 0);
    ::RegCloseKey (hKey);
    return ok;
   #else
    return false;
   #endif
}

inline bool isLaunchAtLoginEnabled()
{
    if (detail::isAutostartDryRunMode())
        return detail::dryRunState().load (std::memory_order_acquire);

   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    const LONG openRes = ::RegOpenKeyExW (
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0,
        KEY_QUERY_VALUE,
        &hKey);
    if (openRes != ERROR_SUCCESS || hKey == nullptr)
        return false;

    DWORD type = 0;
    DWORD byteLen = 0;
    const LONG queryRes = ::RegQueryValueExW (hKey, L"Y2Kmeter", nullptr, &type, nullptr, &byteLen);
    ::RegCloseKey (hKey);
    return (queryRes == ERROR_SUCCESS)
        && (type == REG_SZ || type == REG_EXPAND_SZ)
        && (byteLen > sizeof (wchar_t));
   #elif JUCE_MAC
    return detail::getMacLaunchAgentPlistFile().existsAsFile();
   #else
    return false;
   #endif
}

inline bool setLaunchAtLoginEnabled (bool enable, SteamAutostartMode mode = SteamAutostartMode::resident)
{
    if (detail::isAutostartDryRunMode())
    {
        detail::dryRunState().store (enable, std::memory_order_release);
        if (enable)
            detail::dryRunSteamMode().store ((int) mode, std::memory_order_release);
        return true;
    }

   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    const LONG openRes = ::RegCreateKeyExW (
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE,
        nullptr,
        &hKey,
        nullptr);
    if (openRes != ERROR_SUCCESS || hKey == nullptr)
        return false;

    bool ok = false;
    if (enable)
    {
        const auto exePath = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                 .getFullPathName();
        if (exePath.isNotEmpty())
        {
            const juce::String cmd = buildWindowsAutostartCommand (exePath, mode);
            const auto wide = cmd.toWideCharPointer();
            const DWORD bytes = (DWORD) ((std::wcslen (wide) + 1u) * sizeof (wchar_t));
            ok = (::RegSetValueExW (hKey,
                                    L"Y2Kmeter",
                                    0,
                                    REG_SZ,
                                    reinterpret_cast<const BYTE*> (wide),
                                    bytes) == ERROR_SUCCESS);
        }
    }
    else
    {
        const LONG delRes = ::RegDeleteValueW (hKey, L"Y2Kmeter");
        ok = (delRes == ERROR_SUCCESS || delRes == ERROR_FILE_NOT_FOUND);
    }

    ::RegCloseKey (hKey);
    return ok;
   #elif JUCE_MAC
    const auto plistFile = detail::getMacLaunchAgentPlistFile();
    if (! enable)
        return ! plistFile.existsAsFile() || plistFile.deleteFile();

    const auto exePath = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                             .getFullPathName();
    return detail::syncMacLaunchAgent (plistFile, exePath, mode);
   #else
    juce::ignoreUnused (enable, mode);
    return false;
   #endif
}

// 轻量探测 Steam 客户端是否已完全登录就绪（零快照、零阻塞）：
//   Windows 同时要求 ActiveProcess\pid 存活且 ActiveProcess\ActiveUser != 0，
//   避免在 Steam 自更新或登录弹窗阶段提前交棒导致重启超时/失败。
inline bool isSteamClientRunningNow() noexcept
{
   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW (HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS
        || hKey == nullptr)
        return false;

    DWORD pid = 0;
    DWORD pidSize = sizeof (pid);
    DWORD pidType = 0;
    const bool hasPid = (::RegQueryValueExW (hKey, L"pid", nullptr, &pidType,
                                             reinterpret_cast<BYTE*> (&pid), &pidSize) == ERROR_SUCCESS)
                     && (pidType == REG_DWORD)
                     && (pid != 0);

    DWORD activeUser = 0;
    DWORD userSize = sizeof (activeUser);
    DWORD userType = 0;
    const bool hasUser = (::RegQueryValueExW (hKey, L"ActiveUser", nullptr, &userType,
                                              reinterpret_cast<BYTE*> (&activeUser), &userSize) == ERROR_SUCCESS)
                      && (userType == REG_DWORD);
    ::RegCloseKey (hKey);

    if (! hasPid || ! hasUser || activeUser == 0)
        return false;

    HANDLE proc = ::OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc == nullptr)
        return false;
    DWORD exitCode = 0;
    const bool alive = (::GetExitCodeProcess (proc, &exitCode) != FALSE) && (exitCode == STILL_ACTIVE);
    ::CloseHandle (proc);
    return isWindowsSteamActiveProcessReady ((std::uint32_t) pid, alive, (std::uint32_t) activeUser);
   #elif JUCE_MAC
    return y2k::maclifecycle::isSteamClientRunning();
   #else
    return false;
   #endif
}

// 启动独立无锁交棒助手进程（不占用 juceAppLock_Y2Kmeter，待旧实例完全退出释放锁后再拉起 steam://rungameid/4972120）
inline bool spawnDetachedSteamHandoffHelper (
    const juce::String& exePath,
    bool waitLockRelease = true,
    std::function<bool (const juce::String&, const juce::String&)> spawner = {})
{
    const auto trimmed = exePath.trim();
    if (trimmed.isEmpty())
        return false;

    const auto args = buildSteamHandoffHelperArguments (waitLockRelease);
    if (spawner)
        return spawner (trimmed, args);

    if (detail::isAutostartDryRunMode())
        return true;

   #if JUCE_WINDOWS
    const juce::String fullCmd = "\"" + trimmed + "\" " + args;
    std::wstring cmdBuf (fullCmd.toWideCharPointer());
    std::wstring exeBuf (trimmed.toWideCharPointer());

    STARTUPINFOW si {};
    si.cb = sizeof (si);
    PROCESS_INFORMATION pi {};
    const BOOL ok = ::CreateProcessW (
        exeBuf.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        FALSE,
        DETACHED_PROCESS | CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);
    if (ok != FALSE)
    {
        if (pi.hThread  != nullptr) ::CloseHandle (pi.hThread);
        if (pi.hProcess != nullptr) ::CloseHandle (pi.hProcess);
        return true;
    }
    return false;
   #else
    juce::StringArray argv;
    argv.add (trimmed);
    argv.add (kAutostartSteamFlag);
    if (waitLockRelease)
        argv.add (kWaitLockReleaseFlag);
    juce::ChildProcess proc;
    return proc.start (argv);
   #endif
}

// 经由 steam://rungameid/4972120 交棒 Steam 客户端拉起本应用（无 CMD 闪黑窗，支持单测注入 opener）
inline bool launchViaSteamClientUri (const juce::String& uri = kSteamRunGameIdUri,
                                     std::function<bool (const juce::String&)> opener = {})
{
    const auto trimmed = uri.trim();
    if (! trimmed.startsWithIgnoreCase ("steam://"))
        return false;

    if (opener)
        return opener (trimmed);

    if (detail::isAutostartDryRunMode())
        return true;

   #if JUCE_WINDOWS
    const auto wide = trimmed.toWideCharPointer();
    const auto res = reinterpret_cast<std::intptr_t> (
        ::ShellExecuteW (nullptr, L"open", wide, nullptr, nullptr, SW_SHOWNORMAL));
    return res > 32;
   #elif JUCE_MAC
    return y2k::maclifecycle::openExternalUri (trimmed.toRawUTF8());
   #else
    return false;
   #endif
}

} // namespace y2k::standalone
