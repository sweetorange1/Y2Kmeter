#include "source/ui/LiquidGlass.h"
#include "source/standalone/WindowsWallpaperHost.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/WinWicImageLoader.h"

#include <string>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dwmapi.h>
 #include <shobjidl.h>
 #include <wincodec.h>
#endif

#include <algorithm>
#include <cmath>

namespace y2k::standalone
{

#if JUCE_WINDOWS
namespace
{
    #ifndef WS_EX_NOREDIRECTIONBITMAP
     constexpr LONG_PTR kExNoRedirectionBitmap = 0x00200000L;
    #else
     constexpr LONG_PTR kExNoRedirectionBitmap = (LONG_PTR) WS_EX_NOREDIRECTIONBITMAP;
    #endif

    constexpr UINT     kProgmanSpawnWorkerWMsg = 0x052Cu;
    constexpr UINT_PTR kWallpaperSubclassId    = 0x59324B57u; // 'Y2KW'

    using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using SetSubclassFn    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
    using RemoveSubclassFn = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);
    using DefSubclassFn    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);

    struct WallpaperSubclassApi
    {
        SetSubclassFn    set    = nullptr;
        RemoveSubclassFn remove = nullptr;
        DefSubclassFn    def    = nullptr;

        bool valid() const noexcept { return set != nullptr && remove != nullptr && def != nullptr; }
    };

    const WallpaperSubclassApi& getWallpaperSubclassApi() noexcept
    {
        static const WallpaperSubclassApi api = []() noexcept -> WallpaperSubclassApi
        {
            WallpaperSubclassApi out;
            HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                out.set    = reinterpret_cast<SetSubclassFn>    (::GetProcAddress (mod, "SetWindowSubclass"));
                out.remove = reinterpret_cast<RemoveSubclassFn> (::GetProcAddress (mod, "RemoveWindowSubclass"));
                out.def    = reinterpret_cast<DefSubclassFn>    (::GetProcAddress (mod, "DefSubclassProc"));
            }
            return out;
        }();
        return api;
    }

    // 检查 childA 是否在同父兄弟（或同为顶层窗口）Z 序中位于 childB 之上（即排在前面，更靠近用户眼睛）
    bool isSiblingAbove (HWND childA, HWND childB) noexcept
    {
        if (childA == nullptr || childB == nullptr || childA == childB)
            return false;
        HWND cur = ::GetWindow (childB, GW_HWNDPREV);
        for (int i = 0; cur != nullptr && i < 4096; ++i)
        {
            if (cur == childA)
                return true;
            cur = ::GetWindow (cur, GW_HWNDPREV);
        }
        return false;
    }

    LRESULT CALLBACK wallpaperZOrderGuardSubclassProc (HWND hwnd,
                                                       UINT msg,
                                                       WPARAM wParam,
                                                       LPARAM lParam,
                                                       UINT_PTR uIdSubclass,
                                                       DWORD_PTR dwRefData) noexcept
    {
        const auto& api = getWallpaperSubclassApi();
        if (msg == WM_NCDESTROY)
        {
            if (api.remove != nullptr)
                api.remove (hwnd, &wallpaperZOrderGuardSubclassProc, uIdSubclass);
            return api.def != nullptr ? api.def (hwnd, msg, wParam, lParam)
                                      : ::DefWindowProcW (hwnd, msg, wParam, lParam);
        }

        // 壁纸层严格为被动背景：拦截一切鼠标激活请求，防止点击/菜单收起把父级 Progman 抬升到前台盖住普通窗口或任务栏。
        if (msg == WM_MOUSEACTIVATE)
            return MA_NOACTIVATE;

        // Win11 24H2 / 25H2+ 零闪烁 Z 序锁：任何来自 JUCE OpenGLContext / setBounds / ShowWindow 的 Z 序调整
        // 在合成前即被钳制在 ceilingAbove（dwRefData：SHELLDLL_DefView 或最末一个脱离壁纸子窗）正下方，
        // 既绝不可能浮到桌面快捷方式图标之上，也允许脱离态壁纸浮窗稳居主壁纸舞台之上。
        if (msg == WM_WINDOWPOSCHANGING && lParam != 0 && dwRefData != 0)
        {
            HWND ceilingAbove = reinterpret_cast<HWND> (dwRefData);
            if (::IsWindow (ceilingAbove) && ::GetParent (ceilingAbove) == ::GetParent (hwnd))
            {
                auto* wp = reinterpret_cast<WINDOWPOS*> (lParam);
                if ((wp->flags & SWP_NOZORDER) == 0 && wp->hwndInsertAfter != ceilingAbove)
                {
                    const bool safeBelowCeiling = (wp->hwndInsertAfter != nullptr
                                                   && wp->hwndInsertAfter != HWND_TOP
                                                   && wp->hwndInsertAfter != HWND_TOPMOST
                                                   && wp->hwndInsertAfter != HWND_NOTOPMOST
                                                   && wp->hwndInsertAfter != HWND_BOTTOM
                                                   && ::IsWindow (wp->hwndInsertAfter)
                                                   && ::GetParent (wp->hwndInsertAfter) == ::GetParent (hwnd)
                                                   && isSiblingAbove (ceilingAbove, wp->hwndInsertAfter));
                    if (! safeBelowCeiling)
                        wp->hwndInsertAfter = ceilingAbove;
                }
            }
        }

        return api.def != nullptr ? api.def (hwnd, msg, wParam, lParam)
                                  : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    void installWallpaperZOrderSubclass (HWND hwnd, HWND defViewFor24H2) noexcept
    {
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return;
        const auto& api = getWallpaperSubclassApi();
        if (api.valid())
        {
            api.set (hwnd,
                     &wallpaperZOrderGuardSubclassProc,
                     kWallpaperSubclassId,
                     reinterpret_cast<DWORD_PTR> (defViewFor24H2));
        }
    }

    void removeWallpaperZOrderSubclass (HWND hwnd) noexcept
    {
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return;
        const auto& api = getWallpaperSubclassApi();
        if (api.remove != nullptr)
            api.remove (hwnd, &wallpaperZOrderGuardSubclassProc, kWallpaperSubclassId);
    }

    struct EnumDefViewSearchCtx
    {
        HWND defViewHost = nullptr;
        HWND defView     = nullptr;
        HWND bgWorkerW   = nullptr;
    };

    BOOL CALLBACK enumTopWindowsForDefView (HWND topHwnd, LPARAM lParam) noexcept
    {
        auto* ctx = reinterpret_cast<EnumDefViewSearchCtx*> (lParam);
        if (ctx == nullptr || topHwnd == nullptr)
            return TRUE;

        if (HWND dv = ::FindWindowExW (topHwnd, nullptr, L"SHELLDLL_DefView", nullptr))
        {
            ctx->defViewHost = topHwnd;
            ctx->defView     = dv;
            ctx->bgWorkerW   = ::FindWindowExW (nullptr, topHwnd, L"WorkerW", nullptr);
            return FALSE; // Found
        }
        return TRUE;
    }

    WallpaperRectPx rectToWallpaperPx (const RECT& rc) noexcept
    {
        return { (int) rc.left, (int) rc.top, (int) (rc.right - rc.left), (int) (rc.bottom - rc.top) };
    }

    bool queryMonitorTotalRectPx (HMONITOR hMon, WallpaperRectPx& outTotal) noexcept
    {
        if (hMon == nullptr)
            return false;
        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (! ::GetMonitorInfoW (hMon, &mi))
            return false;
        outTotal = rectToWallpaperPx (mi.rcMonitor);
        return ! outTotal.isEmpty();
    }

    struct FallbackForegroundSearchCtx
    {
        DWORD ownPid   = 0;
        HWND  progman  = nullptr;
        HWND  bestHwnd = nullptr;
    };

    BOOL CALLBACK enumFallbackForegroundWindow (HWND topHwnd, LPARAM lParam) noexcept
    {
        auto* ctx = reinterpret_cast<FallbackForegroundSearchCtx*> (lParam);
        if (ctx == nullptr || topHwnd == nullptr || topHwnd == ctx->progman)
            return TRUE;
        if (! ::IsWindowVisible (topHwnd) || ::IsIconic (topHwnd))
            return TRUE;

        DWORD pid = 0;
        ::GetWindowThreadProcessId (topHwnd, &pid);
        if (pid == ctx->ownPid)
            return TRUE;

        const LONG_PTR ex = ::GetWindowLongPtrW (topHwnd, GWL_EXSTYLE);
        if ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) != 0)
            return TRUE;

        wchar_t cls[64] {};
        ::GetClassNameW (topHwnd, cls, 63);
        if (::lstrcmpW (cls, L"Progman") == 0
            || ::lstrcmpW (cls, L"WorkerW") == 0
            || ::lstrcmpW (cls, L"Shell_TrayWnd") == 0
            || ::lstrcmpW (cls, L"Shell_SecondaryTrayWnd") == 0
            || ::lstrcmpW (cls, L"Windows.UI.Core.CoreWindow") == 0)
        {
            return TRUE;
        }

        RECT rc {};
        if (! ::GetWindowRect (topHwnd, &rc) || (rc.right - rc.left) < 120 || (rc.bottom - rc.top) < 80)
            return TRUE;

        ctx->bestHwnd = topHwnd;
        return FALSE;
    }

    // 在将活动前台（尤其是置顶+全屏或 Stick AppBar）窗口 SetParent 进 Progman 之前主动交出焦点与前台激活权：
    //   若带着 GetForegroundWindow() 身份直接改父为 Progman，win32kfull!xxxSetParent 会把前台激活转移给 Progman，
    //   触发 Win11 24H2/25H2 RaisedProgman + RudeApp 任务栏压制，导致 2560x1440 的 Progman 盖满全屏且 Alt+Tab 失效。
    void relinquishForegroundBeforeWallpaperAttach (HWND hwnd, HWND progman) noexcept
    {
        if (hwnd == nullptr)
            return;

        HWND focus = ::GetFocus();
        if (focus != nullptr && (focus == hwnd || ::IsChild (hwnd, focus)))
            ::SetFocus (nullptr);

        const DWORD ownPid = ::GetCurrentProcessId();
        HWND fg = ::GetForegroundWindow();
        DWORD fgPid = 0;
        if (fg != nullptr)
            ::GetWindowThreadProcessId (fg, &fgPid);

        if (fg == hwnd || fgPid == ownPid || (progman != nullptr && fg == progman))
        {
            FallbackForegroundSearchCtx search { ownPid, progman, nullptr };
            ::EnumWindows (&enumFallbackForegroundWindow, reinterpret_cast<LPARAM> (&search));
            if (search.bestHwnd != nullptr)
                ::SetForegroundWindow (search.bestHwnd);

            HWND afterFg = ::GetForegroundWindow();
            DWORD afterPid = 0;
            if (afterFg != nullptr)
                ::GetWindowThreadProcessId (afterFg, &afterPid);
            if (afterFg == hwnd || afterPid == ownPid || (progman != nullptr && afterFg == progman))
            {
                if (HWND shellTray = ::FindWindowW (L"Shell_TrayWnd", nullptr))
                    ::SetForegroundWindow (shellTray);
            }
        }
    }

    // 确保桌面容器（Progman / 背景 WorkerW）严格压回顶层 Z 序最底端（HWND_BOTTOM），绝不遮挡普通应用窗口与任务栏。
    void enforceDesktopUnderlayAtBottom (const DesktopWallpaperTargets& targets) noexcept
    {
        HWND progman    = reinterpret_cast<HWND> (targets.progmanHwnd);
        HWND hostParent = reinterpret_cast<HWND> (targets.hostParentHwnd);

        if (hostParent != nullptr && hostParent != progman && ::IsWindow (hostParent) && ::GetParent (hostParent) == nullptr)
        {
            ::SetWindowPos (hostParent, HWND_BOTTOM, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }

        if (progman != nullptr && ::IsWindow (progman))
        {
            ::SetWindowPos (progman, HWND_BOTTOM, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }

    bool applyWallpaperAttachmentToTargets (HWND hwnd,
                                            const DesktopWallpaperTargets& targets,
                                            const WallpaperRectPx& screenRectPx,
                                            HWND insertAfterOverride = nullptr,
                                            bool manageWorkerWBelow = true) noexcept
    {
        if (hwnd == nullptr || ! ::IsWindow (hwnd) || ! targets.isValid() || screenRectPx.isEmpty())
            return false;

        HWND progman    = reinterpret_cast<HWND> (targets.progmanHwnd);
        HWND hostParent = reinterpret_cast<HWND> (targets.hostParentHwnd);
        HWND defView    = reinterpret_cast<HWND> (targets.shellDefViewHwnd);
        HWND workerW    = reinterpret_cast<HWND> (targets.workerWHwnd);

        if (! ::IsWindow (hostParent))
            return false;

        const bool parentChanging = (::GetParent (hwnd) != hostParent);

        // 0) 关键 Win32 内核约束：
        //    · SetWindowLongPtrW(GWL_EXSTYLE) 无法清除内核 WFTOPMOST (WS_EX_TOPMOST) 位；
        //    · 从置顶+全屏或 Stick AppBar 切入壁纸前，必须先卸载子类化、交出前台焦点、清除 HWND_NOTOPMOST，
        //      并在仍是顶层 WS_EX_APPWINDOW 时显式 ShowWindow(SW_HIDE)，通知 Explorer 解除全屏任务栏压制（RudeApp），
        //      杜绝 SetParent 把前台激活转移给 Progman 导致全屏锁死盖住所有窗口与任务栏。
        removeWallpaperZOrderSubclass (hwnd);
        if (parentChanging)
            relinquishForegroundBeforeWallpaperAttach (hwnd, progman);

        if ((::GetWindowLongPtrW (hwnd, GWL_EXSTYLE) & (LONG_PTR) WS_EX_TOPMOST) != 0)
        {
            ::SetWindowPos (hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }

        if (parentChanging && ::IsWindowVisible (hwnd))
            ::ShowWindow (hwnd, SW_HIDE);

        // 1) MSDN SetParent 规范：顶层转子窗前必须先清除 WS_POPUP 并加上 WS_CHILD
        const LONG_PTR curStyle = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        const LONG_PTR childStyle = (curStyle & ~((LONG_PTR) (WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU)))
                                  | (LONG_PTR) (WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN)
                                  | (parentChanging ? 0 : (LONG_PTR) WS_VISIBLE);
        ::SetWindowLongPtrW (hwnd, GWL_STYLE, childStyle);

        // 2) 扩展样式：剥离 TOPMOST / APPWINDOW，挂载 TOOLWINDOW | NOACTIVATE | TRANSPARENT；
        //    24H2 / 25H2 Progman 含 WS_EX_NOREDIRECTIONBITMAP 时必须挂载 WS_EX_LAYERED + LWA_ALPHA=255
        //    才能在 DWM 合成树中分配独立合成表面（不走慢速 UpdateLayeredWindow）。
        const LONG_PTR curEx = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        LONG_PTR nextEx = (curEx & ~((LONG_PTR) (WS_EX_TOPMOST | WS_EX_APPWINDOW)))
                        | (LONG_PTR) (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
        if (targets.arch == DesktopWallpaperArch::raisedProgmanLayered24H2)
            nextEx |= (LONG_PTR) WS_EX_LAYERED;

        ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);

        // 3) 嵌入目标桌面父容器（SetParent 跨进程改父后必须显式 ShowWindow(SW_SHOWNA) 才能激活内核可见位，
        //    否则 IsWindowVisible 返回 FALSE 会导致 JUCE OpenGL 渲染线程跳过首帧 SwapBuffers）
        if (parentChanging)
            ::SetParent (hwnd, hostParent);

        if ((::GetWindowLongPtrW (hwnd, GWL_EXSTYLE) & (LONG_PTR) WS_EX_TOPMOST) != 0)
        {
            ::SetWindowPos (hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }

        if (targets.arch == DesktopWallpaperArch::raisedProgmanLayered24H2)
            ::SetLayeredWindowAttributes (hwnd, 0, 255, LWA_ALPHA);

        // 4) 挂载合成前 Z 序守卫子类化（24H2 下锁定在 SHELLDLL_DefView 或上层脱离壁纸子窗正下方）
        const HWND guardedDefView = (targets.arch == DesktopWallpaperArch::raisedProgmanLayered24H2
                                     && defView != nullptr && ::IsWindow (defView)
                                     && ::GetParent (defView) == hostParent)
                                        ? defView
                                        : nullptr;
        const HWND effectiveInsertAfter = (insertAfterOverride != nullptr
                                           && ::IsWindow (insertAfterOverride)
                                           && ::GetParent (insertAfterOverride) == hostParent)
                                              ? insertAfterOverride
                                              : guardedDefView;
        installWallpaperZOrderSubclass (hwnd, effectiveInsertAfter != nullptr ? effectiveInsertAfter : guardedDefView);

        // 5) 将目标屏幕物理矩形换算为父容器客户区坐标（兼容多屏负坐标布局）
        POINT parentOriginScreen { 0, 0 };
        ::ClientToScreen (hostParent, &parentOriginScreen);
        const auto childRc = computeChildRectInParentClient (
            screenRectPx, (int) parentOriginScreen.x, (int) parentOriginScreen.y);

        ::ShowWindow (hwnd, SW_SHOWNA);

        // 6) 三明治 Z 序精确定位：
        //    · 24H2 分层模式：SHELLDLL_DefView -> 脱离态壁纸子窗 -> 主壁纸舞台 -> 子级静态壁纸 WorkerW；
        //    · 经典 WorkerW 模式：背景 WorkerW 内 脱离态壁纸子窗 -> 主壁纸舞台。
        if (effectiveInsertAfter != nullptr)
        {
            ::SetWindowPos (hwnd, effectiveInsertAfter,
                            childRc.x, childRc.y, childRc.w, childRc.h,
                            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);

            if (manageWorkerWBelow && workerW != nullptr && workerW != hostParent && ::IsWindow (workerW)
                && ::GetParent (workerW) == hostParent)
            {
                ::SetWindowPos (workerW, hwnd,
                                0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            }
        }
        else
        {
            ::SetWindowPos (hwnd, HWND_TOP,
                            childRc.x, childRc.y, childRc.w, childRc.h,
                            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }

        // 7) 将桌面宿主 Progman / 背景 WorkerW 强制压回顶层窗口栈最底层（HWND_BOTTOM），防止 RaisedProgman 遮挡屏幕
        enforceDesktopUnderlayAtBottom (targets);

        return ::GetParent (hwnd) == hostParent && ::IsWindowVisible (hwnd) != FALSE;
    }

    void detachSingleChildToTopLevel (HWND hwnd,
                                      intptr_t savedStyle,
                                      intptr_t savedExStyle,
                                      bool wasTopMost,
                                      bool restoreSavedRect,
                                      const WallpaperRectPx& savedRectPx) noexcept
    {
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return;

        removeWallpaperZOrderSubclass (hwnd);
        ::SetParent (hwnd, nullptr);

        const LONG_PTR restoredStyle = ((LONG_PTR) savedStyle & ~((LONG_PTR) WS_CHILD))
                                     | (LONG_PTR) WS_POPUP;
        const LONG_PTR restoredEx    = (LONG_PTR) savedExStyle;

        ::SetWindowLongPtrW (hwnd, GWL_STYLE,   restoredStyle);
        ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, restoredEx);

        const HWND zInsert = wasTopMost ? HWND_TOPMOST : HWND_NOTOPMOST;
        if (restoreSavedRect && ! savedRectPx.isEmpty())
        {
            ::SetWindowPos (hwnd, zInsert,
                            savedRectPx.x, savedRectPx.y,
                            savedRectPx.w, savedRectPx.h,
                            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
        else
        {
            ::SetWindowPos (hwnd, zInsert, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    }
} // namespace
#endif // JUCE_WINDOWS

bool isWindowsWallpaperPlatformSupported() noexcept
{
   #if JUCE_WINDOWS
    return ::FindWindowW (L"Progman", nullptr) != nullptr;
   #else
    return false;
   #endif
}

DesktopWallpaperTargets probeWindowsDesktopWallpaperTargets (bool sendSplitMessage) noexcept
{
    DesktopWallpaperTargets out;

   #if JUCE_WINDOWS
    HWND progman = ::FindWindowW (L"Progman", nullptr);
    if (progman == nullptr || ! ::IsWindow (progman))
        return out;

    out.progmanHwnd = reinterpret_cast<uintptr_t> (progman);

    if (sendSplitMessage)
    {
        DWORD_PTR msgRes = 0;
        ::SendMessageTimeoutW (progman, kProgmanSpawnWorkerWMsg,
                               0x0000000D, 0x00000001,
                               SMTO_NORMAL, 1000, &msgRes);

        if (::FindWindowExW (progman, nullptr, L"WorkerW", nullptr) == nullptr)
        {
            ::SendMessageTimeoutW (progman, kProgmanSpawnWorkerWMsg,
                                   0, 0,
                                   SMTO_NORMAL, 1000, &msgRes);
        }
    }

    const LONG_PTR progmanEx = ::GetWindowLongPtrW (progman, GWL_EXSTYLE);
    const bool progmanNoRedir = ((progmanEx & kExNoRedirectionBitmap) != 0);

    HWND childDefView = ::FindWindowExW (progman, nullptr, L"SHELLDLL_DefView", nullptr);
    HWND childWorkerW = ::FindWindowExW (progman, nullptr, L"WorkerW", nullptr);

    EnumDefViewSearchCtx search {};
    if (childDefView != nullptr)
    {
        search.defViewHost = progman;
        search.defView     = childDefView;
        search.bgWorkerW   = ::FindWindowExW (nullptr, progman, L"WorkerW", nullptr);
    }
    else
    {
        ::EnumWindows (&enumTopWindowsForDefView, reinterpret_cast<LPARAM> (&search));
    }

    // 过滤掉无隐藏背景能力的空顶层 WorkerW（需可见或确属桌面线程）
    if (search.bgWorkerW != nullptr && ! ::IsWindow (search.bgWorkerW))
        search.bgWorkerW = nullptr;

    out.arch = classifyDesktopWallpaperArch (
        /*progmanExists=*/true,
        progmanNoRedir,
        /*shellDefViewInsideProgman=*/(childDefView != nullptr),
        /*childWorkerWInsideProgman=*/(childWorkerW != nullptr),
        /*topWorkerWBehindDefViewHost=*/(search.bgWorkerW != nullptr));

    if (out.arch == DesktopWallpaperArch::raisedProgmanLayered24H2)
    {
        out.shellDefViewHwnd = reinterpret_cast<uintptr_t> (childDefView != nullptr ? childDefView : search.defView);
        out.workerWHwnd      = reinterpret_cast<uintptr_t> (childWorkerW);
        out.hostParentHwnd   = reinterpret_cast<uintptr_t> (progman);
    }
    else if (out.arch == DesktopWallpaperArch::classicTopLevelWorkerW)
    {
        out.shellDefViewHwnd = reinterpret_cast<uintptr_t> (search.defView);
        out.workerWHwnd      = reinterpret_cast<uintptr_t> (search.bgWorkerW);
        out.hostParentHwnd   = reinterpret_cast<uintptr_t> (search.bgWorkerW);
    }
   #else
    juce::ignoreUnused (sendSplitMessage);
   #endif

    return out;
}

void refreshWindowsDesktopStaticWallpaper() noexcept
{
   #if JUCE_WINDOWS
    // 原地请求 Explorer 重绘 Progman 与所有桌面层 WorkerW（使用 Explorer 内存中已解码的壁纸缓存，
    // 严禁传 nullptr 调用 SPI_SETDESKWALLPAPER，否则会把用户的静态壁纸清空为纯黑底色）。
    constexpr UINT kRedrawFlags = RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN;
    if (HWND progman = ::FindWindowW (L"Progman", nullptr))
    {
        ::RedrawWindow (progman, nullptr, nullptr, kRedrawFlags);
        if (HWND childWorker = ::FindWindowExW (progman, nullptr, L"WorkerW", nullptr))
            ::RedrawWindow (childWorker, nullptr, nullptr, kRedrawFlags);
    }

    HWND topWorker = nullptr;
    for (int guard = 0; guard < 64; ++guard)
    {
        topWorker = ::FindWindowExW (nullptr, topWorker, L"WorkerW", nullptr);
        if (topWorker == nullptr)
            break;
        ::RedrawWindow (topWorker, nullptr, nullptr, kRedrawFlags);
    }
   #endif
}

bool WindowsWallpaperHost::attach (void* rawHwnd, WallpaperRectPx* outMonitorTotalPx) noexcept
{
   #if JUCE_WINDOWS
    HWND hwnd = reinterpret_cast<HWND> (rawHwnd);
    if (hwnd == nullptr || ! ::IsWindow (hwnd))
        return false;

    if (attached_ && attachedHwnd_ != reinterpret_cast<uintptr_t> (hwnd))
        detach (/*restoreSavedWindowRect=*/true, /*refreshStaticWallpaper=*/false);

    if (! attached_)
    {
        RECT wr {};
        ::GetWindowRect (hwnd, &wr);
        savedWindowRectPx_ = rectToWallpaperPx (wr);
        savedStyle_        = (intptr_t) ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        savedExStyle_      = (intptr_t) ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        wasTopMost_        = ((savedExStyle_ & (intptr_t) WS_EX_TOPMOST) != 0);
    }

    HMONITOR hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
    WallpaperRectPx monPx {};
    if (! queryMonitorTotalRectPx (hMon, monPx))
    {
        monPx = { 0, 0, ::GetSystemMetrics (SM_CXSCREEN), ::GetSystemMetrics (SM_CYSCREEN) };
    }

    const auto targets = probeWindowsDesktopWallpaperTargets (/*sendSplitMessage=*/true);
    if (! targets.isValid())
        return false;

    if (! applyWallpaperAttachmentToTargets (hwnd, targets, monPx))
        return false;

    attached_        = true;
    attachedHwnd_    = reinterpret_cast<uintptr_t> (hwnd);
    targetMonitor_   = reinterpret_cast<uintptr_t> (hMon);
    targets_         = targets;
    targetMonitorPx_ = monPx;

    if (outMonitorTotalPx != nullptr)
        *outMonitorTotalPx = monPx;
    return true;
   #else
    juce::ignoreUnused (rawHwnd, outMonitorTotalPx);
    return false;
   #endif
}

bool WindowsWallpaperHost::attachAuxiliaryWindow (void* rawAuxHwnd,
                                                  const WallpaperRectPx& desiredScreenRectPx) noexcept
{
   #if JUCE_WINDOWS
    if (! attached_ || ! targets_.isValid())
        return false;

    HWND auxHwnd = reinterpret_cast<HWND> (rawAuxHwnd);
    if (auxHwnd == nullptr || ! ::IsWindow (auxHwnd) || reinterpret_cast<uintptr_t> (auxHwnd) == attachedHwnd_)
        return false;

    WallpaperRectPx targetRect = desiredScreenRectPx;
    if (targetRect.isEmpty())
    {
        RECT wr {};
        if (::GetWindowRect (auxHwnd, &wr))
            targetRect = rectToWallpaperPx (wr);
    }
    if (targetRect.isEmpty())
        return false;

    const uintptr_t key = reinterpret_cast<uintptr_t> (auxHwnd);
    AuxAttachedWindow* entry = nullptr;
    for (auto& existing : auxWindows_)
    {
        if (existing.hwnd == key)
        {
            entry = &existing;
            break;
        }
    }

    if (entry == nullptr)
    {
        AuxAttachedWindow fresh;
        fresh.hwnd = key;
        RECT wr {};
        ::GetWindowRect (auxHwnd, &wr);
        fresh.savedRectPx     = rectToWallpaperPx (wr);
        fresh.desiredScreenPx = targetRect;
        fresh.savedStyle      = (intptr_t) ::GetWindowLongPtrW (auxHwnd, GWL_STYLE);
        fresh.savedExStyle    = (intptr_t) ::GetWindowLongPtrW (auxHwnd, GWL_EXSTYLE);
        fresh.wasTopMost      = ((fresh.savedExStyle & (intptr_t) WS_EX_TOPMOST) != 0);
        auxWindows_.push_back (fresh);
        entry = &auxWindows_.back();
    }
    else
    {
        entry->desiredScreenPx = targetRect;
    }

    enforceVisibilityAndZOrder();
    return ::GetParent (auxHwnd) == reinterpret_cast<HWND> (targets_.hostParentHwnd);
   #else
    juce::ignoreUnused (rawAuxHwnd, desiredScreenRectPx);
    return false;
   #endif
}

void WindowsWallpaperHost::detachAuxiliaryWindow (void* rawAuxHwnd, bool restoreSavedWindowRect) noexcept
{
   #if JUCE_WINDOWS
    const uintptr_t key = reinterpret_cast<uintptr_t> (rawAuxHwnd);
    if (key == 0)
        return;

    for (auto it = auxWindows_.begin(); it != auxWindows_.end(); ++it)
    {
        if (it->hwnd == key)
        {
            const AuxAttachedWindow copy = *it;
            auxWindows_.erase (it);
            detachSingleChildToTopLevel (reinterpret_cast<HWND> (copy.hwnd),
                                         copy.savedStyle, copy.savedExStyle, copy.wasTopMost,
                                         restoreSavedWindowRect, copy.savedRectPx);
            if (attached_)
                enforceVisibilityAndZOrder();
            return;
        }
    }
   #else
    juce::ignoreUnused (rawAuxHwnd, restoreSavedWindowRect);
   #endif
}

void WindowsWallpaperHost::detachAllAuxiliaryWindows (bool restoreSavedWindowRect) noexcept
{
   #if JUCE_WINDOWS
    auto list = std::move (auxWindows_);
    auxWindows_.clear();
    for (const auto& item : list)
    {
        detachSingleChildToTopLevel (reinterpret_cast<HWND> (item.hwnd),
                                     item.savedStyle, item.savedExStyle, item.wasTopMost,
                                     restoreSavedWindowRect, item.savedRectPx);
    }
   #else
    juce::ignoreUnused (restoreSavedWindowRect);
   #endif
}

bool WindowsWallpaperHost::isAuxiliaryWindowAttached (const void* rawAuxHwnd) const noexcept
{
    const uintptr_t key = reinterpret_cast<uintptr_t> (rawAuxHwnd);
    if (key == 0)
        return false;
    for (const auto& item : auxWindows_)
        if (item.hwnd == key)
            return true;
    return false;
}

void WindowsWallpaperHost::enforceVisibilityAndZOrder() noexcept
{
   #if JUCE_WINDOWS
    if (! attached_)
        return;
    HWND hwnd = reinterpret_cast<HWND> (attachedHwnd_);
    if (hwnd == nullptr || ! ::IsWindow (hwnd) || ! targets_.isValid() || targetMonitorPx_.isEmpty())
        return;

    // 清理已被销毁的附属脱离浮窗记录
    auxWindows_.erase (std::remove_if (auxWindows_.begin(), auxWindows_.end(),
                                       [] (const AuxAttachedWindow& a)
                                       {
                                           return a.hwnd == 0 || ! ::IsWindow (reinterpret_cast<HWND> (a.hwnd));
                                       }),
                       auxWindows_.end());

    HWND hostParent = reinterpret_cast<HWND> (targets_.hostParentHwnd);
    HWND defView    = reinterpret_cast<HWND> (targets_.shellDefViewHwnd);
    HWND chainPrev  = (targets_.arch == DesktopWallpaperArch::raisedProgmanLayered24H2
                       && defView != nullptr && ::IsWindow (defView)
                       && ::GetParent (defView) == hostParent)
                          ? defView
                          : nullptr;

    // 1) 依次挂载所有脱离态壁纸浮窗（严格排在 SHELLDLL_DefView 正下方、主壁纸舞台正上方）
    for (const auto& aux : auxWindows_)
    {
        HWND auxHwnd = reinterpret_cast<HWND> (aux.hwnd);
        if (applyWallpaperAttachmentToTargets (auxHwnd, targets_, aux.desiredScreenPx, chainPrev, /*manageWorkerWBelow=*/false))
            chainPrev = auxHwnd;
    }

    // 2) 主壁纸舞台排在最后一个脱离态壁纸浮窗（或 SHELLDLL_DefView）正下方，并把静态壁纸 WorkerW 压在最底
    applyWallpaperAttachmentToTargets (hwnd, targets_, targetMonitorPx_, chainPrev, /*manageWorkerWBelow=*/true);
   #endif
}

void WindowsWallpaperHost::detach (bool restoreSavedWindowRect, bool refreshStaticWallpaper) noexcept
{
   #if JUCE_WINDOWS
    detachAllAuxiliaryWindows (restoreSavedWindowRect);

    if (! attached_)
        return;

    HWND hwnd = reinterpret_cast<HWND> (attachedHwnd_);
    attached_        = false;
    attachedHwnd_    = 0;
    targetMonitor_   = 0;
    targets_         = {};
    targetMonitorPx_ = {};

    detachSingleChildToTopLevel (hwnd, savedStyle_, savedExStyle_, wasTopMost_,
                                 restoreSavedWindowRect, savedWindowRectPx_);

    if (refreshStaticWallpaper)
        refreshWindowsDesktopStaticWallpaper();
   #else
    juce::ignoreUnused (restoreSavedWindowRect, refreshStaticWallpaper);
   #endif
}

WindowsWallpaperHost::HealStatus WindowsWallpaperHost::checkAndHeal (
    WallpaperRectPx* outUpdatedMonitorTotalPx) noexcept
{
   #if JUCE_WINDOWS
    if (! attached_)
        return HealStatus::inactive;

    HWND hwnd = reinterpret_cast<HWND> (attachedHwnd_);
    if (hwnd == nullptr || ! ::IsWindow (hwnd))
    {
        attached_     = false;
        attachedHwnd_ = 0;
        return HealStatus::hwndDestroyed;
    }

    // 1) 检查目标显示器分辨率 / 坐标是否变化（拔屏或改缩放/分辨率后自动回退最近有效屏）
    HMONITOR hMon = reinterpret_cast<HMONITOR> (targetMonitor_);
    WallpaperRectPx latestMonPx {};
    if (! queryMonitorTotalRectPx (hMon, latestMonPx))
    {
        const POINT probePt {
            targetMonitorPx_.x + targetMonitorPx_.w / 2,
            targetMonitorPx_.y + targetMonitorPx_.h / 2
        };
        hMon = ::MonitorFromPoint (probePt, MONITOR_DEFAULTTONEAREST);
        if (! queryMonitorTotalRectPx (hMon, latestMonPx))
            latestMonPx = { 0, 0, ::GetSystemMetrics (SM_CXSCREEN), ::GetSystemMetrics (SM_CYSCREEN) };
        targetMonitor_ = reinterpret_cast<uintptr_t> (hMon);
    }

    const bool monitorChanged = (latestMonPx != targetMonitorPx_);

    // 2) 检查 Explorer 是否重启（Progman / hostParent 失效或变化）
    HWND curProgman = ::FindWindowW (L"Progman", nullptr);
    HWND hostParent = reinterpret_cast<HWND> (targets_.hostParentHwnd);
    const bool explorerChanged = (curProgman == nullptr)
                              || (reinterpret_cast<uintptr_t> (curProgman) != targets_.progmanHwnd)
                              || (hostParent == nullptr)
                              || (! ::IsWindow (hostParent))
                              || (::GetParent (hwnd) != hostParent);

    if (explorerChanged)
    {
        if (curProgman == nullptr)
            return HealStatus::healthy; // Explorer 正在重启途中，等下一秒新 Progman 就绪

        const auto newTargets = probeWindowsDesktopWallpaperTargets (/*sendSplitMessage=*/true);
        if (newTargets.isValid())
        {
            targets_         = newTargets;
            targetMonitorPx_ = latestMonPx;
            enforceVisibilityAndZOrder();
            if (::GetParent (hwnd) == reinterpret_cast<HWND> (newTargets.hostParentHwnd))
            {
                if (monitorChanged && outUpdatedMonitorTotalPx != nullptr)
                    *outUpdatedMonitorTotalPx = latestMonPx;
                return HealStatus::reboundExplorer;
            }
        }
        return HealStatus::healthy;
    }

    // 3) 检查可见性、24H2 分层模式下 Z 序是否意外漂到桌面图标 SHELLDLL_DefView 之上、
    //    脱离态壁纸浮窗是否掉到主壁纸舞台之下、Progman 是否浮到任务栏之上，或显示器矩形已变
    bool becameHidden = (::IsWindowVisible (hwnd) == FALSE);
    bool zOrderDrifted = false;
    HWND defView = reinterpret_cast<HWND> (targets_.shellDefViewHwnd);
    for (const auto& aux : auxWindows_)
    {
        HWND auxHwnd = reinterpret_cast<HWND> (aux.hwnd);
        if (auxHwnd == nullptr || ! ::IsWindow (auxHwnd))
            continue;
        if (::GetParent (auxHwnd) != hostParent || ::IsWindowVisible (auxHwnd) == FALSE)
            becameHidden = true;
        if (targets_.arch == DesktopWallpaperArch::raisedProgmanLayered24H2
            && defView != nullptr && ::IsWindow (defView) && isSiblingAbove (auxHwnd, defView))
        {
            zOrderDrifted = true;
        }
        if (isSiblingAbove (hwnd, auxHwnd))
            zOrderDrifted = true;
    }
    if (targets_.arch == DesktopWallpaperArch::raisedProgmanLayered24H2)
    {
        if (defView != nullptr && ::IsWindow (defView) && isSiblingAbove (hwnd, defView))
            zOrderDrifted = true;
    }
    if (! zOrderDrifted && curProgman != nullptr)
    {
        if (HWND shellTray = ::FindWindowW (L"Shell_TrayWnd", nullptr))
        {
            if (::IsWindowVisible (shellTray) && isSiblingAbove (curProgman, shellTray))
                zOrderDrifted = true;
        }
    }

    if (becameHidden || monitorChanged || zOrderDrifted)
    {
        targetMonitorPx_ = latestMonPx;
        enforceVisibilityAndZOrder();
        if (monitorChanged && outUpdatedMonitorTotalPx != nullptr)
            *outUpdatedMonitorTotalPx = latestMonPx;
        return HealStatus::repairedZOrPos;
    }

    return HealStatus::healthy;
   #else
    juce::ignoreUnused (outUpdatedMonitorTotalPx);
    return HealStatus::inactive;
   #endif
}

// ==========================================================
// 桌面右键菜单「快速退出壁纸模式」双引擎实现
// ==========================================================
juce::String buildDesktopWallpaperExitCommandString (const juce::File& exeFile)
{
    return "\"" + exeFile.getFullPathName() + "\" --exit-wallpaper";
}

juce::String buildDesktopWallpaperExitIconString (const juce::File& exeFile)
{
    return "\"" + exeFile.getFullPathName() + "\",0";
}

#if JUCE_WINDOWS
namespace
{
    bool writeHkcuRegSzValue (HKEY hKey, const wchar_t* valueName, const juce::String& text) noexcept
    {
        const wchar_t* w = text.toWideCharPointer();
        const DWORD byteLen = static_cast<DWORD> ((std::wcslen (w) + 1) * sizeof (wchar_t));
        return ::RegSetValueExW (hKey, valueName, 0, REG_SZ,
                                 reinterpret_cast<const BYTE*> (w), byteLen) == ERROR_SUCCESS;
    }

    const wchar_t* resolveDesktopShellSubKey (const wchar_t* overrideKey) noexcept
    {
        return (overrideKey != nullptr && overrideKey[0] != L'\0')
                   ? overrideKey
                   : kDesktopBgShellExitSubKeyW;
    }

    struct RtlOsVersionInfoExW
    {
        ULONG dwOSVersionInfoSize;
        ULONG dwMajorVersion;
        ULONG dwMinorVersion;
        ULONG dwBuildNumber;
        ULONG dwPlatformId;
        WCHAR szCSDVersion[128];
    };

    void queryRealWindowsBuild (int& outMajor, int& outBuild) noexcept
    {
        outMajor = 10;
        outBuild = 0;
        using RtlGetVersionFn = LONG (WINAPI*) (RtlOsVersionInfoExW*);
        if (HMODULE ntdll = ::GetModuleHandleW (L"ntdll.dll"))
        {
            if (auto fn = reinterpret_cast<RtlGetVersionFn> (::GetProcAddress (ntdll, "RtlGetVersion")))
            {
                RtlOsVersionInfoExW ver {};
                ver.dwOSVersionInfoSize = sizeof (ver);
                if (fn (&ver) == 0)
                {
                    outMajor = static_cast<int> (ver.dwMajorVersion);
                    outBuild = static_cast<int> (ver.dwBuildNumber);
                }
            }
        }
    }

    bool queryWin11ClassicContextMenuOverrideActive() noexcept
    {
        static constexpr const wchar_t* kClassicClsidInprocW =
            L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32";

        HKEY hKey = nullptr;
        if (::RegOpenKeyExW (HKEY_CURRENT_USER, kClassicClsidInprocW, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
            return false;

        DWORD type = 0;
        wchar_t buf[16] {};
        DWORD cb = sizeof (buf);
        const LONG rc = ::RegQueryValueExW (hKey, nullptr, nullptr, &type, reinterpret_cast<LPBYTE> (buf), &cb);
        ::RegCloseKey (hKey);

        // Win11 经典菜单注册表覆盖约定：InprocServer32 默认值存在且为空串 ""
        return (rc == ERROR_SUCCESS) && (type == REG_SZ || type == REG_EXPAND_SZ) && (buf[0] == L'\0');
    }

    bool queryVisibleMenuRectPx (HWND menuHwnd, WallpaperRectPx& outRc) noexcept
    {
        if (menuHwnd == nullptr || ! ::IsWindow (menuHwnd))
            return false;

        using DwmGetAttrFn = HRESULT (WINAPI*) (HWND, DWORD, PVOID, DWORD);
        static DwmGetAttrFn sDwmGetAttr = []() noexcept -> DwmGetAttrFn
        {
            HMODULE mod = ::GetModuleHandleW (L"dwmapi.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"dwmapi.dll");
            return mod != nullptr
                       ? reinterpret_cast<DwmGetAttrFn> (::GetProcAddress (mod, "DwmGetWindowAttribute"))
                       : nullptr;
        }();

        if (sDwmGetAttr != nullptr)
        {
            DWORD cloaked = 0;
            if (SUCCEEDED (sDwmGetAttr (menuHwnd, DWMWA_CLOAKED, &cloaked, sizeof (cloaked))) && cloaked != 0)
                return false;

            RECT ext {};
            if (SUCCEEDED (sDwmGetAttr (menuHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof (ext)))
                && ext.right > ext.left && ext.bottom > ext.top)
            {
                outRc = rectToWallpaperPx (ext);
                return true;
            }
        }

        RECT wr {};
        if (! ::GetWindowRect (menuHwnd, &wr) || wr.right <= wr.left || wr.bottom <= wr.top)
            return false;
        outRc = rectToWallpaperPx (wr);
        return true;
    }

    struct DesktopPointHitCtx
    {
        POINT pt {};
        HWND  ignorePopup = nullptr;
        HWND  hitTopHwnd  = nullptr;
    };

    BOOL CALLBACK enumTopWindowAtPoint (HWND topHwnd, LPARAM lParam) noexcept
    {
        auto* ctx = reinterpret_cast<DesktopPointHitCtx*> (lParam);
        if (ctx == nullptr || topHwnd == nullptr || topHwnd == ctx->ignorePopup)
            return TRUE;
        if (! ::IsWindowVisible (topHwnd) || ::IsIconic (topHwnd))
            return TRUE;

        const LONG_PTR ex = ::GetWindowLongPtrW (topHwnd, GWL_EXSTYLE);
        if ((ex & WS_EX_TRANSPARENT) != 0)
            return TRUE;

        WallpaperRectPx rc {};
        if (! queryVisibleMenuRectPx (topHwnd, rc))
            return TRUE;

        if (ctx->pt.x >= rc.x && ctx->pt.x < rc.right()
            && ctx->pt.y >= rc.y && ctx->pt.y < rc.bottom())
        {
            wchar_t cls[64] {};
            ::GetClassNameW (topHwnd, cls, 63);
            if (::lstrcmpW (cls, L"XamlExplorerHostIslandWindow") == 0
                || ::lstrcmpW (cls, L"PopupHost") == 0
                || ::lstrcmpW (cls, L"#32768") == 0)
            {
                return TRUE;
            }
            ctx->hitTopHwnd = topHwnd;
            return FALSE;
        }
        return TRUE;
    }

    bool isPointOnExposedDesktopBackground (POINT pt, HWND ignorePopupHwnd) noexcept
    {
        DesktopPointHitCtx hit { pt, ignorePopupHwnd, nullptr };
        ::EnumWindows (&enumTopWindowAtPoint, reinterpret_cast<LPARAM> (&hit));
        if (hit.hitTopHwnd == nullptr)
            return false;

        HWND progman = ::FindWindowW (L"Progman", nullptr);
        if (hit.hitTopHwnd == progman)
            return true;

        if (::FindWindowExW (hit.hitTopHwnd, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr)
            return true;

        wchar_t cls[64] {};
        ::GetClassNameW (hit.hitTopHwnd, cls, 63);
        return ::lstrcmpW (cls, L"WorkerW") == 0;
    }
} // namespace
#endif // JUCE_WINDOWS

bool registerDesktopWallpaperExitContextMenu (const juce::File& exeFile,
                                              const juce::String& localizedMenuLabel,
                                              bool allowOsRegistryMutation,
                                              const wchar_t* registrySubKeyOverride) noexcept
{
    const auto fullExe = exeFile.getFullPathName().trim();
    const auto label   = localizedMenuLabel.trim();
    if (fullExe.isEmpty() || label.isEmpty())
        return false;

    if (! allowOsRegistryMutation)
        return true;

   #if JUCE_WINDOWS
    const wchar_t* subKey = resolveDesktopShellSubKey (registrySubKeyOverride);
    const std::wstring cmdSubKey = std::wstring (subKey) + L"\\command";

    HKEY hVerbKey = nullptr;
    if (::RegCreateKeyExW (HKEY_CURRENT_USER, subKey, 0, nullptr,
                           REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hVerbKey, nullptr) != ERROR_SUCCESS)
    {
        return false;
    }

    const auto iconStr = buildDesktopWallpaperExitIconString (exeFile);
    const bool verbOk  = writeHkcuRegSzValue (hVerbKey, nullptr, label)
                      && writeHkcuRegSzValue (hVerbKey, L"MUIVerb", label)
                      && writeHkcuRegSzValue (hVerbKey, L"Icon", iconStr)
                      && writeHkcuRegSzValue (hVerbKey, L"Position", "Top");
    ::RegCloseKey (hVerbKey);
    if (! verbOk)
        return false;

    HKEY hCmdKey = nullptr;
    if (::RegCreateKeyExW (HKEY_CURRENT_USER, cmdSubKey.c_str(), 0, nullptr,
                           REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hCmdKey, nullptr) != ERROR_SUCCESS)
    {
        return false;
    }

    const auto cmdStr = buildDesktopWallpaperExitCommandString (exeFile);
    const bool cmdOk  = writeHkcuRegSzValue (hCmdKey, nullptr, cmdStr);
    ::RegCloseKey (hCmdKey);
    return cmdOk;
   #else
    juce::ignoreUnused (registrySubKeyOverride);
    return false;
   #endif
}

bool unregisterDesktopWallpaperExitContextMenu (bool allowOsRegistryMutation,
                                                const wchar_t* registrySubKeyOverride) noexcept
{
    if (! allowOsRegistryMutation)
        return true;

   #if JUCE_WINDOWS
    const wchar_t* subKey = resolveDesktopShellSubKey (registrySubKeyOverride);
    const std::wstring cmdSubKey = std::wstring (subKey) + L"\\command";

    ::RegDeleteKeyW (HKEY_CURRENT_USER, cmdSubKey.c_str());
    const LONG treeRc = ::RegDeleteTreeW (HKEY_CURRENT_USER, subKey);
    const LONG keyRc  = ::RegDeleteKeyW (HKEY_CURRENT_USER, subKey);

    return (treeRc == ERROR_SUCCESS || treeRc == ERROR_FILE_NOT_FOUND || treeRc == ERROR_PATH_NOT_FOUND)
        && (keyRc  == ERROR_SUCCESS || keyRc  == ERROR_FILE_NOT_FOUND || keyRc  == ERROR_PATH_NOT_FOUND);
   #else
    juce::ignoreUnused (registrySubKeyOverride);
    return true;
   #endif
}

bool isDesktopWallpaperExitContextMenuRegistered (const wchar_t* registrySubKeyOverride) noexcept
{
   #if JUCE_WINDOWS
    const wchar_t* subKey = resolveDesktopShellSubKey (registrySubKeyOverride);
    const std::wstring cmdSubKey = std::wstring (subKey) + L"\\command";

    HKEY hCmdKey = nullptr;
    if (::RegOpenKeyExW (HKEY_CURRENT_USER, cmdSubKey.c_str(), 0, KEY_READ, &hCmdKey) != ERROR_SUCCESS)
        return false;

    DWORD type = 0;
    wchar_t buf[512] {};
    DWORD cb = sizeof (buf);
    const LONG rc = ::RegQueryValueExW (hCmdKey, nullptr, nullptr, &type, reinterpret_cast<LPBYTE> (buf), &cb);
    ::RegCloseKey (hCmdKey);
    return (rc == ERROR_SUCCESS) && (type == REG_SZ || type == REG_EXPAND_SZ) && (buf[0] != L'\0');
   #else
    juce::ignoreUnused (registrySubKeyOverride);
    return false;
   #endif
}

bool isWindows11ModernDesktopContextMenuEnabled() noexcept
{
   #if JUCE_WINDOWS
    int major = 10, build = 0;
    queryRealWindowsBuild (major, build);
    const bool classicOverride = queryWin11ClassicContextMenuOverrideActive();
    return shouldEnableModernContextMenuCompanion (major, build, classicOverride);
   #else
    return false;
   #endif
}

struct DesktopWallpaperModernMenuCompanion::Impl
   #if JUCE_WINDOWS
    final : private juce::Timer
   #endif
{
   #if JUCE_WINDOWS
    class CompanionBarComponent final : public juce::Component
    {
    public:
        explicit CompanionBarComponent (std::function<void()> onClicked)
            : onClicked_ (std::move (onClicked))
        {
            setOpaque (! PinkXP::Liquid::enabled());
            setWantsKeyboardFocus (false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setLabelText (const juce::String& text)
        {
            if (label_ != text)
            {
                label_ = text;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds();
            if (b.isEmpty())
                return;

            const bool highlight = hovered_ || pressed_;
            PinkXP::drawDialogButton (g, b, highlight ? PinkXP::sel : PinkXP::btnFace,
                                      PinkXP::dark, 2, pressed_);

            g.setColour (highlight ? PinkXP::selInk : PinkXP::ink);
            auto f = ::getPinkXPLookAndFeel().getPopupMenuFont();
            f.setHeight (14.0f);
            g.setFont (f);
            g.drawText (juce::String::fromUTF8 ("\xe2\x98\x85 ") + label_,
                        b.reduced (10, 2),
                        juce::Justification::centredLeft,
                        true);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered_ = false; pressed_ = false; repaint(); }
        void mouseDown  (const juce::MouseEvent& e) override
        {
            if (e.mods.isLeftButtonDown())
            {
                pressed_ = true;
                repaint();
            }
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool trigger = pressed_ && getLocalBounds().contains (e.getPosition());
            pressed_ = false;
            repaint();
            if (trigger && onClicked_)
                onClicked_();
        }

    private:
        std::function<void()> onClicked_;
        juce::String          label_;
        bool                  hovered_ = false;
        bool                  pressed_ = false;
    };

    static std::vector<Impl*>& activeRegistry() noexcept
    {
        static std::vector<Impl*> sList;
        return sList;
    }

    static void CALLBACK winEventProc (HWINEVENTHOOK hook,
                                       DWORD event,
                                       HWND hwnd,
                                       LONG idObject,
                                       LONG idChild,
                                       DWORD /*idEventThread*/,
                                       DWORD /*dwmsEventTime*/) noexcept
    {
        if (hwnd == nullptr || idObject != OBJID_WINDOW || idChild != CHILDID_SELF)
            return;

        for (Impl* inst : activeRegistry())
        {
            if (inst != nullptr && inst->hook_ == hook)
            {
                inst->onExplorerWindowEvent (event, hwnd);
                break;
            }
        }
    }

    ~Impl() override
    {
        stop();
    }

    void start (uintptr_t targetMonitorHandle,
                std::function<juce::String()> labelProvider,
                std::function<void()> onExitRequested)
    {
        stop();

        if (! isWindows11ModernDesktopContextMenuEnabled())
            return;

        HWND progman = ::FindWindowW (L"Progman", nullptr);
        if (progman == nullptr)
            return;

        DWORD explorerPid = 0;
        ::GetWindowThreadProcessId (progman, &explorerPid);
        if (explorerPid == 0)
            return;

        targetMonitor_   = targetMonitorHandle;
        labelProvider_   = std::move (labelProvider);
        onExitRequested_ = std::move (onExitRequested);

        hook_ = ::SetWinEventHook (EVENT_OBJECT_SHOW,
                                   EVENT_OBJECT_HIDE,
                                   nullptr,
                                   &Impl::winEventProc,
                                   explorerPid,
                                   0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (hook_ != nullptr)
            activeRegistry().push_back (this);
    }

    void stop() noexcept
    {
        stopTimer();
        hideCompanionBar();

        if (hook_ != nullptr)
        {
            HWINEVENTHOOK h = hook_;
            hook_ = nullptr;
            auto& reg = activeRegistry();
            for (auto it = reg.begin(); it != reg.end(); ++it)
            {
                if (*it == this)
                {
                    reg.erase (it);
                    break;
                }
            }
            ::UnhookWinEvent (h);
        }

        trackedMenuHwnd_ = nullptr;
        targetMonitor_   = 0;
    }

    void refreshLabel()
    {
        if (bar_ != nullptr && labelProvider_)
            bar_->setLabelText (labelProvider_());
    }

    bool isMonitoring() const noexcept
    {
        return hook_ != nullptr;
    }

    void onExplorerWindowEvent (DWORD event, HWND hwnd) noexcept
    {
        if (event == EVENT_OBJECT_HIDE)
        {
            if (hwnd == trackedMenuHwnd_)
                hideCompanionBar();
            return;
        }

        if (event != EVENT_OBJECT_SHOW)
            return;

        if (::GetParent (hwnd) != nullptr || ! ::IsWindowVisible (hwnd))
            return;

        wchar_t cls[64] {};
        ::GetClassNameW (hwnd, cls, 63);
        if (::lstrcmpW (cls, L"XamlExplorerHostIslandWindow") != 0)
            return;

        // 若传统 #32768 菜单同时在场（例如用户点击了「显示更多选项」），原生注册表项已在顶部，绝不重复叠加伴随条
        if (HWND classicMenu = ::FindWindowW (L"#32768", nullptr))
            if (::IsWindowVisible (classicMenu))
                return;

        POINT cursorPt {};
        if (! ::GetCursorPos (&cursorPt))
            return;

        if (targetMonitor_ != 0)
        {
            HMONITOR clickMon = ::MonitorFromPoint (cursorPt, MONITOR_DEFAULTTONEAREST);
            if (reinterpret_cast<uintptr_t> (clickMon) != targetMonitor_)
                return;
        }

        if (! isPointOnExposedDesktopBackground (cursorPt, hwnd))
            return;

        trackedMenuHwnd_ = hwnd;
        syncCompanionBarToTrackedMenu();
        if (bar_ != nullptr && bar_->isVisible())
            startTimer (40);
    }

    void syncCompanionBarToTrackedMenu()
    {
        if (trackedMenuHwnd_ == nullptr || ! ::IsWindow (trackedMenuHwnd_) || ! ::IsWindowVisible (trackedMenuHwnd_))
        {
            hideCompanionBar();
            return;
        }

        if (HWND classicMenu = ::FindWindowW (L"#32768", nullptr))
        {
            if (::IsWindowVisible (classicMenu))
            {
                hideCompanionBar();
                return;
            }
        }

        WallpaperRectPx menuPx {};
        if (! queryVisibleMenuRectPx (trackedMenuHwnd_, menuPx) || menuPx.w < 80 || menuPx.h < 40)
            return;

        HMONITOR hMon = ::MonitorFromWindow (trackedMenuHwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (hMon == nullptr || ! ::GetMonitorInfoW (hMon, &mi))
            return;

        double dpiScale = 1.0;
        if (UINT dpi = ::GetDpiForWindow (trackedMenuHwnd_))
            dpiScale = juce::jmax (1.0, static_cast<double> (dpi) / 96.0);

        const int barHeightPx = juce::roundToInt (34.0 * dpiScale);
        const int gapPx       = juce::roundToInt (4.0  * dpiScale);
        const auto workPx     = rectToWallpaperPx (mi.rcWork);
        const auto targetPx   = computeModernContextMenuCompanionBounds (menuPx, workPx, barHeightPx, gapPx);
        if (targetPx.isEmpty())
            return;

        if (bar_ == nullptr)
        {
            bar_ = std::make_unique<CompanionBarComponent> ([this]()
            {
                handleCompanionClicked();
            });
            bar_->setSize (juce::jmax (160, juce::roundToInt (targetPx.w / dpiScale)), 34);
            bar_->addToDesktop (juce::ComponentPeer::windowIsTemporary
                                | juce::ComponentPeer::windowIgnoresKeyPresses);
            if (auto* peer = bar_->getPeer())
                peer->setCurrentRenderingEngine (0);
        }

        if (labelProvider_)
            bar_->setLabelText (labelProvider_());

        bar_->setVisible (true);
        if (auto* barHwnd = reinterpret_cast<HWND> (bar_->getWindowHandle()))
        {
            const LONG_PTR ex = ::GetWindowLongPtrW (barHwnd, GWL_EXSTYLE);
            ::SetWindowLongPtrW (barHwnd, GWL_EXSTYLE,
                                 (ex & ~((LONG_PTR) WS_EX_APPWINDOW))
                                 | (LONG_PTR) (WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE));
            ::SetWindowPos (barHwnd, HWND_TOPMOST,
                            targetPx.x, targetPx.y, targetPx.w, targetPx.h,
                            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        }
    }

    void handleCompanionClicked()
    {
        HWND menuToClose = trackedMenuHwnd_;
        hideCompanionBar();

        if (menuToClose != nullptr && ::IsWindow (menuToClose))
            ::PostMessageW (menuToClose, WM_CLOSE, 0, 0);
        if (HWND progman = ::FindWindowW (L"Progman", nullptr))
            ::PostMessageW (progman, WM_CANCELMODE, 0, 0);

        if (auto cb = onExitRequested_)
            juce::MessageManager::callAsync (cb);
    }

    void hideCompanionBar() noexcept
    {
        stopTimer();
        trackedMenuHwnd_ = nullptr;
        if (bar_ != nullptr)
        {
            bar_->removeFromDesktop();
            bar_.reset();
        }
    }

    void timerCallback() override
    {
        syncCompanionBarToTrackedMenu();
    }

    HWINEVENTHOOK                   hook_            = nullptr;
    HWND                            trackedMenuHwnd_ = nullptr;
    uintptr_t                       targetMonitor_   = 0;
    std::function<juce::String()>   labelProvider_;
    std::function<void()>           onExitRequested_;
    std::unique_ptr<CompanionBarComponent> bar_;
   #else
    void start (uintptr_t, std::function<juce::String()>, std::function<void()>) {}
    void stop() noexcept {}
    void refreshLabel() {}
    bool isMonitoring() const noexcept { return false; }
   #endif
};

DesktopWallpaperModernMenuCompanion::DesktopWallpaperModernMenuCompanion()
    : impl_ (std::make_unique<Impl>())
{
}

DesktopWallpaperModernMenuCompanion::~DesktopWallpaperModernMenuCompanion() = default;

void DesktopWallpaperModernMenuCompanion::start (uintptr_t targetMonitorHandle,
                                                 std::function<juce::String()> labelProvider,
                                                 std::function<void()> onExitRequested)
{
    if (impl_ != nullptr)
        impl_->start (targetMonitorHandle, std::move (labelProvider), std::move (onExitRequested));
}

void DesktopWallpaperModernMenuCompanion::stop() noexcept
{
    if (impl_ != nullptr)
        impl_->stop();
}

void DesktopWallpaperModernMenuCompanion::refreshLabel()
{
    if (impl_ != nullptr)
        impl_->refreshLabel();
}

bool DesktopWallpaperModernMenuCompanion::isMonitoring() const noexcept
{
    return impl_ != nullptr && impl_->isMonitoring();
}

// ==========================================================
// 原系统桌面壁纸读取、铺放拟合、压暗与 CRT / Y2K 像素复古滤镜实现
// ==========================================================
namespace
{
    juce::Image ensureSoftwareRgbCopy (const juce::Image& src)
    {
        if (! src.isValid())
            return {};
        const int w = src.getWidth();
        const int h = src.getHeight();
        juce::Image sw (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (sw);
            g.drawImageAt (src, 0, 0);
        }
        return sw;
    }

   #if JUCE_WINDOWS
    juce::Image loadAnyWindowsWallpaperFile (const juce::File& file)
    {
        if (! file.existsAsFile() || file.getSize() <= 16)
            return {};
        // 优先走纯 CPU 线程局部 WIC 解码（SoftwareImageType，零 Direct2D 初始化开销、零 UI 线程 CoUninitialize）；
        // 超出 64MB 的巨幅无压缩 BMP 等边缘壁纸回退 JUCE ImageFileFormat 并转为 SoftwareImageType 副本
        if (juce::Image wicImg = y2k::winwic::decodeFileSafe (file, 16384); wicImg.isValid())
            return wicImg;
        if (file.getSize() <= static_cast<juce::int64> (256ull * 1024ull * 1024ull))
        {
            juce::Image img = juce::ImageFileFormat::loadFrom (file);
            if (img.isValid() && img.getWidth() <= 16384 && img.getHeight() <= 16384)
                return ensureSoftwareRgbCopy (img);
        }
        return {};
    }

    juce::Colour readRegistryDesktopBackgroundColour() noexcept
    {
        HKEY hKey = nullptr;
        if (::RegOpenKeyExW (HKEY_CURRENT_USER, L"Control Panel\\Colors", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
        {
            wchar_t buf[64] {};
            DWORD cb = sizeof (buf);
            DWORD type = 0;
            if (::RegQueryValueExW (hKey, L"Background", nullptr, &type,
                                    reinterpret_cast<LPBYTE> (buf), &cb) == ERROR_SUCCESS)
            {
                ::RegCloseKey (hKey);
                juce::StringArray parts;
                parts.addTokens (juce::String (buf).trim(), " \t", "");
                parts.removeEmptyStrings();
                if (parts.size() >= 3)
                {
                    return juce::Colour ((juce::uint8) juce::jlimit (0, 255, parts[0].getIntValue()),
                                         (juce::uint8) juce::jlimit (0, 255, parts[1].getIntValue()),
                                         (juce::uint8) juce::jlimit (0, 255, parts[2].getIntValue()));
                }
            }
            else
            {
                ::RegCloseKey (hKey);
            }
        }
        const DWORD sysCol = ::GetSysColor (COLOR_DESKTOP);
        return juce::Colour ((juce::uint8) GetRValue (sysCol),
                             (juce::uint8) GetGValue (sysCol),
                             (juce::uint8) GetBValue (sysCol));
    }

    DesktopWallpaperFitMode readRegistryDesktopWallpaperFitMode() noexcept
    {
        int style = 10;
        int tile  = 0;
        HKEY hKey = nullptr;
        if (::RegOpenKeyExW (HKEY_CURRENT_USER, L"Control Panel\\Desktop", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
        {
            wchar_t buf[32] {};
            DWORD cb = sizeof (buf);
            DWORD type = 0;
            if (::RegQueryValueExW (hKey, L"WallpaperStyle", nullptr, &type,
                                    reinterpret_cast<LPBYTE> (buf), &cb) == ERROR_SUCCESS)
                style = juce::String (buf).trim().getIntValue();

            cb = sizeof (buf);
            std::memset (buf, 0, sizeof (buf));
            if (::RegQueryValueExW (hKey, L"TileWallpaper", nullptr, &type,
                                    reinterpret_cast<LPBYTE> (buf), &cb) == ERROR_SUCCESS)
                tile = juce::String (buf).trim().getIntValue();

            ::RegCloseKey (hKey);
        }

        if (tile != 0)   return DesktopWallpaperFitMode::tile;
        if (style == 22) return DesktopWallpaperFitMode::span;
        if (style == 10) return DesktopWallpaperFitMode::fill;
        if (style == 6)  return DesktopWallpaperFitMode::fit;
        if (style == 2)  return DesktopWallpaperFitMode::stretch;
        return DesktopWallpaperFitMode::center;
    }
   #endif
} // namespace

SystemWallpaperCaptureResult probeWindowsDesktopWallpaperMetadataForMonitor (uintptr_t targetMonitorHandle,
                                                                             const WallpaperRectPx& monitorRectPx)
{
    SystemWallpaperCaptureResult out;
   #if JUCE_WINDOWS
    out.virtualScreenPx = {
        ::GetSystemMetrics (SM_XVIRTUALSCREEN),
        ::GetSystemMetrics (SM_YVIRTUALSCREEN),
        ::GetSystemMetrics (SM_CXVIRTUALSCREEN),
        ::GetSystemMetrics (SM_CYVIRTUALSCREEN)
    };
    out.backgroundColour = readRegistryDesktopBackgroundColour();
    out.fitMode          = readRegistryDesktopWallpaperFitMode();

    WallpaperRectPx effectiveMon = monitorRectPx;
    if (effectiveMon.isEmpty() && targetMonitorHandle != 0)
        queryMonitorTotalRectPx (reinterpret_cast<HMONITOR> (targetMonitorHandle), effectiveMon);
    if (effectiveMon.isEmpty())
        effectiveMon = { 0, 0, ::GetSystemMetrics (SM_CXSCREEN), ::GetSystemMetrics (SM_CYSCREEN) };

    juce::String candidatePath;

    // 1) 首选 COM IDesktopWallpaper（支持多显示器各自独立壁纸、幻灯片轮播当前帧与精确填充枚举）
    {
        const bool onMessageThread =
            (juce::MessageManager::getInstanceWithoutCreating() != nullptr
             && juce::MessageManager::getInstanceWithoutCreating()->isThisTheMessageThread());
        const HRESULT hrCo = ::CoInitializeEx (
            nullptr,
            onMessageThread ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED);
        // 严禁在 UI 消息线程调用 CoUninitialize（engineering-lessons §2）
        const bool needUninit = (! onMessageThread) && (hrCo == S_OK || hrCo == S_FALSE);
        struct CoGuard
        {
            bool active = false;
            ~CoGuard() { if (active) ::CoUninitialize(); }
        } coGuard { needUninit };

        IDesktopWallpaper* dw = nullptr;
        if (SUCCEEDED (::CoCreateInstance (CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL,
                                           IID_PPV_ARGS (&dw))) && dw != nullptr)
        {
            COLORREF cr = 0;
            if (SUCCEEDED (dw->GetBackgroundColor (&cr)))
                out.backgroundColour = juce::Colour ((juce::uint8) GetRValue (cr),
                                                     (juce::uint8) GetGValue (cr),
                                                     (juce::uint8) GetBValue (cr));

            DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL;
            if (SUCCEEDED (dw->GetPosition (&pos)))
            {
                switch (pos)
                {
                    case DWPOS_CENTER:  out.fitMode = DesktopWallpaperFitMode::center;  break;
                    case DWPOS_TILE:    out.fitMode = DesktopWallpaperFitMode::tile;    break;
                    case DWPOS_STRETCH: out.fitMode = DesktopWallpaperFitMode::stretch; break;
                    case DWPOS_FIT:     out.fitMode = DesktopWallpaperFitMode::fit;     break;
                    case DWPOS_SPAN:    out.fitMode = DesktopWallpaperFitMode::span;    break;
                    case DWPOS_FILL:
                    default:            out.fitMode = DesktopWallpaperFitMode::fill;    break;
                }
            }

            UINT monCount = 0;
            if (SUCCEEDED (dw->GetMonitorDevicePathCount (&monCount)) && monCount > 0)
            {
                int bestOverlapArea = -1;
                for (UINT i = 0; i < monCount; ++i)
                {
                    LPWSTR monId = nullptr;
                    if (FAILED (dw->GetMonitorDevicePathAt (i, &monId)) || monId == nullptr)
                        continue;

                    RECT mr {};
                    if (SUCCEEDED (dw->GetMonitorRECT (monId, &mr)))
                    {
                        const int ix0 = std::max ((int) mr.left,   effectiveMon.x);
                        const int iy0 = std::max ((int) mr.top,    effectiveMon.y);
                        const int ix1 = std::min ((int) mr.right,  effectiveMon.right());
                        const int iy1 = std::min ((int) mr.bottom, effectiveMon.bottom());
                        const int area = (ix1 > ix0 && iy1 > iy0) ? ((ix1 - ix0) * (iy1 - iy0)) : 0;
                        if (area > bestOverlapArea)
                        {
                            LPWSTR wpPath = nullptr;
                            if (SUCCEEDED (dw->GetWallpaper (monId, &wpPath)) && wpPath != nullptr)
                            {
                                const juce::String p (wpPath);
                                if (p.isNotEmpty() && juce::File (p).existsAsFile())
                                {
                                    bestOverlapArea = area;
                                    candidatePath   = p;
                                }
                                ::CoTaskMemFree (wpPath);
                            }
                        }
                    }
                    ::CoTaskMemFree (monId);
                }
            }

            if (candidatePath.isEmpty())
            {
                LPWSTR anyWp = nullptr;
                if (SUCCEEDED (dw->GetWallpaper (nullptr, &anyWp)) && anyWp != nullptr)
                {
                    const juce::String p (anyWp);
                    if (p.isNotEmpty() && juce::File (p).existsAsFile())
                        candidatePath = p;
                    ::CoTaskMemFree (anyWp);
                }
            }
            dw->Release();
        }
    }

    // 2) 回退：SystemParametersInfoW(SPI_GETDESKWALLPAPER)
    if (candidatePath.isEmpty())
    {
        wchar_t spiBuf[MAX_PATH * 2] {};
        if (::SystemParametersInfoW (SPI_GETDESKWALLPAPER, (UINT) (MAX_PATH * 2 - 1), spiBuf, 0)
            && spiBuf[0] != L'\0')
        {
            const juce::String p (spiBuf);
            if (juce::File (p).existsAsFile())
                candidatePath = p;
        }
    }

    // 3) 回退：%APPDATA%\Microsoft\Windows\Themes\TranscodedWallpaper（涵盖动态主题包与幻灯片转码缓存）
    if (candidatePath.isEmpty())
    {
        const juce::File transcoded = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                          .getChildFile ("Microsoft/Windows/Themes/TranscodedWallpaper");
        if (transcoded.existsAsFile())
            candidatePath = transcoded.getFullPathName();
    }

    if (candidatePath.isNotEmpty())
    {
        const juce::File f (candidatePath);
        if (f.existsAsFile() && f.getSize() > 16)
        {
            out.sourcePath    = candidatePath;
            out.fileModTimeMs = f.getLastModificationTime().toMilliseconds();
        }
    }
   #else
    juce::ignoreUnused (targetMonitorHandle, monitorRectPx);
   #endif
    return out;
}

SystemWallpaperCaptureResult captureWindowsDesktopWallpaperForMonitor (uintptr_t targetMonitorHandle,
                                                                       const WallpaperRectPx& monitorRectPx)
{
    SystemWallpaperCaptureResult out = probeWindowsDesktopWallpaperMetadataForMonitor (targetMonitorHandle, monitorRectPx);
   #if JUCE_WINDOWS
    if (out.sourcePath.isNotEmpty())
    {
        const juce::File f (out.sourcePath);
        out.rawImage = loadAnyWindowsWallpaperFile (f);
        if (! out.rawImage.isValid())
        {
            out.sourcePath.clear();
            out.fileModTimeMs = 0;
        }
    }
   #endif
    return out;
}

juce::Image renderWallpaperImageWithFitAndFilter (const juce::Image& rawWallpaper,
                                                  juce::Colour desktopBgColour,
                                                  int outW,
                                                  int outH,
                                                  DesktopWallpaperFitMode fitMode,
                                                  float dimming01,
                                                  int retroFilterMode,
                                                  const WallpaperRectPx& monitorRectPx,
                                                  const WallpaperRectPx& virtualScreenPx,
                                                  float filterIntensity01,
                                                  float saturation,
                                                  juce::Colour themeDarkTone,
                                                  juce::Colour themeAccentTone)
{
    const int w = juce::jmax (1, outW);
    const int h = juce::jmax (1, outH);
    juce::Image out (juce::Image::RGB, w, h, false, juce::SoftwareImageType {});

    const float clampedDim = juce::jlimit (0.0f, 0.90f, dimming01);
    const float clampedSat = juce::jlimit (0.0f, 1.50f, saturation);
    const int   brightMul  = juce::jlimit (16, 256, juce::roundToInt ((1.0f - clampedDim) * 256.0f));
    const int   satMul     = juce::jlimit (0,  384, juce::roundToInt (clampedSat * 256.0f));
    const int   filter     = juce::jlimit (0, 5, retroFilterMode);
    const int   fxMix      = (filter == 0) ? 0 : juce::jlimit (26, 256, juce::roundToInt (juce::jlimit (0.10f, 1.0f, filterIntensity01) * 256.0f));

    // 1:1 预烘焙 RGB 底图直通快路径（控制台实时拖动压暗/饱和度/滤镜滑条时 100% 命中，跳过 4K fillAll + Graphics::drawImage 二次往返）
    const bool directRgb1To1 = rawWallpaper.isValid()
                            && rawWallpaper.getFormat() == juce::Image::RGB
                            && rawWallpaper.getWidth()  == w
                            && rawWallpaper.getHeight() == h
                            && (fitMode == DesktopWallpaperFitMode::stretch
                                || fitMode == DesktopWallpaperFitMode::center
                                || fitMode == DesktopWallpaperFitMode::fill
                                || fitMode == DesktopWallpaperFitMode::fit);

    if (! directRgb1To1)
    {
        // 1) 按 Windows 壁纸铺放几何绘制基础画面
        juce::Graphics g (out);
        g.fillAll (desktopBgColour.withAlpha (1.0f));
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

        if (rawWallpaper.isValid() && rawWallpaper.getWidth() > 0 && rawWallpaper.getHeight() > 0)
        {
            const int iw = rawWallpaper.getWidth();
            const int ih = rawWallpaper.getHeight();

            switch (fitMode)
            {
                case DesktopWallpaperFitMode::stretch:
                    g.drawImage (rawWallpaper, 0, 0, w, h, 0, 0, iw, ih);
                    break;

                case DesktopWallpaperFitMode::fit:
                {
                    const double scale = std::min ((double) w / (double) iw, (double) h / (double) ih);
                    const int dw = juce::jmax (1, juce::roundToInt ((double) iw * scale));
                    const int dh = juce::jmax (1, juce::roundToInt ((double) ih * scale));
                    g.drawImage (rawWallpaper, (w - dw) / 2, (h - dh) / 2, dw, dh, 0, 0, iw, ih);
                    break;
                }

                case DesktopWallpaperFitMode::center:
                {
                    g.drawImage (rawWallpaper, (w - iw) / 2, (h - ih) / 2, iw, ih, 0, 0, iw, ih);
                    break;
                }

                case DesktopWallpaperFitMode::tile:
                {
                    for (int ty = 0; ty < h; ty += ih)
                        for (int tx = 0; tx < w; tx += iw)
                            g.drawImageAt (rawWallpaper, tx, ty);
                    break;
                }

                case DesktopWallpaperFitMode::span:
                {
                    if (! virtualScreenPx.isEmpty() && ! monitorRectPx.isEmpty())
                    {
                        const double scale = std::max ((double) virtualScreenPx.w / (double) iw,
                                                       (double) virtualScreenPx.h / (double) ih);
                        const double spanW = (double) iw * scale;
                        const double spanH = (double) ih * scale;
                        const double spanX = (double) virtualScreenPx.x + ((double) virtualScreenPx.w - spanW) * 0.5;
                        const double spanY = (double) virtualScreenPx.y + ((double) virtualScreenPx.h - spanH) * 0.5;
                        const double monToOutX = (double) w / (double) juce::jmax (1, monitorRectPx.w);
                        const double monToOutY = (double) h / (double) juce::jmax (1, monitorRectPx.h);
                        const int dx = juce::roundToInt ((spanX - (double) monitorRectPx.x) * monToOutX);
                        const int dy = juce::roundToInt ((spanY - (double) monitorRectPx.y) * monToOutY);
                        const int dw = juce::jmax (1, juce::roundToInt (spanW * monToOutX));
                        const int dh = juce::jmax (1, juce::roundToInt (spanH * monToOutY));
                        g.drawImage (rawWallpaper, dx, dy, dw, dh, 0, 0, iw, ih);
                        break;
                    }
                    [[fallthrough]];
                }

                case DesktopWallpaperFitMode::fill:
                default:
                {
                    const double scale = std::max ((double) w / (double) iw, (double) h / (double) ih);
                    const int dw = juce::jmax (1, juce::roundToInt ((double) iw * scale));
                    const int dh = juce::jmax (1, juce::roundToInt ((double) ih * scale));
                    g.drawImage (rawWallpaper, (w - dw) / 2, (h - dh) / 2, dw, dh, 0, 0, iw, ih);
                    break;
                }
            }
        }

        if (brightMul == 256 && satMul == 256 && fxMix == 0)
            return out;
    }

    juce::Image::BitmapData bd (out, juce::Image::BitmapData::readWrite);
    const int stride = bd.pixelStride;

    // 2) 先统一施加饱和度与压暗度（直接扫描线 PixelRGB 整数定点运算；1:1 快路径直接从 rawWallpaper 单遍融合写入）
    if (directRgb1To1)
    {
        const juce::Image::BitmapData srcBd (rawWallpaper, juce::Image::BitmapData::readOnly);
        const int srcStride = srcBd.pixelStride;
        if (brightMul == 256 && satMul == 256)
        {
            if (srcStride == stride)
            {
                const size_t rowBytes = (size_t) w * (size_t) stride;
                for (int y = 0; y < h; ++y)
                    std::memcpy (bd.getLinePointer (y), srcBd.getLinePointer (y), rowBytes);
            }
            else
            {
                for (int y = 0; y < h; ++y)
                {
                    const juce::uint8* srcLine = srcBd.getLinePointer (y);
                    juce::uint8* dstLine       = bd.getLinePointer (y);
                    for (int x = 0; x < w; ++x, srcLine += srcStride, dstLine += stride)
                        *reinterpret_cast<juce::PixelRGB*> (dstLine) = *reinterpret_cast<const juce::PixelRGB*> (srcLine);
                }
            }
            if (fxMix == 0)
                return out;
        }
        else
        {
            for (int y = 0; y < h; ++y)
            {
                const juce::uint8* srcLine = srcBd.getLinePointer (y);
                juce::uint8* dstLine       = bd.getLinePointer (y);
                for (int x = 0; x < w; ++x, srcLine += srcStride, dstLine += stride)
                {
                    const auto& sp = *reinterpret_cast<const juce::PixelRGB*> (srcLine);
                    int r = (int) sp.getRed();
                    int g = (int) sp.getGreen();
                    int b = (int) sp.getBlue();
                    if (satMul != 256)
                    {
                        const int luma = (r * 54 + g * 183 + b * 19) >> 8;
                        r = luma + (((r - luma) * satMul) >> 8);
                        g = luma + (((g - luma) * satMul) >> 8);
                        b = luma + (((b - luma) * satMul) >> 8);
                    }
                    r = (juce::jlimit (0, 255, r) * brightMul) >> 8;
                    g = (juce::jlimit (0, 255, g) * brightMul) >> 8;
                    b = (juce::jlimit (0, 255, b) * brightMul) >> 8;
                    reinterpret_cast<juce::PixelRGB*> (dstLine)->setARGB (
                        255u, (juce::uint8) r, (juce::uint8) g, (juce::uint8) b);
                }
            }
        }
    }
    else if (brightMul != 256 || satMul != 256)
    {
        for (int y = 0; y < h; ++y)
        {
            juce::uint8* line = bd.getLinePointer (y);
            for (int x = 0; x < w; ++x, line += stride)
            {
                auto& px = *reinterpret_cast<juce::PixelRGB*> (line);
                int r = (int) px.getRed();
                int g = (int) px.getGreen();
                int b = (int) px.getBlue();
                if (satMul != 256)
                {
                    const int luma = (r * 54 + g * 183 + b * 19) >> 8;
                    r = luma + (((r - luma) * satMul) >> 8);
                    g = luma + (((g - luma) * satMul) >> 8);
                    b = luma + (((b - luma) * satMul) >> 8);
                }
                r = (juce::jlimit (0, 255, r) * brightMul) >> 8;
                g = (juce::jlimit (0, 255, g) * brightMul) >> 8;
                b = (juce::jlimit (0, 255, b) * brightMul) >> 8;
                px.setARGB (255u, (juce::uint8) r, (juce::uint8) g, (juce::uint8) b);
            }
        }
    }

    if (fxMix == 0)
        return out;

    auto lerpByte = [fxMix] (int baseV, int fxV) noexcept -> juce::uint8
    {
        return (juce::uint8) juce::jlimit (0, 255, baseV + (((fxV - baseV) * fxMix) >> 8));
    };

    // 3) Y2K 像素点阵滤镜（filter == 2）：硬边马赛克块采样 + 2x2 Bayer 有序复古抖动量化 + 1px 微像素缝
    if (filter == 2)
    {
        const int cell = juce::jmax (3, juce::jmin (w, h) / 240);
        static constexpr int kBayer2x2[2][2] = {
            { -10,  +4 },
            { +10,  -4 }
        };

        for (int by = 0; by < h; by += cell)
        {
            const int yEnd = juce::jmin (h, by + cell);
            const int cy   = (by + yEnd - 1) / 2;
            const juce::uint8* cyLine = bd.getLinePointer (cy);
            for (int bx = 0; bx < w; bx += cell)
            {
                const int xEnd = juce::jmin (w, bx + cell);
                const int cx   = (bx + xEnd - 1) / 2;
                const auto& sample = *reinterpret_cast<const juce::PixelRGB*> (cyLine + cx * stride);

                const int dither = kBayer2x2[(by / cell) & 1][(bx / cell) & 1];
                const int rBlk = (juce::jlimit (0, 255, (int) sample.getRed()   + dither) / 16) * 16;
                const int gBlk = (juce::jlimit (0, 255, (int) sample.getGreen() + dither) / 16) * 16;
                const int bBlk = (juce::jlimit (0, 255, (int) sample.getBlue()  + dither) / 16) * 16;
                const int rGap = (rBlk * 208) >> 8;
                const int gGap = (gBlk * 208) >> 8;
                const int bGap = (bBlk * 208) >> 8;

                for (int py = by; py < yEnd; ++py)
                {
                    const bool isBottomEdge = (cell >= 4 && py == yEnd - 1);
                    juce::uint8* pyLine = bd.getLinePointer (py) + bx * stride;
                    for (int px = bx; px < xEnd; ++px, pyLine += stride)
                    {
                        const bool isRightEdge = (cell >= 4 && px == xEnd - 1);
                        const int fr = (isBottomEdge || isRightEdge) ? rGap : rBlk;
                        const int fg = (isBottomEdge || isRightEdge) ? gGap : gBlk;
                        const int fb = (isBottomEdge || isRightEdge) ? bGap : bBlk;
                        auto& dstPx = *reinterpret_cast<juce::PixelRGB*> (pyLine);
                        if (fxMix >= 255)
                        {
                            dstPx.setARGB (255u, (juce::uint8) fr, (juce::uint8) fg, (juce::uint8) fb);
                        }
                        else
                        {
                            dstPx.setARGB (255u,
                                lerpByte ((int) dstPx.getRed(),   fr),
                                lerpByte ((int) dstPx.getGreen(), fg),
                                lerpByte ((int) dstPx.getBlue(),  fb));
                        }
                    }
                }
            }
        }
        return out;
    }

    // 4a) 无邻域依赖单点明度滤镜（filter == 4 主题双色调 & filter == 5 荧光绿终端）：
    //     预计算精确 256 阶整数明度查找表并原地单遍扫描，消除 8.3M 次逐像素除法/分支与 rowR/G/B 行缓冲拷贝（字节级 100% 一致）
    if (filter == 4)
    {
        const int darkR = (int) themeDarkTone.getRed();
        const int darkG = (int) themeDarkTone.getGreen();
        const int darkB = (int) themeDarkTone.getBlue();
        const int accR  = (int) themeAccentTone.getRed();
        const int accG  = (int) themeAccentTone.getGreen();
        const int accB  = (int) themeAccentTone.getBlue();
        const int hiR   = juce::jmin (255, accR + ((255 - accR) * 140 >> 8));
        const int hiG   = juce::jmin (255, accG + ((255 - accG) * 140 >> 8));
        const int hiB   = juce::jmin (255, accB + ((255 - accB) * 140 >> 8));

        int duoFxR[256] {};
        int duoFxG[256] {};
        int duoFxB[256] {};
        for (int luma = 0; luma < 256; ++luma)
        {
            if (luma < 140)
            {
                const int t = (luma * 256) / 140;
                duoFxR[luma] = darkR + (((accR - darkR) * t) >> 8);
                duoFxG[luma] = darkG + (((accG - darkG) * t) >> 8);
                duoFxB[luma] = darkB + (((accB - darkB) * t) >> 8);
            }
            else
            {
                const int t = ((luma - 140) * 256) / 115;
                duoFxR[luma] = accR + (((hiR - accR) * t) >> 8);
                duoFxG[luma] = accG + (((hiG - accG) * t) >> 8);
                duoFxB[luma] = accB + (((hiB - accB) * t) >> 8);
            }
        }

        for (int y = 0; y < h; ++y)
        {
            juce::uint8* dst = bd.getLinePointer (y);
            for (int x = 0; x < w; ++x, dst += stride)
            {
                auto& px = *reinterpret_cast<juce::PixelRGB*> (dst);
                const int r = (int) px.getRed();
                const int g = (int) px.getGreen();
                const int b = (int) px.getBlue();
                const int luma = (r * 54 + g * 183 + b * 19) >> 8;
                px.setARGB (255u,
                    lerpByte (r, duoFxR[luma]),
                    lerpByte (g, duoFxG[luma]),
                    lerpByte (b, duoFxB[luma]));
            }
        }
        return out;
    }

    if (filter == 5)
    {
        int phosFxR[2][256] {};
        int phosFxG[2][256] {};
        int phosFxB[2][256] {};
        for (int odd = 0; odd < 2; ++odd)
        {
            const int scanMul = (odd == 1) ? 204 : 256;
            for (int rawLuma = 0; rawLuma < 256; ++rawLuma)
            {
                const int luma = juce::jlimit (0, 255, ((rawLuma - 24) * 292) >> 8);
                const int p    = (luma * scanMul) >> 8;
                phosFxR[odd][rawLuma] = (p * 42) >> 8;
                phosFxG[odd][rawLuma] = juce::jmin (255, 6 + ((p * 248) >> 8));
                phosFxB[odd][rawLuma] = (p * 76) >> 8;
            }
        }

        for (int y = 0; y < h; ++y)
        {
            const int odd    = (y & 1);
            const int* lutR  = phosFxR[odd];
            const int* lutG  = phosFxG[odd];
            const int* lutB  = phosFxB[odd];
            juce::uint8* dst = bd.getLinePointer (y);
            for (int x = 0; x < w; ++x, dst += stride)
            {
                auto& px = *reinterpret_cast<juce::PixelRGB*> (dst);
                const int r = (int) px.getRed();
                const int g = (int) px.getGreen();
                const int b = (int) px.getBlue();
                const int luma = (r * 54 + g * 183 + b * 19) >> 8;
                px.setARGB (255u,
                    lerpByte (r, lutR[luma]),
                    lerpByte (g, lutG[luma]),
                    lerpByte (b, lutB[luma]));
            }
        }
        return out;
    }

    // 4b) 邻域采样逐行复古管线：1=CRT扫描线, 3=VHS磁带色散
    std::vector<uint8_t> rowR ((size_t) w, 0);
    std::vector<uint8_t> rowG ((size_t) w, 0);
    std::vector<uint8_t> rowB ((size_t) w, 0);
    const int vhsShift = juce::jmax (2, w / 320);

    for (int y = 0; y < h; ++y)
    {
        juce::uint8* line = bd.getLinePointer (y);
        {
            const juce::uint8* src = line;
            for (int x = 0; x < w; ++x, src += stride)
            {
                const auto& p = *reinterpret_cast<const juce::PixelRGB*> (src);
                rowR[(size_t) x] = p.getRed();
                rowG[(size_t) x] = p.getGreen();
                rowB[(size_t) x] = p.getBlue();
            }
        }

        if (filter == 1) // CRT 扫描线
        {
            const int scanMul = ((y & 1) == 1) ? 182 : 256;
            juce::uint8* dst = line;
            for (int x = 0; x < w; ++x, dst += stride)
            {
                const int rShift = (int) rowR[(size_t) juce::jmax (0, x - 1)];
                const int bShift = (int) rowB[(size_t) juce::jmin (w - 1, x + 1)];
                const int fxR = ((((int) rowR[(size_t) x] * 3 + rShift) >> 2) * scanMul) >> 8;
                const int fxG = ((int) rowG[(size_t) x] * scanMul) >> 8;
                const int fxB = ((((int) rowB[(size_t) x] * 3 + bShift) >> 2) * scanMul) >> 8;
                reinterpret_cast<juce::PixelRGB*> (dst)->setARGB (255u,
                    lerpByte ((int) rowR[(size_t) x], fxR),
                    lerpByte ((int) rowG[(size_t) x], fxG),
                    lerpByte ((int) rowB[(size_t) x], fxB));
            }
        }
        else if (filter == 3) // VHS 磁带色散（横向磁迹色度拖尾 + 模拟跟踪细线 + 暖黑磁带底噪抬升）
        {
            const bool trackingLine = ((y % 97) == 0) || ((y % 211) == 1);
            const int  jitterX      = trackingLine ? 2 : 0;
            const int  lineGain     = ((y % 3) == 2) ? 228 : 256;
            juce::uint8* dst = line;
            for (int x = 0; x < w; ++x, dst += stride)
            {
                const int xr = juce::jlimit (0, w - 1, x - vhsShift + jitterX);
                const int xg = juce::jlimit (0, w - 1, x + jitterX);
                const int xb = juce::jlimit (0, w - 1, x + vhsShift + jitterX);
                int fxR = ((((int) rowR[(size_t) xg] + (int) rowR[(size_t) xr]) >> 1) * lineGain) >> 8;
                int fxG = (((int) rowG[(size_t) xg] * lineGain) >> 8);
                int fxB = ((((int) rowB[(size_t) xg] + (int) rowB[(size_t) xb]) >> 1) * lineGain) >> 8;
                // VHS 磁带微暖暗部抬升 + 跟踪亮纹
                fxR = juce::jlimit (0, 255, 10 + ((fxR * 238) >> 8) + (trackingLine ? 18 : 0));
                fxG = juce::jlimit (0, 255,  7 + ((fxG * 232) >> 8) + (trackingLine ? 14 : 0));
                fxB = juce::jlimit (0, 255, 14 + ((fxB * 242) >> 8) + (trackingLine ? 20 : 0));
                reinterpret_cast<juce::PixelRGB*> (dst)->setARGB (255u,
                    lerpByte ((int) rowR[(size_t) x], fxR),
                    lerpByte ((int) rowG[(size_t) x], fxG),
                    lerpByte ((int) rowB[(size_t) x], fxB));
            }
        }
    }

    return out;
}

} // namespace y2k::standalone
