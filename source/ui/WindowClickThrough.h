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
#include <atomic>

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

        if (enable)
            SetPropW (topHwnd, L"Y2K_DwmAlpha", reinterpret_cast<HANDLE> (1));
        else
            RemovePropW (topHwnd, L"Y2K_DwmAlpha");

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

        if (enable)
        {
            // 清空顶层 HWND GDI 重定向表面残留的 0xFF000000（Image::RGB 255 Alpha 不透明黑底），
            // 确保 DirectComposition (DXGI_ALPHA_MODE_PREMULTIPLIED) 子层直接与桌面做真透明硬件混合。
            RECT rc {};
            if (GetClientRect (topHwnd, &rc) && rc.right > rc.left && rc.bottom > rc.top)
            {
                if (HDC topDc = GetDCEx (topHwnd, nullptr, DCX_CACHE))
                {
                    PatBlt (topDc, 0, 0, rc.right - rc.left, rc.bottom - rc.top, BLACKNESS);
                    ReleaseDC (topHwnd, topDc);
                }
            }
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

    // 检测顶层 HWND 当前是否带有 WS_EX_LAYERED 或 WS_EX_TRANSPARENT 扩展样式
    inline bool hasWindowsLayeredOrTransparentExStyle (HWND topHwnd) noexcept
    {
        if (topHwnd == nullptr || ! IsWindow (topHwnd))
            return false;
        const LONG_PTR ex = GetWindowLongPtrW (topHwnd, GWL_EXSTYLE);
        return (ex & (LONG_PTR) (WS_EX_LAYERED | WS_EX_TRANSPARENT)) != 0;
    }

    // Windows 透明覆层空白画布缝隙跨进程点击穿透（零闪烁）：
    //   · 首次激活穿透时挂载 WS_EX_LAYERED + LWA_ALPHA=255 并重推 DWM 透明（与 Ctrl+P 同路径，
    //     不触发慢速 UpdateLayeredWindow）；
    //   · 后续光标在模块与空白缝隙间移动时，仅翻转单个 WS_EX_TRANSPARENT 位，零重绘、零闪烁。
    inline void applyWindowsTransparentGapPassThrough (HWND topHwnd, bool passThrough) noexcept
    {
        if (topHwnd == nullptr || ! IsWindow (topHwnd))
            return;

        const LONG_PTR prevEx = GetWindowLongPtrW (topHwnd, GWL_EXSTYLE);
        if (passThrough)
        {
            const bool hadLayered = ((prevEx & (LONG_PTR) WS_EX_LAYERED) != 0);
            const LONG_PTR nextEx = prevEx | (LONG_PTR) (WS_EX_LAYERED | WS_EX_TRANSPARENT);
            if (nextEx != prevEx)
                SetWindowLongPtrW (topHwnd, GWL_EXSTYLE, nextEx);
            if (! hadLayered)
            {
                SetLayeredWindowAttributes (topHwnd, 0, 255, LWA_ALPHA);
                SetWindowPos (topHwnd, nullptr, 0, 0, 0, 0,
                              SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                applyWindowsDwmTransparency (topHwnd, true);
            }
        }
        else
        {
            if ((prevEx & (LONG_PTR) WS_EX_TRANSPARENT) != 0)
                SetWindowLongPtrW (topHwnd, GWL_EXSTYLE, prevEx & ~(LONG_PTR) WS_EX_TRANSPARENT);
        }
    }

    // 针对已处于原生 UpdateLayeredWindow 逐像素透明模式（WS_EX_LAYERED，setOpaque(false)）的窗口：
    //   仅切换 WS_EX_TRANSPARENT，严禁调用 SetLayeredWindowAttributes 或剥离 WS_EX_LAYERED
    //   （否则会破坏 UpdateLayeredWindow 合成路径，见 JUCE juce_Windowing_windows.cpp:2651）。
    inline void applyWindowsLayeredClickThrough (HWND topHwnd, bool enable) noexcept
    {
        if (topHwnd == nullptr)
            return;

        const LONG_PTR prevEx = GetWindowLongPtrW (topHwnd, GWL_EXSTYLE);
        const LONG_PTR nextEx = enable ? (prevEx | (LONG_PTR) WS_EX_TRANSPARENT)
                                       : (prevEx & ~(LONG_PTR) WS_EX_TRANSPARENT);
        if (nextEx != prevEx)
        {
            SetWindowLongPtrW (topHwnd, GWL_EXSTYLE, nextEx);
            SetWindowPos (topHwnd, nullptr, 0, 0, 0, 0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }

    // Windows 11+ 无框透明窗口关闭 1px 系统主题色外框（仅写 DWMWA_BORDER_COLOR，绝不调用 DwmEnableBlurBehindWindow）
    inline void applyWindowsBorderlessColor (HWND topHwnd, bool borderless) noexcept
    {
        if (topHwnd == nullptr)
            return;

        using FnSetAttr = HRESULT (WINAPI*) (HWND, DWORD, LPCVOID, DWORD);
        static const FnSetAttr setAttr = []() -> FnSetAttr
        {
            HMODULE mod = GetModuleHandleW (L"dwmapi.dll");
            if (mod == nullptr)
                mod = LoadLibraryW (L"dwmapi.dll");
            return mod != nullptr
                       ? reinterpret_cast<FnSetAttr> (GetProcAddress (mod, "DwmSetWindowAttribute"))
                       : nullptr;
        }();

        if (setAttr != nullptr)
        {
            constexpr DWORD kDwmwaBorderColor  = 34;          // DWMWA_BORDER_COLOR (Win11+)
            constexpr DWORD kDwmwaColorNone    = 0xFFFFFFFEu; // DWMWA_COLOR_NONE
            constexpr DWORD kDwmwaColorDefault = 0xFFFFFFFFu; // DWMWA_COLOR_DEFAULT
            const DWORD borderCol = borderless ? kDwmwaColorNone : kDwmwaColorDefault;
            setAttr (topHwnd, kDwmwaBorderColor, &borderCol, sizeof (borderCol));
        }
    }
#endif

    // ==========================================================
    // Windows Steam 内嵌（gameoverlayrenderer64.dll）多窗 SwapChain-Free GPU 合成守卫：
    //   · 当用户通过 Steam 启动且未关闭「在游戏中启用 Steam 界面」时，Steam 会向进程注入
    //     gameoverlayrenderer64.dll 并全局 Hook wglSwapBuffers / SwapBuffers / DXGI CreateSwapChain* / Present*。
    //   · 若脱离态 FloatingModuleWindow / 浮动 MilkDrop 直接调用 SwapBuffers 或创建 DXGI SwapChain，
    //     gameoverlayrenderer64.dll 会在主窗与浮窗之间高频切换目标 HWND，导致右下角提示与右上角 FPS 闪烁及误触 F12 截图。
    //   · 策略：检测到 gameoverlayrenderer[64].dll 已注入（或测试覆盖开启）时，所有脱离态浮窗继续保持
    //     100% 硬件 OpenGL（OpenGLContext + GlDirectRenderer / projectM），并将呈现后端切换为无交换链
    //     IDCompositionSurface（WGL_NV_DX_interop -> BeginDraw + CopySubresourceRegion + EndDraw + Commit，
    //     零 SwapBuffers / 零 IDXGISwapChain），实现嵌入态与脱离态 100% 像素级一致及 4K 60+ FPS 满速渲染。
    //   · 免 Steam 直启 / --autostart / --no-steam / 关闭 Steam 内嵌 / VST3 / macOS 均返回 false，零影响。
    // ==========================================================
    constexpr bool shouldAvoidSecondaryGlForSteamOverlay (bool steamOverlayDllLoaded,
                                                          bool forceEnable = false,
                                                          bool forceDisable = false) noexcept
    {
        if (forceDisable)
            return false;
        if (forceEnable)
            return true;
        return steamOverlayDllLoaded;
    }

    inline bool isWindowsSteamOverlayDllLoaded() noexcept
    {
       #if JUCE_WINDOWS
        return ::GetModuleHandleW (L"gameoverlayrenderer64.dll") != nullptr
            || ::GetModuleHandleW (L"gameoverlayrenderer.dll") != nullptr;
       #else
        return false;
       #endif
    }

    inline std::atomic<int>& steamOverlaySimulationForTestState() noexcept
    {
        static std::atomic<int> state { -1 }; // -1 = auto/env, 0 = force off, 1 = force simulated active
        return state;
    }

    inline void setSteamOverlaySimulationForTest (int overrideMode) noexcept
    {
        steamOverlaySimulationForTestState().store (overrideMode, std::memory_order_release);
    }

    inline int getSteamOverlaySimulationForTest() noexcept
    {
        return steamOverlaySimulationForTestState().load (std::memory_order_acquire);
    }

    inline bool shouldAvoidSecondaryGlForSteamOverlayNow() noexcept
    {
       #if JUCE_WINDOWS
        const int testOverride = getSteamOverlaySimulationForTest();
        if (testOverride == 1)
            return true;
        if (testOverride == 0)
            return false;

        static const int envOverride = []() noexcept -> int
        {
            wchar_t buf[16] {};
            const DWORD len = ::GetEnvironmentVariableW (L"Y2KM_STEAM_OVERLAY_SINGLE_GL", buf, 16);
            if (len == 1)
            {
                if (buf[0] == L'1') return 1;
                if (buf[0] == L'0') return 0;
            }
            return -1;
        }();
        return shouldAvoidSecondaryGlForSteamOverlay (isWindowsSteamOverlayDllLoaded(),
                                                      envOverride == 1,
                                                      envOverride == 0);
       #else
        return false;
       #endif
    }

    // 无抢焦显示窗口辅助（供 --autostart 静默桌面启动使用）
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
