#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/MacAppLifecycle.h"

#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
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

OsOcclusionProbeResult probeOsPowerOcclusion (void* ownMainWindowHandle) noexcept
{
    OsOcclusionProbeResult out;
    juce::ignoreUnused (ownMainWindowHandle);

   #if JUCE_WINDOWS
    // 1) 系统锁屏 / 安全桌面探测：锁屏或 UAC 桌面时 OpenInputDesktop 返回 nullptr
    if (HDESK hInput = ::OpenInputDesktop (0, FALSE, DESKTOP_READOBJECTS))
    {
        ::CloseDesktop (hInput);
    }
    else
    {
        const DWORD err = ::GetLastError();
        // ACCESS_DENIED / INVALID_FUNCTION 等发生在锁屏或 Winlogon 安全桌面
        if (err == ERROR_ACCESS_DENIED || err == ERROR_INVALID_FUNCTION || err == ERROR_GEN_FAILURE)
            out.screenLockedOrAsleep = true;
    }

    // 2) Windows 官方全屏/离开状态查询（极低开销，无进程枚举）
    const DWORD ownPid = ::GetCurrentProcessId();
    HWND fg = ::GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg != nullptr)
        ::GetWindowThreadProcessId (fg, &fgPid);
    const bool fgIsOwnProcess = (fg != nullptr && fgPid == ownPid);

    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED (::SHQueryUserNotificationState (&quns)))
    {
        if (quns == QUNS_NOT_PRESENT)
            out.screenLockedOrAsleep = true;
        else if (quns == QUNS_RUNNING_D3D_FULL_SCREEN && ! fgIsOwnProcess)
            out.fullscreenOccluded = true;
    }

    // 3) 无边框全屏游戏/视频遮挡检测（排除自身进程、桌面外壳与点击穿透覆层）
    if (! out.fullscreenOccluded && fg != nullptr
        && fg != ::GetDesktopWindow() && fg != ::GetShellWindow())
    {
        RECT wr {};
        HMONITOR mon = ::MonitorFromWindow (fg, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (mon != nullptr && ::GetWindowRect (fg, &wr) && ::GetMonitorInfoW (mon, &mi))
        {
            wchar_t clsW[128] {};
            ::GetClassNameW (fg, clsW, 127);
            char clsUtf8[256] {};
            ::WideCharToMultiByte (CP_UTF8, 0, clsW, -1, clsUtf8, sizeof (clsUtf8) - 1, nullptr, nullptr);

            const LONG_PTR ex = ::GetWindowLongPtrW (fg, GWL_EXSTYLE);
            const bool isTransparentOverlay = ((ex & WS_EX_TRANSPARENT) != 0);

            if (isExternalFullscreenOccluder (
                    wr.left, wr.top, wr.right, wr.bottom,
                    mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom,
                    fgIsOwnProcess,
                    ::IsIconic (fg) != FALSE,
                    ::IsWindowVisible (fg) != FALSE,
                    isTransparentOverlay,
                    clsUtf8))
            {
                out.fullscreenOccluded = true;
            }
        }
    }
   #elif JUCE_MAC
    out.screenLockedOrAsleep = y2k::maclifecycle::isMacScreenLockedOrCaptured();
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

    if (! in.autoPowerSaveEnabled)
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
