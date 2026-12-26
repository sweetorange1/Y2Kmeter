#pragma once
#include <JuceHeader.h>
#include <cmath>

namespace y2ktoy
{
    struct MetronomeArm { juce::Point<float> pivot, weight; };

    inline MetronomeArm metronomeArm (juce::Rectangle<float> area, float beats)
    {
        const float inset = juce::jmin (6.f, area.getHeight() * 0.2f);
        const juce::Point<float> pivot (area.getCentreX(), area.getBottom() - inset);
        const float length = juce::jmax (0.f, area.getHeight() - 2 * inset);
        // One beat per half-cycle, with equal travel and a rigid arm on both sides.
        const float travel = juce::jmax (0.f, area.getWidth() * 0.5f - 5.f);
        const float amplitude = std::asin (juce::jmin (0.64f, travel / juce::jmax (1.f, length)));
        const float angle = -amplitude * std::cos (juce::MathConstants<float>::pi * beats);
        return { pivot, pivot + juce::Point<float> (length * std::sin (angle), -length * std::cos (angle)) };
    }
}
