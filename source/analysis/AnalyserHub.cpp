#include "source/analysis/AnalyserHub.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "source/perf/PerformanceCounterSystem.h"
#include "source/perf/FramePerfLog.h"
#include "source/diag/Y2KDiagLog.h"
#include "source/steam/Y2KAchievements.h"

// ==========================================================
// Phase F —— FrameDispatcher 内部实现类
//
//   UI 线程上的 juce::Timer；每 33ms：
//     1) 读取当前 refCounts → 决定哪些字段要填；
//     2) 从 loudness / phase / dynamics / osc / spec 拉快照，组装一个
//        新的 FrameSnapshot（immutable）；
//     3) 原子 swap 到 AnalyserHub::latestFrame；
//     4) 依次调用所有注册的 FrameListener::onFrame()。
//
//   把 juce::Timer 定义放在 .cpp 里实现 pimpl，避免 AnalyserHub.h 依赖
//   juce_events / juce_gui_basics。
// ==========================================================
class AnalyserHub::FrameDispatcher : public juce::Timer
{
public:
    explicit FrameDispatcher (AnalyserHub& ownerRef) : owner (ownerRef) {}

    ~FrameDispatcher() override { stopTimer(); }

    // 内部 Timer 回退路径（无 vblank 时）
    void timerCallback() override
    {
        dispatch (juce::Time::getMillisecondCounterHiRes() * 0.001);
    }

    // v2.9：一帧完整分发（Timer 或外部 vblank 时钟共用）
    void dispatch (double nowSec)
    {
        Y2K_PERF_FRAME_SCOPE ("dispatch");

        // 防重入：fanout 用成员 scratch vector，嵌套 dispatch 会破坏正在迭代的列表
        if (dispatching)
            return;
        const juce::ScopedValueSetter<bool> dispatchingScope (dispatching, true);

        // 诊断：帧分发是"UI 数据是否还在流动"的唯一判据。
        //   分发停了 = 所有模块会停更（看起来像"全部卡死"），与 GL 卡死要区分开。
        y2k::diag::heartbeat (y2k::diag::Channel::Dispatch);
        y2k::diag::addDispatchTick();
        Y2K_DIAG_PHASE ("Hub::dispatch");
        const double diagDispatchStartMs = juce::Time::getMillisecondCounterHiRes();

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().markCurrentThreadRole(y2k::perf::ThreadRole::ui, "UI-FrameDispatcher");
        y2k::perf::ScopedPerfTimer frameTimer(y2k::perf::FunctionId::uiFrameDispatcher,
                                              y2k::perf::Partition::uiRendering,
                                              y2k::perf::ThreadRole::ui);
#endif

        // 0) 帧间隔：时钟源切换（Timer ↔ vblank）或长时间停顿时视为不连续，
        //    回落到名义周期，避免模块拿到异常 dt 做一次巨大的衰减/滚动。
        const int    hzNow     = juce::jmax (1, owner.currentFrameDispatcherHz.load (std::memory_order_relaxed));
        const double nominalDt = 1.0 / (double) hzNow;
        double dt = (lastDispatchSec > 0.0) ? (nowSec - lastDispatchSec) : nominalDt;
        if (! (dt > 0.0) || dt > 0.25)
            dt = nominalDt;
        lastDispatchSec = nowSec;

        // 1) 组装活跃 mask
        juce::uint32 mask = 0;
        for (int i = 0; i < static_cast<int> (Kind::NumKinds); ++i)
            if (owner.refCounts[static_cast<size_t> (i)].load (std::memory_order_relaxed) > 0)
                mask |= static_cast<juce::uint32> (1u << i);

        // v3.0.6：mask == 0（**没有任何模块** retain 任何分析路）时仍然分发空帧。
        //   · 旧实现在这里直接 return，等于"工程里没有模块 → 帧时钟停摆"。
        //   · 但 FrameListener 并不都是分析数据消费者：ToyClock（Toybox 的 actor
        //     时钟）只用 timeSec / dtSec，必须在空白工程里也跑 —— 否则空白画布上
        //     喷出来的 emoji 全部定格不动、按住持续喷也不再生效（现场 bug）。
        //   · 空帧依旧写入 activeMask=0 / tickCount / timeSec / dtSec，所有消费方
        //     都先 has(Kind) 判定，不会误用池里残留的旧字段。
        //   · 代价：空白工程每帧多做一次快照池取用 + 一次 listener fanout（µs 级）。

        // v2.9：快照池复用。FrameSnapshot ≈ 37KB，120Hz 下每 tick make_shared
        //   等于每秒 4.5MB 的 malloc + 清零；池里找一个"只被池持有"的旧快照复用。
        //   未激活 Kind 的字段可能残留旧值，但消费方一律先 has(kind) 判定，不受影响。
        auto frame = acquireSnapshot();
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordMemoryAlloc(sizeof(FrameSnapshot));
#endif
        frame->activeMask = mask;
        frame->tickCount  = ++dispatchTickCounter; // UI 侧模块自行分频
        frame->timeSec    = nowSec;
        frame->dtSec      = (float) juce::jlimit (0.001, 0.1, dt);

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::ScopedPerfTimer assembleTimer(y2k::perf::FunctionId::uiFrameAssemble,
                                                 y2k::perf::Partition::uiRendering,
                                                 y2k::perf::ThreadRole::ui);
#endif

        // 2) 按需填充各路数据
        if (frame->has (Kind::Oscilloscope))
        {
#if Y2K_ENABLE_PERF_COUNTERS
            const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
            const juce::SpinLock::ScopedLockType sl (owner.oscLock);
#if Y2K_ENABLE_PERF_COUNTERS
            const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
            y2k::perf::PerformanceCounterSystem::instance().recordDuration(
                y2k::perf::FunctionId::lockOsc,
                y2k::perf::Partition::dataCommunication,
                y2k::perf::ThreadRole::ui,
                0,
                lockNs - waitStart);
#endif
            // Phase F 优化：直接对 frame->oscL/oscR 的 std::array 做分段 memcpy，
            //   省掉"getOscilloscopeSnapshot → juce::Array → std::array"这一层中转。
            const int bufSize    = oscilloscopeBufferSize;
            const int firstChunk = bufSize - owner.oscWritePos;
            std::memcpy (frame->oscL.data(),              owner.oscBufL.data() + owner.oscWritePos,
                         static_cast<size_t> (firstChunk) * sizeof (float));
            std::memcpy (frame->oscR.data(),              owner.oscBufR.data() + owner.oscWritePos,
                         static_cast<size_t> (firstChunk) * sizeof (float));
            if (owner.oscWritePos > 0)
            {
                std::memcpy (frame->oscL.data() + firstChunk, owner.oscBufL.data(),
                             static_cast<size_t> (owner.oscWritePos) * sizeof (float));
                std::memcpy (frame->oscR.data() + firstChunk, owner.oscBufR.data(),
                             static_cast<size_t> (owner.oscWritePos) * sizeof (float));
            }

            // 累计写入数（读锁内取，保证与上面拷出的样本来自同一写入进度）
            frame->oscTotalSamples = owner.oscTotalSamples.load (std::memory_order_relaxed);
        }

        if (frame->has (Kind::Spectrum))
        {
            // 锁只包住定长 memcpy 与当帧 FFT 尺寸读取 —— chroma 折叠放在锁外，零锁竞争。
            int fftSize = 0;
            {
#if Y2K_ENABLE_PERF_COUNTERS
                const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
                const juce::SpinLock::ScopedLockType sl (owner.specLock);
#if Y2K_ENABLE_PERF_COUNTERS
                const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
                y2k::perf::PerformanceCounterSystem::instance().recordDuration(
                    y2k::perf::FunctionId::lockSpec,
                    y2k::perf::Partition::dataCommunication,
                    y2k::perf::ThreadRole::ui,
                    0,
                    lockNs - waitStart);
#endif
                fftSize = owner.publishedFftSize;
                const size_t availBins = (size_t) juce::jlimit (0, kMaxMainFftBins, owner.publishedBins);
                const size_t n = juce::jmin ((size_t) frame->spectrumMag.size(), availBins);
                if (n > 0)
                    std::memcpy (frame->spectrumMag.data(), owner.magData.data(),
                                 sizeof (float) * n);
                if (n < frame->spectrumMag.size())
                    std::fill (frame->spectrumMag.begin() + (std::ptrdiff_t) n,
                               frame->spectrumMag.end(), 0.0f);

                std::memcpy (frame->spectrumData.data(), owner.specData.data(),
                             sizeof (float) * frame->spectrumData.size());
            }

            const double srNow   = owner.cachedSampleRate.load (std::memory_order_relaxed);
            const double binHz   = (fftSize > 0 && srNow > 0.0)
                                     ? srNow / (double) fftSize : 0.0;

            frame->pitch = owner.pitchTracker.pushSpectrum (frame->spectrumMag.data(),
                                                            (int) frame->spectrumMag.size(),
                                                            binHz,
                                                            frame->dtSec);
        }

        if (frame->has (Kind::Loudness))
            frame->loudness = owner.loudnessMeter.getSnapshot();

        if (frame->has (Kind::Phase))
            frame->phase    = owner.phaseCorrelator.getSnapshot();

        if (frame->has (Kind::Dynamics))
            frame->dynamics = owner.dynamicsMeter.getSnapshot();

        if (frame->has (Kind::MusicAnalysis))
            frame->musicAnalysis = owner.musicEngine.getResult();

        // 3) 原子发布到 latestFrame
        {
#if Y2K_ENABLE_PERF_COUNTERS
            const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
            const juce::SpinLock::ScopedLockType sl (owner.latestFrameLock);
#if Y2K_ENABLE_PERF_COUNTERS
            const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
            y2k::perf::PerformanceCounterSystem::instance().recordDuration(
                y2k::perf::FunctionId::lockLatestFrame,
                y2k::perf::Partition::dataCommunication,
                y2k::perf::ThreadRole::ui,
                0,
                lockNs - waitStart);
#endif
            owner.latestFrame = frame;
        }

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordEvent(
            y2k::perf::FunctionId::dataPublishLatestFrame,
            y2k::perf::Partition::dataCommunication,
            y2k::perf::ThreadRole::ui,
            1);
#endif

        // 4) 通知所有监听器（UI 线程）
        //    拷贝一份 vector 避免在回调里触发 add/remove 导致迭代失效。
        //    v2.9：两个 vector 改为成员复用（clear 不释放容量），fanout 零分配。
        auto& localCopy       = listenerScratch;
        auto& activeListeners = activeScratch;
        localCopy.clear();
        activeListeners.clear();
        {
#if Y2K_ENABLE_PERF_COUNTERS
            const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
            const juce::ScopedLock sl (owner.frameListenersLock);
#if Y2K_ENABLE_PERF_COUNTERS
            const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
            y2k::perf::PerformanceCounterSystem::instance().recordDuration(
                y2k::perf::FunctionId::lockFrameListeners,
                y2k::perf::Partition::dataCommunication,
                y2k::perf::ThreadRole::ui,
                0,
                lockNs - waitStart);
#endif
            localCopy.assign (owner.frameListeners.begin(), owner.frameListeners.end());
        }

        // 空 listener 列表直接返回，避免后续 reserve/活跳 component 检查等无谓开销。
        if (localCopy.empty())
            return;

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordDuration(
            y2k::perf::FunctionId::dataListenerListCopy,
            y2k::perf::Partition::dataCommunication,
            y2k::perf::ThreadRole::ui,
            0,
            0);
#endif

        // 用 reserved 水位避免反复扩容；push后不会 shrink 回去。
        activeListeners.reserve (static_cast<size_t> (juce::jmax (owner.frameListenersReserved,
                                                                   static_cast<int> (localCopy.size()))));
        for (auto* lst : localCopy)
        {
            if (lst == nullptr)
                continue;

            bool active = true;
            if (auto* comp = dynamic_cast<juce::Component*>(lst))
            {
                if (! comp->isShowing() || comp->getWidth() <= 0 || comp->getHeight() <= 0)
                {
                    active = false;
                }
                else if (auto* p = comp->getParentComponent())
                {
                    if (comp->getBounds().getIntersection(p->getLocalBounds()).isEmpty())
                        active = false;
                }
            }

            if (active)
                activeListeners.push_back(lst);
        }

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordFrameListenerCount(static_cast<int> (activeListeners.size()));
        y2k::perf::PerformanceCounterSystem::instance().recordEvent(
            y2k::perf::FunctionId::uiFrameListenerFanout,
            y2k::perf::Partition::uiRendering,
            y2k::perf::ThreadRole::ui,
            static_cast<juce::int64> (activeListeners.size()));
#endif
        // 成就：响度达标 —— 在这里统一判定一次，**与"哪个模块正在看响度"解耦**。
        //   原先挂在 LoudnessModule::onFrame 上，只有「响度」模块在屏上时才走到；
        //   而 lufsRealtime / vuMeter 等模块同样消费 Loudness 数据，
        //   玩家用那些模块看读数时成就永远不触发（真实踩过的坑，2026-11-09）。
        //   ⚠️ 各模块的 onFrame 里**不得**再调用，否则会按模块数量重复累计。
        if (frame->has (Kind::Loudness))
            y2k::ach::reportShortTermLufs (frame->loudness.lufsS, frame->dtSec);

        for (auto* lst : activeListeners)
        {
#if Y2K_ENABLE_PERF_COUNTERS
            y2k::perf::ScopedPerfTimer onFrameTimer(y2k::perf::FunctionId::uiOnFrameDispatch,
                                                    y2k::perf::Partition::uiRendering,
                                                    y2k::perf::ThreadRole::ui);
#endif
            lst->onFrame (*frame);
        }

#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordMemoryFree(sizeof(FrameSnapshot));
#endif

        // 诊断：整个分发（含所有模块 onFrame）耗时过长会直接表现为界面卡顿。
        //   25ms 阈值 ≈ 一帧 40fps 的预算，超过说明某个模块在 UI 线程上失控。
        if (y2k::diag::isEnabled())
        {
            const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - diagDispatchStartMs;
            if (elapsedMs > 25.0)
                Y2K_DIAG ("SLOW", "Hub::dispatch " + juce::String (elapsedMs, 1)
                                      + "ms listeners=" + juce::String ((int) activeListeners.size()));
        }
    }

private:
    // 快照池：只在 UI 线程访问。use_count()==1 表示只有池本身持有
    //   （latestFrame 持有的那份 use_count>=2，绝不会被复用改写）。
    //   getLatestFrame() 的所有调用方都在 UI 线程，因此这里的判定没有跨线程竞争。
    std::shared_ptr<FrameSnapshot> acquireSnapshot()
    {
        for (auto& s : snapshotPool)
            if (s != nullptr && s.use_count() == 1)
                return s;

        for (auto& s : snapshotPool)
        {
            if (s == nullptr)
            {
                s = std::make_shared<FrameSnapshot>();
                return s;
            }
        }

        // 池满且都被外部持有：轮换替换一个槽（外部持有者仍保有旧对象，安全）
        auto& slot = snapshotPool[evictCursor++ % snapshotPool.size()];
        slot = std::make_shared<FrameSnapshot>();
        return slot;
    }

    AnalyserHub& owner;

    // 单调递增的 tick 序号，每次 timerCallback 自增 1 并写入 FrameSnapshot，
    //   供 UI 侧各模块自行分频（如 Spectrum/Spectrogram 每 2 帧实际 repaint 一次）。
    juce::uint64 dispatchTickCounter = 0;

    double lastDispatchSec = 0.0;
    bool   dispatching     = false;

    std::array<std::shared_ptr<FrameSnapshot>, 4> snapshotPool {};
    size_t evictCursor = 0;

    std::vector<FrameListener*> listenerScratch;
    std::vector<FrameListener*> activeScratch;
};

// ==========================================================
// PianoPreviewOutput —— Standalone 模式下扒谱钢琴键的输出专用音频通道
//   · 仅在 Standalone 模式首次按下钢琴键时懒加载初始化（0 输入 / 2 输出）；
//   · 永不申请麦克风权限，与 WASAPI Loopback / ScreenCaptureKit 采集零冲突；
//   · 插件模式（VST3/AU）不启用此类，直接由 PluginProcessor::processBlock 混入宿主输出。
// ==========================================================
class AnalyserHub::PianoPreviewOutput : public juce::AudioIODeviceCallback
{
public:
    explicit PianoPreviewOutput (y2k::audio::PianoSineSynth& synthRef)
        : synth (synthRef)
    {}

    ~PianoPreviewOutput() override
    {
        close();
    }

    bool ensureOpen()
    {
        if (initialised)
            return true;

        // Avoid repeated 100-400ms synchronous AudioDeviceManager::initialise() stalls
        // during glissando mouse drags if no output device is available.
        const auto nowMs = juce::Time::getMillisecondCounter();
        if (lastFailMs != 0 && (nowMs - lastFailMs) < 5000u)
            return false;

        const auto err = deviceManager.initialise (0, 2, nullptr, true);
        if (err.isNotEmpty())
        {
            lastFailMs = nowMs;
            return false;
        }

        lastFailMs = 0;
        deviceManager.addAudioCallback (this);
        initialised = true;
        return true;
    }

    void close()
    {
        if (! initialised)
            return;
        deviceManager.removeAudioCallback (this);
        deviceManager.closeAudioDevice();
        initialised = false;
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* device) override
    {
        currentSampleRate = (device != nullptr && device->getCurrentSampleRate() > 8000.0)
                                ? device->getCurrentSampleRate()
                                : 48000.0;
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext (const float* const* /*inputChannelData*/,
                                           int /*numInputChannels*/,
                                           float* const* outputChannelData,
                                           int numOutputChannels,
                                           int numSamples,
                                           const juce::AudioIODeviceCallbackContext& /*context*/) override
    {
        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch] != nullptr)
                juce::FloatVectorOperations::clear (outputChannelData[ch], numSamples);

        if (numOutputChannels <= 0 || numSamples <= 0 || ! synth.isAudible())
            return;

        float* outL = outputChannelData[0];
        float* outR = (numOutputChannels >= 2) ? outputChannelData[1] : nullptr;
        synth.renderAdd (outL, outR, numSamples, currentSampleRate);
    }

private:
    y2k::audio::PianoSineSynth& synth;
    juce::AudioDeviceManager    deviceManager;
    double                      currentSampleRate = 48000.0;
    bool                        initialised       = false;
    juce::uint32                lastFailMs        = 0;
};

// ==========================================================
// AnalyserHub
// ==========================================================
AnalyserHub::AnalyserHub()
{
    frameDispatcher = std::make_unique<FrameDispatcher> (*this);

    // 一次性预分配全部 5 档（1024..16384）FFT 引擎、Hann 窗与最大尺寸（16384）工作/发布缓冲，
    //   确保音频线程切换 FFT 尺寸及 SpinLock 临界区内完全零堆分配。
    for (int idx = 0; idx < kNumMainFftOrders; ++idx)
    {
        const int ord = kMinMainFftOrder + idx;
        fftPool[(size_t) idx] = std::make_unique<juce::dsp::FFT> (ord);
        windowPool[(size_t) idx] = std::make_unique<juce::dsp::WindowingFunction<float>> (
            (size_t) (1 << ord), juce::dsp::WindowingFunction<float>::hann);
    }

    fftFifo .assign ((size_t) kMaxMainFftSize,      0.0f);
    fftData .assign ((size_t) kMaxMainFftSize * 2u, 0.0f);
    fftFifoL.assign ((size_t) kMaxMainFftSize,      0.0f);
    fftFifoR.assign ((size_t) kMaxMainFftSize,      0.0f);
    fftDataL.assign ((size_t) kMaxMainFftSize * 2u, 0.0f);
    fftDataR.assign ((size_t) kMaxMainFftSize * 2u, 0.0f);

    magDataWork   .assign ((size_t) kMaxMainFftBins, 0.0f);
    magDataWorkL  .assign ((size_t) kMaxMainFftBins, 0.0f);
    magDataWorkR  .assign ((size_t) kMaxMainFftBins, 0.0f);
    magDataWorkS  .assign ((size_t) kMaxMainFftBins, 0.0f);
    specReWork    .assign ((size_t) kMaxMainFftBins, 0.0f);
    specImWork    .assign ((size_t) kMaxMainFftBins, 0.0f);
    specReWorkPrev.assign ((size_t) kMaxMainFftBins, 0.0f);
    specImWorkPrev.assign ((size_t) kMaxMainFftBins, 0.0f);

    magData   .assign ((size_t) kMaxMainFftBins, 0.0f);
    magDataL  .assign ((size_t) kMaxMainFftBins, 0.0f);
    magDataR  .assign ((size_t) kMaxMainFftBins, 0.0f);
    magDataS  .assign ((size_t) kMaxMainFftBins, 0.0f);
    specRe    .assign ((size_t) kMaxMainFftBins, 0.0f);
    specIm    .assign ((size_t) kMaxMainFftBins, 0.0f);
    prevSpecRe.assign ((size_t) kMaxMainFftBins, 0.0f);
    prevSpecIm.assign ((size_t) kMaxMainFftBins, 0.0f);

    rebuildMainFft (mainFftOrder);
    publishedFftSize          = mainFftSize;
    publishedHop              = mainHop;
    publishedBins             = mainFftSize / 2;
    publishedHasPrevSpecFrame = false;
}

// 需要显式定义（std::unique_ptr<不完整类型 FrameDispatcher> 在头里无法自动析构）
AnalyserHub::~AnalyserHub()
{
    if (frameDispatcher != nullptr)
        frameDispatcher->stopTimer();
    if (pianoPreviewOutput != nullptr)
    {
        pianoPreviewOutput->close();
        pianoPreviewOutput.reset();
    }
}

void AnalyserHub::pianoPreviewNoteOn (int midi, float velocity)
{
    if (standalonePreviewMode.load (std::memory_order_acquire))
    {
        if (pianoPreviewOutput == nullptr)
            pianoPreviewOutput = std::make_unique<PianoPreviewOutput> (pianoSynth);
        pianoPreviewOutput->ensureOpen();
    }
    pianoSynth.noteOn (midi, velocity);
}

void AnalyserHub::pianoPreviewNoteOff (int midi) noexcept
{
    pianoSynth.noteOff (midi);
}

void AnalyserHub::pianoPreviewAllNotesOff() noexcept
{
    pianoSynth.allNotesOff();
}

void AnalyserHub::renderPianoPreviewAdd (juce::AudioBuffer<float>& buffer, double sampleRate) noexcept
{
    const int numCh = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (numCh <= 0 || numSamples <= 0 || ! pianoSynth.isAudible())
        return;

    float* outL = buffer.getWritePointer (0);
    float* outR = (numCh >= 2) ? buffer.getWritePointer (1) : nullptr;
    pianoSynth.renderAdd (outL, outR, numSamples, sampleRate);
}

void AnalyserHub::prepare(double sampleRate, int samplesPerBlock)
{
    cachedSampleRate.store (sampleRate, std::memory_order_relaxed);

    // 示波器缓冲清零
    {
        const juce::SpinLock::ScopedLockType sl(oscLock);
        oscBufL.fill(0.0f);
        oscBufR.fill(0.0f);
        oscWritePos = 0;
        oscTotalSamples.store (0, std::memory_order_relaxed);
    }

    // 频谱工作缓冲清零（prepare 与音频 push 串行调用）
    std::fill (fftFifo.begin(),  fftFifo.end(),  0.0f);
    std::fill (fftData.begin(),  fftData.end(),  0.0f);
    std::fill (fftFifoL.begin(), fftFifoL.end(), 0.0f);
    std::fill (fftFifoR.begin(), fftFifoR.end(), 0.0f);
    std::fill (fftDataL.begin(), fftDataL.end(), 0.0f);
    std::fill (fftDataR.begin(), fftDataR.end(), 0.0f);
    specDataWork.fill (0.0f);
    std::fill (magDataWork.begin(),    magDataWork.end(),    0.0f);
    std::fill (magDataWorkL.begin(),   magDataWorkL.end(),   0.0f);
    std::fill (magDataWorkR.begin(),   magDataWorkR.end(),   0.0f);
    std::fill (magDataWorkS.begin(),   magDataWorkS.end(),   0.0f);
    std::fill (specReWork.begin(),     specReWork.end(),     0.0f);
    std::fill (specImWork.begin(),     specImWork.end(),     0.0f);
    std::fill (specReWorkPrev.begin(), specReWorkPrev.end(), 0.0f);
    std::fill (specImWorkPrev.begin(), specImWorkPrev.end(), 0.0f);
    fftFifoIndex = 0;
    hasPrevSpecWorkFrame = false;

    // 发布给 UI 的频谱快照清零
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        publishedFftSize          = mainFftSize;
        publishedHop              = mainHop;
        publishedBins             = mainFftSize / 2;
        publishedHasPrevSpecFrame = false;
        specData.fill (0.0f);
        std::fill (magData.begin(),    magData.end(),    0.0f);
        std::fill (magDataL.begin(),   magDataL.end(),   0.0f);
        std::fill (magDataR.begin(),   magDataR.end(),   0.0f);
        std::fill (magDataS.begin(),   magDataS.end(),   0.0f);
        std::fill (specRe.begin(),     specRe.end(),     0.0f);
        std::fill (specIm.begin(),     specIm.end(),     0.0f);
        std::fill (prevSpecRe.begin(), prevSpecRe.end(), 0.0f);
        std::fill (prevSpecIm.begin(), prevSpecIm.end(), 0.0f);
    }

    // 响度计初始化
    loudnessMeter.prepare(sampleRate, samplesPerBlock);

    // 相位相关仪初始化
    phaseCorrelator.prepare(sampleRate);

    // 动态范围计初始化
    dynamicsMeter.prepare(sampleRate);

    // 节拍 / 调性分析：采样率变化时重建 FFT 尺寸与频带映射，
    //   并清空环形缓冲（旧采样率的数据不能和新采样率混在一起）。
    musicEngine.prepare (sampleRate, samplesPerBlock);

    // P01 音频活跃监测状态复位（避免采样率切换残留旧计数）
    continuousNonSilentSec_ = 0.0;
    latestInputRmsDb_.store (-144.0f, std::memory_order_relaxed);
    sustainedAudioActivityLatched_.store (false, std::memory_order_relaxed);
}

// ==========================================================
// pushStereo —— 音频线程
// ==========================================================
void AnalyserHub::pushStereo(const float* left, const float* right, int numSamples, int numChannels)
{
    if (left == nullptr || right == nullptr || numSamples <= 0)
        return;

    // 诊断：音频链路心跳（开关开启时一次原子写；关闭时一次原子读）
    y2k::diag::heartbeat (y2k::diag::Channel::Audio);

    // P01 真实音频活跃监测：独立于模块 refCount，纯浮点累加 + 原子发布，零锁零堆分配。
    //   · 门限：>-60 dBFS（均方 > 1e-6）连续持续 >=3.0 秒才置位 sustainedAudioActivityLatched_。
    //   · 严格 std::isfinite 守卫，单个 NaN/Inf 样本不会毒化 RMS 或计时器。
    {
        double sumSq = 0.0;
        int validCount = 0;
        const bool stereoDistinct = (numChannels >= 2 && right != left);
        for (int i = 0; i < numSamples; ++i)
        {
            const float l = left[i];
            if (std::isfinite (l))
            {
                sumSq += static_cast<double> (l) * static_cast<double> (l);
                ++validCount;
            }
            if (stereoDistinct)
            {
                const float r = right[i];
                if (std::isfinite (r))
                {
                    sumSq += static_cast<double> (r) * static_cast<double> (r);
                    ++validCount;
                }
            }
        }

        const double meanSq = (validCount > 0) ? (sumSq / static_cast<double> (validCount)) : 0.0;
        constexpr double kMinus60DbfsMeanSq = 1.0e-6; // 10^(-60/10)
        const float rmsDb = (meanSq > 1.0e-15)
                                ? static_cast<float> (10.0 * std::log10 (meanSq))
                                : -144.0f;
        latestInputRmsDb_.store (rmsDb, std::memory_order_relaxed);

        const double sr = cachedSampleRate.load (std::memory_order_relaxed);
        const double blockSec = (sr > 1.0) ? (static_cast<double> (numSamples) / sr) : 0.0;
        if (meanSq > kMinus60DbfsMeanSq && blockSec > 0.0)
        {
            continuousNonSilentSec_ += blockSec;
            if (continuousNonSilentSec_ >= 3.0)
                sustainedAudioActivityLatched_.store (true, std::memory_order_release);
        }
        else
        {
            continuousNonSilentSec_ = 0.0;
        }
    }

#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().markCurrentThreadRole(y2k::perf::ThreadRole::audio, "Audio-AnalyserHub");
    y2k::perf::ScopedPerfTimer pushTimer(y2k::perf::FunctionId::analyserPushTotal,
                                         y2k::perf::Partition::audioAnalysis,
                                         y2k::perf::ThreadRole::audio);

    const auto t0 = juce::Time::getHighResolutionTicks();
#endif

    // Phase F 按需计算：只跑被订阅（refCount > 0）的那几路。
    //   · memory_order_relaxed 已足够：这里只要求原子读写不撕裂，不需要跨线程同步其他数据。
    //   · 若某个 Kind 被短暂 retain 之后又 release，本帧可能仍旧跑或跑半路就停，
    //     都不会造成数据一致性问题，因为每一路都是"能算就算"，不依赖上一帧活跃状态。
    const bool wantOsc      = refCounts[static_cast<size_t> (Kind::Oscilloscope)].load (std::memory_order_relaxed) > 0;
    const bool wantSpec     = refCounts[static_cast<size_t> (Kind::Spectrum    )].load (std::memory_order_relaxed) > 0;
    const bool wantLoud     = refCounts[static_cast<size_t> (Kind::Loudness    )].load (std::memory_order_relaxed) > 0;
    const bool wantPhase    = refCounts[static_cast<size_t> (Kind::Phase       )].load (std::memory_order_relaxed) > 0;
    const bool wantDynamics = refCounts[static_cast<size_t> (Kind::Dynamics    )].load (std::memory_order_relaxed) > 0;
    const bool wantMusic    = refCounts[static_cast<size_t> (Kind::MusicAnalysis)].load (std::memory_order_relaxed) > 0;

    if (wantOsc)      pushSamplesToOscilloscope(left, right, numSamples);
    if (wantSpec)     pushSamplesToSpectrum    (left, right, numSamples);

    if (wantLoud)
    {
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::ScopedPerfTimer t(y2k::perf::FunctionId::analyserLoudness,
                                     y2k::perf::Partition::audioAnalysis,
                                     y2k::perf::ThreadRole::audio);
#endif
        loudnessMeter.pushStereo (left, right, numSamples, numChannels);
    }

    if (wantPhase)
    {
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::ScopedPerfTimer t(y2k::perf::FunctionId::analyserPhase,
                                     y2k::perf::Partition::audioAnalysis,
                                     y2k::perf::ThreadRole::audio);
#endif
        phaseCorrelator.pushStereo(left, right, numSamples);
    }

    if (wantDynamics)
    {
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::ScopedPerfTimer t(y2k::perf::FunctionId::analyserDynamics,
                                     y2k::perf::Partition::audioAnalysis,
                                     y2k::perf::ThreadRole::audio);
#endif
        dynamicsMeter.pushStereo (left, right, numSamples);
    }

    if (wantMusic)
    {
        // 只做降混 + 写入无锁环形缓冲；FFT / 自相关 / chroma 都在后台线程。
        //   用户点了 STOP 时引擎内部 enabled == false，这里会立即返回。
        //   不单独埋 perf 计时：这一路只是逐样本写环形缓冲，开销远小于
        //   一次 ScopedPerfTimer 本身。
        musicEngine.pushStereo (left, right, numSamples);
    }

#if Y2K_ENABLE_PERF_COUNTERS
    const auto t1 = juce::Time::getHighResolutionTicks();
    const auto us = static_cast<juce::int64> (juce::Time::highResolutionTicksToSeconds(t1 - t0) * 1.0e6);
    perfPushCount.fetch_add(1, std::memory_order_relaxed);
    perfPushTotalUs.fetch_add(us, std::memory_order_relaxed);
    // CAS-like max 更新
    juce::int64 curMax = perfPushMaxUs.load(std::memory_order_relaxed);
    while (us > curMax
           && ! perfPushMaxUs.compare_exchange_weak(curMax, us,
                                                    std::memory_order_relaxed,
                                                    std::memory_order_relaxed))
        ; // spin
#endif
}

// ==========================================================
// Phase F 按需计算 —— 引用计数 API
// ==========================================================
void AnalyserHub::retain(Kind kind) noexcept
{
    const auto idx = static_cast<size_t> (kind);
    jassert (idx < static_cast<size_t> (Kind::NumKinds));
    const int prev = refCounts[idx].fetch_add (1, std::memory_order_relaxed);

    // 节拍/调性：第一个订阅者出现时才分配缓冲并启动后台线程。
    //   没有 Tempo/Key 模块时，这一路完全不运行（不占线程、不占 FFT 缓冲）。
    if (kind == Kind::MusicAnalysis && prev == 0)
        musicEngine.setActive (true);
}

void AnalyserHub::release(Kind kind) noexcept
{
    const auto idx = static_cast<size_t> (kind);
    jassert (idx < static_cast<size_t> (Kind::NumKinds));
    const auto prev = refCounts[idx].fetch_sub (1, std::memory_order_relaxed);
    jassert (prev >= 1); // 每次 release 前都必须有对应的 retain

    // 最后一个订阅者消失 → 停线程、丢弃已有缓冲内容（下次订阅重新开始）。
    if (kind == Kind::MusicAnalysis && prev == 1)
        musicEngine.setActive (false);
}

bool AnalyserHub::isActive(Kind kind) const noexcept
{
    const auto idx = static_cast<size_t> (kind);
    jassert (idx < static_cast<size_t> (Kind::NumKinds));
    return refCounts[idx].load (std::memory_order_relaxed) > 0;
}

// ==========================================================
// 示波器（立体声环形缓冲）
// ==========================================================
void AnalyserHub::pushSamplesToOscilloscope(const float* left, const float* right, int numSamples)
{
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::ScopedPerfTimer stageTimer(y2k::perf::FunctionId::analyserOscilloscope,
                                          y2k::perf::Partition::audioAnalysis,
                                          y2k::perf::ThreadRole::audio);
    const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
    const juce::SpinLock::ScopedLockType sl(oscLock);
#if Y2K_ENABLE_PERF_COUNTERS
    const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
    stageTimer.addLockWait(lockNs - waitStart);
    y2k::perf::PerformanceCounterSystem::instance().recordDuration(
        y2k::perf::FunctionId::lockOsc,
        y2k::perf::Partition::dataCommunication,
        y2k::perf::ThreadRole::audio,
        0,
        lockNs - waitStart);
#endif

    int samplesRemaining = numSamples;
    int srcPos = 0;
    while (samplesRemaining > 0)
    {
        const int spaceTillEnd = oscilloscopeBufferSize - oscWritePos;
        const int chunk        = juce::jmin (samplesRemaining, spaceTillEnd);

        for (int k = 0; k < chunk; ++k)
        {
            const float vl = left[srcPos + k];
            const float vr = right[srcPos + k];
            oscBufL[(size_t) (oscWritePos + k)] = std::isfinite (vl) ? vl : 0.0f;
            oscBufR[(size_t) (oscWritePos + k)] = std::isfinite (vr) ? vr : 0.0f;
        }

        oscWritePos = (oscWritePos + chunk) % oscilloscopeBufferSize;
        srcPos            += chunk;
        samplesRemaining  -= chunk;
    }

    // 单调累计写入样本数：消费方（Waveform）用它精确算出"本帧新增了多少样本"，
    //   不再用帧时钟估算 —— 估算会周期性重复消费同一段样本，导致同一像素列里
    //   混入两个相位的波形（画面上表现为线突然变粗）。
    oscTotalSamples.fetch_add ((juce::uint64) numSamples, std::memory_order_relaxed);
}

void AnalyserHub::getOscilloscopeSnapshot(juce::Array<float>& destL,
                                           juce::Array<float>& destR)
{
    destL.resize(oscilloscopeBufferSize);
    destR.resize(oscilloscopeBufferSize);

    const juce::SpinLock::ScopedLockType sl(oscLock);

    // Phase F 优化：逐样本循环 → 分段 memcpy
    //   环形缓冲里"从旧到新"的数据是 [oscWritePos .. end] 接 [0 .. oscWritePos-1]，
    //   最多两段 memcpy 就能拷完；destL/R 内部 raw 数组由 juce::Array 连续分配。
    const int firstChunk = oscilloscopeBufferSize - oscWritePos;
    std::memcpy (destL.getRawDataPointer(),               oscBufL.data() + oscWritePos,
                 static_cast<size_t> (firstChunk) * sizeof (float));
    std::memcpy (destR.getRawDataPointer(),               oscBufR.data() + oscWritePos,
                 static_cast<size_t> (firstChunk) * sizeof (float));
    if (oscWritePos > 0)
    {
        std::memcpy (destL.getRawDataPointer() + firstChunk, oscBufL.data(),
                     static_cast<size_t> (oscWritePos) * sizeof (float));
        std::memcpy (destR.getRawDataPointer() + firstChunk, oscBufR.data(),
                     static_cast<size_t> (oscWritePos) * sizeof (float));
    }
}

// ==========================================================
// 频谱（L+R 混合，FFT）
// ==========================================================
// ---- 主路 FFT size 动态调整（反馈 #7）----
void AnalyserHub::setMainFftSize (int size) noexcept
{
    // 仅接受 [1024, 16384] 内的 2 的幂
    int s = 1, order = 0;
    while (s < size && order < 16) { s <<= 1; ++order; }
    if (s != size || s < 1024 || s > 16384)
        return;

    mainFftSizeRequest.store (s, std::memory_order_relaxed);
}

void AnalyserHub::rebuildMainFft (int order)
{
    const int clampedOrder = juce::jlimit (kMinMainFftOrder, kMaxMainFftOrder, order);
    const size_t poolIdx   = (size_t) (clampedOrder - kMinMainFftOrder);
    activeFft    = fftPool[poolIdx].get();
    activeWindow = windowPool[poolIdx].get();

    const int fftN = (1 << clampedOrder);
    mainFftOrder = clampedOrder;
    mainFftSize  = fftN;
    mainHop      = fftN / 4;   // 75% overlap：hop = size/4

    const size_t magN = (size_t) (fftN / 2);
    std::fill_n (fftFifo.data(),        (size_t) fftN,      0.0f);
    std::fill_n (fftData.data(),        (size_t) fftN * 2u, 0.0f);
    std::fill_n (fftFifoL.data(),       (size_t) fftN,      0.0f);
    std::fill_n (fftFifoR.data(),       (size_t) fftN,      0.0f);
    std::fill_n (fftDataL.data(),       (size_t) fftN * 2u, 0.0f);
    std::fill_n (fftDataR.data(),       (size_t) fftN * 2u, 0.0f);
    std::fill_n (magDataWork.data(),    magN, 0.0f);
    std::fill_n (magDataWorkL.data(),   magN, 0.0f);
    std::fill_n (magDataWorkR.data(),   magN, 0.0f);
    std::fill_n (magDataWorkS.data(),   magN, 0.0f);
    std::fill_n (specReWork.data(),     magN, 0.0f);
    std::fill_n (specImWork.data(),     magN, 0.0f);
    std::fill_n (specReWorkPrev.data(), magN, 0.0f);
    std::fill_n (specImWorkPrev.data(), magN, 0.0f);
    fftFifoIndex = 0;
    hasPrevSpecWorkFrame = false;
}

void AnalyserHub::applyMainFftSizeChange()
{
    const int want = mainFftSizeRequest.load (std::memory_order_relaxed);
    if (want == mainFftSize)
        return;

    int s = 1, order = 0;
    while (s < want && order < 16) { s <<= 1; ++order; }
    if (s != want || s < 1024 || s > 16384)
    {
        mainFftSizeRequest.store (mainFftSize, std::memory_order_relaxed);
        return;
    }

    rebuildMainFft (order);

    // 发布侧元数据与有效区间同步清零（预分配缓冲已就绪，零堆分配）
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        publishedFftSize          = mainFftSize;
        publishedHop              = mainHop;
        publishedBins             = mainFftSize / 2;
        publishedHasPrevSpecFrame = false;
        const size_t magN = (size_t) publishedBins;
        std::fill_n (magData.data(),    magN, 0.0f);
        std::fill_n (magDataL.data(),   magN, 0.0f);
        std::fill_n (magDataR.data(),   magN, 0.0f);
        std::fill_n (magDataS.data(),   magN, 0.0f);
        std::fill_n (specRe.data(),     magN, 0.0f);
        std::fill_n (specIm.data(),     magN, 0.0f);
        std::fill_n (prevSpecRe.data(), magN, 0.0f);
        std::fill_n (prevSpecIm.data(), magN, 0.0f);
    }
}

void AnalyserHub::pushSamplesToSpectrum(const float* left, const float* right, int numSamples)
{
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::ScopedPerfTimer stageTimer(y2k::perf::FunctionId::analyserSpectrum,
                                          y2k::perf::Partition::audioAnalysis,
                                          y2k::perf::ThreadRole::audio);
#endif
    // 反馈 #7：UI 请求的新 FFT size 在本轮开始时生效
    applyMainFftSizeChange();
    // 频谱 DSP 状态只由音频线程写；specLock 只包住发布给 UI 的快照拷贝。
    // 这样 UI 读快照不会等 FFT，音频线程也不会因 UI 的频谱合成计算而自旋。

    // v2.9.6 单路化：唯一一路 FFT，75% overlap（hop = size/4）。
    //   · 大尺寸档位下仍保持较快刷新，且高低频刷新节奏天然一致；
    //   · hop=size/4 保证重分配谱图无折叠范围恒为 ±2 bin。
    const int hop = mainHop;

    auto publishUnderSpecLock = [&] (auto&& publish)
    {
#if Y2K_ENABLE_PERF_COUNTERS
        const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
        const juce::SpinLock::ScopedLockType sl (specLock);
#if Y2K_ENABLE_PERF_COUNTERS
        const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
        stageTimer.addLockWait(lockNs - waitStart);
        y2k::perf::PerformanceCounterSystem::instance().recordDuration(
            y2k::perf::FunctionId::lockSpec,
            y2k::perf::Partition::dataCommunication,
            y2k::perf::ThreadRole::audio,
            0,
            lockNs - waitStart);
#endif
        publish();
    };

    if (activeFft == nullptr || activeWindow == nullptr)
        return;

    bool publish = false;
    bool workPairHasValidPrev = false;
    constexpr float kMaxFftLinearSample = 1024.0f; // +60.2 dBFS 浮点线性余量（严禁在 ±1.0 硬削顶产生奇次谐波）

    for (int i = 0; i < numSamples; ++i)
    {
        // 混合为 mid（L+R）/2，同时保留 L/R 各自频谱供 StereoMap 使用（保留 >0 dBFS 浮点线性余量，仅消毒非有限值与极端溢出）
        const float rawL = left[i];
        const float rawR = right[i];
        const float l = std::isfinite (rawL) ? juce::jlimit (-kMaxFftLinearSample, kMaxFftLinearSample, rawL) : 0.0f;
        const float r = std::isfinite (rawR) ? juce::jlimit (-kMaxFftLinearSample, kMaxFftLinearSample, rawR) : 0.0f;
        const float s = (l + r) * 0.5f;

        // ---------- 单路 FFT：环形缓冲 + 75% overlap ----------
        fftFifo [static_cast<size_t> (fftFifoIndex)] = s;
        fftFifoL[static_cast<size_t> (fftFifoIndex)] = l;
        fftFifoR[static_cast<size_t> (fftFifoIndex)] = r;
        fftFifoIndex = (fftFifoIndex + 1) % mainFftSize;

        if ((fftFifoIndex % hop) != 0)
            continue;

        // 将环形 FIFO 展平到 FFT 工作区（时序：oldest → newest）
        const int firstChunk = mainFftSize - fftFifoIndex;
        std::memcpy (fftData.data(),              fftFifo.data() + fftFifoIndex,
                     static_cast<size_t> (firstChunk) * sizeof (float));
        if (fftFifoIndex > 0)
            std::memcpy (fftData.data() + firstChunk, fftFifo.data(),
                         static_cast<size_t> (fftFifoIndex) * sizeof (float));
        std::memcpy (fftDataL.data(),              fftFifoL.data() + fftFifoIndex,
                     static_cast<size_t> (firstChunk) * sizeof (float));
        std::memcpy (fftDataR.data(),              fftFifoR.data() + fftFifoIndex,
                     static_cast<size_t> (firstChunk) * sizeof (float));
        if (fftFifoIndex > 0)
        {
            std::memcpy (fftDataL.data() + firstChunk, fftFifoL.data(),
                         static_cast<size_t> (fftFifoIndex) * sizeof (float));
            std::memcpy (fftDataR.data() + firstChunk, fftFifoR.data(),
                         static_cast<size_t> (fftFifoIndex) * sizeof (float));
        }
        // fftData 后半段（mainFftSize .. mainFftSize*2）用作 FFT 内部缓冲，填 0
        std::fill_n (fftData.data()  + mainFftSize, (size_t) mainFftSize, 0.0f);
        std::fill_n (fftDataL.data() + mainFftSize, (size_t) mainFftSize, 0.0f);
        std::fill_n (fftDataR.data() + mainFftSize, (size_t) mainFftSize, 0.0f);

        activeWindow->multiplyWithWindowingTable (fftData.data(),  (size_t) mainFftSize);
        activeWindow->multiplyWithWindowingTable (fftDataL.data(), (size_t) mainFftSize);
        activeWindow->multiplyWithWindowingTable (fftDataR.data(), (size_t) mainFftSize);
        activeFft->performRealOnlyForwardTransform (fftData.data(),  true);
        activeFft->performRealOnlyForwardTransform (fftDataL.data(), true);
        activeFft->performRealOnlyForwardTransform (fftDataR.data(), true);

        const int    maxBin = mainFftSize / 2;
        const size_t magN   = (size_t) maxBin;
        const float  invMax = 2.0f / static_cast<float> (mainFftSize);

        // 1) 高精度幅度 + 复频谱帧对
        {
            if (hasPrevSpecWorkFrame)
            {
                std::memcpy (specReWorkPrev.data(), specReWork.data(), sizeof (float) * magN);
                std::memcpy (specImWorkPrev.data(), specImWork.data(), sizeof (float) * magN);
                workPairHasValidPrev = true;
            }
            else
            {
                std::fill_n (specReWorkPrev.data(), magN, 0.0f);
                std::fill_n (specImWorkPrev.data(), magN, 0.0f);
                workPairHasValidPrev = false;
                hasPrevSpecWorkFrame = true;
            }

            for (int iBin = 0; iBin < maxBin; ++iBin)
            {
                const size_t bi = static_cast<size_t> (2 * iBin);
                const float re  = std::isfinite (fftData [bi + 0]) ? fftData [bi + 0] : 0.0f;
                const float im  = std::isfinite (fftData [bi + 1]) ? fftData [bi + 1] : 0.0f;
                const float reL = std::isfinite (fftDataL[bi + 0]) ? fftDataL[bi + 0] : 0.0f;
                const float imL = std::isfinite (fftDataL[bi + 1]) ? fftDataL[bi + 1] : 0.0f;
                const float reR = std::isfinite (fftDataR[bi + 0]) ? fftDataR[bi + 0] : 0.0f;
                const float imR = std::isfinite (fftDataR[bi + 1]) ? fftDataR[bi + 1] : 0.0f;

                const float mMid = std::sqrt (re * re + im * im) * invMax;
                const float mL   = std::sqrt (reL * reL + imL * imL) * invMax;
                const float mR   = std::sqrt (reR * reR + imR * imR) * invMax;
                const float dRe  = reL - reR;
                const float dIm  = imL - imR;
                const float mS   = std::sqrt (dRe * dRe + dIm * dIm) * 0.5f * invMax;

                magDataWork [static_cast<size_t> (iBin)] = std::isfinite (mMid) ? mMid : 0.0f;
                magDataWorkL[static_cast<size_t> (iBin)] = std::isfinite (mL)   ? mL   : 0.0f;
                magDataWorkR[static_cast<size_t> (iBin)] = std::isfinite (mR)   ? mR   : 0.0f;
                magDataWorkS[static_cast<size_t> (iBin)] = std::isfinite (mS)   ? mS   : 0.0f;

                const float sRe = re * invMax;
                const float sIm = im * invMax;
                specReWork[static_cast<size_t> (iBin)] = std::isfinite (sRe) ? sRe : 0.0f;
                specImWork[static_cast<size_t> (iBin)] = std::isfinite (sIm) ? sIm : 0.0f;
            }
        }

        // 2) 粗粒度平滑频谱（兼容快照 / GpuUniforms，带 std::isfinite IIR 自愈）
        for (int iBin = 0; iBin < spectrumBins; ++iBin)
        {
            const float norm  = static_cast<float> (iBin) / static_cast<float> (juce::jmax (1, spectrumBins - 1));
            const float skew  = std::pow (norm, 2.3f);
            const int   fBin  = juce::jlimit (0, maxBin - 1,
                                    static_cast<int> (std::round (skew * static_cast<float> (maxBin - 1))));

            const float re    = std::isfinite (fftData[static_cast<size_t> (2 * fBin)])     ? fftData[static_cast<size_t> (2 * fBin)]     : 0.0f;
            const float im    = std::isfinite (fftData[static_cast<size_t> (2 * fBin + 1)]) ? fftData[static_cast<size_t> (2 * fBin + 1)] : 0.0f;
            const float rawMag = std::sqrt (re * re + im * im) * invMax;
            const float mag    = std::isfinite (rawMag) ? rawMag : 0.0f;
            float db = juce::Decibels::gainToDecibels (juce::jmax (1.0e-6f, mag));

            const double sr   = cachedSampleRate.load (std::memory_order_relaxed);
            const double nyq  = (std::isfinite (sr) && sr > 0.0) ? sr * 0.5 : 24000.0;
            const double freq = static_cast<double> (fBin) * nyq / static_cast<double> (juce::jmax (1, maxBin - 1));
            db += 4.5f * static_cast<float> (std::log2 (juce::jmax (20.0, freq) / 1000.0));

            const float rawMapped = juce::jmap (db, -80.0f, 0.0f, 0.0f, 1.0f);
            const float mapped    = std::isfinite (rawMapped) ? juce::jlimit (0.0f, 1.0f, rawMapped) : 0.0f;

            const float rawPrev = specDataWork[static_cast<size_t> (iBin)];
            const float prev    = std::isfinite (rawPrev) ? rawPrev : 0.0f;
            const float alpha   = (mapped > prev) ? 0.6f : 0.15f;
            const float nextVal = prev + alpha * (mapped - prev);
            specDataWork[static_cast<size_t> (iBin)] = std::isfinite (nextVal) ? nextVal : 0.0f;
        }

        publish = true;
    }

    if (publish)
    {
        const int    maxBin = mainFftSize / 2;
        const size_t magN   = (size_t) maxBin;
        publishUnderSpecLock ([&]
        {
            publishedFftSize          = mainFftSize;
            publishedHop              = mainHop;
            publishedBins             = maxBin;
            publishedHasPrevSpecFrame = workPairHasValidPrev;

            std::memcpy (magData.data(),    magDataWork.data(),    sizeof (float) * magN);
            std::memcpy (magDataL.data(),   magDataWorkL.data(),   sizeof (float) * magN);
            std::memcpy (magDataR.data(),   magDataWorkR.data(),   sizeof (float) * magN);
            std::memcpy (magDataS.data(),   magDataWorkS.data(),   sizeof (float) * magN);
            std::memcpy (specData.data(),   specDataWork.data(),   sizeof (float) * specData.size());
            std::memcpy (prevSpecRe.data(), specReWorkPrev.data(), sizeof (float) * magN);
            std::memcpy (prevSpecIm.data(), specImWorkPrev.data(), sizeof (float) * magN);
            std::memcpy (specRe.data(),     specReWork.data(),     sizeof (float) * magN);
            std::memcpy (specIm.data(),     specImWork.data(),     sizeof (float) * magN);
        });
    }
}

void AnalyserHub::getSpectrumSnapshot(juce::Array<float>& dest)
{
    dest.resize(spectrumBins);

    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        std::memcpy (dest.getRawDataPointer(), specData.data(),
                     sizeof (float) * static_cast<size_t> (spectrumBins));
    }
}

void AnalyserHub::getSpectrumMagnitudes(juce::Array<float>& dest)
{
#if Y2K_ENABLE_PERF_COUNTERS
    const auto t0 = juce::Time::getHighResolutionTicks();
#endif

    dest.resize(spectrumMagSize);
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        const size_t availBins = (size_t) juce::jlimit (0, kMaxMainFftBins, publishedBins);
        const size_t n = juce::jmin ((size_t) spectrumMagSize, availBins);
        if (n > 0)
            std::memcpy (dest.getRawDataPointer(), magData.data(),
                         sizeof (float) * n);
        if (n < (size_t) spectrumMagSize)
            std::fill (dest.getRawDataPointer() + (std::ptrdiff_t) n,
                       dest.getRawDataPointer() + spectrumMagSize, 0.0f);
    }

#if Y2K_ENABLE_PERF_COUNTERS
    const auto t1 = juce::Time::getHighResolutionTicks();
    const auto us = static_cast<juce::int64> (juce::Time::highResolutionTicksToSeconds(t1 - t0) * 1.0e6);
    perfSnapCount.fetch_add(1,  std::memory_order_relaxed);
    perfSnapTotalUs.fetch_add(us, std::memory_order_relaxed);
#endif
}

// ==========================================================
// ==========================================================
// 对数频率轴幅度快照（v2.9.6 单路化）
//
//   核心做法：
//     1) 在 [fMin, fMax] 上以 log10 均匀采样 numPoints 个中心频率 f_i；
//     2) 对每个 f_i 算出它对应的"覆盖频率带宽"（相邻两个采样点的几何平均之差）；
//     3) 直接在主路 magData 上取"带宽内最大幅度"（保峰）。
//   分辨率完全由当前主路 FFT size 决定。
// ==========================================================
void AnalyserHub::getSpectrumMagnitudesBlended (juce::Array<float>& dest,
                                                int   numPoints,
                                                float fMin,
                                                float fMax,
                                                bool  perBin,
                                                y2k::fscale::Scale scale)
{
    numPoints = juce::jmax (2, numPoints);
    dest.resize (numPoints);

    const double cachedSr = cachedSampleRate.load (std::memory_order_relaxed);
    const double sr       = (cachedSr > 0.0) ? cachedSr : 48000.0;
    const double nyquist = sr * 0.5;

    const double fLo2 = juce::jmax (1.0, static_cast<double> (fMin));
    const double fHi2 = juce::jmin (nyquist, static_cast<double> (fMax));
    if (fHi2 <= fLo2)
    {
        auto* outData = dest.getRawDataPointer();
        std::fill (outData, outData + numPoints, 0.0f);
        return;
    }

    // P2-1：定长 TLS 快照数组，specLock 内只做纯 memcpy，零堆操作
    thread_local std::array<float, kMaxMainFftBins> magSnapshot {};
    int nBins = 0;
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        nBins = juce::jlimit (0, kMaxMainFftBins, publishedBins);
        if (nBins > 0)
            std::memcpy (magSnapshot.data(), magData.data(),
                         sizeof (float) * (size_t) nBins);
    }

    // "Hz → bin" 因子（bin 数 = 当前主路 FFT size / 2）
    const double hzToBin = (nBins > 1)
        ? (static_cast<double> (nBins - 1) / nyquist)
        : 0.0;

    auto* outData = dest.getRawDataPointer();

    // Cached frequency-to-bin plan shared across Blended / BlendedLR / BlendedSide (TLS 4-slot LRU)
    struct SpecBinPlan
    {
        int                numPoints = 0;
        double             fLo       = 0.0;
        double             fHi       = 0.0;
        double             hzToBin   = 0.0;
        int                bufN      = 0;
        bool               perBin    = false;
        y2k::fscale::Scale scale     = y2k::fscale::Scale::log;
        std::vector<int>   lo; // binLo (or nearest bin if perBin)
        std::vector<int>   hi; // binHi (unused if perBin)
    };
    auto getSpecBinPlan = [] (int numPts, double fLo, double fHi, double hzToBinVal,
                              int bufN, bool perBinFlag, y2k::fscale::Scale sc) -> const SpecBinPlan&
    {
        thread_local std::array<SpecBinPlan, 4> plans {};
        thread_local int nextVictim = 0;
        for (const auto& p : plans)
        {
            if (p.numPoints == numPts && p.bufN == bufN && p.perBin == perBinFlag && p.scale == sc
                && p.fLo == fLo && p.fHi == fHi && p.hzToBin == hzToBinVal)
                return p;
        }
        auto& dst = plans[(size_t) (nextVictim++ & 3)];
        dst.numPoints = numPts;
        dst.fLo       = fLo;
        dst.fHi       = fHi;
        dst.hzToBin   = hzToBinVal;
        dst.bufN      = bufN;
        dst.perBin    = perBinFlag;
        dst.scale     = sc;
        dst.lo.resize ((size_t) numPts);
        dst.hi.resize ((size_t) numPts);

        const double invDenom = 1.0 / static_cast<double> (numPts - 1);
        double fPrev = y2k::fscale::fromUnit (sc, 0.0, fLo, fHi);
        double fCur  = fPrev;
        for (int i = 0; i < numPts; ++i)
        {
            const double fNext = (i + 1 < numPts)
                ? y2k::fscale::fromUnit (sc, static_cast<double> (i + 1) * invDenom, fLo, fHi)
                : fCur;
            if (perBinFlag)
            {
                dst.lo[(size_t) i] = juce::jlimit (0, bufN - 1, (int) std::lround (fCur * hzToBinVal));
                dst.hi[(size_t) i] = dst.lo[(size_t) i];
            }
            else
            {
                const double f0 = (i == 0) ? fCur : std::sqrt (fPrev * fCur);
                const double f1 = (i + 1 == numPts) ? fCur : std::sqrt (fCur * fNext);
                int bLo = juce::jlimit (0, bufN - 1, static_cast<int> (std::floor (f0 * hzToBinVal)));
                int bHi = juce::jlimit (0, bufN - 1, static_cast<int> (std::ceil  (f1 * hzToBinVal)));
                if (bHi < bLo) std::swap (bLo, bHi);
                dst.lo[(size_t) i] = bLo;
                dst.hi[(size_t) i] = bHi;
            }
            fPrev = fCur;
            fCur  = fNext;
        }
        return dst;
    };

    auto peakInRange = [] (const float* buf, int binLo, int binHi) noexcept
    {
        float m = 0.0f;
        for (int b = binLo; b <= binHi; ++b)
        {
            const float v = std::abs (buf[b]);
            if (std::isfinite (v) && v > m) m = v;
        }
        return m;
    };

    if (hzToBin <= 0.0 || nBins <= 0)
    {
        std::fill (outData, outData + numPoints, 0.0f);
        return;
    }

    const auto& plan = getSpecBinPlan (numPoints, fLo2, fHi2, hzToBin,
                                       nBins, perBin, scale);
    const float* src = magSnapshot.data();
    const int* loPtr = plan.lo.data();
    const int* hiPtr = plan.hi.data();
    if (perBin)
    {
        for (int i = 0; i < numPoints; ++i)
            outData[i] = std::abs (src[loPtr[i]]);
    }
    else
    {
        for (int i = 0; i < numPoints; ++i)
            outData[i] = peakInRange (src, loPtr[i], hiPtr[i]);
    }
}

void AnalyserHub::getSpectrumMagnitudesBlendedLR (juce::Array<float>& destL,
                                                  juce::Array<float>& destR,
                                                  int   numPoints,
                                                  float fMin,
                                                  float fMax,
                                                  bool  perBin,
                                                  y2k::fscale::Scale scale)
{
    numPoints = juce::jmax (2, numPoints);
    destL.resize (numPoints);
    destR.resize (numPoints);

    const double cachedSr = cachedSampleRate.load (std::memory_order_relaxed);
    const double sr       = (cachedSr > 0.0) ? cachedSr : 48000.0;
    const double nyquist  = sr * 0.5;

    const double fLo2 = juce::jmax (1.0, static_cast<double> (fMin));
    const double fHi2 = juce::jmin (nyquist, static_cast<double> (fMax));
    auto* outL = destL.getRawDataPointer();
    auto* outR = destR.getRawDataPointer();
    if (fHi2 <= fLo2)
    {
        std::fill (outL, outL + numPoints, 0.0f);
        std::fill (outR, outR + numPoints, 0.0f);
        return;
    }

    thread_local std::array<float, kMaxMainFftBins> magSnapshotL {};
    thread_local std::array<float, kMaxMainFftBins> magSnapshotR {};
    int nBins = 0;
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        nBins = juce::jlimit (0, kMaxMainFftBins, publishedBins);
        if (nBins > 0)
        {
            std::memcpy (magSnapshotL.data(), magDataL.data(), sizeof (float) * (size_t) nBins);
            std::memcpy (magSnapshotR.data(), magDataR.data(), sizeof (float) * (size_t) nBins);
        }
    }

    const double hzToBin = (nBins > 1)
        ? (static_cast<double> (nBins - 1) / nyquist)
        : 0.0;
    if (hzToBin <= 0.0 || nBins <= 0)
    {
        std::fill (outL, outL + numPoints, 0.0f);
        std::fill (outR, outR + numPoints, 0.0f);
        return;
    }

    struct LrBinPlan
    {
        int numPoints = 0, bufN = 0;
        double fLo = 0.0, fHi = 0.0, hzToBin = 0.0;
        bool perBin = false;
        y2k::fscale::Scale scale = y2k::fscale::Scale::log;
        std::vector<int> lo, hi;
    };
    thread_local std::array<LrBinPlan, 4> plans {};
    thread_local int nextVictim = 0;
    const LrBinPlan* found = nullptr;
    for (const auto& p : plans)
    {
        if (p.numPoints == numPoints && p.bufN == nBins && p.perBin == perBin && p.scale == scale
            && p.fLo == fLo2 && p.fHi == fHi2 && p.hzToBin == hzToBin)
        {
            found = &p;
            break;
        }
    }
    if (found == nullptr)
    {
        auto& dst = plans[(size_t) (nextVictim++ & 3)];
        dst.numPoints = numPoints; dst.bufN = nBins; dst.perBin = perBin; dst.scale = scale;
        dst.fLo = fLo2; dst.fHi = fHi2; dst.hzToBin = hzToBin;
        dst.lo.resize ((size_t) numPoints);
        dst.hi.resize ((size_t) numPoints);
        const double invDenom = 1.0 / static_cast<double> (numPoints - 1);
        double fPrev = y2k::fscale::fromUnit (scale, 0.0, fLo2, fHi2);
        double fCur  = fPrev;
        for (int i = 0; i < numPoints; ++i)
        {
            const double fNext = (i + 1 < numPoints)
                ? y2k::fscale::fromUnit (scale, static_cast<double> (i + 1) * invDenom, fLo2, fHi2)
                : fCur;
            if (perBin)
            {
                dst.lo[(size_t) i] = juce::jlimit (0, nBins - 1, (int) std::lround (fCur * hzToBin));
                dst.hi[(size_t) i] = dst.lo[(size_t) i];
            }
            else
            {
                const double f0 = (i == 0) ? fCur : std::sqrt (fPrev * fCur);
                const double f1 = (i + 1 == numPoints) ? fCur : std::sqrt (fCur * fNext);
                int bLo = juce::jlimit (0, nBins - 1, static_cast<int> (std::floor (f0 * hzToBin)));
                int bHi = juce::jlimit (0, nBins - 1, static_cast<int> (std::ceil  (f1 * hzToBin)));
                if (bHi < bLo) std::swap (bLo, bHi);
                dst.lo[(size_t) i] = bLo;
                dst.hi[(size_t) i] = bHi;
            }
            fPrev = fCur;
            fCur  = fNext;
        }
        found = &dst;
    }

    const float* srcL = magSnapshotL.data();
    const float* srcR = magSnapshotR.data();
    const int* loPtr = found->lo.data();
    const int* hiPtr = found->hi.data();
    if (perBin)
    {
        for (int i = 0; i < numPoints; ++i)
        {
            const int b = loPtr[i];
            outL[i] = std::abs (srcL[b]);
            outR[i] = std::abs (srcR[b]);
        }
    }
    else
    {
        for (int i = 0; i < numPoints; ++i)
        {
            float mL = 0.0f, mR = 0.0f;
            for (int b = loPtr[i]; b <= hiPtr[i]; ++b)
            {
                const float vL = std::abs (srcL[b]);
                const float vR = std::abs (srcR[b]);
                if (std::isfinite (vL) && vL > mL) mL = vL;
                if (std::isfinite (vR) && vR > mR) mR = vR;
            }
            outL[i] = mL;
            outR[i] = mR;
        }
    }
}

// side 路（(L-R)/2）对数频率轴幅度快照：
//   与 getSpectrumMagnitudesBlended 同一频率轴 / 带宽聚合 / 归一化，
//   数据源为音频线程合成的 magDataS（由 L/R 复频谱相减得到，零额外 FFT）。
void AnalyserHub::getSpectrumMagnitudesBlendedSide (juce::Array<float>& dest,
                                                    int   numPoints,
                                                    float fMin,
                                                    float fMax,
                                                    bool  perBin,
                                                    y2k::fscale::Scale scale)
{
    numPoints = juce::jmax (2, numPoints);
    dest.resize (numPoints);

    const double cachedSr = cachedSampleRate.load (std::memory_order_relaxed);
    const double sr       = (cachedSr > 0.0) ? cachedSr : 48000.0;
    const double nyquist  = sr * 0.5;

    const double fLo2 = juce::jmax (1.0, static_cast<double> (fMin));
    const double fHi2 = juce::jmin (nyquist, static_cast<double> (fMax));
    auto* out = dest.getRawDataPointer();
    if (fHi2 <= fLo2)
    {
        std::fill (out, out + numPoints, 0.0f);
        return;
    }

    thread_local std::array<float, kMaxMainFftBins> magSnapshotS {};
    int nBins = 0;
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        nBins = juce::jlimit (0, kMaxMainFftBins, publishedBins);
        if (nBins > 0)
            std::memcpy (magSnapshotS.data(), magDataS.data(), sizeof (float) * (size_t) nBins);
    }

    const double hzToBin = (nBins > 1)
        ? (static_cast<double> (nBins - 1) / nyquist)
        : 0.0;
    if (hzToBin <= 0.0 || nBins <= 0)
    {
        std::fill (out, out + numPoints, 0.0f);
        return;
    }

    struct SideBinPlan
    {
        int numPoints = 0, bufN = 0;
        double fLo = 0.0, fHi = 0.0, hzToBin = 0.0;
        bool perBin = false;
        y2k::fscale::Scale scale = y2k::fscale::Scale::log;
        std::vector<int> lo, hi;
    };
    thread_local std::array<SideBinPlan, 4> plans {};
    thread_local int nextVictim = 0;
    const SideBinPlan* found = nullptr;
    for (const auto& p : plans)
    {
        if (p.numPoints == numPoints && p.bufN == nBins && p.perBin == perBin && p.scale == scale
            && p.fLo == fLo2 && p.fHi == fHi2 && p.hzToBin == hzToBin)
        {
            found = &p;
            break;
        }
    }
    if (found == nullptr)
    {
        auto& dst = plans[(size_t) (nextVictim++ & 3)];
        dst.numPoints = numPoints; dst.bufN = nBins; dst.perBin = perBin; dst.scale = scale;
        dst.fLo = fLo2; dst.fHi = fHi2; dst.hzToBin = hzToBin;
        dst.lo.resize ((size_t) numPoints);
        dst.hi.resize ((size_t) numPoints);
        const double invDenom = 1.0 / static_cast<double> (numPoints - 1);
        double fPrev = y2k::fscale::fromUnit (scale, 0.0, fLo2, fHi2);
        double fCur  = fPrev;
        for (int i = 0; i < numPoints; ++i)
        {
            const double fNext = (i + 1 < numPoints)
                ? y2k::fscale::fromUnit (scale, static_cast<double> (i + 1) * invDenom, fLo2, fHi2)
                : fCur;
            if (perBin)
            {
                dst.lo[(size_t) i] = juce::jlimit (0, nBins - 1, (int) std::lround (fCur * hzToBin));
                dst.hi[(size_t) i] = dst.lo[(size_t) i];
            }
            else
            {
                const double f0 = (i == 0) ? fCur : std::sqrt (fPrev * fCur);
                const double f1 = (i + 1 == numPoints) ? fCur : std::sqrt (fCur * fNext);
                int bLo = juce::jlimit (0, nBins - 1, static_cast<int> (std::floor (f0 * hzToBin)));
                int bHi = juce::jlimit (0, nBins - 1, static_cast<int> (std::ceil  (f1 * hzToBin)));
                if (bHi < bLo) std::swap (bLo, bHi);
                dst.lo[(size_t) i] = bLo;
                dst.hi[(size_t) i] = bHi;
            }
            fPrev = fCur;
            fCur  = fNext;
        }
        found = &dst;
    }

    const float* srcS = magSnapshotS.data();
    const int* loPtr = found->lo.data();
    const int* hiPtr = found->hi.data();
    if (perBin)
    {
        for (int i = 0; i < numPoints; ++i)
            out[i] = std::abs (srcS[loPtr[i]]);
    }
    else
    {
        for (int i = 0; i < numPoints; ++i)
        {
            float m = 0.0f;
            for (int b = loPtr[i]; b <= hiPtr[i]; ++b)
            {
                const float v = std::abs (srcS[b]);
                if (std::isfinite (v) && v > m) m = v;
            }
            out[i] = m;
        }
    }
}

// ==========================================================
// 逐 bin 幅度快照（Semi / Raw 模式）：
//   dest[i] = 第 i 个 bin 的线性幅度；bin 中心频率 = i * outBinHz。
//   与上面的对数轴接口互补 —— 对数轴接口会把多个列映射到同一个 bin
//   （低频列宽 < bin 宽），在低频形成大量"水平台阶"；逐 bin 接口让 UI
//   直接以每个 bin 的中点连线，低频自然稀疏、不再有重复值的台阶。
// ==========================================================
void AnalyserHub::copySpectrumBins (juce::Array<float>& dest,
                                    SpectrumSource src,
                                    double& outBinHz)
{
    const double cachedSr = cachedSampleRate.load (std::memory_order_relaxed);
    const double sr       = (cachedSr > 0.0) ? cachedSr : 48000.0;

    thread_local std::array<float, kMaxMainFftBins> binSnapshot {};
    int n = 0;
    int fftN = 0;
    {
        const juce::SpinLock::ScopedLockType sl (specLock);

        const std::vector<float>* source = &magData;
        switch (src)
        {
            case SpectrumSource::side:  source = &magDataS; break;
            case SpectrumSource::left:  source = &magDataL; break;
            case SpectrumSource::right: source = &magDataR; break;
            case SpectrumSource::mid:
            default:                    source = &magData;  break;
        }

        n    = juce::jlimit (0, kMaxMainFftBins, publishedBins);
        fftN = publishedFftSize;
        if (n > 0)
            std::memcpy (binSnapshot.data(), source->data(), sizeof (float) * (size_t) n);
    }

    dest.resize (n);
    if (n > 0)
        std::memcpy (dest.getRawDataPointer(), binSnapshot.data(), sizeof (float) * (size_t) n);

    outBinHz = (fftN > 0) ? (sr / (double) fftN) : ((n > 0) ? sr / (2.0 * (double) n) : 0.0);
}

// ==========================================================
// 重分配谱图（频率重分配）—— 相位差法估计瞬时频率
//
//   原理（重分配谱图的相位差实现，phase-vocoder 风格）：
//     STFT 每个 bin 的"能量质心"并不在 bin 中心频率，而在"瞬时频率"
//       ω̂_k = ω_k + Δφ_k / hopTime
//     其中 Δφ_k = arg(X_k · conj(X_prev,k)) 是相邻帧的相位差。
//     把 |X_k|² 从 bin 中心 ω_k 搬到瞬时频率 ω̂_k，就能把因频谱泄漏
//     而扩散的能量重新"凝聚"到真实频率上 —— 视觉上从"脏热点"变成"粒子"。
//
//   v2.9.6 单路化：主路 75% overlap（hop = size/4）。相位差法的
//   "无折叠范围"是 |Δf| ≤ fs/(2·hop) = 2·binHz —— 恒为 ±2 bin，
//   覆盖 Hann 主瓣，任何 size 档位下都能干净收束、无折叠伪影
//   （旧版主路非重叠只有 ±0.5 bin，主瓣边缘 bin 全折叠成伪影线）。
//
//   折叠伪影的去除（关键！无此过滤则正弦波显示为等间隔 fs/hop 的多根线）：
//     无折叠范围之外的 bin，Δφ 被 atan2 折叠，散射到 f ± n·(fs/hop) 的
//     镜像位置。真实单频成分主瓣内相邻 bin 的瞬时频率"一致"（都指向
//     同一频率），折叠 bin 的瞬时频率与邻居"跳变" —— 这正是重分配谱图
//     标准的相干性过滤（coherence test）。再配合帧内相对门限压掉
//     旁瓣折叠组，正弦波才能收束成一根线。
// ==========================================================
void AnalyserHub::getSpectrumReassignedBlended (juce::Array<float>& dest,
                                                int   numPoints,
                                                float fMin,
                                                float fMax,
                                                y2k::fscale::Scale scale)
{
    numPoints = juce::jmax (2, numPoints);
    dest.resize (numPoints);
    auto* outData = dest.getRawDataPointer();
    std::fill (outData, outData + numPoints, 0.0f);

    const double cachedSr = cachedSampleRate.load (std::memory_order_relaxed);
    const double sr       = (cachedSr > 0.0) ? cachedSr : 48000.0;
    const double nyquist  = sr * 0.5;

    const double fLo = juce::jmax (1.0, static_cast<double> (fMin));
    const double fHi = juce::jmin (nyquist, static_cast<double> (fMax));
    if (fHi <= fLo) return;

    // 定长 thread_local 快照：在 specLock 内与 publishedFftSize / publishedHop 原子同代读取，
    //   避免并发切换 FFT 尺寸时新旧帧尺寸错配导致重分配频率漂移，且锁内零堆操作。
    thread_local std::array<float, kMaxMainFftBins> reSnap {}, imSnap {}, preSnap {}, pimSnap {}, fhat {}, mag2 {};
    int    nBins      = 0;
    int    snapFftN   = 0;
    int    snapHop    = 0;
    bool   validPrev  = false;
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        nBins     = juce::jlimit (0, kMaxMainFftBins, publishedBins);
        snapFftN  = publishedFftSize;
        snapHop   = publishedHop;
        validPrev = publishedHasPrevSpecFrame;
        if (nBins > 0)
        {
            const size_t bytes = sizeof (float) * (size_t) nBins;
            std::memcpy (reSnap.data(),  specRe.data(),     bytes);
            std::memcpy (imSnap.data(),  specIm.data(),     bytes);
            std::memcpy (preSnap.data(), prevSpecRe.data(), bytes);
            std::memcpy (pimSnap.data(), prevSpecIm.data(), bytes);
        }
    }

    if (nBins <= 1 || snapFftN <= 0 || snapHop <= 0)
        return;

    const double hopSamples = static_cast<double> (snapHop);
    const double fftN       = static_cast<double> (snapFftN);
    const double binHz      = sr / fftN;
    const double dphiToHz   = sr / (juce::MathConstants<double>::twoPi * hopSamples);

    // 绝对能量阈值：对应约 -90 dBFS（与 UI 显示下限 minDb 一致）
    constexpr float kMag2Threshold = 1.0e-9f;
    // 帧内相对门限：比本帧最强 bin 低 30dB 以上的不散射。
    //   作用：压掉旁瓣的"折叠镜像组"（相邻旁瓣 bin 常折叠到同一镜像位置，
    //   单靠相干过滤拦不住）。对复音/音乐 = Sharp 模式动态范围 30dB，
    //   更弱的成分看 Classic。
    constexpr float kRelMag2FloorDb = 30.0f;

    // ---- Pass 1：逐 bin 瞬时频率 + 能量 ----
    float maxMag2 = 0.0f;
    for (int k = 0; k < nBins; ++k)
    {
        const float re   = reSnap[static_cast<size_t> (k)];
        const float im   = imSnap[static_cast<size_t> (k)];
        const float m2   = re * re + im * im;
        mag2[static_cast<size_t> (k)] = m2;

        if (m2 < kMag2Threshold)
        {
            fhat[static_cast<size_t> (k)] = static_cast<float> (static_cast<double> (k) * binHz);
            continue;
        }
        if (m2 > maxMag2) maxMag2 = m2;

        const float pre = preSnap[static_cast<size_t> (k)];
        const float pim = pimSnap[static_cast<size_t> (k)];
        const float pm2 = pre * pre + pim * pim;
        if (! validPrev || ! std::isfinite (pm2) || pm2 < 1.0e-12f)
        {
            fhat[static_cast<size_t> (k)] = static_cast<float> (static_cast<double> (k) * binHz);
            continue;
        }

        // 相位差（含 heterodyne 修正）：
        //   Δφ = princarg( arg(X_cur·conj(X_prev)) − 2π·k·hop/N )
        //   其中 −2π·k·hop/N 是"bin k 固有频率 f_k 在 hop 样本内的自然相位
        //   推进"。JUCE 的 FFT 是切片式（窗口固定、帧信号为 x[n+t] 切片），
        //   其相邻帧相位差 = 2π·f0·hop/fs 与 bin 无关、且对任何
        //   f0 > fs/(2·hop) 全部折叠；必须减去这个固有推进项，才能得到真正
        //   的瞬时频率偏移（标准 phase-vocoder / Fitz-Haken 公式）。漏掉它
        //   会导致 f̂ 全部错误 → 相干过滤把一切拒掉（频谱全空）。
        const double expectedPhase = juce::MathConstants<double>::twoPi
                                   * static_cast<double> (k) * hopSamples
                                   / fftN;
        double dphi = static_cast<double> (std::atan2 (im * pre - re * pim, re * pre + im * pim))
                    - expectedPhase;
        dphi = std::atan2 (std::sin (dphi), std::cos (dphi));   // princarg 折叠到 [-π, π]

        // 瞬时频率：f̂ = f_k + Δφ · fs/(2π·hop)
        fhat[static_cast<size_t> (k)] = static_cast<float> (
            static_cast<double> (k) * binHz + dphi * dphiToHz);
    }

    // 帧内相对门限（-30dB，能量域）
    const float relMag2Floor = juce::jmax (kMag2Threshold,
        maxMag2 * std::pow (10.0f, -kRelMag2FloorDb / 10.0f));

    // ---- Pass 2：相干性过滤 + 散射 ----
    //   真实成分主瓣内相邻 bin 的 f̂ 一致；折叠/噪声 bin 的 f̂ 与邻居跳变。
    //   相干判定：与左或右任一邻居的 f̂ 差 ≤ 1 个 bin 宽即认为相干。
    for (int k = 0; k < nBins; ++k)
    {
        const float m2 = mag2[static_cast<size_t> (k)];
        if (m2 < relMag2Floor) continue;

        const float fk = fhat[static_cast<size_t> (k)];
        bool coherent = false;
        if (k > 0
            && std::fabs (fk - fhat[static_cast<size_t> (k - 1)]) <= binHz)
            coherent = true;
        if (! coherent && k < nBins - 1
            && std::fabs (fk - fhat[static_cast<size_t> (k + 1)]) <= binHz)
            coherent = true;
        if (! coherent) continue;   // 折叠/噪声 bin：弃

        // 落到对应对数行（clamp 到 [fLo, fHi]）
        //   dest 顺序与 getSpectrumMagnitudesBlended 一致：index 0=低频 → 末尾=高频
        const double f   = juce::jlimit (fLo, fHi, static_cast<double> (fk));
        const double t   = y2k::fscale::toUnit (scale, f, fLo, fHi);   // 0=低频, 1=高频
        const int    row = static_cast<int> (std::round (t * static_cast<double> (numPoints - 1)));
        const int    rr  = juce::jlimit (0, numPoints - 1, row);

        // 能量累加：凝聚到同一行的多个 bin 求和
        outData[rr] += m2;
    }

    // 能量 → 幅度（与 Classic 幅度同量纲，UI 的 dB 映射无需改）
    for (int i = 0; i < numPoints; ++i)
        outData[i] = std::sqrt (juce::jmax (0.0f, outData[i]));
}

// ==========================================================
// 重分配谱峰（Spectrum Sharper 模式）—— 乐音收束成谱线
//
//   相位差重分配（与 Sharp 谱图同公式）→ 逐 bin 瞬时频率 f̂_k 与能量 m2_k；
//   门限过滤后，把"瞬时频率与邻居相干（Δf̂ ≤ binHz）"的连续 bin 聚合成
//   谱峰段 —— 每段即一根乐音谱线（含基频与谐波），频率取段内能量加权
//   平均（亚 bin 精度），幅度取段内凝聚能量开方。
// ==========================================================
void AnalyserHub::getSpectrumReassignedPeaks (std::vector<ReassignedPeak>& out,
                                              float fMinHz,
                                              float fMaxHz,
                                              int   maxPeaks)
{
    out.clear();
    if (maxPeaks <= 0)
        return;

    const double cachedSr = cachedSampleRate.load (std::memory_order_relaxed);
    const double sr       = (cachedSr > 0.0) ? cachedSr : 48000.0;
    const double nyquist  = sr * 0.5;

    const double fLo = juce::jmax (1.0, static_cast<double> (fMinHz));
    const double fHi = juce::jmin (nyquist, static_cast<double> (fMaxHz));
    if (fHi <= fLo)
        return;

    // 定长 thread_local 快照：specLock 内原子同代读取 publishedFftSize / publishedHop / 复频谱帧对，零锁内堆操作
    thread_local std::array<float, kMaxMainFftBins> reSnap {}, imSnap {}, preSnap {}, pimSnap {}, fhat {}, mag2 {};
    int  nBins     = 0;
    int  snapFftN  = 0;
    int  snapHop   = 0;
    bool validPrev = false;
    {
        const juce::SpinLock::ScopedLockType sl (specLock);
        nBins     = juce::jlimit (0, kMaxMainFftBins, publishedBins);
        snapFftN  = publishedFftSize;
        snapHop   = publishedHop;
        validPrev = publishedHasPrevSpecFrame;
        if (nBins > 0)
        {
            const size_t bytes = sizeof (float) * (size_t) nBins;
            std::memcpy (reSnap.data(),  specRe.data(),     bytes);
            std::memcpy (imSnap.data(),  specIm.data(),     bytes);
            std::memcpy (preSnap.data(), prevSpecRe.data(), bytes);
            std::memcpy (pimSnap.data(), prevSpecIm.data(), bytes);
        }
    }

    if (nBins <= 1 || snapFftN <= 0 || snapHop <= 0)
        return;

    const double hopSamples = static_cast<double> (snapHop);
    const double fftN       = static_cast<double> (snapFftN);
    const double binHz      = sr / fftN;
    const double dphiToHz   = sr / (juce::MathConstants<double>::twoPi * hopSamples);

    // ---- Pass 1：逐 bin 瞬时频率 + 能量 ----
    // 绝对能量阈值：约 -90 dBFS（与 Sharp 谱图一致）
    constexpr float kMag2Threshold = 1.0e-9f;
    float maxMag2 = 0.0f;
    for (int k = 0; k < nBins; ++k)
    {
        const float re = reSnap[static_cast<size_t> (k)];
        const float im = imSnap[static_cast<size_t> (k)];
        const float m2 = re * re + im * im;
        mag2[static_cast<size_t> (k)] = m2;

        if (m2 < kMag2Threshold)
        {
            fhat[static_cast<size_t> (k)] = static_cast<float> (static_cast<double> (k) * binHz);
            continue;
        }
        if (m2 > maxMag2) maxMag2 = m2;

        const float pre = preSnap[static_cast<size_t> (k)];
        const float pim = pimSnap[static_cast<size_t> (k)];
        const float pm2 = pre * pre + pim * pim;
        if (! validPrev || ! std::isfinite (pm2) || pm2 < 1.0e-12f)
        {
            fhat[static_cast<size_t> (k)] = static_cast<float> (static_cast<double> (k) * binHz);
            continue;
        }

        // heterodyne 修正后的相位差 → 瞬时频率（Fitz-Haken 公式）
        const double expectedPhase = juce::MathConstants<double>::twoPi
                                   * static_cast<double> (k) * hopSamples / fftN;
        double dphi = static_cast<double> (std::atan2 (im * pre - re * pim, re * pre + im * pim))
                    - expectedPhase;
        dphi = std::atan2 (std::sin (dphi), std::cos (dphi));
        fhat[static_cast<size_t> (k)] = static_cast<float> (
            static_cast<double> (k) * binHz + dphi * dphiToHz);
    }

    // 帧内相对门限：比最强 bin 低 24dB 以上不参与。
    //   反馈修订：原 30dB 过宽，弱泛音/噪声段大量进入谱线列表；
    //   收紧到 24dB 后只保留真正显著的音乐成分。
    const float relFloor = juce::jmax (kMag2Threshold,
        maxMag2 * std::pow (10.0f, -24.0f / 10.0f));

    // ---- Pass 2：相干段聚合（相邻 bin 的 f̂ 差 ≤ binHz 视为同一谱线）----
    //   一根稳态正弦在 Hann 主瓣内 2~3 个 bin 都超门限且 f̂ 一致 → 聚成一段。
    //   段内频率取能量加权平均（亚 bin 精度、抗旁瓣抖动）。
    struct Seg
    {
        double fSum = 0.0;
        double wSum = 0.0;
        float  energy = 0.0f;
        int    bins   = 0;
    };
    thread_local std::vector<Seg> segs;
    segs.clear();

    for (int k = 0; k < nBins; ++k)
    {
        const float m2 = mag2[static_cast<size_t> (k)];
        if (m2 < relFloor)
            continue;

        const double fk = static_cast<double> (fhat[static_cast<size_t> (k)]);
        if (k > 0 && ! segs.empty()
            && std::fabs (fk - static_cast<double> (fhat[static_cast<size_t> (k - 1)])) <= binHz)
        {
            Seg& s = segs.back();
            s.fSum += fk * m2;
            s.wSum += m2;
            s.energy += m2;
            ++s.bins;
        }
        else
        {
            segs.push_back ({ fk * m2, (double) m2, m2, 1 });
        }
    }

    // ---- Pass 3：段 → 谱峰（过滤频段 + 按能量排序取 top）----
    //   反馈修订（门限拉高）：
    //     · 孤立单 bin 段（噪声/旁瓣毛刺）丢弃，除非能量显著（≥4×相对门限）；
    //     · 绝对幅度下限 ≈ -74 dBFS，压掉纯噪声段。
    thread_local std::vector<ReassignedPeak> candidates;
    candidates.clear();

    for (const auto& s : segs)
    {
        if (s.energy <= 0.0f || s.wSum <= 0.0)
            continue;
        if (s.bins < 2 && s.energy < relFloor * 4.0f)
            continue;

        const double f = s.fSum / s.wSum;
        if (! std::isfinite (f) || f < fLo || f > fHi)
            continue;

        const float mag = std::sqrt (s.energy);
        if (! std::isfinite (mag) || mag < 1.0e-4f)
            continue;

        ReassignedPeak p;
        p.freqHz = f;
        p.mag    = mag;
        candidates.push_back (p);
    }

    std::sort (candidates.begin(), candidates.end(),
               [] (const ReassignedPeak& a, const ReassignedPeak& b)
               {
                   return a.mag > b.mag;
               });

    const int nOut = juce::jmin (maxPeaks, (int) candidates.size());
    out.reserve ((size_t) nOut);
    for (int i = 0; i < nOut; ++i)
        out.push_back (candidates[(size_t) i]);
}

// ==========================================================
// 响度快照
// ==========================================================
LoudnessMeter::Snapshot AnalyserHub::getLoudnessSnapshot()
{
    return loudnessMeter.getSnapshot();
}

void AnalyserHub::resetLoudness() noexcept
{
    loudnessMeter.reset();
}

// ==========================================================
// 相位相关快照
// ==========================================================
PhaseCorrelator::Snapshot AnalyserHub::getPhaseSnapshot()
{
    return phaseCorrelator.getSnapshot();
}

// ==========================================================
// 动态范围快照
// ==========================================================
DynamicRangeMeter::Snapshot AnalyserHub::getDynamicsSnapshot()
{
    return dynamicsMeter.getSnapshot();
}

// ==========================================================
// 节拍 / 调性（v3.1）
// ==========================================================
y2k::music::Result AnalyserHub::getMusicAnalysisResult() const
{
    return musicEngine.getResult();
}

void AnalyserHub::resetMusicAnalysis() noexcept
{
    musicEngine.reset();
}

// ==========================================================
// Phase E —— 性能计数
// ==========================================================
AnalyserHub::PerfCounters AnalyserHub::getPerfCounters() const noexcept
{
    PerfCounters out;
    const auto pc = perfPushCount.load (std::memory_order_relaxed);
    const auto pt = perfPushTotalUs.load(std::memory_order_relaxed);
    const auto pm = perfPushMaxUs.load (std::memory_order_relaxed);
    const auto sc = perfSnapCount.load (std::memory_order_relaxed);
    const auto st = perfSnapTotalUs.load(std::memory_order_relaxed);

    out.pushCount = pc;
    out.snapCount = sc;
    out.avgPushUs = (pc > 0) ? static_cast<double> (pt) / static_cast<double> (pc) : 0.0;
    out.avgSnapUs = (sc > 0) ? static_cast<double> (st) / static_cast<double> (sc) : 0.0;
    out.maxPushUs = static_cast<double> (pm);
    return out;
}

void AnalyserHub::resetPerfCounters() noexcept
{
    perfPushCount  .store(0, std::memory_order_relaxed);
    perfPushTotalUs.store(0, std::memory_order_relaxed);
    perfPushMaxUs  .store(0, std::memory_order_relaxed);
    perfSnapCount  .store(0, std::memory_order_relaxed);
    perfSnapTotalUs.store(0, std::memory_order_relaxed);
}

// ==========================================================
// Phase F —— FrameDispatcher 对外 API
// ==========================================================
void AnalyserHub::addFrameListener (FrameListener* listener)
{
    if (listener == nullptr) return;
    const juce::ScopedLock sl (frameListenersLock);
    // 去重
    for (auto* l : frameListeners)
        if (l == listener) return;
    frameListeners.push_back (listener);
    frameListenersReserved = juce::jmax (frameListenersReserved, static_cast<int> (frameListeners.size()));
}

void AnalyserHub::removeFrameListener (FrameListener* listener)
{
    if (listener == nullptr) return;
    const juce::ScopedLock sl (frameListenersLock);
    for (auto it = frameListeners.begin(); it != frameListeners.end(); ++it)
    {
        if (*it == listener)
        {
            frameListeners.erase (it);
            // 容量下降到一半以下再缩水位，避免抖动；reserve 仍归 vector 管。
            if (static_cast<int> (frameListeners.size()) < frameListenersReserved / 2)
                frameListenersReserved = static_cast<int> (frameListeners.size());
            return;
        }
    }
}

std::shared_ptr<const AnalyserHub::FrameSnapshot> AnalyserHub::getLatestFrame() const noexcept
{
    const juce::SpinLock::ScopedLockType sl (latestFrameLock);
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().recordEvent(
        y2k::perf::FunctionId::dataGetLatestFrame,
        y2k::perf::Partition::dataCommunication,
        y2k::perf::ThreadRole::unknown,
        1);
#endif
    return latestFrame; // 返回共享副本，调用方可自由持有
}

void AnalyserHub::startFrameDispatcher (int hz)
{
    // 必须在 UI 线程（juce::Timer 要求）
    if (frameDispatcher == nullptr)
        return;

    // 限定合理范围，相同频率直接 return 避免重复 startTimerHz 抖动。
    const int safeHz = juce::jlimit (8, 120, hz);
    const int curHz  = currentFrameDispatcherHz.load (std::memory_order_relaxed);
    if (curHz == safeHz)
        return;

    currentFrameDispatcherHz.store (safeHz, std::memory_order_relaxed);

    // 外部 vblank 时钟接管期间只记录目标频率（供回退时使用），不启动 Timer
    if (! externalFrameClock)
        frameDispatcher->startTimerHz (safeHz);

    y2k::diag::setChannelActive (y2k::diag::Channel::Dispatch, true);
}

void AnalyserHub::stopFrameDispatcher()
{
    if (frameDispatcher != nullptr)
        frameDispatcher->stopTimer();
    currentFrameDispatcherHz.store (0, std::memory_order_relaxed);
    externalFrameClock = false;
    y2k::diag::setChannelActive (y2k::diag::Channel::Dispatch, false);
}

void AnalyserHub::setExternalFrameClock (bool shouldUseExternalClock)
{
    if (frameDispatcher == nullptr || externalFrameClock == shouldUseExternalClock)
        return;

    externalFrameClock = shouldUseExternalClock;

    if (externalFrameClock)
    {
        frameDispatcher->stopTimer();
    }
    else
    {
        const int hz = currentFrameDispatcherHz.load (std::memory_order_relaxed);
        if (hz > 0)
            frameDispatcher->startTimerHz (hz);
    }
}

void AnalyserHub::dispatchFrameNow (double timestampSec)
{
    if (frameDispatcher == nullptr)
        return;

    frameDispatcher->dispatch (timestampSec >= 0.0 ? timestampSec
                                                   : juce::Time::getMillisecondCounterHiRes() * 0.001);
}
