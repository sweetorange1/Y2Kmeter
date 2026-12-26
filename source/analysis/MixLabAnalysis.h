#pragma once

// Offline, per job. No JUCE or UI dependencies. Time is relative to the selected region.
// Power quantities combine channels in the power domain, never via an L+R downmix.
#include "source/analysis/music/RealFft.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numeric>
#include <vector>

namespace y2k::mix
{
constexpr double pi = 3.14159265358979323846;
constexpr float floorDb = -144.f;
constexpr int bandCount = 30;
using Bands = std::array<float, bandCount>;
using Stop = std::function<bool()>;

inline float powerDb (double p) { return (float) (10. * std::log10 (std::max (p, 3.98107170553e-15))); }
inline double sq (double v) { return v * v; }
inline float ampDb (double x) { return powerDb (sq (x)); }
inline float gain (double db) { return (float) std::pow (10., db / 20.); }
inline float centreHz (int i) { return (float) (1000. * std::exp2 ((i - 16) / 3.)); }
inline double xForHz (double hz) { return (16.5 + 3.*std::log2 (std::max (1.,hz)/1000.)) / bandCount; }
inline double hzForX (double x) { return 1000.*std::exp2 ((x*bandCount - 16.5) / 3.); }
inline int bandAt (double hz)
{
    return std::clamp ((int) std::round (16. + 3. * std::log2 (std::max (1., hz) / 1000.)), 0, bandCount - 1);
}
inline float median (std::vector<float> v)
{
    if (v.empty()) return 0.f;
    auto mid = v.begin() + v.size() / 2;
    std::nth_element (v.begin(), mid, v.end());
    return v.size() % 2 ? *mid : (*mid + *std::max_element (v.begin(), mid)) * .5f;
}

struct View
{
    const float* l {};
    const float* r {}; // nullptr means true mono
    int count {};
    double rate {};
    bool valid() const { return l && count > 0 && rate >= 8000. && rate <= 384000.; }
    double duration() const { return valid() ? count / rate : 0.; }
    View slice (double startS, double durationS) const
    {
        if (! valid() || !std::isfinite (startS) || !std::isfinite (durationS)) return {};
        int start = (int) std::round (std::clamp (startS * rate, 0., (double) count));
        int n = (int) std::round (std::clamp (durationS * rate, 0., (double) (count - start)));
        return { l + start, r ? r + start : nullptr, n, rate };
    }
    float get (int ch, int i) const
    {
        const float v = (ch && r ? r : l)[i];
        return std::isfinite (v) ? std::clamp (v, -64.f, 64.f) : 0.f;
    }
};

struct Options
{
    float lowHz = 140.f, highHz = 2400.f;
    float riseDb = 6.f, minGapMs = 65.f;
    float gateDb = -60.f, overlapToleranceDb = 15.f;
    float prominenceDb = 9.f, persistence = .18f;
    int attackMs = 25, bodyMs = 100;
};

struct Filter
{
    double b0 {}, b1 {}, b2 {}, a1 {}, a2 {}, z1 {}, z2 {};
    enum Type { low, high, band, notch };
    static Filter make (double sr, double hz, Type type, double q = .7071067811865476)
    {
        const double w = 2. * pi * std::clamp (hz / sr, 1.e-6, .499);
        const double c = std::cos (w), a = std::sin (w) / (2. * std::max (.1, q)), k = 1. / (1. + a);
        const double b = (type == low ? 1. - c : 1. + c) * .5 * k;
        const double t = -2. * c * k, u = (1. - a) * k;
        if (type == band) return { a * k, 0., -a * k, t, u };
        if (type == notch) return { k, t, k, t, u };
        return { b, type == low ? 2. * b : -2. * b, b, t, u };
    }
    double step (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// The same crossover and slope are used for metering and band solo.
struct Crossover
{
    Filter lp, hp, m1, m2;
    Crossover (double sr, const Options& o)
        : lp (Filter::make (sr, o.lowHz, Filter::low)), hp (Filter::make (sr, o.highHz, Filter::high)),
          m1 (Filter::make (sr, o.lowHz, Filter::high)), m2 (Filter::make (sr, o.highHz, Filter::low)) {}
    std::array<double,4> split (double v) { return { v, lp.step (v), m2.step (m1.step (v)), hp.step (v) }; }
};

enum class Listen { full, low, mid, high, solo, reject, harmonics };
struct Monitor
{
    Crossover split;
    Listen mode;
    std::array<Filter,8> filters {};
    int count = 0;
    Monitor (double sr, const Options& options, Listen m, float hz, float q)
        : split (sr, options), mode (m)
    {
        if (m < Listen::solo) return;
        for (int h = 1; h <= (m == Listen::harmonics ? 8 : 1) && hz > 0.f && hz * h < .499 * sr; ++h)
            filters[(size_t) count++] = Filter::make (sr, hz * h, m == Listen::reject ? Filter::notch : Filter::band, q);
    }
    float step (float x)
    {
        if (mode == Listen::full) return x;
        if (mode < Listen::solo) return (float) split.split (x)[(size_t) mode];
        double y = 0.;
        for (int k = 0; k < count; ++k) y += filters[(size_t) k].step (x);
        return (float) y;
    }
};

struct Tick
{
    std::array<float, 4> power {}, peak {};
};
struct Hit
{
    int tick = 0;
    float peakDb = floorDb, bodyDb = floorDb, attackDb = floorDb, delayMs = 0.f;
    bool bodyPresent = false;
};
struct Dynamics
{
    std::vector<Tick> ticks;
    std::array<std::vector<Hit>,4> hits;
    std::array<float,4> peak {}, rms {}, crest {}, contrast {};
    static constexpr double stepS = .005; // exact frame boundaries even at 44.1 kHz
    int size() const { return (int) ticks.size(); }
    float mean (int b, int lo, int hi) const
    {
        lo = std::max (lo, 0);
        hi = std::min (hi, size());
        if (hi <= lo) return 0.f;
        double sum = 0.;
        for (int i = lo; i < hi; ++i) sum += ticks[(size_t) i].power[(size_t) b];
        return (float) (sum / (hi - lo));
    }
};

inline void detectHits (Dynamics& d, int band, const Options& o)
{
    const auto b = (size_t) band;
    const int gap = std::max (3, (int) std::round (o.minGapMs / 5.f));
    const int attack = std::max (1, (int) std::round (o.attackMs / 5.));
    const int body = std::max (1, (int) std::round (o.bodyMs / 5.));
    const float gate = gain (std::max (o.gateDb, d.peak[b] - 40.f));
    auto& hits = d.hits[b];
    const float rise = gain (o.riseDb);
    // Recent maximum protects against declaring the normal ripple of a bass note a new onset.
    for (int i = 0; i < d.size(); ++i)
    {
        float now = d.ticks[(size_t) i].peak[b];
        if (now < gate) continue;
        float previous = 0.f;
        for (int j = std::max (0, i - 8); j < i; ++j)
            previous = std::max (previous, d.ticks[(size_t) j].peak[b]);
        if (now < previous * rise) continue;
        Hit hit;
        hit.tick = i;
        hits.push_back (hit);
        i += gap - 1;
    }
    std::vector<float> contrasts;
    for (size_t k = 0; k < hits.size(); ++k)
    {
        auto& h = hits[k];
        const int limit = k + 1 < hits.size() ? hits[k + 1].tick : d.size();
        const int end = std::min (limit, h.tick + attack);
        for (int i = h.tick; i < end; ++i)
        {
            const float p = ampDb (d.ticks[(size_t) i].peak[b]);
            if (p > h.peakDb) { h.peakDb = p; h.delayMs = (i - h.tick) * 5.f; }
        }
        h.attackDb = powerDb (d.mean (band, h.tick, end));
        h.bodyDb = powerDb (d.mean (band, end, std::min (end + body, limit)));
        h.bodyPresent = limit - end >= std::min (3, body) && h.bodyDb >= o.gateDb;
        if (h.bodyPresent) contrasts.push_back (h.attackDb - h.bodyDb);
    }
    d.contrast[b] = contrasts.empty() ? floorDb : median (std::move (contrasts));
}

inline Dynamics dynamics (View v, const Options& o = {}, const Stop& stop = {})
{
    Dynamics out;
    if (!v.valid()) return out;
    Crossover l (v.rate, o), r (v.rate, o);
    std::array<double, 4> sum {};
    const double step = v.rate * Dynamics::stepS;
    out.ticks.reserve ((size_t) std::ceil (v.count / step));
    for (int first = 0, frame = 1; first < v.count; ++frame)
    {
        if (frame % 32 == 0 && stop && stop()) return {};
        const int end = (int) std::min ((double) v.count, std::round (frame * step));
        Tick block;
        for (int i = first; i < end; ++i)
        {
            const auto a = l.split (v.get (0,i));
            const auto b = v.r ? r.split (v.get (1,i)) : a;
            for (size_t k = 0; k < 4; ++k)
            {
                block.power[k] += (float) (.5 * (sq (a[k]) + sq (b[k])));
                block.peak[k] = std::max (block.peak[k], (float) std::max (std::abs (a[k]), std::abs (b[k])));
            }
        }
        for (size_t k = 0; k < 4; ++k)
        {
            sum[k] += block.power[k];
            block.power[k] /= (float) (end - first);
            out.peak[k] = std::max (out.peak[k], block.peak[k]);
        }
        out.ticks.push_back (block);
        first = end;
    }
    for (size_t k = 0; k < 4; ++k)
    {
        out.peak[k] = ampDb (out.peak[k]);
        out.rms[k] = powerDb (sum[k] / v.count);
        out.crest[k] = out.peak[k] - out.rms[k];
        detectHits (out, (int) k, o);
    }
    return out;
}

struct LowRelation
{
    int tick = 0, recoveryMs = -1, overlapMs = 0, kickTailMs = 0;
    float dipDb = 0.f;
    bool hasDip = false;
};

inline std::vector<LowRelation> lowRelations (const Dynamics& kick, const Dynamics& bass, const Options& o = {})
{
    std::vector<LowRelation> events;
    const auto& hits = kick.hits[1];
    const int n = std::min (kick.size(), bass.size());
    for (size_t k = 0; k < hits.size(); ++k)
    {
        const int t = hits[k].tick;
        if (t >= n) break;
        const int end = std::min (n, k + 1 < hits.size() ? hits[k + 1].tick : t + 200);
        LowRelation e;
        e.tick = t;
        // Recovery only has meaning if there was a measurable bass baseline BEFORE the hit.
        const float before = powerDb (bass.mean (1, t - 16, t - 1));
        float lowest = before;
        int trough = t;
        const float tailGate = std::max (o.gateDb, hits[k].peakDb - 24.f);
        for (int i = t; i < end; ++i)
        {
            const float a = powerDb (kick.mean (1, i, std::min (end,i + 4)));
            const float b = powerDb (bass.mean (1, i, std::min (end,i + 4)));
            if (a >= tailGate)
            {
                e.kickTailMs = (i + 1 - t) * 5;
                if (b >= o.gateDb && std::abs (a-b) <= o.overlapToleranceDb) e.overlapMs += 5;
            }
            if (b < lowest && i < t + 24) { lowest = b; trough = i; }
        }
        if (t >= 8 && before > o.gateDb && before - lowest >= 4.f)
        {
            e.hasDip = true;
            e.dipDb = before - std::max (o.gateDb, lowest);
            for (int i = trough + 1; i + 5 <= end; ++i)
                if (powerDb (bass.mean (1,i,i+4)) >= before - 3.f
                    && powerDb (bass.mean (1,i+1,i+5)) >= before - 3.f)
                {
                    e.recoveryMs = (i + 2 - t) * 5;
                    break;
                }
        }
        events.push_back (e);
    }
    return events;
}


// 1/3 octave stereo RMS, M/S energy and local narrow peaks share one windowed FFT.
// Tick centres are spaced in seconds, not samples, so files at different sample rates align.
struct NarrowPeak
{
    float hz {}, levelDb {}, prominence {}, proportion {}, timeS {};
    int harmonic = 0; // nearest integer multiple of another detected peak, never inferred instrument identity
    float rootHz {};
};
struct Spectrum
{
    static constexpr double hopS = .02;
    std::vector<Bands> frames; // calibrated dBFS per band
    Bands db {}, width {}, loss {}, range {}; // side-power %, fold-down loss dB, active P90-P10
    std::vector<NarrowPeak> peaks;
    float hzPerBin = 0.f;
    double duration = 0.;
};

// Actual observed partials only. A missing harmonic stays blank, never interpolated.
inline std::array<float,8> partials (const Spectrum& s, float hz)
{
    std::array<float,8> levels;
    levels.fill (floorDb);
    if (hz <= 0.f) return levels;
    for (const auto& p : s.peaks)
    {
        const int n = (int) std::round (p.hz / hz);
        if (n < 1 || n > (int) levels.size()) continue;
        if (std::abs (p.hz - n*hz) <= std::max (1.5f,p.hz*.008f))
            levels[(size_t)n-1] = std::max (levels[(size_t)n-1],p.levelDb);
    }
    return levels;
}

inline float activeRange (std::vector<float> levels, float gateDb)
{
    levels.erase (std::remove_if (levels.begin(), levels.end(), [=] (float p) { return p < gateDb; }), levels.end());
    if (levels.size() < 2) return 0.f;
    std::sort (levels.begin(), levels.end());
    auto decile = [&] (double q)
    {
        const double x = q * (levels.size() - 1);
        const size_t i = (size_t) x;
        return (float) (levels[i] + (x - i) * (levels[i+1] - levels[i]));
    };
    return decile (.9) - decile (.1);
}

namespace detail
{
    struct Candidate
    {
        int count {};
        double power {}, weightedHz {}, prominence {};
        float max = 0.f, timeS = 0.f;
    };
    // Compare each local maximum to nearby energy outside the Hann main lobe.
    // Group only after accumulating the full clip, so brief isolated transients are not 'resonances'.
    inline void trackPeaks (const std::vector<float>& p, std::vector<Candidate>& accum, float df, float time, const Options& o)
    {
        const int bins = (int) p.size();
        float floor = std::max (gain (2.f * o.gateDb), *std::max_element (p.begin(),p.end()) * 1.e-5f);
        for (int i = 2; i < bins-2; ++i)
        {
            const float f = p[(size_t) i], left = p[(size_t) i-1], right = p[(size_t) i+1];
            if (i * df < 25.f || i * df > 20000.f || f < floor || f < left || f <= right) continue;
            const int radius = std::clamp (i / 16, 8, 64);
            double sum = 0.;
            int n = 0;
            for (int k = std::max (1,i-radius); k <= std::min (i+radius,bins-1); ++k)
                if (std::abs (k-i) >= 3) { sum += p[(size_t) k]; ++n; }
            if (!n) continue;
            const float excess = std::min (60.f, powerDb (f) - powerDb (sum / n));
            if (excess < o.prominenceDb) continue;
            const float a = powerDb (left), b = powerDb (f), c = powerDb (right);
            const float off = std::clamp (.5f * (a-c) / std::min (-.0001f, a-2.f*b+c), -.5f,.5f);
            auto& peak = accum[(size_t) i];
            const float energy = f + left + right;
            peak.power += energy;
            peak.weightedHz += (i + off) * df * energy;
            peak.prominence += excess;
            ++peak.count;
            if (energy > peak.max) { peak.max = energy; peak.timeS = time; }
        }
    }
    inline std::vector<NarrowPeak> strongest (const std::vector<Candidate>& accum, int frames, const Options& o)
    {
        std::vector<NarrowPeak> list;
        for (int k = 1; k < (int) accum.size() - 1; ++k)
        {
            auto a = accum[(size_t) k];
            if (a.count == 0 || a.power < accum[(size_t) k-1].power || a.power <= accum[(size_t) k+1].power) continue;
            for (int dx : { -1, 1 })
            {
                const auto& x = accum[(size_t) (k+dx)];
                a.count += x.count; a.power += x.power; a.weightedHz += x.weightedHz; a.prominence += x.prominence;
                if (x.max > a.max) { a.max = x.max; a.timeS = x.timeS; }
            }
            const float fraction = (float) a.count / std::max (frames,1);
            if (fraction < o.persistence || a.count < std::min (frames,3)) continue;
            list.push_back ({ (float) (a.weightedHz / a.power), powerDb (a.power / a.count),
                              (float) (a.prominence / a.count), fraction, a.timeS });
        }
        auto score = [] (const auto& x) { return x.levelDb + .35f*x.prominence + 20.f*x.proportion; };
        std::sort (list.begin(), list.end(), [&] (const auto& a, const auto& b) { return score(a) > score(b); });
        if (list.size() > 48) list.resize (48);
        for (auto& p : list)
            for (const auto& root : list)
            {
                if (root.hz >= p.hz || root.levelDb < p.levelDb - 35.f || (p.rootHz > 0.f && root.hz >= p.rootHz)) continue;
                int n = (int) std::round (p.hz / root.hz);
                if (n >= 2 && n <= 16 && std::abs (p.hz - n * root.hz) <= std::max (1.5f, p.hz * .008f))
                {
                    p.harmonic = n;
                    p.rootHz = root.hz;
                }
            }
        return list;
    }
}

inline Spectrum spectrum (View v, const Options& o = {}, bool narrow = false, const Stop& stop = {})
{
    Spectrum out;
    out.db.fill (floorDb);
    if (!v.valid()) return out;
    out.duration = v.duration();
    y2k::music::RealFft fft;
    fft.prepare (y2k::music::nearestPowerOfTwo ((int) (v.rate * (narrow ? .25 : .16))));
    const int n = fft.size(), bins = fft.numBins();
    const float df = out.hzPerBin = (float) (v.rate / n);
    std::vector<float> window ((size_t) n), samples ((size_t) n), re ((size_t) bins), im ((size_t) bins),
                       reR ((size_t) bins), imR ((size_t) bins), energy ((size_t) bins);
    std::vector<detail::Candidate> accum (narrow ? (size_t) bins : 0);
    std::vector<int> map ((size_t) bins);
    for (int k = 0; k < n; ++k) window[(size_t) k] = (float) (.5 - .5 * std::cos (2.*pi*k/n));
    for (int k = 0; k < bins; ++k)
        map[(size_t) k] = k*df >= 22.f && k*df <= 22050.f ? bandAt (k*df) : -1;
    std::array<double,bandCount> sum {}, mid {};
    const int frames = std::max (1, (int) std::ceil (out.duration / Spectrum::hopS));
    out.frames.reserve ((size_t) frames);
    for (int f = 0; f < frames; ++f)
    {
        if (stop && stop()) return {};
        const int centre = (int) std::round (f * Spectrum::hopS * v.rate);
        const int lo = std::max (0, n/2-centre), hi = std::min (n, v.count-centre+n/2);
        const auto transform = [&] (int ch, auto& real, auto& imag)
        {
            std::fill (samples.begin(), samples.end(), 0.f);
            for (int i = lo; i < hi; ++i) samples[(size_t)i] = window[(size_t)i] * v.get (ch,centre-n/2+i);
            fft.forwardRealComplex (samples.data(), real.data(), imag.data());
        };
        transform (0,re,im);
        if (v.r) transform (1,reR,imR);
        double w = n * .375;
        if (lo || hi < n)
        {
            w = 0.;
            for (int i = lo; i < hi; ++i) w += sq (window[(size_t)i]);
        }
        const double norm = 2. / (w * n);
        Bands levels {};
        for (int k = 1; k < bins - 1; ++k)
        {
            size_t i = (size_t) k;
            const auto lp = sq (re[i]) + sq (im[i]);
            const double p = v.r ? .5 * (lp + sq (reR[i]) + sq (imR[i])) : lp;
            energy[i] = (float) (p * norm);
            if (map[i] < 0) continue;
            size_t b = (size_t) map[i];
            levels[b] += energy[i];
            mid[b] += norm * (v.r ? .25 * (sq (re[i]+reR[i]) + sq (im[i]+imR[i])) : lp);
            sum[b] += p * norm;
        }
        if (narrow) detail::trackPeaks (energy, accum, df, (float) (f * Spectrum::hopS), o);
        for (float& x : levels) x = powerDb (x);
        out.frames.push_back (levels);
    }
    if (narrow) out.peaks = detail::strongest (accum, frames, o);
    std::vector<float> trace ((size_t) frames);
    for (size_t b = 0; b < bandCount; ++b)
    {
        out.db[b] = powerDb (sum[b] / frames);
        if (out.db[b] <= -120.f) continue;
        double fraction = std::clamp (mid[b] / sum[b], 0., 1.);
        out.width[b] = (float) (100. * (1. - fraction));
        out.loss[b] = -powerDb (fraction);
        for (size_t i = 0; i < trace.size(); ++i) trace[i] = out.frames[i][b];
        out.range[b] = activeRange (trace, o.gateDb);
    }
    return out;
}

struct Overlap
{
    std::vector<Bands> map; // intensity for display only, never a probability of masking
    Bands seconds {};
    int strongestBand = -1, strongestFrame = -1;
};

inline Overlap compare (const Spectrum& a, const Spectrum& b, const Options& o = {})
{
    Overlap out;
    const size_t n = std::min (a.frames.size(), b.frames.size());
    out.map.resize (n);
    float best = 0.f;
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < bandCount; ++j)
        {
            const float x = a.frames[i][j], y = b.frames[i][j], quiet = std::min (x,y), delta = std::abs (x-y);
            if (quiet < o.gateDb || delta > o.overlapToleranceDb) continue;
            float strength = std::clamp ((quiet-o.gateDb) / std::max (1.f, -o.gateDb-6.f), .01f, 1.f)
                             * (1.f - .65f * delta / std::max (1.f,o.overlapToleranceDb));
            out.map[i][j] = strength;
            const double endS = std::min (a.duration,b.duration);
            out.seconds[j] += (float) std::clamp (endS - i * Spectrum::hopS, 0., Spectrum::hopS);
            if (strength > best) { best = strength; out.strongestBand = (int) j; out.strongestFrame = (int) i; }
        }
    return out;
}

// Equal loudness means attenuating only the louder side, never making the softer one clip.
inline std::array<float,2> matchDb (float a, float b, bool monoA = false, bool monoB = false)
{
    if (!(a > -70.f && b > -70.f && std::isfinite (a) && std::isfinite (b))) return {};
    // Native mono is measured as one channel, then duplicated for a stereo monitor.
    if (monoA) a += 3.0103f;
    if (monoB) b += 3.0103f;
    return { std::min (0.f,b-a), std::min (0.f,a-b) };
}
} // namespace y2k::mix
