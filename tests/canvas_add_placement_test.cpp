#include "source/ui/CanvasAddPlacement.h"
#include "source/ui/CanvasFillPlan.h"
#include <iostream>

int main()
{
    using namespace y2k::canvas;
    const Rect desk { 0, 0, 1120, 624 };
    const Rect gap { 376, 312, 368, 312 };
    const Point minHot { 148, 60 }, normal { 384, 256 }, minMeter { 128, 96 };
    int failures = 0;
    const auto check = [&] (bool passed, const char* what)
    {
        if (! passed) { std::cerr << "FAIL " << what << '\n'; ++failures; }
    };
    juce::Random rng (390);
    for (int n = 0; n < 12000; ++n)
    {
        const auto area = Rect (7, 13, 64 + rng.nextInt (4033), 64 + rng.nextInt (2241));
        auto tiles = fillPlan (area, rng);
        int pixels = 0;
        bool valid = ! tiles.empty() && tiles.size() <= 16;
        for (size_t i = 0; i < tiles.size(); ++i)
        {
            const auto tile = tiles[i];
            valid &= area.contains (tile) && tile.getWidth() >= 64 && tile.getHeight() >= 64;
            pixels += tile.getWidth() * tile.getHeight();
            for (size_t j = 0; j < i; ++j) valid &= ! tile.intersects (tiles[j]);
        }
        check (valid && pixels == area.getWidth() * area.getHeight(), "Random fill partitions every pixel exactly once");
    }
    auto empty = spaces (desk, {});
    check (buttonRegion (empty, minHot, {}, false).getCentre() == desk.getCentre(), "empty centre");
    check (placeAtPoint (desk, { 72, 40 }, normal, minMeter, 8) == Rect (0, 0, 384, 256),
           "direct insertion on an empty desk stays at the click and uses the default size");
    check (placeAtPoint (desk, { 1119, 623 }, normal, minMeter, 8) == Rect (736, 368, 384, 256),
           "edge click keeps the full meter inside the canvas");
    check (placeAtPoint ({ 0, 0, 153, 111 }, { 120, 80 }, normal, minMeter, 8) == Rect (153, 111)
           && placeAtPoint ({ 0, 0, 127, 111 }, {}, normal, minMeter, 8).isEmpty(),
           "only the window can constrain direct placement, respecting minimum dimensions");
    check (placeAtPoint (desk, { 450, 300 }, { 400, 300 }, minMeter, 8).getHeight() == 300,
           "direct placement preserves an off-grid default size");
    auto first = place (desk, empty, desk.getCentre(), normal, minMeter, 8);
    check (! first.overlap && first.bounds == desk, "presets can fill the empty canvas");
    const Rect odd { 0, 0, 1137, 619 };
    check (place (odd, { odd }, odd.getCentre(), normal, minMeter, 8).bounds == Rect (0, 0, 1136, 616),
           "same inward snap as title double-click on non-grid window edges");

    const Regions modules { { 0, 0, 1120, 312 }, { 0, 312, 376, 312 }, { 744, 312, 376, 312 } };
    const auto available = spaces (desk, modules);
    check (buttonRegion (available, minHot, { 390, 362 }, true) == gap, "pointer in gap");
    check (buttonRegion (available, minHot, { 710, 567 }, true) == gap, "stable centre");
    check (buttonRegion (available, minHot, { 350, 567 }, true).isEmpty(), "hover only");
    const auto direct = placeAtPoint (desk, { 240, 160 }, normal, minMeter, 8);
    check (direct == Rect (48, 32, 384, 256) && ! direct.intersects (gap),
           "direct placement over a meter ignores the available gap");
    const auto edge = placeAtPoint (desk, { 384, 320 }, normal, minMeter, 8);
    check (edge == Rect (192, 192, 384, 256) && edge.intersects (modules[0]) && edge.intersects (gap),
           "direct placement in a gap can overlap its neighbours");
    auto drop = place (desk, available, gap.getCentre(), normal, minMeter, 8);
    check (! drop.overlap && gap == drop.bounds, "fill gap in both directions beyond preferred height");
    auto menu = place (desk, available, { 100, 20 }, normal, minMeter, 8);
    check (! menu.overlap && gap == menu.bounds, "preset placement can find free space away from its anchor");
    check (place (desk, available, gap.getCentre(), normal, { 384, 128 }, 8).overlap, "respect minimum");

    const auto full = spaces (desk, { desk });
    check (buttonRegion (full, minHot, {}, false).isEmpty(), "full has no hot area");
    auto overlap = place (desk, full, desk.getCentre(), normal, minMeter, 8);
    check (overlap.overlap && overlap.bounds == Rect (368, 184, 384, 256),
           "direct overlap keeps the default size instead of covering the whole desk");
    check (place ({ 0, 0, 120, 80 }, {}, {}, normal, minMeter, 8).bounds.isEmpty(), "window too small");
    auto slit = spaces (desk, { { 0, 0, 611, 624 }, { 620, 0, 500, 624 } });
    check (buttonRegion (slit, minHot, {}, false).isEmpty(), "fragment has no hot area");
    check (place (desk, slit, { 612, 170 }, normal, minMeter, 8).overlap, "a slit too narrow for the module falls back to stacking");
    const auto separated = spaces (desk, { { 170, 0, 100, 624 } });
    check (place (desk, separated, { 78, 120 }, normal, minMeter, 8).bounds == Rect (0, 0, 168, 624),
           "clicked gap beats a bigger disconnected gap");
    check (place (desk, separated, { 169, 120 }, normal, minMeter, 8).bounds == Rect (0, 0, 168, 624),
           "click lost to inward snapping stays in its gap");
    check (place (desk, separated, { 169, 120 }, normal, { 170, 96 }, 8).bounds == Rect (272, 0, 848, 624),
           "minimum checked after snapping, prefer a larger free gap to overlap");
    const auto around = spaces (desk, { { 17, 44, 350, 247 }, { 115, 214, 348, 100 } });
    for (const auto& r : around)
        check (desk.contains (r) && ! r.intersects (Rect { 17, 44, 350, 247 })
               && ! r.intersects (Rect { 115, 214, 348, 100 }), "intersecting blocks");
    auto joint = place (desk, around, { 92, 574 }, normal, minMeter, 8);
    check (! joint.overlap && joint.bounds == Rect (0, 320, 1120, 304), "spans seam below diagonal obstacles");
    auto tall = place (desk, around, { 530, 574 }, normal, minMeter, 8);
    check (! tall.overlap && tall.bounds == Rect (464, 0, 656, 624),
           "choose largest of multiple overlapping free rectangles under the click");
    auto pet = place (desk, around, { 810, 70 }, { 193, 181 }, { 193, 181 }, 8, true);
    check (pet.bounds.getWidth() == 193 && pet.bounds.getHeight() == 181, "fixed stage");
    for (const auto& p : { first, drop, menu, overlap, joint, tall, pet })
        check ((p.bounds.getX() % 8) == 0 && (p.bounds.getY() % 8) == 0, "8px alignment");

    // Independent exhaustive oracle on small grids. No assumed growth order
    // can guarantee the largest rectangle for every L-shaped arrangement.
    const Rect small { 0, 0, 64, 48 };
    for (int mask = 0; mask < 32; ++mask)
    {
        const Rect blocks[] = { { 0, 0, 24, 16 }, { 32, 8, 24, 16 }, { 48, 24, 16, 24 },
                                { 8, 32, 32, 16 }, { 16, 8, 16, 32 } };
        Regions blocked;
        for (int i = 0; i < 5; ++i)
            if ((mask & (1 << i)) != 0) blocked.push_back (blocks[i]);
        const auto free = spaces (small, blocked);
        for (int cy = 4; cy < 48; cy += 8)
            for (int cx = 4; cx < 64; cx += 8)
            {
                const Point point { cx, cy };
                const auto result = place (small, free, point, { 24, 16 }, { 16, 16 }, 8);
                auto clear = [&] (Rect r)
                {
                    for (auto o : blocked) if (r.intersects (o)) return false;
                    return true;
                };
                auto score = [&] (Rect r)
                {
                    return (r.contains (point) ? 4096 : 0) + r.getWidth() * r.getHeight();
                };
                int optimum = 0;
                for (int y = 0; y + 16 <= 48; y += 8)
                    for (int x = 0; x + 16 <= 64; x += 8)
                        for (int h = 16; y + h <= 48; h += 8)
                            for (int w = 16; x + w <= 64; w += 8)
                                if (Rect r (x, y, w, h); clear (r)) optimum = juce::jmax (optimum, score (r));
                check (optimum == 0 ? result.overlap : ! result.overlap && clear (result.bounds)
                       && score (result.bounds) == optimum, "maximal gap vs exhaustive search");
            }
    }
    if (! failures) std::cout << "Canvas placement passed\n";
    return failures == 0 ? 0 : 1;
}
