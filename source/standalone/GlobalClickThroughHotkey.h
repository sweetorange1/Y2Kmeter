#pragma once

// ==========================================================
// GlobalClickThroughHotkey.h
//   跨平台系统级全局快捷键（Ctrl+P），仅在「透明穿底模式」激活期间注册，
//   用于用户在操作下方其他程序时随时一键切回普通「透明模式」；
//   退出透明穿底模式后立即反注册，平时零占用系统的 Ctrl+P。
//     · Windows：独立 HWND_MESSAGE 消息窗口 + RegisterHotKey(MOD_CONTROL | MOD_NOREPEAT, 'P')，
//                零篡改 JUCE 主窗口 WndProc，不受主窗口隐藏/重建影响；
//     · macOS  ：委托 y2k::maclifecycle::registerGlobalClickThroughHotkey
//                （Carbon RegisterEventHotKey Ctrl+P，完全免辅助功能授权）。
// ==========================================================

#include <JuceHeader.h>
#include "source/standalone/MacAppLifecycle.h"

#include <functional>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k
{
    class GlobalClickThroughHotkey
    {
    public:
        GlobalClickThroughHotkey() = default;
        ~GlobalClickThroughHotkey() { unregisterHotkey(); }

        GlobalClickThroughHotkey (const GlobalClickThroughHotkey&) = delete;
        GlobalClickThroughHotkey& operator= (const GlobalClickThroughHotkey&) = delete;

        bool registerHotkey (std::function<void()> onTriggered)
        {
            unregisterHotkey();
            callback_ = std::move (onTriggered);

           #if JUCE_WINDOWS
            if (! ensureMessageWindow())
                return false;

            constexpr UINT kModNoRepeat = 0x4000u; // MOD_NOREPEAT (Win7+)
            if (RegisterHotKey (msgHwnd_, kHotKeyId, MOD_CONTROL | kModNoRepeat, 'P') == FALSE)
                return false;

            registered_ = true;
            return true;
           #elif JUCE_MAC
            registered_ = y2k::maclifecycle::registerGlobalClickThroughHotkey (callback_);
            return registered_;
           #else
            return false;
           #endif
        }

        void unregisterHotkey() noexcept
        {
           #if JUCE_WINDOWS
            if (registered_ && msgHwnd_ != nullptr)
                UnregisterHotKey (msgHwnd_, kHotKeyId);
            registered_ = false;
            if (msgHwnd_ != nullptr)
            {
                SetWindowLongPtrW (msgHwnd_, GWLP_USERDATA, 0);
                DestroyWindow (msgHwnd_);
                msgHwnd_ = nullptr;
            }
           #elif JUCE_MAC
            if (registered_)
                y2k::maclifecycle::unregisterGlobalClickThroughHotkey();
            registered_ = false;
           #else
            registered_ = false;
           #endif
            callback_ = {};
        }

        bool isRegistered() const noexcept { return registered_; }

    private:
       #if JUCE_WINDOWS
        static constexpr int            kHotKeyId  = 0x5932; // "Y2"
        static constexpr const wchar_t* kClassName = L"Y2KmeterClickThroughHotKeyMsgWnd";

        static LRESULT CALLBACK msgWndProc (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
        {
            if (msg == WM_HOTKEY && (int) wp == kHotKeyId)
            {
                if (auto* self = reinterpret_cast<GlobalClickThroughHotkey*> (
                        GetWindowLongPtrW (hwnd, GWLP_USERDATA)))
                {
                    if (auto cb = self->callback_)
                        juce::MessageManager::callAsync (std::move (cb));
                }
                return 0;
            }
            return DefWindowProcW (hwnd, msg, wp, lp);
        }

        bool ensureMessageWindow() noexcept
        {
            if (msgHwnd_ != nullptr)
                return true;

            HINSTANCE hInst = GetModuleHandleW (nullptr);
            WNDCLASSW wc {};
            if (GetClassInfoW (hInst, kClassName, &wc) == FALSE)
            {
                wc.lpfnWndProc   = &msgWndProc;
                wc.hInstance     = hInst;
                wc.lpszClassName = kClassName;
                RegisterClassW (&wc);
            }

            msgHwnd_ = CreateWindowExW (0, kClassName, L"", 0, 0, 0, 0, 0,
                                        HWND_MESSAGE, nullptr, hInst, nullptr);
            if (msgHwnd_ == nullptr)
                return false;

            SetWindowLongPtrW (msgHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (this));
            return true;
        }

        HWND msgHwnd_ = nullptr;
       #endif

        std::function<void()> callback_;
        bool                  registered_ = false;
    };
} // namespace y2k
