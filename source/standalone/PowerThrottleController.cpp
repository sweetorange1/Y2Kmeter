#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/MacAppLifecycle.h"

#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <dwmapi.h>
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
            "Windows.UI.Core.CoreWindow",
            "MultitaskingViewFrame",
            "TaskSwitcherWnd"
        };
        for (const char* name : kIgnored)
            if (std::strcmp (cls, name) == 0)
                return true;
        return false;
    }

   #if JUCE_WINDOWS
    using FnDwmGetWindowAttribute = HRESULT (WINAPI*) (HWND, DWORD, PVOID, DWORD);

    FnDwmGetWindowAttribute getDwmGetWindowAttributeFn() noexcept
    {
        static FnDwmGetWindowAttribute fn = []() noexcept -> FnDwmGetWindowAttribute
        {
            HMODULE mod = ::GetModuleHandleW (L"dwmapi.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"dwmapi.dll");
            return mod != nullptr
                       ? reinterpret_cast<FnDwmGetWindowAttribute> (::GetProcAddress (mod, "DwmGetWindowAttribute"))
                       : nullptr;
        }();
        return fn;
    }

    bool isWindowCloakedByDwm (HWND hwnd) noexcept
    {
        if (auto fn = getDwmGetWindowAttributeFn())
        {
            DWORD cloaked = 0;
            if (SUCCEEDED (fn (hwnd, DWMWA_CLOAKED, &cloaked, sizeof (cloaked))) && cloaked != 0)
                return true;
        }
        return false;
    }

    bool getVisibleWindowRectPx (HWND hwnd, RECT& out) noexcept
    {
        if (auto fn = getDwmGetWindowAttributeFn())
        {
            RECT ext {};
            if (SUCCEEDED (fn (hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof (ext)))
                && ext.right > ext.left && ext.bottom > ext.top)
            {
                out = ext;
                return true;
            }
        }
        return ::GetWindowRect (hwnd, &out) != FALSE;
    }

    // 检查 ownHwnd 在 Win32 Z 序上是否严格位于 fgHwnd 之上：
    //   · 例如 Y2K Meter 开启「窗口置顶」（WS_EX_TOPMOST，默认开启）悬浮于全屏视频、无边框游戏、
    //     或自动隐藏任务栏下的最大化应用之上时，ownHwnd 完全可见且未被 fgHwnd 遮挡。
    bool isOwnHwndAboveForegroundInZOrder (HWND ownHwnd, HWND fgHwnd) noexcept
    {
        if (ownHwnd == nullptr || fgHwnd == nullptr || ownHwnd == fgHwnd)
            return false;
        if (! ::IsWindow (ownHwnd) || ! ::IsWindowVisible (ownHwnd) || ::IsIconic (ownHwnd))
            return false;

        const bool ownTopmost = ((::GetWindowLongPtrW (ownHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
        const bool fgTopmost  = ((::GetWindowLongPtrW (fgHwnd,  GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
        if (ownTopmost && ! fgTopmost)
            return true;
        if (! ownTopmost && fgTopmost)
            return false;

        HWND cur = ::GetWindow (fgHwnd, GW_HWNDPREV);
        for (int steps = 0; cur != nullptr && steps < 4096; ++steps)
        {
            if (cur == ownHwnd)
                return true;
            cur = ::GetWindow (cur, GW_HWNDPREV);
        }
        return false;
    }
   #endif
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

#if JUCE_WINDOWS
namespace
{
    bool isKnownBroadcasterProcessNameWide (const wchar_t* rawPath) noexcept
    {
        if (rawPath == nullptr || rawPath[0] == L'\0')
            return false;

        const wchar_t* base = rawPath;
        for (const wchar_t* p = rawPath; *p != L'\0'; ++p)
            if (*p == L'/' || *p == L'\\')
                base = p + 1;

        while (*base == L' ' || *base == L'\t')
            ++base;

        size_t len = 0;
        while (base[len] != L'\0')
            ++len;
        while (len > 0 && (base[len - 1] == L' ' || base[len - 1] == L'\t'))
            --len;

        auto toLowerAscii = [] (wchar_t c) noexcept -> wchar_t
        {
            return (c >= L'A' && c <= L'Z') ? (wchar_t) (c + (L'a' - L'A')) : c;
        };

        if (len >= 4
            && base[len - 4] == L'.'
            && toLowerAscii (base[len - 3]) == L'e'
            && toLowerAscii (base[len - 2]) == L'x'
            && toLowerAscii (base[len - 1]) == L'e')
        {
            len -= 4;
            while (len > 0 && (base[len - 1] == L' ' || base[len - 1] == L'\t'))
                --len;
        }

        if (len == 0 || len >= 96)
            return len >= 96 ? isKnownBroadcasterProcessName (juce::String (rawPath)) : false;

        wchar_t lower[96];
        for (size_t i = 0; i < len; ++i)
            lower[i] = toLowerAscii (base[i]);
        lower[len] = L'\0';

        auto eq = [&] (const wchar_t* lit) noexcept -> bool { return std::wcscmp (lower, lit) == 0; };
        auto starts = [&] (const wchar_t* pre, size_t n) noexcept -> bool
        {
            return len >= n && std::wmemcmp (lower, pre, n) == 0;
        };

        if (eq (L"obs64") || eq (L"obs32") || eq (L"obs"))
            return true;
        if (eq (L"streamlabs obs") || eq (L"streamlabs desktop") || eq (L"streamlabs"))
            return true;
        if (eq (L"xsplit") || starts (L"xsplit.", 7) || starts (L"xsplit ", 7))
            return true;
        if (eq (L"prismlivestudio") || eq (L"prismlivestudio64") || eq (L"prism live studio"))
            return true;
        if (eq (L"twitchstudio") || eq (L"twitchstudioagent") || eq (L"twitch studio"))
            return true;
        if (eq (L"livehime") || eq (L"bilibili livehime") || starts (L"livehime", 8))
            return true;
        if (eq (L"douyinlivestudio") || eq (L"webcastmate") || eq (L"mediasdk_server") || eq (L"awemelive"))
            return true;
        if (std::wcsstr (lower, L"\u76F4\u64AD\u4F34\u4FA3") != nullptr)
            return true;

        return false;
    }
}
#endif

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
                if (isKnownBroadcasterProcessNameWide (pe.szExeFile))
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

    if (q.fgIsOwnProcess || q.fgIsMinimised || ! q.fgIsVisible || q.fgIsCloaked || q.fgIsTransparent)
        return out;

    if (isIgnoredDesktopShellClass (q.fgWindowClassUtf8))
        return out;

    // 物理可见性守卫：当自身窗口在 Z 序上严格位于前台窗口之上（如默认置顶浮于全屏视频、无边框游戏、
    // 或自动隐藏任务栏的最大化应用之上），自身窗口并未被遮挡，绝不误进入「已暂停」冻结态！
    if (q.respectOwnZOrderAboveForeground && q.ownWindowAboveForeground)
        return out;

    // 多显示器隔离：无论无边框全屏还是 Win10/11 FSO/D3D 全屏（QUNS_RUNNING_D3D_FULL_SCREEN），
    // 只有外部前台窗口与本窗口处于同一显示器时才算遮挡；副屏桌搭绝不因主屏游戏/视频而误冻结！
    if (! q.fgSameMonitorAsApp)
        return out;

    if (isExternalFullscreenOccluder (
            q.fgLeft, q.fgTop, q.fgRight, q.fgBottom,
            q.ownMonLeft, q.ownMonTop, q.ownMonRight, q.ownMonBottom,
            q.fgIsOwnProcess,
            q.fgIsMinimised,
            q.fgIsVisible,
            q.fgIsTransparent,
            q.fgWindowClassUtf8))
    {
        out.fullscreenOccluded = true;
        return out;
    }

    // QUNS_RUNNING_D3D_FULL_SCREEN 兼容与 Alt+Tab 防卡死守卫：
    //   Windows 10/11 在无边框/FSO/D3D 游戏运行期间按 Alt+Tab 切回桌面普通窗口或最大化浏览器/聊天窗口时，
    //   只要游戏仍在后台存活，SHQueryUserNotificationState 往往持续返回 QUNS_RUNNING_D3D_FULL_SCREEN。
    //   仅当前台窗口本身确为锚定在显示器左上角、无常规标题栏且非任务栏工作区最大化窗（如低分辨率独占 D3D 切换态）时，
    //   才采信 qunsD3dFullscreen；一旦前台已切为普通窗口或最大化桌面应用，立即解除冻结恢复渲染！
    if (q.qunsD3dFullscreen
        && ! q.fgHasCaptionOrSizeFrame
        && ! q.fgMatchesWorkAreaNotMonitor)
    {
        constexpr int kOriginTolPx = 2;
        const int fgW = q.fgRight  - q.fgLeft;
        const int fgH = q.fgBottom - q.fgTop;
        if (fgW >= 640 && fgH >= 480
            && q.fgLeft >= q.ownMonLeft - kOriginTolPx && q.fgLeft <= q.ownMonLeft + kOriginTolPx
            && q.fgTop  >= q.ownMonTop  - kOriginTolPx && q.fgTop  <= q.ownMonTop  + kOriginTolPx)
        {
            out.fullscreenOccluded = true;
            return out;
        }
    }

    return out;
}

OsOcclusionProbeResult probeOsPowerOcclusion (void* ownMainWindowHandle,
                                              bool respectOwnZOrderAboveForeground) noexcept
{
    OsOcclusionProbeResult out;

   #if JUCE_WINDOWS
    MonitorOcclusionQuery q;
    q.respectOwnZOrderAboveForeground = respectOwnZOrderAboveForeground;

    // 1) 系统锁屏 / 安全桌面 / 屏保探测：
    //    · 锁屏或 UAC 桌面时 OpenInputDesktop 返回 nullptr；
    //    · 屏保真正激活时 SPI_GETSCREENSAVERRUNNING 返回 TRUE；
    //    · 不再盲信 SHQueryUserNotificationState 的 QUNS_NOT_PRESENT（Win10/11 在听歌/看剧未动鼠标的
    //      空闲超时后常误报 QUNS_NOT_PRESENT，导致有音频且亮屏可见时异常触发「已暂停」）。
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

    if (! q.screenLockedOrAsleep)
    {
        BOOL screenSaverRunning = FALSE;
        if (::SystemParametersInfoW (SPI_GETSCREENSAVERRUNNING, 0, &screenSaverRunning, 0) != FALSE
            && screenSaverRunning != FALSE)
        {
            q.screenLockedOrAsleep = true;
        }
    }

    // 2) Windows 官方全屏状态查询（极低开销，无进程枚举）
    const DWORD ownPid = ::GetCurrentProcessId();
    HWND fg = ::GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg != nullptr)
        ::GetWindowThreadProcessId (fg, &fgPid);
    q.fgIsOwnProcess = (fg != nullptr && fgPid == ownPid);

    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED (::SHQueryUserNotificationState (&quns)))
    {
        if (quns == QUNS_RUNNING_D3D_FULL_SCREEN && ! q.fgIsOwnProcess)
            q.qunsD3dFullscreen = true;
    }

    // 3) 始终解析前台窗口与本窗口的显示器归属、Z 序、DWM 隐身/透明与真实可见外框（含 QUNS_D3D 路径，
    //    彻底避免副屏桌搭或置顶悬浮窗被主屏/底层 DXGI FSO 窗口误冻结）
    char clsUtf8[256] {};
    if (fg != nullptr && fg != ::GetDesktopWindow() && fg != ::GetShellWindow())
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
        if (targetMon != nullptr && getVisibleWindowRectPx (fg, wr) && ::GetMonitorInfoW (targetMon, &targetMi))
        {
            wchar_t clsW[128] {};
            ::GetClassNameW (fg, clsW, 127);
            ::WideCharToMultiByte (CP_UTF8, 0, clsW, -1, clsUtf8, sizeof (clsUtf8) - 1, nullptr, nullptr);

            const LONG_PTR style        = ::GetWindowLongPtrW (fg, GWL_STYLE);
            const LONG_PTR ex           = ::GetWindowLongPtrW (fg, GWL_EXSTYLE);
            const bool hasExTransparent = ((ex & WS_EX_TRANSPARENT) != 0);
            const bool hasExLayered     = ((ex & WS_EX_LAYERED)     != 0);
            const bool hasCaptionOrFrame = ((style & WS_CAPTION) == WS_CAPTION)
                                        || ((style & WS_THICKFRAME) != 0);
            const int monW  = targetMi.rcMonitor.right  - targetMi.rcMonitor.left;
            const int monH  = targetMi.rcMonitor.bottom - targetMi.rcMonitor.top;
            const int workW = targetMi.rcWork.right     - targetMi.rcWork.left;
            const int workH = targetMi.rcWork.bottom    - targetMi.rcWork.top;
            const bool monitorHasReservedWorkInset = (workW < monW - 4) || (workH < monH - 4);
            const bool fitsInsideWorkArea =
                monitorHasReservedWorkInset
                && (wr.left   >= targetMi.rcWork.left   - 4)
                && (wr.top    >= targetMi.rcWork.top    - 4)
                && (wr.right  <= targetMi.rcWork.right  + 4)
                && (wr.bottom <= targetMi.rcWork.bottom + 4);
            bool hasPartialOrComplexRgn = false;
            {
                RECT rgnBox {};
                const int rgnType = ::GetWindowRgnBox (fg, &rgnBox);
                if (rgnType == COMPLEXREGION)
                {
                    hasPartialOrComplexRgn = true;
                }
                else if (rgnType == SIMPLEREGION)
                {
                    const int rgnW = rgnBox.right  - rgnBox.left;
                    const int rgnH = rgnBox.bottom - rgnBox.top;
                    if (rgnW < monW - 4 || rgnH < monH - 4)
                        hasPartialOrComplexRgn = true;
                }
            }
            q.fgSameMonitorAsApp          = (ownMon == nullptr) || (fgMon == ownMon);
            q.ownWindowAboveForeground    = isOwnHwndAboveForegroundInZOrder (ownHwnd, fg);
            q.fgLeft                      = wr.left;
            q.fgTop                       = wr.top;
            q.fgRight                     = wr.right;
            q.fgBottom                    = wr.bottom;
            q.ownMonLeft                  = targetMi.rcMonitor.left;
            q.ownMonTop                   = targetMi.rcMonitor.top;
            q.ownMonRight                 = targetMi.rcMonitor.right;
            q.ownMonBottom                = targetMi.rcMonitor.bottom;
            q.fgIsMinimised               = (::IsIconic (fg) != FALSE);
            q.fgIsVisible                 = (::IsWindowVisible (fg) != FALSE);
            q.fgIsCloaked                 = isWindowCloakedByDwm (fg);
            q.fgIsTransparent             = isDesktopOverlayWindowHint (hasExTransparent, hasExLayered, hasPartialOrComplexRgn);
            q.fgHasCaptionOrSizeFrame     = hasCaptionOrFrame;
            q.fgMatchesWorkAreaNotMonitor = fitsInsideWorkArea;
            q.fgWindowClassUtf8           = clsUtf8;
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
    juce::ignoreUnused (respectOwnZOrderAboveForeground);
    out.screenLockedOrAsleep = y2k::maclifecycle::isMacScreenLockedOrCaptured (ownMainWindowHandle);
   #else
    juce::ignoreUnused (ownMainWindowHandle, respectOwnZOrderAboveForeground);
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

    // 用户主动交互保护：只要系统未处于 OS 锁屏/屏保安全桌面，一旦用户主动点击/拖拽/滚轮/按键/激活软件窗口，
    // 立即强制退出一切节能模式（含 frozen 与 silenceEco），杜绝用户正在操作软件时被误冻结或卡在低帧率。
    const bool activeUserInteraction = (in.lastActiveInputSeconds >= 0.0)
                                    && ((in.nowSeconds - in.lastActiveInputSeconds) < kPowerActiveInteractionHoldSeconds);
    if (! in.screenLockedOrAsleep && activeUserInteraction)
    {
        silenceStartSeconds_ = -1.0;
        return makeDecision (PowerThrottleMode::normal);
    }

    const bool effectiveFullscreenOccluded = in.fullscreenOccluded && ! in.appProcessIsForeground;
    if (effectiveFullscreenOccluded || in.screenLockedOrAsleep)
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
