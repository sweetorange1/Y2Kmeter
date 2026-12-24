#pragma once

#include "source/ui/LiquidGlass.h"

// Both desktops deliberately share the existing pixel skin, geometry and palette.
// The choice only affects window chrome, popups and their controls.
namespace PinkXP::Desktop
{
    using Rect = juce::Rectangle<int>;
    using Button = Liquid::Button;
    using Glyph = Liquid::Glyph;

    inline bool enabled() noexcept
    {
        return getCurrentSkin() == SkinId::pinkXP
            && (! isChromaKeySkin() || isOsWindowTransparentBackdrop());
    }
    inline bool luna() noexcept { return getSkinVariant (SkinId::pinkXP) == 1; }

    juce::Colour textColour();
    juce::Colour bodyInk();
    juce::Colour menuPaper();
    juce::Colour menuHighlight();
    juce::Colour dialogPaper();

    void drawBar (juce::Graphics&, Rect);
    void drawDeckCaption (juce::Graphics&, Rect inset);
    void drawMark (juce::Graphics&, Rect);
    void drawModuleMark (juce::Graphics&, Rect, ModuleType);
    void drawAction (juce::Graphics&, Button);
    void drawSample (juce::Graphics&, Rect, int variant);
    void drawPanel (juce::Graphics&, Rect bounds, Rect title, Rect plot, ModuleType,
                    const juce::String& titleText, Button settings, Button dock, Button close,
                    bool dragging);

    void dialogFrame (juce::Graphics&, Rect);
    void drawControl (juce::Graphics&, Rect, juce::Colour base, bool down, bool hover, bool active = false);
    void drawCheck (juce::Graphics&, Rect, bool checked, bool down, bool hover);
    void drawNoticeSymbol (juce::Graphics&, Rect);
}
