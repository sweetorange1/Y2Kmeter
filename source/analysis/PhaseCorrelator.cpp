#include "source/analysis/AnalyserHub.h"
#include <cmath>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define Y2K_PHASE_SSE2 1
#endif

// ==========================================================
// PhaseCorrelator —— 立体声相位相关 & 宽度
//
// 使用 EMA（exponential moving average）估计一阶矩，避免
// 维护大量历史样本。时间常数 ~50ms，与人耳感知一致。
// ==========================================================

void PhaseCorrelator::prepare(double sampleRate)
{
    // EMA 一阶低通：tau = 50ms
    const double tau = 0.050;
    const double safeSr = (std::isfinite (sampleRate) && sampleRate >= 1.0) ? sampleRate : 48000.0;
    alpha = 1.0 - std::exp (-1.0 / (tau * safeSr));
    reset();
}

void PhaseCorrelator::reset()
{
    sLL = sRR = sLR = sMM = sSS = 0.0;

    const juce::SpinLock::ScopedLockType sl(snapLock);
    snap = Snapshot{};
}

void PhaseCorrelator::pushStereo(const float* left, const float* right, int numSamples)
{
    pushStereoImpl (left, right, numSamples, false);
}

void PhaseCorrelator::pushStereoImpl(const float* left, const float* right, int numSamples, bool knownClean)
{
    if (left == nullptr || right == nullptr || numSamples <= 0)
        return;

    const double a = alpha;
    const double oneMinusA = 1.0 - a;

    double lLocal = sLL, rLocal = sRR, lrLocal = sLR;
    double mmLocal = sMM, ssLocal = sSS;
    if (! std::isfinite (lLocal) || ! std::isfinite (rLocal) || ! std::isfinite (lrLocal)
        || ! std::isfinite (mmLocal) || ! std::isfinite (ssLocal))
    {
        lLocal = rLocal = lrLocal = mmLocal = ssLocal = 0.0;
    }

#if defined(Y2K_PHASE_SSE2)
    const __m128d vA         = _mm_set1_pd (a);
    const __m128d vOneMinusA = _mm_set1_pd (oneMinusA);
    const __m128d vHalf      = _mm_set1_pd (0.5);
    __m128d vLR = _mm_setr_pd (lLocal, rLocal);
    __m128d vMS = _mm_setr_pd (mmLocal, ssLocal);

    for (int i = 0; i < numSamples; ++i)
    {
        const float rawL = left[i];
        const float rawR = right[i];
        const double L = y2k::analysis::detail::meterInput (rawL, knownClean);
        const double R = y2k::analysis::detail::meterInput (rawR, knownClean);

        const __m128d inLR = _mm_setr_pd (L, R);
        const __m128d inMS = _mm_mul_pd (_mm_setr_pd (L + R, L - R), vHalf);

        vLR = _mm_add_pd (_mm_mul_pd (vOneMinusA, vLR), _mm_mul_pd (vA, _mm_mul_pd (inLR, inLR)));
        vMS = _mm_add_pd (_mm_mul_pd (vOneMinusA, vMS), _mm_mul_pd (vA, _mm_mul_pd (inMS, inMS)));
        lrLocal = oneMinusA * lrLocal + a * L * R;
    }

    double outLR[2], outMS[2];
    _mm_storeu_pd (outLR, vLR);
    _mm_storeu_pd (outMS, vMS);
    lLocal  = outLR[0];
    rLocal  = outLR[1];
    mmLocal = outMS[0];
    ssLocal = outMS[1];
#else
    for (int i = 0; i < numSamples; ++i)
    {
        const float rawL = left[i];
        const float rawR = right[i];
        const double L = y2k::analysis::detail::meterInput (rawL, knownClean);
        const double R = y2k::analysis::detail::meterInput (rawR, knownClean);
        const double M = (L + R) * 0.5;
        const double S = (L - R) * 0.5;

        lLocal  = oneMinusA * lLocal  + a * L * L;
        rLocal  = oneMinusA * rLocal  + a * R * R;
        lrLocal = oneMinusA * lrLocal + a * L * R;
        mmLocal = oneMinusA * mmLocal + a * M * M;
        ssLocal = oneMinusA * ssLocal + a * S * S;
    }
#endif

    if (! std::isfinite (lLocal) || ! std::isfinite (rLocal) || ! std::isfinite (lrLocal)
        || ! std::isfinite (mmLocal) || ! std::isfinite (ssLocal))
    {
        lLocal = rLocal = lrLocal = mmLocal = ssLocal = 0.0;
    }
    else
    {
        if (lLocal  < 1.0e-100) lLocal  = 0.0;
        if (rLocal  < 1.0e-100) rLocal  = 0.0;
        if (mmLocal < 1.0e-100) mmLocal = 0.0;
        if (ssLocal < 1.0e-100) ssLocal = 0.0;
        if (lrLocal > -1.0e-100 && lrLocal < 1.0e-100) lrLocal = 0.0;
    }

    sLL = lLocal; sRR = rLocal; sLR = lrLocal;
    sMM = mmLocal; sSS = ssLocal;

    // 计算快照（juce::jlimit 对 NaN 会原样穿透，故先做 std::isfinite 守卫）
    Snapshot ns;
    const double prodLR = sLL * sRR;
    const double denom  = (std::isfinite (prodLR) && prodLR > 1.0e-20) ? std::sqrt (prodLR) : 0.0;
    const double rawCorr = (denom > 0.0) ? (sLR / denom) : 0.0;
    ns.correlation = std::isfinite (rawCorr) ? (float) juce::jlimit (-1.0, 1.0, rawCorr) : 0.0f;

    const double totalMS = sMM + sSS;
    const double rawWidth = (std::isfinite (totalMS) && totalMS > 1.0e-20) ? (sSS / totalMS) : 0.0;
    ns.width = std::isfinite (rawWidth) ? (float) juce::jlimit (0.0, 1.0, rawWidth) : 0.0f;

    const double totalLR = sLL + sRR;
    const double rawBal = (std::isfinite (totalLR) && totalLR > 1.0e-20) ? ((sRR - sLL) / totalLR) : 0.0;
    ns.balance = std::isfinite (rawBal) ? (float) juce::jlimit (-1.0, 1.0, rawBal) : 0.0f;

    const juce::SpinLock::ScopedLockType sl(snapLock);
    snap = ns;
}

PhaseCorrelator::Snapshot PhaseCorrelator::getSnapshot() const
{
    const juce::SpinLock::ScopedLockType sl(snapLock);
    return snap;
}
