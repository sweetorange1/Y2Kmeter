#pragma once

#include "source/ui/LiquidGlass.h"
#include "source/ui/ModuleWorkspace.h"

namespace
{
    void check (bool, const juce::String&);
    void save (juce::Component&, const juce::String&);
    juce::Image renderTool (juce::Button&, int);
    bool different (const juce::Image&, const juce::Image&);

    void checkAudioPopupCorners()
    {
        using namespace PinkXP;
        const auto previousScale = uiScale();
        const auto previousStyle = getCurrentSkin();
        const auto previousBackdrop = getBackdropMode();
        applyBackdropMode (BackdropMode::normal);
        applySkin (SkinId::glass);

        // Probe all four quadrants in ARGB. Ignore the antialiased rim itself.
        // Testing only (0,0) misses a square header starting two pixels in.
        auto rounded = [] (const juce::Image& image, int radius)
        {
            if (! image.isValid() || radius < 4) return false;
            const auto w = image.getWidth(), h = image.getHeight();
            for (int x = 0; x < radius; ++x)
                for (int y = 0; y < radius; ++y)
                {
                    const int dx = radius - x, dy = radius - y;
                    if (dx * dx + dy * dy <= (radius + 1.25f) * (radius + 1.25f)) continue;
                    for (int px : { x, w - 1 - x })
                        for (int py : { y, h - 1 - y })
                            if (image.getPixelAt (px, py).getAlpha() > 10) return false;
                }
            // An empty or excessively rounded panel should also fail.
            for (int px : { radius, w - 1 - radius })
                for (int py : { 3, h - 4 })
                    if (image.getPixelAt (px, py).getAlpha() < 240) return false;
            return image.getPixelAt (w / 2, h / 2).getAlpha() >= 240;
        };
        auto validPanel = [&] (juce::Component& panel)
        {
            juce::Image frame (juce::Image::ARGB, panel.getWidth(), panel.getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics g (frame);
                panel.paintEntireComponent (g, true);
            }
            return ! panel.isOpaque() && rounded (frame, Liquid::shellRadius (panel.getLocalBounds()));
        };

        for (float scale : { 0.75f, 1.0f, 1.3f })
        {
            setUiScale (scale);
            const auto suffix = " at " + juce::String (juce::roundToInt (100 * scale)) + "%";
            ModuleWorkspace ws;
            ws.setLookAndFeel (&getPinkXPLookAndFeel());
            ws.setSize (1136, 680);
            ws.setAudioSourceUiVisible (true);
            juce::Array<ModuleWorkspace::AudioSourceItem> sources;
            sources.add ({ "Output", "loopback:default", true });
            sources.add ({ "Microphone", "input:default", false });
            sources.add ({ "Player", "app:player", true, { "App Audio Capture" } });
            ws.setAudioSourceItems (sources, "loopback:default");
            auto* trigger = dynamic_cast<juce::Button*> (ws.findChildWithID ("source-gain"));
            if (trigger) trigger->onClick();
            auto* panel = ws.findChildWithID ("source-gain-panel");
            const bool ready = trigger && panel && ws.isGainPopupVisible() && panel->getPeer() == nullptr;
            check (ready && validPanel (*panel), "Audio panel and title respect the glass corners" + suffix);
            if (! ready) continue;
            if (scale == 1.f) save (*panel, "18-audio-glass.png");

            bool states = true;
            for (auto* id : { "source-output", "source-mic", "source-app" })
            {
                auto* row = dynamic_cast<juce::Button*> (panel->findChildWithID (id));
                if (! row || ! row->isVisible() || row->getLocalBounds().isEmpty()) { states = false; continue; }
                const auto checked = row->getToggleState();
                const auto normal = renderTool (*row, 0);
                const auto hover = renderTool (*row, 1);
                const auto down = renderTool (*row, 2);
                const auto selected = renderTool (*row, 3);
                for (const auto& image : { normal, hover, down, selected })
                    states &= rounded (image, row->getHeight() / 2);
                states &= different (normal, hover) && different (hover, down) && different (normal, selected);
                row->setToggleState (checked, juce::dontSendNotification);
                row->setState (juce::Button::buttonNormal);
            }
            check (states, "Audio source rows keep rounded hover, press and selection" + suffix);

            // Exercise the same menu renderer used by the per-app submenu. A
            // highlighted first/last row must not fill the parent corners.
            auto& look = getPinkXPLookAndFeel();
            const int pad = look.getPopupMenuBorderSize(), rowH = ui (26);
            juce::Image menu (juce::Image::ARGB, ui (230), rowH * 2 + pad * 2, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (menu);
                look.drawPopupMenuBackground (g, menu.getWidth(), menu.getHeight());
                for (int i = 0; i < 2; ++i)
                    look.drawPopupMenuItem (g, { pad, pad + i * rowH, menu.getWidth() - pad * 2, rowH },
                                            false, true, true, i == 0, false, "Player", {}, nullptr, nullptr);
            }
            check (rounded (menu, Liquid::shellRadius (menu.getBounds())), "App submenu glass corners" + suffix);

            const int fullHeight = panel->getHeight();
            ws.dismissAudioPanel();
            ws.setPluginHostMode (true);
            ws.setAudioSourceUiVisible (false);
            trigger->onClick();
            check (ws.isGainPopupVisible() && panel->getHeight() < fullHeight && validPanel (*panel),
                   "Gain-only panel keeps the same glass radius" + suffix);
            if (scale == 1.f) save (*panel, "18-audio-glass-gain.png");
            // Paint the glass itself in the alpha pipeline, independent of
            // the hover visibility of the parent toolbar (no native window).
            applyBackdropMode (BackdropMode::transparentClickThrough);
            auto* overlay = ws.findChildWithID ("source-gain-panel");
            check (Liquid::enabled() && overlay && validPanel (*overlay),
                   "Glass gain overlay preserves alpha in transparent mode" + suffix);
            applyBackdropMode (BackdropMode::normal);
            ws.dismissAudioPanel();
            ws.setLookAndFeel (nullptr);
        }
        setUiScale (previousScale);
        applySkin (previousStyle);
        applyBackdropMode (previousBackdrop);
    }
}
