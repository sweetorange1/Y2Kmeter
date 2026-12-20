#include "source/analysis/music/RealFft.h"

#include <algorithm>
#include <cmath>

namespace y2k::music
{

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

    bitReverse.resize ((size_t) n);

    for (int i = 0; i < n; ++i)
    {
        int x = i;
        int r = 0;

        for (int b = 0; b < order; ++b)
        {
            r = (r << 1) | (x & 1);
            x >>= 1;
        }

        bitReverse[(size_t) i] = r;
    }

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

    re.assign ((size_t) n, 0.0f);
    im.assign ((size_t) n, 0.0f);

    const int halfN   = n >> 1;
    const int halfOrd = order - 1;
    halfBitReverse.resize ((size_t) halfN);
    for (int i = 0; i < halfN; ++i)
    {
        int x = i;
        int r = 0;
        for (int b = 0; b < halfOrd; ++b)
        {
            r = (r << 1) | (x & 1);
            x >>= 1;
        }
        halfBitReverse[(size_t) i] = r;
    }

    halfCosTable.resize ((size_t) (halfN / 2));
    halfSinTable.resize ((size_t) (halfN / 2));
    for (int k = 0; k < halfN / 2; ++k)
    {
        const double angle = -2.0 * kPi * (double) k / (double) halfN;
        halfCosTable[(size_t) k] = (float) std::cos (angle);
        halfSinTable[(size_t) k] = (float) std::sin (angle);
    }
}

void RealFft::transformComplex (int lenN, float* rPtr, float* iPtr,
                                const int* bitRev,
                                const float* cosT, const float* sinT) const noexcept
{
    for (int i = 0; i < lenN; ++i)
    {
        const int j = bitRev[i];
        if (j > i)
        {
            std::swap (rPtr[i], rPtr[j]);
            std::swap (iPtr[i], iPtr[j]);
        }
    }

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

    for (int len = 8; len <= lenN; len <<= 1)
    {
        const int half = len >> 1;
        const int step = lenN / len;

        for (int base = 0; base < lenN; base += len)
        {
            float* rA = rPtr + base;
            float* iA = iPtr + base;
            float* rB = rA + half;
            float* iB = iA + half;

            // j = 0: wr = 1, wi = 0
            {
                const float ar = rA[0], ai = iA[0];
                const float br = rB[0], bi = iB[0];
                rA[0] = ar + br; iA[0] = ai + bi;
                rB[0] = ar - br; iB[0] = ai - bi;
            }

            int k = step;
            for (int j = 1; j < half; ++j, k += step)
            {
                const float wr = cosT[k];
                const float wi = sinT[k];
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

    for (int k = 0; k < halfN; ++k)
    {
        rPtr[k] = input[k * 2];
        iPtr[k] = input[k * 2 + 1];
    }

    transformComplex (halfN, rPtr, iPtr, halfBitReverse.data(),
                      halfCosTable.data(), halfSinTable.data());

    const float scale = 2.0f / (float) n;

    // DC (k = 0) & Nyquist (k = halfN)
    outMagnitude[0]     = scale * std::abs (rPtr[0] + iPtr[0]);
    outMagnitude[halfN] = scale * std::abs (rPtr[0] - iPtr[0]);

    const float* cosT = cosTable.data();
    const float* sinT = sinTable.data();
    const int quarterN = halfN >> 1;

    for (int k = 1; k < quarterN; ++k)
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

    for (int k = 0; k < halfN; ++k)
    {
        rPtr[k] = input[k * 2];
        iPtr[k] = input[k * 2 + 1];
    }

    transformComplex (halfN, rPtr, iPtr, halfBitReverse.data(),
                      halfCosTable.data(), halfSinTable.data());

    // DC (k = 0) & Nyquist (k = halfN)
    outRe[0]     = rPtr[0] + iPtr[0];
    outIm[0]     = 0.0f;
    outRe[halfN] = rPtr[0] - iPtr[0];
    outIm[halfN] = 0.0f;

    const float* cosT = cosTable.data();
    const float* sinT = sinTable.data();
    const int quarterN = halfN >> 1;

    for (int k = 1; k < quarterN; ++k)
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
    for (int j = 0; j < n; ++j)
    {
        rPtr[j] = a[j];
        iPtr[j] = b[j];
    }

    transformComplex (n, rPtr, iPtr, bitReverse.data(), cosTable.data(), sinTable.data());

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

    for (int k = 1; k < halfN; ++k)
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

    transformComplex (n, pRe, pIm, bitReverse.data(), cosTable.data(), sinTable.data());

    const float invN = 1.0f / (float) n;
    for (int tau = 0; tau < count; ++tau)
        outCorr[tau] = pRe[tau] * invN;
}

} // namespace y2k::music
