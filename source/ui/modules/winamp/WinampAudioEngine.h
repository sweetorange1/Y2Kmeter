#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WinampRadioStream.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace y2k::winamp
{

// Classic Winamp 2.x 10-band EQ center frequencies (Hz)
inline constexpr int kEqBandCount = 10;
inline constexpr std::array<float, kEqBandCount> kEqBandFreqsHz = {
    60.0f, 170.0f, 310.0f, 600.0f, 1000.0f,
    3000.0f, 6000.0f, 12000.0f, 14000.0f, 16000.0f
};
inline constexpr std::array<const char*, kEqBandCount> kEqBandLabels = {
    "60", "170", "310", "600", "1K", "3K", "6K", "12K", "14K", "16K"
};

struct EqPreset
{
    const char* name;
    float preampDb;
    std::array<float, kEqBandCount> bandsDb;
};

const std::vector<EqPreset>& getBuiltInEqPresets();

// Dedicated sentinel URI for the deletable/re-addable "Follow System Playing" playlist entry (Issue 6)
inline constexpr const char* kSystemFollowPlaylistUri = "y2k://follow-system-playing";

struct TrackEntry
{
    juce::File   file;
    juce::String streamUrl;       // non-empty for HTTP/HTTPS internet radio streams OR kSystemFollowPlaylistUri
    juce::String displayTitle;    // e.g. "Artist - Title", station name, or clean file stem
    juce::String liveStreamTitle; // live ICY StreamTitle='...' updated while streaming
    double       durationSec   = 0.0;
    int          sampleRateHz  = 44100;
    int          bitrateKbps   = 0;
    int          numChannels   = 2;

    bool isSystemFollow() const noexcept { return streamUrl.equalsIgnoreCase (kSystemFollowPlaylistUri); }
    bool isStream() const noexcept       { return streamUrl.isNotEmpty() && ! isSystemFollow(); }
};

struct AddFilesResult
{
    int               addedCount      = 0;
    int               firstAddedIndex = -1;
    juce::StringArray unsupportedFiles;
};

enum class PlayState
{
    stopped = 0,
    playing,
    paused
};

// Pure playlist file parsers (exposed for unit tests)
juce::StringArray parseM3uPlaylistText (const juce::String& text, const juce::File& baseDir);
juce::StringArray parsePlsPlaylistText (const juce::String& text, const juce::File& baseDir);
juce::String      formatM3uPlaylistText (const std::vector<TrackEntry>& tracks);

// Pure EQ spline curve sampler for the 113x19 mini EQ graph (returns values in [-1..+1])
void sampleEqGraphCurve (float preampDb,
                         const std::array<float, kEqBandCount>& bandsDb,
                         bool eqEnabled,
                         float* outCurve,
                         int numPoints) noexcept;

// ============================================================================
// WinampAudioEngine
//   Self-contained output-only audio playback engine for Standalone mode:
//   - Decodes WAV / AIFF / FLAC / OGG / MP3 via JUCE built-in readers and
//     M4A (AAC & ALAC) / AAC / MP4 / WMA / Opus / WebM / MKA / 3GP / AMR / AC3
//     via native Windows Media Foundation (or CoreAudio on macOS)
//   - Lock-free 10-band Winamp classic peaking EQ (default ON) + per-track AUTO
//     preset memory + Preamp + Volume + Balance
//   - Lock-free 2048-sample ring buffer feeding classic 19-band spectrum + 76px scope
//   - Full playlist management with Shuffle, Repeat, M3U/PLS load/save
// ============================================================================
class WinampAudioEngine : private juce::Timer
{
public:
    using AddFilesResult = y2k::winamp::AddFilesResult;
    using EqCurve        = std::array<float, kEqBandCount + 1>; // [0]=preampDb, [1..10]=bandsDb[0..9]
    static constexpr int kMaxEqTrackPresets = 256;

    WinampAudioEngine();
    ~WinampAudioEngine() override;

    // Supported audio & playlist extensions
    static bool isSupportedAudioFile (const juce::File& f);
    static bool isPlaylistFile (const juce::File& f);
    static bool isLikelyAudioOrPlaylistFile (const juce::File& file);
    static juce::String getAudioWildcardPattern();
    static juce::String getAudioFileWildcard();

    // Real decoder validation (verifies audio stream can actually be decoded, not just extension)
    bool canDecodeAudioFile (const juce::File& file) const;
    std::unique_ptr<juce::AudioFormatReader> createAudioReader (const juce::File& file) const;

    // Default starter demo MP3 & radio helpers (Wave 6 Item 4)
    // In Quick Setup, never auto-select a cache override or a file from the working directory.
    static juce::File findBundledDemoMp3 (bool installedOnly = false);
    static juce::File steamDemoPath();
    bool readSteamDemo (TrackEntry& entry) const;
    bool resolveSavedLocalTrack (TrackEntry& entry) const;
    static TrackEntry makeDefaultRadioEntry();
    static TrackEntry makeSystemFollowEntry();
    void populateDefaultStarterPlaylist (const juce::Array<juce::File>& prependAudioFiles = {},
                                         AddFilesResult* outPrependResult = nullptr);

    // ---- Playlist management ----
    int  getTrackCount() const noexcept { return (int) playlist_.size(); }
    int  getCurrentIndex() const noexcept { return currentIndex_; }
    const TrackEntry* getTrack (int index) const noexcept;
    const TrackEntry* getCurrentTrack() const noexcept;
    const std::vector<TrackEntry>& getTracks() const noexcept { return playlist_; }

    int            addFiles (const juce::Array<juce::File>& filesOrDirs);
    AddFilesResult addFilesChecked (const juce::Array<juce::File>& filesOrDirs);
    int  addStreamUrl (const juce::String& url, const juce::String& title = {});
    int  addTracks (const std::vector<TrackEntry>& entries);
    int  insertTrackAt (int index, const TrackEntry& entry);
    void replacePlaylist (const std::vector<TrackEntry>& entries);
    void restoreSavedPlaylistBatch (const std::vector<TrackEntry>& entries, int savedCurrentIndex);
    void removeTrack (int index);
    void clearPlaylist();
    void moveTrack (int fromIndex, int toIndex);
    void sortPlaylistByName();
    void sortPlaylistByDuration();
    void reversePlaylist();
    void randomizePlaylistOrder();
    int  removeDuplicates();
    int  removeMissingLocalFiles();

    // Scans local files/folders/M3U/PLS into TrackEntry list without mutating the active queue
    std::vector<TrackEntry> scanFilesAndPlaylistsToEntries (const juce::Array<juce::File>& filesOrDirs,
                                                            juce::StringArray* outUnsupportedFiles = nullptr);

    bool loadPlaylistFile (const juce::File& file);
    bool savePlaylistM3u (const juce::File& file) const;

    // ---- Transport ----
    // Explicit one-file audition, without changing repeat/shuffle preferences.
    bool playLocalFileOnce (const juce::File& file);
    bool selectAndPlay (int index);
    bool play();
    void pause();
    void togglePlayPause();
    void stop();
    bool nextTrack (bool wrapIfRepeat = true);
    bool prevTrack();

    PlayState           getPlayState() const noexcept { return playState_; }
    bool                isCurrentTrackStream() const noexcept;
    RadioStreamStatus   getRadioStatus() const noexcept;
    RadioStreamMetadata getRadioMetadata() const;
    void                setRadioBufferSeconds (float seconds) noexcept;
    float               getRadioBufferSeconds() const noexcept;
    juce::String        getCurrentStreamLiveTitle() const;
    double            getCurrentPositionSec() const noexcept;
    double            getCurrentDurationSec() const noexcept;
    double            getNormalizedPosition() const noexcept;
    void              setNormalizedPosition (double norm01);
    void              setPositionSec (double sec);

    // ---- Playback options ----
    void  setVolume (float vol01) noexcept;
    float getVolume() const noexcept;

    void  setBalance (float panNeg1To1) noexcept;
    float getBalance() const noexcept;

    void setShuffle (bool enabled);
    bool isShuffle() const noexcept { return shuffle_; }

    void setRepeat (bool enabled);
    bool isRepeat() const noexcept { return repeat_; }

    // ---- 10-band EQ + Per-Track AUTO Preset Memory ----
    void  setEqEnabled (bool enabled) noexcept;
    bool  isEqEnabled() const noexcept;

    void  setEqAuto (bool enabled);
    bool  isEqAuto() const noexcept { return eqAuto_; }

    void  setPreampDb (float db) noexcept;
    void  setEqPreampDb (float db) noexcept { setPreampDb (db); }
    float getPreampDb() const noexcept;

    void  setEqBandDb (int bandIndex, float db) noexcept;
    float getEqBandDb (int bandIndex) const noexcept;
    std::array<float, kEqBandCount> getAllEqBandsDb() const noexcept;

    void  applyEqPreset (const EqPreset& preset) noexcept;
    void  resetEqFlat() noexcept;

    static juce::String getTrackEqKey (const TrackEntry& track);
    juce::String        getCurrentTrackEqKey() const;
    EqCurve             getCurrentEqCurve() const noexcept;
    EqCurve             getEqDefaultCurve() const noexcept { return eqDefaultCurve_; }
    int                 getSavedEqTrackPresetCount() const noexcept { return (int) eqTrackPresets_.size(); }
    bool                hasSavedEqPresetForTrack (const juce::String& trackKey) const;
    void                clearEqTrackPresets();
    void                applyAutoEqForCurrentTrack();
    void                selectTrackForAutoEqTest (int index);

    juce::ValueTree     saveStateToValueTree() const;
    void                loadStateFromValueTree (const juce::ValueTree& state);

    // ---- Live mini-visualizer readout (UI thread) ----
    //   bars19 : 19 classic Winamp spectrum bars in [0..1]
    //   peaks19: 19 peak-hold dots in [0..1]
    //   scope76: 76 waveform samples in [-1..+1]
    void computeVisualizer (std::array<float, 19>& bars19,
                            std::array<float, 19>& peaks19,
                            std::array<float, 76>& scope76,
                            float dtSec);

    // Error status (if audio device or file fails to open)
    juce::String getLastError() const { return lastError_; }

    // Notifications (invoked on message thread)
    std::function<void()> onStateChanged;
    std::function<void()> onSystemFollowActivated;
    std::function<void (const juce::String& fileNameOrTitle)> onUnsupportedFile;

    // Helpers for playable-only transport/shuffle traversal (skips [SYS] Follow System Playing sentinel)
    int findFirstPlayableTrackIndex() const noexcept;
    int chooseNextIndex (bool manualAdvance, bool wrapIfRepeat);
    int choosePrevIndex();

private:
    class ProcessingSource;
    class MuxInputSource;

    bool ensureAudioDeviceOpen();
    bool loadTrackAtIndex (int index, std::unique_ptr<juce::AudioFormatReader> prepared = {});
    void startLoadedTrack (int index, bool stopAfterCurrent);
    void handleRadioMetadataChanged();
    void rebuildShuffleOrder (int anchorIndex);
    void timerCallback() override;
    void notifyChanged();

    void applyEqCurveRaw (const EqCurve& curve) noexcept;
    void recordCurrentEqChange();
    void upsertTrackEqPreset (const juce::String& key, const EqCurve& curve);

    bool       tryProbeAudioFile (const juce::File& f, TrackEntry& outEntry) const;
    TrackEntry probeFileMetadata (const juce::File& f) const;

    mutable juce::AudioFormatManager        formatManager_;
    juce::TimeSliceThread                   readAheadThread_ { "Y2KWinampIO" };
    juce::AudioTransportSource              transportSource_;
    WinampRadioStreamSource                 radioSource_;
    std::unique_ptr<MuxInputSource>         muxSource_;
    std::unique_ptr<juce::AudioFormatReaderSource> readerSource_;
    std::unique_ptr<ProcessingSource>       processingSource_;
    juce::AudioSourcePlayer                 sourcePlayer_;
    juce::AudioDeviceManager                deviceManager_;
    bool                                    deviceInitialised_ = false;
    bool                                    activeIsStream_    = false;

    std::vector<TrackEntry>                 playlist_;
    std::vector<int>                        shuffleOrder_;
    int                                     shuffleCursor_ = -1;
    int                                     currentIndex_  = -1;
    PlayState                               playState_     = PlayState::stopped;
    bool                                    stopAfterCurrent_ = false;
    bool                                    shuffle_       = false;
    bool                                    repeat_        = true;
    bool                                    eqEnabled_     = true;
    bool                                    eqAuto_        = false;
    bool                                    applyingAutoEq_ = false;
    EqCurve                                 eqDefaultCurve_ {};
    std::map<juce::String, EqCurve>         eqTrackPresets_;
    std::vector<juce::String>               eqTrackPresetOrder_;
    juce::String                            lastError_;

    // UI-thread visualizer FFT & ballistics state
    static constexpr int kVisFftOrder = 9; // 512-point FFT
    static constexpr int kVisFftSize  = 1 << kVisFftOrder;
    juce::dsp::FFT                          visFft_ { kVisFftOrder };
    std::array<float, kVisFftSize * 2>      visFftData_ {};
    std::array<float, kVisFftSize>          visWindow_ {};
    std::array<float, 19>                   visBars_ {};
    std::array<float, 19>                   visPeaks_ {};
    std::array<float, 19>                   visPeakVel_ {};
    std::array<float, 76>                   visScope_ {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampAudioEngine)
};

} // namespace y2k::winamp
