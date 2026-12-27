#pragma once

#include "source/ui/LiquidGlass.h"

namespace PinkXP::Paper
{
    using Rect = juce::Rectangle<int>;
    using Button = Liquid::Button;
    using Glyph = Liquid::Glyph;

    inline bool enabled() noexcept
    {
        return getCurrentSkin() == SkinId::modern
            && (! isChromaKeySkin() || isOsWindowTransparentBackdrop());
    }

    juce::Colour paper();
    juce::Colour accent();
    juce::Colour textColour();
    juce::Colour ruleColour();
    juce::Font numberFont (float height);
    void drawBar (juce::Graphics&, Rect, bool toolbar, const ModuleType* module = nullptr);
    void drawAction (juce::Graphics&, Button);
    void drawControl (juce::Graphics&, Rect, juce::Colour base, bool down, bool hover, bool active = false);
    void drawSwatch (juce::Graphics&, Rect, juce::Colour fill, bool current, bool hovered, bool cornerMark);
    void drawPanel (juce::Graphics&, Rect bounds, Rect title, Rect plot, ModuleType,
                    int position, const juce::String&, Button settings, Button dock, Button close, bool dragging);
}
