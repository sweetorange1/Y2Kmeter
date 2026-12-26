#include "source/ui/CanvasAddPlacement.h"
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
    auto empty = spaces (desk, {});
    check (buttonRegion (empty, minHot, {}, false).getCentre() == desk.getCentre(), "empty centre");

    const Regions modules { { 0, 0, 1120, 312 }, { 0, 312, 376, 312 }, { 744, 312, 376, 312 } };
    const auto available = spaces (desk, modules);
    check (buttonRegion (available, minHot, { 390, 362 }, true) == gap, "pointer in gap");
    check (buttonRegion (available, minHot, { 710, 567 }, true) == gap, "stable centre");
    check (buttonRegion (available, minHot, { 350, 567 }, true).isEmpty(), "hover only");
    auto drop = place (desk, available, gap.getCentre(), normal, minMeter, 8);
    check (! drop.overlap && gap.contains (drop.bounds) && drop.bounds.getWidth() == 368, "shrink into gap");
    auto menu = place (desk, available, { 100, 20 }, normal, minMeter, 8);
    check (! menu.overlap && gap.contains (menu.bounds), "find other free spot from a module");
    check (place (desk, available, gap.getCentre(), normal, { 384, 128 }, 8).overlap, "respect minimum");

    const auto full = spaces (desk, { desk });
    check (buttonRegion (full, minHot, {}, false).isEmpty(), "full has no hot area");
    auto overlap = place (desk, full, desk.getCentre(), normal, minMeter, 8);
    check (overlap.overlap && ! overlap.bounds.isEmpty() && desk.contains (overlap.bounds), "confirm overlap");
    check (place ({ 0, 0, 120, 80 }, {}, {}, normal, minMeter, 8).bounds.isEmpty(), "window too small");
    auto slit = spaces (desk, { { 0, 0, 611, 624 }, { 620, 0, 500, 624 } });
    check (buttonRegion (slit, minHot, {}, false).isEmpty(), "fragment has no hot area");
    const auto around = spaces (desk, { { 17, 44, 350, 247 }, { 115, 214, 348, 100 } });
    for (const auto& r : around)
        check (desk.contains (r) && ! r.intersects (Rect { 17, 44, 350, 247 })
               && ! r.intersects (Rect { 115, 214, 348, 100 }), "intersecting blocks");
    auto joint = place (desk, around, { 530, 574 }, { 1040, 284 }, minMeter, 8);
    check (! joint.overlap && joint.bounds.getWidth() == 1040 && joint.bounds.getY() >= 314, "spans seam");
    auto pet = place (desk, around, { 810, 70 }, { 193, 181 }, { 193, 181 }, 8, true);
    check (pet.bounds.getWidth() == 193 && pet.bounds.getHeight() == 181, "fixed stage");
    for (const auto& p : { drop, menu, overlap, joint, pet })
        check ((p.bounds.getX() % 8) == 0 && (p.bounds.getY() % 8) == 0, "8px alignment");
    if (! failures) std::cout << "Canvas placement passed\n";
    return failures == 0 ? 0 : 1;
}
