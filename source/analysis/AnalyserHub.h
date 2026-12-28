#ifndef PBEQ_ANALYSER_HUB_H_INCLUDED
#define PBEQ_ANALYSER_HUB_H_INCLUDED

#include <JuceHeader.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>
#include <vector>

#include "source/analysis/AudioRecorder.h"
#include "source/analysis/FreqScale.h"
#include "source/analysis/PianoSineSynth.h"
#include "source/analysis/PitchTracker.h"
#include "source/analysis/music/MusicAnalysisEngine.h"

// ============================================================
// 为规避 MSVC 多文件同进程编译时 include guard 跨 TU 串扰，
// 将 LoudnessMeter 与 AnalyserHub 合并到同一个头文件。
// 两者实现分别在 LoudnessMeter.cpp 与 AnalyserHub.cpp 中。
// ============================================================

namespace y2k::analysis::detail
{
    // Only the hub can opt into the fast path after checking both channels.
    // Direct meter calls always retain the per-sample checks.
    inline float meterInput (float sample, bool knownClean) noexcept
    {
        if (knownClean)
            return sample;
        return std::isfinite (sample) ? juce::jlimit (-1.0e6f, 1.0e6f, sample) : 0.0f;
    }
}

// ==========================================================
// LoudnessMeter —— ITU-R BS.1770-4 响度计
//
// 实现：
//   - K-weighting 两级 IIR 滤波（pre-filter + RLB-weighting）
//   - Momentary：400ms 逐样本滑动窗口（无门限）
//   - Short-term：最近 30 个 100ms 子块 = 3.0s（无门限）
//   - Integrated：400ms 窗口、100ms 步进（75% 重叠）+ 绝对/相对双门限
//   - 每通道 RMS（100ms 滑动窗口）
//   - True Peak（4× 多相插值，窗函数 sinc，每相 DC 增益归一化）
//
// 线程安全：
//   pushStereo() 在音频线程调用；
//   getSnapshot() 在 UI 线程调用，内部用 SpinLock 保护快照拷贝。
// ==========================================================

class LoudnessMeter
{
public:
    // ---- 对外快照结构 ----
    struct Snapshot
    {
        float lufsM     = -144.0f;   // Momentary LUFS（400ms）
        float lufsS     = -144.0f;   // Short-term LUFS（3.0s）
        float lufsI     = -144.0f;   // Integrated LUFS（全程）
        float rmsL      = -144.0f;   // 左声道 RMS dBFS（100ms）
        float rmsR      = -144.0f;   // 右声道 RMS dBFS（100ms）
        float truePeakL = -144.0f;   // 左声道 True Peak dBTP
        float truePeakR = -144.0f;   // 右声道 True Peak dBTP
        bool  integrated = false;    // 是否已有足够数据计算 Integrated
    };

    LoudnessMeter();
    ~LoudnessMeter() = default;

    // 在 prepareToPlay 时调用
    void prepare(double sampleRate, int samplesPerBlock);

    // 在音频线程调用，推送立体声数据
    //   numChannels：输入总通道数（默认 2）。单声道（1）时调用方通常把同一路信号
    //   同时传进 left/right —— 必须按"1 个通道"计权，否则 L/R 各算一遍会让能量
    //   翻倍 → LUFS 系统性 +3.01 dB（v3.0.1 外网报障）。
    void pushStereo(const float* left, const float* right, int numSamples, int numChannels = 2);

    // 重置所有积分器（如 DAW 停止播放时）
    void reset();

    // UI 线程调用，获取当前快照
    Snapshot getSnapshot() const;

private:
    friend class AnalyserHub;
    void pushStereoImpl(const float* left, const float* right, int numSamples, int numChannels, bool knownClean);

    // ---- K-weighting 滤波器系数（每通道两级 biquad）----
    struct BiquadCoeffs
    {
        double b0, b1, b2, a1, a2;
    };

    struct BiquadState
    {
        double z1 = 0.0, z2 = 0.0;
        double process(double x, const BiquadCoeffs& c) noexcept
        {
            if (! std::isfinite (x))
                x = 0.0;
            double y = c.b0 * x + z1;
            if (! std::isfinite (y))
            {
                z1 = z2 = 0.0;
                return 0.0;
            }
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            if (! std::isfinite (z1) || ! std::isfinite (z2))
                z1 = z2 = 0.0;
            return y;
        }
        double processFast (double x, const BiquadCoeffs& c) noexcept
        {
            const double y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            return y;
        }
        bool isFiniteState() const noexcept
        {
            return std::isfinite (z1) && std::isfinite (z2);
        }
        void sanitizeOrFlushSubnormal() noexcept
        {
            if (! std::isfinite (z1) || ! std::isfinite (z2))
            {
                z1 = z2 = 0.0;
                return;
            }
            if (z1 > -1.0e-30 && z1 < 1.0e-30) z1 = 0.0;
            if (z2 > -1.0e-30 && z2 < 1.0e-30) z2 = 0.0;
        }
        void reset() noexcept { z1 = z2 = 0.0; }
    };

    // 每声道两级滤波器状态
    struct ChannelFilter
    {
        BiquadState stage1, stage2;
        void reset() { stage1.reset(); stage2.reset(); }
        void ensureHealthy() noexcept
        {
            if (! stage1.isFiniteState() || ! stage2.isFiniteState())
                reset();
        }
        void sanitizeEndOfBlock() noexcept
        {
            stage1.sanitizeOrFlushSubnormal();
            stage2.sanitizeOrFlushSubnormal();
        }
    };

    // 计算 K-weighting 系数（依赖采样率）
    static void calcKWeightingCoeffs(double sr,
                                     BiquadCoeffs& preFilter,
                                     BiquadCoeffs& rlbFilter);

    // 对单样本应用 K-weighting，返回加权后的值
    double applyKWeighting(double sample, ChannelFilter& ch) const noexcept;
    double applyKWeightingFast(double sample, ChannelFilter& ch) const noexcept
    {
        const double s1 = ch.stage1.processFast (sample, preFilterCoeffs);
        return ch.stage2.processFast (s1, rlbFilterCoeffs);
    }

    // ---- True Peak（4× 过采样，FIR 插值）----
    static constexpr int tpOversample = 4;
    static constexpr int tpFirLen     = 12; // 每相位 FIR 长度

    // 4 相位 × 12 抽头的多相插值核（窗函数 sinc）+ 转置 4 通道 SIMD 核 + 精确 L1 范数上界门限
    static void initTruePeakCoeffs (float (&out)[tpOversample][tpFirLen]) noexcept;
    float tpFirCoeffs[tpOversample][tpFirLen] {};
    alignas(16) float tpFirTransposed[tpFirLen][tpOversample] {};
    float tpMaxPhaseL1Gain = 1.75f;

    struct TruePeakState
    {
        // 双镜像 24 浮点环形缓冲：writePos 递减写入两份，history.data() + writePos 始终为连续 12 个样本（零移位拷贝）
        std::array<float, tpFirLen * 2> history {};
        int   writePos = 0;
        float peak     = 0.0f;
        void reset() noexcept
        {
            history.fill (0.0f);
            writePos = 0;
            peak     = 0.0f;
        }
        void push (float x) noexcept
        {
            writePos = (writePos == 0) ? (tpFirLen - 1) : (writePos - 1);
            history[(size_t) writePos]              = x;
            history[(size_t) (writePos + tpFirLen)] = x;
        }
        const float* windowPtr() const noexcept { return history.data() + writePos; }
        float interpolate (int phase, const float (&coeffs)[tpOversample][tpFirLen]) const noexcept;
    };

    // ---- 内部状态 ----
    double sampleRate = 44100.0;

    BiquadCoeffs preFilterCoeffs  {};
    BiquadCoeffs rlbFilterCoeffs  {};

    ChannelFilter filterL, filterR;
    TruePeakState tpL, tpR;

    // 100ms 子块（BS.1770 的 400ms 门控块 = 4 个子块，步进 100ms = 75% 重叠）
    int momentaryBlockSize  = 0;   // 采样数（0.1 s）
    int momentaryWriteCount = 0;
    double momentarySumL    = 0.0;
    double momentarySumR    = 0.0;

    // Momentary 实时滑动窗口（400ms，逐样本滑动）：预分配环形缓冲，音频线程零堆分配。
    int    momentaryWindowSize = 0;
    std::vector<double> momentaryHistL;
    std::vector<double> momentaryHistR;
    int    momentaryHistCount = 0;
    int    momentaryHistWrite = 0;
    double momentarySlideSumL = 0.0;
    double momentarySlideSumR = 0.0;
    // Sum the newly written prefix of each ring in index order. This is also
    // the exact replacement sum at wrap, without a whole-window audio-thread scan.
    double momentaryPrefixL = 0.0, momentaryPrefixR = 0.0;

    // 短期（Short-term）：最近 30 个 100ms 子块 = 3.0 s（EBU Tech 3341 / BS.1770）
    static constexpr int shortTermSubBlocks = 30;
    static constexpr int gatingSubBlocks    = 4;    // 400ms / 100ms
    std::array<double, shortTermSubBlocks> energy100L {};
    std::array<double, shortTermSubBlocks> energy100R {};
    int energy100Count = 0;
    int energy100Write = 0;

    // 积分（Integrated）：BS.1770-4 两阶段门限 —— 定长 4096 箱精确能量直方图（[-72, +132.8] LUFS，0.05 LU/箱）
    //   每箱同时记录块计数与真实线性均方能量和：音频线程零堆分配、无时长上限（24h+ 零权重偏斜、零合并跳变）。
    static constexpr int    kGatedHistBins      = 4096;
    static constexpr double kGatedMinLufs       = -72.0;
    static constexpr double kInvGatedBinWidthLu = 20.0; // 1 / 0.05 LU
    std::array<juce::uint64, kGatedHistBins> gatedHistCount {};
    std::array<double,       kGatedHistBins> gatedHistEnergy {};
    juce::uint64 gatedTotalCount = 0;
    int          gatedMinBin     = kGatedHistBins;
    int          gatedMaxBin     = -1;
    // 绝对门限：ITU-R BS.1770-4 规定 -70 LUFS，换算成线性均方即
    //   z = 10^((-70 + 0.691) / 10) = 1.1725e-7。
    //   v3.0.1 修正：旧值 3.162e-5 实际是 -45 dBFS（注释误写成 -70 LUFS），
    //   会把 -45 ~ -70 之间的安静段落整段排除，导致 Integrated 系统性偏高。
    //   本底噪声（约 -55 dBFS）不必靠抬高绝对门限处理：相对门限（均值 -10 LU）
    //   会把它滤掉，另有 3s 静音自动重置兜底。
    static constexpr double absGateThreshold = 1.1725e-7;

    // ---- Integrated 静音自动重置 ----
    //   连续 silenceResetSeconds 秒无音频信号（合成 RMS 均方 < silenceMeanSqThreshold）
    //   时，自动清空 integrated 积分，下次出现信号时重新开始累积。
    //   目的：DAW 停止播放 / loopback 静音后，旧的节目响度不应继续污染新段落。
    static constexpr double silenceMeanSqThreshold = 3.162e-5; // -45 dBFS 线性均方
    static constexpr double silenceResetSeconds    = 2.0;       // 静音 2s 后重置 Integrated
    double silenceSamples = 0.0; // 连续静音累计样本数

    // RMS（100ms 滑动窗口，预分配环形缓冲）
    int rmsWindowSize  = 0;
    std::vector<double> rmsHistL, rmsHistR;
    int rmsHistCount = 0;
    int rmsHistWrite = 0;
    double rmsSumL = 0.0, rmsSumR = 0.0;
    double rmsPrefixL = 0.0, rmsPrefixR = 0.0;

    // 快照（SpinLock 保护）
    mutable juce::SpinLock snapshotLock;
    Snapshot snapshot;

    // 更新快照（在音频线程每 400ms 块结束时调用）
    void updateSnapshot();

    // 计算 LUFS（从线性均方值）
    static float linearToLUFS(double meanSquare) noexcept;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LoudnessMeter)
};

// ==========================================================
// PhaseCorrelator —— 立体声相位相关性 & 宽度
//
// 计算内容（基于 EMA 滑动窗）：
//   correlation = E[L·R] / sqrt(E[L²] · E[R²])     ∈ [-1, +1]
//       +1 完全同相 / 0 不相关 / -1 反相 (单声)
//   width       = E[side²] / (E[mid²] + E[side²])  ∈ [0, 1]
//       0 = 纯 mono / 1 = 纯 side
//   balance     = (E[R²] - E[L²]) / (E[L²] + E[R²])  ∈ [-1, +1]
//
// 线程安全：pushStereo 音频线程；getSnapshot UI 线程（SpinLock）
// ==========================================================
class PhaseCorrelator
{
public:
    struct Snapshot
    {
        float correlation = 0.0f;  // [-1, +1]
        float width       = 0.0f;  // [0, 1]
        float balance     = 0.0f;  // [-1, +1]  负=偏L 正=偏R
    };

    PhaseCorrelator() = default;
    ~PhaseCorrelator() = default;

    void prepare(double sampleRate);
    void reset();
    void pushStereo(const float* left, const float* right, int numSamples);
    Snapshot getSnapshot() const;

private:
    friend class AnalyserHub;
    void pushStereoImpl(const float* left, const float* right, int numSamples, bool knownClean);

    // EMA 系数（时间常数 ~50ms）
    double alpha = 0.0f;

    // 滑动均方与互相关
    double sLL = 0.0; // E[L²]
    double sRR = 0.0; // E[R²]
    double sLR = 0.0; // E[L·R]
    double sMM = 0.0; // E[mid²]
    double sSS = 0.0; // E[side²]

    mutable juce::SpinLock snapLock;
    Snapshot snap;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PhaseCorrelator)
};

// ==========================================================
// DynamicRangeMeter —— 实时动态范围检测
//
// 简化版 DR 检测（参考 TT Dynamic Range）：
//   对于立体声，每 100ms 块计算：
//     - blockPeak  = max(|L|, |R|) (dBFS)
//     - blockRms   = sqrt(meanSquare(L+R)/2) (dBFS)
//   维护最近 N=30 块的分布：
//     - shortPeakTop20  = Peak 前 20% 分位数
//     - shortRmsTop20   = RMS  前 20% 分位数
//     - shortDR         = shortPeakTop20 - shortRmsTop20  (dB)
//   全程统计：
//     - integratedDR = 所有块 PeakTop20 - RmsTop20
//   Crest Factor：
//     - crest = peakInstant - rmsInstant (dB)
//
// 线程安全：pushStereo 音频线程；getSnapshot UI 线程（SpinLock）
// ==========================================================
class DynamicRangeMeter
{
public:
    struct Snapshot
    {
        float peakL       = -144.0f; // 当前 100ms 块 peak (dBFS)
        float peakR       = -144.0f;
        float rmsL        = -144.0f;
        float rmsR        = -144.0f;
        float crest       = 0.0f;    // peak - rms (dB)
        float shortDR     = 0.0f;    // 最近 3s 窗口 DR (dB)
        float integratedDR = 0.0f;   // 全程 DR (dB)
    };

    DynamicRangeMeter() = default;
    ~DynamicRangeMeter() = default;

    void prepare(double sampleRate);
    void reset();
    void pushStereo(const float* left, const float* right, int numSamples);
    Snapshot getSnapshot() const;

private:
    friend class AnalyserHub;
    void pushStereoImpl(const float* left, const float* right, int numSamples, bool knownClean);

    double sampleRate = 44100.0;

    // 100ms 块
    int    blockSize     = 0;
    int    blockCounter  = 0;
    float  blockPeakL    = 0.0f;
    float  blockPeakR    = 0.0f;
    double blockSumSqL   = 0.0;
    double blockSumSqR   = 0.0;

    // 短时块环形队列（30 块≈ 3s，定长零分配）
    static constexpr int shortBlockCount = 30;
    std::array<float, shortBlockCount> shortPeakDb {};   // 每块 peak（max(L,R)） dB
    std::array<float, shortBlockCount> shortRmsDb  {};   // 每块 rms dB
    int shortCount = 0;
    int shortWrite = 0;

    // ---- 全程 DR 统计：固定分箱直方图 ----
    //   旧实现把每块 peak/rms 塞进两个 std::deque，并在每个 100ms 块里拷进
    //   std::vector 全量排序（percentileTop20）——音频线程上既分配又 O(N log N)，
    //   且 deque 无上限（10 块/秒 → 每小时 3.6 万个元素），长时间运行会持续变慢。
    //   改为 0.5 dB 一箱、覆盖 [-144, 0] dB 的定长直方图：恒定内存、零分配、
    //   每块 O(箱数) 统计，结果与全量排序的 top-20% 均值一致（误差 ≤ 0.25 dB）。
    static constexpr float drHistBinDb = 0.5f;
    static constexpr float drHistMinDb = -144.0f;
    static constexpr float drHistMaxDb = 0.0f;
    static constexpr int   drHistBins  = 289;   // (0 - (-144)) / 0.5 + 1
    std::array<int, drHistBins> allPeakHist {};
    std::array<int, drHistBins> allRmsHist  {};

    // ---- Integrated DR 静音自动重置 ----
    //   连续 silenceResetSeconds 秒无音频信号（块合成 RMS 均方 < silenceMeanSqThreshold）
    //   时清空 integrated 累积，下次有信号重新累积。
    static constexpr double silenceMeanSqThreshold = 1.0e-6; // -60 dBFS 线性均方
    static constexpr double silenceResetSeconds    = 5.0;
    double silenceSamples = 0.0; // 连续静音累计样本数

    // 快照
    mutable juce::SpinLock snapLock;
    Snapshot snap;

    // 实时 peak/rms（上一块的结果，用于 crest）
    float lastPeakL = -144.0f;
    float lastPeakR = -144.0f;
    float lastRmsL  = -144.0f;
    float lastRmsR  = -144.0f;

    void finishBlock();
    static float percentileTop20(const std::array<float, shortBlockCount>& v, int count) noexcept;

    // 直方图写入 / 上尾 20% 均值（integrated DR 用，零分配）
    static void  addToHist (std::array<int, drHistBins>& h, float db) noexcept;
    static float percentileTop20FromHist (const std::array<int, drHistBins>& h) noexcept;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DynamicRangeMeter)
};

// ==========================================================
// AnalyserHub —— 音频分析中心
// ==========================================================
class AnalyserHub
{
public:
    AnalyserHub();
    ~AnalyserHub();

    // ---- 音频线程调用 ----

    // 在 prepareToPlay 时调用，初始化所有采集器
    void prepare(double sampleRate, int samplesPerBlock);

    // 在 processBlock 中调用，推送立体声数据
    // left / right 可以是同一指针（mono 降级）——此时必须传 numChannels = 1，
    //   否则响度计会把这一路信号当成两路独立信号累加，Integrated 高 3.01 dB。
    void pushStereo(const float* left, const float* right, int numSamples, int numChannels = 2);

    // ======================================================
    // 按需计算（Phase-F 引入）—— 5 路独立的引用计数
    //
    //   目的：不加载的模块不计算。例如界面上只摆了一个 TruePeak 模块，
    //   那 FFT / 示波器 / PhaseCorrelator / DynamicRangeMeter 四路都应该跳过。
    //
    //   模块构造时 retain(Kind::xxx)，析构时 release(Kind::xxx)。
    //   所有 5 路 Kind 的引用计数全 == 0 时，pushStereo 可以（但不会硬性）什么
    //   都不干；任一路 > 0 则对应那一路会跑。
    //
    //   线程模型：retain/release 在 UI 线程调用；pushStereo 在音频线程调用。
    //   通过 std::atomic<int> 保证无锁。
    // ======================================================

    // ---- 常量（FrameSnapshot / 引用计数 / 快照接口都会用到，必须在它们之前可见）----
    static constexpr int oscilloscopeBufferSize = 2048;
    static constexpr int spectrumBins           = 160;
    // 连续双声道/单声道历史环（32768 样本 ≈ 682 ms @ 48 kHz / 341 ms @ 96 kHz）：
    //   音频线程仅按块写入消毒后的 L/R 样本（零音频线程 FFT、零堆分配）；
    //   UI 线程由共享按需多阶 FFT 缓存池（SpectrumBank）在每帧按各模块实际请求的阶数各计算至多一次并全局复用。
    static constexpr int stereoHistoryBufferSize = 32768;
    static constexpr int monoHistoryBufferSize   = stereoHistoryBufferSize;
    // 兼容快照尺寸（固定 1024）：FrameSnapshot.spectrumMag / GpuUniforms / getSpectrumMagnitudes
    static constexpr int spectrumMagSize        = 1 << 10;

    // ======================================================
    // 模块专属按需共享 FFT 规则（FftSpec）：
    //   · 每个频谱类模块可独立声明最契合自身视觉与声学职责的 FFT 规则
    //     （单窗 512..16384、5 频段多分辨率 Multi-Res、或 16K 超低频 Multi-Res HQ）；
    //   · 同一 UI 帧内任意数量模块请求相同 FFT 阶数时，底层 SpectrumBank 仅执行一次
    //     无窗实数 FFT + 7 抽头频域 Nuttall 加窗/解析导数重分配并跨模块共享。
    // ======================================================
    enum class FftRule : int
    {
        legacyMain = 0, // 兼容无参调用：跟随 setMainFftSize（默认 2048）
        fixedSize  = 1, // 指定单窗 2 的幂：512 / 1024 / 2048 / 4096 / 8192 / 16384
        multiRes   = 2, // 5 频段自适应多分辨率（8192 / 4096 / 2048 / 1024 / 512 @ 48k，高采样率自动 2x/4x）
        multiResHq = 3, // 5 频段高清低频多分辨率（16384 / 4096 / 2048 / 1024 / 512 @ 48k）
        beatClub   = 4  // 3 频段极速俱乐部节拍响应（2048 低频锚点 / 1024 军鼓中频 / 512 10.7ms 踩镲外圈）
    };

    struct FftSpec
    {
        FftRule rule                = FftRule::legacyMain;
        int     fftSize             = 2048;
        bool    scaleWithSampleRate = false;

        static constexpr FftSpec legacy() noexcept { return {}; }
        static constexpr FftSpec fixed (int sz, bool scaleSr = false) noexcept
        {
            return { FftRule::fixedSize, sz, scaleSr };
        }
        static constexpr FftSpec multiRes() noexcept   { return { FftRule::multiRes,   0, true }; }
        static constexpr FftSpec multiResHq() noexcept { return { FftRule::multiResHq, 0, true }; }
        static constexpr FftSpec beatClub() noexcept   { return { FftRule::beatClub,   0, true }; }
    };

    enum class Kind : int
    {
        Oscilloscope = 0,  // 2×2048 样本环形缓冲
        Spectrum     = 1,  // FFT + magData + specData[160] + 复频谱帧对
        Loudness     = 2,  // LUFS-M/S/I + RMS L/R + TruePeak L/R
        Phase        = 3,  // correlation + width + balance
        Dynamics     = 4,  // peak/rms/crest/shortDR/integratedDR
        // 节拍 / 调性（v3.1）：音频线程只做单声道降混 + 写有界环形缓冲，
        // FFT / 自相关 / chroma 全部在后台分析线程执行。
        MusicAnalysis = 5,
        NumKinds     = 6
    };

    // 引用计数 +1。UI 线程调用；多次 retain 同一 Kind 也合法（相当于多个模块共享一路）。
    void retain (Kind kind) noexcept;
    // 引用计数 -1。UI 线程调用；不允许在 count 为 0 时再调（带 jassert）。
    void release(Kind kind) noexcept;

    // 查询某一路是否处于活跃（refCount > 0）。主要供调试 / UI 诊断。
    bool isActive(Kind kind) const noexcept;

    // ======================================================
    // Phase F 聚合帧（Frame Snapshot） —— 计算/显示分离
    //
    //   目的：把"所有模块各自拉快照"统一成"Hub 一帧一份，所有模块共享"。
    //
    //   FrameSnapshot = "本帧"的所有分析值打包（按 activeMask 决定哪些字段有效）。
    //   Hub 内部开一个 30Hz 的 UI 线程 Timer，每帧：
    //     1) 按当前活跃 Kind 把底层计算器里的最新快照拷进一个新的 FrameSnapshot；
    //     2) 以 shared_ptr 原子 swap 进 latestFrame（任何模块都能 getLatestFrame()）；
    //     3) 回调所有注册的 FrameListener::onFrame()（也在 UI 线程）。
    //
    //   这样做的好处：
    //     · osc L/R 2048 样本每帧只拷贝一次（不是 N 个模块各拷一次）；
    //     · Loudness / Phase / Dynamics 的锁每帧只获取一次；
    //     · 模块不再需要各自起 Timer —— 显著降低 wait_for_single_object 开销。
    //
    //   FrameSnapshot 本身不可变：拿到 shared_ptr<const> 的模块可以随意读，
    //   不怕并发。新一帧来时旧的引用自然随 shared_ptr 释放。
    // ======================================================
    struct FrameSnapshot
    {
        // 本帧"哪些 Kind 的字段是有效的"。bit = 1 << (int) Kind::xxx
        juce::uint32 activeMask = 0;

        // 单调递增的 tick 序号（由 FrameDispatcher 每次 timerCallback 自增 1）。
        //   · UI 侧各模块可以据此自行分频：例如 Spectrum/Spectrogram 只在
        //     (tickCount % 2) == 0 时才 repaint，把 60 Hz 分发拆成 30 Hz 实际重绘；
        //     Waveform/Oscilloscope 等需要丝滑滚动的模块仍保持 60 Hz。
        //   · 分频选择放在 listener 侧而不是 dispatcher 侧，是因为不同 module
        //     对刷新率的敏感度差异很大，集中式调度难以普适。
        juce::uint64 tickCount = 0;

        // v2.9 帧时钟：本帧呈现时间（秒，单调递增）与距上一帧的间隔（秒）。
        //   · vblank 驱动时 timeSec 取显示器 vblank 时间戳，Timer 回退时取高精度时钟；
        //   · dtSec 已钳制到 [1/1000, 0.1]，模块做"与帧率无关"的平滑/衰减/滚动时
        //     直接用它（例如 a = 1 - pow(1 - a60, dtSec * 60)），避免 60→120Hz 后
        //     动画速度/衰减时间常数随帧率变化。
        double timeSec = 0.0;
        float  dtSec   = 1.0f / 60.0f;

        // Oscilloscope：立体声 2048 样本（时间从旧到新）。仅在 activeMask 含 Oscilloscope 时有效。
        std::array<float, oscilloscopeBufferSize> oscL {};
        std::array<float, oscilloscopeBufferSize> oscR {};

        // 音频线程累计写入示波器环的样本总数（单调递增；prepare() 重置时可能回退）。
        //   Waveform 用它算"本帧新增了多少样本"，比用帧时钟估算精确 —— 估算会
        //   周期性重复消费同一段样本，让同一像素列混进两个相位的波形（线变粗）。
        juce::uint64 oscTotalSamples = 0;

        // Spectrum：1024 个高精度 mag（线性）+ 160 个粗粒度归一化 specData
        std::array<float, spectrumMagSize>  spectrumMag  {};
        std::array<float, spectrumBins>     spectrumData {};

        // Loudness / Phase / Dynamics 的快照
        LoudnessMeter::Snapshot      loudness {};
        PhaseCorrelator::Snapshot    phase    {};
        DynamicRangeMeter::Snapshot  dynamics {};

        // 节拍 / 调性结果（含状态、更新时间；无置信度百分比）
        y2k::music::Result musicAnalysis {};

        // 音高（Waveform 的 PITCH 染色用）：由本帧 spectrumMag 折叠出 12 音级
        //   chroma 后估计。仅在 activeMask 含 Spectrum 时更新（否则为上一帧残留，
        //   消费方必须先 has(Kind::Spectrum) 判定）。
        //   hue01 = 音级色相 [0,1)，0 = C；confidence = 0..1。
        y2k::pitch::Info pitch {};

        // 帧级静音/峰值遥测（由 FrameDispatcher 在锁外统一用 SIMD 计算一次，供 10+ 示波器/频谱模块免除重复 2048 样本扫描；
        //   初值默认 false / -1.0f，确保单元测试直接默认构造的合成 FrameSnapshot 绝不会被误判为静音跳过）。
        float oscPeakAbs     = -1.0f;
        bool  oscSilent      = false;
        bool  spectrumSilent = false;

        bool has (Kind kind) const noexcept
        {
            return (activeMask & (juce::uint32) (1u << (int) kind)) != 0;
        }
    };

    // UI 线程调用 FrameListener —— 订阅每帧的聚合快照
    class FrameListener
    {
    public:
        virtual ~FrameListener() = default;
        virtual void onFrame (const FrameSnapshot& frame) = 0;
    };

    // 注册 / 注销（仅 UI 线程；内部用 MessageManagerLock 或 ScopedLock 保护）
    void addFrameListener    (FrameListener* listener);
    void removeFrameListener (FrameListener* listener);

    // Pull 风格：拿到当前最新一帧的共享指针（可能为空 —— 第一帧还未产出时）
    // shared_ptr<const FrameSnapshot>：任何模块都可以安全持有，不怕并发修改。
    std::shared_ptr<const FrameSnapshot> getLatestFrame() const noexcept;

    // 让外部（Editor）可以启停分发器。默认 Hub 构造时就已启动 30Hz Timer。
    void startFrameDispatcher (int hz = 30);
    void stopFrameDispatcher();

    // 查询当前分发频率（Hz）；0 表示尚未启动。
    //   · 供 Editor 端的自适应帧率策略避免重复 startTimerHz 同频。
    int  getFrameDispatcherHz() const noexcept
    {
        return currentFrameDispatcherHz.load (std::memory_order_relaxed);
    }

    // ---- v2.9 外部帧时钟（vblank 同步）----
    //   Editor 挂 juce::VBlankAttachment 后调用 setExternalFrameClock(true)：
    //   内部 Timer 停止，改由 Editor 在每个（按 FPS 上限抽稀后的）vblank 回调里
    //   调用 dispatchFrameNow()。这样分发节拍与显示器刷新严格同相，消除
    //   "8ms Timer(125Hz) vs 120Hz 刷新"之间的拍频抖动（周期性一帧双更/一帧空更）。
    //   vblank 长时间不来（显示器休眠 / 远程桌面 / 无 peer）时 Editor 会切回
    //   setExternalFrameClock(false)，内部 Timer 以 startFrameDispatcher 记录的频率接管。
    //   均只能在 UI 线程调用。
    void setExternalFrameClock (bool shouldUseExternalClock);
    bool isUsingExternalFrameClock() const noexcept { return externalFrameClock; }
    // timestampSec < 0 表示使用当前高精度时钟。
    void dispatchFrameNow (double timestampSec = -1.0);

    // ---- UI 线程调用（快照拷贝，线程安全）----

    // 示波器：返回 L/R 各 oscilloscopeBufferSize 个采样（时间从旧到新）
    void getOscilloscopeSnapshot(juce::Array<float>& destL,
                                 juce::Array<float>& destR);

    // 连续双声道历史快照：拷贝最新 numSamples（<= stereoHistoryBufferSize）个 L/R 样本（oldest -> newest），
    //   返回此刻累计写入总样本数。
    juce::uint64 getStereoHistorySnapshot (float* destL, float* destR, int numSamples);

    // 连续单声道历史（多分辨率语谱图用）：拷贝最新 numSamples（<= monoHistoryBufferSize）个
    //   单声道 (L+R)/2 样本到 dest（时间顺序 oldest -> newest），返回此刻累计写入总样本数。
    juce::uint64 getMonoHistorySnapshot (float* dest, int numSamples);

    // 从当前帧共享 FFT 缓存获取指定 fftSize（512..32768 2 的幂）最新窗口的去直流无窗 Mid 实数 FFT（长度 fftSize/2 + 1）：
    //   若当前帧其他模块已算过则直接 O(1) 拷贝复用；若尚未计算则计算一次并写回共享缓存供同帧后续模块复用。
    bool getSharedRawMidFft (int fftSize, std::vector<float>& outRe, std::vector<float>& outIm);

    // 零拷贝查询当前 UI 帧共享缓存中的去直流无窗 Mid 实数 FFT 只读指针（供 MultiResSpectrogramEngine 在 onFrame 内直接原地消费，省去 64KB 拷贝）
    bool getSharedRawMidFftView (int fftSize, const float*& outRe, const float*& outIm, bool& outSilent);

    // 累计实际执行的底层 FFT 变换次数（供多模块去重基准测试与性能审计校验）
    juce::uint64 getSharedFftExecutionCount() const noexcept;

    // 频谱：返回 spectrumBins 个归一化 [0,1] 幅度值
    void getSpectrumSnapshot(juce::Array<float>& dest);

    // 高精度频谱幅度快照：返回 1024 个原始幅度值
    void getSpectrumMagnitudes(juce::Array<float>& dest);

    // ======================================================
    // 任意刻度（Log / Mel / Linear）频率轴幅度快照：
    //   支持模块传入专属 FftSpec（固定单窗 512..16384 或 5 频段能量守恒 Multi-Res / Multi-Res HQ）。
    // ======================================================
    void getSpectrumMagnitudesBlended (juce::Array<float>& dest,
                                       int   numPoints,
                                       float fMin,
                                       float fMax,
                                       bool  perBin = false,
                                       y2k::fscale::Scale scale = y2k::fscale::Scale::log,
                                       FftSpec spec = FftSpec::legacy());

    // 双通道频率轴幅度快照（L/R 分开，多分辨率下各频段 L/R 窗长与时间切片严格一致）：
    void getSpectrumMagnitudesBlendedLR (juce::Array<float>& destL,
                                         juce::Array<float>& destR,
                                         int   numPoints,
                                         float fMin,
                                         float fMax,
                                         bool  perBin = false,
                                         y2k::fscale::Scale scale = y2k::fscale::Scale::log,
                                         FftSpec spec = FftSpec::legacy());

    // side 路（(L-R)/2）频率轴幅度快照（由同窗 L/R 复频谱线性相减合成，多分辨率下相位抵消严格精确）：
    void getSpectrumMagnitudesBlendedSide (juce::Array<float>& dest,
                                           int   numPoints,
                                           float fMin,
                                           float fMax,
                                           bool  perBin = false,
                                           y2k::fscale::Scale scale = y2k::fscale::Scale::log,
                                           FftSpec spec = FftSpec::legacy());

    // ======================================================
    // 逐 bin 幅度快照（Spectrum 的 Semi / Raw 模式使用）：
    //   · copySpectrumBins：单窗 FFT 逐 bin 幅度（i * outBinHz）；
    //   · copyMultiResSpectrumPoints：多分辨率 5 频段无缝拼接原生频点（低频 8K/16K 极细频点 + 高频 512/1K 敏捷瞬态），
    //     输出严格单调递增的 (outFreqsHz[i], outMags[i]) 供 Semi/Raw 样条与折线直接绘制。
    // ======================================================
    enum class SpectrumSource { mid = 0, side = 1, left = 2, right = 3 };
    void copySpectrumBins (juce::Array<float>& dest,
                           SpectrumSource src,
                           double& outBinHz,
                           FftSpec spec = FftSpec::legacy());

    void copyMultiResSpectrumPoints (juce::Array<float>& outMags,
                                     juce::Array<float>& outFreqsHz,
                                     SpectrumSource src,
                                     float fMin,
                                     float fMax,
                                     bool highResLowEnd = false);

    // ======================================================
    // 单帧解析频率重分配谱（Auger-Flandrin + 4 项 Nuttall 导数窗）：
    //   支持单窗与 5 频段多分辨率，零跨帧相位折叠伪影。
    // ======================================================
    void getSpectrumReassignedBlended (juce::Array<float>& dest,
                                       int   numPoints,
                                       float fMin,
                                       float fMax,
                                       y2k::fscale::Scale scale = y2k::fscale::Scale::log,
                                       FftSpec spec = FftSpec::legacy());

    // ======================================================
    // 重分配谱峰（Spectrum 模块 Sharpening 模式用）：
    //   支持固定单窗与 5 频段多分辨率（按八度局部动态门限解耦低频底鼓与高频泛音）。
    // ======================================================
    struct ReassignedPeak
    {
        double freqHz = 0.0;
        float  mag    = 0.0f;
    };
    void getSpectrumReassignedPeaks (std::vector<ReassignedPeak>& out,
                                     float fMinHz,
                                     float fMaxHz,
                                     int   maxPeaks,
                                     FftSpec spec = FftSpec::legacy());

    // 响度：返回当前 LoudnessMeter 快照
    LoudnessMeter::Snapshot getLoudnessSnapshot();

    // 音频线程调用：重置 Loudness 相关积分/峰值状态（含 LUFS-I / True Peak）
    void resetLoudness() noexcept;

    // 相位相关快照
    PhaseCorrelator::Snapshot getPhaseSnapshot();

    // 动态范围快照
    DynamicRangeMeter::Snapshot getDynamicsSnapshot();

    // ---- 节拍 / 调性分析（v3.1）----
    //   · 引擎内部自带后台线程与有界环形缓冲，pushStereo 只做降混 + 入队；
    //   · UI 线程通过 getMusicAnalysisResult() 或 FrameSnapshot.musicAnalysis 读取；
    //   · resetMusicAnalysis() 等价于 UI 上的 RESET 按钮（清空窗口并重新计时）。
    y2k::music::Result getMusicAnalysisResult() const;

    void resetMusicAnalysis() noexcept;

    y2k::music::MusicAnalysisEngine& getMusicAnalysisEngine() noexcept
    {
        return musicEngine;
    }

    // ---- 录音机（Recorder 模块）----
    //   · 数据由 PluginProcessor::processBlock 与 Standalone Loopback 采集线程在
    //     "应用输入增益之前"直接 pushRaw() 进来（采集忽略用户 gain）；
    //   · 后端在构造时就开始滚动保留最近 60 s（软件打开即采集，与模块是否存在无关），
    //     UI 模块通过 startTake/stopTake 手动录制、exportLastSeconds() 导出最近 N 秒。
    AudioRecorder& getRecorder() noexcept { return recorder; }

    // ======================================================
    // Phase E —— 性能 profile（原子计数，UI 线程可随时读取）
    // ======================================================
    struct PerfCounters
    {
        double    avgPushUs = 0.0;   // 每次 pushStereo 的平均耗时 (μs)
        double    maxPushUs = 0.0;   // 峰值耗时
        juce::int64 pushCount = 0;   // 累计调用次数

        double    avgSnapUs = 0.0;   // getSpectrumMagnitudes 平均耗时
        juce::int64 snapCount = 0;
    };

    PerfCounters getPerfCounters() const noexcept;
    void         resetPerfCounters() noexcept;

    // ---- 音频线程活跃电平快照（P01 遥测防假活跃：纯原子无锁、零堆分配）----
    //   · getLatestInputRmsDb()：最近一个音频块的双声道 RMS（dBFS，静音 = -144.0f）
    //   · consumeSustainedAudioActivity()：当连续 >=3 秒出现 >-60 dBFS 有效音频时置位，
    //     由 UI 线程低频消费并清零，用于确认后台常驻进程是否真实处理过音频。
    float getLatestInputRmsDb() const noexcept
    {
        return latestInputRmsDb_.load (std::memory_order_relaxed);
    }

    bool consumeSustainedAudioActivity() noexcept
    {
        return sustainedAudioActivityLatched_.exchange (false, std::memory_order_acq_rel);
    }

    // ---- 参数查询 ----
    double getSampleRate() const noexcept { return cachedSampleRate.load (std::memory_order_relaxed); }

    // ======================================================
    // 单路 FFT size 选择（反馈 #7）
    //   UI 线程调用 setMainFftSize：档位 1024/2048/4096/8192/16384（2 的幂）。
    //   音频线程在下一轮 pushSamplesToSpectrum 开始时按新 size 重建
    //   FFT / 窗口 / 环形 FIFO / magData / 复频谱帧对，真正作用到后端。
    // ======================================================
    void setMainFftSize (int size) noexcept;
    int  getMainFftSize() const noexcept { return mainFftSizeRequest.load (std::memory_order_relaxed); }

    // ======================================================
    // 扒谱模块钢琴键纯正弦波预览（独立版走输出专用声卡，插件版混入 processBlock）
    // ======================================================
    void setStandalonePreviewMode (bool isStandalone) noexcept
    {
        standalonePreviewMode.store (isStandalone, std::memory_order_release);
    }
    void pianoPreviewNoteOn  (int midi, float velocity = 1.0f, int timbre = -1);
    void pianoPreviewNoteOff (int midi) noexcept;
    void pianoPreviewAllNotesOff() noexcept;
    bool hasActivePianoPreview() const noexcept { return pianoSynth.isAudible(); }
    void renderPianoPreviewAdd (juce::AudioBuffer<float>& buffer, double sampleRate) noexcept;
    y2k::audio::PianoSineSynth& getPianoSineSynthForTest() noexcept { return pianoSynth; }

private:
    // ---- 兼容无参调用的默认 FFT 尺寸（各模块现均显式传自身 FftSpec；保留 setMainFftSize 供旧测试/脚本兼容）----
    static constexpr int mainFftSizeDefault = 2048;
    std::atomic<int>     mainFftSizeRequest { mainFftSizeDefault };

    // ---- 示波器（立体声环形缓冲）----
    void pushSamplesToOscilloscope(const float* left, const float* right, int numSamples, bool knownFinite = false);

    juce::SpinLock oscLock;
    std::array<float, oscilloscopeBufferSize> oscBufL {};
    std::array<float, oscilloscopeBufferSize> oscBufR {};
    int oscWritePos = 0;
    // 累计写入样本数（音频线程写 / UI 线程读），仅用于让消费方按"真实新增样本数"
    //   推进，避免用帧时钟估算带来的重复/丢样本。
    std::atomic<juce::uint64> oscTotalSamples { 0 };

    // ---- 连续双声道历史环（仅 Kind::Spectrum 活跃时写入，构造期预分配，零音频线程 FFT / 零堆分配）----
    juce::SpinLock            stereoHistLock;
    std::vector<float>        stereoHistL;
    std::vector<float>        stereoHistR;
    int                       stereoHistWritePos = 0;
    std::atomic<juce::uint64> stereoHistTotalSamples { 0 };

    // ---- 频谱输入收集（音频线程仅写 stereoHistL/R 环形缓冲；FFT 全部由 UI 侧 SpectrumBank 按需共享缓存执行）----
    void pushSamplesToSpectrum(const float* left, const float* right, int numSamples, bool knownCleanBounded = false);

    class SpectrumBank;
    std::unique_ptr<SpectrumBank> spectrumBank;

    // ---- 响度计 ----
    LoudnessMeter loudnessMeter;

    // ---- 相位相关仪 ----
    PhaseCorrelator phaseCorrelator;

    // ---- 动态范围计 ----
    DynamicRangeMeter dynamicsMeter;

    // ---- 节拍 / 调性分析引擎（自带后台线程 + 有界环形缓冲）----
    //   注意：它只知道"PCM 样本"，不知道音频从哪来 —— 插件宿主与
    //   Standalone Loopback 共用同一条 pushStereo 路径。
    y2k::music::MusicAnalysisEngine musicEngine;

    // ---- 音高（chroma）跟踪 ----
    //   在 FrameDispatcher（UI 线程）里用本帧 spectrumMag 更新，零音频线程开销。
    //   只在有模块 retain(Kind::Spectrum) 时才会被喂数据。
    y2k::pitch::Tracker pitchTracker;

    // ---- 录音机（Recorder 模块后端）----
    //   与 pushStereo 完全解耦：录音走 pre-gain 原始输入，不受分析链路开关影响。
    AudioRecorder recorder;

    // ---- 采样率缓存 ----
    //   prepare() 在音频线程准备阶段写入，getSampleRate()/频谱混合在 UI 线程读取，
    //   用 std::atomic<double> 消除跨线程数据竞争（无锁，读写均 relaxed 即可）。
    std::atomic<double> cachedSampleRate { 44100.0 };

    // ---- P01 音频真实活跃监测（仅原子标量与音频线程私有计数器，100% 零堆分配零锁）----
    std::atomic<float>  latestInputRmsDb_              { -144.0f };
    std::atomic<bool>   sustainedAudioActivityLatched_ { false };
    double              continuousNonSilentSec_        = 0.0;

    // ---- Phase E 性能计数（音频线程写，UI 线程读；用 atomic 保证无锁）----
    std::atomic<juce::int64> perfPushCount  { 0 };
    std::atomic<juce::int64> perfPushTotalUs{ 0 };
    std::atomic<juce::int64> perfPushMaxUs  { 0 };
    std::atomic<juce::int64> perfSnapCount  { 0 };
    std::atomic<juce::int64> perfSnapTotalUs{ 0 };

    // ---- Phase F 按需计算：5 路独立引用计数 ----
    //   UI 线程 retain/release 时做 +/-1；音频线程 pushStereo 时 load()
    //   决定是否跳过某一路计算。std::atomic<int> 保证跨线程无锁安全。
    std::array<std::atomic<int>, (size_t) Kind::NumKinds> refCounts {};

    // ---- Phase F 聚合帧分发器 ----
    //   内部 Timer（UI 线程）每 33ms 聚合一次 FrameSnapshot，
    //   然后 swap 进 latestFrame + 依次调用 frameListeners。
    //
    //   为了把 juce::Timer 隐藏在 AnalyserHub.cpp 里（避免 .h 必须 include
    //   juce_events + juce_gui_basics），这里用 pimpl 持有。
    class FrameDispatcher;
    std::unique_ptr<FrameDispatcher> frameDispatcher;

    struct ListenerEntry
    {
        FrameListener*   listener  = nullptr;
        juce::Component* component = nullptr;
    };

    // 注册的 listeners —— 列表只在 UI 线程读写（由 dispatcher 保证），注册期一次性缓存 Component* 消除每帧 RTTI dynamic_cast
    std::vector<ListenerEntry>   frameListeners;
    juce::CriticalSection        frameListenersLock;
    // fanout 时拷贝列表所需的目标容量（滚动水位）。
    //   · 在 add/remove Listener 时更新，避免 fanout 每帧 vector::reserve 重分配。
    int                          frameListenersReserved = 0;

    // 最新一帧 —— UI 线程写（dispatcher），任意线程读
    //   注：MSVC C++17 下 std::atomic<std::shared_ptr<T>> 不可用；
    //   改用 SpinLock + shared_ptr swap 实现原子发布。
    std::shared_ptr<const FrameSnapshot> latestFrame;
    mutable juce::SpinLock               latestFrameLock;

    // 当前分发频率（Hz）—— 供 UI 自适应策略查询，避免重复 startTimerHz。
    //   初值 0 表示尚未启动，首次 startFrameDispatcher 一定会生效。
    std::atomic<int>                     currentFrameDispatcherHz { 0 };

    // 外部帧时钟是否接管（UI 线程读写）
    bool                                 externalFrameClock = false;

    // 扒谱钢琴键正弦波合成器 + Standalone 输出专用声卡（pimpl 懒加载，零启动开销/零麦克风权限）
    y2k::audio::PianoSineSynth           pianoSynth;
    std::atomic<bool>                    standalonePreviewMode { false };
    class PianoPreviewOutput;
    std::unique_ptr<PianoPreviewOutput>  pianoPreviewOutput;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AnalyserHub)
};

#endif // PBEQ_ANALYSER_HUB_H_INCLUDED
