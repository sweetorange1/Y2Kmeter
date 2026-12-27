#include "source/ui/WelcomePanel.h"
#include "source/ui/palette/PaletteSelection.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/PopupChrome.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/Paper.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/StyleThumbnail.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/i18n/Localisation.h"

namespace y2k::onboarding
{
namespace menu = y2k::ui::skinMenu;

namespace
{
    constexpr auto systemId = "loopback:default";
    constexpr auto micId = "input:default";
    // Nine originals followed by the six hardware/club designs. At small
    // widths, three equal rows keep the setup controls above the fold.
    int columnsFor (int width) { return width >= 936 ? 9 : 5; }
    void label (juce::Graphics& g, juce::String text, juce::Rectangle<int> bounds,
                float size, juce::Colour ink, int align = juce::Justification::centredLeft, int lines = 1)
    {
        if (bounds.isEmpty()) return;
        g.setColour (ink);
        g.setFont (PinkXP::SymbolGlyphs::buttonFont (text, size, juce::Font::bold));
        g.drawFittedText (text, bounds, align, lines, .65f);
    }

    void drawAdvance (juce::Graphics& g, y2k::ui::NavigationControl<juce::TextButton>& button, bool hover, bool down)
    {
        using namespace PinkXP;
        const auto r = button.getLocalBounds();
        if (r.isEmpty()) return;
        const bool enabled = button.isEnabled();
        const bool focus = enabled && button.showingNavigationFocus();
        const auto accent = Craft::readableAccentOn (sel, face, 2.4f);
        const auto field = enabled ? accent.interpolatedWith (readableInkOn (accent), down ? .15f : hover ? .075f : 0.f)
                                   : btnFace;
        const auto pen = readableInkOn (field).withMultipliedAlpha (enabled ? 1.f : .56f);
        if (PinkXP::Desktop::enabled())
            PinkXP::Desktop::drawControl (g, r, field, down, hover, focus);
        else if (Liquid::enabled())
            Liquid::drawControl (g, r, field, down, hover);
        else if (Paper::enabled())
            Paper::drawControl (g, r, field, down, hover);
        else
            Craft::drawControlChrome (g, r, field, ! enabled ? ControlState::disabled
                                                   : down ? ControlState::pressed
                                                   : hover ? ControlState::hover : ControlState::normal);

        const int h = r.getHeight();
        const int pad = juce::jmin (r.getWidth() / 8, juce::jmax (4, h / 3));
        const int arrow = juce::jmax (6, h * 2 / 5);
        const int gap = juce::jmax (3, h / 4);
        const int available = r.getWidth() - 2 * pad - arrow - gap;
        if (available <= 0) return;

        // Centre the label and vector arrow together. Keep both inside the caps
        // when a long translation needs two lines or a reduced horizontal scale.
        const auto text = button.getButtonText();
        auto font = SymbolGlyphs::buttonFont (text, 10.5f, juce::Font::bold);
        const int natural = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, text));
        const bool wrap = natural * .72f > available && text.containsChar (' ');
        const int lineHeight = h - 2 * juce::jmax (3, h / 9);
        const int lines = wrap ? 2 : 1;
        if (font.getHeight() * lines > lineHeight) font.setHeight ((float) lineHeight / lines);
        const int w = juce::jmin (available, natural + 2);
        auto group = r.withSizeKeepingCentre (w + gap + arrow, lineHeight);
        g.setColour (pen);
        g.setFont (font);
        g.drawFittedText (text, group.removeFromLeft (w), juce::Justification::centred, lines, .45f);
        const auto a = group.removeFromRight (arrow).toFloat().reduced (1.f, 0.f);
        const float x = a.getRight(), y = r.getHeight() * .5f, d = a.getWidth() * .42f;
        juce::Path path;
        path.startNewSubPath (a.getX(), y);
        path.lineTo (x, y);
        path.startNewSubPath (x - d, y - d);
        path.lineTo (x, y);
        path.lineTo (x - d, y + d);
        if (Millennium::enabled())
        {
            juce::Graphics::ScopedSaveState saved (g);
            y2k::ui::devicePanel::glyph (g, a.toNearestInt(), Millennium::Glyph::next,
                                         pen, y2k::ui::devicePanel::detail (field));
        }
        else
            g.strokePath (path, juce::PathStrokeType (juce::jmax (1.3f, h * .055f),
                                                      juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (focus && ! PinkXP::Desktop::enabled())
        {
            const auto ring = r.toFloat().reduced (juce::jmax (3.f, h * .12f));
            const bool pill = Liquid::enabled() || (Metal::enabled() && getSkinVariant (SkinId::chrome) == 1);
            const float radius = pill ? ring.getHeight() * .5f : getSkinTokens().controlRadius;
            if (radius > 0) g.drawRoundedRectangle (ring, radius, 1.f);
            else            g.drawRect (ring, 1.f);
        }
    }
}

void WelcomePanel::ActionButton::paintButton (juce::Graphics& g, bool hover, bool down)
{
    if (advancesSetup)
        return drawAdvance (g, *this, hover, down);
    auto r = getLocalBounds();
    const auto id = getComponentID();
    const bool primary = id == "welcome-next";
    const bool themePalette = id == "welcome-match";
    const bool active = primary || (! themePalette && getToggleState());
    if (themePalette)
    {
        const auto chip = r.removeFromLeft (juce::jmin (r.getWidth() / 3, PinkXP::ui (30)));
        y2k::ui::paletteSelection::themeChip (g, chip.withSizeKeepingCentre (chip.getWidth(),
                                             juce::jmin (chip.getHeight() - 2, PinkXP::ui (21))),
                                             getToggleState(), hover || down || showingNavigationFocus());
    }
    else if (active)
    {
        auto field = PinkXP::sel.interpolatedWith (PinkXP::selInk, down ? .2f : hover ? .09f : .0f);
        g.setColour (field);
        auto skin = PinkXP::getCurrentSkin();
        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawKey (g, r, field, PinkXP::Millennium::Relief::pressed);
        else if (skin == PinkXP::SkinId::glass || (skin == PinkXP::SkinId::chrome && PinkXP::getSkinVariant (skin) == 1))
            g.fillRoundedRectangle (r.toFloat(), r.getHeight() * .45f);
        else
            g.fillRect (r);
        if (! primary && PinkXP::Millennium::enabled())
            y2k::ui::devicePanel::glyph (g, r.removeFromLeft (juce::jmin (28, r.getWidth() / 7)),
                                         PinkXP::Millennium::Glyph::tick, PinkXP::readableInkOn (field),
                                         y2k::ui::devicePanel::detail (field));
        else if (! primary)
        {
            auto mark = r.removeFromLeft (juce::jmin (28, r.getWidth() / 7)).toFloat().getCentre();
            g.setColour (PinkXP::selInk);
            g.drawLine (mark.x - 3, mark.y, mark.x, mark.y + 3, 1.8f);
            g.drawLine (mark.x, mark.y + 3, mark.x + 5, mark.y - 4, 1.8f);
        }
    }
    else
        getLookAndFeel().drawButtonBackground (g, *this, PinkXP::btnFace, hover, down);
    const auto ink = active ? PinkXP::selInk : PinkXP::ink;
    y2k::ui::drawNavigationFocus (g, *this, ink);
    auto text = getButtonText();
    auto area = r.reduced (juce::jmin (r.getWidth() / 10, PinkXP::ui (7)), 1);
    auto font = PinkXP::SymbolGlyphs::buttonFont (text, themePalette ? 9.f : 10.f, juce::Font::bold);
    const float width = juce::GlyphArrangement::getStringWidth (font, text);
    const auto fit = (float) area.getWidth() / juce::jmax (1.f, width);
    const bool wrap = fit < .72f && text.containsChar (' ');
    if (wrap && font.getHeight() * 2 > area.getHeight())
        font.setHeight (area.getHeight() * .48f);
    g.setFont (font);
    g.setColour (ink.withMultipliedAlpha (isEnabled() ? 1.0f : .56f));
    g.drawFittedText (text, area, themePalette ? juce::Justification::centredLeft : juce::Justification::centred,
                      wrap ? 2 : 1, .45f);
}

class WelcomePanel::Tile final : public y2k::ui::NavigationControl<juce::Button>
{
public:
    Tile (PinkXP::SkinId id, int sub, const char* name)
        : NavigationControl (name), skin (id), variant (sub), title (name)
    {
        setComponentID ("style-" + juce::String (menu::choiceId (skin, variant)));
    }

    explicit Tile (const PinkXP::Theme& colour)
        : NavigationControl (colour.displayName), palette (&colour), title (colour.displayName)
    {
        setComponentID ("colour-" + juce::String ((int) colour.id));
    }

    void syncColour()
    {
        if (palette != nullptr)
            setToggleState (menu::fixedPaletteSelected (palette->id), juce::dontSendNotification);
    }

    void translate()
    {
        setName (y2k::tr (title));
        setTitle (getName());
        setTooltip (getName());
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setWantsKeyboardFocus (true);
    }

    void paintButton (juce::Graphics& g, bool hover, bool down) override
    {
        const auto bounds = getLocalBounds();
        const bool selected = palette != nullptr
            ? menu::fixedPaletteSelected (palette->id)
            : skin == PinkXP::getCurrentSkin() && variant == PinkXP::getSkinVariant (skin);
        const auto accent = PinkXP::sel.contrasting (PinkXP::face, .42f);
        const auto rim = selected ? accent : hover || showingNavigationFocus()
                                            ? PinkXP::ink : PinkXP::ink.withAlpha (.36f);
        g.setColour (rim);
        if (PinkXP::Millennium::enabled())
        {
            PinkXP::Millennium::drawFrame (g, bounds, PinkXP::face, selected ? PinkXP::Millennium::Relief::pressed
                                                                               : PinkXP::Millennium::Relief::raised);
            if (hover || showingNavigationFocus() || selected)
            {
                const auto ring = PinkXP::Millennium::frameOutline (bounds, 2.5f);
                if (ring.isEmpty()) g.drawRect (bounds.reduced (2), 1);
                else                g.strokePath (ring, juce::PathStrokeType (1.f));
            }
        }
        else
            g.drawRect (bounds, selected ? 2 : 1);
        auto r = bounds.reduced (3);
        if (const auto path = PinkXP::Millennium::frameOutline (bounds, 3.f); ! path.isEmpty())
            g.reduceClipRegion (path);
        if (palette != nullptr)
        {
            if (PinkXP::Millennium::enabled())
                return PinkXP::Millennium::drawSwatch (g, r, palette->swatch, selected, hover || showingNavigationFocus());
            g.setColour (palette->swatch);
            g.fillRect (r);
            if (selected)
                y2k::ui::paletteSelection::mark (g, r, palette->swatch);
            return;
        }
        auto caption = r.removeFromBottom (juce::jmin (PinkXP::ui (23), r.getHeight() / 3));
        g.setOpacity (1.f);
        y2k::ui::drawStyleThumbnail (g, r, skin, variant);
        g.setColour (selected ? PinkXP::sel : PinkXP::ink.withAlpha (down ? .22f : hover ? .15f : .055f));
        g.fillRect (caption);
        const auto ink = selected ? PinkXP::selInk : PinkXP::ink;
        if (selected && PinkXP::Millennium::enabled())
            y2k::ui::devicePanel::glyph (g, caption.removeFromRight (juce::jmin (16, caption.getWidth() / 6)),
                                         PinkXP::Millennium::Glyph::tick, ink, y2k::ui::devicePanel::detail (PinkXP::sel));
        else if (selected)
        {
            const auto mark = caption.removeFromRight (juce::jmin (16, caption.getWidth() / 6)).toFloat();
            const auto c = mark.getCentre();
            g.setColour (ink);
            g.drawLine (c.x - 4, c.y, c.x - 1, c.y + 3, 1.8f);
            g.drawLine (c.x - 1, c.y + 3, c.x + 4, c.y - 4, 1.8f);
        }
        const auto text = getName();
        caption = caption.reduced (3, 0);
        auto font = PinkXP::SymbolGlyphs::buttonFont (text, 9.5f, juce::Font::bold);
        const auto width = juce::GlyphArrangement::getStringWidth (font, text);
        const bool wrap = width * .68f > (float) caption.getWidth() && text.containsChar (' ');
        if (wrap && font.getHeight() * 2 > caption.getHeight()) font.setHeight (caption.getHeight() * .48f);
        g.setFont (font);
        g.setColour (ink);
        g.drawFittedText (text, caption, juce::Justification::centred, wrap ? 2 : 1, .48f);
    }
private:
    PinkXP::SkinId skin = PinkXP::SkinId::pixelClassic;
    int variant = 0;
    const PinkXP::Theme* palette = nullptr;
    juce::String title;
};

WelcomePanel::WelcomePanel (ModuleWorkspace& ws, AnalyserHub& analyser, bool onboarding, Page initial, Actions callbacks)
    : workspace (&ws), hub (analyser), setup (onboarding), page (initial), actions (std::move (callbacks))
{
    setOpaque (false); // Keep the peer alpha-capable during live style previews.
    setWantsKeyboardFocus (true);
    setLookAndFeel (&getPinkXPLookAndFeel());
    setComponentID ("welcome-panel");
    getProperties().set ("toy.optOut", true);
    auto button = [this] (juce::Button& control, const char* id, std::function<void()> callback)
    {
        addChildComponent (control);
        control.setComponentID (id);
        control.onClick = std::move (callback);
    };
    button (file, "welcome-winamp", [this] { openFile(); });
    button (source, "welcome-mic", [this] { selectInput (micId); });
    button (output, "welcome-system", [this] { selectInput (systemId); });
    button (back, "welcome-back", [this] { setPage (Page::input); });
    button (next, "welcome-next", [this] { advance(); });
    next.advancesSetup = setup;
    next.setWantsKeyboardFocus (true);
    button (skip, "welcome-skip", [this] { finish (false); });
    button (closeButton, "welcome-close", [this] { finish (false); });
    closeButton.setWantsKeyboardFocus (true);
    button (resetButton, "welcome-restore", [this]
    {
        if (workspace != nullptr) workspace->selectVisualStyle (menu::restoreStyleItem);
        syncButtons();
    });
    button (match, "welcome-match", [this]
    {
        if (workspace != nullptr) workspace->previewVisualStyle (menu::matchColoursItem);
        syncButtons();
    });
    button (more, "welcome-more", [this]
    {
        if (workspace != nullptr) workspace->showStyleOptions (more);
    });
    for (const auto& family : PinkXP::getAllSkins())
    {
        const bool variants = family.id == PinkXP::SkinId::pinkXP || family.id == PinkXP::SkinId::chrome;
        for (int v = 0; v < (variants ? 2 : 1); ++v)
        {
            auto* style = styles.add (new Tile (family.id, v, variants ? menu::variantName (family.id, v) : family.displayName));
            addChildComponent (style);
            style->onClick = [this, id = menu::choiceId (family.id, v)]
            {
                if (workspace != nullptr) workspace->previewVisualStyle (id);
                syncButtons();
            };
        }
    }
    for (const auto& theme : PinkXP::getAllThemes())
    {
        auto* colour = colours.add (new Tile (theme));
        addChildComponent (colour);
        colour->onClick = [this, id = theme.id]
        {
            if (workspace != nullptr) workspace->previewVisualPalette (id);
            syncButtons();
        };
    }
    addAndMakeVisible (language);
    language.setVisible (setup);
    language.onLanguageSelected = [this] (const juce::String&) { refresh(); };
    tips = std::make_unique<Y2KTooltipWindow> (this);
    tips->setMillisecondsBeforeTipAppears (450);
    setPage (page);
}

WelcomePanel::~WelcomePanel()
{
    stopTimer();
    if (! setup)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
        if (! closing && isOnDesktop() && workspace != nullptr) workspace->finishVisualPreview();
    }
    chooser.reset();
    restoreOwnerPin();
    tips.reset();
    probe.reset();
    setLookAndFeel (nullptr);
    if (isOnDesktop()) removeFromDesktop();
}

void WelcomePanel::show()
{
    if (! isOnDesktop())
    {
        if (! setup) juce::Desktop::getInstance().addGlobalMouseListener (this);
        followAnchor (true);
        setAlwaysOnTop (true);
        addToDesktop (0);
       #if JUCE_WINDOWS
        if (auto* peer = getPeer(); peer != nullptr && peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
       #endif
    }
    followAnchor (true);
    setVisible (true);
    toFront (true);
    grabKeyboardFocus();
}

void WelcomePanel::setPage (Page target)
{
    page = setup ? target : Page::styles;
    const bool audio = page == Page::input;
    if (audio)
        probe = std::make_unique<WelcomeInput> (hub);
    else
        probe.reset();
    resetProbe();
    for (auto* tile : styles) tile->setVisible (! audio);
    for (auto* tile : colours) tile->setVisible (! audio);
    match.setVisible (! audio);
    more.setVisible (setup && ! audio);
    resetButton.setVisible (! audio);
    back.setVisible (setup && ! audio);
    file.setVisible (audio && (bool) actions.playFile);
    source.setVisible (audio && (bool) actions.selectInput);
    output.setVisible (audio && (bool) actions.selectInput);
    next.setVisible (true);
    closeButton.setVisible (true);
    skip.setVisible (audio);
    refresh();
    startTimerHz (audio ? 24 : 8);
}

void WelcomePanel::refresh()
{
    tips->hideTip();
    language.syncFromCurrentLanguage();
    closeButton.setTooltip (y2k::tr ("Close"));
    closeButton.setTitle (y2k::tr ("Close"));
    const bool demo = ! trackRejected && actions.bundledTrack.existsAsFile();
    file.setButtonText (demo ? y2k::tr ("Play the demo track in Winamp")
                             : y2k::tr ("Choose a local file and play it in Winamp"));
    file.setTooltip (demo ? actions.bundledTrack.getFileNameWithoutExtension() : file.getButtonText());
    source.setButtonText (y2k::tr ("Use microphone"));
    output.setButtonText (y2k::tr ("Use system output"));
    match.setButtonText (y2k::tr ("Theme palette"));
    more.setButtonText (y2k::tr ("Backdrop Mode"));
    resetButton.setButtonText (y2k::tr ("Restore style and colors"));
    skip.setButtonText (y2k::tr ("Skip setup"));
    back.setButtonText (y2k::tr ("Back"));
    next.setButtonText (page == Page::input ? y2k::tr ("Try styles") :
                        setup ? y2k::tr ("Choose a scene") : y2k::tr ("Finish setup"));
    for (auto* tile : styles) tile->translate();
    for (auto* tile : colours) tile->translate();
    followAnchor (true);
    resized();
    syncButtons();
}

void WelcomePanel::syncButtons()
{
    match.setToggleState (menu::themePaletteSelected(), juce::dontSendNotification);
    for (auto* tile : colours) tile->syncColour();
    resetButton.setEnabled (workspace != nullptr && workspace->canRestoreVisualStyle());
    const auto id = workspace != nullptr ? workspace->getSelectedAudioSourceId() : juce::String{};
    source.setToggleState (id == micId, juce::dontSendNotification);
    output.setToggleState (id == systemId, juce::dontSendNotification);
    repaint();
}

WelcomePanel::Rect WelcomePanel::desiredBounds (Rect anchor, Rect area) const
{
    area = area.reduced (6);
    const bool audio = page == Page::input;
    const int width = juce::jmin (area.getWidth(), audio ? unit (590) :
        juce::jlimit (unit (550), unit (1152), anchor.getWidth() - unit (12)));
    const int logical = juce::roundToInt ((float) width / zoom);
    const int columns = columnsFor (logical);
    const int rows = (styles.size() + columns - 1) / columns;
    const bool split = logical < 1080;
    const int height = juce::jmin (area.getHeight(), unit (audio ? 418 : 48 + 90 * rows + (split ? 86 : 46)));
    Rect result (0, 0, width, height);
    result.setCentre (anchor.getCentre());
    if (! audio)
    {
        const int bottom = anchor.getBottom() - (workspace ? workspace->getToolbarHeightPx() : unit (ModuleWorkspace::toolbarHeight));
        const bool fromTitle = ! setup && actions.fromTitle && workspace && ! workspace->isPluginHostMode();
        result.setY (fromTitle ? anchor.getY() + unit (3) : bottom - height);
        // A docked meter strip must stay visible even if shorter than this picker.
        if (anchor.getHeight() < height + unit (135))
        {
            const bool below = area.getBottom() - anchor.getBottom() >= height
                            || area.getBottom() - anchor.getBottom() > anchor.getY() - area.getY();
            result.setY (below ? anchor.getBottom() + 2 : anchor.getY() - height - 2);
        }
    }
    return result.constrainedWithin (area);
}

void WelcomePanel::followAnchor (bool force)
{
    if (workspace == nullptr) return;
    auto anchor = workspace->getScreenBounds();
    if (anchor.isEmpty()) return;
    const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
    if (! force && anchor == previousAnchor && ! previousArea.isEmpty()
        && (juce::uint32) (nowMs - lastMonitorPollMs) < 500u)
        return;
    lastMonitorPollMs = nowMs;
    const auto monitor = y2k::ui::popup_guard::resolveAnchor (workspace.getComponent(), anchor);
    const auto area = monitor.logicalWorkArea;
    if (area.isEmpty()) return;
    if (! force && anchor == previousAnchor && area == previousArea) return;
    previousAnchor = anchor;
    previousArea = area;
    zoom = juce::jmin (PinkXP::ui (100) / 100.0f, (area.getHeight() - 16) / 425.0f,
                       (area.getWidth() - 16) / 550.0f);
    zoom = juce::jmax (0.6f, zoom);
    y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, monitor);
    const auto bounds = desiredBounds (anchor, area);
    setBounds (bounds);
    if (isOnDesktop())
    {
        // A move to a different DPI can synchronously replace the requested bounds.
        if (getBounds() != bounds)
            setBounds (bounds);
        y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*this, &monitor, 4);
        if (! setup && ! closing && workspace != nullptr) workspace->setQuickStylePicker (*this);
    }
}

void WelcomePanel::resized()
{
    auto b = getLocalBounds().reduced (2);
    // Welcome can shrink below the global UI scale on a small monitor.
    auto header = b.removeFromTop (unit (PinkXP::kMeterTitleHeightPx));
    const int side = unit (PinkXP::kDefaultTitleBarCloseSizePx);
    closeButton.setBounds (header.withSizeKeepingCentre (side, side).withRightX (header.getRight() - unit (6)));
    language.setBounds (header.withRight (closeButton.getX() - unit (6)).removeFromRight (unit (106))
                              .withY (closeButton.getY()).withHeight (side));
    const bool audio = page == Page::input;
    b = b.reduced (unit (audio ? 21 : 11), unit (audio ? 13 : 6));
    const int gap = unit (6);
    if (audio)
    {
        progress = b.removeFromTop (unit (28));
        b.removeFromTop (unit (8));
        heading = b.removeFromTop (unit (70));
        meter = b.removeFromTop (unit (83));
        tip = b.removeFromTop (unit (29));
        file.setBounds (b.removeFromTop (unit (33)));
        b.removeFromTop (gap);
        auto devices = b.removeFromTop (unit (33));
        const auto half = devices.getWidth() / 2;
        output.setBounds (devices.removeFromLeft (half - gap / 2));
        source.setBounds (devices.withTrimmedLeft (gap / 2));
        auto nav = b.removeFromBottom (unit (33));
        skip.setBounds (nav.removeFromLeft (nav.getWidth() / 3));
        next.setBounds (nav.removeFromRight (nav.getWidth() / 2));
        return;
    }
    const auto logical = juce::roundToInt ((float) getWidth() / zoom);
    const int cols = columnsFor (logical);
    const int rows = (styles.size() + cols - 1) / cols;
    const bool split = logical < 1080;
    auto nav = b.removeFromBottom (unit (34));
    auto swatches = split ? b.removeFromBottom (unit (40)) : nav.removeFromLeft (nav.getWidth() * 48 / 100);
    swatches = swatches.reduced (0, unit (4));
    const int swatchW = juce::jmax (unit (14), juce::jmin (unit (26), (swatches.getWidth() - unit (186)) / colours.size()));
    for (auto* c : colours) c->setBounds (swatches.removeFromLeft (swatchW).reduced (0, 1));
    match.setBounds (swatches.withTrimmedLeft (gap));
    const int navWidth = nav.getWidth();
    next.setBounds (nav.removeFromRight (navWidth * (setup ? 25 : 36) / 100));
    nav.removeFromRight (gap);
    resetButton.setBounds (nav.removeFromRight (setup ? navWidth * 32 / 100 : nav.getWidth()));
    nav.removeFromRight (gap);
    if (setup)
    {
        back.setBounds (nav.removeFromLeft (navWidth * 13 / 100));
        nav.removeFromLeft (gap);
    }
    more.setBounds (nav);
    b.removeFromBottom (gap);
    for (int i = 0; i < styles.size(); ++i)
    {
        const int row = i / cols;
        const int col = i % cols;
        const int total = juce::jmin (cols, styles.size() - row * cols);
        const int x = b.getX() + (b.getWidth() + gap) * col / total;
        const int y = b.getY() + (b.getHeight() + gap) * row / rows;
        styles[i]->setBounds (x, y, (b.getWidth() + gap) / total - gap,
                             (b.getHeight() + gap) / rows - gap);
    }
}

void WelcomePanel::paint (juce::Graphics& g)
{
    y2k::ui::popup::drawFrame (g, getLocalBounds());
    juce::Graphics::ScopedSaveState clip (g);
    if (PinkXP::Liquid::enabled()) PinkXP::Liquid::clipPopupInterior (g, getLocalBounds());
    auto bar = getLocalBounds().reduced (2).removeFromTop (unit (PinkXP::kMeterTitleHeightPx));
    if (g.clipRegionIntersects (bar.expanded (2)))
    {
        auto title = y2k::tr ("Y2K METER // QUICK SETUP");
        if (page == Page::styles)
        {
            const auto names = y2k::trf ("Style: {0}", menu::currentName()) + "    /    " + menu::activePaletteLabel();
            const juce::String prefix = setup ? "02 / 03    " : "";
            title = prefix + names;
            const int available = (setup ? language.getX() : closeButton.getX()) - unit (52);
            if (juce::GlyphArrangement::getStringWidth (PinkXP::captionFont (title, 10.5f), title) > available)
                title = prefix + y2k::tr ("Style and palette");
        }
        y2k::ui::popup::drawTitle (g, bar, title, 10.5f, setup ? language.getX() : 0);
    }
    if (page != Page::input) return;
    if (g.clipRegionIntersects (progress.expanded (2)))
    {
        int index = 0;
        for (const auto& text : { y2k::tr ("Sound"), y2k::tr ("Style and palette"), y2k::tr ("Scene") })
        {
            auto slot = progress.withWidth (progress.getWidth() / 3 - unit (6))
                .translated (progress.getWidth() * index / 3, 0);
            g.setColour (index == 0 ? PinkXP::sel : PinkXP::ink.withAlpha (.25f));
            if (PinkXP::Millennium::enabled() && index == 0)
                y2k::ui::devicePanel::rule (g, slot.removeFromBottom (unit (3)).expanded (0, 1), PinkXP::face);
            else
                g.fillRect (slot.removeFromBottom (unit (3)));
            label (g, "0" + juce::String (index + 1) + "   " + text, slot, 10.f, PinkXP::ink);
            ++index;
        }
    }
    if (g.clipRegionIntersects (heading.expanded (2)))
    {
        auto body = heading;
        const bool microphone = lastSource == micId;
        label (g, microphone ? y2k::tr ("Microphone") : y2k::tr ("Play something first"),
               body.removeFromTop (unit (32)), 18.f, PinkXP::ink);
        label (g, microphone ? y2k::tr ("Speak into your microphone to test the input.")
                              : y2k::tr ("Play a song or video in your usual player. Watch the meters below."),
               body, 10.f, PinkXP::ink, juce::Justification::centredLeft, 2);
    }
    const bool showTip = failed || (! levels.audible && juce::Time::getMillisecondCounterHiRes() - waitingSince > 4000.0);
    const bool paintMeter = g.clipRegionIntersects (meter.expanded (2));
    const bool paintTip   = g.clipRegionIntersects (tip.expanded (2));
    if (paintMeter)
        drawMeter (g);
    if (showTip && paintTip)
        label (g, failed ? y2k::tr ("Unable to play this file. Try another one.")
                         : y2k::tr ("No sound yet? Try another source or continue."),
               tip, 9.5f, PinkXP::ink);
    if (paintMeter && paintTip)
    {
        lastPaintedLitL    = juce::roundToInt (44 * levels.left);
        lastPaintedLitR    = juce::roundToInt (44 * levels.right);
        lastPaintedAudible = levels.audible;
        lastPaintedShowTip = showTip;
        lastPaintedFailed  = failed;
        lastPaintedSource  = lastSource;
        lastPaintedAppGen  = PinkXP::getAppearanceGeneration();
        lastPaintedFontGen = PinkXP::getFontGeneration();
        lastPaintedLangGen = y2k::i18n::getGeneration();
    }
}

void WelcomePanel::drawMeter (juce::Graphics& g)
{
    // Use the same meter base and peak zone as the instruments. The title-bar
    // accent can be a completely different colour in a custom palette.
    const auto surface = PinkXP::content;
    const auto text = PinkXP::readableInkOn (surface);
    const auto signal = y2k::palette::meterPrimaryOn (surface, 3.5f);
    const auto peak = PinkXP::Craft::readableAccentOn (
        y2k::palette::levelMeterZoneColour (y2k::palette::PaletteId::theme, 0.f, false), surface, 3.5f);
    const auto idle = surface.interpolatedWith (signal, .18f);
    g.setColour (surface);
    g.fillRect (meter);
    g.setColour (text.withAlpha (.2f));
    if (PinkXP::Millennium::enabled())
        PinkXP::Millennium::drawFrame (g, meter, surface, PinkXP::Millennium::Relief::recessed);
    else
        g.drawRect (meter);
    auto r = meter.reduced (unit (13), unit (8));
    auto status = r.removeFromTop (unit (24));
    auto device = status.removeFromRight (status.getWidth() * 42 / 100);
    auto name = lastSource == micId ? y2k::tr ("Microphone")
        : lastSource.startsWith ("app:") ? lastSource.substring (4) :
          lastSource == systemId ? y2k::tr ("System output") : y2k::tr ("Audio input");
    label (g, name, device, 10.f, text, juce::Justification::centredRight);
    label (g, levels.audible ? y2k::tr ("Sound detected") : y2k::tr ("Waiting for sound"), status, 11.f,
           levels.audible ? y2k::palette::meterPrimaryOn (surface, 4.5f) : text);
    const int h = r.getHeight() / 2;
    for (int row = 0; row < 2; ++row)
    {
        auto line = r.removeFromTop (h);
        label (g, row == 0 ? "L" : "R", line.removeFromLeft (unit (19)), 10.f, text);
        const float value = row == 0 ? levels.left : levels.right;
        constexpr int n = 44;
        const int lit = juce::roundToInt (n * value);
        for (int i = 0; i < n; ++i)
        {
            const int x = line.getX() + line.getWidth() * i / n;
            const int end = line.getX() + line.getWidth() * (i + 1) / n;
            const Rect cell { x, line.getY() + unit (3), juce::jmax (1, end - x - unit (2)), h - unit (6) };
            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawCell (g, cell, i < lit ? (i >= n - 2 ? peak : signal) : idle, true);
            else if (i < lit)
                PinkXP::Craft::drawMeterCell (g, cell, i >= n - 2 ? peak : signal, true);
            else
            {
                g.setColour (idle);
                g.fillRect (cell);
            }
        }
    }
}

void WelcomePanel::resetProbe()
{
    lastSource = workspace != nullptr ? workspace->getSelectedAudioSourceId() : juce::String{};
    levels = {};
    failed = false;
    waitingSince = juce::Time::getMillisecondCounterHiRes();
    if (probe != nullptr) probe->reset();
}

void WelcomePanel::timerCallback()
{
    if (workspace == nullptr || closing) return;
    if (isOnDesktop() && chooser == nullptr && workspace->getPeer() != nullptr)
    {
        const bool showing = workspace->isShowing() && ! workspace->getPeer()->isMinimised();
        if (showing != isVisible()) setVisible (showing);
        if (! showing) return;
    }
    followAnchor (false);
    if (probe != nullptr)
    {
        if (lastSource != workspace->getSelectedAudioSourceId())
        {
            resetProbe();
            syncButtons();
        }
        const auto now = juce::Time::getMillisecondCounterHiRes();
        levels = probe->poll (now);
        if (levels.audible) waitingSince = now;
        const int  litL    = juce::roundToInt (44 * levels.left);
        const int  litR    = juce::roundToInt (44 * levels.right);
        const bool showTip = failed || (! levels.audible && now - waitingSince > 4000.0);
        const auto appGen  = PinkXP::getAppearanceGeneration();
        const auto fontGen = PinkXP::getFontGeneration();
        const auto langGen = y2k::i18n::getGeneration();
        if (litL != lastPaintedLitL || litR != lastPaintedLitR
            || levels.audible != lastPaintedAudible || showTip != lastPaintedShowTip
            || failed != lastPaintedFailed || lastSource != lastPaintedSource
            || appGen != lastPaintedAppGen || fontGen != lastPaintedFontGen
            || langGen != lastPaintedLangGen)
        {
            repaint (meter.getUnion (tip));
        }
    }
    else if (match.getToggleState() != menu::themePaletteSelected()
             || resetButton.isEnabled() != workspace->canRestoreVisualStyle())
        syncButtons();
}

void WelcomePanel::selectInput (const juce::String& id)
{
    if (closing || ! actions.selectInput) return;
    juce::Component::SafePointer<WelcomePanel> self (this);
    juce::MessageManager::callAsync ([self, id]
    {
        if (self == nullptr || self->closing || self->page != Page::input) return;
        auto select = self->actions.selectInput;
        select (id);
        if (self == nullptr) return;
        self->resetProbe();
        self->syncButtons();
    });
}

void WelcomePanel::restoreOwnerPin()
{
    if (loweredOwner != nullptr) loweredOwner->setAlwaysOnTop (true);
    loweredOwner = nullptr;
}

void WelcomePanel::playSelection (const juce::File& selected)
{
    juce::Component::SafePointer<WelcomePanel> self (this);
    auto play = actions.playFile;
    const bool ok = play (selected);
    if (self == nullptr) return;
    resetProbe();
    failed = ! ok;
    if (! ok && selected == actions.bundledTrack)
    {
        trackRejected = true;
        refresh();
    }
    if (isOnDesktop()) toFront (true);
    syncButtons();
}

void WelcomePanel::openFile()
{
    if (chooser != nullptr || ! actions.playFile || closing) return;
    if (! trackRejected && actions.bundledTrack.existsAsFile())
    {
        playSelection (actions.bundledTrack);
        return;
    }
    chooser = std::make_unique<juce::FileChooser> (y2k::tr ("Choose a local file and play it in Winamp"),
                                                   juce::File(), WinampModule::getWelcomeAudioWildcard());
    setAlwaysOnTop (false);
    if (workspace != nullptr)
        if (auto* owner = workspace->getTopLevelComponent(); owner != nullptr && owner->isAlwaysOnTop())
        {
            loweredOwner = owner;
            owner->setAlwaysOnTop (false);
        }
    setEnabled (false);
    juce::Component::SafePointer<WelcomePanel> self (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [self] (const juce::FileChooser& result)
        {
            const auto chosen = result.getResult();
            juce::MessageManager::callAsync ([self, chosen]
            {
                if (self == nullptr || self->closing) return;
                self->chooser.reset();
                self->restoreOwnerPin();
                self->setEnabled (true);
                self->setAlwaysOnTop (true);
                if (chosen != juce::File() && self->page == Page::input)
                {
                    self->playSelection (chosen);
                    return;
                }
                self->toFront (true);
                self->syncButtons();
            });
        });
}

void WelcomePanel::advance()
{
    if (page == Page::input) setPage (Page::styles);
    else finish (setup);
}

void WelcomePanel::finish (bool goToScene)
{
    if (closing || chooser != nullptr) return;
    closing = true;
    stopTimer();
    probe.reset();
    setVisible (false);
    if (! setup && workspace != nullptr) workspace->finishVisualPreview();
    // The owner destroys this window in its deferred completion handler.
    if (auto cb = goToScene ? actions.chooseScene : actions.close) cb();
}

void WelcomePanel::userTriedToCloseWindow() { finish (false); }

void WelcomePanel::mouseDown (const juce::MouseEvent& e)
{
    if (! setup && ! closing && isVisible() && e.eventComponent != this
        && ! isParentOf (e.eventComponent) && ! getScreenBounds().contains (e.getScreenPosition()))
    {
        // The live restore controls belong to the same interaction, even
        // though their owner is the workspace behind this desktop window.
        if (workspace != nullptr && workspace->canRestoreVisualStyle()
            && workspace->visiblePresetBannerBounds().contains (workspace->getLocalPoint (nullptr, e.getScreenPosition())))
            return;
        finish (false);
    }
}

bool WelcomePanel::keyPressed (const juce::KeyPress& key)
{
    if (closing || chooser != nullptr) return false;
    if (key == juce::KeyPress::escapeKey) { finish (false); return true; }
    if (key == juce::KeyPress::returnKey) { advance(); return true; }
    if (page != Page::styles) return false;
    if (setup && key == juce::KeyPress::backspaceKey) { setPage (Page::input); return true; }
    const auto code = key.getKeyCode();
    int i = code >= '1' && code <= '9' ? code - '1' : -1;
    if (key == juce::KeyPress::leftKey || key == juce::KeyPress::rightKey)
    {
        const auto& order = menu::browseOrder();
        const auto current = std::find (order.begin(), order.end(), menu::currentChoice());
        const int n = styles.size();
        i = ((int) (current - order.begin()) + n + (key == juce::KeyPress::leftKey ? -1 : 1)) % n;
    }
    if (i < 0 || i >= styles.size()) return false;
    if (auto cb = styles[i]->onClick) cb();
    return true;
}
}
