// ==========================================================
// source/standalone/TaskbarBackdropIntegration.cpp
//   Windows Taskbar Jump List implementation (Win7+ ICustomDestinationList).
//   Compiled in its own translation unit with _WIN32_WINNT=0x0601 /
//   NTDDI_VERSION=0x06010000 BEFORE Windows SDK headers so Win7+ Shell COM
//   interfaces are always visible regardless of JUCE's default Vista target.
// ==========================================================

#if defined(_WIN32)
 #ifndef _WIN32_WINNT
  #define _WIN32_WINNT 0x0601
 #elif _WIN32_WINNT < 0x0601
  #undef _WIN32_WINNT
  #define _WIN32_WINNT 0x0601
 #endif
 #ifndef NTDDI_VERSION
  #define NTDDI_VERSION 0x06010000
 #elif NTDDI_VERSION < 0x06010000
  #undef NTDDI_VERSION
  #define NTDDI_VERSION 0x06010000
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shobjidl.h>
 #include <propkey.h>
 #include <objbase.h>
#endif

#include "source/standalone/TaskbarBackdropIntegration.h"

namespace y2k::standalone
{

#if JUCE_WINDOWS
namespace
{
    using ChangeWindowMessageFilterExFn = BOOL (WINAPI*) (HWND, UINT, DWORD, void*);
    using ChangeWindowMessageFilterFn   = BOOL (WINAPI*) (UINT, DWORD);

    constexpr DWORD kMsgfltAllow = 1u; // MSGFLT_ALLOW (Win7+)
    constexpr DWORD kMsgfltAdd   = 1u; // MSGFLT_ADD   (Vista+)

    struct UipiFns
    {
        ChangeWindowMessageFilterExFn filterEx = nullptr;
        ChangeWindowMessageFilterFn   filter   = nullptr;
    };

    const UipiFns& getUipiFns() noexcept
    {
        static const UipiFns fns = []()
        {
            UipiFns out;
            if (HMODULE mod = ::GetModuleHandleW (L"user32.dll"))
            {
                out.filterEx = reinterpret_cast<ChangeWindowMessageFilterExFn> (
                    ::GetProcAddress (mod, "ChangeWindowMessageFilterEx"));
                out.filter   = reinterpret_cast<ChangeWindowMessageFilterFn> (
                    ::GetProcAddress (mod, "ChangeWindowMessageFilter"));
            }
            return out;
        }();
        return fns;
    }

    struct EnumProcessWindowsCtx
    {
        DWORD pid = 0;
    };

    BOOL CALLBACK enumProcessWindowForUipi (HWND hwnd, LPARAM lParam)
    {
        const auto* ctx = reinterpret_cast<const EnumProcessWindowsCtx*> (lParam);
        if (ctx == nullptr || hwnd == nullptr)
            return TRUE;

        DWORD winPid = 0;
        ::GetWindowThreadProcessId (hwnd, &winPid);
        if (winPid == ctx->pid)
            allowWmCopyDataThroughUipiForWindow (hwnd);
        return TRUE;
    }
} // namespace
#endif

bool registerWindowsTaskbarJumpListWithLabels (const juce::File& exeFile,
                                               const JumpListLabels& labels,
                                               bool allowOsShellMutation,
                                               bool isSteamBuild)
{
    if (! allowOsShellMutation || ! exeFile.existsAsFile())
        return false;

   #if JUCE_WINDOWS
    const HRESULT hrInit = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
    const bool didInitCom = SUCCEEDED (hrInit);
    if (FAILED (hrInit) && hrInit != RPC_E_CHANGED_MODE)
        return false;

    bool ok = false;
    ICustomDestinationList* pcdl = nullptr;
    if (SUCCEEDED (::CoCreateInstance (CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS (&pcdl))) && pcdl != nullptr)
    {
        UINT minSlots = 0;
        IObjectArray* poaRemoved = nullptr;
        if (SUCCEEDED (pcdl->BeginList (&minSlots, IID_PPV_ARGS (&poaRemoved))))
        {
            IObjectCollection* poc = nullptr;
            if (SUCCEEDED (::CoCreateInstance (CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS (&poc))) && poc != nullptr)
            {
                struct TaskEntry
                {
                    PinkXP::BackdropMode mode;
                    const juce::String*  title;
                };
                const TaskEntry entries[4] = {
                    { PinkXP::BackdropMode::normal,                  &labels.normalTitle },
                    { PinkXP::BackdropMode::greenScreen,             &labels.greenTitle },
                    { PinkXP::BackdropMode::transparent,             &labels.transparentTitle },
                    { PinkXP::BackdropMode::transparentClickThrough, &labels.clickThroughTitle }
                };

                int added = 0;
                for (const auto& entry : entries)
                {
                    IShellLinkW* psl = nullptr;
                    if (SUCCEEDED (::CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                                       IID_PPV_ARGS (&psl))) && psl != nullptr)
                    {
                        const auto launch = buildJumpListTaskLaunchSpec (exeFile, entry.mode, isSteamBuild);

                        psl->SetPath (launch.targetPath.toWideCharPointer());
                        psl->SetArguments (launch.arguments.toWideCharPointer());
                        psl->SetIconLocation (launch.iconPath.toWideCharPointer(), 0);

                        const juce::String& title = *entry.title;
                        psl->SetDescription (title.toWideCharPointer());

                        IPropertyStore* pps = nullptr;
                        if (SUCCEEDED (psl->QueryInterface (IID_PPV_ARGS (&pps))) && pps != nullptr)
                        {
                            const auto* wTitle = title.toWideCharPointer();
                            const size_t chars = std::wcslen (wTitle) + 1;
                            auto* coBuf = static_cast<wchar_t*> (::CoTaskMemAlloc (chars * sizeof (wchar_t)));
                            if (coBuf != nullptr)
                            {
                                std::wmemcpy (coBuf, wTitle, chars);
                                PROPVARIANT pv {};
                                pv.vt      = VT_LPWSTR;
                                pv.pwszVal = coBuf;
                                pps->SetValue (PKEY_Title, pv);
                                pps->Commit();
                                ::PropVariantClear (&pv);
                            }
                            pps->Release();
                        }

                        if (SUCCEEDED (poc->AddObject (psl)))
                            ++added;
                        psl->Release();
                    }
                }

                if (added > 0)
                {
                    IObjectArray* poa = nullptr;
                    if (SUCCEEDED (poc->QueryInterface (IID_PPV_ARGS (&poa))) && poa != nullptr)
                    {
                        // Win10/11：exe 任务必须走 AddUserTasks（AppendCategory 仅接受已注册文件扩展关联的文档，
                        // 对 .exe IShellLinkW 会返回 DESTS_E_NO_MATCHING_ASSOC_HANDLER）。
                        if (SUCCEEDED (pcdl->AddUserTasks (poa)) && SUCCEEDED (pcdl->CommitList()))
                            ok = true;
                        poa->Release();
                    }
                }
                poc->Release();
            }

            if (poaRemoved != nullptr)
                poaRemoved->Release();
        }
        pcdl->Release();
    }

    if (didInitCom)
        ::CoUninitialize();
    return ok;
   #else
    juce::ignoreUnused (exeFile, labels, allowOsShellMutation, isSteamBuild);
    return false;
   #endif
}

bool registerWindowsTaskbarJumpList (const juce::File& exeFile,
                                     bool allowOsShellMutation,
                                     bool isSteamBuild)
{
    if (! allowOsShellMutation || ! exeFile.existsAsFile())
        return false;
    return registerWindowsTaskbarJumpListWithLabels (
        exeFile,
        snapshotJumpListLabelsOnMessageThread(),
        allowOsShellMutation,
        isSteamBuild);
}

bool clearWindowsTaskbarJumpList (bool allowOsShellMutation)
{
    if (! allowOsShellMutation)
        return false;

   #if JUCE_WINDOWS
    const HRESULT hrInit = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
    const bool didInitCom = SUCCEEDED (hrInit);
    if (FAILED (hrInit) && hrInit != RPC_E_CHANGED_MODE)
        return false;

    bool ok = false;
    ICustomDestinationList* pcdl = nullptr;
    if (SUCCEEDED (::CoCreateInstance (CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS (&pcdl))) && pcdl != nullptr)
    {
        ok = SUCCEEDED (pcdl->DeleteList (nullptr));
        pcdl->Release();
    }

    if (didInitCom)
        ::CoUninitialize();
    return ok;
   #else
    return false;
   #endif
}

bool allowWmCopyDataThroughUipiForWindow (void* rawHwnd) noexcept
{
   #if JUCE_WINDOWS
    HWND hwnd = reinterpret_cast<HWND> (rawHwnd);
    if (hwnd == nullptr || ! ::IsWindow (hwnd))
        return false;

    const auto& fns = getUipiFns();
    if (fns.filterEx != nullptr)
        return fns.filterEx (hwnd, WM_COPYDATA, kMsgfltAllow, nullptr) != FALSE;
    if (fns.filter != nullptr)
        return fns.filter (WM_COPYDATA, kMsgfltAdd) != FALSE;
    return false;
   #else
    juce::ignoreUnused (rawHwnd);
    return false;
   #endif
}

void allowWmCopyDataThroughUipiForCurrentProcess() noexcept
{
   #if JUCE_WINDOWS
    const auto& fns = getUipiFns();
    if (fns.filter != nullptr)
        fns.filter (WM_COPYDATA, kMsgfltAdd);

    const DWORD currentPid = ::GetCurrentProcessId();
    EnumProcessWindowsCtx ctx { currentPid };
    ::EnumWindows (&enumProcessWindowForUipi, reinterpret_cast<LPARAM> (&ctx));

    // JUCE MultipleInstanceHandler 使用隐藏的 HWND_MESSAGE 消息窗口接收 WM_COPYDATA，
    // EnumWindows 不会遍历 HWND_MESSAGE，必须通过 FindWindowExW 显式遍历当前进程的 message-only 窗口。
    HWND msgHwnd = nullptr;
    while ((msgHwnd = ::FindWindowExW (HWND_MESSAGE, msgHwnd, nullptr, nullptr)) != nullptr)
    {
        DWORD winPid = 0;
        ::GetWindowThreadProcessId (msgHwnd, &winPid);
        if (winPid == currentPid)
            allowWmCopyDataThroughUipiForWindow (msgHwnd);
    }
   #endif
}

} // namespace y2k::standalone
