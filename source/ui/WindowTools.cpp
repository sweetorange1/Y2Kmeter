#include "WindowTools.h"
#include "ModuleWorkspace.h"
#include "PinkXPStyle.h"
#include "LiquidGlass.h"
#include "AcidMetal.h"
#include "PixelDesktop.h"
#include "Paper.h"
#include "SignalChrome.h"
#include "SkinCraft.h"
#include "MillenniumGlyphs.h"
#include "source/i18n/Localisation.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#elif JUCE_MAC
 #include <objc/message.h>
 #include <objc/runtime.h>
#endif

namespace
{
using namespace PinkXP;
const char* edges[] { "Docked top", "Docked bottom", "Docked left", "Docked right" };
const char* edgeChoices[] { "Stick Top", "Stick Bottom", "Stick Left", "Stick Right" };

using Box = juce::Rectangle<int>;
using Colour = juce::Colour;
using Graphics = juce::Graphics;
using Action = WindowTools::Action;
using Tools = WindowTools;

struct ToolInk
{
    Colour text, line, detail;
};

// Resolve lettering and pictograms against the key itself. A palette can be
// retained when the finish changes, including a user-edited monochrome one.
ToolInk drawKey (Graphics& g, Box box, bool hover, bool down, bool selected)
{
    const bool hot = hover || down;
    const auto highlight = Craft::hasDistinctAccent2() ? accent2 : sel;
    auto base = btnFace;
    if (getCurrentSkin() == SkinId::miniDV || getCurrentSkin() == SkinId::redline)
        base = face.interpolatedWith (juce::Colours::black, .69f);
    if (selected) base = base.interpolatedWith (sel, .38f);
    auto letters = readableInkOn (base);
    auto line = letters;
    auto detail = Craft::readableAccentOn (highlight, base, 3.4f);

    if (Millennium::enabled())
    {
        const auto pad = hot ? base.interpolatedWith (sel, down ? .33f : .17f) : base;
        Millennium::drawKey (g, box, pad, down || selected ? Millennium::Relief::pressed : Millennium::Relief::raised);
        const auto pen = readableInkOn (pad, 6.f);
        return { pen, pen, Craft::readableAccentOn (highlight, pad, 4.2f) };
    }

    switch (getCurrentSkin())
    {
        case SkinId::pinkXP:
        {
            const bool luna = PinkXP::Desktop::luna();
            base = PinkXP::Desktop::dialogPaper();
            if (selected) base = base.interpolatedWith (sel, luna ? .48f : .24f);
            if (hover && ! luna) base = base.interpolatedWith (sel, .16f);
            PinkXP::Desktop::drawControl (g, box, base, down || (selected && ! luna), hover, selected && luna);
            line = letters = readableInkOn (base, 6.f);
            detail = Craft::readableAccentOn (luna ? chartAnchor : sel, base, 3.6f);
            break;
        }
        case SkinId::chrome:
        {
            const bool mercury = getSkinVariant (SkinId::chrome) == 1;
            // The native casing carries the glint. Keep a quiet centre across
            // its horizon line so small lettering remains sharp.
            const auto shade = base.getPerceivedBrightness() >= .5f ? juce::Colours::white : juce::Colours::black;
            base = base.interpolatedWith (shade, .24f);
            Metal::drawControl (g, box, base, down, hover, selected);
            auto well = box.reduced (3).toFloat();
            g.setColour (base.withAlpha (mercury ? .56f : .41f));
            g.fillRoundedRectangle (well, mercury ? well.getHeight() * .5f : .5f);
            line = letters = readableInkOn (base, 7.f);
            detail = Craft::readableAccentOn (mercury ? highlight : chartAnchor, base, 4.2f);
            break;
        }
        case SkinId::modern:
        {
            base = selected ? Paper::accent() : Paper::paper();
            Paper::drawControl (g, box, base, down, hover, selected);
            line = letters = readableInkOn (base, 5.f);
            detail = selected ? line : Paper::accent();
            break;
        }
        case SkinId::glass:
        {
            base = selected ? sel : face.interpolatedWith (content, .28f);
            Liquid::drawControl (g, box, base, down, hover, selected);
            line = letters = readableInkOn (base, 6.f);
            detail = Craft::readableAccentOn (highlight, base, 4.5f);
            break;
        }
        case SkinId::neon:
        {
            base = face.interpolatedWith (content, .65f);
            base = base.interpolatedWith (sel, selected ? .65f : down ? .36f : hover ? .18f : 0.f);
            letters = readableInkOn (base);
            line = Craft::readableAccentOn (highlight, base, 4.5f);
            detail = Craft::readableAccentOn (sel, base, 3.8f);
            const auto r = box.toFloat().reduced (.5f);
            const auto cut = juce::jmin ((float) ui (5), r.getHeight() * .23f);
            juce::Path plate;
            plate.startNewSubPath (r.getX() + cut, r.getY());
            plate.lineTo (r.getRight(), r.getY());
            plate.lineTo (r.getRight(), r.getBottom() - cut);
            plate.lineTo (r.getRight() - cut, r.getBottom());
            plate.lineTo (r.getX(), r.getBottom());
            plate.lineTo (r.getX(), r.getY() + cut);
            plate.closeSubPath();
            g.setColour (base);
            g.fillPath (plate);
            g.setColour (hot ? line : SignalChrome::titleInk());
            g.strokePath (plate, juce::PathStrokeType (hot ? 1.8f : 1.f));
            g.setColour (detail);
            g.fillRect (box.getX() + 1, box.getBottom() - 3, box.getWidth() / 3, 2);
            g.setColour (line);
            g.fillRect (box.getRight() - ui (10), box.getY() + 1, ui (9), 2);
            break;
        }
        case SkinId::crt:
        {
            base = face.interpolatedWith (content, .75f);
            const auto phosphor = Craft::readableAccentOn (sel, base, 5.f);
            if (selected || down) base = phosphor;
            else if (hover) base = base.interpolatedWith (phosphor, .12f);
            line = detail = letters = selected || down ? readableInkOn (base)
                                                     : Craft::readableAccentOn (phosphor, base, 4.5f);
            g.setColour (base);
            g.fillRect (box);
            g.setColour (letters.withAlpha (.075f));
            for (int y = box.getY() + 1; y < box.getBottom(); y += 3)
                g.fillRect (box.getX(), y, box.getWidth(), 1);
            g.setColour (SignalChrome::titleInk());
            g.drawRect (box);
            g.setColour (line.withAlpha (hot || selected ? 1.f : .54f));
            for (auto side : { box.reduced (1).removeFromLeft (ui (4)), box.reduced (1).removeFromRight (ui (4)) })
            {
                g.fillRect (side.withHeight (1));
                g.fillRect (side.withTop (side.getBottom() - 1));
                g.fillRect (side.withX (side.getX() < box.getCentreX() ? side.getX() : side.getRight() - 1).withWidth (1));
            }
            break;
        }
        default:
        {
            if (hover) base = base.interpolatedWith (sel, .20f);
            if (down || selected) drawPressed (g, box, base);
            else drawRaised (g, box, base);
            letters = readableInkOn (base);
            line = Craft::readableAccentOn (sel, base, 4.f);
            detail = hot ? line : letters;
            if (hot)
            {
                g.setColour (line);
                g.drawRect (box.reduced (1));
            }
            break;
        }
    }
    return { letters, line, detail };
}

// Two independent bit planes for the block-pixel, 98 desktop and terminal
// keys. Scale adjacent cells on a shared integer grid, even at 80% UI scale.
void drawPixelTool (Graphics& g, Box icon, Action action, ToolInk pen, int edge)
{
    static constexpr int shapes[][7] {
        {119,119,119,  0,119,119,119},  // appearance
        {124, 68, 95, 81,113, 17, 31},  // overlapping windows
        {127, 65, 65, 65, 65, 65,127},  // anchored side
        {127, 67, 81,109,127,  8, 28},  // monitor
        {119, 65,  0,  0,  0, 65,119},  // focus corners
        {  8, 42, 62,119, 62, 42,  8},  // cog
        {127, 65,127, 81, 81, 81,127}   // compact interface
    };
    static constexpr int accent[][7] {
        {  7,  7,  7,  0,112,112,112},
        {  0,  0,  0, 10,  4, 10,  0},
        {  0,  0,  0,  0,  0,  0,  0},
        {  0,  2, 16, 44,  0,  0,  0},
        {  0,  0,  8, 28,  8,  0,  0},
        {  8, 34,  0, 65,  0, 34,  8},
        {  0, 62,  0, 32, 32, 32,  0}
    };
    static_assert (std::size (shapes) == Tools::count && std::size (accent) == Tools::count);
    const int s = icon.getWidth();
    const auto cell = [&] (int x, int y, int w = 1, int h = 1)
    {
        g.fillRect (icon.getX() + x * s / 7, icon.getY() + y * s / 7,
                    (x + w) * s / 7 - x * s / 7, (y + h) * s / 7 - y * s / 7);
    };
    for (int y = 0; y < 7; ++y)
        for (int x = 0; x < 7; ++x)
        {
            const int bit = 64 >> x;
            if ((accent[action][y] & bit) != 0) g.setColour (pen.detail);
            else if ((shapes[action][y] & bit) != 0) g.setColour (pen.line);
            else continue;
            cell (x, y);
        }
    if (action == Tools::stick)
    {
        g.setColour (pen.detail);
        if (edge == 0 || edge == 1) cell (1, edge == 1 ? 4 : 1, 5, 2);
        else cell (edge == 3 ? 4 : 1, 1, 2, 5);
    }
}

// Draw the same actions with the stroke and corners of the active finish.
// Chrome Ice and Neon use facets, Mercury and glass soften the silhouettes.
void drawLineTool (Graphics& g, Box icon, Action action, ToolInk pen, int edge)
{
    Graphics::ScopedSaveState saved (g);
    const auto style = getCurrentSkin();
    const bool metal = style == SkinId::chrome;
    const bool mercury = metal && getSkinVariant (style) == 1;
    const bool glass = style == SkinId::glass;
    const bool neon = style == SkinId::neon;
    const bool round = glass || mercury || style == SkinId::pinkXP;
    const auto width = glass ? 1.42f : metal || neon ? 1.85f : 1.6f;
    const auto radius = round ? 2.7f : .25f;
    g.addTransform (juce::AffineTransform::scale ((float) icon.getWidth() / 16.f)
                           .translated ((float) icon.getX(), (float) icon.getY()));
    auto line = [&] (float x1, float y1, float x2, float y2)
    {
        g.drawLine (x1, y1, x2, y2, width);
    };
    g.setColour (pen.line);
    switch (action)
    {
        case Tools::appearance:
            for (int i = 0; i < 4; ++i)
            {
                const auto x = i % 2 ? 9.f : 1.f;
                const auto y = i > 1 ? 9.f : 1.f;
                g.setColour (i == 1 || i == 2 ? pen.detail : pen.line);
                if (i == 1 && (neon || (metal && ! mercury)))
                {
                    juce::Path diamond;
                    diamond.addPolygon ({ x + 3.f, y + 3.f }, 4, 3.85f);
                    g.fillPath (diamond);
                }
                else if (mercury) g.fillEllipse (x, y, 6.f, 6.f);
                else if (i == 1) g.drawRoundedRectangle (x + .8f, y + .8f, 4.4f, 4.4f, radius, width);
                else g.fillRoundedRectangle (x, y, 6.f, 6.f, radius);
            }
            break;
        case Tools::backdrop:
            g.drawRoundedRectangle (5.f, 5.f, 10.f, 10.f, radius, width);
            g.setColour (pen.detail);
            line (1.f, 1.f, 11.f, 1.f);
            line (1.f, 0.f, 1.f, 11.f);
            line (7.5f, 12.5f, 12.5f, 7.5f);
            break;
        case Tools::stick:
            g.drawRoundedRectangle (1.f, 1.f, 14.f, 14.f, radius, width);
            g.setColour (pen.detail);
            if (edge == 0 || edge == 1) g.fillRoundedRectangle (3.5f, edge == 1 ? 8.f : 3.5f, 9.f, 4.5f, radius * .45f);
            else g.fillRoundedRectangle (edge == 3 ? 8.f : 3.5f, 3.5f, 4.5f, 9.f, radius * .45f);
            break;
        case Tools::wallpaper:
            g.drawRoundedRectangle (1.f, 1.f, 14.f, 10.5f, radius, width);
            line (8.f, 12.f, 8.f, 14.f);
            line (4.f, 14.5f, 12.f, 14.5f);
            g.setColour (pen.detail);
            g.fillEllipse (10.f, 3.5f, 2.8f, 2.8f);
            line (3.f, 9.f, 6.5f, 5.5f);
            line (5.5f, 5.5f, 9.f, 9.f);
            break;
        case Tools::focus:
            for (float x : { 1.f, 15.f })
                for (float y : { 1.f, 15.f })
                {
                    line (x, y, x < 8.f ? 5.5f : 10.5f, y);
                    line (x, y < 8.f ? .25f : 15.75f, x, y < 8.f ? 5.5f : 10.5f);
                }
            g.setColour (pen.detail);
            if (round) g.drawEllipse (5.5f, 5.5f, 5.f, 5.f, width);
            else g.fillRect (6.f, 6.f, 4.f, 4.f);
            break;
        case Tools::settings:
        {
            if (glass || metal)
            {
                Liquid::drawGlyph (g, { { -4, -4, 24, 24 }, Liquid::Glyph::settings, false, false }, pen.line);
                g.setColour (pen.detail);
                g.fillEllipse (6.f, 6.f, 4.f, 4.f);
                break;
            }
            juce::Path wheel;
            wheel.setUsingNonZeroWinding (false);
            wheel.addStar ({ 8.f, 8.f }, 8, 5.f, 8.f);
            wheel.addEllipse (5.4f, 5.4f, 5.2f, 5.2f);
            g.fillPath (wheel);
            break;
        }
        case Tools::view:
            g.drawRoundedRectangle (1.f, 1.f, 14.f, 14.f, radius, width);
            line (1.f, 5.5f, 15.f, 5.5f);
            g.setColour (pen.detail);
            line (6.f, 6.f, 6.f, 14.f);
            break;
        default: break;
    }
}

}

bool WindowTools::prefersReducedMotion()
{
   #if JUCE_WINDOWS
    BOOL animate = TRUE;
    return ::SystemParametersInfoW (SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && ! animate;
   #elif JUCE_MAC
    // This translation unit is C++. Ask AppKit on the message thread, at
    // transition boundaries only, so a live accessibility change takes effect.
    const auto workspaceClass = objc_lookUpClass ("NSWorkspace");
    const auto query = sel_registerName ("accessibilityDisplayShouldReduceMotion");
    if (workspaceClass == nullptr || ! class_respondsToSelector (workspaceClass, query)) return false;
    const auto instance = reinterpret_cast<id (*) (id, SEL)> (objc_msgSend)
        (reinterpret_cast<id> (workspaceClass), sel_registerName ("sharedWorkspace"));
    return instance != nullptr && reinterpret_cast<BOOL (*) (id, SEL)> (objc_msgSend) (instance, query);
   #else
    return false;
   #endif
}

namespace
{
double durationMs()
{
    switch (getCurrentSkin())
    {
        case SkinId::pinkXP: return PinkXP::Desktop::luna() ? 156. : 118.;
        case SkinId::chrome: return getSkinVariant (SkinId::chrome) == 1 ? 190. : 162.;
        case SkinId::modern: return 112.;
        case SkinId::glass:  return 176.;
        case SkinId::neon:   return 154.;
        case SkinId::crt:    return 180.;
        case SkinId::blueberryMD: return 138.;
        case SkinId::midnightVCD: return 160.;
        case SkinId::dolphinDeck: return 124.;
        case SkinId::purikura: return 148.;
        case SkinId::basementRave: return 110.;
        case SkinId::flipPhone: return 169.;
        case SkinId::airPop: return 175.;
        case SkinId::miniDV: return 150.;
        case SkinId::redline: return 118.;
        default:             return 144.;
    }
}

// Keep icon and caption in the same stationary key. No surface allocation or
// timer per button. The same transition runs backwards on pointer exit.
template <typename DrawIcon>
void revealDevice (Graphics& g, Box bounds, const juce::String& name, const juce::Font& font,
                   Colour ink, Colour accent, float t, DrawIcon&& drawIcon)
{
    Graphics::ScopedSaveState key (g);
    if (!g.reduceClipRegion (bounds)) return;
    const auto letters = bounds.translated (0, juce::roundToInt (opticalNudge (font)));
    const auto label = [&] (int dy = 0)
    {
        g.setFont (font);
        g.setColour (ink);
        g.drawFittedText (name, letters.translated (0,dy), juce::Justification::centred, 1, .92f);
    };
    if (t >= 1.f) { label(); return; }
    const int w = bounds.getWidth(), h = bounds.getHeight();
    const int x = bounds.getX(), y = bounds.getY(), cx = bounds.getCentreX(), cy = bounds.getCentreY();
    const float eased = t*t*(3.f-2.f*t);
    switch (getCurrentSkin())
    {
        case SkinId::blueberryMD:
        {
            // Cartridge shutter. A bevel wipes diagonally over the artwork.
            const float tilt = h * .27f;
            const float left = x + (w + tilt) * eased - tilt;
            juce::Path p;
            p.addQuadrilateral ((float)x,(float)y, left+tilt,(float)y,
                                left,(float)(y+h), (float)x,(float)(y+h));
            {
                Graphics::ScopedSaveState part (g);
                juce::Path hole;
                hole.addQuadrilateral (left+tilt,(float)y, (float)(x+w+tilt),(float)y,
                                       (float)(x+w+tilt),(float)(y+h), left,(float)(y+h));
                if (g.reduceClipRegion (hole)) drawIcon();
            }
            if (g.reduceClipRegion (p))
            {
                label();
                g.setColour (accent);
                g.drawLine (left+tilt,(float)y,left,(float)(y+h),1.6f);
            }
            break;
        }
        case SkinId::midnightVCD:
        {
            // The glyph and the caption change fields like a vertical sync roll.
            const int shift = juce::roundToInt (h*eased);
            {
                Graphics::ScopedSaveState part (g);
                g.setOrigin (0,-shift);
                drawIcon();
            }
            label (h-shift);
            g.setColour (accent);
            g.fillRect (x,y+h-shift,w,1);
            break;
        }
        case SkinId::dolphinDeck:
        {
            // A car display opens from the centre between two travelling stops.
            const int half = juce::roundToInt ((w+1)*.5f*eased);
            const Box slit (cx-half,y,2*half,h);
            { Graphics::ScopedSaveState part (g); g.excludeClipRegion (slit); drawIcon(); }
            if (!g.reduceClipRegion (slit)) break;
            label();
            g.setColour (accent);
            for (const auto end : {slit.getX(),slit.getRight()-1})
                g.fillRect (end,y+2,1,h-4);
            break;
        }
        case SkinId::purikura:
        {
            // Peel the old sticker up at the corner. Stamp the new label down
            // with one small overshoot and a single pen sparkle, then settle.
            if (t < .55f)
            {
                Graphics::ScopedSaveState paper (g);
                const float a = t/.55f;
                g.addTransform (juce::AffineTransform::rotation (-a*.38f,(float)cx,(float)cy)
                               .translated (-.18f*w*a, -h*a*a));
                drawIcon();
            }
            if (t > .28f)
            {
                const float a = (t-.28f)/.72f;
                const float s = 1.f + (a-1)*(a-1)*(1.8f*a-.36f);
                g.addTransform (juce::AffineTransform::scale (s,s,(float)cx,(float)cy)
                               .rotated ((1.f-a)*.20f,(float)cx,(float)cy)
                               .translated (0.f, h * juce::jmax (0.f,.51f-2.9f*a)));
                label();
                juce::Path star;
                star.addStar ({(float)(x+w-4),(float)y+4.f},4,1.f,3.2f);
                g.setColour (accent.withMultipliedAlpha (1.f-a));
                g.fillPath (star);
            }
            break;
        }
        case SkinId::basementRave:
        {
            // Two halves of a torn stub travel in opposite directions.
            const int dx = juce::roundToInt (w*eased);
            for (int sign : {-1,1})
            {
                Graphics::ScopedSaveState part (g);
                g.reduceClipRegion (sign < 0 ? bounds.withBottom (cy) : bounds.withTop (cy));
                { Graphics::ScopedSaveState old (g); g.setOrigin (sign*dx,0); drawIcon(); }
                g.setOrigin (sign*(dx-w),0);
                label();
            }
            break;
        }
        case SkinId::flipPhone:
        {
            // Six latched LCD row banks. No opacity pulsing between updates.
            const int split = y + (h * juce::jmin (6,(int)(7*t)) + 3)/6;
            { Graphics::ScopedSaveState part (g); if (g.reduceClipRegion (bounds.withTop (split))) drawIcon(); }
            if (g.reduceClipRegion (bounds.withBottom (split))) label();
            break;
        }
        case SkinId::airPop:
        {
            // Release the old glyph like a bubble. Inflate the label from
            // the bottom of the valve, keeping the neighbouring keys still.
            if (t < .52f)
            {
                Graphics::ScopedSaveState bubble (g);
                const float a = t/.52f;
                g.addTransform (juce::AffineTransform::translation (0.f,-h*a*a));
                drawIcon();
            }
            if (t > .34f)
            {
                const float a = (t-.34f)/.66f;
                const float q = (1.f-a)*(1.f-a);
                g.addTransform (juce::AffineTransform::scale (1.f-.26f*q, 1.f-.65f*q, (float)cx, (float)(y+h)));
                label (juce::roundToInt (q*h*.65f));
            }
            break;
        }
        case SkinId::miniDV:
        {
            // Camcorder autofocus. The crop closes on the icon, then
            // opens on the new text without flashing a full white frame.
            const int lens = juce::roundToInt (h * std::abs (t-.5f));
            const auto frame = bounds.withSizeKeepingCentre (w, juce::jmax (2,lens*2));
            if (!g.reduceClipRegion (frame)) return;
            if (t < .5f) drawIcon(); else label();
            g.setColour (accent);
            for (int left : {x,x+w-4})
                for (int top : {frame.getY(),frame.getBottom()-1})
                    g.fillRect (left,top,4,1);
            break;
        }
        case SkinId::redline:
        {
            // A single racing stripe separates the two moving decals.
            const int dx = juce::roundToInt ((w+6)*eased);
            { Graphics::ScopedSaveState part (g); g.setOrigin (dx,0); drawIcon(); }
            { Graphics::ScopedSaveState part (g); g.setOrigin (dx-w-6,0); label(); }
            g.setColour (accent);
            g.drawLine ((float)(x+dx-1),y+1.f,(float)(x+dx-5),y+h-1.f,2.f);
            break;
        }
        default: break;
    }
}

// The icon and the caption share a stencil. Even the Mercury overshoot and
// Neon split are clipped to this key, away from all neighbours and controls.
template <typename DrawIcon>
void revealName (Graphics& g, Box bounds, const juce::String& name, const juce::Font& font,
                 Colour text, Colour accent, float time, DrawIcon&& drawIcon)
{
    if (time <= 0.f) { drawIcon(); return; }
    if (Millennium::enabled())
        return revealDevice (g, bounds, name, font, text, accent, time, drawIcon);
    Graphics::ScopedSaveState state (g);
    const auto skin = getCurrentSkin();
    const bool luna = skin == SkinId::pinkXP && PinkXP::Desktop::luna();
    const bool silver = skin == SkinId::chrome && getSkinVariant (skin) == 0;
    const bool mercury = skin == SkinId::chrome && ! silver;
    const bool glass = skin == SkinId::glass;
    const bool crt = skin == SkinId::crt;
    auto progress = time;
    if (skin == SkinId::pixelClassic) progress = std::floor (time * 4.f) / 4.f;
    if (skin == SkinId::pinkXP)
        progress = luna ? 1.f - std::pow (1.f - time, 3.f) : .27f + .73f * time;
    if (mercury)
    {
        const auto r = time - 1.f;
        progress = 1.f + r * r * (2.65f * r + 1.65f);
    }
    const int span = bounds.getWidth();
    const int left = bounds.getRight() - juce::roundToInt (span * juce::jmin (1.f, progress));
    if (progress < 1.f && ! crt)
    {
        Graphics::ScopedSaveState clipped (g);
        if (glass) g.beginTransparencyLayer (1.f - time);
        else g.reduceClipRegion (bounds.withRight (left));
        drawIcon();
        if (glass) g.endTransparencyLayer();
    }

    g.reduceClipRegion (bounds);
    const auto letters = bounds.translated (0, juce::roundToInt (opticalNudge (font)));
    g.setFont (font);
    g.setColour (text);
    const auto draw = [&] (Box box)
    {
        g.drawFittedText (name, box, juce::Justification::centred, 1, .92f);
    };
    if (time >= 1.f) { draw (letters); return; }
    if (crt)
    {
        const int characters = juce::jmin (name.length(), (int) (time * (name.length() + 1)));
        const auto typed = name.substring (0, characters);
        const int x = letters.getCentreX() - font.getStringWidth (name) / 2;
        g.drawText (typed, letters.withLeft (x), juce::Justification::centredLeft, false);
        g.fillRect (juce::jmin (bounds.getRight() - 3, x + font.getStringWidth (typed)),
                    bounds.getCentreY() - ui (5), 2, ui (10));
        return;
    }
    if (glass)
    {
        g.setColour (text.withMultipliedAlpha (time));
        draw (letters);
        return;
    }
    if (! g.reduceClipRegion (bounds.withLeft (left))) return;
    if (skin == SkinId::neon && time < .77f)
    {
        const int shift = juce::roundToInt ((.77f - time) * ui (4));
        for (int sign : { -1, 1 })
        {
            Graphics::ScopedSaveState slice (g);
            g.reduceClipRegion (sign < 0 ? bounds.withBottom (bounds.getCentreY()) : bounds.withTop (bounds.getCentreY()));
            g.setColour (sign < 0 ? accent : text);
            draw (letters.translated (sign * shift, 0));
        }
    }
    else draw (letters.translated (mercury ? juce::roundToInt ((1.f - progress) * ui (19)) : 0, 0));

    if (luna || silver || skin == SkinId::pixelClassic)
    {
        g.setColour (silver ? juce::Colours::white : accent);
        g.fillRect (left, bounds.getY() + 2, luna ? 2 : 1, bounds.getHeight() - 4);
        if (silver)
        {
            g.setColour (juce::Colours::white.withAlpha (.28f));
            g.fillRect (left + 1, bounds.getY() + 2, ui (3), bounds.getHeight() - 4);
        }
    }
}
}

// A long translation stays at its normal size. Use spare title space first,
// otherwise a single non-interactive label under its key in the existing editor.
class WindowTools::Caption final : public juce::Component
{
public:
    Caption()
    {
        setInterceptsMouseClicks (false, false);
        setAccessible (false);
        setAlwaysOnTop (true);
    }

    void paint (Graphics& g) override
    {
        // A translated caption may sit outside its key. Keep the same material
        // and contrast there, including the rounded ends of glass and mercury.
        const auto pen = drawKey (g, getLocalBounds(), false, false, false);
        revealName (g, getLocalBounds().reduced (ui (7), 1), title, captionFont (title, 12.f),
                    pen.text, pen.detail, amount, [] {});
    }

    juce::String title;
    float amount = 0.f;
};

class WindowTools::Tool final : public juce::Button
{
public:
    Tool (WindowTools& owner, Action which) : Button (juce::String()), tools (owner), action (which)
    {
        setWantsKeyboardFocus (true);
        setExplicitFocusOrder (action == view ? 1 : (int) action + 1);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        onClick = [this] { tools.activate (action); };
    }

    int measure (const char* key)
    {
        const auto label = y2k::tr (key);
        if (label != getButtonText())
        {
            setButtonText (label);
            setName (label);
            setTitle (label);
            // The key itself (or Caption) owns the localized name. No
            // competing tooltip after the app's usual 650 ms delay.
            setTooltip ({});
        }
        return action == view ? ui (44) + font().getStringWidth (label) : ui (38);
    }

    bool labelledMenu() const { return action == view && getWidth() > ui (40); }
    bool fits() const
    {
        return labelledMenu() || font().getStringWidth (getButtonText()) * .92f <= getWidth() - ui (6);
    }

    void mouseEnter (const juce::MouseEvent& e) override
    {
        Button::mouseEnter (e);
        if (! e.source.isTouch()) tools.point (action, now());
    }

    void mouseExit (const juce::MouseEvent& e) override
    {
        Button::mouseExit (e);
        if (! e.source.isTouch() && tools.pending == action) tools.point (count, now());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.source.isTouch()) tools.point (action, now(), true);
        else if (e.mods.isPopupMenu())
        {
            if (action == appearance) tools.activate (appearance);
            return;
        }
        Button::mouseDown (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.source.isTouch() && e.getDistanceFromDragStart() > ui (6)) tools.resetMotion();
        Button::mouseDrag (e);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.source.isTouch())
        {
            // Holding to identify a key must not perform its action on release.
            if (tools.touch != action || tools.revealed == action || e.getLengthOfMousePress() >= 450)
                setState (buttonNormal);
            tools.resetMotion();
        }
        Button::mouseUp (e);
    }

    void focusGained (FocusChangeType cause) override
    {
        Button::focusGained (cause);
        // Opening the editor or dismissing a panel also grabs focus. Only
        // explicit keyboard navigation asks to read a key's label.
        if (cause == focusChangedByTabKey) tools.focusKey (action);
    }

    void focusLost (FocusChangeType cause) override
    {
        Button::focusLost (cause);
        if (tools.keyboard == action) tools.resetMotion();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
        {
            const auto target = tools.adjacent (action, k == juce::KeyPress::leftKey ? -1 : 1);
            auto& next = tools.anchor (target);
            if (next.isShowing()) next.grabKeyboardFocus();
            if (next.hasKeyboardFocus (false)) tools.focusKey (target);
            return true;
        }
        if (k == juce::KeyPress::escapeKey && tools.keyboard == action)
        {
            tools.resetMotion();
            return true;
        }
        if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
        {
            triggerClick();
            return true;
        }
        return Button::keyPressed (k);
    }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto bounds = getLocalBounds();
        if (bounds.getWidth() < 12 || bounds.getHeight() < 10) return;
        const bool focused = tools.keyboard == action && hasKeyboardFocus (false);
        const bool active = getToggleState()
            || ((action == stick || action == view) && tools.edge >= 0)
            || (action == backdrop && getBackdropMode() != BackdropMode::normal)
            || (action == focus && tools.workspace.isPureMeterMode())
            || (action == wallpaper && isWallpaperRuntimeActive());
        const auto style = getCurrentSkin();
        const bool pixels = style == SkinId::pixelClassic || style == SkinId::crt
                         || (style == SkinId::pinkXP && ! PinkXP::Desktop::luna());
        const auto key = bounds.reduced (1, 0);
        const auto progress = tools.amount[action];
        const auto pen = drawKey (g, key, over || focused || progress > 0.f, down, active);
        const auto contents = down ? bounds.translated (1, 1) : bounds;
        const int side = juce::jmin (ui (pixels ? 14 : 16), bounds.getHeight() - 4);
        const int cx = labelledMenu() ? contents.getX() + ui (14) : contents.getCentreX();
        const Box mark (cx - side / 2, contents.getCentreY() - side / 2, side, side);
        auto draw = [&]
        {
            if (Millennium::enabled())
            {
                static_assert ((int) Tools::view == (int) Millennium::Glyph::view);
                static_assert (Tools::count == 7);
                Millennium::drawGlyph (g, mark, static_cast<Millennium::Glyph> (action), pen.line, pen.detail, tools.edge);
            }
            else if (pixels) drawPixelTool (g, mark, action, pen, tools.edge);
            else drawLineTool (g, mark, action, pen, tools.edge);
        };
        if (labelledMenu())
        {
            draw();
            auto text = contents.withTrimmedLeft (ui (25));
            const auto arrow = text.removeFromRight (ui (18)).getCentre();
            g.setColour (pen.text);
            g.setFont (font());
            g.drawText (getButtonText(), text, juce::Justification::centredLeft, false);
            if (Millennium::enabled())
                Millennium::drawGlyph (g, Box (ui (10), ui (10)).withCentre (arrow), Millennium::Glyph::down, pen.text, pen.detail);
            else for (int i = 0; i < 3; ++i)
                g.fillRect (arrow.x - 2 + i, arrow.y - 1 + i, 5 - 2 * i, 1);
        }
        else if (progress > 0.f && fits())
            revealName (g, contents.reduced (ui (3), 1), getButtonText(), font(), pen.text, pen.detail, progress, draw);
        else draw();

        if (active && ! labelledMenu() && (progress <= 0.f || ! fits()))
        {
            // Keep the state marker clear of both the glyph and the revealed text.
            const int d = ui (3);
            auto dot = key.withSizeKeepingCentre (d, d).withX (key.getX() + ui (5));
            g.setColour (pen.line);
            if (Millennium::enabled())
                Millennium::drawCell (g, dot, pen.detail, true);
            else if (pixels) g.fillRect (dot);
            else g.fillEllipse (dot.toFloat());
        }
        if (focused)
        {
            const int inset = juce::jmin (key.getWidth() / 3, ui (10));
            g.setColour (pen.text);
            for (int x = key.getX() + inset; x < key.getRight() - inset; x += 2)
            {
                g.fillRect (x, key.getY() + 2, 1, 1);
                g.fillRect (x, key.getBottom() - 3, 1, 1);
            }
        }
    }

private:
    WindowTools& tools;
    const Action action;
    static double now() { return juce::Time::getMillisecondCounterHiRes(); }
    juce::Font font() const
    {
        // The folded menu is measured before arrange() assigns its new
        // height. A stale height must not shift its neighbour on the next tick.
        return fitFontToHeight (captionFont (getButtonText(), Paper::enabled() || Liquid::enabled() ? 13.f : 11.5f),
                                (float) ui (18));
    }
};

WindowTools::WindowTools (ModuleWorkspace& w) : workspace (w)
{
    setInterceptsMouseClicks (false, true);
    addChildComponent (transport);
    for (int i = 0; i < count; ++i)
    {
        buttons[i] = std::make_unique<Tool> (*this, static_cast<Action> (i));
        addChildComponent (*buttons[i]);
    }
}

WindowTools::~WindowTools()
{
    resetMotion();
}

void WindowTools::resetMotion()
{
    stopTimer();
    endKeyboardReveal();
    pending = revealed = touch = count;
    moving = false;
    due = 0.;
    origin.fill (0.f);
    for (int i = 0; i < count; ++i)
        if (amount[i] != 0.f)
        {
            amount[i] = 0.f;
            buttons[i]->repaint();
        }
    if (caption) caption->setVisible (false);
}

void WindowTools::visibilityChanged()
{
    if (! isVisible()) resetMotion();
}

WindowTools::Action WindowTools::adjacent (Action from, int direction) const
{
    const int x = buttons[from]->getX();
    int nearest = getWidth() * 2 + 1;
    auto result = from;
    for (int i = 0; i < count; ++i)
    {
        const auto& b = *buttons[i];
        if (! b.isVisible() || ! b.isEnabled()) continue;
        int distance = (b.getX() - x) * direction;
        if (distance <= 0) distance += getWidth();
        if (distance < nearest)
        {
            result = (Action) i;
            nearest = distance;
        }
    }
    return result;
}

void WindowTools::focusKey (Action action)
{
    resetMotion();
    keyboard = pending = revealed = action;
    // A mouse already over the workspace needn't cross a tool on its
    // next move. Observe the editor only while keyboard navigation owns
    // this label, ignoring synthetic moves at the same screen position.
    if (isShowing() && getParentComponent() != nullptr)
    {
        keyboardHost = getParentComponent();
        pointerAtFocus = juce::Desktop::getMousePosition();
        keyboardHost->addMouseListener (this, true);
    }
    amount[action] = 1.f;
    buttons[action]->repaint();
    updateCaption();
}

void WindowTools::endKeyboardReveal()
{
    if (keyboardHost != nullptr) keyboardHost->removeMouseListener (this);
    keyboardHost = nullptr;
    if (keyboard != count) buttons[keyboard]->repaint();
    keyboard = count;
}

void WindowTools::mouseMove (const juce::MouseEvent& e)
{
    if (keyboard == count || e.source.isTouch() || e.getScreenPosition() == pointerAtFocus) return;
    auto hovered = count;
    for (int i = 0; i < count; ++i)
        if (e.eventComponent == buttons[i].get()) hovered = (Action) i;
    point (hovered, juce::Time::getMillisecondCounterHiRes());
}

void WindowTools::point (Action action, double now, bool isTouch)
{
    if (isTouch) resetMotion();
    endKeyboardReveal();
    touch = isTouch ? action : count;
    pending = action;
    due = action == revealed ? 0. : now + (isTouch ? 450. : action == count ? 90. : 130.);
    wake (now);
}

// No polling at rest. A single deadline covers the entire strip, so a fast
// sweep never queues six callbacks or replays a label after the pointer left.
void WindowTools::wake (double now)
{
    if (! isShowing() || (! moving && due == 0.)) { stopTimer(); return; }
    const int untilDue = due == 0. ? 16 : juce::jmax (1, (int) std::ceil (due - now));
    startTimer (moving ? juce::jmin (16, untilDue) : untilDue);
}

void WindowTools::timerCallback()
{
    if (! isShowing()) { resetMotion(); return; }
    const auto now = juce::Time::getMillisecondCounterHiRes();
    advance (now, due > 0. && now >= due && prefersReducedMotion());
    wake (now);
}

void WindowTools::advance (double now, bool reduced)
{
    const auto duration = durationMs();
    auto sample = [&] (double instant)
    {
        if (! moving) return;
        const auto fraction = (float) juce::jlimit (0., 1., (instant - transitionStart) / duration);
        for (int i = 0; i < count; ++i)
        {
            const auto goal = i == revealed ? 1.f : 0.f;
            const auto value = origin[i] + fraction * (goal - origin[i]);
            if (amount[i] == value) continue;
            amount[i] = value;
            buttons[i]->repaint();
        }
        moving = fraction < 1.f;
    };
    if (due > 0. && now >= due)
    {
        sample (due);
        origin = amount;
        revealed = pending;
        transitionStart = reduced || touch != count ? now - duration : due;
        due = 0.;
        moving = true;
    }
    sample (now);
    updateCaption();
}

void WindowTools::updateCaption()
{
    int current = count;
    for (int i = 0; i < count; ++i)
        if (amount[i] > 0.f && buttons[i]->isVisible() && ! buttons[i]->fits()
            && (current == count || amount[i] > amount[current]))
            current = i;
    auto* host = getParentComponent();
    if (current == count || host == nullptr)
    {
        if (caption) caption->setVisible (false);
        return;
    }
    auto& b = *buttons[current];
    const auto title = b.getButtonText();
    const auto width = juce::jmin (host->getWidth() - ui (4),
                                  captionFont (title, 12.f).getStringWidth (title) + ui (16));
    const int height = b.getHeight();
    const int right = firstTool - ui (5);
    // Reserve the leading portion of the gap for the app's power-status badge.
    const bool above = right - width >= afterSong() + ui (130);
    const int x = above ? right - width : b.getBounds().getCentreX() - width / 2;
    const int y = above ? b.getY() : getHeight() + ui (2);
    const auto r = host->getLocalArea (this, Box (x, y, width, height))
                       .constrainedWithin (host->getLocalBounds());
    if (! caption) caption = std::make_unique<Caption>();
    if (caption->getParentComponent() != host) host->addChildComponent (*caption);
    caption->title = title;
    caption->amount = amount[current];
    caption->setBounds (r);
    caption->setVisible (true);
    caption->repaint();
}

juce::Component& WindowTools::anchor (Action action) const
{
    return *buttons[buttons[action]->isVisible() ? action : view];
}

void WindowTools::arrange (int brandStartX, int windowControlX, int dockedEdge, bool narrow, bool pinned)
{
    edge = dockedEdge;
    tiny = narrow;
    pin = pinned;
    const int background = isClickThroughBackdrop() ? 3 : isTransparentBackdrop() ? 2 : isGreenScreenBackdrop() ? 1 : 0;
    const auto fonts = getFontGeneration();
    const auto language = y2k::i18n::getGeneration();
    if (labels.fonts != fonts || labels.language != language || labels.scale != uiScale()
        || labels.dock != edge || labels.background != background)
    {
        // Font generation includes skin and variant switches. Colours are
        // intentionally read live by paint, including during palette drags.
        labels = { fonts, language, uiScale(), edge, background };
        const char* backgrounds[] { "Background", "Green Screen", "Transparent Overlay", "Click-through" };
        const char* captions[count] = {
            "Appearance", backgrounds[background], edge < 0 ? "Stick" : edges[edge],
            "Wallpaper", "Focus", "Settings", edge < 0 ? "Interface" : edges[edge]
        };
        for (int i = 0; i < count; ++i)
        {
           #if ! JUCE_WINDOWS
            if (i == stick || i == wallpaper) continue;
           #endif
            labels.widths[i] = buttons[i]->measure (captions[i]);
            if (i != view) labels.full += labels.widths[i];
        }
        const auto name = captionFont ("Y2Kmeter", Metal::enabled() || Liquid::enabled() || Paper::enabled() ? 14.2f : 12.f);
        labels.nameWidth = name.getStringWidth ("Y2Kmeter");
        labels.urlWidth = captionFont ("iisaacbeats.cn", 10.f).getStringWidth ("iisaacbeats.cn");
    }
    const auto& widths = labels.widths;
    const int h = juce::jmin (getHeight() - 2 * ui (1), ui (24));
    const int y = (getHeight() - h) / 2;
    const bool playing = transport.hasTrack();
    const int logo = brandStartX + labels.nameWidth;
    const int url = logo + ui (8) + labels.urlWidth;
    const int gap = ui (8);
    const int right = windowControlX - gap;
    const bool fold = tiny || right < labels.full + logo + ui (218);
    const int icon = ui (38);
    const bool shortView = tiny || right < widths[view] + icon + brandStartX + ui (105);
    firstTool = right;
    for (int i : { settings, view, focus, wallpaper, stick, backdrop, appearance })
    {
        auto& b = *buttons[i];
        const bool show = widths[i] > 0 && (fold ? i == view || (i == settings && ! tiny) : i != view);
        b.setVisible (show);
        if (! show) continue;
        const int w = i == view && shortView ? icon : widths[i];
        firstTool -= w;
        b.setBounds (firstTool, y, w, h);
    }
    const int available = firstTool - ui (playing ? (fold ? 160 : 302) : 20);
    urlVisible = ! fold && url <= available;
    nameVisible = urlVisible || logo <= available || (! fold && logo + ui (180) <= firstTool);
    brandEnd = urlVisible ? url : nameVisible ? logo : brandStartX;
    const int x = brandEnd + (nameVisible ? ui (12) : ui (3));
    const int songWidth = juce::jmin (ui (350), juce::jmin (firstTool - x - gap,
                                                            juce::jmax (ui (288), getWidth() / 4)));
    transport.setBounds (x, y, juce::jmax (0, songWidth), h);
    transport.setVisible (playing && songWidth >= ui (32));
    if ((pending != count && ! buttons[pending]->isVisible())
        || (revealed != count && ! buttons[revealed]->isVisible()))
        resetMotion();
    else updateCaption();
    repaint();
}

void WindowTools::activate (Action action)
{
    resetMotion();
    workspace.dismissAudioPanel();
    workspace.closePaletteForOnboarding();
    auto& target = anchor (action);
    switch (action)
    {
        case appearance:
            if (workspace.onStyleStripRequested) workspace.onStyleStripRequested (ModuleWorkspace::StyleOrigin::title);
            break;
        case backdrop: workspace.openBackdropMenu (target); break;
        case focus: workspace.toggleFocusMode(); break;
        case settings:
            if (workspace.onSettingsRequested) workspace.onSettingsRequested (target);
            break;
        case wallpaper:
            if (edge >= 0) choose (wallpaper);
            else if (workspace.onWallpaperModeRequested) workspace.onWallpaperModeRequested (true);
            break;
        case stick:
        case view: choose (action); break;
        default: break;
    }
}

void WindowTools::choose (Action action)
{
    enum { edgeBase = 20, undock = 24, confirm, cancel, pinWindow, minimiseWindow };
    using DeviceIcon = PinkXP::Millennium::Glyph;
    using PinkXP::Millennium::menuGlyph;
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    if (action == stick)
    {
        for (int i = 0; i < 4; ++i)
            menu.addItem (edgeBase + i, y2k::tr (edgeChoices[i]), true, edge == i, menuGlyph (DeviceIcon::stick, i));
        if (edge >= 0)
        {
            menu.addSeparator();
            menu.addItem (undock, y2k::tr ("Exit Stick Mode"), true, false, menuGlyph (DeviceIcon::undock));
        }
    }
    else if (action == wallpaper)
    {
        menu.addSectionHeader (y2k::tr ("Wallpaper will undock the window."));
        menu.addItem (confirm, y2k::tr ("Undock and use wallpaper"), true, false, menuGlyph (DeviceIcon::wallpaper));
        menu.addItem (cancel, y2k::tr ("Cancel"), true, false, menuGlyph (DeviceIcon::close));
    }
    else
    {
        for (int i = 0; i < (tiny ? view : settings); ++i)
        {
           #if ! JUCE_WINDOWS
            if (i == stick || i == wallpaper) continue;
           #endif
            menu.addItem (i + 1, buttons[i]->getButtonText(), true, false, menuGlyph (static_cast<DeviceIcon> (i), edge));
        }
        if (tiny && edge < 0)
        {
            menu.addSeparator();
            menu.addItem (pinWindow, y2k::tr ("Always on Top"), true, pin, menuGlyph (DeviceIcon::pin));
            menu.addItem (minimiseWindow, y2k::tr ("Minimise"), true, false, menuGlyph (DeviceIcon::minimise));
        }
    }
    auto& target = anchor (action);
    menu.showMenuAsync (withFullScreenMenuArea (juce::PopupMenu::Options()
                            .withTargetComponent (&target).withDeletionCheck (*this), target),
        [safe = juce::Component::SafePointer<WindowTools> (this), action] (int id)
        {
            if (! safe || ! safe->isShowing()) return;
            auto& ws = safe->workspace;
            if (safe->anchor (action).isShowing()) safe->anchor (action).grabKeyboardFocus();
            if (id == pinWindow && safe->togglePin) safe->togglePin();
            else if (id == minimiseWindow && safe->minimise) safe->minimise();
            else if (id == confirm && ws.onWallpaperModeRequested) ws.onWallpaperModeRequested (true);
            else if (id == undock && ws.onStickExitClicked) ws.onStickExitClicked();
            else if (id >= edgeBase && id < undock && safe->dock) safe->dock (id - edgeBase);
            else if (id > 0 && id <= view) safe->activate (static_cast<Action> (id - 1));
        });
}
