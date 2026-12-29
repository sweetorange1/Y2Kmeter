// ==========================================================
// WasapiLoopbackCapture.h
//   直接使用 Windows Core Audio（WASAPI）在单一常驻后台 Pro-Audio 线程内完成音频采集，
//   彻底绕开 JUCE AudioDeviceManager 在 UI 线程上的 1400+ 次格式探测与阻塞式开关流。
//
//   三种采集模式（CaptureMode）：
//     1) systemLoopback（默认）：采集播放端点的系统混音输出 —— 跟随默认播放端点（"loopback:default"），
//                                或只采指定的那一个（"loopback:device:<端点 ID>"）。
//     2) processLoopback       ：定向采集单一程序及其子进程树输出（"app:<exe>"，Win10 2004+）。
//                                目标程序未运行时自动保持静音等待，启动后自动接上。
//     3) defaultInput          ：采集录音/麦克风端点 —— 跟随系统默认（"input:default"），
//                                或只采指定的那一个（"input:device:<端点 ID>"），
//                                自动保留物理单声道/立体声通道数（避免单声道 LUFS +3.01 dB 偏差），
//                                并支持 USB 麦克风热插拔与系统默认输入切换自动跟随。
//     指定的端点不在（没插 / 被禁用）时输出静音并等它回来，绝不改采别的设备。
//
//   零 UI 卡顿保证：
//     · start() 只向常驻后台采集线程投递最新代次配置并置位唤醒事件（UI 耗时 < 0.1 ms），
//       重型 COM / IMMDeviceEnumerator / IAudioClient::Initialize / ActivateAudioInterfaceAsync
//       全部在后台线程异步完成；若初始化失败通过 onError 异步回调上报。
//     · stop() 在 SpinLock 下瞬时切断当前代次的 onAudio / onError 回调（返回后绝无任何回调
//       触碰已销毁或已切换的下游状态），并置位 Win32 手动复位事件 wakeAndStopEvent_，
//       0 ms 打断后台线程的所有等待（零 Sleep 轮询、零 UI 线程阻塞 join）。
// ==========================================================

#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

namespace y2k
{

class WasapiLoopbackCapture
{
public:
    enum class CaptureMode : int
    {
        systemLoopback  = 0,  // 播放端点混音回环（默认端点或指定端点）
        processLoopback = 1,  // 定向程序进程级回环（Windows 10 2004+）
        defaultInput    = 2   // 录音/麦克风输入端点（默认端点或指定端点）
    };

    enum class ErrorCode : int
    {
        none          = 0,
        noEndpoint    = 1,    // 当前无可用播放/录音端点
        openFailed    = 2,    // 端点激活或流初始化失败（如麦克风隐私权限关闭、独占占用等）
        unsupportedOs = 3     // 当前平台或系统版本不支持该采集模式
    };

    // 一个可选的音频端点（音源面板的设备列表用）
    struct EndpointInfo
    {
        juce::String id;                 // 端点 ID（跨重启稳定，可持久化）
        juce::String name;               // 系统里显示的设备名
        bool         isDefault = false;  // 当前的系统默认端点
    };

    // 枚举可用的录音（isInput = true）/ 播放端点，按名字排序，同名按 ID 排序。消息线程调用；非 Windows 返回空表。
    static juce::Array<EndpointInfo> listEndpoints (bool isInput);

    WasapiLoopbackCapture();
    ~WasapiLoopbackCapture();

    // 音频数据回调：在后台采集线程里调用。
    //   left  / right : 两路平面 float32 PCM（长度均为 numSamples；单声道端点 L == R）
    //   numSamples    : 本次数据的采样数（帧数）
    //   sampleRate    : 当前流格式的采样率
    using AudioCallback = std::function<void (const float* left,
                                              const float* right,
                                              int          numSamples,
                                              double       sampleRate)>;
    AudioCallback onAudio;

    // 扩展音频数据回调（附带物理源通道数：单声道麦克风 = 1，立体声/多声道 = 2）。
    //   若设置了本回调，则优先调用本回调（不再重复调用 onAudio）。
    using AudioWithChannelsCallback = std::function<void (const float* left,
                                                          const float* right,
                                                          int          numSamples,
                                                          double       sampleRate,
                                                          int          sourceChannels)>;
    AudioWithChannelsCallback onAudioWithChannels;

    // 异步错误回调：首次建流失败或指定设备重连持续失败时调用。设备离线仅静音等待。
    //   stop() 或下一次 start() 调用后，旧代次的 onError 保证绝不再被触发。
    using ErrorCallback = std::function<void (ErrorCode code, const juce::String& message)>;
    ErrorCallback onError;

    // 设定采集目标程序（exe 文件名，如 "chrome.exe"；空串 = 整机输出 systemLoopback）。
    //   只能在未运行时调用（先 stop() 再改目标再 start()）。
    void setTargetProcess (const juce::String& exeName);

    // 设定为默认麦克风输入采集模式（清空采集目标）。
    void setDefaultInputMode();

    // 统一设定采集模式与采集目标（仅未运行时生效）。target 的含义随模式而定：
    //   processLoopback               —— 目标程序的 exe 文件名；
    //   systemLoopback / defaultInput —— 端点 ID（见 listEndpoints）；空串 = 跟随系统默认端点。
    void setCaptureMode (CaptureMode mode, const juce::String& target = {});
    const juce::String& getCaptureTarget() const noexcept { return captureTarget; }
    CaptureMode getCaptureMode() const noexcept { return captureMode; }

    // 非阻塞开启采集（UI 线程 < 0.1 ms 返回）。
    //   仅当平台不支持、或系统版本不支持进程级回环时立即同步返回 false；
    //   其余 COM / WASAPI 端点打开错误均在后台线程异步通过 onError 上报。
    bool start();

    // 非阻塞停止采集（UI 线程 < 0.05 ms 返回）：
    //   立即切断回调并置位 Win32 事件唤醒后台线程异步收尾当前流。多次调用安全。
    void stop();

    // 停止采集并同步等待后台常驻线程彻底退出（供应用退出 / 析构收尾使用）。
    void stopAndJoin();

    bool isRunning() const noexcept { return running.load (std::memory_order_acquire); }
    // 指定的目标（程序 / 端点）此刻不在，正输出静音等它出现
    bool isWaitingForTarget() const noexcept
    {
        const auto gen = waitingForTargetGen_.load (std::memory_order_acquire);
        return gen != 0 && gen == atomicDesiredGen_.load (std::memory_order_acquire);
    }

    // 最近一次启动失败时的可读错误描述（线程安全）
    juce::String getLastError() const;

private:
    void runWorkerLoop();

   #if JUCE_WINDOWS
    bool isGenerationAborted (std::uint64_t gen) const noexcept
    {
        return atomicDesiredGen_.load (std::memory_order_acquire) != gen;
    }

    void emitAudio (std::uint64_t gen,
                    const float*  left,
                    const float*  right,
                    int           numSamples,
                    double        sampleRate,
                    int           sourceChannels);

    void setLastErrorText (const juce::String& message);
    void notifyErrorOnce  (std::uint64_t gen, ErrorCode code, const juce::String& message);
    void failGeneration   (std::uint64_t gen, ErrorCode code, const juce::String& message);

    void runEndpointOrInputCapture (std::uint64_t gen,
                                    bool          isInputCapture,
                                    const juce::String& endpointId,
                                    void*         rawEnumerator,
                                    void*         rawNotifier);
    void runProcessCapture         (std::uint64_t       gen,
                                    const juce::String& targetExe,
                                    void*               rawEnumerator);
   #endif

    std::atomic<bool>          running { false };
    std::atomic<bool>          failed  { false };
    std::atomic<std::uint64_t> atomicDesiredGen_ { 0 };
    std::atomic<std::uint64_t> waitingForTargetGen_ { 0 };

    CaptureMode                captureMode   = CaptureMode::systemLoopback;
    juce::String               captureTarget;   // 含义见 setCaptureMode；空 = 跟随系统默认端点

    mutable juce::SpinLock     errorLock_;
    juce::String               lastError_;

    mutable juce::SpinLock     callbackLock_;
    std::uint64_t              callbackGen_ = 0;
    AudioCallback              cbOnAudio_;
    AudioWithChannelsCallback  cbOnAudioWithCh_;
    ErrorCallback              cbOnError_;

    std::mutex                 stateMutex_;
    std::uint64_t              desiredGen_       = 0;
    bool                       wantRun_          = false;
    bool                       quitWorker_       = false;
    bool                       workerStarted_    = false;
    CaptureMode                desiredMode_      = CaptureMode::systemLoopback;
    juce::String               desiredTarget_;
    void*                      wakeAndStopEvent_ = nullptr; // Win32 HANDLE (manual-reset event)
    std::thread                workerThread_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WasapiLoopbackCapture)
};

} // namespace y2k
