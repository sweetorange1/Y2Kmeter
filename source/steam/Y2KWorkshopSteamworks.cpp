// ============================================================================
// Y2KWorkshopSteamworks.cpp
//   Real Steamworks ISteamUGC backend for Y2K Meter Workshop.
//
//   Compiled ONLY into Y2Kmeter_Standalone when Y2K_STEAM_BUILD=ON.
//   Registers itself into y2k::steam::workshop before main(); all STEAM_CALLBACK
//   and CCallResult handlers live inside a session object created strictly after
//   SteamAPI_Init() and destroyed strictly before SteamAPI_Shutdown().
// ============================================================================
#include "Y2KWorkshop.h"
#include "Y2KSteam.h"

#if Y2K_STEAM

#include <juce_events/juce_events.h>
#include <steam/steam_api.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace y2k::steam::workshop
{

namespace
{
    constexpr AppId_t kSteamAppId = 4972120;

    std::string formatEResult (EResult r)
    {
        switch (r)
        {
            case k_EResultOK:                      return "OK";
            case k_EResultNoConnection:            return "No connection to Steam (EResult 3)";
            case k_EResultAccessDenied:            return "Access denied - check Workshop permissions or visibility (EResult 15)";
            case k_EResultTimeout:                 return "Steam request timed out (EResult 16)";
            case k_EResultBanned:                  return "Account or item is restricted on Steam (EResult 17)";
            case k_EResultFileNotFound:            return "Workshop file not found (EResult 9)";
            case k_EResultInsufficientPrivilege:   return "Insufficient Steam privilege (EResult 24)";
            case k_EResultLimitExceeded:           return "Limit exceeded (check preview < 1 MB or quota) (EResult 25)";
            case k_EResultInvalidParam:            return "Invalid Workshop parameter (EResult 8)";
            case k_EResultBusy:                    return "Steam Workshop is busy, try again (EResult 10)";
            case k_EResultRateLimitExceeded:       return "Rate limit exceeded, wait briefly and retry (EResult 84)";
            case k_EResultNotLoggedOn:             return "Not signed in to Steam (EResult 21)";
            case k_EResultServiceUnavailable:      return "Steam Workshop service temporarily unavailable (EResult 20)";
            case k_EResultLockingFailed:           return "Steam Workshop locking failed (EResult 33)";
            default:                               return "Steam error (EResult " + std::to_string ((int) r) + ")";
        }
    }

    EUGCQuery toSteamQuerySort (QuerySort s, bool hasSearch)
    {
        if (hasSearch)
            return k_EUGCQuery_RankedByTextSearch;
        switch (s)
        {
            case QuerySort::mostSubscribed: return k_EUGCQuery_RankedByTotalUniqueSubscriptions;
            case QuerySort::newest:         return k_EUGCQuery_RankedByPublicationDate;
            case QuerySort::lastUpdated:    return k_EUGCQuery_RankedByLastUpdatedDate;
            case QuerySort::popular:
            default:                        return k_EUGCQuery_RankedByVote;
        }
    }

    ERemoteStoragePublishedFileVisibility toSteamVisibility (Visibility v)
    {
        switch (v)
        {
            case Visibility::friendsOnly: return k_ERemoteStoragePublishedFileVisibilityFriendsOnly;
            case Visibility::privateVis:  return k_ERemoteStoragePublishedFileVisibilityPrivate;
            case Visibility::publicVis:
            default:                      return k_ERemoteStoragePublishedFileVisibilityPublic;
        }
    }

    Visibility fromSteamVisibility (ERemoteStoragePublishedFileVisibility v)
    {
        switch (v)
        {
            case k_ERemoteStoragePublishedFileVisibilityFriendsOnly: return Visibility::friendsOnly;
            case k_ERemoteStoragePublishedFileVisibilityPrivate:     return Visibility::privateVis;
            default:                                                 return Visibility::publicVis;
        }
    }

    std::vector<std::string> splitTagsCsv (const char* csv)
    {
        std::vector<std::string> out;
        if (csv == nullptr || csv[0] == '\0')
            return out;

        std::stringstream ss (csv);
        std::string part;
        while (std::getline (ss, part, ','))
        {
            const auto first = part.find_first_not_of (" \t\r\n");
            if (first == std::string::npos)
                continue;
            const auto last = part.find_last_not_of (" \t\r\n");
            out.push_back (part.substr (first, last - first + 1));
        }
        return out;
    }

    LocalItemState readLocalStateFromSteam (PublishedFileId_t id)
    {
        LocalItemState st;
        auto* ugc = SteamUGC();
        if (ugc == nullptr || id == 0)
            return st;

        const uint32 flags = ugc->GetItemState (id);
        st.subscribed  = (flags & k_EItemStateSubscribed) != 0;
        st.installed   = (flags & k_EItemStateInstalled) != 0;
        st.needsUpdate = (flags & k_EItemStateNeedsUpdate) != 0;
        st.downloading = (flags & (k_EItemStateDownloading | k_EItemStateDownloadPending)) != 0;

        if (st.downloading || st.needsUpdate)
        {
            uint64 dl = 0, total = 0;
            if (ugc->GetItemDownloadInfo (id, &dl, &total))
            {
                st.bytesDownloaded = dl;
                st.bytesTotal      = total;
            }
        }

        if (st.installed)
        {
            uint64 diskSize = 0;
            uint32 ts       = 0;
            std::array<char, 2048> pathBuf {};
            if (ugc->GetItemInstallInfo (id, &diskSize, pathBuf.data(),
                                         (uint32) pathBuf.size(), &ts))
            {
                st.sizeOnDisk    = diskSize;
                st.timestamp     = ts;
                st.installFolder = pathBuf.data();
            }
        }

        return st;
    }

    std::string resolveAuthorName (uint64 steamId64)
    {
        if (steamId64 == 0)
            return {};
        if (auto* friends = SteamFriends())
        {
            CSteamID sid (steamId64);
            // Trigger async fetch if not cached yet; returns persona name if already cached
            friends->RequestUserInformation (sid, true);
            if (const char* name = friends->GetFriendPersonaName (sid);
                name != nullptr && name[0] != '\0' && std::strcmp (name, "[unknown]") != 0)
            {
                return name;
            }
        }
        return "Steam User";
    }

    // ========================================================================
    // WorkshopSession: lives strictly between SteamAPI_Init & SteamAPI_Shutdown
    // ========================================================================
    class WorkshopSession
    {
    public:
        WorkshopSession() = default;
        ~WorkshopSession()
        {
            if (aliveFlag_ != nullptr)
                aliveFlag_->store (false, std::memory_order_release);
            activeUpdateHandle_ = k_UGCUpdateHandleInvalid;
            if (auto* ugc = SteamUGC())
            {
                for (auto& q : pendingQueries_)
                    if (q != nullptr && q->handle != k_UGCQueryHandleInvalid)
                        ugc->ReleaseQueryUGCRequest (q->handle);
            }
            pendingQueries_.clear();
            pendingSubscribes_.clear();
            pendingUnsubscribes_.clear();
            pendingVotes_.clear();
            pendingDeletes_.clear();
            retiredQueries_.clear();
            retiredSubscribes_.clear();
            retiredUnsubscribes_.clear();
            retiredVotes_.clear();
            retiredDeletes_.clear();
            createItemCall_.Cancel();
            submitUpdateCall_.Cancel();
        }

        bool queryBrowse (const QueryRequest& req, std::function<void (QueryResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr)
                return false;

            const bool hasSearch = ! req.searchText.empty();
            const uint32 page = req.page > 0 ? req.page : 1u;
            const UGCQueryHandle_t handle = ugc->CreateQueryAllUGCRequest (
                toSteamQuerySort (req.sort, hasSearch),
                k_EUGCMatchingUGCType_Items_ReadyToUse,
                kSteamAppId, kSteamAppId, page);

            if (handle == k_UGCQueryHandleInvalid)
                return false;

            ugc->SetReturnLongDescription (handle, true);
            ugc->SetReturnMetadata (handle, true);
            ugc->SetAllowCachedResponse (handle, req.bypassCache ? 0u : 30u);
            if (hasSearch)
                ugc->SetSearchText (handle, req.searchText.c_str());

            for (const auto& tag : req.requiredTags)
                if (! tag.empty())
                    ugc->AddRequiredTag (handle, tag.c_str());

            return dispatchQuery (handle, std::move (cb));
        }

        bool queryUserPublished (uint32_t page, std::function<void (QueryResult)> cb)
        {
            auto* ugc  = SteamUGC();
            auto* user = SteamUser();
            if (ugc == nullptr || user == nullptr)
                return false;

            const AccountID_t acct = user->GetSteamID().GetAccountID();
            const UGCQueryHandle_t handle = ugc->CreateQueryUserUGCRequest (
                acct,
                k_EUserUGCList_Published,
                k_EUGCMatchingUGCType_Items_ReadyToUse,
                k_EUserUGCListSortOrder_LastUpdatedDesc,
                kSteamAppId, kSteamAppId,
                page > 0 ? page : 1u);

            if (handle == k_UGCQueryHandleInvalid)
                return false;

            ugc->SetReturnLongDescription (handle, true);
            ugc->SetReturnMetadata (handle, true);
            return dispatchQuery (handle, std::move (cb));
        }

        bool queryItemDetails (const std::vector<ItemId>& ids, std::function<void (QueryResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr)
                return false;

            if (ids.empty())
            {
                if (cb)
                {
                    QueryResult empty;
                    empty.ok = true;
                    cb (std::move (empty));
                }
                return true;
            }

            const uint32 count = (uint32) std::min<size_t> (ids.size(), kNumUGCResultsPerPage);
            std::vector<PublishedFileId_t> rawIds (count);
            for (uint32 i = 0; i < count; ++i)
                rawIds[i] = ids[i];

            const UGCQueryHandle_t handle = ugc->CreateQueryUGCDetailsRequest (rawIds.data(), count);
            if (handle == k_UGCQueryHandleInvalid)
                return false;

            ugc->SetReturnLongDescription (handle, true);
            ugc->SetReturnMetadata (handle, true);
            return dispatchQuery (handle, std::move (cb));
        }

        bool subscribe (ItemId id, std::function<void (ActionResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr || id == 0)
                return false;

            auto slot = std::make_unique<SubscribeCall>();
            slot->owner  = this;
            slot->itemId = id;
            slot->cb     = std::move (cb);
            const SteamAPICall_t apiCall = ugc->SubscribeItem (id);
            if (apiCall == k_uAPICallInvalid)
                return false;

            slot->call.Set (apiCall, slot.get(), &SubscribeCall::onCompleted);
            pendingSubscribes_.push_back (std::move (slot));
            return true;
        }

        bool unsubscribe (ItemId id, std::function<void (ActionResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr || id == 0)
                return false;

            auto slot = std::make_unique<UnsubscribeCall>();
            slot->owner  = this;
            slot->itemId = id;
            slot->cb     = std::move (cb);
            const SteamAPICall_t apiCall = ugc->UnsubscribeItem (id);
            if (apiCall == k_uAPICallInvalid)
                return false;

            slot->call.Set (apiCall, slot.get(), &UnsubscribeCall::onCompleted);
            pendingUnsubscribes_.push_back (std::move (slot));
            return true;
        }

        bool voteUp (ItemId id, bool up, std::function<void (ActionResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr || id == 0)
                return false;

            auto slot = std::make_unique<VoteCall>();
            slot->owner  = this;
            slot->itemId = id;
            slot->cb     = std::move (cb);
            const SteamAPICall_t apiCall = ugc->SetUserItemVote (id, up);
            if (apiCall == k_uAPICallInvalid)
                return false;

            slot->call.Set (apiCall, slot.get(), &VoteCall::onCompleted);
            pendingVotes_.push_back (std::move (slot));
            return true;
        }

        bool deleteItem (ItemId id, std::function<void (ActionResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr || id == 0)
                return false;

            auto slot = std::make_unique<DeleteCall>();
            slot->owner  = this;
            slot->itemId = id;
            slot->cb     = std::move (cb);
            const SteamAPICall_t apiCall = ugc->DeleteItem (id);
            if (apiCall == k_uAPICallInvalid)
                return false;

            slot->call.Set (apiCall, slot.get(), &DeleteCall::onCompleted);
            pendingDeletes_.push_back (std::move (slot));
            return true;
        }

        bool publishItem (const PublishRequest& req, std::function<void (PublishResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr)
                return false;

            if (publishing_)
            {
                if (cb)
                {
                    PublishResult r;
                    r.errorMessage = "Another Workshop upload is already in progress.";
                    cb (std::move (r));
                }
                return false;
            }

            publishing_                 = true;
            pendingPublishReq_          = req;
            pendingPublishCb_           = std::move (cb);
            publishNeedsLegalAgreement_ = false;
            activeUpdateHandle_         = k_UGCUpdateHandleInvalid;

            if (req.existingItemId != 0)
            {
                beginItemUpdate (req.existingItemId);
                return true;
            }

            const SteamAPICall_t apiCall = ugc->CreateItem (kSteamAppId, k_EWorkshopFileTypeCommunity);
            if (apiCall == k_uAPICallInvalid)
            {
                finishPublishFailure (k_EResultFail, 0, "Failed to call SteamUGC::CreateItem().");
                return false;
            }

            createItemCall_.Set (apiCall, this, &WorkshopSession::onCreateItemCompleted);
            return true;
        }

        UploadProgress getUploadProgress() const
        {
            UploadProgress prog;
            if (! publishing_)
                return prog;

            prog.active = true;
            if (activeUpdateHandle_ == k_UGCUpdateHandleInvalid)
            {
                prog.stage = UploadStage::preparingConfig;
                return prog;
            }

            if (auto* ugc = SteamUGC())
            {
                uint64 processed = 0, total = 0;
                const EItemUpdateStatus st = ugc->GetItemUpdateProgress (activeUpdateHandle_, &processed, &total);
                prog.stage          = static_cast<UploadStage> ((int) st);
                prog.bytesProcessed = processed;
                prog.bytesTotal     = total;
            }
            return prog;
        }

    private:
        // ---- Global Steam UGC event callbacks ----
        STEAM_CALLBACK (WorkshopSession, onItemInstalled, ItemInstalled_t)
        {
            if (pParam != nullptr && pParam->m_unAppID == kSteamAppId)
                detail::notifyItemsChanged (pParam->m_nPublishedFileId);
        }

        STEAM_CALLBACK (WorkshopSession, onDownloadItemResult, DownloadItemResult_t)
        {
            if (pParam != nullptr && pParam->m_unAppID == kSteamAppId)
                detail::notifyItemsChanged (pParam->m_nPublishedFileId);
        }

        STEAM_CALLBACK (WorkshopSession, onSubscribedListChanged, UserSubscribedItemsListChanged_t)
        {
            if (pParam != nullptr && pParam->m_nAppID == kSteamAppId)
                detail::notifyItemsChanged (0);
        }

        // ---- Query call slots ----
        struct QueryCall
        {
            WorkshopSession*                  owner = nullptr;
            UGCQueryHandle_t                  handle = k_UGCQueryHandleInvalid;
            std::function<void (QueryResult)> cb;
            CCallResult<QueryCall, SteamUGCQueryCompleted_t> call;

            void onCompleted (SteamUGCQueryCompleted_t* pResult, bool bIOFailure)
            {
                QueryResult out;
                auto* ugc = SteamUGC();

                if (bIOFailure || pResult == nullptr || ugc == nullptr)
                {
                    out.ok           = false;
                    out.errorMessage = "Steam Workshop query I/O error.";
                }
                else if (pResult->m_eResult != k_EResultOK)
                {
                    out.ok           = false;
                    out.resultCode   = (int) pResult->m_eResult;
                    out.errorMessage = formatEResult (pResult->m_eResult);
                }
                else
                {
                    out.ok            = true;
                    out.resultCode    = (int) k_EResultOK;
                    out.totalMatching = pResult->m_unTotalMatchingResults;
                    out.items.reserve (pResult->m_unNumResultsReturned);

                    for (uint32 i = 0; i < pResult->m_unNumResultsReturned; ++i)
                    {
                        SteamUGCDetails_t det {};
                        if (! ugc->GetQueryUGCResult (pResult->m_handle, i, &det))
                            continue;
                        if (det.m_bBanned)
                            continue;

                        ItemInfo info;
                        info.id           = det.m_nPublishedFileId;
                        info.title        = det.m_rgchTitle;
                        info.description  = det.m_rgchDescription;
                        info.ownerSteamId = det.m_ulSteamIDOwner;
                        info.authorName   = resolveAuthorName (det.m_ulSteamIDOwner);
                        info.tags         = splitTagsCsv (det.m_rgchTags);
                        info.timeCreated  = det.m_rtimeCreated;
                        info.timeUpdated  = det.m_rtimeUpdated;
                        info.votesUp      = det.m_unVotesUp;
                        info.votesDown    = det.m_unVotesDown;
                        info.visibility   = fromSteamVisibility (det.m_eVisibility);

                        std::array<char, 1024> urlBuf {};
                        if (ugc->GetQueryUGCPreviewURL (pResult->m_handle, i,
                                                        urlBuf.data(), (uint32) urlBuf.size()))
                        {
                            info.previewUrl = urlBuf.data();
                        }

                        std::array<char, 4096> metaBuf {};
                        if (ugc->GetQueryUGCMetadata (pResult->m_handle, i,
                                                      metaBuf.data(), (uint32) metaBuf.size()))
                        {
                            info.metadata = metaBuf.data();
                        }

                        uint64 subs = 0;
                        if (ugc->GetQueryUGCStatistic (pResult->m_handle, i,
                                                       k_EItemStatistic_NumUniqueSubscriptions, &subs))
                        {
                            info.subscriptions = subs;
                        }

                        info.local = readLocalStateFromSteam (info.id);
                        out.items.push_back (std::move (info));
                    }
                }

                if (ugc != nullptr)
                {
                    if (pResult != nullptr && pResult->m_handle != k_UGCQueryHandleInvalid)
                        ugc->ReleaseQueryUGCRequest (pResult->m_handle);
                    else if (handle != k_UGCQueryHandleInvalid)
                        ugc->ReleaseQueryUGCRequest (handle);
                }
                handle = k_UGCQueryHandleInvalid;

                auto callback = std::move (cb);
                auto* self    = owner;
                auto* rawPtr  = this;
                if (self != nullptr)
                    self->retireQuery (rawPtr);
                if (callback)
                    callback (std::move (out));
            }
        };

        bool dispatchQuery (UGCQueryHandle_t handle, std::function<void (QueryResult)> cb)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr)
                return false;

            const SteamAPICall_t apiCall = ugc->SendQueryUGCRequest (handle);
            if (apiCall == k_uAPICallInvalid)
            {
                ugc->ReleaseQueryUGCRequest (handle);
                return false;
            }

            auto slot = std::make_unique<QueryCall>();
            slot->owner  = this;
            slot->handle = handle;
            slot->cb     = std::move (cb);
            slot->call.Set (apiCall, slot.get(), &QueryCall::onCompleted);
            pendingQueries_.push_back (std::move (slot));
            return true;
        }

        template <typename T>
        void retireSlot (std::vector<std::unique_ptr<T>>& pending,
                         std::vector<std::unique_ptr<T>>& retired,
                         T* raw)
        {
            for (auto it = pending.begin(); it != pending.end(); ++it)
            {
                if (it->get() == raw)
                {
                    retired.push_back (std::move (*it));
                    pending.erase (it);
                    scheduleSweepRetired();
                    return;
                }
            }
        }

        void retireQuery (QueryCall* ptr) { retireSlot (pendingQueries_, retiredQueries_, ptr); }

        void scheduleSweepRetired()
        {
            if (sweepScheduled_)
                return;
            sweepScheduled_ = true;
            auto alive = aliveFlag_;
            juce::MessageManager::callAsync ([this, alive]()
            {
                if (! alive->load (std::memory_order_acquire))
                    return;
                sweepScheduled_ = false;
                retiredQueries_.clear();
                retiredSubscribes_.clear();
                retiredUnsubscribes_.clear();
                retiredVotes_.clear();
                retiredDeletes_.clear();
            });
        }

        // ---- Action call slots ----
        struct SubscribeCall
        {
            WorkshopSession*                   owner = nullptr;
            ItemId                             itemId = 0;
            std::function<void (ActionResult)> cb;
            CCallResult<SubscribeCall, RemoteStorageSubscribePublishedFileResult_t> call;

            void onCompleted (RemoteStorageSubscribePublishedFileResult_t* pResult, bool bIOFailure)
            {
                ActionResult out;
                out.itemId = itemId;
                if (bIOFailure || pResult == nullptr)
                {
                    out.errorMessage = "Steam subscribe I/O error.";
                }
                else
                {
                    out.resultCode = (int) pResult->m_eResult;
                    out.ok         = (pResult->m_eResult == k_EResultOK);
                    if (! out.ok)
                        out.errorMessage = formatEResult (pResult->m_eResult);
                    else if (auto* ugc = SteamUGC())
                        ugc->DownloadItem (itemId, true); // Start high-priority download immediately
                }

                auto callback = std::move (cb);
                auto* self = owner;
                auto* raw  = this;
                if (self != nullptr)
                    self->retireSlot (self->pendingSubscribes_, self->retiredSubscribes_, raw);
                if (out.ok)
                    detail::notifyItemsChanged (out.itemId);
                if (callback)
                    callback (std::move (out));
            }
        };

        struct UnsubscribeCall
        {
            WorkshopSession*                   owner = nullptr;
            ItemId                             itemId = 0;
            std::function<void (ActionResult)> cb;
            CCallResult<UnsubscribeCall, RemoteStorageUnsubscribePublishedFileResult_t> call;

            void onCompleted (RemoteStorageUnsubscribePublishedFileResult_t* pResult, bool bIOFailure)
            {
                ActionResult out;
                out.itemId = itemId;
                if (bIOFailure || pResult == nullptr)
                {
                    out.errorMessage = "Steam unsubscribe I/O error.";
                }
                else
                {
                    out.resultCode = (int) pResult->m_eResult;
                    out.ok         = (pResult->m_eResult == k_EResultOK);
                    if (! out.ok)
                        out.errorMessage = formatEResult (pResult->m_eResult);
                }

                auto callback = std::move (cb);
                auto* self = owner;
                auto* raw  = this;
                if (self != nullptr)
                    self->retireSlot (self->pendingUnsubscribes_, self->retiredUnsubscribes_, raw);
                if (out.ok)
                    detail::notifyItemsChanged (0);
                if (callback)
                    callback (std::move (out));
            }
        };

        struct VoteCall
        {
            WorkshopSession*                   owner = nullptr;
            ItemId                             itemId = 0;
            std::function<void (ActionResult)> cb;
            CCallResult<VoteCall, SetUserItemVoteResult_t> call;

            void onCompleted (SetUserItemVoteResult_t* pResult, bool bIOFailure)
            {
                ActionResult out;
                out.itemId = itemId;
                if (bIOFailure || pResult == nullptr)
                {
                    out.errorMessage = "Steam vote I/O error.";
                }
                else
                {
                    out.resultCode = (int) pResult->m_eResult;
                    out.ok         = (pResult->m_eResult == k_EResultOK);
                    if (! out.ok)
                        out.errorMessage = formatEResult (pResult->m_eResult);
                }

                auto callback = std::move (cb);
                auto* self = owner;
                auto* raw  = this;
                if (self != nullptr)
                    self->retireSlot (self->pendingVotes_, self->retiredVotes_, raw);
                if (callback)
                    callback (std::move (out));
            }
        };

        struct DeleteCall
        {
            WorkshopSession*                   owner = nullptr;
            ItemId                             itemId = 0;
            std::function<void (ActionResult)> cb;
            CCallResult<DeleteCall, DeleteItemResult_t> call;

            void onCompleted (DeleteItemResult_t* pResult, bool bIOFailure)
            {
                ActionResult out;
                out.itemId = itemId;
                if (bIOFailure || pResult == nullptr)
                {
                    out.errorMessage = "Steam delete I/O error.";
                }
                else
                {
                    out.resultCode = (int) pResult->m_eResult;
                    out.ok         = (pResult->m_eResult == k_EResultOK);
                    if (! out.ok)
                        out.errorMessage = formatEResult (pResult->m_eResult);
                }

                auto callback = std::move (cb);
                auto* self = owner;
                auto* raw  = this;
                if (self != nullptr)
                    self->retireSlot (self->pendingDeletes_, self->retiredDeletes_, raw);
                if (callback)
                    callback (std::move (out));
            }
        };

        // ---- Publish flow (CreateItem -> StartItemUpdate -> SubmitItemUpdate) ----
        void onCreateItemCompleted (CreateItemResult_t* pResult, bool bIOFailure)
        {
            if (bIOFailure || pResult == nullptr)
            {
                finishPublishFailure (k_EResultFail, 0, "Steam CreateItem I/O error.");
                return;
            }
            if (pResult->m_eResult != k_EResultOK || pResult->m_nPublishedFileId == 0)
            {
                publishNeedsLegalAgreement_ = pResult->m_bUserNeedsToAcceptWorkshopLegalAgreement;
                finishPublishFailure (pResult->m_eResult, pResult->m_nPublishedFileId,
                                      formatEResult (pResult->m_eResult));
                return;
            }

            publishNeedsLegalAgreement_ = pResult->m_bUserNeedsToAcceptWorkshopLegalAgreement;
            beginItemUpdate (pResult->m_nPublishedFileId);
        }

        void beginItemUpdate (PublishedFileId_t itemId)
        {
            auto* ugc = SteamUGC();
            if (ugc == nullptr)
            {
                finishPublishFailure (k_EResultNotLoggedOn, itemId, "SteamUGC interface unavailable.");
                return;
            }

            const UGCUpdateHandle_t handle = ugc->StartItemUpdate (kSteamAppId, itemId);
            if (handle == k_UGCUpdateHandleInvalid)
            {
                finishPublishFailure (k_EResultFail, itemId, "StartItemUpdate returned invalid handle.");
                return;
            }

            activeUpdateHandle_ = handle;
            ugc->SetAllowLegacyUpload (handle, false);

            if (! pendingPublishReq_.title.empty())
                ugc->SetItemTitle (handle, pendingPublishReq_.title.c_str());

            ugc->SetItemDescription (handle, pendingPublishReq_.description.c_str());
            ugc->SetItemVisibility  (handle, toSteamVisibility (pendingPublishReq_.visibility));

            if (! pendingPublishReq_.tags.empty())
            {
                std::vector<const char*> cTags;
                cTags.reserve (pendingPublishReq_.tags.size());
                for (const auto& t : pendingPublishReq_.tags)
                    if (! t.empty())
                        cTags.push_back (t.c_str());

                if (! cTags.empty())
                {
                    SteamParamStringArray_t arr {};
                    arr.m_ppStrings  = cTags.data();
                    arr.m_nNumStrings = (int32) cTags.size();
                    ugc->SetItemTags (handle, &arr);
                }
            }

            if (! pendingPublishReq_.metadata.empty()
                && pendingPublishReq_.metadata.size() < k_cchDeveloperMetadataMax)
            {
                ugc->SetItemMetadata (handle, pendingPublishReq_.metadata.c_str());
            }

            if (! pendingPublishReq_.contentFolder.empty())
                ugc->SetItemContent (handle, pendingPublishReq_.contentFolder.c_str());

            if (! pendingPublishReq_.previewFile.empty())
                ugc->SetItemPreview (handle, pendingPublishReq_.previewFile.c_str());

            const char* changeNote = pendingPublishReq_.changeNote.empty()
                                         ? "Published from Y2K Meter"
                                         : pendingPublishReq_.changeNote.c_str();

            const SteamAPICall_t apiCall = ugc->SubmitItemUpdate (handle, changeNote);
            if (apiCall == k_uAPICallInvalid)
            {
                finishPublishFailure (k_EResultFail, itemId, "SubmitItemUpdate failed to start.");
                return;
            }

            submitUpdateCall_.Set (apiCall, this, &WorkshopSession::onSubmitItemUpdateCompleted);
        }

        void onSubmitItemUpdateCompleted (SubmitItemUpdateResult_t* pResult, bool bIOFailure)
        {
            activeUpdateHandle_ = k_UGCUpdateHandleInvalid;
            publishing_         = false;

            PublishResult out;
            if (bIOFailure || pResult == nullptr)
            {
                out.ok                  = false;
                out.errorMessage        = "Steam SubmitItemUpdate I/O error.";
                out.needsLegalAgreement = publishNeedsLegalAgreement_;
            }
            else
            {
                out.itemId              = pResult->m_nPublishedFileId;
                out.resultCode          = (int) pResult->m_eResult;
                out.ok                  = (pResult->m_eResult == k_EResultOK);
                out.needsLegalAgreement = publishNeedsLegalAgreement_
                                       || pResult->m_bUserNeedsToAcceptWorkshopLegalAgreement;
                if (! out.ok)
                {
                    out.errorMessage = formatEResult (pResult->m_eResult);
                    // Clean up empty orphan item if initial upload of a newly created item failed
                    if (pendingPublishReq_.existingItemId == 0 && out.itemId != 0)
                        if (auto* ugc = SteamUGC())
                            ugc->DeleteItem (out.itemId);
                }
            }

            auto cb = std::move (pendingPublishCb_);
            pendingPublishReq_ = {};
            if (cb)
                cb (std::move (out));
        }

        void finishPublishFailure (EResult code, PublishedFileId_t itemId, const std::string& msg)
        {
            activeUpdateHandle_ = k_UGCUpdateHandleInvalid;
            publishing_         = false;

            PublishResult out;
            out.ok                  = false;
            out.resultCode          = (int) code;
            out.itemId              = itemId;
            out.needsLegalAgreement = publishNeedsLegalAgreement_;
            out.errorMessage        = msg;

            auto cb = std::move (pendingPublishCb_);
            pendingPublishReq_ = {};
            if (cb)
                cb (std::move (out));
        }

        std::shared_ptr<std::atomic<bool>>            aliveFlag_ { std::make_shared<std::atomic<bool>> (true) };
        bool                                          sweepScheduled_ = false;
        std::vector<std::unique_ptr<QueryCall>>       pendingQueries_;
        std::vector<std::unique_ptr<SubscribeCall>>   pendingSubscribes_;
        std::vector<std::unique_ptr<UnsubscribeCall>> pendingUnsubscribes_;
        std::vector<std::unique_ptr<VoteCall>>        pendingVotes_;
        std::vector<std::unique_ptr<DeleteCall>>      pendingDeletes_;
        std::vector<std::unique_ptr<QueryCall>>       retiredQueries_;
        std::vector<std::unique_ptr<SubscribeCall>>   retiredSubscribes_;
        std::vector<std::unique_ptr<UnsubscribeCall>> retiredUnsubscribes_;
        std::vector<std::unique_ptr<VoteCall>>        retiredVotes_;
        std::vector<std::unique_ptr<DeleteCall>>      retiredDeletes_;

        bool                                          publishing_                 = false;
        bool                                          publishNeedsLegalAgreement_ = false;
        UGCUpdateHandle_t                             activeUpdateHandle_         = k_UGCUpdateHandleInvalid;
        PublishRequest                                pendingPublishReq_;
        std::function<void (PublishResult)>           pendingPublishCb_;
        CCallResult<WorkshopSession, CreateItemResult_t>       createItemCall_;
        CCallResult<WorkshopSession, SubmitItemUpdateResult_t> submitUpdateCall_;
    };

    std::unique_ptr<WorkshopSession> g_session;

    void onSteamInit()
    {
        if (g_session == nullptr)
            g_session = std::make_unique<WorkshopSession>();
    }

    void onSteamShut()
    {
        g_session.reset();
    }

    bool wsAvailable()
    {
        return y2k::steam::available() && g_session != nullptr && SteamUGC() != nullptr;
    }

    std::vector<ItemId> wsGetSubscribedItemIds()
    {
        std::vector<ItemId> out;
        auto* ugc = SteamUGC();
        if (! wsAvailable() || ugc == nullptr)
            return out;

        const uint32 num = ugc->GetNumSubscribedItems();
        if (num == 0)
            return out;

        std::vector<PublishedFileId_t> buf (num);
        const uint32 got = ugc->GetSubscribedItems (buf.data(), num);
        out.reserve (got);
        for (uint32 i = 0; i < got; ++i)
            out.push_back (buf[i]);
        return out;
    }

    LocalItemState wsGetLocalItemState (ItemId id)
    {
        if (! wsAvailable())
            return {};
        return readLocalStateFromSteam (id);
    }

    bool wsRequestDownload (ItemId id, bool highPriority)
    {
        auto* ugc = SteamUGC();
        if (! wsAvailable() || ugc == nullptr || id == 0)
            return false;
        return ugc->DownloadItem (id, highPriority);
    }

    bool wsQueryBrowse (const QueryRequest& req, std::function<void (QueryResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->queryBrowse (req, std::move (cb));
    }

    bool wsQueryUserPublished (uint32_t page, std::function<void (QueryResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->queryUserPublished (page, std::move (cb));
    }

    bool wsQueryItemDetails (const std::vector<ItemId>& ids, std::function<void (QueryResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->queryItemDetails (ids, std::move (cb));
    }

    bool wsSubscribe (ItemId id, std::function<void (ActionResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->subscribe (id, std::move (cb));
    }

    bool wsUnsubscribe (ItemId id, std::function<void (ActionResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->unsubscribe (id, std::move (cb));
    }

    bool wsVoteUp (ItemId id, bool up, std::function<void (ActionResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->voteUp (id, up, std::move (cb));
    }

    bool wsDeleteItem (ItemId id, std::function<void (ActionResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->deleteItem (id, std::move (cb));
    }

    bool wsPublishItem (const PublishRequest& req, std::function<void (PublishResult)> cb)
    {
        if (! wsAvailable())
            return false;
        return g_session->publishItem (req, std::move (cb));
    }

    UploadProgress wsGetUploadProgress()
    {
        if (! wsAvailable())
            return {};
        return g_session->getUploadProgress();
    }

    bool wsOpenUrlInOverlay (const char* url)
    {
        if (! wsAvailable() || url == nullptr || url[0] == '\0')
            return false;
        auto* utils   = SteamUtils();
        auto* friends = SteamFriends();
        if (utils == nullptr || friends == nullptr || ! utils->IsOverlayEnabled())
            return false;
        friends->ActivateGameOverlayToWebPage (url);
        return true;
    }

    const Backend g_workshopBackend
    {
        &onSteamInit,
        &onSteamShut,
        &wsAvailable,
        &wsGetSubscribedItemIds,
        &wsGetLocalItemState,
        &wsRequestDownload,
        &wsQueryBrowse,
        &wsQueryUserPublished,
        &wsQueryItemDetails,
        &wsSubscribe,
        &wsUnsubscribe,
        &wsVoteUp,
        &wsDeleteItem,
        &wsPublishItem,
        &wsGetUploadProgress,
        &wsOpenUrlInOverlay
    };

    struct WorkshopBackendRegistrar
    {
        WorkshopBackendRegistrar()  { detail::installBackend (&g_workshopBackend); }
        ~WorkshopBackendRegistrar() { detail::installBackend (nullptr); }
    };

    WorkshopBackendRegistrar g_workshopRegistrar;
} // namespace

} // namespace y2k::steam::workshop

#endif // Y2K_STEAM
