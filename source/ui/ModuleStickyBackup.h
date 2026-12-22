#pragma once

// ============================================================================
// source/ui/ModuleStickyBackup.h
//   Sticky Content Protection for TrackCardModule & UtilityModule (Notes)
//
//   Guarantees:
//     · Atomic disk persistence to %APPDATA%\Y2Kmeter\module_sticky_backup.settings
//       (macOS: ~/Library/Application Support/Y2Kmeter/module_sticky_backup.settings)
//     · Strict "First Instance Only" (Primary) rule:
//         - 1st fresh instance auto-restores from sticky backup; edits save to backup.
//         - 2nd+ concurrent instances start fresh & NEVER overwrite backup.
//         - Deleting #1 preserves #1's backup; #2 passively becomes Primary and
//           only saves if/when user actively edits #2.
//     · Delete & Re-Add / Exit & Restart immunity: destructors, tool switches,
//       layout clears, and state restores NEVER clear or overwrite the backup.
//     · Steam Workshop direct-apply isolation (ScopedWorkshopApply):
//         - Newly created modules skip local sticky restore and apply Workshop
//           XML verbatim; personal sticky backup stays 100% untouched.
//     · Strict Test / AutoTest / Offline Export isolation:
//         - ScopedSuppress (used in OfflineVideoExporter) disables registry & I/O.
//         - Y2KM_TEST_MODE=1 or *_test / *_bench executables disable default
//           %APPDATA% I/O unless an explicit setFileOverride() is configured.
// ============================================================================

#include <JuceHeader.h>

namespace y2k::ui
{

class ModuleStickyBackup
{
public:
    struct TrackCardData
    {
        bool         valid            = false;
        juce::String trackTitle       = "UNTITLED PROJECT";
        juce::String producerCredit   = "PROD. BY @Y2K";
        juce::String customBpm;
        juce::String customKey;
        int          style            = 0;
        int          coverStyle       = 0;
        int          vinylSpin        = 0;
        float        fontScale        = 100.0f;
        bool         showBpmKey       = true;
        bool         showTransportBar = true;
        bool         showCoverSlot    = true;
        bool         pixelCoverFilter = false;
        bool         followSystem     = false;
        juce::String coverArtPngB64;
    };

    struct NotesData
    {
        bool         valid    = false;
        juce::String text;
        float        noteSize = 15.0f;
    };

    static void       setEnabled (bool enabled) noexcept;
    static bool       isEnabled() noexcept;
    static void       setFileOverride (const juce::File& file);
    static juce::File getFile();
    static bool       isEffectiveDiskIoAllowed() noexcept;

    struct ScopedSuppress
    {
        ScopedSuppress() noexcept;
        ~ScopedSuppress() noexcept;
        ScopedSuppress (const ScopedSuppress&) = delete;
        ScopedSuppress& operator= (const ScopedSuppress&) = delete;
    };
    static bool isSuppressed() noexcept;

    // Allows sticky restore on module creation, suppresses sticky overwrite (e.g. built-in layout presets)
    struct ScopedWriteSuppress
    {
        ScopedWriteSuppress() noexcept;
        ~ScopedWriteSuppress() noexcept;
        ScopedWriteSuppress (const ScopedWriteSuppress&) = delete;
        ScopedWriteSuppress& operator= (const ScopedWriteSuppress&) = delete;
    };
    static bool isWriteSuppressed() noexcept;

    struct ScopedWorkshopApply
    {
        ScopedWorkshopApply() noexcept;
        ~ScopedWorkshopApply() noexcept;
        ScopedWorkshopApply (const ScopedWorkshopApply&) = delete;
        ScopedWorkshopApply& operator= (const ScopedWorkshopApply&) = delete;
    };
    static bool isWorkshopApplyActive() noexcept;

    static bool hasSavedTrackCard();
    static bool loadTrackCard (TrackCardData& out);
    static void saveTrackCard (const TrackCardData& data);
    static bool hasSavedNotes();
    static bool loadNotes (NotesData& out);
    static void saveNotes (const NotesData& data);
    static void clearFileForTest();

    // Creation-ordered live registries (Primary == index 0)
    static bool registerTrackCard (const void* instancePtr);
    static void unregisterTrackCard (const void* instancePtr);
    static bool isPrimaryTrackCard (const void* instancePtr);
    static int  getLiveTrackCardCountForTest();

    static bool registerNotes (const void* instancePtr);
    static void unregisterNotes (const void* instancePtr);
    static bool isPrimaryNotes (const void* instancePtr);
    static int  getLiveNotesCountForTest();
};

} // namespace y2k::ui
