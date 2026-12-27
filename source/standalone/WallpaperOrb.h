#pragma once

#include "source/ui/SkinCraft.h"
#include <cmath>
#include "source/ui/MillenniumGlyphs.h"

namespace y2k::standalone
{
// Draw in a 50-unit square. Deliberately leave the desktop untouched outside
// each silhouette, including during the console's shrink animation.
inline void paintWallpaperOrb (juce::Graphics& g, juce::Rectangle<int> bounds,
                               float hover, bool pressed, bool dragging,
                               bool closeHovered = false, bool closePressed = false)
{
    using namespace juce;
    using PinkXP::Craft::readableAccentOn;
    using PinkXP::SkinId;
    const int side = jmin (bounds.getWidth(), bounds.getHeight());
    if (side <= 0)
        return;

    Graphics::ScopedSaveState state (g);
    const auto box = bounds.withSizeKeepingCentre (side, side);
    g.reduceClipRegion (box);
    g.addTransform (AffineTransform::scale ((float) side / 50.f).translated ((float) box.getX(), (float) box.getY()));

    const auto skin = PinkXP::getCurrentSkin();
    const bool luna = skin == SkinId::pinkXP && PinkXP::getSkinVariant (skin) == 1;
    const bool mercury = skin == SkinId::chrome && PinkXP::getSkinVariant (skin) == 1;
    const bool blocky = skin == SkinId::pixelClassic || skin == SkinId::crt || PinkXP::isMillenniumSkin (skin)
                     || (skin == SkinId::pinkXP && ! luna);
    const float hot = pressed || dragging ? 1.f : jlimit (0.f, 1.f, hover);
    const auto white = Colours::white;
    const auto black = Colours::black;
    const auto accent = PinkXP::sel.withAlpha (1.f);
    const auto shell = PinkXP::face.withAlpha (1.f).interpolatedWith (accent, .12f * hot);
    const auto screen = Colour (0xff070915).interpolatedWith (accent, .09f + .055f * hot);
    const auto light = readableAccentOn (accent, screen, 6.f);
    const auto second = readableAccentOn (PinkXP::accent2, screen, 7.f);
    const auto rim = screen.interpolatedWith (white, .13f);
    const auto rect = [&] (int x, int y, int w, int h, Colour c)
    {
        g.setColour (c);
        g.fillRect (x, y, w, h);
    };
    const auto dot = [&] (float x, float y, float r, Colour c)
    {
        g.setColour (c);
        g.fillEllipse (x - r, y - r, 2.f * r, 2.f * r);
    };
    const auto ledBank = [&] (int left, int bottom, int step, int width)
    {
        constexpr int heights[] { 7, 13, 18, 11, 15 };
        constexpr int changes[] { 6, -5, -4, 7, -6 };
        for (int i = 0; i < 5; ++i)
        {
            const int h = heights[i] + roundToInt ((float) changes[i] * hot);
            const int x = left + i * step;
            rect (x, bottom - h, width, h, (i & 1) ? second : light);
            rect (x, bottom - h - 2, width, 1, white);
        }
    };

    // A press depresses the face. Dragging lifts it back out and replaces
    // the close affordance with a grip, so a drop cannot look like a close.
    g.saveState();
    if (pressed && ! dragging)
        g.addTransform (AffineTransform::translation (0.f, 1.f));

    if (skin == SkinId::pixelClassic)
    {
        // The original mini desktop CRT, now a cut-out sprite with a stand.
        const auto plastic = shell.interpolatedWith (white, .34f);
        rect (16, 35, 18, 10, screen); rect (11, 42, 28, 6, screen);
        rect (18, 37, 14, 6, plastic.darker (.34f));
        rect (13, 43, 24, 3, plastic); rect (14, 43, 22, 1, white);
        rect (4, 3, 42, 36, screen); rect (2, 5, 46, 32, screen);
        rect (5, 5, 40, 32, plastic); rect (4, 6, 42, 30, plastic);
        rect (5, 5, 40, 1, white); rect (4, 6, 1, 29, white);
        rect (7, 8, 36, 24, rim); rect (8, 9, 34, 22, screen);
        ledBank (10, 30, 6, 5);
        for (int y = 12; y < 30; y += 3)
            rect (8, y, 34, 1, black.withAlpha (.38f));
        for (int x = 9; x < 21; x += 3)
            rect (x, 33, 1, 2, rim);
        rect (36, 33, 6, 2, screen); rect (37, 33, 4, 1, light);
    }
    else if (skin == SkinId::pinkXP)
    {
        // Win95 bevels and a tiny title strip versus a glossy Luna task tile.
        const float round = luna ? 7.f : 0.f;
        const auto title = accent.interpolatedWith (Colour (0xff1456ca), luna ? .60f : 0.f);
        const auto body = shell.interpolatedWith (white, .28f);
        g.setColour (screen);
        g.fillRoundedRectangle (2.f, 3.f, 46.f, 44.f, round);
        g.setColour (body);
        g.fillRoundedRectangle (3.f, 4.f, 44.f, 42.f, round);
        if (luna)
        {
            ColourGradient band (title.brighter (.6f), 0, 4, title.darker (.35f), 0, 16, false);
            band.addColour (.22, title.interpolatedWith (white, .38f));
            band.addColour (.55, title);
            g.setGradientFill (band);
            g.fillRoundedRectangle (3, 4, 44, 14, 6);
            rect (3, 14, 44, 3, title.darker (.28f));
        }
        else
        {
            rect (3, 4, 44, 1, white); rect (3, 5, 1, 40, white);
            rect (4, 45, 43, 1, rim); rect (46, 5, 1, 40, rim);
            rect (5, 6, 40, 9, title);
        }
        const auto label = PinkXP::readableInkOn (title);
        for (int x = 8; x < 23; x += 4)
            rect (x, 9, 2, 3, label);
        rect (35, 8, 7, 5, body); rect (36, 9, 5, 3, title);
        g.setColour (screen);
        g.fillRoundedRectangle (6, 18, 38, 24, luna ? 3.f : 0.f);
        ledBank (9, 40, 7, 4);
    }
    else if (skin == SkinId::chrome)
    {
        // Two different instruments share a polished, horizon-reflecting rim.
        const auto steel = Colour (0xffa2b1c8).interpolatedWith (accent, .22f);
        ColourGradient metal (white, 17, 2, steel, 33, 48, false);
        metal.addColour (.21, steel.brighter (.24f));
        metal.addColour (.46, white);
        metal.addColour (.49, steel.darker (1.1f));
        metal.addColour (.76, steel);
        metal.addColour (.92, white);
        if (mercury)
        {
            dot (25, 25, 24, rim);
            g.setGradientFill (metal);
            g.fillEllipse (2, 2, 46, 46);
            ColourGradient lens (screen, 22, 20, steel, 25, 44, true);
            lens.addColour (.72, screen.interpolatedWith (steel, .18f));
            g.setGradientFill (lens);
            g.fillEllipse (6, 6, 38, 38);
            // Counter-rotating reflections on the liquid-metal bearing.
            for (const float start : { .24f, 3.38f })
            {
                Path arc;
                arc.addArc (4, 4, 42, 42, start + hot, start + hot + 1.3f, true);
                g.setColour (white);
                g.strokePath (arc, PathStrokeType (1.65f));
            }
            Path wave;
            wave.startNewSubPath (11, 26);
            wave.cubicTo (20, 26, 16, 16 - hot * 5, 21, 16 - hot * 5);
            wave.cubicTo (27, 16 - hot * 5, 23, 34 + hot * 4, 29, 34 + hot * 4);
            wave.cubicTo (34, 34 + hot * 4, 30, 24, 39, 24);
            g.setColour (light);
            g.strokePath (wave, PathStrokeType (4.f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (white);
            g.strokePath (wave, PathStrokeType (1.2f));
        }
        else
        {
            g.setColour (screen);
            g.fillRoundedRectangle (2, 5, 46, 40, 6);
            g.setGradientFill (metal);
            g.fillRoundedRectangle (3, 6, 44, 38, 5);
            g.setColour (screen);
            g.fillRoundedRectangle (6, 11, 38, 25, 4);
            for (int i = -4; i <= 4; ++i)
            {
                const float angle = (float) i * .204f;
                const float sx = std::sin (angle), cy = std::cos (angle);
                const float inner = i % 2 == 0 ? 16.f : 18.f;
                g.setColour (i >= 2 ? light : white);
                g.drawLine (25 + sx * inner, 34 - cy * inner, 25 + sx * 20, 34 - cy * 20, 1.75f);
            }
            const float needle = -.48f + hot * 1.04f;
            g.setColour (light);
            g.drawLine (25, 34, 25 + 19 * std::sin (needle), 34 - 19 * std::cos (needle), 2.2f);
            dot (25, 34, 3, rim); dot (25, 34, 1.6f, white);
            for (const int x : { 8, 39 })
                rect (x, 39, 3, 1, rim);
        }
    }
    else if (skin == SkinId::modern)
    {
        const auto paper = shell.interpolatedWith (PinkXP::content, .68f).withAlpha (1.f);
        const auto pencil = PinkXP::readableInkOn (paper, 7.f);
        const auto marker = readableAccentOn (accent, paper, 4.5f);
        g.setColour (pencil);
        g.fillRoundedRectangle (2, 2, 46, 46, 12);
        g.setColour (paper);
        g.fillRoundedRectangle (3, 3, 44, 44, 11);
        // Three mixer faders with independent travel.
        for (int i = -1; i <= 1; ++i)
        {
            const float x = 25.f + (float) i * 10.f;
            const float y = i == 0 ? 17.f + hot * 13.f
                                   : 29.f - (float) i * 3.f - hot * 10.f;
            g.setColour (pencil);
            g.fillRoundedRectangle (x - 1.2f, 11.f, 2.4f, 27.f, 1.2f);
            dot (x, y, 4.8f, paper);
            dot (x, y, 3.9f, i == 0 ? marker : pencil);
            dot (x, y, 1.4f, paper);
        }
    }
    else if (skin == SkinId::glass)
    {
        // Frosted glass with a dark internal lens. Keep the white reflection
        // on the upper rim so the central signal stays legible over any desktop.
        dot (25, 25, 24, screen.withAlpha (.79f));
        ColourGradient glass (white, 12, 5, accent, 32, 45, false);
        glass.addColour (.27, shell.interpolatedWith (white, .47f));
        glass.addColour (.64, accent.interpolatedWith (white, .14f));
        glass.addColour (.93, shell);
        g.setGradientFill (glass);
        g.fillEllipse (2, 2, 46, 46);
        ColourGradient lens (screen, 25, 25, accent, 25, 46, true);
        lens.addColour (.65, screen.interpolatedWith (accent, .15f));
        g.setGradientFill (lens);
        g.fillEllipse (5, 5, 40, 40);
        for (int i = -2; i <= 2; ++i)
        {
            const float h = (i == 0 ? 22.f - 7.f * hot
                           : std::abs (i) == 1 ? 13.f + 7.f * hot : 6.f + 3.f * hot);
            g.setColour (i == 0 ? white : light.interpolatedWith (white, .55f));
            g.fillRoundedRectangle (23.f + (float) i * 5.5f, 25.f - h * .5f, 4.f, h, 2.f);
        }
        Path gloss;
        gloss.addArc (5, 5, 40, 40, -1.18f + .44f * hot, .14f + .44f * hot, true);
        g.setColour (white.withAlpha (.89f));
        g.strokePath (gloss, PathStrokeType (2.5f, PathStrokeType::curved, PathStrokeType::rounded));
        dot (9.f + hot * 3.f, 16.f - hot * 3.f, 1.55f, white);
        g.setColour (white.withAlpha (.74f));
        g.drawEllipse (2.5f, 2.5f, 45, 45, 1);
    }
    else if (skin == SkinId::neon)
    {
        Path plate;
        plate.startNewSubPath (13, 3);
        plate.lineTo (42, 3); plate.lineTo (47, 8); plate.lineTo (47, 37);
        plate.lineTo (37, 47); plate.lineTo (8, 47); plate.lineTo (3, 42); plate.lineTo (3, 13);
        plate.closeSubPath();
        g.setColour (screen);
        g.fillPath (plate);
        g.setColour (light.withAlpha (.20f));
        g.strokePath (plate, PathStrokeType (4.f));
        g.setGradientFill (ColourGradient (light, 4, 7, second, 36, 47, false));
        g.strokePath (plate, PathStrokeType (1.4f));
        for (int x = 14; x < 26; x += 4)
        {
            g.setColour (light);
            g.drawLine ((float) x, 8, (float) x + 2, 5, 1.5f);
        }
        Path pulse;
        pulse.startNewSubPath (7, 28); pulse.lineTo (15, 28);
        pulse.lineTo (21, 15 - 4 * hot); pulse.lineTo (27, 36 + 3 * hot);
        pulse.lineTo (33, 22 - 3 * hot); pulse.lineTo (37, 28); pulse.lineTo (43, 28);
        g.setColour (second.withAlpha (.28f));
        g.strokePath (pulse, PathStrokeType (6.f, PathStrokeType::curved));
        g.setColour (light);
        g.strokePath (pulse, PathStrokeType (3.25f, PathStrokeType::curved));
        g.setColour (white);
        g.strokePath (pulse, PathStrokeType (1.2f));
        rect (31, 42, 7, 2, second);
    }
    else if (PinkXP::isMillenniumSkin (skin))
    {
        // The same editable palette as the live panels. Limit each drawing to
        // the inset square, leaving a clear background around the silhouette.
        const auto paper = PinkXP::content.withAlpha (1.f);
        const auto ink = PinkXP::readableInkOn (paper, 6.f);
        const auto led = readableAccentOn (PinkXP::chartAnchor, paper, 4.5f);
        const auto peak = readableAccentOn (PinkXP::accent2, paper, 4.5f);
        const auto key = PinkXP::readableInkOn (shell, 5.f);
        switch (skin)
        {
            case SkinId::blueberryMD:
            {
                rect (3, 6, 44, 39, screen);
                rect (5, 8, 40, 35, shell);
                rect (11, 11, 18, 4, accent);
                rect (32, 11, 9, 4, paper);
                rect (33 + roundToInt (3.f * hot), 12, 4, 2, peak);
                rect (8, 18, 34, 16, paper);
                for (int row = 0; row < 2; ++row)
                {
                    const int n = 5 + row * 2 + roundToInt (2.f * hot);
                    for (int i = 0; i < n; ++i)
                    {
                        const auto c = i == n - 1 ? peak : led;
                        rect (12 + 3 * i, 21 + row * 6, 2, 2, c);
                        rect (11 + 3 * i, 23 + row * 6, 2, 2, c);
                    }
                }
                for (int x : { 7, 40 })
                {
                    rect (x, 37, 3, 3, key);
                    rect (x + 1, 38, 1, 1, shell);
                }
                for (int x = 16; x < 34; x += 4) rect (x, 37, 2, 3, key);
                break;
            }
            case SkinId::midnightVCD:
            {
                rect (2, 8, 46, 34, ink);
                rect (4, 10, 42, 30, paper);
                for (int i = -4; i <= 4; ++i)
                    rect (8, 17 + i, 10 - std::abs (i) * 2, 1, readableAccentOn (accent, paper, 5.f));
                for (int x : { 26, 30, 36, 40 }) rect (x, 14, 2, 6, ink);
                for (int row = 0; row < 2; ++row)
                    for (int i = 0; i < 7; ++i)
                    {
                        const auto c = i < 2 + 2 * row + roundToInt (3.f * hot) ? peak : ink;
                        rect (8 + i * 5, 25 + row * 7, 4, 4, c);
                    }
                break;
            }
            case SkinId::dolphinDeck:
            {
                rect (1, 10, 48, 32, shell);
                rect (3, 12, 44, 22, paper);
                constexpr int values[] { 2, 4, 3, 1, 2, 1, 2, 1, 3, 4 };
                for (int i = 0; i < 10; ++i)
                {
                    const int n = values[i] + roundToInt (hot * (i % 3 == 0 ? 1.f : -1.f));
                    for (int j = 0; j < n; ++j)
                        rect (6 + i * 4, 31 - j * 3, 3, 2, led);
                    rect (6 + i * 4, 31 - n * 3, 3, 1, peak);
                }
                const int y = 21 - roundToInt (hot * 4.f);
                rect (14, y + 1, 4, 2, led); rect (17, y - 2, 12, 4, led);
                rect (21, y - 4, 5, 2, led); rect (19, y - 1, 1, 1, paper);
                rect (29, y, 3, 3, led); rect (31, y + 3, 2, 3, led); rect (30, y + 6, 6, 1, led);
                for (int x = 5; x < 43; x += 7) rect (x, 36, 5, 3, key);
                break;
            }
            case SkinId::purikura:
            {
                rect (5, 5, 40, 41, ink); rect (7, 7, 36, 37, paper);
                rect (9, 9, 32, 28, shell);
                const auto heart = readableAccentOn (accent, shell, 3.f);
                const int y = 18 - roundToInt (2.f * hot);
                rect (15, y - 3, 8, 3, heart); rect (27, y - 3, 8, 3, heart);
                rect (13, y, 24, 6, heart); rect (16, y, 3, 3, key);
                for (int i = 0; i < 4; ++i) rect (15 + 2 * i, y + 6 + 2 * i, 20 - 4 * i, 2, heart);
                rect (35, 7, 3, 13, peak); rect (30, 12, 13, 3, peak);
                for (int x = 12; x < 40; x += 5) rect (x, 39, 3, 2, led);
                break;
            }
            case SkinId::basementRave:
            {
                rect (2, 9, 46, 32, ink); rect (4, 11, 42, 28, paper);
                rect (6, 13, 27, 5, ink);
                for (int i = 0; i < 8; ++i)
                {
                    const int n = 7 + (i * 7 + roundToInt (7.f * hot)) % 10;
                    rect (6 + i * 4, 36 - n, 1 + i % 3, n, ink);
                }
                for (int y = 12; y < 37; y += 5) rect (37, y, 1, 3, ink);
                rect (40, 13, 4, 23, peak);
                break;
            }
            case SkinId::flipPhone:
            {
                rect (10, 5, 30, 42, ink); rect (12, 7, 26, 38, shell);
                rect (33, 1, 5, 7, ink); rect (14, 10, 22, 18, paper);
                for (int i = 0; i < 4; ++i)
                    rect (16 + 3 * i, 24 - 3 * i, 2, 2 + 3 * i, i < 2 + roundToInt (2.f * hot) ? ink : ink.withAlpha (.21f));
                rect (29, 12, 5, 3, ink); rect (12, 30, 26, 2, key);
                for (int y : { 34, 38, 42 }) for (int x : { 15, 23, 31 }) rect (x, y, 4, 2, key);
                break;
            }
            case SkinId::airPop:
            {
                // Heat-sealed float with an air valve and a rising bubble EQ.
                dot (25,25,22,ink); dot (25,25,20.5f,shell);
                dot (25,25,17,key); dot (25,25,16,paper);
                for (int i = 0; i < 3; ++i)
                {
                    const float x = 18.f + i*7.f;
                    const float h = i == 1 ? 15.f-4.f*hot : 7.f+2.f*i+5.f*hot;
                    g.setColour (i == 1 ? peak : led);
                    g.fillRoundedRectangle (x-2.6f,34.f-h,5.2f,h,2.55f);
                    dot (x,31.f-h,2.f,i == 1 ? led : peak);
                    dot (x-.55f,30.4f-h,.7f,white);
                }
                dot (12,12,2.4f,white); dot (16,9,1.2f,white);
                dot (37,39,6,key); dot (37,39,5,shell);
                dot (37,39,3,key); dot (37,39,1.3f,paper);
                break;
            }
            case SkinId::miniDV:
            {
                // A flip-out viewfinder, zoom bars and a real cassette window.
                rect (4,7,42,37,ink); rect (5,8,40,35,shell);
                rect (7,10,36,22,paper);
                const int focus = roundToInt (hot*3.f);
                for (int sign : { -1,1 })
                {
                    const int x = 25 + sign*(13-focus);
                    rect (x,14,1,3,ink); rect (x,25,1,3,ink);
                    for (int y : {14,27}) rect (x-(sign>0?3:0),y,4,1,ink);
                }
                dot (25,21,3.f+hot,readableAccentOn (accent,paper,4.5f));
                rect (24,20,2,2,paper);
                PinkXP::Millennium::drawCassette (g,{9,32,32,11},false);
                for (int i = 0; i < 4; ++i)
                    rect (14+i*3,5,2,2, i <= roundToInt (3.f*hot) ? second : rim);
                break;
            }
            case SkinId::redline:
            {
                // Recessed tachometer. Approach pulls its needle into redline.
                const auto zone = readableAccentOn (accent,paper,4.5f);
                dot (25,25,23,ink); dot (25,25,22,shell);
                dot (25,25,20,key); dot (25,25,19,paper);
                const juce::Point<float> hub (25,25);
                for (int i=0; i<=18; ++i)
                {
                    const auto angle = (i-9)*.26f;
                    g.setColour (i>=14 ? zone : ink);
                    g.drawLine (Line<float> (hub.getPointOnCircumference (i%3==0 ? 13.f : 15.f,angle),
                                             hub.getPointOnCircumference (17.f,angle)), i%3==0 ? 1.8f : 1.f);
                }
                g.setColour (zone);
                g.drawLine (Line<float> (hub,hub.getPointOnCircumference (15.5f,-1.52f+3.2f*hot)),2.2f);
                dot (25,25,3.7f,zone); dot (25,25,1.9f,ink);
                g.setColour (peak);
                for (int i : { -1,0,1 }) g.drawLine (24.f+i*4,37.f,26.f+i*4,32.f,2.4f);
                break;
            }
            default: break;
        }
    }
    else // CRT terminal
    {
        const auto phosphor = readableAccentOn (PinkXP::chartAnchor, screen, 8.f);
        g.setColour (screen);
        g.fillRoundedRectangle (1, 4, 48, 42, 11);
        g.setColour (phosphor);
        g.drawRoundedRectangle (3, 6, 44, 38, 9, 1.35f);
        for (int x = 10; x <= 40; x += 5)
            rect (x, 10, 1, 29, phosphor.withAlpha (.15f));
        for (int y = 11; y < 40; y += 3)
            rect (7, y, 36, 1, phosphor.withAlpha (.16f));
        // A sampled oscilloscope trace advances only when the user approaches.
        int lastY = 25;
        for (int x = 7; x <= 41; x += 2)
        {
            const float phase = (float) (x - 7) * .33f + std::floor (hot * 5.f) * .39f;
            const int y = 25 - roundToInt (std::sin (phase) * 9.5f);
            rect (x - 1, jmin (y, lastY) - 1, 4, std::abs (y - lastY) + 4, phosphor.withAlpha (.18f));
            rect (x, jmin (y, lastY), 2, std::abs (y - lastY) + 2, phosphor);
            lastY = y;
        }
        rect (11, 10, 6, 2, phosphor); rect (19, 10, 2, 2, phosphor);
    }
    g.restoreState();

    if (dragging)
    {
        g.setColour (screen);
        if (PinkXP::isMillenniumSkin (skin))
        {
            PinkXP::Millennium::drawKey (g, {14,36,22,10}, screen, PinkXP::Millennium::Relief::pressed);
            PinkXP::Millennium::drawGlyph (g, {20,36,10,10}, PinkXP::Millennium::Glyph::more, white, second);
            return;
        }
        g.fillRoundedRectangle (14, 36, 22, 10, 5);
        for (int x = 19; x <= 31; x += 6)
            dot ((float) x, 41.f, 1.65f, white);
    }
    else if ((hover > 0.f && ! pressed) || closePressed)
    {
        const auto badge = closePressed ? screen : closeHovered ? PinkXP::danger : shell;
        const float corner = blocky ? 0.f : skin == SkinId::neon ? 2.f : 7.f;
        g.setColour (screen);
        if (PinkXP::isMillenniumSkin (skin))
        {
            using namespace PinkXP::Millennium;
            drawKey (g, {33,1,16,16}, badge, closePressed ? Relief::pressed : Relief::raised);
            drawGlyph (g, {36,4,10,10}, Glyph::close, PinkXP::readableInkOn (badge, 6.f), second);
            return;
        }
        g.fillRoundedRectangle (33, 1, 16, 16, corner + 1.f);
        g.setColour (badge);
        g.fillRoundedRectangle (34, 2, 14, 14, corner);
        g.setColour (PinkXP::readableInkOn (badge, 6.f));
        g.drawLine (38, 6, 44, 12, 1.85f);
        g.drawLine (44, 6, 38, 12, 1.85f);
    }
}
}
