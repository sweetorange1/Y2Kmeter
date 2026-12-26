#include "WindowTools.h"
#include "ModuleWorkspace.h"
#include "PinkXPStyle.h"
#include "LiquidGlass.h"
#include "AcidMetal.h"
#include "PixelDesktop.h"
#include "Paper.h"
#include "SignalChrome.h"
#include "source/i18n/Localisation.h"

namespace
{
using namespace PinkXP;
const char* edges[] { "Docked top", "Docked bottom", "Docked left", "Docked right" };
const char* edgeChoices[] { "Stick Top", "Stick Bottom", "Stick Left", "Stick Right" };

juce::Colour captionInk()
{
    if (SignalChrome::enabled()) return SignalChrome::titleInk();
    if (Liquid::enabled()) return Liquid::textColour();
    if (Metal::enabled()) return Metal::textColour();
    if (PinkXP::Desktop::enabled()) return PinkXP::Desktop::textColour();
    if (Paper::enabled()) return readableInkOn (desktop);
    return selInk;
}

// Seven small monochrome bitmaps. Keep the menu arrow separate from the icon.
constexpr int pixels[][7] = {
    {119,119,119,  0,119,119,119},
    {127, 65, 93, 85, 93, 65,127},
    {127, 97, 97, 97, 97, 97,127},
    {127, 65, 73, 85,127,  8, 28},
    {119, 65,  0,  0,  0, 65,119},
    {  8, 42, 62,119, 62, 42,  8},
    {127, 65,127, 81, 81, 81,127}
};
}

class WindowTools::Tool final : public juce::Button
{
public:
    Tool (WindowTools& owner, Action which) : Button (juce::String()), action (which)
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
        const auto ink = captionInk();
        auto r = getLocalBounds();
        if (over || down || hasKeyboardFocus (true))
        {
            g.setColour (ink.withAlpha (down ? .19f : .09f));
            g.fillRect (r);
            g.setColour (ink.withAlpha (hasKeyboardFocus (true) ? .95f : .55f));
            g.drawRect (r);
        }
        r.translate (0, down ? 1 : 0);
        g.setColour (ink);
        const int icon = ui (14);
        const int x = compact ? (r.getWidth() - icon) / 2 : ui (8);
        const int y = r.getCentreY() - icon / 2;
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 7; ++col)
                if ((pixels[action][row] & (64 >> col)) != 0)
                    g.fillRect (x + col * icon / 7, y + row * icon / 7,
                                (col + 1) * icon / 7 - col * icon / 7, (row + 1) * icon / 7 - row * icon / 7);
        if (compact) return;
        r.removeFromLeft (x + icon + ui (5));
        if (menu())
        {
            const auto mid = r.removeFromRight (ui (18)).getCentre();
            for (int i = 0; i < 4; ++i)
                g.fillRect (mid.x - ui (3 - i), mid.y + ui (i - 1), ui (7 - 2 * i), juce::jmax (1, ui (1)));
        }
        const auto f = font();
        g.setFont (f);
        g.drawText (getButtonText(), r.translated (0, juce::roundToInt (opticalNudge (f))),
                    juce::Justification::centredLeft, false);
    }

    bool compact = false;
private:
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
            else if (workspace.onStyleStripRequested) workspace.onStyleStripRequested();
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
