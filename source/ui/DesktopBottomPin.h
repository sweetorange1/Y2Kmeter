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
//          · 附加 WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE 并剥离 WS_EX_APPWINDOW（退出任务栏与 Alt+Tab、不抢焦）；
//          · 动态加载 comctl32.dll 的 SetWindowSubclass/DefSubclassProc/RemoveWindowSubclass
//            拦截 WM_WINDOWPOSCHANGING（强制 hwndInsertAfter = HWND_BOTTOM）与 WM_MOUSEACTIVATE（MA_NOACTIVATE），
//            确保永不上浮盖住普通窗口或全屏游戏；
//          · 退出或析构 / WM_NCDESTROY 时完整移除子类化并精准还原原始扩展样式位，零残留。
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

        const LONG_PTR nextEx = (prevEx | (LONG_PTR) (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))
                              & ~(LONG_PTR) WS_EX_APPWINDOW;
        if (nextEx != prevEx)
            ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);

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
        ::SetWindowPos (attachedHwnd_, HWND_BOTTOM, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
       #elif JUCE_MAC
        if (attached_ && attachedHandle_ != nullptr)
            y2k::maclifecycle::setWindowPinnedToDesktop (attachedHandle_, true);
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
    static constexpr LONG_PTR kManagedExMask = (LONG_PTR) (WS_EX_TOOLWINDOW | WS_EX_APPWINDOW | WS_EX_NOACTIVATE);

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
            // 始终锁定在所有普通窗口与全屏游戏之下、绝不抢占激活焦点
            wp->hwndInsertAfter = HWND_BOTTOM;
            wp->flags &= ~SWP_NOZORDER;
            wp->flags |= SWP_NOACTIVATE;
        }
        else if (msg == WM_MOUSEACTIVATE && self != nullptr && self->attached_)
        {
            return MA_NOACTIVATE;
        }
        else if (msg == WM_NCDESTROY)
        {
            if (self != nullptr && self->attachedHwnd_ == hwnd)
            {
                self->attached_          = false;
                self->attachedHwnd_      = nullptr;
                self->subclassInstalled_ = false;
                self->hasSavedEx_        = false;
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
    LONG_PTR savedExBits_       = 0;
   #else
    void*    attachedHandle_    = nullptr;
   #endif
};

} // namespace y2k::winutil
