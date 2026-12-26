#pragma once
#include "source/ui/PinkXPStyle.h"

// Shared by the module frames, window strip, playback, popups and desktop.
// The selected palette supplies every ink. Never set a theme while painting.
namespace PinkXP::Millennium
{
    using Box = juce::Rectangle<int>;
    enum class Relief { raised, recessed, pressed };
    inline bool enabled() noexcept { return isMillenniumSkin (getCurrentSkin()); }
    juce::Colour titleBase() noexcept;
    juce::Colour titleInk() noexcept;
    juce::Colour edgeInk (juce::Colour) noexcept;
    void drawFrame (juce::Graphics&, Box, juce::Colour, Relief);
    void drawKey (juce::Graphics&, Box, juce::Colour, Relief);
    void drawBand (juce::Graphics&, Box, bool module, int labelWidth);
    void drawMark (juce::Graphics&, Box, juce::Colour, bool active = true);
    void drawCell (juce::Graphics&, Box, juce::Colour, bool lit);
    void desktopDetail (juce::Graphics&, Box);
    juce::Image workspaceLogo (SkinId);
}
