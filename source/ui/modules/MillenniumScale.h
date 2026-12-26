#pragma once

#include "source/ui/modules/LabRenderUtils.h"

// Small registration marks on the instrument, never on a live sample. Use
// exactly the same integer cells in the software and direct GL renderers.
namespace PinkXP::Millennium::Scale
{
    inline bool enabled() noexcept
    {
        return isMillenniumSkin (getCurrentSkin()) && ! isChromaKeySkin() && ! shouldHideModuleGuides();
    }

    template <class Surface>
    void mark (Surface& target, float cx, float cy, juce::Colour colour)
    {
        const int x = juce::roundToInt (cx) - 2;
        const int y = juce::roundToInt (cy) - 2;
        const auto rect = [&] (int dx, int dy, int w, int h)
        {
            const juce::Rectangle<int> r (x + dx, y + dy, w, h);
            if constexpr (std::is_same_v<Surface, juce::Graphics>)
            {
                target.setColour (colour);
                target.fillRect (r);
            }
            else
                GlDirectModuleBase::appendQuad (target, r.toFloat(), colour);
        };
        switch (getCurrentSkin())
        {
            case SkinId::blueberryMD: // slotted cartridge stud
                rect (1, 0, 3, 1); rect (0, 1, 5, 1);
                rect (0, 2, 1, 1); rect (4, 2, 1, 1);
                rect (0, 3, 5, 1); rect (1, 4, 3, 1);
                break;
            case SkinId::midnightVCD: // chapter cue
                rect (0, 0, 1, 5); rect (1, 1, 2, 3); rect (3, 2, 2, 1);
                break;
            case SkinId::dolphinDeck: // VFD segments
                rect (0, 2, 1, 3); rect (2, 0, 1, 5); rect (4, 1, 1, 4);
                break;
            case SkinId::purikura: // single cut-paper sparkle
                rect (2, 0, 1, 1); rect (1, 1, 3, 1); rect (0, 2, 5, 1);
                rect (1, 3, 3, 1); rect (2, 4, 1, 1);
                break;
            case SkinId::basementRave: // ticket punch
                rect (0, 0, 2, 5); rect (3, 0, 1, 5);
                break;
            case SkinId::flipPhone: // LCD
                for (int i : { 0, 3 }) for (int j : { 0, 3 }) rect (i, j, 2, 2);
                break;
            default: break;
        }
    }

    template <class Surface>
    void diamond (Surface& target, float cx, float cy, float radius)
    {
        if (radius < 28.f) return;
        const auto ink = readableInkOn (content).withAlpha (.46f);
        for (const auto offset : { -.5f * radius, .5f * radius })
        {
            mark (target, cx + offset, cy, ink);
            mark (target, cx, cy + offset, ink);
        }
    }

    template <class Surface>
    void radar (Surface& target, float cx, float baseY, float r45)
    {
        if (r45 < 20.f) return;
        const auto ink = readableInkOn (content).withAlpha (.60f);
        mark (target, cx - r45, baseY - r45, ink);
        mark (target, cx + r45, baseY - r45, ink);
    }
}
