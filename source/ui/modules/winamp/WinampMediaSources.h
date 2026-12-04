#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WinampAudioEngine.h"

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace y2k::winamp
{

// ============================================================================
// Saved Multi-Playlist & Global Radio Data Models
// ============================================================================

struct SavedPlaylistItem
{
    bool         isStream    = false;
    juce::String target;       // absolute file path (local) OR http(s) URL (stream)
    juce::String title;
    double       durationSec = 0.0;

    static SavedPlaylistItem fromTrackEntry (const TrackEntry& tr);
    TrackEntry               toTrackEntry() const;
};

struct SavedPlaylist
{
    juce::String                   id;
    juce::String                   name;
    juce::int64                    updatedEpochSec = 0;
    std::vector<SavedPlaylistItem> tracks;
};

struct RadioStationInfo
{
    juce::String uuid;
    juce::String name;
    juce::String urlResolved;
    juce::String codec;
    int          bitrateKbps = 0;
    juce::String country;
    juce::String tags;
    int          votes       = 0;
    bool         curated     = false;
};

// ============================================================================
// Pure Radio Parsers & Helpers (Deterministic, Zero-Network, Unit-Tested)
// ============================================================================

// Returns true if codec is reliably decodable by JUCE live radio pipeline (MP3/OGG/WAV/FLAC).
bool isLikelyPlayableRadioCodec (const juce::String& codec, const juce::String& url = {});

// Built-in verified free MP3/OGG internet radio catalog (offline/fallback friendly).
const std::vector<RadioStationInfo>& getCuratedFallbackRadioStations();

// Parses Radio Browser API JSON array response (/json/stations/search or /topvote).
std::vector<RadioStationInfo> parseRadioBrowserJson (const juce::String& jsonText,
                                                     bool playableCodecOnly = true);

// ============================================================================
// Persistent Multi-Playlist & Favorite Radio Library
//   Stored at %APPDATA%\Y2Kmeter\winamp_playlists.xml (macOS Application Support).
// ============================================================================
class WinampPlaylistLibrary
{
public:
    WinampPlaylistLibrary();

    // Test-isolation hook (avoids touching user's real AppData during unit tests)
    static void       setLibraryFileOverride (const juce::File& file);
    static juce::File getLibraryFile();

    bool loadFromDisk();
    bool saveToDisk() const;
    void clearAll();

    // ---- Saved playlists ----
    const std::vector<SavedPlaylist>& getPlaylists() const noexcept { return playlists_; }
    const SavedPlaylist*              findPlaylistById (const juce::String& id) const noexcept;
    SavedPlaylist*                    findPlaylistById (const juce::String& id) noexcept;

    juce::String createPlaylist (const juce::String& name,
                                 const std::vector<TrackEntry>& initialTracks = {});
    bool         renamePlaylist (const juce::String& id, const juce::String& newName);
    juce::String duplicatePlaylist (const juce::String& id);
    bool         deletePlaylist (const juce::String& id);
    bool         replacePlaylistTracks (const juce::String& id, const std::vector<TrackEntry>& tracks);
    bool         appendTracksToPlaylist (const juce::String& id, const std::vector<TrackEntry>& tracks);
    bool         removeTrackFromPlaylist (const juce::String& id, int trackIndex);
    bool         moveTrackInPlaylist (const juce::String& id, int fromIndex, int toIndex);

    // ---- Favorite radio stations ----
    const std::vector<RadioStationInfo>& getFavoriteStations() const noexcept { return favoriteStations_; }
    bool isFavoriteStation (const juce::String& urlOrUuid) const noexcept;
    bool toggleFavoriteStation (const RadioStationInfo& station);

    // ---- Serialization helpers (unit-tested roundtrip) ----
    juce::ValueTree toValueTree() const;
    void            fromValueTree (const juce::ValueTree& tree);

private:
    static juce::String generatePlaylistId();

    std::vector<SavedPlaylist>    playlists_;
    std::vector<RadioStationInfo> favoriteStations_;
};

// ============================================================================
// Non-Blocking Async Global Radio Search Client
//   Queries Radio Browser API mirrors with curated MP3 fallback.
//   cancelPendingJobs() returns in < 1ms.
// ============================================================================
class WinampMediaSourceClient
{
public:
    WinampMediaSourceClient();
    ~WinampMediaSourceClient();

    void cancelPendingJobs() noexcept;

    using RadioSearchCallback = std::function<void (bool ok,
                                                    bool fromFallback,
                                                    std::vector<RadioStationInfo> stations,
                                                    juce::String statusMsg)>;

    void searchRadioStationsAsync (const juce::String& query,
                                   const juce::String& tag,
                                   bool playableCodecOnly,
                                   bool topVoted,
                                   RadioSearchCallback callback);

private:
    struct SharedState
    {
        std::atomic<bool>     alive { true };
        std::atomic<uint64_t> generation { 1 };
    };

    void runDetachedTask (std::function<void (uint64_t gen, const std::shared_ptr<SharedState>& state)> fn);

    std::shared_ptr<SharedState> state_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampMediaSourceClient)
};

} // namespace y2k::winamp
