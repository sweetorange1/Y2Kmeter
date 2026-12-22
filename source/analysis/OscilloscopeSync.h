#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define Y2K_OSCSYNC_SSE2 1
#elif defined(_M_ARM64) || defined(__aarch64__)
    #include <arm_neon.h>
    #define Y2K_OSCSYNC_NEON 1
#endif

// ==========================================================
// OscilloscopeSync —— MiniMeters 风格示波器 Pitch 同步引擎（纯头文件）
//
//   核心 DSP 流程（对应 MiniMeters Oscilloscope 规格 §2–§4, §6–§7）：
//     1) 连续立体声环形缓冲（8192 样本，无缺口、无重复消费）；
//     2) 每 256 样本触发一次 syncUpdate()（对应 1024 样本同步窗 / 4× 重叠更新节奏）；
//     3) 2048 样本线性零填充至 4096 点 FFT（高采样率 >64kHz 自动 2×/4× 抽取分析，
//        全采样率覆盖 30 Hz–2000 Hz 且无循环混叠）：
//          · 去直流 + 边缘 32 样本余弦淡入淡出抑制振铃；
//          · 4 阶低通频域加权 w[k] = 1 / sqrt(1 + ((k * effFs / N) / f_ref)^4)；
//          · 单次复合 IFFT 同时得到：
//              re[n] = y[n]（零相位 4 阶低通滤波参考波形，用于抗高频毛刺的过零触发）
//              im[n] = r[n]（频域加权线性自相关）
//     4) McLeod NSDF 无偏归一化自相关 + [fs/2000, fs/30] 峰搜索：
//          · 避开零延迟主瓣，抛物线亚样本插值；
//          · 滞回抗八度跳变 + 周期平滑 + 置信度清晰度 clarity ∈ [0, 1]；
//     5) 亚样本正向过零相位锁定（带跨帧相位连续性追踪，复杂和弦不来回跳相）；
//     6) 按周期 T 相位对齐折叠叠加（最多 4 周期分数样本插值同步平均）：
//          · L/R 共用同一主导单声道（抗反相 L=-R）的触发点与周期 T，保持立体声相位一致；
//          · 清晰度 / 周期稳定性自适应混合：稳态音高极干净，静音/鼓点瞬态零拖影。
//
//   线程模型：全部在 UI 线程运行（零音频线程额外开销，无锁）。
// ==========================================================

namespace y2k::osc
{

class OscilloscopeSync
{
public:
    static constexpr int   kRawRingSize    = 16384;
    static constexpr int   kRawRingMask    = kRawRingSize - 1;
    static constexpr int   kSyncWindowSize = 1024;
    static constexpr int   kSyncInterval   = 256;
    static constexpr int   kAcfWindowSize  = 2048;
    static constexpr int   kAcfFftOrder    = 12;
    static constexpr int   kAcfFftSize     = 1 << kAcfFftOrder; // 4096
    static constexpr int   kHalfBins       = kAcfFftSize / 2;   // 2048
    static constexpr int   kGuardSamples   = 2;
    static constexpr int   kMaxFoldPeriods = 4;

    static constexpr float kWeightRefHz    = 650.0f;
    static constexpr float kMinFreqHz      = 30.0f;
    static constexpr float kMaxFreqHz      = 2000.0f;

    struct TraceResult
    {
        double exactSpanSamples = 0.0; // 显示区间精确长度（样本数；Single = T，Multi/Recent = visN）
        double startOffset      = 0.0; // outL/outR 中对应画布左边界的精确浮点下标（通常 = kGuardSamples）
        float  periodSamples    = 0.0f;
        float  clarity          = 0.0f;
        bool   pitchLocked      = false;
    };

    OscilloscopeSync()
    {
        (void) sharedTables();
        prepare (48000.0);
    }

    // 采样率初始化 / 变更时调用（内部会检测变化，无变化直接返回）
    void prepare (double newSampleRate)
    {
        const double fs = (std::isfinite (newSampleRate) && newSampleRate >= 8000.0 && newSampleRate <= 384000.0)
                              ? newSampleRate
                              : 48000.0;

        if (prepared && std::abs (fs - sampleRate) <= 1.0)
            return;

        sampleRate = fs;
        prepared   = true;

        // 高采样率（88.2k / 96k / 192k / 384k）仅在自相关检测端做 2×/4×/8× 盒式抽取，
        // 保持 30 Hz - 2 kHz 全覆盖且不增加 FFT 尺寸；渲染仍读取全速率原始采样。
        if (fs > 256000.0)      decim = 8;
        else if (fs > 128000.0) decim = 4;
        else if (fs > 64000.0)  decim = 2;
        else                    decim = 1;

        effSampleRate = sampleRate / (double) decim;

        minLag = std::clamp ((int) std::round (effSampleRate / (double) kMaxFreqHz), 8, kAcfWindowSize - 512);
        maxLag = std::clamp ((int) std::round (effSampleRate / (double) kMinFreqHz), minLag + 16, kAcfWindowSize - 256);

        // ~1 Hz 单极点直流跟踪系数（仅去除真实直流偏置，不扭曲 30 Hz 低频波形的过零点）
        dcAlpha = (float) (1.0 - std::exp (-6.28318530717958647692 * 1.0 / sampleRate));

        rebuildWeights();
        reset();
    }

    void reset()
    {
        rawL.fill (0.0f);
        rawR.fill (0.0f);
        filteredMono.fill (0.0f);

        writeTotal         = 0;
        hopCounter         = 0;
        yEndAbsPos         = 0;
        hasFilteredMono    = false;
        dcEstL             = 0.0f;
        dcEstR             = 0.0f;

        smoothedPeriod     = (float) (sampleRate / 100.0);
        rawPeriod          = smoothedPeriod;
        pendingPeriod      = 0.0f;
        pendingPeriodHits  = 0;
        clarity_           = 0.0f;
        pitchLocked        = false;
        hasTrackedPeriod   = false;
        silentHops         = 0;
        lastTriggerAbsPos  = 0.0;
        hasLastTrigger     = false;
    }

    // 触发源通道选择：0 = L，1 = R，2 = 立体声主导单声道（默认）
    void setTriggerChannel (int channelMode) noexcept
    {
        const int clamped = std::clamp (channelMode, 0, 2);
        if (triggerChannel != clamped)
        {
            triggerChannel = clamped;
            hasLastTrigger = false;
        }
    }

    // 连续压入 count 个立体声样本（每 256 个样本自动执行一次 syncUpdate；
    //   单次调用最多执行 2 次 syncUpdate，兼顾 pendingPeriodHits >= 2 确认语义并阻断卡顿追帧雪崩）
    void pushStereo (const float* left, const float* right, int count, bool runSyncUpdates = true)
    {
        if (left == nullptr || right == nullptr || count <= 0)
            return;

        const int totalHopsDue = runSyncUpdates ? ((hopCounter + count) / kSyncInterval) : 0;
        const int firstRunHop  = (totalHopsDue > 2) ? (totalHopsDue - 2) : 0;
        int hopIdx = 0;

        for (int i = 0; i < count; ++i)
        {
            const float l = sanitizeSample (left[i]);
            const float r = sanitizeSample (right[i]);
            dcEstL += (l - dcEstL) * dcAlpha;
            dcEstR += (r - dcEstR) * dcAlpha;
            const size_t pos = (size_t) (writeTotal & (std::uint64_t) kRawRingMask);
            rawL[pos] = l;
            rawR[pos] = r;
            ++writeTotal;

            if (runSyncUpdates)
            {
                ++hopCounter;
                if (hopCounter >= kSyncInterval)
                {
                    hopCounter = 0;
                    if (hopIdx >= firstRunHop)
                        syncUpdate();
                    ++hopIdx;
                }
            }
        }
    }

    // 强制以当前最新缓冲立即刷新一次自相关与滤波参考波形（如 50x 慢放逐帧演进）
    void updateNow()
    {
        hopCounter = 0;
        syncUpdate();
    }

    std::uint64_t totalSamples() const noexcept { return writeTotal; }
    double        getSampleRate() const noexcept { return sampleRate; }
    float         getPeriodSamples() const noexcept { return smoothedPeriod; }
    float         periodSamples() const noexcept { return smoothedPeriod; }
    float         getClarity() const noexcept { return clarity_; }
    float         clarity() const noexcept { return clarity_; }
    bool          isPitchLocked() const noexcept { return pitchLocked; }

    // 提取用于绘制的波形数据（含首尾各 kGuardSamples 个保护样本，供三次插值零边界失真）
    //   · pitchMode == false：Recent 模式（以 endPosExact 结尾，支持慢放分数样本平滑滚动）
    //   · pitchMode == true && !singleCycle：Pitch Multi（以中点正向过零锁定，窗口 = multiWindowSamples）
    //   · pitchMode == true &&  singleCycle：Pitch Single（锁定严格 1.0 个周期 T）
    TraceResult extractTrace (bool pitchMode,
                              bool singleCycle,
                              int multiWindowSamples,
                              double endPosExact,
                              std::vector<float>& outL,
                              std::vector<float>& outR)
    {
        TraceResult res;
        res.periodSamples = smoothedPeriod;
        res.clarity       = clarity_;
        res.pitchLocked   = pitchLocked;

        const double newestEnd = (std::isfinite (endPosExact) && endPosExact > 0.0)
                                     ? std::min (endPosExact, (double) writeTotal)
                                     : (double) writeTotal;
        const double newestSamplePos = std::max (0.0, newestEnd - 1.0);

        const int clampedMulti = std::clamp (multiWindowSamples, 32, 4096);

        if (! pitchMode || writeTotal < 64)
        {
            const double span  = (double) clampedMulti;
            const double start = newestSamplePos - span;
            extractRawSlice (start, span, outL, outR);
            res.exactSpanSamples = span;
            res.startOffset      = (double) kGuardSamples;
            return res;
        }

        // 确保至少已运行过一次自相关分析
        if (! hasFilteredMono && writeTotal >= 256)
            syncUpdate();

        // 周期 T（原始全采样率下的样本数）
        const double minT = std::max (8.0, sampleRate / (double) kMaxFreqHz);
        const double maxT = std::min ((double) (kRawRingSize / 2 - 64), sampleRate / (double) kMinFreqHz);
        const double T    = std::clamp ((double) smoothedPeriod, minT, maxT);

        const double span = singleCycle ? T : (double) clampedMulti;

        // 计算期望的触发参考点：
        //   · Single：窗口 [zEnd - T, zEnd]，左右边沿均为正向过零（经典单周期波形形态）
        //   · Multi ：窗口 [zMid - span/2, zMid + span/2]，中心十字线严格锁定在正向过零
        double startAbs = newestSamplePos - span;
        if (hasFilteredMono && yEndAbsPos > 0)
        {
            const double targetTriggerAbs = singleCycle
                                                ? (newestSamplePos - 24.0)
                                                : (newestSamplePos - span * 0.5);
            const double triggerAbs = findLockedRisingZeroCrossing (targetTriggerAbs, T);
            if (singleCycle)
                startAbs = triggerAbs - T;
            else
                startAbs = triggerAbs - span * 0.5;

            // 防止超出最新可读范围（给保护样本留 kGuardSamples 余量）
            const double maxStart = newestSamplePos - span - (double) kGuardSamples;
            if (startAbs > maxStart)
            {
                const double cyclesBack = std::ceil ((startAbs - maxStart) / T);
                startAbs -= cyclesBack * T;
            }
        }

        // 计算自适应周期折叠强度：
        //   · 仅当信号具有足够周期性（clarity > 0.45）且周期稳定（非剧烈滑音/起音）时折叠；
        //   · 静音、白噪、军鼓瞬态自动退回 foldMix = 0（零拖影、零鬼影）。
        float foldMix = 0.0f;
        if (pitchLocked && clarity_ > 0.45f)
        {
            const float cFactor = std::clamp ((clarity_ - 0.45f) / 0.35f, 0.0f, 1.0f);
            const float relDiff = (smoothedPeriod > 1.0f)
                                      ? std::abs (rawPeriod - smoothedPeriod) / smoothedPeriod
                                      : 1.0f;
            const float stabFactor = std::clamp (1.0f - relDiff / 0.06f, 0.0f, 1.0f);
            foldMix = cFactor * stabFactor;
        }

        extractFoldedSlice (startAbs, span, T, foldMix, outL, outR);

        res.exactSpanSamples = span;
        res.startOffset      = (double) kGuardSamples;
        res.periodSamples    = (float) T;
        res.clarity          = clarity_;
        res.pitchLocked      = pitchLocked;
        return res;
    }

    // 静态辅助：从 rawRing 任意浮点位置做线性插值读取（右端保护样本自动夹紧到最新样本，避免末端跌零）
    float sampleRingLinear (const std::array<float, kRawRingSize>& ring, double absPos) const noexcept
    {
        if (writeTotal == 0 || ! std::isfinite (absPos))
            return 0.0f;

        const double oldest = (writeTotal > (std::uint64_t) kRawRingSize)
                                  ? (double) (writeTotal - (std::uint64_t) kRawRingSize)
                                  : 0.0;
        const double newest = (double) (writeTotal - 1);

        if (absPos < oldest)
            return 0.0f;
        if (absPos >= newest)
            return ring[(size_t) ((writeTotal - 1) & (std::uint64_t) kRawRingMask)];

        const double idxFloor = std::floor (absPos);
        const auto   i0       = (std::uint64_t) idxFloor;
        const auto   i1       = std::min (i0 + 1, writeTotal - 1);
        const float  frac     = (float) (absPos - idxFloor);

        const float a = ring[(size_t) (i0 & (std::uint64_t) kRawRingMask)];
        const float b = ring[(size_t) (i1 & (std::uint64_t) kRawRingMask)];
        return a + (b - a) * frac;
    }

private:
    static inline float sanitizeSample (float x) noexcept
    {
        if (! std::isfinite (x))
            return 0.0f;
        return std::clamp (x, -10.0f, 10.0f);
    }

    // 进程级只读共享 FFT / 边缘窗表（避免每个实例携带并拷贝 40 KB 只读常量，且按 stage 连续排列命中 L1）
    struct StaticFftTables
    {
        struct SwapPair
        {
            std::uint16_t i = 0;
            std::uint16_t j = 0;
        };

        std::array<SwapPair, kHalfBins>               swapPairs {};
        int                                           numSwapPairs = 0;
        alignas(16) std::array<float, 4>              cosLen4 {};
        alignas(16) std::array<float, 4>              sinLen4 {};
        alignas(16) std::array<float, kAcfFftSize>    stageCos {};
        alignas(16) std::array<float, kAcfFftSize>    stageSin {};
        alignas(16) std::array<float, kAcfWindowSize> edgeTaper {};

        StaticFftTables() noexcept
        {
            for (int i = 0; i < kAcfFftSize; ++i)
            {
                int x = i;
                int r = 0;
                for (int b = 0; b < kAcfFftOrder; ++b)
                {
                    r = (r << 1) | (x & 1);
                    x >>= 1;
                }
                if (r > i)
                    swapPairs[(size_t) numSwapPairs++] = { (std::uint16_t) i, (std::uint16_t) r };
            }

            std::array<float, kHalfBins> baseCos {};
            std::array<float, kHalfBins> baseSin {};
            constexpr double kTwoPi = 6.28318530717958647692;
            for (int k = 0; k < kHalfBins; ++k)
            {
                const double ang = -kTwoPi * (double) k / (double) kAcfFftSize;
                baseCos[(size_t) k] = (float) std::cos (ang);
                baseSin[(size_t) k] = (float) std::sin (ang);
            }

            const int step4 = kAcfFftSize / 4;
            cosLen4 = { baseCos[0], baseCos[(size_t) step4], baseCos[0], baseCos[(size_t) step4] };
            sinLen4 = { baseSin[0], baseSin[(size_t) step4], baseSin[0], baseSin[(size_t) step4] };

            size_t offset = 0;
            for (int len = 8; len <= kAcfFftSize; len <<= 1)
            {
                const int half = len >> 1;
                const int step = kAcfFftSize / len;
                for (int j = 0; j < half; ++j)
                {
                    const size_t tw = (size_t) (j * step);
                    stageCos[offset + (size_t) j] = baseCos[tw];
                    stageSin[offset + (size_t) j] = baseSin[tw];
                }
                offset += (size_t) half;
            }

            // 32 样本首尾余弦淡入淡出，消除矩形窗边界跳变在零相位低通滤波时的振铃
            constexpr int kTaper = 32;
            constexpr double kPi = 3.14159265358979323846;
            for (int i = 0; i < kAcfWindowSize; ++i)
            {
                float w = 1.0f;
                if (i < kTaper)
                    w = 0.5f * (1.0f - (float) std::cos (kPi * (double) i / (double) kTaper));
                else if (i >= kAcfWindowSize - kTaper)
                    w = 0.5f * (1.0f - (float) std::cos (kPi * (double) (kAcfWindowSize - 1 - i) / (double) kTaper));
                edgeTaper[(size_t) i] = w;
            }
        }
    };

    static const StaticFftTables& sharedTables() noexcept
    {
        static const StaticFftTables kTables;
        return kTables;
    }

    void rebuildWeights()
    {
        // MiniMeters 规格 §4.2：4 阶低通频域加权
        //   w[k] = 1 / sqrt(1 + ((k * fs / N) / f_ref)^4)
        //   k = 0 置零以彻底剔除直流偏置对自相关与过零检测的干扰
        freqWeight[0] = 0.0f;
        const double binHz = effSampleRate / (double) kAcfFftSize;
        for (int k = 1; k <= kHalfBins; ++k)
        {
            const double f     = (double) k * binHz;
            const double ratio = f / (double) kWeightRefHz;
            const double r2    = ratio * ratio;
            freqWeight[(size_t) k] = (float) (1.0 / std::sqrt (1.0 + r2 * r2));
        }
    }

    void runFft (bool inverse) noexcept
    {
        const auto& tbl = sharedTables();
        float* rPtr = fftRe.data();
        float* iPtr = fftIm.data();

        for (int p = 0; p < tbl.numSwapPairs; ++p)
        {
            const auto pair = tbl.swapPairs[(size_t) p];
            std::swap (rPtr[pair.i], rPtr[pair.j]);
            std::swap (iPtr[pair.i], iPtr[pair.j]);
        }

        const float sinSign = inverse ? -1.0f : 1.0f;

#if defined(Y2K_OSCSYNC_SSE2)
        // Stage len=2: 8 complex elements (4 butterflies) per SSE2 iteration
        for (int base = 0; base < kAcfFftSize; base += 8)
        {
            const __m128 r0 = _mm_loadu_ps (rPtr + base);
            const __m128 r1 = _mm_loadu_ps (rPtr + base + 4);
            const __m128 ar = _mm_shuffle_ps (r0, r1, _MM_SHUFFLE (2, 0, 2, 0));
            const __m128 br = _mm_shuffle_ps (r0, r1, _MM_SHUFFLE (3, 1, 3, 1));
            const __m128 sr = _mm_add_ps (ar, br);
            const __m128 dr = _mm_sub_ps (ar, br);
            _mm_storeu_ps (rPtr + base,     _mm_unpacklo_ps (sr, dr));
            _mm_storeu_ps (rPtr + base + 4, _mm_unpackhi_ps (sr, dr));

            const __m128 i0 = _mm_loadu_ps (iPtr + base);
            const __m128 i1 = _mm_loadu_ps (iPtr + base + 4);
            const __m128 ai = _mm_shuffle_ps (i0, i1, _MM_SHUFFLE (2, 0, 2, 0));
            const __m128 bi = _mm_shuffle_ps (i0, i1, _MM_SHUFFLE (3, 1, 3, 1));
            const __m128 si = _mm_add_ps (ai, bi);
            const __m128 di = _mm_sub_ps (ai, bi);
            _mm_storeu_ps (iPtr + base,     _mm_unpacklo_ps (si, di));
            _mm_storeu_ps (iPtr + base + 4, _mm_unpackhi_ps (si, di));
        }

        // Stage len=4: 2 groups of 4 complex elements per SSE2 iteration (exact table twiddles -> 0-ULP parity)
        const __m128 signVec = _mm_set1_ps (sinSign);
        const __m128 wr4     = _mm_loadu_ps (tbl.cosLen4.data());
        const __m128 wi4     = _mm_mul_ps (_mm_loadu_ps (tbl.sinLen4.data()), signVec);
        for (int base = 0; base < kAcfFftSize; base += 8)
        {
            const __m128 r0 = _mm_loadu_ps (rPtr + base);
            const __m128 r1 = _mm_loadu_ps (rPtr + base + 4);
            const __m128 ar = _mm_shuffle_ps (r0, r1, _MM_SHUFFLE (1, 0, 1, 0));
            const __m128 br = _mm_shuffle_ps (r0, r1, _MM_SHUFFLE (3, 2, 3, 2));

            const __m128 i0 = _mm_loadu_ps (iPtr + base);
            const __m128 i1 = _mm_loadu_ps (iPtr + base + 4);
            const __m128 ai = _mm_shuffle_ps (i0, i1, _MM_SHUFFLE (1, 0, 1, 0));
            const __m128 bi = _mm_shuffle_ps (i0, i1, _MM_SHUFFLE (3, 2, 3, 2));

            const __m128 tr = _mm_sub_ps (_mm_mul_ps (br, wr4), _mm_mul_ps (bi, wi4));
            const __m128 ti = _mm_add_ps (_mm_mul_ps (br, wi4), _mm_mul_ps (bi, wr4));

            const __m128 outAr = _mm_add_ps (ar, tr);
            const __m128 outBr = _mm_sub_ps (ar, tr);
            const __m128 outAi = _mm_add_ps (ai, ti);
            const __m128 outBi = _mm_sub_ps (ai, ti);

            _mm_storeu_ps (rPtr + base,     _mm_shuffle_ps (outAr, outBr, _MM_SHUFFLE (1, 0, 1, 0)));
            _mm_storeu_ps (rPtr + base + 4, _mm_shuffle_ps (outAr, outBr, _MM_SHUFFLE (3, 2, 3, 2)));
            _mm_storeu_ps (iPtr + base,     _mm_shuffle_ps (outAi, outBi, _MM_SHUFFLE (1, 0, 1, 0)));
            _mm_storeu_ps (iPtr + base + 4, _mm_shuffle_ps (outAi, outBi, _MM_SHUFFLE (3, 2, 3, 2)));
        }

        // Stages len = 8 .. 4096: contiguous 4-wide SSE2 split-complex butterflies
        size_t stageOffset = 0;
        for (int len = 8; len <= kAcfFftSize; len <<= 1)
        {
            const int half = len >> 1;
            const float* wCos = tbl.stageCos.data() + stageOffset;
            const float* wSin = tbl.stageSin.data() + stageOffset;
            stageOffset += (size_t) half;

            for (int base = 0; base < kAcfFftSize; base += len)
            {
                float* rA = rPtr + base;
                float* iA = iPtr + base;
                float* rB = rA + half;
                float* iB = iA + half;

                for (int j = 0; j < half; j += 4)
                {
                    const __m128 wr = _mm_loadu_ps (wCos + j);
                    const __m128 wi = _mm_mul_ps (_mm_loadu_ps (wSin + j), signVec);
                    const __m128 br = _mm_loadu_ps (rB + j);
                    const __m128 bi = _mm_loadu_ps (iB + j);
                    const __m128 tr = _mm_sub_ps (_mm_mul_ps (br, wr), _mm_mul_ps (bi, wi));
                    const __m128 ti = _mm_add_ps (_mm_mul_ps (br, wi), _mm_mul_ps (bi, wr));
                    const __m128 ar = _mm_loadu_ps (rA + j);
                    const __m128 ai = _mm_loadu_ps (iA + j);
                    _mm_storeu_ps (rB + j, _mm_sub_ps (ar, tr));
                    _mm_storeu_ps (iB + j, _mm_sub_ps (ai, ti));
                    _mm_storeu_ps (rA + j, _mm_add_ps (ar, tr));
                    _mm_storeu_ps (iA + j, _mm_add_ps (ai, ti));
                }
            }
        }

        if (inverse)
        {
            const __m128 invNVec = _mm_set1_ps (1.0f / (float) kAcfFftSize);
            for (int i = 0; i < kAcfFftSize; i += 4)
            {
                _mm_storeu_ps (rPtr + i, _mm_mul_ps (_mm_loadu_ps (rPtr + i), invNVec));
                _mm_storeu_ps (iPtr + i, _mm_mul_ps (_mm_loadu_ps (iPtr + i), invNVec));
            }
        }
#elif defined(Y2K_OSCSYNC_NEON)
        for (int base = 0; base < kAcfFftSize; base += 8)
        {
            const float32x4x2_t rp = vld2q_f32 (rPtr + base);
            float32x4x2_t ro;
            ro.val[0] = vaddq_f32 (rp.val[0], rp.val[1]);
            ro.val[1] = vsubq_f32 (rp.val[0], rp.val[1]);
            vst2q_f32 (rPtr + base, ro);

            const float32x4x2_t ip = vld2q_f32 (iPtr + base);
            float32x4x2_t io;
            io.val[0] = vaddq_f32 (ip.val[0], ip.val[1]);
            io.val[1] = vsubq_f32 (ip.val[0], ip.val[1]);
            vst2q_f32 (iPtr + base, io);
        }

        const float c4_0 = tbl.cosLen4[0], c4_1 = tbl.cosLen4[1];
        const float s4_0 = tbl.sinLen4[0] * sinSign, s4_1 = tbl.sinLen4[1] * sinSign;
        for (int base = 0; base < kAcfFftSize; base += 4)
        {
            {
                const float br = rPtr[base + 2], bi = iPtr[base + 2];
                const float tr = br * c4_0 - bi * s4_0;
                const float ti = br * s4_0 + bi * c4_0;
                rPtr[base + 2] = rPtr[base] - tr;
                iPtr[base + 2] = iPtr[base] - ti;
                rPtr[base]    += tr;
                iPtr[base]    += ti;
            }
            {
                const float br = rPtr[base + 3], bi = iPtr[base + 3];
                const float tr = br * c4_1 - bi * s4_1;
                const float ti = br * s4_1 + bi * c4_1;
                rPtr[base + 3] = rPtr[base + 1] - tr;
                iPtr[base + 3] = iPtr[base + 1] - ti;
                rPtr[base + 1] += tr;
                iPtr[base + 1] += ti;
            }
        }

        const float32x4_t signVec = vdupq_n_f32 (sinSign);
        size_t stageOffset = 0;
        for (int len = 8; len <= kAcfFftSize; len <<= 1)
        {
            const int half = len >> 1;
            const float* wCos = tbl.stageCos.data() + stageOffset;
            const float* wSin = tbl.stageSin.data() + stageOffset;
            stageOffset += (size_t) half;

            for (int base = 0; base < kAcfFftSize; base += len)
            {
                float* rA = rPtr + base;
                float* iA = iPtr + base;
                float* rB = rA + half;
                float* iB = iA + half;

                for (int j = 0; j < half; j += 4)
                {
                    const float32x4_t wr = vld1q_f32 (wCos + j);
                    const float32x4_t wi = vmulq_f32 (vld1q_f32 (wSin + j), signVec);
                    const float32x4_t br = vld1q_f32 (rB + j);
                    const float32x4_t bi = vld1q_f32 (iB + j);
                    const float32x4_t tr = vsubq_f32 (vmulq_f32 (br, wr), vmulq_f32 (bi, wi));
                    const float32x4_t ti = vaddq_f32 (vmulq_f32 (br, wi), vmulq_f32 (bi, wr));
                    const float32x4_t ar = vld1q_f32 (rA + j);
                    const float32x4_t ai = vld1q_f32 (iA + j);
                    vst1q_f32 (rB + j, vsubq_f32 (ar, tr));
                    vst1q_f32 (iB + j, vsubq_f32 (ai, ti));
                    vst1q_f32 (rA + j, vaddq_f32 (ar, tr));
                    vst1q_f32 (iA + j, vaddq_f32 (ai, ti));
                }
            }
        }

        if (inverse)
        {
            const float32x4_t invNVec = vdupq_n_f32 (1.0f / (float) kAcfFftSize);
            for (int i = 0; i < kAcfFftSize; i += 4)
            {
                vst1q_f32 (rPtr + i, vmulq_f32 (vld1q_f32 (rPtr + i), invNVec));
                vst1q_f32 (iPtr + i, vmulq_f32 (vld1q_f32 (iPtr + i), invNVec));
            }
        }
#else
        for (int base = 0; base < kAcfFftSize; base += 2)
        {
            const float ar = rPtr[base],     ai = iPtr[base];
            const float br = rPtr[base + 1], bi = iPtr[base + 1];
            rPtr[base]     = ar + br; iPtr[base]     = ai + bi;
            rPtr[base + 1] = ar - br; iPtr[base + 1] = ai - bi;
        }
        const float c4_0 = tbl.cosLen4[0], c4_1 = tbl.cosLen4[1];
        const float s4_0 = tbl.sinLen4[0] * sinSign, s4_1 = tbl.sinLen4[1] * sinSign;
        for (int base = 0; base < kAcfFftSize; base += 4)
        {
            for (int j = 0; j < 2; ++j)
            {
                const float wr = (j == 0) ? c4_0 : c4_1;
                const float wi = (j == 0) ? s4_0 : s4_1;
                const int a = base + j, b = a + 2;
                const float br = rPtr[b], bi = iPtr[b];
                const float tr = br * wr - bi * wi;
                const float ti = br * wi + bi * wr;
                rPtr[b] = rPtr[a] - tr; iPtr[b] = iPtr[a] - ti;
                rPtr[a] += tr;          iPtr[a] += ti;
            }
        }
        size_t stageOffset = 0;
        for (int len = 8; len <= kAcfFftSize; len <<= 1)
        {
            const int half = len >> 1;
            const float* wCos = tbl.stageCos.data() + stageOffset;
            const float* wSin = tbl.stageSin.data() + stageOffset;
            stageOffset += (size_t) half;

            for (int base = 0; base < kAcfFftSize; base += len)
            {
                for (int j = 0; j < half; ++j)
                {
                    const float wr = wCos[j];
                    const float wi = wSin[j] * sinSign;
                    const int a = base + j, b = a + half;
                    const float br = rPtr[b], bi = iPtr[b];
                    const float tr = br * wr - bi * wi;
                    const float ti = br * wi + bi * wr;
                    rPtr[b] = rPtr[a] - tr; iPtr[b] = iPtr[a] - ti;
                    rPtr[a] += tr;          iPtr[a] += ti;
                }
            }
        }
        if (inverse)
        {
            constexpr float invN = 1.0f / (float) kAcfFftSize;
            for (int i = 0; i < kAcfFftSize; ++i)
            {
                rPtr[i] *= invN;
                iPtr[i] *= invN;
            }
        }
#endif
    }

    void syncUpdate()
    {
        if (writeTotal < 64)
            return;

        // 1) 构建主导单声道分析窗（抗反相 L = -R：当 L+R 能量远小于 L²+R² 时改用能量更大一侧）
        const int    rawNeeded = kAcfWindowSize * decim;
        const std::uint64_t endPos = writeTotal;
        const std::uint64_t oldest = (writeTotal > (std::uint64_t) kRawRingSize)
                                         ? (writeTotal - (std::uint64_t) kRawRingSize)
                                         : 0;

        auto readMonoOrChannel = [&] (int idx, bool useLOnly, bool useROnly) -> float
        {
            const int backStart = (kAcfWindowSize - idx) * decim;
            if ((std::uint64_t) backStart > endPos)
                return 0.0f;

            const std::uint64_t base = endPos - (std::uint64_t) backStart;
            float acc = 0.0f;
            for (int d = 0; d < decim; ++d)
            {
                const std::uint64_t p = base + (std::uint64_t) d;
                if (p < oldest || p >= endPos)
                    continue;
                const size_t maskPos = (size_t) (p & (std::uint64_t) kRawRingMask);
                if (useLOnly)      acc += rawL[maskPos];
                else if (useROnly) acc += rawR[maskPos];
                else               acc += 0.5f * (rawL[maskPos] + rawR[maskPos]);
            }
            return acc / (float) decim;
        };

        bool useLOnly = (triggerChannel == 0);
        bool useROnly = (triggerChannel == 1);

        if (triggerChannel == 2)
        {
            // 快速采样检查立体声能量与反相状态（每 4 个样本抽查一次）
            double eL = 0.0, eR = 0.0, eSum = 0.0;
            const int checkSpan = std::min (rawNeeded, (int) std::min<std::uint64_t> (writeTotal, (std::uint64_t) kRawRingSize));
            const std::uint64_t startCheck = endPos - (std::uint64_t) checkSpan;
            for (int i = 0; i < checkSpan; i += 4)
            {
                const size_t pos = (size_t) ((startCheck + (std::uint64_t) i) & (std::uint64_t) kRawRingMask);
                const double l = (double) rawL[pos];
                const double r = (double) rawR[pos];
                eL   += l * l;
                eR   += r * r;
                eSum += (l + r) * (l + r) * 0.25;
            }
            // 若左右强烈反相（L+R 抵消 >75%），改用能量更高的一侧作为共享触发源
            if (eSum < 0.125 * (eL + eR))
            {
                useLOnly = (eL >= eR);
                useROnly = ! useLOnly;
            }
        }

        double rawEnergy = 0.0;
        const float dcBias = useLOnly ? dcEstL : (useROnly ? dcEstR : 0.5f * (dcEstL + dcEstR));
        for (int i = 0; i < kAcfWindowSize; ++i)
        {
            const float s = readMonoOrChannel (i, useLOnly, useROnly) - dcBias;
            fftRe[(size_t) i] = s;
            rawEnergy += (double) s * (double) s;
        }

        const float rms = (float) std::sqrt (rawEnergy / (double) kAcfWindowSize);

        // 静音保护：低于约 -66 dBFS 直接清零滤波窗与锁定标记，避免残余周期鬼影
        if (rms < 5.0e-4f)
        {
            filteredMono.fill (0.0f);
            yEndAbsPos        = endPos;
            hasFilteredMono   = true;
            clarity_          = 0.0f;
            pitchLocked       = false;
            pendingPeriodHits = 0;
            if (++silentHops >= 8)
            {
                hasTrackedPeriod = false;
                hasLastTrigger   = false;
            }
            return;
        }
        silentHops = 0;

        const auto& taper = sharedTables().edgeTaper;
#if defined(Y2K_OSCSYNC_SSE2)
        for (int i = 0; i < kAcfWindowSize; i += 4)
            _mm_storeu_ps (fftRe.data() + i, _mm_mul_ps (_mm_loadu_ps (fftRe.data() + i), _mm_loadu_ps (taper.data() + i)));
#elif defined(Y2K_OSCSYNC_NEON)
        for (int i = 0; i < kAcfWindowSize; i += 4)
            vst1q_f32 (fftRe.data() + i, vmulq_f32 (vld1q_f32 (fftRe.data() + i), vld1q_f32 (taper.data() + i)));
#else
        for (int i = 0; i < kAcfWindowSize; ++i)
            fftRe[(size_t) i] *= taper[(size_t) i];
#endif
        std::memset (fftRe.data() + kAcfWindowSize, 0, (size_t) (kAcfFftSize - kAcfWindowSize) * sizeof (float));
        std::memset (fftIm.data(), 0, (size_t) kAcfFftSize * sizeof (float));

        // 2) 正向 4096 点 FFT
        runFft (false);

        // 3) 4 阶低通频域加权 Xf[k] = X[k] * w[k]，并求最大谱幅以平衡浮点精度
        //    注意：bin 0 保留在 Xf[0] 中（避免 1.5 周期超低频波形因截断均值非零而被抬偏过零点），
        //    但自相关功率谱 P[0] 仍置 0，彻底隔离任何残余直流偏置。
        fftIm[0] = 0.0f;
        const float dcRef = std::abs (fftRe[0]) * 0.25f;
        float maxMagSq = dcRef * dcRef;

        for (int k = 1; k < kHalfBins; ++k)
        {
            const float w = freqWeight[(size_t) k];
            const float rPos = fftRe[(size_t) k] * w;
            const float iPos = fftIm[(size_t) k] * w;
            fftRe[(size_t) k] = rPos;
            fftIm[(size_t) k] = iPos;

            // 保持实信号的共轭对称
            const int mk = kAcfFftSize - k;
            fftRe[(size_t) mk] =  rPos;
            fftIm[(size_t) mk] = -iPos;

            const float magSq = rPos * rPos + iPos * iPos;
            if (magSq > maxMagSq) maxMagSq = magSq;
        }
        {
            const float wNyq = freqWeight[(size_t) kHalfBins];
            fftRe[(size_t) kHalfBins] *= wNyq;
            fftIm[(size_t) kHalfBins]  = 0.0f;
            const float nyqSq = fftRe[(size_t) kHalfBins] * fftRe[(size_t) kHalfBins];
            if (nyqSq > maxMagSq) maxMagSq = nyqSq;
        }
        const float maxMag = std::sqrt (maxMagSq);

        if (maxMag < 1.0e-9f)
        {
            filteredMono.fill (0.0f);
            yEndAbsPos      = endPos;
            hasFilteredMono = true;
            clarity_        = 0.0f;
            pitchLocked     = false;
            return;
        }

        // 4) 单次复合 IFFT 同时求得：
        //      re[n] = y[n]（零相位低通参考波形）
        //      im[n] = r[n] / maxMag（加权线性自相关）
        const float invMaxMag = 1.0f / maxMag;
        for (int k = 1; k < kHalfBins; ++k)
        {
            const float rPos = fftRe[(size_t) k];
            const float iPos = fftIm[(size_t) k];
            const float pScaled = (rPos * rPos + iPos * iPos) * invMaxMag;
            fftIm[(size_t) k]               += pScaled;
            fftIm[(size_t) (kAcfFftSize - k)] += pScaled;
        }
        {
            const float rNyq = fftRe[(size_t) kHalfBins];
            fftIm[(size_t) kHalfBins] += (rNyq * rNyq) * invMaxMag;
        }

        runFft (true);

        // 保存零相位滤波参考波形（供亚样本正向过零锁定）
        for (int i = 0; i < kAcfWindowSize; ++i)
            filteredMono[(size_t) i] = fftRe[(size_t) i];
        yEndAbsPos      = endPos;
        hasFilteredMono = true;

        // 5) McLeod NSDF 无偏归一化自相关（消除三角窗衰减导致的八度上跳）
        double m = 0.0;
        for (int i = 0; i < kAcfWindowSize; ++i)
        {
            const double v = (double) fftRe[(size_t) i];
            m += v * v;
        }
        m *= 2.0;

        double tailEnergy = 0.0;
        for (int i = kAcfWindowSize; i < kAcfFftSize; ++i)
        {
            const double v = (double) fftRe[(size_t) i];
            tailEnergy += v * v;
        }

        if (m <= 1.0e-12)
        {
            clarity_    = 0.0f;
            pitchLocked = false;
            return;
        }

        nsdf[0] = 1.0f;
        const double rScale = (double) maxMag;
        for (int tau = 1; tau <= maxLag + 2 && tau < kAcfWindowSize; ++tau)
        {
            const double a = (double) fftRe[(size_t) (tau - 1)];
            const double b = (double) fftRe[(size_t) (kAcfWindowSize - tau)];
            m -= (a * a + b * b);
            const double denom = std::max (m + tailEnergy, 1.0e-12);
            const double rVal  = (double) fftIm[(size_t) tau] * rScale;
            nsdf[(size_t) tau] = (float) std::clamp ((2.0 * rVal) / denom, -1.0, 1.0);
        }

        // 6) 找所有正瓣局部峰（严格跳过零延迟主瓣，直到第一次过零转负后才开始记录）
        struct Peak { float lag; float val; };
        std::array<Peak, 64> peaks {};
        int peakCount = 0;

        int tau = 1;
        while (tau <= maxLag && nsdf[(size_t) tau] > 0.0f)
            ++tau;

        int   curMaxIdx = -1;
        float curMaxVal = 0.0f;

        for (; tau <= maxLag; ++tau)
        {
            const float v = nsdf[(size_t) tau];
            if (v > 0.0f)
            {
                if (tau >= minLag && v > curMaxVal)
                {
                    curMaxVal = v;
                    curMaxIdx = tau;
                }
            }
            else if (curMaxIdx >= minLag)
            {
                if (peakCount < (int) peaks.size())
                    peaks[(size_t) peakCount++] = { refinePeakLag (curMaxIdx), curMaxVal };
                curMaxIdx = -1;
                curMaxVal = 0.0f;
            }
        }
        if (curMaxIdx >= minLag && peakCount < (int) peaks.size())
            peaks[(size_t) peakCount++] = { refinePeakLag (curMaxIdx), curMaxVal };

        if (peakCount == 0)
        {
            clarity_    *= 0.7f;
            pitchLocked  = (clarity_ >= 0.25f && hasTrackedPeriod);
            return;
        }

        float globalMaxVal = 0.0f;
        for (int i = 0; i < peakCount; ++i)
            if (peaks[(size_t) i].val > globalMaxVal)
                globalMaxVal = peaks[(size_t) i].val;

        if (globalMaxVal < 0.25f)
        {
            clarity_          = globalMaxVal;
            pitchLocked       = false;
            pendingPeriodHits = 0;
            return;
        }

        // McLeod 关键峰策略：取第一个达到 0.80 * globalMaxVal 的正峰（对应真实基频周期 T）
        constexpr float kKeyPeakFrac = 0.80f;
        const float     keyThresh    = globalMaxVal * kKeyPeakFrac;

        Peak chosen = peaks[0];
        for (int i = 0; i < peakCount; ++i)
        {
            if (peaks[(size_t) i].val >= keyThresh)
            {
                chosen = peaks[(size_t) i];
                break;
            }
        }

        // 7) 抗八度跳变滞回：若旧跟踪周期附近仍有较强峰，优先维持原周期，避免 T ↔ 2T 闪跳
        if (hasTrackedPeriod)
        {
            const float prevLagDecim = smoothedPeriod / (float) decim;
            const Peak* nearPrev     = nullptr;
            const Peak* nearHalf     = nullptr;

            for (int i = 0; i < peakCount; ++i)
            {
                const float relPrev = std::abs (peaks[(size_t) i].lag - prevLagDecim) / std::max (1.0f, prevLagDecim);
                if (relPrev < 0.12f && (nearPrev == nullptr || peaks[(size_t) i].val > nearPrev->val))
                    nearPrev = &peaks[(size_t) i];

                const float halfLag = prevLagDecim * 0.5f;
                if (halfLag >= (float) minLag)
                {
                    const float relHalf = std::abs (peaks[(size_t) i].lag - halfLag) / std::max (1.0f, halfLag);
                    if (relHalf < 0.08f && (nearHalf == nullptr || peaks[(size_t) i].val > nearHalf->val))
                        nearHalf = &peaks[(size_t) i];
                }
            }

            if (nearPrev != nullptr && nearPrev->val >= globalMaxVal * 0.72f)
            {
                const bool halfIsClearlyFundamental =
                    (nearHalf != nullptr && nearHalf->val >= globalMaxVal * 0.88f);
                const bool chosenIsMuchStronger =
                    (chosen.val > nearPrev->val + 0.12f);

                if (! halfIsClearlyFundamental && ! chosenIsMuchStronger)
                    chosen = *nearPrev;
            }
        }

        const float detectedPeriod = chosen.lag * (float) decim;
        rawPeriod   = detectedPeriod;
        clarity_    = chosen.val;
        pitchLocked = (clarity_ >= 0.30f);

        // 8) 周期时间平滑与新音符快速锁定
        if (! hasTrackedPeriod)
        {
            smoothedPeriod    = detectedPeriod;
            hasTrackedPeriod  = true;
            pendingPeriodHits = 0;
        }
        else
        {
            const float relChange = std::abs (detectedPeriod - smoothedPeriod) / std::max (1.0f, smoothedPeriod);
            if (relChange <= 0.15f)
            {
                // 同音高微抖动：平滑滤波消除逐帧锯齿
                smoothedPeriod   += (detectedPeriod - smoothedPeriod) * 0.25f;
                pendingPeriodHits = 0;
            }
            else if (chosen.val >= 0.82f)
            {
                // 清晰的新音符起音：立即切到新周期
                smoothedPeriod    = detectedPeriod;
                pendingPeriodHits = 0;
                hasLastTrigger    = false;
            }
            else
            {
                // 中等置信度大跳变：连续 2 次 syncUpdate（~10ms）一致再切换，防偶发八度误锁
                if (pendingPeriodHits > 0
                    && std::abs (detectedPeriod - pendingPeriod) / std::max (1.0f, pendingPeriod) < 0.08f)
                {
                    ++pendingPeriodHits;
                    pendingPeriod = 0.5f * (pendingPeriod + detectedPeriod);
                    if (pendingPeriodHits >= 2)
                    {
                        smoothedPeriod    = pendingPeriod;
                        pendingPeriodHits = 0;
                        hasLastTrigger    = false;
                    }
                }
                else
                {
                    pendingPeriod     = detectedPeriod;
                    pendingPeriodHits = 1;
                }
            }
        }
    }

    float refinePeakLag (int idx) const noexcept
    {
        if (idx <= 1 || idx >= kAcfWindowSize - 2)
            return (float) idx;

        const float yL = nsdf[(size_t) (idx - 1)];
        const float yC = nsdf[(size_t) idx];
        const float yR = nsdf[(size_t) (idx + 1)];
        const float denom = yL - 2.0f * yC + yR;
        if (std::abs (denom) < 1.0e-9f)
            return (float) idx;

        const float delta = std::clamp (0.5f * (yL - yR) / denom, -0.5f, 0.5f);
        return (float) idx + delta;
    }

    // 把 filteredMono 浮点下标 k ∈ [0, kAcfWindowSize - 1] 转换为原始全采样率绝对位置
    // filteredMono[kAcfWindowSize - 1] 对应样本区间 [yEndAbsPos - decim, yEndAbsPos - 1]，
    // 其精确中心位置为 yEndAbsPos - 0.5 * (decim + 1)
    double filteredIndexToAbsPos (double k) const noexcept
    {
        return (double) yEndAbsPos
             - 0.5 * (double) (decim + 1)
             - ((double) (kAcfWindowSize - 1) - k) * (double) decim;
    }

    double absPosToFilteredIndex (double absPos) const noexcept
    {
        return (double) (kAcfWindowSize - 1)
             - ((double) yEndAbsPos - 0.5 * (double) (decim + 1) - absPos) / (double) decim;
    }

    // 在零相位低通参考波形 filteredMono 中寻找亚样本正向过零，优先维持跨帧相位连续性
    double findLockedRisingZeroCrossing (double targetAbsPos, double T)
    {
        const double Tdecim = std::max (4.0, T / (double) decim);
        constexpr int kMargin = 32;
        const int iMin = kMargin;
        const int iMax = kAcfWindowSize - 1 - kMargin;

        auto findBestInRange = [&] (int lo, int hi, double preferK, bool preferBySlope) -> double
        {
            lo = std::clamp (lo, iMin, iMax);
            hi = std::clamp (hi, iMin, iMax);

            bool   found     = false;
            double bestK     = preferK;
            double bestScore = -1.0e18;

            for (int i = lo + 1; i <= hi; ++i)
            {
                const float prev = filteredMono[(size_t) (i - 1)];
                const float cur  = filteredMono[(size_t) i];
                if (prev < 0.0f && cur >= 0.0f)
                {
                    const float diff = cur - prev;
                    const double frac = (diff > 1.0e-12f) ? (double) (-prev / diff) : 0.0;
                    const double zK   = (double) (i - 1) + std::clamp (frac, 0.0, 1.0);

                    const double dist  = std::abs (zK - preferK);
                    const double slope = (double) diff;
                    const double score = preferBySlope
                                             ? (slope * 4.0 - dist / std::max (1.0, Tdecim) * 0.15)
                                             : (-dist);
                    if (! found || score > bestScore)
                    {
                        found     = true;
                        bestScore = score;
                        bestK     = zK;
                    }
                }
            }

            return found ? bestK : -1.0;
        };

        const double targetK = std::clamp (absPosToFilteredIndex (targetAbsPos),
                                           (double) iMin, (double) iMax);

        // 1) 相位连续性追踪：从上一帧的触发位置按整数倍周期 T 推演到 targetAbsPos 附近
        if (hasLastTrigger && pitchLocked && T > 4.0)
        {
            const double steps = std::round ((targetAbsPos - lastTriggerAbsPos) / T);
            const double predAbs = lastTriggerAbsPos + steps * T;
            const double predK   = absPosToFilteredIndex (predAbs);

            if (predK >= (double) iMin && predK <= (double) iMax)
            {
                const int tol = std::max (3, (int) std::round (Tdecim * 0.25));
                const double zK = findBestInRange ((int) std::floor (predK) - tol,
                                                   (int) std::ceil  (predK) + tol,
                                                   predK,
                                                   false);
                if (zK >= 0.0)
                {
                    const double absZ = filteredIndexToAbsPos (zK);
                    lastTriggerAbsPos = absZ;
                    hasLastTrigger    = true;
                    return absZ;
                }
            }
        }

        // 2) 全周期内搜索最干净（斜率最大）的正向过零点
        //    确保搜索窗口宽度至少覆盖 1.05 * Tdecim（即使 targetK 靠近右边界 iMax 也不截断漏找）
        const int halfSpan = std::max (8, (int) std::ceil (Tdecim * 0.60));
        int searchLo = (int) std::floor (targetK) - halfSpan;
        int searchHi = (int) std::ceil  (targetK) + halfSpan;
        const int minWidth = (int) std::ceil (Tdecim * 1.08);
        if (searchHi > iMax)
        {
            searchHi = iMax;
            searchLo = std::min (searchLo, searchHi - minWidth);
        }
        if (searchLo < iMin)
        {
            searchLo = iMin;
            searchHi = std::max (searchHi, searchLo + minWidth);
        }
        double zK = findBestInRange (searchLo, searchHi, targetK, true);
        if (zK < 0.0)
        {
            // 放宽到整段参考窗
            zK = findBestInRange (iMin, iMax, targetK, false);
        }

        if (zK >= 0.0)
        {
            const double absZ = filteredIndexToAbsPos (zK);
            lastTriggerAbsPos = absZ;
            hasLastTrigger    = true;
            return absZ;
        }

        // 无过零点（纯直流/极低频未过零）：退回目标位置，不跳变、不产生 NaN
        return targetAbsPos;
    }

    void extractRawSlice (double startAbs,
                          double spanSamples,
                          std::vector<float>& outL,
                          std::vector<float>& outR) const
    {
        const int totalOut = std::max (2, (int) std::ceil (spanSamples)) + 1 + kGuardSamples * 2;
        outL.resize ((size_t) totalOut);
        outR.resize ((size_t) totalOut);

        for (int i = 0; i < totalOut; ++i)
        {
            const double pos = startAbs + (double) (i - kGuardSamples);
            outL[(size_t) i] = sampleRingLinear (rawL, pos);
            outR[(size_t) i] = sampleRingLinear (rawR, pos);
        }
    }

    void extractFoldedSlice (double startAbs,
                             double spanSamples,
                             double T,
                             float foldMix,
                             std::vector<float>& outL,
                             std::vector<float>& outR) const
    {
        const int totalOut = std::max (2, (int) std::ceil (spanSamples)) + 1 + kGuardSamples * 2;
        outL.resize ((size_t) totalOut);
        outR.resize ((size_t) totalOut);

        if (foldMix <= 0.01f || T < 8.0)
        {
            extractRawSlice (startAbs, spanSamples, outL, outR);
            return;
        }

        // 周期折叠叠加权重（最多 4 周期：当前周期权重 1.0，历史周期按 0.68^m 衰减并由 foldMix 调制）
        float w[kMaxFoldPeriods];
        w[0] = 1.0f;
        float decay = 0.68f;
        for (int m = 1; m < kMaxFoldPeriods; ++m)
        {
            w[m] = foldMix * decay;
            decay *= 0.68f;
        }

        const double oldest = (writeTotal > (std::uint64_t) kRawRingSize)
                                  ? (double) (writeTotal - (std::uint64_t) kRawRingSize)
                                  : 0.0;

        for (int i = 0; i < totalOut; ++i)
        {
            const double basePos = startAbs + (double) (i - kGuardSamples);
            float sumL = sampleRingLinear (rawL, basePos);
            float sumR = sampleRingLinear (rawR, basePos);
            float wSum = 1.0f;

            for (int m = 1; m < kMaxFoldPeriods; ++m)
            {
                const double foldedPos = basePos - (double) m * T;
                if (foldedPos < oldest)
                    break;

                const float wm = w[m];
                sumL += wm * sampleRingLinear (rawL, foldedPos);
                sumR += wm * sampleRingLinear (rawR, foldedPos);
                wSum += wm;
            }

            const float invW = 1.0f / wSum;
            outL[(size_t) i] = sumL * invW;
            outR[(size_t) i] = sumR * invW;
        }
    }

    // ---- 连续原始立体声环 ----
    std::array<float, kRawRingSize> rawL {};
    std::array<float, kRawRingSize> rawR {};
    std::uint64_t writeTotal = 0;
    int           hopCounter = 0;
    float         dcAlpha    = 0.00013f;
    float         dcEstL     = 0.0f;
    float         dcEstR     = 0.0f;

    // ---- 采样率与抽取配置 ----
    double sampleRate    = 48000.0;
    double effSampleRate = 48000.0;
    int    decim         = 1;
    int    minLag        = 24;
    int    maxLag        = 1600;
    int    triggerChannel = 2; // 0=L, 1=R, 2=stereo dominant
    bool   prepared      = false;

    // ---- FFT 工作区（只读旋转因子与边缘窗已提升至 StaticFftTables 进程级共享）----
    alignas(16) std::array<float, kHalfBins + 1>  freqWeight {};
    alignas(16) std::array<float, kAcfFftSize>    fftRe {};
    alignas(16) std::array<float, kAcfFftSize>    fftIm {};
    alignas(16) std::array<float, kAcfWindowSize> nsdf {};

    // ---- 零相位低通滤波参考窗（供亚样本过零触发）----
    std::array<float, kAcfWindowSize> filteredMono {};
    std::uint64_t yEndAbsPos      = 0;
    bool          hasFilteredMono = false;

    // ---- 周期跟踪与相位连续性状态 ----
    float  smoothedPeriod    = 480.0f;
    float  rawPeriod         = 480.0f;
    float  pendingPeriod     = 0.0f;
    int    pendingPeriodHits = 0;
    float  clarity_          = 0.0f;
    bool   pitchLocked       = false;
    bool   hasTrackedPeriod  = false;
    int    silentHops        = 0;
    double lastTriggerAbsPos = 0.0;
    bool   hasLastTrigger    = false;
};

} // namespace y2k::osc
