#include "source/analysis/LoudnessMeter.h"
#include <cmath>
#include <numeric>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define Y2K_LOUDNESS_SSE2 1
#elif defined(_M_ARM64) || defined(__aarch64__)
    #include <arm_neon.h>
    #define Y2K_LOUDNESS_NEON 1
#endif

// ==========================================================
// True Peak 多相插值核（4× 过采样，窗函数 sinc，12 抽头/相位）
//
//   v3.0.1 重写：旧表是手写的，phase2（半样本相位）系数和只有 0.3806
//   （DC 增益 -8.4 dB），采样点之间的峰值被严重低估 → True Peak 偏小。
//   现改为运行时按公式生成，并**每相单独归一化到 DC 增益 = 1**：
//     h[i] = sinc(i - (5 + p/4)) × Hann(i)
//   相位 0（整数延迟）退化为单抽头直通，等价于把原始采样也计入峰值（BS.1770 要求
//   TP 不小于 Sample Peak）。
// ==========================================================
void LoudnessMeter::initTruePeakCoeffs (float (&out)[tpOversample][tpFirLen]) noexcept
{
    constexpr int    kCenter = 5;   // 整数延迟抽头（history[5] = 5 个样本前）
    constexpr double kPi     = juce::MathConstants<double>::pi;

    for (int p = 0; p < tpOversample; ++p)
    {
        const double d = (double) kCenter + (double) p / (double) tpOversample;

        double h[tpFirLen] {};
        double sum = 0.0;

        for (int i = 0; i < tpFirLen; ++i)
        {
            const double t    = (double) i - d;
            const double sinc = (std::abs (t) < 1.0e-9) ? 1.0
                                                        : std::sin (kPi * t) / (kPi * t);
            // Hann 窗（以 12 抽头窗口中心为对称轴）
            const double w    = 0.5 - 0.5 * std::cos (2.0 * kPi * ((double) i + 0.5)
                                                        / (double) tpFirLen);
            h[i] = sinc * w;
            sum += h[i];
        }

        const double norm = (std::abs (sum) > 1.0e-12) ? (1.0 / sum) : 0.0;
        for (int i = 0; i < tpFirLen; ++i)
            out[p][i] = (float) (h[i] * norm);
    }
}

// ==========================================================
// TruePeakState::interpolate
// ==========================================================
float LoudnessMeter::TruePeakState::interpolate (int phase,
                                                 const float (&coeffs)[tpOversample][tpFirLen]) const noexcept
{
    const float* win = windowPtr();
    float sum = 0.0f;
    for (int i = 0; i < tpFirLen; ++i)
        sum += coeffs[phase][i] * win[i];
    return sum;
}

// ==========================================================
// K-weighting 系数计算（ITU-R BS.1770-4 附录 1）
// 两级 biquad：
//   Stage 1：高频搁架（pre-filter）
//   Stage 2：高通（RLB-weighting）
// ==========================================================
void LoudnessMeter::calcKWeightingCoeffs(double sr,
                                          BiquadCoeffs& pre,
                                          BiquadCoeffs& rlb)
{
    // ---- Stage 1: High-shelf pre-filter ----
    // 参考：ITU-R BS.1770-4 Table 1
    const double db  =  3.999843853973347;
    const double f0  = 1681.974450955533;
    const double Q   =  0.7071752369554196;
    const double K   = std::tan(juce::MathConstants<double>::pi * f0 / sr);
    const double Vh  = std::pow(10.0, db / 20.0);
    const double Vb  = std::pow(Vh, 0.4996667741545416);
    const double a0  = 1.0 + K / Q + K * K;
    pre.b0 = (Vh + Vb * K / Q + K * K) / a0;
    pre.b1 = 2.0 * (K * K - Vh) / a0;
    pre.b2 = (Vh - Vb * K / Q + K * K) / a0;
    pre.a1 = 2.0 * (K * K - 1.0) / a0;
    pre.a2 = (1.0 - K / Q + K * K) / a0;

    // ---- Stage 2: High-pass RLB filter ----
    const double f1 = 38.13547087602444;
    const double Q1 =  0.5003270373238773;
    const double K1 = std::tan(juce::MathConstants<double>::pi * f1 / sr);
    const double a0b = 1.0 + K1 / Q1 + K1 * K1;
    rlb.b0 =  1.0;
    rlb.b1 = -2.0;
    rlb.b2 =  1.0;
    rlb.a1 = 2.0 * (K1 * K1 - 1.0) / a0b;
    rlb.a2 = (1.0 - K1 / Q1 + K1 * K1) / a0b;
}

// ==========================================================
// applyKWeighting
// ==========================================================
double LoudnessMeter::applyKWeighting(double sample, ChannelFilter& ch) const noexcept
{
    double s1 = ch.stage1.process(sample, preFilterCoeffs);
    double s2 = ch.stage2.process(s1,     rlbFilterCoeffs);
    return s2;
}

// ==========================================================
// LoudnessMeter
// ==========================================================
LoudnessMeter::LoudnessMeter()
{
    // True Peak 多相插值核（与采样率无关，构造时生成一次）+ 转置 4 通道 SIMD 核 + 精确 L1 上界增益
    initTruePeakCoeffs (tpFirCoeffs);
    float maxL1 = 1.0f;
    for (int p = 0; p < tpOversample; ++p)
    {
        float l1 = 0.0f;
        for (int t = 0; t < tpFirLen; ++t)
        {
            tpFirTransposed[t][p] = tpFirCoeffs[p][t];
            l1 += std::abs (tpFirCoeffs[p][t]);
        }
        if (l1 > maxL1)
            maxL1 = l1;
    }
    tpMaxPhaseL1Gain = maxL1 * 1.0001f;

    // 默认按 44100 Hz 预分配全部环形缓冲与门控块容量
    prepare (44100.0, 512);
}

void LoudnessMeter::prepare(double sr, int /*samplesPerBlock*/)
{
    const double safeSr = (std::isfinite (sr) && sr >= 8000.0)
                              ? juce::jmin (sr, 768000.0)
                              : 8000.0;
    sampleRate = safeSr;
    calcKWeightingCoeffs (safeSr, preFilterCoeffs, rlbFilterCoeffs);

    // 100ms 子块（门控块 400ms = 4 个子块，步进 100ms），保证 >= 1 防止低采样率除零
    momentaryBlockSize  = juce::jmax (1, juce::roundToInt (safeSr * 0.1));
    momentaryWriteCount = 0;
    momentarySumL = momentarySumR = 0.0;

    // Momentary 实时滑动窗口（400ms）与 RMS 100ms 窗口预分配
    momentaryWindowSize = juce::jmax (1, juce::roundToInt (safeSr * 0.4));
    rmsWindowSize       = juce::jmax (1, juce::roundToInt (safeSr * 0.1));

    momentaryHistL.assign ((size_t) momentaryWindowSize, 0.0);
    momentaryHistR.assign ((size_t) momentaryWindowSize, 0.0);
    rmsHistL.assign ((size_t) rmsWindowSize, 0.0);
    rmsHistR.assign ((size_t) rmsWindowSize, 0.0);

    reset();
}

void LoudnessMeter::reset()
{
    filterL.reset();
    filterR.reset();
    maxPeakLinear=0; measuredSamples=maxPeakIndex=0; blockPeakIndex=-1;
    tpL.reset();
    tpR.reset();

    momentaryWriteCount = 0;
    momentarySumL = momentarySumR = 0.0;

    momentaryHistCount = 0;
    momentaryHistWrite = 0;
    momentarySlideSumL = momentarySlideSumR = 0.0;

    energy100Count = 0;
    energy100Write = 0;

    if (gatedTotalCount > 0 && gatedMinBin <= gatedMaxBin)
    {
        const int lo = juce::jlimit (0, kGatedHistBins - 1, gatedMinBin);
        const int hi = juce::jlimit (lo, kGatedHistBins - 1, gatedMaxBin);
        std::fill (gatedHistCount.begin()  + lo, gatedHistCount.begin()  + hi + 1, (juce::uint64) 0);
        std::fill (gatedHistEnergy.begin() + lo, gatedHistEnergy.begin() + hi + 1, 0.0);
    }
    else
    {
        gatedHistCount.fill (0);
        gatedHistEnergy.fill (0.0);
    }
    gatedTotalCount = 0;
    gatedMinBin     = kGatedHistBins;
    gatedMaxBin     = -1;

    silenceSamples = 0.0;

    rmsHistCount = 0;
    rmsHistWrite = 0;
    rmsSumL = rmsSumR = 0.0;

    {
        const juce::SpinLock::ScopedLockType sl(snapshotLock);
        snapshot = Snapshot{};
    }
}

// ==========================================================
// pushStereo —— 音频线程
// ==========================================================
void LoudnessMeter::pushStereo(const float* left, const float* right, int numSamples, int numChannels)
{
    if (left == nullptr || right == nullptr || numSamples <= 0)
        return;

    // 单声道输入的计权（v3.0.1 修复 +3.01 dB）：
    //   单声道时调用方把同一路信号同时传给 left/right，若按立体声各算一遍，
    //   能量 = p + p = 2p → LUFS 比参考表高 10*log10(2) = 3.01 dB。
    //   这里把每个通道的能量按 1/2 分摊：0.5p + 0.5p = p，等价于 BS.1770 里
    //   "1 个通道、G = 1.0" 的定义。
    const double chWeight = (numChannels <= 1) ? 0.5 : 1.0;
    const double w        = std::sqrt (chWeight);

    const int momWin = juce::jmax (1, momentaryWindowSize);
    const int rmsWin = juce::jmax (1, rmsWindowSize);
    const int momBlk = juce::jmax (1, momentaryBlockSize);

    filterL.ensureHealthy();
    filterR.ensureHealthy();
    if (! std::isfinite (tpL.peak) || tpL.peak < 0.0f) tpL.peak = 0.0f;
    if (! std::isfinite (tpR.peak) || tpR.peak < 0.0f) tpR.peak = 0.0f;

    const float invMaxL1 = 1.0f / tpMaxPhaseL1Gain;

#if defined(Y2K_LOUDNESS_SSE2)
    const __m128 absMask = _mm_castsi128_ps (_mm_set1_epi32 (0x7fffffff));
    auto updateTruePeakSimd = [&] (TruePeakState& tp, float sample) noexcept
    {
        tp.push (sample);
        const float* win = tp.windowPtr();
        const __m128 w0 = _mm_and_ps (_mm_loadu_ps (win),     absMask);
        const __m128 w1 = _mm_and_ps (_mm_loadu_ps (win + 4), absMask);
        const __m128 w2 = _mm_and_ps (_mm_loadu_ps (win + 8), absMask);
        __m128 m = _mm_max_ps (_mm_max_ps (w0, w1), w2);
        m = _mm_max_ps (m, _mm_shuffle_ps (m, m, _MM_SHUFFLE (2, 3, 0, 1)));
        m = _mm_max_ps (m, _mm_shuffle_ps (m, m, _MM_SHUFFLE (1, 0, 3, 2)));
        const float winMaxAbs = _mm_cvtss_f32 (m);
        // 精确数学上界短路：任意相位的内积绝对值 <= winMaxAbs * maxPhaseL1Gain（100% 0-ULP 无损跳过）
        if (winMaxAbs <= tp.peak * invMaxL1)
            return;

        __m128 acc = _mm_mul_ps (_mm_set1_ps (win[0]), _mm_loadu_ps (tpFirTransposed[0]));
        for (int t = 1; t < tpFirLen; ++t)
            acc = _mm_add_ps (acc, _mm_mul_ps (_mm_set1_ps (win[t]), _mm_loadu_ps (tpFirTransposed[t])));
        acc = _mm_and_ps (acc, absMask);
        acc = _mm_max_ps (acc, _mm_shuffle_ps (acc, acc, _MM_SHUFFLE (2, 3, 0, 1)));
        acc = _mm_max_ps (acc, _mm_shuffle_ps (acc, acc, _MM_SHUFFLE (1, 0, 3, 2)));
        const float interpMax = _mm_cvtss_f32 (acc);
        if (std::isfinite (interpMax) && interpMax > tp.peak)
            tp.peak = interpMax;
    };
#elif defined(Y2K_LOUDNESS_NEON)
    auto updateTruePeakSimd = [&] (TruePeakState& tp, float sample) noexcept
    {
        tp.push (sample);
        const float* win = tp.windowPtr();
        const float32x4_t w0 = vabsq_f32 (vld1q_f32 (win));
        const float32x4_t w1 = vabsq_f32 (vld1q_f32 (win + 4));
        const float32x4_t w2 = vabsq_f32 (vld1q_f32 (win + 8));
        const float winMaxAbs = vmaxvq_f32 (vmaxq_f32 (vmaxq_f32 (w0, w1), w2));
        if (winMaxAbs <= tp.peak * invMaxL1)
            return;

        float32x4_t acc = vmulq_f32 (vdupq_n_f32 (win[0]), vld1q_f32 (tpFirTransposed[0]));
        for (int t = 1; t < tpFirLen; ++t)
            acc = vaddq_f32 (acc, vmulq_f32 (vdupq_n_f32 (win[t]), vld1q_f32 (tpFirTransposed[t])));
        const float interpMax = vmaxvq_f32 (vabsq_f32 (acc));
        if (std::isfinite (interpMax) && interpMax > tp.peak)
            tp.peak = interpMax;
    };
#else
    auto updateTruePeakSimd = [&] (TruePeakState& tp, float sample) noexcept
    {
        tp.push (sample);
        const float* win = tp.windowPtr();
        float winMaxAbs = 0.0f;
        for (int t = 0; t < tpFirLen; ++t)
            winMaxAbs = juce::jmax (winMaxAbs, std::abs (win[t]));
        if (winMaxAbs <= tp.peak * invMaxL1)
            return;

        for (int ph = 0; ph < tpOversample; ++ph)
        {
            const float interp = std::abs (tp.interpolate (ph, tpFirCoeffs));
            if (std::isfinite (interp) && interp > tp.peak)
                tp.peak = interp;
        }
    };
#endif

    for (int i = 0; i < numSamples; ++i)
    {
        const float rawL = left[i];
        const float rawR = right[i];
        const float fl   = std::isfinite (rawL) ? juce::jlimit (-1.0e6f, 1.0e6f, rawL) : 0.0f;
        const float fr   = std::isfinite (rawR) ? juce::jlimit (-1.0e6f, 1.0e6f, rawR) : 0.0f;
        const double l   = (double) fl;
        const double r   = (double) fr;

        // ---- K-weighting（输入已钳制在 [-1e6, 1e6] 有限值，无逐样本 isfinite 分支）----
        const double kl    = applyKWeightingFast (l, filterL) * w;
        const double kr    = applyKWeightingFast (r, filterR) * w;
        const double kl2   = kl * kl;
        const double kr2   = kr * kr;

        // ---- 累积 100ms 子块均方（供 Short-term / Integrated）----
        momentarySumL += kl2;
        momentarySumR += kr2;
        ++momentaryWriteCount;

        // ---- Momentary 实时滑动窗口（400ms 定长环形缓冲，供 LUFS-M）----
        if (momentaryHistCount < momWin)
        {
            momentaryHistL[(size_t) momentaryHistWrite] = kl2;
            momentaryHistR[(size_t) momentaryHistWrite] = kr2;
            momentarySlideSumL += kl2;
            momentarySlideSumR += kr2;
            ++momentaryHistCount;
        }
        else
        {
            const double oldL2 = momentaryHistL[(size_t) momentaryHistWrite];
            const double oldR2 = momentaryHistR[(size_t) momentaryHistWrite];
            momentaryHistL[(size_t) momentaryHistWrite] = kl2;
            momentaryHistR[(size_t) momentaryHistWrite] = kr2;
            momentarySlideSumL += kl2 - oldL2;
            momentarySlideSumR += kr2 - oldR2;
        }
        if (++momentaryHistWrite >= momWin)
        {
            momentaryHistWrite = 0;
            // 每 400ms 环回精确重算一次滑动和，彻底消除 +36 dB 高增益脉冲后的浮点尾差残留
            double exactL = 0.0, exactR = 0.0;
            for (int j = 0; j < momentaryHistCount; ++j)
            {
                exactL += momentaryHistL[(size_t) j];
                exactR += momentaryHistR[(size_t) j];
            }
            momentarySlideSumL = exactL;
            momentarySlideSumR = exactR;
        }
        if (! std::isfinite (momentarySlideSumL) || momentarySlideSumL < 0.0) momentarySlideSumL = 0.0;
        if (! std::isfinite (momentarySlideSumR) || momentarySlideSumR < 0.0) momentarySlideSumR = 0.0;

        // ---- RMS（100ms 定长环形滑动）----
        {
            const double rl2 = (double) fl * (double) fl;
            const double rr2 = (double) fr * (double) fr;
            if (rmsHistCount < rmsWin)
            {
                rmsHistL[(size_t) rmsHistWrite] = rl2;
                rmsHistR[(size_t) rmsHistWrite] = rr2;
                rmsSumL += rl2;
                rmsSumR += rr2;
                ++rmsHistCount;
            }
            else
            {
                const double oldL2 = rmsHistL[(size_t) rmsHistWrite];
                const double oldR2 = rmsHistR[(size_t) rmsHistWrite];
                rmsHistL[(size_t) rmsHistWrite] = rl2;
                rmsHistR[(size_t) rmsHistWrite] = rr2;
                rmsSumL += rl2 - oldL2;
                rmsSumR += rr2 - oldR2;
            }
            if (++rmsHistWrite >= rmsWin)
            {
                rmsHistWrite = 0;
                double exactL = 0.0, exactR = 0.0;
                for (int j = 0; j < rmsHistCount; ++j)
                {
                    exactL += rmsHistL[(size_t) j];
                    exactR += rmsHistR[(size_t) j];
                }
                rmsSumL = exactL;
                rmsSumR = exactR;
            }
            if (! std::isfinite (rmsSumL) || rmsSumL < 0.0) rmsSumL = 0.0;
            if (! std::isfinite (rmsSumR) || rmsSumR < 0.0) rmsSumR = 0.0;
        }

        // ---- True Peak（双镜像环形缓冲 + 精确 L1 上界短路 + 4 相位并行 SIMD）----
        const float previousPeak=std::max(tpL.peak,tpR.peak);
        updateTruePeakSimd (tpL, fl);
        updateTruePeakSimd (tpR, fr);
        const float newMaximum=std::max(tpL.peak,tpR.peak);
        if (newMaximum>previousPeak) blockPeakIndex=std::max<int64_t>(0,measuredSamples-5);
        if (newMaximum>maxPeakLinear) {
            maxPeakLinear=newMaximum;
            maxPeakIndex=std::max<int64_t>(0,measuredSamples-5);
        }
        ++measuredSamples;

        // ---- 100ms 子块结束 ----
        if (momentaryWriteCount >= momBlk)
        {
            const double rawE100L = momentarySumL / (double) momBlk;
            const double rawE100R = momentarySumR / (double) momBlk;
            const double e100L    = (std::isfinite (rawE100L) && rawE100L >= 0.0) ? rawE100L : 0.0;
            const double e100R    = (std::isfinite (rawE100R) && rawE100R >= 0.0) ? rawE100R : 0.0;

            // Short-term 定长环形队列：最近 30 个 100ms 子块 = 3.0 s（无门限）
            energy100L[(size_t) energy100Write] = e100L;
            energy100R[(size_t) energy100Write] = e100R;
            energy100Write = (energy100Write + 1) % shortTermSubBlocks;
            if (energy100Count < shortTermSubBlocks)
                ++energy100Count;

            // Integrated 门控块：最近 4 个子块 = 400ms（与上一块重叠 300ms）
            if (energy100Count >= gatingSubBlocks)
            {
                double sumL = 0.0, sumR = 0.0;
                for (int j = 0; j < gatingSubBlocks; ++j)
                {
                    const int idx = (energy100Write - 1 - j + shortTermSubBlocks) % shortTermSubBlocks;
                    sumL += energy100L[(size_t) idx];
                    sumR += energy100R[(size_t) idx];
                }

                const double blockMean = (sumL + sumR) / (double) gatingSubBlocks;

                // 绝对门限（-70 LUFS ≈ 1.1725e-7 线性均方）：写入定长精确能量直方图（O(1) 零分配、无时长上限）
                if (std::isfinite (blockMean) && blockMean >= absGateThreshold)
                {
                    const double blockLufs = -0.691 + 10.0 * std::log10 (blockMean);
                    if (std::isfinite (blockLufs))
                    {
                        const int bin = juce::jlimit (0, kGatedHistBins - 1,
                                                      (int) std::floor ((blockLufs - kGatedMinLufs) * kInvGatedBinWidthLu));
                        ++gatedHistCount[(size_t) bin];
                        gatedHistEnergy[(size_t) bin] += blockMean;
                        ++gatedTotalCount;
                        if (bin < gatedMinBin) gatedMinBin = bin;
                        if (bin > gatedMaxBin) gatedMaxBin = bin;
                    }
                }
            }

            momentarySumL = momentarySumR = 0.0;
            momentaryWriteCount = 0;

            updateSnapshot();

            blockPeakIndex=-1;
            tpL.peak = 0.0f;
            tpR.peak = 0.0f;
        }
    }

    filterL.sanitizeEndOfBlock();
    filterR.sanitizeEndOfBlock();

    // ---- Integrated 静音自动重置 ----
    {
        const int rmsN = rmsHistCount;
        if (autoReset && rmsN > 0)
        {
            const double meanSq = (rmsSumL + rmsSumR) / (2.0 * static_cast<double> (rmsN));
            if (! std::isfinite (meanSq) || meanSq < silenceMeanSqThreshold)
            {
                silenceSamples += static_cast<double> (numSamples);
                if (silenceSamples >= sampleRate * silenceResetSeconds)
                {
                    // 精确重算滑动能量和，避免长时间静音后浮点残差导致幽灵读数
                    double exactMomL = 0.0, exactMomR = 0.0;
                    for (int j = 0; j < momentaryHistCount; ++j)
                    {
                        exactMomL += momentaryHistL[(size_t) j];
                        exactMomR += momentaryHistR[(size_t) j];
                    }
                    momentarySlideSumL = exactMomL;
                    momentarySlideSumR = exactMomR;

                    if (gatedTotalCount > 0)
                    {
                        if (gatedMinBin <= gatedMaxBin)
                        {
                            const int lo = juce::jlimit (0, kGatedHistBins - 1, gatedMinBin);
                            const int hi = juce::jlimit (lo, kGatedHistBins - 1, gatedMaxBin);
                            std::fill (gatedHistCount.begin()  + lo, gatedHistCount.begin()  + hi + 1, (juce::uint64) 0);
                            std::fill (gatedHistEnergy.begin() + lo, gatedHistEnergy.begin() + hi + 1, 0.0);
                        }
                        maxPeakLinear=0; measuredSamples=maxPeakIndex=0; blockPeakIndex=-1;
                        gatedTotalCount = 0;
                        gatedMinBin     = kGatedHistBins;
                        gatedMaxBin     = -1;
                        updateSnapshot();
                    }
                    silenceSamples = 0.0;
                }
            }
            else
            {
                silenceSamples = 0.0;
            }
        }
    }

    // 每次 pushStereo 都刷新 LUFS-M（实时滑动窗口；静音时 400ms 内归零）
    {
        const int n = juce::jmax (1, momentaryHistCount);
        const double msL = momentarySlideSumL / (double) n;
        const double msR = momentarySlideSumR / (double) n;
        const double ms  = msL + msR;
        const float lufsM = (std::isfinite (ms) && ms >= absGateThreshold) ? linearToLUFS (ms) : -144.0f;

        const juce::SpinLock::ScopedLockType sl (snapshotLock);
        snapshot.lufsM = lufsM;
    }
}

// ==========================================================
// updateSnapshot —— 在音频线程每 100ms 子块结束时调用
// ==========================================================
void LoudnessMeter::updateSnapshot()
{
    Snapshot s;

    // Momentary（400ms 实时滑动窗口）
    {
        const int n = juce::jmax (1, momentaryHistCount);
        const double msL = momentarySlideSumL / (double) n;
        const double msR = momentarySlideSumR / (double) n;
        const double ms  = msL + msR;
        s.lufsM = (std::isfinite (ms) && ms >= absGateThreshold) ? linearToLUFS (ms) : -144.0f;
    }

    // Short-term（最近 30 个 100ms 子块 = 3.0 s 的矩形滑动窗口，无门限）
    if (energy100Count > 0)
    {
        double sumL = 0.0, sumR = 0.0;
        for (int i = 0; i < energy100Count; ++i)
        {
            sumL += energy100L[(size_t) i];
            sumR += energy100R[(size_t) i];
        }
        const double meanS = (sumL + sumR) / (double) energy100Count;
        s.lufsS = (std::isfinite (meanS) && meanS >= absGateThreshold) ? linearToLUFS (meanS) : -144.0f;
    }

    // Integrated（BS.1770-4 两阶段门限，基于精确线性均方能量直方图统计）
    if (gatedTotalCount > 0 && gatedMinBin <= gatedMaxBin)
    {
        const int lo = juce::jlimit (0, kGatedHistBins - 1, gatedMinBin);
        const int hi = juce::jlimit (lo, kGatedHistBins - 1, gatedMaxBin);

        double       sumEnergy = 0.0;
        juce::uint64 totalCnt  = 0;
        for (int b = lo; b <= hi; ++b)
        {
            const juce::uint64 cnt = gatedHistCount[(size_t) b];
            if (cnt == 0)
                continue;
            const double e = gatedHistEnergy[(size_t) b];
            if (std::isfinite (e) && e > 0.0)
            {
                sumEnergy += e;
                totalCnt  += cnt;
            }
        }

        if (totalCnt > 0 && sumEnergy > 0.0)
        {
            const double relativeGate = (sumEnergy / (double) totalCnt) * 0.1;
            double       gatedSum   = 0.0;
            juce::uint64 gatedCount = 0;
            for (int b = lo; b <= hi; ++b)
            {
                const juce::uint64 cnt = gatedHistCount[(size_t) b];
                if (cnt == 0)
                    continue;
                const double e = gatedHistEnergy[(size_t) b];
                if (! std::isfinite (e) || e <= 0.0)
                    continue;
                const double binMean = e / (double) cnt;
                if (binMean >= relativeGate)
                {
                    gatedSum   += e;
                    gatedCount += cnt;
                }
            }
            if (gatedCount > 0)
            {
                s.lufsI = linearToLUFS (gatedSum / (double) gatedCount);
                s.integrated = true;
            }
        }
    }

    // RMS（dBFS = 10·log10(均方)）
    {
        const int n = juce::jmax (1, rmsHistCount);
        const double msL = rmsSumL / (double) n;
        const double msR = rmsSumR / (double) n;
        constexpr double rmsFloor = 3.162e-5;   // 10^(-45/10)
        s.rmsL = (std::isfinite (msL) && msL >= rmsFloor) ? (float) (10.0 * std::log10 (msL)) : -144.0f;
        s.rmsR = (std::isfinite (msR) && msR >= rmsFloor) ? (float) (10.0 * std::log10 (msR)) : -144.0f;
    }

    // True Peak：门限下探至 -80 dBFS（1.0e-4f），确保 -36 dBFS 等弱电平校准音正常显示 True Peak，
    //   同时仍能把数字静音与极低底噪压回 -144 dBTP。
    constexpr float tpGate = 1.0e-4f; // -80 dBFS
    s.blockPeakIndex=blockPeakIndex;
    s.maxTruePeak=juce::Decibels::gainToDecibels(maxPeakLinear,-144.0f);
    s.maxPeakTime=sampleRate>0?maxPeakIndex/sampleRate:0;
    s.truePeakL = (std::isfinite (tpL.peak) && tpL.peak >= tpGate)
        ? juce::Decibels::gainToDecibels (tpL.peak)
        : -144.0f;
    s.truePeakR = (std::isfinite (tpR.peak) && tpR.peak >= tpGate)
        ? juce::Decibels::gainToDecibels (tpR.peak)
        : -144.0f;

    {
        const juce::SpinLock::ScopedLockType sl(snapshotLock);
        snapshot = s;
    }
}

// ==========================================================
// getSnapshot —— UI 线程
// ==========================================================
LoudnessMeter::Snapshot LoudnessMeter::getSnapshot() const
{
    const juce::SpinLock::ScopedLockType sl(snapshotLock);
    return snapshot;
}

// ==========================================================
// linearToLUFS
// ==========================================================
float LoudnessMeter::linearToLUFS(double meanSquare) noexcept
{
    if (! std::isfinite (meanSquare) || meanSquare <= 1.0e-10)
        return -144.0f;
    const double lufs = -0.691 + 10.0 * std::log10 (meanSquare);
    return std::isfinite (lufs) ? (float) lufs : -144.0f;
}
