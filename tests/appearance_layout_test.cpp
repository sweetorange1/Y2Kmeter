#include "source/ui/AppearanceLayout.h"
#include <iostream>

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

    check (plan (area, {}, A::grid).empty(), "Empty layout unavailable");
    check (plan (area, makeBoxes (1), A::left).empty() && plan (area, makeBoxes (1), A::grid) == Layout { area },
           "One meter can fill the desk without a fake second region");
    for (auto canvas : { Rect (5, 3, 1131, 613), Rect (425, 1107), Rect (1783, 321) })
        for (int n : { 2, 3, 4, 5, 6, 7, 8, 9, 13, 18 })
            for (auto kind : { A::grid, A::left, A::top, A::right })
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
    check (plan (Rect (127, 64), two, A::grid).empty(), "Infeasible plans do not shrink below minimum");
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
    for (auto kind : { A::right, A::top, A::left, A::grid, A::right })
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
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    testGeometry();
    testWorkspace();
    if (failures == 0) std::cout << "APPEARANCE_LAYOUT_OK\n";
    return failures == 0 ? 0 : 1;
}
