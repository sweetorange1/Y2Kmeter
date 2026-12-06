// ============================================================================
// Y2KWorkshop.cpp
//   Dispatch layer for y2k::steam::workshop (ZERO Steamworks headers/symbols).
// ============================================================================
#include "source/steam/Y2KWorkshop.h"

#include <algorithm>
#include <atomic>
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

    const Backend* activeBackend() noexcept
    {
        return backendSlot().load (std::memory_order_acquire);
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
        return activeBackend();
    }

    void notifySteamInitialised()
    {
        if (const auto* b = activeBackend(); b != nullptr && b->onSteamInitialised != nullptr)
            b->onSteamInitialised();
    }

    void notifySteamShutdown()
    {
        if (const auto* b = activeBackend(); b != nullptr && b->onSteamShutdown != nullptr)
            b->onSteamShutdown();
    }

    void notifyItemsChanged (ItemId itemId)
    {
        // Snapshot callbacks before invoking in case a listener adds/removes itself.
        auto copy = listenerState().entries;
        for (const auto& entry : copy)
            if (entry.cb)
                entry.cb (itemId);
    }
} // namespace detail

bool backendLinked()
{
    return activeBackend() != nullptr;
}

bool available()
{
    const auto* b = activeBackend();
    return b != nullptr && b->available != nullptr && b->available();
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

std::string getItemWebUrl (ItemId id)
{
    return "https://steamcommunity.com/sharedfiles/filedetails/?id=" + std::to_string (id);
}

std::string getWorkshopHubWebUrl()
{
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
