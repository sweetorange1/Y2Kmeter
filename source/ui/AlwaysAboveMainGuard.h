#pragma once

// ==========================================================
// AlwaysAboveMainGuard.h
//   跨平台 OS 级 Z 序守卫：确保所有永久脱离态模块（如 WinampModule）
//   无论主窗口是否开启「置顶（Pin / Always-On-Top）」按钮、无论用户如何
//   点击/拖动/恢复/切预设操作主窗口，都始终盖在软件主体窗口之上：
//     · Windows：
//         - 通过动态解析 comctl32.dll 的 SetWindowSubclass 挂载到主窗口 HWND
//           （零额外链接依赖、仅在存在永久脱离态窗口时挂载、WM_NCDESTROY 自解绑）；
//         - WM_WINDOWPOSCHANGING：当主窗口已处于 WS_EX_TOPMOST 且即将升到
//           永久脱离态窗口之上时，同步把 wp->hwndInsertAfter 改写为最底层的
//           永久脱离态 HWND —— 合成前即落位，零闪烁、不抢焦点、不遮挡主窗口的
//           PopupMenu / ComboBox / 对话框；
//         - WM_WINDOWPOSCHANGED / WM_ACTIVATE / enforceNow：捕获非置顶 → 置顶
//           切换与异常掉 TOPMOST 场景，立即把主窗口排到永久脱离态窗口正下方，
//           同时绝不给浮窗设 GWLP_HWNDPARENT，完整保留「主窗缩进托盘时浮窗独立存活」。
//     · macOS：
//         - 把永久脱离态 NSWindow 提升到 NSFloatingWindowLevel + 1（严格高于主窗的
//           NSFloatingWindowLevel，且低于 NSModalPanelWindowLevel / NSPopUpMenuWindowLevel）。
// ==========================================================

#include <JuceHeader.h>
#include "source/standalone/MacAppLifecycle.h"

#include <functional>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::winutil
{

#if JUCE_WINDOWS
inline bool isHwndTopMost (HWND h) noexcept
{
    return h != nullptr
        && IsWindow (h)
        && ((GetWindowLongPtrW (h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
}

// 返回 true 当且仅当 a 在 Win32 Z 序中严格位于 b 之上（更靠近用户眼睛）
inline bool isHwndAbove (HWND a, HWND b) noexcept
{
    if (a == nullptr || b == nullptr || a == b)
        return false;
    if (! IsWindow (a) || ! IsWindow (b))
        return false;

    // GW_HWNDPREV 沿 Z 序向上（朝屏幕最前方）遍历
    HWND cur = GetWindow (b, GW_HWNDPREV);
    for (int steps = 0; cur != nullptr && steps < 4096; ++steps)
    {
        if (cur == a)
            return true;
        cur = GetWindow (cur, GW_HWNDPREV);
    }
    return false;
}

// 从候选永久脱离窗口中找出当前可见、未最小化且处于 TOPMOST 层级里 Z 序最低的一个；
// 把主窗口排在它正下方即可同时位于全部永久脱离窗口之下，且不干扰位于更上层的弹窗/菜单。
inline HWND findLowestTopMostAnchor (const std::vector<HWND>& alwaysAboveHwnds,
                                     HWND mainHwnd,
                                     bool repairMissingTopMost) noexcept
{
    HWND lowest = nullptr;
    for (HWND h : alwaysAboveHwnds)
    {
        if (h == nullptr || h == mainHwnd)
            continue;
        if (! IsWindow (h) || ! IsWindowVisible (h) || IsIconic (h))
            continue;

        if (! isHwndTopMost (h))
        {
            if (! repairMissingTopMost)
                continue;
            SetWindowPos (h, HWND_TOPMOST, 0, 0, 0, 0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            if (! isHwndTopMost (h))
                continue;
        }

        if (lowest == nullptr || isHwndAbove (lowest, h))
            lowest = h;
    }
    return lowest;
}

inline void ensureMainBelowAlwaysAbove (HWND mainHwnd,
                                        const std::vector<HWND>& alwaysAboveHwnds,
                                        bool& reentrancyGuard) noexcept
{
    if (reentrancyGuard || alwaysAboveHwnds.empty())
        return;

    struct GuardReset
    {
        bool& flag;
        ~GuardReset() { flag = false; }
    };

    // 先确保所有可见永久脱离窗口自身仍持有 WS_EX_TOPMOST（即使主窗口当前不可见或已最小化）
    const HWND anchor = findLowestTopMostAnchor (alwaysAboveHwnds, mainHwnd, true);
    if (anchor == nullptr)
        return;

    if (mainHwnd == nullptr || ! IsWindow (mainHwnd) || ! IsWindowVisible (mainHwnd) || IsIconic (mainHwnd))
        return;

    if (! isHwndAbove (mainHwnd, anchor))
        return;

    reentrancyGuard = true;
    GuardReset reset { reentrancyGuard };
    juce::ignoreUnused (reset);

    if (isHwndTopMost (mainHwnd))
    {
        // 主窗口已开启置顶：把它排在 anchor 正下方 —— 既保持主窗口 WS_EX_TOPMOST 盖住其它软件，
        // 又保证所有永久脱离态窗口盖住主窗口，且不抢焦点、不把浮窗抬到 PopupMenu 之上。
        SetWindowPos (mainHwnd, anchor, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
    else
    {
        // 兜底：若非置顶主窗口异常出现在 anchor 之上，重推全部可见永久脱离窗口至 HWND_TOPMOST
        for (HWND h : alwaysAboveHwnds)
        {
            if (h != nullptr && h != mainHwnd && IsWindow (h) && IsWindowVisible (h) && ! IsIconic (h))
                SetWindowPos (h, HWND_TOPMOST, 0, 0, 0, 0,
                              SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }
}
#endif // JUCE_WINDOWS

class AlwaysAboveMainZOrderGuard final
{
public:
    AlwaysAboveMainZOrderGuard() = default;
    ~AlwaysAboveMainZOrderGuard() { detach(); }

    void setAlwaysAboveProvider (std::function<std::vector<void*>()> provider)
    {
        provider_ = std::move (provider);
    }

    void detach() noexcept
    {
       #if JUCE_WINDOWS
        if (attachedMainHwnd_ != nullptr)
        {
            const auto& api = getSubclassApi();
            if (api.remove != nullptr && IsWindow (attachedMainHwnd_))
                api.remove (attachedMainHwnd_, &subclassProc, kSubclassId);
            attachedMainHwnd_ = nullptr;
        }
       #endif
    }

    // 同步挂接（或按需解绑）并立即校正一次 Z 序：
    //   · 当不存在任何永久脱离态窗口时自动解绑子类化，零常驻消息开销；
    //   · 存在时确保主窗口已挂载子类化，并立即校正主窗口与浮窗的相对 Z 序。
    void enforceNow (void* mainNativeHandle) noexcept
    {
        std::vector<void*> rawHandles;
        if (provider_)
            rawHandles = provider_();

        if (rawHandles.empty())
        {
            detach();
            return;
        }

       #if JUCE_WINDOWS
        auto* mainHwnd = reinterpret_cast<HWND> (mainNativeHandle);
        if (mainHwnd != nullptr && IsWindow (mainHwnd))
            attachToMainHwnd (mainHwnd);
        else
            detach();

        std::vector<HWND> hwnds;
        hwnds.reserve (rawHandles.size());
        for (void* p : rawHandles)
            if (p != nullptr)
                hwnds.push_back (reinterpret_cast<HWND> (p));

        ensureMainBelowAlwaysAbove (attachedMainHwnd_, hwnds, adjusting_);
       #elif JUCE_MAC
        juce::ignoreUnused (mainNativeHandle);
        for (void* p : rawHandles)
            if (p != nullptr)
                y2k::maclifecycle::elevateWindowAboveFloating (p);
       #else
        juce::ignoreUnused (mainNativeHandle);
       #endif
    }

    bool isAttached() const noexcept
    {
       #if JUCE_WINDOWS
        return attachedMainHwnd_ != nullptr && IsWindow (attachedMainHwnd_);
       #else
        return false;
       #endif
    }

private:
   #if JUCE_WINDOWS
    static constexpr UINT_PTR kSubclassId = 0x59324B41u; // 'Y2KA'

    using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using FnSetSubclass    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
    using FnDefSubclass    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);
    using FnRemoveSubclass = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);

    struct SubclassApi
    {
        FnSetSubclass    set    = nullptr;
        FnDefSubclass    def    = nullptr;
        FnRemoveSubclass remove = nullptr;
    };

    static const SubclassApi& getSubclassApi() noexcept
    {
        static const SubclassApi api = []() -> SubclassApi
        {
            SubclassApi out;
            HMODULE mod = GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                auto load = [mod] (const char* name, WORD ordinal) -> FARPROC
                {
                    if (auto* p = GetProcAddress (mod, name))
                        return p;
                    return GetProcAddress (mod, MAKEINTRESOURCEA (ordinal));
                };
                out.set    = reinterpret_cast<FnSetSubclass>    (load ("SetWindowSubclass",    410));
                out.remove = reinterpret_cast<FnRemoveSubclass> (load ("RemoveWindowSubclass", 412));
                out.def    = reinterpret_cast<FnDefSubclass>    (load ("DefSubclassProc",      413));
            }
            return out;
        }();
        return api;
    }

    void attachToMainHwnd (HWND hwnd) noexcept
    {
        if (hwnd == attachedMainHwnd_)
            return;
        detach();

        const auto& api = getSubclassApi();
        if (api.set != nullptr && api.def != nullptr && api.remove != nullptr)
        {
            if (api.set (hwnd, &subclassProc, kSubclassId, reinterpret_cast<DWORD_PTR> (this)) != FALSE)
                attachedMainHwnd_ = hwnd;
        }
    }

    std::vector<HWND> collectHwnds() const noexcept
    {
        std::vector<HWND> out;
        if (! provider_)
            return out;
        const auto raw = provider_();
        out.reserve (raw.size());
        for (void* p : raw)
            if (p != nullptr)
                out.push_back (reinterpret_cast<HWND> (p));
        return out;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd,
                                          UINT msg,
                                          WPARAM wParam,
                                          LPARAM lParam,
                                          UINT_PTR uIdSubclass,
                                          DWORD_PTR dwRefData)
    {
        auto* self = reinterpret_cast<AlwaysAboveMainZOrderGuard*> (dwRefData);
        const auto& api = getSubclassApi();

        if (msg == WM_NCDESTROY)
        {
            if (api.remove != nullptr)
                api.remove (hwnd, &subclassProc, uIdSubclass);
            if (self != nullptr && self->attachedMainHwnd_ == hwnd)
                self->attachedMainHwnd_ = nullptr;
            return api.def != nullptr ? api.def (hwnd, msg, wParam, lParam)
                                      : DefWindowProcW (hwnd, msg, wParam, lParam);
        }

        if (self != nullptr && ! self->adjusting_)
        {
            if (msg == WM_WINDOWPOSCHANGING && lParam != 0)
            {
                auto* wp = reinterpret_cast<WINDOWPOS*> (lParam);
                const bool touchesZOrder = ((wp->flags & SWP_NOZORDER) == 0);
                const bool showingNow    = ((wp->flags & SWP_SHOWWINDOW) != 0);
                const bool hiding        = ((wp->flags & SWP_HIDEWINDOW) != 0);
                if ((touchesZOrder || showingNow) && ! hiding && ! IsIconic (hwnd)
                    && wp->hwndInsertAfter != HWND_NOTOPMOST
                    && wp->hwndInsertAfter != HWND_BOTTOM
                    && isHwndTopMost (hwnd))
                {
                    const auto hwnds = self->collectHwnds();
                    const HWND anchor = findLowestTopMostAnchor (hwnds, hwnd, /*repairMissingTopMost=*/false);
                    if (anchor != nullptr)
                    {
                        const bool wouldRiseAbove =
                            showingNow
                            || (wp->hwndInsertAfter == HWND_TOP)
                            || (wp->hwndInsertAfter == HWND_TOPMOST)
                            || (wp->hwndInsertAfter != anchor && isHwndAbove (wp->hwndInsertAfter, anchor));
                        if (wouldRiseAbove)
                        {
                            wp->flags &= ~SWP_NOZORDER;
                            wp->hwndInsertAfter = anchor;
                        }
                    }
                }
            }
            else if (msg == WM_WINDOWPOSCHANGED)
            {
                const LRESULT res = api.def != nullptr ? api.def (hwnd, msg, wParam, lParam)
                                                       : DefWindowProcW (hwnd, msg, wParam, lParam);
                if (lParam != 0)
                {
                    const auto* wp = reinterpret_cast<const WINDOWPOS*> (lParam);
                    const bool touchesZOrder = ((wp->flags & SWP_NOZORDER) == 0);
                    const bool showingNow    = ((wp->flags & SWP_SHOWWINDOW) != 0);
                    if ((touchesZOrder || showingNow) && (wp->flags & SWP_HIDEWINDOW) == 0)
                    {
                        const auto hwnds = self->collectHwnds();
                        ensureMainBelowAlwaysAbove (hwnd, hwnds, self->adjusting_);
                    }
                }
                return res;
            }
            else if (msg == WM_ACTIVATE)
            {
                const LRESULT res = api.def != nullptr ? api.def (hwnd, msg, wParam, lParam)
                                                       : DefWindowProcW (hwnd, msg, wParam, lParam);
                if (LOWORD (wParam) != WA_INACTIVE)
                {
                    const auto hwnds = self->collectHwnds();
                    ensureMainBelowAlwaysAbove (hwnd, hwnds, self->adjusting_);
                }
                return res;
            }
        }

        return api.def != nullptr ? api.def (hwnd, msg, wParam, lParam)
                                  : DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    HWND attachedMainHwnd_ = nullptr;
    bool adjusting_        = false;
   #endif // JUCE_WINDOWS

    std::function<std::vector<void*>()> provider_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AlwaysAboveMainZOrderGuard)
};

} // namespace y2k::winutil
