#include "source/analysis/music/RealFft.h"

#include <algorithm>
#include <cmath>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define Y2K_REALFFT_SSE2 1
#elif defined(_M_ARM64) || defined(__aarch64__)
    #include <arm_neon.h>
    #define Y2K_REALFFT_NEON 1
#endif

namespace y2k::music
{

namespace
{
    template <typename PairVec>
    void buildBitReversePairs (int len, int ord, PairVec& outPairs)
    {
        outPairs.clear();
        outPairs.reserve ((size_t) (len / 2));
        for (int i = 0; i < len; ++i)
        {
            int x = i;
            int r = 0;
            for (int b = 0; b < ord; ++b)
            {
                r = (r << 1) | (x & 1);
                x >>= 1;
            }
            if (r > i)
                outPairs.push_back ({ i, r });
        }
    }

    void buildContiguousStageTwiddles (int lenN,
                                       const float* baseCos,
                                       const float* baseSin,
                                       std::vector<float>& outStageCos,
                                       std::vector<float>& outStageSin)
    {
        const int total = std::max (0, lenN - 4);
        outStageCos.resize ((size_t) total);
        outStageSin.resize ((size_t) total);
        size_t offset = 0;
        for (int len = 8; len <= lenN; len <<= 1)
        {
            const int half = len >> 1;
            const int step = lenN / len;
            outStageCos[offset] = 1.0f;
            outStageSin[offset] = 0.0f;
            int k = step;
            for (int j = 1; j < half; ++j, k += step)
            {
                outStageCos[offset + (size_t) j] = baseCos[k];
                outStageSin[offset + (size_t) j] = baseSin[k];
            }
            offset += (size_t) half;
        }
    }
} // namespace

void RealFft::prepare (int fftSize)
{
    int s = 8;
    int ord = 3;

    while (s < fftSize && s < (1 << 18))
    {
        s <<= 1;
        ++ord;
    }

    if (s == n && n > 0)
        return;

    n     = s;
    order = ord;

    buildBitReversePairs (n, order, bitRevPairs);

    cosTable.resize ((size_t) (n / 2));
    sinTable.resize ((size_t) (n / 2));

    constexpr double kPi = 3.14159265358979323846;

    for (int k = 0; k < n / 2; ++k)
    {
        // e^{-j2πk/N}
        const double angle = -2.0 * kPi * (double) k / (double) n;
        cosTable[(size_t) k] = (float) std::cos (angle);
        sinTable[(size_t) k] = (float) std::sin (angle);
    }

    buildContiguousStageTwiddles (n, cosTable.data(), sinTable.data(), stageCos, stageSin);

    re.assign ((size_t) n, 0.0f);
    im.assign ((size_t) n, 0.0f);

    const int halfN   = n >> 1;
    const int halfOrd = order - 1;
    buildBitReversePairs (halfN, halfOrd, halfBitRevPairs);

    std::vector<float> tmpHalfCos ((size_t) (halfN / 2));
    std::vector<float> tmpHalfSin ((size_t) (halfN / 2));
    for (int k = 0; k < halfN / 2; ++k)
    {
        const double angle = -2.0 * kPi * (double) k / (double) halfN;
        tmpHalfCos[(size_t) k] = (float) std::cos (angle);
        tmpHalfSin[(size_t) k] = (float) std::sin (angle);
    }
    buildContiguousStageTwiddles (halfN, tmpHalfCos.data(), tmpHalfSin.data(), halfStageCos, halfStageSin);
}

void RealFft::transformComplex (int lenN, float* rPtr, float* iPtr,
                                const SwapPair* pairs, int numPairs,
                                const float* stgCos, const float* stgSin) noexcept
{
    for (int p = 0; p < numPairs; ++p)
    {
        const int i = pairs[p].i;
        const int j = pairs[p].j;
        std::swap (rPtr[i], rPtr[j]);
        std::swap (iPtr[i], iPtr[j]);
    }

#if defined(Y2K_REALFFT_SSE2)
    // Stage len=2: 8 complex elements (4 butterflies) per SSE2 iteration
    int base2 = 0;
    for (; base2 + 8 <= lenN; base2 += 8)
    {
        const __m128 r0 = _mm_loadu_ps (rPtr + base2);
        const __m128 r1 = _mm_loadu_ps (rPtr + base2 + 4);
        const __m128 ar = _mm_shuffle_ps (r0, r1, _MM_SHUFFLE (2, 0, 2, 0));
        const __m128 br = _mm_shuffle_ps (r0, r1, _MM_SHUFFLE (3, 1, 3, 1));
        const __m128 sr = _mm_add_ps (ar, br);
        const __m128 dr = _mm_sub_ps (ar, br);
        _mm_storeu_ps (rPtr + base2,     _mm_unpacklo_ps (sr, dr));
        _mm_storeu_ps (rPtr + base2 + 4, _mm_unpackhi_ps (sr, dr));

        const __m128 i0 = _mm_loadu_ps (iPtr + base2);
        const __m128 i1 = _mm_loadu_ps (iPtr + base2 + 4);
        const __m128 ai = _mm_shuffle_ps (i0, i1, _MM_SHUFFLE (2, 0, 2, 0));
        const __m128 bi = _mm_shuffle_ps (i0, i1, _MM_SHUFFLE (3, 1, 3, 1));
        const __m128 si = _mm_add_ps (ai, bi);
        const __m128 di = _mm_sub_ps (ai, bi);
        _mm_storeu_ps (iPtr + base2,     _mm_unpacklo_ps (si, di));
        _mm_storeu_ps (iPtr + base2 + 4, _mm_unpackhi_ps (si, di));
    }
    for (; base2 < lenN; base2 += 2)
    {
        const float ar = rPtr[base2],     ai = iPtr[base2];
        const float br = rPtr[base2 + 1], bi = iPtr[base2 + 1];
        rPtr[base2]     = ar + br; iPtr[base2]     = ai + bi;
        rPtr[base2 + 1] = ar - br; iPtr[base2 + 1] = ai - bi;
    }
#else
    // Stage len=2: twiddle is always (1, 0) — skip table lookup & multiplications
    for (int base = 0; base < lenN; base += 2)
    {
        const float ar = rPtr[base],     ai = iPtr[base];
        const float br = rPtr[base + 1], bi = iPtr[base + 1];
        rPtr[base]     = ar + br;
        iPtr[base]     = ai + bi;
        rPtr[base + 1] = ar - br;
        iPtr[base + 1] = ai - bi;
    }
#endif

    // Stage len=4: twiddles are (1, 0) and (0, -1)
    for (int base = 0; base < lenN; base += 4)
    {
        const float a0r = rPtr[base],     a0i = iPtr[base];
        const float b0r = rPtr[base + 2], b0i = iPtr[base + 2];
        rPtr[base]     = a0r + b0r;
        iPtr[base]     = a0i + b0i;
        rPtr[base + 2] = a0r - b0r;
        iPtr[base + 2] = a0i - b0i;

        const float a1r = rPtr[base + 1], a1i = iPtr[base + 1];
        const float b1r = rPtr[base + 3], b1i = iPtr[base + 3];
        // b1 * (0 - j) = (b1i, -b1r)
        rPtr[base + 1] = a1r + b1i;
        iPtr[base + 1] = a1i - b1r;
        rPtr[base + 3] = a1r - b1i;
        iPtr[base + 3] = a1i + b1r;
    }

    size_t stageOffset = 0;
    for (int len = 8; len <= lenN; len <<= 1)
    {
        const int half = len >> 1;
        const float* wCos = stgCos + stageOffset;
        const float* wSin = stgSin + stageOffset;
        stageOffset += (size_t) half;

        for (int base = 0; base < lenN; base += len)
        {
            float* rA = rPtr + base;
            float* iA = iPtr + base;
            float* rB = rA + half;
            float* iB = iA + half;

#if defined(Y2K_REALFFT_SSE2)
            // half is always >= 4 and a power of 2 -> 0 scalar tail
            for (int j = 0; j < half; j += 4)
            {
                const __m128 wr = _mm_loadu_ps (wCos + j);
                const __m128 wi = _mm_loadu_ps (wSin + j);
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
#elif defined(Y2K_REALFFT_NEON)
            for (int j = 0; j < half; j += 4)
            {
                const float32x4_t wr = vld1q_f32 (wCos + j);
                const float32x4_t wi = vld1q_f32 (wSin + j);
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
#else
            {
                const float ar = rA[0], ai = iA[0];
                const float br = rB[0], bi = iB[0];
                rA[0] = ar + br; iA[0] = ai + bi;
                rB[0] = ar - br; iB[0] = ai - bi;
            }
            for (int j = 1; j < half; ++j)
            {
                const float wr = wCos[j];
                const float wi = wSin[j];
                const float br = rB[j];
                const float bi = iB[j];
                const float tr = br * wr - bi * wi;
                const float ti = br * wi + bi * wr;
                const float ar = rA[j];
                const float ai = iA[j];
                rB[j] = ar - tr;
                iB[j] = ai - ti;
                rA[j] = ar + tr;
                iA[j] = ai + ti;
            }
#endif
        }
    }
}

void RealFft::magnitude (const float* input, float* outMagnitude)
{
    if (! isPrepared() || input == nullptr || outMagnitude == nullptr)
        return;

    // Split even/odd real-to-complex pack: N real samples -> N/2 complex FFT (2x faster!)
    const int halfN = n >> 1;
    float* rPtr = re.data();
    float* iPtr = im.data();

    int kPack = 0;
#if defined(Y2K_REALFFT_SSE2)
    for (; kPack + 4 <= halfN; kPack += 4)
    {
        const __m128 v0 = _mm_loadu_ps (input + kPack * 2);
        const __m128 v1 = _mm_loadu_ps (input + kPack * 2 + 4);
        _mm_storeu_ps (rPtr + kPack, _mm_shuffle_ps (v0, v1, _MM_SHUFFLE (2, 0, 2, 0)));
        _mm_storeu_ps (iPtr + kPack, _mm_shuffle_ps (v0, v1, _MM_SHUFFLE (3, 1, 3, 1)));
    }
#elif defined(Y2K_REALFFT_NEON)
    for (; kPack + 4 <= halfN; kPack += 4)
    {
        const float32x4x2_t pair = vld2q_f32 (input + kPack * 2);
        vst1q_f32 (rPtr + kPack, pair.val[0]);
        vst1q_f32 (iPtr + kPack, pair.val[1]);
    }
#endif
    for (; kPack < halfN; ++kPack)
    {
        rPtr[kPack] = input[kPack * 2];
        iPtr[kPack] = input[kPack * 2 + 1];
    }

    transformComplex (halfN, rPtr, iPtr,
                      halfBitRevPairs.data(), (int) halfBitRevPairs.size(),
                      halfStageCos.data(), halfStageSin.data());

    const float scale = 2.0f / (float) n;

    // DC (k = 0) & Nyquist (k = halfN)
    outMagnitude[0]     = scale * std::abs (rPtr[0] + iPtr[0]);
    outMagnitude[halfN] = scale * std::abs (rPtr[0] - iPtr[0]);

    const float* cosT = cosTable.data();
    const float* sinT = sinTable.data();
    const int quarterN = halfN >> 1;

    int k = 1;
#if defined(Y2K_REALFFT_SSE2)
    const __m128 halfVec  = _mm_set1_ps (0.5f);
    const __m128 nHalfVec = _mm_set1_ps (-0.5f);
    const __m128 scaleVec = _mm_set1_ps (scale);
    const __m128 zeroVec  = _mm_setzero_ps();
    for (; k + 4 <= quarterN; k += 4)
    {
        const int mkStart = halfN - k - 3;
        const __m128 zr = _mm_loadu_ps (rPtr + k);
        const __m128 zi = _mm_loadu_ps (iPtr + k);

        const __m128 zcrRaw = _mm_loadu_ps (rPtr + mkStart);
        const __m128 zciRaw = _mm_loadu_ps (iPtr + mkStart);
        const __m128 zcr = _mm_shuffle_ps (zcrRaw, zcrRaw, _MM_SHUFFLE (0, 1, 2, 3));
        const __m128 zci = _mm_sub_ps (zeroVec, _mm_shuffle_ps (zciRaw, zciRaw, _MM_SHUFFLE (0, 1, 2, 3)));

        const __m128 er  = _mm_mul_ps (halfVec,  _mm_add_ps (zr, zcr));
        const __m128 ei  = _mm_mul_ps (halfVec,  _mm_add_ps (zi, zci));
        const __m128 or_ = _mm_mul_ps (halfVec,  _mm_sub_ps (zi, zci));
        const __m128 oi  = _mm_mul_ps (nHalfVec, _mm_sub_ps (zr, zcr));

        const __m128 wr = _mm_loadu_ps (cosT + k);
        const __m128 wi = _mm_loadu_ps (sinT + k);
        const __m128 tr = _mm_sub_ps (_mm_mul_ps (wr, or_), _mm_mul_ps (wi, oi));
        const __m128 ti = _mm_add_ps (_mm_mul_ps (wr, oi),  _mm_mul_ps (wi, or_));

        const __m128 xkr  = _mm_add_ps (er, tr);
        const __m128 xki  = _mm_add_ps (ei, ti);
        const __m128 xmkr = _mm_sub_ps (er, tr);
        const __m128 xmki = _mm_sub_ps (ti, ei);

        const __m128 magK  = _mm_mul_ps (scaleVec, _mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (xkr, xkr), _mm_mul_ps (xki, xki))));
        const __m128 magMk = _mm_mul_ps (scaleVec, _mm_sqrt_ps (_mm_add_ps (_mm_mul_ps (xmkr, xmkr), _mm_mul_ps (xmki, xmki))));

        _mm_storeu_ps (outMagnitude + k, magK);
        _mm_storeu_ps (outMagnitude + mkStart, _mm_shuffle_ps (magMk, magMk, _MM_SHUFFLE (0, 1, 2, 3)));
    }
#elif defined(Y2K_REALFFT_NEON)
    const float32x4_t halfVec  = vdupq_n_f32 (0.5f);
    const float32x4_t nHalfVec = vdupq_n_f32 (-0.5f);
    const float32x4_t scaleVec = vdupq_n_f32 (scale);
    for (; k + 4 <= quarterN; k += 4)
    {
        const int mkStart = halfN - k - 3;
        const float32x4_t zr = vld1q_f32 (rPtr + k);
        const float32x4_t zi = vld1q_f32 (iPtr + k);

        const float32x4_t zcr64 = vrev64q_f32 (vld1q_f32 (rPtr + mkStart));
        const float32x4_t zci64 = vrev64q_f32 (vld1q_f32 (iPtr + mkStart));
        const float32x4_t zcr = vcombine_f32 (vget_high_f32 (zcr64), vget_low_f32 (zcr64));
        const float32x4_t zci = vnegq_f32 (vcombine_f32 (vget_high_f32 (zci64), vget_low_f32 (zci64)));

        const float32x4_t er  = vmulq_f32 (halfVec,  vaddq_f32 (zr, zcr));
        const float32x4_t ei  = vmulq_f32 (halfVec,  vaddq_f32 (zi, zci));
        const float32x4_t or_ = vmulq_f32 (halfVec,  vsubq_f32 (zi, zci));
        const float32x4_t oi  = vmulq_f32 (nHalfVec, vsubq_f32 (zr, zcr));

        const float32x4_t wr = vld1q_f32 (cosT + k);
        const float32x4_t wi = vld1q_f32 (sinT + k);
        const float32x4_t tr = vsubq_f32 (vmulq_f32 (wr, or_), vmulq_f32 (wi, oi));
        const float32x4_t ti = vaddq_f32 (vmulq_f32 (wr, oi),  vmulq_f32 (wi, or_));

        const float32x4_t xkr  = vaddq_f32 (er, tr);
        const float32x4_t xki  = vaddq_f32 (ei, ti);
        const float32x4_t xmkr = vsubq_f32 (er, tr);
        const float32x4_t xmki = vsubq_f32 (ti, ei);

        const float32x4_t magK  = vmulq_f32 (scaleVec, vsqrtq_f32 (vaddq_f32 (vmulq_f32 (xkr, xkr), vmulq_f32 (xki, xki))));
        const float32x4_t magMk = vmulq_f32 (scaleVec, vsqrtq_f32 (vaddq_f32 (vmulq_f32 (xmkr, xmkr), vmulq_f32 (xmki, xmki))));
        const float32x4_t magMk64 = vrev64q_f32 (magMk);

        vst1q_f32 (outMagnitude + k, magK);
        vst1q_f32 (outMagnitude + mkStart, vcombine_f32 (vget_high_f32 (magMk64), vget_low_f32 (magMk64)));
    }
#endif
    for (; k < quarterN; ++k)
    {
        const int mk = halfN - k;
        const float zr  = rPtr[k];
        const float zi  = iPtr[k];
        const float zcr = rPtr[mk];
        const float zci = -iPtr[mk];

        const float er = 0.5f * (zr + zcr);
        const float ei = 0.5f * (zi + zci);
        const float or_ = 0.5f * (zi - zci);
        const float oi  = -0.5f * (zr - zcr);

        const float wr = cosT[k];
        const float wi = sinT[k];
        const float tr = wr * or_ - wi * oi;
        const float ti = wr * oi  + wi * or_;

        const float xkr  = er + tr;
        const float xki  = ei + ti;
        const float xmkr = er - tr;
        const float xmki = ti - ei;

        outMagnitude[k]  = scale * std::sqrt (xkr * xkr + xki * xki);
        outMagnitude[mk] = scale * std::sqrt (xmkr * xmkr + xmki * xmki);
    }

    // Midpoint k = halfN / 2 (W_N^{N/4} = -j)
    {
        const float zr = rPtr[quarterN];
        const float zi = iPtr[quarterN];
        outMagnitude[quarterN] = scale * std::sqrt (zr * zr + zi * zi);
    }
}

void RealFft::forwardRealComplex (const float* input, float* outRe, float* outIm)
{
    if (! isPrepared() || input == nullptr || outRe == nullptr || outIm == nullptr)
        return;

    const int halfN = n >> 1;
    float* rPtr = re.data();
    float* iPtr = im.data();

    int kPack = 0;
#if defined(Y2K_REALFFT_SSE2)
    for (; kPack + 4 <= halfN; kPack += 4)
    {
        const __m128 v0 = _mm_loadu_ps (input + kPack * 2);
        const __m128 v1 = _mm_loadu_ps (input + kPack * 2 + 4);
        _mm_storeu_ps (rPtr + kPack, _mm_shuffle_ps (v0, v1, _MM_SHUFFLE (2, 0, 2, 0)));
        _mm_storeu_ps (iPtr + kPack, _mm_shuffle_ps (v0, v1, _MM_SHUFFLE (3, 1, 3, 1)));
    }
#elif defined(Y2K_REALFFT_NEON)
    for (; kPack + 4 <= halfN; kPack += 4)
    {
        const float32x4x2_t pair = vld2q_f32 (input + kPack * 2);
        vst1q_f32 (rPtr + kPack, pair.val[0]);
        vst1q_f32 (iPtr + kPack, pair.val[1]);
    }
#endif
    for (; kPack < halfN; ++kPack)
    {
        rPtr[kPack] = input[kPack * 2];
        iPtr[kPack] = input[kPack * 2 + 1];
    }

    transformComplex (halfN, rPtr, iPtr,
                      halfBitRevPairs.data(), (int) halfBitRevPairs.size(),
                      halfStageCos.data(), halfStageSin.data());

    // DC (k = 0) & Nyquist (k = halfN)
    outRe[0]     = rPtr[0] + iPtr[0];
    outIm[0]     = 0.0f;
    outRe[halfN] = rPtr[0] - iPtr[0];
    outIm[halfN] = 0.0f;

    const float* cosT = cosTable.data();
    const float* sinT = sinTable.data();
    const int quarterN = halfN >> 1;

    int k = 1;
#if defined(Y2K_REALFFT_SSE2)
    const __m128 halfVec  = _mm_set1_ps (0.5f);
    const __m128 nHalfVec = _mm_set1_ps (-0.5f);
    const __m128 zeroVec  = _mm_setzero_ps();
    for (; k + 4 <= quarterN; k += 4)
    {
        const int mkStart = halfN - k - 3;
        const __m128 zr = _mm_loadu_ps (rPtr + k);
        const __m128 zi = _mm_loadu_ps (iPtr + k);

        const __m128 zcrRaw = _mm_loadu_ps (rPtr + mkStart);
        const __m128 zciRaw = _mm_loadu_ps (iPtr + mkStart);
        const __m128 zcr = _mm_shuffle_ps (zcrRaw, zcrRaw, _MM_SHUFFLE (0, 1, 2, 3));
        const __m128 zci = _mm_sub_ps (zeroVec, _mm_shuffle_ps (zciRaw, zciRaw, _MM_SHUFFLE (0, 1, 2, 3)));

        const __m128 er  = _mm_mul_ps (halfVec,  _mm_add_ps (zr, zcr));
        const __m128 ei  = _mm_mul_ps (halfVec,  _mm_add_ps (zi, zci));
        const __m128 or_ = _mm_mul_ps (halfVec,  _mm_sub_ps (zi, zci));
        const __m128 oi  = _mm_mul_ps (nHalfVec, _mm_sub_ps (zr, zcr));

        const __m128 wr = _mm_loadu_ps (cosT + k);
        const __m128 wi = _mm_loadu_ps (sinT + k);
        const __m128 tr = _mm_sub_ps (_mm_mul_ps (wr, or_), _mm_mul_ps (wi, oi));
        const __m128 ti = _mm_add_ps (_mm_mul_ps (wr, oi),  _mm_mul_ps (wi, or_));

        const __m128 xkr  = _mm_add_ps (er, tr);
        const __m128 xki  = _mm_add_ps (ei, ti);
        const __m128 xmkr = _mm_sub_ps (er, tr);
        const __m128 xmki = _mm_sub_ps (ti, ei);

        _mm_storeu_ps (outRe + k, xkr);
        _mm_storeu_ps (outIm + k, xki);
        _mm_storeu_ps (outRe + mkStart, _mm_shuffle_ps (xmkr, xmkr, _MM_SHUFFLE (0, 1, 2, 3)));
        _mm_storeu_ps (outIm + mkStart, _mm_shuffle_ps (xmki, xmki, _MM_SHUFFLE (0, 1, 2, 3)));
    }
#elif defined(Y2K_REALFFT_NEON)
    const float32x4_t halfVec  = vdupq_n_f32 (0.5f);
    const float32x4_t nHalfVec = vdupq_n_f32 (-0.5f);
    for (; k + 4 <= quarterN; k += 4)
    {
        const int mkStart = halfN - k - 3;
        const float32x4_t zr = vld1q_f32 (rPtr + k);
        const float32x4_t zi = vld1q_f32 (iPtr + k);

        const float32x4_t zcr64 = vrev64q_f32 (vld1q_f32 (rPtr + mkStart));
        const float32x4_t zci64 = vrev64q_f32 (vld1q_f32 (iPtr + mkStart));
        const float32x4_t zcr = vcombine_f32 (vget_high_f32 (zcr64), vget_low_f32 (zcr64));
        const float32x4_t zci = vnegq_f32 (vcombine_f32 (vget_high_f32 (zci64), vget_low_f32 (zci64)));

        const float32x4_t er  = vmulq_f32 (halfVec,  vaddq_f32 (zr, zcr));
        const float32x4_t ei  = vmulq_f32 (halfVec,  vaddq_f32 (zi, zci));
        const float32x4_t or_ = vmulq_f32 (halfVec,  vsubq_f32 (zi, zci));
        const float32x4_t oi  = vmulq_f32 (nHalfVec, vsubq_f32 (zr, zcr));

        const float32x4_t wr = vld1q_f32 (cosT + k);
        const float32x4_t wi = vld1q_f32 (sinT + k);
        const float32x4_t tr = vsubq_f32 (vmulq_f32 (wr, or_), vmulq_f32 (wi, oi));
        const float32x4_t ti = vaddq_f32 (vmulq_f32 (wr, oi),  vmulq_f32 (wi, or_));

        const float32x4_t xkr  = vaddq_f32 (er, tr);
        const float32x4_t xki  = vaddq_f32 (ei, ti);
        const float32x4_t xmkr = vsubq_f32 (er, tr);
        const float32x4_t xmki = vsubq_f32 (ti, ei);
        const float32x4_t xmkr64 = vrev64q_f32 (xmkr);
        const float32x4_t xmki64 = vrev64q_f32 (xmki);

        vst1q_f32 (outRe + k, xkr);
        vst1q_f32 (outIm + k, xki);
        vst1q_f32 (outRe + mkStart, vcombine_f32 (vget_high_f32 (xmkr64), vget_low_f32 (xmkr64)));
        vst1q_f32 (outIm + mkStart, vcombine_f32 (vget_high_f32 (xmki64), vget_low_f32 (xmki64)));
    }
#endif
    for (; k < quarterN; ++k)
    {
        const int mk = halfN - k;
        const float zr  = rPtr[k];
        const float zi  = iPtr[k];
        const float zcr = rPtr[mk];
        const float zci = -iPtr[mk];

        const float er  =  0.5f * (zr + zcr);
        const float ei  =  0.5f * (zi + zci);
        const float or_ =  0.5f * (zi - zci);
        const float oi  = -0.5f * (zr - zcr);

        const float wr = cosT[k];
        const float wi = sinT[k];
        const float tr = wr * or_ - wi * oi;
        const float ti = wr * oi  + wi * or_;

        outRe[k]  = er + tr;
        outIm[k]  = ei + ti;
        outRe[mk] = er - tr;
        outIm[mk] = ti - ei;
    }

    // Midpoint k = halfN / 2: W_N^{N/4} = -j => X[N/4] = E[N/4] - j * O[N/4]
    outRe[quarterN] =  rPtr[quarterN];
    outIm[quarterN] = -iPtr[quarterN];
}

void RealFft::crossCorrelate (const float* a, const float* b, float* outCorr, int outCount)
{
    if (! isPrepared() || a == nullptr || b == nullptr || outCorr == nullptr || outCount <= 0)
        return;

    const int count = std::min (outCount, n);
    float* rPtr = re.data();
    float* iPtr = im.data();

    // Two-real-FFTs-in-one-complex-FFT: pack z[j] = a[j] + i * b[j]
    std::copy (a, a + n, rPtr);
    std::copy (b, b + n, iPtr);

    transformComplex (n, rPtr, iPtr,
                      bitRevPairs.data(), (int) bitRevPairs.size(),
                      stageCos.data(), stageSin.data());

    if ((int) corrRe.size() < n)
    {
        corrRe.resize ((size_t) n);
        corrIm.resize ((size_t) n);
    }
    float* pRe = corrRe.data();
    float* pIm = corrIm.data();

    // Unpack A[k] and B[k] from Z[k], compute conj(A[k]) * B[k] and conjugate for IFFT via forward FFT:
    // IFFT(P)[tau] = (1/N) * Re(FFT(conj(P))[tau]), where conj(P[k]) = A[k] * conj(B[k])!
    pRe[0] = rPtr[0] * iPtr[0];
    pIm[0] = 0.0f;

    const int halfN = n >> 1;
    pRe[halfN] = rPtr[halfN] * iPtr[halfN];
    pIm[halfN] = 0.0f;

    int k = 1;
#if defined(Y2K_REALFFT_SSE2)
    const __m128 halfVec  = _mm_set1_ps (0.5f);
    const __m128 nHalfVec = _mm_set1_ps (-0.5f);
    const __m128 zeroVec  = _mm_setzero_ps();
    for (; k + 4 <= halfN; k += 4)
    {
        const int nkStart = n - k - 3;
        const __m128 zr = _mm_loadu_ps (rPtr + k);
        const __m128 zi = _mm_loadu_ps (iPtr + k);
        const __m128 zcrRaw = _mm_loadu_ps (rPtr + nkStart);
        const __m128 zciRaw = _mm_loadu_ps (iPtr + nkStart);
        const __m128 zcr = _mm_shuffle_ps (zcrRaw, zcrRaw, _MM_SHUFFLE (0, 1, 2, 3));
        const __m128 zci = _mm_sub_ps (zeroVec, _mm_shuffle_ps (zciRaw, zciRaw, _MM_SHUFFLE (0, 1, 2, 3)));

        const __m128 ar = _mm_mul_ps (halfVec,  _mm_add_ps (zr, zcr));
        const __m128 ai = _mm_mul_ps (halfVec,  _mm_add_ps (zi, zci));
        const __m128 br = _mm_mul_ps (halfVec,  _mm_sub_ps (zi, zci));
        const __m128 bi = _mm_mul_ps (nHalfVec, _mm_sub_ps (zr, zcr));

        const __m128 cr = _mm_add_ps (_mm_mul_ps (ar, br), _mm_mul_ps (ai, bi));
        const __m128 ci = _mm_sub_ps (_mm_mul_ps (ai, br), _mm_mul_ps (ar, bi));
        const __m128 negCi = _mm_sub_ps (zeroVec, ci);

        _mm_storeu_ps (pRe + k, cr);
        _mm_storeu_ps (pIm + k, ci);
        _mm_storeu_ps (pRe + nkStart, _mm_shuffle_ps (cr, cr, _MM_SHUFFLE (0, 1, 2, 3)));
        _mm_storeu_ps (pIm + nkStart, _mm_shuffle_ps (negCi, negCi, _MM_SHUFFLE (0, 1, 2, 3)));
    }
#elif defined(Y2K_REALFFT_NEON)
    const float32x4_t halfVec  = vdupq_n_f32 (0.5f);
    const float32x4_t nHalfVec = vdupq_n_f32 (-0.5f);
    for (; k + 4 <= halfN; k += 4)
    {
        const int nkStart = n - k - 3;
        const float32x4_t zr = vld1q_f32 (rPtr + k);
        const float32x4_t zi = vld1q_f32 (iPtr + k);
        const float32x4_t zcr64 = vrev64q_f32 (vld1q_f32 (rPtr + nkStart));
        const float32x4_t zci64 = vrev64q_f32 (vld1q_f32 (iPtr + nkStart));
        const float32x4_t zcr = vcombine_f32 (vget_high_f32 (zcr64), vget_low_f32 (zcr64));
        const float32x4_t zci = vnegq_f32 (vcombine_f32 (vget_high_f32 (zci64), vget_low_f32 (zci64)));

        const float32x4_t ar = vmulq_f32 (halfVec,  vaddq_f32 (zr, zcr));
        const float32x4_t ai = vmulq_f32 (halfVec,  vaddq_f32 (zi, zci));
        const float32x4_t br = vmulq_f32 (halfVec,  vsubq_f32 (zi, zci));
        const float32x4_t bi = vmulq_f32 (nHalfVec, vsubq_f32 (zr, zcr));

        const float32x4_t cr = vaddq_f32 (vmulq_f32 (ar, br), vmulq_f32 (ai, bi));
        const float32x4_t ci = vsubq_f32 (vmulq_f32 (ai, br), vmulq_f32 (ar, bi));
        const float32x4_t cr64 = vrev64q_f32 (cr);
        const float32x4_t nci64 = vrev64q_f32 (vnegq_f32 (ci));

        vst1q_f32 (pRe + k, cr);
        vst1q_f32 (pIm + k, ci);
        vst1q_f32 (pRe + nkStart, vcombine_f32 (vget_high_f32 (cr64), vget_low_f32 (cr64)));
        vst1q_f32 (pIm + nkStart, vcombine_f32 (vget_high_f32 (nci64), vget_low_f32 (nci64)));
    }
#endif
    for (; k < halfN; ++k)
    {
        const int nk = n - k;
        const float zr  = rPtr[k];
        const float zi  = iPtr[k];
        const float zcr = rPtr[nk];
        const float zci = -iPtr[nk];

        const float ar = 0.5f * (zr + zcr);
        const float ai = 0.5f * (zi + zci);
        const float br = 0.5f * (zi - zci);
        const float bi = -0.5f * (zr - zcr);

        // conj(P[k]) = A[k] * conj(B[k]) = (ar*br + ai*bi) + j*(ai*br - ar*bi)
        const float cr = ar * br + ai * bi;
        const float ci = ai * br - ar * bi;

        pRe[k]  = cr;
        pIm[k]  = ci;
        pRe[nk] = cr;
        pIm[nk] = -ci;
    }

    transformComplex (n, pRe, pIm,
                      bitRevPairs.data(), (int) bitRevPairs.size(),
                      stageCos.data(), stageSin.data());

    const float invN = 1.0f / (float) n;
    for (int tau = 0; tau < count; ++tau)
        outCorr[tau] = pRe[tau] * invN;
}

} // namespace y2k::music
