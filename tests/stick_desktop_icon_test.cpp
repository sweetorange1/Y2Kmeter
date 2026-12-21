#include "source/ui/WinStickDesktopIcons.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace
{
int gFailures = 0;
int gChecks   = 0;

void check (bool cond, const char* msg)
{
    ++gChecks;
    if (! cond)
    {
        std::printf ("FAIL: %s\n", msg);
        ++gFailures;
    }
}

using namespace y2k::stickicons;

// ==========================================================
// In-memory Disk Journal Mock
// ==========================================================
class MemoryJournalStore final : public IDiskJournalStore
{
public:
    std::string rawJson;
    int         saveCalls  = 0;
    int         clearCalls = 0;

    bool hasFile() const noexcept { return ! rawJson.empty(); }

    bool load (DesktopIconSnapshot& outSnapshot) override
    {
        if (rawJson.empty())
            return false;
        return deserializeSnapshotFromJson (rawJson, outSnapshot);
    }

    bool save (const DesktopIconSnapshot& snapshot) override
    {
        rawJson = serializeSnapshotToJson (snapshot);
        ++saveCalls;
        return ! rawJson.empty();
    }

    void clear() override
    {
        rawJson.clear();
        ++clearCalls;
    }
};

// ==========================================================
// Simulated Windows Explorer Desktop (Progman / SHELLDLL_DefView)
//   Models:
//     - Full 1920x1040 work area (40px bottom taskbar on 1920x1080)
//     - AppBar squeeze on Top / Bottom / Left / Right
//     - Explorer out-of-bounds icon eviction into first free 100x100 grid cell
//     - Async SPI_SETWORKAREA expansion delay after ABM_REMOVE
// ==========================================================
class FakeExplorerDesktopBackend final : public IDesktopIconBackend
{
public:
    RectPx fullScreen { 0, 0, 1920, 1080 };
    RectPx fullWork   { 0, 0, 1920, 1040 };
    RectPx curWork    { 0, 0, 1920, 1040 };
    RectPx curDefView { 0, 0, 1920, 1040 };

    bool                       comReachable       = true;
    bool                       autoArrange        = false;
    bool                       appBarRegistered   = false;
    void*                      registeredHwnd     = nullptr;
    int                        asyncExpandDelayMs = 0;
    int                        pendingExpandMs    = 0;
    int                        elapsedSleepMs     = 0;
    int                        removeAppBarCalls  = 0;
    int                        restoreCalls       = 0;
    std::vector<DesktopIconEntry> liveIcons;

    void seedGridLayout()
    {
        liveIcons.clear();
        // Left column: 10 rows (y = 20 .. 920)
        const char* leftNames[10] = {
            "::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", // This PC
            "::{645FF040-5081-101B-9F08-00AA002F954E}", // Recycle Bin
            "C:\\Users\\echo\\Desktop\\Steam.lnk",
            "C:\\Users\\echo\\Desktop\\DAW_Project.als",
            "C:\\Users\\echo\\Desktop\\Mix_Notes.txt",
            "C:\\Users\\echo\\Desktop\\Synth_Presets",
            "C:\\Users\\echo\\Desktop\\Reference_Track.wav",
            "C:\\Users\\echo\\Desktop\\Bottom_Tool_A.lnk",
            "C:\\Users\\echo\\Desktop\\Bottom_Tool_B.lnk",
            "C:\\Users\\echo\\Desktop\\Bottom_Archive.zip"
        };
        for (int row = 0; row < 10; ++row)
            liveIcons.push_back ({ leftNames[row], 20, 20 + row * 100 });

        // Right-side project cluster (x = 1720, 1820)
        liveIcons.push_back ({ "C:\\Users\\echo\\Desktop\\Right_Folder_1", 1720, 120 });
        liveIcons.push_back ({ "C:\\Users\\echo\\Desktop\\Right_Folder_2", 1820, 120 });
        liveIcons.push_back ({ "C:\\Users\\echo\\Desktop\\Right_Corner_Bottom", 1820, 920 });
    }

    bool isCellOccupied (int x, int y, std::size_t ignoreIdx) const
    {
        for (std::size_t i = 0; i < liveIcons.size(); ++i)
        {
            if (i == ignoreIdx)
                continue;
            if (std::abs (liveIcons[i].x - x) < 50 && std::abs (liveIcons[i].y - y) < 50)
                return true;
        }
        return false;
    }

    // Simulates Explorer's destructive SPI_SETWORKAREA reflow when Stick squeezes rcWork
    void simulateExplorerAppBarSqueeze (void* hwnd, int edge, int thicknessPx)
    {
        appBarRegistered = true;
        registeredHwnd   = hwnd;
        pendingExpandMs  = 0;

        curWork = fullWork;
        if (edge == 0) // ABE_TOP
        {
            curWork.y += thicknessPx;
            curWork.h -= thicknessPx;
        }
        else if (edge == 1) // ABE_BOTTOM
        {
            curWork.h -= thicknessPx;
        }
        else if (edge == 2) // ABE_LEFT
        {
            curWork.x += thicknessPx;
            curWork.w -= thicknessPx;
        }
        else if (edge == 3) // ABE_RIGHT
        {
            curWork.w -= thicknessPx;
        }
        curDefView = curWork;

        const int maxLocalW = curDefView.w - 60;
        const int maxLocalH = curDefView.h - 60;

        // Evict any icon now falling outside the shrunk viewport into the first free grid slot
        for (std::size_t i = 0; i < liveIcons.size(); ++i)
        {
            if (liveIcons[i].x > maxLocalW || liveIcons[i].y > maxLocalH)
            {
                bool placed = false;
                for (int col = 0; col < 18 && ! placed; ++col)
                {
                    const int cx = 20 + col * 100;
                    if (cx > maxLocalW)
                        break;
                    for (int row = 0; row < 10 && ! placed; ++row)
                    {
                        const int cy = 20 + row * 100;
                        if (cy > maxLocalH)
                            break;
                        if (! isCellOccupied (cx, cy, i))
                        {
                            liveIcons[i].x = cx;
                            liveIcons[i].y = cy;
                            placed = true;
                        }
                    }
                }
            }
        }
    }

    bool captureCurrentDesktop (void* /*targetWindowHwnd*/, DesktopIconSnapshot& outSnapshot) override
    {
        if (! comReachable)
            return false;

        outSnapshot = {};
        outSnapshot.version         = 1;
        outSnapshot.capturedEpochMs = 1766290000000LL;
        queryCurrentMetrics (nullptr, outSnapshot.metrics);
        outSnapshot.metrics.autoArrangeEnabled = autoArrange;
        if (! autoArrange)
            outSnapshot.icons = liveIcons;
        return true;
    }

    bool queryCurrentMetrics (void* /*targetWindowHwnd*/, DesktopMetrics& outMetrics) override
    {
        if (! comReachable)
            return false;
        outMetrics.virtualScreen      = fullScreen;
        outMetrics.defViewRect        = curDefView;
        outMetrics.monitorWork        = curWork;
        outMetrics.autoArrangeEnabled = autoArrange;
        return true;
    }

    RestoreStats restoreDesktopIcons (const DesktopIconSnapshot& snapshot) override
    {
        RestoreStats stats {};
        if (! comReachable)
            return stats;

        ++restoreCalls;
        stats.comAvailable = true;
        if (autoArrange || snapshot.metrics.autoArrangeEnabled)
        {
            stats.autoArrangeSkipped = true;
            return stats;
        }

        const int maxLocalW = curDefView.w - 40;
        const int maxLocalH = curDefView.h - 40;

        for (const auto& snap : snapshot.icons)
        {
            for (auto& live : liveIcons)
            {
                if (live.key == snap.key)
                {
                    ++stats.matchedCount;
                    // If SysListView32 has not expanded back yet, Explorer clamps to shrunk viewport!
                    const int clampedX = std::min (snap.x, maxLocalW);
                    const int clampedY = std::min (snap.y, maxLocalH);
                    if (std::abs (live.x - clampedX) <= 2 && std::abs (live.y - clampedY) <= 2)
                    {
                        ++stats.alreadyAligned;
                    }
                    else
                    {
                        live.x = clampedX;
                        live.y = clampedY;
                        ++stats.movedPass1;
                    }
                    if (std::abs (live.x - snap.x) > 4 || std::abs (live.y - snap.y) > 4)
                        ++stats.unresolvedCount;
                    break;
                }
            }
        }
        return stats;
    }

    bool removeAppBar (void* hwnd) override
    {
        ++removeAppBarCalls;
        if (appBarRegistered && (registeredHwnd == hwnd || hwnd != nullptr))
        {
            appBarRegistered = false;
            registeredHwnd   = nullptr;
            if (asyncExpandDelayMs > 0)
            {
                pendingExpandMs = asyncExpandDelayMs;
            }
            else
            {
                curWork    = fullWork;
                curDefView = fullWork;
            }
        }
        return true;
    }

    void sleepMilliseconds (int ms) override
    {
        elapsedSleepMs += ms;
        if (pendingExpandMs > 0)
        {
            pendingExpandMs -= ms;
            if (pendingExpandMs <= 0)
            {
                pendingExpandMs = 0;
                curWork         = fullWork;
                curDefView      = fullWork;
            }
        }
    }
};

bool iconsMatch (const std::vector<DesktopIconEntry>& a,
                 const std::vector<DesktopIconEntry>& b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (! (a[i] == b[i]))
            return false;
    return true;
}

void testJsonSerializationRoundtrip()
{
    DesktopIconSnapshot src {};
    src.version         = 1;
    src.capturedEpochMs = 1766290846123LL;
    src.metrics.virtualScreen      = { -1920, 0, 3840, 1080 };
    src.metrics.defViewRect        = { -1920, 0, 3840, 1040 };
    src.metrics.monitorWork        = { 0, 0, 1920, 1040 };
    src.metrics.autoArrangeEnabled = false;
    src.icons = {
        { "::{645FF040-5081-101B-9F08-00AA002F954E}", 20, 120 },
        { "C:\\Users\\艾萨克\\Desktop\\频谱 \"Y2K\" 测试\x1F#2.lnk", -1820, 40 },
        { "C:\\Users\\Public\\Desktop\\Line\nTab\tFile.txt", 420, 820 }
    };

    const std::string json = serializeSnapshotToJson (src);
    check (! json.empty(), "serializeSnapshotToJson produces non-empty JSON");

    DesktopIconSnapshot dst {};
    check (deserializeSnapshotFromJson (json, dst), "deserializeSnapshotFromJson parses valid JSON");
    check (dst.version == src.version, "roundtrip version matches");
    check (dst.capturedEpochMs == src.capturedEpochMs, "roundtrip epoch matches");
    check (dst.metrics.virtualScreen == src.metrics.virtualScreen, "roundtrip negative virtualScreen matches");
    check (dst.metrics.defViewRect == src.metrics.defViewRect, "roundtrip defViewRect matches");
    check (dst.metrics.monitorWork == src.metrics.monitorWork, "roundtrip monitorWork matches");
    check (iconsMatch (src.icons, dst.icons), "roundtrip CJK + quote + negative-coord icons match 1:1");

    // UTF-8 BOM tolerance
    const std::string withBom = std::string ("\xEF\xBB\xBF") + json;
    DesktopIconSnapshot bomDst {};
    check (deserializeSnapshotFromJson (withBom, bomDst) && iconsMatch (src.icons, bomDst.icons),
           "deserializeSnapshotFromJson handles UTF-8 BOM");

    // Corrupt input rejection
    DesktopIconSnapshot bad {};
    check (! deserializeSnapshotFromJson ("{\"version\":1,\"icons\":[", bad),
           "truncated JSON is safely rejected");
}

void testAllStickExitLifecycles()
{
    void* const kFakeHwnd = reinterpret_cast<void*> (static_cast<std::uintptr_t> (0x12340001u));

    // ------------------------------------------------------
    // Lifecycle 1 & 2: Enter Stick -> Resize -> Switch all 4 edges -> Async Explorer expand -> Exit Stick
    // ------------------------------------------------------
    {
        FakeExplorerDesktopBackend explorer;
        MemoryJournalStore         journal;
        explorer.seedGridLayout();
        explorer.asyncExpandDelayMs = 30; // Explorer takes 30ms after ABM_REMOVE to resize SHELLDLL_DefView
        const auto originalIcons = explorer.liveIcons;

        StickDesktopIconCoordinator coord (explorer, journal);

        // Enter Stick (Top, 280px)
        coord.onBeforeAppBarReserve (kFakeHwnd);
        explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*top*/0, 280);
        coord.onAppBarReserveCommitted (kFakeHwnd);

        check (! iconsMatch (originalIcons, explorer.liveIcons),
               "Stick Top 280px squeeze scrambles bottom rows of desktop icons");
        check (journal.hasFile() && journal.saveCalls == 1,
               "Pre-Stick clean snapshot is persisted to journal before squeeze");

        // User drags Stick bar tall (600px) -> redock MUST NOT overwrite original snapshot
        coord.onBeforeAppBarReserve (kFakeHwnd);
        explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*top*/0, 600);
        coord.onAppBarReserveCommitted (kFakeHwnd);
        check (journal.saveCalls == 1, "Resizing Stick bar does NOT overwrite pre-Stick snapshot");

        // User switches Stick edges: Top -> Bottom -> Right -> Left
        for (int edge : { 1, 3, 2 })
        {
            coord.undockTemporarilyForRedock (kFakeHwnd);
            explorer.sleepMilliseconds (30);
            coord.onBeforeAppBarReserve (kFakeHwnd);
            explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, edge, (edge >= 2) ? 420 : 300);
            coord.onAppBarReserveCommitted (kFakeHwnd);
        }
        check (journal.saveCalls == 1, "Switching all 4 Stick edges preserves pristine Snapshot_0");

        // User clicks [X] to exit Stick Mode
        check (coord.releaseAppBarAndRestoreIcons (kFakeHwnd, /*synchronousForExit=*/false),
               "exitStickMode restores icons after waiting for 30ms Explorer work-area expansion");
        check (! explorer.appBarRegistered, "AppBar is unregistered on exitStickMode");
        check (iconsMatch (originalIcons, explorer.liveIcons),
               "All desktop icons match original pre-Stick positions 1:1 immediately on exitStickMode");

        // Simulate late Explorer WM_SETTINGCHANGE bumping one icon 100ms later
        explorer.liveIcons.back().x = 220;
        explorer.liveIcons.back().y = 220;
        coord.runDelayedRestoreVerification (kFakeHwnd, /*finalPass=*/false);
        check (iconsMatch (originalIcons, explorer.liveIcons),
               "+160ms delayed verification repairs late Explorer icon shift");
        check (journal.hasFile(), "Journal kept until final verification pass");

        coord.runDelayedRestoreVerification (kFakeHwnd, /*finalPass=*/true);
        check (! journal.hasFile() && ! coord.hasActiveSnapshot(),
               "+440ms final verification clears active snapshot and disk journal");
    }

    // ------------------------------------------------------
    // Lifecycle 3: Close-to-Tray & Restore-from-Tray (with new desktop file added while in tray)
    // ------------------------------------------------------
    {
        FakeExplorerDesktopBackend explorer;
        MemoryJournalStore         journal;
        explorer.seedGridLayout();
        const auto originalIcons = explorer.liveIcons;

        StickDesktopIconCoordinator coord (explorer, journal);
        coord.onBeforeAppBarReserve (kFakeHwnd);
        explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*bottom*/1, 300);
        coord.onAppBarReserveCommitted (kFakeHwnd);
        check (! iconsMatch (originalIcons, explorer.liveIcons), "Bottom Stick evicted bottom icons");

        // User clicks [x] -> hides main window to System Tray
        coord.releaseAppBarAndRestoreIcons (kFakeHwnd, /*synchronousForExit=*/false);
        coord.runDelayedRestoreVerification (kFakeHwnd, /*finalPass=*/true);
        check (iconsMatch (originalIcons, explorer.liveIcons),
               "Hiding Stick window to System Tray restores all desktop icons immediately");

        // User creates a new file on desktop while Y2Kmeter sits in tray
        explorer.liveIcons.push_back ({ "C:\\Users\\echo\\Desktop\\NewMix_v2.wav", 320, 420 });
        const auto iconsWithNewFile = explorer.liveIcons;

        // User clicks Tray icon to restore Y2Kmeter back into Stick Mode
        coord.onBeforeAppBarReserve (kFakeHwnd);
        explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*bottom*/1, 300);
        coord.onAppBarReserveCommitted (kFakeHwnd);

        // User quits Y2Kmeter directly from Stick Mode!
        check (coord.releaseAppBarAndRestoreIcons (kFakeHwnd, /*synchronousForExit=*/true),
               "Direct quit from Stick Mode releases AppBar and restores icons synchronously");
        check (! explorer.appBarRegistered, "Direct quit calls ABM_REMOVE (zero ghost work area)");
        check (iconsMatch (iconsWithNewFile, explorer.liveIcons),
               "Direct quit restores all original icons AND preserves new file added during tray standby");
        check (! journal.hasFile(), "Clean direct quit deletes crash journal");
    }

    // ------------------------------------------------------
    // Lifecycle 4: Switching Backdrop from Opaque -> Transparent while in Stick Mode
    // ------------------------------------------------------
    {
        FakeExplorerDesktopBackend explorer;
        MemoryJournalStore         journal;
        explorer.seedGridLayout();
        const auto originalIcons = explorer.liveIcons;

        StickDesktopIconCoordinator coord (explorer, journal);
        coord.onBeforeAppBarReserve (kFakeHwnd);
        explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*top*/0, 260);
        coord.onAppBarReserveCommitted (kFakeHwnd);

        // Switch to Transparent backdrop -> undockTemporarilyForRedock + releaseAppBarAndRestoreIcons
        coord.undockTemporarilyForRedock (kFakeHwnd);
        coord.releaseAppBarAndRestoreIcons (kFakeHwnd, /*synchronousForExit=*/false);
        coord.runDelayedRestoreVerification (kFakeHwnd, /*finalPass=*/true);

        check (! explorer.appBarRegistered && iconsMatch (originalIcons, explorer.liveIcons),
               "Switching Stick to Transparent overlay restores desktop icons immediately");
    }

    // ------------------------------------------------------
    // Lifecycle 5: Hard Crash / Task-Manager Kill while in Stick Mode -> Recovery on Next Boot!
    // ------------------------------------------------------
    {
        FakeExplorerDesktopBackend explorer;
        MemoryJournalStore         persistentDisk;
        explorer.seedGridLayout();
        const auto originalIcons = explorer.liveIcons;

        {
            // Session 1: Enters Stick Mode, then gets killed via TerminateProcess (destructor never runs!)
            StickDesktopIconCoordinator session1 (explorer, persistentDisk);
            session1.onBeforeAppBarReserve (kFakeHwnd);
            explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*top*/0, 320);
            session1.onAppBarReserveCommitted (kFakeHwnd);
        }
        // OS destroys HWND on crash, leaving icons permanently scrambled on desktop & journal on disk
        explorer.appBarRegistered = false;
        explorer.curWork          = explorer.fullWork;
        explorer.curDefView       = explorer.fullWork;
        check (! iconsMatch (originalIcons, explorer.liveIcons),
               "After process kill, Explorer leaves desktop icons scrambled");
        check (persistentDisk.hasFile(), "Crash journal survived on disk");

        // Session 2A: User relaunches Y2Kmeter directly into Stick Mode (restoreSavedStickSession)
        {
            StickDesktopIconCoordinator session2 (explorer, persistentDisk);
            session2.recoverPendingJournalOnStartup (kFakeHwnd, /*willDockOnStartup=*/true);
            session2.onBeforeAppBarReserve (kFakeHwnd);
            explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*top*/0, 320);
            session2.onAppBarReserveCommitted (kFakeHwnd);

            // Now user clicks [X] to exit Stick Mode -> MUST restore pre-crash originalIcons!
            session2.releaseAppBarAndRestoreIcons (kFakeHwnd, /*synchronousForExit=*/false);
            session2.runDelayedRestoreVerification (kFakeHwnd, /*finalPass=*/true);
            check (iconsMatch (originalIcons, explorer.liveIcons),
                   "Post-crash relaunch into Stick Mode preserved pre-crash journal and restored original icons on exit");
            check (! persistentDisk.hasFile(), "Journal cleaned up after post-crash recovery");
        }

        // Session 2B: Crash again, then next launch starts in Normal window (or silent --autostart Tray)
        {
            StickDesktopIconCoordinator crashSession (explorer, persistentDisk);
            crashSession.onBeforeAppBarReserve (kFakeHwnd);
            explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*right*/3, 450);
            crashSession.onAppBarReserveCommitted (kFakeHwnd);
        }
        explorer.appBarRegistered = false;
        explorer.curWork          = explorer.fullWork;
        explorer.curDefView       = explorer.fullWork;
        check (! iconsMatch (originalIcons, explorer.liveIcons), "Scrambled again after second crash");

        {
            StickDesktopIconCoordinator normalBootSession (explorer, persistentDisk);
            normalBootSession.recoverPendingJournalOnStartup (kFakeHwnd, /*willDockOnStartup=*/false);
            check (iconsMatch (originalIcons, explorer.liveIcons),
                   "Booting into Normal/Tray mode after Stick crash immediately restores desktop icons");
            check (! persistentDisk.hasFile(), "Journal cleaned up on normal boot recovery");
        }
    }

    // ------------------------------------------------------
    // Lifecycle 6: Deleted & newly created desktop files while Stick Mode is active
    // ------------------------------------------------------
    {
        FakeExplorerDesktopBackend explorer;
        MemoryJournalStore         journal;
        explorer.seedGridLayout();
        const auto originalIcons = explorer.liveIcons;

        StickDesktopIconCoordinator coord (explorer, journal);
        coord.onBeforeAppBarReserve (kFakeHwnd);
        explorer.simulateExplorerAppBarSqueeze (kFakeHwnd, /*top*/0, 280);
        coord.onAppBarReserveCommitted (kFakeHwnd);

        // Delete 1 file and create 1 new file while in Stick Mode
        explorer.liveIcons.erase (
            std::remove_if (explorer.liveIcons.begin(), explorer.liveIcons.end(),
                            [] (const DesktopIconEntry& e) { return e.key.find ("Mix_Notes.txt") != std::string::npos; }),
            explorer.liveIcons.end());
        explorer.liveIcons.push_back ({ "C:\\Users\\echo\\Desktop\\FreshRender.mp4", 620, 320 });

        coord.releaseAppBarAndRestoreIcons (kFakeHwnd, /*synchronousForExit=*/true);

        // Every surviving original icon must be at its exact original position, and FreshRender.mp4 remains untouched
        bool allSurvivorsExact = true;
        bool freshPreserved    = false;
        for (const auto& live : explorer.liveIcons)
        {
            if (live.key == "C:\\Users\\echo\\Desktop\\FreshRender.mp4")
            {
                freshPreserved = (live.x == 620 && live.y == 320);
                continue;
            }
            for (const auto& orig : originalIcons)
            {
                if (orig.key == live.key && (orig.x != live.x || orig.y != live.y))
                    allSurvivorsExact = false;
            }
        }
        check (allSurvivorsExact && freshPreserved,
               "Deleted desktop files are skipped safely and newly created files are preserved alongside restored icons");
    }
}

void testLiveWindowsShellReadOnlyProbe()
{
#if defined(_WIN32) && ! defined(Y2K_STICKICONS_NO_WIN32)
    const auto t0 = std::chrono::steady_clock::now();
    DesktopIconSnapshot liveSnap {};
    const bool ok = WinStickAppBarController::probeLiveDesktopSnapshotReadOnly (liveSnap);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds> (
                               std::chrono::steady_clock::now() - t0)
                               .count();

    std::printf ("[LiveProbe] ok=%d icons=%zu autoArrange=%d virtual=(%d,%d %dx%d) work=(%d,%d %dx%d) defView=(%d,%d %dx%d) latency=%lldms\n",
                 ok ? 1 : 0,
                 liveSnap.icons.size(),
                 liveSnap.metrics.autoArrangeEnabled ? 1 : 0,
                 liveSnap.metrics.virtualScreen.x, liveSnap.metrics.virtualScreen.y,
                 liveSnap.metrics.virtualScreen.w, liveSnap.metrics.virtualScreen.h,
                 liveSnap.metrics.monitorWork.x, liveSnap.metrics.monitorWork.y,
                 liveSnap.metrics.monitorWork.w, liveSnap.metrics.monitorWork.h,
                 liveSnap.metrics.defViewRect.x, liveSnap.metrics.defViewRect.y,
                 liveSnap.metrics.defViewRect.w, liveSnap.metrics.defViewRect.h,
                 static_cast<long long> (elapsedMs));

    if (ok)
    {
        DesktopIconSnapshot roundtrip {};
        const std::string json = serializeSnapshotToJson (liveSnap);
        check (deserializeSnapshotFromJson (json, roundtrip) && iconsMatch (liveSnap.icons, roundtrip.icons),
               "Live Windows Explorer desktop icon snapshot roundtrips through JSON 1:1");
    }

    const std::wstring journalPath = WinStickAppBarController::defaultLocalJournalFilePath();
    check (! journalPath.empty() && journalPath.find (L".settings") == std::wstring::npos,
           "Default journal path resolves in RoamingAppData and avoids Steam Auto-Cloud *.settings suffix");
#endif
}

} // namespace

int main()
{
    testJsonSerializationRoundtrip();
    testAllStickExitLifecycles();
    testLiveWindowsShellReadOnlyProbe();

    if (gFailures == 0)
    {
        std::printf ("PASS: stick_desktop_icon_test (%d assertions)\n", gChecks);
        return 0;
    }

    std::printf ("FAILED: %d / %d assertions failed\n", gFailures, gChecks);
    return 1;
}
