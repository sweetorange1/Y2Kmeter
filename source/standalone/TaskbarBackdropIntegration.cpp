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

bool registerWindowsTaskbarJumpList (const juce::File& exeFile,
                                     bool allowOsShellMutation)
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
                const auto exeWide = exeFile.getFullPathName().toWideCharPointer();

                struct TaskSpec
                {
                    PinkXP::BackdropMode mode;
                    const char*          labelKey;
                    const char*          arg;
                };
                static constexpr TaskSpec kTasks[4] = {
                    { PinkXP::BackdropMode::normal,                  "Normal Backdrop",           "--backdrop=normal" },
                    { PinkXP::BackdropMode::greenScreen,             "Green Screen (#00FF00)",    "--backdrop=green" },
                    { PinkXP::BackdropMode::transparent,             "Transparent Backdrop",      "--backdrop=transparent" },
                    { PinkXP::BackdropMode::transparentClickThrough, "Transparent Click-Through", "--backdrop=clickthrough" }
                };

                int added = 0;
                for (const auto& spec : kTasks)
                {
                    IShellLinkW* psl = nullptr;
                    if (SUCCEEDED (::CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                                       IID_PPV_ARGS (&psl))) && psl != nullptr)
                    {
                        psl->SetPath (exeWide);
                        const juce::String argStr (spec.arg);
                        psl->SetArguments (argStr.toWideCharPointer());
                        psl->SetIconLocation (exeWide, 0);

                        const juce::String title = y2k::tr (spec.labelKey);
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
                        const juce::String catName = y2k::tr ("Backdrop Mode");
                        const HRESULT hrCat = pcdl->AppendCategory (catName.toWideCharPointer(), poa);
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
    juce::ignoreUnused (exeFile, allowOsShellMutation);
    return false;
   #endif
}

} // namespace y2k::standalone
