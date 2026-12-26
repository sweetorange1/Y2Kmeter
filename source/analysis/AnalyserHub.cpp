#include "source/analysis/AnalyserHub.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "source/perf/PerformanceCounterSystem.h"
#include "source/perf/FramePerfLog.h"
#include "source/diag/Y2KDiagLog.h"
#include "source/steam/Y2KAchievements.h"
#include "source/analysis/music/RealFft.h"

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define Y2K_HUB_SSE2 1
#elif defined(_M_ARM64) || defined(__aarch64__)
    #include <arm_neon.h>
    #define Y2K_HUB_NEON 1
#endif

// ==========================================================
// AnalyserHub::SpectrumBank —— 共享按需多阶 FFT 与单帧解析重分配缓存引擎
//
// 核心性能保障（"多模块并开零重复计算、实时音频线程零 FFT"）：
//   1. 实时音频线程（pushSamplesToSpectrum）仅做逐块消毒写入 32768 样本双声道环形缓冲，
//      耗时恒定 < 1 µs，零 FFT、零堆分配、零大尺寸 hop 尖峰；
//   2. UI 帧分发（FrameDispatcher::dispatch）开始时锁定一次双声道快照（epoch 自增），
//      整个 listener fanout 期间所有模块（Spectrum / Spectrogram / Spectrogram 3D /
//      Stereo Map / Polar Radar / VirtuPet / Pitch）共享同一份时序一致的快照；
//   3. 7 个 2 的幂阶数槽（512 / 1024 / 2048 / 4096 / 8192 / 16384 / 32768）按需懒加载：
//      · 同一帧内任意数量模块请求同一阶数，底层 FFT 至多执行 1 次（Mid）或 2 次（L+R 线性推导 Mid/Side）；
//      · 采用去直流无窗实数 FFT + 7 抽头频域 4 项 Nuttall C1 连续窗（-93.3 dB 旁瓣），
//        一次 FFT 同时产出经典平滑幅度（与原 Hann 0 dBFS 口径严格对齐）及 Auger-Flandrin 单帧解析导数重分配；
//      · 纯静音帧（峰值 < 1e-9）直接短路跳过全部 FFT，待机 CPU 趋近于 0。
// ==========================================================
class AnalyserHub::SpectrumBank
{
public:
    static constexpr int kMinOrder   = 9;   // 512
    static constexpr int kMaxOrder   = 15;  // 32768
    static constexpr int kNumOrders  = kMaxOrder - kMinOrder + 1;
    static constexpr int kHistoryCap = AnalyserHub::stereoHistoryBufferSize; // 32768
    static constexpr int kMaxBands   = 5;

    explicit SpectrumBank (AnalyserHub& ownerRef)
        : owner (ownerRef),
          latchedL ((size_t) kHistoryCap, 0.0f),
          latchedR ((size_t) kHistoryCap, 0.0f),
          deltaScratchL ((size_t) kHistoryCap, 0.0f),
          deltaScratchR ((size_t) kHistoryCap, 0.0f)
    {
        for (int i = 0; i < kNumOrders; ++i)
            slots[(size_t) i] = std::make_unique<OrderSlot> (kMinOrder + i);
    }

    void reset()
    {
        const juce::ScopedLock sl (bankLock);
        std::fill (latchedL.begin(), latchedL.end(), 0.0f);
        std::fill (latchedR.begin(), latchedR.end(), 0.0f);
        specDataIir.fill (0.0f);
        latchedTotalSamples = 0;
        latchedValidLen     = 0;
        latchedSilent       = true;
        inDispatchedUiFrame = false;
        ++currentEpoch;
    }

    juce::uint64 getTotalFftExecutions() const noexcept
    {
        return totalFftExecutions.load (std::memory_order_relaxed);
    }

    void beginDispatchedFrame (std::array<float, AnalyserHub::spectrumMagSize>& outMag1024,
                               std::array<float, AnalyserHub::spectrumBins>& outSpec160,
                               int& outPitchFftSize,
                               bool& outSilent)
    {
        const juce::ScopedLock sl (bankLock);
        inDispatchedUiFrame = false;
        ensureLatchedUnderLock();
        inDispatchedUiFrame = true;
        outSilent           = latchedSilent;

        constexpr int kSummaryFftSize = 2048; // 1024 bins 1:1 覆盖 0..Nyquist，保证 VirtuPet 与 Pitch 口径恒定
        outPitchFftSize = kSummaryFftSize;

        if (latchedSilent)
        {
            outMag1024.fill (0.0f);
            for (size_t i = 0; i < specDataIir.size(); ++i)
            {
                const float decayed = specDataIir[i] * 0.85f;
                specDataIir[i] = (std::isfinite (decayed) && decayed >= 1.0e-5f) ? decayed : 0.0f;
            }
            outSpec160 = specDataIir;
            specDataUpdatedEpoch = currentEpoch;
            return;
        }

        auto& slot = getSlotForSize (kSummaryFftSize);
        slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);

        const int availBins = slot.halfN; // 1024
        const size_t copyN  = juce::jmin (outMag1024.size(), (size_t) availBins);
        std::memcpy (outMag1024.data(), slot.magMid.data(), sizeof (float) * copyN);
        if (copyN < outMag1024.size())
            std::fill (outMag1024.begin() + (std::ptrdiff_t) copyN, outMag1024.end(), 0.0f);

        updateSummary160UnderLock (slot, getSafeSampleRate());
        outSpec160 = specDataIir;
        specDataUpdatedEpoch = currentEpoch;
    }

    void endDispatchedFrame() noexcept
    {
        const juce::ScopedLock sl (bankLock);
        inDispatchedUiFrame = false;
    }

    void copySnapshot160 (juce::Array<float>& dest)
    {
        dest.resize (AnalyserHub::spectrumBins);
        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        if (! latchedSilent && specDataUpdatedEpoch != currentEpoch)
        {
            auto& slot = getSlotForSize (2048);
            slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
            updateSummary160UnderLock (slot, getSafeSampleRate());
            specDataUpdatedEpoch = currentEpoch;
        }
        std::memcpy (dest.getRawDataPointer(), specDataIir.data(),
                     sizeof (float) * (size_t) AnalyserHub::spectrumBins);
    }

    void copyMagnitudes1024 (juce::Array<float>& dest)
    {
        dest.resize (AnalyserHub::spectrumMagSize);
        auto* out = dest.getRawDataPointer();

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        if (latchedSilent)
        {
            std::fill_n (out, (size_t) AnalyserHub::spectrumMagSize, 0.0f);
            return;
        }

        const int legacyN = clampPow2 (owner.mainFftSizeRequest.load (std::memory_order_relaxed), 512, 32768);
        auto& slot = getSlotForSize (legacyN);
        slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
        const size_t n = juce::jmin ((size_t) AnalyserHub::spectrumMagSize, (size_t) slot.halfN);
        std::memcpy (out, slot.magMid.data(), sizeof (float) * n);
        if (n < (size_t) AnalyserHub::spectrumMagSize)
            std::fill (out + n, out + AnalyserHub::spectrumMagSize, 0.0f);
    }

    bool getSharedRawMidFft (int fftSize, std::vector<float>& outRe, std::vector<float>& outIm)
    {
        int s = 1;
        while (s < fftSize && s < 32768) s <<= 1;
        if (s != fftSize || s < 512 || s > 32768)
            return false;

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        const int bins = (s >> 1) + 1;
        if (latchedSilent)
        {
            outRe.assign ((size_t) bins, 0.0f);
            outIm.assign ((size_t) bins, 0.0f);
            return true;
        }

        auto& slot = getSlotForSize (s);
        slot.ensureRawMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
        outRe.assign (slot.rawMidRe.begin(), slot.rawMidRe.begin() + bins);
        outIm.assign (slot.rawMidIm.begin(), slot.rawMidIm.begin() + bins);
        return true;
    }

    bool getSharedRawMidFftView (int fftSize, const float*& outRe, const float*& outIm, bool& outSilent)
    {
        int s = 1;
        while (s < fftSize && s < 32768) s <<= 1;
        if (s != fftSize || s < 512 || s > 32768)
            return false;

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        outSilent = latchedSilent;
        if (latchedSilent)
        {
            outRe = nullptr;
            outIm = nullptr;
            return true;
        }

        auto& slot = getSlotForSize (s);
        slot.ensureRawMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
        outRe = slot.rawMidRe.data();
        outIm = slot.rawMidIm.data();
        return true;
    }

    bool tryCopyLatchedMono (float* dest, int n, juce::uint64& outTotal) const noexcept
    {
        const juce::ScopedLock sl (bankLock);
        if (! inDispatchedUiFrame)
            return false;

        outTotal = latchedTotalSamples;
        if (latchedSilent)
        {
            std::memset (dest, 0, (size_t) n * sizeof (float));
            return true;
        }

        const int start = kHistoryCap - n;
        const float* l = latchedL.data() + start;
        const float* r = latchedR.data() + start;
        int i = 0;
#if defined(Y2K_HUB_SSE2)
        const __m128 halfVec = _mm_set1_ps (0.5f);
        for (; i + 4 <= n; i += 4)
            _mm_storeu_ps (dest + i, _mm_mul_ps (_mm_add_ps (_mm_loadu_ps (l + i), _mm_loadu_ps (r + i)), halfVec));
#elif defined(Y2K_HUB_NEON)
        const float32x4_t halfVec = vdupq_n_f32 (0.5f);
        for (; i + 4 <= n; i += 4)
            vst1q_f32 (dest + i, vmulq_f32 (vaddq_f32 (vld1q_f32 (l + i), vld1q_f32 (r + i)), halfVec));
#endif
        for (; i < n; ++i)
            dest[i] = (l[i] + r[i]) * 0.5f;
        return true;
    }

    void getBlendedSingleChannel (juce::Array<float>& dest,
                                  SpectrumSource src,
                                  int numPoints,
                                  float fMin,
                                  float fMax,
                                  bool perBin,
                                  y2k::fscale::Scale scale,
                                  FftSpec spec)
    {
        numPoints = juce::jmax (2, numPoints);
        dest.resize (numPoints);
        float* out = dest.getRawDataPointer();

        const double sr      = getSafeSampleRate();
        const double nyquist = sr * 0.5;
        const double fLo     = juce::jmax (1.0, (double) fMin);
        const double fHi     = juce::jmin (nyquist, (double) fMax);
        if (fHi <= fLo)
        {
            std::fill_n (out, (size_t) numPoints, 0.0f);
            return;
        }

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        if (latchedSilent)
        {
            std::fill_n (out, (size_t) numPoints, 0.0f);
            return;
        }

        BandPlan bands[kMaxBands] {};
        int numBands = 0;
        buildBandPlan (spec, sr, bands, numBands);
        if (numBands <= 0)
        {
            std::fill_n (out, (size_t) numPoints, 0.0f);
            return;
        }

        ensureAxisGrid (axisGridA, numPoints, fLo, fHi, scale);
        const bool needStereo = (src != SpectrumSource::mid);

        if (numBands == 1)
        {
            auto& slot = getSlotForSize (bands[0].fftSize);
            if (needStereo)
                slot.ensureMagStereo (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
            else
                slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);

            const float* magPtr = slot.channelMagPtr (src);
            const double invBinHz = (double) slot.fftSize / sr;
            sampleSingleBandToGrid (magPtr, slot.halfN, invBinHz, axisGridA, perBin, out);
            return;
        }

        accumA.assign ((size_t) numPoints, 0.0f);

        // 预热当前需要的所有频段槽（0 重复计算），并测算低中频瞬态阶梯补偿权重：
        //   大窗对称 Nuttall 右边缘（t=NOW）权重趋近 0，纯稳态时 S_fast <= S_slow（补偿权重=0，100% 保持 8K/16K 窄峰分离）；
        //   底鼓/军鼓刚起音的前 16~60 ms 内 S_1K/S_2K >> S_8K，零额外 FFT 渐进借用已算好的快窗包络，消除低频视觉迟滞。
        const OrderSlot* bandSlots[kMaxBands] {};
        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];
            if (band.activeMaxHz < fLo * 0.95 || band.activeMinHz > fHi * 1.05)
                continue;
            auto& slot = getSlotForSize (band.fftSize);
            if (needStereo)
                slot.ensureMagStereo (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
            else
                slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
            bandSlots[b] = &slot;
        }

        const OrderSlot* fast2kSlot = nullptr;
        const OrderSlot* fast1kSlot = nullptr;
        for (int b = 0; b < numBands; ++b)
        {
            if (bandSlots[b] == nullptr) continue;
            if (bandSlots[b]->fftSize == 2048 * sampleRateMultiplier (sr)) fast2kSlot = bandSlots[b];
            if (bandSlots[b]->fftSize == 1024 * sampleRateMultiplier (sr)) fast1kSlot = bandSlots[b];
        }
        const float pFast2k = (fast2kSlot != nullptr)
                                  ? bandRegionPower (fast2kSlot->channelMagPtr (src), fast2kSlot->halfN, sr / (double) fast2kSlot->fftSize, 560.0)
                                  : 0.0f;
        const float pFast1k = (fast1kSlot != nullptr)
                                  ? bandRegionPower (fast1kSlot->channelMagPtr (src), fast1kSlot->halfN, sr / (double) fast1kSlot->fftSize, 560.0)
                                  : 0.0f;

        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];
            const OrderSlot* slotPtr = bandSlots[b];
            if (slotPtr == nullptr)
                continue;

            const float* magPtr   = slotPtr->channelMagPtr (src);
            const double invBinHz = (double) slotPtr->fftSize / sr;
            const int    maxBin   = slotPtr->halfN;

            float wAtk2k = 0.0f;
            float wAtk1k = 0.0f;
            if (slotPtr->fftSize > 2048 * sampleRateMultiplier (sr) && (fast2kSlot != nullptr || fast1kSlot != nullptr))
            {
                const float pSelf = bandRegionPower (magPtr, maxBin, sr / (double) slotPtr->fftSize, 560.0);
                if (fast2kSlot != nullptr && pFast2k > pSelf * 2.2f)
                    wAtk2k = juce::jlimit (0.0f, 0.94f, (pFast2k / juce::jmax (1.0e-12f, pSelf) - 2.2f) * 0.16f);
                const float ref2k = juce::jmax (pSelf, pFast2k);
                if (fast1kSlot != nullptr && pFast1k > ref2k * 2.4f)
                    wAtk1k = juce::jlimit (0.0f, 0.90f, (pFast1k / juce::jmax (1.0e-12f, ref2k) - 2.4f) * 0.16f);
            }
            else if (slotPtr->fftSize == 2048 * sampleRateMultiplier (sr) && fast1kSlot != nullptr)
            {
                if (pFast1k > pFast2k * 2.4f)
                    wAtk1k = juce::jlimit (0.0f, 0.88f, (pFast1k / juce::jmax (1.0e-12f, pFast2k) - 2.4f) * 0.16f);
            }

            const float* mag2k   = (wAtk2k > 0.0f && fast2kSlot != nullptr) ? fast2kSlot->channelMagPtr (src) : nullptr;
            const double invHz2k = (mag2k != nullptr) ? ((double) fast2kSlot->fftSize / sr) : 0.0;
            const int    maxB2k  = (mag2k != nullptr) ? fast2kSlot->halfN : 0;

            const float* mag1k   = (wAtk1k > 0.0f && fast1kSlot != nullptr) ? fast1kSlot->channelMagPtr (src) : nullptr;
            const double invHz1k = (mag1k != nullptr) ? ((double) fast1kSlot->fftSize / sr) : 0.0;
            const int    maxB1k  = (mag1k != nullptr) ? fast1kSlot->halfN : 0;

            for (int i = 0; i < numPoints; ++i)
            {
                const double fc = axisGridA.centerHz[(size_t) i];
                const float  w  = bandPowerWeight (band, fc);
                if (w <= 1.0e-6f)
                    continue;

                const double e0 = axisGridA.edgeHz[(size_t) i];
                const double e1 = axisGridA.edgeHz[(size_t) (i + 1)];
                const float mv  = sampleBandMag (magPtr, maxBin, invBinHz, fc, e0, e1, perBin);
                float pVal = mv * mv;
                if (mag2k != nullptr)
                {
                    const float m2 = sampleBandMag (mag2k, maxB2k, invHz2k, fc, e0, e1, perBin);
                    pVal = juce::jmax (pVal, wAtk2k * (m2 * m2));
                }
                if (mag1k != nullptr)
                {
                    const float m1 = sampleBandMag (mag1k, maxB1k, invHz1k, fc, e0, e1, perBin);
                    pVal = juce::jmax (pVal, wAtk1k * (m1 * m1));
                }
                accumA[(size_t) i] += w * pVal;
            }
        }

        for (int i = 0; i < numPoints; ++i)
            out[i] = std::sqrt (juce::jmax (0.0f, accumA[(size_t) i]));
    }

    void getBlendedLR (juce::Array<float>& destL,
                       juce::Array<float>& destR,
                       int numPoints,
                       float fMin,
                       float fMax,
                       bool perBin,
                       y2k::fscale::Scale scale,
                       FftSpec spec)
    {
        numPoints = juce::jmax (2, numPoints);
        destL.resize (numPoints);
        destR.resize (numPoints);
        float* outL = destL.getRawDataPointer();
        float* outR = destR.getRawDataPointer();

        const double sr      = getSafeSampleRate();
        const double nyquist = sr * 0.5;
        const double fLo     = juce::jmax (1.0, (double) fMin);
        const double fHi     = juce::jmin (nyquist, (double) fMax);
        if (fHi <= fLo)
        {
            std::fill_n (outL, (size_t) numPoints, 0.0f);
            std::fill_n (outR, (size_t) numPoints, 0.0f);
            return;
        }

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        if (latchedSilent)
        {
            std::fill_n (outL, (size_t) numPoints, 0.0f);
            std::fill_n (outR, (size_t) numPoints, 0.0f);
            return;
        }

        BandPlan bands[kMaxBands] {};
        int numBands = 0;
        buildBandPlan (spec, sr, bands, numBands);
        if (numBands <= 0)
        {
            std::fill_n (outL, (size_t) numPoints, 0.0f);
            std::fill_n (outR, (size_t) numPoints, 0.0f);
            return;
        }

        ensureAxisGrid (axisGridB, numPoints, fLo, fHi, scale);

        if (numBands == 1)
        {
            auto& slot = getSlotForSize (bands[0].fftSize);
            slot.ensureMagStereo (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
            const double invBinHz = (double) slot.fftSize / sr;
            sampleSingleBandToGrid (slot.magL.data(), slot.halfN, invBinHz, axisGridB, perBin, outL);
            sampleSingleBandToGrid (slot.magR.data(), slot.halfN, invBinHz, axisGridB, perBin, outR);
            return;
        }

        accumA.assign ((size_t) numPoints, 0.0f);
        accumB.assign ((size_t) numPoints, 0.0f);

        const OrderSlot* bandSlots[kMaxBands] {};
        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];
            if (band.activeMaxHz < fLo * 0.95 || band.activeMinHz > fHi * 1.05)
                continue;
            auto& slot = getSlotForSize (band.fftSize);
            slot.ensureMagStereo (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
            bandSlots[b] = &slot;
        }

        const OrderSlot* fast2kSlot = nullptr;
        const OrderSlot* fast1kSlot = nullptr;
        for (int b = 0; b < numBands; ++b)
        {
            if (bandSlots[b] == nullptr) continue;
            if (bandSlots[b]->fftSize == 2048 * sampleRateMultiplier (sr)) fast2kSlot = bandSlots[b];
            if (bandSlots[b]->fftSize == 1024 * sampleRateMultiplier (sr)) fast1kSlot = bandSlots[b];
        }
        const float pFast2k = (fast2kSlot != nullptr)
                                  ? 0.5f * (bandRegionPower (fast2kSlot->magL.data(), fast2kSlot->halfN, sr / (double) fast2kSlot->fftSize, 560.0)
                                          + bandRegionPower (fast2kSlot->magR.data(), fast2kSlot->halfN, sr / (double) fast2kSlot->fftSize, 560.0))
                                  : 0.0f;
        const float pFast1k = (fast1kSlot != nullptr)
                                  ? 0.5f * (bandRegionPower (fast1kSlot->magL.data(), fast1kSlot->halfN, sr / (double) fast1kSlot->fftSize, 560.0)
                                          + bandRegionPower (fast1kSlot->magR.data(), fast1kSlot->halfN, sr / (double) fast1kSlot->fftSize, 560.0))
                                  : 0.0f;

        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];
            const OrderSlot* slotPtr = bandSlots[b];
            if (slotPtr == nullptr)
                continue;

            const float* ptrL     = slotPtr->magL.data();
            const float* ptrR     = slotPtr->magR.data();
            const double invBinHz = (double) slotPtr->fftSize / sr;
            const int    maxBin   = slotPtr->halfN;

            float wAtk2k = 0.0f;
            float wAtk1k = 0.0f;
            if (slotPtr->fftSize > 2048 * sampleRateMultiplier (sr) && (fast2kSlot != nullptr || fast1kSlot != nullptr))
            {
                const float pSelf = 0.5f * (bandRegionPower (ptrL, maxBin, sr / (double) slotPtr->fftSize, 560.0)
                                          + bandRegionPower (ptrR, maxBin, sr / (double) slotPtr->fftSize, 560.0));
                if (fast2kSlot != nullptr && pFast2k > pSelf * 2.2f)
                    wAtk2k = juce::jlimit (0.0f, 0.94f, (pFast2k / juce::jmax (1.0e-12f, pSelf) - 2.2f) * 0.16f);
                const float ref2k = juce::jmax (pSelf, pFast2k);
                if (fast1kSlot != nullptr && pFast1k > ref2k * 2.4f)
                    wAtk1k = juce::jlimit (0.0f, 0.90f, (pFast1k / juce::jmax (1.0e-12f, ref2k) - 2.4f) * 0.16f);
            }
            else if (slotPtr->fftSize == 2048 * sampleRateMultiplier (sr) && fast1kSlot != nullptr)
            {
                if (pFast1k > pFast2k * 2.4f)
                    wAtk1k = juce::jlimit (0.0f, 0.88f, (pFast1k / juce::jmax (1.0e-12f, pFast2k) - 2.4f) * 0.16f);
            }

            const bool use2k = (wAtk2k > 0.0f && fast2kSlot != nullptr);
            const bool use1k = (wAtk1k > 0.0f && fast1kSlot != nullptr);
            const double invHz2k = use2k ? ((double) fast2kSlot->fftSize / sr) : 0.0;
            const double invHz1k = use1k ? ((double) fast1kSlot->fftSize / sr) : 0.0;

            for (int i = 0; i < numPoints; ++i)
            {
                const double fc = axisGridB.centerHz[(size_t) i];
                const float  w  = bandPowerWeight (band, fc);
                if (w <= 1.0e-6f)
                    continue;

                const double e0 = axisGridB.edgeHz[(size_t) i];
                const double e1 = axisGridB.edgeHz[(size_t) (i + 1)];
                const float mL  = sampleBandMag (ptrL, maxBin, invBinHz, fc, e0, e1, perBin);
                const float mR  = sampleBandMag (ptrR, maxBin, invBinHz, fc, e0, e1, perBin);
                float pL = mL * mL;
                float pR = mR * mR;
                if (use2k)
                {
                    const float mL2 = sampleBandMag (fast2kSlot->magL.data(), fast2kSlot->halfN, invHz2k, fc, e0, e1, perBin);
                    const float mR2 = sampleBandMag (fast2kSlot->magR.data(), fast2kSlot->halfN, invHz2k, fc, e0, e1, perBin);
                    pL = juce::jmax (pL, wAtk2k * (mL2 * mL2));
                    pR = juce::jmax (pR, wAtk2k * (mR2 * mR2));
                }
                if (use1k)
                {
                    const float mL1 = sampleBandMag (fast1kSlot->magL.data(), fast1kSlot->halfN, invHz1k, fc, e0, e1, perBin);
                    const float mR1 = sampleBandMag (fast1kSlot->magR.data(), fast1kSlot->halfN, invHz1k, fc, e0, e1, perBin);
                    pL = juce::jmax (pL, wAtk1k * (mL1 * mL1));
                    pR = juce::jmax (pR, wAtk1k * (mR1 * mR1));
                }
                accumA[(size_t) i] += w * pL;
                accumB[(size_t) i] += w * pR;
            }
        }

        for (int i = 0; i < numPoints; ++i)
        {
            outL[i] = std::sqrt (juce::jmax (0.0f, accumA[(size_t) i]));
            outR[i] = std::sqrt (juce::jmax (0.0f, accumB[(size_t) i]));
        }
    }

    void copyBins (juce::Array<float>& dest,
                   SpectrumSource src,
                   double& outBinHz,
                   FftSpec spec)
    {
        const double sr = getSafeSampleRate();

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();

        int targetN = owner.mainFftSizeRequest.load (std::memory_order_relaxed);
        if (spec.rule == FftRule::fixedSize)
        {
            targetN = spec.fftSize;
            if (spec.scaleWithSampleRate)
                targetN *= sampleRateMultiplier (sr);
        }
        else if (spec.rule == FftRule::multiRes)
        {
            targetN = 4096 * sampleRateMultiplier (sr);
        }
        else if (spec.rule == FftRule::multiResHq)
        {
            targetN = 8192 * sampleRateMultiplier (sr);
        }
        const int fftN = clampPow2 (targetN, 512, 32768);
        const int nBins = fftN >> 1;
        outBinHz = sr / (double) fftN;

        dest.resize (nBins);
        if (latchedSilent)
        {
            std::fill_n (dest.getRawDataPointer(), (size_t) nBins, 0.0f);
            return;
        }

        auto& slot = getSlotForSize (fftN);
        if (src == SpectrumSource::mid)
            slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
        else
            slot.ensureMagStereo (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);

        std::memcpy (dest.getRawDataPointer(), slot.channelMagPtr (src), sizeof (float) * (size_t) nBins);
    }

    void copyMultiResPoints (juce::Array<float>& outMags,
                             juce::Array<float>& outFreqsHz,
                             SpectrumSource src,
                             float fMin,
                             float fMax,
                             bool highResLowEnd)
    {
        outMags.clearQuick();
        outFreqsHz.clearQuick();

        const double sr      = getSafeSampleRate();
        const double nyquist = sr * 0.5;
        const double fLo     = juce::jmax (1.0, (double) fMin);
        const double fHi     = juce::jmin (nyquist, (double) fMax);
        if (fHi <= fLo)
            return;

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();

        BandPlan bands[kMaxBands] {};
        int numBands = 0;
        buildBandPlan (highResLowEnd ? FftSpec::multiResHq() : FftSpec::multiRes(), sr, bands, numBands);
        if (numBands <= 0)
            return;

        const bool needStereo = (src != SpectrumSource::mid);
        const float* bandPtrs[kMaxBands] {};
        int          bandMaxBin[kMaxBands] {};
        double       bandBinHz[kMaxBands] {};

        if (! latchedSilent)
        {
            for (int b = 0; b < numBands; ++b)
            {
                if (bands[b].activeMaxHz < fLo * 0.90 || bands[b].activeMinHz > fHi * 1.10)
                    continue;
                auto& slot = getSlotForSize (bands[b].fftSize);
                if (needStereo)
                    slot.ensureMagStereo (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
                else
                    slot.ensureMagMid (currentEpoch, latchedL.data(), latchedR.data(), totalFftExecutions);
                bandPtrs[b]   = slot.channelMagPtr (src);
                bandMaxBin[b] = slot.halfN;
                bandBinHz[b]  = sr / (double) slot.fftSize;
            }
        }
        else
        {
            for (int b = 0; b < numBands; ++b)
            {
                bandMaxBin[b] = bands[b].fftSize >> 1;
                bandBinHz[b]  = sr / (double) bands[b].fftSize;
            }
        }

        auto interpBandAt = [&] (int b, double freqHz) noexcept -> float
        {
            const float* ptr = bandPtrs[b];
            if (ptr == nullptr || bandBinHz[b] <= 0.0 || bandMaxBin[b] <= 1)
                return 0.0f;
            const double bf = freqHz / bandBinHz[b];
            const int i0    = juce::jlimit (0, bandMaxBin[b] - 1, (int) std::floor (bf));
            const int i1    = juce::jmin (bandMaxBin[b] - 1, i0 + 1);
            const float fr  = (float) juce::jlimit (0.0, 1.0, bf - (double) i0);
            return ptr[i0] + (ptr[i1] - ptr[i0]) * fr;
        };

        outMags.ensureStorageAllocated (512);
        outFreqsHz.ensureStorageAllocated (512);

        double lastEmittedHz = 0.0;
        for (int b = 0; b < numBands; ++b)
        {
            const double segLo = (b == 0)            ? fLo : juce::jmax (fLo, kCrossHz[b - 1]);
            const double segHi = (b == numBands - 1) ? fHi : juce::jmin (fHi, kCrossHz[b]);
            if (segHi <= segLo || bandBinHz[b] <= 0.0)
                continue;

            const double bHz = bandBinHz[b];
            const int kStart = juce::jmax (1, (int) std::ceil (segLo / bHz));
            const int kEnd   = juce::jmin (bandMaxBin[b] - 1, (int) std::floor (segHi / bHz));
            for (int k = kStart; k <= kEnd; ++k)
            {
                const double f = (double) k * bHz;
                if (f <= lastEmittedHz + 1.0e-3 || f < fLo || f > fHi)
                    continue;

                float mag = 0.0f;
                if (! latchedSilent)
                {
                    const float wSelf = bandPowerWeight (bands[b], f);
                    const float mSelf = (bandPtrs[b] != nullptr) ? bandPtrs[b][k] : 0.0f;
                    if (wSelf >= 0.9999f)
                    {
                        mag = mSelf;
                    }
                    else
                    {
                        float eSum = wSelf * (mSelf * mSelf);
                        if (b > 0)
                        {
                            const float wPrev = bandPowerWeight (bands[b - 1], f);
                            if (wPrev > 1.0e-6f)
                            {
                                const float mPrev = interpBandAt (b - 1, f);
                                eSum += wPrev * (mPrev * mPrev);
                            }
                        }
                        if (b + 1 < numBands)
                        {
                            const float wNext = bandPowerWeight (bands[b + 1], f);
                            if (wNext > 1.0e-6f)
                            {
                                const float mNext = interpBandAt (b + 1, f);
                                eSum += wNext * (mNext * mNext);
                            }
                        }
                        mag = std::sqrt (juce::jmax (0.0f, eSum));
                    }
                }

                outFreqsHz.add ((float) f);
                outMags.add (mag);
                lastEmittedHz = f;
            }
        }
    }

    void getReassignedBlended (juce::Array<float>& dest,
                               int numPoints,
                               float fMin,
                               float fMax,
                               y2k::fscale::Scale scale,
                               FftSpec spec)
    {
        numPoints = juce::jmax (2, numPoints);
        dest.resize (numPoints);
        float* out = dest.getRawDataPointer();
        std::fill_n (out, (size_t) numPoints, 0.0f);

        const double sr      = getSafeSampleRate();
        const double nyquist = sr * 0.5;
        const double fLo     = juce::jmax (1.0, (double) fMin);
        const double fHi     = juce::jmin (nyquist, (double) fMax);
        if (fHi <= fLo)
            return;

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        if (latchedSilent)
            return;

        BandPlan bands[kMaxBands] {};
        int numBands = 0;
        buildBandPlan (spec, sr, bands, numBands);
        if (numBands <= 0)
            return;

        accumA.assign ((size_t) numPoints, 0.0f);
        constexpr float  kAbsMinM2    = 1.0e-11f;
        constexpr float  kOctRelScale = 3.9810717e-6f; // -54 dB 局部动态门限
        constexpr double kCohFullBins = 0.35;
        constexpr double kCohZeroBins = 0.95;
        constexpr double kInvCohSpan  = 1.0 / (kCohZeroBins - kCohFullBins);
        const double     fLoGuard     = fLo * 0.985;
        const double     fHiGuard     = fHi * 1.015;
        const double     maxRowD      = (double) (numPoints - 1);
        const y2k::fscale::AxisMapper axisMap (scale, fLo, fHi);

        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];
            if (band.activeMaxHz < fLo * 0.95 || band.activeMinHz > fHi * 1.05)
                continue;

            auto& slot = getSlotForSize (band.fftSize);
            slot.ensureReassMid (currentEpoch, sr, latchedL.data(), latchedR.data(), totalFftExecutions);

            const double binHz    = sr / (double) slot.fftSize;
            const double invBinHz = 1.0 / binHz;
            const int    kLo      = juce::jlimit (1, slot.halfN - 1, (int) std::floor (juce::jmax (band.activeMinHz, fLo * 0.85) * invBinHz) - 4);
            const int    kHi      = juce::jlimit (kLo, slot.halfN - 1, (int) std::ceil (juce::jmin (band.activeMaxHz, fHi * 1.15) * invBinHz) + 4);

            std::array<float, 12> octMaxM2 {};
            for (int k = kLo; k <= kHi; ++k)
            {
                if (slot.reassValid[(size_t) k] == 0)
                    continue;
                const double fk = (double) slot.reassFhat[(size_t) k];
                if (fk >= band.activeMinHz && fk <= band.activeMaxHz)
                {
                    const int oct = octaveBucket (fk);
                    octMaxM2[(size_t) oct] = juce::jmax (octMaxM2[(size_t) oct], slot.reassM2[(size_t) k]);
                }
            }

            for (int k = kLo; k <= kHi; ++k)
            {
                if (slot.reassValid[(size_t) k] == 0)
                    continue;
                const float m2 = slot.reassM2[(size_t) k];
                if (m2 < kAbsMinM2)
                    continue;

                const double fk = (double) slot.reassFhat[(size_t) k];
                if (fk < fLoGuard || fk > fHiGuard)
                    continue;

                const float wBand = bandPowerWeight (band, fk);
                if (wBand <= 1.0e-6f)
                    continue;

                const int oct = octaveBucket (fk);
                float localPeak = octMaxM2[(size_t) oct];
                if (oct > 0)  localPeak = juce::jmax (localPeak, 0.25f * octMaxM2[(size_t) (oct - 1)]);
                if (oct < 11) localPeak = juce::jmax (localPeak, 0.25f * octMaxM2[(size_t) (oct + 1)]);
                if (m2 < juce::jmax (kAbsMinM2, localPeak * kOctRelScale))
                    continue;

                double bestDiff = 1.0e9;
                if (k > 1 && slot.reassValid[(size_t) (k - 1)] != 0)
                    bestDiff = std::min (bestDiff, std::fabs (fk - (double) slot.reassFhat[(size_t) (k - 1)]) * invBinHz);
                if (k + 1 < slot.halfN && slot.reassValid[(size_t) (k + 1)] != 0)
                    bestDiff = std::min (bestDiff, std::fabs (fk - (double) slot.reassFhat[(size_t) (k + 1)]) * invBinHz);
                if (bestDiff >= kCohZeroBins)
                    continue;

                float wCoh = 1.0f;
                if (bestDiff > kCohFullBins)
                {
                    const double u = (bestDiff - kCohFullBins) * kInvCohSpan;
                    wCoh = (float) (0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * u)));
                }

                const double unit = axisMap.toUnit (juce::jlimit (fLo, fHi, fk));
                const double yf   = unit * maxRowD;
                const int    r0   = juce::jlimit (0, numPoints - 1, (int) std::floor (yf));
                const int    r1   = juce::jmin (r0 + 1, numPoints - 1);
                const float  fr   = (float) juce::jlimit (0.0, 1.0, yf - (double) r0);
                const float  e    = m2 * wCoh * wBand;
                accumA[(size_t) r0] += e * (1.0f - fr);
                accumA[(size_t) r1] += e * fr;
            }
        }

        for (int i = 0; i < numPoints; ++i)
            out[i] = std::sqrt (juce::jmax (0.0f, accumA[(size_t) i]));
    }

    void getReassignedPeaks (std::vector<ReassignedPeak>& out,
                             float fMinHz,
                             float fMaxHz,
                             int maxPeaks,
                             FftSpec spec)
    {
        out.clear();
        if (maxPeaks <= 0)
            return;

        const double sr      = getSafeSampleRate();
        const double nyquist = sr * 0.5;
        const double fLo     = juce::jmax (1.0, (double) fMinHz);
        const double fHi     = juce::jmin (nyquist, (double) fMaxHz);
        if (fHi <= fLo)
            return;

        const juce::ScopedLock sl (bankLock);
        ensureLatchedUnderLock();
        if (latchedSilent)
            return;

        BandPlan bands[kMaxBands] {};
        int numBands = 0;
        buildBandPlan (spec, sr, bands, numBands);
        if (numBands <= 0)
            return;

        peakCandidates.clear();
        segsScratch.clear();

        constexpr float kAbsThreshold = 1.0e-9f;      // ~ -90 dBFS
        constexpr float kOctRelScale  = 0.002511886f; // -26 dB 同八度显著乐音门限

        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];
            if (band.activeMaxHz < fLo * 0.95 || band.activeMinHz > fHi * 1.05)
                continue;

            auto& slot = getSlotForSize (band.fftSize);
            slot.ensureReassMid (currentEpoch, sr, latchedL.data(), latchedR.data(), totalFftExecutions);

            const double binHz    = sr / (double) slot.fftSize;
            const double invBinHz = 1.0 / binHz;
            const int    kLo      = juce::jlimit (1, slot.halfN - 1, (int) std::floor (juce::jmax (band.activeMinHz, fLo * 0.90) * invBinHz) - 3);
            const int    kHi      = juce::jlimit (kLo, slot.halfN - 1, (int) std::ceil (juce::jmin (band.activeMaxHz, fHi * 1.10) * invBinHz) + 3);

            std::array<float, 12> octMaxM2 {};
            float globalMaxM2 = 0.0f;
            for (int k = kLo; k <= kHi; ++k)
            {
                if (slot.reassValid[(size_t) k] == 0)
                    continue;
                const float  m2 = slot.reassM2[(size_t) k];
                const double fk = (double) slot.reassFhat[(size_t) k];
                if (fk >= band.activeMinHz && fk <= band.activeMaxHz)
                {
                    globalMaxM2 = juce::jmax (globalMaxM2, m2);
                    const int oct = octaveBucket (fk);
                    octMaxM2[(size_t) oct] = juce::jmax (octMaxM2[(size_t) oct], m2);
                }
            }

            // 全局最低 -48 dB 保护防止纯底噪八度冒出随机弱毛刺，同时保留 48 dB 高低频独立动态
            const float globalGuard = globalMaxM2 * 1.584893e-5f;
            segsScratch.clear();

            for (int k = kLo; k <= kHi; ++k)
            {
                if (slot.reassValid[(size_t) k] == 0)
                    continue;
                const float m2 = slot.reassM2[(size_t) k];
                if (m2 < kAbsThreshold)
                    continue;

                const double fk = (double) slot.reassFhat[(size_t) k];
                const int oct = octaveBucket (fk);
                float localPeak = octMaxM2[(size_t) oct];
                if (oct > 0)  localPeak = juce::jmax (localPeak, 0.25f * octMaxM2[(size_t) (oct - 1)]);
                if (oct < 11) localPeak = juce::jmax (localPeak, 0.25f * octMaxM2[(size_t) (oct + 1)]);
                const float floorM2 = juce::jmax (kAbsThreshold, juce::jmax (globalGuard, localPeak * kOctRelScale));
                if (m2 < floorM2)
                    continue;

                if (! segsScratch.empty()
                    && segsScratch.back().lastBin == k - 1
                    && std::fabs (fk - segsScratch.back().lastFhat) <= 0.85 * binHz)
                {
                    auto& s    = segsScratch.back();
                    s.fSum    += fk * (double) m2;
                    s.wSum    += (double) m2;
                    s.energy  += m2;
                    s.lastBin  = k;
                    s.lastFhat = fk;
                    ++s.bins;
                }
                else
                {
                    segsScratch.push_back ({ fk * (double) m2, (double) m2, m2, floorM2, fk, k, 1 });
                }
            }

            for (const auto& s : segsScratch)
            {
                if (s.energy <= 0.0f || s.wSum <= 0.0)
                    continue;
                if (s.bins < 2 && s.energy < s.floorM2 * 4.0f)
                    continue;

                const double f = s.fSum / s.wSum;
                if (! std::isfinite (f) || f < fLo || f > fHi)
                    continue;

                const float wBand = bandPowerWeight (band, f);
                if (wBand <= 1.0e-5f)
                    continue;

                const float weightedE = s.energy * wBand;
                const float mag = std::sqrt (weightedE);
                if (! std::isfinite (mag) || mag < 1.0e-4f)
                    continue;

                peakCandidates.push_back ({ f, weightedE });
            }
        }

        if (peakCandidates.empty())
            return;

        // 多频段过渡区内同一根稳态乐音可能由相邻两段各贡献 cos² 与 sin² 份额，
        //   按频率排序并合并 <= 0.8% (~14 cents) 的同源峰，还原 cos²+sin² ≡ 1 完整幅度且杜绝双影线。
        if (numBands > 1 && peakCandidates.size() > 1)
        {
            std::sort (peakCandidates.begin(), peakCandidates.end(),
                       [] (const PeakCand& a, const PeakCand& b) { return a.freqHz < b.freqHz; });
            size_t writePos = 0;
            for (size_t i = 1; i < peakCandidates.size(); ++i)
            {
                auto& prev = peakCandidates[writePos];
                const auto& cur = peakCandidates[i];
                if (std::fabs (cur.freqHz - prev.freqHz) <= prev.freqHz * 0.008)
                {
                    const double e0 = (double) prev.energy;
                    const double e1 = (double) cur.energy;
                    const double eSum = e0 + e1;
                    if (eSum > 0.0)
                        prev.freqHz = (prev.freqHz * e0 + cur.freqHz * e1) / eSum;
                    prev.energy = (float) eSum;
                }
                else
                {
                    peakCandidates[++writePos] = cur;
                }
            }
            peakCandidates.resize (writePos + 1);
        }

        std::sort (peakCandidates.begin(), peakCandidates.end(),
                   [] (const PeakCand& a, const PeakCand& b) { return a.energy > b.energy; });

        const int nOut = juce::jmin (maxPeaks, (int) peakCandidates.size());
        out.reserve ((size_t) nOut);
        for (int i = 0; i < nOut; ++i)
            out.push_back ({ peakCandidates[(size_t) i].freqHz, std::sqrt (peakCandidates[(size_t) i].energy) });
    }

private:
    // 4 项 Nuttall C1 连续窗系数（与 MultiResSpectrogramEngine 严格一致）
    static constexpr double kA0 =  0.355768;
    static constexpr double kA1 = -0.487396;
    static constexpr double kA2 =  0.144232;
    static constexpr double kA3 = -0.012604;
    static constexpr float  kW0f = (float) kA0;
    static constexpr float  kW1f = (float) (0.5 * kA1);
    static constexpr float  kW2f = (float) (0.5 * kA2);
    static constexpr float  kW3f = (float) (0.5 * kA3);
    static constexpr double kW0d =  kA0;
    static constexpr double kW1d =  0.5 * kA1;
    static constexpr double kW2d =  0.5 * kA2;
    static constexpr double kW3d =  0.5 * kA3;
    static constexpr double kD1d =  0.5 * 1.0 * kA1;
    static constexpr double kD2d =  0.5 * 2.0 * kA2;
    static constexpr double kD3d =  0.5 * 3.0 * kA3;
    static constexpr double kClassicGainMatch = 0.5 / kA0;    // 0 dBFS 正弦峰值 = 1.0（与 Hann 一致）
    static constexpr double kReassGainMatch   = 1.2107105486; // sqrt(0.375 / E_nuttall)

    static constexpr double kCrossHz[4]   = { 180.0, 520.0, 1500.0, 4500.0 };
    static constexpr double kHalfRatio    = 1.2745606273192622; // 2^(+0.35)：0.70 八度宽余弦能量守恒过渡带，兼顾正弦无损与宽带鼓噪丝滑衔接
    static constexpr double kInvHalfRatio = 0.7845840978967507; // 2^(-0.35)
    static constexpr double kInvLogSpan   = 1.0 / 0.70;

    struct BandPlan
    {
        int    fftSize     = 2048;
        double activeMinHz = 0.0;
        double activeMaxHz = 24000.0;
        double crossLoHz   = 0.0; // <= 0 表示最低频段无下边界衰减
        double crossHiHz   = 0.0; // <= 0 表示最高频段无上边界衰减
    };

    struct AxisGrid
    {
        int                 numPoints = 0;
        double              fLo       = 0.0;
        double              fHi       = 0.0;
        y2k::fscale::Scale  scale     = y2k::fscale::Scale::log;
        std::vector<double> centerHz;
        std::vector<double> edgeHz;
    };

    struct OrderSlot
    {
        explicit OrderSlot (int ord)
            : order (ord),
              fftSize (1 << ord),
              halfN (1 << (ord - 1)),
              bins ((1 << (ord - 1)) + 1)
#if JUCE_MAC || JUCE_IOS
            , vdspFft (ord)
#endif
        {}

        int order   = 11;
        int fftSize = 2048;
        int halfN   = 1024;
        int bins    = 1025;
#if JUCE_MAC || JUCE_IOS
        juce::dsp::FFT      vdspFft; // macOS/iOS 走 Apple Accelerate vDSP 硬件 SIMD
#else
        y2k::music::RealFft realFft; // Windows/Linux 走零分配 N/2 半长实数复解包 FFT（较 JUCE FallbackFFT 快 ~2x 且 32K 零堆分配）
#endif

        juce::uint64 rawMidEpoch    = 0;
        juce::uint64 rawStereoEpoch = 0;
        juce::uint64 magMidEpoch    = 0;
        juce::uint64 magStereoEpoch = 0;
        juce::uint64 reassMidEpoch  = 0;
        double       reassSr        = 0.0;

        std::vector<float>         workBuf;
        std::vector<float>         rawMidRe, rawMidIm;
        std::vector<float>         rawLRe, rawLIm, rawRRe, rawRIm;
        std::vector<float>         magMid;
        std::vector<float>         magL, magR, magSide;
        std::vector<float>         reassM2, reassFhat;
        std::vector<unsigned char> reassValid;

        const float* channelMagPtr (SpectrumSource src) const noexcept
        {
            switch (src)
            {
                case SpectrumSource::side:  return magSide.data();
                case SpectrumSource::left:  return magL.data();
                case SpectrumSource::right: return magR.data();
                case SpectrumSource::mid:
                default:                    return magMid.data();
            }
        }

        void transformTimeBufferToComplex (std::vector<float>& outRe, std::vector<float>& outIm,
                                           std::atomic<juce::uint64>& execCounter)
        {
            outRe.resize ((size_t) bins);
            outIm.resize ((size_t) bins);
#if JUCE_MAC || JUCE_IOS
            std::fill_n (workBuf.data() + fftSize, (size_t) fftSize, 0.0f);
            vdspFft.performRealOnlyForwardTransform (workBuf.data(), true);
            for (int k = 0; k <= halfN; ++k)
            {
                const size_t bi = (size_t) (2 * k);
                outRe[(size_t) k] = std::isfinite (workBuf[bi])     ? workBuf[bi]     : 0.0f;
                outIm[(size_t) k] = std::isfinite (workBuf[bi + 1]) ? workBuf[bi + 1] : 0.0f;
            }
#else
            if (! realFft.isPrepared() || realFft.size() != fftSize)
                realFft.prepare (fftSize);
            realFft.forwardRealComplex (workBuf.data(), outRe.data(), outIm.data());
            for (int k = 0; k <= halfN; ++k)
            {
                if (! std::isfinite (outRe[(size_t) k])) outRe[(size_t) k] = 0.0f;
                if (! std::isfinite (outIm[(size_t) k])) outIm[(size_t) k] = 0.0f;
            }
#endif
            execCounter.fetch_add (1, std::memory_order_relaxed);
        }

        void runRealFftOnSlice (const float* slice, std::vector<float>& outRe, std::vector<float>& outIm,
                                std::atomic<juce::uint64>& execCounter)
        {
#if JUCE_MAC || JUCE_IOS
            workBuf.resize ((size_t) fftSize * 2u);
#else
            workBuf.resize ((size_t) fftSize);
#endif
            double sum = 0.0;
            for (int i = 0; i < fftSize; ++i)
                sum += (double) slice[i];
            const float mean = (float) (sum / (double) fftSize);

            for (int i = 0; i < fftSize; ++i)
                workBuf[(size_t) i] = slice[i] - mean;

            transformTimeBufferToComplex (outRe, outIm, execCounter);
        }

        void ensureRawMid (juce::uint64 epoch, const float* histL, const float* histR,
                           std::atomic<juce::uint64>& execCounter)
        {
            if (rawMidEpoch == epoch)
                return;

            rawMidRe.resize ((size_t) bins);
            rawMidIm.resize ((size_t) bins);

            // 若同帧已算过立体声 L/R 无窗 FFT，利用 DFT 线性性 O(N) 直接合成 Mid（0 次额外 FFT）
            if (rawStereoEpoch == epoch)
            {
                for (int k = 0; k < bins; ++k)
                {
                    rawMidRe[(size_t) k] = 0.5f * (rawLRe[(size_t) k] + rawRRe[(size_t) k]);
                    rawMidIm[(size_t) k] = 0.5f * (rawLIm[(size_t) k] + rawRIm[(size_t) k]);
                }
                rawMidEpoch = epoch;
                return;
            }

#if JUCE_MAC || JUCE_IOS
            workBuf.resize ((size_t) fftSize * 2u);
#else
            workBuf.resize ((size_t) fftSize);
#endif
            const int start = kHistoryCap - fftSize;
            const float* sL = histL + start;
            const float* sR = histR + start;

            double sum = 0.0;
            for (int i = 0; i < fftSize; ++i)
            {
                const float m = 0.5f * (sL[i] + sR[i]);
                workBuf[(size_t) i] = m;
                sum += (double) m;
            }
            const float mean = (float) (sum / (double) fftSize);
            for (int i = 0; i < fftSize; ++i)
                workBuf[(size_t) i] -= mean;

            transformTimeBufferToComplex (rawMidRe, rawMidIm, execCounter);
            rawMidEpoch = epoch;
        }

        void ensureRawStereo (juce::uint64 epoch, const float* histL, const float* histR,
                              std::atomic<juce::uint64>& execCounter)
        {
            if (rawStereoEpoch == epoch)
                return;

            const int start = kHistoryCap - fftSize;
            runRealFftOnSlice (histL + start, rawLRe, rawLIm, execCounter);
            runRealFftOnSlice (histR + start, rawRRe, rawRIm, execCounter);
            rawStereoEpoch = epoch;

            if (rawMidEpoch != epoch)
            {
                rawMidRe.resize ((size_t) bins);
                rawMidIm.resize ((size_t) bins);
                for (int k = 0; k < bins; ++k)
                {
                    rawMidRe[(size_t) k] = 0.5f * (rawLRe[(size_t) k] + rawRRe[(size_t) k]);
                    rawMidIm[(size_t) k] = 0.5f * (rawLIm[(size_t) k] + rawRIm[(size_t) k]);
                }
                rawMidEpoch = epoch;
            }
        }

        static void getReflected (const float* rArr, const float* iArr, int halfNVal, int idx,
                                  float& outRe, float& outIm) noexcept
        {
            if (idx < 0)
            {
                const int m = juce::jmin (-idx, halfNVal);
                outRe =  rArr[m];
                outIm = -iArr[m];
            }
            else if (idx > halfNVal)
            {
                const int m = juce::jmax (0, 2 * halfNVal - idx);
                outRe =  rArr[m];
                outIm = -iArr[m];
            }
            else
            {
                outRe = rArr[idx];
                outIm = iArr[idx];
            }
        }

        static void nuttallTapEdge (const float* rArr, const float* iArr, int halfNVal, int k,
                                    float& xhRe, float& xhIm) noexcept
        {
            float r0, i0, rm1, im1, rp1, ip1, rm2, im2, rp2, ip2, rm3, im3, rp3, ip3;
            getReflected (rArr, iArr, halfNVal, k,     r0,  i0);
            getReflected (rArr, iArr, halfNVal, k - 1, rm1, im1); getReflected (rArr, iArr, halfNVal, k + 1, rp1, ip1);
            getReflected (rArr, iArr, halfNVal, k - 2, rm2, im2); getReflected (rArr, iArr, halfNVal, k + 2, rp2, ip2);
            getReflected (rArr, iArr, halfNVal, k - 3, rm3, im3); getReflected (rArr, iArr, halfNVal, k + 3, rp3, ip3);
            xhRe = kW0f * r0 + kW1f * (rm1 + rp1) + kW2f * (rm2 + rp2) + kW3f * (rm3 + rp3);
            xhIm = kW0f * i0 + kW1f * (im1 + ip1) + kW2f * (im2 + ip2) + kW3f * (im3 + ip3);
        }

        void ensureMagMid (juce::uint64 epoch, const float* histL, const float* histR,
                           std::atomic<juce::uint64>& execCounter)
        {
            if (magMidEpoch == epoch)
                return;

            ensureRawMid (epoch, histL, histR, execCounter);
            magMid.resize ((size_t) bins);

            const float scale = (float) ((2.0 / (double) fftSize) * kClassicGainMatch);
            const float* r = rawMidRe.data();
            const float* im = rawMidIm.data();
            float* dst = magMid.data();

            const int edgeLoEnd = juce::jmin (2, halfN);
            for (int k = 0; k <= edgeLoEnd; ++k)
            {
                float xhRe, xhIm;
                nuttallTapEdge (r, im, halfN, k, xhRe, xhIm);
                dst[k] = std::sqrt (xhRe * xhRe + xhIm * xhIm) * scale;
            }

            // 内部无分支紧凑 4 路 SIMD 循环（7 抽头 Nuttall 频域加窗 + _mm_sqrt_ps，严格保持原顺序 0-ULP 一致）
            const int interiorEnd = halfN - 3;
            int k = 3;
#if defined(Y2K_HUB_SSE2)
            const __m128 vW0    = _mm_set1_ps (kW0f);
            const __m128 vW1    = _mm_set1_ps (kW1f);
            const __m128 vW2    = _mm_set1_ps (kW2f);
            const __m128 vW3    = _mm_set1_ps (kW3f);
            const __m128 vScale = _mm_set1_ps (scale);
            for (; k + 3 <= interiorEnd; k += 4)
            {
                const __m128 r0  = _mm_mul_ps (vW0, _mm_loadu_ps (r + k));
                const __m128 r1  = _mm_mul_ps (vW1, _mm_add_ps (_mm_loadu_ps (r + k - 1), _mm_loadu_ps (r + k + 1)));
                const __m128 r2  = _mm_mul_ps (vW2, _mm_add_ps (_mm_loadu_ps (r + k - 2), _mm_loadu_ps (r + k + 2)));
                const __m128 r3  = _mm_mul_ps (vW3, _mm_add_ps (_mm_loadu_ps (r + k - 3), _mm_loadu_ps (r + k + 3)));
                const __m128 xRe = _mm_add_ps (_mm_add_ps (_mm_add_ps (r0, r1), r2), r3);

                const __m128 i0  = _mm_mul_ps (vW0, _mm_loadu_ps (im + k));
                const __m128 i1  = _mm_mul_ps (vW1, _mm_add_ps (_mm_loadu_ps (im + k - 1), _mm_loadu_ps (im + k + 1)));
                const __m128 i2  = _mm_mul_ps (vW2, _mm_add_ps (_mm_loadu_ps (im + k - 2), _mm_loadu_ps (im + k + 2)));
                const __m128 i3  = _mm_mul_ps (vW3, _mm_add_ps (_mm_loadu_ps (im + k - 3), _mm_loadu_ps (im + k + 3)));
                const __m128 xIm = _mm_add_ps (_mm_add_ps (_mm_add_ps (i0, i1), i2), i3);

                const __m128 mag = _mm_mul_ps (_mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (xRe, xRe), _mm_mul_ps (xIm, xIm))), vScale);
                _mm_storeu_ps (dst + k, mag);
            }
#elif defined(Y2K_HUB_NEON)
            const float32x4_t vW0    = vdupq_n_f32 (kW0f);
            const float32x4_t vW1    = vdupq_n_f32 (kW1f);
            const float32x4_t vW2    = vdupq_n_f32 (kW2f);
            const float32x4_t vW3    = vdupq_n_f32 (kW3f);
            const float32x4_t vScale = vdupq_n_f32 (scale);
            for (; k + 3 <= interiorEnd; k += 4)
            {
                const float32x4_t r0  = vmulq_f32 (vW0, vld1q_f32 (r + k));
                const float32x4_t r1  = vmulq_f32 (vW1, vaddq_f32 (vld1q_f32 (r + k - 1), vld1q_f32 (r + k + 1)));
                const float32x4_t r2  = vmulq_f32 (vW2, vaddq_f32 (vld1q_f32 (r + k - 2), vld1q_f32 (r + k + 2)));
                const float32x4_t r3  = vmulq_f32 (vW3, vaddq_f32 (vld1q_f32 (r + k - 3), vld1q_f32 (r + k + 3)));
                const float32x4_t xRe = vaddq_f32 (vaddq_f32 (vaddq_f32 (r0, r1), r2), r3);

                const float32x4_t i0  = vmulq_f32 (vW0, vld1q_f32 (im + k));
                const float32x4_t i1  = vmulq_f32 (vW1, vaddq_f32 (vld1q_f32 (im + k - 1), vld1q_f32 (im + k + 1)));
                const float32x4_t i2  = vmulq_f32 (vW2, vaddq_f32 (vld1q_f32 (im + k - 2), vld1q_f32 (im + k + 2)));
                const float32x4_t i3  = vmulq_f32 (vW3, vaddq_f32 (vld1q_f32 (im + k - 3), vld1q_f32 (im + k + 3)));
                const float32x4_t xIm = vaddq_f32 (vaddq_f32 (vaddq_f32 (i0, i1), i2), i3);

                const float32x4_t mag = vmulq_f32 (vsqrtq_f32 (vaddq_f32 (vmulq_f32 (xRe, xRe), vmulq_f32 (xIm, xIm))), vScale);
                vst1q_f32 (dst + k, mag);
            }
#endif
            for (; k <= interiorEnd; ++k)
            {
                const float xhRe = kW0f * r[k]
                                 + kW1f * (r[k - 1] + r[k + 1])
                                 + kW2f * (r[k - 2] + r[k + 2])
                                 + kW3f * (r[k - 3] + r[k + 3]);
                const float xhIm = kW0f * im[k]
                                 + kW1f * (im[k - 1] + im[k + 1])
                                 + kW2f * (im[k - 2] + im[k + 2])
                                 + kW3f * (im[k - 3] + im[k + 3]);
                dst[k] = std::sqrt (xhRe * xhRe + xhIm * xhIm) * scale;
            }

            for (int k = juce::jmax (3, halfN - 2); k <= halfN; ++k)
            {
                float xhRe, xhIm;
                nuttallTapEdge (r, im, halfN, k, xhRe, xhIm);
                dst[k] = std::sqrt (xhRe * xhRe + xhIm * xhIm) * scale;
            }

            magMidEpoch = epoch;
        }

        void ensureMagStereo (juce::uint64 epoch, const float* histL, const float* histR,
                              std::atomic<juce::uint64>& execCounter)
        {
            if (magStereoEpoch == epoch)
                return;

            ensureRawStereo (epoch, histL, histR, execCounter);
            magL.resize ((size_t) bins);
            magR.resize ((size_t) bins);
            magSide.resize ((size_t) bins);
            const bool alsoFillMid = (magMidEpoch != epoch);
            if (alsoFillMid)
                magMid.resize ((size_t) bins);

            const float scale = (float) ((2.0 / (double) fftSize) * kClassicGainMatch);
            const float* rL = rawLRe.data();
            const float* iL = rawLIm.data();
            const float* rR = rawRRe.data();
            const float* iR = rawRIm.data();

            auto writeBin = [&] (int k, float xhLRe, float xhLIm, float xhRRe, float xhRIm) noexcept
            {
                magL[(size_t) k] = std::sqrt (xhLRe * xhLRe + xhLIm * xhLIm) * scale;
                magR[(size_t) k] = std::sqrt (xhRRe * xhRRe + xhRIm * xhRIm) * scale;
                const float dRe = 0.5f * (xhLRe - xhRRe);
                const float dIm = 0.5f * (xhLIm - xhRIm);
                magSide[(size_t) k] = std::sqrt (dRe * dRe + dIm * dIm) * scale;
                if (alsoFillMid)
                {
                    const float sRe = 0.5f * (xhLRe + xhRRe);
                    const float sIm = 0.5f * (xhLIm + xhRIm);
                    magMid[(size_t) k] = std::sqrt (sRe * sRe + sIm * sIm) * scale;
                }
            };

            const int edgeLoEnd = juce::jmin (2, halfN);
            for (int k = 0; k <= edgeLoEnd; ++k)
            {
                float lRe, lIm, rRe, rIm;
                nuttallTapEdge (rL, iL, halfN, k, lRe, lIm);
                nuttallTapEdge (rR, iR, halfN, k, rRe, rIm);
                writeBin (k, lRe, lIm, rRe, rIm);
            }

            const int interiorEnd = halfN - 3;
            int k = 3;
#if defined(Y2K_HUB_SSE2)
            const __m128 vW0    = _mm_set1_ps (kW0f);
            const __m128 vW1    = _mm_set1_ps (kW1f);
            const __m128 vW2    = _mm_set1_ps (kW2f);
            const __m128 vW3    = _mm_set1_ps (kW3f);
            const __m128 vHalf  = _mm_set1_ps (0.5f);
            const __m128 vScale = _mm_set1_ps (scale);
            auto nuttall4 = [&] (const float* arr, int idx) noexcept -> __m128
            {
                const __m128 t0 = _mm_mul_ps (vW0, _mm_loadu_ps (arr + idx));
                const __m128 t1 = _mm_mul_ps (vW1, _mm_add_ps (_mm_loadu_ps (arr + idx - 1), _mm_loadu_ps (arr + idx + 1)));
                const __m128 t2 = _mm_mul_ps (vW2, _mm_add_ps (_mm_loadu_ps (arr + idx - 2), _mm_loadu_ps (arr + idx + 2)));
                const __m128 t3 = _mm_mul_ps (vW3, _mm_add_ps (_mm_loadu_ps (arr + idx - 3), _mm_loadu_ps (arr + idx + 3)));
                return _mm_add_ps (_mm_add_ps (_mm_add_ps (t0, t1), t2), t3);
            };
            for (; k + 3 <= interiorEnd; k += 4)
            {
                const __m128 lRe = nuttall4 (rL, k);
                const __m128 lIm = nuttall4 (iL, k);
                const __m128 rRe = nuttall4 (rR, k);
                const __m128 rIm = nuttall4 (iR, k);

                _mm_storeu_ps (magL.data() + k, _mm_mul_ps (_mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (lRe, lRe), _mm_mul_ps (lIm, lIm))), vScale));
                _mm_storeu_ps (magR.data() + k, _mm_mul_ps (_mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (rRe, rRe), _mm_mul_ps (rIm, rIm))), vScale));

                const __m128 dRe = _mm_mul_ps (vHalf, _mm_sub_ps (lRe, rRe));
                const __m128 dIm = _mm_mul_ps (vHalf, _mm_sub_ps (lIm, rIm));
                _mm_storeu_ps (magSide.data() + k, _mm_mul_ps (_mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (dRe, dRe), _mm_mul_ps (dIm, dIm))), vScale));

                if (alsoFillMid)
                {
                    const __m128 sRe = _mm_mul_ps (vHalf, _mm_add_ps (lRe, rRe));
                    const __m128 sIm = _mm_mul_ps (vHalf, _mm_add_ps (lIm, rIm));
                    _mm_storeu_ps (magMid.data() + k, _mm_mul_ps (_mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (sRe, sRe), _mm_mul_ps (sIm, sIm))), vScale));
                }
            }
#elif defined(Y2K_HUB_NEON)
            const float32x4_t vW0    = vdupq_n_f32 (kW0f);
            const float32x4_t vW1    = vdupq_n_f32 (kW1f);
            const float32x4_t vW2    = vdupq_n_f32 (kW2f);
            const float32x4_t vW3    = vdupq_n_f32 (kW3f);
            const float32x4_t vHalf  = vdupq_n_f32 (0.5f);
            const float32x4_t vScale = vdupq_n_f32 (scale);
            auto nuttall4 = [&] (const float* arr, int idx) noexcept -> float32x4_t
            {
                const float32x4_t t0 = vmulq_f32 (vW0, vld1q_f32 (arr + idx));
                const float32x4_t t1 = vmulq_f32 (vW1, vaddq_f32 (vld1q_f32 (arr + idx - 1), vld1q_f32 (arr + idx + 1)));
                const float32x4_t t2 = vmulq_f32 (vW2, vaddq_f32 (vld1q_f32 (arr + idx - 2), vld1q_f32 (arr + idx + 2)));
                const float32x4_t t3 = vmulq_f32 (vW3, vaddq_f32 (vld1q_f32 (arr + idx - 3), vld1q_f32 (arr + idx + 3)));
                return vaddq_f32 (vaddq_f32 (vaddq_f32 (t0, t1), t2), t3);
            };
            for (; k + 3 <= interiorEnd; k += 4)
            {
                const float32x4_t lRe = nuttall4 (rL, k);
                const float32x4_t lIm = nuttall4 (iL, k);
                const float32x4_t rRe = nuttall4 (rR, k);
                const float32x4_t rIm = nuttall4 (iR, k);

                vst1q_f32 (magL.data() + k, vmulq_f32 (vsqrtq_f32 (vaddq_f32 (vmulq_f32 (lRe, lRe), vmulq_f32 (lIm, lIm))), vScale));
                vst1q_f32 (magR.data() + k, vmulq_f32 (vsqrtq_f32 (vaddq_f32 (vmulq_f32 (rRe, rRe), vmulq_f32 (rIm, rIm))), vScale));

                const float32x4_t dRe = vmulq_f32 (vHalf, vsubq_f32 (lRe, rRe));
                const float32x4_t dIm = vmulq_f32 (vHalf, vsubq_f32 (lIm, rIm));
                vst1q_f32 (magSide.data() + k, vmulq_f32 (vsqrtq_f32 (vaddq_f32 (vmulq_f32 (dRe, dRe), vmulq_f32 (dIm, dIm))), vScale));

                if (alsoFillMid)
                {
                    const float32x4_t sRe = vmulq_f32 (vHalf, vaddq_f32 (lRe, rRe));
                    const float32x4_t sIm = vmulq_f32 (vHalf, vaddq_f32 (lIm, rIm));
                    vst1q_f32 (magMid.data() + k, vmulq_f32 (vsqrtq_f32 (vaddq_f32 (vmulq_f32 (sRe, sRe), vmulq_f32 (sIm, sIm))), vScale));
                }
            }
#endif
            for (; k <= interiorEnd; ++k)
            {
                const float lRe = kW0f * rL[k] + kW1f * (rL[k - 1] + rL[k + 1]) + kW2f * (rL[k - 2] + rL[k + 2]) + kW3f * (rL[k - 3] + rL[k + 3]);
                const float lIm = kW0f * iL[k] + kW1f * (iL[k - 1] + iL[k + 1]) + kW2f * (iL[k - 2] + iL[k + 2]) + kW3f * (iL[k - 3] + iL[k + 3]);
                const float rRe = kW0f * rR[k] + kW1f * (rR[k - 1] + rR[k + 1]) + kW2f * (rR[k - 2] + rR[k + 2]) + kW3f * (rR[k - 3] + rR[k + 3]);
                const float rIm = kW0f * iR[k] + kW1f * (iR[k - 1] + iR[k + 1]) + kW2f * (iR[k - 2] + iR[k + 2]) + kW3f * (iR[k - 3] + iR[k + 3]);
                writeBin (k, lRe, lIm, rRe, rIm);
            }

            for (int k = juce::jmax (3, halfN - 2); k <= halfN; ++k)
            {
                float lRe, lIm, rRe, rIm;
                nuttallTapEdge (rL, iL, halfN, k, lRe, lIm);
                nuttallTapEdge (rR, iR, halfN, k, rRe, rIm);
                writeBin (k, lRe, lIm, rRe, rIm);
            }

            magStereoEpoch = epoch;
            if (alsoFillMid)
                magMidEpoch = epoch;
        }

        void ensureReassMid (juce::uint64 epoch, double sr, const float* histL, const float* histR,
                             std::atomic<juce::uint64>& execCounter)
        {
            if (reassMidEpoch == epoch && std::fabs (reassSr - sr) < 0.5)
                return;

            ensureRawMid (epoch, histL, histR, execCounter);
            reassM2.resize ((size_t) bins);
            reassFhat.resize ((size_t) bins);
            reassValid.assign ((size_t) bins, 0);

            const double binHz       = sr / (double) fftSize;
            const double reassScale  = (2.0 / (double) fftSize) * kReassGainMatch;
            const double reassScale2 = reassScale * reassScale;
            constexpr float  kAbsMinM2    = 1.0e-11f;
            constexpr double kMaxBinShift = 2.05;

            const float* rArr = rawMidRe.data();
            const float* iArr = rawMidIm.data();

            reassM2[0]    = 0.0f;
            reassFhat[0]  = 0.0f;
            reassM2[(size_t) halfN]   = 0.0f;
            reassFhat[(size_t) halfN] = (float) (0.5 * sr);

            const float reassScale2f = (float) reassScale2;
            for (int k = 1; k < halfN; ++k)
            {
                float r0f, i0f, rm1f, im1f, rp1f, ip1f, rm2f, im2f, rp2f, ip2f, rm3f, im3f, rp3f, ip3f;
                if (k >= 3 && k <= halfN - 3)
                {
                    r0f  = rArr[k];     i0f  = iArr[k];
                    rm1f = rArr[k - 1]; im1f = iArr[k - 1]; rp1f = rArr[k + 1]; ip1f = iArr[k + 1];
                    rm2f = rArr[k - 2]; im2f = iArr[k - 2]; rp2f = rArr[k + 2]; ip2f = iArr[k + 2];
                    rm3f = rArr[k - 3]; im3f = iArr[k - 3]; rp3f = rArr[k + 3]; ip3f = iArr[k + 3];

                    // 单精度底噪快筛：低于绝对门限一半的底噪 bin 直接跳过 14 个 double 转换与导数除法（reassValid 保持 0，100% 无损）
                    const float xReF = kW0f * r0f + kW1f * (rm1f + rp1f) + kW2f * (rm2f + rp2f) + kW3f * (rm3f + rp3f);
                    const float xImF = kW0f * i0f + kW1f * (im1f + ip1f) + kW2f * (im2f + ip2f) + kW3f * (im3f + ip3f);
                    const float m2Approx = (xReF * xReF + xImF * xImF) * reassScale2f;
                    if (m2Approx < 0.5f * kAbsMinM2)
                    {
                        reassM2[(size_t) k]   = m2Approx;
                        reassFhat[(size_t) k] = (float) ((double) k * binHz);
                        continue;
                    }
                }
                else
                {
                    getReflected (rArr, iArr, halfN, k,     r0f,  i0f);
                    getReflected (rArr, iArr, halfN, k - 1, rm1f, im1f); getReflected (rArr, iArr, halfN, k + 1, rp1f, ip1f);
                    getReflected (rArr, iArr, halfN, k - 2, rm2f, im2f); getReflected (rArr, iArr, halfN, k + 2, rp2f, ip2f);
                    getReflected (rArr, iArr, halfN, k - 3, rm3f, im3f); getReflected (rArr, iArr, halfN, k + 3, rp3f, ip3f);
                }

                const double xhRe = kW0d * (double) r0f
                                  + kW1d * ((double) rm1f + (double) rp1f)
                                  + kW2d * ((double) rm2f + (double) rp2f)
                                  + kW3d * ((double) rm3f + (double) rp3f);
                const double xhIm = kW0d * (double) i0f
                                  + kW1d * ((double) im1f + (double) ip1f)
                                  + kW2d * ((double) im2f + (double) ip2f)
                                  + kW3d * ((double) im3f + (double) ip3f);
                const double mag2Raw = xhRe * xhRe + xhIm * xhIm;
                const float  m2      = (float) (mag2Raw * reassScale2);
                reassM2[(size_t) k]  = m2;

                if (m2 < kAbsMinM2 || mag2Raw <= 1.0e-30)
                {
                    reassFhat[(size_t) k] = (float) ((double) k * binHz);
                    continue;
                }

                const double diffRe = kD1d * ((double) rm1f - (double) rp1f)
                                    + kD2d * ((double) rm2f - (double) rp2f)
                                    + kD3d * ((double) rm3f - (double) rp3f);
                const double diffIm = kD1d * ((double) im1f - (double) ip1f)
                                    + kD2d * ((double) im2f - (double) ip2f)
                                    + kD3d * ((double) im3f - (double) ip3f);
                const double xdhRe  = -diffIm;
                const double xdhIm  =  diffRe;
                const double delta  = -(xdhIm * xhRe - xdhRe * xhIm) / mag2Raw;
                if (! std::isfinite (delta) || std::fabs (delta) > kMaxBinShift)
                {
                    reassFhat[(size_t) k] = (float) ((double) k * binHz);
                    continue;
                }

                const double fk = ((double) k + delta) * binHz;
                if (! std::isfinite (fk) || fk <= 0.0)
                {
                    reassFhat[(size_t) k] = (float) ((double) k * binHz);
                    continue;
                }

                reassFhat[(size_t) k]  = (float) fk;
                reassValid[(size_t) k] = 1;
            }

            reassMidEpoch = epoch;
            reassSr       = sr;
        }
    };

    struct PeakSeg
    {
        double fSum     = 0.0;
        double wSum     = 0.0;
        float  energy   = 0.0f;
        float  floorM2  = 0.0f;
        double lastFhat = 0.0;
        int    lastBin  = -2;
        int    bins     = 0;
    };

    struct PeakCand
    {
        double freqHz = 0.0;
        float  energy = 0.0f;
    };

    double getSafeSampleRate() const noexcept
    {
        const double sr = owner.cachedSampleRate.load (std::memory_order_relaxed);
        return (std::isfinite (sr) && sr > 1000.0) ? sr : 48000.0;
    }

    static int sampleRateMultiplier (double sr) noexcept
    {
        if (sr > 112000.0) return 4;
        if (sr >  56000.0) return 2;
        return 1;
    }

    static int clampPow2 (int v, int minPow2, int maxPow2) noexcept
    {
        int s = minPow2;
        while (s < v && s < maxPow2)
            s <<= 1;
        return juce::jlimit (minPow2, maxPow2, s);
    }

    static int floorPow2 (int v, int minPow2, int maxPow2) noexcept
    {
        int s = minPow2;
        while ((s << 1) <= v && (s << 1) <= maxPow2)
            s <<= 1;
        return juce::jlimit (minPow2, maxPow2, s);
    }

    static int octaveBucket (double freqHz) noexcept
    {
        if (! (freqHz > 16.0))
            return 0;
        // IEEE-754 binary64 精确阶码提取：对任意有限 x > 16.0，floor(log2(x / 16.0)) === unbiased_exp(x) - 4 = expBits - 1027
        std::uint64_t bits = 0;
        std::memcpy (&bits, &freqHz, sizeof (bits));
        const int expBits = static_cast<int> ((bits >> 52) & 0x7FFu);
        return juce::jlimit (0, 11, expBits - 1027);
    }

    static float bandRegionPower (const float* magPtr, int halfN, double binHz, double maxFreqHz) noexcept
    {
        if (magPtr == nullptr || halfN <= 1 || binHz <= 0.0)
            return 0.0f;
        const int kHi = juce::jlimit (1, halfN - 1, juce::jmax (3, (int) std::floor (maxFreqHz / binHz)));
        double sum = 0.0;
        for (int k = 1; k <= kHi; ++k)
        {
            const double v = (double) magPtr[k];
            if (std::isfinite (v))
                sum += v * v;
        }
        return (float) sum;
    }

    static float bandPowerWeight (const BandPlan& band, double freqHz) noexcept
    {
        double w = 1.0;
        if (band.crossLoHz > 0.0)
        {
            const double fLo = band.crossLoHz * kInvHalfRatio;
            const double fHi = band.crossLoHz * kHalfRatio;
            if (freqHz <= fLo) return 0.0f;
            if (freqHz < fHi)
            {
                const double u = juce::jlimit (0.0, 1.0, std::log2 (freqHz / fLo) * kInvLogSpan);
                const double s = std::sin (juce::MathConstants<double>::halfPi * u);
                w *= (s * s);
            }
        }
        if (band.crossHiHz > 0.0)
        {
            const double fLo = band.crossHiHz * kInvHalfRatio;
            const double fHi = band.crossHiHz * kHalfRatio;
            if (freqHz >= fHi) return 0.0f;
            if (freqHz > fLo)
            {
                const double u = juce::jlimit (0.0, 1.0, std::log2 (freqHz / fLo) * kInvLogSpan);
                const double c = std::cos (juce::MathConstants<double>::halfPi * u);
                w *= (c * c);
            }
        }
        return (float) w;
    }

    OrderSlot& getSlotForSize (int fftSize) noexcept
    {
        int order = 0;
        int s = 1;
        while (s < fftSize && order < kMaxOrder) { s <<= 1; ++order; }
        const int idx = juce::jlimit (0, kNumOrders - 1, order - kMinOrder);
        return *slots[(size_t) idx];
    }

    void ensureSummary160Lut (double sr, int availBins) noexcept
    {
        if (summary160AvailBins == availBins && std::fabs (summary160Sr - sr) < 0.5)
            return;

        summary160Sr        = sr;
        summary160AvailBins = availBins;
        const double nyq    = sr * 0.5;
        const double binDen = (double) juce::jmax (1, availBins - 1);
        const float  idxDen = (float) juce::jmax (1, AnalyserHub::spectrumBins - 1);

        for (int iBin = 0; iBin < AnalyserHub::spectrumBins; ++iBin)
        {
            const float norm = (float) iBin / idxDen;
            const float skew = std::pow (norm, 2.3f);
            const int   fBin = juce::jlimit (0, availBins - 1,
                                             (int) std::lround (skew * (float) (availBins - 1)));
            const double freq = (double) fBin * nyq / binDen;
            summary160FBin[(size_t) iBin]   = fBin;
            summary160TiltDb[(size_t) iBin] = 4.5f * (float) std::log2 (juce::jmax (20.0, freq) / 1000.0);
        }
    }

    void updateSummary160UnderLock (const OrderSlot& slot, double sr) noexcept
    {
        const int availBins = slot.halfN;
        ensureSummary160Lut (sr, availBins);

        for (int iBin = 0; iBin < AnalyserHub::spectrumBins; ++iBin)
        {
            const int   fBin   = summary160FBin[(size_t) iBin];
            const float rawMag = slot.magMid[(size_t) fBin];
            const float mag    = std::isfinite (rawMag) ? rawMag : 0.0f;
            const float db     = juce::Decibels::gainToDecibels (juce::jmax (1.0e-6f, mag))
                               + summary160TiltDb[(size_t) iBin];

            const float rawMapped = juce::jmap (db, -80.0f, 0.0f, 0.0f, 1.0f);
            const float mapped    = std::isfinite (rawMapped) ? juce::jlimit (0.0f, 1.0f, rawMapped) : 0.0f;

            const float rawPrev = specDataIir[(size_t) iBin];
            const float prev    = std::isfinite (rawPrev) ? rawPrev : 0.0f;
            const float alpha   = (mapped > prev) ? 0.6f : 0.15f;
            const float nextVal = prev + alpha * (mapped - prev);
            specDataIir[(size_t) iBin] = std::isfinite (nextVal) ? nextVal : 0.0f;
        }
    }

    void ensureLatchedUnderLock()
    {
        if (inDispatchedUiFrame)
            return;

        if (owner.lab.reviewing()) {
            if (lastReview!=owner.lab.cursor || reviewVersion!=owner.lab.revision) {
                owner.lab.copy(latchedL.data(),latchedR.data(),owner.lab.cursor,kHistoryCap);
                latchedTotalSamples=(juce::uint64)owner.lab.cursor;
                latchedValidLen=(int)std::min<int64_t>(kHistoryCap,owner.lab.cursor-owner.lab.oldest());
                latchedSilent=juce::FloatVectorOperations::findMinAndMax(latchedL.data(),kHistoryCap).isEmpty()
                           && juce::FloatVectorOperations::findMinAndMax(latchedR.data(),kHistoryCap).isEmpty();
                lastReview=owner.lab.cursor; reviewVersion=owner.lab.revision;
                ++currentEpoch;
            }
            return;
        }
        if (lastReview>=0) { lastReview=-1; latchedTotalSamples=0; }
        const juce::uint64 totalNow = owner.stereoHistTotalSamples.load (std::memory_order_relaxed);
        if (totalNow == latchedTotalSamples)
            return;

        juce::uint64 totalSnap = 0;
        int deltaCopied = 0;
        {
            const juce::SpinLock::ScopedLockType sl (owner.stereoHistLock);
            totalSnap = owner.stereoHistTotalSamples.load (std::memory_order_relaxed);
            const int wp = owner.stereoHistWritePos;

            // 增量锁存快路径：60-120Hz 下每帧仅新增 ~400-800 个样本，在实时音频线程 SpinLock 内仅拷贝增量（缩短锁持有时间 >90%）
            if (latchedTotalSamples > 0 && totalSnap > latchedTotalSamples
                && (totalSnap - latchedTotalSamples) < (juce::uint64) kHistoryCap)
            {
                deltaCopied = (int) (totalSnap - latchedTotalSamples);
                const int startPos   = (wp - deltaCopied + kHistoryCap) % kHistoryCap;
                const int firstChunk = juce::jmin (deltaCopied, kHistoryCap - startPos);
                std::memcpy (deltaScratchL.data(), owner.stereoHistL.data() + startPos, (size_t) firstChunk * sizeof (float));
                std::memcpy (deltaScratchR.data(), owner.stereoHistR.data() + startPos, (size_t) firstChunk * sizeof (float));
                if (firstChunk < deltaCopied)
                {
                    const int rem = deltaCopied - firstChunk;
                    std::memcpy (deltaScratchL.data() + firstChunk, owner.stereoHistL.data(), (size_t) rem * sizeof (float));
                    std::memcpy (deltaScratchR.data() + firstChunk, owner.stereoHistR.data(), (size_t) rem * sizeof (float));
                }
            }
            else
            {
                const int firstChunk = kHistoryCap - wp;
                std::memcpy (latchedL.data(), owner.stereoHistL.data() + wp, (size_t) firstChunk * sizeof (float));
                std::memcpy (latchedR.data(), owner.stereoHistR.data() + wp, (size_t) firstChunk * sizeof (float));
                if (wp > 0)
                {
                    std::memcpy (latchedL.data() + firstChunk, owner.stereoHistL.data(), (size_t) wp * sizeof (float));
                    std::memcpy (latchedR.data() + firstChunk, owner.stereoHistR.data(), (size_t) wp * sizeof (float));
                }
            }
        }

        if (deltaCopied > 0)
        {
            const int keep = kHistoryCap - deltaCopied;
            std::memmove (latchedL.data(), latchedL.data() + deltaCopied, (size_t) keep * sizeof (float));
            std::memmove (latchedR.data(), latchedR.data() + deltaCopied, (size_t) keep * sizeof (float));
            std::memcpy  (latchedL.data() + keep, deltaScratchL.data(), (size_t) deltaCopied * sizeof (float));
            std::memcpy  (latchedR.data() + keep, deltaScratchR.data(), (size_t) deltaCopied * sizeof (float));
        }

        latchedTotalSamples = totalSnap;
        latchedValidLen     = (int) juce::jmin<juce::uint64> (totalSnap, (juce::uint64) kHistoryCap);

        float peakAbs = 0.0f;
        if (latchedValidLen > 0)
        {
            const int start = kHistoryCap - latchedValidLen;
            const auto rangeL = juce::FloatVectorOperations::findMinAndMax (latchedL.data() + start, latchedValidLen);
            const auto rangeR = juce::FloatVectorOperations::findMinAndMax (latchedR.data() + start, latchedValidLen);
            peakAbs = juce::jmax (juce::jmax (std::fabs (rangeL.getStart()), std::fabs (rangeL.getEnd())),
                                  juce::jmax (std::fabs (rangeR.getStart()), std::fabs (rangeR.getEnd())));
        }
        latchedSilent = (latchedValidLen <= 0 || ! std::isfinite (peakAbs) || peakAbs < 1.0e-9f);
        ++currentEpoch;
    }

    void buildBandPlan (FftSpec spec, double sr, BandPlan (&out)[kMaxBands], int& outNumBands) const noexcept
    {
        const double nyquist = sr * 0.5;
        const int    srMul   = sampleRateMultiplier (sr);

        if (spec.rule == FftRule::legacyMain || spec.rule == FftRule::fixedSize)
        {
            int target = (spec.rule == FftRule::legacyMain)
                             ? owner.mainFftSizeRequest.load (std::memory_order_relaxed)
                             : spec.fftSize;
            if (spec.rule == FftRule::fixedSize && spec.scaleWithSampleRate)
                target *= srMul;
            const int n = clampPow2 (target, 512, kHistoryCap);
            out[0]      = { n, 0.0, nyquist, 0.0, 0.0 };
            outNumBands = 1;
            return;
        }

        const int maxAvail = (latchedValidLen >= 512)
                                 ? floorPow2 (juce::jmax (1024, latchedValidLen), 512, kHistoryCap)
                                 : kHistoryCap;

        if (spec.rule == FftRule::beatClub)
        {
            constexpr double c0 = 180.0;
            constexpr double c1 = 1100.0;
            out[0] = { clampPow2 (2048 * srMul, 1024, maxAvail), 0.0,                c0 * kHalfRatio, 0.0, c0 };
            out[1] = { clampPow2 (1024 * srMul,  512, maxAvail), c0 * kInvHalfRatio, c1 * kHalfRatio, c0,  c1 };
            out[2] = { clampPow2 (512  * srMul,  512, maxAvail), c1 * kInvHalfRatio, nyquist,         c1,  0.0 };
            outNumBands = 3;
            return;
        }

        const int baseLow  = (spec.rule == FftRule::multiResHq) ? 16384 : 8192;
        const int sizes[kMaxBands] = {
            clampPow2 (baseLow * srMul, 1024, maxAvail),
            clampPow2 (4096    * srMul, 1024, maxAvail),
            clampPow2 (2048    * srMul, 1024, maxAvail),
            clampPow2 (1024    * srMul,  512, maxAvail),
            clampPow2 (512     * srMul,  512, maxAvail)
        };

        out[0] = { sizes[0], 0.0,                         kCrossHz[0] * kHalfRatio, 0.0,         kCrossHz[0] };
        out[1] = { sizes[1], kCrossHz[0] * kInvHalfRatio, kCrossHz[1] * kHalfRatio, kCrossHz[0], kCrossHz[1] };
        out[2] = { sizes[2], kCrossHz[1] * kInvHalfRatio, kCrossHz[2] * kHalfRatio, kCrossHz[1], kCrossHz[2] };
        out[3] = { sizes[3], kCrossHz[2] * kInvHalfRatio, kCrossHz[3] * kHalfRatio, kCrossHz[2], kCrossHz[3] };
        out[4] = { sizes[4], kCrossHz[3] * kInvHalfRatio, nyquist,                 kCrossHz[3], 0.0 };
        outNumBands = kMaxBands;
    }

    static void ensureAxisGrid (AxisGrid& grid, int numPoints, double fLo, double fHi, y2k::fscale::Scale scale)
    {
        if (grid.numPoints == numPoints && grid.scale == scale
            && grid.fLo == fLo && grid.fHi == fHi
            && (int) grid.centerHz.size() == numPoints)
            return;

        grid.numPoints = numPoints;
        grid.fLo       = fLo;
        grid.fHi       = fHi;
        grid.scale     = scale;
        grid.centerHz.resize ((size_t) numPoints);
        grid.edgeHz.resize ((size_t) (numPoints + 1));

        const double denom = (double) juce::jmax (1, numPoints - 1);
        for (int i = 0; i < numPoints; ++i)
            grid.centerHz[(size_t) i] = y2k::fscale::fromUnit (scale, (double) i / denom, fLo, fHi);

        grid.edgeHz[0] = fLo;
        for (int i = 1; i < numPoints; ++i)
            grid.edgeHz[(size_t) i] = y2k::fscale::fromUnit (scale, ((double) i - 0.5) / denom, fLo, fHi);
        grid.edgeHz[(size_t) numPoints] = fHi;
    }

    static float sampleBandMag (const float* magPtr, int maxBin, double invBinHz,
                                double fCenter, double fEdgeLo, double fEdgeHi,
                                bool perBin) noexcept
    {
        if (magPtr == nullptr || maxBin <= 0)
            return 0.0f;

        if (perBin)
        {
            const int b = juce::jlimit (0, maxBin - 1, (int) std::lround (fCenter * invBinHz));
            const float v = std::fabs (magPtr[b]);
            return std::isfinite (v) ? v : 0.0f;
        }

        const int bLo = (int) std::ceil  (fEdgeLo * invBinHz);
        const int bHi = (int) std::floor (fEdgeHi * invBinHz);
        if (bHi < bLo)
        {
            const double bf = fCenter * invBinHz;
            const int i0    = juce::jlimit (0, maxBin - 1, (int) std::floor (bf));
            const int i1    = juce::jmin (maxBin - 1, i0 + 1);
            const float fr  = (float) juce::jlimit (0.0, 1.0, bf - (double) i0);
            const float m0  = std::fabs (magPtr[i0]);
            const float m1  = std::fabs (magPtr[i1]);
            const float v   = m0 + (m1 - m0) * fr;
            return std::isfinite (v) ? v : 0.0f;
        }

        const int cLo = juce::jlimit (0, maxBin - 1, bLo);
        const int cHi = juce::jlimit (cLo, maxBin - 1, bHi);
        float peak = 0.0f;
        for (int k = cLo; k <= cHi; ++k)
        {
            const float v = std::fabs (magPtr[k]);
            if (std::isfinite (v) && v > peak)
                peak = v;
        }
        return peak;
    }

    static void sampleSingleBandToGrid (const float* magPtr, int maxBin, double invBinHz,
                                        const AxisGrid& grid, bool perBin, float* out) noexcept
    {
        for (int i = 0; i < grid.numPoints; ++i)
        {
            out[i] = sampleBandMag (magPtr, maxBin, invBinHz,
                                    grid.centerHz[(size_t) i],
                                    grid.edgeHz[(size_t) i],
                                    grid.edgeHz[(size_t) (i + 1)],
                                    perBin);
        }
    }

    AnalyserHub&                  owner;
    mutable juce::CriticalSection bankLock;

    std::vector<float> latchedL;
    std::vector<float> latchedR;
    std::vector<float> deltaScratchL;
    std::vector<float> deltaScratchR;
    int64_t lastReview=-1;
    unsigned reviewVersion=0;
    juce::uint64       latchedTotalSamples  = 0;
    int                latchedValidLen      = 0;
    bool               latchedSilent        = true;
    bool               inDispatchedUiFrame  = false;
    juce::uint64       currentEpoch         = 1;
    juce::uint64       specDataUpdatedEpoch = 0;

    double                                        summary160Sr        = 0.0;
    int                                           summary160AvailBins = 0;
    std::array<int,   AnalyserHub::spectrumBins>  summary160FBin      {};
    std::array<float, AnalyserHub::spectrumBins>  summary160TiltDb    {};

    std::array<std::unique_ptr<OrderSlot>, kNumOrders> slots {};
    std::array<float, AnalyserHub::spectrumBins>       specDataIir {};

    AxisGrid              axisGridA;
    AxisGrid              axisGridB;
    std::vector<float>    accumA;
    std::vector<float>    accumB;
    std::vector<PeakSeg>  segsScratch;
    std::vector<PeakCand> peakCandidates;

    std::atomic<juce::uint64> totalFftExecutions { 0 };
};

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

        auto& tape=owner.lab;
        tape.pump();
        if (tape.timelines==0 || stampRevision!=tape.revision) {
            stamps.clear(); stampRevision=tape.revision;
        }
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
        frame->activeMask     = mask;
        frame->tickCount      = ++dispatchTickCounter; // UI 侧模块自行分频
        frame->timeSec        = nowSec;
        frame->dtSec          = (float) juce::jlimit (0.001, 0.1, dt);
        frame->oscPeakAbs     = 0.0f;
        frame->oscSilent      = true;
        frame->spectrumSilent = true;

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
            {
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

            if (tape.reviewing()) {
                tape.copy(frame->oscL.data(),frame->oscR.data(),tape.cursor,oscilloscopeBufferSize);
                frame->oscTotalSamples=(juce::uint64)tape.cursor;
            }
            // 在锁外对 L1 热态 2048 样本执行单次 SIMD 峰值统计，供 10+ 示波器/波形模块零扫描复用
            const auto rangeL = juce::FloatVectorOperations::findMinAndMax (frame->oscL.data(), oscilloscopeBufferSize);
            const auto rangeR = juce::FloatVectorOperations::findMinAndMax (frame->oscR.data(), oscilloscopeBufferSize);
            const float pk = juce::jmax (juce::jmax (std::fabs (rangeL.getStart()), std::fabs (rangeL.getEnd())),
                                         juce::jmax (std::fabs (rangeR.getStart()), std::fabs (rangeR.getEnd())));
            frame->oscPeakAbs = std::isfinite (pk) ? pk : 0.0f;
            frame->oscSilent  = (frame->oscPeakAbs <= 1.0e-5f);
        }

        struct ScopedSpectrumFrameGuard
        {
            SpectrumBank* bank = nullptr;
            ~ScopedSpectrumFrameGuard()
            {
                if (bank != nullptr)
                    bank->endDispatchedFrame();
            }
        } spectrumFrameGuard;

        if (frame->has (Kind::Spectrum) && owner.spectrumBank != nullptr)
        {
            int fftSize = 2048;
            bool specSilent = true;
            owner.spectrumBank->beginDispatchedFrame (frame->spectrumMag, frame->spectrumData, fftSize, specSilent);
            frame->spectrumSilent   = specSilent;
            spectrumFrameGuard.bank = owner.spectrumBank.get();

            const double srNow = owner.cachedSampleRate.load (std::memory_order_relaxed);
            const double binHz = (fftSize > 0 && srNow > 0.0)
                                     ? srNow / (double) fftSize : 0.0;

            frame->pitch = owner.pitchTracker.pushSpectrum (frame->spectrumMag.data(),
                                                            (int) frame->spectrumMag.size(),
                                                            binHz,
                                                            frame->dtSec,
                                                            specSilent);
        }

        if (frame->has (Kind::Loudness))
            frame->loudness = owner.loudnessMeter.getSnapshot();

        if (frame->has (Kind::Phase))
            frame->phase    = owner.phaseCorrelator.getSnapshot();

        if (frame->has (Kind::Dynamics))
            frame->dynamics = owner.dynamicsMeter.getSnapshot();

        if (frame->has (Kind::MusicAnalysis))
            frame->musicAnalysis = owner.musicEngine.getResult();

        // Sample-clocked meter history, independent of the display frame rate.
        if(tape.timelines>0 && tape.head>0) {
            if(stamps.empty() || (tape.head-stamps.back().end)>=tape.rate/40.0)
                stamps.push_back({tape.head,frame->loudness,frame->phase,frame->dynamics,frame->musicAnalysis});
            while(!stamps.empty() && stamps.front().end<tape.oldest()) stamps.pop_front();
            if(tape.reviewing() && !stamps.empty()) {
                auto it=std::lower_bound(stamps.begin(),stamps.end(),tape.cursor,
                    [](const Stamp& s,int64_t p){return s.end<p;});
                if(it==stamps.end() || (it!=stamps.begin() && it->end-tape.cursor>tape.cursor-(it-1)->end)) --it;
                frame->loudness=it->loud; frame->phase=it->phase;
                frame->dynamics=it->dynamics; frame->musicAnalysis=it->music;
            }
        }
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
        for (const auto& entry : localCopy)
        {
            if (entry.listener == nullptr)
                continue;

            bool active = true;
            if (auto* comp = entry.component)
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
                activeListeners.push_back(entry.listener);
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
        if (!tape.reviewing() && frame->has (Kind::Loudness))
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
    struct Stamp {
        int64_t end;
        LoudnessMeter::Snapshot loud;
        PhaseCorrelator::Snapshot phase;
        DynamicRangeMeter::Snapshot dynamics;
        y2k::music::Result music;
    };
    std::deque<Stamp> stamps;
    unsigned stampRevision=0;
    juce::uint64 dispatchTickCounter = 0;

    double lastDispatchSec = 0.0;
    bool   dispatching     = false;

    std::array<std::shared_ptr<FrameSnapshot>, 4> snapshotPool {};
    size_t evictCursor = 0;

    std::vector<ListenerEntry> listenerScratch;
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

    void audioDeviceStopped() override { const juce::SpinLock::ScopedLockType lock(clipLock); clipOwner=nullptr; }
    bool play(const void* id,const juce::AudioBuffer<float>& audio,double rate) {
        if (rate<=0 || !std::isfinite(rate) || audio.getNumChannels()==0 || audio.getNumSamples()<1 || !ensureOpen()) return false;
        juce::AudioBuffer<float> temp;
        temp.makeCopyOf(audio);
        const juce::SpinLock::ScopedLockType lock(clipLock);
        std::swap(temp,clip); clipRate=rate; clipPos=0; clipOwner=id;
        return true;
    }
    void stop(const void* id) {
        const juce::SpinLock::ScopedLockType lock(clipLock);
        if(id==clipOwner) clipOwner=nullptr;
    }
    bool playing(const void* id) const {
        const juce::SpinLock::ScopedLockType lock(clipLock);
        return clipOwner==id;
    }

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

        {
            const juce::SpinLock::ScopedTryLockType lock(clipLock);
            if(lock.isLocked() && clipOwner!=nullptr) {
                const int len=clip.getNumSamples();
                const double step=clipRate/currentSampleRate;
                for(int i=0;i<numSamples && clipPos<len;++i,clipPos+=step) {
                    const int a=(int)clipPos, b=std::min(a+1,len-1);
                    const float f=(float)(clipPos-a);
                    const float fade=(float)std::min({1.0,clipPos/(0.005*clipRate),(len-clipPos)/(0.005*clipRate)});
                    for(int c=0;c<std::min(numOutputChannels,2);++c) if(outputChannelData[c]) {
                        auto* x=clip.getReadPointer(std::min(c,clip.getNumChannels()-1));
                        const float v=fade*(x[a]+f*(x[b]-x[a]));
                        outputChannelData[c][i]=std::isfinite(v)?juce::jlimit(-1.f,1.f,v):0.f;
                    }
                }
                if(clipPos>=len) clipOwner=nullptr;
            }
        }
        if (numOutputChannels <= 0 || numSamples <= 0 || ! synth.isAudible())
            return;

        float* outL = outputChannelData[0];
        float* outR = (numOutputChannels >= 2) ? outputChannelData[1] : nullptr;
        synth.renderAdd (outL, outR, numSamples, currentSampleRate);
    }

private:
    mutable juce::SpinLock clipLock;
    juce::AudioBuffer<float> clip;
    double clipRate=0,clipPos=0;
    const void* clipOwner=nullptr;
    y2k::audio::PianoSineSynth& synth;
    juce::AudioDeviceManager    deviceManager;
    double                      currentSampleRate = 48000.0;
    bool                        initialised       = false;
    juce::uint32                lastFailMs        = 0;
};

// ==========================================================
// AnalyserHub
// ==========================================================
bool AnalyserHub::playLabClip(const void* id,const juce::AudioBuffer<float>& audio,double rate)
{
    if(!standalonePreviewMode.load(std::memory_order_acquire)) return false;
    if(!pianoPreviewOutput) pianoPreviewOutput=std::make_unique<PianoPreviewOutput>(pianoSynth);
    return pianoPreviewOutput->play(id,audio,rate);
}
bool AnalyserHub::isPlayingLabClip(const void* id) const {return pianoPreviewOutput && pianoPreviewOutput->playing(id);}
void AnalyserHub::stopLabClip(const void* id) {if(pianoPreviewOutput) pianoPreviewOutput->stop(id);}

AnalyserHub::AnalyserHub()
{
    stereoHistL.assign ((size_t) stereoHistoryBufferSize, 0.0f);
    stereoHistR.assign ((size_t) stereoHistoryBufferSize, 0.0f);
    spectrumBank    = std::make_unique<SpectrumBank> (*this);
    frameDispatcher = std::make_unique<FrameDispatcher> (*this);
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
    lab.split();
    cachedSampleRate.store (sampleRate, std::memory_order_relaxed);

    // 示波器缓冲清零
    {
        const juce::SpinLock::ScopedLockType sl(oscLock);
        oscBufL.fill(0.0f);
        oscBufR.fill(0.0f);
        oscWritePos = 0;
        oscTotalSamples.store (0, std::memory_order_relaxed);
    }

    // 连续双声道历史环与共享多阶 FFT 缓存清零
    {
        const juce::SpinLock::ScopedLockType sl (stereoHistLock);
        std::fill (stereoHistL.begin(), stereoHistL.end(), 0.0f);
        std::fill (stereoHistR.begin(), stereoHistR.end(), 0.0f);
        stereoHistWritePos = 0;
        stereoHistTotalSamples.store (0, std::memory_order_relaxed);
    }
    if (spectrumBank != nullptr)
        spectrumBank->reset();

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

    if (manualMeterReset.exchange(false,std::memory_order_acq_rel)) resetLoudness();
    lab.push(left,right,numSamples,numChannels,getSampleRate());
    // 诊断：音频链路心跳（开关开启时一次原子写；关闭时一次原子读）
    y2k::diag::heartbeat (y2k::diag::Channel::Audio);

    // P01 真实音频活跃监测 + 单趟有限值/幅值快筛（当整块有限且未溢出时下游环形缓冲走纯 memcpy 快路径，消除最多 7 遍逐样本 std::isfinite 重复扫描）
    bool allFinite      = true;
    bool allSpecBounded = true;
    {
        constexpr float kSpecLinearBound = 1024.0f;
        double sumSq = 0.0;
        int validCount = 0;
        const bool stereoDistinct = (numChannels >= 2 && right != left);
        for (int i = 0; i < numSamples; ++i)
        {
            const float l = left[i];
            if (std::isfinite (l))
            {
                if (l > kSpecLinearBound || l < -kSpecLinearBound)
                    allSpecBounded = false;
                sumSq += static_cast<double> (l) * static_cast<double> (l);
                ++validCount;
            }
            else
            {
                allFinite      = false;
                allSpecBounded = false;
            }

            if (stereoDistinct)
            {
                const float r = right[i];
                if (std::isfinite (r))
                {
                    if (r > kSpecLinearBound || r < -kSpecLinearBound)
                        allSpecBounded = false;
                    sumSq += static_cast<double> (r) * static_cast<double> (r);
                    ++validCount;
                }
                else
                {
                    allFinite      = false;
                    allSpecBounded = false;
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

    if (wantOsc)      pushSamplesToOscilloscope (left, right, numSamples, allFinite);
    if (wantSpec)     pushSamplesToSpectrum     (left, right, numSamples, allFinite && allSpecBounded);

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
void AnalyserHub::pushSamplesToOscilloscope(const float* left, const float* right, int numSamples, bool knownFinite)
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

    // 超大块（如 4096..65536 样本）只保留最新 oscilloscopeBufferSize 个样本写入环形缓冲，不浪费锁内循环覆盖头部
    const int skipHead = (numSamples > oscilloscopeBufferSize) ? (numSamples - oscilloscopeBufferSize) : 0;
    int samplesRemaining = numSamples - skipHead;
    int srcPos = skipHead;

    if (knownFinite)
    {
        while (samplesRemaining > 0)
        {
            const int spaceTillEnd = oscilloscopeBufferSize - oscWritePos;
            const int chunk        = juce::jmin (samplesRemaining, spaceTillEnd);
            std::memcpy (oscBufL.data() + oscWritePos, left  + srcPos, (size_t) chunk * sizeof (float));
            std::memcpy (oscBufR.data() + oscWritePos, right + srcPos, (size_t) chunk * sizeof (float));
            oscWritePos       = (oscWritePos + chunk) % oscilloscopeBufferSize;
            srcPos           += chunk;
            samplesRemaining -= chunk;
        }
    }
    else
    {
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
    }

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

juce::uint64 AnalyserHub::getStereoHistorySnapshot (float* destL, float* destR, int numSamples)
{
    if ((destL == nullptr && destR == nullptr) || numSamples <= 0)
        return stereoHistTotalSamples.load (std::memory_order_relaxed);

    const int cap = stereoHistoryBufferSize;
    const int n   = juce::jlimit (1, cap, numSamples);

    if (lab.reviewing()) {lab.copy(destL,destR,lab.cursor,n);return (juce::uint64)lab.cursor;}
    const juce::SpinLock::ScopedLockType sl (stereoHistLock);
    const int startPos   = (stereoHistWritePos - n + cap) % cap;
    const int firstChunk = juce::jmin (n, cap - startPos);
    if (destL != nullptr)
    {
        std::memcpy (destL, stereoHistL.data() + startPos, (size_t) firstChunk * sizeof (float));
        if (firstChunk < n)
            std::memcpy (destL + firstChunk, stereoHistL.data(), (size_t) (n - firstChunk) * sizeof (float));
    }
    if (destR != nullptr)
    {
        std::memcpy (destR, stereoHistR.data() + startPos, (size_t) firstChunk * sizeof (float));
        if (firstChunk < n)
            std::memcpy (destR + firstChunk, stereoHistR.data(), (size_t) (n - firstChunk) * sizeof (float));
    }
    return stereoHistTotalSamples.load (std::memory_order_relaxed);
}

juce::uint64 AnalyserHub::getMonoHistorySnapshot (float* dest, int numSamples)
{
    if (dest == nullptr || numSamples <= 0)
        return stereoHistTotalSamples.load (std::memory_order_relaxed);

    const int cap = stereoHistoryBufferSize;
    const int n   = juce::jlimit (1, cap, numSamples);

    if (lab.reviewing()) {
        std::vector<float> right((size_t)n);
        lab.copy(dest,right.data(),lab.cursor,n);
        for(int i=0;i<n;++i) dest[i]=0.5f*(dest[i]+right[(size_t)i]);
        return (juce::uint64)lab.cursor;
    }
    // UI 帧分发期间直接从 SpectrumBank 已锁存的双声道快照做 SIMD 降混，彻底避免再次争抢实时音频线程的 stereoHistLock
    if (spectrumBank != nullptr)
    {
        juce::uint64 latchedTotal = 0;
        if (spectrumBank->tryCopyLatchedMono (dest, n, latchedTotal))
            return latchedTotal;
    }

    const juce::SpinLock::ScopedLockType sl (stereoHistLock);
    const int startPos   = (stereoHistWritePos - n + cap) % cap;
    const int firstChunk = juce::jmin (n, cap - startPos);

    const float* l0 = stereoHistL.data() + startPos;
    const float* r0 = stereoHistR.data() + startPos;
    for (int i = 0; i < firstChunk; ++i)
        dest[i] = (l0[i] + r0[i]) * 0.5f;

    if (firstChunk < n)
    {
        const int rem   = n - firstChunk;
        const float* l1 = stereoHistL.data();
        const float* r1 = stereoHistR.data();
        float* dst1     = dest + firstChunk;
        for (int i = 0; i < rem; ++i)
            dst1[i] = (l1[i] + r1[i]) * 0.5f;
    }
    return stereoHistTotalSamples.load (std::memory_order_relaxed);
}

bool AnalyserHub::getSharedRawMidFft (int fftSize, std::vector<float>& outRe, std::vector<float>& outIm)
{
    if (spectrumBank == nullptr)
        return false;
    return spectrumBank->getSharedRawMidFft (fftSize, outRe, outIm);
}

bool AnalyserHub::getSharedRawMidFftView (int fftSize, const float*& outRe, const float*& outIm, bool& outSilent)
{
    if (spectrumBank == nullptr)
        return false;
    return spectrumBank->getSharedRawMidFftView (fftSize, outRe, outIm, outSilent);
}

juce::uint64 AnalyserHub::getSharedFftExecutionCount() const noexcept
{
    return (spectrumBank != nullptr) ? spectrumBank->getTotalFftExecutions() : 0;
}

// ==========================================================
// 频谱收集（音频线程零 FFT）与按需多阶共享 FFT 查询（UI 线程）
// ==========================================================
void AnalyserHub::setMainFftSize (int size) noexcept
{
    int s = 1, order = 0;
    while (s < size && order < 16) { s <<= 1; ++order; }
    if (s != size || s < 512 || s > 16384)
        return;

    mainFftSizeRequest.store (s, std::memory_order_relaxed);
}

void AnalyserHub::pushSamplesToSpectrum (const float* left, const float* right, int numSamples, bool knownCleanBounded)
{
#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::ScopedPerfTimer stageTimer (y2k::perf::FunctionId::analyserSpectrum,
                                           y2k::perf::Partition::audioAnalysis,
                                           y2k::perf::ThreadRole::audio);
#endif
    if (numSamples <= 0 || (int) stereoHistL.size() != stereoHistoryBufferSize
        || (int) stereoHistR.size() != stereoHistoryBufferSize)
        return;

    // 保留 >0 dBFS 浮点线性余量（严禁在 ±1.0 硬削顶产生奇次谐波），仅消毒非有限值与极端溢出
    constexpr float kMaxFftLinearSample = 1024.0f;

#if Y2K_ENABLE_PERF_COUNTERS
    const auto waitStart = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
    const juce::SpinLock::ScopedLockType sl (stereoHistLock);
#if Y2K_ENABLE_PERF_COUNTERS
    const auto lockNs = y2k::perf::PerformanceCounterSystem::nowNs();
    stageTimer.addLockWait (lockNs - waitStart);
    y2k::perf::PerformanceCounterSystem::instance().recordDuration (
        y2k::perf::FunctionId::lockSpec,
        y2k::perf::Partition::dataCommunication,
        y2k::perf::ThreadRole::audio,
        0,
        lockNs - waitStart);
#endif

    const int skipHead = (numSamples > stereoHistoryBufferSize) ? (numSamples - stereoHistoryBufferSize) : 0;
    int remaining = numSamples - skipHead;
    int srcPos    = skipHead;

    if (knownCleanBounded)
    {
        while (remaining > 0)
        {
            const int space = stereoHistoryBufferSize - stereoHistWritePos;
            const int chunk = juce::jmin (remaining, space);
            std::memcpy (stereoHistL.data() + stereoHistWritePos, left  + srcPos, (size_t) chunk * sizeof (float));
            std::memcpy (stereoHistR.data() + stereoHistWritePos, right + srcPos, (size_t) chunk * sizeof (float));
            stereoHistWritePos = (stereoHistWritePos + chunk) % stereoHistoryBufferSize;
            srcPos    += chunk;
            remaining -= chunk;
        }
    }
    else
    {
        while (remaining > 0)
        {
            const int space = stereoHistoryBufferSize - stereoHistWritePos;
            const int chunk = juce::jmin (remaining, space);
            float* dstL     = stereoHistL.data() + stereoHistWritePos;
            float* dstR     = stereoHistR.data() + stereoHistWritePos;
            for (int k = 0; k < chunk; ++k)
            {
                const float rawL = left[srcPos + k];
                const float rawR = right[srcPos + k];
                dstL[k] = std::isfinite (rawL) ? juce::jlimit (-kMaxFftLinearSample, kMaxFftLinearSample, rawL) : 0.0f;
                dstR[k] = std::isfinite (rawR) ? juce::jlimit (-kMaxFftLinearSample, kMaxFftLinearSample, rawR) : 0.0f;
            }
            stereoHistWritePos = (stereoHistWritePos + chunk) % stereoHistoryBufferSize;
            srcPos    += chunk;
            remaining -= chunk;
        }
    }
    stereoHistTotalSamples.fetch_add ((juce::uint64) numSamples, std::memory_order_relaxed);
}

void AnalyserHub::getSpectrumSnapshot (juce::Array<float>& dest)
{
    if (spectrumBank != nullptr)
        spectrumBank->copySnapshot160 (dest);
    else
        dest.resize (spectrumBins);
}

void AnalyserHub::getSpectrumMagnitudes (juce::Array<float>& dest)
{
#if Y2K_ENABLE_PERF_COUNTERS
    const auto t0 = juce::Time::getHighResolutionTicks();
#endif

    if (spectrumBank != nullptr)
        spectrumBank->copyMagnitudes1024 (dest);
    else
        dest.resize (spectrumMagSize);

#if Y2K_ENABLE_PERF_COUNTERS
    const auto t1 = juce::Time::getHighResolutionTicks();
    const auto us = static_cast<juce::int64> (juce::Time::highResolutionTicksToSeconds (t1 - t0) * 1.0e6);
    perfSnapCount.fetch_add (1, std::memory_order_relaxed);
    perfSnapTotalUs.fetch_add (us, std::memory_order_relaxed);
#endif
}

void AnalyserHub::getSpectrumMagnitudesBlended (juce::Array<float>& dest,
                                                int   numPoints,
                                                float fMin,
                                                float fMax,
                                                bool  perBin,
                                                y2k::fscale::Scale scale,
                                                FftSpec spec)
{
    if (spectrumBank != nullptr)
        spectrumBank->getBlendedSingleChannel (dest, SpectrumSource::mid, numPoints, fMin, fMax, perBin, scale, spec);
}

void AnalyserHub::getSpectrumMagnitudesBlendedLR (juce::Array<float>& destL,
                                                  juce::Array<float>& destR,
                                                  int   numPoints,
                                                  float fMin,
                                                  float fMax,
                                                  bool  perBin,
                                                  y2k::fscale::Scale scale,
                                                  FftSpec spec)
{
    if (spectrumBank != nullptr)
        spectrumBank->getBlendedLR (destL, destR, numPoints, fMin, fMax, perBin, scale, spec);
}

void AnalyserHub::getSpectrumMagnitudesBlendedSide (juce::Array<float>& dest,
                                                    int   numPoints,
                                                    float fMin,
                                                    float fMax,
                                                    bool  perBin,
                                                    y2k::fscale::Scale scale,
                                                    FftSpec spec)
{
    if (spectrumBank != nullptr)
        spectrumBank->getBlendedSingleChannel (dest, SpectrumSource::side, numPoints, fMin, fMax, perBin, scale, spec);
}

void AnalyserHub::copySpectrumBins (juce::Array<float>& dest,
                                    SpectrumSource src,
                                    double& outBinHz,
                                    FftSpec spec)
{
    if (spectrumBank != nullptr)
        spectrumBank->copyBins (dest, src, outBinHz, spec);
    else
    {
        dest.clearQuick();
        outBinHz = 0.0;
    }
}

void AnalyserHub::copyMultiResSpectrumPoints (juce::Array<float>& outMags,
                                              juce::Array<float>& outFreqsHz,
                                              SpectrumSource src,
                                              float fMin,
                                              float fMax,
                                              bool highResLowEnd)
{
    if (spectrumBank != nullptr)
        spectrumBank->copyMultiResPoints (outMags, outFreqsHz, src, fMin, fMax, highResLowEnd);
    else
    {
        outMags.clearQuick();
        outFreqsHz.clearQuick();
    }
}

void AnalyserHub::getSpectrumReassignedBlended (juce::Array<float>& dest,
                                                int   numPoints,
                                                float fMin,
                                                float fMax,
                                                y2k::fscale::Scale scale,
                                                FftSpec spec)
{
    if (spectrumBank != nullptr)
        spectrumBank->getReassignedBlended (dest, numPoints, fMin, fMax, scale, spec);
}

void AnalyserHub::getSpectrumReassignedPeaks (std::vector<ReassignedPeak>& out,
                                              float fMinHz,
                                              float fMaxHz,
                                              int   maxPeaks,
                                              FftSpec spec)
{
    if (spectrumBank != nullptr)
        spectrumBank->getReassignedPeaks (out, fMinHz, fMaxHz, maxPeaks, spec);
    else
        out.clear();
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
    auto* asComp = dynamic_cast<juce::Component*> (listener);
    const juce::ScopedLock sl (frameListenersLock);
    // 去重
    for (const auto& entry : frameListeners)
        if (entry.listener == listener) return;
    frameListeners.push_back ({ listener, asComp });
    frameListenersReserved = juce::jmax (frameListenersReserved, static_cast<int> (frameListeners.size()));
}

void AnalyserHub::removeFrameListener (FrameListener* listener)
{
    if (listener == nullptr) return;
    const juce::ScopedLock sl (frameListenersLock);
    for (auto it = frameListeners.begin(); it != frameListeners.end(); ++it)
    {
        if (it->listener == listener)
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
