#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace y2k::winamp
{

inline constexpr int         kShapedSkinPixelThreshold      = 500;
inline constexpr juce::int64 kLargeSkinSizeThresholdBytes   = 50ll * 1024ll * 1024ll;
inline constexpr int         kCatalogCacheSchemaVersion     = 1;
inline constexpr juce::int64 kWmpCatalogCacheTtlMs          = 7ll  * 24ll * 60ll * 60ll * 1000ll; // 7 days
inline constexpr juce::int64 kPlingCatalogCacheTtlMs        = 24ll * 60ll * 60ll * 1000ll;        // 24 hours
inline constexpr juce::int64 kPlingCatalogSoftRevalidateMs  = 6ll  * 60ll * 60ll * 1000ll;        // 6 hours (SWR)
inline constexpr juce::int64 kMuseumPage0CatalogCacheTtlMs  = 24ll * 60ll * 60ll * 1000ll;        // 24 hours

enum class SkinCatalogSource
{
    winampMuseum = 0, // skins.webamp.org/graphql (105k+ .wsz; 2,477 server-side FTS shaped)
    wmpClassic,       // archive.org/metadata/windowsmediaplayerskinscollection (175 .wmz + 175 thumbs)
    wmpArchive,       // archive.org 3 rare collections deduplicated by md5 (~325 net-new .wmz)
    plingOss,         // api.pling.com/ocs/v1 Cat 129 XMMS/Audacious/QMMP (.wsz/.zip)
    localCache
};

struct MuseumSkinInfo
{
    juce::String      md5;
    juce::String      filename;
    juce::String      displayName;
    juce::String      downloadUrl;
    juce::String      screenshotUrl;
    juce::String      screenshotFallbackUrl; // fallback preview URL (e.g. .png / previewpic1)
    juce::File        localFile;             // non-empty if already cached or local-only
    juce::int64       fileSizeBytes     = 0; // archive byte size when known
    bool              nsfw              = false;
    int               transparentPixels = 0;     // ClassicSkin region.txt transparent area (px)
    bool              isWmpFreeform     = false; // true for WMP .wmz arbitrary-shape skins
    SkinCatalogSource source            = SkinCatalogSource::winampMuseum;
    juce::String      sourceItemId;          // Pling numeric ID (for JWT refresh) or IA item ID
    bool              remoteRangeThumb  = false; // true for WMP Archive items needing lazy HTTP 206 Range thumb
    bool              isShapedConfirmed = false; // true for server-side FTS "has:transparency" matches
    bool              isSupporterDlc    = false; // true for skins auto-discovered from installed Supporter Pack DLC

    bool isShaped() const noexcept
    {
        return isWmpFreeform || isShapedConfirmed || transparentPixels >= kShapedSkinPixelThreshold;
    }

    bool isLargeSkin() const noexcept
    {
        return fileSizeBytes > kLargeSkinSizeThresholdBytes;
    }
};

struct MuseumPageResult
{
    bool ok = false;
    juce::String error;
    int totalCount = 0;
    bool hasMore = false;
    bool fromLocalCache = false;       // true when served instantaneously from memory/disk catalog cache
    bool backgroundRefreshing = false; // true when stale cache was delivered & silent refresh started
    std::vector<MuseumSkinInfo> skins;
};

struct CatalogCacheEntry
{
    int                         schemaVersion = kCatalogCacheSchemaVersion;
    juce::int64                 savedEpochMs  = 0;
    int                         totalCount    = 0;
    bool                        hasMore       = false;
    std::vector<MuseumSkinInfo> skins;
};

// Persistent directories for cached/imported .wsz/.wmz skins, thumbnails, and online catalog JSON cache
//   Windows: %APPDATA%/Y2Kmeter/winamp_skins (+ /thumbs, + /catalog_cache)
//   macOS:   ~/Library/Application Support/Y2Kmeter/winamp_skins (+ /thumbs, + /catalog_cache)
juce::File getWinampSkinsDir();
juce::File getWinampThumbsDir();
juce::File getWinampCatalogCacheDir();

// Clean human-readable display name from a .wsz/.zip/.wmz filename
juce::String formatSkinDisplayName (const juce::String& filename);

// Clean display name for Supporter Pack DLC skins (strips optional leading "01_" sort prefix)
juce::String formatSupporterSkinDisplayName (const juce::String& filename);

// Pure Steam libraryfolders.vdf & appmanifest_*.acf parsers + Supporter Pack DLC skin folder discovery
// (Zero Steam SDK dependency; works in Standalone, VST3/AU, offline, Windows & macOS; unit-tested)
inline constexpr unsigned int kSteamMainAppId         = 4972120u;
inline constexpr unsigned int kSteamSupporterDlcAppId = 5738650u;
std::vector<juce::String> parseSteamLibraryFoldersVdf (const juce::String& vdfText);
juce::String              parseSteamAppManifestInstallDir (const juce::String& acfText);
std::vector<juce::File>   findSupporterDlcSkinDirs();

// Human-readable download transfer progress (e.g. "12.4 / 60.5 MB (20%)" or "480 KB")
juce::String formatDownloadSizeProgress (juce::int64 bytesDownloaded, juce::int64 totalBytes);

// Compact single-file size label for card badges & placeholders (e.g. "58 MB", "444 KB")
juce::String formatCompactFileSize (juce::int64 bytes);

struct ActiveDownloadStatus
{
    MuseumSkinInfo info;
    juce::int64    bytesDownloaded = 0;
    juce::int64    totalBytes      = -1; // -1 = connecting / unknown Content-Length

    float progress01() const noexcept
    {
        if (totalBytes <= 0)
            return -1.0f;
        return juce::jlimit (0.0f, 1.0f, (float) ((double) bytesDownloaded / (double) totalBytes));
    }
};

struct RemoteZipEocd
{
    uint16_t totalEntries     = 0;
    uint32_t centralDirSize   = 0;
    uint32_t centralDirOffset = 0;
};

struct RemoteZipEntry
{
    juce::String name;
    uint16_t     compressionMethod = 0;
    uint32_t     compressedSize    = 0;
    uint32_t     uncompressedSize  = 0;
    uint32_t     localHeaderOffset = 0;
};

// Pure JSON / GraphQL / Archive.org / Remote-ZIP / Pling OCS v1 helpers (unit-tested, zero network)
juce::String buildWebampShapedQuery (const juce::String& userQuery);
juce::String buildMuseumBrowseGraphqlBody (int first, int offset);
juce::String buildMuseumSearchGraphqlBody (const juce::String& query, int first, int offset);
MuseumPageResult parseMuseumGraphqlResponse (const juce::String& jsonText, bool isSearchResponse);
std::vector<MuseumSkinInfo> parseWmpArchiveCatalogHtml (const juce::String& htmlText);

juce::String encodeArchiveOrgPath (const juce::String& relativePath);
bool isFilteredArchiveSkin (const juce::String& pathOrFilename);
std::vector<MuseumSkinInfo> parseArchiveOrgMetadataJson (const juce::String& jsonText,
                                                         const juce::String& iaIdentifier,
                                                         SkinCatalogSource source = SkinCatalogSource::wmpClassic);

bool parseZipEocdFromTail (const void* tailBytes, size_t tailLen, RemoteZipEocd& outEocd);
std::vector<RemoteZipEntry> parseZipCentralDirectoryFromBytes (const void* cdBytes, size_t cdLen);
int pickBestWmpPreviewEntryIndex (const std::vector<RemoteZipEntry>& entries,
                                  const juce::String& wmsPreferredImage = {});

juce::String encodePlingDownloadUrl (const juce::String& rawUrl);
std::vector<MuseumSkinInfo> parsePlingOcsJson (const juce::String& jsonText,
                                               int* totalItemsOut = nullptr,
                                               int* rawItemCountOut = nullptr);

// Pure persistent disk-catalog cache helpers (unit-tested, zero network)
juce::String serializeCatalogCacheJson (const CatalogCacheEntry& entry);
bool deserializeCatalogCacheJson (const juce::String& jsonText, CatalogCacheEntry& outEntry);
bool isCatalogCacheExpired (juce::int64 savedEpochMs,
                            juce::int64 nowEpochMs,
                            juce::int64 ttlMs) noexcept;
bool shouldRevalidateCatalogCache (juce::int64 savedEpochMs,
                                   juce::int64 nowEpochMs,
                                   juce::int64 softTtlMs) noexcept;
bool writeCatalogCacheFileAtomically (const juce::File& targetFile,
                                      const CatalogCacheEntry& entry);
bool readCatalogCacheFile (const juce::File& sourceFile,
                           CatalogCacheEntry& outEntry);

// Supporter Pack DLC (AppID 5738650) skin detection & lookup helpers.
// Used by Workshop publisher/applier so paid DLC gift skins are referenced by
// safe filename marker instead of redistributing paid DLC binaries publicly.
bool       isSupporterDlcSkinFile (const juce::File& file);
juce::File findSupporterDlcSkinByFileName (const juce::String& fileName);

// ============================================================================
// WinampSkinMuseumClient
//   Async client for 5-Tab Skin Store:
//     1) Winamp Classic (skins.webamp.org/graphql — 105k+ .wsz + 2,477 server-side FTS shaped)
//     2) WMP Classic (archive.org/metadata/windowsmediaplayerskinscollection — 175 .wmz + 175 thumbs)
//     3) WMP Archive (archive.org 3 rare collections deduplicated by md5 — ~325 net-new .wmz + HTTP 206 Range thumbs)
//     4) Pling OSS (api.pling.com/ocs/v1 Cat 129 XMMS/Audacious/QMMP — ~106 .wsz/.zip + live JWT refresh)
//     5) Local Cache (%APPDATA%/Y2Kmeter/winamp_skins)
//   - Never initiates network traffic until explicitly invoked by user action.
//   - Dedicated thread pools isolate downloads from catalog queries and Range thumbnails.
//   - cancelPendingJobs() aborts browse/thumbnail streams in <0.1ms without killing downloads.
//   - All callbacks are delivered safely on the JUCE MessageManager thread.
// ============================================================================
class WinampSkinMuseumClient
{
public:
    WinampSkinMuseumClient();
    ~WinampSkinMuseumClient();

    // Browse Museum curated skins (NSFW filtered out; shapedOnly uses server-side FTS "has:transparency")
    // Default page 0 is persisted to disk (24h TTL) and visited pages are cached in RAM for instant switching.
    void fetchMuseumPageAsync (int first, int offset,
                               std::function<void (MuseumPageResult)> onDone)
    {
        fetchMuseumPageAsync (first, offset, false, false, std::move (onDone), {});
    }
    void fetchMuseumPageAsync (int first, int offset, bool shapedOnly,
                               std::function<void (MuseumPageResult)> onDone)
    {
        fetchMuseumPageAsync (first, offset, shapedOnly, false, std::move (onDone), {});
    }
    void fetchMuseumPageAsync (int first, int offset, bool shapedOnly, bool forceRefresh,
                               std::function<void (MuseumPageResult)> onDone,
                               std::function<void (MuseumPageResult)> onBackgroundUpdated = {});

    // Search 105,000+ classic skins by keyword (NSFW=false; shapedOnly appends "has:transparency -filter:nsfw")
    void searchSkinsAsync (const juce::String& query, int first, int offset,
                           std::function<void (MuseumPageResult)> onDone)
    {
        searchSkinsAsync (query, first, offset, false, std::move (onDone));
    }
    void searchSkinsAsync (const juce::String& query, int first, int offset, bool shapedOnly,
                           std::function<void (MuseumPageResult)> onDone);

    // Tab 2: Browse/search WMP Classic (Archive.org windowsmediaplayerskinscollection — 175 .wmz + thumbs; 7d disk cache)
    void fetchWmpFreeformPageAsync (const juce::String& query, int first, int offset,
                                    std::function<void (MuseumPageResult)> onDone)
    {
        fetchWmpFreeformPageAsync (query, first, offset, false, std::move (onDone), {});
    }
    void fetchWmpFreeformPageAsync (const juce::String& query, int first, int offset, bool forceRefresh,
                                    std::function<void (MuseumPageResult)> onDone,
                                    std::function<void (MuseumPageResult)> onBackgroundUpdated = {});

    // Tab 3: Browse/search WMP Archive (3 Archive.org collections deduplicated against Tab 2 — ~325 net-new .wmz; 7d disk cache)
    void fetchWmpArchivePageAsync (const juce::String& query, int first, int offset,
                                   std::function<void (MuseumPageResult)> onDone)
    {
        fetchWmpArchivePageAsync (query, first, offset, false, std::move (onDone), {});
    }
    void fetchWmpArchivePageAsync (const juce::String& query, int first, int offset, bool forceRefresh,
                                   std::function<void (MuseumPageResult)> onDone,
                                   std::function<void (MuseumPageResult)> onBackgroundUpdated = {});

    // Tab 4: Browse/search Pling OSS (OCS v1 Cat 129 XMMS/Audacious/QMMP .wsz/.zip skins; 24h disk cache + 6h SWR)
    void fetchPlingOssPageAsync (const juce::String& query, int first, int offset,
                                 std::function<void (MuseumPageResult)> onDone)
    {
        fetchPlingOssPageAsync (query, first, offset, false, std::move (onDone), {});
    }
    void fetchPlingOssPageAsync (const juce::String& query, int first, int offset, bool forceRefresh,
                                 std::function<void (MuseumPageResult)> onDone,
                                 std::function<void (MuseumPageResult)> onBackgroundUpdated = {});

    // Fast non-blocking check whether a tab's catalog is already warm in RAM (avoids UI loading flash)
    bool hasWarmCatalogInMemory (SkinCatalogSource source,
                                 bool shapedOnly = false,
                                 int offset = 0,
                                 int first = 24) const;

    // Reset negative thumbnail cache (called on explicit user Refresh so failed previews retry)
    void clearFailedThumbnails();

    // Pick a random SFW classic skin (optional shapedOnly via server-side FTS) and download it
    void fetchRandomSkinAsync (std::function<void (bool ok,
                                                   MuseumSkinInfo info,
                                                   juce::File localSkin,
                                                   juce::String error)> onDone)
    {
        fetchRandomSkinAsync (false, std::move (onDone));
    }
    void fetchRandomSkinAsync (bool shapedOnly,
                               std::function<void (bool ok,
                                                   MuseumSkinInfo info,
                                                   juce::File localSkin,
                                                   juce::String error)> onDone);

    // Pick a random WMP Classic (.wmz) skin from Archive.org and download it
    void fetchRandomWmpSkinAsync (std::function<void (bool ok,
                                                      MuseumSkinInfo info,
                                                      juce::File localSkin,
                                                      juce::String error)> onDone);

    // Pick a random WMP Archive (.wmz) skin from the 3 deduplicated Archive.org collections and download it
    void fetchRandomWmpArchiveSkinAsync (std::function<void (bool ok,
                                                             MuseumSkinInfo info,
                                                             juce::File localSkin,
                                                             juce::String error)> onDone);

    // Pick a random Pling OSS (.wsz/.zip) skin and download it
    void fetchRandomPlingSkinAsync (std::function<void (bool ok,
                                                        MuseumSkinInfo info,
                                                        juce::File localSkin,
                                                        juce::String error)> onDone);

    using DownloadDoneCallback     = std::function<void (bool ok,
                                                         juce::File localSkin,
                                                         juce::String error)>;
    using DownloadProgressCallback = std::function<void (juce::int64 bytesDownloaded,
                                                         juce::int64 totalBytes)>;

    // Download a skin (.wsz, .zip, or .wmz) into local cache via dedicated downloadPool_
    // (returns immediately if already cached; deduplicates concurrent clicks on the same md5;
    //  streams directly to a .part temp file with Range resume + stall watchdog + atomic rename;
    //  refreshes expired Pling JWT links once on HTTP 401/403/410;
    //  ALWAYS invokes onDone unless the client itself is destroyed).
    void downloadSkinAsync (const MuseumSkinInfo& info,
                            DownloadDoneCallback onDone,
                            DownloadProgressCallback onProgress = {});

    // Query or cancel in-flight skin downloads independently of catalog/thumbnail browsing.
    bool isDownloadActive (const juce::String& md5) const;
    std::vector<ActiveDownloadStatus> getActiveDownloadsSnapshot() const;
    void cancelAllDownloads();

    // Fetch & cache skin screenshot PNG as SoftwareImageType (GL/macOS safe).
    // For WMP Archive skins without web thumbnails, lazily extracts main background via HTTP 206 Range.
    // On failure, invokes onDone(md5, juce::Image()) so UI can show a clean placeholder without infinite retries.
    void fetchThumbnailAsync (const MuseumSkinInfo& info,
                              std::function<void (juce::String md5, juce::Image img)> onDone);

    // Non-blocking (<0.1ms): invalidates catalog/thumbnail callbacks, cancels in-flight
    // catalog/thumbnail HTTP streams, and drops queued browse/thumbnail jobs without
    // killing active skin downloads or blocking the message thread.
    void cancelPendingJobs();

    // Local cache & import helpers (supports .wsz, .zip, and .wmz)
    static std::vector<MuseumSkinInfo> listLocalCachedSkins();
    static juce::File findCachedSkinFile (const juce::String& md5);
    static juce::File importLocalSkinToCache (const juce::File& sourceSkinFile);
    static bool deleteCachedSkin (const MuseumSkinInfo& info);

    struct ActiveStreamRegistry;
    struct DownloadRegistry;
    struct SharedCatalogCache;

private:
    struct DownloadStallWatchdog;

    static constexpr const char* kGraphqlEndpoint           = "https://skins.webamp.org/graphql";
    static constexpr const char* kArchiveMetadataBaseUrl    = "https://archive.org/metadata/";
    static constexpr const char* kArchiveDownloadBaseUrl    = "https://archive.org/download/";
    static constexpr const char* kWmpClassicArchiveId       = "windowsmediaplayerskinscollection";
    static constexpr const char* kPlingOcsContentBaseUrl    = "https://api.pling.com/ocs/v1/content/data";

    std::shared_ptr<std::atomic<bool>>     alive_;
    std::shared_ptr<std::atomic<int>>      generation_;
    std::shared_ptr<ActiveStreamRegistry>  activeStreams_;
    std::shared_ptr<ActiveStreamRegistry>  downloadStreams_;
    std::shared_ptr<DownloadRegistry>      downloadRegistry_;
    std::shared_ptr<SharedCatalogCache>    catalogCache_;
    std::shared_ptr<juce::ThreadPool>      pool_         = std::make_shared<juce::ThreadPool> (2);
    std::shared_ptr<juce::ThreadPool>      thumbPool_    = std::make_shared<juce::ThreadPool> (2);
    std::shared_ptr<juce::ThreadPool>      downloadPool_ = std::make_shared<juce::ThreadPool> (2);
    std::shared_ptr<juce::ThreadPool>      cancelPool_   = std::make_shared<juce::ThreadPool> (1);
    std::unique_ptr<DownloadStallWatchdog> watchdog_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampSkinMuseumClient)
};

} // namespace y2k::winamp
