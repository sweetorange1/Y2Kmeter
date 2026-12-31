#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
#include "../../PinkXPStyle.h"
#include "../../../i18n/Localisation.h"
#include <algorithm>
#include <functional>
#include <vector>

namespace y2k::petjam
{
// A workspace child, never an additional top-level window. The inventory
// owns the pets. This view only keeps snapshots and sends back a stable ID.
class PetStorage final : public juce::Component, private juce::ComponentListener
{
    using Box = juce::Rectangle<int>;
    using Text = juce::String;

public:
    struct Entry
    {
        Text id, number, name, place;
        juce::Image portrait;
        int level = 0;
        bool stored = false, egg = false;
    };

    std::function<void (Text)> onToggle;

    PetStorage()
    {
        setWantsKeyboardFocus (true);
        setOpaque (true);
    }

    ~PetStorage() override { close(); }

    void open (juce::Component& workspace, juce::Component& anchor, std::vector<Entry> entries)
    {
        close();
        launcher = &anchor;
        anchor.addComponentListener (this);
        workspace.addChildComponent (*this);
        setAlwaysOnTop (true);
        page = 0;
        refresh (std::move (entries));
        setVisible (true);
        toFront (false);
        if (isShowing() && getPeer()) grabKeyboardFocus();
    }

    void refresh (std::vector<Entry> entries)
    {
        items = std::move (entries);
        layout();
        repaint();
    }

    void close()
    {
        if (launcher) launcher->removeComponentListener (this);
        launcher = nullptr;
        setVisible (false);
        if (auto* parent = getParentComponent()) parent->removeChildComponent (this);
        items.clear();
        hot = pressed = none;
    }

    Box actionBoundsForTest (int index) const { return action (index); }

    void paint (juce::Graphics& g) override
    {
        const bool zh = y2k::i18n::getCurrentLanguageCode().startsWith ("zh");
        const auto tr = [zh] (const char* cn, const char* en) { return Text::fromUTF8 (zh ? cn : en); };
        PinkXP::drawRaised (g, getLocalBounds(), PinkXP::face);
        auto bar = titleBar();
        g.setColour (PinkXP::sel);
        g.fillRect (bar);
        const auto closeBox = action (dismiss);
        PinkXP::drawTitleBarCloseButton (g, closeBox, hot == dismiss, pressed == dismiss && hot == dismiss);
        bar.setRight (closeBox.getX() - 4);
        bar.removeFromLeft (7);
        const int stored = (int) std::count_if (items.begin(), items.end(), [] (const Entry& e) { return e.stored; });
        const auto heading = tr ("精灵仓", "Pets");
        const auto titleInk = PinkXP::readableInkOn (PinkXP::sel);
        if (bar.getWidth() >= 150 && ! items.empty())
            label (g, tr ("仓内 ", "Stored ") + Text (stored) + " / " + Text (count()),
                   bar.removeFromRight (108), titleInk, 12, juce::Justification::centredRight);
        label (g, heading, bar, titleInk, 14, juce::Justification::centredLeft, true);

        if (items.empty())
        {
            label (g, tr ("还没有精灵，先添加电子宠物吧", "Add a Virtual Pet to get started."),
                   getLocalBounds().withTrimmedTop (listY).reduced (6, 0),
                   PinkXP::readableInkOn (PinkXP::face), 13);
            return;
        }

        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        for (int i = first(); i < std::min (first() + capacity, count()); ++i)
        {
            const auto& item = items[(size_t) i];
            auto line = row (i);
            const auto bg = item.stored ? PinkXP::content.interpolatedWith (PinkXP::sel, .12f) : PinkXP::content;
            g.setColour (bg);
            g.fillRect (line);
            const auto ink = PinkXP::readableInkOn (bg);
            if (line.getWidth() >= 176)
            {
                const auto tile = line.removeFromLeft (48).withSizeKeepingCentre (42, 42);
                PinkXP::drawSunken (g, tile, juce::Colour (0xfffff5fb));
                if (item.portrait.isValid())
                    g.drawImageWithin (item.portrait, tile.getX() + 1, tile.getY() + 1, 40, 40,
                                       juce::RectanglePlacement::centred);
            }
            const auto button = action (i);
            line.setRight (button.getX() - 5);
            line = line.reduced (3, 4);
            const auto name = item.egg ? tr ("精灵蛋", "Egg") : item.name;
            label (g, "#" + item.number + "  " + name, line.removeFromTop (20), ink, 13,
                   juce::Justification::centredLeft, true);
            Text detail = item.egg ? tr ("孵化中", "Hatching") : "Lv." + Text (item.level);
            if (item.stored)
                detail = item.egg ? tr ("仓内", "Stored") : detail + tr ("  仓内", "  Stored");
            if (item.place.isNotEmpty()) detail += "  /  " + item.place;
            label (g, detail, line, ink, 12, juce::Justification::centredLeft);
            drawButton (g, i, item.stored ? tr ("取出", "Take out") : tr ("放回", "Store"), item.stored);
        }
        if (pages() > 1)
        {
            drawButton (g, previous, "<", false);
            drawButton (g, next, ">", false);
            label (g, Text (page + 1) + " / " + Text (pages()), getLocalBounds().removeFromBottom (pagerH),
                   PinkXP::readableInkOn (PinkXP::face), 12);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int target = hit (e.getPosition());
        if (target == hot) return;
        hot = target;
        setMouseCursor (hot == none ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
        repaint();
    }
    void mouseExit (const juce::MouseEvent&) override { hot = none; repaint(); }
    void mouseDrag (const juce::MouseEvent& e) override { mouseMove (e); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isLeftButtonDown()) return;
        hot = pressed = hit (e.getPosition());
        if (pressed >= 0)
        {
            const auto& item = items[(size_t) pressed];
            pressedId = item.id;
            wasStored = item.stored;
        }
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const int index = pressed;
        pressed = none;
        repaint();
        if (index == none || hit (e.getPosition()) != index) return;
        if (index == dismiss) { close(); return; }
        if (index == previous || index == next) { turnPage (index == previous ? -1 : 1); return; }
        const auto& item = items[(size_t) index];
        if (item.id == pressedId && item.stored == wasStored && onToggle) onToggle (pressedId);
    }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        if (wheel.deltaY != 0) turnPage (wheel.deltaY > 0 ? -1 : 1);
    }
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey) close();
        else if (key == juce::KeyPress::pageUpKey) turnPage (-1);
        else if (key == juce::KeyPress::pageDownKey) turnPage (1);
        else return false;
        return true;
    }

private:
    static constexpr int none = -1, dismiss = -2, previous = -3, next = -4;
    static constexpr int listY = 31, rowH = 50, pagerH = 30;
    int hot = none, pressed = none, page = 0, capacity = 1;
    bool wasStored = false;
    Text pressedId;
    std::vector<Entry> items;
    juce::Component::SafePointer<juce::Component> launcher;

    int count() const { return (int) items.size(); }
    int pages() const { return std::max (1, (count() + capacity - 1) / capacity); }
    int first() const { return page * capacity; }
    Box titleBar() const { return { 3, 3, getWidth() - 6, 24 }; }
    Box row (int i) const { return { 5, listY + (i - first()) * rowH, getWidth() - 10, rowH - 2 }; }
    Box action (int i) const
    {
        if (i == dismiss) return PinkXP::computeTitleBarCloseButtonBounds (titleBar());
        if (i == previous || i == next)
            return pages() > 1 ? Box (i == previous ? 6 : getWidth() - 36, getHeight() - 27, 30, 22) : Box();
        if (i < first() || i >= count() || i >= first() + capacity) return {};
        const auto b = row (i);
        const int w = std::min (64, b.getWidth() / 3);
        return { b.getRight() - w - 4, b.getCentreY() - 13, w, 26 };
    }
    int hit (juce::Point<int> p) const
    {
        if (action (dismiss).contains (p)) return dismiss;
        if (action (previous).contains (p)) return previous;
        if (action (next).contains (p)) return next;
        for (int i = first(); i < std::min (count(), first() + capacity); ++i)
            if (action (i).contains (p)) return i;
        return none;
    }
    void turnPage (int delta)
    {
        if (pages() == 1) return;
        page = (page + pages() + delta) % pages();
        hot = pressed = none;
        repaint();
    }
    void layout()
    {
        auto* parent = getParentComponent();
        if (! parent || ! launcher) return;
        auto canvas = parent->getLocalBounds().reduced (3);
        const auto anchor = parent->getLocalArea (launcher.getComponent(), launcher->getLocalBounds());
        const int bottom = anchor.getY() - 5;
        const int room = bottom - canvas.getY() - listY - 4;
        const int pageSpace = count() > juce::jlimit (1, 5, room / rowH) ? pagerH : 0;
        capacity = juce::jlimit (1, 5, (room - pageSpace) / rowH);
        page = std::min (page, pages() - 1);
        const int w = std::min (316, canvas.getWidth());
        const int h = listY + rowH * juce::jlimit (1, capacity, count()) + 4 + (pages() > 1 ? pagerH : 0);
        setBounds (Box (anchor.getCentreX() - w / 2, bottom - h, w, h).constrainedWithin (canvas));
    }
    void componentMovedOrResized (juce::Component&, bool, bool) override { layout(); }
    void componentVisibilityChanged (juce::Component& c) override { if (! c.isVisible()) close(); }
    void parentSizeChanged() override { layout(); }

    static void label (juce::Graphics& g, const Text& text, Box area, juce::Colour ink, int px,
                       int alignment = juce::Justification::centred, bool bold = false)
    {
        g.setColour (ink);
        g.setFont (PinkXP::getFont (11.f, bold ? juce::Font::bold : juce::Font::plain).withHeight ((float) px));
        g.drawFittedText (text, area, alignment, 1, .8f);
    }
    void drawButton (juce::Graphics& g, int index, const Text& text, bool active) const
    {
        auto box = action (index);
        const bool down = hot == index && pressed == index;
        auto fill = active ? PinkXP::sel : PinkXP::btnFace;
        if (hot == index) fill = fill.interpolatedWith (PinkXP::readableInkOn (fill), .10f);
        if (down) PinkXP::drawPressed (g, box, fill);
        else PinkXP::drawRaised (g, box, fill);
        label (g, text, box.translated (down ? 1 : 0, down ? 1 : 0), PinkXP::readableInkOn (fill), 12);
    }
};
}
#endif
