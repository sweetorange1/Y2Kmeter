#pragma once

// ==========================================================
// WinStickDesktopIcons.h
//   Windows Stick (AppBar) desktop icon position snapshot,
//   persistent crash-recovery journal, deterministic ABM_REMOVE
//   teardown (quit / tray / backdrop switch / OS shutdown),
//   and 2-pass collision-free IFolderView2 icon restoration.
//
//    Pure C++17 core (y2k::stickicons) compiles without Win32 or
//   JUCE when Y2K_STICKICONS_NO_WIN32 is defined, enabling fast
//   deterministic state-machine & Explorer-reflow unit tests.
// ==========================================================

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace y2k::stickicons
{

struct RectPx
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    constexpr bool isEmpty() const noexcept { return w <= 0 || h <= 0; }
    constexpr int  right()   const noexcept { return x + w; }
    constexpr int  bottom()  const noexcept { return y + h; }

    constexpr bool operator== (const RectPx& o) const noexcept
    {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }
    constexpr bool operator!= (const RectPx& o) const noexcept { return ! (*this == o); }
};

constexpr bool rectNear (const RectPx& a, const RectPx& b, int tolPx) noexcept
{
    const auto absDiff = [] (int u, int v) noexcept { return (u >= v) ? (u - v) : (v - u); };
    return absDiff (a.x, b.x) <= tolPx
        && absDiff (a.y, b.y) <= tolPx
        && absDiff (a.w, b.w) <= tolPx
        && absDiff (a.h, b.h) <= tolPx;
}

struct DesktopIconEntry
{
    std::string key; // Canonical SHGDN_FORPARSING identity (unique file path or ::{CLSID})
    int         x = 0;
    int         y = 0;

    bool operator== (const DesktopIconEntry& o) const noexcept
    {
        return key == o.key && x == o.x && y == o.y;
    }
};

struct DesktopMetrics
{
    RectPx virtualScreen {};
    RectPx defViewRect {};
    RectPx monitorWork {};
    bool   autoArrangeEnabled = false;
};

struct DesktopIconSnapshot
{
    int                           version         = 1;
    std::int64_t                  capturedEpochMs = 0;
    DesktopMetrics                metrics {};
    std::vector<DesktopIconEntry> icons;

    bool isValid() const noexcept
    {
        return version == 1 && (metrics.autoArrangeEnabled || ! icons.empty());
    }
};

struct RestoreStats
{
    bool comAvailable       = false;
    bool autoArrangeSkipped = false;
    int  matchedCount       = 0;
    int  alreadyAligned     = 0;
    int  movedPass1         = 0;
    int  movedPass2         = 0;
    int  unresolvedCount    = 0;

    bool succeededCleanly() const noexcept
    {
        if (! comAvailable)
            return false;
        if (autoArrangeSkipped || matchedCount == 0)
            return true;
        return unresolvedCount == 0;
    }
};

// JSON serialization for crash-safe local journal (%APPDATA%\Y2Kmeter\Y2Kmeter.stick_icons.json)
std::string serializeSnapshotToJson (const DesktopIconSnapshot& snapshot);
bool        deserializeSnapshotFromJson (std::string_view json, DesktopIconSnapshot& outSnapshot);

// Checks whether Explorer has finished processing SPI_SETWORKAREA after ABM_REMOVE:
//   - If monitor topology changed significantly, do not stall waiting for old dimensions.
//   - Otherwise wait until both monitorWork and SHELLDLL_DefView rect return to pre-Stick bounds.
bool areMetricsRestoredAfterUndock (const DesktopMetrics& baseline,
                                    const DesktopMetrics& current,
                                    int tolerancePx = 6) noexcept;

// Sweep ordering to avoid FWF_SNAPTOGRID squatter collisions during batch SelectAndPositionItems:
//   Pass 1 (reversePass=false): top-to-bottom, left-to-right (ideal after ABE_TOP / ABE_LEFT).
//   Pass 2 (reversePass=true) : bottom-to-top, right-to-left (clears any opposite-direction chains).
std::vector<std::size_t> planRestoreOrder (const std::vector<DesktopIconEntry>& entries,
                                           bool reversePass);

// Abstract OS Shell backend (Win32 IShellWindows/IFolderView2 in production, mock in unit tests)
class IDesktopIconBackend
{
public:
    virtual ~IDesktopIconBackend() = default;

    virtual bool captureCurrentDesktop (void* targetWindowHwnd, DesktopIconSnapshot& outSnapshot) = 0;
    virtual bool queryCurrentMetrics (void* targetWindowHwnd, DesktopMetrics& outMetrics) = 0;
    virtual RestoreStats restoreDesktopIcons (const DesktopIconSnapshot& snapshot) = 0;
    virtual bool removeAppBar (void* hwnd) = 0;
    virtual void sleepMilliseconds (int ms) = 0;
};

// Abstract local journal store (atomic file store in production, in-memory store in unit tests)
class IDiskJournalStore
{
public:
    virtual ~IDiskJournalStore() = default;

    virtual bool load (DesktopIconSnapshot& outSnapshot) = 0;
    virtual bool save (const DesktopIconSnapshot& snapshot) = 0;
    virtual void clear() = 0;
};

// ==========================================================
// StickDesktopIconCoordinator
//   Unified state machine governing all Stick AppBar & Desktop Icon
//   lifecycle transitions:
//     1. Normal enterStickMode / restoreSavedStickSession
//     2. Edge switching (setStickEdge) & thickness resize (redock)
//     3. Backdrop opaque <-> transparent switching
//     4. Main window hide-to-tray & restore-from-tray
//     5. Direct application quit (requestRealQuit / shutdown / ~Editor)
//     6. Windows OS logoff / shutdown / restart (WM_QUERYENDSESSION)
//     7. Post-crash / Task-Manager-kill startup journal recovery
// ==========================================================
class StickDesktopIconCoordinator
{
public:
    StickDesktopIconCoordinator (IDesktopIconBackend& backend, IDiskJournalStore& journal) noexcept;

    // Call once during startup before restoreSavedStickSession():
    //   - If a journal from an unclean shutdown/crash exists:
    //       * When willDockOnStartup == false (normal mode or starting hidden in tray),
    //         immediately restores desktop icons and clears the journal on clean restore.
    //       * When willDockOnStartup == true, locks the loaded pre-crash snapshot so the
    //         upcoming restoreSavedStickSession() dock will NOT overwrite it with scrambled icons.
    void recoverPendingJournalOnStartup (void* mainWindowHwnd, bool willDockOnStartup);

    // Call right BEFORE registering/updating AppBar work-area reservation (ABM_NEW / ABM_SETPOS).
    // Captures and persists the clean desktop icon snapshot ONLY if no active un-restored snapshot
    // is currently held (preserving the original pre-Stick layout across resizes & edge switches).
    void onBeforeAppBarReserve (void* hwnd);

    // Call immediately after ABM_SETPOS succeeds.
    void onAppBarReserveCommitted (void* hwnd) noexcept;

    // Call if y2kAppBarDock failed after onBeforeAppBarReserve().
    void onAppBarReserveFailed();

    // Call when temporarily undocking AppBar with immediate intent to re-dock
    // (e.g. setStickEdge measuring clean rcWork, or peer rebuild).
    // Sends ABM_REMOVE while keeping the original pre-Stick snapshot locked!
    void undockTemporarilyForRedock (void* explicitHwnd = nullptr);

    // Call whenever an AppBar work-area reservation session ends:
    //   - exitStickMode()
    //   - setMainWindowTrayState(true)
    //   - switching Stick backdrop to Transparent overlay (reserveWorkArea=false)
    //   - application exit / shutdown / ~Editor (synchronousForExit=true)
    //   - WM_QUERYENDSESSION / WM_ENDSESSION (synchronousForExit=true, isOsSessionEnding=true)
    // Returns true if icons were restored (or no snapshot needed restoration).
    bool releaseAppBarAndRestoreIcons (void* explicitHwnd,
                                       bool synchronousForExit,
                                       bool isOsSessionEnding = false);

    // Call from UI delayed timer (e.g. +160ms and +420ms after live undock) to catch any late
    // Explorer WM_SETTINGCHANGE reflow. On finalPass=true, clears snapshot & journal when clean.
    void runDelayedRestoreVerification (void* referenceHwnd, bool finalPass);

    bool                     isAppBarReserved()  const noexcept { return appBarReserved_; }
    void*                    getReservedHwnd()   const noexcept { return reservedHwnd_; }
    bool                     hasActiveSnapshot() const noexcept { return hasActiveSnapshot_; }
    std::uint64_t            generation()        const noexcept { return generation_; }
    const DesktopIconSnapshot& activeSnapshot()  const noexcept { return activeSnapshot_; }

private:
    bool waitForWorkAreaExpansion (void* referenceHwnd, int maxWaitMs, int pollStepMs);

    IDesktopIconBackend& backend_;
    IDiskJournalStore&   journal_;

    bool                appBarReserved_               = false;
    void*               reservedHwnd_                 = nullptr;
    bool                hasActiveSnapshot_            = false;
    bool                preserveJournalOnFail_        = false;
    bool                wasReservedBeforeTempUndock_  = false;
    std::uint64_t       generation_                   = 0;
    DesktopIconSnapshot activeSnapshot_ {};
};

#if defined(_WIN32) && ! defined(Y2K_STICKICONS_NO_WIN32)

// ==========================================================
// WinStickAppBarController
//   Production Win32 controller wiring StickDesktopIconCoordinator
//   to IShellWindows/IFolderView2, %APPDATA%\Y2Kmeter local journal,
//   SHAppBarMessage, and HWND SetWindowSubclass (WM_QUERYENDSESSION /
//   WM_ENDSESSION / WM_DESTROY).
// ==========================================================
class WinStickAppBarController
{
public:
    using DelayedTimerScheduler = std::function<void (int delayMs, std::function<void()> task)>;

    explicit WinStickAppBarController (std::wstring journalFilePath = {},
                                       DelayedTimerScheduler timerScheduler = {});
    ~WinStickAppBarController();

    WinStickAppBarController (const WinStickAppBarController&)            = delete;
    WinStickAppBarController& operator= (const WinStickAppBarController&) = delete;

    static std::wstring defaultLocalJournalFilePath();

    void setDelayedTimerScheduler (DelayedTimerScheduler scheduler);

    // Startup crash/kill journal check (safe before or after HWND creation)
    void recoverPendingJournalOnStartup (void* mainWindowHwnd, bool willDockOnStartup);

    // Full AppBar dock (edge: 0=top, 1=bottom, 2=left, 3=right).
    // Automatically snapshots desktop icons before first reservation, registers ABM_NEW/QUERYPOS/SETPOS,
    // moves HWND to docked physical rect, and attaches WM_QUERYENDSESSION/WM_DESTROY subclass guard.
    bool dockAppBar (void* hwnd, int stickEdge, RectPx* outDockedRectPx = nullptr);

    // Temporary ABM_REMOVE while keeping pre-Stick icon snapshot alive (edge switch / peer rebuild).
    void undockTemporarilyForRedock (void* hwnd = nullptr);

    // Release AppBar (if reserved) and restore desktop icons to pre-Stick positions.
    bool releaseAppBarAndRestoreIcons (void* hwnd = nullptr,
                                       bool synchronousForExit = false,
                                       bool isOsSessionEnding = false);

    bool isAppBarReserved() const noexcept;
    bool hasActiveSnapshot() const noexcept;

    // Read-only diagnostic helper: captures current live desktop icons without modifying anything.
    static bool probeLiveDesktopSnapshotReadOnly (DesktopIconSnapshot& outSnapshot);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

#endif // _WIN32 && !Y2K_STICKICONS_NO_WIN32

} // namespace y2k::stickicons
