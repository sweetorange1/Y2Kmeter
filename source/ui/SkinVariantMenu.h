#pragma once

#include "source/ui/AcidMetal.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/PaletteSelection.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/i18n/Localisation.h"

#include <algorithm>
#include <cmath>

namespace y2k::ui::skinMenu
{
    // Popup IDs are separate from saved skin IDs and backdrop actions (100+).
    constexpr int classic = 10, luna = 11, silver = 12, mercury = 13;
    constexpr int matchColoursItem = 20;
    constexpr int legacyPixelItem = 21, restoreStyleItem = 22;
    // Saved IDs 9 onward would collide with the desktop and metal variants.
    constexpr int firstMillenniumItem = 30;
    constexpr int millenniumOffset = firstMillenniumItem - (int) PinkXP::SkinId::blueberryMD;
    inline constexpr char matchColoursPref[] = "matchSkinColours";

    // All selectors run on the message thread. UiPrefs reads a file, so read
    // it once, never per swatch or animation frame.
    inline bool& matchPreference()
    {
        static bool enabled = y2k::prefs::getBool (matchColoursPref, true);
        return enabled;
    }

    inline bool matchColours() { return matchPreference(); }
    inline void setMatchColours (bool enabled)
    {
        if (matchPreference() == enabled) return;
        matchPreference() = enabled;
        y2k::prefs::setBool (matchColoursPref, enabled);
    }

    // Restoring a desk can supply colours independent of the user's local
    // preference. Show its real palette until a style or colour is chosen.
    inline bool themePaletteSelected()
    {
        if (! matchColours()) return false;
        static juce::uint32 seen = 0;
        static bool selected = false;
        const auto generation = PinkXP::getAppearanceGeneration();
        if (seen == generation) return selected;
        seen = generation;
        const auto skin = PinkXP::getCurrentSkin();
        const auto variant = PinkXP::getSkinVariant (skin);
        if (const auto* builtin = PinkXP::skinPaletteDetail::builtin (skin, variant))
            selected = (int) PinkXP::getCurrentThemeId() == builtin->themeId;
        else if (auto spec = PinkXP::skinPaletteSpec (skin, variant))
        {
            const auto actual = PinkXP::getCurrentThemeSpec();
            spec->titleIcon = actual.titleIcon;
            selected = PinkXP::isCustomThemeActive() && spec->canonicalEquals (actual);
        }
        else selected = false;
        return selected;
    }

    inline bool fixedPaletteSelected (PinkXP::ThemeId id)
    {
        return ! themePaletteSelected() && ! PinkXP::isCustomThemeActive() && PinkXP::getCurrentThemeId() == id;
    }

    inline int rowHeight()
    {
        return juce::jmax (PinkXP::ui (32), juce::roundToInt (PinkXP::getFont (12.f).getHeight()) + 6);
    }

    // The real JUCE menu item handles selection, accessibility and keyboard
    // navigation. Its custom component just paints the label and a live sample.
    class ChoiceRow final : public juce::PopupMenu::CustomComponent
    {
        using Text = PinkXP::SymbolGlyphs;

    public:
        ChoiceRow (PinkXP::SkinId id, int index, juce::String caption, juce::String note = {},
                   int maxChildWidth = 0)
            : CustomComponent (true), skin (id), variant (index), label (std::move (caption)),
              detail (std::move (note)), font (Text::getFont (label, 12.f, juce::Font::bold)),
              noteFont (Text::getFont (detail, 10.f)), labelWidth (widthOf (label, font)),
              detailWidth (widthOf (detail, noteFont)), submenuWidth (maxChildWidth)
        {
            setInterceptsMouseClicks (false, false);
        }

        void getIdealSize (int& w, int& h) override
        {
            h = rowHeight();
            if (isParent())
            {
                // Both choices contribute to the width, even if the shorter one is selected.
                w = juce::jmax (PinkXP::ui (220), submenuWidth + PinkXP::ui (48),
                                52 + (stacked() ? juce::jmax (labelWidth, detailWidth)
                                                : labelWidth + detailWidth + PinkXP::ui (16)));
                if (stacked()) h = juce::jmax (h, PinkXP::ui (48));
                return;
            }
            w = choiceWidth();
        }

        int choiceWidth() const
        {
            // Keep the preview column aligned even when the two translations differ in length.
            // The look-and-feel reserves a fixed 22px for the tick and 8px on the right.
            return juce::jmax (PinkXP::ui (150), 32 + labelWidth + sampleWidth() + PinkXP::ui (8));
        }

        void paint (juce::Graphics& g) override
        {
            const bool parent = isParent(), hot = isItemHighlighted();
            getLookAndFeel().drawPopupMenuItem (g, getLocalBounds(), false, true, hot,
                                                getItem() != nullptr && getItem()->isTicked, parent,
                                                {}, {}, nullptr, nullptr);

            const auto ink = PinkXP::Desktop::enabled()
                ? PinkXP::readableInkOn (hot ? PinkXP::Desktop::menuHighlight() : PinkXP::Desktop::menuPaper())
                : PinkXP::Millennium::enabled()
                    ? PinkXP::readableInkOn (hot ? PinkXP::sel : PinkXP::btnFace, 5.f)
                    : (hot ? PinkXP::selInk : PinkXP::ink);
            auto content = getLocalBounds().withTrimmedLeft (22).withTrimmedRight (parent ? 22 : 8);
            if (! parent)
            {
                const int gap = PinkXP::ui (8);
                const int width = juce::jmin (sampleWidth(), content.getWidth() - labelWidth - gap);
                if (width >= PinkXP::ui (42))
                {
                    auto sample = content.removeFromRight (width).withSizeKeepingCentre (width, PinkXP::ui (18));
                    juce::Graphics::ScopedSaveState guard (g);
                    g.reduceClipRegion (sample);
                    if (skin == PinkXP::SkinId::pinkXP) PinkXP::Desktop::drawSample (g, sample, variant);
                    else                                PinkXP::Metal::drawSample (g, sample, variant);
                    content.removeFromRight (gap);
                }
                g.setColour (ink);
                Text::drawText (g, label, content, juce::Justification::centredLeft, font);
                return;
            }

            const bool split = stacked();
            auto noteArea = split ? content.removeFromBottom (content.getHeight() / 2)
                                  : content.removeFromRight (detailWidth);
            g.setColour (ink);
            Text::drawText (g, label, content, split ? juce::Justification::bottomLeft
                                                     : juce::Justification::centredLeft, font);
            g.setColour (ink.withAlpha (hot ? .90f : .76f));
            Text::drawText (g, detail, noteArea, split ? juce::Justification::topLeft
                                                      : juce::Justification::centredRight, noteFont);
        }

    private:
        static int sampleWidth() { return PinkXP::ui (54); }
        bool isParent() const { return submenuWidth > 0; }
        bool stacked() const { return labelWidth + detailWidth > PinkXP::ui (275); }
        static int widthOf (const juce::String& text, const juce::Font& f)
        {
            return (int) std::ceil (Text::getTextWidth (text, f));
        }

        const PinkXP::SkinId skin;
        const int variant;
        const juce::String label, detail;
        const juce::Font font, noteFont;
        const int labelWidth, detailWidth, submenuWidth;
    };

    inline int choiceId (PinkXP::SkinId skin, int variant)
    {
        if (skin == PinkXP::SkinId::pinkXP) return classic + variant;
        if (skin == PinkXP::SkinId::chrome) return silver + variant;
        if (PinkXP::isMillenniumSkin (skin)) return millenniumOffset + (int) skin;
        return 1 + (int) skin;
    }

    inline int currentChoice()
    {
        const auto skin = PinkXP::getCurrentSkin();
        return choiceId (skin, PinkXP::getSkinVariant (skin));
    }

    inline const char* variantName (PinkXP::SkinId skin, int variant)
    {
        return skin == PinkXP::SkinId::pinkXP ? (variant == 0 ? "Classic Desktop" : "Luna Desktop")
                                             : (variant == 0 ? "Mirror Silver" : "Liquid Mercury");
    }

    // Follow the menu order, expanding both submenus. Utility items and backdrop
    // modes are deliberately outside the list of visual styles.
    inline const std::vector<int>& browseOrder()
    {
        static const auto ids = []
        {
            std::vector<int> list;
            for (const auto& skin : PinkXP::getAllSkins())
            {
                list.push_back (choiceId (skin.id, 0));
                if (skin.id == PinkXP::SkinId::pinkXP || skin.id == PinkXP::SkinId::chrome)
                    list.push_back (choiceId (skin.id, 1));
            }
            return list;
        }();
        return ids;
    }

    inline juce::String currentName()
    {
        const auto id = PinkXP::getCurrentSkin();
        if (id == PinkXP::SkinId::pinkXP || id == PinkXP::SkinId::chrome)
            return y2k::tr (variantName (id, PinkXP::getSkinVariant (id)));
        for (const auto& skin : PinkXP::getAllSkins())
            if (skin.id == id) return y2k::tr (skin.displayName);
        return {};
    }

    inline juce::String activePaletteName()
    {
        if (! PinkXP::isCustomThemeActive()) return y2k::tr (PinkXP::getCurrentTheme().displayName);
        const auto name = PinkXP::getCustomThemeName().trim();
        if (name.isEmpty() || name.equalsIgnoreCase ("Custom")) return y2k::tr ("Custom palette");
        return PinkXP::isSkinPaletteName (name) ? y2k::tr (name) : name;
    }

    inline juce::String activePaletteLabel()
    {
        if (themePaletteSelected()) return y2k::tr ("Theme palette");
        return y2k::trf ("Palette: {0}", activePaletteName());
    }

    inline void addThemePalette (juce::PopupMenu& menu)
    {
        class PaletteRow final : public juce::PopupMenu::CustomComponent
        {
        public:
            PaletteRow() : CustomComponent (true) { setInterceptsMouseClicks (false, false); }
            void getIdealSize (int& w, int& h) override
            {
                getLookAndFeel().getIdealPopupMenuItemSize (y2k::tr ("Theme palette"), false, rowHeight(), w, h);
            }
            void paint (juce::Graphics& g) override
            {
                const auto hot = isItemHighlighted();
                getLookAndFeel().drawPopupMenuItem (g, getLocalBounds(), false, true, hot,
                                                    false, false, y2k::tr ("Theme palette"), {}, nullptr, nullptr);
                const int side = juce::jmin (16, getHeight() - 2);
                paletteSelection::themeChip (g, { 4, (getHeight() - side) / 2, side, side },
                                             getItem() != nullptr && getItem()->isTicked, hot);
            }
        };
        juce::PopupMenu::Item item (y2k::tr ("Theme palette"));
        item.itemID = matchColoursItem;
        item.isTicked = themePaletteSelected();
        item.customComponent = new PaletteRow();
        menu.addItem (std::move (item));
    }

    inline void addChoices (juce::PopupMenu& menu, bool canRestore = false)
    {
        const auto active = PinkXP::getCurrentSkin();
        for (const auto& s : PinkXP::getAllSkins())
        {
            const bool pixel = s.id == PinkXP::SkinId::pinkXP;
            if (! pixel && s.id != PinkXP::SkinId::chrome)
            {
                menu.addItem (choiceId (s.id, 0), y2k::tr (s.displayName), true, s.id == active);
                continue;
            }

            const juce::String labels[] = {
                y2k::tr (variantName (s.id, 0)), y2k::tr (variantName (s.id, 1))
            };
            const auto name = y2k::tr (s.displayName);
            const int saved = PinkXP::getSkinVariant (s.id);
            juce::PopupMenu::Item parent;
            parent.text = name + "  /  " + labels[saved];
            parent.isTicked = s.id == active;
            parent.subMenu = std::make_unique<juce::PopupMenu>();

            int widest = 0;
            for (int i = 0; i < 2; ++i)
            {
                if (i != 0) parent.subMenu->addSeparator();
                juce::PopupMenu::Item choice (labels[i]);
                choice.itemID = choiceId (s.id, i);
                choice.isTicked = parent.isTicked && i == saved;
                auto* row = new ChoiceRow (s.id, i, labels[i]);
                choice.customComponent = row;
                widest = juce::jmax (widest, row->choiceWidth());
                parent.subMenu->addItem (std::move (choice));
            }
            parent.customComponent = new ChoiceRow (s.id, saved, name, labels[saved], widest);
            menu.addItem (std::move (parent));
        }
        menu.addSeparator();
        if (canRestore)
            menu.addItem (restoreStyleItem, y2k::tr ("Restore style and colors"));
        if (active == PinkXP::SkinId::pinkXP)
            menu.addItem (legacyPixelItem, y2k::tr ("Use legacy pixel look (keep colors)"));
        addThemePalette (menu);
    }

    // Only an explicit menu choice may replace the current palette. Loading
    // projects, workshop items and undo snapshots still uses restoreSkin directly.
    inline bool applyChoice (int result, bool* paletteSaved = nullptr)
    {
        const auto capture = [paletteSaved]
        {
            if (paletteSaved != nullptr && *paletteSaved) return;
            PalettePanel::capturePreviousPaletteSnapshot();
            if (paletteSaved != nullptr) *paletteSaved = true;
        };
        if (result == matchColoursItem)
        {
            if (themePaletteSelected()) return true;
            capture();
            setMatchColours (true);
            PinkXP::applyMatchingSkinPalette();
            return true;
        }

        // Old ID 0 could mean the original pixel look or a Windows finish.
        // Let the user decide, without altering colors, icon intent or preferences.
        if (result == legacyPixelItem)
        {
            if (PinkXP::getCurrentSkin() != PinkXP::SkinId::pinkXP) return false;
            PinkXP::applySkin (PinkXP::SkinId::pixelClassic);
            return true;
        }

        // Menu order is independent of the saved IDs. Ignore legacy IDs and
        // unrelated actions instead of resolving them to a fallback skin.
        const auto& ids = browseOrder();
        if (std::find (ids.begin(), ids.end(), result) == ids.end())
            return false;

        const bool pixel = result == classic || result == luna;
        const bool metal = result == silver || result == mercury;
        const int offset = result >= firstMillenniumItem ? millenniumOffset : 1;
        const auto skin = pixel ? PinkXP::SkinId::pinkXP : metal ? PinkXP::SkinId::chrome
                                                                 : PinkXP::skinFromInt (result - offset);
        const int variant = pixel ? result - classic : metal ? result - silver : -1;
        if (skin == PinkXP::getCurrentSkin() && (variant < 0 || variant == PinkXP::getSkinVariant (skin)))
            return true;

        const bool match = matchColours();
        // Repeated arrow clicks represent one visit to the style browser.
        if (match) capture();
        if (variant >= 0)
            PinkXP::applySkinVariant (skin, variant);
        else
            PinkXP::applySkin (skin);
        if (match)
            PinkXP::applyMatchingSkinPalette();
        return true;
    }
}
