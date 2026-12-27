#pragma once
#include <algorithm>
#include <cstdint>

namespace y2k::history
{
    // A high-rate stream can advance by more than one oscilloscope snapshot
    // per display interval. Each available sample is analysed once, but the
    // history axis must represent the elapsed time, not just the retained tail.
    // Bound catch-up after stalls to the same 100 ms as the frame dispatcher.
    inline float sampleStep (std::uint64_t elapsed, int retained, double sampleRate) noexcept
    {
        if (retained <= 0 || elapsed <= (std::uint64_t) retained) return 1.f;
        return (float) std::max (1., std::min ((double) elapsed, .1 * sampleRate) / retained);
    }
}
