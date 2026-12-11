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
    juce::String resolveSystemRundll32Path()
    {
        wchar_t sysDir[MAX_PATH] {};
        const UINT len = ::GetSystemDirectoryW (sysDir, MAX_PATH);
        if (len > 0 && len < MAX_PATH)
            return juce::String (sysDir) + "\\rundll32.exe";
        return "rundll32.exe";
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
                const juce::String rundllPath = isSteamBuild ? resolveSystemRundll32Path() : juce::String{};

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
                        const juce::String resolvedTarget = (isSteamBuild && launch.targetPath.equalsIgnoreCase ("rundll32.exe"))
                                                                ? rundllPath
                                                                : launch.targetPath;

                        psl->SetPath (resolvedTarget.toWideCharPointer());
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
                        const HRESULT hrCat = pcdl->AppendCategory (labels.categoryTitle.toWideCharPointer(), poa);
                        if (SUCCEEDED (hrCat) && SUCCEEDED (pcdl->CommitList()))
                            ok = true;
                        else if (SUCCEEDED (pcdl->AddUserTasks (poa)) && SUCCEEDED (pcdl->CommitList()))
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

} // namespace y2k::standalone
