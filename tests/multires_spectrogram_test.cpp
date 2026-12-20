#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "source/analysis/MultiResSpectrogramEngine.h"

namespace
{

constexpr double kPi = 3.14159265358979323846;

int gFailures = 0;

void check (bool cond, const std::string& msg)
{
    if (! cond)
    {
        std::cerr << "[FAIL] " << msg << "\n";
        ++gFailures;
    }
    else
    {
        std::cout << "[PASS] " << msg << "\n";
    }
}

float toDb (float mag) noexcept
{
    return 20.0f * std::log10 (std::max (1.0e-7f, mag));
}

int freqToRow (double freqHz, double fMin, double fMax, int numRows, y2k::fscale::Scale sc = y2k::fscale::Scale::log)
{
    const double u = y2k::fscale::toUnit (sc, freqHz, fMin, fMax);
    return std::clamp ((int) std::round (u * (double) (numRows - 1)), 0, numRows - 1);
}

float maxInWindow (const std::vector<float>& arr, int center, int radius)
{
    const int n = (int) arr.size();
    const int lo = std::max (0, center - radius);
    const int hi = std::min (n - 1, center + radius);
    float m = 0.0f;
    for (int i = lo; i <= hi; ++i)
        m = std::max (m, arr[(size_t) i]);
    return m;
}

float rssInWindow (const std::vector<float>& arr, int center, int radius)
{
    const int n = (int) arr.size();
    const int lo = std::max (0, center - radius);
    const int hi = std::min (n - 1, center + radius);
    double sumSq = 0.0;
    for (int i = lo; i <= hi; ++i)
        sumSq += (double) arr[(size_t) i] * (double) arr[(size_t) i];
    return (float) std::sqrt (sumSq);
}

// ---- Test 1: RealFft::forwardRealComplex exactness vs naive DFT (including k=0, N/4, N/2) ----
void testForwardRealComplex()
{
    constexpr int N = 256;
    std::vector<float> x (N);
    for (int n = 0; n < N; ++n)
    {
        x[(size_t) n] = 0.7f * std::sin (2.0f * (float) kPi * 13.0f * n / N + 0.4f)
                      + 0.4f * std::cos (2.0f * (float) kPi * 64.0f * n / N - 0.9f) // hits exact N/4 midpoint!
                      + 0.25f * ((n & 1) ? -1.0f : 1.0f)                           // hits Nyquist!
                      + 0.15f;                                                     // DC
    }

    y2k::music::RealFft fft;
    fft.prepare (N);
    std::vector<float> re ((size_t) fft.numBins()), im ((size_t) fft.numBins());
    fft.forwardRealComplex (x.data(), re.data(), im.data());

    double maxErr = 0.0;
    for (int k = 0; k <= N / 2; ++k)
    {
        double refRe = 0.0, refIm = 0.0;
        for (int n = 0; n < N; ++n)
        {
            const double ang = -2.0 * kPi * (double) k * (double) n / (double) N;
            refRe += (double) x[(size_t) n] * std::cos (ang);
            refIm += (double) x[(size_t) n] * std::sin (ang);
        }
        maxErr = std::max (maxErr, std::fabs ((double) re[(size_t) k] - refRe));
        maxErr = std::max (maxErr, std::fabs ((double) im[(size_t) k] - refIm));
    }
    check (maxErr < 1.0e-3, "RealFft::forwardRealComplex matches reference DFT (maxErr=" + std::to_string (maxErr) + ")");
}

// ---- Test 2: Simultaneous 0 dBFS 55 Hz Bass + Quiet -38 dBFS 3520 Hz Melody ----
void testLoudBassQuietHighMelody()
{
    constexpr double sr = 48000.0;
    constexpr int len = 16384;
    constexpr int numRows = 256;
    constexpr float fMin = 20.0f, fMax = 20000.0f;

    std::vector<float> buf (len);
    const float highGain = std::pow (10.0f, -38.0f / 20.0f);
    for (int n = 0; n < len; ++n)
    {
        const double t = (double) n / sr;
        buf[(size_t) n] = 1.0f     * (float) std::sin (2.0 * kPi * 55.0   * t)
                        + highGain * (float) std::sin (2.0 * kPi * 3520.0 * t);
    }

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> reass (numRows);

    const int bassRow = freqToRow (55.0,   fMin, fMax, numRows);
    const int highRow = freqToRow (3520.0, fMin, fMax, numRows);

    for (auto mode : { y2k::spectrogram::ResolutionMode::multiRes,
                       y2k::spectrogram::ResolutionMode::multiResHq,
                       y2k::spectrogram::ResolutionMode::followFft })
    {
        eng.analyzeColumn (buf.data(), len, 0, sr, mode, 16384, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, false, true, nullptr, reass.data());

        const float bassDb = toDb (rssInWindow (reass, bassRow, 2));
        const float highDb = toDb (rssInWindow (reass, highRow, 2));
        // 0 dBFS sine calibrates to ~ -4.26 dB in reassigned mode; -38 dBFS calibrates to ~ -42.26 dB
        const std::string tag = (mode == y2k::spectrogram::ResolutionMode::multiRes) ? "MultiRes"
                              : (mode == y2k::spectrogram::ResolutionMode::multiResHq) ? "MultiResHQ"
                                                                                       : "FollowFFT-16K";
        check (bassDb > -7.0f && bassDb < -2.0f,
               tag + " detects 0 dBFS 55 Hz bass accurately (" + std::to_string (bassDb) + " dB)");
        check (highDb > -45.5f && highDb < -39.0f,
               tag + " preserves -38 dBFS 3520 Hz melody under 0 dBFS bass (" + std::to_string (highDb) + " dB)");
    }
}

// ---- Test 3: High-Frequency Vibrato Melody Tracking (3000 Hz +/- 50 cents @ 6 Hz) ----
void testHighFreqVibratoContinuity()
{
    constexpr double sr = 48000.0;
    constexpr int totalLen = 32768; // ~682 ms
    constexpr int numRows = 300;
    constexpr float fMin = 20.0f, fMax = 20000.0f;

    // 3000 Hz +/- 50 cents (~+/-88 Hz) @ 6 Hz vibrato, accompanied by a loud 65 Hz bass
    std::vector<float> buf (totalLen);
    double phaseHi = 0.0;
    const double vibDepthHz = 3000.0 * (std::pow (2.0, 50.0 / 1200.0) - 1.0);
    const float melGain = std::pow (10.0f, -24.0f / 20.0f);
    for (int n = 0; n < totalLen; ++n)
    {
        const double t = (double) n / sr;
        const double fInst = 3000.0 + vibDepthHz * std::sin (2.0 * kPi * 6.0 * t);
        phaseHi += 2.0 * kPi * fInst / sr;
        buf[(size_t) n] = 0.9f    * (float) std::sin (2.0 * kPi * 65.41 * t)
                        + melGain * (float) std::sin (phaseHi);
    }

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> reass (numRows);

    // Sample 20 columns spaced by 400 samples (~8.3 ms) spanning a full vibrato cycle (~167 ms)
    int hitFrames = 0;
    float minPeakDb = 0.0f;
    for (int step = 0; step < 20; ++step)
    {
        const int endOffset = step * 400;
        eng.analyzeColumn (buf.data(), totalLen, endOffset, sr,
                           y2k::spectrogram::ResolutionMode::multiRes, 16384, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, false, true, nullptr, reass.data());

        // Center timestamp of 8192-sample balanced MultiRes window is (totalLen - endOffset - 4096)
        const double tCenter = (double) (totalLen - endOffset - 4096) / sr;
        const double fExpected = 3000.0 + vibDepthHz * std::sin (2.0 * kPi * 6.0 * tCenter);
        const int expRow = freqToRow (fExpected, fMin, fMax, numRows);

        const float peakDb = toDb (rssInWindow (reass, expRow, 2));
        if (step == 0 || peakDb < minPeakDb) minPeakDb = peakDb;
        if (peakDb > -34.0f) // -24 dBFS melody -> ~ -28.3 dB nominal; allow generous tolerance for slight FM spread
            ++hitFrames;
    }

    check (hitFrames == 20,
           "MultiRes tracks 3 kHz +/-50c 6Hz vibrato melody on 20/20 frames (hits="
           + std::to_string (hitFrames) + "/20, minDb=" + std::to_string (minPeakDb) + ")");
}

// ---- Test 4: Low-Frequency Closely-Spaced Melody / Semitone Separation ----
void testLowFreqSeparation()
{
    constexpr double sr = 48000.0;
    constexpr int len = 16384;
    constexpr int numRows = 400;
    constexpr float fMin = 20.0f, fMax = 1000.0f; // Bass zoom

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> reass (numRows);

    // 4A) Minor 3rd in sub-bass: A1 (55.0 Hz) + C2 (65.41 Hz) in MultiRes (8K low band)
    {
        std::vector<float> buf (len);
        for (int n = 0; n < len; ++n)
        {
            const double t = (double) n / sr;
            buf[(size_t) n] = 0.5f * (float) std::sin (2.0 * kPi * 55.0  * t)
                            + 0.5f * (float) std::sin (2.0 * kPi * 65.41 * t);
        }
        eng.analyzeColumn (buf.data(), len, 0, sr,
                           y2k::spectrogram::ResolutionMode::multiRes, 1024, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, false, true, nullptr, reass.data());

        const int rA1  = freqToRow (55.0,  fMin, fMax, numRows);
        const int rC2  = freqToRow (65.41, fMin, fMax, numRows);
        const int rMid = (rA1 + rC2) / 2;

        const float dbA1  = toDb (maxInWindow (reass, rA1, 2));
        const float dbC2  = toDb (maxInWindow (reass, rC2, 2));
        const float dbMid = toDb (reass[(size_t) rMid]);
        check (dbA1 > -16.0f && dbC2 > -16.0f && (std::min (dbA1, dbC2) - dbMid) > 15.0f,
               "MultiRes separates 55 Hz & 65.4 Hz sub-bass even when global FFT=1024 (A1="
               + std::to_string (dbA1) + ", C2=" + std::to_string (dbC2) + ", valley=" + std::to_string (dbMid) + ")");
    }

    // 4B) Adjacent low-bass semitone: G#2 (103.83 Hz) + A2 (110.0 Hz) in MultiResHQ (16K low band)
    {
        std::vector<float> buf (len);
        for (int n = 0; n < len; ++n)
        {
            const double t = (double) n / sr;
            buf[(size_t) n] = 0.5f * (float) std::sin (2.0 * kPi * 103.83 * t)
                            + 0.5f * (float) std::sin (2.0 * kPi * 110.00 * t);
        }
        eng.analyzeColumn (buf.data(), len, 0, sr,
                           y2k::spectrogram::ResolutionMode::multiResHq, 1024, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, false, true, nullptr, reass.data());

        const int r1   = freqToRow (103.83, fMin, fMax, numRows);
        const int r2   = freqToRow (110.00, fMin, fMax, numRows);
        const int rMid = (r1 + r2) / 2;

        const float db1   = toDb (maxInWindow (reass, r1, 1));
        const float db2   = toDb (maxInWindow (reass, r2, 1));
        const float dbMid = toDb (reass[(size_t) rMid]);
        check (db1 > -16.0f && db2 > -16.0f && (std::min (db1, db2) - dbMid) > 12.0f,
               "MultiResHQ separates adjacent bass semitones 103.8 Hz & 110 Hz (d1="
               + std::to_string (db1) + ", d2=" + std::to_string (db2) + ", valley=" + std::to_string (dbMid) + ")");
    }
}

// ---- Test 5: Crossover Energy Conservation (Zero Seam across 220 / 880 / 3520 Hz) ----
void testCrossoverFlatness()
{
    constexpr double sr = 48000.0;
    constexpr int len = 16384;
    constexpr int numRows = 256;
    constexpr float fMin = 20.0f, fMax = 20000.0f;

    const double freqs[] = { 120.0, 160.0, 180.0, 210.0, 350.0, 460.0, 520.0, 600.0, 1000.0, 1350.0, 1500.0, 1750.0, 3000.0, 4100.0, 4500.0, 5200.0, 8000.0 };
    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> classic (numRows), reass (numRows), buf (len);

    float minClassicDb = 100.0f, maxClassicDb = -200.0f;
    float minReassDb   = 100.0f, maxReassDb   = -200.0f;

    for (double f : freqs)
    {
        for (int n = 0; n < len; ++n)
            buf[(size_t) n] = (float) std::sin (2.0 * kPi * f * (double) n / sr);

        eng.analyzeColumn (buf.data(), len, 0, sr,
                           y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, true, true, classic.data(), reass.data());

        const int row = freqToRow (f, fMin, fMax, numRows);
        const float cDb = toDb (maxInWindow (classic, row, 2));
        const float rDb = toDb (rssInWindow (reass, row, 2));
        minClassicDb = std::min (minClassicDb, cDb);
        maxClassicDb = std::max (maxClassicDb, cDb);
        minReassDb   = std::min (minReassDb,   rDb);
        maxReassDb   = std::max (maxReassDb,   rDb);
    }

    const float classicRipple = maxClassicDb - minClassicDb;
    const float reassRipple   = maxReassDb   - minReassDb;
    check (classicRipple < 1.5f,
           "Classic MultiRes crossover ripple < 1.5 dB (ripple=" + std::to_string (classicRipple)
           + " dB, range [" + std::to_string (minClassicDb) + ", " + std::to_string (maxClassicDb) + "])");
    check (reassRipple < 1.5f,
           "Sharper MultiRes crossover ripple < 1.5 dB (ripple=" + std::to_string (reassRipple)
           + " dB, range [" + std::to_string (minReassDb) + ", " + std::to_string (maxReassDb) + "])");
}

// ---- Test 6: Center-Aligned Zero Temporal Skew on Broadband Impulse ----
void testImpulseVerticalAlignment()
{
    constexpr double sr = 48000.0;
    constexpr int totalLen = 16384;
    constexpr int numRows = 200;
    constexpr float fMin = 20.0f, fMax = 20000.0f;

    // Place a single-sample impulse at sample 10000.
    // For MultiRes (maxN = 8192), center sample = (totalLen - endOffset) - 4096.
    // Center hits 10000 when endOffset = 16384 - 4096 - 10000 = 2288.
    std::vector<float> buf (totalLen, 0.0f);
    buf[10000] = 1.0f;

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> classic (numRows);

    const double probeHz[4] = { 100.0, 500.0, 2000.0, 8000.0 };
    int bestOffset[4] = { -1, -1, -1, -1 };
    float bestVal[4]  = { -1.0f, -1.0f, -1.0f, -1.0f };

    for (int off = 1600; off <= 3000; off += 64)
    {
        eng.analyzeColumn (buf.data(), totalLen, off, sr,
                           y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, true, false, classic.data(), nullptr);
        for (int b = 0; b < 4; ++b)
        {
            const int r = freqToRow (probeHz[b], fMin, fMax, numRows);
            const float v = maxInWindow (classic, r, 1);
            if (v > bestVal[b])
            {
                bestVal[b]    = v;
                bestOffset[b] = off;
            }
        }
    }

    const int minOff = *std::min_element (bestOffset, bestOffset + 4);
    const int maxOff = *std::max_element (bestOffset, bestOffset + 4);
    check ((maxOff - minOff) <= 64,
           "All 4 bands peak at identical timestamp on Dirac impulse (offsets="
           + std::to_string (bestOffset[0]) + "," + std::to_string (bestOffset[1]) + ","
           + std::to_string (bestOffset[2]) + "," + std::to_string (bestOffset[3]) + ")");
}

// ---- Test 7: Sidelobe Cleanliness, Edge Non-Clamping & Performance Budget ----
void testCleanlinessAndPerf()
{
    constexpr double sr = 48000.0;
    constexpr int len = 16384;
    constexpr int numRows = 256;

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> classic (numRows), reass (numRows), buf (len);

    // 7A) Pure 0 dBFS 440 Hz tone + DC offset: verify far sidelobes stay below -85 dB
    for (int n = 0; n < len; ++n)
        buf[(size_t) n] = 0.2f + (float) std::sin (2.0 * kPi * 440.0 * (double) n / sr);

    eng.analyzeColumn (buf.data(), len, 0, sr,
                       y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, 20.0f, 20000.0f,
                       y2k::fscale::Scale::log, true, true, classic.data(), reass.data());

    const int r440 = freqToRow (440.0, 20.0, 20000.0, numRows);
    float maxFarReass = 0.0f;
    float maxFarClassic = 0.0f;
    for (int r = 0; r < numRows; ++r)
    {
        if (std::abs (r - r440) > 12)
        {
            maxFarReass   = std::max (maxFarReass,   reass[(size_t) r]);
            maxFarClassic = std::max (maxFarClassic, classic[(size_t) r]);
        }
    }
    check (toDb (maxFarReass) < -85.0f && toDb (maxFarClassic) < -85.0f,
           "Nuttall 4-term + DC removal keeps far sidelobes < -85 dB (classic="
           + std::to_string (toDb (maxFarClassic)) + " dB, reass=" + std::to_string (toDb (maxFarReass)) + " dB)");

    // 7B) Out-of-range sub-bass (40 Hz) in Vocal view (80-8000 Hz) must NOT pile up at row 0
    for (int n = 0; n < len; ++n)
        buf[(size_t) n] = (float) std::sin (2.0 * kPi * 40.0 * (double) n / sr);

    eng.analyzeColumn (buf.data(), len, 0, sr,
                       y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, 80.0f, 8000.0f,
                       y2k::fscale::Scale::log, false, true, nullptr, reass.data());
    check (toDb (reass[0]) < -80.0f,
           "Out-of-range 40 Hz does not pile up on bottom border of Vocal (80-8kHz) view ("
           + std::to_string (toDb (reass[0])) + " dB)");

    // 7C) Timing budget for 200 full Sharp (classic + reassigned) MultiRes columns
    std::mt19937 rng (42);
    std::uniform_real_distribution<float> dist (-0.25f, 0.25f);
    for (int n = 0; n < len; ++n)
        buf[(size_t) n] = dist (rng) + 0.5f * (float) std::sin (2.0 * kPi * 110.0 * (double) n / sr)
                        + 0.1f * (float) std::sin (2.0 * kPi * 2400.0 * (double) n / sr);

    const auto t0 = std::chrono::steady_clock::now();
    constexpr int iters = 200;
    for (int i = 0; i < iters; ++i)
    {
        eng.analyzeColumn (buf.data(), len, 0, sr,
                           y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, 20.0f, 20000.0f,
                           y2k::fscale::Scale::log, true, true, classic.data(), reass.data());
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double avgUs = std::chrono::duration<double, std::micro> (t1 - t0).count() / (double) iters;
    std::cout << "[INFO] MultiRes Sharp (classic+reass) avg per-column time: " << avgUs << " us\n";
    check (avgUs < 5000.0, "Per-column MultiRes latency well within budget (" + std::to_string (avgUs) + " us)");

    // 7D) Broadband white noise crossover continuity diagnostic (averaged over 64 realizations)
    double meanClassic[4] {}, meanReass[4] {};
    const double bandProbes[4] = { 130.0, 520.0, 1800.0, 7000.0 };
    constexpr int noiseTrials = 64;
    for (int tr = 0; tr < noiseTrials; ++tr)
    {
        for (int n = 0; n < len; ++n)
            buf[(size_t) n] = dist (rng);
        eng.analyzeColumn (buf.data(), len, 0, sr,
                           y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, 20.0f, 20000.0f,
                           y2k::fscale::Scale::log, true, true, classic.data(), reass.data());
        for (int b = 0; b < 4; ++b)
        {
            const int r = freqToRow (bandProbes[b], 20.0, 20000.0, numRows);
            meanClassic[b] += (double) classic[(size_t) r] * (double) classic[(size_t) r];
            meanReass[b]   += (double) reass[(size_t) r]   * (double) reass[(size_t) r];
        }
    }
    std::cout << "[INFO] White-noise band RMS (dB) @ 130/520/1800/7000 Hz:\n"
              << "       Classic: " << toDb ((float) std::sqrt (meanClassic[0] / noiseTrials)) << " / "
                                  << toDb ((float) std::sqrt (meanClassic[1] / noiseTrials)) << " / "
                                  << toDb ((float) std::sqrt (meanClassic[2] / noiseTrials)) << " / "
                                  << toDb ((float) std::sqrt (meanClassic[3] / noiseTrials)) << "\n"
              << "       Reass  : " << toDb ((float) std::sqrt (meanReass[0] / noiseTrials)) << " / "
                                  << toDb ((float) std::sqrt (meanReass[1] / noiseTrials)) << " / "
                                  << toDb ((float) std::sqrt (meanReass[2] / noiseTrials)) << " / "
                                  << toDb ((float) std::sqrt (meanReass[3] / noiseTrials)) << "\n";
}

// ---- Test 8: VBlank-Locked ScrollPacer Uniformity (59.94Hz, Jittered 60Hz, 120Hz, 144Hz, Dropped Frame) ----
void testScrollPacer()
{
    // 8A) 59.94 Hz monitor at 60 px/s -> locks to exact 1 col/frame with zero skips/jumps over 300 frames
    {
        y2k::spectrogram::ScrollPacer p;
        int nonOnes = 0;
        for (int f = 0; f < 300; ++f)
        {
            const int c = p.step (1.0f / 59.94f, 60.0f, 1);
            if (f >= 3 && c != 1) ++nonOnes;
        }
        check (nonOnes == 0, "ScrollPacer locks 60 px/s @ 59.94 Hz to exact 1 col/frame (nonOnes=" + std::to_string (nonOnes) + ")");
    }

    // 8B) 60 Hz monitor with +/-3 ms callback jitter -> still emits exact 1 col/frame
    {
        y2k::spectrogram::ScrollPacer p;
        const float jitterPattern[6] = { 0.0142f, 0.0191f, 0.0155f, 0.0178f, 0.0167f, 0.0166f };
        int nonOnes = 0;
        for (int f = 0; f < 180; ++f)
        {
            const int c = p.step (jitterPattern[f % 6], 60.0f, 1);
            if (f >= 6 && c != 1) ++nonOnes;
        }
        check (nonOnes == 0, "ScrollPacer absorbs +/-3ms callback jitter at 60 Hz (nonOnes=" + std::to_string (nonOnes) + ")");
    }

    // 8C) 120 Hz monitor at 60 px/s -> strict alternating 0, 1, 0, 1 cadence
    {
        y2k::spectrogram::ScrollPacer p;
        int totalCols = 0;
        int maxCol = 0;
        for (int f = 0; f < 240; ++f)
        {
            const int c = p.step (1.0f / 120.0f, 60.0f, 1);
            totalCols += c;
            maxCol = std::max (maxCol, c);
        }
        check (totalCols == 120 && maxCol == 1,
               "ScrollPacer locks 60 px/s @ 120 Hz to exact 0/1 cadence (total=" + std::to_string (totalCols) + ", max=" + std::to_string (maxCol) + ")");
    }

    // 8D) Real dropped frame (33.3 ms @ 60 Hz) advances 2 columns to preserve audio-time sync
    {
        y2k::spectrogram::ScrollPacer p;
        for (int f = 0; f < 10; ++f)
            p.step (1.0f / 60.0f, 60.0f, 1);
        const int droppedCols = p.step (2.0f / 60.0f, 60.0f, 1);
        check (droppedCols == 2, "ScrollPacer catches up 2 cols on a 2-VBlank frame drop (got=" + std::to_string (droppedCols) + ")");
    }
}

// ---- Test 9: Upgraded Default Sharp Mode (Velvety Midpoint Between Classic & Sharper, Zero Moat) ----
void testUpgradedSharpBlend()
{
    constexpr double sr = 48000.0;
    constexpr int len = 16384;
    constexpr int numRows = 256;
    constexpr float fMin = 20.0f, fMax = 20000.0f;

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> classic (numRows), reass (numRows), sharp (numRows), buf (len);

    // 9A) Pure 0 dBFS 110 Hz bass tone: verify monotonic velvety falloff sitting smoothly between Classic and Sharper
    for (int n = 0; n < len; ++n)
        buf[(size_t) n] = (float) std::sin (2.0 * kPi * 110.0 * (double) n / sr);

    eng.analyzeColumn (buf.data(), len, 0, sr,
                       y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, fMin, fMax,
                       y2k::fscale::Scale::log, true, true, classic.data(), reass.data());
    y2k::spectrogram::blendSharpColumn (reass.data(), classic.data(), numRows, sharp.data());

    const int r110 = freqToRow (110.0, fMin, fMax, numRows);
    const float d0 = toDb (sharp[(size_t) r110]);
    const float d1 = toDb (sharp[(size_t) (r110 + 1)]);
    const float d2 = toDb (sharp[(size_t) (r110 + 2)]);
    const float d3 = toDb (sharp[(size_t) (r110 + 3)]);
    const float d4 = toDb (sharp[(size_t) (r110 + 4)]);
    const float classicD3 = toDb (classic[(size_t) (r110 + 3)]);
    const float reassD2   = toDb (reass[(size_t) (r110 + 2)]);

    // Peak bright, shoulder smooth & velvety (no 12+ dB cliff on pixel 1), strictly monotonic (zero dark moat)
    check (d0 > -6.5f && (d0 - d1) >= 1.5f && (d0 - d1) <= 7.5f && d1 > d2 && d2 > d3 && d3 > d4,
           "Upgraded Sharp has smooth monotonic velvety falloff (d0..d4="
           + std::to_string (d0) + ", " + std::to_string (d1) + ", " + std::to_string (d2) + ", "
           + std::to_string (d3) + ", " + std::to_string (d4) + " dB)");
    // Truly between Classic (wider) and Sharper (narrower): narrower skirt than Classic at d+3, richer glow than Sharper at d+2
    check (d3 < classicD3 - 6.0f && d2 > reassD2 + 10.0f,
           "Upgraded Sharp sits cleanly between Classic and Sharper (sharp@+3=" + std::to_string (d3)
           + " vs classic=" + std::to_string (classicD3) + "; sharp@+2=" + std::to_string (d2)
           + " vs sharper=" + std::to_string (reassD2) + ")");

    // 9B) Broadband Dirac impulse / transient: Sharp preserves clean broadband body (~ -10.5 dB below Classic)
    std::fill (buf.begin(), buf.end(), 0.0f);
    buf[len - 4096] = 1.0f;
    eng.analyzeColumn (buf.data(), len, 0, sr,
                       y2k::spectrogram::ResolutionMode::multiRes, 2048, numRows, fMin, fMax,
                       y2k::fscale::Scale::log, true, true, classic.data(), reass.data());
    y2k::spectrogram::blendSharpColumn (reass.data(), classic.data(), numRows, sharp.data());

    const int r4k = freqToRow (4000.0, fMin, fMax, numRows);
    const float impClassicDb = toDb (classic[(size_t) r4k]);
    const float impSharpDb   = toDb (sharp[(size_t) r4k]);
    const float diffDb = impClassicDb - impSharpDb;
    check (diffDb >= 8.5f && diffDb <= 12.5f,
           "Upgraded Sharp preserves crisp broadband transient body (~-10.5 dB below Classic, diff="
           + std::to_string (diffDb) + " dB)");
}

// ---- Test 10: Single-Window Presets (1K/2K/4K/8K) & Precomputed Shared Raw FFT Borrow ----
void testSingleWindowPresetsAndSharedBorrow()
{
    constexpr double sr = 48000.0;
    constexpr int len = 16384;
    constexpr int numRows = 320;
    constexpr float fMin = 20.0f, fMax = 20000.0f;

    std::vector<float> buf (len);
    for (int n = 0; n < len; ++n)
    {
        const double t = (double) n / sr;
        buf[(size_t) n] = 0.6f * (float) std::sin (2.0 * kPi * 1000.0 * t);
    }

    y2k::spectrogram::MultiResSpectrogramEngine eng;
    std::vector<float> cRef (numRows), rRef (numRows);
    std::vector<float> cBor (numRows), rBor (numRows);

    const y2k::spectrogram::ResolutionMode modes[] = {
        y2k::spectrogram::ResolutionMode::transient1k,
        y2k::spectrogram::ResolutionMode::balanced2k,
        y2k::spectrogram::ResolutionMode::harmonic4k,
        y2k::spectrogram::ResolutionMode::deep8k
    };
    const int expectedWin[] = { 1024, 2048, 4096, 8192 };

    for (int i = 0; i < 4; ++i)
    {
        const int req = y2k::spectrogram::MultiResSpectrogramEngine::requiredWindowSamples (modes[i], sr, 0);
        check (req == expectedWin[i], "Single-window preset requiredWindowSamples == " + std::to_string (expectedWin[i]));

        eng.analyzeColumn (buf.data(), len, 0, sr, modes[i], 0, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, true, true, cRef.data(), rRef.data());

        // Precompute DC-removed unwindowed raw FFT externally and verify borrowed path matches bit-accurately
        std::vector<float> slice ((size_t) req);
        double sum = 0.0;
        for (int k = 0; k < req; ++k) { slice[(size_t) k] = buf[(size_t) (len - req + k)]; sum += slice[(size_t) k]; }
        const float mean = (float) (sum / (double) req);
        for (int k = 0; k < req; ++k) slice[(size_t) k] -= mean;

        y2k::music::RealFft extFft;
        extFft.prepare (req);
        std::vector<float> extRe ((size_t) (req / 2 + 1)), extIm ((size_t) (req / 2 + 1));
        extFft.forwardRealComplex (slice.data(), extRe.data(), extIm.data());

        y2k::spectrogram::PrecomputedRawFft borrowed { req, extRe.data(), extIm.data() };
        eng.analyzeColumn (buf.data(), len, 0, sr, modes[i], 0, numRows, fMin, fMax,
                           y2k::fscale::Scale::log, true, true, cBor.data(), rBor.data(), &borrowed);

        float maxDiff = 0.0f;
        for (int r = 0; r < numRows; ++r)
        {
            maxDiff = std::max (maxDiff, std::fabs (cRef[(size_t) r] - cBor[(size_t) r]));
            maxDiff = std::max (maxDiff, std::fabs (rRef[(size_t) r] - rBor[(size_t) r]));
        }
        check (maxDiff < 1.0e-5f,
               "PrecomputedRawFft zero-FFT borrow matches full compute for N=" + std::to_string (req)
               + " (maxDiff=" + std::to_string (maxDiff) + ")");
    }
}

} // namespace

int main()
{
    testForwardRealComplex();
    testLoudBassQuietHighMelody();
    testHighFreqVibratoContinuity();
    testLowFreqSeparation();
    testCrossoverFlatness();
    testImpulseVerticalAlignment();
    testCleanlinessAndPerf();
    testScrollPacer();
    testUpgradedSharpBlend();
    testSingleWindowPresetsAndSharedBorrow();

    if (gFailures > 0)
    {
        std::cerr << "\nFAILED: " << gFailures << " check(s) failed.\n";
        return 1;
    }
    std::cout << "\nALL MultiResSpectrogramEngine TESTS PASSED!\n";
    return 0;
}
