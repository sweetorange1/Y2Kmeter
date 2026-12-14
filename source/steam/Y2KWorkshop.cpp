// ============================================================================
// Y2KWorkshop.cpp
//   Dispatch layer for y2k::steam::workshop (ZERO Steamworks headers/symbols).
// ============================================================================
#include "source/steam/Y2KWorkshop.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <utility>

namespace y2k::steam::workshop
{

namespace
{
    std::atomic<const Backend*>& backendSlot() noexcept
    {
        static std::atomic<const Backend*> s { nullptr };
        return s;
    }

    std::atomic<const Backend*>& communityBackendSlot() noexcept
    {
        static std::atomic<const Backend*> s { nullptr };
        return s;
    }

    std::atomic<int>& activeSourceSlot() noexcept
    {
        static std::atomic<int> s { static_cast<int> (ActiveSource::steam) };
        return s;
    }

    const Backend* steamBackend() noexcept
    {
        return backendSlot().load (std::memory_order_acquire);
    }

    const Backend* webBackend() noexcept
    {
        return communityBackendSlot().load (std::memory_order_acquire);
    }

    const Backend* activeBackend() noexcept
    {
        const auto src = static_cast<ActiveSource> (activeSourceSlot().load (std::memory_order_acquire));
        if (src == ActiveSource::communityWeb)
        {
            if (const auto* w = webBackend())
                return w;
        }
        if (const auto* s = steamBackend())
            return s;
        return webBackend();
    }

    struct ListenerEntry
    {
        int                         token = 0;
        std::function<void (ItemId)> cb;
    };

    struct ListenerState
    {
        int                        nextToken = 1;
        std::vector<ListenerEntry> entries;
    };

    ListenerState& listenerState()
    {
        static ListenerState st;
        return st;
    }
} // namespace

namespace detail
{
    void installBackend (const Backend* backend) noexcept
    {
        backendSlot().store (backend, std::memory_order_release);
    }

    const Backend* backend() noexcept
    {
        return steamBackend();
    }

    void installCommunityBackend (const Backend* backend) noexcept
    {
        communityBackendSlot().store (backend, std::memory_order_release);
    }

    const Backend* communityBackend() noexcept
    {
        return webBackend();
    }

    void notifySteamInitialised()
    {
        if (const auto* b = steamBackend(); b != nullptr && b->onSteamInitialised != nullptr)
            b->onSteamInitialised();
    }

    void notifySteamShutdown()
    {
        if (const auto* b = steamBackend(); b != nullptr && b->onSteamShutdown != nullptr)
            b->onSteamShutdown();
    }

    void notifyItemsChanged (ItemId itemId)
    {
        // Snapshot tokens only and re-lookup live entries so if an earlier callback destroys
        // and unsubscribes a later listener, the destroyed listener is never invoked.
        std::vector<int> tokens;
        {
            const auto& entries = listenerState().entries;
            tokens.reserve (entries.size());
            for (const auto& entry : entries)
                tokens.push_back (entry.token);
        }
        for (const int tok : tokens)
        {
            std::function<void (ItemId)> cb;
            for (const auto& entry : listenerState().entries)
            {
                if (entry.token == tok)
                {
                    cb = entry.cb;
                    break;
                }
            }
            if (cb)
                cb (itemId);
        }
    }
} // namespace detail

std::string formatWorkshopCodeId (ItemId id)
{
    if (id == 0 || isCommunitySubmissionId (id))
        return {};
    bool isSteam = true;
    uint64_t raw = id;
    if (isCommunityItemId (id))
        decodeCommunityItemId (id, isSteam, raw);
    if (raw == 0)
        return {};
    return std::string (isSteam ? "S" : "W") + std::to_string (raw);
}

std::string formatWorkshopPointer (ItemId id)
{
    const auto code = formatWorkshopCodeId (id);
    return code.empty() ? std::string {} : ("Y2K-WKS://" + code);
}

bool backendLinked()
{
    return steamBackend() != nullptr;
}

bool available()
{
    const auto* b = steamBackend();
    return b != nullptr && b->available != nullptr && b->available();
}

bool communityBackendLinked()
{
    return webBackend() != nullptr;
}

bool communityAvailable()
{
    const auto* b = webBackend();
    return b != nullptr && b->available != nullptr && b->available();
}

bool anyWorkshopBackendLinked()
{
    return steamBackend() != nullptr || webBackend() != nullptr;
}

bool activeSourceAvailable()
{
    const auto* b = activeBackend();
    return b != nullptr && b->available != nullptr && b->available();
}

ActiveSource getActiveSource() noexcept
{
    const auto src = static_cast<ActiveSource> (activeSourceSlot().load (std::memory_order_acquire));
    if (src == ActiveSource::communityWeb && webBackend() != nullptr)
        return ActiveSource::communityWeb;
    if (steamBackend() != nullptr)
        return ActiveSource::steam;
    if (webBackend() != nullptr)
        return ActiveSource::communityWeb;
    return ActiveSource::steam;
}

void setActiveSource (ActiveSource source) noexcept
{
    activeSourceSlot().store (static_cast<int> (source), std::memory_order_release);
}

bool isCommunitySourceActive() noexcept
{
    return getActiveSource() == ActiveSource::communityWeb && webBackend() != nullptr;
}

std::vector<ItemId> getSubscribedItemIds()
{
    const auto* b = activeBackend();
    if (b == nullptr || b->getSubscribedItemIds == nullptr)
        return {};
    return b->getSubscribedItemIds();
}

LocalItemState getLocalItemState (ItemId id)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->getLocalItemState == nullptr)
        return {};
    return b->getLocalItemState (id);
}

bool requestDownload (ItemId id, bool highPriority)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->requestDownload == nullptr)
        return false;
    return b->requestDownload (id, highPriority);
}

bool queryBrowse (const QueryRequest& req, std::function<void (QueryResult)> cb)
{
    const auto* b = activeBackend();
    if (b == nullptr || b->queryBrowse == nullptr)
    {
        if (cb)
        {
            QueryResult r;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->queryBrowse (req, std::move (cb));
}

bool queryUserPublished (uint32_t page, std::function<void (QueryResult)> cb)
{
    const auto* b = activeBackend();
    if (b == nullptr || b->queryUserPublished == nullptr)
    {
        if (cb)
        {
            QueryResult r;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->queryUserPublished (page, std::move (cb));
}

bool queryItemDetails (const std::vector<ItemId>& ids, std::function<void (QueryResult)> cb)
{
    const auto* b = activeBackend();
    if (b == nullptr || b->queryItemDetails == nullptr)
    {
        if (cb)
        {
            QueryResult r;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->queryItemDetails (ids, std::move (cb));
}

bool subscribe (ItemId id, std::function<void (ActionResult)> cb)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->subscribe == nullptr)
    {
        if (cb)
        {
            ActionResult r;
            r.itemId       = id;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->subscribe (id, std::move (cb));
}

bool unsubscribe (ItemId id, std::function<void (ActionResult)> cb)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->unsubscribe == nullptr)
    {
        if (cb)
        {
            ActionResult r;
            r.itemId       = id;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->unsubscribe (id, std::move (cb));
}

bool voteUp (ItemId id, bool up, std::function<void (ActionResult)> cb)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->voteUp == nullptr)
    {
        if (cb)
        {
            ActionResult r;
            r.itemId       = id;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->voteUp (id, up, std::move (cb));
}

bool deleteItem (ItemId id, std::function<void (ActionResult)> cb)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->deleteItem == nullptr)
    {
        if (cb)
        {
            ActionResult r;
            r.itemId       = id;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->deleteItem (id, std::move (cb));
}

bool publishItem (const PublishRequest& req, std::function<void (PublishResult)> cb)
{
    const auto* b = activeBackend();
    if (b == nullptr || b->publishItem == nullptr)
    {
        if (cb)
        {
            PublishResult r;
            r.errorMessage = "Steam Workshop backend is not available.";
            cb (std::move (r));
        }
        return false;
    }
    return b->publishItem (req, std::move (cb));
}

UploadProgress getUploadProgress()
{
    const auto* b = activeBackend();
    if (b == nullptr || b->getUploadProgress == nullptr)
        return {};
    return b->getUploadProgress();
}

int addItemsChangedListener (std::function<void (ItemId)> cb)
{
    if (! cb)
        return 0;
    auto& st = listenerState();
    const int tok = st.nextToken++;
    st.entries.push_back ({ tok, std::move (cb) });
    return tok;
}

void removeItemsChangedListener (int token)
{
    if (token <= 0)
        return;
    auto& entries = listenerState().entries;
    entries.erase (std::remove_if (entries.begin(), entries.end(),
                                   [token] (const ListenerEntry& e) { return e.token == token; }),
                   entries.end());
}

namespace
{
    std::string resolveCommunityWebBaseUrl()
    {
        std::string raw;
       #if defined (_WIN32)
        char* buf = nullptr;
        size_t len = 0;
        if (_dupenv_s (&buf, &len, "Y2K_WORKSHOP_BASE_URL") == 0 && buf != nullptr)
        {
            raw = buf;
            std::free (buf);
        }
       #else
        if (const char* v = std::getenv ("Y2K_WORKSHOP_BASE_URL"))
            raw = v;
       #endif
        while (! raw.empty() && (raw.back() == ' ' || raw.back() == '\t' || raw.back() == '/'))
            raw.pop_back();
        size_t start = 0;
        while (start < raw.size() && (raw[start] == ' ' || raw[start] == '\t'))
            ++start;
        if (start > 0)
            raw.erase (0, start);
        if (raw.rfind ("http://", 0) == 0 || raw.rfind ("https://", 0) == 0)
            return raw;
        return "https://iisaacbeats.cn";
    }
} // namespace

std::string getItemWebUrl (ItemId id)
{
    if (isCommunitySubmissionId (id))
        return resolveCommunityWebBaseUrl() + "/workshop.html";
    if (isCommunityItemId (id) || isCommunitySourceActive())
        return resolveCommunityWebBaseUrl() + "/workshop.html?id=" + formatWorkshopCodeId (id);
    return "https://steamcommunity.com/sharedfiles/filedetails/?id=" + std::to_string (id);
}

std::string getWorkshopHubWebUrl()
{
    if (isCommunitySourceActive())
        return resolveCommunityWebBaseUrl() + "/workshop.html";
    return "https://steamcommunity.com/app/" + std::to_string (kAppId) + "/workshop/";
}

std::string getLegalAgreementWebUrl()
{
    return "https://steamcommunity.com/sharedfiles/workshoplegalagreement";
}

std::string getItemSteamClientUrl (ItemId id)
{
    return "steam://url/CommunityFilePage/" + std::to_string (id);
}

std::string getWorkshopHubSteamClientUrl()
{
    return "steam://url/SteamWorkshopPage/" + std::to_string (kAppId);
}

std::string getLegalAgreementSteamClientUrl()
{
    return "steam://openurl/" + getLegalAgreementWebUrl();
}

bool openItemInSteamOverlay (ItemId id)
{
    const auto* b = activeBackend();
    if (id == 0 || b == nullptr || b->openUrlInOverlay == nullptr)
        return false;
    const auto url = getItemWebUrl (id);
    return b->openUrlInOverlay (url.c_str());
}

bool openWorkshopHubInSteamOverlay()
{
    const auto* b = activeBackend();
    if (b == nullptr || b->openUrlInOverlay == nullptr)
        return false;
    const auto url = getWorkshopHubWebUrl();
    return b->openUrlInOverlay (url.c_str());
}

bool openLegalAgreementInSteamOverlay()
{
    const auto* b = activeBackend();
    if (b == nullptr || b->openUrlInOverlay == nullptr)
        return false;
    const auto url = getLegalAgreementWebUrl();
    return b->openUrlInOverlay (url.c_str());
}

} // namespace y2k::steam::workshop
