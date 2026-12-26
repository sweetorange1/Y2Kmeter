#include "WindowTools.h"
#include "ModuleWorkspace.h"
#include "PinkXPStyle.h"
#include "LiquidGlass.h"
#include "AcidMetal.h"
#include "PixelDesktop.h"
#include "Paper.h"
#include "SignalChrome.h"
#include "SkinCraft.h"
#include "source/i18n/Localisation.h"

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
    if (selected) base = base.interpolatedWith (sel, .38f);
    auto letters = readableInkOn (base);
    auto line = letters;
    auto detail = Craft::readableAccentOn (highlight, base, 3.4f);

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

void drawMenuArrow (Graphics& g, juce::Point<int> centre, Colour colour, bool pixels)
{
    const auto x = centre.x, y = centre.y;
    g.setColour (colour);
    if (pixels)
    {
        const int n = juce::jmax (3, ui (4));
        for (int i = 0; i < n; ++i)
            g.fillRect (x - n + 1 + i, y - n / 2 + i, 2 * (n - i) - 1, 1);
    }
    else
    {
        const auto d = (float) ui (3);
        juce::Path arrow;
        arrow.startNewSubPath (x - d, y - d * .45f);
        arrow.lineTo ((float) x, y + d * .55f);
        arrow.lineTo (x + d, y - d * .45f);
        g.strokePath (arrow, juce::PathStrokeType (uiScale() * 1.55f, juce::PathStrokeType::mitered));
    }
}
}

class WindowTools::Tool final : public juce::Button
{
public:
    Tool (WindowTools& owner, Action which) : Button (juce::String()), tools (owner), action (which)
    {
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        onClick = [&owner, which] { owner.activate (which); };
        more = [&owner, which] { owner.activate (which, true); };
    }

    int measure (const char* key)
    {
        auto label = y2k::tr (key);
        if (label != getButtonText())
        {
            setButtonText (label);
            setName (label);
            setTooltip (label);
        }
        return ui (35 + (menu() ? 11 : 0)) + font().getStringWidth (label);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (action == appearance) more();
            return;
        }
        Button::mouseDown (e);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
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
        const bool focused = hasKeyboardFocus (false);
        const bool active = getToggleState()
            || ((action == stick || action == view) && tools.edge >= 0)
            || (action == backdrop && getBackdropMode() != BackdropMode::normal)
            || (action == focus && tools.workspace.isPureMeterMode())
            || (action == wallpaper && isWallpaperRuntimeActive());
        const auto style = getCurrentSkin();
        const bool pixels = style == SkinId::pixelClassic || style == SkinId::crt
                         || (style == SkinId::pinkXP && ! PinkXP::Desktop::luna());
        const auto key = bounds.reduced (1, 0);
        const auto pen = drawKey (g, key, over || focused, down, active);
        const auto movement = down ? 1 : 0;
        const auto contents = bounds.translated (movement, movement);
        const int side = juce::jmin (ui (pixels ? 14 : 16), bounds.getHeight() - 4);
        const int cx = compact ? contents.getCentreX() : contents.getX() + ui (15);
        const Box mark (cx - side / 2, contents.getCentreY() - side / 2, side, side);
        if (pixels) drawPixelTool (g, mark, action, pen, tools.edge);
        else drawLineTool (g, mark, action, pen, tools.edge);

        if (! compact)
        {
            auto text = contents.withTrimmedLeft (ui (27));
            if (menu())
                drawMenuArrow (g, text.removeFromRight (ui (18)).getCentre().translated (-1, 0),
                               pen.text, pixels);
            const auto f = fitFontToHeight (font(), (float) text.getHeight() - 3.f);
            g.setFont (f);
            g.setColour (pen.text);
            g.drawText (getButtonText(), text.translated (0, juce::roundToInt (opticalNudge (f))),
                        juce::Justification::centredLeft, false);
        }
        // A latched mode and keyboard focus need independent non-colour cues.
        if (active)
        {
            g.setColour (pen.line);
            g.fillRect (cx - ui (4), key.getBottom() - 3, ui (8), 2);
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

    bool compact = false;
private:
    const WindowTools& tools;
    const Action action;
    bool menu() const { return action <= stick || action == view; }
    juce::Font font() const { return captionFont (getButtonText(), Paper::enabled() || Liquid::enabled() ? 14.f : 12.f); }
    std::function<void()> more;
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

WindowTools::~WindowTools() = default;

juce::Component& WindowTools::anchor (Action action) const
{
    return *buttons[buttons[action]->isVisible() ? action : view];
}

void WindowTools::arrange (int brandStartX, int windowControlX, int dockedEdge, bool narrow, bool pinned)
{
    edge = dockedEdge;
    tiny = narrow;
    pin = pinned;
    const char* captions[count] = {
        "Appearance",
        isClickThroughBackdrop() ? "Click-through" : isTransparentBackdrop() ? "Transparent Overlay"
            : isGreenScreenBackdrop() ? "Green Screen" : "Background",
        edge < 0 ? "Stick" : edges[edge], "Wallpaper", "Focus", "Settings",
        edge < 0 ? "Interface" : edges[edge]
    };
    int widths[count] {};
    int full = 0;
    for (int i = 0; i < count; ++i)
    {
       #if ! JUCE_WINDOWS
        if (i == stick || i == wallpaper) continue;
       #endif
        widths[i] = buttons[i]->measure (captions[i]);
        if (i != view) full += widths[i];
    }
    const int h = juce::jmin (getHeight() - ui (4), ui (28));
    const int y = (getHeight() - h) / 2;
    const bool playing = transport.hasTrack();
    const auto name = captionFont ("Y2Kmeter", Metal::enabled() || Liquid::enabled() || Paper::enabled() ? 14.2f : 12.f);
    const int logo = brandStartX + name.getStringWidth ("Y2Kmeter");
    const int url = logo + ui (8) + captionFont ("iisaacbeats.cn", 10.f).getStringWidth ("iisaacbeats.cn");
    const int gap = ui (8);
    const int right = windowControlX - gap;
    const bool fold = tiny || right < full + logo + ui (218);
    const int icon = ui (29);
    const bool shortView = right < widths[view] + icon + brandStartX + ui (88);
    firstTool = right;
    for (int i : { settings, view, focus, wallpaper, stick, backdrop, appearance })
    {
        auto& b = *buttons[i];
        const bool show = widths[i] > 0 && (fold ? i == view || (i == settings && ! tiny) : i != view);
        b.setVisible (show);
        if (! show) continue;
        b.compact = fold && (i == settings || shortView);
        const int w = b.compact ? icon : widths[i];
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
    repaint();
}

void WindowTools::activate (Action action, bool secondary)
{
    workspace.dismissAudioPanel();
    workspace.closePaletteForOnboarding();
    auto& target = anchor (action);
    switch (action)
    {
        case appearance:
            if (secondary) workspace.showStyleOptionsAt (target);
            else if (workspace.onStyleStripRequested) workspace.onStyleStripRequested (ModuleWorkspace::StyleOrigin::title);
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
    enum { edgeBase = 20, undock = 24, confirm, cancel, pinWindow, minimiseWindow, styleOptions };
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    if (action == stick)
    {
        for (int i = 0; i < 4; ++i)
            menu.addItem (edgeBase + i, y2k::tr (edgeChoices[i]), true, edge == i);
        if (edge >= 0)
        {
            menu.addSeparator();
            menu.addItem (undock, y2k::tr ("Exit Stick Mode"));
        }
    }
    else if (action == wallpaper)
    {
        menu.addSectionHeader (y2k::tr ("Wallpaper will undock the window."));
        menu.addItem (confirm, y2k::tr ("Undock and use wallpaper"));
        menu.addItem (cancel, y2k::tr ("Cancel"));
    }
    else
    {
        for (int i = 0; i < (tiny ? view : settings); ++i)
        {
           #if ! JUCE_WINDOWS
            if (i == stick || i == wallpaper) continue;
           #endif
            menu.addItem (i + 1, buttons[i]->getButtonText());
            if (i == appearance) menu.addItem (styleOptions, y2k::tr ("Style options"));
        }
        if (tiny && edge < 0)
        {
            menu.addSeparator();
            menu.addItem (pinWindow, y2k::tr ("Always on Top"), true, pin);
            menu.addItem (minimiseWindow, y2k::tr ("Minimise"));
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
            else if (id == styleOptions) safe->activate (appearance, true);
            else if (id > 0 && id <= view) safe->activate (static_cast<Action> (id - 1));
        });
}
