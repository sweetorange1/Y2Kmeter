#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>

// Small display snapshot of the same pre-gain stream as SAVE LAST. Only the
// capture worker accumulates samples. The UI can skip a busy snapshot.
struct RecorderMonitor
{
    static constexpr int binsPerSecond = 40;
    static constexpr int capacity = 60 * binsPerSecond;

    struct Extent
    {
        float low = 0.0f, high = 0.0f;
    };

    struct Channel
    {
        float peak = 0, held = 0, power = 0;
        int holdTicks = 0;
    };

    std::array<Channel, 2> channels{};
    double rate = 0;
    juce::uint64 frames = 0;
    juce::uint32 updatedMs = 0;

    void reset (double newRate) noexcept
    {
        rate = newRate;
        frames = 0;
        updatedMs = 0;
        channels = {};
        write = 0;
        partial = {};
        start = 0;
        next = boundary (1);
        ticks = 0;
        hasAnyNonZeroBin_ = false;
        lastNonZeroTick_ = 0;
        clearLevels ();
    }

    double availableSeconds () const noexcept { return rate > 0 ? juce::jmin (60.0, double (frames) / rate) : 0.0; }

    bool isHistoryAllZero () const noexcept
    {
        if (partial.low != 0.0f || partial.high != 0.0f)
            return false;
        if (!hasAnyNonZeroBin_)
            return true;
        return ticks > lastNonZeroTick_
            && (ticks - lastNonZeroTick_) > (juce::uint64)capacity;
    }

    // The newest column can contain a partial bin. Index backwards from
    // 'now' so a partially filled history stays anchored to the right.
    Extent extent (int age) const noexcept
    {
        if (age < 0 || age >= capacity) return {};
        if (frames != start)
        {
            if (age == 0) return partial;
            --age;
        }
        if (juce::uint64 (age) >= ticks) return {};
        int idx = write - 1 - age;
        if (idx < 0) idx += capacity;
        return history[(size_t)idx];
    }

    // As in WaveformModule, a finished column owns a fixed interval of audio.
    // Use the capture clock, not the right edge of the current frame, as the
    // origin. The 60 s ring wraps by exactly one screen width at every size.
    struct Timeline
    {
        int columns, newestBin, newestColumn;
        float fraction;

        Extent column (const RecorderMonitor& data, int age) const noexcept
        {
            if (data.isHistoryAllZero ())
                return {};
            const int c = newestColumn - age;
            const auto firstBin = [this] (int i) { return (i * capacity + columns - 1) / columns; };
            const int end = juce::jmin (newestBin + 1, firstBin (c + 1));
            Extent result;
            for (int i = firstBin (c); i < end; ++i)
            {
                const auto bin = data.extent (newestBin - i);
                result.low = juce::jmin (result.low, bin.low);
                result.high = juce::jmax (result.high, bin.high);
            }
            return result;
        }
    };

    Timeline timeline (int width) const noexcept
    {
        const int columns = juce::jlimit (1, capacity, width);
        const bool open = frames != start;
        const auto index = open || ticks == 0 ? ticks : ticks - 1;
        const int bin = capacity + int (index % capacity);
        const double elapsed = open ? double (frames - start) / double (next - start) : (ticks == 0 ? 0.0 : 1.0);
        const float phase = float (((bin * columns) % capacity + elapsed * columns) / capacity);
        return {columns, bin, bin * columns / capacity, phase};
    }

    void push (const float* l, const float* r, int n) noexcept
    {
        if (rate <= 0 || n <= 0) return;
        updatedMs = juce::Time::getMillisecondCounter ();
        while (n > 0)
        {
            const int count = int (juce::jmin (next - frames, juce::uint64 (n)));
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto* samples = ch == 0 ? l : r;
                auto level = maxima[ch];
                auto sum = squares[ch];
                for (int i = 0; i < count; ++i)
                {
                    const auto s = samples[i];
                    if (!std::isfinite (s)) continue;
                    partial.low = juce::jmin (partial.low, s);
                    partial.high = juce::jmax (partial.high, s);
                    level = juce::jmax (level, std::abs (s));
                    sum += double (s) * s;
                }
                maxima[ch] = level;
                squares[ch] = sum;
            }
            frames += (juce::uint64)count;
            l += count;
            r += count;
            n -= count;
            if (frames != next) continue;

            for (int ch = 0; ch < 2; ++ch)
            {
                auto& meter = channels[(size_t)ch];
                // 20 dB/s fall, 700 ms peak hold. Integrate RMS with a
                // 100 ms time constant (about 95% of a step in 300 ms).
                meter.peak = juce::jmax (maxima[ch], meter.peak * 0.94406088f);
                if (maxima[ch] >= meter.held)
                {
                    meter.held = maxima[ch];
                    meter.holdTicks = 28;
                }
                else if (meter.holdTicks > 0)
                    --meter.holdTicks;
                else
                    meter.held = juce::jmax (meter.peak, meter.held * 0.94406088f);
                const float mean = (float)(squares[ch] / double (next - start));
                meter.power += 0.22119922f * (mean - meter.power);
            }
            if (partial.low != 0.0f || partial.high != 0.0f)
            {
                hasAnyNonZeroBin_ = true;
                lastNonZeroTick_ = ticks;
            }
            history[(size_t)write] = partial;
            write = (write + 1) % capacity;
            partial = {};
            start = next;
            next = juce::jmax (start + 1, boundary (++ticks + 1));
            clearLevels ();
        }
    }

  private:
    std::array<Extent, capacity> history{};
    Extent partial{};
    juce::uint64 ticks = 0, start = 0, next = 1;
    juce::uint64 lastNonZeroTick_ = 0;
    int write = 0;
    bool hasAnyNonZeroBin_ = false;
    float maxima[2]{};
    double squares[2]{};

    juce::uint64 boundary (juce::uint64 index) const noexcept
    {
        return juce::jmax (juce::uint64 (1), (juce::uint64)std::llround (double (index) * rate / binsPerSecond));
    }

    void clearLevels () noexcept
    {
        maxima[0] = maxima[1] = 0;
        squares[0] = squares[1] = 0;
    }
};
