#pragma once
#include "source/analysis/music/RealFft.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

// Independent of JUCE. All times are measured from samples, never from repaint cadence.
namespace y2k::voice
{
constexpr double pi = 3.14159265358979323846;
inline float db (double energy) { return (float) (10.0 * std::log10 (std::max (energy, 1.e-12))); }
inline float note (float hz, float a4 = 440.0f) { return 69.f + 12.f * std::log2 (hz / a4); }
inline float frequency (float midi, float a4 = 440.f) { return a4 * std::exp2 ((midi - 69.f) / 12.f); }
struct Settings
{
    float a4 = 440, floorDb = -56.f, clarity = 0.76f, sibDb = -35.f, popDb = -29.f;
    int minNote = 36, maxNote = 96;
    bool trackFormants = false, trackVibrato = false;
};

struct Vibrato
{
    float rate = 0, depth = 0, centre = 0, score = 0; // Hz, peak-to-peak cents, MIDI
    bool valid() const { return rate > 0; }
};

struct Frame
{
    double time = 0, beat = 0;
    float midi = 0, hz = 0, confidence = 0, rms = -120, high = -120, low = -120;
    bool sibilant = false, pop = false;
    Vibrato vib;
    std::array<float, 3> formant {};
    bool voiced() const { return hz > 0; }
};

struct Phrase
{
    bool valid = false;
    double start = 0, end = 0;
    float centre = 0, attack = 0, tail = 0, tailDb = 0;
    int sibilants = 0, pops = 0;
};

// Compare each edge with its *local* body, not the median of a different note
// earlier in the phrase. The global centre is only meaningful for held tones.
template <class Frames>
Phrase summarise (const Frames& frames, double from, double to)
{
    Phrase s;
    std::vector<const Frame*> voiced;
    for (const auto& f : frames)
        if (f.time >= from && f.time <= to)
        {
            s.sibilants += (int) f.sibilant;
            s.pops += (int) f.pop;
            if (f.voiced()) voiced.push_back (&f);
        }
    const auto n = voiced.size();
    if (n < 5) return s;
    s.valid = true;
    s.start = voiced.front()->time;
    s.end = voiced.back()->time;
    const auto w = std::min<size_t> (7, n / 5);
    auto mean = [&] (size_t at, bool level = false)
    {
        float v = 0;
        for (size_t k = 0; k < w; ++k)
            v += level ? voiced[at + k]->rms : voiced[at + k]->midi;
        return v / (float) w;
    };
    s.attack = 100.f * (mean (2 * w) - mean (0));
    s.tail   = 100.f * (mean (n - w) - mean (n - 3 * w));
    s.tailDb = mean (n - w, true) - mean (n - 3 * w, true);
    auto mid = voiced.begin() + (std::ptrdiff_t) (n / 2);
    std::nth_element (voiced.begin(), mid, voiced.end(),
                      [] (const Frame* x, const Frame* y) { return x->midi < y->midi; });
    s.centre = (*mid)->midi;
    return s;
}

// Least squares detrending and sinusoidal projection. An isolated slide,
// step or breath cannot fill the minimum three cycles required for a reading.
class VibratoEstimator
{
public:
    void reset() { count = index = gap = 0; previous = 0; last = {}; }
    Vibrato update (float midi)
    {
        // Keep the original clock through a brief percussion/breath dropout.
        // Missing frames have zero weight, never an interpolated pitch.
        if (midi <= 0)
        {
            if (++gap > 10 || previous <= 0) { reset(); return {}; }
        }
        else
        {
            if (previous > 0 && std::abs (midi - previous) > 1.1f) reset();
            previous = midi;
            gap = 0;
        }
        samples[index] = midi;
        index = (index + 1) % capacity;
        count = std::min (count + 1, capacity);
        if (count < 75 || midi <= 0) return {};
        if ((index % 5) != 0) return last;
        return last = measure();
    }
private:
    static constexpr int capacity = 130;
    std::array<float, capacity> samples {};
    int index = 0, count = 0, gap = 0;
    float previous = 0;
    Vibrato last;

    Vibrato measure() const
    {
        std::array<double, capacity> x {};
        double sum = 0, slope = 0, denom = 0, mid = 0;
        int valid = 0;
        for (int i = 0; i < count; ++i)
        {
            const auto k = (index - count + i + capacity) % capacity;
            x[i] = samples[k];
            if (x[i] <= 0) continue;
            ++valid;
            mid += i;
            sum += x[i];
        }
        if (valid < count * 0.75) return {};
        mid /= valid;
        for (int i = 0; i < count; ++i)
        {
            if (x[i] <= 0) continue;
            slope += (i - mid) * x[i];
            denom += (i - mid) * (i - mid);
        }
        const double centre = sum / valid;
        double energy = 0;
        for (int i = 0; i < count; ++i)
        {
            if (x[i] <= 0) continue;
            x[i] -= centre + (i - mid) * slope / denom;
            energy += x[i] * x[i];
        }
        if (energy < valid * 0.0012 || energy > valid * 2.5) return {};
        Vibrato best;
        for (int bin = 60; bin <= 190; ++bin)
        {
            const double rate = bin * 0.05;
            if (rate * count < 300) continue;
            const double angle = 2 * pi * rate / 100;
            const double cs = std::cos (angle), sn = std::sin (angle);
            double a = 0, b = 0, c = 1, s = 0;
            for (int i = 0; i < count; ++i)
            {
                a += x[i] * c;
                b += x[i] * s;
                const double nc = c * cs - s * sn;
                s = c * sn + s * cs;
                c = nc;
            }
            const float score = (float) (2 * (a * a + b * b) / (valid * energy));
            if (score > best.score)
                best = { (float) rate, (float) (400 * std::hypot (a, b) / valid),
                         (float) centre, std::min (1.f, score) };
        }
        if (best.score < 0.62f || best.depth < 12.f || best.depth > 420.f) return {};
        return best;
    }
};

// Preemphasis, autocorrelation LPC, Levinson recursion and peaks of the
// inverse predictor envelope. Do not fill missing bands with harmonics.
struct Resonances
{
    static constexpr int bins = 256;
    std::array<float, bins + 1> envelope {};
    float topHz = 0;
    std::array<float, 3> estimate (const float* x, int n, double fs)
    {
        constexpr int maxOrder = 18;
        const int order = std::clamp ((int) (fs / 1000 + 2), 10, maxOrder);
        std::array<double, 640> signal {};
        std::array<double, maxOrder + 1> r {}, a {};
        std::array<float, 3> peaks {};
        n = std::min (n, (int) signal.size());
        envelope.fill (0.f);
        topHz = (float) std::min (fs * 0.46, 5000.);
        if (n < 128) return {};
        for (int i = 1; i < n; ++i)
            signal[i] = (x[i] - 0.97 * x[i - 1]) * (0.5 - 0.5 * std::cos (2 * pi * i / (n - 1)));
        for (int k = 0; k <= order; ++k)
            for (int i = k; i < n; ++i) r[k] += signal[i] * signal[i - k];
        if (r[0] < 1.e-9) return {};
        double energy = r[0] *= 1.00001;
        a[0] = 1;
        for (int k = 1; k <= order; ++k)
        {
            double c = r[k];
            for (int j = 1; j < k; ++j) c += a[j] * r[k - j];
            c = std::clamp (-c / energy, -0.9999, 0.9999);
            auto prev = a;
            for (int j = 1; j < k; ++j) a[j] += c * prev[k - j];
            a[k] = c;
            energy *= (1 - c * c);
            if (energy < 1.e-18) break;
        }
        const double step = (double) topHz / bins;
        for (int i = 0; i <= bins; ++i)
        {
            const auto w = 2 * pi * i * step / fs;
            const double cs = std::cos (w), sn = std::sin (w);
            double re = 1, im = 0, c = 1, s = 0;
            for (int k = 1; k <= order; ++k)
            {
                const double t = c * cs - s * sn;
                s = c * sn + s * cs;
                c = t;
                re += a[k] * c;
                im += a[k] * s;
            }
            envelope[i] = -db (re * re + im * im);
        }
        int found = 0;
        for (int i = 2; i < bins - 2 && found < 3; ++i)
        {
            const float y = envelope[i], l = envelope[i - 1], rgt = envelope[i + 1];
            if (y <= l || y < rgt) continue;
            const auto hz = (float) (step * (i + 0.5 * (l - rgt) / (l + rgt - 2. * y)));
            if (hz < 180 || hz > 4100 || (found > 0 && hz - peaks[found - 1] < 220)) continue;
            if (y - std::max (envelope[std::max (0, i - 6)], envelope[std::min (bins, i + 6)]) < 0.6f) continue;
            if (found == 0 && hz > 1250) break;
            if (found == 1 && (hz < 500 || hz > 3450)) continue;
            if (found == 2 && hz < 1300) continue;
            peaks[found++] = hz;
        }
        return peaks;
    }
};

class VoiceEngine
{
    struct Biquad
    {
        double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void configure (double fs, double freq, bool high = false, double q = 0.70710678)
        {
            const double w = 2 * pi * std::min (freq / fs, 0.465);
            const double c = std::cos (w), alpha = std::sin (w) / (2 * q);
            b2 = b0 = (1 + (high ? c : -c)) * 0.5 / (1 + alpha);
            b1 = (high ? -2 : 2) * b0;
            a1 = -2 * c / (1 + alpha);
            a2 = (1 - alpha) / (1 + alpha);
            z1 = z2 = 0;
        }
        float run (float x)
        {
            double y = b0 * x + z1;
            z1 = b1 * x + z2 - a1 * y;
            z2 = b2 * x - a2 * y;
            return (float) y;
        }
    };
public:
    VoiceEngine() { prepare (48000); }
    void prepare (double fs)
    {
        sampleRate = std::isfinite (fs) ? std::clamp (fs, 8000., 384000.) : 48000.;
        decimate = std::max (1, (int) std::lround (sampleRate / 11500.));
        reducedRate = sampleRate / decimate;
        const double cutoff = reducedRate * 0.405;
        antiA.configure (sampleRate, cutoff, false, 0.5411961);
        antiB.configure (sampleRate, cutoff, false, 1.306563);
        hp.configure (sampleRate, 30, true);
        bass.configure (sampleRate, 120);
        edge.configure (sampleRate, 5000, true);
        air.configure (sampleRate, 12000);
        ring.fill (0);
        cursor = dec = counter = filled = 0;
        hop = samples = 0;
        lowSum = highSum = fullSum = 0;
        priorLow = -120;
        stablePitch = jumpPitch = 0;
        jumpFrames = 0;
        lastPop = lastSib = -100;
        fft.prepare (length);
        resonance = {};
        peaks = {};
        vib.reset();
    }
    const Resonances& formants() const { return resonance; }

    template <class Callback>
    void push (const float* mono, int n, const Settings& cfg, Callback&& emit)
    {
        for (int i = 0; i < n; ++i)
        {
            const float x = hp.run (std::isfinite (mono[i]) ? std::clamp (mono[i], -32.f, 32.f) : 0.f);
            const float l = bass.run (x), h = air.run (edge.run (x));
            lowSum += l * l;
            highSum += h * h;
            fullSum += x * x;
            const float y = antiB.run (antiA.run (x));
            if (++dec == decimate)
            {
                dec = 0;
                ring[cursor] = y;
                cursor = (cursor + 1) % length;
                if (filled < length) ++filled;
            }
            ++counter;
            if (++samples * 100 < (hop + 1) * sampleRate) continue;
            ++hop;
            auto f = analyse (cfg);
            emit (f);
            highSum = lowSum = fullSum = 0;
            counter = 0;
        }
    }
private:
    static constexpr int length = 1024;
    y2k::music::RealFft fft;
    Biquad antiA, antiB, hp, bass, edge, air;
    std::array<float, length> ring {}, data {}, window {}, corr {}, difference {};
    int decimate = 1, cursor = 0, dec = 0, counter = 0, filled = 0;
    int64_t samples = 0, hop = 0;
    double sampleRate = 0, reducedRate = 0, fullSum = 0, lowSum = 0, highSum = 0;
    float priorLow = -120;
    float stablePitch = 0, jumpPitch = 0;
    int jumpFrames = 0;
    double lastPop = -100, lastSib = -100;
    VibratoEstimator vib;
    Resonances resonance;
    std::array<float, 3> peaks {};

    Frame analyse (const Settings& cfg)
    {
        Frame f;
        f.time = (double) samples / sampleRate;
        f.rms = db (fullSum / counter);
        f.high = db (highSum / counter);
        f.low = db (lowSum / counter);
        // An event is a candidate for review, never a word/phoneme classification.
        const bool sib = sampleRate >= 12000 && f.high > cfg.sibDb && f.high > f.rms - 6;
        if (sib)
        {
            f.sibilant = f.time - lastSib > 0.09;
            lastSib = f.time;
        }
        const bool pop = f.low > cfg.popDb && f.low > f.rms - 4.5f && f.low - priorLow > 10;
        if (pop && f.time - lastPop > 0.15)
        {
            f.pop = true;
            lastPop = f.time;
        }
        priorLow = std::max (f.low, priorLow - 4);
        if (f.rms > cfg.floorDb && ! sib && filled > (int) (0.027 * reducedRate))
        {
            for (int i = 0; i < length; ++i) data[i] = ring[(cursor + length - 1 - i) % length];
            detectPitch (f, cfg);
        }
        // YIN may lock onto a kick or a subharmonic for a few frames. Break
        // the line until a large pitch jump persists, never snap to an octave.
        if (f.voiced())
        {
            const bool burst = f.hz < 125 && f.time - lastPop < .09;
            const bool jump = stablePitch > 0 && std::abs (f.midi - stablePitch) >= 5.f;
            if (burst || jump)
            {
                if (std::abs (jumpPitch - f.midi) > 1.5f) jumpFrames = 0;
                jumpPitch = f.midi;
                if (++jumpFrames < 6 || burst)
                    f.midi = f.hz = f.confidence = 0;
            }
            if (f.voiced()) { stablePitch = f.midi; jumpFrames = 0; }
        }
        else if (f.rms <= cfg.floorDb) { stablePitch = 0; jumpFrames = 0; }
        if (cfg.trackVibrato) f.vib = vib.update (f.midi);
        if (cfg.trackFormants)
        {
            if (! f.voiced() || f.hz > 520) peaks = {};
            else if (hop % 3 == 0 || peaks[0] == 0)
                peaks = resonance.estimate (data.data(), std::min (filled, (int) (0.035 * reducedRate)), reducedRate);
            f.formant = peaks;
        }
        return f;
    }

    void detectPitch (Frame& f, const Settings& cfg)
    {
        // YIN with a constant-length difference window and an FFT dot product.
        const int w = std::min (510, (int) (0.028 * reducedRate));
        const int maxLag = std::min ({ 510, filled - w, (int) std::ceil (reducedRate / 29.0) });
        const int minLag = std::max (2, (int) (reducedRate / 2250));
        if (maxLag < minLag + 3) return;
        std::copy_n (data.begin(), w, window.begin());
        std::fill (window.begin() + w, window.end(), 0.f);
        fft.crossCorrelate (window.data(), data.data(), corr.data(), maxLag + 1);
        double e = 0;
        for (int k = 0; k < w; ++k) e += (double) data[k] * data[k];
        if (e < 1.e-9) return;
        const double first = e;
        double sum = 0;
        corr[0] = 1;
        for (int lag = 1; lag <= maxLag; ++lag)
        {
            const auto next = data[lag + w - 1], prev = data[lag - 1];
            e += (double) next * next - (double) prev * prev;
            const double d = std::max (0., first + e - 2. * corr[lag]);
            difference[lag] = (float) d;
            sum += d;
            corr[lag] = sum > 1.e-10 ? (float) (d * lag / sum) : 1.f;
        }
        int best = minLag;
        for (int lag = minLag; lag < maxLag; ++lag)
        {
            if (corr[lag] < corr[best]) best = lag;
            if (corr[lag] <= 0.15f && corr[lag] <= corr[lag + 1]) { best = lag; break; }
        }
        const auto y = corr[best], l = corr[best - 1], r = corr[best + 1];
        if (y >= 1.f - cfg.clarity || y > l || y > r) return;
        // CMNDF is deliberately asymmetric around its minimum. Refine the
        // winning cycle on the original difference curve to avoid a sharp
        // bias near C7, where one period spans just five or six samples.
        const double left = difference[best - 1], mid = difference[best], right = difference[best + 1];
        const double q = std::clamp (0.5 * (left - right) / std::max (1.e-12, left + right - 2 * mid), -0.5, 0.5);
        const double omega = 2 * pi / (best + q);
        const double offset = best < 20 ? std::atan (2 * q * std::tan (omega * 0.5)) / omega : q;
        const float hz = (float) (reducedRate / (best + offset));
        const float midi = note (hz, cfg.a4);
        if (midi < cfg.minNote - 0.5f || midi > cfg.maxNote + 0.5f) return;
        f.hz = hz;
        f.midi = midi;
        f.confidence = 1.f - y;
    }
};
} // namespace y2k::voice
