// ==========================================================
// WasapiLoopbackCapture.cpp
//   使用裸 WASAPI 在单一常驻后台 Pro-Audio MTA 线程内完成三类实时音频采集（见头文件）：
//
//   A) systemLoopback —— 渲染端点（扬声器/耳机）混音输出回环
//      - IMMDeviceEnumerator::GetDefaultAudioEndpoint(eRender, eConsole)，指定端点时改用 GetDevice(id)
//      - 优先启用 AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK 事件驱动，
//        老驱动不支持时自动无损降级至带 stopEvent 中断的 5ms 轮询
//
//   B) processLoopback —— 定向程序进程树回环（Windows 10 2004+）
//      - ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, ...)
//      - 完成事件与 wakeAndStopEvent_ 通过 WaitForMultipleObjects 联合等待，stop() 0 ms 打断
//
//   C) defaultInput —— 录音端点（麦克风/声卡输入）原生 WASAPI 采集
//      - IMMDeviceEnumerator::GetDefaultAudioEndpoint(eCapture, eMultimedia/eConsole)，指定端点时改用 GetDevice(id)
//      - 单次 GetMixFormat + Initialize(SHARED, EVENTCALLBACK)，省去 JUCE AudioDeviceManager
//        在 UI 线程同步发起 1400+ 次 IsFormatSupported RPC 及反复重开输出设备的 300~1500 ms 卡顿
//      - 保留物理单声道(1) / 立体声(2) 通道标记，保证单声道麦克风 LUFS 计权零 +3.01 dB 误差
// ==========================================================

#include "WasapiLoopbackCapture.h"
#include "AppAudioTargets.h"

#if JUCE_WINDOWS

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <avrt.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__SSE2__)
    #include <emmintrin.h>
#endif

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "mmdevapi.lib")   // ActivateAudioInterfaceAsync

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
 #define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
 #define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace y2k
{

namespace
{
    // RAII：常驻后台采集线程的 COM MTA 套间（仅在首次线程启动与最终析构时各跑一次）
    struct ComApartment
    {
        HRESULT initHr = E_FAIL;
        bool    ok     = false;

        ComApartment()
        {
            initHr = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
            ok = SUCCEEDED (initHr) || initHr == RPC_E_CHANGED_MODE;
        }

        ~ComApartment()
        {
            if (SUCCEEDED (initHr))
                CoUninitialize();
        }
    };

    using Microsoft::WRL::ComPtr;

    struct CoTaskMemDeleter { void operator() (void* p) const noexcept { CoTaskMemFree (p); } };
    using MixFormatPtr = std::unique_ptr<WAVEFORMATEX, CoTaskMemDeleter>;

    juce::String hrText (HRESULT hr)
    {
        return "hr=0x" + juce::String::toHexString ((int) hr);
    }

    // 校验当前 WAVEFORMATEX 是否能由 decodeToStereoFloat 直接无损解码
    bool isSupportedDecodeFormat (const WAVEFORMATEX* wf) noexcept
    {
        if (wf == nullptr || wf->nChannels < 1 || wf->nSamplesPerSec < 8000 || wf->nBlockAlign < 1)
            return false;

        bool isFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
        bool isPcm   = (wf->wFormatTag == WAVE_FORMAT_PCM);

        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE
            && wf->cbSize >= (sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX)))
        {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (wf);
            isFloat = (ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
            isPcm   = (ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM);
        }

        if (isFloat)
            return wf->wBitsPerSample == 32 || wf->wBitsPerSample == 64;

        if (isPcm)
            return wf->wBitsPerSample == 8
                || wf->wBitsPerSample == 16
                || wf->wBitsPerSample == 24
                || wf->wBitsPerSample == 32;

        return false;
    }

    void buildFloatStereoOrMonoFormat (WAVEFORMATEXTENSIBLE& outFmt, WORD channels, DWORD sampleRate) noexcept
    {
        channels   = (WORD) juce::jlimit (1, 2, (int) channels);
        sampleRate = (sampleRate >= 8000 ? sampleRate : 48000u);

        outFmt = {};
        outFmt.Format.wFormatTag           = WAVE_FORMAT_EXTENSIBLE;
        outFmt.Format.nChannels            = channels;
        outFmt.Format.nSamplesPerSec       = sampleRate;
        outFmt.Format.wBitsPerSample       = 32;
        outFmt.Format.nBlockAlign          = (WORD) (channels * sizeof (float));
        outFmt.Format.nAvgBytesPerSec      = sampleRate * outFmt.Format.nBlockAlign;
        outFmt.Format.cbSize               = (WORD) (sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX));
        outFmt.Samples.wValidBitsPerSample = 32;
        outFmt.dwChannelMask               = (channels == 1)
                                                 ? SPEAKER_FRONT_CENTER
                                                 : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
        outFmt.SubFormat                   = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    }

    // 把 interleaved 字节流按设备 mix format 解码为两路平面 float32（取前 2 ch；mono 则 L=R）
    int decodeToStereoFloat (const BYTE*         src,
                             int                 framesAvailable,
                             const WAVEFORMATEX* wf,
                             std::vector<float>& L,
                             std::vector<float>& R)
    {
        L.resize ((size_t) framesAvailable);
        R.resize ((size_t) framesAvailable);
        if (framesAvailable <= 0)
            return 0;

        const int channels   = wf->nChannels;
        const int bytesPerFr = wf->nBlockAlign;
        const int bps        = wf->wBitsPerSample;

        bool isFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE
            && wf->cbSize >= (sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX)))
        {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (wf);
            isFloat = (ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        }

        // 高频快速路径 1：双声道紧凑 float32（Windows 共享混音最常见格式，SSE2 4 帧并行解交织）
        if (isFloat && bps == 32 && channels == 2 && bytesPerFr == 8)
        {
            const auto* fSrc = reinterpret_cast<const float*> (src);
            float* dstL = L.data();
            float* dstR = R.data();
            int f = 0;
#if defined(_M_X64) || defined(_M_AMD64) || defined(__SSE2__)
            for (; f + 4 <= framesAvailable; f += 4)
            {
                const __m128 v0 = _mm_loadu_ps (fSrc + f * 2);
                const __m128 v1 = _mm_loadu_ps (fSrc + f * 2 + 4);
                _mm_storeu_ps (dstL + f, _mm_shuffle_ps (v0, v1, _MM_SHUFFLE (2, 0, 2, 0)));
                _mm_storeu_ps (dstR + f, _mm_shuffle_ps (v0, v1, _MM_SHUFFLE (3, 1, 3, 1)));
            }
#endif
            for (; f < framesAvailable; ++f)
            {
                dstL[f] = fSrc[f * 2];
                dstR[f] = fSrc[f * 2 + 1];
            }
            return framesAvailable;
        }

        // 高频快速路径 2：单声道紧凑 float32（绝大多数 USB 麦克风 / 耳麦）
        if (isFloat && bps == 32 && channels == 1 && bytesPerFr == 4)
        {
            const size_t byteCount = (size_t) framesAvailable * sizeof (float);
            std::memcpy (L.data(), src, byteCount);
            std::memcpy (R.data(), src, byteCount);
            return framesAvailable;
        }

        auto readSample = [&] (const BYTE* p) noexcept -> float
        {
            if (isFloat)
            {
                if (bps == 32)
                {
                    float v;
                    std::memcpy (&v, p, sizeof (float));
                    return v;
                }
                if (bps == 64)
                {
                    double v;
                    std::memcpy (&v, p, sizeof (double));
                    return (float) v;
                }
                return 0.0f;
            }

            if (bps == 16)
            {
                std::int16_t v;
                std::memcpy (&v, p, 2);
                return (float) v / 32768.0f;
            }
            if (bps == 24)
            {
                const std::int32_t v = ((std::int32_t) (std::int8_t) p[2] << 16)
                                     | ((std::int32_t) p[1] << 8)
                                     |  (std::int32_t) p[0];
                return (float) v / 8388608.0f;
            }
            if (bps == 32)
            {
                // 含 24-in-32 / 20-in-32 WAVEFORMATEXTENSIBLE（KS 规范左对齐于高有效位）
                std::int32_t v;
                std::memcpy (&v, p, 4);
                return (float) v / 2147483648.0f;
            }
            if (bps == 8)
            {
                return ((int) p[0] - 128) / 128.0f;
            }
            return 0.0f;
        };

        const int sampleStride = bps / 8;
        for (int f = 0; f < framesAvailable; ++f)
        {
            const BYTE* frame = src + (size_t) f * (size_t) bytesPerFr;

            if (channels >= 2)
            {
                L[(size_t) f] = readSample (frame);
                R[(size_t) f] = readSample (frame + sampleStride);
            }
            else
            {
                const float s = readSample (frame);
                L[(size_t) f] = s;
                R[(size_t) f] = s;
            }
        }

        return framesAvailable;
    }

    // ------------------------------------------------------
    // 静音补零节拍器
    //   · 回环模式（graceMs = 20ms）：系统静音时渲染引擎停发 packet，20ms 后按墙钟均匀补零；
    //   · 麦克风模式（graceMs = 100ms）：物理麦克风持续吐真实底噪包，放宽窗口确保极端调度抖动下
    //     绝不往真实录音流里插入合成零样本；仅在虚拟声卡断流或热插拔重连空窗期维持表头平滑衰减。
    // ------------------------------------------------------
    struct SilencePacer
    {
        using Clock = std::chrono::steady_clock;

        static constexpr int kMaxSilenceChunk = 1024;

        double            silenceGraceMs = 20.0;
        Clock::time_point lastDataTime   = Clock::now();
        Clock::time_point lastTopUp      = lastDataTime;
        bool              feeding        = false;
        double            framesOwed     = 0.0;

        explicit SilencePacer (double graceMs = 20.0) noexcept
            : silenceGraceMs (graceMs)
        {
        }

        void noteRealData() noexcept
        {
            feeding      = false;
            lastDataTime = Clock::now();
            lastTopUp    = lastDataTime;
            framesOwed   = 0.0;
        }

        int framesDue (double sampleRate) noexcept
        {
            const auto now = Clock::now();

            if (! feeding)
            {
                const double gapMs = std::chrono::duration<double, std::milli> (now - lastDataTime).count();
                if (gapMs < silenceGraceMs)
                    return 0;

                feeding   = true;
                lastTopUp = lastDataTime;
            }

            const double elapsedSec = std::chrono::duration<double> (now - lastTopUp).count();
            lastTopUp = now;

            framesOwed += juce::jlimit (0.0, 0.1, elapsedSec) * sampleRate;

            int frames = (int) framesOwed;
            if (frames <= 0)
                return 0;

            frames = juce::jmin (frames, kMaxSilenceChunk);
            framesOwed -= (double) frames;
            return frames;
        }
    };

    using EmitFn = std::function<void (const float* L, const float* R, int frames, double sr, int sourceCh)>;

    struct CaptureSink
    {
        EmitFn             emit;
        std::vector<float> bufL, bufR;
        SilencePacer       pacer;

        CaptureSink (EmitFn emitFn, double silenceGraceMs)
            : emit (std::move (emitFn)),
              pacer (silenceGraceMs)
        {
            bufL.reserve (4096);
            bufR.reserve (4096);
        }

        void emitSilenceIfDue (double sampleRate, int sourceChannels)
        {
            for (int chunk = 0; chunk < 32; ++chunk)
            {
                const int frames = pacer.framesDue (sampleRate);
                if (frames <= 0)
                    return;

                bufL.assign ((size_t) frames, 0.0f);
                bufR.assign ((size_t) frames, 0.0f);
                if (emit)
                    emit (bufL.data(), bufR.data(), frames, sampleRate, sourceChannels);
            }
        }
    };

    // ------------------------------------------------------
    // 端点拓扑变更通知器（IMMNotificationClient）：
    //   在常驻采集线程上注册一次，稳态采集期仅做 1 次原子整数读取（0 次 COM RPC），
    //   仅当系统真正发生默认设备切换或设备插拔时才重新查询默认端点 ID。
    // ------------------------------------------------------
    class EndpointTopologyNotifier final
        : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                              Microsoft::WRL::FtmBase,
                                              IMMNotificationClient>
    {
    public:
        std::uint32_t epoch() const noexcept
        {
            return epoch_.load (std::memory_order_acquire);
        }

        STDMETHODIMP OnDeviceStateChanged (LPCWSTR, DWORD) override
        {
            epoch_.fetch_add (1u, std::memory_order_release);
            return S_OK;
        }

        STDMETHODIMP OnDeviceAdded (LPCWSTR) override
        {
            epoch_.fetch_add (1u, std::memory_order_release);
            return S_OK;
        }

        STDMETHODIMP OnDeviceRemoved (LPCWSTR) override
        {
            epoch_.fetch_add (1u, std::memory_order_release);
            return S_OK;
        }

        STDMETHODIMP OnDefaultDeviceChanged (EDataFlow, ERole, LPCWSTR) override
        {
            epoch_.fetch_add (1u, std::memory_order_release);
            return S_OK;
        }

        STDMETHODIMP OnPropertyValueChanged (LPCWSTR, const PROPERTYKEY) override
        {
            return S_OK;
        }

    private:
        std::atomic<std::uint32_t> epoch_ { 1u };
    };

    juce::String endpointIdOf (IMMDevice* device)
    {
        LPWSTR rawId = nullptr;
        if (device == nullptr || FAILED (device->GetId (&rawId)) || rawId == nullptr)
            return {};

        const juce::String id (rawId);
        CoTaskMemFree (rawId);
        return id;
    }

    // 解析目标端点。wantedId 非空 = 只认这一个端点；空 = 系统默认端点
    //   （eRender = 默认外放端点；eCapture = 默认录音端点，含无默认标记时的首活动设备兜底）
    juce::String resolveTargetEndpoint (IMMDeviceEnumerator*             enumerator,
                                        EDataFlow                        flow,
                                        const std::wstring&              wantedId,
                                        ComPtr<IMMDevice>&               outDevice,
                                        std::wstring&                    outEndpointId,
                                        WasapiLoopbackCapture::ErrorCode& outCode)
    {
        outDevice.Reset();
        outEndpointId.clear();
        outCode = WasapiLoopbackCapture::ErrorCode::none;

        if (enumerator == nullptr)
        {
            outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
            return "IMMDeviceEnumerator is null";
        }

        if (! wantedId.empty())
        {
            // 方向也要核对：ID 来自存档，绝不能让一个"播放设备"的选择打开麦克风。
            ComPtr<IMMEndpoint> endpoint;
            EDataFlow           actualFlow = eAll;
            DWORD               state      = 0;
            HRESULT hr = enumerator->GetDevice (wantedId.c_str(), &outDevice);
            if (SUCCEEDED (hr) && outDevice != nullptr)
                hr = outDevice->GetState (&state);
            if (SUCCEEDED (hr) && state == DEVICE_STATE_ACTIVE)
                hr = outDevice.As (&endpoint);
            if (SUCCEEDED (hr) && endpoint != nullptr)
                hr = endpoint->GetDataFlow (&actualFlow);

            // 设备可在查询过程中被拔出。旧存档的无效 ID 也按离线处理；
            // 权限或音频服务异常则保留 HRESULT，避免永远只显示“等待设备”。
            if (FAILED (hr) && hr != HRESULT_FROM_WIN32 (ERROR_NOT_FOUND)
                && hr != HRESULT_FROM_WIN32 (ERROR_DEVICE_NOT_CONNECTED)
                && hr != HRESULT_FROM_WIN32 (ERROR_FILE_NOT_FOUND)
                && hr != AUDCLNT_E_DEVICE_INVALIDATED && hr != E_INVALIDARG)
            {
                outDevice.Reset();
                outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                return "Failed to query the selected audio device (" + hrText (hr) + ")";
            }
            if (FAILED (hr) || state != DEVICE_STATE_ACTIVE || actualFlow != flow)
            {
                outDevice.Reset();
                outCode = WasapiLoopbackCapture::ErrorCode::noEndpoint;
                return "The selected audio device is not available.";
            }

            outEndpointId = wantedId;
            return {};
        }

        if (flow == eRender)
        {
            HRESULT hr = enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &outDevice);
            if (FAILED (hr) || outDevice == nullptr)
                hr = enumerator->GetDefaultAudioEndpoint (eRender, eMultimedia, &outDevice);

            if (FAILED (hr) || outDevice == nullptr)
            {
                outCode = WasapiLoopbackCapture::ErrorCode::noEndpoint;
                return "GetDefaultAudioEndpoint(eRender) failed; no active playback device?";
            }
        }
        else
        {
            HRESULT hr = enumerator->GetDefaultAudioEndpoint (eCapture, eMultimedia, &outDevice);
            if (FAILED (hr) || outDevice == nullptr)
                hr = enumerator->GetDefaultAudioEndpoint (eCapture, eConsole, &outDevice);

            if (FAILED (hr) || outDevice == nullptr)
            {
                ComPtr<IMMDeviceCollection> collection;
                UINT count = 0;
                if (SUCCEEDED (enumerator->EnumAudioEndpoints (eCapture, DEVICE_STATE_ACTIVE, &collection))
                    && collection != nullptr
                    && SUCCEEDED (collection->GetCount (&count))
                    && count > 0)
                {
                    collection->Item (0, &outDevice);
                }
            }

            if (outDevice == nullptr)
            {
                outCode = WasapiLoopbackCapture::ErrorCode::noEndpoint;
                return "No input device available.";
            }
        }

        LPWSTR rawId = nullptr;
        if (SUCCEEDED (outDevice->GetId (&rawId)) && rawId != nullptr)
        {
            outEndpointId = rawId;
            CoTaskMemFree (rawId);
        }

        return {};
    }

    // 定向程序模式：盯着目标进程是否还活着
    class TargetWatch
    {
    public:
        TargetWatch (DWORD targetPid, const juce::String& targetExe)
            : pid (targetPid),
              exeName (targetExe),
              process (OpenProcess (SYNCHRONIZE, FALSE, targetPid))
        {
        }

        ~TargetWatch()
        {
            if (process != nullptr)
                CloseHandle (process);
        }

        bool exited()
        {
            if (process != nullptr)
                return WaitForSingleObject (process, 0) == WAIT_OBJECT_0;

            const auto now = std::chrono::steady_clock::now();
            if (now - lastPoll < std::chrono::seconds (2))
                return false;

            lastPoll = now;
            return ! appaudio::isProcessRunning ((std::uint32_t) pid, exeName);
        }

    private:
        const DWORD        pid;
        const juce::String exeName;
        const HANDLE       process;
        std::chrono::steady_clock::time_point lastPoll = std::chrono::steady_clock::now();

        JUCE_DECLARE_NON_COPYABLE (TargetWatch)
    };

    // 端点变化检测器（结合 IMMNotificationClient 原子代次 + 2s 低频兜底校验）：
    //   跟随默认端点时 = 默认端点换了；指定端点时 = 那个端点不可用了
    class EndpointChangeWatch
    {
    public:
        EndpointChangeWatch (IMMDeviceEnumerator*      enumPtr,
                             EDataFlow                 dataFlow,
                             std::wstring              requestedId,
                             std::wstring              activeId,
                             EndpointTopologyNotifier* notifierPtr)
            : enumerator (enumPtr),
              flow (dataFlow),
              wantedId (std::move (requestedId)),
              currentId (std::move (activeId)),
              notifier (notifierPtr),
              seenEpoch (notifierPtr != nullptr ? notifierPtr->epoch() : 0u)
        {
        }

        bool changed()
        {
            if (enumerator == nullptr || currentId.empty())
                return false;

            bool shouldQuery = false;
            if (notifier != nullptr)
            {
                const std::uint32_t curEpoch = notifier->epoch();
                if (curEpoch != seenEpoch)
                {
                    seenEpoch   = curEpoch;
                    shouldQuery = true;
                }
            }

            const auto now = std::chrono::steady_clock::now();
            if (! shouldQuery)
            {
                const auto fallbackInterval = (notifier != nullptr)
                                                  ? std::chrono::milliseconds (2000)
                                                  : std::chrono::milliseconds (500);
                if (now - lastPoll < fallbackInterval)
                    return false;
            }
            lastPoll = now;

            ComPtr<IMMDevice>                dev;
            std::wstring                     latestId;
            WasapiLoopbackCapture::ErrorCode code = WasapiLoopbackCapture::ErrorCode::none;
            if (resolveTargetEndpoint (enumerator, flow, wantedId, dev, latestId, code).isNotEmpty() || dev == nullptr)
                return true; // 目标端点消失（指定的设备被拔 / 设备全部拔出）→ 退出当前流并进入静音重连等待

            return ! latestId.empty() && (latestId != currentId);
        }

    private:
        IMMDeviceEnumerator*      enumerator = nullptr;
        EDataFlow                 flow       = eRender;
        std::wstring              wantedId;
        std::wstring              currentId;
        EndpointTopologyNotifier* notifier   = nullptr;
        std::uint32_t             seenEpoch  = 0;
        std::chrono::steady_clock::time_point lastPoll = std::chrono::steady_clock::now();

        JUCE_DECLARE_NON_COPYABLE (EndpointChangeWatch)
    };

    // 采集主循环：三种采集模式共用。
    //   · 零 Sleep()：等待全部经由 stopEvent（及可选 dataEvent）驱动，stop()/start() 0 ms 瞬时唤醒。
    void pumpCapture (IAudioCaptureClient*         captureClient,
                      const WAVEFORMATEX*          format,
                      HANDLE                       stopEvent,
                      HANDLE                       dataEvent,
                      TargetWatch*                 watch,
                      EndpointChangeWatch*         endpointWatch,
                      const std::function<bool()>& shouldAbort,
                      CaptureSink&                 sink)
    {
        const double sampleRate     = (double) format->nSamplesPerSec;
        const int    sourceChannels = (format->nChannels >= 2 ? 2 : 1);
        const DWORD  pollMs         = 5;

        while (! shouldAbort())
        {
            if (endpointWatch != nullptr && endpointWatch->changed())
                return;

            UINT32 packetLength = 0;
            HRESULT hr = captureClient->GetNextPacketSize (&packetLength);
            if (FAILED (hr))
                return;   // 流失效（如 AUDCLNT_E_DEVICE_INVALIDATED）

            if (packetLength == 0)
            {
                if (watch != nullptr && watch->exited())
                    return;

                sink.emitSilenceIfDue (sampleRate, sourceChannels);

                if (dataEvent != nullptr)
                {
                    HANDLE waits[2] = { stopEvent, dataEvent };
                    const DWORD res = WaitForMultipleObjects (2, waits, FALSE, pollMs);
                    if (res == WAIT_OBJECT_0)
                        return; // stopEvent 触发 → 0 ms 立即退出
                }
                else
                {
                    if (WaitForSingleObject (stopEvent, pollMs) == WAIT_OBJECT_0)
                        return; // stopEvent 触发 → 0 ms 立即退出
                }
                continue;
            }

            sink.pacer.noteRealData();

            while (packetLength != 0)
            {
                BYTE*  data   = nullptr;
                UINT32 frames = 0;
                DWORD  flags  = 0;

                hr = captureClient->GetBuffer (&data, &frames, &flags, nullptr, nullptr);
                if (FAILED (hr))
                    return;

                if (frames > 0)
                {
                    const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;

                    if (! silent && data != nullptr)
                    {
                        // 非静音包由 decodeToStereoFloat 100% 覆盖全部采样，避免 assign(..., 0.0f) 预先整块清零的双重内存写带宽
                        decodeToStereoFloat (data, (int) frames, format, sink.bufL, sink.bufR);
                    }
                    else
                    {
                        sink.bufL.assign ((size_t) frames, 0.0f);
                        sink.bufR.assign ((size_t) frames, 0.0f);
                    }

                    if (sink.emit)
                        sink.emit (sink.bufL.data(), sink.bufR.data(), (int) frames, sampleRate, sourceChannels);
                }

                captureClient->ReleaseBuffer (frames);

                if (shouldAbort() || (endpointWatch != nullptr && endpointWatch->changed()))
                    return;

                hr = captureClient->GetNextPacketSize (&packetLength);
                if (FAILED (hr))
                    return;
            }
        }
    }

    // 可被 stopEvent 0 ms 瞬时打断的等待辅助（替代旧版所有 Sleep(5) 循环）
    bool waitInterruptibleMs (HANDLE                       stopEvent,
                              const std::function<bool()>& shouldAbort,
                              int                          totalMs,
                              CaptureSink*                 sink,
                              double                       sampleRate,
                              int                          sourceChannels)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (totalMs);
        while (! shouldAbort())
        {
            if (sink != nullptr)
                sink->emitSilenceIfDue (sampleRate, sourceChannels);

            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
                return true;

            const auto remMs = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now).count();
            const DWORD slice = (DWORD) juce::jlimit<long long> (1, 5, remMs);
            if (WaitForSingleObject (stopEvent, slice) == WAIT_OBJECT_0)
                return false;
        }
        return false;
    }

    // 一条物理端点（eRender 回环 或 eCapture 麦克风）采集流的 RAII 封装
    struct EndpointStream
    {
        ComPtr<IAudioClient>        client;
        ComPtr<IAudioCaptureClient> capture;
        HANDLE                      dataEvent    = nullptr;
        MixFormatPtr                mixFormat;
        WAVEFORMATEXTENSIBLE        convertedFmt {};
        const WAVEFORMATEX*         activeFormat = nullptr;
        std::wstring                endpointId;

        ~EndpointStream()
        {
            capture.Reset();
            if (client != nullptr)
            {
                client->Stop();
                client.Reset();
            }
            if (dataEvent != nullptr)
                CloseHandle (dataEvent);
        }

        juce::String open (IMMDeviceEnumerator*             enumerator,
                           bool                             isInputCapture,
                           const std::wstring&              wantedId,
                           const std::function<bool()>&     shouldAbort,
                           WasapiLoopbackCapture::ErrorCode& outCode)
        {
            outCode = WasapiLoopbackCapture::ErrorCode::none;
            if (shouldAbort())
                return "aborted";

            ComPtr<IMMDevice> device;
            const juce::String resolveErr = resolveTargetEndpoint (
                enumerator, isInputCapture ? eCapture : eRender, wantedId, device, endpointId, outCode);
            if (resolveErr.isNotEmpty() || device == nullptr)
                return resolveErr;

            if (shouldAbort())
                return "aborted";

            HRESULT hr = device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                           (void**) client.ReleaseAndGetAddressOf());
            if (FAILED (hr) || client == nullptr)
            {
                outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                return "IMMDevice::Activate(IAudioClient) failed (" + hrText (hr) + ")";
            }

            WAVEFORMATEX* rawMix = nullptr;
            hr = client->GetMixFormat (&rawMix);
            if (FAILED (hr) || rawMix == nullptr)
            {
                outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                return "IAudioClient::GetMixFormat failed (" + hrText (hr) + ")";
            }
            mixFormat.reset (rawMix);

            const DWORD baseFlags = isInputCapture ? 0u : (DWORD) AUDCLNT_STREAMFLAGS_LOOPBACK;
            bool initialized  = false;
            bool useDataEvent = false;
            HRESULT lastInitHr = E_FAIL;

            // 1) 首选：原生 mixFormat + EVENTCALLBACK 事件驱动（最低抖动 + 0 轮询唤醒）
            if (isSupportedDecodeFormat (mixFormat.get()))
            {
                REFERENCE_TIME bufDur = isInputCapture ? 0 : (20 * 1000 * 100);
                if (isInputCapture)
                {
                    REFERENCE_TIME defPeriod = 0, minPeriod = 0;
                    if (SUCCEEDED (client->GetDevicePeriod (&defPeriod, &minPeriod)) && defPeriod > 0)
                        bufDur = defPeriod;
                }

                lastInitHr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                                 baseFlags | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                 bufDur,
                                                 0,
                                                 mixFormat.get(),
                                                 nullptr);
                if (SUCCEEDED (lastInitHr))
                {
                    activeFormat = mixFormat.get();
                    initialized  = true;
                    useDataEvent = true;
                }
            }

            // 2) 回退 A：某虚拟声卡/旧驱动拒绝 EVENTCALLBACK → 重新激活干净 IAudioClient 走无事件共享流
            if (! initialized && ! shouldAbort() && isSupportedDecodeFormat (mixFormat.get()))
            {
                client.Reset();
                if (SUCCEEDED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                                 (void**) client.ReleaseAndGetAddressOf()))
                    && client != nullptr)
                {
                    const REFERENCE_TIME bufDur = 20 * 1000 * 100; // 20ms
                    lastInitHr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                                     baseFlags,
                                                     bufDur,
                                                     0,
                                                     mixFormat.get(),
                                                     nullptr);
                    if (SUCCEEDED (lastInitHr))
                    {
                        activeFormat = mixFormat.get();
                        initialized  = true;
                        useDataEvent = false;
                    }
                }
            }

            // 3) 回退 B：特殊多通道/非标准 SubFormat → 请求 Windows 音频引擎自动转为标准 float32
            if (! initialized && ! shouldAbort())
            {
                client.Reset();
                if (SUCCEEDED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                                 (void**) client.ReleaseAndGetAddressOf()))
                    && client != nullptr)
                {
                    buildFloatStereoOrMonoFormat (convertedFmt,
                                                  mixFormat->nChannels,
                                                  mixFormat->nSamplesPerSec);
                    const REFERENCE_TIME bufDur = 20 * 1000 * 100;
                    const DWORD convFlags = baseFlags
                                          | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                                          | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                    lastInitHr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                                     convFlags,
                                                     bufDur,
                                                     0,
                                                     &convertedFmt.Format,
                                                     nullptr);
                    if (SUCCEEDED (lastInitHr))
                    {
                        activeFormat = &convertedFmt.Format;
                        initialized  = true;
                        useDataEvent = false;
                    }
                }
            }

            if (! initialized || client == nullptr || activeFormat == nullptr)
            {
                outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                return juce::String (isInputCapture ? "IAudioClient::Initialize(INPUT) failed ("
                                                    : "IAudioClient::Initialize(LOOPBACK) failed (")
                     + hrText (lastInitHr) + ")";
            }

            if (useDataEvent)
            {
                dataEvent = CreateEventW (nullptr, FALSE, FALSE, nullptr);
                if (dataEvent == nullptr)
                {
                    outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                    return "CreateEventW(dataEvent) failed";
                }

                hr = client->SetEventHandle (dataEvent);
                if (FAILED (hr))
                {
                    outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                    return "IAudioClient::SetEventHandle failed (" + hrText (hr) + ")";
                }
            }

            hr = client->GetService (__uuidof (IAudioCaptureClient),
                                     (void**) capture.ReleaseAndGetAddressOf());
            if (FAILED (hr) || capture == nullptr)
            {
                outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                return "IAudioClient::GetService(IAudioCaptureClient) failed (" + hrText (hr) + ")";
            }

            hr = client->Start();
            if (FAILED (hr))
            {
                outCode = WasapiLoopbackCapture::ErrorCode::openFailed;
                return "IAudioClient::Start failed (" + hrText (hr) + ")";
            }

            return {};
        }
    };

    // 查询默认播放端点采样率（供进程级回环对齐采样率）
    double queryDefaultRenderSampleRate (IMMDeviceEnumerator* enumerator, double fallbackRate = 48000.0)
    {
        if (enumerator == nullptr)
            return fallbackRate;

        ComPtr<IMMDevice>   device;
        ComPtr<IAudioClient> client;
        WAVEFORMATEX*       rawFmt = nullptr;
        if (SUCCEEDED (enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &device))
            && device != nullptr
            && SUCCEEDED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                            (void**) client.ReleaseAndGetAddressOf()))
            && client != nullptr
            && SUCCEEDED (client->GetMixFormat (&rawFmt))
            && rawFmt != nullptr)
        {
            const DWORD sr = rawFmt->nSamplesPerSec;
            CoTaskMemFree (rawFmt);
            if (sr >= 8000)
                return (double) sr;
        }
        return fallbackRate;
    }

    // ------------------------------------------------------
    // ActivateAudioInterfaceAsync 的完成回调（Win32 事件联合等待：stopEvent 0 ms 瞬时中止）
    // ------------------------------------------------------
    class ProcessLoopbackActivation final
        : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                              Microsoft::WRL::FtmBase,
                                              IActivateAudioInterfaceCompletionHandler>
    {
    public:
        explicit ProcessLoopbackActivation (DWORD targetPid)
            : completedEvent (CreateEventW (nullptr, TRUE, FALSE, nullptr))
        {
            params.ActivationType                            = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            params.ProcessLoopbackParams.TargetProcessId     = targetPid;
            params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

            activateParams.vt             = VT_BLOB;
            activateParams.blob.cbSize    = sizeof (params);
            activateParams.blob.pBlobData = reinterpret_cast<BYTE*> (&params);
        }

        ~ProcessLoopbackActivation() override
        {
            if (completedEvent != nullptr)
                CloseHandle (completedEvent);
        }

        HRESULT activate (HANDLE                       stopEvent,
                          const std::function<bool()>& shouldAbort,
                          ComPtr<IAudioClient>&        outClient)
        {
            if (completedEvent == nullptr)
                return E_OUTOFMEMORY;
            if (shouldAbort())
                return E_ABORT;

            ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
            const HRESULT hr = ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                                            __uuidof (IAudioClient),
                                                            &activateParams,
                                                            this,
                                                            &operation);
            if (FAILED (hr))
                return hr;

            HANDLE waits[2] = { stopEvent, completedEvent };
            const DWORD waitRes = WaitForMultipleObjects (2, waits, FALSE, 2500);
            if (waitRes == WAIT_OBJECT_0 || shouldAbort())
                return E_ABORT;

            if (waitRes == WAIT_OBJECT_0 + 1)
            {
                if (SUCCEEDED (result))
                    outClient = std::move (client);
                return result;
            }

            return HRESULT_FROM_WIN32 (ERROR_TIMEOUT);
        }

        STDMETHODIMP ActivateCompleted (IActivateAudioInterfaceAsyncOperation* operation) override
        {
            HRESULT          activateResult = E_FAIL;
            ComPtr<IUnknown> activated;

            HRESULT hr = operation->GetActivateResult (&activateResult, &activated);
            if (SUCCEEDED (hr))
                hr = activateResult;
            if (SUCCEEDED (hr))
                hr = (activated != nullptr) ? activated.As (&client) : E_NOINTERFACE;

            result = hr;
            if (completedEvent != nullptr)
                SetEvent (completedEvent);
            return S_OK;
        }

    private:
        AUDIOCLIENT_ACTIVATION_PARAMS params {};
        PROPVARIANT                   activateParams {};
        HANDLE                        completedEvent = nullptr;
        HRESULT                       result         = E_FAIL;
        ComPtr<IAudioClient>          client;
    };

    struct ProcessStream
    {
        ComPtr<IAudioClient>        client;
        ComPtr<IAudioCaptureClient> capture;
        HANDLE                      dataEvent = nullptr;
        WAVEFORMATEXTENSIBLE        format {};

        ~ProcessStream()
        {
            capture.Reset();
            if (client != nullptr)
            {
                client->Stop();
                client.Reset();
            }
            if (dataEvent != nullptr)
                CloseHandle (dataEvent);
        }

        juce::String open (DWORD                        pid,
                           DWORD                        sampleRate,
                           HANDLE                       stopEvent,
                           const std::function<bool()>& shouldAbort)
        {
            auto tryActivateAndInit = [&] (DWORD rate, HRESULT& outInitHr) -> juce::String
            {
                client.Reset();
                outInitHr = S_OK;

                const auto activation = Microsoft::WRL::Make<ProcessLoopbackActivation> (pid);
                const HRESULT hrActivate = (activation != nullptr)
                                               ? activation->activate (stopEvent, shouldAbort, client)
                                               : E_OUTOFMEMORY;
                if (FAILED (hrActivate) || client == nullptr)
                    return "ActivateAudioInterfaceAsync(process loopback) failed (" + hrText (hrActivate) + ")";

                buildFloatStereoOrMonoFormat (format, 2, rate);

                const REFERENCE_TIME bufferDuration = 20 * 1000 * 100;
                outInitHr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                                AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                bufferDuration,
                                                0,
                                                &format.Format,
                                                nullptr);
                if (FAILED (outInitHr))
                    return "IAudioClient::Initialize(process loopback) failed (" + hrText (outInitHr) + ")";

                return {};
            };

            HRESULT initHr = S_OK;
            juce::String err = tryActivateAndInit (sampleRate, initHr);
            if (err.isNotEmpty()
                && ! shouldAbort()
                && sampleRate != 48000
                && (initHr == AUDCLNT_E_UNSUPPORTED_FORMAT || initHr == E_INVALIDARG))
            {
                err = tryActivateAndInit (48000, initHr);
            }
            if (err.isNotEmpty())
                return err;

            dataEvent = CreateEventW (nullptr, FALSE, FALSE, nullptr);
            if (dataEvent == nullptr)
                return "CreateEvent failed";

            HRESULT hr = client->SetEventHandle (dataEvent);
            if (FAILED (hr))
                return "IAudioClient::SetEventHandle failed (" + hrText (hr) + ")";

            hr = client->GetService (__uuidof (IAudioCaptureClient), (void**) capture.ReleaseAndGetAddressOf());
            if (FAILED (hr) || capture == nullptr)
                return "IAudioClient::GetService(IAudioCaptureClient) failed (" + hrText (hr) + ")";

            hr = client->Start();
            if (FAILED (hr))
                return "IAudioClient::Start failed (" + hrText (hr) + ")";

            return {};
        }
    };
} // namespace

juce::Array<WasapiLoopbackCapture::EndpointInfo> WasapiLoopbackCapture::listEndpoints (bool isInput)
{
    juce::Array<EndpointInfo> result;
    const EDataFlow flow = isInput ? eCapture : eRender;

    ComApartment com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    UINT count = 0;
    if (! com.ok
        || FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                     IID_PPV_ARGS (enumerator.GetAddressOf())))
        || FAILED (enumerator->EnumAudioEndpoints (flow, DEVICE_STATE_ACTIVE, &devices))
        || FAILED (devices->GetCount (&count)))
        return result;

    // 与采集线程用同一套默认端点判定，标出来的"默认"就是实际会采的那个
    ComPtr<IMMDevice> defaultDevice;
    std::wstring      defaultId;
    ErrorCode         ignored = ErrorCode::none;
    resolveTargetEndpoint (enumerator.Get(), flow, {}, defaultDevice, defaultId, ignored);

    for (UINT i = 0; i < count; ++i)
    {
        ComPtr<IMMDevice>      device;
        ComPtr<IPropertyStore> props;
        if (FAILED (devices->Item (i, &device)))
            continue;

        EndpointInfo info;
        info.id = endpointIdOf (device.Get());
        if (info.id.isEmpty())
            continue;

        if (SUCCEEDED (device->OpenPropertyStore (STGM_READ, &props)))
        {
            PROPVARIANT value;
            PropVariantInit (&value);
            if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &value))
                && value.vt == VT_LPWSTR && value.pwszVal != nullptr)
                info.name = juce::String (value.pwszVal).trim();
            PropVariantClear (&value);
        }
        if (info.name.isEmpty())
            info.name = info.id;

        info.isDefault = (info.id == juce::String (defaultId.c_str()));
        result.add (std::move (info));
    }

    std::sort (result.begin(), result.end(), [] (const EndpointInfo& a, const EndpointInfo& b)
    {
        const int byName = a.name.compareIgnoreCase (b.name);
        return byName != 0 ? byName < 0 : a.id < b.id;
    });
    return result;
}

WasapiLoopbackCapture::WasapiLoopbackCapture()
    : wakeAndStopEvent_ (CreateEventW (nullptr, TRUE, FALSE, nullptr))
{
}

WasapiLoopbackCapture::~WasapiLoopbackCapture()
{
    stopAndJoin();
    if (wakeAndStopEvent_ != nullptr)
    {
        CloseHandle (static_cast<HANDLE> (wakeAndStopEvent_));
        wakeAndStopEvent_ = nullptr;
    }
}

void WasapiLoopbackCapture::setTargetProcess (const juce::String& exeName)
{
    if (isRunning())
        return;

    captureTarget = exeName.trim();
    captureMode   = captureTarget.isEmpty() ? CaptureMode::systemLoopback
                                            : CaptureMode::processLoopback;
}

void WasapiLoopbackCapture::setDefaultInputMode()
{
    if (isRunning())
        return;

    captureTarget.clear();
    captureMode = CaptureMode::defaultInput;
}

void WasapiLoopbackCapture::setCaptureMode (CaptureMode mode, const juce::String& target)
{
    if (isRunning())
        return;

    captureMode   = mode;
    captureTarget = target.trim();
}

juce::String WasapiLoopbackCapture::getLastError() const
{
    const juce::SpinLock::ScopedLockType sl (errorLock_);
    return lastError_;
}

void WasapiLoopbackCapture::setLastErrorText (const juce::String& message)
{
    const juce::SpinLock::ScopedLockType sl (errorLock_);
    lastError_ = message;
}

void WasapiLoopbackCapture::emitAudio (std::uint64_t gen,
                                       const float*  left,
                                       const float*  right,
                                       int           numSamples,
                                       double        sampleRate,
                                       int           sourceChannels)
{
    if (isGenerationAborted (gen))
        return;

    const juce::SpinLock::ScopedTryLockType trylock (callbackLock_);
    if (! trylock.isLocked() || callbackGen_ != gen)
        return;

    if (cbOnAudioWithCh_)
        cbOnAudioWithCh_ (left, right, numSamples, sampleRate, sourceChannels);
    else if (cbOnAudio_)
        cbOnAudio_ (left, right, numSamples, sampleRate);
}

void WasapiLoopbackCapture::notifyErrorOnce (std::uint64_t gen, ErrorCode code, const juce::String& message)
{
    if (isGenerationAborted (gen))
        return;

    setLastErrorText (message);

    ErrorCallback errCb;
    {
        const juce::SpinLock::ScopedLockType sl (callbackLock_);
        if (callbackGen_ == gen)
            errCb = cbOnError_;
    }

    if (errCb)
        errCb (code, message);
}

void WasapiLoopbackCapture::failGeneration (std::uint64_t gen, ErrorCode code, const juce::String& message)
{
    if (isGenerationAborted (gen))
        return;

    setLastErrorText (message);
    failed.store (true, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock (stateMutex_);
        if (desiredGen_ != gen)
            return;
        wantRun_ = false;
        running.store (false, std::memory_order_release);
    }

    ErrorCallback errCb;
    {
        const juce::SpinLock::ScopedLockType sl (callbackLock_);
        if (callbackGen_ == gen)
            errCb = cbOnError_;
    }

    if (errCb)
        errCb (code, message);
}

bool WasapiLoopbackCapture::start()
{
    if (running.load (std::memory_order_acquire))
        return true;

    if (captureMode == CaptureMode::processLoopback && ! appaudio::isProcessLoopbackSupported())
    {
        setLastErrorText ("Application audio capture requires Windows 10 version 2004 or later.");
        failed.store (true, std::memory_order_release);
        return false;
    }

    if (wakeAndStopEvent_ == nullptr)
    {
        setLastErrorText ("CreateEventW(wakeAndStopEvent) failed.");
        failed.store (true, std::memory_order_release);
        return false;
    }

    setLastErrorText ({});
    failed.store (false, std::memory_order_release);

    std::lock_guard<std::mutex> lock (stateMutex_);
    const std::uint64_t newGen = ++desiredGen_;
    atomicDesiredGen_.store (newGen, std::memory_order_release);
    wantRun_          = true;
    desiredMode_      = captureMode;
    desiredTarget_    = captureTarget;
    running.store (true, std::memory_order_release);

    {
        const juce::SpinLock::ScopedLockType cbLock (callbackLock_);
        callbackGen_     = newGen;
        cbOnAudio_       = onAudio;
        cbOnAudioWithCh_ = onAudioWithChannels;
        cbOnError_       = onError;
    }

    SetEvent (static_cast<HANDLE> (wakeAndStopEvent_));

    if (! workerStarted_)
    {
        quitWorker_    = false;
        workerThread_  = std::thread ([this] { runWorkerLoop(); });
        workerStarted_ = true;
    }

    return true;
}

void WasapiLoopbackCapture::stop()
{
    std::lock_guard<std::mutex> lock (stateMutex_);
    const std::uint64_t newGen = ++desiredGen_;
    atomicDesiredGen_.store (newGen, std::memory_order_release);
    wantRun_ = false;
    running.store (false, std::memory_order_release);

    {
        const juce::SpinLock::ScopedLockType cbLock (callbackLock_);
        callbackGen_     = newGen;
        cbOnAudio_       = {};
        cbOnAudioWithCh_ = {};
        cbOnError_       = {};
    }

    if (wakeAndStopEvent_ != nullptr)
        SetEvent (static_cast<HANDLE> (wakeAndStopEvent_));
}

void WasapiLoopbackCapture::stopAndJoin()
{
    std::thread threadToJoin;
    {
        std::lock_guard<std::mutex> lock (stateMutex_);
        const std::uint64_t newGen = ++desiredGen_;
        atomicDesiredGen_.store (newGen, std::memory_order_release);
        wantRun_    = false;
        quitWorker_ = true;
        running.store (false, std::memory_order_release);

        {
            const juce::SpinLock::ScopedLockType cbLock (callbackLock_);
            callbackGen_     = newGen;
            cbOnAudio_       = {};
            cbOnAudioWithCh_ = {};
            cbOnError_       = {};
        }

        if (wakeAndStopEvent_ != nullptr)
            SetEvent (static_cast<HANDLE> (wakeAndStopEvent_));

        if (workerStarted_)
        {
            threadToJoin   = std::move (workerThread_);
            workerStarted_ = false;
        }
    }

    if (threadToJoin.joinable())
        threadToJoin.join();
}

void WasapiLoopbackCapture::runWorkerLoop()
{
    DWORD  mmcssTaskIdx = 0;
    HANDLE mmcss        = AvSetMmThreadCharacteristicsW (L"Pro Audio", &mmcssTaskIdx);
    auto*  stopEvt      = static_cast<HANDLE> (wakeAndStopEvent_);

    {
        ComApartment com;
        ComPtr<IMMDeviceEnumerator>      enumerator;
        ComPtr<EndpointTopologyNotifier> notifier;

        if (com.ok)
        {
            if (SUCCEEDED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                             IID_PPV_ARGS (enumerator.GetAddressOf())))
                && enumerator != nullptr)
            {
                notifier = Microsoft::WRL::Make<EndpointTopologyNotifier>();
                if (notifier != nullptr)
                    enumerator->RegisterEndpointNotificationCallback (notifier.Get());
            }
        }

        for (;;)
        {
            std::uint64_t myGen     = 0;
            bool          myWantRun = false;
            CaptureMode   myMode    = CaptureMode::systemLoopback;
            juce::String  myTarget;

            {
                std::lock_guard<std::mutex> lock (stateMutex_);
                if (quitWorker_)
                    break;

                myGen       = desiredGen_;
                myWantRun   = wantRun_;
                myMode      = desiredMode_;
                myTarget    = desiredTarget_;
                ResetEvent (stopEvt);
            }

            if (! myWantRun)
            {
                WaitForSingleObject (stopEvt, INFINITE);
                continue;
            }

            if (! com.ok)
            {
                failGeneration (myGen, ErrorCode::openFailed, "CoInitializeEx failed");
                continue;
            }
            if (enumerator == nullptr)
            {
                failGeneration (myGen, ErrorCode::openFailed, "CoCreateInstance(MMDeviceEnumerator) failed");
                continue;
            }

            if (myMode == CaptureMode::defaultInput)
                runEndpointOrInputCapture (myGen, /*isInputCapture=*/true, myTarget, enumerator.Get(), notifier.Get());
            else if (myMode == CaptureMode::systemLoopback)
                runEndpointOrInputCapture (myGen, /*isInputCapture=*/false, myTarget, enumerator.Get(), notifier.Get());
            else
                runProcessCapture (myGen, myTarget, enumerator.Get());
        }

        if (enumerator != nullptr && notifier != nullptr)
            enumerator->UnregisterEndpointNotificationCallback (notifier.Get());
    }

    if (mmcss != nullptr)
        AvRevertMmThreadCharacteristics (mmcss);
}

// ----------------------------------------------------------
// A / C) 播放端点回环（isInputCapture=false）与 麦克风采集（isInputCapture=true）
//   endpointId 空 = 跟随系统默认端点；非空 = 只采这一个，不在就等它回来
// ----------------------------------------------------------
void WasapiLoopbackCapture::runEndpointOrInputCapture (std::uint64_t gen,
                                                       bool          isInputCapture,
                                                       const juce::String& endpointId,
                                                       void*         rawEnumerator,
                                                       void*         rawNotifier)
{
    auto* enumerator = static_cast<IMMDeviceEnumerator*> (rawEnumerator);
    auto* notifier   = static_cast<EndpointTopologyNotifier*> (rawNotifier);
    auto* stopEvt    = static_cast<HANDLE> (wakeAndStopEvent_);

    const auto shouldAbort = [this, gen]() noexcept -> bool { return isGenerationAborted (gen); };

    CaptureSink sink (
        [this, gen] (const float* L, const float* R, int n, double sr, int srcCh)
        {
            emitAudio (gen, L, R, n, sr, srcCh);
        },
        /*silenceGraceMs=*/ isInputCapture ? 100.0 : 20.0);

    const std::wstring wantedId (endpointId.toWideCharPointer());

    double fallbackSampleRate = 48000.0;
    int    fallbackChannels   = isInputCapture ? 1 : 2;
    bool   hasStartedOrWaited = false;
    bool   reportedOpenError  = false;
    std::chrono::steady_clock::time_point reconnectFailureSince {};

    while (! shouldAbort())
    {
        EndpointStream stream;
        ErrorCode      errCode = ErrorCode::none;
        const juce::String err = stream.open (enumerator, isInputCapture, wantedId, shouldAbort, errCode);

        if (shouldAbort())
            return;

        // 指定的设备不在（没插 / 被禁用）不算失败：同定向程序，静音等它出现
        const bool targetMissing = ! wantedId.empty() && errCode == ErrorCode::noEndpoint;
        waitingForTargetGen_.store (targetMissing ? gen : 0, std::memory_order_release);
        if (targetMissing)
        {
            hasStartedOrWaited = true;
            reconnectFailureSince = {};
            if (! waitInterruptibleMs (stopEvt, shouldAbort, 1000, &sink, fallbackSampleRate, fallbackChannels))
                return;
            continue;
        }

        if (err.isEmpty() && stream.activeFormat != nullptr)
        {
            if (stream.activeFormat->nSamplesPerSec >= 8000)
                fallbackSampleRate = (double) stream.activeFormat->nSamplesPerSec;
            fallbackChannels = (stream.activeFormat->nChannels >= 2 ? 2 : 1);

            hasStartedOrWaited = true;
            reportedOpenError = false;
            reconnectFailureSince = {};

            EndpointChangeWatch endpointWatch (enumerator,
                                               isInputCapture ? eCapture : eRender,
                                               wantedId,
                                               stream.endpointId,
                                               notifier);
            pumpCapture (stream.capture.Get(),
                         stream.activeFormat,
                         stopEvt,
                         stream.dataEvent,
                         nullptr,
                         &endpointWatch,
                         shouldAbort,
                         sink);

            if (shouldAbort())
                return;

            // 设备刚失效或默认端点切换：给 CoreAudio 50ms 完成迁移再重连，期间可被 stopEvent 0ms 打断
            if (! waitInterruptibleMs (stopEvt, shouldAbort, 50, &sink, fallbackSampleRate, fallbackChannels))
                return;
            continue;
        }

        // 初次开流失败立即提示。指定设备重连时给驱动 2 秒完成初始化，
        // 持续失败只提醒一次，成功后再允许提示。默认设备仍静默重连。
        if (! reportedOpenError && (! hasStartedOrWaited || ! wantedId.empty()))
        {
            const auto now = std::chrono::steady_clock::now();
            if (reconnectFailureSince == std::chrono::steady_clock::time_point {})
                reconnectFailureSince = now;
            if (! hasStartedOrWaited || now - reconnectFailureSince >= std::chrono::seconds (2))
            {
                reportedOpenError = true;
                notifyErrorOnce (gen, errCode == ErrorCode::none ? ErrorCode::openFailed : errCode, err);
            }
        }

        if (! waitInterruptibleMs (stopEvt, shouldAbort, hasStartedOrWaited ? 250 : 350,
                                   &sink, fallbackSampleRate, fallbackChannels))
            return;
    }
}

// ----------------------------------------------------------
// B) 定向程序：进程级回环
// ----------------------------------------------------------
void WasapiLoopbackCapture::runProcessCapture (std::uint64_t       gen,
                                               const juce::String& targetExe,
                                               void*               rawEnumerator)
{
    if (! appaudio::isProcessLoopbackSupported())
    {
        failGeneration (gen, ErrorCode::unsupportedOs,
                        "Application audio capture requires Windows 10 version 2004 or later.");
        return;
    }

    auto* enumerator = static_cast<IMMDeviceEnumerator*> (rawEnumerator);
    auto* stopEvt    = static_cast<HANDLE> (wakeAndStopEvent_);
    const auto shouldAbort = [this, gen]() noexcept -> bool { return isGenerationAborted (gen); };

    double sampleRate = queryDefaultRenderSampleRate (enumerator, 48000.0);
    bool   everConnectedOrWaited = false;

    CaptureSink sink (
        [this, gen] (const float* L, const float* R, int n, double sr, int srcCh)
        {
            emitAudio (gen, L, R, n, sr, srcCh);
        },
        /*silenceGraceMs=*/ 20.0);

    while (! shouldAbort())
    {
        const DWORD pid = (DWORD) appaudio::resolveTargetProcessId (targetExe);
        if (shouldAbort())
            return;

        if (pid != 0)
        {
            sampleRate = queryDefaultRenderSampleRate (enumerator, sampleRate);

            ProcessStream stream;
            const juce::String error = stream.open (pid, (DWORD) sampleRate, stopEvt, shouldAbort);
            if (shouldAbort())
                return;

            if (error.isEmpty())
            {
                everConnectedOrWaited = true;
                waitingForTargetGen_.store (0, std::memory_order_release);

                TargetWatch watch (pid, targetExe);
                pumpCapture (stream.capture.Get(),
                             &stream.format.Format,
                             stopEvt,
                             stream.dataEvent,
                             &watch,
                             nullptr,
                             shouldAbort,
                             sink);
                if (shouldAbort())
                    return;
            }
            else if (! everConnectedOrWaited)
            {
                // Retry this application only, even when the initial connection fails.
                if (! shouldAbort() && appaudio::isProcessRunning ((std::uint32_t) pid, targetExe))
                    notifyErrorOnce (gen, ErrorCode::openFailed, error);
            }
        }

        // 目标没在运行（或刚退出）：进入等待期并持续补静音，每 1 秒重试解析，stopEvent 0 ms 打断
        waitingForTargetGen_.store (gen, std::memory_order_release);
        everConnectedOrWaited = true;
        if (! waitInterruptibleMs (stopEvt, shouldAbort, 1000, &sink, sampleRate, 2))
            return;
    }
}

} // namespace y2k

#else // !JUCE_WINDOWS

namespace y2k
{
    WasapiLoopbackCapture::WasapiLoopbackCapture() = default;
    WasapiLoopbackCapture::~WasapiLoopbackCapture() = default;

    void WasapiLoopbackCapture::setTargetProcess (const juce::String& exeName)
    {
        captureTarget = exeName.trim();
        captureMode   = captureTarget.isEmpty() ? CaptureMode::systemLoopback : CaptureMode::processLoopback;
    }

    void WasapiLoopbackCapture::setDefaultInputMode()
    {
        captureTarget.clear();
        captureMode = CaptureMode::defaultInput;
    }

    void WasapiLoopbackCapture::setCaptureMode (CaptureMode mode, const juce::String& target)
    {
        captureMode   = mode;
        captureTarget = target.trim();
    }

    juce::Array<WasapiLoopbackCapture::EndpointInfo> WasapiLoopbackCapture::listEndpoints (bool) { return {}; }

    bool WasapiLoopbackCapture::start()
    {
        const juce::SpinLock::ScopedLockType sl (errorLock_);
        lastError_ = "WASAPI capture is only supported on Windows.";
        return false;
    }

    void WasapiLoopbackCapture::stop() {}
    void WasapiLoopbackCapture::stopAndJoin() {}

    juce::String WasapiLoopbackCapture::getLastError() const
    {
        const juce::SpinLock::ScopedLockType sl (errorLock_);
        return lastError_;
    }

    void WasapiLoopbackCapture::runWorkerLoop() {}
}

#endif
