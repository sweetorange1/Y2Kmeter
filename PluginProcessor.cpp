#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/perf/PerformanceCounterSystem.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/palette/ThemeLibrary.h"
#include <thread>

// macOS Standalone 专属：音频转储调试器（Windows 构建下此头文件不被编译，
// 且 CMakeLists 中 AudioDumpRecorder.cpp 仅在 APPLE 分支加入 target_sources）
#if JUCE_MAC
 #include "source/standalone/AudioDumpRecorder.h"
#endif

namespace
{
std::atomic<int> gLiveProcessorInstances { 0 };

inline float clampGainDb (float db) noexcept
{
    if (! std::isfinite (db))
        return 0.0f;
    return juce::jlimit (-10.0f, 36.0f, db);
}
}

// ==========================================================
// Y2KmeterAudioProcessor
// ==========================================================
Y2KmeterAudioProcessor::Y2KmeterAudioProcessor()
    : juce::AudioProcessor(BusesProperties()
#if ! JucePlugin_IsMidiEffect
#if ! JucePlugin_IsSynth
        .withInput ("Input",  juce::AudioChannelSet::stereo(), true)
#endif
        .withOutput("Output", juce::AudioChannelSet::stereo(), true)
#endif
    ),
      analyserHub(std::make_unique<AnalyserHub>())
{
    gLiveProcessorInstances.fetch_add (1, std::memory_order_acq_rel);
    analyserHub->setStandalonePreviewMode (wrapperType == wrapperType_Standalone);

    // P01：插件遥测绝不在 AudioProcessor 构造期（DAW 后台插件扫描阶段）触发；
    //   仅当用户实际打开插件界面（PluginEditor 构造）时，由 Editor 作用域独占的
    //   PluginTelemetrySession 按 .telemetry 中的 lastPluginPingUtcDay 每日最多安全上报 1 次。

    // 创建宿主自动化参数树（milkdrop-only 与完整版插件共用）。
    // APVTS 构造函数内部会 addParameterGroup 到 *this，宿主即可枚举并自动化；
    // Standalone 无宿主枚举，但参数树仍用于完整版插件添加 Milkdrop 模块后的
    // 参数持久化（auto 状态 / 预设索引等），无副作用。
    apvts = std::make_unique<juce::AudioProcessorValueTreeState>(
        *this, nullptr, "Y2KmeterMilkdropParams", MilkdropParams::createLayout());
}

Y2KmeterAudioProcessor::~Y2KmeterAudioProcessor()
{
    if (gLiveProcessorInstances.fetch_sub (1, std::memory_order_acq_rel) == 1)
    {
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().shutdown();
#endif
    }
}

bool Y2KmeterAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
#if JucePlugin_IsMidiEffect
    juce::ignoreUnused(layouts);
    return true;
#else
    if (layouts.getMainOutputChannelSet() == juce::AudioChannelSet::disabled())
        return false;

#if ! JucePlugin_IsSynth
    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;
#endif

    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
#endif
}

void Y2KmeterAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    hostPlayheadPpqInitialized     = false;
    hostPlayheadLastPlayingPpqInit = false;
    hostPlayheadLastPlayingPpq     = 0.0;
    hostPlayheadHasPublished_      = false;
    hostPlayheadLastPublished_     = {};

    analyserHub->prepare(sampleRate, samplesPerBlock);

    // CPU 占用率测量器：重置每个 block 的目标时长（= samplesPerBlock / sampleRate）
    // loadMeasurer 内部会用 start/stop 测出实际耗时 / 目标时长，得出占比。
    loadMeasurer.reset(sampleRate, samplesPerBlock);

    // P2-2：音频线程分析增益临时缓冲按 >=16384 帧上限预分配，
    //   即使宿主在 prepareToPlay(512) 后突发喂入 4096/8192 超大音频块也零堆重分配。
    const int cap = juce::jmax (16384, samplesPerBlock);
    analysisGainBufferStereo.setSize (2, cap, /*keepExistingContent=*/ false,
                                      /*clearExtraSpace=*/ false,
                                      /*avoidReallocating=*/ false);
    if (analysisGainBufferMonoCapacity < cap)
    {
        analysisGainBufferMono.allocate ((size_t) cap, false);
        analysisGainBufferMonoCapacity = cap;
    }
}

void Y2KmeterAudioProcessor::releaseResources() {}

void Y2KmeterAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                          juce::MidiBuffer&)
{
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().markCurrentThreadRole(y2k::perf::ThreadRole::audio, "Audio-ProcessBlock");
    y2k::perf::ScopedPerfTimer perfTimer(y2k::perf::FunctionId::processBlockTotal,
                                         y2k::perf::Partition::audioAnalysis,
                                         y2k::perf::ThreadRole::audio);
#endif

    // CPU 负载采样：包住整个 processBlock 的有效工作范围。
    // AudioProcessLoadMeasurer 是无锁的，安全在音频线程调用。
    juce::AudioProcessLoadMeasurer::ScopedTimer loadScope (loadMeasurer,
                                                           buffer.getNumSamples());

    juce::ScopedNoDenormals noDenormals;

    // ------------------------------------------------------------------
    // 宿主播放位置无锁顺序锁快照（供 Milkdrop BPM 同步与 TrackCard 精准小节号读取）。
    //   · 必须在音频线程（processBlock）里调用 getPlayHead()，其它线程调用 UB；
    //   · 8 个字段通过单次 Seqlock 事务原子发布，UI 线程绝不会在小节切换或变拍瞬间
    //     读到“新 barCount + 旧 ppqPosition”的撕裂快照；
    //   · Standalone 形态 getPlayHead() 返回 nullptr → 仅当之前为 valid 时发一次 invalid。
    // ------------------------------------------------------------------
    {
        HostPlayheadSnapshot nextPh;
        bool hasPpq = false;
        if (auto* ph = getPlayHead())
        {
            if (const auto pos = ph->getPosition())
            {
                nextPh.valid     = true;
                nextPh.isPlaying = pos->getIsPlaying();

                if (const auto bpm = pos->getBpm(); bpm.hasValue() && std::isfinite (*bpm))
                    nextPh.bpm = *bpm;

                if (const auto ts = pos->getTimeSignature())
                {
                    nextPh.timeSigNumerator   = ts->numerator   > 0 ? ts->numerator   : 4;
                    nextPh.timeSigDenominator = ts->denominator > 0 ? ts->denominator : 4;
                }

                if (const auto lastBar = pos->getPpqPositionOfLastBarStart(); lastBar.hasValue() && std::isfinite (*lastBar))
                    nextPh.ppqPositionOfLastBarStart = *lastBar;

                if (const auto bar = pos->getBarCount(); bar.hasValue() && *bar >= 0)
                    nextPh.barCount = *bar;

                if (const auto ppq = pos->getPpqPosition(); ppq.hasValue() && std::isfinite (*ppq))
                {
                    // 宿主"重置播放"跟随：
                    //   1) 播放中 ppq 显著回退（transport 跳回开头 / 循环折返）；
                    //   2) 「停止 → 在停止态回拖时间线 → <2s 内重新播放」：停止期间宿主会持续上报新的小 ppq，
                    //      因此单独维护 hostPlayheadLastPlayingPpq 对比上次播放位置，并在停止态向后跳跃时同步置位。
                    const double p = *ppq;
                    if (nextPh.isPlaying)
                    {
                        if (hostPlayheadLastPlayingPpqInit && p < hostPlayheadLastPlayingPpq - 1.0)
                            pendingLoudnessReset.store (true, std::memory_order_relaxed);

                        hostPlayheadLastPlayingPpq     = p;
                        hostPlayheadLastPlayingPpqInit = true;
                    }
                    else if (hostPlayheadPpqInitialized && p < hostPlayheadPrevPpq_ - 1.0)
                    {
                        pendingLoudnessReset.store (true, std::memory_order_relaxed);
                    }

                    hasPpq = true;
                    nextPh.ppqPosition         = p;
                    hostPlayheadPrevPpq_       = p;
                    hostPlayheadPpqInitialized = true;
                }
                else
                {
                    hostPlayheadPrevPpq_       = 0.0;
                    hostPlayheadPpqInitialized = false;
                }
            }
        }

        auto playheadEquals = [] (const HostPlayheadSnapshot& a, const HostPlayheadSnapshot& b) noexcept
        {
            return a.valid == b.valid
                && a.isPlaying == b.isPlaying
                && a.timeSigNumerator == b.timeSigNumerator
                && a.timeSigDenominator == b.timeSigDenominator
                && a.barCount == b.barCount
                && a.bpm == b.bpm
                && a.ppqPosition == b.ppqPosition
                && a.ppqPositionOfLastBarStart == b.ppqPositionOfLastBarStart;
        };

        if (analyserHub != nullptr && wrapperType != wrapperType_Standalone)
            analyserHub->lab.clock(nextPh.bpm,nextPh.ppqPosition,nextPh.timeSigNumerator,
                                   nextPh.timeSigDenominator,nextPh.valid && nextPh.isPlaying,hasPpq);
        if (nextPh.valid || hostPlayheadLastPublishedValid_)
        {
            if (! hostPlayheadHasPublished_ || ! playheadEquals (nextPh, hostPlayheadLastPublished_))
            {
                publishHostPlayheadSnapshot (nextPh);
                hostPlayheadLastPublished_ = nextPh;
                hostPlayheadHasPublished_  = true;
            }
            hostPlayheadLastPublishedValid_ = nextPh.valid;
        }
    }

    // 前置增益变化后，在音频线程安全重置 loudness（含 LUFS-I 积分）
    consumePendingLoudnessReset();

    const int numSamples = buffer.getNumSamples();
    const int bufChans   = buffer.getNumChannels();
    const int totalIn    = juce::jmin (getTotalNumInputChannels(),  bufChans);
    const int totalOut   = juce::jmin (getTotalNumOutputChannels(), bufChans);

    if (numSamples <= 0)
        return;

    // ------------------------------------------------------------------
    // macOS Standalone 调试采样：当 Y2KM_AUDIO_DUMP 系列环境变量开启时，
    // 把当前 block 的输入通道复制一份落盘。仅编入 macOS 构建，
    // Windows 下该整段不参与编译，零运行时开销与风险。
    // ------------------------------------------------------------------
#if JUCE_MAC
    if (wrapperType == wrapperType_Standalone)
    {
        auto& dump = AudioDumpRecorder::instance();
        if (dump.isEnabled())
        {
            const float* L = (totalIn >= 1 ? buffer.getReadPointer (0) : nullptr);
            const float* R = (totalIn >= 2 ? buffer.getReadPointer (1) : L);
            if (L != nullptr && R != nullptr)
                dump.push (AudioDumpRecorder::Route::microphone,
                           L,
                           R,
                           buffer.getNumSamples(),
                           getSampleRate());
        }
    }
#endif

    // ------------------------------------------------------------------
    // 0.5) 录音机：推送 **pre-gain 原始输入**
    //   · 用户调整的 analysisInputGain 不参与录音 → 文件与输入软件的声音完全一致；
    //   · 必须放在 analysisActive 判断之外：界面不可见时录音仍要继续；
    //   · 未在录音时 pushRaw() 内部只做一次原子读后立即返回。
    // ------------------------------------------------------------------
    {
        auto& recorder = analyserHub->getRecorder();

        if (totalIn >= 2)
            recorder.pushRaw (buffer.getReadPointer (0),
                              buffer.getReadPointer (1),
                              numSamples,
                              getSampleRate());
        else if (totalIn == 1)
            recorder.pushRaw (buffer.getReadPointer (0),
                              buffer.getReadPointer (0),
                              numSamples,
                              getSampleRate());
    }

    // 1) 先采分析：UI 不可见时跳过
    if (analysisActive.load(std::memory_order_relaxed))
    {
        if (totalIn >= 2)
        {
            const float gainLin = analysisInputGainLin.load (std::memory_order_relaxed);

            if (std::abs (gainLin - 1.0f) < 0.0001f)
            {
                // 真正的立体声
                analyserHub->pushStereo(buffer.getReadPointer(0),
                                        buffer.getReadPointer(1),
                                        numSamples);
            }
            else
            {
                // 单趟 SIMD 乘法（FloatVectorOperations::multiply）+ 定长预分配缓冲分块处理：
                //   即使遇到 65536 超大突发块也 100% 零音频线程堆分配，且省去 copyFrom+applyGain 双重读写带宽。
                const int cap = juce::jmax (1, analysisGainBufferStereo.getNumSamples());
                const float* srcL = buffer.getReadPointer (0);
                const float* srcR = buffer.getReadPointer (1);
                float* dstL = analysisGainBufferStereo.getWritePointer (0);
                float* dstR = analysisGainBufferStereo.getWritePointer (1);

                for (int offset = 0; offset < numSamples; offset += cap)
                {
                    const int chunk = juce::jmin (cap, numSamples - offset);
                    juce::FloatVectorOperations::multiply (dstL, srcL + offset, gainLin, chunk);
                    juce::FloatVectorOperations::multiply (dstR, srcR + offset, gainLin, chunk);
                    analyserHub->pushStereo (dstL, dstR, chunk);
                }
            }
        }
        else if (totalIn == 1)
        {
            const float gainLin = analysisInputGainLin.load (std::memory_order_relaxed);

            if (std::abs (gainLin - 1.0f) < 0.0001f)
            {
                // Mono 降级：L/R 使用同一指针，显式传 numChannels = 1 防止 LUFS +3.01 dB
                analyserHub->pushStereo(buffer.getReadPointer(0),
                                        buffer.getReadPointer(0),
                                        numSamples, /*numChannels=*/1);
            }
            else
            {
                const int cap = juce::jmax (1, analysisGainBufferMonoCapacity);
                const auto* src = buffer.getReadPointer (0);
                auto* dst = analysisGainBufferMono.get();
                if (dst != nullptr)
                {
                    for (int offset = 0; offset < numSamples; offset += cap)
                    {
                        const int chunk = juce::jmin (cap, numSamples - offset);
                        juce::FloatVectorOperations::multiply (dst, src + offset, gainLin, chunk);
                        analyserHub->pushStereo (dst, dst, chunk, /*numChannels=*/1);
                    }
                }
            }
        }
    }

    // 2) 输出处理（分 wrapper 区分）：
    //   · Standalone：清零输出。
    //     原因是我们在 Standalone 外壳里通过 WASAPI loopback 抓取"系统输出"做分析，
    //     若此时 processBlock 又把缓冲回写到声卡输出，会形成"系统输出 → 我们采 →
    //     我们又写回输出 → 下一帧又采到自己写入的回环"的反馈循环。
    //     同时 Standalone 壳本就是"纯分析工具"，输出不该发声。
    //   · VST3 及其它插件格式（wrapperType_VST3 / wrapperType_VST / wrapperType_AU
    //     / wrapperType_AAX / wrapperType_LV2 等）：**原样透传**（输入=输出）。
    //     原因是在 DAW 轨道上本插件被串联时，下游效果 / 监听不能被"吃掉"音频。
    //     分析已经在 step 1 完成，输入缓冲没有被我们动过（pushStereo 只读不写），
    //     因此无需任何操作即可实现完美透传。
    if (wrapperType == wrapperType_Standalone)
    {
        for (int i = 0; i < totalOut; ++i)
            buffer.clear (i, 0, buffer.getNumSamples());
    }
    else if (analyserHub != nullptr && analyserHub->hasActivePianoPreview())
    {
        // 插件模式：在完成 step 1 分析后再把扒谱钢琴键纯正弦波混入宿主监听输出，
        // 既不污染仪表输入分析，也避免额外打开声卡与 DAW 独占 ASIO 冲突。
        analyserHub->renderPianoPreviewAdd (buffer, getSampleRate());
    }
    // else（插件模式且无钢琴按键发声）：保留 buffer 内容不动，输入 = 输出，分析+透传。
}

// ---- 兼容旧接口 ----
AnalyserHub& Y2KmeterAudioProcessor::getAnalyserHub() noexcept
{
    return *analyserHub;
}

void Y2KmeterAudioProcessor::publishHostPlayheadSnapshot (const HostPlayheadSnapshot& snap) noexcept
{
    const uint32_t s = hostPlayheadSeq_.load (std::memory_order_relaxed);
    hostPlayheadSeq_.store (s + 1u, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);

    hostPlayheadValid_.store      (snap.valid,                     std::memory_order_relaxed);
    hostPlayheadPlaying_.store    (snap.isPlaying,                 std::memory_order_relaxed);
    hostPlayheadBpm_.store        (snap.bpm,                       std::memory_order_relaxed);
    hostPlayheadPpq_.store        (snap.ppqPosition,               std::memory_order_relaxed);
    hostPlayheadTsNum_.store      (snap.timeSigNumerator,          std::memory_order_relaxed);
    hostPlayheadTsDen_.store      (snap.timeSigDenominator,        std::memory_order_relaxed);
    hostPlayheadLastBarPpq_.store (snap.ppqPositionOfLastBarStart, std::memory_order_relaxed);
    hostPlayheadBarCount_.store   (snap.barCount,                  std::memory_order_relaxed);

    hostPlayheadSeq_.store (s + 2u, std::memory_order_release);
}

void Y2KmeterAudioProcessor::updateHostPlayheadSnapshotForTest (const HostPlayheadSnapshot& snap) noexcept
{
    publishHostPlayheadSnapshot (snap);
    hostPlayheadLastPublished_      = snap;
    hostPlayheadHasPublished_       = true;
    hostPlayheadLastPublishedValid_ = snap.valid;
}

HostPlayheadSnapshot Y2KmeterAudioProcessor::getHostPlayheadSnapshot() const noexcept
{
    HostPlayheadSnapshot s;
    for (int attempt = 0; ; ++attempt)
    {
        const uint32_t seq1 = hostPlayheadSeq_.load (std::memory_order_acquire);
        if ((seq1 & 1u) != 0u)
        {
            if (attempt >= 32)
                std::this_thread::yield();
            continue;
        }

        s.valid                     = hostPlayheadValid_.load      (std::memory_order_relaxed);
        s.isPlaying                 = hostPlayheadPlaying_.load    (std::memory_order_relaxed);
        s.bpm                       = hostPlayheadBpm_.load        (std::memory_order_relaxed);
        s.ppqPosition               = hostPlayheadPpq_.load        (std::memory_order_relaxed);
        s.timeSigNumerator          = hostPlayheadTsNum_.load      (std::memory_order_relaxed);
        s.timeSigDenominator        = hostPlayheadTsDen_.load      (std::memory_order_relaxed);
        s.ppqPositionOfLastBarStart = hostPlayheadLastBarPpq_.load (std::memory_order_relaxed);
        s.barCount                  = hostPlayheadBarCount_.load   (std::memory_order_relaxed);

        std::atomic_thread_fence (std::memory_order_acquire);
        const uint32_t seq2 = hostPlayheadSeq_.load (std::memory_order_relaxed);
        if (seq1 == seq2)
            return s;

        if (attempt >= 32)
            std::this_thread::yield();
    }
}

juce::String Y2KmeterAudioProcessor::getActiveWorkshopItemId() const
{
    const juce::ScopedLock sl (savedStateXmlLock_);
    return savedActiveWorkshopItemId_;
}

void Y2KmeterAudioProcessor::setActiveWorkshopItemId (const juce::String& id)
{
    auto trimmed = id.trim();
    if (trimmed.startsWithIgnoreCase ("Y2K-WKS://"))
        trimmed = trimmed.substring (10).trim();
    const auto upper = trimmed.toUpperCase();

    juce::String clean;
    if (upper.length() >= 2 && (upper[0] == 'S' || upper[0] == 'W')
        && upper.substring (1).containsOnly ("0123456789"))
    {
        clean = upper.substring (0, 24);
    }
    else
    {
        clean = upper.retainCharacters ("0123456789").substring (0, 16);
    }

    const juce::ScopedLock sl (savedStateXmlLock_);
    savedActiveWorkshopItemId_ = clean;
}

void Y2KmeterAudioProcessor::setAnalysisActive(bool shouldBeActive) noexcept
{
    // A frozen analysis source drops blocks. Close the stream at this boundary
    // so the program meter cannot silently join material across the gap.
    const bool wasActive = analysisActive.exchange(shouldBeActive, std::memory_order_relaxed);
    if (wasActive && ! shouldBeActive && analyserHub != nullptr)
        analyserHub->lab.split();
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().recordEvent(
        y2k::perf::FunctionId::lowFreqThemeOrUiStateChange,
        y2k::perf::Partition::dataCommunication,
        y2k::perf::ThreadRole::unknown,
        1);
#endif
}

bool Y2KmeterAudioProcessor::isAnalysisActive() const noexcept
{
    return analysisActive.load(std::memory_order_relaxed);
}

double Y2KmeterAudioProcessor::getCpuLoad() const noexcept
{
    // JUCE API 返回 [0..1]；非 const 接口 → const_cast 包一下。
    // getLoadAsProportion() 内部读原子变量，线程安全。
    return const_cast<juce::AudioProcessLoadMeasurer&>(loadMeasurer).getLoadAsProportion();
}

void Y2KmeterAudioProcessor::registerLoopbackRenderTime (double millisecondsTaken,
                                                         int   numSamples,
                                                         double sampleRate) noexcept
{
    if (numSamples <= 0 || sampleRate <= 0.0) return;

    // 如果 Standalone 场景下 prepareToPlay 还没被调用（或 sampleRate / blockSize
    // 与 Loopback 实际值不一致），这里懒初始化一次。之后 sampleRate/numSamples
    // 若有变化，registerRenderTime() 内部会自己做 target-ms 归一。
    if (! loopbackMeasurerPrimed
        || std::abs (loopbackLastSampleRate - sampleRate) > 0.5
        || loopbackLastBlockSize != numSamples)
    {
        loadMeasurer.reset (sampleRate, numSamples);
        loopbackLastSampleRate = sampleRate;
        loopbackLastBlockSize  = numSamples;
        loopbackMeasurerPrimed = true;
    }

    loadMeasurer.registerRenderTime (millisecondsTaken, numSamples);
}

void Y2KmeterAudioProcessor::setAnalysisInputGainDb (float db) noexcept
{
    const float clamped = clampGainDb (db);
    const float oldDb   = analysisInputGainDb.load (std::memory_order_relaxed);

    analysisInputGainDb.store (clamped, std::memory_order_relaxed);
    analysisInputGainLin.store (juce::Decibels::decibelsToGain (clamped),
                                std::memory_order_relaxed);

    // 用户修改前置增益时，请求在音频线程重置 Loudness 积分（LUFS-I 自动归零重算）。
    if (std::abs (clamped - oldDb) > 0.0001f) {
        pendingLoudnessReset.store (true, std::memory_order_relaxed);
        if (analyserHub) analyserHub->lab.split();
    }
}

float Y2KmeterAudioProcessor::getAnalysisInputGainDb() const noexcept
{
    return analysisInputGainDb.load (std::memory_order_relaxed);
}

float Y2KmeterAudioProcessor::getAnalysisInputGainLinear() const noexcept
{
    return analysisInputGainLin.load (std::memory_order_relaxed);
}

void Y2KmeterAudioProcessor::consumePendingLoudnessReset() noexcept
{
    if (pendingLoudnessReset.exchange (false, std::memory_order_relaxed))
        analyserHub->resetLoudness();
}

juce::File Y2KmeterAudioProcessor::exportPerfCountersNow()
{
#if Y2K_ENABLE_PERF_COUNTERS
    return y2k::perf::PerformanceCounterSystem::instance().exportNow();
#else
    return {};
#endif
}

void Y2KmeterAudioProcessor::setPerfAutoExportEnabled(bool enabled) noexcept
{
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().setAutoExportEnabled(enabled);
    y2k::perf::PerformanceCounterSystem::instance().recordEvent(
        y2k::perf::FunctionId::lowFreqThemeOrUiStateChange,
        y2k::perf::Partition::dataCommunication,
        y2k::perf::ThreadRole::unknown,
        1);
#else
    juce::ignoreUnused(enabled);
#endif
}

bool Y2KmeterAudioProcessor::isPerfAutoExportEnabled() const noexcept
{
#if Y2K_ENABLE_PERF_COUNTERS
    return y2k::perf::PerformanceCounterSystem::instance().isAutoExportEnabled();
#else
    return false;
#endif
}

double Y2KmeterAudioProcessor::getCurrentSampleRate() const noexcept
{
    return analyserHub->getSampleRate();
}

void Y2KmeterAudioProcessor::getOscilloscopeSnapshot(juce::Array<float>& dest)
{
    juce::Array<float> dummyR;
    analyserHub->getOscilloscopeSnapshot(dest, dummyR);
}

void Y2KmeterAudioProcessor::getSpectrumSnapshot(juce::Array<float>& dest)
{
    analyserHub->getSpectrumSnapshot(dest);
}

// ---- AudioProcessor 标准接口 ----
juce::AudioProcessorEditor* Y2KmeterAudioProcessor::createEditor()
{
    return new Y2KmeterAudioProcessorEditor(*this);
}
bool Y2KmeterAudioProcessor::hasEditor() const { return true; }

const juce::String Y2KmeterAudioProcessor::getName() const
{
#ifdef Y2KMETER_MILKDROP_ONLY
    return "Y2Kmeter_milkdrop";
#else
    return "Y2Kmeter";
#endif
}
bool Y2KmeterAudioProcessor::acceptsMidi() const
{
    return true;   // 接入宿主 MIDI CC / automation（milkdrop-only 与完整版插件一致）
}
bool Y2KmeterAudioProcessor::producesMidi() const { return false; }
bool Y2KmeterAudioProcessor::isMidiEffect() const { return false; }
double Y2KmeterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

int Y2KmeterAudioProcessor::getNumPrograms()    { return 1; }
int Y2KmeterAudioProcessor::getCurrentProgram() { return 0; }
void Y2KmeterAudioProcessor::setCurrentProgram(int) {}
const juce::String Y2KmeterAudioProcessor::getProgramName(int) { return {}; }
void Y2KmeterAudioProcessor::changeProgramName(int, const juce::String&) {}

void Y2KmeterAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    // P4：如果 Editor 在运行，debounce 合并中的 workspace 布局变更可能
    //   还没落到 savedLayoutXml。仅在 Message Thread 上同步 flush，避免 DAW
    //   后台保存线程并发遍历 UI 组件树导致竞争/崩溃。
    if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        mm != nullptr && mm->isThisTheMessageThread())
    {
        std::function<void()> flushCb;
        {
            const juce::ScopedLock sl (savedStateXmlLock_);
            flushCb = flushPendingUiStateBeforeSave_;
        }
        if (flushCb)
            flushCb();
    }

    // 顶层 <PBEQ_State>
    //   <Layout>...</Layout>        ← UI 布局
    juce::ValueTree root("PBEQ_State");
    root.setProperty("version", 1, nullptr);
    root.setProperty("analysisInputGainDb",
                     (double) analysisInputGainDb.load (std::memory_order_relaxed),
                     nullptr);

    // 插件 Editor 最近一次窗口尺寸：仅在非零时写入（0=从未被 Editor 写过）
    if (savedEditorWidth > 0 && savedEditorHeight > 0)
    {
        root.setProperty ("editorW", savedEditorWidth,  nullptr);
        root.setProperty ("editorH", savedEditorHeight, nullptr);
    }

    // 布局锁定态（v1.8.3）：仅 true 时写入，避免旧 state 无意义地多一个 false 属性。
    if (savedLayoutLocked)
        root.setProperty ("layoutLocked", true, nullptr);

    // 新手引导完成状态与已选场景：始终写入 tutorialCompleted，区分"未完成"与"旧存档中缺失"
    root.setProperty ("tutorialCompleted", tutorialCompleted, nullptr);
    if (onboardingScenario > 0)
        root.setProperty ("onboardingScenario", onboardingScenario, nullptr);

    // Milkdrop 整体染色 + 效果（全局状态）
    root.setProperty ("milkdropTintR",  (double) savedMilkdropVisualState_.tint_r,  nullptr);
    root.setProperty ("milkdropTintG",  (double) savedMilkdropVisualState_.tint_g,  nullptr);
    root.setProperty ("milkdropTintB",  (double) savedMilkdropVisualState_.tint_b,  nullptr);
    root.setProperty ("milkdropBrightness", (double) savedMilkdropVisualState_.brightness, nullptr);
    root.setProperty ("milkdropFollowTheme", savedMilkdropVisualState_.follow_theme, nullptr);
    root.setProperty ("milkdropInvert",  savedMilkdropVisualState_.invert,  nullptr);
    root.setProperty ("milkdropShadows", savedMilkdropVisualState_.shadows, nullptr);
    root.setProperty ("milkdropSolarize", savedMilkdropVisualState_.solarize, nullptr);
    root.setProperty ("milkdropSplit",    savedMilkdropVisualState_.split,    nullptr);
    root.setProperty ("milkdropZoom",     savedMilkdropVisualState_.zoom,     nullptr);
    root.setProperty ("milkdropMulti",    savedMilkdropVisualState_.multi,    nullptr);
    root.setProperty ("milkdropRainbow",  savedMilkdropVisualState_.rainbow,  nullptr);
    root.setProperty ("milkdropBlow",     savedMilkdropVisualState_.blow,     nullptr);
    root.setProperty ("milkdropBurn",     savedMilkdropVisualState_.burn,     nullptr);
    root.setProperty ("milkdropKaleidoscope", savedMilkdropVisualState_.kaleidoscope, nullptr);
    root.setProperty ("milkdropSwirl",        savedMilkdropVisualState_.swirl,        nullptr);
    root.setProperty ("milkdropPinch",        savedMilkdropVisualState_.pinch,        nullptr);
    root.setProperty ("milkdropPixelate",     savedMilkdropVisualState_.pixelate,     nullptr);
    root.setProperty ("milkdropGlitch",       savedMilkdropVisualState_.glitch,       nullptr);
    root.setProperty ("milkdropPosterize",    savedMilkdropVisualState_.posterize,    nullptr);
    root.setProperty ("milkdropSepia",        savedMilkdropVisualState_.sepia,        nullptr);
    root.setProperty ("milkdropGrayscale",    savedMilkdropVisualState_.grayscale,    nullptr);
    root.setProperty ("milkdropEdge",         savedMilkdropVisualState_.edge,         nullptr);
    root.setProperty ("milkdropVignette",     savedMilkdropVisualState_.vignette,     nullptr);
    root.setProperty ("milkdropTunnel",       savedMilkdropVisualState_.tunnel,       nullptr);
    root.setProperty ("milkdropRipple",       savedMilkdropVisualState_.ripple,       nullptr);
    root.setProperty ("milkdropMelt",         savedMilkdropVisualState_.melt,         nullptr);
    root.setProperty ("milkdropFisheye",      savedMilkdropVisualState_.fisheye,      nullptr);
    root.setProperty ("milkdropNoiseWarp",    savedMilkdropVisualState_.noise_warp,   nullptr);
    root.setProperty ("milkdropMirrorMaze",   savedMilkdropVisualState_.mirror_maze,  nullptr);
    root.setProperty ("milkdropFragment",     savedMilkdropVisualState_.fragment,     nullptr);
    root.setProperty ("milkdropSpiral",       savedMilkdropVisualState_.spiral,       nullptr);
    root.setProperty ("milkdropTwist",        savedMilkdropVisualState_.twist,        nullptr);
    root.setProperty ("milkdropColorShift",   savedMilkdropVisualState_.color_shift,  nullptr);
    root.setProperty ("milkdropNeon",         savedMilkdropVisualState_.neon,         nullptr);
    root.setProperty ("milkdropThermal",      savedMilkdropVisualState_.thermal,      nullptr);
    root.setProperty ("milkdropAcid",         savedMilkdropVisualState_.acid,         nullptr);
    root.setProperty ("milkdropVhs",          savedMilkdropVisualState_.vhs,          nullptr);
    root.setProperty ("milkdropCrt",          savedMilkdropVisualState_.crt,          nullptr);
    root.setProperty ("milkdropDuotone",      savedMilkdropVisualState_.duotone,      nullptr);
    root.setProperty ("milkdropBloom",        savedMilkdropVisualState_.bloom,        nullptr);
    root.setProperty ("milkdropBinary",       savedMilkdropVisualState_.binary,       nullptr);
    root.setProperty ("milkdropPrismatic",    savedMilkdropVisualState_.prismatic,    nullptr);

    // Milkdrop 简单波形样式覆盖（全局状态）
    root.setProperty ("milkdropWaveEnabled",  savedMilkdropWaveState_.enabled,  nullptr);
    root.setProperty ("milkdropWaveMode",     savedMilkdropWaveState_.mode,     nullptr);
    root.setProperty ("milkdropWaveX",        (double) savedMilkdropWaveState_.x, nullptr);
    root.setProperty ("milkdropWaveY",        (double) savedMilkdropWaveState_.y, nullptr);
    root.setProperty ("milkdropWaveR",        (double) savedMilkdropWaveState_.r, nullptr);
    root.setProperty ("milkdropWaveG",        (double) savedMilkdropWaveState_.g, nullptr);
    root.setProperty ("milkdropWaveB",        (double) savedMilkdropWaveState_.b, nullptr);
    root.setProperty ("milkdropWaveA",        (double) savedMilkdropWaveState_.a, nullptr);
    root.setProperty ("milkdropWaveMystery",  (double) savedMilkdropWaveState_.mystery, nullptr);
    root.setProperty ("milkdropWaveUsedots",  savedMilkdropWaveState_.usedots,  nullptr);
    root.setProperty ("milkdropWaveThick",    savedMilkdropWaveState_.thick,    nullptr);
    root.setProperty ("milkdropWaveAdditive", savedMilkdropWaveState_.additive, nullptr);
    root.setProperty ("milkdropWaveBrighten", savedMilkdropWaveState_.brighten, nullptr);

    // Milkdrop 收藏库切换状态（全局状态）
    root.setProperty ("milkdropUseLikeLibrary", savedMilkdropUseLikeLibrary_.load(), nullptr);

    // Milkdrop 后处理 uv 几何畸变偏移（全局状态，随 visual state 持久化）
    root.setProperty ("milkdropOffsetZoom", (double) savedMilkdropVisualState_.offset.value[0], nullptr);
    root.setProperty ("milkdropOffsetRot",  (double) savedMilkdropVisualState_.offset.value[1], nullptr);
    root.setProperty ("milkdropOffsetWarp", (double) savedMilkdropVisualState_.offset.value[2], nullptr);
    root.setProperty ("milkdropOffsetDx",   (double) savedMilkdropVisualState_.offset.value[3], nullptr);
    root.setProperty ("milkdropOffsetDy",   (double) savedMilkdropVisualState_.offset.value[4], nullptr);
    root.setProperty ("milkdropOffsetSx",   (double) savedMilkdropVisualState_.offset.value[5], nullptr);
    root.setProperty ("milkdropOffsetSy",   (double) savedMilkdropVisualState_.offset.value[6], nullptr);
    root.setProperty ("milkdropOffsetKaleido", savedMilkdropVisualState_.offset.ivalue[0], nullptr);
    root.setProperty ("milkdropOffsetFoldX",   savedMilkdropVisualState_.offset.ivalue[1], nullptr);
    root.setProperty ("milkdropOffsetFoldY",   savedMilkdropVisualState_.offset.ivalue[2], nullptr);

    // 布局三槽（v2.8.5）：
    //   <PBEQ_Layout>             = 非 stick 槽（旧存档兼容位）
    //   <PBEQ_LayoutStickTop>     = stick 顶(T) 槽
    //   <PBEQ_LayoutStickBottom>  = stick 底(B) 槽
    //   写盘时把每份布局树的根标签换成对应的槽标签，读盘时再换回
    //   PBEQ_Layout —— ModuleWorkspace::loadLayoutFromTree 只认后者。
    auto appendLayoutSlot = [&root] (const char* slotTag, const juce::String& layoutXml)
    {
        if (layoutXml.isEmpty()) return;

        if (auto parsed = juce::parseXML (layoutXml))
        {
            parsed->setTagName (slotTag);

            auto tree = juce::ValueTree::fromXml (*parsed);
            if (tree.isValid())
                root.appendChild (tree, nullptr);
        }
    };

    juce::String layoutNormal, layoutTop, layoutBottom, layoutLeft, layoutRight, floatingXml, activeWsId;
    {
        const juce::ScopedLock sl (savedStateXmlLock_);
        layoutNormal = savedLayoutXml;
        layoutTop    = savedLayoutXmlStickTop;
        layoutBottom = savedLayoutXmlStickBottom;
        layoutLeft   = savedLayoutXmlStickLeft;
        layoutRight  = savedLayoutXmlStickRight;
        floatingXml  = savedFloatingModulesXml;
        activeWsId   = savedActiveWorkshopItemId_;
    }

    root.setProperty ("activeWorkshopItemId", activeWsId, nullptr);

    appendLayoutSlot ("PBEQ_Layout",            layoutNormal);
    appendLayoutSlot ("PBEQ_LayoutStickTop",    layoutTop);
    appendLayoutSlot ("PBEQ_LayoutStickBottom", layoutBottom);
    appendLayoutSlot ("PBEQ_LayoutStickLeft",   layoutLeft);
    appendLayoutSlot ("PBEQ_LayoutStickRight",  layoutRight);

    // 脱离态模块独立存档（不隶属于任何布局槽）。
    //   saveFloatingModulesAsXml() 始终返回合法的 <PBEQ_FloatingModules> 根节点
    //   （无浮动模块时为空节点），因此这里一定会写出 —— 用于区分"新格式：无浮动模块"
    //   与"旧格式：根本没有这份记录"。
    appendLayoutSlot ("PBEQ_FloatingModules",   floatingXml);

    // stick 会话
    //   · active     只在驻留态写入（决定重启是否自动驻留）
    //   · 方向 / 厚度 无论当前是否驻留都写入 —— 用户调好的条高/侧栏宽、上次驻留边
    //     必须跨启动保留，否则「进 stick 调尺寸 → 退出 stick → 关软件 → 重启」会退回默认。
    //   · restoreBounds 只在驻留态写入（= 进入 stick 前的普通窗口位置）
    if (savedStickActive)
        root.setProperty ("stickActive", true, nullptr);

    root.setProperty ("stickEdge", (int) savedStickEdge, nullptr);
    if (savedStickEdge == StickEdge::bottom)
        root.setProperty ("stickBottom", true, nullptr);

    // 厚度按四边独立保存（T/B 高度，L/R 宽度，互不影响）
    if (savedStickEditorHeightTop > 0)
        root.setProperty ("stickEditorHTop", savedStickEditorHeightTop, nullptr);

    if (savedStickEditorHeightBottom > 0)
        root.setProperty ("stickEditorHBottom", savedStickEditorHeightBottom, nullptr);

    if (savedStickEditorWidthLeft > 0)
        root.setProperty ("stickEditorWLeft", savedStickEditorWidthLeft, nullptr);

    if (savedStickEditorWidthRight > 0)
        root.setProperty ("stickEditorWRight", savedStickEditorWidthRight, nullptr);

    if (savedStickActive)
    {
        const auto rb = getSavedStickRestoreBounds();
        if (! rb.isEmpty())
        {
            root.setProperty ("stickRestoreX", rb.getX(),      nullptr);
            root.setProperty ("stickRestoreY", rb.getY(),      nullptr);
            root.setProperty ("stickRestoreW", rb.getWidth(),  nullptr);
            root.setProperty ("stickRestoreH", rb.getHeight(), nullptr);
        }
        if (savedStickRestoreFullScreen)
            root.setProperty ("stickRestoreFullScreen", true, nullptr);
        const auto pfb = getSavedStickRestorePreFsBounds();
        if (! pfb.isEmpty())
        {
            root.setProperty ("stickRestorePreFsX", pfb.getX(),      nullptr);
            root.setProperty ("stickRestorePreFsY", pfb.getY(),      nullptr);
            root.setProperty ("stickRestorePreFsW", pfb.getWidth(),  nullptr);
            root.setProperty ("stickRestorePreFsH", pfb.getHeight(), nullptr);
        }
    }

    // 把参数树 state 作为 <Y2KmeterMilkdropParams> 子节点嵌入，随宿主工程持久化。
    if (apvts != nullptr)
        root.appendChild (apvts->copyState(), nullptr);

    // 调色板重构（R19）：主题状态随宿主工程保存。
    //   Standalone 的主题由 Y2KStandaloneApp 的 ui.* 键独立管理，这里同样写出，
    //   但读取端会跳过 Standalone（见 setStateInformation），避免两套互相覆盖。
    root.setProperty ("themeId",            (int) PinkXP::getCurrentThemeId(), nullptr);
    root.setProperty ("skinId",             (int) PinkXP::getCurrentSkin(),    nullptr);
    root.setProperty ("followThemeIcon", PinkXP::followsThemeIcon() ? 1 : 0, nullptr);
    root.setProperty ("pixelVariant", PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP), nullptr);
    root.setProperty ("metalVariant", PinkXP::getSkinVariant (PinkXP::SkinId::chrome), nullptr);
    root.setProperty ("transparentOpacity", (double) PinkXP::getTransparentOpacity(), nullptr);
    root.setProperty ("themeName",    PinkXP::getCustomThemeName(),        nullptr);
    root.setProperty ("themeSpec",
                      juce::String(PinkXP::getCurrentThemeSpec().shareCode()), nullptr);
    {
        // 官方预设的装饰覆盖（桌面纹理 / 标题图标；-1 = 预设原样）
        const auto decor = PinkXP::getPresetDecor();
        const bool keep  = decor.active && ! PinkXP::isCustomThemeActive()
                        && decor.id == PinkXP::getCurrentThemeId();
        root.setProperty ("presetPattern", keep ? (int) decor.pattern : -1, nullptr);
        root.setProperty ("presetIcon",    keep ? decor.titleIconIndex : -1, nullptr);
    }

    // 颜色存档独立：工程里仍写一份主题库（分享/迁移用），但读取端只做"合并"，
    //   真正的长期存储是用户级的 Y2Kmeter.themeLibrary.xml（见 ThemeLibrary）。
    root.setProperty ("themeLib",
                      PinkXP::ThemeLibrary::instance().toXmlString(),  nullptr);

    // Toybox 档位（-1 = 未保存）
    root.setProperty ("toyLevel", savedToyLevel, nullptr);

    if (auto xml = root.createXml())
        juce::AudioProcessor::copyXmlToBinary(*xml, destData);
}

void Y2KmeterAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    auto xml = juce::AudioProcessor::getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr) return;

    const auto root = juce::ValueTree::fromXml(*xml);
    if (! root.isValid() || ! root.hasType("PBEQ_State")) return;

    // 恢复参数树 state（旧存档缺失时保持默认值）。
    if (apvts != nullptr)
    {
        const auto paramsState = root.getChildWithName (apvts->state.getType());
        if (paramsState.isValid())
            apvts->replaceState (paramsState);
    }

    if (root.hasProperty ("analysisInputGainDb"))
        setAnalysisInputGainDb ((float) (double) root.getProperty ("analysisInputGainDb", 0.0));

    // 插件 Editor 最近一次窗口尺寸（可能为 0 = 未保存；后续 Editor 构造时兜底到默认值）
    if (root.hasProperty ("editorW") && root.hasProperty ("editorH"))
    {
        const int w = (int) root.getProperty ("editorW", 0);
        const int h = (int) root.getProperty ("editorH", 0);
        if (w > 0 && h > 0)
        {
            savedEditorWidth  = w;
            savedEditorHeight = h;
        }
    }

    // 布局锁定态（v1.8.3）：旧 state 无此属性时默认 false，保持向后兼容。
    savedLayoutLocked = (bool) root.getProperty ("layoutLocked", false);

    // Toybox 档位（-1 = 未保存）
    savedToyLevel = (int) root.getProperty ("toyLevel", -1);

    // 新手引导完成状态：旧存档中无此属性 → 视为老用户，默认已完成
    if (root.hasProperty ("tutorialCompleted"))
        tutorialCompleted = (bool) root.getProperty ("tutorialCompleted");
    else
        tutorialCompleted = true;   // old settings file → user already has experience
    onboardingScenario = (int) root.getProperty ("onboardingScenario", 0);

    // 调色板重构（R19）：VST3 宿主工程恢复主题（主题库 + 当前主题）。
    //   Standalone 的主题由 Y2KStandaloneApp 的 ui.* 键管理，且其恢复顺序
    //   先于本函数（initialise 1.15 → 1.2 reloadPluginState），这里跳过
    //   Standalone，避免 state 里的旧值覆盖 settings 里的最新值。
    if (wrapperType != wrapperType_Standalone)
    {
        // 颜色存档独立：宿主工程里的主题库只做"合并"，不清空用户自己的主题。
        //   Load 一个不带主题（或只带少量主题）的工程不会丢掉用户已保存的颜色；
        //   工程里额外的主题会被追加进主题库（同名同色自动去重）。
        if (root.hasProperty ("themeLib"))
            PinkXP::ThemeLibrary::instance().mergeFromXmlString(
                root.getProperty ("themeLib").toString());

        const int themeId = (int) root.getProperty ("themeId", -1);
        if (themeId == (int) PinkXP::ThemeId::custom)
        {
            y2kpal::ThemeSpec spec;
            const juce::String code = root.getProperty ("themeSpec").toString();
            const juce::String name = root.getProperty ("themeName").toString();
            if (code.isNotEmpty() &&
                y2kpal::ThemeSpec::fromShareCode(code.toStdString(), spec))
                PinkXP::applyThemeFromSpec(spec, name);
            else
                PinkXP::applyTheme(PinkXP::ThemeId::blackPink);
        }
        else if (themeId >= 0)
        {
            const auto& themes = PinkXP::getAllThemes();
            PinkXP::ThemeId target = PinkXP::ThemeId::blackPink;
            for (const auto& t : themes)
                if ((int) t.id == themeId) { target = t.id; break; }

            // 预设装饰覆盖：工程里没有（旧工程 / -1）即预设原样
            PinkXP::restorePresetDecor (target, (int) root.getProperty ("presetPattern", -1),
                                        (int) root.getProperty ("presetIcon", -1));
            PinkXP::applyTheme(target);
        }

        if (root.hasProperty ("themeId") || root.hasProperty ("followThemeIcon"))
            PinkXP::restoreThemeIconMode ((int) root.getProperty ("followThemeIcon", -1));

        // 视觉风格：缺键不覆盖（旧工程 skinId=7 遗留绿幕值回落为 PinkXP 皮肤）。
        //   背景模式不落盘也不恢复：始终保持基础默认模式（非绿幕 Normal），旧工程残留的 backdropMode 键直接忽略。
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        if (root.hasProperty ("skinId"))
        {
            const int rawSkin = (int) root.getProperty ("skinId", 0);
            PinkXP::restoreSavedSkin (rawSkin, (int) root.getProperty ("pixelVariant", -1),
                                      (int) root.getProperty ("metalVariant", -1));
        }
        if (root.hasProperty ("transparentOpacity"))
            PinkXP::setTransparentOpacity ((float) (double) root.getProperty ("transparentOpacity", 1.0));
    }

    // Milkdrop 整体染色 + 效果（旧存档缺失时保持默认值）
    if (root.hasProperty ("milkdropTintR"))
        savedMilkdropVisualState_.tint_r = (float) (double) root.getProperty ("milkdropTintR", 1.0);
    if (root.hasProperty ("milkdropTintG"))
        savedMilkdropVisualState_.tint_g = (float) (double) root.getProperty ("milkdropTintG", 1.0);
    if (root.hasProperty ("milkdropTintB"))
        savedMilkdropVisualState_.tint_b = (float) (double) root.getProperty ("milkdropTintB", 1.0);
    if (root.hasProperty ("milkdropBrightness"))
        savedMilkdropVisualState_.brightness = (float) (double) root.getProperty ("milkdropBrightness", 1.0);
    if (root.hasProperty ("milkdropFollowTheme"))
    {
       #ifdef Y2KMETER_MILKDROP_ONLY
        savedMilkdropVisualState_.follow_theme = false;
       #else
        savedMilkdropVisualState_.follow_theme = (bool) root.getProperty ("milkdropFollowTheme", false);
       #endif
    }
    if (root.hasProperty ("milkdropInvert"))
        savedMilkdropVisualState_.invert = (bool) root.getProperty ("milkdropInvert", false);
    if (root.hasProperty ("milkdropShadows"))
        savedMilkdropVisualState_.shadows = (bool) root.getProperty ("milkdropShadows", false);
    if (root.hasProperty ("milkdropSolarize"))
        savedMilkdropVisualState_.solarize = (bool) root.getProperty ("milkdropSolarize", false);
    if (root.hasProperty ("milkdropSplit"))
        savedMilkdropVisualState_.split = (bool) root.getProperty ("milkdropSplit", false);
    if (root.hasProperty ("milkdropZoom"))
        savedMilkdropVisualState_.zoom = (bool) root.getProperty ("milkdropZoom", false);
    if (root.hasProperty ("milkdropMulti"))
        savedMilkdropVisualState_.multi = (bool) root.getProperty ("milkdropMulti", false);
    if (root.hasProperty ("milkdropRainbow"))
        savedMilkdropVisualState_.rainbow = (bool) root.getProperty ("milkdropRainbow", false);
    if (root.hasProperty ("milkdropBlow"))
        savedMilkdropVisualState_.blow = (bool) root.getProperty ("milkdropBlow", false);
    if (root.hasProperty ("milkdropBurn"))
        savedMilkdropVisualState_.burn = (bool) root.getProperty ("milkdropBurn", false);
    if (root.hasProperty ("milkdropKaleidoscope"))
        savedMilkdropVisualState_.kaleidoscope = (bool) root.getProperty ("milkdropKaleidoscope", false);
    if (root.hasProperty ("milkdropSwirl"))
        savedMilkdropVisualState_.swirl = (bool) root.getProperty ("milkdropSwirl", false);
    if (root.hasProperty ("milkdropPinch"))
        savedMilkdropVisualState_.pinch = (bool) root.getProperty ("milkdropPinch", false);
    if (root.hasProperty ("milkdropPixelate"))
        savedMilkdropVisualState_.pixelate = (bool) root.getProperty ("milkdropPixelate", false);
    if (root.hasProperty ("milkdropGlitch"))
        savedMilkdropVisualState_.glitch = (bool) root.getProperty ("milkdropGlitch", false);
    if (root.hasProperty ("milkdropPosterize"))
        savedMilkdropVisualState_.posterize = (bool) root.getProperty ("milkdropPosterize", false);
    if (root.hasProperty ("milkdropSepia"))
        savedMilkdropVisualState_.sepia = (bool) root.getProperty ("milkdropSepia", false);
    if (root.hasProperty ("milkdropGrayscale"))
        savedMilkdropVisualState_.grayscale = (bool) root.getProperty ("milkdropGrayscale", false);
    if (root.hasProperty ("milkdropEdge"))
        savedMilkdropVisualState_.edge = (bool) root.getProperty ("milkdropEdge", false);
    if (root.hasProperty ("milkdropVignette"))
        savedMilkdropVisualState_.vignette = (bool) root.getProperty ("milkdropVignette", false);
    if (root.hasProperty ("milkdropTunnel"))
        savedMilkdropVisualState_.tunnel = (bool) root.getProperty ("milkdropTunnel", false);
    if (root.hasProperty ("milkdropRipple"))
        savedMilkdropVisualState_.ripple = (bool) root.getProperty ("milkdropRipple", false);
    if (root.hasProperty ("milkdropMelt"))
        savedMilkdropVisualState_.melt = (bool) root.getProperty ("milkdropMelt", false);
    if (root.hasProperty ("milkdropFisheye"))
        savedMilkdropVisualState_.fisheye = (bool) root.getProperty ("milkdropFisheye", false);
    if (root.hasProperty ("milkdropNoiseWarp"))
        savedMilkdropVisualState_.noise_warp = (bool) root.getProperty ("milkdropNoiseWarp", false);
    if (root.hasProperty ("milkdropMirrorMaze"))
        savedMilkdropVisualState_.mirror_maze = (bool) root.getProperty ("milkdropMirrorMaze", false);
    if (root.hasProperty ("milkdropFragment"))
        savedMilkdropVisualState_.fragment = (bool) root.getProperty ("milkdropFragment", false);
    if (root.hasProperty ("milkdropSpiral"))
        savedMilkdropVisualState_.spiral = (bool) root.getProperty ("milkdropSpiral", false);
    if (root.hasProperty ("milkdropTwist"))
        savedMilkdropVisualState_.twist = (bool) root.getProperty ("milkdropTwist", false);
    if (root.hasProperty ("milkdropColorShift"))
        savedMilkdropVisualState_.color_shift = (bool) root.getProperty ("milkdropColorShift", false);
    if (root.hasProperty ("milkdropNeon"))
        savedMilkdropVisualState_.neon = (bool) root.getProperty ("milkdropNeon", false);
    if (root.hasProperty ("milkdropThermal"))
        savedMilkdropVisualState_.thermal = (bool) root.getProperty ("milkdropThermal", false);
    if (root.hasProperty ("milkdropAcid"))
        savedMilkdropVisualState_.acid = (bool) root.getProperty ("milkdropAcid", false);
    if (root.hasProperty ("milkdropVhs"))
        savedMilkdropVisualState_.vhs = (bool) root.getProperty ("milkdropVhs", false);
    if (root.hasProperty ("milkdropCrt"))
        savedMilkdropVisualState_.crt = (bool) root.getProperty ("milkdropCrt", false);
    if (root.hasProperty ("milkdropDuotone"))
        savedMilkdropVisualState_.duotone = (bool) root.getProperty ("milkdropDuotone", false);
    if (root.hasProperty ("milkdropBloom"))
        savedMilkdropVisualState_.bloom = (bool) root.getProperty ("milkdropBloom", false);
    if (root.hasProperty ("milkdropBinary"))
        savedMilkdropVisualState_.binary = (bool) root.getProperty ("milkdropBinary", false);
    if (root.hasProperty ("milkdropPrismatic"))
        savedMilkdropVisualState_.prismatic = (bool) root.getProperty ("milkdropPrismatic", false);

    // Milkdrop 简单波形样式覆盖（旧存档缺失时保持默认）
    if (root.hasProperty ("milkdropWaveEnabled"))
        savedMilkdropWaveState_.enabled = (bool) root.getProperty ("milkdropWaveEnabled", false);
    if (root.hasProperty ("milkdropWaveMode"))
        savedMilkdropWaveState_.mode = (int) root.getProperty ("milkdropWaveMode", 6);
    if (root.hasProperty ("milkdropWaveX"))
        savedMilkdropWaveState_.x = (float) (double) root.getProperty ("milkdropWaveX", 0.5);
    if (root.hasProperty ("milkdropWaveY"))
        savedMilkdropWaveState_.y = (float) (double) root.getProperty ("milkdropWaveY", 0.5);
    if (root.hasProperty ("milkdropWaveR"))
        savedMilkdropWaveState_.r = (float) (double) root.getProperty ("milkdropWaveR", 1.0);
    if (root.hasProperty ("milkdropWaveG"))
        savedMilkdropWaveState_.g = (float) (double) root.getProperty ("milkdropWaveG", 1.0);
    if (root.hasProperty ("milkdropWaveB"))
        savedMilkdropWaveState_.b = (float) (double) root.getProperty ("milkdropWaveB", 1.0);
    if (root.hasProperty ("milkdropWaveA"))
        savedMilkdropWaveState_.a = (float) (double) root.getProperty ("milkdropWaveA", 1.0);
    if (root.hasProperty ("milkdropWaveMystery"))
        savedMilkdropWaveState_.mystery = (float) (double) root.getProperty ("milkdropWaveMystery", 0.0);
    if (root.hasProperty ("milkdropWaveUsedots"))
        savedMilkdropWaveState_.usedots = (bool) root.getProperty ("milkdropWaveUsedots", false);
    if (root.hasProperty ("milkdropWaveThick"))
        savedMilkdropWaveState_.thick = (bool) root.getProperty ("milkdropWaveThick", false);
    if (root.hasProperty ("milkdropWaveAdditive"))
        savedMilkdropWaveState_.additive = (bool) root.getProperty ("milkdropWaveAdditive", false);
    if (root.hasProperty ("milkdropWaveBrighten"))
        savedMilkdropWaveState_.brighten = (bool) root.getProperty ("milkdropWaveBrighten", false);

    // Milkdrop 收藏库切换状态（旧存档缺失时保持默认 false = 内置库）
    if (root.hasProperty ("milkdropUseLikeLibrary"))
        savedMilkdropUseLikeLibrary_.store ((bool) root.getProperty ("milkdropUseLikeLibrary", false));

    // Milkdrop 后处理 uv 几何畸变偏移（旧存档缺失时保持默认 0）
    if (root.hasProperty ("milkdropOffsetZoom"))
        savedMilkdropVisualState_.offset.value[0] = (float) (double) root.getProperty ("milkdropOffsetZoom", 0.0);
    if (root.hasProperty ("milkdropOffsetRot"))
        savedMilkdropVisualState_.offset.value[1] = (float) (double) root.getProperty ("milkdropOffsetRot", 0.0);
    if (root.hasProperty ("milkdropOffsetWarp"))
        savedMilkdropVisualState_.offset.value[2] = (float) (double) root.getProperty ("milkdropOffsetWarp", 0.0);
    if (root.hasProperty ("milkdropOffsetDx"))
        savedMilkdropVisualState_.offset.value[3] = (float) (double) root.getProperty ("milkdropOffsetDx", 0.0);
    if (root.hasProperty ("milkdropOffsetDy"))
        savedMilkdropVisualState_.offset.value[4] = (float) (double) root.getProperty ("milkdropOffsetDy", 0.0);
    if (root.hasProperty ("milkdropOffsetSx"))
        savedMilkdropVisualState_.offset.value[5] = (float) (double) root.getProperty ("milkdropOffsetSx", 0.0);
    if (root.hasProperty ("milkdropOffsetSy"))
        savedMilkdropVisualState_.offset.value[6] = (float) (double) root.getProperty ("milkdropOffsetSy", 0.0);
    if (root.hasProperty ("milkdropOffsetKaleido"))
        savedMilkdropVisualState_.offset.ivalue[0] = (int) root.getProperty ("milkdropOffsetKaleido", 0);
    if (root.hasProperty ("milkdropOffsetFoldX"))
        savedMilkdropVisualState_.offset.ivalue[1] = (int) root.getProperty ("milkdropOffsetFoldX", 0);
    if (root.hasProperty ("milkdropOffsetFoldY"))
        savedMilkdropVisualState_.offset.ivalue[2] = (int) root.getProperty ("milkdropOffsetFoldY", 0);

    // 布局三槽。
    //   读盘时把槽标签换回 PBEQ_Layout（ModuleWorkspace 只认该根类型）。
    //   仅当文档确实带布局节点时才覆盖 —— 宿主可能传入不含布局的 partial state
    //   （如某些 DAW 的 undo / 参数快照），此时必须保留内存里的现有布局。
    auto readLayoutSlot = [&root] (const char* slotTag) -> juce::String
    {
        auto tree = root.getChildWithName (juce::Identifier (slotTag));
        if (! tree.isValid()) return {};

        if (auto xml = tree.createXml())
        {
            xml->setTagName ("PBEQ_Layout");
            return xml->toString (juce::XmlElement::TextFormat{}.singleLine());
        }
        return {};
    };

    const bool hasAnyLayoutSlot = root.getChildWithName ("PBEQ_Layout").isValid()
                               || root.getChildWithName ("PBEQ_LayoutStickTop").isValid()
                               || root.getChildWithName ("PBEQ_LayoutStickBottom").isValid()
                               || root.getChildWithName ("PBEQ_LayoutStickLeft").isValid()
                               || root.getChildWithName ("PBEQ_LayoutStickRight").isValid();

    juce::String nextNormal, nextTop, nextBottom, nextLeft, nextRight;
    if (hasAnyLayoutSlot)
    {
        nextNormal = readLayoutSlot ("PBEQ_Layout");
        nextTop    = readLayoutSlot ("PBEQ_LayoutStickTop");
        nextBottom = readLayoutSlot ("PBEQ_LayoutStickBottom");
        nextLeft   = readLayoutSlot ("PBEQ_LayoutStickLeft");
        nextRight  = readLayoutSlot ("PBEQ_LayoutStickRight");
    }

    // 脱离态模块独立存档。
    //   · 新格式：直接读 <PBEQ_FloatingModules>；空节点同样是有效信息
    //     （表示用户已经关闭了所有浮动模块，不能再从旧布局里"迁移"回来）。
    //   · 旧格式：没有该节点 → 从 normal 槽的 <Module floating="true"> 迁移一次。
    //     stick 槽里的旧浮动记录一律忽略 —— 那些记录正是"切换 stick 后已删除模块复活"的来源。
    bool hasNextFloating = false;
    juce::String nextFloating;
    if (auto floatingTree = root.getChildWithName ("PBEQ_FloatingModules"); floatingTree.isValid())
    {
        if (auto xml = floatingTree.createXml())
        {
            xml->setTagName ("PBEQ_FloatingModules");
            nextFloating    = xml->toString (juce::XmlElement::TextFormat{}.singleLine());
            hasNextFloating = true;
        }
    }
    else if (hasAnyLayoutSlot)
    {
        hasNextFloating = true;

        if (auto parsed = juce::parseXML (nextNormal))
        {
            const auto layoutTree = juce::ValueTree::fromXml (*parsed);
            juce::ValueTree floatingTree ("PBEQ_FloatingModules");

            for (auto child : layoutTree)
                if ((bool) child.getProperty ("floating", false))
                    floatingTree.appendChild (child.createCopy(), nullptr);

            if (auto xml = floatingTree.createXml())
                nextFloating = xml->toString (juce::XmlElement::TextFormat{}.singleLine());
        }
    }

    if (hasAnyLayoutSlot || hasNextFloating)
    {
        const juce::ScopedLock sl (savedStateXmlLock_);
        if (hasAnyLayoutSlot)
        {
            savedLayoutXml            = nextNormal;
            savedLayoutXmlStickTop    = nextTop;
            savedLayoutXmlStickBottom = nextBottom;
            savedLayoutXmlStickLeft   = nextLeft;
            savedLayoutXmlStickRight  = nextRight;
        }
        if (hasNextFloating)
            savedFloatingModulesXml = nextFloating;
    }

    if (root.hasProperty ("activeWorkshopItemId"))
        setActiveWorkshopItemId (root.getProperty ("activeWorkshopItemId").toString());

    // stick 会话状态：只在文档显式带有该属性时更新（旧存档缺失 → 保持现状，
    //   由导入路径的 syncStickSessionFlagToProcessor 校正为实际状态）
    if (root.hasProperty ("stickActive"))
        savedStickActive = (bool) root.getProperty ("stickActive", false);

    if (root.hasProperty ("stickEdge"))
    {
        const int raw = juce::jlimit (0, 3, (int) root.getProperty ("stickEdge", 0));
        savedStickEdge = static_cast<StickEdge> (raw);
    }
    else if (root.hasProperty ("stickBottom"))
    {
        savedStickEdge = (bool) root.getProperty ("stickBottom", false) ? StickEdge::bottom : StickEdge::top;
    }

    if (root.hasProperty ("stickEditorHTop"))
        savedStickEditorHeightTop = juce::jmax (0, (int) root.getProperty ("stickEditorHTop", 0));

    if (root.hasProperty ("stickEditorHBottom"))
        savedStickEditorHeightBottom = juce::jmax (0, (int) root.getProperty ("stickEditorHBottom", 0));

    if (root.hasProperty ("stickEditorWLeft"))
        savedStickEditorWidthLeft = juce::jmax (0, (int) root.getProperty ("stickEditorWLeft", 0));

    if (root.hasProperty ("stickEditorWRight"))
        savedStickEditorWidthRight = juce::jmax (0, (int) root.getProperty ("stickEditorWRight", 0));

    // 兼容早期存档：单值 stickEditorH → T/B 两侧共用
    if (root.hasProperty ("stickEditorH"))
    {
        const int legacyH = juce::jmax (0, (int) root.getProperty ("stickEditorH", 0));

        if (! root.hasProperty ("stickEditorHTop"))
            savedStickEditorHeightTop = legacyH;

        if (! root.hasProperty ("stickEditorHBottom"))
            savedStickEditorHeightBottom = legacyH;
    }

    if (root.hasProperty ("stickRestoreW") && root.hasProperty ("stickRestoreH"))
    {
        setSavedStickRestoreBounds ({
            (int) root.getProperty ("stickRestoreX", 0),
            (int) root.getProperty ("stickRestoreY", 0),
            (int) root.getProperty ("stickRestoreW", 0),
            (int) root.getProperty ("stickRestoreH", 0)
        });
    }

    if (root.hasProperty ("stickRestoreFullScreen"))
        savedStickRestoreFullScreen = (bool) root.getProperty ("stickRestoreFullScreen", false);

    if (root.hasProperty ("stickRestorePreFsW") && root.hasProperty ("stickRestorePreFsH"))
    {
        setSavedStickRestorePreFsBounds ({
            (int) root.getProperty ("stickRestorePreFsX", 0),
            (int) root.getProperty ("stickRestorePreFsY", 0),
            (int) root.getProperty ("stickRestorePreFsW", 0),
            (int) root.getProperty ("stickRestorePreFsH", 0)
        });
    }
}

// ---- Phase E —— UI 布局字符串桥接 ----
juce::String Y2KmeterAudioProcessor::getSavedLayoutXml() const
{
    const juce::ScopedLock sl (savedStateXmlLock_);
    return savedLayoutXml;
}

void Y2KmeterAudioProcessor::setSavedLayoutXml(const juce::String& xml)
{
    const juce::ScopedLock sl (savedStateXmlLock_);
    savedLayoutXml = xml;
}

juce::String Y2KmeterAudioProcessor::getSavedLayoutXml (LayoutSlot slot) const
{
    const juce::ScopedLock sl (savedStateXmlLock_);
    switch (slot)
    {
        case LayoutSlot::stickTop:    return savedLayoutXmlStickTop;
        case LayoutSlot::stickBottom: return savedLayoutXmlStickBottom;
        case LayoutSlot::stickLeft:   return savedLayoutXmlStickLeft;
        case LayoutSlot::stickRight:  return savedLayoutXmlStickRight;
        case LayoutSlot::normal:
        default:                      return savedLayoutXml;
    }
}

void Y2KmeterAudioProcessor::setSavedLayoutXml (LayoutSlot slot, const juce::String& xml)
{
    const juce::ScopedLock sl (savedStateXmlLock_);
    switch (slot)
    {
        case LayoutSlot::stickTop:    savedLayoutXmlStickTop    = xml; break;
        case LayoutSlot::stickBottom: savedLayoutXmlStickBottom = xml; break;
        case LayoutSlot::stickLeft:   savedLayoutXmlStickLeft   = xml; break;
        case LayoutSlot::stickRight:  savedLayoutXmlStickRight  = xml; break;
        case LayoutSlot::normal:
        default:                      savedLayoutXml            = xml; break;
    }
}

// 插件入口
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Y2KmeterAudioProcessor();
}
