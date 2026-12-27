#pragma once

#include "source/ui/LiquidGlass.h"

namespace PinkXP::Metal
{
    using Rect   = juce::Rectangle<int>;
    using Button = Liquid::Button;
    using Glyph  = Liquid::Glyph;

    inline bool enabled() noexcept
    {
        return getCurrentSkin() == SkinId::chrome
            && (! isChromaKeySkin() || isOsWindowTransparentBackdrop());
    }

    Rect titleBounds (Rect bounds) noexcept;
    Rect plotBounds (Rect bounds) noexcept;

    // pointerX is local to the component. Phase is a single 0..1 gesture, idle at both ends.
    void drawPanel (juce::Graphics&, Rect bounds, Rect title, Rect plot, ModuleType,
                    const juce::String& titleText, Button settings, Button dock, Button close,
                    bool dragging, float pointerX, float phase);
    void drawSample (juce::Graphics&, Rect, int variant);
    void drawPlate (juce::Graphics&, Rect); // plain caption for compact auxiliary windows
    void drawDeckCaption (juce::Graphics&, Rect inset);

    void drawBar (juce::Graphics&, Rect, bool toolbar, float pointerX = -1.f,
                  float phase = 0.f, int textWidth = 0, int decorationEnd = -1,
                  const ModuleType* module = nullptr);
    juce::Colour textColour();
    void drawMark (juce::Graphics&, Rect);
    // Shared by toolbar measurement and painting. The rounded ends are
    // part of the frame, not part of the text's usable width.
    int readoutInset (int height) noexcept;
    juce::Font readoutFont (const juce::String& shown, int height);
    juce::Colour drawReadout (juce::Graphics&, Rect);
    void drawSwatch (juce::Graphics&, Rect, juce::Colour, bool selected, bool hover, bool custom);
    void drawAction (juce::Graphics&, Button);
    void drawControl (juce::Graphics&, Rect, juce::Colour base, bool down,
                      bool hover, bool active = false);
}
