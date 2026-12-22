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
 #include <shlobj.h>
 #include <propkey.h>
 #include <objbase.h>
#endif

#include "source/standalone/TaskbarBackdropIntegration.h"

#if JUCE_WINDOWS
namespace juce
{
    extern HWND juce_messageWindowHandle;
}
#endif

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
                    JumpListTaskLaunchSpec launch;
                    const juce::String*    title;
                };
                const juce::String fallbackWallpaperTitle ("Wallpaper Mode (Desktop Background)");
                const juce::String* wpTitle = labels.wallpaperTitle.isNotEmpty()
                                                  ? &labels.wallpaperTitle
                                                  : &fallbackWallpaperTitle;
                const TaskEntry entries[5] = {
                    { buildJumpListTaskLaunchSpec (exeFile, PinkXP::BackdropMode::normal,                  isSteamBuild), &labels.normalTitle },
                    { buildJumpListTaskLaunchSpec (exeFile, PinkXP::BackdropMode::greenScreen,             isSteamBuild), &labels.greenTitle },
                    { buildJumpListTaskLaunchSpec (exeFile, PinkXP::BackdropMode::transparent,             isSteamBuild), &labels.transparentTitle },
                    { buildJumpListTaskLaunchSpec (exeFile, PinkXP::BackdropMode::transparentClickThrough, isSteamBuild), &labels.clickThroughTitle },
                    { buildJumpListWallpaperTaskLaunchSpec (exeFile,                                       isSteamBuild), wpTitle }
                };

                int added = 0;
                for (const auto& entry : entries)
                {
                    IShellLinkW* psl = nullptr;
                    if (SUCCEEDED (::CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                                       IID_PPV_ARGS (&psl))) && psl != nullptr)
                    {
                        const auto& launch = entry.launch;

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

bool createWindowsDirectShortcutLnk (const juce::File& lnkFile,
                                     const juce::File& exeFile,
                                     const juce::String& arguments,
                                     const juce::String& description,
                                     bool allowOsShellMutation)
{
    if (! allowOsShellMutation || ! exeFile.existsAsFile())
        return false;

   #if JUCE_WINDOWS
    const auto parentDir = lnkFile.getParentDirectory();
    if (! parentDir.isDirectory())
        return false;

    const HRESULT hrInit = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
    const bool didInitCom = SUCCEEDED (hrInit);
    if (FAILED (hrInit) && hrInit != RPC_E_CHANGED_MODE)
        return false;

    bool ok = false;
    IShellLinkW* psl = nullptr;
    if (SUCCEEDED (::CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS (&psl))) && psl != nullptr)
    {
        const auto exePath = exeFile.getFullPathName();
        const auto workDir = exeFile.getParentDirectory().getFullPathName();
        psl->SetPath (exePath.toWideCharPointer());
        psl->SetWorkingDirectory (workDir.toWideCharPointer());
        if (arguments.isNotEmpty())
            psl->SetArguments (arguments.toWideCharPointer());
        psl->SetIconLocation (exePath.toWideCharPointer(), 0);
        if (description.isNotEmpty())
            psl->SetDescription (description.toWideCharPointer());

        IPersistFile* ppf = nullptr;
        if (SUCCEEDED (psl->QueryInterface (IID_PPV_ARGS (&ppf))) && ppf != nullptr)
        {
            if (SUCCEEDED (ppf->Save (lnkFile.getFullPathName().toWideCharPointer(), TRUE)))
                ok = lnkFile.existsAsFile() && lnkFile.getSize() > 0;
            ppf->Release();
        }
        psl->Release();
    }

    if (didInitCom)
        ::CoUninitialize();
    return ok;
   #else
    juce::ignoreUnused (lnkFile, arguments, description);
    return false;
   #endif
}

int replaceSteamUrlShortcutsInDirectory (const juce::File& directory,
                                         const juce::File& exeFile,
                                         unsigned int targetAppId,
                                         bool allowOsShellMutation)
{
    if (! allowOsShellMutation || targetAppId == 0u || ! directory.isDirectory() || ! exeFile.existsAsFile())
        return 0;

   #if JUCE_WINDOWS
    int replaced = 0;
    const auto urlFiles = directory.findChildFiles (juce::File::findFiles, false, "*.url");
    for (const auto& urlFile : urlFiles)
    {
        const auto fileSize = urlFile.getSize();
        if (fileSize <= 0 || fileSize > 65536)
            continue;

        const auto content = urlFile.loadFileAsString();
        if (! isSteamAppUrlShortcutContent (content, targetAppId))
            continue;

        const auto lnkFile = urlFile.withFileExtension (".lnk");
        if (! createWindowsDirectShortcutLnk (lnkFile, exeFile, {}, "Y2Kmeter", allowOsShellMutation))
            continue;

        urlFile.setReadOnly (false);
        if (urlFile.deleteFile())
            ++replaced;
    }

    if (replaced > 0)
    {
        ::SHChangeNotify (SHCNE_UPDATEDIR,
                          SHCNF_PATHW | SHCNF_FLUSHNOWAIT,
                          directory.getFullPathName().toWideCharPointer(),
                          nullptr);
    }

    return replaced;
   #else
    juce::ignoreUnused (directory, exeFile, targetAppId, allowOsShellMutation);
    return 0;
   #endif
}

int replaceDefaultWindowsSteamShortcuts (const juce::File& exeFile,
                                         unsigned int targetAppId,
                                         bool allowOsShellMutation)
{
    if (! allowOsShellMutation || targetAppId == 0u || ! exeFile.existsAsFile())
        return 0;

   #if JUCE_WINDOWS
    juce::Array<juce::File> candidateDirs;
    auto addUniqueDir = [&candidateDirs] (const juce::File& dir)
    {
        if (! dir.isDirectory())
            return;
        const auto norm = dir.getFullPathName().toLowerCase();
        for (const auto& existing : candidateDirs)
            if (existing.getFullPathName().toLowerCase() == norm)
                return;
        candidateDirs.add (dir);
    };

    addUniqueDir (juce::File::getSpecialLocation (juce::File::userDesktopDirectory));
    addUniqueDir (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                      .getChildFile ("Microsoft")
                      .getChildFile ("Windows")
                      .getChildFile ("Start Menu")
                      .getChildFile ("Programs")
                      .getChildFile ("Steam"));

    int totalReplaced = 0;
    for (const auto& dir : candidateDirs)
        totalReplaced += replaceSteamUrlShortcutsInDirectory (dir, exeFile, targetAppId, allowOsShellMutation);
    return totalReplaced;
   #else
    juce::ignoreUnused (exeFile, targetAppId, allowOsShellMutation);
    return 0;
   #endif
}

void* getWindowsJuceMessageWindowHandle() noexcept
{
   #if JUCE_WINDOWS
    return reinterpret_cast<void*> (juce::juce_messageWindowHandle);
   #else
    return nullptr;
   #endif
}

bool isWindowsJuceMessageWindowAlive() noexcept
{
   #if JUCE_WINDOWS
    HWND hwnd = juce::juce_messageWindowHandle;
    return hwnd != nullptr && ::IsWindow (hwnd) != FALSE;
   #else
    return true;
   #endif
}

juce::String getWindowsForegroundProcessExeName() noexcept
{
   #if JUCE_WINDOWS
    HWND fg = ::GetForegroundWindow();
    if (fg == nullptr)
        return {};

    DWORD pid = 0;
    ::GetWindowThreadProcessId (fg, &pid);
    if (pid == 0)
        return {};

    HANDLE proc = ::OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc == nullptr)
        return {};

    wchar_t pathBuf[MAX_PATH * 4] {};
    DWORD len = static_cast<DWORD> (sizeof (pathBuf) / sizeof (pathBuf[0]));
    const BOOL ok = ::QueryFullProcessImageNameW (proc, 0, pathBuf, &len);
    ::CloseHandle (proc);
    if (! ok || len == 0)
        return {};

    const juce::String fullPath (pathBuf, static_cast<size_t> (len));
    const int slash = juce::jmax (fullPath.lastIndexOfChar ('\\'), fullPath.lastIndexOfChar ('/'));
    return (slash >= 0 ? fullPath.substring (slash + 1) : fullPath).trim().toLowerCase();
   #else
    return {};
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
