#include "source/ui/AppearanceLayout.h"
#include "source/ui/AppearancePanel.h"
#include "source/ui/SkinVariantMenu.h"
#include <iostream>

struct AppearancePanelTest
{
    static void begin (AppearancePanel& panel, juce::Component& button) { panel.beginSession (button); }
};

namespace
{
using namespace y2k::appearance;
using Rect = juce::Rectangle<int>;
using Boxes = std::vector<ModuleBox>;
using A = Arrangement;
int failures = 0;

void check (bool ok, const char* name)
{
    if (ok) return;
    ++failures;
    std::cerr << "[FAIL] " << name << '\n';
}

bool valid (Rect canvas, const Boxes& boxes, const Layout& result)
{
    long long covered = 0;
    if (result.empty() || result.size() != boxes.size()) return false;
    for (size_t i = 0; i < result.size(); ++i)
    {
        auto r = result[i];
        if (! canvas.contains (r) || r.isEmpty() || r.getWidth() < boxes[i].minimum.x
            || r.getHeight() < boxes[i].minimum.y) return false;
        covered += (long long) r.getWidth() * r.getHeight();
        for (size_t prior = 0; prior < i; ++prior)
            if (r.intersects (result[prior])) return false;
    }
    return covered == (long long) canvas.getWidth() * canvas.getHeight();
}

Boxes makeBoxes (int n)
{
    Boxes boxes;
    for (int i = 0; i < n; ++i)
        boxes.push_back ({ { 9 + i % 3 * 310, 11 + i / 3 * 202 + i % 3, 290, 192 },
                           { 64 + i % 4 * 9, 64 + i % 3 * 7 } });
    return boxes;
}

void testGeometry()
{
    const Rect area { 0, 0, 1136, 640 };
    auto boxes = makeBoxes (6);
    const auto original = plan (area, boxes, A::original);
    const auto grid = plan (area, boxes, A::grid);
    const auto left = plan (area, boxes, A::left);
    const auto top = plan (area, boxes, A::top);
    const auto right = plan (area, boxes, A::right);
    check (original.size() == 6 && original[0] == boxes[0].bounds && original[5] == boxes[5].bounds,
           "Original retains exact non-grid coordinates");
    const bool fits = valid (area, boxes, grid) && valid (area, boxes, left)
                   && valid (area, boxes, top) && valid (area, boxes, right);
    check (fits, "All four templates fit the six-meter desk");
    if (fits)
    {
        check (grid[0].getY() == grid[2].getY() && grid[2].getY() < grid[3].getY()
               && grid[0].getX() == grid[3].getX() && grid[3].getX() < grid[4].getX()
               && std::abs (grid[0].getWidth() - grid[1].getWidth()) <= 1, "Grid is three by two");
        check (left[0].getWidth() > left[1].getWidth() && left[0].getHeight() > left[1].getHeight()
               && left[0].getX() == left[3].getX() && left[3].getY() > left[4].getY(), "Left main meter");
        check (right[2].getWidth() > right[1].getWidth() && right[2].getHeight() > right[1].getHeight()
               && right[2].getX() == right[5].getX() && right[5].getY() > right[4].getY(), "Right main meter");
        check (top[0].getWidth() > top[1].getWidth() && top[0].getHeight() > top[2].getHeight()
               && top[0].getY() == top[1].getY() && top[2].getY() == top[5].getY(), "Top splits two over four");
        Boxes staggered = boxes;
        for (size_t i = 0; i < boxes.size(); ++i) staggered[i].bounds = left[i];
        check (plan (area, staggered, A::grid) == grid, "Staggered second row reads from left to right");
        std::swap (boxes[0], boxes[5]);
        const auto shuffled = plan (area, boxes, A::left);
        check (shuffled.size() == 6 && shuffled[5] == left[0] && shuffled[0] == left[5],
               "Visual reading order takes priority over creation order");
    }

    boxes = makeBoxes (6);
    const auto rows = plan (area, boxes, A::rows);
    const auto columns = plan (area, boxes, A::columns);
    const auto hero = plan (area, boxes, A::hero);
    check (valid (area, boxes, rows) && rows.front().getWidth() == area.getWidth()
           && rows.back().getWidth() == area.getWidth() && rows.front().getBottom() == rows[1].getY(),
           "Rows give each meter a full horizontal strip");
    check (valid (area, boxes, columns) && columns.front().getHeight() == area.getHeight()
           && columns.back().getHeight() == area.getHeight() && columns[1].getRight() == columns[2].getX(),
           "Columns give each meter a full vertical strip");
    check (valid (area, boxes, hero) && hero[0] == Rect (0, 0, 1136, 320)
           && hero[1].getY() == 320 && hero != top, "Hero spans the top, distinct from a weighted top row");
    const Rect compact { 3, 11, 285, 202 };
    check (valid (compact, boxes, plan (compact, boxes, A::rows))
           && valid (compact, boxes, plan (compact, boxes, A::columns)),
           "Both strip layouts wrap when the desk is too small for six whole strips");

    const auto firstRoll = plan (area, boxes, A::random, 84);
    bool variedCuts = false;
    for (int seed = 0; seed < 32; ++seed)
    {
        const auto roll = plan (area, boxes, A::random, seed);
        check (valid (area, boxes, roll), "Random cuts respect each meter's minimum and cover the canvas");
        check (roll == plan (area, boxes, A::random, seed), "Same seed reproduces every edge and module index");
        if (roll.size() == boxes.size() && firstRoll.size() == boxes.size())
            variedCuts |= roll[0].withZeroOrigin() != firstRoll[0].withZeroOrigin();
    }
    check (variedCuts, "Random changes the shape of the tiles as well as their order");
    check (plan (area, {}, A::grid).empty(), "Empty layout unavailable");
    check (plan (area, makeBoxes (1), A::left).empty() && plan (area, makeBoxes (1), A::grid) == Layout { area },
           "One meter can fill the desk without a fake second region");
    for (auto kind : { A::rows, A::columns, A::hero, A::random })
        check (plan (area, makeBoxes (1), kind).empty(), "A single meter does not advertise redundant layouts");
    for (auto canvas : { Rect (5, 3, 1131, 613), Rect (425, 1107), Rect (1783, 321) })
        for (int n : { 2, 3, 4, 5, 6, 7, 8, 9, 13, 18 })
            for (auto kind : { A::grid, A::left, A::top, A::right, A::rows, A::columns, A::hero, A::random })
            {
                const auto entries = makeBoxes (n);
                const auto result = plan (canvas, entries, kind);
                check (valid (canvas, entries, result), "Variable module count and aspect ratio");
                check (result == plan (canvas, entries, kind), "Deterministic preview");
            }

    boxes = makeBoxes (6);
    boxes[0].minimum = { 505, 321 };
    boxes[4].minimum = { 266, 117 };
    check (valid (area, boxes, plan (area, boxes, A::grid)), "Redistribution respects odd minimum dimensions");
    const Boxes two { { { 1, 1, 20, 20 }, { 64, 64 } }, { { 22, 1, 20, 20 }, { 64, 64 } } };
    check (valid ({ 128, 64 }, two, plan (Rect (128, 64), two, A::grid)), "Tight fit shares an edge");
    const Rect odd { 3, 7, 131, 69 };
    auto precise = two;
    precise[0].minimum = { 67, 69 };
    check (valid (odd, precise, plan (odd, precise, A::grid)), "An exact fit uses off-grid pixels, including the outer edges");
    const auto tight = plan (odd, precise, A::random, 6);
    const auto flipped = plan (odd, precise, A::random, 7);
    check (valid (odd, precise, tight) && valid (odd, precise, flipped) && tight != flipped,
           "A random redraw can swap meters even when no divider can move");
    for (auto kind : { A::grid, A::rows, A::columns, A::hero, A::random })
        check (plan (Rect (127, 64), two, kind).empty(), "Infeasible plans do not shrink below minimum");
}

void testPluginRecall()
{
    auto a = PinkXP::createInstanceStyle();
    auto b = PinkXP::createInstanceStyle();
    const juce::UICallbackContext::Scope first (a);
    PinkXP::applySkin (PinkXP::SkinId::purikura);
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
    const auto inkA = PinkXP::ink;
    const auto rampA = PinkXP::chartRamp[4];
    int notifications = 0;
    auto token = PinkXP::subscribeThemeChanged ([&] { ++notifications; });
    {
        const juce::UICallbackContext::Scope second (b);
        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        check (PinkXP::ink != inkA && PinkXP::chartRamp[4] != rampA, "Second editor uses its own colours");
    }
    PinkXP::unsubscribeThemeChanged (token);
    check (notifications == 0 && PinkXP::getCurrentSkin() == PinkXP::SkinId::purikura
           && PinkXP::getCurrentThemeId() == PinkXP::ThemeId::bubblegum
           && PinkXP::ink == inkA && PinkXP::chartRamp[4] == rampA, "Nested editor restores first skin and colours");

    ModuleWorkspace initial;
    initial.setPluginHostMode (true);
    initial.setSize (700, 440);
    const auto canvas = initial.getCanvasArea(); // excludes the workspace toolbar
    for (int i = 0; i < 4; ++i)
    {
        auto p = std::make_unique<ModulePanel> (ModuleType::spectrum);
        const auto w = canvas.getWidth() / 2, h = canvas.getHeight() / 2;
        p->setBounds (canvas.getX() + w * (i % 2), canvas.getY() + h * (i / 2), w, h);
        initial.addModule (std::move (p), false);
    }

    ModuleWorkspace ws;
    ws.setPluginHostMode (true);
    ws.setSize (initial.getWidth(), initial.getHeight());
    ws.setModuleFactory ([] (ModuleType t) { return std::make_unique<ModulePanel> (t); });
    check (ws.loadLayoutFromTree (initial.saveLayoutTree()), "Restore plug-in workspace");
    auto geometry = [&]
    {
        std::vector<Rect> result;
        for (const auto& child : ws.saveLayoutTree (false))
            if (child.hasType ("Module"))
                result.emplace_back ((int) child["x"], (int) child["y"], (int) child["w"], (int) child["h"]);
        return result;
    };
    const auto saved = geometry();
    ws.setSize (1280, 664);
    check (saved.size() == 4 && geometry() != saved, "First restored resize fills the larger canvas");
    ws.setSize (initial.getWidth(), initial.getHeight());
    check (geometry() == saved, "First resize round trip preserves saved bounds");
    for (auto size : { Rect (70, 50), Rect (700, 50), Rect (80, 404) })
    {
        ws.setSize (size.getWidth(), size.getHeight());
        check (geometry() == saved, "Host thumbnail dimensions cannot overwrite module positions");
        ws.setSize (initial.getWidth(), initial.getHeight());
        check (geometry() == saved, "Restore from transient thumbnail");
    }
}

void testWorkspace()
{
    juce::TemporaryFile sticker (juce::String (".png"));
    {
        juce::Image image (juce::Image::ARGB, 32, 32, true, juce::SoftwareImageType {});
        image.clear (image.getBounds(), juce::Colours::hotpink);
        auto out = sticker.getFile().createOutputStream();
        check (out && juce::PNGImageFormat().writeImageToStream (image, *out), "Temporary sticker fixture");
    }
    int factoryCalls = 0, sourceEvents = 0, gainEvents = 0;
    ModuleWorkspace ws;
    ws.setSize (1136, 674);
    ws.setModuleFactory ([&] (ModuleType type)
    {
        ++factoryCalls;
        return std::make_unique<ModulePanel> (type);
    });
    check (reason (ws, A::grid) == Block::empty, "Empty workspace has no actions");
    std::vector<ModulePanel*> identity;
    const auto boxes = makeBoxes (6);
    for (int i : { 3, 1, 2, 0, 5, 4 })
    {
        auto p = std::make_unique<ModulePanel> (ModuleType::spectrum);
        p->setBounds (boxes[i].bounds);
        p->setMinSize (boxes[i].minimum.x, boxes[i].minimum.y);
        identity.push_back (&ws.addModule (std::move (p), false));
    }
    ws.filesDropped ({ sticker.getFile().getFullPathName() }, 500, 400);
    const auto perler = ws.saveLayoutTree().getChildWithName ("Perler");
    check (perler.isValid(), "Fixture contains a live sticker");
    ModuleWorkspace::FloatingState detached { ModuleType::winampPlayer, Rect (15, 20, 275, 348),
                                             Rect (240, 60, 275, 348), juce::ValueTree ("state") };
    ws.restoreFloatingModuleStates ({ { "player", detached } });
    const auto floating = ws.saveFloatingModulesTree();
    juce::Array<ModuleWorkspace::AudioSourceItem> items;
    items.add ({ "Meter test", "loopback:test", true });
    ws.setAudioSourceItems (items, "loopback:test");
    ws.setInputGainDb (6.0f);
    ws.onInputGainChanged = [&] (float) { ++gainEvents; };
    ws.onAudioSourceChanged = [&] (const juce::String&, bool) { ++sourceEvents; };
    ws.resetUndoHistory();
    auto current = [&] { return plan (ws, A::original); };
    Boxes live;
    for (auto* panel : identity)
        live.push_back ({ panel->getBounds(), { panel->getMinWidth(), panel->getMinHeight() } });
    const auto baseline = current();
    const auto left = plan (ws, A::left);
    const auto right = plan (ws, A::right);
    check (left.size() == 6 && right.size() == 6 && baseline != left && baseline != right,
           "Detached player does not disable rearranging docked meters");
    check (current() == baseline && ! ws.canUndo(), "Computing candidates has no side effects");
    auto bad = baseline;
    bad.pop_back();
    check (plan (ws, A::top, nullptr, &bad).empty(), "Reject stale baseline after module count changes");
    check (! apply (ws, A::left, right) && current() == baseline, "A stale preview cannot change a single panel");

    ws.beginAppearancePreview();
    check (apply (ws, A::left, left, &baseline) && current() == left, "Preview moves existing modules only");
    for (auto kind : { A::right, A::top, A::left, A::rows, A::columns, A::hero, A::grid, A::right })
    {
        const auto next = plan (ws, kind, nullptr, &baseline);
        check (apply (ws, kind, next, &baseline) && current() == next, "Live preview can cycle arrangements");
        check (valid (ws.getCanvasArea(), live, current()), "Applied panels tile the entire canvas without gaps or overlaps");
    }
    check (current() == right && plan (ws, A::original, nullptr, &baseline) == baseline,
           "Successive previews preserve the opening visual order");
    ws.endAppearancePreview (false);
    check (current() == baseline && ! ws.canUndo(), "Cancel restores exact coordinates and no history");

    ws.beginAppearancePreview();
    check (apply (ws, A::right, right, &baseline), "Commit accepted");
    ws.endAppearancePreview (true);
    check (current() == right && ws.getUndoDepth() == 1, "One appearance commit creates one undo step");
    ws.setLayoutLocked (true);
    check (reason (ws, A::left) == Block::locked && ! apply (ws, A::left, left)
           && ! ws.undo() && current() == right, "Layout lock blocks both apply and structural undo");
    ws.setLayoutLocked (false);
    check (ws.undo() && current() == baseline && ! ws.canUndo(), "Undo restores opening geometry");
    check (ws.redo() && current() == right, "Redo restores applied geometry");
    ws.beginAppearancePreview();
    int seed = 42;
    auto randomLayout = plan (ws, A::random, nullptr, &right, seed);
    check (! apply (ws, A::random, randomLayout, &right, seed ^ 1) && current() == right,
           "A mismatched random preview seed cannot mutate the workspace");
    check (apply (ws, A::random, randomLayout, &right, seed) && current() == randomLayout,
           "Random selection uses the geometry displayed on the card");
    for (int i = 0; i < 12; ++i)
    {
        const int next = nextRandomSeed (ws, right, seed);
        const auto rolled = plan (ws, A::random, nullptr, &right, next);
        check (rolled != randomLayout && valid (ws.getCanvasArea(), live, rolled)
               && apply (ws, A::random, rolled, &right, next) && current() == rolled,
               "Repeated random clicks change the arrangement while respecting the opening order and current minima");
        randomLayout = rolled;
        seed = next;
    }
    check (current() == plan (ws, A::random, nullptr, &right, seed) && ws.getUndoDepth() == 1,
           "Refreshing a random preview neither rerolls nor adds undo steps");
    ws.endAppearancePreview (true);
    check (current() == randomLayout && ws.getUndoDepth() == 2 && ws.undo() && current() == right
           && ws.redo() && current() == randomLayout, "One undo and redo recover the exact random preview");
    ws.setLayoutLocked (true);
    check (reason (ws, A::random, &right, seed) == Block::locked
           && ! apply (ws, A::random, randomLayout, &right, seed) && current() == randomLayout,
           "Layout lock rejects random changes without side effects");
    ws.setLayoutLocked (false);
    check (factoryCalls == 0 && ws.getNumModules() == 6, "Neither layout nor undo invokes the module factory");
    for (int i = 0; i < std::min (6, ws.getNumModules()); ++i)
        check (ws.getModule (i) == identity[(size_t) i], "Pointers and workspace indices survive");
    check (ws.getSelectedAudioSourceId() == "loopback:test" && ws.getInputGainDb() == 6.0f
           && sourceEvents == 0 && gainEvents == 0, "Audio source and gain stay untouched");
    check (ws.saveLayoutTree().getChildWithName ("Perler").isEquivalentTo (perler)
           && ws.saveFloatingModulesTree().isEquivalentTo (floating), "Sticker and detached player stay untouched");

    ws.setPluginHostMode (true);
    check (reason (ws, A::grid) == Block::unavailable, "Plugin layout blocked");
    ws.setPluginHostMode (false);
    ws.setStickActive (true, 2);
    check (reason (ws, A::grid) == Block::unavailable, "Docking layout blocked");
    ws.setStickActive (false);
    ws.isAppearanceExportBusy = [] { return true; };
    check (reason (ws, A::grid) == Block::unavailable && ! apply (ws, A::left, left),
           "Export prevents both planning and stale commits");
    ws.isAppearanceExportBusy = {};
    ws.setHideRestoreBannerForCapture (true);
    check (reason (ws, A::grid) == Block::unavailable, "Capture layout blocked");
    ws.setHideRestoreBannerForCapture (false);
    ws.getModule (0)->setMinSize (1400, 200);
    check (reason (ws, A::grid) == Block::tooSmall, "Infeasible workspace reports its size constraint");
    for (auto type : { ModuleType::winampPlayer, ModuleType::virtuPet })
    {
        ModuleWorkspace fixed;
        fixed.setSize (900, 600);
        fixed.addModule (std::make_unique<ModulePanel> (type));
        check (reason (fixed, A::grid) == Block::fixed, "Fixed player or pet cannot be resized");
    }
}

void testStyleGrid()
{
    namespace menu = y2k::ui::skinMenu;
    const auto& choices = menu::browseOrder();
    const auto scale = PinkXP::uiScale();
    check (choices.size() == 18, "All finishes appear in both pickers");
    for (auto zoom : { .75f, 1.f, 1.3f })
        for (bool plugin : { false, true })
        {
            PinkXP::setUiScale (zoom);
            ModuleWorkspace ws;
            ws.setPluginHostMode (plugin);
            ws.setSize (plugin ? 360 : 1100, 620);
            AppearancePanel panel (ws);
            if (plugin) panel.setSize (PinkXP::ui (360), panel.getHeight());
            const int opening = menu::currentChoice();
            const auto palette = PalettePanel::currentPalette();
            AppearancePanelTest::begin (panel, ws);

            auto button = [&] (auto& self, juce::Component& root, const juce::String& id) -> juce::Button*
            {
                if (auto* b = dynamic_cast<juce::Button*> (root.findChildWithID (id))) return b;
                for (auto* child : root.getChildren())
                    if (auto* b = self (self, *child, id)) return b;
                return nullptr;
            };
            Layout placed;
            for (int id : choices)
            {
                auto* card = button (button, panel, "appearance-style-" + juce::String (id));
                if (! card || ! card->isVisible() || ! card->isEnabled() || ! card->onClick)
                {
                    check (false, "Each style has a live and visible card");
                    continue;
                }
                const auto r = panel.getLocalArea (card, card->getLocalBounds());
                check (r.getHeight() >= PinkXP::ui (42) && r.getWidth() >= PinkXP::ui (102)
                       && panel.getLocalBounds().contains (r), "Style preview and label fit at each scale");
                for (auto previous : placed) check (! r.intersects (previous), "Style cards never overlap");
                placed.push_back (r);
                card->onClick();
                check (card->getToggleState() && menu::currentChoice() == id
                       && card->getTooltip() == menu::currentName(), "Name, selection and preview agree");
            }
            if (auto* restore = button (button, panel, "appearance-restore"); restore && restore->onClick)
                restore->onClick();
            check (menu::currentChoice() == opening && PalettePanel::samePalette (palette, PalettePanel::currentPalette()),
                   "Restore recovers the original style and palette");
            ws.previewVisualStyle (menu::choiceId (PinkXP::SkinId::midnightVCD, 0));
            check (panel.dismiss() && menu::currentChoice() == opening
                   && PalettePanel::samePalette (palette, PalettePanel::currentPalette()), "Cancel reverts the full visit");
        }
    PinkXP::setUiScale (scale);
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    testGeometry();
    testPluginRecall();
    testWorkspace();
    testStyleGrid();
    if (failures == 0) std::cout << "APPEARANCE_LAYOUT_OK\n";
    return failures == 0 ? 0 : 1;
}
