#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "source/analysis/music/RealFft.h"

// ==========================================================
// HarmonicPitchEngine -- Pure C++17 Polyphonic Harmonic Pitch,
// Chord & Sub-Cent Tuner Analysis Engine
//
// Designed for UI-thread execution fed by AnalyserHub's continuous
// oscilloscope stream (independent of toolbar FFT Size):
//   1. Continuous 16384-sample mono ring buffer
//   2. 8192-sample 4-term Blackman-Harris window (-92 dB sidelobes)
//      zero-padded 2x to 16384-pt RealFft (~2.69 Hz/bin @ 44.1 kHz)
//   3. Sparse local-maximum peak picking with log-magnitude parabolic
//      sub-bin frequency interpolation & local noise-floor prominence gate
//   4. Time-domain YIN CMNDF sub-bass / monophonic pitch tracker (4096-sample
//      low-latency window, resolves 27.5 Hz..500 Hz to < 1 cent)
//   5. Klapuri-style Iterative Polyphonic Harmonic Matching Pursuit:
//      - Scores candidate fundamentals across h = 1..8 harmonics with
//        anti-subharmonic odd/even coverage gating
//      - Extracts up to 6 simultaneous notes
//      - Subtracts each detected note's harmonic series (h = 1..10, accounting
//        for piano inharmonicity & saturated bass odd harmonics) so single
//        notes never leak octave/fifth/third ghost keys
//   6. Active-note-driven 12-tone Chroma + Chord template matcher (requires
//      >= 2 distinct pitch classes before claiming a chord; single notes
//      report cleanly as a single note, never a hallucinated triad/power chord)
// ==========================================================
namespace y2k::harmonic
{

constexpr int   kMinMidi      = 21;  // A0 (27.50 Hz)
constexpr int   kMaxMidi      = 96;  // C7 (2093.00 Hz)
constexpr int   kNumNotes     = kMaxMidi - kMinMidi + 1; // 76 semitones
constexpr int   kRingCapacity = 16384;
constexpr int   kRingMask     = kRingCapacity - 1;
constexpr int   kWindowSize   = 8192;
constexpr int   kFftSize      = 16384;
constexpr int   kYinWindow    = 4096;
constexpr int   kMaxPolyNotes = 6;

inline float midiToFreq (float midi) noexcept
{
    return 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f);
}

inline float freqToMidi (float hz) noexcept
{
    if (hz <= 1.0f) return 0.0f;
    return 69.0f + 12.0f * std::log2 (hz / 440.0f);
}

inline const char* pitchClassName (int pc) noexcept
{
    static constexpr const char* kNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    return kNames[((pc % 12) + 12) % 12];
}

inline std::string midiToName (int midi)
{
    const int pc  = ((midi % 12) + 12) % 12;
    const int oct = (midi / 12) - 1;
    return std::string (pitchClassName (pc)) + std::to_string (oct);
}

struct DetectedNote
{
    int   midi       = 60;
    float freqHz     = 261.63f;
    float cents      = 0.0f;   // [-50, +50]
    float velocity01 = 0.0f;   // [0, 1] normalized relative/perceptual strength
    float salience   = 0.0f;
    int   harmonics  = 0;      // matched harmonic count
};

struct AnalysisOutput
{
    std::array<float, kNumNotes> noteEnergy {}; // Clean post-harmonic-subtraction [0..1]
    std::array<float, 12>        chroma {};     // Pitch-class energy [0..1]
    std::vector<DetectedNote>    activeNotes;

    // Dominant / tuner pitch
    bool  pitchValid         = false;
    int   dominantMidi       = 60;
    float dominantFreqHz     = 261.63f;
    float dominantCents      = 0.0f;
    float pitchConfidence    = 0.0f;
    float dominantConfidence = 0.0f; // alias kept identical to pitchConfidence

    // Musical chord (only set when >= 2 distinct pitch classes are active)
    std::string chordName;
    int         chordRootPc     = -1;
    float       chordConfidence = 0.0f;
    bool        isSingleNote    = false;

    float rmsDb = -120.0f;
};

enum class FftWindowMode : int
{
    multiRes   = 0, // 双窗多分辨率：低频 (<260 Hz) 8K->16K 保和弦根音分辨 + 中高频 (>=260 Hz) 2K->4K 4 倍瞬态敏捷
    fast4k     = 1, // 敏捷 4K->8K（~85 ms 窗）：适合快速旋律/独奏/人声滑音
    balanced8k = 2, // 均衡 8K->16K（~170 ms 窗）：经典复音和弦扒谱精度
    deep16k    = 3  // 超深 16K 全窗（~340 ms 窗）：极低频密集爵士/管弦和弦窄主瓣分离
};

struct AnalysisConfig
{
    float         sensitivity    = 1.0f;  // 0.4..2.4
    bool          harmonicReject = true;  // true = Klapuri harmonic subtraction; false = raw peak energy
    bool          polyphonic     = true;  // true = up to 6 notes; false = strict monophonic (best for 808/tuner)
    int           minMidi        = kMinMidi;
    int           maxMidi        = kMaxMidi;
    FftWindowMode fftWindow      = FftWindowMode::balanced8k;
};

class HarmonicPitchEngine
{
public:
    HarmonicPitchEngine()
    {
        prepare (44100.0);
    }

    void prepare (double newSampleRate)
    {
        const double clampedSr = (std::isfinite (newSampleRate) && newSampleRate >= 8000.0 && newSampleRate <= 384000.0)
                                     ? newSampleRate
                                     : 44100.0;
        if (prepared_ && std::abs (clampedSr - sampleRate) < 0.5)
            return;

        sampleRate = clampedSr;
        if (sampleRate > 256000.0)      decimationFactor = 8;
        else if (sampleRate > 128000.0) decimationFactor = 4;
        else if (sampleRate > 64000.0)  decimationFactor = 2;
        else                            decimationFactor = 1;

        analysisSampleRate = sampleRate / (double) decimationFactor;
        configureDecimationFilter();

        if (! prepared_)
        {
            fft.prepare (kFftSize);
            yinFft.prepare (kYinWindow);

            // Precompute 4-term Blackman-Harris window once (sample-rate independent)
            window.resize (kWindowSize);
            double wSum = 0.0;
            constexpr double a0 = 0.35875;
            constexpr double a1 = 0.48829;
            constexpr double a2 = 0.14128;
            constexpr double a3 = 0.01168;
            constexpr double twoPi = 6.28318530717958647692;
            for (int i = 0; i < kWindowSize; ++i)
            {
                const double p = twoPi * (double) i / (double) (kWindowSize - 1);
                const double w = a0 - a1 * std::cos (p) + a2 * std::cos (2.0 * p) - a3 * std::cos (3.0 * p);
                window[(size_t) i] = (float) w;
                wSum += w;
            }
            // RealFft::magnitude scales by 2 / kFftSize; compensate for window coherent gain + 2x zero pad
            windowGainCorr = (wSum > 1e-6) ? (float) ((double) kFftSize / (2.0 * wSum)) : 1.0f;

            fftInput.assign (kFftSize, 0.0f);
            fftMag.assign ((size_t) fft.numBins(), 0.0f);
            yinBuf.assign (kYinWindow, 0.0f);
            yinA.assign (kYinWindow, 0.0f);
            yinCorr.assign (kYinWindow / 2 + 1, 0.0f);
            yinPrefixSq.assign (kYinWindow + 1, 0.0);
            yinDiff.assign (kYinWindow / 2, 0.0f);
            peaks.reserve (128);
            candidatesScratch.reserve (256);
            prepared_ = true;
        }
        reset();
    }

    void reset()
    {
        ring.fill (0.0f);
        ringWrite    = 0;
        totalPushed  = 0;
        decimPhase   = 0;
        decimStage1.reset();
        decimStage2.reset();
    }

    void pushMono (const float* samples, int count) noexcept
    {
        if (samples == nullptr || count <= 0)
            return;
        for (int i = 0; i < count; ++i)
            pushOneSample (samples[i]);
        totalPushed += (uint64_t) count;
    }

    void pushStereoAsMono (const float* left, const float* right, int count) noexcept
    {
        if (left == nullptr || right == nullptr || count <= 0)
            return;
        for (int i = 0; i < count; ++i)
        {
            const float l = sanitizeSample (left[i]);
            const float r = sanitizeSample (right[i]);
            pushOneSample (0.5f * (l + r));
        }
        totalPushed += (uint64_t) count;
    }

    uint64_t getTotalPushed() const noexcept { return totalPushed; }

    AnalysisOutput analyse (const AnalysisConfig& cfg)
    {
        AnalysisOutput out;
        out.activeNotes.reserve (kMaxPolyNotes);

        // 1. Copy latest primary window samples into zero-padded FFT buffer & compute RMS
        int primaryWinSize = kWindowSize; // 8192
        int primaryFftSize = kFftSize;    // 16384
        if (cfg.fftWindow == FftWindowMode::fast4k)
        {
            primaryWinSize = 4096;
            primaryFftSize = 16384; // 4x zero-padded into 16K RealFft for smooth sub-bin chord separation
        }
        else if (cfg.fftWindow == FftWindowMode::deep16k)
        {
            primaryWinSize = 16384;
            primaryFftSize = 16384;
        }

        const auto& primaryWin = getBlackmanHarrisWindow (primaryWinSize, primaryFftSize, primaryGainCorr_);

        double sumSqWindow = 0.0;
        double sumSqRecent = 0.0;
        constexpr int kRecentN = 2048;

        const int startPos = (ringWrite - primaryWinSize) & kRingMask;
        for (int i = 0; i < primaryWinSize; ++i)
        {
            const float s = ring[(size_t) ((startPos + i) & kRingMask)];
            fftInput[(size_t) i] = s * primaryWin[(size_t) i];
            sumSqWindow += (double) s * (double) s;
            if (i >= primaryWinSize - kRecentN)
                sumSqRecent += (double) s * (double) s;
        }
        if (primaryWinSize < primaryFftSize)
            std::fill (fftInput.begin() + primaryWinSize, fftInput.begin() + primaryFftSize, 0.0f);

        const float rmsWindow = (float) std::sqrt (sumSqWindow / (double) primaryWinSize);
        const float rmsRecent = (float) std::sqrt (sumSqRecent / (double) kRecentN);
        const float rmsEffRaw = std::max (rmsWindow, rmsRecent);
        const float rmsEff    = std::isfinite (rmsEffRaw) ? rmsEffRaw : 0.0f;
        out.rmsDb = 20.0f * std::log10 (std::max (1e-7f, rmsEff));
        if (! std::isfinite (out.rmsDb))
            out.rmsDb = -120.0f;

        // Silence gate (adaptive slightly by sensitivity, but keeps noise floor clean)
        const float silenceGateDb = -62.0f - (cfg.sensitivity - 1.0f) * 8.0f;
        if (out.rmsDb < silenceGateDb || rmsRecent < 1.5e-4f || ! std::isfinite (rmsRecent))
            return out;

        // 2. Run primary Blackman-Harris FFT (and agile 2K->4K high-register FFT in Multi-Res mode)
        auto& primaryFft = getFftEngine (primaryFftSize);
        primaryFft.magnitude (fftInput.data(), fftMag.data());
        const int numBins = primaryFft.numBins();
        const float binHz = (float) (analysisSampleRate / (double) primaryFftSize);

        for (int k = 0; k < numBins; ++k)
        {
            const float mv = fftMag[(size_t) k] * primaryGainCorr_;
            fftMag[(size_t) k] = std::isfinite (mv) ? mv : 0.0f;
        }

        float agileBinHz = binHz;
        int   agileBins  = 0;
        if (cfg.fftWindow == FftWindowMode::multiRes)
        {
            constexpr int kAgileWin = 2048;
            constexpr int kAgileFft = 8192; // 4x zero-padded 42ms agile window for accurate upper-solo sub-bin pitch
            float agileGain = 1.0f;
            const auto& agileWin = getBlackmanHarrisWindow (kAgileWin, kAgileFft, agileGain);
            fftInputAgile_.resize (kAgileFft, 0.0f);
            const int agStart = (ringWrite - kAgileWin) & kRingMask;
            for (int i = 0; i < kAgileWin; ++i)
                fftInputAgile_[(size_t) i] = ring[(size_t) ((agStart + i) & kRingMask)] * agileWin[(size_t) i];
            std::fill (fftInputAgile_.begin() + kAgileWin, fftInputAgile_.end(), 0.0f);

            auto& agFft = getFftEngine (kAgileFft);
            agileBins   = agFft.numBins();
            fftMagAgile_.resize ((size_t) agileBins);
            agFft.magnitude (fftInputAgile_.data(), fftMagAgile_.data());
            for (int k = 0; k < agileBins; ++k)
            {
                const float mv = fftMagAgile_[(size_t) k] * agileGain;
                fftMagAgile_[(size_t) k] = std::isfinite (mv) ? mv : 0.0f;
            }
            agileBinHz = (float) (analysisSampleRate / (double) kAgileFft);
        }

        // 3. Run fast time-domain YIN CMNDF on most recent kYinWindow samples (for sub-bass / mono precision)
        float yinFreqHz = 0.0f;
        float yinClarity = 0.0f;
        computeYin (yinFreqHz, yinClarity);

        // 4. Extract sparse local spectral peaks with log-parabolic sub-bin interpolation
        peaks.clear();
        const int minBin = std::max (2, (int) std::floor (24.0f / binHz));
        const int maxBin = std::min (numBins - 3, (int) std::ceil (6500.0f / binHz));

        float maxPeakAmp = 0.0f;
        for (int k = minBin; k <= maxBin; ++k)
            maxPeakAmp = std::max (maxPeakAmp, fftMag[(size_t) k]);
        if (cfg.fftWindow == FftWindowMode::multiRes && agileBins > 8)
        {
            const int agMin = std::max (2, (int) std::floor (240.0f / agileBinHz));
            const int agMax = std::min (agileBins - 3, (int) std::ceil (6500.0f / agileBinHz));
            for (int k = agMin; k <= agMax; ++k)
                maxPeakAmp = std::max (maxPeakAmp, fftMagAgile_[(size_t) k]);
        }

        const float absFloor = std::pow (10.0f, (-66.0f - (cfg.sensitivity - 1.0f) * 8.0f) / 20.0f);
        const float relFloor = maxPeakAmp * (0.012f / std::max (0.4f, cfg.sensitivity));
        const float peakGate = std::max (absFloor, relFloor);

        auto extractPeaksRange = [&] (const float* magArr, int totalBins, float bHz,
                                      int winSamples, int fftSamples,
                                      float fLoAccept, float fHiAccept,
                                      std::vector<SpectralPeak>& dstPeaks)
        {
            const int padRatio = std::max (1, fftSamples / std::max (1, winSamples));
            const bool wideMainlobe = (padRatio >= 4); // 4x zero-padded agile/fast windows have 2x wider mainlobe in bins
            const int bMin = std::max (2, (int) std::floor ((fLoAccept * 0.88f) / bHz));
            const int bMax = std::min (totalBins - 3, (int) std::ceil ((fHiAccept * 1.08f) / bHz));
            const int lowHzCutBin = std::max (8, (int) std::lround (115.0f / bHz));
            for (int k = bMin; k <= bMax; ++k)
            {
                const float m = magArr[k];
                if (m < peakGate)
                    continue;
                if (m <= magArr[k - 1] || m < magArr[k + 1])
                    continue;

                float nbrVals[64];
                int   nbrCnt = 0;
                const int innerSkip = wideMainlobe ? ((k < lowHzCutBin) ? 7 : 8)
                                                   : ((k < lowHzCutBin) ? 4 : 5);
                const int outerSpan = wideMainlobe ? ((k < lowHzCutBin) ? 20 : 24)
                                                   : ((k < lowHzCutBin) ? 12 : 16);
                for (int d = -outerSpan; d <= outerSpan; ++d)
                {
                    if (std::abs (d) < innerSkip) continue;
                    const int j = k + d;
                    if (j >= 1 && j < totalBins - 1 && nbrCnt < 64)
                    {
                        const float nv = magArr[j];
                        if (std::isfinite (nv))
                            nbrVals[nbrCnt++] = nv;
                    }
                }
                float localFloor = 0.0f;
                if (nbrCnt > 0)
                {
                    // Use 30th-percentile on wide-mainlobe fast windows so nearby chord tones do not self-mask
                    const int pctIdx = wideMainlobe ? ((nbrCnt * 3) / 10) : (nbrCnt / 2);
                    std::nth_element (nbrVals, nbrVals + pctIdx, nbrVals + nbrCnt);
                    localFloor = nbrVals[pctIdx];
                }
                const float prominenceRatio = m / std::max (1e-7f, localFloor);
                const float minProm = (k < lowHzCutBin) ? 3.5f : (wideMainlobe ? 4.2f : 4.8f);
                if (prominenceRatio < minProm)
                    continue;

                const float lm = std::log (std::max (1e-9f, magArr[k - 1]));
                const float l0 = std::log (std::max (1e-9f, m));
                const float lp = std::log (std::max (1e-9f, magArr[k + 1]));
                const float denom = lm - 2.0f * l0 + lp;
                float delta = 0.0f;
                if (std::abs (denom) > 1e-8f)
                    delta = std::clamp (0.5f * (lm - lp) / denom, -0.5f, 0.5f);

                const float fEst = ((float) k + delta) * bHz;
                const float aEst = std::exp (l0 - 0.25f * (lm - lp) * delta);

                if (fEst >= fLoAccept && fEst < fHiAccept
                    && std::isfinite (aEst) && std::isfinite (prominenceRatio))
                    dstPeaks.push_back ({ fEst, aEst, aEst, std::pow (aEst, 0.67f), prominenceRatio });
            }
        };

        // Always extract the full time-coherent primary spectrum first (preserves Cm, G7 & all mid-register chords!)
        extractPeaksRange (fftMag.data(), numBins, binHz, primaryWinSize, primaryFftSize, 25.5f, 6200.01f, peaks);

        if (cfg.fftWindow == FftWindowMode::multiRes && agileBins > 8)
        {
            constexpr float kSoloSplitHz = 440.0f; // A4+: agile 42ms solo tracking above dense bass/mid chord voicings
            agilePeaks_.clear();
            extractPeaksRange (fftMagAgile_.data(), agileBins, agileBinHz, 2048, 8192, 35.0f, 6200.01f, agilePeaks_);

            auto sampleEnvAt = [] (const float* magArr, int totalB, float bHz, float fHz, int halfSpanBins) noexcept -> float
            {
                if (! std::isfinite (fHz) || ! std::isfinite (bHz) || bHz <= 0.0f)
                    return 0.0f;
                const int c = std::clamp ((int) std::lround (fHz / bHz), 1, totalB - 2);
                const int lo = std::max (1, c - halfSpanBins);
                const int hi = std::min (totalB - 2, c + halfSpanBins);
                float pk = 0.0f;
                for (int i = lo; i <= hi; ++i)
                    pk = std::max (pk, magArr[i]);
                return pk;
            };

            // Detect any newly attacking low-register fundamentals (< 440 Hz) in the agile window so their upper
            // harmonics (>= 440 Hz) are never mistaken for standalone high-register ghost notes during bass transitions!
            float emergingLowF0[16];
            int   numEmergingLow = 0;
            if (yinClarity > 0.76f && yinFreqHz >= 32.0f && yinFreqHz < kSoloSplitHz)
            {
                const float agLow = sampleEnvAt (fftMagAgile_.data(), agileBins, agileBinHz, yinFreqHz, 6);
                const float prLow = sampleEnvAt (fftMag.data(),       numBins,   binHz,      yinFreqHz, 4);
                if (agLow > prLow * 1.45f && numEmergingLow < 16)
                    emergingLowF0[numEmergingLow++] = yinFreqHz;
            }
            for (const auto& ap : agilePeaks_)
            {
                if (ap.freqHz >= kSoloSplitHz)
                    break;
                const float prLow = sampleEnvAt (fftMag.data(), numBins, binHz, ap.freqHz, 4);
                if (ap.amp > prLow * 1.65f && numEmergingLow < 16)
                    emergingLowF0[numEmergingLow++] = ap.freqHz;
            }

            // 1. Fast release on upper-register solo peaks that have already ended in the 42ms agile window
            size_t writeIdx = 0;
            for (size_t i = 0; i < peaks.size(); ++i)
            {
                auto pk = peaks[i];
                if (pk.freqHz >= kSoloSplitHz)
                {
                    const float agEnv = sampleEnvAt (fftMagAgile_.data(), agileBins, agileBinHz, pk.freqHz, 6);
                    if (agEnv < pk.amp * 0.36f)
                    {
                        pk.amp          = agEnv;
                        pk.residual     = agEnv;
                        pk.compResidual = (agEnv > 0.0f) ? std::pow (agEnv, 0.67f) : 0.0f;
                        if (pk.amp < peakGate)
                            continue;
                    }
                }
                peaks[writeIdx++] = pk;
            }
            peaks.resize (writeIdx);

            // 2. Fast attack injection for genuinely new upper-register solo notes & their harmonics (>= 440 Hz)
            for (const auto& ap : agilePeaks_)
            {
                if (ap.freqHz < kSoloSplitHz)
                    continue;

                bool isEmergingBassOvertone = false;
                for (int ei = 0; ei < numEmergingLow; ++ei)
                {
                    const float ratio = ap.freqHz / emergingLowF0[ei];
                    const int   hNear = (int) std::lround (ratio);
                    if (hNear >= 2 && hNear <= 9 && std::fabs (ratio - (float) hNear) <= 0.032f * (float) hNear)
                    {
                        isEmergingBassOvertone = true;
                        break;
                    }
                }
                if (isEmergingBassOvertone)
                    continue;

                const float prEnv = sampleEnvAt (fftMag.data(), numBins, binHz, ap.freqHz, 4);
                if (ap.amp > prEnv * 1.60f)
                {
                    // Replace weak ramping primary peak if nearby, or insert fresh agile peak
                    bool merged = false;
                    for (auto& pk : peaks)
                    {
                        if (std::fabs (pk.freqHz - ap.freqHz) <= std::max (agileBinHz * 1.5f, ap.freqHz * 0.018f))
                        {
                            if (ap.amp > pk.amp)
                                pk = ap;
                            merged = true;
                            break;
                        }
                    }
                    if (! merged)
                        peaks.push_back (ap);
                }
            }

            if (peaks.size() > 1)
            {
                std::sort (peaks.begin(), peaks.end(),
                           [] (const SpectralPeak& a, const SpectralPeak& b) noexcept { return a.freqHz < b.freqHz; });
            }
        }

        if (peaks.empty())
            return out;

        // If harmonic rejection is disabled, fall back to direct peak-to-MIDI mapping
        if (! cfg.harmonicReject)
        {
            fillRawPeakMode (out, cfg, maxPeakAmp);
            return out;
        }

        // 5. Klapuri-Style Iterative Polyphonic Harmonic Matching Pursuit
        //    Keep residual peak amplitudes in `p.residual`.
        //    Candidate fundamentals come directly from observed peaks (and f/2, f/3
        //    only if multiple harmonics support a missing fundamental).
        const int maxIter = cfg.polyphonic ? kMaxPolyNotes : 1;
        const int loMidi  = std::clamp (cfg.minMidi, kMinMidi, kMaxMidi);
        const int hiMidi  = std::clamp (cfg.maxMidi, loMidi, kMaxMidi);

        float firstSalience = 0.0f;
        std::array<bool, kNumNotes> pickedMidi {};

        // Build candidate frequency list with precomputed MIDI bin (reusable scratch vector, zero heap alloc)
        auto& candidates = candidatesScratch;
        candidates.clear();
        auto addCand = [&] (float f0) noexcept
        {
            const int m = (int) std::lround (freqToMidi (f0));
            if (m >= loMidi && m <= hiMidi)
                candidates.push_back ({ f0, m });
        };

        if (yinClarity > 0.80f && yinFreqHz >= 26.5f && yinFreqHz <= 1200.0f)
            addCand (yinFreqHz);

        for (const auto& p : peaks)
        {
            if (p.freqHz >= 26.5f && p.freqHz <= 2150.0f)
                addCand (p.freqHz);
            // Missing-fundamental candidate (e.g. phone speaker bass where 2f0/3f0 exist without f0)
            if (p.freqHz >= 55.0f && p.freqHz <= 420.0f && p.amp >= maxPeakAmp * 0.25f)
                addCand (p.freqHz * 0.5f);
        }

        // Precomputed Klapuri harmonic weights & inharmonicity stretch factors (zero pow/sqrt in inner loop)
        static constexpr float kHarmWeight[9] = {
            0.0f, 1.35f,
            0.6070974f, 0.4533969f, 0.3685673f, 0.3138252f, 0.2752424f, 0.2463464f, 0.2237563f
        };
        static constexpr float kInharmLow[9] = {
            0.0f, 1.0000900f, 2.0007199f, 3.0024290f, 4.0057559f,
            5.0112374f, 6.0194085f, 7.0308018f, 8.0459479f
        };
        static constexpr float kInharmHigh[9] = {
            0.0f, 1.0000600f, 2.0004799f, 3.0016196f, 4.0038382f,
            5.0074944f, 6.0129460f, 7.0205497f, 8.0306612f
        };
        const float minMatchRes = maxPeakAmp * 0.008f;

        for (int iter = 0; iter < maxIter; ++iter)
        {
            float bestSalience = 0.0f;
            float bestF0       = 0.0f;
            float bestFundAmp  = 0.0f;
            int   bestMidi     = -1;
            int   bestHarmCnt  = 0;

            for (const auto& cand : candidates)
            {
                const float candF0 = cand.f0;
                const int   m      = cand.midi;
                if (pickedMidi[(size_t) (m - kMinMidi)])
                    continue;

                // Score harmonics h = 1..8 against residual peaks
                float sumWeight   = 0.0f;
                float fundRes     = 0.0f;
                float fundProm    = 0.0f;
                float oddEnergy   = 0.0f;
                float evenEnergy  = 0.0f;
                float maxHarmAmp  = 0.0f;
                int   harmCount   = 0;
                int   oddCount    = 0;
                double f0Num      = 0.0;
                double f0Den      = 0.0;

                const float* inharmLut = (candF0 < 180.0f) ? kInharmLow : kInharmHigh;

                for (int h = 1; h <= 8; ++h)
                {
                    const float targetF = candF0 * inharmLut[h];
                    if (targetF > 6100.0f)
                        break;

                    // Tolerance in frequency: ~±38 cents (~2.2%), slightly wider for low bass bins
                    const float relTol   = (targetF < 80.0f) ? 0.030f : (0.022f + 0.0015f * (float) h);
                    const float refBinHz = (cfg.fftWindow == FftWindowMode::multiRes && targetF >= 440.0f)
                                               ? agileBinHz
                                               : binHz;
                    const float tolHz    = std::max (refBinHz * 0.85f, targetF * relTol);

                    // Binary-search sorted peaks (O(log P) instead of O(P) linear scan)
                    const float loF = targetF - tolHz;
                    const float hiF = targetF + tolHz;
                    auto it = std::lower_bound (peaks.begin(), peaks.end(), loF,
                                                [] (const SpectralPeak& pk, float f) noexcept { return pk.freqHz < f; });

                    float matchedRes  = 0.0f;
                    float matchedComp = 0.0f;
                    float matchedF    = targetF;
                    float matchedProm = 0.0f;
                    for (; it != peaks.end() && it->freqHz <= hiF; ++it)
                    {
                        if (it->residual > matchedRes)
                        {
                            matchedRes  = it->residual;
                            matchedComp = it->compResidual;
                            matchedF    = it->freqHz;
                            matchedProm = it->prominence;
                        }
                    }

                    if (matchedRes > minMatchRes)
                    {
                        // Sub-linear perceptual compression (Klapuri gamma = 0.67, cached per peak -> 0 inner-loop std::pow)
                        const float comp = matchedComp;
                        const float hw   = kHarmWeight[h];
                        sumWeight += comp * hw;
                        ++harmCount;
                        maxHarmAmp = std::max (maxHarmAmp, matchedRes);
                        if (h == 1) { fundRes = matchedRes; fundProm = matchedProm; }
                        if ((h & 1) != 0)
                        {
                            oddEnergy += comp;
                            if (h >= 3) ++oddCount;
                        }
                        else
                        {
                            evenEnergy += comp;
                        }

                        // Weighted harmonic refinement of f0 (first 4 partials are cleanest)
                        if (h <= 4)
                        {
                            const double rw = (double) matchedRes * (h == 1 ? 1.5 : 1.0);
                            f0Num += rw * ((double) matchedF / (double) h);
                            f0Den += rw;
                        }
                    }
                }

                // ANTI-SUBHARMONIC & TONALITY GATE:
                // Reject f0/2 hallucinations and isolated broadband noise spikes!
                const bool hasFundamental = (fundRes >= maxPeakAmp * 0.025f && fundRes >= maxHarmAmp * 0.14f);
                if (! hasFundamental)
                {
                    if (oddCount < 2 || oddEnergy < evenEnergy * 0.42f || harmCount < 4)
                        continue;
                    sumWeight *= 0.96f;
                }
                else
                {
                    // Single isolated peak with no overtones must be genuinely tonal (high prominence or YIN clarity)
                    if (harmCount == 1 && fundProm < 7.5f && yinClarity < 0.72f)
                        continue;
                    if (harmCount >= 2)
                        sumWeight *= 1.12f;
                }

                // Mild reinforcement when YIN confirms this exact sub-bass / monophonic fundamental
                // (especially decisive for missing-fundamental bass where 2f..6f + YIN all agree on f0)
                if (iter == 0 && yinClarity > 0.74f && yinFreqHz > 25.0f)
                {
                    const float centsDiff = std::abs (1200.0f * std::log2 (candF0 / yinFreqHz));
                    if (centsDiff < 50.0f)
                        sumWeight *= (! hasFundamental && yinClarity > 0.85f) ? 1.85f
                                                                              : (1.0f + 0.28f * yinClarity);
                }

                // Prefer true fundamental over upper octave when salience is within a small margin
                if (sumWeight > bestSalience)
                {
                    bestSalience = sumWeight;
                    bestF0       = (f0Den > 1e-9) ? (float) (f0Num / f0Den) : candF0;
                    bestFundAmp  = std::max (fundRes, maxHarmAmp * 0.45f);
                    bestMidi     = (int) std::lround (freqToMidi (bestF0));
                    bestHarmCnt  = harmCount;
                }
            }

            if (bestMidi < loMidi || bestMidi > hiMidi || bestSalience <= 0.0f)
                break;

            if (iter == 0)
                firstSalience = bestSalience;

            // Polyphonic stopping criterion: must be meaningful relative to dominant note
            const float relStop = 0.26f / std::clamp (cfg.sensitivity, 0.5f, 2.0f);
            if (iter > 0 && bestSalience < firstSalience * relStop)
                break;

            // For monophonic/sub-bass YIN lock: if iter==0 and YIN has solid clarity on same note region,
            // use YIN's lower-latency 4096-sample frequency for rock-solid < 1 cent 808/vocal tuning!
            if (iter == 0 && yinClarity > 0.76f && yinFreqHz > 25.0f)
            {
                const float centsDiff = std::abs (1200.0f * std::log2 (bestF0 / yinFreqHz));
                if (centsDiff < 75.0f && (bestF0 < 220.0f || ! cfg.polyphonic))
                {
                    bestF0   = yinFreqHz;
                    bestMidi = (int) std::lround (freqToMidi (bestF0));
                }
            }

            if (bestMidi < loMidi || bestMidi > hiMidi)
                break;

            const float exactMidi = freqToMidi (bestF0);
            const float cents     = std::clamp ((exactMidi - (float) bestMidi) * 100.0f, -50.0f, 50.0f);

            // Normalized perceptual velocity [0..1]
            const float ampDb  = 20.0f * std::log10 (std::max (1e-6f, bestFundAmp));
            const float absVel = std::clamp ((ampDb + 58.0f) / 48.0f, 0.0f, 1.0f);
            const float relVel = (firstSalience > 1e-6f) ? std::clamp (bestSalience / firstSalience, 0.0f, 1.0f) : 1.0f;
            const float vel01  = std::clamp (absVel * (0.45f + 0.55f * relVel) * std::sqrt (cfg.sensitivity), 0.0f, 1.0f);

            if (vel01 < 0.08f)
                break;

            pickedMidi[(size_t) (bestMidi - kMinMidi)] = true;
            out.activeNotes.push_back ({ bestMidi, bestF0, cents, vel01, bestSalience, bestHarmCnt });
            out.noteEnergy[(size_t) (bestMidi - kMinMidi)] = std::max (out.noteEnergy[(size_t) (bestMidi - kMinMidi)], vel01);

            // HARMONIC SERIES SUBTRACTION (h = 1..10)
            // Explains and removes the detected note's own overtones from residual peaks
            // while preserving louder independent polyphonic notes (e.g. intentional octave C4+C5).
            static constexpr float kSubInharmLow[11] = {
                0.0f, 1.0000900f, 2.0007199f, 3.0024290f, 4.0057559f, 5.0112374f,
                6.0194085f, 7.0308018f, 8.0459479f, 9.0653632f, 10.0895986f
            };
            static constexpr float kSubInharmHigh[11] = {
                0.0f, 1.0000600f, 2.0004799f, 3.0016196f, 4.0038382f, 5.0074944f,
                6.0129460f, 7.0205497f, 8.0306612f, 9.0436055f, 10.0598211f
            };
            const float* subInharm = (bestF0 < 180.0f) ? kSubInharmLow : kSubInharmHigh;
            const bool   isLowBass = (bestF0 < 110.0f);

            for (int h = 1; h <= 10; ++h)
            {
                const float targetF = bestF0 * subInharm[h];
                if (targetF > 6200.0f)
                    break;

                // Slightly wider cancellation tolerance (±45 cents) to fully clear piano stretch/vibrato overtones
                const float relTol = (targetF < 90.0f) ? 0.036f : (0.028f + 0.002f * (float) h);
                const float tolHz  = std::max (binHz * 1.1f, targetF * relTol);

                float capRatio = 1.0f;
                if (h == 1)      capRatio = 1.20f;
                else if (h == 2) capRatio = 0.85f;
                else if (h == 3) capRatio = isLowBass ? 0.90f : 0.65f;
                else if (h == 4) capRatio = 0.52f;
                else if (h == 5) capRatio = isLowBass ? 0.55f : 0.42f;
                else             capRatio = 0.36f;

                const float maxSub = bestFundAmp * capRatio;
                const float loF    = targetF - tolHz;
                const float hiF    = targetF + tolHz;
                auto it = std::lower_bound (peaks.begin(), peaks.end(), loF,
                                            [] (const SpectralPeak& pk, float f) noexcept { return pk.freqHz < f; });

                for (; it != peaks.end() && it->freqHz <= hiF; ++it)
                {
                    if (it->residual <= 0.0f)
                        continue;
                    if (h == 1 || it->residual <= maxSub)
                    {
                        it->residual     = 0.0f;
                        it->compResidual = 0.0f;
                    }
                    else
                    {
                        it->residual     = std::max (0.0f, it->residual - maxSub * 0.85f);
                        it->compResidual = (it->residual > 0.0f) ? std::pow (it->residual, 0.67f) : 0.0f;
                    }
                }
            }
        }

        // 6. Populate dominant pitch (strongest detected note) & clean 12-tone Chroma
        if (! out.activeNotes.empty())
        {
            const auto& top = out.activeNotes.front();
            out.pitchValid      = true;
            out.dominantMidi    = top.midi;
            out.dominantFreqHz  = top.freqHz;
            out.dominantCents   = top.cents;
            out.pitchConfidence    = std::clamp (top.velocity01, 0.0f, 1.0f);
            out.dominantConfidence = out.pitchConfidence;

            int distinctPcs = 0;
            std::array<bool, 12> pcPresent {};
            for (const auto& n : out.activeNotes)
            {
                const int pc = ((n.midi % 12) + 12) % 12;
                out.chroma[(size_t) pc] = std::max (out.chroma[(size_t) pc], n.velocity01);
                if (! pcPresent[(size_t) pc] && n.velocity01 >= 0.18f)
                {
                    pcPresent[(size_t) pc] = true;
                    ++distinctPcs;
                }
            }

            // Normalize chroma for wheel display
            float cMax = 0.0f;
            for (float c : out.chroma) cMax = std::max (cMax, c);
            if (cMax > 1e-4f)
                for (float& c : out.chroma) c = std::clamp (c / cMax, 0.0f, 1.0f);

            // 7. Chord Recognition (ONLY when >= 2 distinct pitch classes exist!)
            if (distinctPcs == 1)
            {
                out.isSingleNote    = true;
                out.chordName       = midiToName (top.midi);
                out.chordRootPc     = ((top.midi % 12) + 12) % 12;
                out.chordConfidence = top.velocity01;
            }
            else if (distinctPcs >= 2)
            {
                detectChord (out);
            }
        }

        return out;
    }

private:
    struct SpectralPeak
    {
        float freqHz       = 0.0f;
        float amp          = 0.0f;
        float residual     = 0.0f;
        float compResidual = 0.0f;
        float prominence   = 0.0f;
    };

    struct CandidateF0
    {
        float f0   = 0.0f;
        int   midi = 0;
    };

    // Fast time-domain YIN CMNDF pitch detector on most recent kYinWindow samples
    // Covers ~27.5 Hz (A0) .. ~1100 Hz with sub-cent parabolic lag interpolation.
    void computeYin (float& outFreqHz, float& outClarity) noexcept
    {
        outFreqHz  = 0.0f;
        outClarity = 0.0f;

        const int halfW = kYinWindow / 2;
        const int startPos = (ringWrite - kYinWindow) & kRingMask;
        double mean = 0.0;
        for (int i = 0; i < kYinWindow; ++i)
        {
            const float s = ring[(size_t) ((startPos + i) & kRingMask)];
            yinBuf[(size_t) i] = s;
            mean += s;
        }
        mean /= (double) kYinWindow;
        double energy = 0.0;
        for (int i = 0; i < kYinWindow; ++i)
        {
            yinBuf[(size_t) i] -= (float) mean;
            energy += (double) yinBuf[(size_t) i] * (double) yinBuf[(size_t) i];
        }
        if (energy < 1e-6)
            return;

        // Lag bounds: 26 Hz .. 1100 Hz (in decimated analysisSampleRate domain)
        const int minTau = std::max (20, (int) std::floor (analysisSampleRate / 1100.0));
        const int maxTau = std::min (halfW - 2, (int) std::ceil (analysisSampleRate / 26.0));
        if (maxTau <= minTau + 4)
            return;

        // Exact stride-1 O(N log N) YIN difference function via FFT cross-correlation:
        //   d(tau) = sum_{j=0}^{W-1} (x[j] - x[j+tau])^2
        //          = E0 + (prefixSq[W + tau] - prefixSq[tau]) - 2 * corr[tau]
        // Mathematically identical to full stride-1 brute-force YIN, ~40-60x faster!
        yinPrefixSq[0] = 0.0;
        for (int i = 0; i < kYinWindow; ++i)
        {
            const double v = (double) yinBuf[(size_t) i];
            yinPrefixSq[(size_t) (i + 1)] = yinPrefixSq[(size_t) i] + v * v;
            yinA[(size_t) i] = (i < halfW) ? yinBuf[(size_t) i] : 0.0f;
        }
        const double e0 = yinPrefixSq[(size_t) halfW];
        yinFft.crossCorrelate (yinA.data(), yinBuf.data(), yinCorr.data(), maxTau + 1);

        yinDiff[0] = 1.0f;
        double runningSum = 0.0;
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            const double eTau = yinPrefixSq[(size_t) (halfW + tau)] - yinPrefixSq[(size_t) tau];
            const double d = std::max (0.0, e0 + eTau - 2.0 * (double) yinCorr[(size_t) tau]);
            runningSum += d;
            yinDiff[(size_t) tau] = (runningSum > 1e-12) ? (float) (d * (double) tau / runningSum) : 1.0f;
        }

        // Standard YIN absolute threshold search (pick FIRST deep dip below 0.10 to avoid
        // both octave-down errors AND false octave-up locks on missing-fundamental bass!)
        constexpr float kThreshold = 0.10f;
        int bestTau = -1;
        for (int tau = minTau; tau < maxTau; ++tau)
        {
            if (yinDiff[(size_t) tau] < kThreshold)
            {
                while (tau + 1 < maxTau && yinDiff[(size_t) (tau + 1)] < yinDiff[(size_t) tau])
                    ++tau;
                bestTau = tau;
                break;
            }
        }

        // Fallback: global minimum if slightly noisier
        if (bestTau < 0)
        {
            float minVal = 1.0f;
            for (int tau = minTau; tau < maxTau; ++tau)
            {
                if (yinDiff[(size_t) tau] < minVal)
                {
                    minVal  = yinDiff[(size_t) tau];
                    bestTau = tau;
                }
            }
            if (minVal > 0.30f)
                return;
        }

        // Full-sample (stride=1) refinement around bestTau ± 2 with lag deduplication cache (cuts 8 scans -> 5)
        int    cachedLags[9] {};
        double cachedDiffs[9] {};
        int    cachedCount = 0;

        auto exactDiffAt = [&] (int tau) noexcept -> double
        {
            for (int c = 0; c < cachedCount; ++c)
                if (cachedLags[c] == tau)
                    return cachedDiffs[c];

            const float* a = yinBuf.data();
            const float* b = yinBuf.data() + tau;
            double d = 0.0;
            int j = 0;
            for (; j + 3 < halfW; j += 4)
            {
                const float d0 = a[j]     - b[j];
                const float d1 = a[j + 1] - b[j + 1];
                const float d2 = a[j + 2] - b[j + 2];
                const float d3 = a[j + 3] - b[j + 3];
                d += (double) d0 * (double) d0;
                d += (double) d1 * (double) d1;
                d += (double) d2 * (double) d2;
                d += (double) d3 * (double) d3;
            }
            for (; j < halfW; ++j)
            {
                const float diff = a[j] - b[j];
                d += (double) diff * (double) diff;
            }

            if (cachedCount < 9)
            {
                cachedLags[cachedCount]  = tau;
                cachedDiffs[cachedCount] = d;
                ++cachedCount;
            }
            return d;
        };

        int refTau = bestTau;
        double dBest = exactDiffAt (bestTau);
        for (int dt = -2; dt <= 2; ++dt)
        {
            const int t = bestTau + dt;
            if (t >= minTau && t <= maxTau)
            {
                const double dv = exactDiffAt (t);
                if (dv < dBest) { dBest = dv; refTau = t; }
            }
        }

        double betterTau = (double) refTau;
        if (refTau > minTau && refTau < maxTau)
        {
            const double dm = exactDiffAt (refTau - 1);
            const double d0 = exactDiffAt (refTau);
            const double dp = exactDiffAt (refTau + 1);
            const double denom = dm - 2.0 * d0 + dp;
            if (std::abs (denom) > 1e-12)
                betterTau += std::clamp (0.5 * (dm - dp) / denom, -0.5, 0.5);
        }

        if (betterTau > 1.0)
        {
            const float fEst = (float) (analysisSampleRate / betterTau);
            if (std::isfinite (fEst))
            {
                outFreqHz  = fEst;
                outClarity = std::clamp (1.0f - yinDiff[(size_t) refTau], 0.0f, 1.0f);
            }
        }
    }

    void fillRawPeakMode (AnalysisOutput& out, const AnalysisConfig& cfg, float maxPeakAmp) const
    {
        const int loMidi = std::clamp (cfg.minMidi, kMinMidi, kMaxMidi);
        const int hiMidi = std::clamp (cfg.maxMidi, loMidi, kMaxMidi);

        float bestAmp  = 0.0f;
        float bestFreq = 0.0f;
        int   bestMidi = -1;

        for (const auto& p : peaks)
        {
            const float mf = freqToMidi (p.freqHz);
            const int m = (int) std::lround (mf);
            if (m < loMidi || m > hiMidi) continue;
            const float db = 20.0f * std::log10 (std::max (1e-6f, p.amp));
            const float vel = std::clamp (((db + 58.0f) / 48.0f) * cfg.sensitivity, 0.0f, 1.0f);
            out.noteEnergy[(size_t) (m - kMinMidi)] = std::max (out.noteEnergy[(size_t) (m - kMinMidi)], vel);
            const int pc = ((m % 12) + 12) % 12;
            out.chroma[(size_t) pc] = std::max (out.chroma[(size_t) pc], vel);
            if (p.amp > bestAmp)
            {
                bestAmp  = p.amp;
                bestFreq = p.freqHz;
                bestMidi = m;
            }
        }

        if (bestMidi >= loMidi && maxPeakAmp > 1e-5f)
        {
            const float mf = freqToMidi (bestFreq);
            out.pitchValid      = true;
            out.dominantMidi    = bestMidi;
            out.dominantFreqHz  = bestFreq;
            out.dominantCents   = std::clamp ((mf - (float) bestMidi) * 100.0f, -50.0f, 50.0f);
            out.pitchConfidence    = std::clamp (out.noteEnergy[(size_t) (bestMidi - kMinMidi)], 0.0f, 1.0f);
            out.dominantConfidence = out.pitchConfidence;
            out.chordName       = midiToName (bestMidi);
            out.chordRootPc     = ((bestMidi % 12) + 12) % 12;
            out.isSingleNote    = true;
        }
    }

    void detectChord (AnalysisOutput& out) const
    {
        struct ChordDef
        {
            const char* suffix;
            int         count;
            int         intervals[4];
            float       bias;
        };
        static constexpr ChordDef kChords[] = {
            { "",     3, { 0, 4, 7, -1 }, 1.05f },
            { "m",    3, { 0, 3, 7, -1 }, 1.04f },
            { "maj7", 4, { 0, 4, 7, 11 }, 1.02f },
            { "m7",   4, { 0, 3, 7, 10 }, 1.02f },
            { "7",    4, { 0, 4, 7, 10 }, 1.00f },
            { "sus4", 3, { 0, 5, 7, -1 }, 0.94f },
            { "sus2", 3, { 0, 2, 7, -1 }, 0.92f },
            { "dim",  3, { 0, 3, 6, -1 }, 0.92f },
            { "aug",  3, { 0, 4, 8, -1 }, 0.90f },
            { "5",    2, { 0, 7, -1, -1 }, 0.84f }
        };

        // Lowest active note gives strong root hint
        int bassMidi = 999;
        int bassPc   = -1;
        for (const auto& n : out.activeNotes)
        {
            if (n.velocity01 >= 0.20f && n.midi < bassMidi)
            {
                bassMidi = n.midi;
                bassPc   = ((n.midi % 12) + 12) % 12;
            }
        }

        float normSq = 0.0f;
        for (float c : out.chroma) normSq += c * c;
        const float norm = std::sqrt (std::max (1e-5f, normSq));

        float bestScore = 0.0f;
        int   bestRoot  = -1;
        std::string bestName;

        for (int root = 0; root < 12; ++root)
        {
            if (out.chroma[(size_t) root] < 0.25f)
                continue;
            for (const auto& ch : kChords)
            {
                float dot = 0.0f;
                float minTone = 1.0f;
                int matched = 0;
                for (int k = 0; k < ch.count; ++k)
                {
                    const int pc = (root + ch.intervals[k]) % 12;
                    const float cv = out.chroma[(size_t) pc];
                    dot += cv;
                    minTone = std::min (minTone, cv);
                    if (cv >= 0.20f) ++matched;
                }
                // Every chord tone must genuinely be present
                if (matched < ch.count || minTone < 0.18f)
                    continue;

                // Penalize unexplained active pitch classes outside this chord
                float extra = 0.0f;
                for (int pc = 0; pc < 12; ++pc)
                {
                    bool inChord = false;
                    for (int k = 0; k < ch.count; ++k)
                        if ((root + ch.intervals[k]) % 12 == pc) { inChord = true; break; }
                    if (! inChord)
                        extra += out.chroma[(size_t) pc];
                }

                float score = (dot / (norm * std::sqrt ((float) ch.count))) * ch.bias - extra * 0.22f;
                if (root == bassPc)
                    score += 0.12f;

                if (score > bestScore)
                {
                    bestScore = score;
                    bestRoot  = root;
                    bestName  = std::string (pitchClassName (root)) + ch.suffix;
                }
            }
        }

        if (bestScore >= 0.64f && bestRoot >= 0)
        {
            out.chordName       = bestName;
            out.chordRootPc     = bestRoot;
            out.chordConfidence = std::clamp ((bestScore - 0.50f) * 2.0f, 0.0f, 1.0f);
            out.isSingleNote    = false;
        }
        else if (! out.activeNotes.empty())
        {
            out.chordName       = midiToName (out.activeNotes.front().midi);
            out.chordRootPc     = ((out.activeNotes.front().midi % 12) + 12) % 12;
            out.chordConfidence = out.activeNotes.front().velocity01;
            out.isSingleNote    = true;
        }
    }

    struct DecimBiquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;

        void setLowPass (double fs, double fc, double q) noexcept
        {
            constexpr double kPi = 3.14159265358979323846;
            const double w0    = 2.0 * kPi * std::clamp (fc, 100.0, fs * 0.45) / fs;
            const double cosW  = std::cos (w0);
            const double sinW  = std::sin (w0);
            const double alpha = sinW / (2.0 * q);
            const double a0Inv = 1.0 / (1.0 + alpha);
            b1 = (1.0 - cosW) * a0Inv;
            b0 = 0.5 * b1;
            b2 = b0;
            a1 = (-2.0 * cosW) * a0Inv;
            a2 = (1.0 - alpha) * a0Inv;
            reset();
        }

        float process (float x) noexcept
        {
            const double in = (double) x;
            const double y  = b0 * in + z1;
            z1 = b1 * in - a1 * y + z2;
            z2 = b2 * in - a2 * y;
            if (! std::isfinite (y) || ! std::isfinite (z1) || ! std::isfinite (z2))
            {
                z1 = z2 = 0.0;
                return 0.0f;
            }
            return (float) y;
        }

        void reset() noexcept { z1 = z2 = 0.0; }
    };

    static float sanitizeSample (float x) noexcept
    {
        return std::isfinite (x) ? std::clamp (x, -1.0e4f, 1.0e4f) : 0.0f;
    }

    void configureDecimationFilter() noexcept
    {
        decimPhase = 0;
        if (decimationFactor > 1)
        {
            // 4th-order maximally flat Butterworth anti-aliasing low-pass (0.00 dB passband ripple across 25..6500 Hz)
            const double fc = std::min (10000.0, 0.40 * (analysisSampleRate * 0.5));
            decimStage1.setLowPass (sampleRate, fc, 0.5411961001461970);
            decimStage2.setLowPass (sampleRate, fc, 1.3065629648763766);
        }
        else
        {
            decimStage1.reset();
            decimStage2.reset();
        }
    }

    void pushOneSample (float raw) noexcept
    {
        const float s = sanitizeSample (raw);
        if (decimationFactor <= 1)
        {
            ring[(size_t) ringWrite] = s;
            ringWrite = (ringWrite + 1) & kRingMask;
            return;
        }

        const float filtered = decimStage2.process (decimStage1.process (s));
        if (++decimPhase >= decimationFactor)
        {
            decimPhase = 0;
            ring[(size_t) ringWrite] = filtered;
            ringWrite = (ringWrite + 1) & kRingMask;
        }
    }

    y2k::music::RealFft& getFftEngine (int fftLen)
    {
        if (fftLen == 4096)
        {
            if (! fft4k_.isPrepared())
                fft4k_.prepare (4096);
            return fft4k_;
        }
        if (fftLen == 8192)
        {
            if (! fft8k_.isPrepared())
                fft8k_.prepare (8192);
            return fft8k_;
        }
        if (! fft.isPrepared())
            fft.prepare (kFftSize);
        return fft;
    }

    const std::vector<float>& getBlackmanHarrisWindow (int winLen, int fftLen, float& outGainCorr)
    {
        if (winLen == kWindowSize && (int) window.size() == kWindowSize)
        {
            outGainCorr = windowGainCorr;
            return window;
        }

        auto buildWin = [] (std::vector<float>& dst, float& gainSum, int len)
        {
            if ((int) dst.size() == len)
                return;
            dst.resize ((size_t) len);
            double wSum = 0.0;
            constexpr double a0 = 0.35875;
            constexpr double a1 = 0.48829;
            constexpr double a2 = 0.14128;
            constexpr double a3 = 0.01168;
            constexpr double twoPi = 6.28318530717958647692;
            for (int i = 0; i < len; ++i)
            {
                const double p = twoPi * (double) i / (double) (len - 1);
                const double w = a0 - a1 * std::cos (p) + a2 * std::cos (2.0 * p) - a3 * std::cos (3.0 * p);
                dst[(size_t) i] = (float) w;
                wSum += w;
            }
            gainSum = (float) wSum;
        };

        if (winLen == 2048)
        {
            buildWin (window2k_, window2kSum_, 2048);
            outGainCorr = (window2kSum_ > 1e-6f) ? ((float) fftLen / (2.0f * window2kSum_)) : 1.0f;
            return window2k_;
        }
        if (winLen == 4096)
        {
            buildWin (window4k_, window4kSum_, 4096);
            outGainCorr = (window4kSum_ > 1e-6f) ? ((float) fftLen / (2.0f * window4kSum_)) : 1.0f;
            return window4k_;
        }
        if (winLen == 16384)
        {
            buildWin (window16k_, window16kSum_, 16384);
            outGainCorr = (window16kSum_ > 1e-6f) ? ((float) fftLen / (2.0f * window16kSum_)) : 1.0f;
            return window16k_;
        }

        outGainCorr = windowGainCorr;
        return window;
    }

    bool   prepared_          = false;
    double sampleRate         = 44100.0;
    double analysisSampleRate = 44100.0;
    int    decimationFactor   = 1;
    int    decimPhase         = 0;
    DecimBiquad decimStage1;
    DecimBiquad decimStage2;
    y2k::music::RealFft fft;
    y2k::music::RealFft fft8k_;
    y2k::music::RealFft fft4k_;
    y2k::music::RealFft yinFft;
    std::vector<float> window;
    std::vector<float> window2k_;
    std::vector<float> window4k_;
    std::vector<float> window16k_;
    float windowGainCorr   = 1.0f;
    float primaryGainCorr_ = 1.0f;
    float window2kSum_     = 0.0f;
    float window4kSum_     = 0.0f;
    float window16kSum_    = 0.0f;

    std::array<float, kRingCapacity> ring {};
    int      ringWrite   = 0;
    uint64_t totalPushed = 0;

    std::vector<float>  fftInput;
    std::vector<float>  fftMag;
    std::vector<float>  fftInputAgile_;
    std::vector<float>  fftMagAgile_;
    std::vector<float>  yinBuf;
    std::vector<float>  yinA;
    std::vector<float>  yinCorr;
    std::vector<double> yinPrefixSq;
    std::vector<float>  yinDiff;
    std::vector<SpectralPeak> peaks;
    std::vector<SpectralPeak> agilePeaks_;
    std::vector<CandidateF0>  candidatesScratch;
};

} // namespace y2k::harmonic
