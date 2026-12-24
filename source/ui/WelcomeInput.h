#pragma once

#include "source/analysis/AnalyserHub.h"
#include <array>

namespace y2k::onboarding
{
// Observe only the frames that arrive while the input page is visible. Never
// infer sound from transport, device selection or an old level still in the hub.
class WelcomeInput final
{
public:
    explicit WelcomeInput (AnalyserHub& analyser) : hub (analyser)
    {
        hub.retain (AnalyserHub::Kind::Spectrum);
        reset();
    }

    ~WelcomeInput() { hub.release (AnalyserHub::Kind::Spectrum); }

    struct Levels
    {
        float left = 0.0f, right = 0.0f;
        bool audible = false;
    };

    void reset()
    {
        lastSample = hub.getStereoHistorySnapshot (nullptr, nullptr, 0);
        lastSound = -1000.0;
        levels = {};
    }

    Levels poll (double nowMs)
    {
        const auto current = hub.getStereoHistorySnapshot (nullptr, nullptr, 0);
        if (current < lastSample) reset(); // capture stream restarted
        const int count = static_cast<int> (juce::jmin<juce::uint64> (
            current > lastSample ? current - lastSample : 0, left.size()));
        float l = 0.0f, r = 0.0f;
        if (count > 0)
        {
            lastSample = hub.getStereoHistorySnapshot (left.data(), right.data(), count);
            auto meter = [count] (const auto& samples)
            {
                float peak = 0.0f;
                for (int i = 0; i < count; ++i)
                    if (std::isfinite (samples[(size_t) i]))
                        peak = juce::jmax (peak, std::abs (samples[(size_t) i]));
                const float db = juce::Decibels::gainToDecibels (peak, -60.0f);
                return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            };
            l = meter (left);
            r = meter (right);
            if (juce::jmax (l, r) > 0.0f) lastSound = nowMs;
        }
        levels.audible = nowMs - lastSound < 420.0;
        levels.left  = levels.audible ? juce::jmax (l, levels.left  * 0.78f) : 0.f;
        levels.right = levels.audible ? juce::jmax (r, levels.right * 0.78f) : 0.f;
        return levels;
    }

private:
    AnalyserHub& hub;
    juce::uint64 lastSample = 0;
    double lastSound = -1000.0;
    Levels levels;
    std::array<float, 4096> left {}, right {};
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WelcomeInput)
};
}
