#pragma once

// ==========================================================
// source/ui/DesktopBottomPin.h
//   桌面底层贴墙模式（Pin to Desktop / Desktop Layer）跨平台守卫与互斥状态机（P02）。
//
//   设计原则（避开 Win11 24H2+ 易碎的 WorkerW 注入，0 黑屏、0 闪退、与 TranslucentTB 兼容）：
//     1) 纯 C++ 窗口层级互斥状态机（WindowLayerMode / resolveLayerTransition）：
//          · Always on Top <-> Pin to Desktop 严格互斥；
//          · 与透明 / 透明穿底（Ctrl+P）完全正交组合；
//          · 进入 Pin to Desktop 时退出 Stick AppBar 吸附。
//     2) Windows 实现（DesktopBottomPinGuard）：
//          · 附加 WS_EX_TOOLWINDOW 并剥离 WS_EX_APPWINDOW（退出 Alt+Tab）+ COM ITaskbarList::DeleteTab
//            （零闪烁、零 GL 重建，实时移除任务栏图标；退出时 AddTab 瞬时恢复）；
//          · 不强加永久 WS_EX_NOACTIVATE / MA_NOACTIVATE，保留正常点击、Ctrl+Z/Ctrl+P 快捷键、
//            文本框输入与 PopupMenu 正常交互；
//          · 动态加载 comctl32.dll 的 SetWindowSubclass 拦截 WM_WINDOWPOSCHANGING，将窗口精准插在
//            SHELLDLL_DefView 桌面外壳（Progman/WorkerW）正上方且严格低于所有普通窗口与浮窗 ——
//            既永不盖住普通窗口或游戏、与 AlwaysAboveMainGuard 零冲突，又能在 Win+D 显示桌面时保持可见；
//          · 退出或析构 / WM_NCDESTROY 时完整移除子类化、精准还原样式位并恢复任务栏按钮，零残留。
//     3) macOS 实现：
//          · 转发至 y2k::maclifecycle::setWindowPinnedToDesktop（kCGDesktopWindowLevel + 1
//            + NSWindowCollectionBehaviorCanJoinAllSpaces | Stationary）。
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
    passthrough       = 0, // 正在执行自身 Z 序调整或无 Z 序变动 -> 不打扰
    aboveDesktopShell = 1, // 插在桌面外壳（Progman/WorkerW）正上方、全部普通窗与浮窗之下（抗 Win+D）
    hwndBottom        = 2  // 找不到桌面外壳时的兜底：HWND_BOTTOM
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

        const auto& fns = subclassFns();
        const LONG_PTR prevEx = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        savedExBits_ = prevEx & kManagedExMask;
        hasSavedEx_  = true;

        const LONG_PTR nextEx = (prevEx | (LONG_PTR) WS_EX_TOOLWINDOW)
                              & ~(LONG_PTR) WS_EX_APPWINDOW;
        if (nextEx != prevEx)
            ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);

        // 实时从 Explorer 任务栏移除按钮（零闪烁、不重建 HWND/GL 上下文）
        updateWindowsTaskbarTab (hwnd, false);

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
        const HWND insertAfter = resolveDesktopPinInsertAfter (attachedHwnd_);
        ::SetWindowPos (attachedHwnd_, insertAfter, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        applyingZOrder_ = false;
       #elif JUCE_MAC
        if (attached_ && attachedHandle_ != nullptr)
            y2k::maclifecycle::setWindowPinnedToDesktop (attachedHandle_, true);
       #endif
    }

    // Win+D 显示桌面抗隐藏校验（由 1Hz 定时器轻量调用）：仅当桌面外壳被系统抬到本窗上方时才重排
    void ensureAboveDesktopShellIfOccluded() noexcept
    {
       #if JUCE_WINDOWS
        if (! attached_ || attachedHwnd_ == nullptr || ! ::IsWindow (attachedHwnd_))
            return;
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

        HWND hwnd = attachedHwnd_;
        const bool wasSubclassed = subclassInstalled_;
        const bool restoreEx     = hasSavedEx_;
        const LONG_PTR savedBits = savedExBits_;

        attached_          = false;
        attachedHwnd_      = nullptr;
        subclassInstalled_ = false;
        hasSavedEx_        = false;
        savedExBits_       = 0;

        if (hwnd != nullptr && ::IsWindow (hwnd))
        {
            if (wasSubclassed)
            {
                const auto& fns = subclassFns();
                if (fns.removeSubclass != nullptr)
                    fns.removeSubclass (hwnd, &DesktopBottomPinGuard::subclassProc, kSubclassId);
            }

            if (restoreEx)
            {
                const LONG_PTR curEx  = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
                const LONG_PTR nextEx = (curEx & ~kManagedExMask) | (savedBits & kManagedExMask);
                if (nextEx != curEx)
                    ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);
            }

            // 实时恢复 Explorer 任务栏图标
            updateWindowsTaskbarTab (hwnd, true);

            ::SetWindowPos (hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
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

    // 查找承载桌面图标与壁纸（SHELLDLL_DefView）的顶层外壳窗口（Progman 或 WorkerW），
    // 不做易碎的 SetParent WorkerW 注入，仅将其作为 Z 序参照点以兼容 Win+D 显示桌面。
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

        // 跳过自身、隐藏窗口与 TOPMOST 窗口，精准停在最底层可见普通窗口之下、桌面外壳之上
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

        // 桌面上方无其他可见普通窗口（如纯桌面或 Win+D）：停在非置顶层顶（桌面外壳之上、全部 TOPMOST 浮窗/菜单之下）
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
        else if (msg == WM_NCDESTROY)
        {
            if (self != nullptr && self->attachedHwnd_ == hwnd)
            {
                self->attached_          = false;
                self->attachedHwnd_      = nullptr;
                self->subclassInstalled_ = false;
                self->hasSavedEx_        = false;
                self->applyingZOrder_    = false;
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

    HWND     attachedHwnd_      = nullptr;
    bool     subclassInstalled_ = false;
    bool     hasSavedEx_        = false;
    bool     applyingZOrder_    = false;
    LONG_PTR savedExBits_       = 0;
   #else
    void*    attachedHandle_    = nullptr;
   #endif
};

} // namespace y2k::winutil
