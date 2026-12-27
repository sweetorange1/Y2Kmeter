#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Continuous 3-band level history, independent of JUCE, audio block size and UI cadence.
// Used on the message thread with the analyser's existing stereo history snapshots.
namespace y2k::bands
{
// Bar edges never follow the audio clock. Both pitch and gap are integral device
// pixels even at fractional desktop zoom. Only the height varies from frame to frame.
struct BarGrid
{
    BarGrid (int x, int width, float pixelScale) noexcept
        : scale (std::isfinite (pixelScale) ? std::clamp (pixelScale,.25f,8.f) : 1.f)
    {
        const int left = (int)std::ceil (x*scale);
        const int pixels = std::max (1,(int)std::floor ((x+width)*scale)-left);
        pitch = std::max (2,(int)std::lround (2.f*scale));
        bar = std::min (pixels,pitch-std::max (1,(int)std::lround (.75f*scale)));
        count = 1+(pixels-bar)/pitch;
        first = left+(pixels-bar-(count-1)*pitch)/2;
    }
    float xAt (int index) const noexcept { return (first+index*pitch)/scale; }
    float barWidth() const noexcept { return bar/scale; }
    int count;

private:
    float scale;
    int first, pitch, bar;
};

class BandDynamics
{
public:
    static constexpr int historyHz = 200;
    static constexpr int maxSeconds = 16;
    static constexpr int slowMs = 300;
    static constexpr float silence = -144.0f;
    static constexpr int shortMs (int band) noexcept { return band == 0 ? 50 : 20; }

    struct Reading
    {
        std::array<float,3> fast { silence, silence, silence };
        std::array<float,3> slow { silence, silence, silence };
    };

    void prepare (double sampleRate, double lowHz, double highHz,
                  uint64_t initialTotal = 0, double now = 0.) noexcept
    {
        rate = validRate (sampleRate) ? sampleRate : 48000.;
        const double lo = std::clamp (lowHz, 60., 500.);
        const double hi = std::clamp (highHz, 1000., std::min (8000., .45*rate));
        for (auto& channel : channels) channel.prepare (rate,lo,hi);
        lastTotal = initialTotal;
        lastUpdate = now;
        clearSignal();
    }
    static bool validRate (double sr) noexcept { return sr >= 8000. && sr <= 768000.; }
    double sampleRate() const noexcept { return rate; }
    uint64_t consumed() const noexcept { return lastTotal; }
    int64_t size() const noexcept { return ticks; }
    Reading at (int64_t index) const noexcept
    {
        return toDb (powerAt (index),1.);
    }
    Reading latest() const noexcept { return at (ticks-1); }

    // Continuous power integration, for measurements on a requested time grid.
    void project (Reading* dest, int columns, int spanTicks) const noexcept
    {
        if (!dest || columns<=0) return;
        const int span = std::clamp (spanTicks,1,capacity);
        integrate (dest,columns,span,span/(double)columns,fractionalTick()-.5);
    }

    // Display needs columns+1 values. Anchor each RMS integration interval to
    // the *audio* timeline, not the moving viewport. A transient must not split
    // into two nearly full-height dB bars as it crosses a screen column.
    // Return how far the bins have scrolled left, in units of one bar pitch.
    float displayBins (Reading* dest, int columns, int spanTicks) const noexcept
    {
        if (!dest || columns<=0) return 0.f;
        const int span = std::clamp (spanTicks,1,capacity);
        const double tick = fractionalTick();
        const double width = span/(double)columns;
        const double offset = std::fmod (((ticks%span)*columns%span + tick*columns)/span,1.);
        integrate (dest,columns+1,span,width,tick-.5-offset*width);
        return (float)offset;
    }

    // Fractional translation of two adjacent, already scaled bars. Their
    // overlap is always opaque. Only the exposed top uses fractional coverage.
    // This preserves BOTH the tip height and the total displayed ink of a
    // moving hit. Cross-fading whole rectangles would darken their overlap.
    struct Coverage
    {
        float base, extra, slow;
        bool outgoing;
    };
    static Coverage coverage (const Reading& a, const Reading& b, size_t band,
                              float floorDb, float offset) noexcept
    {
        const auto height = [=] (float db) { return std::clamp (1.f-db/floorDb,0.f,1.f); };
        const auto ha = height (a.fast[band]), hb = height (b.fast[band]);
        const auto sa = height (a.slow[band]), sb = height (b.slow[band]);
        return {std::min (ha,hb),std::abs (ha-hb),sa+(sb-sa)*offset,ha>hb};
    }

private:
    double fractionalTick() const noexcept { return work.count/(double)(nextEnd-samples+work.count); }
    void integrate (Reading* dest, int count, int span, double width, double origin) const noexcept
    {
        const int64_t first = ticks-span;
        const auto point = [&] (int i) { return powerAt (first+std::clamp (i,span-capacity,span-1)); };
        // Each 5 ms reading sits at the centre of a cell. The latest complete
        // reading is held at the right edge until the next bucket is available.
        double begin = origin;
        for (int j=0;j<count;++j)
        {
            const double end = origin+(j+1)*width;
            Power sum;
            while (begin < end)
            {
                const int i = (int)std::floor (begin);
                const double stop = std::min (end,i+1.);
                const auto& a = point (i);
                const auto& b = point (i+1);
                const double wb = (stop-begin)*(.5*(begin+stop)-i);
                const double wa = stop-begin-wb;
                for (size_t k=0;k<3;++k)
                {
                    sum.fast[k] += wa*a.fast[k] + wb*b.fast[k];
                    sum.slow[k] += wa*a.slow[k] + wb*b.slow[k];
                }
                begin = stop;
            }
            dest[j] = toDb (sum,width);
        }
    }

public:
    // 'total' is the absolute count at the end of this snapshot, not a UI timestamp.
    // Return true only if the displayed history changed. Polls without new samples
    // must neither double-count the existing tail nor leave a stopped input lit.
    bool ingest (const float* l, const float* r, int n, uint64_t total, double now) noexcept
    {
        if (total == lastTotal)
        {
            if (now-lastUpdate > .5 && samples > 0) { clearSignal(); return true; }
            return false;
        }
        const bool rewind = total < lastTotal;
        const uint64_t available = rewind ? total : total-lastTotal;
        const uint64_t count = std::min (available, (uint64_t) std::max (n,0));
        const bool gap = rewind || count < available || now-lastUpdate > .5 + available/rate;
        lastTotal = total;
        lastUpdate = now;
        if (gap || !l || !count) clearSignal();
        if (!l || !count) return true;

        for (int i = n-(int)count; i < n; ++i)
        {
            const auto a = channels[0].split (clean (l[i]));
            const auto b = channels[1].split (clean (r ? r[i] : l[i]));
            for (size_t k = 0; k < 3; ++k)
                work.power[k] += .5 * (a[k]*a[k] + b[k]*b[k]);
            ++work.count;
            if (++samples == nextEnd) emit();
        }
        return gap || ticks>0;
    }

private:
    // Two matched second-order Butterworth sections per LR4 edge. Unlike the
    // phase scatter plot's one-shot splitter, these states survive every snapshot.
    struct Section
    {
        double b {}, sign {}, a1 {}, a2 {}, z1 {}, z2 {};
        void design (double sr, double hz, bool high) noexcept
        {
            constexpr double pi = 3.14159265358979323846;
            const double w = 2.*pi*hz/sr, c = std::cos(w), a = std::sin(w)/std::sqrt(2.);
            sign = high ? -1. : 1.;
            b = .5 * (1.-sign*c) / (1.+a);
            a1 = -2.*c / (1.+a);
            a2 = (1.-a) / (1.+a);
        }
        double step (double x) noexcept
        {
            const double y = b*x + z1;
            z1 = 2.*sign*b*x - a1*y + z2;
            z2 = b*x - a2*y;
            return y;
        }
    };
    struct Channel
    {
        std::array<Section,8> f;
        void prepare (double sr, double low, double high) noexcept
        {
            for (int k=0; k<8; ++k)
                f[(size_t)k].design (sr,k<4 ? low : high,(k&2)!=0);
        }
        std::array<double,3> split (double x) noexcept
        {
            const auto lo = f[1].step (f[0].step (x));
            const auto rest = f[3].step (f[2].step (x));
            const auto mid = f[5].step (f[4].step (rest));
            const auto hi = f[7].step (f[6].step (x));
            return {lo,mid,hi};
        }
    };
    struct Bucket
    {
        std::array<double,3> power {};
        int count = 0;
    };

    static double clean (float x) noexcept
    {
        return std::isfinite (x) ? std::clamp ((double)x,-64.,64.) : 0.;
    }
    struct Power
    {
        std::array<double,3> fast {}, slow {};
    };
    Power powerAt (int64_t index) const noexcept
    {
        if (index < 0 || index >= ticks || ticks-index > capacity) return {};
        return history[(size_t)(index % capacity)];
    }
    static float level (double power, double count) noexcept
    {
        if (count <= 0 || power <= 0.) return silence;
        return (float) std::max ((double)silence,10.*std::log10 (power/count));
    }
    static Reading toDb (const Power& power, double count) noexcept
    {
        Reading result;
        for (size_t k=0;k<3;++k)
        {
            result.fast[k] = level (power.fast[k],count);
            result.slow[k] = level (power.slow[k],count);
        }
        return result;
    }
    void clearSignal() noexcept
    {
        samples = ticks = 0;
        nextEnd = (int64_t)std::llround (rate/historyHz);
        for (auto& ch : channels)
            for (auto& f : ch.f) f.z1 = f.z2 = 0.;
        work = {};
    }
    void emit() noexcept
    {
        // Sum at most 60 five-ms buckets, avoiding drift from indefinitely
        // subtracting tiny powers. At 44.1 kHz successive widths are 221 and 220.
        buckets[(size_t)(ticks%bucketCount)] = work;
        work = {};
        Power point;
        Bucket sum;
        const int n = (int) std::min<int64_t> (ticks+1,bucketCount);
        for (int j = 0; j < n; ++j)
        {
            const auto& source = buckets[(size_t)((ticks-j)%bucketCount)];
            sum.count += source.count;
            for (size_t k=0;k<3;++k)
            {
                sum.power[k] += source.power[k];
                if (j+1 == shortMs ((int)k)*historyHz/1000)
                    point.fast[k] = sum.power[k]/sum.count;
            }
        }
        if (n == bucketCount)
            for (size_t k=0;k<3;++k) point.slow[k] = sum.power[k]/sum.count;
        history[(size_t) (ticks % capacity)] = point;
        ++ticks;
        nextEnd = (int64_t)std::llround ((ticks+1)*rate/historyHz);
        for (auto& ch : channels)
            for (auto& f : ch.f)
            {
                if (std::abs(f.z1) < 1.e-25) f.z1 = 0.;
                if (std::abs(f.z2) < 1.e-25) f.z2 = 0.;
            }
    }

    static constexpr int bucketCount = slowMs*historyHz/1000;
    static constexpr int capacity = maxSeconds*historyHz;
    Channel channels[2];
    Bucket work;
    std::array<Bucket,bucketCount> buckets;
    std::array<Power,capacity> history;
    double rate = 48000., lastUpdate = 0.;
    uint64_t lastTotal = 0;
    int64_t ticks = 0, samples = 0, nextEnd = 240;
};
} // namespace y2k::bands
