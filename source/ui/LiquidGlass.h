#pragma once

#include "source/ui/PinkXPStyle.h"

enum class ModuleType;

namespace PinkXP::Liquid
{
    using Rect = juce::Rectangle<int>;

    inline bool enabled() noexcept
    {
        // Alpha windows still render the selected material. Only the green matte
        // and a clean wallpaper overlay need the keyed renderer.
        return getCurrentSkin() == SkinId::glass
            && (! isChromaKeySkin() || isOsWindowTransparentBackdrop());
    }

    // A retained instrument backplate is independent of the window's alpha.
    inline bool keepsBackplate() noexcept { return enabled() && ! shouldHideModuleBackplate(); }

    // All layout, hit testing and GL viewport calculations use these logical bounds.
    bool spacious (Rect bounds) noexcept;
    int shellRadius (Rect bounds) noexcept;
    // Restrict all module layers to the physical lens, leaving parent pixels untouched.
    void clipShell (juce::Graphics&, Rect bounds);
    Rect titleBounds (Rect bounds) noexcept;
    Rect plotBounds (Rect bounds) noexcept;

    enum class Glyph { settings, popOut, dock, close, pin, minimise, previous, next };
    struct Button
    {
        Rect bounds;
        Glyph glyph;
        bool hovered, down, active = false;
    };

    struct Panel
    {
        // Keep only the narrow optical strips. The plot and its pixels stay with the module.
        juce::Image top, bottom;
        juce::uint32 generation = 0;
        int width = 0, height = 0, inset = 0, radiusCached = 0, baseHeight = 0, bevelDepth = 0, pointerX = -1;
        juce::Point<int> origin;
        bool transmitted = false, waterfallCached = false;
        void drawCorners (juce::Graphics&, Rect bounds, Rect contentArea) const;
        void draw (juce::Graphics&, Rect bounds, Rect title, Rect contentArea,
                   juce::Point<int> canvasOrigin, ModuleType, const juce::String& titleText,
                   const Button& settings, const Button& dock, const Button& close,
                   bool direct, bool dragging);
    };

    juce::Colour textColour();
    void drawBar (juce::Graphics&, Rect, bool toolbar);
    void drawMark (juce::Graphics&, Rect);
    void drawSignalMark (juce::Graphics&, Rect, ModuleType, juce::Colour);
    void drawAction (juce::Graphics&, Button);
    void drawGlyph (juce::Graphics&, Button, juce::Colour);
    void drawActions (juce::Graphics&, Button left, Button middle, Button right);
    void drawControl (juce::Graphics&, Rect, juce::Colour base, bool down, bool hover,
                      bool active = false, bool recessed = false);
    void drawFloatingPlate (juce::Graphics&, Rect);

    // Shared by the built-in player, module-specific controls and transient overlays.
    // An explicit base colour keeps HUDs readable on top of live video.
    enum class Surface { panel, band, well, key, bead };
    void drawSurface (juce::Graphics&, juce::Rectangle<float>, Surface, juce::Colour base,
                      juce::Colour tint, float radius, float opacity = 1.f);
    void drawPopupPanel (juce::Graphics&, Rect, juce::Colour base, juce::Colour tint, int outline = 0);
    void clipPopupInterior (juce::Graphics&, Rect);
    void drawDeckShell (juce::Graphics&, Rect, int titleHeight, juce::Colour body, juce::Colour tint);
    void drawDialLight (juce::Graphics&, juce::Point<float> centre, float radius);
    void drawRecordKey (juce::Graphics&, Rect square, bool taking, float pressure);
    void drawSlider (juce::Graphics&, Rect, float value, juce::Colour tint, bool dragging,
                     float neutral = -1.f);

}
