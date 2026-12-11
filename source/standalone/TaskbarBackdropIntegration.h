#pragma once

// ==========================================================
// source/standalone/TaskbarBackdropIntegration.h
//   Windows Taskbar Icon Right-Click 4-Backdrop Integration +
//   Cross-platform CLI Arg Parsers (--backdrop= & --test-review-banner)
//
//   1) Pure C++ CLI parsers (100% hermetic unit-testable, zero OS side effects):
//      - parseBackdropCliArg(commandLine):
//          --backdrop=normal | green | transparent | clickthrough
//      - hasTestReviewBannerCliArg(commandLine):
//          --test-review-banner
//   2) Windows Taskbar Jump List (ICustomDestinationList / IShellLinkW / IPropertyStore):
//      - Adds category "Backdrop Mode / 背景模式" with 4 direct 1-click tasks
//        invoking Y2Kmeter.exe --backdrop=<mode> (forwarded cleanly to the running
//        instance via Y2KStandaloneApp::anotherInstanceStarted() with zero duplicates).
//      - Strictly gated by allowOsShellMutation so headless/CTest runs NEVER touch
//        the real Windows Shell Jump List!
//   3) Windows Window System Menu (GetSystemMenu + WM_SYSCOMMAND):
//      - Adds the 4 backdrop modes directly to the native window/taskbar system menu
//        with live checkmark sync & ZH/EN label refresh, using zero extra link libs.
// ==========================================================

#include <juce_gui_basics/juce_gui_basics.h>
#include "../i18n/I18nTranslate.h"
#include "../ui/PinkXPStyle.h"

#include <cstdint>
#include <cwchar>
#include <functional>
#include <optional>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::standalone
{

inline juce::String backdropModeToCliValue (PinkXP::BackdropMode mode) noexcept
{
    switch (mode)
    {
        case PinkXP::BackdropMode::normal:                 return "normal";
        case PinkXP::BackdropMode::greenScreen:            return "green";
        case PinkXP::BackdropMode::transparent:            return "transparent";
        case PinkXP::BackdropMode::transparentClickThrough:return "clickthrough";
        default:                                           return "normal";
    }
}

inline std::optional<PinkXP::BackdropMode> parseBackdropCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);

    for (int i = 0; i < tokens.size(); ++i)
    {
        const auto tok = tokens[i].unquoted().trim();
        juce::String val;
        if (tok.startsWithIgnoreCase ("--backdrop="))
        {
            val = tok.substring (11).unquoted().trim().toLowerCase();
        }
        else if (tok.equalsIgnoreCase ("--backdrop") && i + 1 < tokens.size())
        {
            val = tokens[i + 1].unquoted().trim().toLowerCase();
        }
        else
        {
            continue;
        }

        if (val == "normal" || val == "default")
            return PinkXP::BackdropMode::normal;
        if (val == "green" || val == "greenscreen" || val == "chroma")
            return PinkXP::BackdropMode::greenScreen;
        if (val == "transparent" || val == "alpha")
            return PinkXP::BackdropMode::transparent;
        if (val == "clickthrough" || val == "click-through" || val == "transparent-clickthrough" || val == "passthrough")
            return PinkXP::BackdropMode::transparentClickThrough;
    }

    return std::nullopt;
}

inline bool hasTestReviewBannerCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.equalsIgnoreCase ("--test-review-banner")
            || tok.equalsIgnoreCase ("--preview-review-banner"))
            return true;
    }
    return false;
}

// ==========================================================
// Windows Taskbar Jump List Registrar (strictly opt-in OS write)
//   Implemented in TaskbarBackdropIntegration.cpp so Win7+ COM Shell
//   headers (ICustomDestinationList / PKEY_Title) compile cleanly
//   without colliding with JUCE's _WIN32_WINNT=0x0600 macro.
// ==========================================================
bool registerWindowsTaskbarJumpList (const juce::File& exeFile,
                                     bool allowOsShellMutation);

// ==========================================================
// Windows Window System Menu (GetSystemMenu + WM_SYSCOMMAND) Guard
//   Adds the 4 Backdrop Mode commands directly to the native system menu
//   (right-click taskbar preview / Alt+Space) with zero extra linker libs.
// ==========================================================
class WindowSystemBackdropMenuGuard
{
public:
    // Custom WM_SYSCOMMAND IDs MUST be < 0xF000 with low 4 bits == 0
    static constexpr uint32_t kCmdNormal       = 0x7100u;
    static constexpr uint32_t kCmdGreenScreen  = 0x7110u;
    static constexpr uint32_t kCmdTransparent  = 0x7120u;
    static constexpr uint32_t kCmdClickThrough = 0x7130u;

    WindowSystemBackdropMenuGuard() = default;
    ~WindowSystemBackdropMenuGuard() { uninstall(); }

    void attach (juce::Component* topLevelWindow,
                 std::function<void (PinkXP::BackdropMode)> onSelectBackdrop)
    {
        uninstall();
        onSelect_ = std::move (onSelectBackdrop);

       #if JUCE_WINDOWS
        if (topLevelWindow == nullptr)
            return;
        auto* peer = topLevelWindow->getPeer();
        if (peer == nullptr)
            return;
        HWND hwnd = static_cast<HWND> (peer->getNativeHandle());
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return;

        hwnd_ = reinterpret_cast<uintptr_t> (hwnd);
        addedSysMenuStyle_ = false;
        const LONG_PTR curStyle = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        if ((curStyle & WS_SYSMENU) == 0)
        {
            // Add WS_SYSMENU (strictly without WS_MAXIMIZEBOX / WS_CAPTION) so Windows
            // builds a live taskbar/Alt+Space system menu without enabling native Win32 maximize.
            ::SetWindowLongPtrW (hwnd, GWL_STYLE,
                                 (curStyle | (LONG_PTR) WS_SYSMENU) & ~((LONG_PTR) WS_MAXIMIZEBOX));
            addedSysMenuStyle_ = true;
        }
        installMenuItems (hwnd);

        ::SetPropW (hwnd, kPropSelf, static_cast<HANDLE> (this));
        const LONG_PTR prev = ::SetWindowLongPtrW (hwnd, GWLP_WNDPROC,
                                                   reinterpret_cast<LONG_PTR> (&WindowSystemBackdropMenuGuard::wndProcThunk));
        prevWndProc_ = static_cast<uintptr_t> (prev);
        syncCheckedMode (PinkXP::getBackdropMode());
       #else
        juce::ignoreUnused (topLevelWindow);
       #endif
    }

    void uninstall() noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ != 0)
        {
            HWND hwnd = reinterpret_cast<HWND> (hwnd_);
            if (::IsWindow (hwnd))
            {
                if (prevWndProc_ != 0
                    && ::GetWindowLongPtrW (hwnd, GWLP_WNDPROC)
                           == reinterpret_cast<LONG_PTR> (&WindowSystemBackdropMenuGuard::wndProcThunk))
                {
                    ::SetWindowLongPtrW (hwnd, GWLP_WNDPROC, static_cast<LONG_PTR> (prevWndProc_));
                }
                ::RemovePropW (hwnd, kPropSelf);
                if (HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE))
                {
                    ::DeleteMenu (sysMenu, kCmdNormal,       MF_BYCOMMAND);
                    ::DeleteMenu (sysMenu, kCmdGreenScreen,  MF_BYCOMMAND);
                    ::DeleteMenu (sysMenu, kCmdTransparent,  MF_BYCOMMAND);
                    ::DeleteMenu (sysMenu, kCmdClickThrough, MF_BYCOMMAND);
                    if (sepInserted_)
                    {
                        const int cnt = ::GetMenuItemCount (sysMenu);
                        if (cnt > 0)
                        {
                            MENUITEMINFOW mii {};
                            mii.cbSize = sizeof (mii);
                            mii.fMask  = MIIM_FTYPE;
                            if (::GetMenuItemInfoW (sysMenu, (UINT) (cnt - 1), TRUE, &mii)
                                && (mii.fType & MFT_SEPARATOR) != 0)
                                ::DeleteMenu (sysMenu, (UINT) (cnt - 1), MF_BYPOSITION);
                        }
                    }
                }
                if (addedSysMenuStyle_)
                {
                    const LONG_PTR curStyle = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
                    ::SetWindowLongPtrW (hwnd, GWL_STYLE, curStyle & ~((LONG_PTR) WS_SYSMENU));
                }
            }
        }
        hwnd_              = 0;
        prevWndProc_       = 0;
        sepInserted_       = false;
        addedSysMenuStyle_ = false;
       #endif
        onSelect_ = nullptr;
    }

    void syncCheckedMode (PinkXP::BackdropMode mode) noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ == 0)
            return;
        HWND hwnd = reinterpret_cast<HWND> (hwnd_);
        if (! ::IsWindow (hwnd))
            return;
        if (HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE))
        {
            ::CheckMenuItem (sysMenu, kCmdNormal,       MF_BYCOMMAND | (mode == PinkXP::BackdropMode::normal                  ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem (sysMenu, kCmdGreenScreen,  MF_BYCOMMAND | (mode == PinkXP::BackdropMode::greenScreen             ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem (sysMenu, kCmdTransparent,  MF_BYCOMMAND | (mode == PinkXP::BackdropMode::transparent             ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem (sysMenu, kCmdClickThrough, MF_BYCOMMAND | (mode == PinkXP::BackdropMode::transparentClickThrough ? MF_CHECKED : MF_UNCHECKED));
        }
       #else
        juce::ignoreUnused (mode);
       #endif
    }

    void refreshLabels() noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ == 0)
            return;
        HWND hwnd = reinterpret_cast<HWND> (hwnd_);
        if (! ::IsWindow (hwnd))
            return;
        if (HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE))
        {
            const auto updateLabel = [sysMenu] (UINT id, const char* key)
            {
                const juce::String text = y2k::tr (key);
                MENUITEMINFOW mii {};
                mii.cbSize     = sizeof (mii);
                mii.fMask      = MIIM_STRING;
                mii.dwTypeData = const_cast<LPWSTR> (text.toWideCharPointer());
                ::SetMenuItemInfoW (sysMenu, id, FALSE, &mii);
            };
            updateLabel (kCmdNormal,       "Normal Backdrop");
            updateLabel (kCmdGreenScreen,  "Green Screen (#00FF00)");
            updateLabel (kCmdTransparent,  "Transparent Backdrop");
            updateLabel (kCmdClickThrough, "Transparent Click-Through");
            syncCheckedMode (PinkXP::getBackdropMode());
        }
       #endif
    }

    bool isAttached() const noexcept { return hwnd_ != 0; }

private:
   #if JUCE_WINDOWS
    static constexpr const wchar_t* kPropSelf = L"Y2K_SysBackdropMenuGuard_Self";

    void installMenuItems (HWND hwnd) noexcept
    {
        HMENU sysMenu = ::GetSystemMenu (hwnd, FALSE);
        if (sysMenu == nullptr)
            return;

        // Keep native Win32 maximize disabled on borderless Y2KMainWindow so PopupMenus are never occluded
        ::DeleteMenu (sysMenu, SC_MAXIMIZE, MF_BYCOMMAND);

        // Avoid duplicate insertion if re-attached
        ::DeleteMenu (sysMenu, kCmdNormal,       MF_BYCOMMAND);
        ::DeleteMenu (sysMenu, kCmdGreenScreen,  MF_BYCOMMAND);
        ::DeleteMenu (sysMenu, kCmdTransparent,  MF_BYCOMMAND);
        ::DeleteMenu (sysMenu, kCmdClickThrough, MF_BYCOMMAND);

        sepInserted_ = (::AppendMenuW (sysMenu, MF_SEPARATOR, 0, nullptr) != 0);
        ::AppendMenuW (sysMenu, MF_STRING, kCmdNormal,       y2k::tr ("Normal Backdrop").toWideCharPointer());
        ::AppendMenuW (sysMenu, MF_STRING, kCmdGreenScreen,  y2k::tr ("Green Screen (#00FF00)").toWideCharPointer());
        ::AppendMenuW (sysMenu, MF_STRING, kCmdTransparent,  y2k::tr ("Transparent Backdrop").toWideCharPointer());
        ::AppendMenuW (sysMenu, MF_STRING, kCmdClickThrough, y2k::tr ("Transparent Click-Through").toWideCharPointer());
    }

    static LRESULT CALLBACK wndProcThunk (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        auto* self = static_cast<WindowSystemBackdropMenuGuard*> (::GetPropW (hwnd, kPropSelf));
        if (self == nullptr)
            return ::DefWindowProcW (hwnd, msg, wParam, lParam);

        WNDPROC orig = reinterpret_cast<WNDPROC> (self->prevWndProc_);

        if (msg == WM_SYSCOMMAND)
        {
            const UINT cmd = static_cast<UINT> (wParam & 0xFFF0u);
            if (cmd == SC_MAXIMIZE)
                return 0;

            std::optional<PinkXP::BackdropMode> chosen;
            if (cmd == kCmdNormal)            chosen = PinkXP::BackdropMode::normal;
            else if (cmd == kCmdGreenScreen)  chosen = PinkXP::BackdropMode::greenScreen;
            else if (cmd == kCmdTransparent)  chosen = PinkXP::BackdropMode::transparent;
            else if (cmd == kCmdClickThrough) chosen = PinkXP::BackdropMode::transparentClickThrough;

            if (chosen.has_value())
            {
                const auto mode = *chosen;
                auto cb = self->onSelect_;
                if (cb)
                    juce::MessageManager::callAsync ([cb = std::move (cb), mode] { cb (mode); });
                return 0;
            }
        }
        else if (msg == WM_NCDESTROY)
        {
            if (orig != nullptr)
                ::SetWindowLongPtrW (hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR> (orig));
            ::RemovePropW (hwnd, kPropSelf);
            self->hwnd_              = 0;
            self->prevWndProc_       = 0;
            self->sepInserted_       = false;
            self->addedSysMenuStyle_ = false;
            return orig != nullptr ? ::CallWindowProcW (orig, hwnd, msg, wParam, lParam)
                                   : ::DefWindowProcW (hwnd, msg, wParam, lParam);
        }

        return orig != nullptr ? ::CallWindowProcW (orig, hwnd, msg, wParam, lParam)
                               : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    bool sepInserted_       = false;
    bool addedSysMenuStyle_ = false;
   #endif

    uintptr_t hwnd_        = 0;
    uintptr_t prevWndProc_ = 0;
    std::function<void (PinkXP::BackdropMode)> onSelect_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowSystemBackdropMenuGuard)
};

} // namespace y2k::standalone
