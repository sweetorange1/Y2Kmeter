#pragma once

// ==========================================================
// source/ui/DesktopBottomPin.h
//   真壁纸层「桌面底层贴墙」（Pin to Desktop Wallpaper Layer）跨平台守卫与纯 C++ 求解器。
//
//   核心能力（Round 2 生产级韧性加固）：
//     1) 纯 C++ 窗口层级互斥状态机（WindowLayerMode / resolveLayerTransition）：
//          · Always on Top <-> Pin to Desktop 严格互斥；
//          · 与透明 / 透明穿底（Ctrl+P）正交组合：DWM/DirectComposition 逐像素透明仅对
//            顶层 HWND 生效，透明/穿底态下自动优雅回退至 aboveDesktopShell 顶层模式，
//            彻底杜绝 WS_CHILD 在壁纸上变全黑！
//     2) 纯 C++ 可离线单测的壁纸层宿主拓扑求解器（resolveWallpaperHostTarget）：
//          · Win10 / Win11 < 24H2：嵌入承载 SHELLDLL_DefView 的同级 WorkerW 背后的背景 WorkerW；
//          · Win11 24H2+ RaisedDesktop：嵌入 Progman 并把 Z 序置于 SHELLDLL_DefView 正下方；
//          · 异构桌面外壳 / 透明背景：安全回退至 aboveDesktopShell 顶层模式。
//     3) 幂等 Reassert + 拓扑缓存：
//          · 缓存 Shell 探测结果（仅在 TaskbarCreated / WM_DISPLAYCHANGE / 父窗失效时重探）；
//          · 若父窗健在且目标未变，reassert 仅修正 Z 序，0 次多余 SetParent、0 次 1s 0x052C 阻塞、
//            0 次全桌面 RedrawWindow 闪烁。
//     4) 多屏负坐标平移（translateScreenToParentClient / WM_WINDOWPOSCHANGING）：
//          · 副屏位于主屏左侧时虚拟屏幕坐标为负值；嵌入 WS_CHILD 后自动把 JUCE 顶层屏幕坐标
//            精准转换为父窗客户区坐标，杜绝 +1920px 偏移。
//     5) Explorer 重启自愈（非预期 WM_NCDESTROY + TaskbarCreated）：
//          · Explorer 崩溃/重启销毁子 HWND 时，立刻回调宿主 callAsync 重建顶层 peer 并安全降级
//            aboveDesktopShell 保持窗口可见存活；待 TaskbarCreated 抵达后自动重新贴回壁纸层。
//     6) macOS 实现：转发至 y2k::maclifecycle::setWindowPinnedToDesktop（kCGDesktopWindowLevel + 1）。
// ==========================================================

#include "source/standalone/MacAppLifecycle.h"

#include <cstdint>
#include <functional>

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

// ---- 纯 C++ 多屏负坐标平移辅助（屏幕坐标 -> 父窗客户区坐标）----
struct ChildClientPoint
{
    int x = 0;
    int y = 0;
};

inline constexpr ChildClientPoint translateScreenToParentClient (int screenX,
                                                                 int screenY,
                                                                 int parentClientOriginScreenX,
                                                                 int parentClientOriginScreenY) noexcept
{
    return { screenX - parentClientOriginScreenX, screenY - parentClientOriginScreenY };
}

// ---- 纯 C++ 可单测壁纸宿主拓扑求解器（零 Win32 类型泄漏至跨平台接口）----
enum class WallpaperHostStrategy : int
{
    fallbackAboveDesktopShell = 0, // 异构桌面外壳 / 透明背景 / 探测失败：安全回退至顶层外壳之上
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
    bool      transparentBackdrop         = false; // DWM/DirectComposition 透明仅支持顶层 HWND -> 自动回退 aboveDesktopShell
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

    // 0) 透明 / 透明穿底模式下，Windows DWM / DirectComposition 逐像素透明仅对顶层窗口生效；
    //    若强行 SetParent 变为 WS_CHILD 会导致透明区黑底，因此自动安全回退至顶层 aboveDesktopShell。
    if (probe.transparentBackdrop)
    {
        out.strategy        = WallpaperHostStrategy::fallbackAboveDesktopShell;
        out.parentHwnd      = 0;
        out.insertAfterHwnd = 0;
        return out;
    }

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

    // 4) 异构桌面外壳兜底（如定制 Shell 无标准 DefView）：零崩溃安全回退至顶层 aboveDesktopShell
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
    using ShellProbeFn = std::function<WallpaperShellProbe()>;

    DesktopBottomPinGuard() = default;
    ~DesktopBottomPinGuard() { detach(); }

    DesktopBottomPinGuard (const DesktopBottomPinGuard&)            = delete;
    DesktopBottomPinGuard& operator= (const DesktopBottomPinGuard&) = delete;

    // Explorer 崩溃/重启导致 WS_CHILD 被系统销毁时触发的自愈回调（宿主负责重建顶层 peer）
    std::function<void()> onUnexpectedWallpaperDestroy;
    // Explorer 重启就绪广播 TaskbarCreated 时触发的重新贴墙回调
    std::function<void()> onTaskbarCreated;
    // 从壁纸层 WS_CHILD 退出恢复顶层 HWND（修改 GWL_STYLE / GWL_EXSTYLE）后触发的回调，
    // 供宿主立刻在顶层 HWND 上重推 DWM 透明 / 穿底状态（消除 Normal->Transparent 黑底）
    std::function<void (void*)> onUnembeddedToTopLevel;

    bool isAttached() const noexcept { return attached_; }
    bool isEmbeddedInWallpaperLayer() const noexcept
    {
       #if JUCE_WINDOWS
        return attached_ && embeddedInWallpaper_;
       #else
        return false;
       #endif
    }

    void invalidateShellProbeCache() noexcept
    {
       #if JUCE_WINDOWS
        probeCacheValid_ = false;
       #endif
    }

    // 仅供离线单测注入进程内假父窗与假 DefView，绝不触碰真实 Explorer！
    void setCustomShellProbeForTest (ShellProbeFn fn)
    {
       #if JUCE_WINDOWS
        customProbeFn_   = std::move (fn);
        probeCacheValid_ = false;
       #else
        (void) fn;
       #endif
    }

    uint64_t getSetParentCallCountForTest() const noexcept
    {
       #if JUCE_WINDOWS
        return setParentCallCount_;
       #else
        return 0;
       #endif
    }

    uint64_t getShellProbeCallCountForTest() const noexcept
    {
       #if JUCE_WINDOWS
        return shellProbeCallCount_;
       #else
        return 0;
       #endif
    }

    void attach (void* nativeWindowHandle,
                 bool transparentBackdrop = false,
                 bool forceFallbackAboveShell = false) noexcept
    {
        if (nativeWindowHandle == nullptr)
            return;

       #if JUCE_WINDOWS
        HWND hwnd = reinterpret_cast<HWND> (nativeWindowHandle);
        if (! ::IsWindow (hwnd))
            return;

        // 解析当前期望宿主目标（优先命中缓存，仅缓存失效或父窗失效时才探测）
        WallpaperHostTarget target;
        if (! forceFallbackAboveShell)
        {
            WallpaperShellProbe probe = getCachedOrFreshShellProbe();
            probe.transparentBackdrop = transparentBackdrop;
            target = resolveWallpaperHostTarget (probe);
        }

        HWND targetParent      = (target.strategy != WallpaperHostStrategy::fallbackAboveDesktopShell && target.parentHwnd != 0)
                                     ? reinterpret_cast<HWND> (target.parentHwnd)
                                     : nullptr;
        HWND targetInsertAfter = (target.insertAfterHwnd != 0)
                                     ? reinterpret_cast<HWND> (target.insertAfterHwnd)
                                     : HWND_TOP;
        if (targetParent != nullptr && ! ::IsWindow (targetParent))
        {
            // 缓存里的父窗已失效（如 Explorer 刚重启）-> 失效缓存并重探一次
            probeCacheValid_ = false;
            if (! forceFallbackAboveShell)
            {
                WallpaperShellProbe fresh = getCachedOrFreshShellProbe();
                fresh.transparentBackdrop = transparentBackdrop;
                target = resolveWallpaperHostTarget (fresh);
                targetParent      = (target.strategy != WallpaperHostStrategy::fallbackAboveDesktopShell && target.parentHwnd != 0)
                                        ? reinterpret_cast<HWND> (target.parentHwnd)
                                        : nullptr;
                targetInsertAfter = (target.insertAfterHwnd != 0)
                                        ? reinterpret_cast<HWND> (target.insertAfterHwnd)
                                        : HWND_TOP;
                if (targetParent != nullptr && ! ::IsWindow (targetParent))
                    targetParent = nullptr;
            }
            else
            {
                targetParent = nullptr;
            }
        }

        // ---- 严格幂等快速路径：同一存活 HWND 已处于期望宿主，0 次 SetParent、0 次全桌面重绘 ----
        if (attached_ && attachedHwnd_ == hwnd)
        {
            const bool wantEmbed = (targetParent != nullptr);
            if (wantEmbed && embeddedInWallpaper_
                && wallpaperParentHwnd_ == targetParent
                && ::IsWindow (wallpaperParentHwnd_)
                && ::GetParent (hwnd) == targetParent)
            {
                wallpaperInsertAfter_ = targetInsertAfter;
                enforceBottomNow();
                return;
            }
            if (! wantEmbed && ! embeddedInWallpaper_)
            {
                enforceBottomNow();
                return;
            }

            // 策略变化（例如 Normal <-> Transparent 或 Explorer 重启换了新 WorkerW）：就地平滑切换
            if (embeddedInWallpaper_ && ! wantEmbed)
            {
                unembedToTopLevelInPlace (hwnd);
                enforceBottomNow();
                return;
            }
            if (! embeddedInWallpaper_ && wantEmbed)
            {
                tryEmbedIntoHost (hwnd, targetParent, targetInsertAfter);
                if (! embeddedInWallpaper_)
                    enforceBottomNow();
                return;
            }
            // embeddedInWallpaper_ && wantEmbed && targetParent != wallpaperParentHwnd_
            unembedToTopLevelInPlace (hwnd);
            tryEmbedIntoHost (hwnd, targetParent, targetInsertAfter);
            if (! embeddedInWallpaper_)
                enforceBottomNow();
            return;
        }

        // 首次附着或更换了新 HWND
        detach();

        // 保存完整原始窗口样式与屏幕矩形，退出贴墙时 1:1 无损还原
        savedStyle_   = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        savedExBits_  = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE) & kManagedExMask;
        hasSavedEx_   = true;
        hasSavedRect_ = (::GetWindowRect (hwnd, &savedScreenRect_) != FALSE);

        const LONG_PTR prevEx = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        const LONG_PTR nextEx = (prevEx | (LONG_PTR) WS_EX_TOOLWINDOW)
                              & ~(LONG_PTR) WS_EX_APPWINDOW;
        if (nextEx != prevEx)
            ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);

        // 实时从 Explorer 任务栏移除按钮（零闪烁、不重建 HWND/GL 上下文）
        updateWindowsTaskbarTab (hwnd, false);

        // 先挂 comctl32 Subclass（保证后续 SetWindowPos / WM_NCDESTROY / TaskbarCreated 全程受控）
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

        if (targetParent != nullptr)
            tryEmbedIntoHost (hwnd, targetParent, targetInsertAfter);

        if (! embeddedInWallpaper_)
            enforceBottomNow();
       #elif JUCE_MAC
        juce::ignoreUnused (transparentBackdrop, forceFallbackAboveShell);
        if (attached_ && attachedHandle_ != nullptr && attachedHandle_ != nativeWindowHandle)
            detach();
        y2k::maclifecycle::setWindowPinnedToDesktop (nativeWindowHandle, true);
        attachedHandle_ = nativeWindowHandle;
        attached_       = true;
       #else
        juce::ignoreUnused (transparentBackdrop, forceFallbackAboveShell);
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

    // Win+D 显示桌面 / Explorer 意外崩溃兜底校验（由 1Hz 定时器轻量调用）
    void ensureAboveDesktopShellIfOccluded() noexcept
    {
       #if JUCE_WINDOWS
        if (! attached_)
            return;

        if (attachedHwnd_ == nullptr || ! ::IsWindow (attachedHwnd_))
        {
            // 防漏网兜底：若 HWND 已意外销毁但未收到回收（例如跨进程父窗骤死）
            if (embeddedInWallpaper_ && ! intentionalDetach_)
            {
                attached_             = false;
                attachedHwnd_         = nullptr;
                embeddedInWallpaper_  = false;
                wallpaperParentHwnd_  = nullptr;
                wallpaperInsertAfter_ = nullptr;
                probeCacheValid_      = false;
                if (auto cb = onUnexpectedWallpaperDestroy)
                    cb();
            }
            return;
        }

        if (embeddedInWallpaper_)
        {
            if (wallpaperParentHwnd_ == nullptr || ! ::IsWindow (wallpaperParentHwnd_))
            {
                probeCacheValid_ = false;
                if (auto cb = onUnexpectedWallpaperDestroy)
                    cb();
                return;
            }
            if (wallpaperInsertAfter_ != nullptr && ::IsWindow (wallpaperInsertAfter_)
                && isWindowAbove (attachedHwnd_, wallpaperInsertAfter_))
            {
                enforceBottomNow();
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

        intentionalDetach_ = true;

        HWND       hwnd        = attachedHwnd_;
        HWND       prevParent  = wallpaperParentHwnd_;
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
                ++setParentCallCount_;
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
                applyingInternalMove_ = true;
                ::SetWindowPos (hwnd, HWND_NOTOPMOST,
                                dstRc.left, dstRc.top,
                                dstRc.right - dstRc.left, dstRc.bottom - dstRc.top,
                                SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
                applyingInternalMove_ = false;
            }
            else
            {
                ::SetWindowPos (hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }

            // 仅在真正退出壁纸层时异步失效旧父窗，避免同步 RDW_UPDATENOW 阻塞 UI 线程
            if (wasEmbedded && prevParent != nullptr && ::IsWindow (prevParent))
                ::InvalidateRect (prevParent, nullptr, TRUE);

            if (wasEmbedded)
            {
                if (auto cb = onUnembeddedToTopLevel)
                    cb (hwnd);
            }
        }

        intentionalDetach_ = false;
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

    static UINT taskbarCreatedMessage() noexcept
    {
        static const UINT msg = ::RegisterWindowMessageW (L"TaskbarCreated");
        return msg;
    }

    WallpaperShellProbe getCachedOrFreshShellProbe() noexcept
    {
        if (probeCacheValid_)
            return cachedProbe_;

        ++shellProbeCallCount_;
        cachedProbe_     = customProbeFn_ ? customProbeFn_() : probeWindowsWallpaperShell();
        probeCacheValid_ = true;
        return cachedProbe_;
    }

    void tryEmbedIntoHost (HWND hwnd, HWND hostParent, HWND insertAfter) noexcept
    {
        if (hwnd == nullptr || hostParent == nullptr || ! ::IsWindow (hwnd) || ! ::IsWindow (hostParent))
            return;

        RECT curScreenRc {};
        const bool haveRect = (::GetWindowRect (hwnd, &curScreenRc) != FALSE);
        if (! haveRect)
            curScreenRc = savedScreenRect_;

        POINT parentOrigin { 0, 0 };
        ::ClientToScreen (hostParent, &parentOrigin);
        const auto childPt = translateScreenToParentClient (
            curScreenRc.left, curScreenRc.top, parentOrigin.x, parentOrigin.y);
        const int w = curScreenRc.right  - curScreenRc.left;
        const int h = curScreenRc.bottom - curScreenRc.top;

        const LONG_PTR childStyle = (savedStyle_ & ~(LONG_PTR) WS_POPUP)
                                  | (LONG_PTR) (WS_CHILD | WS_CLIPSIBLINGS);
        ::SetWindowLongPtrW (hwnd, GWL_STYLE, childStyle);

        ::SetLastError (0);
        ++setParentCallCount_;
        HWND prevParent = ::SetParent (hwnd, hostParent);
        bool embeddedOk = false;
        if ((prevParent != nullptr || ::GetLastError() == 0) && ::GetParent (hwnd) == hostParent)
        {
            embeddedInWallpaper_  = true;
            wallpaperParentHwnd_  = hostParent;
            wallpaperInsertAfter_ = insertAfter;
            applyingInternalMove_ = true;
            applyingZOrder_       = true;
            ::SetWindowPos (hwnd, insertAfter,
                            childPt.x, childPt.y, w, h,
                            SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            applyingZOrder_       = false;
            applyingInternalMove_ = false;
            embeddedOk = true;
        }

        if (! embeddedOk)
        {
            ++setParentCallCount_;
            ::SetParent (hwnd, nullptr);
            ::SetWindowLongPtrW (hwnd, GWL_STYLE, savedStyle_);
            embeddedInWallpaper_  = false;
            wallpaperParentHwnd_  = nullptr;
            wallpaperInsertAfter_ = nullptr;
        }
    }

    void unembedToTopLevelInPlace (HWND hwnd) noexcept
    {
        if (! embeddedInWallpaper_ || hwnd == nullptr || ! ::IsWindow (hwnd))
            return;

        HWND prevParent = wallpaperParentHwnd_;
        RECT curScreenRc {};
        const bool haveRect = (::GetWindowRect (hwnd, &curScreenRc) != FALSE);

        embeddedInWallpaper_  = false;
        wallpaperParentHwnd_  = nullptr;
        wallpaperInsertAfter_ = nullptr;

        ++setParentCallCount_;
        ::SetParent (hwnd, nullptr);
        ::SetWindowLongPtrW (hwnd, GWL_STYLE, savedStyle_);

        const LONG_PTR prevEx = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        const LONG_PTR nextEx = (prevEx | (LONG_PTR) WS_EX_TOOLWINDOW) & ~(LONG_PTR) WS_EX_APPWINDOW;
        if (nextEx != prevEx)
            ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, nextEx);

        if (haveRect)
        {
            applyingInternalMove_ = true;
            ::SetWindowPos (hwnd, HWND_NOTOPMOST,
                            curScreenRc.left, curScreenRc.top,
                            curScreenRc.right - curScreenRc.left,
                            curScreenRc.bottom - curScreenRc.top,
                            SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            applyingInternalMove_ = false;
        }
        if (prevParent != nullptr && ::IsWindow (prevParent))
            ::InvalidateRect (prevParent, nullptr, TRUE);

        if (auto cb = onUnembeddedToTopLevel)
            cb (hwnd);
    }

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
        HWND defViewInProgman   = ::FindWindowExW (progman, nullptr, L"SHELLDLL_DefView", nullptr);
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
                // 1) 多屏负坐标平移：JUCE 顶层 peer 传入的仍是虚拟屏幕坐标，转为父窗客户区坐标
                if (! self->applyingInternalMove_
                    && (wp->flags & SWP_NOMOVE) == 0
                    && self->wallpaperParentHwnd_ != nullptr
                    && ::IsWindow (self->wallpaperParentHwnd_))
                {
                    POINT parentOrigin { 0, 0 };
                    ::ClientToScreen (self->wallpaperParentHwnd_, &parentOrigin);
                    if (parentOrigin.x != 0 || parentOrigin.y != 0)
                    {
                        const auto pt = translateScreenToParentClient (wp->x, wp->y, parentOrigin.x, parentOrigin.y);
                        wp->x = pt.x;
                        wp->y = pt.y;
                    }
                }

                // 2) 真壁纸层子窗：严禁被拖到 SHELLDLL_DefView 图标之上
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
        else if (msg == WM_DISPLAYCHANGE)
        {
            if (self != nullptr)
                self->probeCacheValid_ = false;
        }
        else if (taskbarCreatedMessage() != 0 && msg == taskbarCreatedMessage())
        {
            if (self != nullptr)
            {
                self->probeCacheValid_ = false;
                if (auto cb = self->onTaskbarCreated)
                    cb();
            }
        }
        else if (msg == WM_NCDESTROY)
        {
            std::function<void()> unexpectedCb;
            if (self != nullptr && self->attachedHwnd_ == hwnd)
            {
                const bool unexpected = (self->attached_ && ! self->intentionalDetach_ && self->embeddedInWallpaper_);
                if (unexpected)
                    unexpectedCb = self->onUnexpectedWallpaperDestroy;

                self->attached_             = false;
                self->attachedHwnd_         = nullptr;
                self->subclassInstalled_    = false;
                self->embeddedInWallpaper_  = false;
                self->wallpaperParentHwnd_  = nullptr;
                self->wallpaperInsertAfter_ = nullptr;
                self->hasSavedEx_           = false;
                self->hasSavedRect_         = false;
                self->applyingZOrder_       = false;
                self->applyingInternalMove_ = false;
                self->probeCacheValid_      = false;
            }
            const auto& fns = subclassFns();
            if (fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &DesktopBottomPinGuard::subclassProc, subclassId);

            if (unexpectedCb)
                unexpectedCb();
        }

        const auto& fns = subclassFns();
        if (fns.defProc != nullptr)
            return fns.defProc (hwnd, msg, wParam, lParam);
        return ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    HWND                attachedHwnd_         = nullptr;
    HWND                wallpaperParentHwnd_  = nullptr;
    HWND                wallpaperInsertAfter_ = nullptr;
    bool                subclassInstalled_    = false;
    bool                embeddedInWallpaper_  = false;
    bool                intentionalDetach_    = false;
    bool                hasSavedEx_           = false;
    bool                hasSavedRect_         = false;
    bool                applyingZOrder_       = false;
    bool                applyingInternalMove_ = false;
    bool                probeCacheValid_      = false;
    LONG_PTR            savedStyle_           = 0;
    LONG_PTR            savedExBits_          = 0;
    RECT                savedScreenRect_      {};
    WallpaperShellProbe cachedProbe_          {};
    ShellProbeFn        customProbeFn_;
    uint64_t            setParentCallCount_   = 0;
    uint64_t            shellProbeCallCount_  = 0;
   #else
    void*               attachedHandle_       = nullptr;
   #endif
};

} // namespace y2k::winutil
