#pragma once

// ==========================================================
// source/standalone/TaskbarBackdropIntegration.h
//   Windows Taskbar Icon Right-Click 4-Backdrop Integration +
//   Cross-platform CLI Arg Parsers (--backdrop=, --test-review-banner, --clear-jumplist)
//
//   1) Pure C++ CLI parsers & builders (100% hermetic unit-testable, zero OS side effects):
//      - parseBackdropCliArg(commandLine):
//          --backdrop=normal | green | transparent | clickthrough (handles optional trailing '/')
//      - hasTestReviewBannerCliArg(commandLine) / hasClearJumpListCliArg(commandLine)
//      - buildSteamJumpListBackdropUri(mode) -> "steam://run/4972120//--backdrop=<mode>/"
//      - buildJumpListTaskLaunchSpec(exeFile, mode, isSteamBuild)
//      - computeJumpListSignature(exePath, langCode, isSteamBuild)
//   2) Windows Taskbar Jump List (ICustomDestinationList / IShellLinkW / IPropertyStore):
//      - Deferred off-UI-thread via single joinable TaskbarJumpListWorker (ZERO .detach()!),
//        skipped completely when computeJumpListSignature matches persisted ui.jumpListSignature.
//      - Calls AddUserTasks directly (AppendCategory fails with DESTS_E_NO_MATCHING_ASSOC_HANDLER
//        for .exe IShellLinkW items on Win10/11).
//      - Cleared on uninstall via Y2Kmeter.exe --clear-jumplist -> DeleteList(nullptr).
//      - BOTH Steam and non-Steam Jump List tasks launch exeFile directly with --backdrop=<mode>:
//        * Running instance: hits JUCE MultipleInstanceHandler BEFORE initialise()/steam::restartRequested()
//          and forwards directly to anotherInstanceStarted() via WM_COPYDATA (UIPI-allowed).
//        * Steam cold start: saves 1-shot ui.pendingCliBackdrop before quitting for Steam relaunch.
//      - Strictly gated by allowOsShellMutation so headless/CTest runs NEVER touch Shell!
//   3) Windows Window System Menu (GetSystemMenu + WM_SYSCOMMAND) Guard:
//      - Uses comctl32.dll SetWindowSubclass / DefSubclassProc / RemoveWindowSubclass
//        (dynamic GetProcAddress, zero extra link libs, subclass ID 0x59324B4D 'Y2KM')
//        so out-of-order uninstall alongside AlwaysAboveMainGuard NEVER breaks the WndProc chain.
// ==========================================================

#include <juce_gui_basics/juce_gui_basics.h>
#include "../i18n/I18nTranslate.h"
#include "../ui/PinkXPStyle.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cwchar>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::standalone
{

inline constexpr const char* kKeyJumpListSignature = "ui.jumpListSignature";
inline constexpr const char* kKeyPendingCliBackdrop = "ui.pendingCliBackdrop";
inline constexpr const char* kClearJumpListFlag    = "--clear-jumplist";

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
            val = tok.substring (11).unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
        }
        else if (tok.equalsIgnoreCase ("--backdrop") && i + 1 < tokens.size())
        {
            val = tokens[i + 1].unquoted().trim().trimCharactersAtEnd ("/").toLowerCase();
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

inline bool hasTestShareCardCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.equalsIgnoreCase ("--test-share-card")
            || tok.equalsIgnoreCase ("--preview-share-card"))
            return true;
    }
    return false;
}

inline bool hasTestExportVideoCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.equalsIgnoreCase ("--test-export-video")
            || tok.equalsIgnoreCase ("--preview-export-video"))
            return true;
    }
    return false;
}

inline juce::String extractTestExportVideoOutDirCliArg (const juce::String& commandLine)
{
    static constexpr const char* kPrefix = "--test-export-video-out=";
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        const auto tok = raw.unquoted().trim();
        if (tok.startsWithIgnoreCase (kPrefix))
            return tok.substring ((int) std::strlen (kPrefix)).unquoted().trim();
    }
    return {};
}

inline bool hasClearJumpListCliArg (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    for (const auto& raw : tokens)
    {
        if (raw.unquoted().trim().equalsIgnoreCase (kClearJumpListFlag))
            return true;
    }
    return false;
}

// 1-shot Steam cold-start handoff: when Y2Kmeter.exe --backdrop=<mode> is launched directly
// on a Steam build while not yet running, steam::restartRequested() quits this process so Steam
// can relaunch it. Persist ui.pendingCliBackdrop before quitting, then consume & clear once.
inline void persistPendingCliBackdrop (juce::PropertiesFile& settings,
                                       PinkXP::BackdropMode mode)
{
    settings.setValue (kKeyPendingCliBackdrop, backdropModeToCliValue (mode));
    settings.saveIfNeeded();
}

inline std::optional<PinkXP::BackdropMode> consumePendingCliBackdrop (juce::PropertiesFile& settings)
{
    const bool hadKey = settings.containsKey (kKeyPendingCliBackdrop);
    const auto raw    = settings.getValue (kKeyPendingCliBackdrop, {}).trim();
    if (hadKey)
    {
        settings.removeValue (kKeyPendingCliBackdrop);
        settings.saveIfNeeded();
    }
    if (raw.isEmpty())
        return std::nullopt;
    return parseBackdropCliArg ("--backdrop=" + raw);
}

// 兼容保留：Steam URI 拼装工具函数
inline juce::String buildSteamJumpListBackdropUri (PinkXP::BackdropMode mode)
{
    return "steam://run/4972120//--backdrop=" + backdropModeToCliValue (mode) + "/";
}

struct JumpListTaskLaunchSpec
{
    juce::String targetPath;
    juce::String arguments;
    juce::String iconPath;
};

// Steam 与非 Steam 构建统一直接拉起 exeFile --backdrop=<mode>：
//   · 若实例正在运行：在 initialise()/steam::restartRequested() 之前即命中 JUCE MultipleInstanceHandler，
//     直接通过 WM_COPYDATA 转发至 anotherInstanceStarted() 瞬时切换背景（不再被 Steam "已运行"拦截丢参）；
//   · 若 Steam 冷启动：initialise() 落盘 1-shot ui.pendingCliBackdrop 后退出交棒给 Steam 拉起的真实例。
inline JumpListTaskLaunchSpec buildJumpListTaskLaunchSpec (const juce::File& exeFile,
                                                           PinkXP::BackdropMode mode,
                                                           bool isSteamBuild)
{
    juce::ignoreUnused (isSteamBuild);
    JumpListTaskLaunchSpec spec;
    spec.iconPath   = exeFile.getFullPathName();
    spec.targetPath = exeFile.getFullPathName();
    spec.arguments  = "--backdrop=" + backdropModeToCliValue (mode);
    return spec;
}

// 基于 exe 路径 + 语言代码 + 构建通道计算确定性 FNV-1a 64-bit 摘要；
// 与持久化 ui.jumpListSignature 一致时完全跳过 Jump List COM 写入。
// jl_v3: 强制刷新老版本因 AppendCategory / rundll32 失效的缓存 Jump List。
inline juce::String computeJumpListSignature (const juce::String& exePath,
                                              const juce::String& languageCode,
                                              bool isSteamBuild)
{
    const juce::String payload = "jl_v3|"
                               + exePath.trim().toLowerCase() + "|"
                               + languageCode.trim().toLowerCase() + "|"
                               + (isSteamBuild ? "steam" : "web");
    uint64_t h = 14695981039346656037ull;
    const auto utf8 = payload.toRawUTF8();
    for (size_t i = 0; utf8[i] != '\0'; ++i)
    {
        h ^= static_cast<uint64_t> (static_cast<unsigned char> (utf8[i]));
        h *= 1099511628211ull;
    }
    return juce::String::toHexString (static_cast<juce::int64> (h)).paddedLeft ('0', 16);
}

inline bool shouldSkipJumpListRegistration (const juce::String& persistedSignature,
                                            const juce::String& desiredSignature) noexcept
{
    return persistedSignature.isNotEmpty()
        && desiredSignature.isNotEmpty()
        && persistedSignature == desiredSignature;
}

struct JumpListLabels
{
    juce::String categoryTitle;
    juce::String normalTitle;
    juce::String greenTitle;
    juce::String transparentTitle;
    juce::String clickThroughTitle;
};

// 必须在消息线程快照本地化文案，再交付后台线程执行 COM Shell IPC，杜绝跨线程读 i18n 映射表。
inline JumpListLabels snapshotJumpListLabelsOnMessageThread()
{
    JumpListLabels labels;
    labels.categoryTitle     = y2k::tr ("Backdrop Mode");
    labels.normalTitle       = y2k::tr ("Normal Backdrop");
    labels.greenTitle        = y2k::tr ("Green Screen (#00FF00)");
    labels.transparentTitle  = y2k::tr ("Transparent Backdrop");
    labels.clickThroughTitle = y2k::tr ("Transparent Click-Through");
    return labels;
}

// ==========================================================
// Windows Taskbar Jump List Registrar & Cleaner (strictly opt-in OS write)
//   Implemented in TaskbarBackdropIntegration.cpp so Win7+ COM Shell
//   headers (ICustomDestinationList / PKEY_Title) compile cleanly
//   without colliding with JUCE's _WIN32_WINNT=0x0600 macro.
// ==========================================================
bool registerWindowsTaskbarJumpListWithLabels (const juce::File& exeFile,
                                               const JumpListLabels& labels,
                                               bool allowOsShellMutation,
                                               bool isSteamBuild = false);

bool registerWindowsTaskbarJumpList (const juce::File& exeFile,
                                     bool allowOsShellMutation,
                                     bool isSteamBuild = false);

bool clearWindowsTaskbarJumpList (bool allowOsShellMutation);

// 允许 Explorer（中完整性）向当前进程窗口（含提权启动场景）投递 WM_COPYDATA，
// 确保 Jump List 二次拉起 exe 经由 JUCE MultipleInstanceHandler 必达 anotherInstanceStarted()。
bool allowWmCopyDataThroughUipiForWindow (void* rawHwnd) noexcept;
void allowWmCopyDataThroughUipiForCurrentProcess() noexcept;

// ==========================================================
// Off-UI-Thread Joinable Jump List Worker (ZERO .detach()!)
//   · 将 ICustomDestinationList COM IPC 移出 UI 线程，消除冷启动 / 切语言主线程卡顿；
//   · 连续快速切语言时自动合并仅保留最新一次任务；
//   · shutdown() 与析构严格唤醒并 join()，符合 L0-02A / L0-02B 零分离线程规范。
// ==========================================================
class TaskbarJumpListWorker final
{
public:
    TaskbarJumpListWorker() = default;
    ~TaskbarJumpListWorker() { shutdown(); }

    void enqueueUpdate (const juce::File& exeFile,
                        JumpListLabels labels,
                        bool allowOsShellMutation,
                        bool isSteamBuild,
                        juce::String signature,
                        std::function<void (const juce::String&)> onCommitted)
    {
        if (! allowOsShellMutation)
            return;

        std::lock_guard<std::mutex> lock (mutex_);
        if (stop_)
            return;

        pendingJob_ = Job {
            exeFile,
            std::move (labels),
            allowOsShellMutation,
            isSteamBuild,
            std::move (signature),
            std::move (onCommitted)
        };

        if (! worker_.joinable())
            worker_ = std::thread ([this] { runLoop(); });

        cv_.notify_one();
    }

    void shutdown() noexcept
    {
        {
            std::lock_guard<std::mutex> lock (mutex_);
            stop_ = true;
            pendingJob_.reset();
        }
        cv_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }

private:
    struct Job
    {
        juce::File                                exeFile;
        JumpListLabels                            labels;
        bool                                      allowOsShellMutation = false;
        bool                                      isSteamBuild         = false;
        juce::String                              signature;
        std::function<void (const juce::String&)> onCommitted;
    };

    void runLoop()
    {
        for (;;)
        {
            Job job;
            {
                std::unique_lock<std::mutex> lock (mutex_);
                cv_.wait (lock, [this] { return stop_ || pendingJob_.has_value(); });
                if (stop_)
                    break;
                job = std::move (*pendingJob_);
                pendingJob_.reset();
            }

            const bool ok = registerWindowsTaskbarJumpListWithLabels (
                job.exeFile, job.labels, job.allowOsShellMutation, job.isSteamBuild);

            bool stoppingNow = false;
            {
                std::lock_guard<std::mutex> lock (mutex_);
                stoppingNow = stop_;
            }
            if (ok && ! stoppingNow && job.onCommitted)
                job.onCommitted (job.signature);
        }
    }

    std::mutex              mutex_;
    std::condition_variable cv_;
    std::optional<Job>      pendingJob_;
    bool                    stop_ = false;
    std::thread             worker_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TaskbarJumpListWorker)
};

// ==========================================================
// Windows Window System Menu (GetSystemMenu + WM_SYSCOMMAND) Guard
//   Uses comctl32.dll SetWindowSubclass / DefSubclassProc / RemoveWindowSubclass
//   (dynamic lookup, zero extra link libs) so it composes cleanly with
//   AlwaysAboveMainGuard regardless of attach/uninstall order!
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
        attachToRawHwnd (peer->getNativeHandle(), std::move (onSelect_));
       #else
        juce::ignoreUnused (topLevelWindow);
       #endif
    }

    // 直接对原生 HWND 挂载（供生产与实机 HWND 组合单测复用）
    bool attachToRawHwnd (void* rawHwnd,
                          std::function<void (PinkXP::BackdropMode)> onSelectBackdrop)
    {
        uninstall();
        onSelect_ = std::move (onSelectBackdrop);

       #if JUCE_WINDOWS
        HWND hwnd = reinterpret_cast<HWND> (rawHwnd);
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return false;

        const auto& fns = subclassFns();
        if (! fns.valid())
            return false;

        addedSysMenuStyle_ = false;
        const LONG_PTR curStyle = ::GetWindowLongPtrW (hwnd, GWL_STYLE);
        if ((curStyle & WS_SYSMENU) == 0)
        {
            // Add WS_SYSMENU (strictly without WS_MAXIMIZEBOX / WS_CAPTION) so Windows
            // builds a live taskbar/Alt+Space system menu without enabling native Win32 maximize.
            ::SetWindowLongPtrW (hwnd, GWL_STYLE,
                                 (curStyle | (LONG_PTR) WS_SYSMENU) & ~((LONG_PTR) WS_MAXIMIZEBOX));
            ::SetWindowPos (hwnd, nullptr, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            addedSysMenuStyle_ = true;
        }
        installMenuItems (hwnd);

        if (fns.setSubclass (hwnd, &WindowSystemBackdropMenuGuard::subclassProc,
                             kSubclassId, reinterpret_cast<DWORD_PTR> (this)) == FALSE)
        {
            cleanupMenuAndStyle (hwnd);
            return false;
        }

        hwnd_ = reinterpret_cast<uintptr_t> (hwnd);
        syncCheckedMode (PinkXP::getBackdropMode());
        return true;
       #else
        juce::ignoreUnused (rawHwnd);
        return false;
       #endif
    }

    void uninstall() noexcept
    {
       #if JUCE_WINDOWS
        if (hwnd_ != 0)
        {
            HWND hwnd = reinterpret_cast<HWND> (hwnd_);
            const auto& fns = subclassFns();
            if (::IsWindow (hwnd))
            {
                if (fns.removeSubclass != nullptr)
                    fns.removeSubclass (hwnd, &WindowSystemBackdropMenuGuard::subclassProc, kSubclassId);
                cleanupMenuAndStyle (hwnd);
            }
        }
        hwnd_              = 0;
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
    static constexpr UINT_PTR kSubclassId = 0x59324B4Du; // "Y2KM" (distinct from Y2KA & Y2KP)

    using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    using SetSubclassFn    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
    using RemoveSubclassFn = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);
    using DefSubclassFn    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);

    struct SubclassFns
    {
        SetSubclassFn    setSubclass    = nullptr;
        RemoveSubclassFn removeSubclass = nullptr;
        DefSubclassFn    defSubclass    = nullptr;

        bool valid() const noexcept
        {
            return setSubclass != nullptr && removeSubclass != nullptr && defSubclass != nullptr;
        }
    };

    static const SubclassFns& subclassFns() noexcept
    {
        static const SubclassFns fns = []()
        {
            SubclassFns out;
            HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
            if (mod == nullptr)
                mod = ::LoadLibraryW (L"comctl32.dll");
            if (mod != nullptr)
            {
                out.setSubclass    = reinterpret_cast<SetSubclassFn>    (::GetProcAddress (mod, "SetWindowSubclass"));
                out.removeSubclass = reinterpret_cast<RemoveSubclassFn> (::GetProcAddress (mod, "RemoveWindowSubclass"));
                out.defSubclass    = reinterpret_cast<DefSubclassFn>    (::GetProcAddress (mod, "DefSubclassProc"));
            }
            return out;
        }();
        return fns;
    }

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

    void cleanupMenuAndStyle (HWND hwnd) noexcept
    {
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
        sepInserted_       = false;
        addedSysMenuStyle_ = false;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR subclassId, DWORD_PTR refData)
    {
        auto* self = reinterpret_cast<WindowSystemBackdropMenuGuard*> (refData);
        const auto& fns = subclassFns();

        if (self != nullptr && msg == WM_SYSCOMMAND)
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
            if (fns.removeSubclass != nullptr)
                fns.removeSubclass (hwnd, &WindowSystemBackdropMenuGuard::subclassProc, subclassId);
            if (self != nullptr)
            {
                self->hwnd_              = 0;
                self->sepInserted_       = false;
                self->addedSysMenuStyle_ = false;
            }
        }

        return (fns.defSubclass != nullptr)
                   ? fns.defSubclass (hwnd, msg, wParam, lParam)
                   : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }

    bool sepInserted_       = false;
    bool addedSysMenuStyle_ = false;
   #endif

    uintptr_t hwnd_ = 0;
    std::function<void (PinkXP::BackdropMode)> onSelect_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowSystemBackdropMenuGuard)
};

} // namespace y2k::standalone
