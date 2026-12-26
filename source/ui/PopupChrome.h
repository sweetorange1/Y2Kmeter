#pragma once

#include "source/ui/LiquidGlass.h"

namespace y2k::ui::popup
{
    using Rect = juce::Rectangle<int>;

    // The same inner rectangle drives paint, pointer hit testing and keyboard focus.
    inline Rect layoutTitle (Rect inner, PinkXP::TitleBarCloseButton& close)
    {
        const auto bar = inner.removeFromTop (PinkXP::meterTitleHeight());
        close.setBounds (PinkXP::computeTitleBarCloseButtonBounds (bar, PinkXP::kDefaultTitleBarCloseSizePx, 6));
        return bar;
    }

    inline void drawFrame (juce::Graphics& g, Rect bounds)
    {
        if (PinkXP::Liquid::enabled())
        {
            PinkXP::Liquid::drawPopupPanel (g, bounds, PinkXP::face, PinkXP::accent2);
            return;
        }
        g.fillAll (PinkXP::face);
        g.setColour (PinkXP::dark);
        g.drawRect (bounds, 2);
    }

    inline void drawTitle (juce::Graphics& g, Rect bar, const juce::String& title, float height = 11.f)
    {
        if (! PinkXP::Liquid::enabled())
        {
            PinkXP::drawPinkTitleBar (g, bar, title, height);
            return;
        }

        // The clipped outer shell owns the curved rim. A standalone glass bar
        // would introduce a second pair of rounded corners against the body.
        using PinkXP::ui;
        PinkXP::Liquid::drawSurface (g, bar.toFloat(), PinkXP::Liquid::Surface::band,
                                     PinkXP::face, PinkXP::sel, 0.f);
        PinkXP::Liquid::drawMark (g, bar.withTrimmedLeft (ui (8)).withWidth (ui (16)));
        g.setColour (PinkXP::Liquid::textColour());
        PinkXP::SymbolGlyphs::drawText (g, title, bar.withTrimmedLeft (ui (28)).withTrimmedRight (ui (30)),
                                        juce::Justification::centredLeft, PinkXP::captionFont (title, height));
    }

    // JUCE restores a parent's paint clip before its children draw. Clip the
    // whole viewport, including the scrollbar, in the non-scrolling shell's
    // coordinates without caching any pixels across theme changes.
    struct ViewportClip final : juce::CachedComponentImage
    {
        explicit ViewportClip (juce::Viewport& target) : view (target) {}
        void paint (juce::Graphics& g) override
        {
            juce::Graphics::ScopedSaveState state (g);
            if (auto* shell = view.getParentComponent(); shell && PinkXP::Liquid::enabled())
                PinkXP::Liquid::clipPopupInterior (g, view.getLocalArea (shell, shell->getLocalBounds()));
            view.paintEntireComponent (g, false);
        }
        bool invalidateAll() override { return true; }
        bool invalidate (const Rect&) override { return true; }
        void releaseResources() override {}
        juce::Viewport& view;
    };
}
