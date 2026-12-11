#pragma once

// ==========================================================
// source/ui/DesktopBottomPin.h
//   真壁纸层「桌面底层贴墙」（Pin to Desktop Wallpaper Layer）跨平台守卫与纯 C++ 求解器。
//
//   核心能力（图标 100% 保持在 Y2K Meter 上方可见且可点击，类似 Wallpaper Engine）：
//     1) 纯 C++ 窗口层级互斥状态机（WindowLayerMode / resolveLayerTransition）：
//          · Always on Top <-> Pin to Desktop 严格互斥；
//          · 与透明 / 透明穿底（Ctrl+P）完全正交组合；
//          · 进入 Pin to Desktop 时退出 Stick AppBar 吸附。
//     2) 纯 C++ 可离线单测的壁纸层宿主拓扑求解器（resolveWallpaperHostTarget）：
//          · Win10 / Win11 < 24H2：向 Progman 发送 0x052C 后，定位承载 SHELLDLL_DefView 的
//            同级 WorkerW 背后的背景 WorkerW，将 Y2K Meter 嵌入该 WorkerW 内部（严格在桌面图标之下）；
//          · Win11 24H2+ RaisedDesktop：SHELLDLL_DefView 与壁纸 WorkerW 同为 Progman 直接子窗，
//            将 Y2K Meter SetParent 至 Progman 并把 Z 序置于 SHELLDLL_DefView 正下方；
//          · 异构桌面外壳兜底：任一步骤失败均零崩溃、零黑屏安全回退到 aboveDesktopShell 顶层模式。
//     3) 完整无损还原（detach / 析构 / WM_NCDESTROY）：
//          · SetParent(hwnd, nullptr) 脱离桌面宿主、恢复原 GWL_STYLE / GWL_EXSTYLE 与屏幕坐标、
//            恢复任务栏标签（ITaskbarList::AddTab）、重绘旧壁纸父窗（RedrawWindow），零幽灵残影。
//     4) macOS 实现：
//          · 转发至 y2k::maclifecycle::setWindowPinnedToDesktop（kCGDesktopWindowLevel + 1）。
// ==========================================================

#include "source/standalone/MacAppLifecycle.h"

#include <cstdint>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <objbase.h>
 #include <shobjidl.h>
#endif

namespace y2k::winutil
{

enum class WindowLayerMode : int
{
    normal       = 0,
    alwaysOnTop  = 1,
    pinToDesktop = 2
};

struct WindowLayerTransition
{
    WindowLayerMode mode          = WindowLayerMode::normal;
    bool            alwaysOnTop   = false;
    bool            pinToDesktop  = false;
    bool            exitStickMode = false;
};

inline WindowLayerTransition resolveLayerTransition (WindowLayerMode current,
                                                     WindowLayerMode requested,
                                                     bool toggleOffIfSame = false) noexcept
{
    WindowLayerMode target = requested;
    if (toggleOffIfSame && current == requested)
        target = WindowLayerMode::normal;

    WindowLayerTransition out;
    out.mode          = target;
    out.alwaysOnTop   = (target == WindowLayerMode::alwaysOnTop);
    out.pinToDesktop  = (target == WindowLayerMode::pinToDesktop);
    out.exitStickMode = (target == WindowLayerMode::pinToDesktop);
    return out;
}

enum class BottomPinZOrderPolicy : int
{
    passthrough       = 0,
    aboveDesktopShell = 1,
    hwndBottom        = 2
};

inline BottomPinZOrderPolicy computeBottomPinZOrderPolicy (bool hasDesktopShell,
                                                           bool isApplyingSelfZOrder,
                                                           bool hasNoZOrderFlag) noexcept
{
    if (isApplyingSelfZOrder || hasNoZOrderFlag)
        return BottomPinZOrderPolicy::passthrough;
    return hasDesktopShell
               ? BottomPinZOrderPolicy::aboveDesktopShell
               : BottomPinZOrderPolicy::hwndBottom;
}

// ---- 纯 C++ 可单测壁纸宿主拓扑求解器（零 Win32 类型泄漏至跨平台接口）----
enum class WallpaperHostStrategy : int
{
    fallbackAboveDesktopShell = 0, // 异构桌面外壳 / 探测失败：安全回退至顶层外壳之上
    win10SiblingWorkerW       = 1, // Win10 / Win11 < 24H2：嵌入 SHELLDLL_DefView 背后的同级 WorkerW
    win11RaisedDesktop        = 2  // Win11 24H2+ RaisedDesktop：嵌入 Progman 且 Z 序置于 SHELLDLL_DefView 正下方
};

struct WallpaperShellProbe
{
    uintptr_t progmanHwnd                 = 0;
    uintptr_t defViewHwnd                 = 0;
    uintptr_t defViewParentHwnd           = 0; // Progman（Win11 24H2+）或某个顶层 WorkerW（Win10）
    uintptr_t siblingWorkerWBehindDefView = 0; // Win10: FindWindowEx(nullptr, defViewParent, "WorkerW", nullptr)
    uintptr_t childWorkerWUnderProgman    = 0; // Win11 24H2+: FindWindowEx(progman, nullptr, "WorkerW", nullptr)
    bool      isWin11RaisedDesktop        = false;
};

struct WallpaperHostTarget
{
    WallpaperHostStrategy strategy        = WallpaperHostStrategy::fallbackAboveDesktopShell;
    uintptr_t             parentHwnd      = 0;
    uintptr_t             insertAfterHwnd = 0; // 0 = HWND_TOP inside parent; non-zero = directly behind this sibling
};

inline WallpaperHostTarget resolveWallpaperHostTarget (const WallpaperShellProbe& probe) noexcept
{
    WallpaperHostTarget out;

    // 1) Win11 24H2+ RaisedDesktop：SHELLDLL_DefView 与壁纸 WorkerW 同挂在 Progman 下，
    //    把本窗挂到 Progman 下并插在 SHELLDLL_DefView 正下方（桌面图标 100% 压在本窗之上且可点！）
    if (probe.progmanHwnd != 0
        && probe.defViewHwnd != 0
        && probe.defViewParentHwnd == probe.progmanHwnd
        && (probe.isWin11RaisedDesktop || probe.childWorkerWUnderProgman != 0))
    {
        out.strategy        = WallpaperHostStrategy::win11RaisedDesktop;
        out.parentHwnd      = probe.progmanHwnd;
        out.insertAfterHwnd = probe.defViewHwnd;
        return out;
    }

    // 2) Win10 / Win11 < 24H2：发送 0x052C 后生成的同级背景 WorkerW（位于承载 SHELLDLL_DefView 的顶层窗之后）
    if (probe.siblingWorkerWBehindDefView != 0
        && probe.siblingWorkerWBehindDefView != probe.defViewParentHwnd)
    {
        out.strategy        = WallpaperHostStrategy::win10SiblingWorkerW;
        out.parentHwnd      = probe.siblingWorkerWBehindDefView;
        out.insertAfterHwnd = 0; // HWND_TOP inside the background WorkerW (still strictly behind SHELLDLL_DefView)
        return out;
    }

    // 3) 兼容旧式 Progman 直接承载 SHELLDLL_DefView 但无子 WorkerW 且无同级 WorkerW 的环境：
    //    直接以 Progman 为父窗并置 Z 序在 SHELLDLL_DefView 之后
    if (probe.progmanHwnd != 0
        && probe.defViewHwnd != 0
        && probe.defViewParentHwnd == probe.progmanHwnd)
    {
        out.strategy        = WallpaperHostStrategy::win11RaisedDesktop;
        out.parentHwnd      = probe.progmanHwnd;
        out.insertAfterHwnd = probe.defViewHwnd;
        return out;
    }

    // 4) 任意第三方外壳或缺失句柄：零崩溃安全回退到原有 aboveDesktopShell 顶层模式
    out.strategy        = WallpaperHostStrategy::fallbackAboveDesktopShell;
    out.parentHwnd      = 0;
    out.insertAfterHwnd = 0;
    return out;
}

// 无抢焦显示窗口辅助（供 --autostart 静默桌面启动与贴墙托盘恢复使用）
inline void showWindowNoActivate (void* nativeWindowHandle) noexcept
{
   #if JUCE_WINDOWS
    if (nativeWindowHandle == nullptr)
        return;
    HWND hwnd = reinterpret_cast<HWND> (nativeWindowHandle);
    if (::IsWindow (hwnd))
        ::ShowWindow (hwnd, SW_SHOWNOACTIVATE);
   #else
    juce::ignoreUnused (nativeWindowHandle);
   #endif
}

class DesktopBottomPinGuard final
{
public:
    DesktopBottomPinGuard() = default;
    ~DesktopBottomPinGuard() { detach(); }

    DesktopBottomPinGuard (const DesktopBottomPinGuard&)            = delete;
    DesktopBottomPinGuard& operator= (const DesktopBottomPinGuard&) = delete;

    bool isAttached() const noexcept { return attached_; }
    bool isEmbeddedInWallpaperLayer() const noexcept
    {
       #if JUCE_WINDOWS
        return attached_ && embeddedInWallpaper_;
       #else
        return false;
       #endif
    }

    void attach (void* nativeWindowHandle) noexcept
    {
        if (nativeWindowHandle == nullptr)
            return;

       #if JUCE_WINDOWS
        HWND hwnd = reinterpret_cast<HWND> (nativeWindowHandle);
        if (! ::IsWindow (hwnd))
            return;

        if (attached_ && attachedHwnd_ == hwnd)
        {
            enforceBottomNow();
            return;
        }

        detach();

        // 保存完整原始窗口样式与屏幕矩形，退出贴墙时 1:1 无损还原
        savedStyle_  = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        savedExBits_ = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE) & kManagedExMask;
        hasSavedEx_  = true;
        hasSavedRect_ = (::GetWindowRect (hwnd, &savedScreenRect_) != FALSE);

        const LONG_PTR prevEx = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        const LONG_PTR nextEx = (prevEx | (LONG_PTR) WS_EX_TOOLWINDOW)
                              & ~(LONG_PTR) WS_EX_APPWINDOW;
        if (nextEx != prevEx)
            ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);

        // 实时从 Explorer 任务栏移除按钮（零闪烁、不重建 HWND/GL 上下文）
        updateWindowsTaskbarTab (hwnd, false);

        // 优先尝试真壁纸层嵌入（图标保持在 Y2K Meter 上方可见可点击）
        const auto target = resolveWallpaperHostTarget (probeWindowsWallpaperShell());
        bool embeddedOk = false;
        if (target.strategy != WallpaperHostStrategy::fallbackAboveDesktopShell
            && target.parentHwnd != 0)
        {
            HWND hostParent = reinterpret_cast<HWND> (target.parentHwnd);
            HWND insertAfter = (target.insertAfterHwnd != 0)
                                   ? reinterpret_cast<HWND> (target.insertAfterHwnd)
                                   : HWND_TOP;
            if (::IsWindow (hostParent))
            {
                RECT localRc = savedScreenRect_;
                if (! hasSavedRect_)
                    ::GetWindowRect (hwnd, &localRc);
                ::MapWindowPoints (nullptr, hostParent, reinterpret_cast<LPPOINT> (&localRc), 2);

                const LONG_PTR childStyle = (savedStyle_ & ~(LONG_PTR) WS_POPUP)
                                          | (LONG_PTR) (WS_CHILD | WS_CLIPSIBLINGS);
                ::SetWindowLongPtrW (hwnd, GWL_STYLE, childStyle);

                ::SetLastError (0);
                HWND prevParent = ::SetParent (hwnd, hostParent);
                if (prevParent != nullptr || ::GetLastError() == 0)
                {
                    if (::GetParent (hwnd) == hostParent)
                    {
                        const int w = localRc.right  - localRc.left;
                        const int h = localRc.bottom - localRc.top;
                        ::SetWindowPos (hwnd, insertAfter,
                                        localRc.left, localRc.top, w, h,
                                        SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
                        embeddedOk             = true;
                        embeddedInWallpaper_   = true;
                        wallpaperParentHwnd_   = hostParent;
                        wallpaperInsertAfter_  = insertAfter;
                    }
                }

                if (! embeddedOk)
                {
                    // SetParent 未成功：立刻无损回滚 style，安全降级到原有 aboveDesktopShell 模式
                    ::SetParent (hwnd, nullptr);
                    ::SetWindowLongPtrW (hwnd, GWL_STYLE, savedStyle_);
                }
            }
        }

        const auto& fns = subclassFns();
        if (fns.setSubclass != nullptr)
        {
            if (fns.setSubclass (hwnd, &DesktopBottomPinGuard::subclassProc,
                                 kSubclassId, reinterpret_cast<DWORD_PTR> (this)) != FALSE)
            {
                subclassInstalled_ = true;
            }
        }

        attachedHwnd_ = hwnd;
        attached_     = true;
        if (! embeddedInWallpaper_)
            enforceBottomNow();
       #elif JUCE_MAC
        if (attached_ && attachedHandle_ != nullptr && attachedHandle_ != nativeWindowHandle)
            detach();
        y2k::maclifecycle::setWindowPinnedToDesktop (nativeWindowHandle, true);
        attachedHandle_ = nativeWindowHandle;
        attached_       = true;
       #else
        attachedHandle_ = nativeWindowHandle;
        attached_       = true;
       #endif
    }

    void enforceBottomNow() noexcept
    {
       #if JUCE_WINDOWS
        if (! attached_ || attachedHwnd_ == nullptr || ! ::IsWindow (attachedHwnd_))
            return;
        if (applyingZOrder_)
            return;
        applyingZOrder_ = true;
        if (embeddedInWallpaper_)
        {
            // Win11 24H2+ RaisedDesktop：始终维持 Z 序在 SHELLDLL_DefView 正下方
            HWND after = (wallpaperInsertAfter_ != nullptr && ::IsWindow (wallpaperInsertAfter_))
                             ? wallpaperInsertAfter_
                             : HWND_TOP;
            ::SetWindowPos (attachedHwnd_, after, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        else
        {
            const HWND insertAfter = resolveDesktopPinInsertAfter (attachedHwnd_);
            ::SetWindowPos (attachedHwnd_, insertAfter, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
        applyingZOrder_ = false;
       #elif JUCE_MAC
        if (attached_ && attachedHandle_ != nullptr)
            y2k::maclifecycle::setWindowPinnedToDesktop (attachedHandle_, true);
       #endif
    }

    // Win+D 显示桌面 / 桌面重建抗隐藏校验（由 1Hz 定时器轻量调用）
    void ensureAboveDesktopShellIfOccluded() noexcept
    {
       #if JUCE_WINDOWS
        if (! attached_ || attachedHwnd_ == nullptr || ! ::IsWindow (attachedHwnd_))
            return;

        if (embeddedInWallpaper_)
        {
            // 若壁纸父窗仍健康且处于 Win11 24H2 RaisedDesktop 模式，确认仍在 SHELLDLL_DefView 之下即可
            if (wallpaperParentHwnd_ != nullptr && ::IsWindow (wallpaperParentHwnd_))
            {
                if (wallpaperInsertAfter_ != nullptr && ::IsWindow (wallpaperInsertAfter_)
                    && isWindowAbove (attachedHwnd_, wallpaperInsertAfter_))
                {
                    enforceBottomNow();
                }
            }
            return;
        }

        HWND desktopShell = findDesktopShellWindow();
        if (desktopShell != nullptr && ::IsWindow (desktopShell) && isWindowAbove (desktopShell, attachedHwnd_))
            enforceBottomNow();
       #endif
    }

    void detach() noexcept
    {
       #if JUCE_WINDOWS
        if (! attached_ && attachedHwnd_ == nullptr)
            return;

        HWND     hwnd          = attachedHwnd_;
        HWND     prevParent    = wallpaperParentHwnd_;
        const bool wasSub      = subclassInstalled_;
        const bool wasEmbedded = embeddedInWallpaper_;
        const bool restoreEx   = hasSavedEx_;
        const bool restoreRect = hasSavedRect_;
        const LONG_PTR style0  = savedStyle_;
        const LONG_PTR ex0     = savedExBits_;
        const RECT     rc0     = savedScreenRect_;

        attached_             = false;
        attachedHwnd_         = nullptr;
        subclassInstalled_    = false;
        embeddedInWallpaper_  = false;
        wallpaperParentHwnd_  = nullptr;
        wallpaperInsertAfter_ = nullptr;
        hasSavedEx_           = false;
        hasSavedRect_         = false;
        savedStyle_           = 0;
        savedExBits_          = 0;

        if (hwnd != nullptr && ::IsWindow (hwnd))
        {
            // 记录脱离壁纸层前的当前屏幕坐标（用户可能在贴墙前/期间移动过位置）
            RECT curScreenRc {};
            const bool haveCurScreen = (::GetWindowRect (hwnd, &curScreenRc) != FALSE);

            if (wasSub)
            {
                const auto& fns = subclassFns();
                if (fns.removeSubclass != nullptr)
                    fns.removeSubclass (hwnd, &DesktopBottomPinGuard::subclassProc, kSubclassId);
            }

            if (wasEmbedded)
            {
                ::SetParent (hwnd, nullptr);
                ::SetWindowLongPtrW (hwnd, GWL_STYLE, style0);
            }

            if (restoreEx)
            {
                const LONG_PTR curEx  = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
                const LONG_PTR nextEx = (curEx & ~kManagedExMask) | (ex0 & kManagedExMask);
                if (nextEx != curEx)
                    ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);
            }

            // 实时恢复 Explorer 任务栏图标
            updateWindowsTaskbarTab (hwnd, true);

            const RECT& dstRc = haveCurScreen ? curScreenRc : rc0;
            if (wasEmbedded && (haveCurScreen || restoreRect))
            {
                ::SetWindowPos (hwnd, HWND_NOTOPMOST,
                                dstRc.left, dstRc.top,
                                dstRc.right - dstRc.left, dstRc.bottom - dstRc.top,
                                SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            }
            else
            {
                ::SetWindowPos (hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }

            // 刷新旧桌面外壳重绘壁纸背景，彻底杜绝残留鬼影
            if (wasEmbedded && prevParent != nullptr && ::IsWindow (prevParent))
            {
                ::RedrawWindow (prevParent, nullptr, nullptr,
                                RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            }
        }
       #elif JUCE_MAC
        if (attached_ && attachedHandle_ != nullptr)
            y2k::maclifecycle::setWindowPinnedToDesktop (attachedHandle_, false);
        attached_       = false;
        attachedHandle_ = nullptr;
       #else
        attached_       = false;
        attachedHandle_ = nullptr;
       #endif
    }

private:
    bool attached_ = false;

   #if JUCE_WINDOWS
    static constexpr UINT_PTR kSubclassId    = 0x59324B50u; // "Y2KP"
    static constexpr LONG_PTR kManagedExMask = (LONG_PTR) (WS_EX_TOOLWINDOW | WS_EX_APPWINDOW);

    static WallpaperShellProbe probeWindowsWallpaperShell() noexcept
    {
        WallpaperShellProbe p;
        HWND progman = ::FindWindowW (L"Progman", nullptr);
        p.progmanHwnd = reinterpret_cast<uintptr_t> (progman);
        if (progman == nullptr)
            return p;

        // 向 Progman 发送 0x052C 唤醒 Win10/Win11 标准壁纸 WorkerW 分层（1000ms 超时防卡死）
        DWORD_PTR msgRes = 0;
        ::SendMessageTimeoutW (progman, 0x052Cu, 0xDu, 0x1u, SMTO_NORMAL, 1000, &msgRes);

        // 先检查 Win11 24H2+ RaisedDesktop 拓扑：SHELLDLL_DefView 与 WorkerW 直接挂在 Progman 下
        HWND defViewInProgman = ::FindWindowExW (progman, nullptr, L"SHELLDLL_DefView", nullptr);
        HWND workerUnderProgman = ::FindWindowExW (progman, nullptr, L"WorkerW", nullptr);
        if (defViewInProgman != nullptr)
        {
            p.defViewHwnd              = reinterpret_cast<uintptr_t> (defViewInProgman);
            p.defViewParentHwnd        = reinterpret_cast<uintptr_t> (progman);
            p.childWorkerWUnderProgman = reinterpret_cast<uintptr_t> (workerUnderProgman);
            if (workerUnderProgman != nullptr)
            {
                p.isWin11RaisedDesktop = true;
                return p;
            }
        }

        // 再扫描顶层窗口，寻找承载 SHELLDLL_DefView 的顶层 WorkerW 及其背后的空背景 WorkerW（Win10 / Win11 < 24H2）
        struct EnumCtx
        {
            HWND defView       = nullptr;
            HWND defViewParent = nullptr;
            HWND bgWorkerW     = nullptr;
        } ctx;

        ::EnumWindows ([] (HWND top, LPARAM lp) -> BOOL
        {
            auto* c = reinterpret_cast<EnumCtx*> (lp);
            if (HWND dv = ::FindWindowExW (top, nullptr, L"SHELLDLL_DefView", nullptr))
            {
                c->defView       = dv;
                c->defViewParent = top;
                c->bgWorkerW     = ::FindWindowExW (nullptr, top, L"WorkerW", nullptr);
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM> (&ctx));

        if (ctx.defView != nullptr)
        {
            p.defViewHwnd                 = reinterpret_cast<uintptr_t> (ctx.defView);
            p.defViewParentHwnd           = reinterpret_cast<uintptr_t> (ctx.defViewParent);
            p.siblingWorkerWBehindDefView = reinterpret_cast<uintptr_t> (ctx.bgWorkerW);
        }
        return p;
    }

    static void updateWindowsTaskbarTab (HWND hwnd, bool showInTaskbar) noexcept
    {
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return;

        const HRESULT hrInit = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
        const bool shouldUninit = (hrInit == S_OK || hrInit == S_FALSE);

        ITaskbarList* taskbar = nullptr;
        const HRESULT hrCreate = ::CoCreateInstance (CLSID_TaskbarList,
                                                     nullptr,
                                                     CLSCTX_INPROC_SERVER,
                                                     IID_ITaskbarList,
                                                     reinterpret_cast<void**> (&taskbar));
        if (SUCCEEDED (hrCreate) && taskbar != nullptr)
        {
            if (SUCCEEDED (taskbar->HrInit()))
            {
                if (showInTaskbar)
                    taskbar->AddTab (hwnd);
                else
                    taskbar->DeleteTab (hwnd);
            }
            taskbar->Release();
        }

        if (shouldUninit)
            ::CoUninitialize();
    }

    static HWND findDesktopShellWindow() noexcept
    {
        HWND progman = ::FindWindowW (L"Progman", nullptr);
        if (progman != nullptr && ::FindWindowExW (progman, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr)
            return progman;

        HWND found = nullptr;
        ::EnumWindows ([] (HWND top, LPARAM lp) -> BOOL
        {
            if (::FindWindowExW (top, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr)
            {
                *reinterpret_cast<HWND*> (lp) = top;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM> (&found));

        return (found != nullptr) ? found : progman;
    }

    static HWND resolveDesktopPinInsertAfter (HWND ownHwnd) noexcept
    {
        HWND desktopShell = findDesktopShellWindow();
        if (desktopShell == nullptr || ! ::IsWindow (desktopShell))
            return HWND_BOTTOM;

        HWND prev = ::GetWindow (desktopShell, GW_HWNDPREV);
        while (prev != nullptr)
        {
            if (prev != ownHwnd && ::IsWindowVisible (prev)
                && ((::GetWindowLongPtrW (prev, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0))
            {
                return prev;
            }
            prev = ::GetWindow (prev, GW_HWNDPREV);
        }

        return HWND_NOTOPMOST;
    }

    static bool isWindowAbove (HWND a, HWND b) noexcept
    {
        if (a == nullptr || b == nullptr || a == b)
            return false;
        HWND cur = ::GetWindow (b, GW_HWNDPREV);
        for (int steps = 0; cur != nullptr && steps < 4096; ++steps)
        {
            if (cur == a)
                return true;
            cur = ::GetWindow (cur, GW_HWNDPREV);
        }
        return false;
    }

    using SubclassProcT      = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using FnSetWindowSub     = BOOL    (WINAPI*)   (HWND, SubclassProcT, UINT_PTR, DWORD_PTR);
    using FnDefSubclassProc  = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);
    using FnRemoveWindowSub  = BOOL    (WINAPI*)   (HWND, SubclassProcT, UINT_PTR);

    struct SubclassFns
    {
        FnSetWindowSub    setSubclass    = nullptr;
        FnDefSubclassProc defProc        = nullptr;
        FnRemoveWindowSub removeSubclass = nullptr;
    };

    static const SubclassFns& subclassFns() noexcept
    {
        static const SubclassFns fns = []() -> SubclassFns
        {
            SubclassFns out;
            HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                out.setSubclass    = reinterpret_cast<FnSetWindowSub>    (::GetProcAddress (mod, "SetWindowSubclass"));
                out.defProc        = reinterpret_cast<FnDefSubclassProc> (::GetProcAddress (mod, "DefSubclassProc"));
                out.removeSubclass = reinterpret_cast<FnRemoveWindowSub> (::GetProcAddress (mod, "RemoveWindowSubclass"));
            }
            return out;
        }();
        return fns;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd,
                                          UINT msg,
                                          WPARAM wParam,
                                          LPARAM lParam,
                                          UINT_PTR subclassId,
                                          DWORD_PTR refData)
    {
        auto* self = reinterpret_cast<DesktopBottomPinGuard*> (refData);

        if (msg == WM_WINDOWPOSCHANGING && lParam != 0 && self != nullptr && self->attached_)
        {
            auto* wp = reinterpret_cast<WINDOWPOS*> (lParam);
            if (self->embeddedInWallpaper_)
            {
                // 真壁纸层子窗：严禁被拖到 SHELLDLL_DefView 图标之上
                if (! self->applyingZOrder_ && (wp->flags & SWP_NOZORDER) == 0
                    && self->wallpaperInsertAfter_ != nullptr
                    && ::IsWindow (self->wallpaperInsertAfter_))
                {
                    wp->hwndInsertAfter = self->wallpaperInsertAfter_;
                }
            }
            else
            {
                const HWND desktopShell = findDesktopShellWindow();
                const auto policy = computeBottomPinZOrderPolicy (
                    desktopShell != nullptr && ::IsWindow (desktopShell),
                    self->applyingZOrder_,
                    (wp->flags & SWP_NOZORDER) != 0);

                if (policy == BottomPinZOrderPolicy::aboveDesktopShell)
                {
                    wp->hwndInsertAfter = resolveDesktopPinInsertAfter (hwnd);
                    wp->flags &= ~SWP_NOZORDER;
                }
                else if (policy == BottomPinZOrderPolicy::hwndBottom)
                {
                    wp->hwndInsertAfter = HWND_BOTTOM;
                    wp->flags &= ~SWP_NOZORDER;
                }
            }
        }
        else if (msg == WM_NCDESTROY)
        {
            if (self != nullptr && self->attachedHwnd_ == hwnd)
            {
                self->attached_             = false;
                self->attachedHwnd_         = nullptr;
                self->subclassInstalled_    = false;
                self->embeddedInWallpaper_  = false;
                self->wallpaperParentHwnd_  = nullptr;
                self->wallpaperInsertAfter_ = nullptr;
                self->hasSavedEx_           = false;
                self->hasSavedRect_         = false;
                self->applyingZOrder_       = false;
            }
            const auto& fns = subclassFns();
            if (fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &DesktopBottomPinGuard::subclassProc, subclassId);
        }

        const auto& fns = subclassFns();
        if (fns.defProc != nullptr)
            return fns.defProc (hwnd, msg, wParam, lParam);
        return ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    HWND     attachedHwnd_         = nullptr;
    HWND     wallpaperParentHwnd_  = nullptr;
    HWND     wallpaperInsertAfter_ = nullptr;
    bool     subclassInstalled_    = false;
    bool     embeddedInWallpaper_  = false;
    bool     hasSavedEx_           = false;
    bool     hasSavedRect_         = false;
    bool     applyingZOrder_       = false;
    LONG_PTR savedStyle_           = 0;
    LONG_PTR savedExBits_          = 0;
    RECT     savedScreenRect_      {};
   #else
    void*    attachedHandle_       = nullptr;
   #endif
};

} // namespace y2k::winutil
