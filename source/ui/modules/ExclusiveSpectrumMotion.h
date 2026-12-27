#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace y2k::exclusive::fft
{
    // Advance once per analyser frame, never per repaint. Fixed bands drive
    // mechanisms; no actor is attached to the position of the loudest bin.
    struct Motion
    {
        double travel = 0.0;
        float bass = 0.f, middle = 0.f, treble = 0.f, activity = 0.f, attack = 0.f;
        int count = 0;
        using Row = std::array<float, 128>;
        std::array<Row, 3> echo {};

        template<typename Norm, typename Unit>
        void advance (float seconds, const std::vector<float>& db, const std::vector<float>& hz,
                      const std::vector<float>& secondary, const std::vector<float>& bands,
                      const Norm& norm, const Unit& unit, float lowHz, float highHz)
        {
            const auto n = db.size();
            const int bins = (int) bands.size();
            if (n < 2 || bins < 2 || bins > 128) return;
            const float dt = juce::jlimit (0.f, .10f, seconds);
            const float endBass = unit (150.f), endMid = unit (2500.f);
            float target[3] {};
            for (size_t i = 0; i < n; ++i)
            {
                const float x = (float) i / (float) (n-1);
                const bool bassBand = hz.size() == n ? hz[i] < 150.f : lowHz < 150.f && (highHz < 150.f || x < endBass);
                const bool midBand = hz.size() == n ? hz[i] < 2500.f : lowHz < 2500.f && (highHz < 2500.f || x < endMid);
                auto& v = target[bassBand ? 0 : midBand ? 1 : 2];
                v = juce::jmax (v, norm (db[i]));
                if (secondary.size() == n) v = juce::jmax (v, norm (secondary[i]));
            }
            const float peak = juce::jmax (target[0], target[1], target[2]);
            const bool onset = count != bins;
            count = bins;
            auto follow = [=] (float old, float value, float up, float down)
            {
                if (onset || peak < 1.e-6f) return value;
                return old + (value-old) * (1.f-std::exp (-dt/(value>old ? up : down)));
            };
            attack = follow (attack, juce::jlimit (0.f,1.f, (target[0]-bass)*3.7f), .045f, .28f);
            bass = follow (bass, target[0], .10f, .30f);
            middle = follow (middle, target[1], .14f, .28f);
            treble = follow (treble, target[2], .085f, .22f);
            activity = follow (activity, peak, .08f, .32f);
            travel += dt * juce::jlimit (0.f, 1.6f, activity*1.25f + attack*.32f);

            // Cascaded envelopes make a continuous afterimage at any host FPS.
            const float blend = onset || peak < 1.e-6f ? 1.f : 1.f-std::exp (-dt/.142f);
            for (int i = 0; i < bins; ++i)
            {
                auto last = norm (bands[(size_t)i]);
                for (auto& row : echo)
                {
                    float& v = row[(size_t)i];
                    v += (last-v)*blend;
                    last = v;
                }
            }
        }
    };
}
