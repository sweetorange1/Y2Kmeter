#pragma once

#include "source/ui/LiquidGlass.h"

namespace PinkXP::SignalChrome
{
    using Rect = juce::Rectangle<int>;
    using Button = Liquid::Button;

    inline bool enabled() noexcept
    {
        const auto skin = getCurrentSkin();
        return (skin == SkinId::neon || skin == SkinId::crt)
            && (! isChromaKeySkin() || isOsWindowTransparentBackdrop());
    }

    juce::Colour titleInk();
    void drawBand (juce::Graphics&, Rect, bool app = false);
    void drawMark (juce::Graphics&, Rect, ModuleType);
    void drawAction (juce::Graphics&, Button);
    void drawTitle (juce::Graphics&, Rect, const juce::String&, float height, const ModuleType* module = nullptr);
    void drawPanel (juce::Graphics&, Rect bounds, Rect title, Rect plot, ModuleType,
                    const juce::String&, Button settings, Button dock, Button close, bool dragging);
}
