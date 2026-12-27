#pragma once

#include "source/ui/SkinCraft.h"

namespace PinkXP
{
    // Shared by the cached workspace and the off-line exporter. The small
    // surface marks always sit on the user's grid. Snapping is independent.
    inline void drawGridDots (juce::Image& image, juce::Rectangle<int> canvas, int step)
    {
        canvas = canvas.getIntersection (image.getBounds());
        if (step <= 0 || canvas.isEmpty()) return;
        jassert (image.getFormat() == juce::Image::ARGB);
        const auto frame = getSkinTokens().frameStyle;
        float alpha = frame == FrameStyle::pixelBevel ? .35f :
                     (frame == FrameStyle::modernStudio || frame == FrameStyle::frostedGlass) ? .20f : .28f;
        int strideX = step * 2, strideY = step;
        switch (getCurrentSkin())
        {
            case SkinId::purikura: return; // Keep the paper free of repeated dots.
            case SkinId::blueberryMD: alpha = .20f; strideY *= 2; break;
            case SkinId::midnightVCD: alpha = .22f; strideX *= 2; break;
            case SkinId::dolphinDeck: alpha = .16f; strideY *= 2; break;
            case SkinId::basementRave: alpha = .29f; strideX *= 2; strideY *= 2; break;
            case SkinId::airPop: alpha = .14f; strideY *= 2; break;
            case SkinId::miniDV: alpha = .23f; strideX = step; break;
            case SkinId::redline: alpha = .16f; strideX *= 2; strideY *= 2; break;
            case SkinId::flipPhone: alpha = .28f; strideY *= 2; break;
            default: break;
        }
        const auto colour = pink200.withAlpha (alpha);
        juce::PixelARGB dot (colour.getAlpha(), colour.getRed(), colour.getGreen(), colour.getBlue());
        dot.premultiply();
        juce::Image::BitmapData data (image, juce::Image::BitmapData::readWrite);
        for (int y = canvas.getY(); y < canvas.getBottom(); y += strideY)
        {
            auto* row = reinterpret_cast<juce::PixelARGB*> (data.getLinePointer (y));
            for (int x = canvas.getX(); x < canvas.getRight(); x += strideX)
                row[x].blend (dot);
        }
    }
}
