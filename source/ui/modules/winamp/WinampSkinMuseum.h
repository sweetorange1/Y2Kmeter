#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace y2k::winamp
{

struct MuseumSkinInfo
{
    juce::String md5;
    juce::String filename;
    juce::String displayName;
    juce::String downloadUrl;
    juce::String screenshotUrl;
    juce::File   localFile;     // non-empty if already cached or local-only
    bool         nsfw = false;
};

struct MuseumPageResult
{
    bool ok = false;
    juce::String error;
    int totalCount = 0;
    std::vector<MuseumSkinInfo> skins;
};

// Persistent directory for cached/imported .wsz skins and preview thumbnails
//   Windows: %APPDATA%/Y2Kmeter/winamp_skins
//   macOS:   ~/Library/Application Support/Y2Kmeter/winamp_skins
juce::File getWinampSkinsDir();
juce::File getWinampThumbsDir();

// Clean human-readable display name from a .wsz/.zip filename
juce::String formatSkinDisplayName (const juce::String& filename);

// Pure JSON/GraphQL helpers (exposed for unit tests)
juce::String buildMuseumBrowseGraphqlBody (int first, int offset);
juce::String buildMuseumSearchGraphqlBody (const juce::String& query, int first, int offset);
MuseumPageResult parseMuseumGraphqlResponse (const juce::String& jsonText, bool isSearchResponse);

// ============================================================================
// WinampSkinMuseumClient
//   Async Winamp Skin Museum client (https://skins.webamp.org/graphql) + disk cache.
//   - Never initiates network traffic until explicitly invoked by user action.
//   - Tracks every in-flight juce::WebInputStream so cancelPendingJobs() aborts
//     blocking sockets immediately with ZERO UI-thread blocking (fixes close hang).
//   - All callbacks are delivered safely on the JUCE MessageManager thread.
// ============================================================================
class WinampSkinMuseumClient
{
public:
    WinampSkinMuseumClient();
    ~WinampSkinMuseumClient();

    // Browse Museum curated skins (NSFW filtered out)
    void fetchMuseumPageAsync (int first, int offset,
                               std::function<void (MuseumPageResult)> onDone);

    // Search 105,000+ classic skins by keyword (NSFW=false)
    void searchSkinsAsync (const juce::String& query, int first, int offset,
                           std::function<void (MuseumPageResult)> onDone);

    // Pick a random SFW classic skin from the curated top of Museum order and download it
    void fetchRandomSkinAsync (std::function<void (bool ok,
                                                   MuseumSkinInfo info,
                                                   juce::File localWsz,
                                                   juce::String error)> onDone);

    // Download a skin's .wsz into local cache (returns immediately if already cached)
    void downloadSkinAsync (const MuseumSkinInfo& info,
                            std::function<void (bool ok,
                                                juce::File localWsz,
                                                juce::String error)> onDone);

    // Fetch & cache skin screenshot PNG as SoftwareImageType (GL/macOS safe)
    void fetchThumbnailAsync (const MuseumSkinInfo& info,
                              std::function<void (juce::String md5, juce::Image img)> onDone);

    // Non-blocking (<0.1ms): invalidates callbacks, cancels all in-flight HTTP streams,
    // and drops queued unstarted jobs without waiting on the message thread.
    void cancelPendingJobs();

    // Local cache & import helpers
    static std::vector<MuseumSkinInfo> listLocalCachedSkins();
    static juce::File findCachedSkinFile (const juce::String& md5);
    static juce::File importLocalSkinToCache (const juce::File& sourceWsz);
    static bool deleteCachedSkin (const MuseumSkinInfo& info);

    struct ActiveStreamRegistry;

private:
    static constexpr const char* kGraphqlEndpoint = "https://skins.webamp.org/graphql";

    std::shared_ptr<std::atomic<bool>>     alive_;
    std::shared_ptr<std::atomic<int>>      generation_;
    std::shared_ptr<ActiveStreamRegistry>  activeStreams_;
    juce::ThreadPool                       pool_ { 3 };
    juce::ThreadPool                       cancelPool_ { 1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampSkinMuseumClient)
};

} // namespace y2k::winamp
