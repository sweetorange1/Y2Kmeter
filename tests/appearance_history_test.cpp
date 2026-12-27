// Offscreen transaction coverage. No native peers, audio devices or user settings.
#include <JuceHeader.h>
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/palette/PaletteSelection.h"
#include <cstdlib>
#include <iostream>
#include <set>

namespace
{
    namespace menu = y2k::ui::skinMenu;
    using Skin = PinkXP::SkinId;
    using Colour = PinkXP::ThemeId;
    using Bounds = juce::Rectangle<int>;
    int failures = 0;

    void check (bool ok, const char* text)
    {
        if (! ok) ++failures;
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << text << '\n';
    }

    struct Look
    {
        Skin skin = PinkXP::getCurrentSkin();
        int pixel = PinkXP::getSkinVariant (Skin::pinkXP);
        int chrome = PinkXP::getSkinVariant (Skin::chrome);
        bool match = menu::matchColours();
        bool follow = PinkXP::followsThemeIcon();
        PalettePanel::SavedPalette palette = PalettePanel::currentPalette();

        bool current() const
        {
            return skin == PinkXP::getCurrentSkin() && pixel == PinkXP::getSkinVariant (Skin::pinkXP)
                && chrome == PinkXP::getSkinVariant (Skin::chrome) && match == menu::matchColours()
                && follow == PinkXP::followsThemeIcon()
                && PalettePanel::samePalette (palette, PalettePanel::currentPalette());
        }
    };

    void originalLook()
    {
        PinkXP::restoreSkin (Skin::glass, 1, 0);
        PinkXP::applyTheme (Colour::jungle);
        auto custom = PinkXP::getCurrentThemeSpec();
        custom.titleIcon = 7;
        PinkXP::applyThemeFromSpec (custom, "Opening palette");
        PinkXP::setFollowsThemeIcon (false);
        menu::setMatchColours (true);
        PalettePanel::clearPreviousPaletteSnapshotForTest();
    }

    void testPaletteMarks()
    {
        using namespace y2k::ui::paletteSelection;
        for (auto background : {juce::Colours::black, juce::Colours::white})
        {
            for (int side : {5, 8, 9, 14})
            {
                std::set<std::string> shapes;
                bool visible = true, contained = true;
                for (const auto& family : PinkXP::getAllSkins())
                {
                    if (PinkXP::isMillenniumSkin (family.id)) continue;
                    const int variants = family.id == Skin::pinkXP || family.id == Skin::chrome ? 2 : 1;
                    for (int v = 0; v < variants; ++v)
                    {
                        PinkXP::restoreSkin (family.id, v, v);
                        const Bounds chip (4, 4, side, side);
                        juce::Image img (juce::Image::RGB, 22, 22, true, juce::SoftwareImageType {});
                        {
                            juce::Graphics g (img);
                            g.fillAll (background);
                            mark (g, chip, background);
                        }
                        // Compare only geometry. Colour changes alone must not
                        // count as a distinct mark across desktop variants.
                        std::string mask;
                        int changed = 0;
                        for (int y = 0; y < img.getHeight(); ++y)
                            for (int x = 0; x < img.getWidth(); ++x)
                            {
                                const auto pixel = img.getPixelAt (x, y);
                                if (!chip.contains (x, y))
                                {
                                    contained &= pixel == background;
                                    continue;
                                }
                                const auto delta = std::abs (pixel.getPerceivedBrightness() - background.getPerceivedBrightness());
                                mask += delta > .42f ? '1' : '0';
                                if (delta > .42f) ++changed;
                            }
                        visible &= changed >= 5 && changed < side*side*4/5;
                        shapes.insert (mask);
                    }
                }
                check (contained && visible, "Selected palette glyph contrasts with the swatch and stays inside it");
                check (shapes.size() == 9, "All nine desktop finishes have distinct swatch silhouettes");
            }
        }
    }

    void testPickerCorners()
    {
        const Bounds field (8, 8, 44, 32);
        bool visible = true, contained = true;
        int styles = 0;
        for (const auto& family : PinkXP::getAllSkins())
        {
            const int variants = family.id == Skin::pinkXP || family.id == Skin::chrome ? 2 : 1;
            for (int v = 0; v < variants; ++v)
            {
                PinkXP::restoreSkin (family.id, v, v);
                ++styles;
                for (int x : {field.getX(), field.getRight()-1})
                    for (int y : {field.getY(), field.getBottom()-1})
                    {
                        const auto bg = y == field.getY() ? juce::Colours::white : juce::Colours::black;
                        juce::Image img (juce::Image::RGB, 60, 48, true, juce::SoftwareImageType {});
                        {
                            juce::Graphics g (img);
                            g.fillAll (bg);
                            y2k::ui::paletteSelection::point (g, field, x, y, bg);
                        }
                        int changed = 0;
                        for (int j = 0; j < img.getHeight(); ++j)
                            for (int i = 0; i < img.getWidth(); ++i)
                            {
                                const auto c = img.getPixelAt (i, j);
                                if (!field.expanded (4).contains (i, j)) contained &= c == bg;
                                if (std::abs (x-i) <= 4 && std::abs (y-j) <= 4
                                    && std::abs (c.getPerceivedBrightness()-bg.getPerceivedBrightness()) > .4f)
                                    ++changed;
                            }
                        visible &= changed >= 8;
                    }
            }
        }
        check (styles == 18 && visible && contained,
               "All picker corners remain visible without touching neighbouring controls");
    }

    void testHistory()
    {
        originalLook();
        int created = 0, saved = 0, gainWrites = 0;
        ModuleWorkspace ws;
        ws.setSize (1200, 900);
        ws.setModuleFactory ([&] (ModuleType type)
        {
            ++created;
            return std::make_unique<ModulePanel> (type);
        });
        auto* first = ws.addModuleByType (ModuleType::spectrum);
        auto* second = ws.addModuleByType (ModuleType::oscilloscope);
        if (first == nullptr || second == nullptr) { check (false, "Module factory"); return; }
        const auto secondId = second->getModuleId();
        const Bounds a { 8, 16, 420, 260 }, b { 460, 16, 460, 300 };
        const Bounds c { 16, 56, 560, 360 }, d { 584, 56, 560, 360 };
        first->setBounds (a);
        second->setBounds (b);
        ws.setInputGainDb (3.f);
        ws.flushPendingLayoutChange();
        ws.resetUndoHistory();
        ws.onLayoutChanged = [&] { ++saved; };
        ws.onInputGainChanged = [&] (float) { ++gainWrites; };
        const Look opening;
        const auto initial = ws.saveLayoutTree();

        ws.beginAppearancePreview();
        check (! ws.appearanceColoursOrStyleChanged(), "No quick restore until a visual change");
        check (ws.previewVisualStyle (menu::classic) && ws.previewVisualStyle (menu::mercury),
               "Switch both finish families during a single visit");
        const Look paired;
        check (ws.previewVisualPalette (Colour::starlight) && ! menu::matchColours()
               && ws.previewVisualStyle (menu::matchColoursItem) && paired.current(),
               "Manual colour clears pairing and rechecking it restores the current style's colours");
        ws.previewVisualPalette (Colour::starlight);
        PinkXP::setFollowsThemeIcon (true);
        first->setBounds (c);
        second->setBounds (d);
        ws.finishArrangementChange();
        ws.flushPendingLayoutChange();
        check (saved == 0 && ! ws.canUndo() && ! ws.canRestoreVisualStyle()
               && ! ws.isPresetRestoreBannerVisible() && ! PalettePanel::canUndoPreviousPalette(),
               "Live previews leave all history and persistence untouched");
        check (ws.appearanceColoursOrStyleChanged(), "Quick restore is available before Apply");
        ws.restoreAppearanceColoursAndStyle();
        check (! ws.appearanceColoursOrStyleChanged() && opening.current()
               && first->getBounds() == c && second->getBounds() == d && ! ws.canUndo() && saved == 0,
               "In-panel restore resets colours, finish and preferences, keeping live arrangement edits");
        check (ws.previewVisualStyle (menu::mercury) && ws.appearanceColoursOrStyleChanged(),
               "Still previewing after restoring in place");
        ws.endAppearancePreview (false);
        ws.flushPendingLayoutChange();
        check (opening.current() && initial.isEquivalentTo (ws.saveLayoutTree()) && saved == 0
               && ! ws.canUndo() && ! ws.canRedo() && ! ws.isStatusToastActive(),
               "Cancel restores custom palette, pairing, icon, both finishes and exact geometry silently");

        ws.beginAppearancePreview();
        ws.previewVisualStyle (menu::classic);
        ws.previewVisualStyle (menu::mercury);
        ws.previewVisualPalette (Colour::starlight);
        PinkXP::setFollowsThemeIcon (true);
        first->setBounds (c);
        second->setBounds (d);
        ws.endAppearancePreview (true);
        ws.flushPendingLayoutChange();
        const Look applied;
        check (saved == 1 && ws.getUndoDepth() == 1 && ! ws.canRedo() && ! menu::matchColours()
               && first->getBounds() == c && second->getBounds() == d,
               "Apply commits the actual final frames with one save and one undo step");
        ws.setLayoutLocked (true);
        check (! ws.undo() && ws.getUndoDepth() == 1 && applied.current() && first->getBounds() == c,
               "Layout lock protects the whole mixed step");
        ws.setLayoutLocked (false);
        check (ws.undo() && opening.current() && initial.isEquivalentTo (ws.saveLayoutTree())
               && ws.getModule (0) == first && ws.getModule (1) == second && ! ws.canUndo(),
               "One undo restores the entire visit in place");
        ws.beginAppearancePreview();
        first->setBounds (c);
        first->setBounds (a);
        ws.endAppearancePreview (true);
        check (! ws.canUndo() && ws.getRedoDepth() == 1, "Apply after returning to original keeps the redo branch");
        check (ws.redo() && applied.current() && first->getBounds() == c && second->getBounds() == d
               && created == 2 && gainWrites == 0 && ws.getInputGainDb() == 3.f,
               "One redo reuses both live panels and never rewrites the input gain");

        // A real layout entry between two appearance visits replaces an object.
        // Older entries must still target the recovered module by its stable ID.
        ws.removeModule (*second);
        ws.beginAppearancePreview();
        ws.previewVisualStyle (menu::luna);
        ws.endAppearancePreview (true);
        const Look finalLook;
        check (ws.getUndoDepth() == 3 && ws.undo() && ws.getNumModules() == 1 && applied.current()
               && ws.undo() && ws.getNumModules() == 2 && created == 3
               && ws.getModule (1)->getModuleId() == secondId && ws.getModule (1)->getBounds() == d,
               "Undo a second visit and a module deletion independently");
        check (ws.undo() && opening.current() && ws.getModule (0) == first && first->getBounds() == a
               && ws.getNumModules() == 2 && ws.getModule (1)->getBounds() == b && created == 3,
               "Earlier arrangement finds the recovered ID without rebuilding the module");
        check (ws.redo() && applied.current() && ws.redo() && ws.getNumModules() == 1
               && ws.redo() && finalLook.current() && created == 3, "Redo the entire mixed sequence");

        ws.setLayoutLocked (true);
        ws.beginAppearancePreview();
        ws.previewVisualPalette (Colour::jungle);
        ws.endAppearancePreview (true);
        check (ws.undo() && finalLook.current() && ws.redo() && PinkXP::getCurrentThemeId() == Colour::jungle,
               "Pure colour steps remain reversible under a layout lock");
    }

    void testPalettePage()
    {
        originalLook();
        ModuleWorkspace ws;
        ws.setSize (1200, 900);
        ws.setVisible (true);
        const Look opening;
        PalettePanel::capturePreviousPaletteSnapshot();
        PinkXP::applyTheme (Colour::starlight);
        const Look before;
        ws.beginAppearancePreview();
        ws.openPaletteForOnboarding();
        PalettePanel* panel = nullptr;
        for (auto* child : ws.getChildren())
            if (auto* candidate = dynamic_cast<PalettePanel*> (child)) panel = candidate;
        juce::Button* random = nullptr;
        if (panel != nullptr)
            for (auto* child : panel->getChildren())
                if (auto* b = dynamic_cast<juce::Button*> (child); b && b->getButtonText() == "Random")
                    random = b;
        if (random == nullptr || ! random->onClick)
        {
            ws.endAppearancePreview (false);
            check (false, "Real palette controls are present");
            return;
        }
        auto& localUndo = panel->getUndoPaletteButtonForTest();
        check (ws.appearancePaletteOpen() && ! panel->isFloating() && ! localUndo.isEnabled(),
               "The embedded palette starts with empty history despite an existing global entry");
        random->onClick();
        check (localUndo.isEnabled() && ! menu::matchColours() && PinkXP::isCustomThemeActive(),
               "A real random palette edit creates a local step");
        ws.closePaletteForOnboarding();
        check (! ws.appearancePaletteOpen() && ! ws.canUndo(), "Closing the palette leaves its parent visit pending");
        ws.openPaletteForOnboarding();
        if (localUndo.onClick) localUndo.onClick();
        check (PinkXP::getCurrentThemeId() == Colour::starlight && ! localUndo.isEnabled(),
               "Local undo survives returning to the palette page");
        random->onClick();
        ws.endAppearancePreview (false);
        check (! ws.appearancePaletteOpen() && before.current() && ! ws.canUndo()
               && PalettePanel::undoPreviousPalette() && opening.current() && ! PalettePanel::canUndoPreviousPalette(),
               "Parent cancellation closes the child and keeps the older global undo intact");
        ws.beginAppearancePreview();
        ws.openPaletteForOnboarding();
        random->onClick();
        const Look edited;
        ws.closePaletteForOnboarding();
        ws.endAppearancePreview (true);
        check (ws.getUndoDepth() == 1 && ws.undo() && opening.current() && ws.redo() && edited.current()
               && ! PalettePanel::canUndoPreviousPalette(), "Child edits commit as a single parent step");
    }

    void testFooterVisit()
    {
        originalLook();
        const Look opening;
        ModuleWorkspace ws;
        ws.setSize (1100, 720);
        ws.previewVisualStyle (menu::classic);
        ws.finishVisualPreview();
        const Look footer;
        check (ws.canRestoreVisualStyle(), "The footer keeps its quick restore");
        ws.beginAppearancePreview();
        ws.previewVisualStyle (menu::mercury);
        ws.previewVisualPalette (Colour::starlight);
        ws.endAppearancePreview (false);
        check (footer.current() && ! ws.canUndo() && ! ws.isPresetRestoreBannerVisible()
               && ws.canRestoreVisualStyle() && ws.selectVisualStyle (menu::restoreStyleItem)
               && opening.current() && ! PalettePanel::canUndoPreviousPalette(),
               "Cancelling the appearance editor preserves the prior footer restore exactly once");
    }

    void testPaletteChoice()
    {
        originalLook();
        ModuleWorkspace ws;
        ws.setSize (1100, 720);
        check (menu::matchColours() && ! menu::themePaletteSelected(),
               "An older desk with a different custom palette never displays a false theme selection");
        bool exclusive = true;
        for (const auto skin : {Skin::pixelClassic, Skin::neon, Skin::crt})
        {
            PinkXP::applySkin (skin);
            PinkXP::applyMatchingSkinPalette();
            const auto id = PinkXP::getCurrentThemeId();
            const auto before = PinkXP::getCurrentThemeSpec();
            const Look linked;
            ws.beginAppearancePreview();
            exclusive &= menu::themePaletteSelected() && ! menu::fixedPaletteSelected (id)
                      && ws.previewVisualPalette (id) && menu::fixedPaletteSelected (id)
                      && ! menu::matchColours() && ! y2k::prefs::getBool (menu::matchColoursPref, true)
                      && before.canonicalEquals (PinkXP::getCurrentThemeSpec())
                      && ws.appearanceColoursOrStyleChanged();
            const auto fixed = PinkXP::getAppearanceGeneration();
            exclusive &= ws.previewVisualPalette (id) && fixed == PinkXP::getAppearanceGeneration()
                      && ws.previewVisualStyle (menu::matchColoursItem)
                      && y2k::prefs::getBool (menu::matchColoursPref, false)
                      && menu::themePaletteSelected() && ! menu::fixedPaletteSelected (id)
                      && linked.current() && ! ws.appearanceColoursOrStyleChanged();
            const auto paired = PinkXP::getAppearanceGeneration();
            exclusive &= ws.previewVisualStyle (menu::matchColoursItem)
                      && paired == PinkXP::getAppearanceGeneration() && ws.previewVisualPalette (id);
            ws.endAppearancePreview (false);
            exclusive &= linked.current() && ! PalettePanel::canUndoPreviousPalette() && ! ws.canUndo();
        }
        check (exclusive, "All three matching built-ins remember explicit selection and cancel without global history");
    }
}

int main()
{
   #if JUCE_WINDOWS
    _putenv_s ("Y2KM_TEST_MODE", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
   #endif
    juce::ScopedJuceInitialiser_GUI init;
    y2k::ui::ModuleStickyBackup::setEnabled (false);
    PinkXP::setUiScale (1.f);
    testHistory();
    testPalettePage();
    testFooterVisit();
    testPaletteChoice();
    testPaletteMarks();
    testPickerCorners();
    std::cout << "APPEARANCE_HISTORY_FAILURES=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
