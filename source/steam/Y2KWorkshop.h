// ============================================================================
// Y2KWorkshop.h
//   Steam Workshop (ISteamUGC) facade for Y2K Meter.
//
//   Strict Steam Isolation (matches STEAM_OVERVIEW.md invariants):
//     - Contains ZERO <steam/*.h> headers and ZERO JUCE headers.
//     - Compiled into Y2Kmeter_SharedCode; when no backend is installed
//       (default installer / macOS / VST3 / AU), every function degrades
//       silently with zero Steamworks symbol dependencies.
//     - The real ISteamUGC backend (Y2KWorkshopSteamworks.cpp) is compiled
//       ONLY into Y2Kmeter_Standalone when Y2K_STEAM_BUILD=ON and registers
//       itself at static initialization before main().
//
//   Thread contract: all functions must be called on the message thread.
// ============================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace y2k::steam::workshop
{

using ItemId = uint64_t;
constexpr uint32_t kAppId = 4972120u;

// Namespaced ItemId encoding for iisaacbeats.cn Community Web Workshop items so
// Steam PublishedFileId (~10 digits), self-hosted W<id>, mirrored S<id>, and
// pending/rejected community submissions SUB-<hex> never collide with 0 or each other.
constexpr ItemId kCommunityWebIdBit   = (1ull << 62); // Community direct W<id>
constexpr ItemId kCommunitySteamIdBit = (1ull << 63); // Community-synced Steam S<id>
constexpr ItemId kCommunitySubIdMask  = (kCommunityWebIdBit | kCommunitySteamIdBit); // Pending/Rejected SUB-<hex>
constexpr ItemId kCommunityRawIdMask  = ((1ull << 62) - 1ull);

enum class ActiveSource : int
{
    steam        = 0,
    communityWeb = 1
};

enum class SubmissionStatus : int
{
    published = 0, // Normal live Steam or approved Community Web item
    pending   = 1, // Community Web submission awaiting manual review
    rejected  = 2  // Community Web submission rejected by reviewer
};

inline bool isCommunitySubmissionId (ItemId id) noexcept
{
    return (id & kCommunitySubIdMask) == kCommunitySubIdMask && (id & kCommunityRawIdMask) != 0;
}

inline ItemId encodeCommunitySubmissionId (const std::string& subCode) noexcept
{
    if (subCode.empty())
        return 0;
    uint64_t h = 14695981039346656037ull; // FNV-1a 64-bit
    for (unsigned char c : subCode)
    {
        if (c >= 'a' && c <= 'z')
            c = static_cast<unsigned char> (c - 'a' + 'A');
        h ^= static_cast<uint64_t> (c);
        h *= 1099511628211ull;
    }
    uint64_t raw = h & kCommunityRawIdMask;
    if (raw == 0)
        raw = 1;
    return kCommunitySubIdMask | raw;
}

inline ItemId encodeCommunityItemId (bool isSteamSource, uint64_t rawId) noexcept
{
    const uint64_t masked = rawId & kCommunityRawIdMask;
    if (masked == 0) return 0;
    return masked | (isSteamSource ? kCommunitySteamIdBit : kCommunityWebIdBit);
}

inline bool isCommunityItemId (ItemId id) noexcept
{
    return (id & (kCommunityWebIdBit | kCommunitySteamIdBit)) != 0;
}

inline bool decodeCommunityItemId (ItemId id, bool& outIsSteamSource, uint64_t& outRawId) noexcept
{
    if (isCommunitySubmissionId (id))
    {
        outIsSteamSource = false;
        outRawId         = 0;
        return false;
    }
    if ((id & kCommunitySteamIdBit) != 0)
    {
        outIsSteamSource = true;
        outRawId         = id & kCommunityRawIdMask;
        return outRawId != 0;
    }
    if ((id & kCommunityWebIdBit) != 0)
    {
        outIsSteamSource = false;
        outRawId         = id & kCommunityRawIdMask;
        return outRawId != 0;
    }
    outIsSteamSource = true;
    outRawId         = id;
    return false;
}

std::string formatWorkshopCodeId  (ItemId id); // "S3456789012" or "W42"
std::string formatWorkshopPointer (ItemId id); // "Y2K-WKS://S3456789012" or "Y2K-WKS://W42"

enum class QuerySort : int
{
    popular        = 0,
    mostSubscribed = 1,
    newest         = 2,
    lastUpdated    = 3
};

enum class Visibility : int
{
    publicVis   = 0,
    friendsOnly = 1,
    privateVis  = 2
};

enum class UploadStage : int
{
    invalid           = 0,
    preparingConfig   = 1,
    preparingContent  = 2,
    uploadingContent  = 3,
    uploadingPreview  = 4,
    committingChanges = 5
};

struct LocalItemState
{
    bool        subscribed      = false;
    bool        installed       = false;
    bool        needsUpdate     = false;
    bool        downloading     = false;
    uint64_t    bytesDownloaded = 0;
    uint64_t    bytesTotal      = 0;
    std::string installFolder;
    uint64_t    sizeOnDisk      = 0;
    uint32_t    timestamp       = 0;
};

struct ItemInfo
{
    ItemId                   id            = 0;
    std::string              title;
    std::string              description;
    std::string              authorName;
    uint64_t                 ownerSteamId  = 0;
    std::string              previewUrl;
    std::vector<std::string> tags;
    std::string              metadata;
    uint32_t                 timeCreated   = 0;
    uint32_t                 timeUpdated   = 0;
    uint32_t                 votesUp       = 0;
    uint32_t                 votesDown     = 0;
    uint64_t                 subscriptions = 0;
    Visibility               visibility    = Visibility::publicVis;

    SubmissionStatus         submissionStatus = SubmissionStatus::published;
    std::string              submissionCode;   // Non-empty ("SUB-XXXXXXXX") for pending/rejected community submissions
    std::string              rejectReason;     // Optional moderation reason when rejected

    LocalItemState           local;
};

struct QueryRequest
{
    QuerySort                sort        = QuerySort::newest;
    uint32_t                 page        = 1;
    std::string              searchText;
    std::vector<std::string> requiredTags;
    bool                     bypassCache = false;
};

struct QueryResult
{
    bool                  ok            = false;
    int                   resultCode    = 0;
    std::string           errorMessage;
    uint32_t              totalMatching = 0;
    std::vector<ItemInfo> items;
};

struct PublishRequest
{
    ItemId                   existingItemId = 0; // 0 = create new item
    std::string              existingSubmissionCode; // Non-empty = revise & resubmit pending/rejected SUB-XXXX
    std::string              title;
    std::string              description;
    std::string              changeNote;
    Visibility               visibility     = Visibility::publicVis;
    std::vector<std::string> tags;
    std::string              contentFolder;      // UTF-8 path to staged folder
    std::string              previewFile;        // UTF-8 path to < 1 MB preview image
    std::string              metadata;           // Optional metadata JSON (<= 10 KB)
};

struct PublishResult
{
    bool        ok                  = false;
    int         resultCode          = 0;
    ItemId      itemId              = 0;
    bool        needsLegalAgreement = false;
    std::string errorMessage;
};

struct UploadProgress
{
    bool        active         = false;
    UploadStage stage          = UploadStage::invalid;
    uint64_t    bytesProcessed = 0;
    uint64_t    bytesTotal     = 0;
};

struct ActionResult
{
    bool        ok         = false;
    int         resultCode = 0;
    ItemId      itemId     = 0;
    std::string errorMessage;
};

// ----------------------------------------------------------------------------
// Runtime-registered backend function table (installed by Steamworks TU or test)
// ----------------------------------------------------------------------------
struct Backend
{
    void           (*onSteamInitialised)()                                                      = nullptr;
    void           (*onSteamShutdown)()                                                         = nullptr;
    bool           (*available)()                                                               = nullptr;
    std::vector<ItemId> (*getSubscribedItemIds)()                                               = nullptr;
    LocalItemState (*getLocalItemState) (ItemId id)                                             = nullptr;
    bool           (*requestDownload)   (ItemId id, bool highPriority)                          = nullptr;
    bool           (*queryBrowse)       (const QueryRequest& req,
                                         std::function<void (QueryResult)> cb)                  = nullptr;
    bool           (*queryUserPublished)(uint32_t page,
                                         std::function<void (QueryResult)> cb)                  = nullptr;
    bool           (*queryItemDetails)  (const std::vector<ItemId>& ids,
                                         std::function<void (QueryResult)> cb)                  = nullptr;
    bool           (*subscribe)         (ItemId id, std::function<void (ActionResult)> cb)      = nullptr;
    bool           (*unsubscribe)       (ItemId id, std::function<void (ActionResult)> cb)      = nullptr;
    bool           (*voteUp)            (ItemId id, bool up,
                                         std::function<void (ActionResult)> cb)                 = nullptr;
    bool           (*deleteItem)        (ItemId id, std::function<void (ActionResult)> cb)      = nullptr;
    bool           (*publishItem)       (const PublishRequest& req,
                                         std::function<void (PublishResult)> cb)                = nullptr;
    UploadProgress (*getUploadProgress)()                                                       = nullptr;
    bool           (*openUrlInOverlay)  (const char* url)                                       = nullptr;
};

namespace detail
{
    void           installBackend (const Backend* backend) noexcept;
    const Backend* backend() noexcept;

    // Cross-platform Community Web Workshop backend (iisaacbeats.cn; zero Steam dependency)
    void           installCommunityBackend (const Backend* backend) noexcept;
    const Backend* communityBackend() noexcept;

    // Lifecycle hooks invoked by Y2KSteamSteamworks.cpp after SteamAPI_Init()
    // and before SteamAPI_Shutdown().
    void notifySteamInitialised();
    void notifySteamShutdown();

    // Invoked by the active backend when Steam or Web Workshop updates local item state.
    // itemId == 0 signals a general subscription list refresh.
    void notifyItemsChanged (ItemId itemId);
}

// ----------------------------------------------------------------------------
// Public API (message thread only)
// ----------------------------------------------------------------------------

// Steam-specific probes (preserved strictly for Steam isolation contract)
bool backendLinked();
bool available();

// Dual-source / Community Web Workshop probes & switcher
bool         communityBackendLinked();
bool         communityAvailable();
bool         anyWorkshopBackendLinked();
bool         activeSourceAvailable();
ActiveSource getActiveSource() noexcept;
void         setActiveSource (ActiveSource source) noexcept;
bool         isCommunitySourceActive() noexcept;

std::vector<ItemId> getSubscribedItemIds();
LocalItemState      getLocalItemState (ItemId id);
bool                requestDownload   (ItemId id, bool highPriority = true);

bool queryBrowse        (const QueryRequest& req, std::function<void (QueryResult)> cb);
bool queryUserPublished (uint32_t page, std::function<void (QueryResult)> cb);
bool queryItemDetails   (const std::vector<ItemId>& ids, std::function<void (QueryResult)> cb);

bool subscribe          (ItemId id, std::function<void (ActionResult)> cb);
bool unsubscribe        (ItemId id, std::function<void (ActionResult)> cb);
bool voteUp             (ItemId id, bool up, std::function<void (ActionResult)> cb);
bool deleteItem         (ItemId id, std::function<void (ActionResult)> cb);

bool           publishItem       (const PublishRequest& req, std::function<void (PublishResult)> cb);
UploadProgress getUploadProgress ();

// Listener registration for live Workshop item install/download/subscription updates.
int  addItemsChangedListener    (std::function<void (ItemId)> cb);
void removeItemsChangedListener (int token);

// Steam Overlay web openers (return false if Steam Overlay is unavailable so
// caller can fall back to the OS default browser).
bool        openItemInSteamOverlay           (ItemId id);
bool        openWorkshopHubInSteamOverlay    ();
bool        openLegalAgreementInSteamOverlay ();

std::string getItemWebUrl                   (ItemId id);
std::string getWorkshopHubWebUrl            ();
std::string getLegalAgreementWebUrl         ();

// Standalone Steam desktop client protocol URIs (steam://...) so opening
// Steam Community pages uses Steam's own independent window rather than
// injecting the in-game Steam Overlay on top of a compact Y2K Meter window.
std::string getItemSteamClientUrl           (ItemId id);
std::string getWorkshopHubSteamClientUrl    ();
std::string getLegalAgreementSteamClientUrl ();

} // namespace y2k::steam::workshop
