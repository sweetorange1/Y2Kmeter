#include "source/ui/PresetAccordionPopup.h"

#include "source/i18n/Localisation.h"
#include "source/ui/AcidMetal.h"
#include "source/ui/BackdropMenuWidgets.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Paper.h"
#include "source/ui/SignalChrome.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/Millennium.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/PinkXPAlertDialog.h"
#include "source/ui/PinkXPStyle.h"

#include <array>

namespace y2k::ui
{

preset_popup::Slot preset_popup::chooseSlot (juce::Rectangle<int> anchor,
                                             juce::Rectangle<int> workArea,
                                             int width, int desiredHeight) noexcept
{
    const auto work = popup_guard::clampRectToSingleMonitorWorkArea (workArea, workArea, 4);
    if (work.isEmpty())
        return {};

    const int below = juce::jlimit (work.getY(), work.getBottom(), anchor.getBottom() + 2);
    const int above = juce::jlimit (work.getY(), work.getBottom(), anchor.getY() - 2);
    const int roomDown = work.getBottom() - below;
    const int roomUp = above - work.getY();
    const int w = juce::jmin (width, work.getWidth());
    const int x = juce::jlimit (work.getX(), work.getRight() - w, anchor.getX());

    // Only clamp horizontally. Pushing a full-screen-height popup back onto
    // the screen can cover the button and break the anchor on the next resize.
    if (roomUp == 0 && roomDown == 0)
        return { { x, work.getY(), w, work.getHeight() }, false };
    if (roomDown >= desiredHeight || roomDown >= roomUp)
        return { { x, below, w, roomDown }, false };
    const int h = juce::jmin (roomUp, desiredHeight);
    return { { x, above - h, w, h }, true };
}

namespace
{
    constexpr int kBorderPx        = 2;
    constexpr int kPadPx           = 6;
    constexpr int kUtilRowH        = 30;
    constexpr int kSearchRowH      = 28;
    constexpr int kSearchGapPx     = 4;
    constexpr int kGroupRowH       = 32;
    constexpr int kPresetRowH      = 28;
    constexpr int kSepBandH        = 10;
    constexpr int kMinPopupW       = 310;
    constexpr int kMaxPopupW       = 430;
    constexpr int kMaxPopupH       = 880;

    // Resolve per label. A custom preset name can need the original typeface
    // even when its neighbours use the skin's display font.
    juce::Font presetLabelFont (const juce::String& label, const juce::Font& base)
    {
        // Preset names start in unscaled note-font units. Bring only the
        // themed labels to the optical size of the adjacent toolbar controls.
        auto font = PinkXP::controlLabelFont (label, base);
        if (font.getTypefacePtr() == base.getTypefacePtr()) return base;
        const auto scale = juce::jmax (.86f, PinkXP::uiScale());
        return font.withHeight (font.getHeight() * 1.40f * scale);
    }

    int presetLabelWidth (const juce::String& label, const juce::Font& base)
    {
        const auto font = presetLabelFont (label, base);
        return (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (label, font));
    }

    void drawPresetLabel (juce::Graphics& g, const juce::String& label, juce::Rectangle<int> area,
                          juce::Justification alignment, const juce::Font& base)
    {
        PinkXP::SymbolGlyphs::drawText (g, label, area, alignment, presetLabelFont (label, base));
    }

    // The list is a separate opaque component. Resolve the same palette for each
    // paint pass so the viewport, sticky controls and floating panes stay in sync.
    struct PresetSurface
    {
        using Rect = juce::Rectangle<int>;
        using Colour = juce::Colour;
        using Glass = PinkXP::Liquid::Surface;

        const bool glass = PinkXP::Liquid::enabled();
        const bool metal = PinkXP::Metal::enabled();
        const bool desktop = PinkXP::Desktop::enabled();
        const bool modern = PinkXP::Paper::enabled();
        const bool signal = PinkXP::SignalChrome::enabled();
        const bool device = PinkXP::Millennium::enabled();
        const bool themed = glass || metal || desktop || modern || signal || device;
        const Colour paper = desktop ? PinkXP::Desktop::dialogPaper() : PinkXP::face;
        const Colour field = desktop ? PinkXP::Desktop::menuPaper() : PinkXP::content;
        const Colour ink = desktop ? PinkXP::Desktop::bodyInk() : PinkXP::readableInkOn (paper);
        const Colour accent = desktop ? PinkXP::Desktop::menuHighlight() : PinkXP::sel;
        const Colour fieldInk = PinkXP::readableInkOn (field);

        void frame (juce::Graphics& g, Rect bounds) const
        {
            if (device)
                PinkXP::drawRaised (g, bounds, paper);
            else if (desktop)
                PinkXP::Desktop::dialogFrame (g, bounds);
            else if (modern)
                PinkXP::Paper::drawControl (g, bounds, paper, false, false);
            else if (glass)
            {
                PinkXP::Liquid::drawPopupPanel (g, bounds, paper, accent);
            }
            else if (metal)
            {
                PinkXP::Metal::drawBar (g, bounds, true);
                g.setColour (paper);
                g.fillRect (bounds.reduced (3));
                g.setColour (ink.withAlpha (.46f));
                g.drawRect (bounds.reduced (2));
            }
            else if (signal)
            {
                g.fillAll (field);
                g.setColour (PinkXP::Craft::readableAccentOn (accent, field, 3.0f));
                g.drawRect (bounds, kBorderPx);
            }
            else
            {
                PinkXP::drawRaised (g, bounds, PinkXP::face);
                g.setColour (PinkXP::dark);
                g.drawRect (bounds, kBorderPx);
            }
        }

        void well (juce::Graphics& g, Rect bounds, bool focused = false) const
        {
            if (glass)
                PinkXP::Liquid::drawSurface (g, bounds.toFloat(), Glass::well, field, accent,
                                             (float) PinkXP::ui (8));
            else if (desktop && PinkXP::Desktop::luna())
            {
                g.setColour (field);
                g.fillRect (bounds);
                g.setColour (accent.withAlpha (.68f));
                g.drawRect (bounds);
            }
            else
                PinkXP::drawSunken (g, bounds, field);

            if (focused)
                y2k::ui::devicePanel::editorRim (g, bounds, field, true);
        }

        // Reserve the most reflective surfaces for the group headers. The action
        // keys use the body palette and the longer lists use a quieter selection.
        Colour header (juce::Graphics& g, Rect bounds, bool hot, bool open) const
        {
            const auto r = bounds.reduced (0, 1);
            if (device)
            {
                const auto base = open ? accent : hot ? paper.interpolatedWith (accent, .28f) : paper;
                PinkXP::Millennium::drawKey (g, r, base, open ? PinkXP::Millennium::Relief::pressed
                                                               : PinkXP::Millennium::Relief::raised);
                return PinkXP::readableInkOn (base);
            }
            if (signal)
            {
                if (hot || open)
                {
                    PinkXP::SignalChrome::drawBand (g, r);
                    if (hot)
                    {
                        g.setColour (PinkXP::SignalChrome::titleInk().withAlpha (.64f));
                        g.drawRect (r.reduced (1));
                    }
                    return PinkXP::SignalChrome::titleInk();
                }
                PinkXP::Craft::drawControlChrome (g, r, paper);
                return ink;
            }
            if (modern)
            {
                const auto base = open ? accent : paper;
                PinkXP::Paper::drawControl (g, r, base, false, hot, open);
                return PinkXP::readableInkOn (base);
            }
            if (desktop)
            {
                if (open || hot)
                {
                    PinkXP::Desktop::drawBar (g, r);
                    if (hot)
                    {
                        g.setColour (juce::Colours::white.withAlpha (.7f));
                        g.drawRect (r.reduced (2));
                    }
                    return PinkXP::Desktop::textColour();
                }
                PinkXP::Desktop::drawControl (g, r, paper, false, false);
                return ink;
            }
            if (metal)
            {
                PinkXP::Metal::drawPlate (g, r);
                if (hot || open)
                {
                    g.setColour (accent.withAlpha (hot ? .29f : .17f));
                    g.fillRect (r.reduced (1));
                    g.setColour (accent);
                    g.fillRect (r.withWidth (PinkXP::ui (3)));
                }
                return PinkXP::Metal::textColour();
            }
            const auto base = paper.interpolatedWith (accent, hot ? .26f : open ? .14f : .0f);
            PinkXP::Liquid::drawSurface (g, r.toFloat(), Glass::band, base, accent, (float) PinkXP::ui (8));
            if (hot || open)
            {
                g.setColour (accent.withAlpha (hot ? .95f : .66f));
                g.drawRoundedRectangle (r.toFloat().reduced (.6f), (float) PinkXP::ui (8), 1.2f);
            }
            return PinkXP::readableInkOn (base);
        }

        Colour key (juce::Graphics& g, Rect r, bool hot, bool primary) const
        {
            if (signal || device)
            {
                const auto base = primary ? accent : paper;
                PinkXP::Craft::drawControlChrome (g, r, base, hot ? PinkXP::ControlState::hover
                    : primary ? PinkXP::ControlState::active : PinkXP::ControlState::normal);
                return PinkXP::readableInkOn (base);
            }
            if (modern)
            {
                const auto base = primary ? accent : paper;
                PinkXP::Paper::drawControl (g, r, base, false, hot, primary);
                return PinkXP::readableInkOn (base);
            }
            if (desktop)
            {
                PinkXP::Desktop::drawControl (g, r, paper, false, hot, primary);
                return ink;
            }
            const auto base = PinkXP::btnFace.interpolatedWith (accent, hot ? .22f : primary ? .14f : 0.f);
            if (glass)
                PinkXP::Liquid::drawControl (g, r, base, false, hot, primary);
            else
                PinkXP::Metal::drawControl (g, r, base, false, hot, primary);
            return PinkXP::readableInkOn (base);
        }

        Colour option (juce::Graphics& g, Rect r, bool hot, bool active) const
        {
            if (device && (hot || active))
            {
                const auto base = hot ? accent : field.interpolatedWith (accent, .17f);
                PinkXP::Millennium::drawKey (g, r.reduced (1), base, PinkXP::Millennium::Relief::pressed);
                return PinkXP::readableInkOn (base);
            }
            if (signal)
            {
                if (hot && PinkXP::getCurrentSkin() == PinkXP::SkinId::crt)
                {
                    PinkXP::SignalChrome::drawBand (g, r);
                    return PinkXP::SignalChrome::titleInk();
                }
                const auto fill = active ? field.interpolatedWith (PinkXP::accent2, .14f)
                                          : hot ? field.interpolatedWith (accent, .13f) : field;
                g.setColour (fill);
                g.fillRect (r);
                if (hot)
                {
                    g.setColour (PinkXP::Craft::readableAccentOn (accent, fill, 3.f));
                    g.drawRect (r.reduced (1));
                }
                if (! active) return PinkXP::readableInkOn (fill);
                const auto colour = PinkXP::Craft::readableAccentOn (PinkXP::accent2, fill, 4.5f);
                g.setColour (colour);
                g.fillRect (r.withWidth (PinkXP::ui (2)));
                return colour;
            }
            const auto base = hot ? accent : active ? field.interpolatedWith (accent, .23f) : field;
            if (glass && (hot || active))
                PinkXP::Liquid::drawSurface (g, r.toFloat(), Glass::key, base, accent, (float) PinkXP::ui (7));
            else
            {
                g.setColour (base);
                if (glass)
                    g.fillRoundedRectangle (r.toFloat().reduced (.5f), (float) PinkXP::ui (6));
                else
                    g.fillRect (r);
                if (metal)
                {
                    g.setColour (PinkXP::readableInkOn (base).withAlpha (.15f));
                    g.fillRect (r.withTop (r.getBottom() - 1));
                }
            }
            if (active && ! hot)
            {
                g.setColour (PinkXP::Craft::readableAccentOn (accent, base, 3.f));
                if (glass)
                    g.drawRoundedRectangle (r.toFloat().reduced (.5f), (float) PinkXP::ui (7), 1.f);
                else
                    g.drawRect (r);
            }
            return hot || active ? PinkXP::readableInkOn (base) : fieldInk;
        }

        void badge (juce::Graphics& g, Rect r, bool hot, bool active, Colour normal, Colour normalInk) const
        {
            const auto base = themed ? (hot ? paper : active ? accent : field.interpolatedWith (ink, .10f))
                                     : (hot ? PinkXP::dark : active ? PinkXP::sel : normal);
            g.setColour (base);
            if (device)
                PinkXP::Millennium::drawKey (g, r, base, PinkXP::Millennium::Relief::recessed);
            else if (glass || metal)
            {
                const float radius = (float) r.getHeight() * .5f;
                g.fillRoundedRectangle (r.toFloat(), radius);
                g.setColour (PinkXP::readableInkOn (base).withAlpha (.20f));
                g.drawRoundedRectangle (r.toFloat().reduced (.5f), radius, 1.f);
            }
            else
            {
                g.fillRect (r);
                g.setColour (desktop ? ink.withAlpha (.43f) : PinkXP::dark);
                g.drawRect (r);
            }
            g.setColour (themed || hot || active ? PinkXP::readableInkOn (base)
                                                  : PinkXP::Craft::readableAccentOn (normalInk, base, 4.5f));
        }
    };

    // Crisp 14x14 pixel-snapped hard-edge Y2K icon drawer (pure integer geometry, 0px corners, zero gradients/tofu)
    void drawY2KPixelIcon (juce::Graphics& g,
                           juce::Rectangle<int> slot,
                           PresetAccordionIcon icon,
                           juce::Colour fg,
                           juce::Colour accent,
                           bool isHot)
    {
        if (icon == PresetAccordionIcon::none)
            return;

        const int s  = juce::jmax (12, PinkXP::ui (14));
        const int ox = slot.getCentreX() - s / 2;
        const int oy = slot.getCentreY() - s / 2;
        const auto px = [ox, oy, s] (int x, int y, int w, int h) -> juce::Rectangle<int>
        {
            const int x0 = ox + (x * s) / 14;
            const int y0 = oy + (y * s) / 14;
            const int x1 = ox + ((x + w) * s) / 14;
            const int y1 = oy + ((y + h) * s) / 14;
            return { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
        };
        const auto fill = [&] (int x, int y, int w, int h, juce::Colour col)
        {
            g.setColour (col);
            g.fillRect (px (x, y, w, h));
        };
        const bool device = PinkXP::Millennium::enabled();
        const auto field = isHot ? PinkXP::sel : PinkXP::face;
        const auto hi = device ? y2k::ui::devicePanel::detail (field).withMultipliedAlpha (fg.getFloatAlpha())
                               : isHot ? fg : accent;
        if (device)
        {
            using Icon = PresetAccordionIcon;
            using PinkXP::Millennium::Glyph;
            const auto draw = [&] (Glyph kind)
            {
                PinkXP::Millennium::drawGlyph (g, { ox, oy, s, s }, kind, fg, hi);
            };
            switch (icon)
            {
                case Icon::restorePrevious: return draw (Glyph::reset);
                case Icon::shareCard: return draw (Glyph::share);
                case Icon::exportVideo:
                    for (int i = 0; i < 4; ++i) fill (1 + 3 * i, 0, 2, 2, hi);
                    return PinkXP::Millennium::drawGlyph (g, px (1, 3, 11, 11), Glyph::play, fg, hi);
                case Icon::quickWizard: return draw (Glyph::appearance);
                case Icon::obsGuide: return draw (Glyph::view);
                case Icon::loadLocal: return draw (Glyph::folder);
                case Icon::workshopShare:
                case Icon::workshopDownload:
                    fill (1, 12, 12, 2, hi);
                    return PinkXP::Millennium::drawGlyph (g, px (1, 0, 12, 11),
                        icon == Icon::workshopShare ? Glyph::up : Glyph::down, fg, hi);
                case Icon::copyCode: return draw (Glyph::undock);
                case Icon::pasteCode: return draw (Glyph::dock);
                case Icon::grpEveryday: return draw (Glyph::note);
                case Icon::grpMixing: return draw (Glyph::gain);
                case Icon::grpVisuals: return draw (Glyph::view);
                case Icon::grpFullscreen: return draw (Glyph::expand);
                case Icon::grpStick: return draw (Glyph::stick);
                case Icon::backdropMode: return draw (Glyph::backdrop);
                case Icon::backdropNormal: return PinkXP::Millennium::drawMark (g, px (0, 0, 14, 14), fg);
                case Icon::backdropClickThrough: return draw (Glyph::focus);
                case Icon::backdropWallpaper: return draw (Glyph::wallpaper);
                case Icon::backdropOptions: return draw (Glyph::settings);
                case Icon::fillCanvas:
                case Icon::clearCanvas:
                    break; // use the same pixel silhouettes with the device material below
                case Icon::addModule:
                    PinkXP::Millennium::drawFrame (g, px (0, 0, 14, 14), field, PinkXP::Millennium::Relief::raised);
                    fill (3, 6, 8, 2, hi);
                    fill (6, 3, 2, 8, hi);
                    return;
                case Icon::grpVertical:
                    PinkXP::Millennium::drawCell (g, px (3, 0, 8, 4), fg, true);
                    PinkXP::Millennium::drawCell (g, px (3, 5, 8, 4), hi, true);
                    PinkXP::Millennium::drawCell (g, px (3, 10, 8, 4), fg, true);
                    return;
                // Preserve the floppy notch, keyed green and alpha checker as universal cues.
                case Icon::saveLocal:
                case Icon::backdropGreen:
                case Icon::backdropTransparent:
                case Icon::none: break;
            }
        }

        switch (icon)
        {
            case PresetAccordionIcon::fillCanvas:
                // A die with five individually cut pips.
                if (device) PinkXP::Millennium::drawFrame (g, px (0, 0, 14, 14), field, PinkXP::Millennium::Relief::raised);
                else
                {
                    fill (1, 0, 12, 1, fg); fill (1, 13, 12, 1, fg);
                    fill (0, 1, 1, 12, fg); fill (13, 1, 1, 12, fg);
                }
                for (int x : { 3, 9 }) for (int y : { 3, 9 }) fill (x, y, 2, 2, fg);
                fill (6, 6, 2, 2, hi);
                break;
            case PresetAccordionIcon::clearCanvas:
                fill (1, 2, 12, 2, hi); fill (5, 0, 4, 2, fg);
                fill (2, 5, 2, 8, fg); fill (10, 5, 2, 8, fg); fill (3, 12, 8, 2, fg);
                fill (5, 6, 1, 5, hi); fill (8, 6, 1, 5, hi);
                break;
            case PresetAccordionIcon::addModule:
                // Echo the four corners and plus on the canvas Add button.
                for (int edge : { 0, 13 })
                {
                    fill (0, edge, 4, 1, fg);
                    fill (10, edge, 4, 1, fg);
                    fill (edge, 0, 1, 4, fg);
                    fill (edge, 10, 1, 4, fg);
                }
                fill (3, 6, 8, 2, hi);
                fill (6, 3, 2, 8, hi);
                break;

            case PresetAccordionIcon::restorePrevious:
                // Crisp 14x14 pixel undo / restore curved arrow
                fill (2, 4, 4, 2, hi);       // arrow tip center
                fill (4, 2, 2, 2, hi);       // arrow upper wing
                fill (4, 6, 2, 2, hi);       // arrow lower wing
                fill (6, 4, 5, 2, fg);       // top horizontal shaft
                fill (10, 5, 2, 5, fg);      // right vertical turn
                fill (4, 10, 7, 2, fg);      // bottom return bar
                break;

            case PresetAccordionIcon::shareCard:
                // Retro pixel camera / snapshot card
                fill (4, 1, 5, 2, fg);       // top viewfinder bump
                fill (1, 3, 12, 9, fg);      // outer body
                fill (2, 4, 10, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 5, 4, 5, fg);       // lens frame
                fill (6, 6, 2, 3, hi);       // lens core
                fill (10, 5, 1, 1, hi);      // flash dot
                break;

            case PresetAccordionIcon::exportVideo:
                // Film clapperboard + play pixel
                fill (1, 2, 12, 3, fg);      // clapper top bar
                fill (3, 2, 2, 2, hi);       // stripe 1
                fill (7, 2, 2, 2, hi);       // stripe 2
                fill (11, 2, 1, 2, hi);      // stripe 3
                fill (1, 5, 12, 8, fg);      // frame body
                fill (2, 6, 10, 6, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 7, 1, 4, hi);       // pixel play triangle
                fill (6, 7, 1, 4, hi);
                fill (7, 8, 2, 2, hi);
                fill (9, 9, 1, 1, hi);
                break;

            case PresetAccordionIcon::quickWizard:
                // Y2K 4-point pixel sparkle star + twin twinkle
                fill (6, 1, 2, 12, hi);      // vertical beam
                fill (1, 6, 12, 2, hi);      // horizontal beam
                fill (4, 4, 6, 6, fg);       // inner diamond core
                fill (6, 6, 2, 2, hi);       // center glint
                fill (11, 2, 2, 2, fg);      // corner twinkle
                fill (1, 11, 2, 2, fg);
                break;

            case PresetAccordionIcon::obsGuide:
                // Retro CRT broadcast signal monitor with V-antennas
                fill (3, 1, 2, 2, hi);       // left antenna tip
                fill (5, 2, 1, 2, fg);
                fill (9, 1, 2, 2, hi);       // right antenna tip
                fill (8, 2, 1, 2, fg);
                fill (1, 4, 12, 8, fg);      // CRT body
                fill (2, 5, 8, 6, isHot ? PinkXP::dark : PinkXP::content);
                fill (4, 7, 4, 2, hi);       // broadcast wave
                fill (11, 6, 1, 1, hi);      // dial 1
                fill (11, 9, 1, 1, hi);      // dial 2
                fill (3, 12, 8, 1, fg);      // base
                break;

            case PresetAccordionIcon::saveLocal:
                // Classic 3.5" floppy disk
                fill (1, 1, 11, 12, fg);     // outer shell
                fill (12, 2, 1, 11, fg);     // bevel corner
                fill (4, 1, 6, 4, hi);       // top metal shutter
                fill (8, 2, 1, 2, fg);       // shutter slot
                fill (3, 7, 8, 5, isHot ? PinkXP::dark : PinkXP::content);
                fill (4, 9, 6, 1, fg);       // label line 1
                fill (4, 11, 4, 1, hi);      // label line 2
                break;

            case PresetAccordionIcon::loadLocal:
                // Open pixel folder
                fill (1, 2, 5, 2, hi);       // folder tab
                fill (1, 4, 11, 8, fg);      // back folder
                fill (2, 5, 9, 2, isHot ? PinkXP::dark : PinkXP::content);
                fill (2, 6, 11, 6, fg);      // front open flap
                fill (3, 7, 9, 4, hi);       // inner highlight flap
                break;

            case PresetAccordionIcon::workshopShare:
                // Upload crate arrow
                fill (6, 1, 2, 8, hi);       // arrow shaft
                fill (4, 3, 6, 2, hi);       // arrow head mid
                fill (5, 2, 4, 1, hi);       // arrow head tip
                fill (1, 8, 2, 5, fg);       // crate left wall
                fill (11, 8, 2, 5, fg);      // crate right wall
                fill (1, 11, 12, 2, fg);     // crate base
                break;

            case PresetAccordionIcon::workshopDownload:
                // Download crate arrow
                fill (6, 1, 2, 7, hi);       // arrow shaft
                fill (4, 5, 6, 2, hi);       // arrow head mid
                fill (5, 7, 4, 1, hi);       // arrow head tip
                fill (1, 8, 2, 5, fg);       // crate left wall
                fill (11, 8, 2, 5, fg);      // crate right wall
                fill (1, 11, 12, 2, fg);     // crate base
                break;

            case PresetAccordionIcon::copyCode:
                // Crisp dual-sheet pixel copy / short-code badge
                fill (1, 1, 8, 9, fg);       // back sheet
                fill (2, 2, 6, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 4, 8, 9, fg);       // front sheet
                fill (6, 5, 6, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (7, 6, 4, 1, hi);       // code bar 1
                fill (7, 8, 4, 1, hi);       // code bar 2
                fill (7, 10, 3, 1, fg);      // code bar 3
                break;

            case PresetAccordionIcon::pasteCode:
                // Pixel clipboard with bright import arrow
                fill (4, 1, 6, 2, hi);       // clipboard clip
                fill (2, 2, 10, 11, fg);     // board frame
                fill (3, 4, 8, 8, isHot ? PinkXP::dark : PinkXP::content);
                fill (6, 5, 2, 5, hi);       // arrow shaft
                fill (4, 8, 6, 2, hi);       // arrow head
                fill (5, 10, 4, 1, hi);
                break;

            case PresetAccordionIcon::grpEveryday:
                // CRT desktop monitor + stand
                fill (1, 1, 12, 9, fg);      // monitor bezel
                fill (2, 2, 10, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (3, 4, 4, 3, hi);       // mini meter tile 1
                fill (8, 3, 3, 5, fg);       // mini meter tile 2
                fill (5, 10, 4, 2, fg);      // neck
                fill (3, 12, 8, 1, fg);      // base
                break;

            case PresetAccordionIcon::grpMixing:
                // 3-fader pixel mixer
                fill (2, 1, 2, 12, fg);      // track 1
                fill (6, 1, 2, 12, fg);      // track 2
                fill (10, 1, 2, 12, fg);     // track 3
                fill (1, 3, 4, 3, hi);       // fader cap 1
                fill (5, 8, 4, 3, hi);       // fader cap 2
                fill (9, 5, 4, 3, hi);       // fader cap 3
                break;

            case PresetAccordionIcon::grpVertical:
                // 9:16 vertical phone frame
                fill (3, 0, 8, 14, fg);      // phone body
                fill (4, 2, 6, 9, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 4, 4, 4, hi);       // 9:16 stage visual
                fill (6, 12, 2, 1, hi);      // home bar
                break;

            case PresetAccordionIcon::grpVisuals:
                // Pixel stage eye / cyber prism
                fill (3, 2, 8, 2, fg);       // top lid
                fill (1, 4, 2, 6, fg);       // left corner
                fill (11, 4, 2, 6, fg);      // right corner
                fill (3, 10, 8, 2, fg);      // bottom lid
                fill (3, 4, 8, 6, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 5, 4, 4, hi);       // glowing pupil
                fill (6, 6, 2, 2, fg);       // center iris
                break;

            case PresetAccordionIcon::grpFullscreen:
                // 4-corner fullscreen brackets + center dot
                fill (1, 1, 4, 2, fg);  fill (1, 1, 2, 4, fg);    // TL
                fill (9, 1, 4, 2, fg);  fill (11, 1, 2, 4, fg);   // TR
                fill (1, 11, 4, 2, fg); fill (1, 9, 2, 4, fg);    // BL
                fill (9, 11, 4, 2, fg); fill (11, 9, 2, 4, fg);   // BR
                fill (5, 5, 4, 4, hi);                             // center stage
                break;

            case PresetAccordionIcon::grpStick:
                // Edge dock bar
                fill (1, 1, 12, 12, fg);
                fill (2, 2, 10, 10, device ? field : isHot ? PinkXP::dark : PinkXP::content);
                fill (2, 2, 10, 4, hi);      // docked top strip
                fill (3, 3, 3, 2, fg);       // strip meter block
                fill (7, 3, 4, 2, fg);
                break;

            case PresetAccordionIcon::backdropMode:
                // Layered window over pixel checkerboard backdrop
                fill (4, 4, 9, 9, fg);       // back backdrop frame
                fill (5, 5, 7, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (6, 6, 2, 2, hi);       // checker 1
                fill (10, 6, 2, 2, hi);      // checker 2
                fill (8, 8, 2, 2, hi);       // checker 3
                fill (6, 10, 2, 2, hi);      // checker 4
                fill (10, 10, 2, 2, hi);     // checker 5
                fill (1, 1, 8, 8, fg);       // front window
                fill (2, 2, 6, 2, hi);       // front window titlebar
                fill (2, 4, 6, 4, isHot ? PinkXP::dark : PinkXP::content);
                break;

            case PresetAccordionIcon::backdropNormal:
                // Solid opaque classic window frame
                fill (1, 2, 12, 10, fg);
                fill (2, 3, 10, 2, hi);      // solid title strip
                fill (2, 6, 10, 5, isHot ? PinkXP::dark : PinkXP::btnFace);
                fill (4, 7, 6, 3, hi);       // opaque inner panel
                break;

            case PresetAccordionIcon::backdropGreen:
                // Chroma-key studio screen with corner registration marks
                fill (1, 2, 12, 10, fg);
                fill (2, 3, 10, 8, juce::Colour (0xff00c848));
                fill (3, 4, 2, 1, juce::Colours::black); fill (3, 4, 1, 2, juce::Colours::black);
                fill (9, 4, 2, 1, juce::Colours::black); fill (10, 4, 1, 2, juce::Colours::black);
                fill (3, 9, 2, 1, juce::Colours::black); fill (3, 8, 1, 2, juce::Colours::black);
                fill (9, 9, 2, 1, juce::Colours::black); fill (10, 8, 1, 2, juce::Colours::black);
                fill (6, 6, 2, 2, juce::Colours::white);
                break;

            case PresetAccordionIcon::backdropTransparent:
                // 3x3 crisp alpha checkerboard glass frame
                fill (1, 1, 12, 12, fg);
                fill (2, 2, 10, 10, isHot ? PinkXP::dark : PinkXP::content);
                fill (2, 2, 3, 3, hi);
                fill (8, 2, 4, 3, hi);
                fill (5, 5, 3, 3, hi);
                fill (2, 8, 3, 4, hi);
                fill (8, 8, 4, 4, hi);
                break;

            case PresetAccordionIcon::backdropClickThrough:
                // Dotted ghost frame + pixel pointer arrow passing through
                fill (1, 1, 3, 1, fg); fill (6, 1, 3, 1, fg); fill (10, 1, 3, 1, fg);
                fill (1, 12, 3, 1, fg); fill (1, 4, 1, 3, fg); fill (1, 9, 1, 3, fg);
                fill (12, 3, 1, 3, fg);
                fill (5, 4, 2, 8, hi);       // cursor stem
                fill (7, 6, 2, 2, hi);       // cursor wing
                fill (9, 8, 2, 2, hi);
                fill (7, 10, 2, 3, fg);      // cursor tail
                break;

            case PresetAccordionIcon::backdropWallpaper:
                // Desktop monitor with shortcut icons + live audio wave wallpaper
                fill (1, 1, 12, 9, fg);      // monitor bezel
                fill (2, 2, 10, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (3, 3, 1, 1, fg);       // desktop icon 1
                fill (3, 5, 1, 1, fg);       // desktop icon 2
                fill (5, 6, 2, 2, hi);       // audio bar 1
                fill (7, 4, 2, 4, hi);       // audio bar 2
                fill (9, 5, 2, 3, hi);       // audio bar 3
                fill (5, 10, 4, 2, fg);      // stand neck
                fill (3, 12, 8, 1, fg);      // stand base
                break;

            case PresetAccordionIcon::backdropOptions:
                // Dual horizontal pixel slider tracks + contrasting knobs (opacity & retained elements)
                fill (1, 3, 12, 2, fg);      // upper track
                fill (7, 2, 3,  4, hi);      // upper slider knob
                fill (1, 9, 12, 2, fg);      // lower track
                fill (3, 8, 3,  4, hi);      // lower slider knob
                break;

            case PresetAccordionIcon::none:
                break;
        }
    }

    void drawSearchLensIcon (juce::Graphics& g, juce::Rectangle<int> slot, juce::Colour col)
    {
        const int s  = juce::jmax (10, PinkXP::ui (12));
        const int ox = slot.getCentreX() - s / 2;
        const int oy = slot.getCentreY() - s / 2;
        auto px = [ox, oy, s] (int x, int y, int w, int h) -> juce::Rectangle<int>
        {
            const int x0 = ox + (x * s) / 12;
            const int y0 = oy + (y * s) / 12;
            const int x1 = ox + ((x + w) * s) / 12;
            const int y1 = oy + ((y + h) * s) / 12;
            return { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
        };
        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawGlyph (g, px (0, 0, 9, 9), PinkXP::Millennium::Glyph::focus,
                                           col, y2k::ui::devicePanel::detail (PinkXP::content));
        else
        {
            g.setColour (col);
            g.fillRect (px (2, 1, 5, 1));
            g.fillRect (px (2, 7, 5, 1));
            g.fillRect (px (1, 2, 1, 5));
            g.fillRect (px (7, 2, 1, 5));
        }
        g.setColour (col);
        g.fillRect (px (7, 7, 2, 2));
        g.fillRect (px (9, 9, 2, 2));
    }
}

// ==========================================================
// Embedded CJK-safe search input forwarding Up/Down/Enter/Esc to PresetAccordionPopup
// ==========================================================
class PresetAccordionPopup::SearchInputEditor final : public PinkXP::SafeTextEditor
{
public:
    explicit SearchInputEditor (PresetAccordionPopup& owner)
        : owner_ (owner)
    {
        setMultiLine (false);
        setReturnKeyStartsNewLine (false);
        setScrollbarsShown (false);
        setPopupMenuEnabled (false);
        setInputRestrictions (64);
        getProperties().set ("toy.optOut", true);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey
            || key == juce::KeyPress::upKey
            || key == juce::KeyPress::downKey
            || key == juce::KeyPress::returnKey)
        {
            return owner_.keyPressed (key);
        }
        return PinkXP::SafeTextEditor::keyPressed (key);
    }

    void focusLost (FocusChangeType cause) override
    {
        PinkXP::SafeTextEditor::focusLost (cause);
        owner_.focusLost (cause);
    }

private:
    PresetAccordionPopup& owner_;
};

// ==========================================================
// Non-activating click-through wireframe preview card beside hovered preset row
// ==========================================================
class PresetAccordionPopup::WireframePreviewWindow final : public juce::Component
{
public:
    WireframePreviewWindow()
    {
        setOpaque (! PinkXP::Liquid::enabled());
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (false);
        getProperties().set ("toy.optOut", true);
    }

    ~WireframePreviewWindow() override
    {
        if (isOnDesktop())
            removeFromDesktop();
    }

    void showForItem (const PresetAccordionItem& item,
                      juce::Rectangle<int> popupScreenRc,
                      juce::Rectangle<int> rowScreenRc,
                      const y2k::ui::popup_guard::ResolvedSingleMonitor& targetMon)
    {
        item_ = item;
        const auto displayArea = targetMon.logicalWorkArea;

        const int cardW = PinkXP::ui (236);
        const int cardH = PinkXP::ui (182);

        int x = popupScreenRc.getRight() + PinkXP::ui (6);
        if (! displayArea.isEmpty() && x + cardW > displayArea.getRight() - 4)
            x = popupScreenRc.getX() - cardW - PinkXP::ui (6);

        const int y = rowScreenRc.getY() - PinkXP::ui (12);
        const auto clamped = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (
            { x, y, cardW, cardH }, displayArea, 4);

        y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, targetMon);
        setAlwaysOnTop (true);
        setBounds (clamped);

        if (! isOnDesktop())
        {
            const int flags = juce::ComponentPeer::windowIsTemporary
                            | juce::ComponentPeer::windowIgnoresMouseClicks
                            | getPinkXPLookAndFeel().getMenuWindowFlags();
            addToDesktop (flags);
           #if JUCE_WINDOWS
            // L0-01C: Force JUCE software renderer on Windows transient popup peers
            if (auto* peer = getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
            if (getBounds() != clamped)
                setBounds (clamped);
           #endif
        }

        if (! isVisible())
            setVisible (true);
        y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*this, &targetMon, 4);
        toFront (false);
        repaint();
    }

    void hideCard()
    {
        if (isVisible())
            setVisible (false);
        if (isOnDesktop())
            removeFromDesktop();
    }

    juce::Image renderToSoftwareImage (const PresetAccordionItem& item)
    {
        item_ = item;
        const int cardW = PinkXP::ui (228);
        const int cardH = PinkXP::ui (168);
        setBounds (0, 0, cardW, cardH);
        juce::Image img (juce::Image::ARGB, cardW, cardH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            paintEntireComponent (g, true);
        }
        return img;
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        if (b.isEmpty())
            return;

        const PresetSurface skin;
        skin.frame (g, b);

        auto area = b.reduced (PinkXP::ui (8), PinkXP::ui (6));

        // 1) Top header: preset title + form-factor tag
        auto hdr = area.removeFromTop (PinkXP::ui (18));
        const auto titleInk = skin.themed ? skin.header (g, hdr.expanded (2, 2), false, true) : skin.ink;
        if (skin.themed)
            hdr.reduce (PinkXP::ui (4), 0);
        if (item_.formFactorTag.isNotEmpty())
        {
            const auto tagFont = presetLabelFont (item_.formFactorTag, PinkXP::getNoteFont (9.5f, juce::Font::bold));
            const int tagW = juce::GlyphArrangement::getStringWidthInt (tagFont, item_.formFactorTag) + PinkXP::ui (10);
            auto tagRc = hdr.removeFromRight (tagW).reduced (0, 1);
            skin.badge (g, tagRc, false, true, PinkXP::sel, PinkXP::selInk);
            g.setFont (tagFont);
            g.drawText (item_.formFactorTag, tagRc, juce::Justification::centred, false);
            hdr.removeFromRight (PinkXP::ui (4));
        }

        g.setColour (titleInk);
        drawPresetLabel (g, item_.label, hdr, juce::Justification::centredLeft,
                         PinkXP::getNoteFont (11.5f, juce::Font::bold));

        area.removeFromTop (PinkXP::ui (4));

        // 2) Bottom 2-line module summary
        auto summaryRc = area.removeFromBottom (PinkXP::ui (30));
        area.removeFromBottom (PinkXP::ui (4));

        // 3) Wireframe stage well (proportional aspect fit inside sunken well)
        skin.well (g, area);
        const auto stageOuter = area.reduced (PinkXP::ui (6));
        if (! stageOuter.isEmpty())
        {
            const float ar = juce::jlimit (0.32f, 5.60f, item_.previewAspect);
            int stageW = stageOuter.getWidth();
            int stageH = juce::roundToInt ((float) stageW / ar);
            if (stageH > stageOuter.getHeight())
            {
                stageH = stageOuter.getHeight();
                stageW = juce::roundToInt ((float) stageH * ar);
            }
            stageW = juce::jmax (PinkXP::ui (28), stageW);
            stageH = juce::jmax (PinkXP::ui (22), stageH);

            const juce::Rectangle<int> stage (stageOuter.getCentreX() - stageW / 2,
                                              stageOuter.getCentreY() - stageH / 2,
                                              stageW, stageH);

            g.setColour (skin.paper);
            g.fillRect (stage);
            const auto edge = skin.themed ? skin.ink.withAlpha (.55f) : PinkXP::dark;
            g.setColour (edge);
            g.drawRect (stage, 1);

            const auto innerStage = stage.reduced (1);
            const auto tagFont = PinkXP::getNoteFont (8.5f, juce::Font::bold);
            g.setFont (tagFont);

            for (const auto& t : item_.wireframeTiles)
            {
                const int x0 = innerStage.getX() + juce::roundToInt (t.x0 * (float) innerStage.getWidth());
                const int y0 = innerStage.getY() + juce::roundToInt (t.y0 * (float) innerStage.getHeight());
                const int x1 = innerStage.getX() + juce::roundToInt (t.x1 * (float) innerStage.getWidth());
                const int y1 = innerStage.getY() + juce::roundToInt (t.y1 * (float) innerStage.getHeight());
                juce::Rectangle<int> tr (x0, y0, juce::jmax (3, x1 - x0), juce::jmax (3, y1 - y0));
                tr = tr.getIntersection (innerStage);
                if (tr.isEmpty())
                    continue;

                const auto tileBg = skin.themed ? skin.field.interpolatedWith (skin.accent, t.isPrimary ? .30f : .08f)
                                    : t.isPrimary
                                        ? PinkXP::sel.withAlpha (0.28f).overlaidWith (PinkXP::btnFace.withAlpha (0.72f))
                                        : PinkXP::btnFace;
                g.setColour (tileBg);
                g.fillRect (tr);

                // Top 2px mini module title strip
                if (tr.getHeight() >= 8)
                {
                    g.setColour (t.isPrimary ? skin.accent : skin.accent.withAlpha (0.62f));
                    g.fillRect (tr.getX(), tr.getY(), tr.getWidth(), 2);
                }

                g.setColour (edge);
                g.drawRect (tr, 1);

                if (t.shortTag.isNotEmpty() && tr.getWidth() >= 22 && tr.getHeight() >= 12)
                {
                    g.setColour (PinkXP::readableInkOn (tileBg).withAlpha (0.90f));
                    g.drawFittedText (t.shortTag, tr.reduced (2, 1), juce::Justification::centred, 1, 0.75f);
                }
            }
        }

        // 4) Module summary text
        if (item_.moduleSummary.isNotEmpty())
        {
            g.setColour (skin.ink.withAlpha (0.86f));
            g.setFont (PinkXP::getNoteFont (9.8f, juce::Font::plain));
            g.drawFittedText (item_.moduleSummary, summaryRc, juce::Justification::topLeft, 2, 0.90f);
        }
    }

private:
    PresetAccordionItem item_;
};

// ==========================================================
// Hover-Cascade Interactive Side Control Panel for "Transparent / Green Screen Options"
//   - Expands immediately on hovering over the "Transparent / Green Screen Options" row
//   - Preserves PresetAccordionPopup open & expanded state while dragging opacity or toggling elements
//   - Clamped strictly inside the same single monitor as PresetAccordionPopup
// ==========================================================
class PresetAccordionPopup::BackdropOptionsFlyoutWindow final : public juce::Component
{
public:
    explicit BackdropOptionsFlyoutWindow (std::function<void()> onAnyOptionMutated = {})
        : onMutated_ (std::move (onAnyOptionMutated))
    {
        setOpaque (! PinkXP::Liquid::enabled());
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setLookAndFeel (&getPinkXPLookAndFeel());
        getProperties().set ("toy.optOut", true);

        opacityItem_ = std::make_unique<BackdropOpacitySliderItem> ([this] (float)
        {
            repaint();
            if (onMutated_)
                onMutated_();
        });
        opacityItem_->setWantsKeyboardFocus (false);
        addAndMakeVisible (*opacityItem_);

        struct ToggleSpec
        {
            const char* labelKey;
            bool PinkXP::BackdropVisibility::* field;
        };
        static const ToggleSpec kSpecs[6] = {
            { "Top Title Bar",                &PinkXP::BackdropVisibility::appTitleBar     },
            { "Bottom Toolbar",               &PinkXP::BackdropVisibility::bottomToolbar   },
            { "Canvas Background & Stickers", &PinkXP::BackdropVisibility::canvasBackdrop  },
            { "Module Title Bars & Controls", &PinkXP::BackdropVisibility::moduleChrome    },
            { "Module Panel Backplates",      &PinkXP::BackdropVisibility::moduleBackplate },
            { "Chart Grids & Scale Labels",   &PinkXP::BackdropVisibility::moduleGuides    }
        };

        for (size_t i = 0; i < 6; ++i)
        {
            const auto field = kSpecs[i].field;
            toggleItems_[i] = std::make_unique<BackdropVisibilityCheckboxItem> (
                juce::String (kSpecs[i].labelKey),
                [field]() { return PinkXP::getBackdropVisibility().*field; },
                [this, field] (bool next)
                {
                    auto v = PinkXP::getBackdropVisibility();
                    v.*field = next;
                    PinkXP::setBackdropVisibility (v);
                    repaint();
                    if (onMutated_)
                        onMutated_();
                });
            toggleItems_[i]->setWantsKeyboardFocus (false);
            addAndMakeVisible (*toggleItems_[i]);
        }

        resetItem_ = std::make_unique<BackdropVisibilityResetItem>();
        resetItem_->setWantsKeyboardFocus (false);
        addAndMakeVisible (*resetItem_);
    }

    ~BackdropOptionsFlyoutWindow() override
    {
        hideFlyout();
        setLookAndFeel (nullptr);
    }

    juce::Point<int> computeIdealSize() const
    {
        const int padX   = PinkXP::ui (6);
        const int padY   = PinkXP::ui (6);
        const int hdrH   = PinkXP::ui (22);
        const int secH   = PinkXP::ui (18);
        const int sepH   = PinkXP::ui (7);

        int maxItemW = PinkXP::ui (242);
        const auto titleStr  = y2k::tr ("Transparent / Green Screen Options");
        const auto titleFont = PinkXP::getNoteFont (10.8f, juce::Font::bold);
        maxItemW = juce::jmax (maxItemW, presetLabelWidth (titleStr, titleFont) + PinkXP::ui (24));

        int w = 0, h = 0;
        int totalH = kBorderPx * 2 + padY * 2 + hdrH + PinkXP::ui (3);

        opacityItem_->getIdealSize (w, h);
        maxItemW = juce::jmax (maxItemW, w);
        totalH += h + sepH + secH;

        for (size_t i = 0; i < 3; ++i)
        {
            toggleItems_[i]->getIdealSize (w, h);
            maxItemW = juce::jmax (maxItemW, w);
            totalH += h;
        }

        totalH += sepH + secH;
        for (size_t i = 3; i < 6; ++i)
        {
            toggleItems_[i]->getIdealSize (w, h);
            maxItemW = juce::jmax (maxItemW, w);
            totalH += h;
        }

        totalH += sepH;
        resetItem_->getIdealSize (w, h);
        maxItemW = juce::jmax (maxItemW, w);
        totalH += h;

        return { maxItemW + (kBorderPx + padX) * 2, totalH };
    }

    void showBesideRow (juce::Rectangle<int> popupScreenRc,
                        juce::Rectangle<int> rowScreenRc,
                        const y2k::ui::popup_guard::ResolvedSingleMonitor& targetMon,
                        bool attachToDesktopPeer)
    {
        const auto sz          = computeIdealSize();
        const auto displayArea = targetMon.logicalWorkArea;

        int x = popupScreenRc.getRight() + 2;
        if (! displayArea.isEmpty() && x + sz.x > displayArea.getRight() - 4)
            x = popupScreenRc.getX() - sz.x - 2;

        const int y = rowScreenRc.getY() - PinkXP::ui (6);
        const auto clamped = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (
            { x, y, sz.x, sz.y }, displayArea, 4);

        y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, targetMon);
        setAlwaysOnTop (true);
        setBounds (clamped);
        resized();

        if (attachToDesktopPeer && ! isOnDesktop())
        {
            const int flags = juce::ComponentPeer::windowIsTemporary
                            | juce::ComponentPeer::windowIgnoresKeyPresses;
            addToDesktop (flags);
           #if JUCE_WINDOWS
            if (auto* peer = getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
            if (getBounds() != clamped)
                setBounds (clamped);
           #endif
        }

        if (! isVisible())
            setVisible (true);
        if (attachToDesktopPeer)
        {
            y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*this, &targetMon, 4);
            toFront (false);
        }
        repaint();
    }

    void hideFlyout()
    {
        if (isVisible())
            setVisible (false);
        if (isOnDesktop())
            removeFromDesktop();
    }

    bool isPointerOrDragActive() const noexcept
    {
        if (! isVisible())
            return false;
        if (isMouseOverOrDragging (true))
            return true;
        if (isOnDesktop())
        {
            const auto mousePos = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
            if (getScreenBounds().expanded (8, 6).contains (mousePos))
                return true;
        }
        return false;
    }

    void resized() override
    {
        const int innerX = kBorderPx + PinkXP::ui (6);
        const int innerW = juce::jmax (80, getWidth() - innerX * 2);
        const int hdrH   = PinkXP::ui (22);
        const int secH   = PinkXP::ui (18);
        const int sepH   = PinkXP::ui (7);

        int y = kBorderPx + PinkXP::ui (6);
        headerBounds_ = { innerX, y, innerW, hdrH };
        y += hdrH + PinkXP::ui (3);

        int iw = 0, ih = 0;
        opacityItem_->getIdealSize (iw, ih);
        opacityItem_->setBounds (innerX, y, innerW, ih);
        y += ih;

        sepY_[0] = y + sepH / 2;
        y += sepH;
        secBounds_[0] = { innerX, y, innerW, secH };
        y += secH;

        for (size_t i = 0; i < 3; ++i)
        {
            toggleItems_[i]->getIdealSize (iw, ih);
            toggleItems_[i]->setBounds (innerX, y, innerW, ih);
            y += ih;
        }

        sepY_[1] = y + sepH / 2;
        y += sepH;
        secBounds_[1] = { innerX, y, innerW, secH };
        y += secH;

        for (size_t i = 3; i < 6; ++i)
        {
            toggleItems_[i]->getIdealSize (iw, ih);
            toggleItems_[i]->setBounds (innerX, y, innerW, ih);
            y += ih;
        }

        sepY_[2] = y + sepH / 2;
        y += sepH;
        resetItem_->getIdealSize (iw, ih);
        resetItem_->setBounds (innerX, y, innerW, ih);
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        if (b.isEmpty())
            return;

        const PresetSurface skin;
        skin.frame (g, b);

        // Top accent header bar
        auto titleInk = PinkXP::readableInkOn (PinkXP::btnFace);
        if (skin.themed)
            titleInk = skin.header (g, headerBounds_, false, true);
        else
        {
            g.setColour (PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.20f));
            g.fillRect (headerBounds_);
            g.setColour (PinkXP::dark.withAlpha (0.75f));
            g.drawRect (headerBounds_, 1);
        }

        const auto hdrFont = PinkXP::getNoteFont (10.6f, juce::Font::bold);
        auto hdrTextRc = headerBounds_.reduced (PinkXP::ui (6), 0);
        const auto hdrIconSlot = hdrTextRc.removeFromLeft (PinkXP::ui (15));
        hdrTextRc.removeFromLeft (PinkXP::ui (5));
        drawY2KPixelIcon (g, hdrIconSlot, PresetAccordionIcon::backdropOptions,
                          titleInk, skin.accent, skin.themed);
        g.setColour (titleInk);
        drawPresetLabel (g, y2k::tr ("Transparent / Green Screen Options"),
                         hdrTextRc, juce::Justification::centredLeft, hdrFont);

        const int innerX = kBorderPx + PinkXP::ui (6);
        const int innerW = juce::jmax (40, getWidth() - innerX * 2);
        for (int s = 0; s < 3; ++s)
        {
            g.setColour (skin.themed ? skin.ink.withAlpha (.24f) : PinkXP::shdw);
            g.fillRect (innerX, sepY_[s], innerW, 1);
            g.setColour (skin.themed ? juce::Colours::white.withAlpha (.44f) : PinkXP::hl);
            g.fillRect (innerX, sepY_[s] + 1, innerW, 1);
        }

        const auto secFont = PinkXP::getNoteFont (10.0f, juce::Font::bold);
        g.setColour ((skin.themed ? skin.ink : PinkXP::ink).withAlpha (0.80f));
        drawPresetLabel (g, y2k::tr ("Window Chrome"), secBounds_[0].reduced (PinkXP::ui (6), 0),
                         juce::Justification::centredLeft, secFont);
        drawPresetLabel (g, y2k::tr ("Module Appearance"), secBounds_[1].reduced (PinkXP::ui (6), 0),
                         juce::Justification::centredLeft, secFont);
    }

private:
    std::function<void()>                                       onMutated_;
    std::unique_ptr<BackdropOpacitySliderItem>                  opacityItem_;
    std::array<std::unique_ptr<BackdropVisibilityCheckboxItem>, 6> toggleItems_;
    std::unique_ptr<BackdropVisibilityResetItem>                resetItem_;
    juce::Rectangle<int>                                        headerBounds_;
    juce::Rectangle<int>                                        secBounds_[2];
    int                                                         sepY_[3] { 0, 0, 0 };
};

class PresetAccordionPopup::FlyoutHoverGraceTimer final : public juce::Timer
{
public:
    explicit FlyoutHoverGraceTimer (PresetAccordionPopup& owner) noexcept : owner_ (owner) {}
    void timerCallback() override { owner_.handleBackdropFlyoutGraceTick(); }

    void armGraceCountdown()
    {
        leaveTimestampMs_ = juce::Time::getMillisecondCounter();
        if (! isTimerRunning())
            startTimer (45);
    }

    void cancel()
    {
        stopTimer();
        leaveTimestampMs_ = 0;
    }

    juce::uint32 elapsedSinceLeaveMs() const noexcept
    {
        return leaveTimestampMs_ == 0 ? 0 : (juce::Time::getMillisecondCounter() - leaveTimestampMs_);
    }

private:
    PresetAccordionPopup& owner_;
    juce::uint32          leaveTimestampMs_ = 0;
};

// ==========================================================
// Scrollable preset group & item list hosted inside listViewport_ below sticky header
// ==========================================================
class PresetAccordionPopup::PresetListViewport final : public juce::Viewport
{
public:
    PresetListViewport() : juce::Viewport ("presetAccordionViewport") {}
    PresetAccordionPopup* owner = nullptr;

    void visibleAreaChanged (const juce::Rectangle<int>& area) override
    {
        // Includes dragging the scrollbar thumb and native wheel scrolling.
        if (area.getY() == lastY)
            return;
        lastY = area.getY();
        if (owner != nullptr)
            owner->listScrolled();
    }

private:
    int lastY = 0;
};

class PresetAccordionPopup::PresetListContent final : public juce::Component
{
public:
    explicit PresetListContent (PresetAccordionPopup& owner) noexcept
        : owner_ (owner)
    {
        setOpaque (! PinkXP::Liquid::enabled());
        setWantsKeyboardFocus (false);
        getProperties().set ("toy.optOut", true);
    }

    void paint (juce::Graphics& g) override
    {
        // Keep the parent's glass gradient continuous behind rounded headers and rows.
        if (! PinkXP::Liquid::enabled())
            g.fillAll (PresetSurface().paper);
        owner_.paintListRows (g, g.getClipBounds());
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        owner_.handlePointerMove (owner_.getLocalPoint (this, e.getPosition()));
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        owner_.handlePointerExit();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        owner_.handlePointerUp (owner_.getLocalPoint (this, e.getPosition()));
    }

private:
    PresetAccordionPopup& owner_;
};

PresetAccordionPopup::PresetAccordionPopup (PresetAccordionState initialState,
                                            std::function<void (int actionId)> onActionSelected,
                                            std::function<void()> onDismissed)
    : state_ (std::move (initialState)),
      onActionSelected_ (std::move (onActionSelected)),
      onDismissed_ (std::move (onDismissed))
{
    setOpaque (! PinkXP::Liquid::enabled());
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
    setRepaintsOnMouseActivity (true);
    setLookAndFeel (&getPinkXPLookAndFeel());
    getProperties().set ("toy.optOut", true);

    listContent_  = std::make_unique<PresetListContent> (*this);
    listViewport_ = std::make_unique<PresetListViewport>();
    listViewport_->setLookAndFeel (&getPinkXPLookAndFeel());
    listViewport_->getVerticalScrollBar().setLookAndFeel (&getPinkXPLookAndFeel());
    listViewport_->setViewedComponent (listContent_.get(), false);
    listViewport_->setScrollBarsShown (true, false, true, false);
    listViewport_->setScrollBarThickness (PinkXP::ui (10));
    listViewport_->setWantsKeyboardFocus (false);
    listViewport_->getProperties().set ("toy.optOut", true);
    addAndMakeVisible (*listViewport_);

    if (! state_.groups.empty())
    {
        searchEditor_ = std::make_unique<SearchInputEditor> (*this);
        const PresetSurface skin;
        const auto text = skin.themed ? skin.fieldInk : PinkXP::ink;
        PinkXP::styleSafeTextEditor (*searchEditor_,
                                     PinkXP::getNoteFont (11.5f, juce::Font::plain),
                                     text,
                                     juce::Colours::transparentBlack,
                                     skin.accent,
                                     skin.themed ? PinkXP::readableInkOn (skin.accent) : PinkXP::selInk);
        searchEditor_->setBorder (juce::BorderSize<int> (1, 2, 1, 2));
        searchEditor_->setTextToShowWhenEmpty (y2k::tr ("Search presets or modules..."),
                                               text.withAlpha (skin.themed ? .62f : .45f));
        searchEditor_->onTextChange = [this]()
        {
            if (searchEditor_ != nullptr)
                setSearchQueryText (searchEditor_->getText());
        };
        addAndMakeVisible (*searchEditor_);
    }

    rebuildRowLayouts();
    listViewport_->owner = this;
}

PresetAccordionPopup::~PresetAccordionPopup()
{
    listViewport_->owner = nullptr;
    if (flyoutGraceTimer_ != nullptr)
        flyoutGraceTimer_->cancel();
    hideHoverBackdropOptionsFlyout();
    backdropFlyout_.reset();
    flyoutGraceTimer_.reset();
    hideHoverWireframePreview();
    previewWindow_.reset();
    if (globalListenerAdded_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClickListener_);
        globalListenerAdded_ = false;
    }
    if (desktopPopup_)
        removeFromDesktop();
    if (listViewport_ != nullptr)
    {
        listViewport_->getVerticalScrollBar().setLookAndFeel (nullptr);
        listViewport_->setLookAndFeel (nullptr);
    }
    setLookAndFeel (nullptr);
}

juce::Point<int> PresetAccordionPopup::computeIdealSize() const noexcept
{
    uint64_t contentHash = 14695981039346656037ull;
    auto mixHash = [&contentHash] (uint64_t v) noexcept
    {
        contentHash ^= v;
        contentHash *= 1099511628211ull;
    };
    mixHash ((uint64_t) state_.utilityItems.size());
    for (const auto& u : state_.utilityItems)
    {
        mixHash ((uint64_t) u.label.hashCode64());
        mixHash ((uint64_t) u.icon);
    }
    mixHash ((uint64_t) state_.backdropItems.size());
    mixHash ((uint64_t) state_.backdropGroupTitle.hashCode64());
    for (const auto& bi : state_.backdropItems)
        mixHash ((uint64_t) bi.label.hashCode64());
    mixHash ((uint64_t) state_.groups.size());
    for (const auto& g : state_.groups)
    {
        mixHash ((uint64_t) g.title.hashCode64());
        mixHash ((uint64_t) g.items.size());
        for (const auto& it : g.items)
            mixHash ((uint64_t) it.label.hashCode64());
    }

    const juce::uint32 curAppGen  = PinkXP::getAppearanceGeneration();
    const juce::uint32 curFontGen = PinkXP::getFontGeneration();
    const juce::uint32 curLangGen = y2k::i18n::getGeneration();
    const float        curUiScale = PinkXP::uiScale();
    const int utilH   = PinkXP::ui (state_.utilityItems.size() >= 4 ? 26 : kUtilRowH);
    const int utilGap = PinkXP::ui (2);

    int w = cachedIdealWidth_;
    int totalH = cachedIdealUtilBlockH_;
    if (w <= 0 || cachedIdealContentHash_ != contentHash
        || cachedIdealAppGen_ != curAppGen
        || cachedIdealFontGen_ != curFontGen || cachedIdealLangGen_ != curLangGen
        || cachedIdealUiScale_ != curUiScale)
    {
        const auto utilFont   = PinkXP::getNoteFont (11.8f, juce::Font::bold);
        const auto groupFont  = PinkXP::getNoteFont (12.5f, juce::Font::bold);
        const auto subFont    = PinkXP::getNoteFont (12.0f, juce::Font::plain);

        int maxTextW = PinkXP::ui (250);
        std::vector<int> utilTextW (state_.utilityItems.size(), 0);
        for (size_t idx = 0; idx < state_.utilityItems.size(); ++idx)
        {
            const int tw = presetLabelWidth (state_.utilityItems[idx].label, utilFont);
            utilTextW[idx] = tw;
            maxTextW = juce::jmax (maxTextW, tw + PinkXP::ui (52));
        }
        if (! state_.backdropItems.empty())
        {
            const int bw = presetLabelWidth (state_.backdropGroupTitle, utilFont) + PinkXP::ui (110);
            maxTextW = juce::jmax (maxTextW, bw);
            for (const auto& bi : state_.backdropItems)
            {
                const int iw = presetLabelWidth (bi.label, subFont) + PinkXP::ui (88);
                maxTextW = juce::jmax (maxTextW, iw);
            }
        }
        for (const auto& g : state_.groups)
        {
            const juce::String hdr = g.title + " (" + juce::String ((int) g.items.size()) + ")";
            const int gw = presetLabelWidth (hdr, groupFont) + PinkXP::ui (84);
            maxTextW = juce::jmax (maxTextW, gw);
            for (const auto& it : g.items)
            {
                const int iw = presetLabelWidth (it.label, subFont) + PinkXP::ui (68);
                maxTextW = juce::jmax (maxTextW, iw);
            }
        }

        w = juce::jlimit (PinkXP::ui (kMinPopupW), PinkXP::ui (kMaxPopupW), maxTextW + kBorderPx * 2 + kPadPx * 2);
        const int innerW = juce::jmax (40, w - (kBorderPx + kPadPx) * 2);
        const int colGap = PinkXP::ui (4);
        const int colW   = (innerW - colGap) / 2;

        totalH = kBorderPx * 2 + kPadPx * 2;
        for (int ui = 0; ui < (int) state_.utilityItems.size();)
        {
            const auto& u0 = state_.utilityItems[(size_t) ui];
            const bool canPair = state_.utilityItems.size() >= 4
                              && u0.icon != PresetAccordionIcon::addModule
                              && u0.icon != PresetAccordionIcon::restorePrevious
                              && u0.icon != PresetAccordionIcon::exportVideo
                              && (ui + 1) < (int) state_.utilityItems.size()
                              && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::restorePrevious
                              && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::exportVideo
                              && (utilTextW[(size_t) ui] + PinkXP::ui (34)) <= colW
                              && (utilTextW[(size_t) (ui + 1)] + PinkXP::ui (34)) <= colW;
            totalH += utilH + utilGap;
            ui += canPair ? 2 : 1;
        }
        if (! state_.utilityItems.empty())
            totalH -= utilGap;

        cachedIdealContentHash_ = contentHash;
        cachedIdealAppGen_      = curAppGen;
        cachedIdealFontGen_     = curFontGen;
        cachedIdealLangGen_     = curLangGen;
        cachedIdealUiScale_     = curUiScale;
        cachedIdealWidth_       = w;
        cachedIdealUtilBlockH_  = totalH;
    }

    if (! state_.backdropItems.empty())
    {
        if (! state_.utilityItems.empty())
            totalH += utilGap;
        totalH += utilH;
        if (state_.backdropExpanded)
            totalH += (int) state_.backdropItems.size() * (PinkXP::ui (25) + utilGap);
    }

    const bool hasSearch = ! state_.groups.empty();
    if ((! state_.utilityItems.empty() || ! state_.backdropItems.empty()) && hasSearch)
        totalH += PinkXP::ui (kSepBandH);
    if (hasSearch)
        totalH += PinkXP::ui (kSearchRowH) + PinkXP::ui (kSearchGapPx);

    const auto rows = state_.buildVisibleRows();
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem
            || r.kind == PresetAccordionVisibleRow::Kind::backdropHeader
            || r.kind == PresetAccordionVisibleRow::Kind::backdropItem)
            continue;
        totalH += PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
    }

    return { w, juce::jmin (totalH, PinkXP::ui (kMaxPopupH)) };
}

void PresetAccordionPopup::showAtScreenAnchor (juce::Rectangle<int> anchorScreenRect,
                                               juce::Component* referenceComponent)
{
    anchorScreenRc_ = anchorScreenRect;
    popupSlot_ = {};
    targetMonitor_ = popup_guard::resolveAnchor (referenceComponent, anchorScreenRc_);
    displayAreaRc_  = ! targetMonitor_.logicalWorkArea.isEmpty()
                          ? targetMonitor_.logicalWorkArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);

    desktopPopup_ = true;
    dismissed_    = false;

    y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, targetMonitor_);
    setAlwaysOnTop (true);
    updatePopupDesktopBounds();

   #if JUCE_WINDOWS
    const auto requestedBounds = getBounds();
   #endif
    const int flags = juce::ComponentPeer::windowIsTemporary
                    | getPinkXPLookAndFeel().getMenuWindowFlags();
    addToDesktop (flags);

   #if JUCE_WINDOWS
    // L0-01C: Force JUCE software renderer on Windows transient popup peers (avoid D2D teardown crashes)
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);

    // Creating an HWND on a lower-DPI display can synchronously replace its
    // bounds with WM_DPICHANGED's suggested (smaller) rectangle. Once the peer
    // has the right DPI, restore the anchored logical bounds before first paint.
    if (getBounds() != requestedBounds)
        setBounds (requestedBounds);
   #endif

    juce::Desktop::getInstance().addGlobalMouseListener (&outsideClickListener_);
    globalListenerAdded_ = true;
    setVisible (true);
    y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*this, &targetMonitor_, 4);
    toFront (true);
    grabKeyboardFocus();
    repaint();
}

void PresetAccordionPopup::updatePopupDesktopBounds()
{
    const auto sz = computeIdealSize();
    if (! desktopPopup_)
    {
        setSize (sz.x, sz.y);
        rebuildRowLayouts();
        return;
    }

    // Pick a side just once. The top left (and thus every sticky control)
    // stays fixed through expansion, collapse, search and preset changes.
    if (popupSlot_.bounds.isEmpty())
    {
        // Backdrop controls live above the viewport. Reserve space for them
        // and a usable list even if this is a one-group Stick menu.
        const int extra = state_.backdropExpanded ? 0
            : (int) state_.backdropItems.size() * (PinkXP::ui (25) + PinkXP::ui (2));
        const int listSpace = (int) state_.groups.size() * PinkXP::ui (kGroupRowH);
        const int reserve = juce::jmax (0, extra + (state_.groups.empty() ? 0 : PinkXP::ui (kGroupRowH + kPresetRowH)) - listSpace);
        popupSlot_ = preset_popup::chooseSlot (anchorScreenRc_, displayAreaRc_, sz.x, sz.y + reserve);
    }
    // An upward menu used to stay forever at its collapsed height. Grow only
    // into free space on the anchor's monitor, then keep the tools stationary
    // as the user searches or switches groups. No empty page on first open.
    if (popupSlot_.opensUp && sz.y > popupSlot_.bounds.getHeight())
    {
        const int limit = displayAreaRc_.getY() + 4;
        const int top = juce::jmax (limit, popupSlot_.bounds.getBottom() - sz.y);
        if (top < popupSlot_.bounds.getY())
            popupSlot_.bounds = popupSlot_.bounds.withTop (top);
    }
    const auto clamped = popupSlot_.forHeight (sz.y);

    // Guard: resizing/moving the temporary desktop peer on group toggle must never be mistaken
    // for a focus loss / outside interaction that dismisses the popup.
    const bool wasUpdating = updatingBounds_;
    updatingBounds_ = true;
    y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, targetMonitor_);
    setBounds (clamped);
    if (isOnDesktop())
        y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*this, &targetMonitor_, 4);
    rebuildRowLayouts();
    updatingBounds_ = wasUpdating;
}

void PresetAccordionPopup::dismiss()
{
    if (dismissed_)
        return;
    dismissed_ = true;

    if (flyoutGraceTimer_ != nullptr)
        flyoutGraceTimer_->cancel();
    hideHoverBackdropOptionsFlyout();
    hideHoverWireframePreview();

    if (globalListenerAdded_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClickListener_);
        globalListenerAdded_ = false;
    }

    if (desktopPopup_)
    {
        setVisible (false);
        removeFromDesktop();
        desktopPopup_ = false;
    }

    auto cb = std::move (onDismissed_);
    onDismissed_ = nullptr;
    if (cb)
        cb();
}

void PresetAccordionPopup::setSearchQueryText (const juce::String& query)
{
    const auto prev = state_.searchQuery;
    state_.setSearchQuery (query);
    if (searchEditor_ != nullptr && searchEditor_->getText() != query)
        searchEditor_->setText (query, juce::dontSendNotification);

    if (prev == state_.searchQuery)
        return;

    if (listViewport_ != nullptr)
        listViewport_->setViewPosition (0, 0);
    searchClearHovered_   = false;
    hoveredRow_           = state_.focusedRowIndex;
    hoveredHeaderUtilIdx_ = -1;
    if (desktopPopup_)
        updatePopupDesktopBounds();
    else
        rebuildRowLayouts();
    if (scrollTools_ && state_.searchQuery.isEmpty())
        revealGroup (juce::jmax (0, state_.expandedGroupIndex));
    updateHoverWireframePreview();
    updateHoverBackdropOptionsFlyout();
    repaint();
    if (listContent_ != nullptr)
        listContent_->repaint();
}

void PresetAccordionPopup::toggleBackdropSection()
{
    state_.toggleBackdrop();
    if (! state_.backdropExpanded)
        hideHoverBackdropOptionsFlyout();
    if (desktopPopup_)
        updatePopupDesktopBounds();
    else
        rebuildRowLayouts();
    revealBackdrop();
    updateHoverWireframePreview();
    updateHoverBackdropOptionsFlyout();
    repaint();
    if (listContent_ != nullptr)
        listContent_->repaint();
}

void PresetAccordionPopup::revealBackdrop()
{
    if (! scrollTools_)
        return;

    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& layout = rowLayouts_[(size_t) i];
        if (layout.row.kind != PresetAccordionVisibleRow::Kind::backdropHeader)
            continue;
        if (layout.row.expanded)
            listViewport_->setViewPosition (0, layout.bounds.getY());
        else
            ensureRowVisible (i);
        return;
    }
}

void PresetAccordionPopup::toggleGroupAt (int groupIndex)
{
    state_.toggleGroup (groupIndex);
    if (desktopPopup_)
        updatePopupDesktopBounds();
    else
        rebuildRowLayouts();
    revealGroup (groupIndex);
    updateHoverWireframePreview();
    updateHoverBackdropOptionsFlyout();
    repaint();
    if (listContent_ != nullptr)
        listContent_->repaint();
}

void PresetAccordionPopup::revealGroup (int groupIndex)
{
    using Kind = PresetAccordionVisibleRow::Kind;
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& row = rowLayouts_[(size_t) i].row;
        if (row.kind != Kind::groupHeader || row.groupIndex != groupIndex)
            continue;
        // Put the expanded header at the top and expose as many choices as
        // possible. Viewport clamps the offset for short groups at the end.
        if (row.expanded && listViewport_ != nullptr)
            listViewport_->setViewPosition (0, rowLayouts_[(size_t) i].bounds.getY());
        else
            ensureRowVisible (i);
        return;
    }
}

int PresetAccordionPopup::currentScrollY() const noexcept
{
    return listViewport_ != nullptr ? listViewport_->getViewPositionY() : 0;
}

juce::Rectangle<int> PresetAccordionPopup::popupLocalRowBounds (int rowIdx) const noexcept
{
    if (rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return {};
    const auto& rl = rowLayouts_[(size_t) rowIdx];
    if (rl.inStickyHeader || listViewport_ == nullptr)
        return rl.bounds;
    return rl.bounds.translated (listViewport_->getX(), listViewport_->getY() - currentScrollY());
}

void PresetAccordionPopup::ensureRowVisible (int rowIdx)
{
    if (listViewport_ == nullptr || rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return;
    const auto& rl = rowLayouts_[(size_t) rowIdx];
    if (rl.inStickyHeader)
        return;

    const auto r    = rl.bounds;
    const int curY  = listViewport_->getViewPositionY();
    const int visH  = juce::jmax (1, listViewport_->getHeight());
    if (r.getY() < curY)
        listViewport_->setViewPosition (0, juce::jmax (0, r.getY()));
    else if (r.getBottom() > curY + visH)
        listViewport_->setViewPosition (0, juce::jmax (0, r.getBottom() - visH));
}

int PresetAccordionPopup::layoutTools (int innerX, int y, int innerW)
{
    utilCells_.clear();
    backdropHeaderBounds_ = {};
    backdropItemBounds_.clear();
    separatorY_           = -1;

    const bool hasSearch = ! state_.groups.empty();
    const auto utilFont  = PinkXP::getNoteFont (11.8f, juce::Font::bold);
    const int colGap     = PinkXP::ui (4);
    const int colW       = (innerW - colGap) / 2;
    const int utilH      = PinkXP::ui (state_.utilityItems.size() >= 4 ? 26 : kUtilRowH);
    const int utilGap    = PinkXP::ui (2);

    auto utilNeedW = [&] (const PresetAccordionItem& u) -> int
    {
        return presetLabelWidth (u.label, utilFont) + PinkXP::ui (34);
    };

    for (int ui = 0; ui < (int) state_.utilityItems.size();)
    {
        const auto& u0 = state_.utilityItems[(size_t) ui];
        const bool canPair = state_.utilityItems.size() >= 4
                          && u0.icon != PresetAccordionIcon::addModule
                          && u0.icon != PresetAccordionIcon::restorePrevious
                          && u0.icon != PresetAccordionIcon::exportVideo
                          && (ui + 1) < (int) state_.utilityItems.size()
                          && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::restorePrevious
                          && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::exportVideo
                          && utilNeedW (u0) <= colW
                          && utilNeedW (state_.utilityItems[(size_t) (ui + 1)]) <= colW;
        if (canPair)
        {
            const auto& u1 = state_.utilityItems[(size_t) (ui + 1)];
            utilCells_.push_back ({ u0, ui,     { innerX, y, colW, utilH }, true });
            utilCells_.push_back ({ u1, ui + 1, { innerX + colW + colGap, y, innerW - colW - colGap, utilH }, true });
            y += utilH + utilGap;
            ui += 2;
        }
        else
        {
            utilCells_.push_back ({ u0, ui, { innerX, y, innerW, utilH }, false });
            y += utilH + utilGap;
            ui += 1;
        }
    }
    if (! state_.utilityItems.empty())
        y -= utilGap;

    if (! state_.backdropItems.empty())
    {
        if (! state_.utilityItems.empty())
            y += utilGap;
        backdropHeaderBounds_ = { innerX, y, innerW, utilH };
        y += utilH;
        if (state_.backdropExpanded)
        {
            const int bItemH = PinkXP::ui (25);
            const int indent = PinkXP::ui (12);
            for (size_t bi = 0; bi < state_.backdropItems.size(); ++bi)
            {
                y += utilGap;
                backdropItemBounds_.push_back ({ innerX + indent, y, juce::jmax (24, innerW - indent), bItemH });
                y += bItemH;
            }
        }
    }

    if ((! state_.utilityItems.empty() || ! state_.backdropItems.empty()) && hasSearch)
    {
        separatorY_ = y + PinkXP::ui (kSepBandH) / 2;
        y += PinkXP::ui (kSepBandH);
    }

    return y;
}

void PresetAccordionPopup::rebuildRowLayouts()
{
    const juce::ScopedValueSetter<bool> guard (updatingBounds_, true);
    using Kind = PresetAccordionVisibleRow::Kind;
    rowLayouts_.clear();
    searchBarBounds_ = {};
    searchClearBtnBounds_ = {};
    const auto rows = state_.buildVisibleRows();
    const int innerX = kBorderPx + kPadPx;
    const int innerW = juce::jmax (40, getWidth() - innerX * 2);
    const bool hasSearch = ! state_.groups.empty();
    const int searchH = hasSearch ? PinkXP::ui (kSearchRowH) + PinkXP::ui (kSearchGapPx) : 0;
    const int toolsBottom = layoutTools (innerX, innerX, innerW);
    int listHeight = 0;
    for (const auto& r : rows)
        if (r.kind == Kind::groupHeader || r.kind == Kind::presetItem)
            listHeight += PinkXP::ui (r.kind == Kind::groupHeader ? kGroupRowH : kPresetRowH);

    // Roomy displays keep the tools pinned. If that leaves too little room
    // for a category and its choices, put the tools in the same viewport.
    // Keep the search editor in the popup so it never loses focus on a resize.
    const bool wasScrollingTools = scrollTools_ && listViewport_->getHeight() > 0;
    const int prevScrollY = currentScrollY();
    const int remaining = getHeight() - innerX - toolsBottom - searchH;
    const bool overflow = listHeight > remaining;
    const int usefulRows = PinkXP::ui (kGroupRowH) + 3 * PinkXP::ui (kPresetRowH);
    scrollTools_ = (toolsBottom > innerX && overflow && remaining < usefulRows)
                   || (wasScrollingTools && state_.searchQuery.isNotEmpty());
    const int searchY = scrollTools_ ? innerX : toolsBottom;
    if (hasSearch)
        searchBarBounds_ = { innerX, searchY, innerW, PinkXP::ui (kSearchRowH) };
    stickyHeaderBottomY_ = searchY + searchH;

    if (searchEditor_ != nullptr)
    {
        if (! searchBarBounds_.isEmpty())
        {
            const int iconW  = PinkXP::ui (22);
            const int clearW = state_.searchQuery.isNotEmpty() ? PinkXP::ui (20) : 0;
            if (clearW > 0)
                searchClearBtnBounds_ = searchBarBounds_.withLeft (searchBarBounds_.getRight() - clearW - 2).reduced (1, 3);
            else
                searchClearBtnBounds_ = {};

            const auto edRc = searchBarBounds_.reduced (2, 2).withTrimmedLeft (iconW).withTrimmedRight (clearW);
            searchEditor_->setBounds (edRc);
            searchEditor_->setVisible (true);
        }
        else
        {
            searchEditor_->setVisible (false);
        }
    }

    const int vpTop = stickyHeaderBottomY_;
    const int vpH   = juce::jmax (0, getHeight() - kBorderPx - kPadPx - vpTop);
    const bool filtered = scrollTools_ && state_.searchQuery.isNotEmpty();
    const bool needsScrollBar = filtered ? listHeight > vpH : overflow;
    const int sbW = (needsScrollBar && listViewport_ != nullptr)
                        ? (listViewport_->getScrollBarThickness() + 2)
                        : 0;
    const int rowW = juce::jmax (32, innerW - sbW);

    int listY = 0;
    if (scrollTools_)
    {
        if (filtered)
        {
            // Search rows contain only results, with no tool or backdrop rows.
            utilCells_.clear();
            backdropHeaderBounds_ = {};
            backdropItemBounds_.clear();
            separatorY_ = -1;
        }
        else
            listY = layoutTools (0, 0, rowW);
    }
    const int firstGroupY = listY;
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem)
        {
            juce::Rectangle<int> cellRc;
            if (r.itemIndex >= 0 && r.itemIndex < (int) utilCells_.size())
                cellRc = utilCells_[(size_t) r.itemIndex].bounds;
            rowLayouts_.push_back ({ r, cellRc, ! scrollTools_ });
        }
        else if (r.kind == PresetAccordionVisibleRow::Kind::backdropHeader)
        {
            rowLayouts_.push_back ({ r, backdropHeaderBounds_, ! scrollTools_ });
        }
        else if (r.kind == PresetAccordionVisibleRow::Kind::backdropItem)
        {
            juce::Rectangle<int> itemRc;
            if (r.itemIndex >= 0 && r.itemIndex < (int) backdropItemBounds_.size())
                itemRc = backdropItemBounds_[(size_t) r.itemIndex];
            rowLayouts_.push_back ({ r, itemRc, ! scrollTools_ });
        }
        else
        {
            const int h = PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
            rowLayouts_.push_back ({ r, { 0, listY, rowW, h }, false });
            listY += h;
        }
    }

    if (listViewport_ != nullptr && listContent_ != nullptr)
    {
        listViewport_->setBounds (innerX, vpTop, innerW, vpH);
        listViewport_->setVisible (vpH > 0 && (hasSearch || scrollTools_));
        listContent_->setSize (rowW, juce::jmax (1, listY));
        const int maxScroll = juce::jmax (0, listY - vpH);
        int scroll = wasScrollingTools == scrollTools_ ? prevScrollY : 0;
        if (scrollTools_ && ! wasScrollingTools && hasSearch && ! filtered)
        {
            // Leave the first categories in sight even when the utility strip
            // alone is taller than the viewport. Scrolling up exposes all tools.
            scroll = firstGroupY + juce::jmin (vpH, 2 * PinkXP::ui (kGroupRowH)) - vpH;
        }
        listViewport_->setViewPosition (0, juce::jlimit (0, maxScroll, scroll));
        listContent_->repaint();
    }
}

const PresetAccordionItem* PresetAccordionPopup::resolvePresetItemForRow (int rowIdx) const noexcept
{
    if (rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return nullptr;
    const auto& r = rowLayouts_[(size_t) rowIdx].row;
    if (r.kind != PresetAccordionVisibleRow::Kind::presetItem || ! r.enabled)
        return nullptr;
    if (r.groupIndex < 0 || r.groupIndex >= (int) state_.groups.size())
        return nullptr;
    const auto& grp = state_.groups[(size_t) r.groupIndex];
    if (r.itemIndex < 0 || r.itemIndex >= (int) grp.items.size())
        return nullptr;
    return &grp.items[(size_t) r.itemIndex];
}

void PresetAccordionPopup::hideHoverWireframePreview()
{
    if (previewWindow_ != nullptr)
        previewWindow_->hideCard();
}

bool PresetAccordionPopup::rowInView (int rowIndex) const noexcept
{
    if (! juce::isPositiveAndBelow (rowIndex, (int) rowLayouts_.size()))
        return false;
    const auto& row = rowLayouts_[(size_t) rowIndex];
    return row.inStickyHeader || listViewport_->getViewArea().intersects (row.bounds);
}

void PresetAccordionPopup::listScrolled()
{
    if (dismissed_ || updatingBounds_)
        return;

    const int target = hoveredRow_ >= 0 ? hoveredRow_ : state_.focusedRowIndex;
    if (! rowInView (target))
    {
        hoveredRow_ = hoveredHeaderUtilIdx_ = -1;
        hideHoverBackdropOptionsFlyout();
        hideHoverWireframePreview();
        return;
    }
    if (! desktopPopup_ || rowLayouts_[(size_t) target].inStickyHeader)
        return;
    if (backdropFlyout_ != nullptr && backdropFlyout_->isVisible())
        updateHoverBackdropOptionsFlyout();
    if (previewWindow_ != nullptr && previewWindow_->isVisible())
        updateHoverWireframePreview();
}

bool PresetAccordionPopup::isRowBackdropOptions (int rowIdx) const noexcept
{
    if (rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return false;
    const auto& r = rowLayouts_[(size_t) rowIdx].row;
    return r.enabled && r.icon == PresetAccordionIcon::backdropOptions;
}

void PresetAccordionPopup::hideHoverBackdropOptionsFlyout()
{
    if (flyoutGraceTimer_ != nullptr)
        flyoutGraceTimer_->cancel();
    if (backdropFlyout_ != nullptr)
        backdropFlyout_->hideFlyout();
}

void PresetAccordionPopup::updateHoverBackdropOptionsFlyout (bool forceImmediateShow)
{
    if (dismissed_ || (! desktopPopup_ && ! forceImmediateShow))
    {
        hideHoverBackdropOptionsFlyout();
        return;
    }

    int targetOptionsRow = -1;
    if (isRowBackdropOptions (hoveredRow_))
        targetOptionsRow = hoveredRow_;
    else if (forceImmediateShow && isRowBackdropOptions (state_.focusedRowIndex))
        targetOptionsRow = state_.focusedRowIndex;
    else if (forceImmediateShow)
    {
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        {
            if (isRowBackdropOptions (i))
            {
                targetOptionsRow = i;
                break;
            }
        }
    }

    if (targetOptionsRow >= 0)
    {
        if (! rowInView (targetOptionsRow))
        {
            hideHoverBackdropOptionsFlyout();
            return;
        }
        if (flyoutGraceTimer_ != nullptr)
            flyoutGraceTimer_->cancel();
        hideHoverWireframePreview();

        if (backdropFlyout_ == nullptr)
        {
            backdropFlyout_ = std::make_unique<BackdropOptionsFlyoutWindow> ([this]()
            {
                repaint();
                if (listContent_ != nullptr)
                    listContent_->repaint();
            });
        }

        const auto localRowRc  = popupLocalRowBounds (targetOptionsRow);
        const auto popupScreen = desktopPopup_ ? getScreenBounds() : getBounds();
        const auto rowScreen   = desktopPopup_ ? localAreaToGlobal (localRowRc)
                                               : localRowRc.translated (popupScreen.getX(), popupScreen.getY());
        auto mon = targetMonitor_;
        if (mon.logicalWorkArea.isEmpty())
            mon.logicalWorkArea = ! displayAreaRc_.isEmpty() ? displayAreaRc_ : juce::Rectangle<int> (0, 0, 1920, 1080);

        backdropFlyout_->showBesideRow (popupScreen, rowScreen, mon, desktopPopup_ && isOnDesktop());
        repaint();
        return;
    }

    if (backdropFlyout_ != nullptr && backdropFlyout_->isVisible())
    {
        // 若用户刚悬停到另一个带布局预览卡的预设项，立即收起选项飞出板以避免双侧卡重叠；
        //   否则启动 150ms 斜向滑入宽限计时器，让鼠标从行左侧斜向划入右侧控制板的过程丝滑不断开。
        if (previewWindow_ != nullptr && previewWindow_->isVisible())
        {
            hideHoverBackdropOptionsFlyout();
            repaint();
            return;
        }
        if (flyoutGraceTimer_ == nullptr)
            flyoutGraceTimer_ = std::make_unique<FlyoutHoverGraceTimer> (*this);
        flyoutGraceTimer_->armGraceCountdown();
    }
}

void PresetAccordionPopup::handleBackdropFlyoutGraceTick()
{
    if (dismissed_ || backdropFlyout_ == nullptr || ! backdropFlyout_->isVisible())
    {
        if (flyoutGraceTimer_ != nullptr)
            flyoutGraceTimer_->cancel();
        return;
    }

    if (isRowBackdropOptions (hoveredRow_) || backdropFlyout_->isPointerOrDragActive())
    {
        if (flyoutGraceTimer_ != nullptr)
            flyoutGraceTimer_->armGraceCountdown();
        return;
    }

    if (flyoutGraceTimer_ != nullptr && flyoutGraceTimer_->elapsedSinceLeaveMs() >= 150)
    {
        hideHoverBackdropOptionsFlyout();
        repaint();
    }
}

bool PresetAccordionPopup::isEventInsideBackdropFlyout (const juce::MouseEvent& e) const noexcept
{
    if (backdropFlyout_ == nullptr || ! backdropFlyout_->isVisible())
        return false;
    if (e.eventComponent == backdropFlyout_.get()
        || (e.eventComponent != nullptr && backdropFlyout_->isParentOf (e.eventComponent)))
    {
        return true;
    }
    if (backdropFlyout_->isOnDesktop() && backdropFlyout_->getScreenBounds().contains (e.getScreenPosition()))
        return true;
    return false;
}

void PresetAccordionPopup::updateHoverWireframePreview()
{
    if (! desktopPopup_ || dismissed_ || ! isOnDesktop() || ! isVisible())
    {
        hideHoverWireframePreview();
        return;
    }

    const int targetIdx = (hoveredRow_ >= 0) ? hoveredRow_ : state_.focusedRowIndex;
    const auto* item = resolvePresetItemForRow (targetIdx);
    if (item == nullptr || item->wireframeTiles.empty() || ! rowInView (targetIdx))
    {
        hideHoverWireframePreview();
        return;
    }

    hideHoverBackdropOptionsFlyout();

    if (previewWindow_ == nullptr)
        previewWindow_ = std::make_unique<WireframePreviewWindow>();

    const auto localRowRc = popupLocalRowBounds (targetIdx);
    const auto rowScreenRc = localAreaToGlobal (localRowRc);
    auto mon = targetMonitor_;
    if (mon.logicalWorkArea.isEmpty())
        mon.logicalWorkArea = displayAreaRc_;
    previewWindow_->showForItem (*item, getScreenBounds(), rowScreenRc, mon);
}

int PresetAccordionPopup::headerUtilIndexAt (juce::Point<int> pt) const noexcept
{
    if (! getLocalBounds().reduced (kBorderPx).contains (pt))
        return -1;
    if (scrollTools_)
    {
        if (! listViewport_->getBounds().contains (pt))
            return -1;
        pt = listContent_->getLocalPoint (this, pt);
    }
    else if (pt.y >= stickyHeaderBottomY_)
        return -1;
    for (int i = 0; i < (int) utilCells_.size(); ++i)
        if (utilCells_[(size_t) i].bounds.contains (pt))
            return i;
    return -1;
}

int PresetAccordionPopup::rowIndexAt (juce::Point<int> pt) const noexcept
{
    if (! getLocalBounds().reduced (kBorderPx).contains (pt))
        return -1;

    if (pt.y < stickyHeaderBottomY_)
    {
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
            if (rowLayouts_[(size_t) i].inStickyHeader && rowLayouts_[(size_t) i].bounds.contains (pt))
                return i;
        return -1;
    }

    if (listViewport_ != nullptr && ! listViewport_->getBounds().contains (pt))
        return -1;

    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        if (rowLayouts_[(size_t) i].inStickyHeader)
            continue;
        if (popupLocalRowBounds (i).contains (pt))
            return i;
    }
    return -1;
}

juce::Rectangle<int> PresetAccordionPopup::getUtilityBoundsForTest (PresetAccordionIcon icon) const noexcept
{
    for (const auto& cell : utilCells_)
        if (cell.item.icon == icon)
            return scrollTools_ ? getLocalArea (listContent_.get(), cell.bounds) : cell.bounds;
    return {};
}

juce::Rectangle<int> PresetAccordionPopup::getGroupHeaderBoundsForTest (int groupIndex) const noexcept
{
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::groupHeader && rl.row.groupIndex == groupIndex)
            return popupLocalRowBounds (i);
    }
    return {};
}

juce::Rectangle<int> PresetAccordionPopup::getPresetItemBoundsForTest (int groupIndex, int itemIndex) const noexcept
{
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::presetItem
            && rl.row.groupIndex == groupIndex && rl.row.itemIndex == itemIndex)
            return popupLocalRowBounds (i);
    }
    return {};
}

bool PresetAccordionPopup::hasSearchEditorFocusForTest() const noexcept
{
    return searchEditor_ != nullptr && searchEditor_->hasKeyboardFocus (true);
}

juce::String PresetAccordionPopup::getSearchEditorTextForTest() const
{
    return searchEditor_ != nullptr ? searchEditor_->getText() : juce::String {};
}

juce::Rectangle<int> PresetAccordionPopup::getBackdropHeaderBoundsForTest() const noexcept
{
    return scrollTools_ && ! backdropHeaderBounds_.isEmpty()
        ? getLocalArea (listContent_.get(), backdropHeaderBounds_) : backdropHeaderBounds_;
}

juce::Rectangle<int> PresetAccordionPopup::getBackdropOptionsRowBoundsForTest() const noexcept
{
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        if (rowLayouts_[(size_t) i].row.icon == PresetAccordionIcon::backdropOptions)
            return popupLocalRowBounds (i);
    return {};
}

bool PresetAccordionPopup::isBackdropOptionsFlyoutVisibleForTest() const noexcept
{
    return backdropFlyout_ != nullptr && backdropFlyout_->isVisible();
}

juce::Component* PresetAccordionPopup::getBackdropOptionsFlyoutComponentForTest() const noexcept
{
    return backdropFlyout_.get();
}

void PresetAccordionPopup::simulateHoverAtPopupPointForTest (juce::Point<int> popupPt)
{
    const int utilIdx = headerUtilIndexAt (popupPt);
    const int idx     = rowIndexAt (popupPt);
    hoveredRow_           = idx;
    hoveredHeaderUtilIdx_ = utilIdx;
    if (idx >= 0 && idx < (int) rowLayouts_.size() && rowLayouts_[(size_t) idx].row.enabled)
        state_.focusedRowIndex = idx;
    updateHoverWireframePreview();
    updateHoverBackdropOptionsFlyout (/*forceImmediateShow=*/isRowBackdropOptions (idx));
    repaint();
    if (listContent_ != nullptr)
        listContent_->repaint();
}

bool PresetAccordionPopup::isPointerInteractingInside() const noexcept
{
    if (! desktopPopup_ || ! isOnDesktop())
        return false;
    const auto mousePos = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    if (getScreenBounds().contains (mousePos))
        return true;
    if (backdropFlyout_ != nullptr && backdropFlyout_->isPointerOrDragActive())
        return true;
    return false;
}

void PresetAccordionPopup::resized()
{
    rebuildRowLayouts();
}

void PresetAccordionPopup::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    const PresetSurface skin;
    const auto inner = bounds.reduced (kBorderPx);
    if (skin.themed)
        skin.frame (g, bounds);
    else
    {
        g.setColour (PinkXP::face);
        g.fillRect (bounds);
        g.setColour (PinkXP::dark);
        g.drawRect (bounds, kBorderPx);
        g.setColour (PinkXP::hl);
        g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), 1);
        g.fillRect (inner.getX(), inner.getY(), 1, inner.getHeight());
        g.setColour (PinkXP::shdw);
        g.fillRect (inner.getX(), inner.getBottom() - 1, inner.getWidth(), 1);
        g.fillRect (inner.getRight() - 1, inner.getY(), 1, inner.getHeight());
    }

    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (inner.reduced (1));

    if (! scrollTools_)
        paintTools (g);

    if (! searchBarBounds_.isEmpty() && g.clipRegionIntersects (searchBarBounds_.expanded (2)))
    {
        skin.well (g, searchBarBounds_, searchEditor_ != nullptr && searchEditor_->hasKeyboardFocus (true));
        const auto lensSlot = searchBarBounds_.withWidth (PinkXP::ui (22));
        drawSearchLensIcon (g, lensSlot, (skin.themed ? skin.fieldInk : PinkXP::ink).withAlpha (0.72f));

        if (skin.themed && ! searchClearBtnBounds_.isEmpty())
            PinkXP::drawTitleBarCloseButton (g, searchClearBtnBounds_, searchClearHovered_,
                                              searchClearHovered_ && isMouseButtonDown());
        else if (! searchClearBtnBounds_.isEmpty())
        {
            g.setColour (PinkXP::btnFace);
            g.fillRect (searchClearBtnBounds_);
            g.setColour (PinkXP::dark);
            g.drawRect (searchClearBtnBounds_, 1);
            g.setColour (PinkXP::ink);
            g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
            g.drawText ("x", searchClearBtnBounds_, juce::Justification::centred, false);
        }
    }
}

void PresetAccordionPopup::paintTools (juce::Graphics& g)
{
    const PresetSurface skin;
    const auto utilFont = PinkXP::getNoteFont (11.8f, juce::Font::bold);

    for (int ui = 0; ui < (int) utilCells_.size(); ++ui)
    {
        const auto& cell = utilCells_[(size_t) ui];
        const auto& u    = cell.item;
        const auto  rc   = cell.bounds;
        if (! g.clipRegionIntersects (rc.expanded (2)))
            continue;

        int matchingRowIdx = -1;
        for (int ri = 0; ri < (int) rowLayouts_.size(); ++ri)
        {
            if (rowLayouts_[(size_t) ri].row.kind == PresetAccordionVisibleRow::Kind::utilityItem
                && rowLayouts_[(size_t) ri].row.itemIndex == cell.utilIndex)
            {
                matchingRowIdx = ri;
                break;
            }
        }

        const bool isHot = u.enabled && (ui == hoveredHeaderUtilIdx_
                                         || (matchingRowIdx >= 0 && (matchingRowIdx == hoveredRow_
                                                                     || matchingRowIdx == state_.focusedRowIndex)));
        const bool primary = u.icon == PresetAccordionIcon::restorePrevious;
        auto textCol = isHot ? PinkXP::selInk : PinkXP::readableInkOn (cell.paired || primary ? PinkXP::btnFace : PinkXP::face);
        if (skin.themed)
            textCol = skin.key (g, rc, isHot, primary);
        else if (isHot)
        {
            g.setColour (PinkXP::sel);
            g.fillRect (rc);
            g.setColour (PinkXP::dark);
            g.drawRect (rc, 1);
        }
        else if (cell.paired || primary)
        {
            const auto cellBg = primary
                                    ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f)
                                    : PinkXP::btnFace;
            g.setColour (cellBg);
            g.fillRect (rc);
            g.setColour (PinkXP::dark.withAlpha (0.65f));
            g.drawRect (rc, 1);
        }

        if (! u.enabled)
            textCol = (skin.themed ? textCol : PinkXP::ink).withAlpha (.42f);
        auto textRc = rc.reduced (PinkXP::ui (6), 0);
        if (u.icon != PresetAccordionIcon::none)
        {
            const auto iconSlot = textRc.removeFromLeft (PinkXP::ui (17));
            textRc.removeFromLeft (PinkXP::ui (5));
            drawY2KPixelIcon (g, iconSlot, u.icon, textCol,
                              u.enabled ? skin.accent : textCol.withAlpha (0.35f), isHot);
        }
        g.setColour (textCol);
        drawPresetLabel (g, u.label, textRc, juce::Justification::centredLeft, utilFont);
    }

    // Backdrop Mode Selector (collapsible strip with custom 14x14 Y2K pixel icons)
    if (! backdropHeaderBounds_.isEmpty())
    {
        int bhRowIdx = -1;
        for (int ri = 0; ri < (int) rowLayouts_.size(); ++ri)
        {
            if (rowLayouts_[(size_t) ri].row.kind == PresetAccordionVisibleRow::Kind::backdropHeader)
            {
                bhRowIdx = ri;
                break;
            }
        }
        const bool bhHot = (bhRowIdx >= 0 && (bhRowIdx == hoveredRow_ || bhRowIdx == state_.focusedRowIndex));
        const bool nonDefaultActive = (bhRowIdx >= 0 && rowLayouts_[(size_t) bhRowIdx].row.hasActiveChild);
        const auto bhBg = bhHot
                              ? PinkXP::sel
                              : ((state_.backdropExpanded || nonDefaultActive)
                                     ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.18f)
                                     : PinkXP::btnFace);
        auto bhFg = bhHot ? PinkXP::selInk : PinkXP::readableInkOn (bhBg);
        if (skin.themed)
            bhFg = skin.header (g, backdropHeaderBounds_, bhHot, state_.backdropExpanded);
        else
        {
            g.setColour (bhBg);
            g.fillRect (backdropHeaderBounds_);
            g.setColour (nonDefaultActive && ! bhHot ? PinkXP::sel : PinkXP::dark.withAlpha (0.80f));
            g.drawRect (backdropHeaderBounds_, 1);
        }
        auto work = backdropHeaderBounds_.reduced (PinkXP::ui (6), 0);

        // Hard pixel disclosure triangle on right + active backdrop badge
        const int triSize = juce::jmax (5, PinkXP::ui (6));
        const auto triSlot = work.removeFromRight (PinkXP::ui (10));
        {
            const int tx  = triSlot.getCentreX() - triSize / 2;
            const int tcy = triSlot.getCentreY();
            juce::Path tri;
            if (state_.backdropExpanded)
            {
                tri.addTriangle ((float) tx, (float) (tcy - triSize / 2),
                                 (float) (tx + triSize), (float) (tcy - triSize / 2),
                                 (float) (tx + triSize / 2), (float) (tcy + triSize / 2));
            }
            else
            {
                tri.addTriangle ((float) (tx + 1), (float) (tcy - triSize / 2),
                                 (float) (tx + 1), (float) (tcy + triSize / 2),
                                 (float) (tx + triSize), (float) tcy);
            }
            g.setColour (bhFg);
            if (skin.device)
                y2k::ui::devicePanel::glyph (g, triSlot, state_.backdropExpanded
                    ? PinkXP::Millennium::Glyph::down : PinkXP::Millennium::Glyph::next, bhFg, bhFg);
            else
                g.fillPath (tri);
        }

        if (bhRowIdx >= 0 && rowLayouts_[(size_t) bhRowIdx].row.badgeTag.isNotEmpty())
        {
            const auto badgeText = rowLayouts_[(size_t) bhRowIdx].row.badgeTag;
            const auto badgeFont = presetLabelFont (badgeText, PinkXP::getNoteFont (9.6f, juce::Font::bold));
            const int maxBadgeW  = juce::jmax (PinkXP::ui (60), work.getWidth() / 2);
            const int rawBadgeW  = juce::GlyphArrangement::getStringWidthInt (badgeFont, badgeText) + PinkXP::ui (10);
            const int badgeW     = juce::jmin (maxBadgeW, rawBadgeW);
            work.removeFromRight (PinkXP::ui (4));
            const auto badgeRc   = work.removeFromRight (badgeW).reduced (0, PinkXP::ui (4));
            skin.badge (g, badgeRc, bhHot, nonDefaultActive, PinkXP::content, PinkXP::ink);
            PinkXP::SymbolGlyphs::drawText (g, badgeText, badgeRc.reduced (PinkXP::ui (3), 0),
                                            juce::Justification::centred, badgeFont);
            work.removeFromRight (PinkXP::ui (4));
        }

        const auto iconSlot = work.removeFromLeft (PinkXP::ui (17));
        work.removeFromLeft (PinkXP::ui (5));
        drawY2KPixelIcon (g, iconSlot, PresetAccordionIcon::backdropMode, bhFg, skin.accent,
                          bhHot || ((skin.desktop || skin.device) && state_.backdropExpanded));
        g.setColour (bhFg);
        drawPresetLabel (g, state_.backdropGroupTitle, work, juce::Justification::centredLeft, utilFont);

        if (state_.backdropExpanded && ! backdropItemBounds_.empty())
        {
            const int railX  = backdropHeaderBounds_.getX() + PinkXP::ui (5);
            const int railY0 = backdropHeaderBounds_.getBottom() + 1;
            const int railY1 = backdropItemBounds_.back().getBottom();
            g.setColour (skin.accent);
            g.fillRect (railX, railY0, 2, juce::jmax (1, railY1 - railY0));

            const auto itemFont = PinkXP::getNoteFont (12.0f, juce::Font::plain);
            const auto itemBold = PinkXP::getNoteFont (12.0f, juce::Font::bold);
            for (int ri = 0; ri < (int) rowLayouts_.size(); ++ri)
            {
                const auto& rl = rowLayouts_[(size_t) ri];
                if (rl.row.kind != PresetAccordionVisibleRow::Kind::backdropItem)
                    continue;
                const auto rc    = rl.bounds;
                if (! g.clipRegionIntersects (rc.expanded (2)))
                    continue;
                const bool flyoutActive = (rl.row.icon == PresetAccordionIcon::backdropOptions
                                           && isBackdropOptionsFlyoutVisibleForTest());
                const bool isHot = rl.row.enabled && (ri == hoveredRow_ || ri == state_.focusedRowIndex);
                const auto bg    = isHot
                                       ? PinkXP::sel
                                       : ((rl.row.active || flyoutActive)
                                              ? PinkXP::content.interpolatedWith (PinkXP::sel, 0.22f)
                                              : PinkXP::content);
                auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);
                if (skin.themed)
                    fg = skin.option (g, rc, isHot, rl.row.active || flyoutActive);
                else
                {
                    g.setColour (bg);
                    g.fillRect (rc);
                    g.setColour ((rl.row.active || flyoutActive) && ! isHot ? PinkXP::sel : PinkXP::dark.withAlpha (0.65f));
                    g.drawRect (rc, 1);
                }
                auto textRc = rc.reduced (PinkXP::ui (6), 0);
                if (rl.row.active)
                {
                    const juce::String tagStr = y2k::tr ("IN USE");
                    const auto tagFont = presetLabelFont (tagStr, PinkXP::getNoteFont (9.0f, juce::Font::bold));
                    const int tagW = juce::GlyphArrangement::getStringWidthInt (tagFont, tagStr) + PinkXP::ui (8);
                    if (textRc.getWidth() > tagW + PinkXP::ui (70))
                    {
                        const auto tagRc = textRc.removeFromRight (tagW).reduced (0, PinkXP::ui (4));
                        textRc.removeFromRight (PinkXP::ui (4));
                        skin.badge (g, tagRc, isHot, true, PinkXP::sel, PinkXP::selInk);
                        g.setFont (tagFont);
                        g.drawText (tagStr, tagRc, juce::Justification::centred, false);
                    }
                }
                else if (rl.row.badgeTag == ">")
                {
                    // 右侧硬像素展开小三角（标识点击打开「透明/绿幕选项」子面板）
                    const auto arrowArea = textRc.removeFromRight (PinkXP::ui (12));
                    const int triSz = juce::jmax (5, PinkXP::ui (6));
                    const int tx    = arrowArea.getCentreX() - triSz / 3;
                    const int tcy   = arrowArea.getCentreY();
                    juce::Path tri;
                    tri.addTriangle ((float) tx, (float) (tcy - triSz / 2),
                                     (float) tx, (float) (tcy + triSz / 2),
                                     (float) (tx + triSz), (float) tcy);
                    g.setColour (fg);
                    if (skin.device)
                        y2k::ui::devicePanel::glyph (g, arrowArea, PinkXP::Millennium::Glyph::next, fg, fg);
                    else
                        g.fillPath (tri);
                }

                const auto biIconSlot = textRc.removeFromLeft (PinkXP::ui (16));
                textRc.removeFromLeft (PinkXP::ui (5));
                drawY2KPixelIcon (g, biIconSlot, rl.row.icon, fg, skin.accent, isHot);
                g.setColour (fg);
                drawPresetLabel (g, rl.row.label, textRc, juce::Justification::centredLeft,
                                 rl.row.active ? itemBold : itemFont);
            }
        }
    }

    if (separatorY_ >= 0)
    {
        g.setColour (skin.themed ? skin.ink.withAlpha (.28f) : PinkXP::dark);
        const int x = scrollTools_ ? 0 : kBorderPx + kPadPx;
        const int w = scrollTools_ ? listContent_->getWidth() : getWidth() - 2 * x;
        if (skin.device)
            y2k::ui::devicePanel::rule (g, {x, separatorY_ - 2, w, 5}, skin.paper);
        else
            g.fillRect (x, separatorY_ - 1, w, skin.themed ? 1 : 2);
    }
}

void PresetAccordionPopup::paintListRows (juce::Graphics& g, juce::Rectangle<int> clipArea)
{
    if (scrollTools_ && (separatorY_ < 0 || clipArea.getY() <= separatorY_ + 1))
        paintTools (g);

    const PresetSurface skin;
    const auto groupFont  = PinkXP::getNoteFont (12.5f, juce::Font::bold);
    const auto countFont  = PinkXP::getNoteFont (10.5f, juce::Font::bold);
    const auto presetFont = PinkXP::getNoteFont (12.0f, juce::Font::plain);
    const bool searching  = ! state_.groups.empty() && state_.searchQuery.trim().isNotEmpty();

    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        if (rl.row.kind != PresetAccordionVisibleRow::Kind::groupHeader
            && rl.row.kind != PresetAccordionVisibleRow::Kind::presetItem)
            continue;

        const auto rc = rl.bounds;
        if (! clipArea.isEmpty() && (rc.getBottom() < clipArea.getY() || rc.getY() > clipArea.getBottom()))
            continue;

        const bool isHot = rl.row.enabled && (i == hoveredRow_ || i == state_.focusedRowIndex);

        if (rl.row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
        {
            const auto bg = isHot
                                ? PinkXP::sel
                                : (rl.row.expanded ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.22f)
                                                   : PinkXP::btnFace);
            auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);
            if (skin.themed)
                fg = skin.header (g, rc, isHot, rl.row.expanded);
            else
            {
                g.setColour (bg);
                g.fillRect (rc);
                g.setColour (PinkXP::dark);
                g.drawRect (rc, 1);
            }

            // Hard pixel disclosure triangle (▸ collapsed / ▾ expanded) — zero glyph tofu!
            const int triSize = juce::jmax (6, PinkXP::ui (7));
            const int triX    = rc.getX() + PinkXP::ui (8);
            const int triCy   = rc.getCentreY();
            juce::Path tri;
            if (rl.row.expanded)
            {
                tri.addTriangle ((float) triX, (float) (triCy - triSize / 2),
                                 (float) (triX + triSize), (float) (triCy - triSize / 2),
                                 (float) (triX + triSize / 2), (float) (triCy + triSize / 2));
            }
            else
            {
                tri.addTriangle ((float) (triX + 1), (float) (triCy - triSize / 2),
                                 (float) (triX + 1), (float) (triCy + triSize / 2),
                                 (float) (triX + triSize), (float) triCy);
            }
            g.setColour (fg);
            if (skin.device)
                y2k::ui::devicePanel::glyph (g, {triX - 1, triCy - triSize / 2 - 1, triSize + 2, triSize + 2},
                    rl.row.expanded ? PinkXP::Millennium::Glyph::down : PinkXP::Millennium::Glyph::next, fg, fg);
            else
                g.fillPath (tri);

            // Count badge on right: "(7)" + active preset dot indicator when collapsed
            auto work = rc.withTrimmedLeft (PinkXP::ui (22)).withTrimmedRight (PinkXP::ui (6));
            const juce::String countStr = "(" + juce::String (rl.row.childCount) + ")";
            const int countW = juce::jmax (PinkXP::ui (30),
                                           (int) std::ceil (juce::GlyphArrangement::getStringWidth (countFont, countStr)) + PinkXP::ui (10));
            const auto badgeRc = work.removeFromRight (countW).reduced (0, PinkXP::ui (5));
            skin.badge (g, badgeRc, isHot, rl.row.hasActiveChild, PinkXP::content, PinkXP::ink);
            g.setFont (countFont);
            g.drawText (countStr, badgeRc, juce::Justification::centred, false);

            work.removeFromRight (PinkXP::ui (5));
            if (rl.row.icon != PresetAccordionIcon::none)
            {
                const auto iconSlot = work.removeFromLeft (PinkXP::ui (18));
                work.removeFromLeft (PinkXP::ui (5));
                drawY2KPixelIcon (g, iconSlot, rl.row.icon, fg, skin.accent, isHot || ((skin.desktop || skin.device) && rl.row.expanded));
            }
            g.setColour (fg);
            drawPresetLabel (g, rl.row.label, work, juce::Justification::centredLeft, groupFont);
        }
        else // presetItem (indented inside expanded group, or flat search result)
        {
            if (! rl.row.enabled && rl.row.actionId == 0)
            {
                g.setColour ((skin.themed ? skin.ink : PinkXP::ink).withAlpha (0.55f));
                PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("No matching presets found"),
                                                rc.reduced (PinkXP::ui (8), 0),
                                                juce::Justification::centred, presetFont);
                continue;
            }

            const auto itemRc = searching ? rc : rc.withTrimmedLeft (PinkXP::ui (12));
            const auto bg = isHot
                                ? PinkXP::sel
                                : (rl.row.active ? PinkXP::content.interpolatedWith (PinkXP::sel, 0.20f)
                                                 : PinkXP::content);
            auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);
            if (skin.themed)
                fg = skin.option (g, itemRc, isHot, rl.row.active);
            else
            {
                g.setColour (bg);
                g.fillRect (itemRc);
                if (isHot || rl.row.active || searching)
                {
                    g.setColour (rl.row.active && ! isHot ? PinkXP::sel : PinkXP::dark);
                    g.drawRect (itemRc, 1);
                }
            }

            if (! searching)
            {
                // Left hard vertical tree guide rail
                g.setColour (skin.accent);
                g.fillRect (rc.getX() + PinkXP::ui (6), rc.getY(), 2, rc.getHeight());
            }

            auto textRc = itemRc.reduced (PinkXP::ui (7), 0);

            // Right compact form-factor / active badge
            if (rl.row.active || rl.row.badgeTag.isNotEmpty())
            {
                const juce::String tagStr = rl.row.active ? y2k::tr ("IN USE") : rl.row.badgeTag;
                const auto tagFont = presetLabelFont (tagStr, PinkXP::getNoteFont (9.2f, juce::Font::bold));
                const int tagW = juce::GlyphArrangement::getStringWidthInt (tagFont, tagStr) + PinkXP::ui (8);
                if (textRc.getWidth() > tagW + PinkXP::ui (90))
                {
                    const auto tagRc = textRc.removeFromRight (tagW).reduced (0, PinkXP::ui (5));
                    textRc.removeFromRight (PinkXP::ui (4));
                    skin.badge (g, tagRc, isHot, rl.row.active, PinkXP::btnFace, PinkXP::ink.withAlpha (.82f));
                    g.setFont (tagFont);
                    g.drawText (tagStr, tagRc, juce::Justification::centred, false);
                }
            }

            if (searching && rl.row.icon != PresetAccordionIcon::none)
            {
                const auto iconSlot = textRc.removeFromLeft (PinkXP::ui (16));
                textRc.removeFromLeft (PinkXP::ui (5));
                drawY2KPixelIcon (g, iconSlot, rl.row.icon, fg, skin.accent, isHot);
            }
            else
            {
                // Crisp mini layout-grid pixel glyph (accent-filled when active, clean pixel mini-grid when inactive)
                const auto dotRc = textRc.removeFromLeft (PinkXP::ui (14));
                textRc.removeFromLeft (PinkXP::ui (4));
                const int gSz = juce::jmax (8, PinkXP::ui (9));
                const juce::Rectangle<int> gridRc (dotRc.getCentreX() - gSz / 2, dotRc.getCentreY() - gSz / 2, gSz, gSz);
                if (skin.device)
                {
                    const auto ink = fg.withMultipliedAlpha (rl.row.active || isHot ? 1.f : .66f);
                    y2k::ui::devicePanel::glyph (g, dotRc, rl.row.active ? PinkXP::Millennium::Glyph::tick
                        : PinkXP::Millennium::Glyph::view, ink, ink, 11);
                }
                else if (rl.row.active && skin.signal)
                {
                    const auto box = gridRc.toFloat();
                    g.setColour (fg);
                    g.drawLine (box.getX(), box.getCentreY(), box.getCentreX() - 1, box.getBottom() - 1, 1.5f);
                    g.drawLine (box.getCentreX() - 1, box.getBottom() - 1, box.getRight(), box.getY(), 1.5f);
                }
                else if (rl.row.active)
                {
                    g.setColour (isHot ? fg : skin.accent);
                    g.fillRect (gridRc);
                    g.setColour (skin.themed ? fg.withAlpha (.5f) : PinkXP::dark);
                    g.drawRect (gridRc, 1);
                }
                else
                {
                    g.setColour (fg.withAlpha (isHot ? 0.90f : 0.52f));
                    g.drawRect (gridRc, 1);
                    g.fillRect (gridRc.getX() + gSz / 2, gridRc.getY(), 1, gSz);
                    g.fillRect (gridRc.getX(), gridRc.getY() + gSz / 2, gSz, 1);
                }
            }

            g.setColour (fg);
            drawPresetLabel (g, rl.row.label, textRc, juce::Justification::centredLeft,
                             rl.row.active ? PinkXP::getNoteFont (12.0f, juce::Font::bold) : presetFont);
        }
    }
}

void PresetAccordionPopup::repaintInteractiveSlot (int rowIdx, int utilIdx)
{
    auto dirtyRect = [this] (juce::Rectangle<int> rc, bool inSticky)
    {
        if (rc.isEmpty())
            return;
        const auto padded = rc.expanded (2);
        if (inSticky)
            repaint (padded);
        else if (listContent_ != nullptr)
            listContent_->repaint (padded);
    };

    if (utilIdx >= 0 && utilIdx < (int) utilCells_.size())
        dirtyRect (utilCells_[(size_t) utilIdx].bounds, ! scrollTools_);

    if (rowIdx >= 0 && rowIdx < (int) rowLayouts_.size())
    {
        const auto& rl = rowLayouts_[(size_t) rowIdx];
        dirtyRect (rl.bounds, rl.inStickyHeader);
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::utilityItem)
        {
            for (const auto& cell : utilCells_)
                if (cell.utilIndex == rl.row.itemIndex)
                    dirtyRect (cell.bounds, ! scrollTools_);
        }
    }
}

void PresetAccordionPopup::handlePointerMove (juce::Point<int> popupPt)
{
    const bool onClear = searchClearBtnBounds_.contains (popupPt);
    if (searchClearHovered_ != onClear)
    {
        searchClearHovered_ = onClear;
        repaint (searchClearBtnBounds_);
    }
    const int utilIdx = headerUtilIndexAt (popupPt);
    const int idx     = rowIndexAt (popupPt);
    if (idx != hoveredRow_ || utilIdx != hoveredHeaderUtilIdx_)
    {
        const int  prevRow        = hoveredRow_;
        const int  prevFocus      = state_.focusedRowIndex;
        const int  prevUtil       = hoveredHeaderUtilIdx_;
        const bool wasFlyoutShown = isBackdropOptionsFlyoutVisibleForTest();

        hoveredRow_           = idx;
        hoveredHeaderUtilIdx_ = utilIdx;
        if (idx >= 0 && idx < (int) rowLayouts_.size() && rowLayouts_[(size_t) idx].row.enabled)
            state_.focusedRowIndex = idx;
        updateHoverWireframePreview();
        updateHoverBackdropOptionsFlyout();

        repaintInteractiveSlot (prevRow, prevUtil);
        if (prevFocus != prevRow)
            repaintInteractiveSlot (prevFocus, -1);
        repaintInteractiveSlot (hoveredRow_, hoveredHeaderUtilIdx_);
        if (wasFlyoutShown != isBackdropOptionsFlyoutVisibleForTest())
        {
            for (int i = 0; i < (int) rowLayouts_.size(); ++i)
                if (rowLayouts_[(size_t) i].row.icon == PresetAccordionIcon::backdropOptions)
                    repaintInteractiveSlot (i, -1);
        }
    }
}

void PresetAccordionPopup::handlePointerExit()
{
    if (searchClearHovered_)
    {
        searchClearHovered_ = false;
        repaint (searchClearBtnBounds_);
    }
    if (hoveredRow_ != -1 || hoveredHeaderUtilIdx_ != -1)
    {
        const int  prevRow        = hoveredRow_;
        const int  prevUtil       = hoveredHeaderUtilIdx_;
        const bool wasFlyoutShown = isBackdropOptionsFlyoutVisibleForTest();

        hoveredRow_           = -1;
        hoveredHeaderUtilIdx_ = -1;
        updateHoverWireframePreview();
        updateHoverBackdropOptionsFlyout();

        repaintInteractiveSlot (prevRow, prevUtil);
        if (wasFlyoutShown != isBackdropOptionsFlyoutVisibleForTest())
        {
            for (int i = 0; i < (int) rowLayouts_.size(); ++i)
                if (rowLayouts_[(size_t) i].row.icon == PresetAccordionIcon::backdropOptions)
                    repaintInteractiveSlot (i, -1);
        }
    }
}

void PresetAccordionPopup::mouseMove (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    handlePointerMove (e.getPosition());
}

void PresetAccordionPopup::mouseExit (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    handlePointerExit();
}

void PresetAccordionPopup::OutsideClickDismissListener::mouseDown (const juce::MouseEvent& e)
{
    auto& o = owner_;
    if (o.dismissed_ || ! o.desktopPopup_)
        return;

    // Clicks delivered to the popup itself (or its children) are handled ONLY by the popup's own
    // mouseUp -> never dismiss, never toggle twice.
    if (e.eventComponent == &o || (e.eventComponent != nullptr && o.isParentOf (e.eventComponent)))
        return;

    // Clicks inside the hover-expanded "Transparent / Green Screen Options" flyout belong to this
    // popup session -> keep PresetAccordionPopup open with its expanded state intact!
    if (o.isEventInsideBackdropFlyout (e))
        return;

    if (o.getScreenBounds().contains (e.getScreenPosition()))
        return;

    o.dismiss();
}

void PresetAccordionPopup::handlePointerUp (juce::Point<int> popupPt)
{
    if (! searchClearBtnBounds_.isEmpty() && searchClearBtnBounds_.contains (popupPt))
    {
        setSearchQueryText ({});
        if (searchEditor_ != nullptr && searchEditor_->isVisible())
            searchEditor_->grabKeyboardFocus();
        return;
    }

    if (! searchBarBounds_.isEmpty() && searchBarBounds_.contains (popupPt))
    {
        if (searchEditor_ != nullptr && searchEditor_->isVisible())
            searchEditor_->grabKeyboardFocus();
        return;
    }

    const int hdrUtilIdx = headerUtilIndexAt (popupPt);
    if (hdrUtilIdx >= 0 && hdrUtilIdx < (int) utilCells_.size())
    {
        const auto& u = utilCells_[(size_t) hdrUtilIdx].item;
        if (u.enabled && u.id > 0)
            triggerAction (u.id);
        return;
    }

    const int idx = rowIndexAt (popupPt);
    if (idx < 0 || idx >= (int) rowLayouts_.size())
        return;

    const auto& row = rowLayouts_[(size_t) idx].row;
    if (! row.enabled)
        return;

    if (row.kind == PresetAccordionVisibleRow::Kind::backdropHeader)
    {
        toggleBackdropSection();
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        {
            if (rowLayouts_[(size_t) i].row.kind == PresetAccordionVisibleRow::Kind::backdropHeader)
            {
                state_.focusedRowIndex = i;
                hoveredRow_ = i;
                break;
            }
        }
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return;
    }

    if (row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
    {
        const int gIdx = row.groupIndex;
        toggleGroupAt (gIdx);
        // Keep keyboard focus aligned on the clicked group header
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        {
            if (rowLayouts_[(size_t) i].row.kind == PresetAccordionVisibleRow::Kind::groupHeader
                && rowLayouts_[(size_t) i].row.groupIndex == gIdx)
            {
                state_.focusedRowIndex = i;
                hoveredRow_ = i;
                break;
            }
        }
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return;
    }

    if (row.icon == PresetAccordionIcon::backdropOptions)
    {
        state_.focusedRowIndex = idx;
        hoveredRow_            = idx;
        updateHoverBackdropOptionsFlyout (/*forceImmediateShow=*/true);
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return;
    }

    if (row.actionId > 0)
    {
        state_.focusedRowIndex = idx;
        triggerAction (row.actionId);
    }
}

void PresetAccordionPopup::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    handlePointerUp (e.getPosition());
}

void PresetAccordionPopup::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.eventComponent != this && e.eventComponent != listContent_.get() && e.eventComponent != listViewport_.get())
        return;
    if (listViewport_ == nullptr || listContent_ == nullptr)
        return;

    const int maxScroll = juce::jmax (0, listContent_->getHeight() - listViewport_->getHeight());
    if (maxScroll <= 0)
        return;
    const int step = (int) std::lround (-wheel.deltaY * 72.0f);
    const int next = juce::jlimit (0, maxScroll, listViewport_->getViewPositionY() + step);
    if (next != listViewport_->getViewPositionY())
    {
        listViewport_->setViewPosition (0, next);
        updateHoverWireframePreview();
        updateHoverBackdropOptionsFlyout();
        listContent_->repaint();
    }
}

bool PresetAccordionPopup::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (state_.searchQuery.isNotEmpty())
        {
            setSearchQueryText ({});
            grabKeyboardFocus();
            return true;
        }
        dismiss();
        return true;
    }
    if (key == juce::KeyPress::upKey)
    {
        state_.moveFocus (-1);
        hoveredRow_ = state_.focusedRowIndex;
        ensureRowVisible (hoveredRow_);
        updateHoverWireframePreview();
        updateHoverBackdropOptionsFlyout();
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return true;
    }
    if (key == juce::KeyPress::downKey)
    {
        state_.moveFocus (1);
        hoveredRow_ = state_.focusedRowIndex;
        ensureRowVisible (hoveredRow_);
        updateHoverWireframePreview();
        updateHoverBackdropOptionsFlyout();
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey
        || (key == juce::KeyPress::spaceKey && (searchEditor_ == nullptr || ! searchEditor_->hasKeyboardFocus (true))))
    {
        if (state_.focusedRowIndex < 0 && state_.searchQuery.trim().isNotEmpty())
            state_.moveFocus (1);

        if (state_.focusedRowIndex >= 0 && isRowBackdropOptions (state_.focusedRowIndex))
        {
            hoveredRow_ = state_.focusedRowIndex;
            updateHoverBackdropOptionsFlyout (/*forceImmediateShow=*/true);
            repaint();
            if (listContent_ != nullptr)
                listContent_->repaint();
            return true;
        }

        const int actionId = state_.activateFocusedRow();
        if (actionId > 0)
        {
            triggerAction (actionId);
        }
        else
        {
            if (desktopPopup_)
                updatePopupDesktopBounds();
            else
                rebuildRowLayouts();
            hoveredRow_ = state_.focusedRowIndex;
            ensureRowVisible (hoveredRow_);
            if (hoveredRow_ >= 0 && hoveredRow_ < (int) rowLayouts_.size()
                && rowLayouts_[(size_t) hoveredRow_].row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
                revealGroup (state_.expandedGroupIndex);
            else if (hoveredRow_ >= 0 && hoveredRow_ < (int) rowLayouts_.size()
                     && rowLayouts_[(size_t) hoveredRow_].row.kind == PresetAccordionVisibleRow::Kind::backdropHeader)
                revealBackdrop();
            updateHoverWireframePreview();
            updateHoverBackdropOptionsFlyout();
            repaint();
            if (listContent_ != nullptr)
                listContent_->repaint();
        }
        return true;
    }

    // Type-to-search on open: printable chars, Backspace, or Paste while searchEditor_ doesn't yet have focus
    // automatically focuses searchEditor_ and inserts/edits the query!
    if (searchEditor_ != nullptr && searchEditor_->isVisible() && ! searchEditor_->hasKeyboardFocus (true))
    {
        const auto mods = key.getModifiers();
        const bool isPaste = ((mods.isCommandDown() || mods.isCtrlDown())
                              && ! mods.isAltDown()
                              && (key.getKeyCode() == 'V' || key.getKeyCode() == 'v'))
                          || (mods.isShiftDown() && key.getKeyCode() == juce::KeyPress::insertKey);
        if (isPaste)
        {
            const auto clip = juce::SystemClipboard::getTextFromClipboard()
                                  .replaceCharacters ("\r\n\t", "   ")
                                  .trim();
            searchEditor_->grabKeyboardFocus();
            if (clip.isNotEmpty())
            {
                const auto next = (state_.searchQuery + clip).substring (0, 64);
                setSearchQueryText (next);
                searchEditor_->setCaretPosition (next.length());
            }
            return true;
        }
        if (key == juce::KeyPress::backspaceKey)
        {
            const auto next = state_.searchQuery.dropLastCharacters (1);
            searchEditor_->grabKeyboardFocus();
            setSearchQueryText (next);
            searchEditor_->setCaretPosition (next.length());
            return true;
        }
        const juce::juce_wchar ch = key.getTextCharacter();
        if (ch >= 33 && ! mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown())
        {
            const auto next = (state_.searchQuery + juce::String::charToString (ch)).substring (0, 64);
            searchEditor_->grabKeyboardFocus();
            setSearchQueryText (next);
            searchEditor_->setCaretPosition (next.length());
            return true;
        }
    }

    return false;
}

void PresetAccordionPopup::focusLost (FocusChangeType)
{
    if (! desktopPopup_ || dismissed_ || updatingBounds_)
        return;

    juce::Component::SafePointer<PresetAccordionPopup> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        auto* self = safe.getComponent();
        if (self == nullptr || self->dismissed_ || ! self->desktopPopup_ || self->updatingBounds_)
            return;
        // Never dismiss while the user is clicking / hovering inside the popup itself
        // (Windows temporary peers may transiently report focus changes around mouseDown/Up).
        if (self->hasKeyboardFocus (true) || self->isPointerInteractingInside())
            return;
        self->dismiss();
    });
}

void PresetAccordionPopup::reflectRandomFill (int undoId, const juce::String& undoLabel)
{
    // Leave the peer, viewport, and tool slots in place. The restore banner
    // offers undo immediately. New menu rows are added on the next open.
    for (auto& item : state_.utilityItems)
    {
        if (item.icon == PresetAccordionIcon::clearCanvas)
            item.enabled = true;
        if (item.id == undoId)
            item.label = undoLabel;
    }
    for (auto& group : state_.groups)
        for (auto& item : group.items)
            item.active = false;
    rebuildRowLayouts();
    repaint();
}

void PresetAccordionPopup::triggerAction (int actionId)
{
    if (dismissed_) return;
    if (actionId > 0 && actionId == state_.repeatActionId)
    {
        // A callback may destroy the owner. Invoke a copy and leave the
        // original installed for the next click or Return key.
        if (auto cb = onActionSelected_)
            cb (actionId);
        return;
    }
    // Close the desktop peer before the selection can resize or move its owner.
    auto cb = std::move (onActionSelected_);
    onActionSelected_ = nullptr;
    dismiss();
    if (cb)
        cb (actionId);
}

juce::Image PresetAccordionPopup::renderWireframePreviewForTest (const PresetAccordionItem& item) const
{
    WireframePreviewWindow preview;
    return preview.renderToSoftwareImage (item);
}

} // namespace y2k::ui
