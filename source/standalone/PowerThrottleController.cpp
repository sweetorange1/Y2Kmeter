#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/MacAppLifecycle.h"

#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <tlhelp32.h>
#endif

namespace y2k::standalone
{

namespace
{
    bool isIgnoredDesktopShellClass (const char* cls) noexcept
    {
        if (cls == nullptr || cls[0] == '\0')
            return false;

        static const char* const kIgnored[] = {
            "Progman",
            "WorkerW",
            "Shell_TrayWnd",
            "Shell_SecondaryTrayWnd",
            "NotifyIconOverflowWindow",
            "TaskListThumbnailWnd",
            "Windows.UI.Core.CoreWindow"
        };
        for (const char* name : kIgnored)
            if (std::strcmp (cls, name) == 0)
                return true;
        return false;
    }
} // namespace

bool isKnownBroadcasterProcessName (const juce::String& exeNameOrPath) noexcept
{
    auto name = exeNameOrPath.trim();
    if (name.isEmpty())
        return false;

    const int slash = juce::jmax (name.lastIndexOfChar ('/'), name.lastIndexOfChar ('\\'));
    if (slash >= 0)
        name = name.substring (slash + 1);

    if (name.endsWithIgnoreCase (".exe"))
        name = name.dropLastCharacters (4);
    name = name.trim();
    if (name.isEmpty())
        return false;

    const auto lower = name.toLowerCase();

    // 1) OBS Studio
    if (lower == "obs64" || lower == "obs32" || lower == "obs")
        return true;

    // 2) Streamlabs OBS / Streamlabs Desktop
    if (lower == "streamlabs obs" || lower == "streamlabs desktop" || lower == "streamlabs")
        return true;

    // 3) XSplit Broadcaster / Gamecaster
    if (lower == "xsplit" || lower.startsWith ("xsplit.") || lower.startsWith ("xsplit "))
        return true;

    // 4) PRISM Live Studio
    if (lower == "prismlivestudio" || lower == "prismlivestudio64" || lower == "prism live studio")
        return true;

    // 5) Twitch Studio
    if (lower == "twitchstudio" || lower == "twitchstudioagent" || lower == "twitch studio")
        return true;

    // 6) B站直播姬
    if (lower == "livehime" || lower == "bilibili livehime" || lower.startsWith ("livehime"))
        return true;

    // 7) 抖音直播伴侣（中文进程名 "直播伴侣" UTF-8 + 常见组件名）
    static const juce::String kDouyinMateZh = juce::String::fromUTF8 ("\xe7\x9b\xb4\xe6\x92\xad\xe4\xbc\xb4\xe4\xbe\xa3");
    if (name == kDouyinMateZh
        || name.contains (kDouyinMateZh)
        || lower == "douyinlivestudio"
        || lower == "webcastmate"
        || lower == "mediasdk_server"
        || lower == "awemelive")
        return true;

    return false;
}

bool BroadcasterProcessMonitor::isBroadcasterRunning (double nowSeconds) noexcept
{
    if (testOverrideActive_)
        return testOverrideRunning_;

    if (lastProbeSeconds_ > -1.0e8
        && nowSeconds >= lastProbeSeconds_
        && (nowSeconds - lastProbeSeconds_) < kBroadcasterProbeIntervalSeconds)
    {
        return cachedRunning_;
    }

    lastProbeSeconds_ = nowSeconds;
    bool found = false;

   #if JUCE_WINDOWS
    HANDLE snap = ::CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W pe {};
        pe.dwSize = sizeof (pe);
        if (::Process32FirstW (snap, &pe) != FALSE)
        {
            do
            {
                if (isKnownBroadcasterProcessName (juce::String (pe.szExeFile)))
                {
                    found = true;
                    break;
                }
            }
            while (::Process32NextW (snap, &pe) != FALSE);
        }
        ::CloseHandle (snap);
    }
   #endif

    cachedRunning_ = found;
    return cachedRunning_;
}

bool isExternalFullscreenOccluder (int rectLeft, int rectTop, int rectRight, int rectBottom,
                                   int monLeft,  int monTop,  int monRight,  int monBottom,
                                   bool isOwnProcess,
                                   bool isMinimised,
                                   bool isVisible,
                                   bool isTransparentOverlay,
                                   const char* windowClassUtf8) noexcept
{
    if (isOwnProcess || isMinimised || ! isVisible || isTransparentOverlay)
        return false;

    if (isIgnoredDesktopShellClass (windowClassUtf8))
        return false;

    const int monW = monRight  - monLeft;
    const int monH = monBottom - monTop;
    if (monW <= 0 || monH <= 0)
        return false;

    constexpr int kTolPx = 2;
    return (rectLeft   <= monLeft   + kTolPx)
        && (rectTop    <= monTop    + kTolPx)
        && (rectRight  >= monRight  - kTolPx)
        && (rectBottom >= monBottom - kTolPx);
}

OsOcclusionProbeResult evaluateMonitorOcclusionQuery (const MonitorOcclusionQuery& q) noexcept
{
    OsOcclusionProbeResult out;
    out.screenLockedOrAsleep = q.screenLockedOrAsleep;

    if (q.qunsD3dFullscreen && ! q.fgIsOwnProcess)
    {
        out.fullscreenOccluded = true;
        return out;
    }

    // 无边框全屏：仅当外部前台窗口与 Y2K Meter 处于同一显示器且完全覆盖本显示器时才冻结；
    // 副屏桌搭（游戏/全屏视频在主屏、Y2K Meter 在副屏）绝不误冻结！
    if (q.fgSameMonitorAsApp
        && isExternalFullscreenOccluder (
            q.fgLeft, q.fgTop, q.fgRight, q.fgBottom,
            q.ownMonLeft, q.ownMonTop, q.ownMonRight, q.ownMonBottom,
            q.fgIsOwnProcess,
            q.fgIsMinimised,
            q.fgIsVisible,
            q.fgIsTransparent,
            q.fgWindowClassUtf8))
    {
        out.fullscreenOccluded = true;
    }

    return out;
}

OsOcclusionProbeResult probeOsPowerOcclusion (void* ownMainWindowHandle) noexcept
{
    OsOcclusionProbeResult out;

   #if JUCE_WINDOWS
    MonitorOcclusionQuery q;

    // 1) 系统锁屏 / 安全桌面探测：锁屏或 UAC 桌面时 OpenInputDesktop 返回 nullptr
    if (HDESK hInput = ::OpenInputDesktop (0, FALSE, DESKTOP_READOBJECTS))
    {
        ::CloseDesktop (hInput);
    }
    else
    {
        const DWORD err = ::GetLastError();
        if (err == ERROR_ACCESS_DENIED || err == ERROR_INVALID_FUNCTION || err == ERROR_GEN_FAILURE)
            q.screenLockedOrAsleep = true;
    }

    // 2) Windows 官方全屏/离开状态查询（极低开销，无进程枚举）
    const DWORD ownPid = ::GetCurrentProcessId();
    HWND fg = ::GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg != nullptr)
        ::GetWindowThreadProcessId (fg, &fgPid);
    q.fgIsOwnProcess = (fg != nullptr && fgPid == ownPid);

    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED (::SHQueryUserNotificationState (&quns)))
    {
        if (quns == QUNS_NOT_PRESENT)
            q.screenLockedOrAsleep = true;
        else if (quns == QUNS_RUNNING_D3D_FULL_SCREEN && ! q.fgIsOwnProcess)
            q.qunsD3dFullscreen = true;
    }

    // 3) 仅针对 Y2K Meter 实际所在显示器（ownMainWindowHandle -> HMONITOR）检测无边框全屏遮挡
    char clsUtf8[256] {};
    if (! q.qunsD3dFullscreen && fg != nullptr
        && fg != ::GetDesktopWindow() && fg != ::GetShellWindow())
    {
        HWND ownHwnd = reinterpret_cast<HWND> (ownMainWindowHandle);
        HMONITOR ownMon = (ownHwnd != nullptr && ::IsWindow (ownHwnd))
                              ? ::MonitorFromWindow (ownHwnd, MONITOR_DEFAULTTONEAREST)
                              : nullptr;
        HMONITOR fgMon  = ::MonitorFromWindow (fg, MONITOR_DEFAULTTONEAREST);
        HMONITOR targetMon = (ownMon != nullptr) ? ownMon : fgMon;

        RECT wr {};
        MONITORINFO targetMi {};
        targetMi.cbSize = sizeof (targetMi);
        if (targetMon != nullptr && ::GetWindowRect (fg, &wr) && ::GetMonitorInfoW (targetMon, &targetMi))
        {
            wchar_t clsW[128] {};
            ::GetClassNameW (fg, clsW, 127);
            ::WideCharToMultiByte (CP_UTF8, 0, clsW, -1, clsUtf8, sizeof (clsUtf8) - 1, nullptr, nullptr);

            const LONG_PTR ex = ::GetWindowLongPtrW (fg, GWL_EXSTYLE);
            q.fgSameMonitorAsApp = (ownMon == nullptr) || (fgMon == ownMon);
            q.fgLeft             = wr.left;
            q.fgTop              = wr.top;
            q.fgRight            = wr.right;
            q.fgBottom           = wr.bottom;
            q.ownMonLeft         = targetMi.rcMonitor.left;
            q.ownMonTop          = targetMi.rcMonitor.top;
            q.ownMonRight        = targetMi.rcMonitor.right;
            q.ownMonBottom       = targetMi.rcMonitor.bottom;
            q.fgIsMinimised      = (::IsIconic (fg) != FALSE);
            q.fgIsVisible        = (::IsWindowVisible (fg) != FALSE);
            q.fgIsTransparent    = ((ex & WS_EX_TRANSPARENT) != 0);
            q.fgWindowClassUtf8  = clsUtf8;
        }
        else
        {
            q.fgSameMonitorAsApp = false;
        }
    }
    else
    {
        q.fgSameMonitorAsApp = false;
    }

    out = evaluateMonitorOcclusionQuery (q);
   #elif JUCE_MAC
    out.screenLockedOrAsleep = y2k::maclifecycle::isMacScreenLockedOrCaptured (ownMainWindowHandle);
   #else
    juce::ignoreUnused (ownMainWindowHandle);
   #endif

    return out;
}

PowerThrottleDecision PowerThrottleController::evaluate (const PowerThrottleInput& in) noexcept
{
    const PowerThrottleMode prevMode = mode_;
    const int ecoFpsClamped = juce::jlimit (10, 15, in.ecoFps);

    auto makeDecision = [&] (PowerThrottleMode target) noexcept -> PowerThrottleDecision
    {
        mode_ = target;
        PowerThrottleDecision d;
        d.mode    = target;
        d.changed = (target != prevMode);
        if (target == PowerThrottleMode::frozen)
        {
            d.effectiveFpsLimit = 0;
            d.glRenderPaused    = true;
            d.analysisPaused    = true;
        }
        else if (target == PowerThrottleMode::silenceEco)
        {
            const int userCap = (in.userRequestedFps <= 0) ? 120 : in.userRequestedFps;
            d.effectiveFpsLimit = juce::jmin (userCap, ecoFpsClamped);
            d.glRenderPaused    = false;
            d.analysisPaused    = false;
        }
        else
        {
            d.effectiveFpsLimit = in.userRequestedFps;
            d.glRenderPaused    = false;
            d.analysisPaused    = false;
        }
        return d;
    };

    if (! in.autoPowerSaveEnabled || in.captureProtected)
    {
        silenceStartSeconds_ = -1.0;
        return makeDecision (PowerThrottleMode::normal);
    }

    if (in.fullscreenOccluded || in.screenLockedOrAsleep)
    {
        silenceStartSeconds_ = -1.0;
        return makeDecision (PowerThrottleMode::frozen);
    }

    // 离开全屏冻结态：立刻无感恢复 normal，并重置静音计时
    if (prevMode == PowerThrottleMode::frozen)
    {
        silenceStartSeconds_ = -1.0;
        return makeDecision (PowerThrottleMode::normal);
    }

    // MilkDrop 在场（嵌入画布或独立浮窗可见）：节能模式下绝不触发 15fps 静音降帧，
    // 始终保持用户请求的完整帧率让 MilkDrop 丝滑渲染（全屏遮挡/锁屏 frozen 仍正常生效）。
    if (in.hasActiveMilkdrop)
    {
        silenceStartSeconds_ = -1.0;
        return makeDecision (PowerThrottleMode::normal);
    }

    const bool audioActive = (in.latestAudioRmsDb > kPowerSilenceThresholdDb);
    if (audioActive)
    {
        silenceStartSeconds_ = -1.0;
        return makeDecision (PowerThrottleMode::normal);
    }

    if (silenceStartSeconds_ < 0.0 || in.nowSeconds < silenceStartSeconds_)
        silenceStartSeconds_ = in.nowSeconds;

    const bool recentInteraction = (in.lastInteractionSeconds >= 0.0)
                                && ((in.nowSeconds - in.lastInteractionSeconds) < kPowerInteractionGraceSeconds);
    if (recentInteraction)
        return makeDecision (PowerThrottleMode::normal);

    if ((in.nowSeconds - silenceStartSeconds_) >= kPowerSilenceHoldSeconds)
        return makeDecision (PowerThrottleMode::silenceEco);

    return makeDecision (PowerThrottleMode::normal);
}

} // namespace y2k::standalone
