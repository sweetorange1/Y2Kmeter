#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

#include "scoped_test_gui.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/MultiResSpectrogramEngine.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/palette/ThemeLibrary.h"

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

// =========================================================================
// SpectrogramModule UI + Anti-Flicker + 18 Theme Exclusive Verification
// =========================================================================

struct ThemeEntry18
{
    PinkXP::SkinId skin;
    int            variant;
    const char*    title;
};

constexpr ThemeEntry18 kAll18Themes[18] = {
    { PinkXP::SkinId::pixelClassic, 0, "00 Pixel Classic" },
    { PinkXP::SkinId::pinkXP,       0, "01 Classic Desktop" },
    { PinkXP::SkinId::pinkXP,       1, "02 Luna Desktop" },
    { PinkXP::SkinId::chrome,       0, "03 Mirror Silver" },
    { PinkXP::SkinId::chrome,       1, "04 Liquid Mercury" },
    { PinkXP::SkinId::modern,       0, "05 Paper White" },
    { PinkXP::SkinId::glass,        0, "06 Liquid Glass" },
    { PinkXP::SkinId::neon,         0, "07 Neon Cyber" },
    { PinkXP::SkinId::crt,          0, "08 CRT Terminal" },
    { PinkXP::SkinId::blueberryMD,  0, "09 Blueberry MD" },
    { PinkXP::SkinId::midnightVCD,  0, "10 Midnight VCD" },
    { PinkXP::SkinId::dolphinDeck,  0, "11 Dolphin Deck" },
    { PinkXP::SkinId::purikura,     0, "12 Shibuya Purikura" },
    { PinkXP::SkinId::basementRave, 0, "13 B1 Rave" },
    { PinkXP::SkinId::flipPhone,    0, "14 Flip Phone" },
    { PinkXP::SkinId::airPop,       0, "15 Air Pop" },
    { PinkXP::SkinId::miniDV,       0, "16 Mini DV" },
    { PinkXP::SkinId::redline,      0, "17 Redline 02" }
};

class TestSpectrogram : public SpectrogramModule
{
public:
    using SpectrogramModule::SpectrogramModule;

    void forceBuildGlSnapshot()
    {
        buildGlSnapshot();
    }

    juce::Image renderCpuImage()
    {
        const int w = juce::jmax (1, getWidth());
        const int h = juce::jmax (1, getHeight());
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        paintLegacyContent (g, getContentBounds());
        return img;
    }

    juce::Rectangle<int> getPlotRect() const
    {
        return getContentBounds().reduced (2);
    }
};

// Feed a steady multi-harmonic tone stream (constant amplitude, continuous phase across frames)
void feedSteadyToneFrames (AnalyserHub& hub, TestSpectrogram& mod, int numFrames,
                           juce::uint64& sampleCounter, juce::uint64& tickCounter)
{
    constexpr double sr = 48000.0;
    constexpr int hop = 800; // exact 60 fps @ 48 kHz
    std::vector<float> bufL ((size_t) hop), bufR ((size_t) hop);

    AnalyserHub::FrameSnapshot snap;
    snap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum);
    snap.dtSec = 1.0f / 60.0f;

    for (int f = 0; f < numFrames; ++f)
    {
        for (int i = 0; i < hop; ++i)
        {
            const double t = (double) (sampleCounter + (juce::uint64) i) / sr;
            const double s = 0.36 * std::sin (2.0 * kPi * 110.0  * t)
                           + 0.32 * std::sin (2.0 * kPi * 440.0  * t)
                           + 0.22 * std::sin (2.0 * kPi * 880.0  * t)
                           + 0.14 * std::sin (2.0 * kPi * 1760.0 * t)
                           + 0.08 * std::sin (2.0 * kPi * 3520.0 * t);
            bufL[(size_t) i] = (float) s;
            bufR[(size_t) i] = (float) s;
        }
        sampleCounter += (juce::uint64) hop;
        hub.pushStereo (bufL.data(), bufR.data(), hop, 2);

        snap.tickCount = ++tickCounter;
        snap.timeSec   = (double) tickCounter / 60.0;
        mod.onFrame (snap);
    }
}

// Feed rich musical audio (pulsing bassline, kick transients, chord pads, vibrato lead, hi-hats)
void feedRichMusicalFrames (AnalyserHub& hub, TestSpectrogram& mod, int numFrames,
                            juce::uint64& sampleCounter, juce::uint64& tickCounter)
{
    constexpr double sr = 48000.0;
    constexpr int hop = 800; // 60 fps @ 48 kHz
    std::vector<float> bufL ((size_t) hop), bufR ((size_t) hop);
    std::mt19937 rng (1337u + (unsigned) (sampleCounter & 0xffffu));
    std::uniform_real_distribution<float> noiseDist (-1.0f, 1.0f);

    AnalyserHub::FrameSnapshot snap;
    snap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum);
    snap.dtSec = 1.0f / 60.0f;

    double leadPhase = 0.0;
    double bassPhase = 0.0;

    for (int f = 0; f < numFrames; ++f)
    {
        for (int i = 0; i < hop; ++i)
        {
            const double t = (double) (sampleCounter + (juce::uint64) i) / sr;
            // 120 BPM beat phase (2 beats/sec)
            const double beatPhase = std::fmod (t * 2.0, 1.0);
            const double kickEnv   = std::exp (-beatPhase * 9.5);
            const double kickFreq  = 48.0 + 95.0 * std::exp (-beatPhase * 28.0);
            const double kick      = 0.42 * kickEnv * std::sin (2.0 * kPi * kickFreq * beatPhase * 0.5);

            // Stepping sub-bass notes (55 -> 65.4 -> 73.4 -> 82.4 Hz)
            const int barStep = ((int) std::floor (t * 1.0)) & 3;
            static constexpr double kBassHz[4] = { 55.0, 65.41, 73.42, 82.41 };
            bassPhase += 2.0 * kPi * kBassHz[barStep] / sr;
            const double bass = 0.28 * std::sin (bassPhase) + 0.14 * std::sin (2.0 * bassPhase);

            // Warm mid chord with gentle swell
            const double swell = 0.45 + 0.35 * (0.5 + 0.5 * std::sin (2.0 * kPi * 0.45 * t));
            const double chord = swell * (0.16 * std::sin (2.0 * kPi * 261.63 * t)
                                        + 0.14 * std::sin (2.0 * kPi * 329.63 * t)
                                        + 0.12 * std::sin (2.0 * kPi * 392.00 * t)
                                        + 0.10 * std::sin (2.0 * kPi * 523.25 * t));

            // Soaring vibrato lead melody sweeping 900 -> 2600 Hz
            const double melodyCenter = 1450.0 + 750.0 * std::sin (2.0 * kPi * 0.32 * t);
            const double vibHz        = melodyCenter * (1.0 + 0.028 * std::sin (2.0 * kPi * 5.5 * t));
            leadPhase += 2.0 * kPi * vibHz / sr;
            const double lead = 0.19 * std::sin (leadPhase) + 0.08 * std::sin (2.0 * leadPhase);

            // Crisp off-beat hi-hat shimmer around 7-11 kHz
            const double hatPhase = std::fmod (t * 4.0 + 0.5, 1.0);
            const double hatEnv   = std::exp (-hatPhase * 22.0);
            const double hat      = 0.12 * hatEnv * (0.65 * std::sin (2.0 * kPi * 7800.0 * t)
                                                   + 0.35 * (double) noiseDist (rng));

            const float sample = (float) std::clamp (kick + bass + chord + lead + hat, -0.98, 0.98);
            bufL[(size_t) i] = sample;
            bufR[(size_t) i] = sample;
        }
        sampleCounter += (juce::uint64) hop;
        hub.pushStereo (bufL.data(), bufR.data(), hop, 2);

        snap.tickCount = ++tickCounter;
        snap.timeSec   = (double) tickCounter / 60.0;
        mod.onFrame (snap);
    }
}

double computeMeanLuma (const juce::Image& img, juce::Rectangle<int> region)
{
    const auto r = region.getIntersection (img.getBounds());
    if (r.isEmpty()) return 0.0;
    double sum = 0.0;
    int count = 0;
    for (int y = r.getY(); y < r.getBottom(); ++y)
    {
        for (int x = r.getX(); x < r.getRight(); ++x)
        {
            const auto c = img.getPixelAt (x, y);
            sum += 0.2126 * (double) c.getRed() + 0.7152 * (double) c.getGreen() + 0.0722 * (double) c.getBlue();
            ++count;
        }
    }
    return count > 0 ? (sum / (double) count) : 0.0;
}

double computeMeanAbsPixelDiff (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> region)
{
    const auto r = region.getIntersection (a.getBounds()).getIntersection (b.getBounds());
    if (r.isEmpty()) return 0.0;
    double sum = 0.0;
    int count = 0;
    for (int y = r.getY(); y < r.getBottom(); y += 2)
    {
        for (int x = r.getX(); x < r.getRight(); x += 2)
        {
            const auto pa = a.getPixelAt (x, y);
            const auto pb = b.getPixelAt (x, y);
            sum += (std::abs ((int) pa.getRed()   - (int) pb.getRed())
                  + std::abs ((int) pa.getGreen() - (int) pb.getGreen())
                  + std::abs ((int) pa.getBlue()  - (int) pb.getBlue())) / 3.0;
            ++count;
        }
    }
    return count > 0 ? (sum / (double) count) : 0.0;
}

struct FlickerMetrics
{
    double meanAbsDiff          = 0.0; // mean |L(t) - L(t-1)| per pixel (0..255)
    double maxMeanLumaDelta     = 0.0; // max |meanL(t) - meanL(t-1)|
    int    meanLumaFlips        = 0;   // sign flips of global mean luma > 0.45
    double meanPixelOsc         = 0.0; // mean 3-frame reversal min(|d1|,|d2|) when d1*d2 < 0
    double strobePixelFrac      = 0.0; // fraction of (pixel, triplet) with 3-frame osc > 18.0
    double alternatingStrobeFrac = 0.0; // fraction of (pixel, 4-frame) with +-+ / -+- and min(|d1|,|d2|,|d3|) > 14.0
    double multiFlipStrobeFrac  = 0.0; // fraction of pixels reversing direction >= 3 times (amp > 16.0) across sequence
};

FlickerMetrics analyzeTemporalFlicker (const std::vector<juce::Image>& frames, juce::Rectangle<int> region)
{
    FlickerMetrics m;
    if (frames.size() < 4)
        return m;

    auto r = region;
    for (const auto& img : frames)
        r = r.getIntersection (img.getBounds());
    if (r.isEmpty())
        return m;

    const int nFrames = (int) frames.size();
    const int w = r.getWidth();
    const int h = r.getHeight();
    const int nPix = w * h;
    std::vector<float> luma ((size_t) nFrames * (size_t) nPix, 0.0f);
    std::vector<double> frameMean ((size_t) nFrames, 0.0);

    for (int f = 0; f < nFrames; ++f)
    {
        double sum = 0.0;
        float* dst = luma.data() + (size_t) f * (size_t) nPix;
        int idx = 0;
        for (int y = r.getY(); y < r.getBottom(); ++y)
        {
            for (int x = r.getX(); x < r.getRight(); ++x)
            {
                const auto c = frames[(size_t) f].getPixelAt (x, y);
                const float l = (float) (0.2126 * (double) c.getRed()
                                       + 0.7152 * (double) c.getGreen()
                                       + 0.0722 * (double) c.getBlue());
                dst[idx++] = l;
                sum += (double) l;
            }
        }
        frameMean[(size_t) f] = sum / (double) std::max (1, nPix);
        if (f > 0)
            m.maxMeanLumaDelta = std::max (m.maxMeanLumaDelta,
                                           std::fabs (frameMean[(size_t) f] - frameMean[(size_t) (f - 1)]));
        if (f >= 2)
        {
            const double dPrev = frameMean[(size_t) (f - 1)] - frameMean[(size_t) (f - 2)];
            const double dCur  = frameMean[(size_t) f]       - frameMean[(size_t) (f - 1)];
            if (dPrev * dCur < 0.0 && std::min (std::fabs (dPrev), std::fabs (dCur)) > 0.45)
                ++m.meanLumaFlips;
        }
    }

    double sumAbsDiff   = 0.0;
    double sumOsc       = 0.0;
    int    strobeCount  = 0;
    int    altCount     = 0;
    int    multiFlipPix = 0;

    for (int p = 0; p < nPix; ++p)
    {
        int prevSigSign = 0;
        int sigFlips    = 0;
        for (int f = 1; f < nFrames; ++f)
        {
            const double l0 = (double) luma[(size_t) (f - 1) * (size_t) nPix + (size_t) p];
            const double l1 = (double) luma[(size_t) f       * (size_t) nPix + (size_t) p];
            const double d1 = l1 - l0;
            sumAbsDiff += std::fabs (d1);

            if (std::fabs (d1) > 16.0)
            {
                const int s = (d1 > 0.0) ? 1 : -1;
                if (prevSigSign != 0 && s != prevSigSign)
                    ++sigFlips;
                prevSigSign = s;
            }

            if (f >= 2)
            {
                const double lm = (double) luma[(size_t) (f - 2) * (size_t) nPix + (size_t) p];
                const double dPrev = l0 - lm;
                if (dPrev * d1 < 0.0)
                {
                    const double osc = std::min (std::fabs (dPrev), std::fabs (d1));
                    sumOsc += osc;
                    if (osc > 18.0)
                        ++strobeCount;
                }
            }

            if (f >= 3)
            {
                const double lm2 = (double) luma[(size_t) (f - 3) * (size_t) nPix + (size_t) p];
                const double lm1 = (double) luma[(size_t) (f - 2) * (size_t) nPix + (size_t) p];
                const double da  = lm1 - lm2;
                const double db  = l0  - lm1;
                const double dc  = d1;
                if (da * db < 0.0 && db * dc < 0.0)
                {
                    const double altAmp = std::min ({ std::fabs (da), std::fabs (db), std::fabs (dc) });
                    if (altAmp > 14.0)
                        ++altCount;
                }
            }
        }
        if (sigFlips >= 3)
            ++multiFlipPix;
    }

    m.meanAbsDiff           = sumAbsDiff / (double) std::max (1, nPix * (nFrames - 1));
    m.meanPixelOsc          = sumOsc     / (double) std::max (1, nPix * (nFrames - 2));
    m.strobePixelFrac       = (double) strobeCount  / (double) std::max (1, nPix * (nFrames - 2));
    m.alternatingStrobeFrac = (double) altCount     / (double) std::max (1, nPix * (nFrames - 3));
    m.multiFlipStrobeFrac   = (double) multiFlipPix / (double) std::max (1, nPix);
    return m;
}

// Render an 8x-amplified temporal flicker heatmap (black = 0, indigo -> red -> hot yellow = strobe)
juce::Image buildTemporalHeatmap (const std::vector<juce::Image>& frames,
                                  juce::Rectangle<int> region,
                                  bool rawAbsDiffMode)
{
    auto r = region;
    for (const auto& img : frames)
        r = r.getIntersection (img.getBounds());
    const int w = std::max (1, r.getWidth());
    const int h = std::max (1, r.getHeight());
    juce::Image out (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    if (frames.size() < 3 || r.isEmpty())
        return out;

    const int nFrames = (int) frames.size();
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            double peakVal = 0.0;
            for (int f = 1; f < nFrames; ++f)
            {
                const auto c0 = frames[(size_t) (f - 1)].getPixelAt (r.getX() + x, r.getY() + y);
                const auto c1 = frames[(size_t) f].getPixelAt       (r.getX() + x, r.getY() + y);
                const double l0 = 0.2126 * c0.getRed() + 0.7152 * c0.getGreen() + 0.0722 * c0.getBlue();
                const double l1 = 0.2126 * c1.getRed() + 0.7152 * c1.getGreen() + 0.0722 * c1.getBlue();
                if (rawAbsDiffMode)
                {
                    peakVal = std::max (peakVal, std::fabs (l1 - l0));
                }
                else if (f >= 2)
                {
                    const auto cm = frames[(size_t) (f - 2)].getPixelAt (r.getX() + x, r.getY() + y);
                    const double lm = 0.2126 * cm.getRed() + 0.7152 * cm.getGreen() + 0.0722 * cm.getBlue();
                    const double d0 = l0 - lm;
                    const double d1 = l1 - l0;
                    if (d0 * d1 < 0.0)
                        peakVal = std::max (peakVal, std::min (std::fabs (d0), std::fabs (d1)));
                }
            }

            // 8x amplification so even tiny 4-level shimmers show up clearly
            const double t = std::clamp ((peakVal * 8.0) / 255.0, 0.0, 1.0);
            juce::uint8 R = 0, G = 0, B = 0;
            if (t < 0.35)
            {
                const double u = t / 0.35;
                R = (juce::uint8) (u * 90.0);
                G = (juce::uint8) (u * 14.0);
                B = (juce::uint8) (u * 110.0);
            }
            else if (t < 0.70)
            {
                const double u = (t - 0.35) / 0.35;
                R = (juce::uint8) (90.0 + u * 165.0);
                G = (juce::uint8) (14.0 + u * 70.0);
                B = (juce::uint8) (110.0 * (1.0 - u));
            }
            else
            {
                const double u = (t - 0.70) / 0.30;
                R = 255;
                G = (juce::uint8) (84.0 + u * 171.0);
                B = (juce::uint8) (u * 120.0);
            }
            out.setPixelAt (x, y, juce::Colour::fromRGB (R, G, B));
        }
    }
    return out;
}

// ---- Test 11: Real Moving-Audio & Steady Anti-Flicker (Linear + Fisheye, Stretched Plot, Theme Exclusive) ----
void testContourAntiFlicker()
{
    PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
    PinkXP::applyMatchingSkinPalette();
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    AnalyserHub hub;
    hub.prepare (48000.0, 800);

    TestSpectrogram mod (hub);
    mod.setVisible (true);
    mod.setBounds (0, 0, 420, 210);
    mod.setShowLabels (false);
    mod.setShowGrid (false);
    mod.setScrollSpeed (60.0f);
    mod.setContourLevels (4);
    mod.setGlHostAvailable (false);

    juce::uint64 sampleCounter = 0;
    juce::uint64 tickCounter   = 0;

    // 11A) Steady multi-harmonic tones: per-pixel + global anti-flicker across all 7 contour modes
    //      (both Linear and Fisheye 70%, both Standard and Theme Exclusive)
    mod.setContourMode (SpectrogramModule::ContourMode::ContourLines);
    feedSteadyToneFrames (hub, mod, 460, sampleCounter, tickCounter);

    struct ModeCase
    {
        SpectrogramModule::ContourMode mode;
        const char* name;
    };
    constexpr ModeCase kContourModes[] = {
        { SpectrogramModule::ContourMode::TopoDither,    "TopoDither" },
        { SpectrogramModule::ContourMode::ContourLines,  "ContourLines" },
        { SpectrogramModule::ContourMode::Terraced,      "Terraced" },
        { SpectrogramModule::ContourMode::PaperTerraces, "PaperTerraces" },
        { SpectrogramModule::ContourMode::NeonCoil,      "NeonCoil" },
        { SpectrogramModule::ContourMode::MercuryRelief, "MercuryRelief" },
        { SpectrogramModule::ContourMode::ZebraExposure, "ZebraExposure" }
    };

    const auto plot420 = mod.getPlotRect();

    for (bool exclusiveOn : { false, true })
    {
        mod.setThemeExclusive (exclusiveOn);
        for (float warpPct : { 0.0f, 70.0f })
        {
            mod.setTimeWarp (warpPct);
            for (const auto& mc : kContourModes)
            {
                mod.setContourMode (mc.mode);
                feedSteadyToneFrames (hub, mod, 4, sampleCounter, tickCounter);

                constexpr int kFrames = 14;
                std::vector<juce::Image> seq;
                seq.reserve (kFrames);
                for (int f = 0; f < kFrames; ++f)
                {
                    feedSteadyToneFrames (hub, mod, 1, sampleCounter, tickCounter);
                    seq.push_back (mod.renderCpuImage());
                }

                const auto fm = analyzeTemporalFlicker (seq, plot420);

                // Verify GL snapshot builds cleanly + static screen-anchored UVs for screen-anchored modes
                mod.setGlHostAvailable (true);
                mod.forceBuildGlSnapshot();
                const auto snap = mod.getGlSnapshot();
                mod.setGlHostAvailable (false);

                const bool expectStaticUv = (warpPct > 0.05f)
                                         || (mc.mode == SpectrogramModule::ContourMode::TopoDither)
                                         || (mc.mode == SpectrogramModule::ContourMode::ZebraExposure)
                                         || exclusiveOn;
                const bool glUvOk = (! expectStaticUv)
                                 || (snap != nullptr && ! snap->texWrapRepeatT
                                     && std::fabs (snap->texScrollU) < 1.0e-5f
                                     && std::fabs (snap->texWinW - 1.0f) < 1.0e-5f);
                const bool glOk = (snap != nullptr && snap->texW > 0 && snap->texH > 0 && glUvOk);
                const std::string tag = std::string (mc.name)
                    + (warpPct > 0.0f ? " [Fisheye 70%]" : " [Linear]")
                    + (exclusiveOn ? " [Exclusive]" : " [Standard]");

                check (glOk && fm.maxMeanLumaDelta < 0.90 && fm.meanLumaFlips == 0
                       && fm.meanAbsDiff < 2.2 && fm.meanPixelOsc < 0.85 && fm.strobePixelFrac < 0.005,
                       "Contour steady per-pixel anti-flicker " + tag
                       + " (meanDiff=" + std::to_string (fm.meanAbsDiff)
                       + ", meanOsc=" + std::to_string (fm.meanPixelOsc)
                       + ", strobeFrac=" + std::to_string (fm.strobePixelFrac) + ")");
            }
        }
    }

    // 11B) REAL MOVING AUDIO (beats + chords + vibrato sweeps) at stretched plot sizes (plotW != cols!):
    //      Test both 420x210 (cellPx=1 & cellPx=2) and odd stretched 517x193 (cellPx=2 -> cols*2 != plotW)!
    struct SizeSpec { int w; int h; int cellPx; const char* label; };
    constexpr SizeSpec kMovingSizes[] = {
        { 420, 210, 1, "420x210@1px" },
        { 517, 193, 2, "517x193@2px(stretched)" }
    };

    for (const auto& sz : kMovingSizes)
    {
        mod.setThemeExclusive (false);
        mod.setContourMode (SpectrogramModule::ContourMode::Off);
        mod.setTimeWarp (0.0f);
        mod.setCellPx (sz.cellPx);
        mod.setScrollSpeed (60.0f * (float) sz.cellPx);
        mod.setBounds (0, 0, sz.w, sz.h);
        const auto plot = mod.getPlotRect();
        const auto left25 = plot.withWidth (std::max (16, plot.getWidth() / 4));

        // Fill history with rich musical beats + sweeps
        feedRichMusicalFrames (hub, mod, 360, sampleCounter, tickCounter);

        // (1) TopoDither with Fisheye OFF (Linear) AND Fisheye ON (70%) on real moving audio
        for (float warpPct : { 0.0f, 70.0f })
        {
            PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
            PinkXP::applyMatchingSkinPalette();
            mod.setThemeExclusive (false);
            mod.setTimeWarp (warpPct);
            mod.setContourMode (SpectrogramModule::ContourMode::TopoDither);
            feedRichMusicalFrames (hub, mod, 4, sampleCounter, tickCounter);

            std::vector<juce::Image> seq;
            seq.reserve (14);
            for (int f = 0; f < 14; ++f)
            {
                feedRichMusicalFrames (hub, mod, 1, sampleCounter, tickCounter);
                seq.push_back (mod.renderCpuImage());
            }
            const auto fm = analyzeTemporalFlicker (seq, plot);
            const std::string tag = std::string ("TopoDither ") + sz.label
                + (warpPct > 0.0f ? " [Fisheye 70%]" : " [Linear]");
            check (fm.alternatingStrobeFrac < 0.008 && fm.multiFlipStrobeFrac < 0.015 && fm.meanPixelOsc < 2.2,
                   "Moving-audio zero-strobe " + tag
                   + " (meanOsc=" + std::to_string (fm.meanPixelOsc)
                   + ", altStrobe=" + std::to_string (fm.alternatingStrobeFrac)
                   + ", multiFlip=" + std::to_string (fm.multiFlipStrobeFrac) + ")");
        }

        // (2) ContourLines + Terraced + ZebraExposure left-most 25% compressed region in Fisheye 70%
        constexpr SpectrogramModule::ContourMode kLeftEdgeModes[] = {
            SpectrogramModule::ContourMode::ContourLines,
            SpectrogramModule::ContourMode::Terraced,
            SpectrogramModule::ContourMode::ZebraExposure
        };
        constexpr const char* kLeftEdgeNames[] = { "ContourLines", "Terraced", "ZebraExposure" };
        for (int mi = 0; mi < 3; ++mi)
        {
            PinkXP::applySkinVariant (PinkXP::SkinId::neon, 0);
            PinkXP::applyMatchingSkinPalette();
            mod.setThemeExclusive (false);
            mod.setTimeWarp (70.0f);
            mod.setContourMode (kLeftEdgeModes[mi]);
            feedRichMusicalFrames (hub, mod, 4, sampleCounter, tickCounter);

            std::vector<juce::Image> seq;
            seq.reserve (14);
            for (int f = 0; f < 14; ++f)
            {
                feedRichMusicalFrames (hub, mod, 1, sampleCounter, tickCounter);
                seq.push_back (mod.renderCpuImage());
            }
            const auto fmLeft = analyzeTemporalFlicker (seq, left25);
            const std::string tag = std::string (kLeftEdgeNames[mi]) + " Left-25% Fisheye 70% " + sz.label;
            check (fmLeft.meanPixelOsc < 1.8 && fmLeft.alternatingStrobeFrac < 0.006
                   && fmLeft.multiFlipStrobeFrac < 0.012 && fmLeft.meanAbsDiff < 6.5,
                   "Moving-audio compressed left-edge calm " + tag
                   + " (leftDiff=" + std::to_string (fmLeft.meanAbsDiff)
                   + ", leftOsc=" + std::to_string (fmLeft.meanPixelOsc)
                   + ", altStrobe=" + std::to_string (fmLeft.alternatingStrobeFrac)
                   + ", multiFlip=" + std::to_string (fmLeft.multiFlipStrobeFrac) + ")");
        }

        // (3) Theme Exclusive patterned skins: Classic Desktop (1), Flip Phone (14),
        //     Pixel Classic (0), Purikura (12), B1 Rave (13), Air Pop (15), Redline 02 (17)
        //     with Fisheye OFF (Linear) AND Fisheye ON (70%) on real moving audio!
        constexpr int kPatternSkins[] = { 1, 14, 0, 12, 13, 15, 17 };
        for (int skinIdx : kPatternSkins)
        {
            PinkXP::applySkinVariant (kAll18Themes[skinIdx].skin, kAll18Themes[skinIdx].variant);
            PinkXP::applyMatchingSkinPalette();
            mod.setThemeExclusive (true);
            mod.setContourMode (SpectrogramModule::ContourMode::Off);

            for (float warpPct : { 0.0f, 70.0f })
            {
                mod.setTimeWarp (warpPct);
                feedRichMusicalFrames (hub, mod, 4, sampleCounter, tickCounter);

                std::vector<juce::Image> seq;
                seq.reserve (14);
                for (int f = 0; f < 14; ++f)
                {
                    feedRichMusicalFrames (hub, mod, 1, sampleCounter, tickCounter);
                    seq.push_back (mod.renderCpuImage());
                }
                const auto fm = analyzeTemporalFlicker (seq, plot);

                // Verify GL snapshot also uses static screen-anchored UV (no scrolling texture beat!)
                mod.setGlHostAvailable (true);
                mod.forceBuildGlSnapshot();
                const auto snap = mod.getGlSnapshot();
                mod.setGlHostAvailable (false);
                const bool glStaticUv = (snap != nullptr && snap->texW > 0 && snap->texH > 0
                                         && ! snap->texWrapRepeatT
                                         && std::fabs (snap->texScrollU) < 1.0e-5f
                                         && std::fabs (snap->texWinW - 1.0f) < 1.0e-5f);

                const std::string tag = std::string (kAll18Themes[skinIdx].title) + " " + sz.label
                    + (warpPct > 0.0f ? " [Fisheye 70%]" : " [Linear]");
                check (glStaticUv && fm.alternatingStrobeFrac < 0.008 && fm.multiFlipStrobeFrac < 0.015
                       && fm.meanPixelOsc < 2.2,
                       "Moving-audio Theme Exclusive zero-strobe " + tag
                       + " (meanOsc=" + std::to_string (fm.meanPixelOsc)
                       + ", altStrobe=" + std::to_string (fm.alternatingStrobeFrac)
                       + ", multiFlip=" + std::to_string (fm.multiFlipStrobeFrac) + ")");
            }
        }
    }

    // 11C) Steady-tone verification specifically for Classic Desktop (1) & Flip Phone (14) Linear:
    //      even in steady audio/silence, fixed screen matrices must have near-0.0 pixel diff!
    mod.setCellPx (1);
    mod.setScrollSpeed (60.0f);
    mod.setBounds (0, 0, 420, 210);
    mod.setContourMode (SpectrogramModule::ContourMode::Off);
    mod.setTimeWarp (0.0f);
    mod.setThemeExclusive (true);
    feedSteadyToneFrames (hub, mod, 460, sampleCounter, tickCounter);
    for (int skinIdx : { 1, 14, 0, 13, 15, 17 })
    {
        PinkXP::applySkinVariant (kAll18Themes[skinIdx].skin, kAll18Themes[skinIdx].variant);
        PinkXP::applyMatchingSkinPalette();
        feedSteadyToneFrames (hub, mod, 4, sampleCounter, tickCounter);

        std::vector<juce::Image> seq;
        seq.reserve (12);
        for (int f = 0; f < 12; ++f)
        {
            feedSteadyToneFrames (hub, mod, 1, sampleCounter, tickCounter);
            seq.push_back (mod.renderCpuImage());
        }
        const auto fm = analyzeTemporalFlicker (seq, mod.getPlotRect());
        check (fm.meanAbsDiff < 1.2 && fm.meanPixelOsc < 0.5 && fm.strobePixelFrac < 0.002,
               std::string ("Steady-tone rock-solid matrix ") + kAll18Themes[skinIdx].title
               + " [Linear] (meanDiff=" + std::to_string (fm.meanAbsDiff)
               + ", meanOsc=" + std::to_string (fm.meanPixelOsc)
               + ", strobeFrac=" + std::to_string (fm.strobePixelFrac) + ")");
    }
}

// ---- Test 12: All 18 Theme Exclusive Spectrogram Styles Distinct, Non-Empty, Finite ----
void testAll18ThemeExclusiveStyles()
{
    AnalyserHub hub;
    hub.prepare (48000.0, 800);

    TestSpectrogram mod (hub);
    mod.setVisible (true);
    mod.setBounds (0, 0, 320, 152);
    mod.setShowLabels (true);
    mod.setShowGrid (true);
    mod.setTimeWarp (0.0f);
    mod.setContourMode (SpectrogramModule::ContourMode::Off);
    mod.setThemeExclusive (true);
    mod.setGlHostAvailable (false);

    juce::uint64 sampleCounter = 0;
    juce::uint64 tickCounter   = 0;
    feedRichMusicalFrames (hub, mod, 340, sampleCounter, tickCounter);

    std::array<juce::Image, 18> renders;
    const auto plot = mod.getPlotRect();

    for (int i = 0; i < 18; ++i)
    {
        PinkXP::applySkinVariant (kAll18Themes[i].skin, kAll18Themes[i].variant);
        PinkXP::applyMatchingSkinPalette();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        check (y2k::exclusive::index() == i,
               std::string ("Theme exclusive index matches ") + kAll18Themes[i].title);

        mod.setBounds (0, 0, 320, 152);
        renders[(size_t) i] = mod.renderCpuImage();

        // Count unique colors & verify rich non-empty contrast inside plot
        std::unordered_set<juce::uint32> uniqueCols;
        double minL = 255.0, maxL = 0.0;
        for (int y = plot.getY(); y < plot.getBottom(); y += 2)
        {
            for (int x = plot.getX(); x < plot.getRight(); x += 2)
            {
                const auto c = renders[(size_t) i].getPixelAt (x, y);
                uniqueCols.insert (c.getARGB());
                const double l = 0.2126 * c.getRed() + 0.7152 * c.getGreen() + 0.0722 * c.getBlue();
                minL = std::min (minL, l);
                maxL = std::max (maxL, l);
            }
        }
        const double lumaRange = maxL - minL;
        check (uniqueCols.size() >= 12 && lumaRange >= 32.0,
               std::string ("Theme ") + kAll18Themes[i].title + " renders non-empty rich visual (colors="
               + std::to_string (uniqueCols.size()) + ", lumaRange=" + std::to_string (lumaRange) + ")");

        // Verify GL texture snapshot builds validly & all vertices are finite
        mod.setGlHostAvailable (true);
        mod.forceBuildGlSnapshot();
        const auto vs = mod.getGlSnapshot();
        bool glFinite = (vs != nullptr && vs->texW > 0 && vs->texH > 0);
        if (vs != nullptr)
        {
            for (float v : vs->vertices)
                if (! std::isfinite (v)) { glFinite = false; break; }
        }
        check (glFinite, std::string ("Theme ") + kAll18Themes[i].title + " GL snapshot finite & non-empty");
        mod.setGlHostAvailable (false);

        // Verify chroma-key / transparent backdrop does not crash
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        (void) mod.renderCpuImage();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        (void) mod.renderCpuImage();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }

    // Verify all 18*17/2 = 153 theme pairs are visually distinct
    int indistinctPairs = 0;
    double minPairDiff = 1e9;
    std::string closestPair;
    for (int i = 0; i < 18; ++i)
    {
        for (int j = i + 1; j < 18; ++j)
        {
            const double diff = computeMeanAbsPixelDiff (renders[(size_t) i], renders[(size_t) j], plot);
            if (diff < minPairDiff)
            {
                minPairDiff = diff;
                closestPair = std::string (kAll18Themes[i].title) + " vs " + kAll18Themes[j].title;
            }
            if (diff < 3.5)
                ++indistinctPairs;
        }
    }
    check (indistinctPairs == 0,
           "All 153 pairs of 18 Theme Exclusive spectrograms are distinct (indistinct="
           + std::to_string (indistinctPairs) + ", minDiff=" + std::to_string (minPairDiff)
           + " [" + closestPair + "])");
}

// ---- Visual QA Contact Sheets (--render-v390-spec <outDir>) ----
void writePngFile (const juce::Image& img, const juce::File& file, const char* tag)
{
    file.getParentDirectory().createDirectory();
    juce::FileOutputStream os (file);
    if (os.openedOk())
    {
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (img, os);
        std::printf ("%s: %s\n", tag, file.getFullPathName().toRawUTF8());
    }
    else
    {
        std::fprintf (stderr, "ERROR: Failed to open output PNG: %s\n", file.getFullPathName().toRawUTF8());
    }
}

void renderV390SpecSheets (const juce::File& outDir)
{
    outDir.createDirectory();

    // 1) 18-Theme Exclusive Contact Sheet: spectrogram_exclusive_18.png
    {
        AnalyserHub hub;
        hub.prepare (48000.0, 800);

        constexpr int cellW  = 420;
        constexpr int cellH  = 172;
        constexpr int labelH = 22;
        constexpr int pad    = 14;
        constexpr int colsN  = 3;
        constexpr int rowsN  = 6;

        TestSpectrogram mod (hub);
        mod.setVisible (true);
        mod.setBounds (0, 0, cellW, cellH);
        mod.setShowLabels (true);
        mod.setShowGrid (true);
        mod.setScrollSpeed (60.0f);
        mod.setContourMode (SpectrogramModule::ContourMode::Off);
        mod.setTimeWarp (0.0f);
        mod.setThemeExclusive (true);
        mod.setGlHostAvailable (false);

        juce::uint64 sampleCounter = 0;
        juce::uint64 tickCounter   = 0;
        feedRichMusicalFrames (hub, mod, 440, sampleCounter, tickCounter);

        const int sheetW = pad + colsN * (cellW + pad);
        const int sheetH = pad + rowsN * (cellH + labelH + pad);
        juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
        juce::Graphics sg (sheet);
        sg.fillAll (juce::Colour (0xff0d0f15));
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        for (int i = 0; i < 18; ++i)
        {
            const int c = i % colsN;
            const int r = i / colsN;
            const int x = pad + c * (cellW + pad);
            const int y = pad + r * (cellH + labelH + pad);

            PinkXP::applySkinVariant (kAll18Themes[i].skin, kAll18Themes[i].variant);
            PinkXP::applyMatchingSkinPalette();
            mod.setBounds (0, 0, cellW, cellH);
            const auto cellImg = mod.renderCpuImage();

            sg.setColour (juce::Colour (0xffeef2fa));
            sg.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            sg.drawText (kAll18Themes[i].title, x, y, cellW, labelH - 2, juce::Justification::centredLeft);

            const auto cb = mod.getContentBounds();
            sg.drawImage (cellImg, x, y + labelH, cellW, cellH,
                          cb.getX(), cb.getY(), cb.getWidth(), cb.getHeight());
            sg.setColour (juce::Colour (0xff2c3345));
            sg.drawRect (x, y + labelH, cellW, cellH, 1);
        }

        writePngFile (sheet, outDir.getChildFile ("spectrogram_exclusive_18.png"), "SPEC_EXCLUSIVE_18_WRITTEN");
    }

    // 2) Contour + Fisheye Multi-Frame Stability Strip: spectrogram_contour_fisheye.png
    {
        PinkXP::applySkinVariant (PinkXP::SkinId::neon, 0);
        PinkXP::applyMatchingSkinPalette();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        AnalyserHub hub;
        hub.prepare (48000.0, 800);

        constexpr int cellW  = 290;
        constexpr int cellH  = 136;
        constexpr int labelH = 22;
        constexpr int pad    = 12;
        constexpr int numFrames = 4;

        struct StripRow
        {
            const char* name;
            SpectrogramModule::ContourMode mode;
            bool themeEx;
            PinkXP::SkinId skin;
            int variant;
        };
        const StripRow stripRows[] = {
            { "Contour Lines + Fisheye 70% (Steady)",     SpectrogramModule::ContourMode::ContourLines,  false, PinkXP::SkinId::neon,        0 },
            { "Topo Dither + Fisheye 70% (Steady)",       SpectrogramModule::ContourMode::TopoDither,    false, PinkXP::SkinId::pixelClassic,0 },
            { "Topo Dither + Exclusive + Fisheye 70%",    SpectrogramModule::ContourMode::TopoDither,    true,  PinkXP::SkinId::pixelClassic,0 },
            { "Terraced + Fisheye 70% (Steady)",          SpectrogramModule::ContourMode::Terraced,      false, PinkXP::SkinId::chrome,      1 },
            { "Zebra Exposure + Fisheye 70% (Steady)",    SpectrogramModule::ContourMode::ZebraExposure, false, PinkXP::SkinId::miniDV,      0 }
        };
        constexpr int numRows = (int) std::size (stripRows);

        TestSpectrogram mod (hub);
        mod.setVisible (true);
        mod.setBounds (0, 0, cellW, cellH);
        mod.setShowLabels (false);
        mod.setShowGrid (false);
        mod.setScrollSpeed (60.0f);
        mod.setContourLevels (4);
        mod.setTimeWarp (70.0f);
        mod.setGlHostAvailable (false);

        juce::uint64 sampleCounter = 0;
        juce::uint64 tickCounter   = 0;
        mod.setContourMode (SpectrogramModule::ContourMode::ContourLines);
        feedSteadyToneFrames (hub, mod, 320, sampleCounter, tickCounter);

        const int sheetW = pad + numFrames * (cellW + pad);
        const int sheetH = pad + 26 + numRows * (cellH + labelH + pad);
        juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
        juce::Graphics sg (sheet);
        sg.fillAll (juce::Colour (0xff0c0e14));

        sg.setColour (juce::Colour (0xffffffff));
        sg.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        sg.drawText ("Contour + Fisheye 70% Consecutive Frame Stability Strip (T+0 .. T+3, zero 2-state flicker)",
                     pad, pad, sheetW - 2 * pad, 22, juce::Justification::centredLeft);

        const auto plot = mod.getPlotRect();

        for (int r = 0; r < numRows; ++r)
        {
            const auto& rowSpec = stripRows[r];
            PinkXP::applySkinVariant (rowSpec.skin, rowSpec.variant);
            PinkXP::applyMatchingSkinPalette();
            mod.setThemeExclusive (rowSpec.themeEx);
            mod.setContourMode (rowSpec.mode);
            feedSteadyToneFrames (hub, mod, 4, sampleCounter, tickCounter);

            double prevL = -1.0;
            const int y = pad + 26 + r * (cellH + labelH + pad);
            for (int f = 0; f < numFrames; ++f)
            {
                feedSteadyToneFrames (hub, mod, 1, sampleCounter, tickCounter);
                const auto img = mod.renderCpuImage();
                const double luma = computeMeanLuma (img, plot);
                const double dL = (prevL >= 0.0) ? std::fabs (luma - prevL) : 0.0;
                prevL = luma;

                const int x = pad + f * (cellW + pad);
                sg.setColour (juce::Colour (0xffdce4f5));
                sg.setFont (juce::FontOptions (11.5f, juce::Font::bold));
                char hdr[160];
                if (f == 0)
                    std::snprintf (hdr, sizeof (hdr), "%s | T+0  L=%.2f", rowSpec.name, luma);
                else
                    std::snprintf (hdr, sizeof (hdr), "Frame T+%d  |  L=%.2f  (dL=%.3f)", f, luma, dL);
                sg.drawText (hdr, x, y, cellW, labelH - 2, juce::Justification::centredLeft);

                const auto cb = mod.getContentBounds();
                sg.drawImage (img, x, y + labelH, cellW, cellH,
                              cb.getX(), cb.getY(), cb.getWidth(), cb.getHeight());
                sg.setColour (juce::Colour (0xff2b3346));
                sg.drawRect (x, y + labelH, cellW, cellH, 1);
            }
        }

        writePngFile (sheet, outDir.getChildFile ("spectrogram_contour_fisheye.png"), "SPEC_CONTOUR_FISHEYE_WRITTEN");
    }

    // 3) Real Moving-Audio Consecutive Frame + Temporal Diff Audit Sheet: spectrogram_flicker_audit.png
    {
        AnalyserHub hub;
        hub.prepare (48000.0, 800);

        constexpr int modW      = 420;
        constexpr int modH      = 210;
        constexpr int cellW     = 310;
        constexpr int cellH     = 155;
        constexpr int labelH    = 24;
        constexpr int pad       = 12;
        constexpr int dispCols  = 5; // T+0, T+1, T+2, T+3, Temporal Flicker Heatmap (8x)

        struct AuditRow
        {
            const char* name;
            SpectrogramModule::ContourMode mode;
            bool themeEx;
            float warpPct;
            PinkXP::SkinId skin;
            int variant;
            bool leftEdgeZoom;
        };
        const AuditRow auditRows[] = {
            { "TopoDither [Linear, Moving Beats+Sweep]",           SpectrogramModule::ContourMode::TopoDither,   false,  0.0f, PinkXP::SkinId::pixelClassic, 0, false },
            { "ContourLines [Fisheye 70% Left-25% 3x Zoom]",       SpectrogramModule::ContourMode::ContourLines, false, 70.0f, PinkXP::SkinId::neon,         0, true  },
            { "Classic Desktop Win95 [Linear, Moving Beats+Sweep]",SpectrogramModule::ContourMode::Off,          true,   0.0f, PinkXP::SkinId::pinkXP,       0, false },
            { "Flip Phone LCD [Linear, Moving Beats+Sweep]",       SpectrogramModule::ContourMode::Off,          true,   0.0f, PinkXP::SkinId::flipPhone,    0, false },
            { "TopoDither [Fisheye 70%, Moving Beats+Sweep]",      SpectrogramModule::ContourMode::TopoDither,   false, 70.0f, PinkXP::SkinId::pixelClassic, 0, false }
        };
        constexpr int numRows = (int) std::size (auditRows);

        TestSpectrogram mod (hub);
        mod.setVisible (true);
        mod.setBounds (0, 0, modW, modH);
        mod.setShowLabels (false);
        mod.setShowGrid (false);
        mod.setScrollSpeed (60.0f);
        mod.setContourLevels (4);
        mod.setGlHostAvailable (false);

        juce::uint64 sampleCounter = 0;
        juce::uint64 tickCounter   = 0;
        feedRichMusicalFrames (hub, mod, 440, sampleCounter, tickCounter);

        const int sheetW = pad + dispCols * (cellW + pad);
        const int sheetH = pad + 30 + numRows * (cellH + labelH + pad);
        juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
        juce::Graphics sg (sheet);
        sg.fillAll (juce::Colour (0xff0b0d13));
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        sg.setColour (juce::Colour (0xffffffff));
        sg.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        sg.drawText ("Spectrogram Real Moving-Audio Flicker Audit (T+0..T+3 + 8x Temporal Flicker Heatmap | Black = Zero Flicker)",
                     pad, pad, sheetW - 2 * pad, 24, juce::Justification::centredLeft);

        const auto plot = mod.getPlotRect();
        const auto left25 = plot.withWidth (std::max (24, plot.getWidth() / 4));

        for (int r = 0; r < numRows; ++r)
        {
            const auto& spec = auditRows[r];
            PinkXP::applySkinVariant (spec.skin, spec.variant);
            PinkXP::applyMatchingSkinPalette();
            mod.setThemeExclusive (spec.themeEx);
            mod.setContourMode (spec.mode);
            mod.setTimeWarp (spec.warpPct);
            feedRichMusicalFrames (hub, mod, 4, sampleCounter, tickCounter);

            constexpr int kAuditFrames = 10;
            std::vector<juce::Image> seq;
            seq.reserve (kAuditFrames);
            for (int f = 0; f < kAuditFrames; ++f)
            {
                feedRichMusicalFrames (hub, mod, 1, sampleCounter, tickCounter);
                seq.push_back (mod.renderCpuImage());
            }

            const auto evalRect = spec.leftEdgeZoom ? left25 : plot;
            const auto fm = analyzeTemporalFlicker (seq, evalRect);
            const auto heatmap = buildTemporalHeatmap (seq, evalRect, spec.leftEdgeZoom);
            const int y = pad + 30 + r * (cellH + labelH + pad);

            for (int c = 0; c < dispCols; ++c)
            {
                const int x = pad + c * (cellW + pad);
                sg.setColour (c == dispCols - 1 ? juce::Colour (0xffffd37a) : juce::Colour (0xffdce4f5));
                sg.setFont (juce::FontOptions (11.0f, juce::Font::bold));

                char hdr[200];
                if (c == 0)
                    std::snprintf (hdr, sizeof (hdr), "%s | T+0", spec.name);
                else if (c < 4)
                    std::snprintf (hdr, sizeof (hdr), "Scrolling Frame T+%d", c);
                else
                    std::snprintf (hdr, sizeof (hdr), "8x %s | osc=%.2f alt=%.2f%%",
                                   spec.leftEdgeZoom ? "LeftDiff" : "OscMap",
                                   fm.meanPixelOsc,
                                   fm.alternatingStrobeFrac * 100.0);

                sg.drawText (hdr, x, y, cellW, labelH - 2, juce::Justification::centredLeft);

                if (c < 4)
                {
                    sg.setImageResamplingQuality (spec.leftEdgeZoom ? juce::Graphics::lowResamplingQuality
                                                                    : juce::Graphics::mediumResamplingQuality);
                    sg.drawImage (seq[(size_t) c], x, y + labelH, cellW, cellH,
                                  evalRect.getX(), evalRect.getY(), evalRect.getWidth(), evalRect.getHeight());
                }
                else
                {
                    sg.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                    sg.drawImage (heatmap, x, y + labelH, cellW, cellH,
                                  0, 0, heatmap.getWidth(), heatmap.getHeight());
                }

                sg.setColour (c == dispCols - 1 ? juce::Colour (0xff5c4b28) : juce::Colour (0xff2b3346));
                sg.drawRect (x, y + labelH, cellW, cellH, 1);
            }
        }

        writePngFile (sheet, outDir.getChildFile ("spectrogram_flicker_audit.png"), "SPEC_FLICKER_AUDIT_WRITTEN");
    }
}

} // namespace

int main (int argc, char** argv)
{
    y2k::test::ScopedTestGui initialise;
    PinkXP::ThemeLibrary::instance().setLibraryFile (
        juce::File::getCurrentWorkingDirectory().getChildFile ("multires-spectrogram-test.themeLibrary.xml"));

    if (argc >= 3 && std::strcmp (argv[1], "--render-v390-spec") == 0)
    {
        renderV390SpecSheets (juce::File (argv[2]));
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        return 0;
    }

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
    testContourAntiFlicker();
    testAll18ThemeExclusiveStyles();

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    if (gFailures > 0)
    {
        std::cerr << "\nFAILED: " << gFailures << " check(s) failed.\n";
        return 1;
    }
    std::cout << "\nALL MultiResSpectrogramEngine + SpectrogramModule TESTS PASSED!\n";
    return 0;
}
