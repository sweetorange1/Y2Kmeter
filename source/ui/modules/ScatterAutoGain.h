#pragma once

#include <algorithm>
#include <cmath>

namespace y2k::meter
{
    // Shared display zoom for XY, Lissajous and the stereo radar. Preserve the
    // one-second peak window and 10% dead zone. Slew in log space so that a
    // 2x increase and a 2x decrease cover the same distance on a dB scale.
    struct ScatterAutoGain
    {
        void reset (float current) noexcept
        {
            seconds = 0.;
            peak = 0.f;
            target = current;
        }

        float advance (float current, float inputPeak, float radius, float dtSec) noexcept
        {
            if (! std::isfinite (dtSec) || dtSec <= 0.f) return current;
            const float dt = std::min (.1f, dtSec);
            if (std::isfinite (inputPeak)) peak = std::max (peak, inputPeak);
            seconds += dt;
            // Advance up to the window boundary using the previous target.
            const double spill = seconds - 1.;
            if (spill < -1.e-7)
                return follow (current, dt);

            const float remainder = (float) std::max (0., spill);
            current = follow (current, dt - remainder);
            if (peak > 1.e-3f)
            {
                const float next = std::clamp (radius / peak, .1f, 10.f);
                if (std::abs (next - target) > .1f * target) target = next;
            }
            seconds = remainder;
            peak = 0.f;
            return follow (current, remainder);
        }

    private:
        float follow (float current, float dt) const noexcept
        {
            if (current == target || dt <= 0.f) return current;
            if (std::abs (target - current) < .0001f * target) return target;
            const float tau = target < current ? .12f : .20f;
            return current * std::exp (std::log (target / current) * (-std::expm1 (-dt / tau)));
        }

        double seconds = 0.;
        float peak = 0.f, target = 1.f;
    };
}
