#include "source/system/SystemMediaInfo.h"

#if JUCE_WINDOWS

#include "source/ui/WinWicImageLoader.h"

#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <roapi.h>
#include <robuffer.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <windows.foundation.h>
#include <windows.media.control.h>
#include <windows.storage.streams.h>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace y2k::media
{

namespace
{
    using Microsoft::WRL::Callback;
    using Microsoft::WRL::ComPtr;

    namespace WMC = ABI::Windows::Media::Control;
    namespace WSS = ABI::Windows::Storage::Streams;
    namespace WF  = ABI::Windows::Foundation;

    using FnRoInitialize                  = HRESULT (WINAPI*) (RO_INIT_TYPE);
    using FnRoUninitialize                = void    (WINAPI*) ();
    using FnRoGetActivationFactory        = HRESULT (WINAPI*) (HSTRING, REFIID, void**);
    using FnWindowsCreateStringReference  = HRESULT (WINAPI*) (PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*);
    using FnWindowsGetStringRawBuffer     = PCWSTR  (WINAPI*) (HSTRING, UINT32*);
    using FnWindowsDeleteString           = HRESULT (WINAPI*) (HSTRING);

    struct CombaseApi
    {
        HMODULE                        mod           = nullptr;
        FnRoInitialize                 roInit        = nullptr;
        FnRoUninitialize               roUninit      = nullptr;
        FnRoGetActivationFactory       roGetFactory  = nullptr;
        FnWindowsCreateStringReference createStrRef  = nullptr;
        FnWindowsGetStringRawBuffer    getStrBuf     = nullptr;
        FnWindowsDeleteString          deleteStr     = nullptr;

        bool valid() const noexcept
        {
            return roInit != nullptr && roUninit != nullptr && roGetFactory != nullptr
                && createStrRef != nullptr && getStrBuf != nullptr && deleteStr != nullptr;
        }
    };

    const CombaseApi& getCombaseApi() noexcept
    {
        static const CombaseApi api = []() -> CombaseApi
        {
            CombaseApi out;
            out.mod = ::GetModuleHandleW (L"combase.dll");
            if (out.mod == nullptr)
                out.mod = ::LoadLibraryW (L"combase.dll");
            if (out.mod != nullptr)
            {
                out.roInit       = reinterpret_cast<FnRoInitialize>                 (::GetProcAddress (out.mod, "RoInitialize"));
                out.roUninit     = reinterpret_cast<FnRoUninitialize>               (::GetProcAddress (out.mod, "RoUninitialize"));
                out.roGetFactory = reinterpret_cast<FnRoGetActivationFactory>       (::GetProcAddress (out.mod, "RoGetActivationFactory"));
                out.createStrRef = reinterpret_cast<FnWindowsCreateStringReference> (::GetProcAddress (out.mod, "WindowsCreateStringReference"));
                out.getStrBuf    = reinterpret_cast<FnWindowsGetStringRawBuffer>    (::GetProcAddress (out.mod, "WindowsGetStringRawBuffer"));
                out.deleteStr    = reinterpret_cast<FnWindowsDeleteString>          (::GetProcAddress (out.mod, "WindowsDeleteString"));
            }
            return out;
        }();
        return api;
    }

    juce::String hstringToJuce (const CombaseApi& api, HSTRING hs)
    {
        if (hs == nullptr)
            return {};
        UINT32 len = 0;
        const wchar_t* raw = api.getStrBuf (hs, &len);
        if (raw == nullptr || len == 0)
            return {};
        return juce::String (raw, (size_t) len);
    }

    struct EventBox
    {
        HANDLE h = nullptr;
        EventBox() noexcept : h (::CreateEventW (nullptr, TRUE, FALSE, nullptr)) {}
        ~EventBox() noexcept
        {
            if (h != nullptr)
                ::CloseHandle (h);
        }
        EventBox (const EventBox&) = delete;
        EventBox& operator= (const EventBox&) = delete;
    };

    // 同步等待 WinRT IAsyncOperation<T>（带短超时与停止事件，shared_ptr 保护句柄生命周期，防止超时后竞态 CloseHandle）
    template <typename ResultT, typename OutT>
    bool awaitAsyncOp (WF::IAsyncOperation<ResultT>* op,
                       HANDLE stopEvent,
                       DWORD timeoutMs,
                       OutT* outResult) noexcept
    {
        if (op == nullptr)
            return false;

        auto doneBox = std::make_shared<EventBox>();
        if (doneBox->h == nullptr)
            return false;

        auto handler = Callback<WF::IAsyncOperationCompletedHandler<ResultT>> (
            [doneBox] (WF::IAsyncOperation<ResultT>*, WF::AsyncStatus) -> HRESULT
            {
                if (doneBox->h != nullptr)
                    ::SetEvent (doneBox->h);
                return S_OK;
            });

        if (handler == nullptr || FAILED (op->put_Completed (handler.Get())))
            return false;

        HANDLE handles[2] = { doneBox->h, stopEvent };
        const DWORD waitRes = ::WaitForMultipleObjects (stopEvent != nullptr ? 2u : 1u,
                                                        handles, FALSE, timeoutMs);

        if (waitRes != WAIT_OBJECT_0)
            return false;

        if (outResult != nullptr)
            return SUCCEEDED (op->GetResults (outResult));
        return true;
    }

    template <typename ResultT, typename ProgressT, typename OutT>
    bool awaitAsyncOpWithProgress (WF::IAsyncOperationWithProgress<ResultT, ProgressT>* op,
                                   HANDLE stopEvent,
                                   DWORD timeoutMs,
                                   OutT* outResult) noexcept
    {
        if (op == nullptr)
            return false;

        auto doneBox = std::make_shared<EventBox>();
        if (doneBox->h == nullptr)
            return false;

        auto handler = Callback<WF::IAsyncOperationWithProgressCompletedHandler<ResultT, ProgressT>> (
            [doneBox] (WF::IAsyncOperationWithProgress<ResultT, ProgressT>*, WF::AsyncStatus) -> HRESULT
            {
                if (doneBox->h != nullptr)
                    ::SetEvent (doneBox->h);
                return S_OK;
            });

        if (handler == nullptr || FAILED (op->put_Completed (handler.Get())))
            return false;

        HANDLE handles[2] = { doneBox->h, stopEvent };
        const DWORD waitRes = ::WaitForMultipleObjects (stopEvent != nullptr ? 2u : 1u,
                                                        handles, FALSE, timeoutMs);

        if (waitRes != WAIT_OBJECT_0)
            return false;

        if (outResult != nullptr)
            return SUCCEEDED (op->GetResults (outResult));
        return true;
    }

    // 读取 SMTC 缩略图流到有界字节缓冲（<= 4 MB），失败安全返回空
    std::vector<uint8_t> readThumbnailBytes (const CombaseApi& api,
                                             WSS::IRandomAccessStreamReference* thumbRef,
                                             HANDLE stopEvent)
    {
        if (thumbRef == nullptr)
            return {};

        ComPtr<WF::IAsyncOperation<WSS::IRandomAccessStreamWithContentType*>> openOp;
        if (FAILED (thumbRef->OpenReadAsync (&openOp)) || openOp == nullptr)
            return {};

        ComPtr<WSS::IRandomAccessStreamWithContentType> streamWithType;
        if (! awaitAsyncOp (openOp.Get(), stopEvent, 1200, streamWithType.GetAddressOf()) || streamWithType == nullptr)
            return {};

        ComPtr<WSS::IRandomAccessStream> raStream;
        ComPtr<WSS::IInputStream>        inStream;
        if (FAILED (streamWithType.As (&raStream)) || FAILED (streamWithType.As (&inStream))
            || raStream == nullptr || inStream == nullptr)
            return {};

        UINT64 rawSize = 0;
        if (FAILED (raStream->get_Size (&rawSize)) || rawSize < 8 || rawSize > 4u * 1024u * 1024u)
            return {};

        const UINT32 totalBytes = static_cast<UINT32> (rawSize);

        // 通过 WinRT Windows.Storage.Streams.Buffer 工厂分配 IBuffer
        HSTRING_HEADER hsHeader {};
        HSTRING hsBufClass = nullptr;
        const wchar_t* kBufClass = L"Windows.Storage.Streams.Buffer";
        if (FAILED (api.createStrRef (kBufClass, (UINT32) wcslen (kBufClass), &hsHeader, &hsBufClass)))
            return {};

        ComPtr<WSS::IBufferFactory> bufFactory;
        if (FAILED (api.roGetFactory (hsBufClass, IID_PPV_ARGS (&bufFactory))) || bufFactory == nullptr)
            return {};

        std::vector<uint8_t> bytes;
        bytes.reserve (totalBytes);

        constexpr UINT32 kChunkSize = 65536u;
        ComPtr<WSS::IBuffer> chunkBuf;
        if (FAILED (bufFactory->Create (kChunkSize, &chunkBuf)) || chunkBuf == nullptr)
            return {};

        while (bytes.size() < totalBytes)
        {
            if (::WaitForSingleObject (stopEvent, 0) == WAIT_OBJECT_0)
                return {};

            const UINT32 toRead = (UINT32) juce::jmin<size_t> (kChunkSize, totalBytes - bytes.size());
            ComPtr<WF::IAsyncOperationWithProgress<WSS::IBuffer*, UINT32>> readOp;
            if (FAILED (inStream->ReadAsync (chunkBuf.Get(), toRead, WSS::InputStreamOptions_None, &readOp))
                || readOp == nullptr)
                break;

            ComPtr<WSS::IBuffer> filledBuf;
            if (! awaitAsyncOpWithProgress (readOp.Get(), stopEvent, 1000, filledBuf.GetAddressOf()) || filledBuf == nullptr)
                break;

            UINT32 got = 0;
            if (FAILED (filledBuf->get_Length (&got)) || got == 0)
                break;

            ComPtr<::Windows::Storage::Streams::IBufferByteAccess> byteAccess;
            BYTE* ptr = nullptr;
            if (FAILED (filledBuf.As (&byteAccess)) || byteAccess == nullptr
                || FAILED (byteAccess->Buffer (&ptr)) || ptr == nullptr)
                break;

            bytes.insert (bytes.end(), ptr, ptr + got);
        }

        return bytes;
    }

    struct WakeState
    {
        std::mutex                   mutex;
        std::condition_variable      cv;
        bool                         sessionsDirty = true;
        bool                         mediaDirty    = true;
        bool                         playbackDirty = true;
        bool                         timelineDirty = true;
        std::deque<TransportRequest> cmdQueue;

        void markSessionsDirty()
        {
            {
                std::lock_guard<std::mutex> lk (mutex);
                sessionsDirty = true;
                playbackDirty = true;
                timelineDirty = true;
            }
            cv.notify_one();
        }

        void markMediaDirty()
        {
            {
                std::lock_guard<std::mutex> lk (mutex);
                mediaDirty = true;
            }
            cv.notify_one();
        }

        void markPlaybackDirty()
        {
            {
                std::lock_guard<std::mutex> lk (mutex);
                playbackDirty = true;
                timelineDirty = true;
            }
            cv.notify_one();
        }

        void markTimelineDirty()
        {
            {
                std::lock_guard<std::mutex> lk (mutex);
                timelineDirty = true;
            }
            cv.notify_one();
        }

        bool hasPendingWork() const noexcept
        {
            return sessionsDirty || mediaDirty || playbackDirty || timelineDirty || ! cmdQueue.empty();
        }
    };

    class WindowsSmtcBackend final : public IPlatformMediaBackend
    {
    public:
        WindowsSmtcBackend() = default;
        ~WindowsSmtcBackend() override { stop(); }

        void start (std::function<void (SystemMediaSnapshot)> onUpdate) override
        {
            stop();

            onUpdate_ = std::move (onUpdate);
            wake_ = std::make_shared<WakeState>();
            stopRequested_.store (false, std::memory_order_release);
            stopEvent_ = ::CreateEventW (nullptr, TRUE, FALSE, nullptr);
            worker_ = std::thread ([this, wake = wake_]() { runWorker (wake); });
        }

        void stop() override
        {
            stopRequested_.store (true, std::memory_order_release);
            if (stopEvent_ != nullptr)
                ::SetEvent (stopEvent_);
            if (wake_ != nullptr)
            {
                {
                    std::lock_guard<std::mutex> lk (wake_->mutex);
                    wake_->sessionsDirty = true;
                }
                wake_->cv.notify_all();
            }

            if (worker_.joinable())
                worker_.join();

            if (stopEvent_ != nullptr)
            {
                ::CloseHandle (stopEvent_);
                stopEvent_ = nullptr;
            }
            wake_.reset();
        }

        bool sendCommand (const TransportRequest& cmd) override
        {
            if (stopRequested_.load (std::memory_order_acquire) || wake_ == nullptr)
                return false;

            {
                std::lock_guard<std::mutex> lk (wake_->mutex);
                wake_->cmdQueue.push_back (cmd);
                wake_->playbackDirty = true;
                wake_->timelineDirty = true;
            }
            wake_->cv.notify_one();
            return true;
        }

    private:
        void detachSessionEvents (ComPtr<WMC::IGlobalSystemMediaTransportControlsSession>& session,
                                  EventRegistrationToken& mediaTok,
                                  EventRegistrationToken& playbackTok,
                                  EventRegistrationToken& timelineTok) noexcept
        {
            if (session != nullptr)
            {
                if (mediaTok.value != 0)    session->remove_MediaPropertiesChanged (mediaTok);
                if (playbackTok.value != 0) session->remove_PlaybackInfoChanged (playbackTok);
                if (timelineTok.value != 0) session->remove_TimelinePropertiesChanged (timelineTok);
            }
            mediaTok.value    = 0;
            playbackTok.value = 0;
            timelineTok.value = 0;
            session.Reset();
        }

        void runWorker (std::shared_ptr<WakeState> wake)
        {
            const auto& api = getCombaseApi();
            if (! api.valid())
                return;

            const HRESULT hrRo = api.roInit (RO_INIT_MULTITHREADED);
            const bool shouldUninit = (hrRo == S_OK || hrRo == S_FALSE);
            if (FAILED (hrRo) && hrRo != RPC_E_CHANGED_MODE)
                return;

            {
                HSTRING_HEADER hsHeader {};
                HSTRING hsMgrClass = nullptr;
                const wchar_t* kMgrClass = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
                ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionManagerStatics> statics;
                ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionManager> manager;

                if (SUCCEEDED (api.createStrRef (kMgrClass, (UINT32) wcslen (kMgrClass), &hsHeader, &hsMgrClass))
                    && SUCCEEDED (api.roGetFactory (hsMgrClass, IID_PPV_ARGS (&statics)))
                    && statics != nullptr)
                {
                    ComPtr<WF::IAsyncOperation<WMC::GlobalSystemMediaTransportControlsSessionManager*>> reqOp;
                    if (SUCCEEDED (statics->RequestAsync (&reqOp)) && reqOp != nullptr)
                        awaitAsyncOp (reqOp.Get(), stopEvent_, 2000, manager.GetAddressOf());
                }

                EventRegistrationToken mgrToken {};
                EventRegistrationToken sessionsToken {};
                if (manager != nullptr)
                {
                    auto onCurChanged = Callback<WF::ITypedEventHandler<
                        WMC::GlobalSystemMediaTransportControlsSessionManager*,
                        WMC::CurrentSessionChangedEventArgs*>> (
                        [wake] (WMC::IGlobalSystemMediaTransportControlsSessionManager*,
                                WMC::ICurrentSessionChangedEventArgs*) -> HRESULT
                        {
                            wake->markSessionsDirty();
                            return S_OK;
                        });
                    if (onCurChanged != nullptr)
                        manager->add_CurrentSessionChanged (onCurChanged.Get(), &mgrToken);

                    auto onSessionsChanged = Callback<WF::ITypedEventHandler<
                        WMC::GlobalSystemMediaTransportControlsSessionManager*,
                        WMC::SessionsChangedEventArgs*>> (
                        [wake] (WMC::IGlobalSystemMediaTransportControlsSessionManager*,
                                WMC::ISessionsChangedEventArgs*) -> HRESULT
                        {
                            wake->markSessionsDirty();
                            return S_OK;
                        });
                    if (onSessionsChanged != nullptr)
                        manager->add_SessionsChanged (onSessionsChanged.Get(), &sessionsToken);
                }

                ComPtr<WMC::IGlobalSystemMediaTransportControlsSession> boundSession;
                EventRegistrationToken mediaTok {};
                EventRegistrationToken playbackTok {};
                EventRegistrationToken timelineTok {};

                // 会话级缓存：仅在 MediaPropertiesChanged 或会话切换时重新拉取曲目与封面（消灭 1Hz 4MB IPC 风暴）
                juce::String cachedAppId;
                juce::String cachedAppName;
                juce::String cachedTitle;
                juce::String cachedArtist;
                juce::String cachedAlbum;
                uint64_t     cachedArtHash = 0;
                juce::Image  cachedArtImg;
                bool         hasPublishedOnce = false;
                SystemMediaSnapshot lastPublishedSnap;
                static std::atomic<uint64_t> nextSessionId { 1 };
                uint64_t boundId = 0;
                bool holdPause = false;
                std::vector<ComPtr<WMC::IGlobalSystemMediaTransportControlsSession>> alreadyPlaying;

                auto readPlayback = [&] (SystemMediaSnapshot& snap)
                {
                    snap.playing = snap.active = snap.canControl = snap.canSkipNext = snap.canSkipPrevious = false;
                    ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionPlaybackInfo> info;
                    if (FAILED (boundSession->GetPlaybackInfo (&info)) || info == nullptr) return;
                    WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus status =
                        WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Closed;
                    if (FAILED (info->get_PlaybackStatus (&status))) return;
                    snap.playing = status == WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Playing;
                    snap.active = snap.playing || status == WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Paused;
                    ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionPlaybackControls> controls;
                    if (! snap.active || FAILED (info->get_Controls (&controls)) || controls == nullptr) return;
                    boolean enabled = FALSE;
                    const auto hr = snap.playing ? controls->get_IsPauseEnabled (&enabled) : controls->get_IsPlayEnabled (&enabled);
                    snap.canControl = SUCCEEDED (hr) && enabled;
                    snap.canSkipNext = SUCCEEDED (controls->get_IsNextEnabled (&enabled)) && enabled;
                    snap.canSkipPrevious = SUCCEEDED (controls->get_IsPreviousEnabled (&enabled)) && enabled;
                };

                auto chooseSession = [&] () -> ComPtr<WMC::IGlobalSystemMediaTransportControlsSession>
                {
                    ComPtr<WMC::IGlobalSystemMediaTransportControlsSession> curSession;
                    manager->GetCurrentSession (&curSession);

                    ComPtr<WF::Collections::IVectorView<WMC::GlobalSystemMediaTransportControlsSession*>> vec;
                    if (SUCCEEDED (manager->GetSessions (&vec)) && vec != nullptr)
                    {
                        unsigned int count = 0;
                        if (SUCCEEDED (vec->get_Size (&count)) && count > 0)
                        {
                            std::vector<ComPtr<WMC::IGlobalSystemMediaTransportControlsSession>> liveSessions;
                            std::vector<SessionCandidate> candidates;
                            liveSessions.reserve (count);
                            candidates.reserve (count);

                            for (unsigned int i = 0; i < count; ++i)
                            {
                                ComPtr<WMC::IGlobalSystemMediaTransportControlsSession> s;
                                if (FAILED (vec->GetAt (i, &s)) || s == nullptr)
                                    continue;

                                SessionCandidate cand;
                                HSTRING hsId = nullptr;
                                if (SUCCEEDED (s->get_SourceAppUserModelId (&hsId)) && hsId != nullptr)
                                {
                                    cand.sourceAppId = hstringToJuce (api, hsId);
                                    api.deleteStr (hsId);
                                }
                                ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionPlaybackInfo> pi;
                                if (SUCCEEDED (s->GetPlaybackInfo (&pi)) && pi != nullptr)
                                {
                                    WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus st =
                                        WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Closed;
                                    if (SUCCEEDED (pi->get_PlaybackStatus (&st)))
                                    {
                                        cand.playing = (st == WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Playing);
                                        cand.paused  = (st == WMC::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Paused);
                                    }
                                }
                                cand.isCurrentSession = (curSession != nullptr && s.Get() == curSession.Get());
                                cand.hasTitle = (boundSession != nullptr && s.Get() == boundSession.Get() && cachedTitle.isNotEmpty());

                                liveSessions.push_back (s);
                                candidates.push_back (std::move (cand));
                            }

                            // Pausing A should not hand the Resume button to B if B
                            // was already playing. A fresh play event may take over.
                            bool targetPaused = false, newPlayer = false;
                            std::vector<ComPtr<WMC::IGlobalSystemMediaTransportControlsSession>> playingNow;
                            for (size_t i = 0; i < liveSessions.size(); ++i)
                            {
                                const auto& s = liveSessions[i];
                                if (s.Get() == boundSession.Get())
                                    targetPaused = candidates[i].paused;
                                if (! candidates[i].playing || isSelfY2KMeterApp (candidates[i].sourceAppId))
                                    continue;
                                playingNow.push_back (s);
                                if (s.Get() != boundSession.Get() &&
                                    std::none_of (alreadyPlaying.begin(), alreadyPlaying.end(),
                                                  [&] (const auto& old) { return old.Get() == s.Get(); }))
                                    newPlayer = true;
                            }
                            alreadyPlaying.swap (playingNow);
                            if (holdPause && targetPaused && ! newPlayer)
                                return boundSession;
                            holdPause = false;
                            const int bestIdx = selectBestMediaSession (candidates);
                            if (bestIdx >= 0 && (size_t) bestIdx < liveSessions.size())
                                return liveSessions[(size_t) bestIdx];
                        }
                    }

                    if (curSession != nullptr)
                    {
                        HSTRING hsId = nullptr;
                        juce::String appId;
                        if (SUCCEEDED (curSession->get_SourceAppUserModelId (&hsId)) && hsId != nullptr)
                        {
                            appId = hstringToJuce (api, hsId);
                            api.deleteStr (hsId);
                        }
                        if (! isSelfY2KMeterApp (appId))
                            return curSession;
                    }
                    return nullptr;
                };

                while (! stopRequested_.load (std::memory_order_acquire))
                {
                    bool doSessions = false;
                    bool doMedia    = false;
                    bool doPlayback = false;
                    bool doTimeline = false;
                    std::deque<TransportRequest> cmds;
                    {
                        std::unique_lock<std::mutex> lk (wake->mutex);
                        doSessions = wake->sessionsDirty;
                        doMedia    = wake->mediaDirty;
                        doPlayback = wake->playbackDirty;
                        doTimeline = wake->timelineDirty;
                        wake->sessionsDirty = false;
                        wake->mediaDirty    = false;
                        wake->playbackDirty = false;
                        wake->timelineDirty = false;
                        cmds.swap (wake->cmdQueue);
                    }

                    // 10 秒慢速兜底唤醒：仅重检会话列表与播放/时间轴状态，绝不重拉 4MB 封面缩略图
                    if (! doSessions && ! doMedia && ! doPlayback && ! doTimeline && cmds.empty())
                    {
                        doSessions = true;
                        doPlayback = true;
                        doTimeline = true;
                    }

                    if (manager != nullptr)
                    {
                        bool sessionChanged = false;
                        if (doSessions || boundSession == nullptr || ! cmds.empty())
                        {
                            auto chosen = chooseSession();
                            if (chosen.Get() != boundSession.Get())
                            {
                                detachSessionEvents (boundSession, mediaTok, playbackTok, timelineTok);
                                boundSession   = chosen;
                                boundId = chosen != nullptr ? nextSessionId.fetch_add (1) : 0;
                                holdPause = false;
                                sessionChanged = true;
                                doMedia        = true;
                                doPlayback     = true;
                                doTimeline     = true;

                                cachedAppId.clear();
                                cachedAppName.clear();
                                cachedTitle.clear();
                                cachedArtist.clear();
                                cachedAlbum.clear();
                                cachedArtHash = 0;
                                cachedArtImg  = {};

                                if (boundSession != nullptr)
                                {
                                    HSTRING hsAppId = nullptr;
                                    if (SUCCEEDED (boundSession->get_SourceAppUserModelId (&hsAppId)) && hsAppId != nullptr)
                                    {
                                        cachedAppId   = hstringToJuce (api, hsAppId);
                                        cachedAppName = friendlyMediaAppName (cachedAppId);
                                        api.deleteStr (hsAppId);
                                    }

                                    auto onMedia = Callback<WF::ITypedEventHandler<
                                        WMC::GlobalSystemMediaTransportControlsSession*,
                                        WMC::MediaPropertiesChangedEventArgs*>> (
                                        [wake] (WMC::IGlobalSystemMediaTransportControlsSession*,
                                                WMC::IMediaPropertiesChangedEventArgs*) -> HRESULT
                                        {
                                            wake->markMediaDirty();
                                            return S_OK;
                                        });
                                    auto onPlay = Callback<WF::ITypedEventHandler<
                                        WMC::GlobalSystemMediaTransportControlsSession*,
                                        WMC::PlaybackInfoChangedEventArgs*>> (
                                        [wake] (WMC::IGlobalSystemMediaTransportControlsSession*,
                                                WMC::IPlaybackInfoChangedEventArgs*) -> HRESULT
                                        {
                                            wake->markPlaybackDirty();
                                            return S_OK;
                                        });
                                    auto onTime = Callback<WF::ITypedEventHandler<
                                        WMC::GlobalSystemMediaTransportControlsSession*,
                                        WMC::TimelinePropertiesChangedEventArgs*>> (
                                        [wake] (WMC::IGlobalSystemMediaTransportControlsSession*,
                                                WMC::ITimelinePropertiesChangedEventArgs*) -> HRESULT
                                        {
                                            wake->markTimelineDirty();
                                            return S_OK;
                                        });

                                    if (onMedia != nullptr) boundSession->add_MediaPropertiesChanged (onMedia.Get(), &mediaTok);
                                    if (onPlay  != nullptr) boundSession->add_PlaybackInfoChanged    (onPlay.Get(),  &playbackTok);
                                    if (onTime  != nullptr) boundSession->add_TimelinePropertiesChanged (onTime.Get(), &timelineTok);
                                }
                            }
                        }

                        // 先执行外部媒体控制指令
                        if (boundSession != nullptr && ! cmds.empty())
                        {
                            for (const auto& request : cmds)
                            {
                                const auto cmd = request.command;
                                ComPtr<WF::IAsyncOperation<bool>> op;
                                if (request.sessionId != 0)
                                {
                                    if (request.sessionId != boundId || ! request.matches (lastPublishedSnap))
                                        continue;
                                    // Check fresh metadata, not a cache captured before
                                    // MediaPropertiesChanged. Never issue a blind toggle.
                                    ComPtr<WF::IAsyncOperation<WMC::GlobalSystemMediaTransportControlsSessionMediaProperties*>> read;
                                    ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionMediaProperties> props;
                                    if (FAILED (boundSession->TryGetMediaPropertiesAsync (&read)) || read == nullptr
                                        || ! awaitAsyncOp (read.Get(), stopEvent_, 500, props.GetAddressOf()) || props == nullptr)
                                        continue;
                                    auto verify = lastPublishedSnap;
                                    HSTRING title = nullptr, artist = nullptr;
                                    props->get_Title (&title);
                                    props->get_Artist (&artist);
                                    verify.title = title != nullptr ? hstringToJuce (api, title).trim() : juce::String();
                                    verify.artist = artist != nullptr ? hstringToJuce (api, artist).trim() : juce::String();
                                    if (title != nullptr) api.deleteStr (title);
                                    if (artist != nullptr) api.deleteStr (artist);
                                    // The player may have stopped, resumed or revoked
                                    // control while we were waiting for its metadata.
                                    readPlayback (verify);
                                    if (! request.matches (verify) || stopRequested_.load())
                                    {
                                        doMedia = true;
                                        continue;
                                    }
                                    if (cmd == TransportCommand::nextTrack)
                                        boundSession->TrySkipNextAsync (&op);
                                    else if (cmd == TransportCommand::prevTrack)
                                        boundSession->TrySkipPreviousAsync (&op);
                                    else if (request.wasPlaying)
                                        boundSession->TryPauseAsync (&op);
                                    else
                                        boundSession->TryPlayAsync (&op);
                                }
                                else if (cmd == TransportCommand::playPause)
                                    boundSession->TryTogglePlayPauseAsync (&op);
                                else if (cmd == TransportCommand::nextTrack)
                                    boundSession->TrySkipNextAsync (&op);
                                else if (cmd == TransportCommand::prevTrack)
                                    boundSession->TrySkipPreviousAsync (&op);

                                if (op != nullptr)
                                {
                                    boolean ok = FALSE;
                                    if (awaitAsyncOp (op.Get(), stopEvent_, 600, &ok) && ok && request.sessionId != 0)
                                        holdPause = cmd == TransportCommand::playPause && request.wasPlaying;
                                }
                            }
                            doPlayback = true;
                            doTimeline = true;
                        }

                        // 采集快照（事件驱动：仅在 mediaDirty / 会话切换 / 正在播放但歌名为空时拉取曲目与封面）
                        SystemMediaSnapshot snap;
                        snap.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;

                        if (boundSession != nullptr && ! stopRequested_.load (std::memory_order_acquire))
                        {
                            snap.sourceAppId   = cachedAppId;
                            snap.sourceAppName = cachedAppName;
                            snap.sessionId = boundId;

                            readPlayback (snap);

                            ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionTimelineProperties> timeline;
                            if (SUCCEEDED (boundSession->GetTimelineProperties (&timeline)) && timeline != nullptr)
                            {
                                WF::TimeSpan posTs {}, endTs {};
                                WF::DateTime lastUpd {};
                                double rawPosSec = 0.0;
                                if (SUCCEEDED (timeline->get_Position (&posTs)))
                                    rawPosSec = juce::jmax (0.0, (double) posTs.Duration / 10000000.0);
                                if (SUCCEEDED (timeline->get_EndTime (&endTs)))
                                    snap.durationSec = juce::jmax (0.0, (double) endTs.Duration / 10000000.0);

                                int64_t lastUpd100ns = 0;
                                if (SUCCEEDED (timeline->get_LastUpdatedTime (&lastUpd)))
                                    lastUpd100ns = lastUpd.UniversalTime;

                                FILETIME ftNow {};
                                ::GetSystemTimeAsFileTime (&ftNow);
                                ULARGE_INTEGER uliNow {};
                                uliNow.LowPart  = ftNow.dwLowDateTime;
                                uliNow.HighPart = ftNow.dwHighDateTime;
                                const int64_t now100ns = static_cast<int64_t> (uliNow.QuadPart);

                                snap.positionSec = computeAnchoredPositionFromFileTime (
                                    rawPosSec, lastUpd100ns, now100ns, snap.playing, snap.durationSec);
                                snap.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
                            }

                            const bool needMediaFetch = doMedia || sessionChanged || (snap.playing && cachedTitle.isEmpty());
                            if (needMediaFetch && ! stopRequested_.load (std::memory_order_acquire))
                            {
                                ComPtr<WF::IAsyncOperation<WMC::GlobalSystemMediaTransportControlsSessionMediaProperties*>> propsOp;
                                if (SUCCEEDED (boundSession->TryGetMediaPropertiesAsync (&propsOp)) && propsOp != nullptr)
                                {
                                    ComPtr<WMC::IGlobalSystemMediaTransportControlsSessionMediaProperties> props;
                                    if (awaitAsyncOp (propsOp.Get(), stopEvent_, 1200, props.GetAddressOf()) && props != nullptr)
                                    {
                                        auto readHStr = [&] (HRESULT (STDMETHODCALLTYPE WMC::IGlobalSystemMediaTransportControlsSessionMediaProperties::*getter) (HSTRING*)) -> juce::String
                                        {
                                            HSTRING hs = nullptr;
                                            if (SUCCEEDED ((props.Get()->*getter) (&hs)) && hs != nullptr)
                                            {
                                                auto s = hstringToJuce (api, hs);
                                                api.deleteStr (hs);
                                                return s.trim();
                                            }
                                            return {};
                                        };

                                        cachedTitle  = readHStr (&WMC::IGlobalSystemMediaTransportControlsSessionMediaProperties::get_Title);
                                        cachedArtist = readHStr (&WMC::IGlobalSystemMediaTransportControlsSessionMediaProperties::get_Artist);
                                        cachedAlbum  = readHStr (&WMC::IGlobalSystemMediaTransportControlsSessionMediaProperties::get_AlbumTitle);

                                        ComPtr<WSS::IRandomAccessStreamReference> thumbRef;
                                        if (SUCCEEDED (props->get_Thumbnail (&thumbRef)) && thumbRef != nullptr)
                                        {
                                            const auto rawBytes = readThumbnailBytes (api, thumbRef.Get(), stopEvent_);
                                            if (! rawBytes.empty())
                                            {
                                                const uint64_t h = computeArtworkBytesHash (rawBytes.data(), rawBytes.size());
                                                if (h != cachedArtHash || ! cachedArtImg.isValid())
                                                {
                                                    auto decoded = y2k::winwic::decodeMemorySafe (rawBytes.data(), rawBytes.size(), 256);
                                                    if (decoded.isValid())
                                                    {
                                                        cachedArtHash = h;
                                                        cachedArtImg  = decoded;
                                                    }
                                                }
                                            }
                                            else
                                            {
                                                cachedArtHash = 0;
                                                cachedArtImg  = {};
                                            }
                                        }
                                        else
                                        {
                                            cachedArtHash = 0;
                                            cachedArtImg  = {};
                                        }
                                    }
                                }
                            }

                            snap.title       = cachedTitle;
                            snap.artist      = cachedArtist;
                            snap.album       = cachedAlbum;
                            snap.artworkHash = cachedArtHash;
                            snap.artwork     = cachedArtImg;
                        }

                        const bool changed = ! hasPublishedOnce || ! snapshotContentEquals (lastPublishedSnap, snap);
                        if (changed && ! stopRequested_.load (std::memory_order_acquire) && onUpdate_)
                        {
                            lastPublishedSnap = snap;
                            hasPublishedOnce  = true;
                            onUpdate_ (std::move (snap));
                        }
                    }

                    std::unique_lock<std::mutex> lk (wake->mutex);
                    wake->cv.wait_for (lk, std::chrono::milliseconds (10000), [this, &wake]()
                    {
                        return stopRequested_.load (std::memory_order_acquire) || wake->hasPendingWork();
                    });
                }

                detachSessionEvents (boundSession, mediaTok, playbackTok, timelineTok);
                if (manager != nullptr)
                {
                    if (mgrToken.value != 0)      manager->remove_CurrentSessionChanged (mgrToken);
                    if (sessionsToken.value != 0) manager->remove_SessionsChanged (sessionsToken);
                }
            }

            if (shouldUninit)
                api.roUninit();
        }

        std::function<void (SystemMediaSnapshot)> onUpdate_;
        std::atomic<bool>                         stopRequested_ { false };
        HANDLE                                    stopEvent_ = nullptr;
        std::shared_ptr<WakeState>                wake_;
        std::thread                               worker_;
    };
} // namespace

std::unique_ptr<IPlatformMediaBackend> createPlatformMediaBackend()
{
    return std::make_unique<WindowsSmtcBackend>();
}

} // namespace y2k::media

#endif // JUCE_WINDOWS
