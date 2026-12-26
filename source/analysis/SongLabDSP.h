#pragma once

// Streaming, sample-clock measurements for Song Map, Music DNA, Groove and
// Space Trails. Run on the analysis/UI worker, never on the audio callback.
// All times are relative to the start of one continuous input. No PCM stored.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace y2k::songlab
{
inline float unit (double x) noexcept { return (float) std::clamp (x, 0.0, 1.0); }
inline float db (double power) noexcept { return (float) (10.0 * std::log10 (std::max (1e-12, power))); }
inline double powerOf (float dB) noexcept { return dB > -120.0f ? std::pow (10.0, dB / 10.0) : 0.0; }

struct Band
{
    float level = -120.0f;    // dBFS, stereo mean-square
    float pan = 0.0f;         // normalised L/R power difference
    float side = 0.0f;        // S^2 / (M^2 + S^2)
};

struct Slice
{
    double time = 0.0;
    float duration = 0.0f;
    float peak = 0.0f;
    Band full;
    std::array<Band, 3> bands;
    int attacks = 0;
    float bassDuty = 0.0f;
    float bassTail = 0.0f;
    float gap = 0.0f;
};

struct Attack
{
    double time = 0.0;
    float level = -120.0f;
    int layer = 0;  // 0 = broadband; 1..3 = low, mid, high
};

enum class Change { bassIn, bassOut, opens, narrows, breakIn, surge, hush };
struct Event
{
    double time;
    Change type;
    float amount;  // side fraction change for stereo, dB for level
};

struct Section
{
    double start = 0, end = 0;
    int label = 0;
    int previous = -1;  // prior segment with a similar contour, or -1
};

struct Fingerprint
{
    bool valid = false;
    std::array<float, 3> share {};
    float rms = -120, peak = -120, side = 0, pan = 0;
    float crest = 0, perSecond = 0, occupied = 0, spaces = 0;
    double length = 0;
};

struct Grid
{
    double bpm = 120.0;
    double origin = 0.0;   // a known bar start in seconds (may be negative)
    int beats = 4;
    int denominator = 4;
    int divisions = 4;     // subdivisions per notated beat
    int bars = 4;
    int layer = 0;
    double swing = 0.50;   // offbeat position within each pair
    double latencyMs = 0;
    double beatSec() const noexcept
    {
        return 240.0 / (std::clamp (bpm, 10.0, 500.0) * std::clamp (denominator, 1, 32));
    }
    double step (int index) const noexcept
    {
        const double shift = (divisions % 2 == 0 && index % 2 != 0)
                            ? 2.0 * std::clamp (swing, 0.5, 0.75) - 1.0 : 0.0;
        return (index + shift) / std::clamp (divisions, 1, 16);
    }
};

struct Hit
{
    int slot = 0, row = 0;
    float offsetMs = 0, level = -120;
    double time = 0;
};

struct Groove
{
    struct Beat { float active = 0, tailGap = 0, observed = 0; };
    std::vector<Beat> cells;
    std::vector<Hit> hits;
    double start = 0;
    float meanMs = 0, spreadMs = 0;
    int count = 0;
};

namespace detail
{
    // Two Butterworth sections in series per branch. The low/mid/high
    // statistics refer to filtered power, not isolated instruments.
    struct Coeff
    {
        double b0, b1, b2, a1, a2;
        static Coeff design (double fs, double hz, bool high) noexcept
        {
            const double k = std::tan (3.14159265358979323846 * hz / fs);
            const double q = std::sqrt (2.0) * k;
            const double inv = 1.0 / (1 + q + k * k);
            const double gain = high ? inv : k * k * inv;
            return { gain, (high ? -2 : 2) * gain, gain,
                     2 * (k * k - 1) * inv, (1 - q + k * k) * inv };
        }
    };

    struct Filter
    {
        double a = 0, b = 0;
        double tick (double x, const Coeff& c) noexcept
        {
            const double y = c.b0 * x + a;
            a = c.b1 * x - c.a1 * y + b;
            b = c.b2 * x - c.a2 * y;
            return y;
        }
        void scrub() noexcept { if (std::abs (a) + std::abs (b) < 1e-26) a = b = 0; }
    };

    struct Split
    {
        std::array<Filter, 8> z {};
        std::array<double, 4> apply (double x, const std::array<Coeff, 4>& c) noexcept
        {
            const double lo = z[1].tick (z[0].tick (x, c[0]), c[0]);
            const double rest = z[3].tick (z[2].tick (x, c[1]), c[1]);
            const double mid = z[5].tick (z[4].tick (rest, c[2]), c[2]);
            const double hi = z[7].tick (z[6].tick (rest, c[3]), c[3]);
            return { x, lo, mid, hi };
        }
    };

    struct StereoSum
    {
        double ll = 0, rr = 0, lr = 0;
        void push (double l, double r) noexcept { ll += l*l; rr += r*r; lr += l*r; }
        Band make (int n) const noexcept
        {
            const double sum = ll + rr;
            if (sum <= n * 2e-12) return {};
            return { db (sum / (2.0 * n)), (float) ((rr - ll) / sum), unit (0.5 - lr / sum) };
        }
    };

    struct Follower
    {
        double fast = 0, slow = 0, last = -10;
        double threshold = 0.001;
        bool check (double peak, double time) noexcept
        {
            // A peak with hysteresis avoids chopping a low sine at zero crossings.
            const bool hit = peak > threshold && time - last >= 0.042;
            fast = std::max (peak, fast * 0.940);
            slow += (peak - slow) * 0.047;
            threshold = std::max ({ 0.001, fast * 1.80, slow * 1.45 });
            if (hit) last = time;
            return hit;
        }
    };

    struct Descriptor
    {
        float level = 0, side = 0, low = 0, high = 0, density = 0, gap = 0;
        float distance (const Descriptor& b) const noexcept
        {
            return std::abs (level - b.level) * 0.068f
                 + std::abs (low - b.low) * 1.65f + std::abs (high - b.high) * 1.35f
                 + std::abs (side - b.side) * 2.0f + std::abs (density - b.density) * 0.14f
                 + std::abs (gap - b.gap) * 0.90f;
        }
    };
}

class Stream
{
public:
    static constexpr double interval = 0.050;
    static constexpr double maxDuration = 3600.0;
    explicit Stream (double rate = 48000, float lowHz = 140, float highHz = 3000)
    {
        fs = std::isfinite (rate) && rate >= 4000 && rate <= 768000 ? rate : 48000.0;
        lowEdge = std::isfinite (lowHz) ? std::clamp (lowHz, 50.0f, 400.0f) : 140.0f;
        highEdge = std::clamp (std::isfinite (highHz) ? highHz : 3000.0f, 900.0f, (float) (fs * 0.44));
        coeff = { detail::Coeff::design (fs, lowEdge, false), detail::Coeff::design (fs, lowEdge, true),
                  detail::Coeff::design (fs, highEdge, false), detail::Coeff::design (fs, highEdge, true) };
        nextHop = (int64_t) std::llround (fs * 0.002);
    }

    double rate() const noexcept { return fs; }
    float low() const noexcept { return lowEdge; }
    float high() const noexcept { return highEdge; }
    double seconds() const noexcept { return sample / fs; }
    double begin() const noexcept { return slices.empty() ? 0 : slices.front().time; }
    const std::vector<Slice>& frames() const noexcept { return slices; }
    const std::vector<Attack>& onsets() const noexcept { return attacks; }
    const std::vector<Event>& events() const noexcept { return changes; }

    void push (const float* l, const float* r, int count)
    {
        if (l == nullptr || count <= 0) return;
        if (r == nullptr) r = l;
        for (int i = 0; i < count; ++i)
        {
            const auto ls = left.apply (clean (l[i]), coeff);
            const auto rs = right.apply (clean (r[i]), coeff);
            for (size_t k = 0; k < 4; ++k)
            {
                sums[k].push (ls[k], rs[k]);
                hopPeak[k] = std::max ({ hopPeak[k], std::abs (ls[k]), std::abs (rs[k]) });
                if (crossing[k] < 0 && hopPeak[k] > followers[k].threshold)
                    crossing[k] = sample;
            }
            ++frameCount;
            if (++sample >= nextHop)
            {
                closeHop();
                ++hop;
                if (hop % 25 == 0) closeSlice();
                nextHop = (int64_t) std::llround ((hop + 1) * fs * 0.002);
            }
        }
    }

    void finish()
    {
        if (frameCount == 0) return;
        if (sample != hopStart) closeHop();
        closeSlice();
    }

    size_t at (double time) const noexcept
    {
        if (slices.empty() || !(time > begin())) return 0;
        return std::min (slices.size() - 1, (size_t) (std::min (time - begin(), maxDuration) / interval + 1e-7));
    }

    Fingerprint describe (double from, double to) const
    {
        Fingerprint result;
        if (slices.empty() || !(to > from) || to <= begin() || from >= seconds()) return result;
        double e = 0, s = 0, p = 0, bass = 0, space = 0;
        std::array<double, 3> sum {};
        int n = 0;
        for (size_t i = at (from); i < slices.size() && slices[i].time < to; ++i)
        {
            const auto& f = slices[i];
            const double d = std::min (to, f.time + f.duration) - std::max (from, f.time);
            if (d <= 0) continue;
            const double power = powerOf (f.full.level) * d;
            e += power;
            s += power * f.full.side;
            p += power * f.full.pan;
            result.length += d;
            result.peak = std::max (result.peak, db ((double) f.peak * f.peak));
            n += f.attacks;
            bass += d * f.bassDuty;
            space += d * f.gap;
            for (size_t k = 0; k < sum.size(); ++k) sum[k] += powerOf (f.bands[k].level) * d;
        }
        if (result.length <= 0) return result;
        result.rms = db (e / result.length);
        result.valid = result.rms > -95;
        result.crest = std::max (0.0f, result.peak - result.rms);
        result.side = unit (s / std::max (1e-18, e));
        result.pan = (float) (p / std::max (1e-18, e));
        result.perSecond = (float) (n / result.length);
        result.occupied = unit (bass / result.length);
        result.spaces = unit (space / result.length);
        const double total = std::max (1e-18, sum[0] + sum[1] + sum[2]);
        for (size_t k = 0; k < sum.size(); ++k) result.share[k] = unit (sum[k] / total);
        return result;
    }

    Groove measure (Grid g, double end) const
    {
        Groove result;
        if (slices.empty() || ! std::isfinite (end) || ! std::isfinite (g.bpm)
            || ! std::isfinite (g.origin) || ! std::isfinite (g.latencyMs)
            || ! std::isfinite (g.swing) || end < begin()) return result;
        g.divisions = std::clamp (g.divisions, 1, 16);
        g.beats = std::clamp (g.beats, 1, 32);
        g.bars = std::clamp (g.bars, 1, 16);
        end = std::min (seconds(), end);
        const double beat = g.beatSec();
        const double bar = beat * g.beats;
        const double cursor = end - g.latencyMs * 0.001;
        // The end sample is exclusive. At an exact bar end retain the just
        // completed measure instead of adding a blank extra row.
        const double previous = g.origin + (std::ceil ((cursor - g.origin) / bar - 1e-10) - 1) * bar;
        result.start = previous - (g.bars - 1) * bar;
        const int slots = g.beats * g.divisions;
        double average = 0, squared = 0;
        for (auto it = attacks.rbegin(); it != attacks.rend(); ++it)
        {
            if (it->time > end || it->layer != g.layer || it->time < begin()) continue;
            const double rel = (it->time - g.latencyMs * 0.001 - result.start) / beat;
            if (rel < -1) break;
            const int rough = (int) std::floor (rel * g.divisions);
            int best = rough;
            for (int j = rough - 1; j <= rough + 2; ++j)
                if (std::abs (g.step (j) - rel) < std::abs (g.step (best) - rel)) best = j;
            if (best < 0 || best >= slots * g.bars) continue;
            const float ms = (float) ((rel - g.step (best)) * 1000 * beat);
            result.hits.push_back ({ best % slots, best / slots, ms, it->level, it->time });
            ++result.count;
            const double d = ms - average;
            average += d / result.count;
            squared += d * (ms - average);
        }
        result.meanMs = (float) average;
        result.spreadMs = result.count ? (float) std::sqrt (std::max (0.0, squared / result.count)) : 0;
        result.cells.resize ((size_t) (g.bars * g.beats));
        for (size_t b = 0; b < result.cells.size(); ++b)
        {
            auto& cell = result.cells[b];
            const double t = result.start + b * beat + g.latencyMs * 0.001;
            const double stop = std::min (end, t + beat);
            if (stop <= begin() || t >= end) continue;
            for (size_t i = at (t); i < slices.size() && slices[i].time < stop; ++i)
            {
                const auto& f = slices[i];
                const float part = unit ((std::min (stop, f.time + f.duration) - std::max (t, f.time)) / beat);
                cell.active += part * f.bassDuty;
                cell.observed += part;
                if (f.bassDuty <= 0.0f) cell.tailGap += part;
                else cell.tailGap = std::min (part, unit ((std::min (stop, f.time + f.duration)
                                        - (f.time + f.duration - f.bassTail)) / beat));
            }
        }
        return result;
    }

    // Two-sided timbral novelty + local maxima, followed by time-normalised
    // profile matching. Labels denote similar sound, never a claimed chorus.
    std::vector<Section> structure() const
    {
        const int n = (int) slices.size();
        if (n == 0) return {};
        const auto describeFrames = [this] (int a, int b)
        {
            detail::Descriptor x;
            for (int i = a; i < b; ++i)
            {
                const auto& s = slices[(size_t) i];
                x.level += std::max (-55.0f, s.full.level);
                x.side += s.full.side;
                x.density += (float) s.attacks / (float) interval;
                x.gap += s.gap;
                if (s.full.level > -60)
                {
                    x.low += unit ((s.bands[0].level - s.full.level + 24.0f) / 24.0f);
                    x.high += unit ((s.bands[2].level - s.full.level + 24.0f) / 24.0f);
                }
            }
            const float m = 1.0f / (float) std::max (1, b-a);
            return detail::Descriptor { x.level*m, x.side*m, x.low*m, x.high*m, x.density*m, x.gap*m };
        };
        std::vector<int> edges { 0 };
        std::vector<float> distances ((size_t) n);
        constexpr int context = 32, minimum = 48, stride = 4;
        for (int i = context; i + context <= n; i += stride)
            distances[(size_t) i] = describeFrames (i-context, i).distance (describeFrames (i, i+context));
        for (int i = minimum; i + minimum <= n; i += stride)
        {
            const float d = distances[(size_t) i];
            if (d < 0.94f || i - edges.back() < minimum) continue;
            auto first = distances.begin() + i - minimum + 1;
            if (std::max_element (first, distances.begin() + i + minimum) == distances.begin() + i)
                edges.push_back (i);
        }
        edges.push_back (n);
        using Shape = std::array<detail::Descriptor, 6>;
        std::vector<Shape> shapes;
        std::vector<Section> out;
        int labels = 0;
        for (size_t i = 1; i < edges.size(); ++i)
        {
            const int a = edges[i-1], b = edges[i], length = b-a;
            Shape shape {};
            for (int j = 0; j < 6; ++j)
                shape[(size_t) j] = describeFrames (a + j * length/6, a + (j+1) * length/6);
            Section seg { slices[(size_t) a].time, b == n ? seconds() : slices[(size_t) b].time };
            float best = 0.58f;
            for (int j = (int) shapes.size()-1; j >= std::max (0, (int) shapes.size()-256); --j)
            {
                const auto& prior = out[(size_t) j];
                const double ratio = (seg.end-seg.start) / std::max (0.001, prior.end-prior.start);
                if (ratio < 0.67 || ratio > 1.50) continue;
                float d = 0;
                for (size_t k = 0; k < shape.size(); ++k)
                    d += shape[k].distance (shapes[(size_t) j][k]) / (float) shape.size();
                if (d < best) { best = d; seg.previous = j; seg.label = prior.label; }
            }
            if (seg.previous < 0) seg.label = labels++;
            shapes.push_back (shape);
            out.push_back (seg);
        }
        return out;
    }

private:
    static double clean (float x) noexcept { return std::isfinite (x) ? std::clamp (x, -32.0f, 32.0f) : 0; }
    void closeHop()
    {
        for (size_t k = 0; k < followers.size(); ++k)
        {
            const double attackTime = (crossing[k] < 0 ? hopStart : crossing[k]) / fs;
            if (followers[k].check (hopPeak[k], attackTime))
            {
                attacks.push_back ({ attackTime, db (hopPeak[k] * hopPeak[k]), (int) k });
                if (k == 0) ++attackCount;
                lastHit[k] = (int) attacks.size() - 1;
            }
            const int idx = lastHit[k];
            if (idx >= 0 && hopStart / fs - attacks[(size_t) idx].time < 0.020)
            {
                auto& hit = attacks[(size_t) idx];
                hit.level = std::max (hit.level, db (hopPeak[k] * hopPeak[k]));
            }
        }
        framePeak = std::max (framePeak, hopPeak[0]);
        reference = std::max (hopPeak[0], reference * 0.99885); // ~5 dB/s decay
        bassEnvelope = std::max (hopPeak[1], bassEnvelope * 0.89);
        const double gate = std::max (0.001, reference * 0.05); // -26 dB rel., -60 dBFS floor
        const auto n = (int) (sample - hopStart);
        if (bassEnvelope >= gate) { bassSamples += n; bassTailSamples = 0; }
        else bassTailSamples += n;
        if (followers[0].fast < gate) gapSamples += n;
        hopPeak = {};
        crossing.fill (-1);
        hopStart = sample;
    }

    void closeSlice()
    {
        Slice f;
        f.time = (sample - frameCount) / fs;
        f.duration = (float) (frameCount / fs);
        f.full = sums[0].make (frameCount);
        for (size_t k = 0; k < f.bands.size(); ++k) f.bands[k] = sums[k+1].make (frameCount);
        f.peak = (float) framePeak;
        f.attacks = attackCount;
        f.bassDuty = (float) bassSamples / frameCount;
        f.bassTail = (float) (bassTailSamples / fs);
        f.gap = (float) gapSamples / frameCount;
        slices.push_back (f);
        frameCount = attackCount = bassSamples = bassTailSamples = gapSamples = 0;
        framePeak = 0;
        sums = {};
        for (auto& z : left.z) z.scrub();
        for (auto& z : right.z) z.scrub();
        detect();
        if (slices.size() > (size_t) (maxDuration / interval))
        {
            slices.erase (slices.begin(), slices.begin() + 1200);
            const double first = begin();
            // Within each 2 ms hop the layers are stored in band order.
            const auto done = std::find_if (attacks.begin(), attacks.end(),
                                           [first] (const Attack& a) { return a.time >= first; });
            const int offset = (int) (done - attacks.begin());
            attacks.erase (attacks.begin(), done);
            for (auto& n : lastHit) n = std::max (-1, n-offset);
            changes.erase (changes.begin(), std::lower_bound (changes.begin(), changes.end(), first,
                              [] (const Event& e, double t) { return e.time < t; }));
        }
    }

    void detect()
    {
        // Require 200 ms confirmation against 400 ms of history. Use medians
        // to keep one loud drum hit from becoming a structural change.
        if (slices.size() < 12) return;
        const size_t a = slices.size() - 12;
        const double t = slices[a+9].time;
        if (! changes.empty() && t - changes.back().time < 0.80) return;
        auto median = [&] (int start, int count, int mode)
        {
            std::array<float, 8> v {};
            for (int i = 0; i < count; ++i)
            {
                const auto& s = slices[a + (size_t) (start+i)];
                v[(size_t) i] = mode == 0 ? s.full.level : mode == 1 ? s.bands[0].level : s.full.side;
            }
            std::sort (v.begin(), v.begin()+count);
            return v[(size_t) count / 2];
        };
        const float x = median (0, 7, 0), y = median (7, 5, 0);
        const float p = median (0, 7, 1), q = median (7, 5, 1);
        const float width = median (7, 5, 2) - median (0, 7, 2);
        if (x > -45 && y < -60) changes.push_back ({ t, Change::hush, y-x });
        else if (x < -60 && y > -45) changes.push_back ({ t, Change::breakIn, y-x });
        else if (q > -52 && q-y > -18 && q-p > 8) changes.push_back ({ t, Change::bassIn, q-p });
        else if (p > -52 && p-x > -18 && q-p < -8) changes.push_back ({ t, Change::bassOut, q-p });
        else if (std::min (x, y) > -55 && std::abs (width) > 0.20f)
            changes.push_back ({ t, width > 0 ? Change::opens : Change::narrows, width });
        else if (y > -50 && y-x > 6) changes.push_back ({ t, Change::surge, y-x });
    }

    double fs = 48000;
    float lowEdge = 140, highEdge = 3000;
    std::array<detail::Coeff, 4> coeff {};
    detail::Split left, right;
    std::array<detail::StereoSum, 4> sums {};
    std::array<detail::Follower, 4> followers {};
    std::array<double, 4> hopPeak {};
    std::array<int64_t, 4> crossing {{ -1,-1,-1,-1 }};
    std::array<int, 4> lastHit {{ -1, -1, -1, -1 }};
    double framePeak = 0, reference = 0, bassEnvelope = 0;
    int64_t sample = 0, hopStart = 0, nextHop = 0, hop = 0;
    int frameCount = 0, attackCount = 0, bassSamples = 0, bassTailSamples = 0, gapSamples = 0;
    std::vector<Slice> slices;
    std::vector<Attack> attacks;
    std::vector<Event> changes;
};
}
