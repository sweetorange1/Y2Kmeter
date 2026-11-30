#pragma once

// ==========================================================
// WindowClickThrough.h
//   跨平台 OS 级鼠标点击穿透与窗口透明辅助（供 Y2KStandaloneApp 与
//   FloatingModuleWindow 共用，零重复样板代码）：
//     · Windows：
//         - DWM 透明（DwmEnableBlurBehindWindow + 空 HRGN + Win11 无边框）；
//         - 透明穿底模式通过顶层 HWND 的 WS_EX_LAYERED | WS_EX_TRANSPARENT
//           + SetLayeredWindowAttributes(255, LWA_ALPHA) 实现跨进程全局点击穿透，
//           不改动 JUCE 的 setOpaque(true)，严禁触发慢速 UpdateLayeredWindow；
//           关闭穿透时完整剥离 WS_EX_LAYERED | WS_EX_TRANSPARENT 并重推 DWM 透明。
//     · macOS：
//         - 转发至 y2k::maclifecycle::setWindowIgnoresMouseEvents 与
//           y2k::maclifecycle::setWindowOpacity（同步覆盖子 NSWindow）。
// ==========================================================

#include <JuceHeader.h>
#include "source/standalone/MacAppLifecycle.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dwmapi.h>
#endif

namespace y2k::winutil
{
#if JUCE_WINDOWS
    inline void applyWindowsDwmTransparency (HWND topHwnd, bool enable) noexcept
    {
        if (topHwnd == nullptr)
            return;

        using FnBlurBehind = HRESULT (WINAPI*) (HWND, const DWM_BLURBEHIND*);
        using FnSetAttr    = HRESULT (WINAPI*) (HWND, DWORD, LPCVOID, DWORD);

        struct DwmFns
        {
            FnBlurBehind blurBehind = nullptr;
            FnSetAttr    setAttr    = nullptr;
        };

        static const DwmFns fns = []() -> DwmFns
        {
            DwmFns out;
            HMODULE mod = GetModuleHandleW (L"dwmapi.dll");
            if (mod == nullptr)
                mod = LoadLibraryW (L"dwmapi.dll");
            if (mod != nullptr)
            {
                out.blurBehind = reinterpret_cast<FnBlurBehind> (GetProcAddress (mod, "DwmEnableBlurBehindWindow"));
                out.setAttr    = reinterpret_cast<FnSetAttr> (GetProcAddress (mod, "DwmSetWindowAttribute"));
            }
            return out;
        }();

        if (fns.blurBehind != nullptr)
        {
            HRGN emptyRgn = enable ? CreateRectRgn (0, 0, -1, -1) : nullptr;
            DWM_BLURBEHIND bb {};
            bb.dwFlags  = DWM_BB_ENABLE | DWM_BB_BLURREGION;
            bb.fEnable  = enable ? TRUE : FALSE;
            bb.hRgnBlur = emptyRgn;
            fns.blurBehind (topHwnd, &bb);
            if (emptyRgn != nullptr)
                DeleteObject (emptyRgn);
        }

        if (fns.setAttr != nullptr)
        {
            constexpr DWORD kDwmwaBorderColor  = 34;          // DWMWA_BORDER_COLOR (Win11+)
            constexpr DWORD kDwmwaColorNone    = 0xFFFFFFFEu; // DWMWA_COLOR_NONE
            constexpr DWORD kDwmwaColorDefault = 0xFFFFFFFFu; // DWMWA_COLOR_DEFAULT
            const DWORD borderCol = enable ? kDwmwaColorNone : kDwmwaColorDefault;
            fns.setAttr (topHwnd, kDwmwaBorderColor, &borderCol, sizeof (borderCol));
        }
    }

    inline void applyWindowsClickThrough (HWND topHwnd, bool enable, bool keepDwmTransparency) noexcept
    {
        if (topHwnd == nullptr)
            return;

        const LONG_PTR prevEx = GetWindowLongPtrW (topHwnd, GWL_EXSTYLE);
        const LONG_PTR mask   = (LONG_PTR) (WS_EX_LAYERED | WS_EX_TRANSPARENT);
        const LONG_PTR nextEx = enable ? (prevEx | mask) : (prevEx & ~mask);

        if (nextEx != prevEx)
            SetWindowLongPtrW (topHwnd, GWL_EXSTYLE, nextEx);

        if (enable)
        {
            // 仅设整窗 LWA_ALPHA=255（绝不调用 UpdateLayeredWindow），确保新加 WS_EX_LAYERED 的窗口
            // 立即正常合成且保持跨进程鼠标穿透；像素级透明度继续由 DWM + WGL FBO 0 + GlOpacityPass 负责。
            SetLayeredWindowAttributes (topHwnd, 0, 255, LWA_ALPHA);
        }

        SetWindowPos (topHwnd, nullptr, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

        // 重推 DWM 透明合成属性，防止修改 GWL_EXSTYLE 后个别显卡驱动重置 DWM BlurBehind 标志
        applyWindowsDwmTransparency (topHwnd, keepDwmTransparency);
    }
#endif

    inline void applyNativeClickThrough (void* nativeWindowHandle,
                                         bool enable,
                                         bool keepDwmTransparency) noexcept
    {
        if (nativeWindowHandle == nullptr)
            return;

       #if JUCE_WINDOWS
        applyWindowsClickThrough (reinterpret_cast<HWND> (nativeWindowHandle), enable, keepDwmTransparency);
       #elif JUCE_MAC
        juce::ignoreUnused (keepDwmTransparency);
        y2k::maclifecycle::setWindowIgnoresMouseEvents (nativeWindowHandle, enable);
       #else
        juce::ignoreUnused (enable, keepDwmTransparency);
       #endif
    }

    inline void applyNativeWindowOpacity (void* nativeWindowHandle,
                                          bool isTransparentBackdrop,
                                          float opacity) noexcept
    {
        if (nativeWindowHandle == nullptr)
            return;

       #if JUCE_MAC
        const float target = isTransparentBackdrop ? juce::jlimit (0.15f, 1.0f, opacity) : 1.0f;
        y2k::maclifecycle::setWindowOpacity (nativeWindowHandle, target);
       #else
        // Windows 透明度由 GlOpacityPass 在 GPU 端零开销统一缩放，避免触碰 WS_EX_LAYERED。
        juce::ignoreUnused (isTransparentBackdrop, opacity);
       #endif
    }
} // namespace y2k::winutil
