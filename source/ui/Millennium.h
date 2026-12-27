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
    // Empty for a rectangular frame. Insets follow its inner contour.
    juce::Path frameOutline (Box, float inset = .85f);
    void drawFrame (juce::Graphics&, Box, juce::Colour, Relief);
    void drawKey (juce::Graphics&, Box, juce::Colour, Relief);
    void drawBand (juce::Graphics&, Box, bool module, int labelWidth, int moduleType = 0, int rightInsetPx = 0);
    void drawPhoneDisplayRim (juce::Graphics&, Box bounds, Box plot);
    void drawTrioDisplayRim (juce::Graphics&, Box bounds, Box plot);
    void drawCassette (juce::Graphics&, Box, bool playing);
    void drawShell (juce::Graphics&, Box bounds, Box title, Box plot, int moduleType);
    void drawPhotoLabel (juce::Graphics&, Box);
    void drawMark (juce::Graphics&, Box, juce::Colour, bool active = true);
    void drawCell (juce::Graphics&, Box, juce::Colour, bool lit);
    void desktopDetail (juce::Graphics&, Box);
    juce::Image workspaceLogo (SkinId);
}
