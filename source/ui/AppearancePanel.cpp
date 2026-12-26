#include "source/ui/AppearancePanel.h"
#include "source/ui/AppearanceLayout.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/Paper.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/StyleThumbnail.h"

namespace
{
    using PinkXP::ui;
    namespace menu = y2k::ui::skinMenu;
    namespace guard = y2k::ui::popup_guard;
    namespace arrangement = y2k::appearance;
    using arrangement::Arrangement;
    using arrangement::Block;
    using arrangement::Layout;
    using Area = juce::Rectangle<int>;
    using Skin = PinkXP::SkinId;

    void label (juce::Graphics& g, const juce::String& text, Area r, juce::Colour colour,
                float size, int align = juce::Justification::centred, int lines = 1)
    {
        if (r.isEmpty() || text.isEmpty()) return;
        auto font = PinkXP::SymbolGlyphs::buttonFont (text, size, juce::Font::bold);
        g.setFont (PinkXP::fitFontToHeight (font, (float) r.getHeight() - 1.f));
        g.setColour (colour);
        g.drawFittedText (text, r, align, lines, .61f);
    }

    void tick (juce::Graphics& g, Area r, juce::Colour ink)
    {
        const auto c = r.toFloat().getCentre();
        const float d = juce::jmin (r.getHeight(), r.getWidth()) * .30f;
        g.setColour (ink);
        g.drawLine (c.x - d, c.y, c.x - .28f * d, c.y + d * .72f, 1.8f);
        g.drawLine (c.x - d * .28f, c.y + d * .72f, c.x + d, c.y - d * .86f, 1.8f);
    }

    // The colour cards use each preset's real paper, accent and ink. A single
    // colour chip would make several similarly hued light/dark palettes identical.
    void swatch (juce::Graphics& g, Area r, const PinkXP::Theme& theme)
    {
        g.setColour (theme.face);
        g.fillRect (r);
        g.setColour (theme.swatch);
        g.fillRect (r.removeFromLeft (r.getWidth() / 2));
        g.setColour (theme.sel);
        g.fillRect (r.removeFromRight (r.getWidth() / 2));
        g.setColour (theme.ink);
        g.fillRect (r.removeFromBottom (r.getHeight() / 3));
    }

    class Card final : public juce::Button
    {
    public:
        explicit Card (juce::String key) : juce::Button (key), textKey (std::move (key)) {}
        juce::String textKey;
        Skin skin = Skin::pixelClassic;
        int variant = 0;
        const PinkXP::Theme* palette = nullptr;
        Arrangement kind = Arrangement::original;
        Area canvas;
        Layout boxes;
        Block reason = Block::none;

        void drawPlan (juce::Graphics& g, Area r)
        {
            const auto paper = PinkXP::content;
            g.setColour (paper);
            g.fillRect (r);
            if (canvas.isEmpty() || boxes.empty())
            {
                const auto c = r.getCentre();
                g.setColour (PinkXP::readableInkOn (paper).withAlpha (.55f));
                g.fillRect (c.x - ui (9), c.y, ui (18), 2);
                return;
            }
            r = r.reduced (ui (5));
            const auto edge = PinkXP::readableInkOn (paper);
            const auto accent = PinkXP::Craft::readableAccentOn (PinkXP::sel, paper, 3.0f);
            const auto largest = std::max_element (boxes.begin(), boxes.end(), [] (Area a, Area b)
            {
                return a.getWidth() * a.getHeight() < b.getWidth() * b.getHeight();
            });
            for (auto& box : boxes)
            {
                const auto f = box.getIntersection (canvas).toFloat().translated ((float) -canvas.getX(), (float) -canvas.getY())
                                  .transformedBy (juce::AffineTransform::scale ((float) r.getWidth() / canvas.getWidth(),
                                                                               (float) r.getHeight() / canvas.getHeight()));
                const auto cell = f.toNearestIntEdges().translated (r.getX(), r.getY());
                if (cell.isEmpty()) continue;
                const bool mainCell = kind != Arrangement::grid && box == *largest;
                const auto fill = paper.interpolatedWith (accent, mainCell ? .58f : .19f);
                g.setColour (fill);
                g.fillRect (cell);
                g.setColour (mainCell ? accent : edge.withAlpha (.58f));
                g.drawRect (cell);
                if (cell.getHeight() > ui (7) && cell.getWidth() > ui (5))
                {
                    g.setColour (accent);
                    g.fillRect (cell.reduced (1).withHeight (ui (3)));
                }
            }
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const bool selected = getToggleState();
            const auto rim = selected ? PinkXP::sel.contrasting (PinkXP::face, .46f)
                                      : PinkXP::ink.withAlpha (over ? 1.f : .33f);
            auto area = getLocalBounds();
            g.setColour (rim);
            g.drawRect (area, selected ? 2 : 1);
            auto r = area.reduced (3);
            auto caption = r.removeFromBottom (juce::jmin (ui (22), r.getHeight() / 2));
            g.setOpacity (1.f);
            if (palette) swatch (g, r, *palette);
            else if (kind != Arrangement::original) drawPlan (g, r);
            else y2k::ui::drawStyleThumbnail (g, r, skin, variant);
            const auto field = selected ? PinkXP::sel : PinkXP::face.interpolatedWith (PinkXP::ink, down ? .2f : over ? .14f : .05f);
            const auto ink = PinkXP::readableInkOn (field);
            g.setColour (field);
            g.fillRect (caption);
            if (selected) tick (g, caption.removeFromRight (ui (16)), ink);
            label (g, getName(), caption.reduced (ui (3), 0), ink, 10.f);
            if (! isEnabled())
            {
                g.setColour (PinkXP::face.withAlpha (.52f));
                g.fillRect (area);
            }
            if (hasKeyboardFocus (true))
            {
                g.setColour (PinkXP::ink);
                g.drawRect (area.reduced (2));
            }
        }
    };

    class Action final : public juce::TextButton
    {
    public:
        bool primary = false, check = false;
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            auto r = getLocalBounds();
            const bool active = primary || (getToggleState() && ! check);
            auto colour = PinkXP::ink;
            if (check)
            {
                auto box = r.removeFromLeft (ui (19)).withSizeKeepingCentre (ui (15), ui (15));
                g.setColour (colour);
                g.drawRect (box);
                if (getToggleState()) tick (g, box, colour);
                r.removeFromLeft (ui (3));
            }
            else if (active)
            {
                const auto field = PinkXP::sel.interpolatedWith (PinkXP::selInk, down ? .22f : over ? .12f : .0f);
                using namespace PinkXP;
                if (PinkXP::Desktop::enabled())
                    PinkXP::Desktop::drawControl (g, r, field, down, over, hasKeyboardFocus (false));
                else if (Liquid::enabled())
                    Liquid::drawControl (g, r, field, down, over);
                else if (Paper::enabled())
                    Paper::drawControl (g, r, field, down, over);
                else
                    Craft::drawControlChrome (g, r, field, down ? ControlState::pressed
                                                          : over ? ControlState::hover : ControlState::normal);
                colour = PinkXP::readableInkOn (field);
            }
            else
            {
                getLookAndFeel().drawButtonBackground (g, *this, PinkXP::btnFace, over, down);
                colour = PinkXP::readableInkOn (PinkXP::btnFace);
            }
            label (g, getButtonText(), r.reduced (ui (4), 2), colour.withMultipliedAlpha (isEnabled() ? 1.f : .45f),
                   check ? 10.f : 11.f, check ? juce::Justification::centredLeft : juce::Justification::centred);
            if ((hasKeyboardFocus (true) && ! active) || (check && over))
            {
                g.setColour (colour.withAlpha (.72f));
                auto focus = getLocalBounds().reduced (3);
                if (PinkXP::Liquid::enabled() && ! check)
                    g.drawRoundedRectangle (focus.toFloat(), focus.getHeight() * .5f, 1.f);
                else g.drawRect (focus);
            }
        }
    };
}

class AppearancePanel::Form final : public juce::Component
{
public:
    enum Page { styles, colours, layout };
    Form (AppearancePanel& panel, ModuleWorkspace& ws) : owner (panel), workspace (&ws)
    {
        auto add = [this] (juce::Button& b, const juce::String& id, std::function<void()> action)
        {
            b.setComponentID ("appearance-" + id);
            b.setWantsKeyboardFocus (true);
            b.setMouseCursor (juce::MouseCursor::PointingHandCursor);
            b.onClick = std::move (action);
            addAndMakeVisible (b);
        };
        add (close, "close", [this] { owner.dismiss(); });
        for (int i = 0; i < 3; ++i)
            add (tabs[i], "page-" + juce::String (i), [this, i] { selectPage ((Page) i); });
        for (const auto& family : PinkXP::getAllSkins())
        {
            const bool pair = family.id == Skin::pinkXP || family.id == Skin::chrome;
            for (int v = 0; v < (pair ? 2 : 1); ++v)
            {
                auto* c = cards[styles].add (new Card (pair ? menu::variantName (family.id, v) : family.displayName));
                c->skin = family.id;
                c->variant = v;
                const auto choice = menu::choiceId (family.id, v);
                add (*c, "style-" + juce::String (choice), [this, choice]
                {
                    if (workspace) workspace->previewVisualStyle (choice);
                    update();
                });
            }
        }
        for (const auto& colour : PinkXP::getAllThemes())
        {
            auto* c = cards[colours].add (new Card (colour.displayName));
            c->palette = &colour;
            add (*c, "colour-" + juce::String ((int) colour.id), [this, id = colour.id]
            {
                if (workspace) workspace->previewVisualPalette (id);
                update();
            });
        }
        const char* plans[] { "Even grid", "Main on left", "Top and bottom", "Main on right" };
        for (int i = 0; i < 4; ++i)
        {
            auto* c = cards[layout].add (new Card (plans[i]));
            c->kind = (Arrangement) (i + 1);
            add (*c, "arrange-" + juce::String (i + 1), [this, c] { place (c->kind); });
        }
        match.check = true;
        add (match, "match", [this]
        {
            if (workspace) workspace->previewVisualStyle (menu::matchColoursItem);
            update();
        });
        add (edit, "edit", [this] { owner.editPalette(); });
        add (restore, "restore", [this]
        {
            if (workspace) workspace->restoreAppearanceColoursAndStyle();
            update();
        });
        add (original, "original", [this] { place (Arrangement::original); });
        add (preview, "preview", {});
        preview.onStateChange = [this] { owner.peek (preview.isDown()); };
        add (cancel, "cancel", [this] { owner.dismiss(); });
        apply.primary = true;
        add (apply, "apply", [this] { owner.finish (true, true); });
    }

    void prepare()
    {
        baseline = arrangement::plan (*workspace, Arrangement::original);
        canvas = workspace->getCanvasArea();
        members.clear();
        for (int i = 0; i < workspace->getNumModules(); ++i) members.emplace_back (workspace->getModule (i));
        current = Arrangement::original;
        translate();
        selectPage (styles);
    }

    void translate()
    {
        auto name = [] (juce::Button& b, const juce::String& key)
        {
            const auto text = y2k::tr (key);
            b.setName (text);
            b.setTitle (text);
            b.setButtonText (text);
        };
        name (tabs[styles], "Theme");
        name (tabs[colours], "Colors");
        name (tabs[layout], "Arrange");
        name (close, "Close");
        name (match, "Match colors to style");
        name (edit, "Edit palette");
        name (restore, "Restore style and colors");
        name (original, "Original layout");
        name (preview, "Hold to preview");
        name (cancel, "Cancel");
        name (apply, "Apply changes");
        for (auto& group : cards)
            for (auto* card : group) name (*card, card->textKey);
        owner.setTitle (y2k::tr ("Appearance"));
        language = y2k::i18n::getGeneration();
    }
bool sameCanvas() const
    {
        if (! workspace || workspace->getCanvasArea() != canvas
            || workspace->getNumModules() != (int) members.size()) return false;
        for (int i = 0; i < (int) members.size(); ++i)
            if (members[(size_t) i].getComponent() != workspace->getModule (i)) return false;
        return true;
    }

    bool validSelection() const
    {
        if (current == Arrangement::original) return true;
        if (! sameCanvas()) return false;
        const auto fresh = arrangement::plan (*workspace, current, nullptr, &baseline);
        return ! fresh.empty() && fresh == arrangement::plan (*workspace, Arrangement::original);
    }

    void place (Arrangement kind)
    {
        if (! sameCanvas()) return;
        if (kind == Arrangement::original)
        {
            for (size_t i = 0; i < members.size(); ++i)
                members[i]->setBounds (baseline[i]);
            workspace->finishArrangementChange();
        }
        else if (! arrangement::apply (*workspace, kind, cards[layout][(int) kind - 1]->boxes, &baseline))
        {
            update();
            return;
        }
        current = kind;
        update();
    }

    void selectPage (Page p)
    {
        page = p;
        for (int i = 0; i < 3; ++i)
        {
            tabs[i].setToggleState (i == page, juce::dontSendNotification);
            for (auto* c : cards[i]) c->setVisible (i == page);
        }
        match.setVisible (page != layout);
        edit.setVisible (page == colours);
        original.setVisible (page == layout);
        update();
    }

    void update()
    {
        if (! workspace) return;
        if (language != y2k::i18n::getGeneration()) translate();
        generation = PinkXP::getAppearanceGeneration();
        match.setToggleState (menu::matchColours(), juce::dontSendNotification);
        const auto editName = y2k::tr ("Edit palette");
        edit.setButtonText (PinkXP::isCustomThemeActive() ? editName + "   /   " + menu::activePaletteName() : editName);
        edit.setTitle (edit.getButtonText());
        for (auto* c : cards[styles])
            c->setToggleState (menu::choiceId (c->skin, c->variant) == menu::currentChoice(), juce::dontSendNotification);
        for (auto* c : cards[colours])
            c->setToggleState (PinkXP::getCurrentThemeId() == c->palette->id, juce::dontSendNotification);
        restore.setVisible (workspace->appearanceColoursOrStyleChanged());
        original.setEnabled (current != Arrangement::original);
        if (page == layout)
        {
            Block problem = Block::none;
            for (auto* c : cards[layout])
            {
                c->canvas = canvas;
                c->boxes = arrangement::plan (*workspace, c->kind, &c->reason, &baseline);
                c->setEnabled (! c->boxes.empty());
                c->setToggleState (current == c->kind, juce::dontSendNotification);
                if (! c->isEnabled()) problem = c->reason;
            }
            const auto* reason = "Only positions and sizes change.";
            switch (problem)
            {
                case Block::empty:       reason = "Add a module first."; break;
                case Block::locked:      reason = "Unlock the layout first."; break;
                case Block::fixed:       reason = "Restore fixed or maximized modules first."; break;
                case Block::tooSmall:    reason = "Enlarge the window for more layouts."; break;
                case Block::unavailable: reason = workspace->getNumModules() == 1 && cards[layout][0]->isEnabled()
                                               ? "Add a second module for more layouts." : "Cannot rearrange in this mode."; break;
                default: break;
            }
            hint = y2k::tr (reason);
        }
        sendLookAndFeelChange();
        repaint();
        owner.repaint();
    }

    int desiredHeight() const { return ui (424); }

    void resized() override
    {
        const int pad = ui (12), gap = ui (6);
        const int w = getWidth() - 2 * pad;
        auto row = [&] (int y, int h) { return Area (pad, ui (y), w, ui (h)); };
        header = getLocalBounds().withHeight (ui (28));
        close.setBounds (PinkXP::computeTitleBarCloseButtonBounds (header, 19, 6));
        const auto restoreWidth = juce::jmin (ui (212), w / 2);
        restore.setBounds (close.getX() - gap - restoreWidth, ui (3), restoreWidth, header.getHeight() - ui (6));
        auto distribute = [gap] (Area r, int i, int nx, int ny)
        {
            const int x = i % nx, y = i / nx;
            const auto X = [&] (int n) { return r.getX() + n * (r.getWidth() + gap) / nx; };
            const auto Y = [&] (int n) { return r.getY() + n * (r.getHeight() + gap) / ny; };
            return Area (X (x), Y (y), X (x + 1) - X (x) - gap, Y (y + 1) - Y (y) - gap);
        };
        for (int i = 0; i < 3; ++i)
        {
            tabs[i].setBounds (distribute (row (38, 30), i, 3, 1));
            const int nx = i == layout ? 2 : 3;
            const int ny = (cards[i].size() + nx - 1) / nx;
            int k = 0;
            for (auto* c : cards[i])
                c->setBounds (distribute (row (78, 250), k++, nx, ny));
        }
        auto options = row (337, 29);
        edit.setBounds (options.removeFromRight (w * 36 / 100));
        original.setBounds (edit.getBounds());
        options.removeFromRight (gap);
        match.setBounds (options);
        auto bottom = row (381, 32);
        preview.setBounds (bottom.removeFromLeft (w * 37 / 100));
        apply.setBounds (bottom.removeFromRight (w * 31 / 100));
        cancel.setBounds (bottom.reduced (gap, 0));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (PinkXP::face);
        PinkXP::drawPinkTitleBar (g, header, y2k::tr ("Appearance"), 11.f);
        const auto ink = PinkXP::readableInkOn (PinkXP::face);
        if (page == styles)
        {
            auto r = edit.getBounds();
            auto chip = r.removeFromLeft (ui (23)).reduced (0, ui (6));
            swatch (g, chip, PinkXP::getCurrentTheme());
            g.setColour (ink.withAlpha (.56f));
            g.drawRect (chip);
            label (g, menu::activePaletteName(), r.withTrimmedLeft (ui (6)), ink, 10.f, juce::Justification::centredLeft);
        }
        if (page == layout)
            label (g, hint, match.getBounds(), ink, 10.f, juce::Justification::centredLeft, 2);
        g.setColour (PinkXP::skinHairlineOn (PinkXP::face, .38f));
        g.fillRect (ui (12), ui (373), getWidth() - ui (24), 1);
    }

    AppearancePanel& owner;
    juce::Component::SafePointer<ModuleWorkspace> workspace;
    Action tabs[3], match, edit, original, restore, preview, cancel, apply;
    juce::OwnedArray<Card> cards[3];
    PinkXP::TitleBarCloseButton close;
    Page page = styles;
    Layout baseline;
    Area canvas, header;
    std::vector<juce::Component::SafePointer<ModulePanel>> members;
    Arrangement current = Arrangement::original;
    juce::String hint;
    juce::uint32 generation = 0, language = 0;
};
AppearancePanel::AppearancePanel (ModuleWorkspace& ws) : form (std::make_unique<Form> (*this, ws))
{
    setComponentID ("appearance-panel");
    setLookAndFeel (&getPinkXPLookAndFeel());
    setOpaque (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    viewport.setViewedComponent (form.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (ui (10));
    addAndMakeVisible (viewport);
    setSize (ui (424), form->desiredHeight() + 4);
}

AppearancePanel::~AppearancePanel()
{
    finish (false, false);
    viewport.setViewedComponent (nullptr, false);
    setLookAndFeel (nullptr);
}

void AppearancePanel::showAt (juce::Component& button)
{
    if (active) { dismiss(); return; }
    if (! form->workspace) return;
    beginSession (button);
    showForm();
    startTimerHz (10);
}

void AppearancePanel::beginSession (juce::Component& button)
{
    anchor = &button;
    form->workspace->beginAppearancePreview();
    active = true;
    form->prepare();
    viewport.setViewPosition (0, 0);
    juce::Desktop::getInstance().addGlobalMouseListener (this);
}

void AppearancePanel::showForm()
{
    if (! active || ! anchor) return;
    auto ref = anchor->getScreenBounds();
    const auto work = guard::resolveAnchor (anchor.getComponent(), ref).logicalWorkArea;
    const int width = ui (424), height = form->desiredHeight() + 4, gap = ui (5);
    int y = ref.getBottom() + gap;
    if (y + height > work.getBottom() && ref.getY() - height - gap >= work.getY())
        y = ref.getY() - height - gap;
    auto* frame = anchor->getTopLevelComponent();
    const int right = juce::jmin (frame->getScreenBounds().getRight() - gap, ref.getX() + width - gap);
    const auto placement = guard::placeTopLevelWindowRectOnSingleMonitor (
        *this, { right - width, y, width, height }, ref, anchor.getComponent(), 5);
    setAlwaysOnTop (frame->isAlwaysOnTop());
    addToDesktop (juce::ComponentPeer::windowIsTemporary);
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1) peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    guard::finalizeTopLevelPopupPlacement (*this, placement, true, 5);
    lostFocusAt = 0.;
    toFront (true);
    form->tabs[form->page].grabKeyboardFocus();
}

void AppearancePanel::editPalette()
{
    if (! active || inPalette || ! form->workspace) return;
    inPalette = true;
    setVisible (false);
    removeFromDesktop();
    form->workspace->openPaletteForOnboarding();
}

void AppearancePanel::peek (bool on)
{
    if (on == peeking || (on && (! active || inPalette))) return;
    // Preserve capture while hiding every pixel, so releasing the mouse
    // outside the button or switching applications cannot strand the preview.
    peeking = on;
    setAlpha (on ? 0.f : 1.f);
}

bool AppearancePanel::dismiss() { return finish (false, true); }

bool AppearancePanel::finish (bool commit, bool focus)
{
    if (! active) return false;
    if (commit && ! form->validSelection())
    {
        form->place (Arrangement::original);
        form->selectPage (Form::layout);
        return false;
    }
    active = false;
    stopTimer();
    juce::Desktop::getInstance().removeGlobalMouseListener (this);
    peek (false);
    inPalette = false;
    setVisible (false);
    removeFromDesktop();
    auto target = anchor;
    anchor = nullptr;
    if (form->workspace) form->workspace->endAppearancePreview (commit);
    if (focus && target && target->isShowing() && target->isEnabled())
        target->grabKeyboardFocus();
    return true;
}

void AppearancePanel::paint (juce::Graphics& g)
{
    g.fillAll (PinkXP::face);
    g.setColour (PinkXP::dark);
    g.drawRect (getLocalBounds(), 2);
}

void AppearancePanel::resized()
{
    viewport.setBounds (getLocalBounds().reduced (2));
    const auto h = form->desiredHeight();
    const auto scroll = h > viewport.getHeight() ? viewport.getScrollBarThickness() : 0;
    form->setSize (juce::jmax (1, viewport.getWidth() - scroll), h);
}

void AppearancePanel::mouseDown (const juce::MouseEvent& e)
{
    if (! active || e.eventComponent == this || isParentOf (e.eventComponent)) return;
    if (inPalette)
    {
        // Keep native choosers and palette dropdowns inside the child session.
        if (! form->workspace || ! e.eventComponent
            || e.eventComponent->getTopLevelComponent() != form->workspace->getTopLevelComponent()) return;
        const auto palette = form->workspace->getOpenPaletteBounds();
        if (palette.contains (e.getEventRelativeTo (form->workspace.getComponent()).getPosition())) return;
    }
    else if (getScreenBounds().contains (e.getScreenPosition())) return;
    if (anchor && anchor->getScreenBounds().contains (e.getScreenPosition())) return;
    finish (false, false);
}

bool AppearancePanel::keyPressed (const juce::KeyPress& key)
{
    if (key.isKeyCode (juce::KeyPress::escapeKey)) return dismiss();
    const bool left = key.isKeyCode (juce::KeyPress::leftKey);
    if (left || key.isKeyCode (juce::KeyPress::rightKey))
    {
        for (int i = 0; i < 3; ++i)
            if (form->tabs[i].hasKeyboardFocus (false))
            {
                form->selectPage ((Form::Page) ((i + (left ? 2 : 1)) % 3));
                form->tabs[form->page].grabKeyboardFocus();
                return true;
            }
    }
    if (key.isKeyCode (juce::KeyPress::spaceKey) || key.isKeyCode (juce::KeyPress::returnKey))
        if (auto* b = dynamic_cast<juce::Button*> (juce::Component::getCurrentlyFocusedComponent()))
            if (isParentOf (b) && b->isEnabled()) { b->triggerClick(); return true; }
    return false;
}

void AppearancePanel::focusOfChildComponentChanged (FocusChangeType)
{
    if (active && ! inPalette)
    {
        const bool focused = hasKeyboardFocus (true);
        if (! focused) peek (false);
        lostFocusAt = focused ? 0. : juce::Time::getMillisecondCounterHiRes();
    }
}

void AppearancePanel::timerCallback()
{
    if (! anchor || ! form->workspace || ! anchor->getTopLevelComponent()->isShowing()
        || (form->workspace->isAppearanceExportBusy && form->workspace->isAppearanceExportBusy()))
    {
        finish (false, false);
        return;
    }
    if (inPalette)
    {
        if (form->workspace->appearancePaletteOpen()) return;
        inPalette = false;
        form->update();
        showForm();
        form->edit.grabKeyboardFocus();
        return;
    }
    if (hasKeyboardFocus (true)) lostFocusAt = 0.;
    else if (lostFocusAt > 0. && juce::Time::getMillisecondCounterHiRes() - lostFocusAt > 250.)
    {
        finish (false, false);
        return;
    }
    if (form->generation != PinkXP::getAppearanceGeneration() || form->language != y2k::i18n::getGeneration())
        form->update();
}
