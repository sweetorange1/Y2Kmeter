// Normalised 054 cuts only. The two outer strands ARE the arms. Preserve
// both inner legs down to row 39, including their original one-pixel bends.
void clearFilaments (Canvas& c, Form form)
{
    if (form == Form::octopus)
    {
        c.rect (18, 36, 2, 4, 0);
        c.rect (26, 36, 4, 3, 0);
    }
    else if (form == Form::bat)
    {
        c.rect (9, 35, 5, 4, 0);
        c.rect (25, 34, 6, 3, 0);
    }
}

Point filamentBase (const CastPose& actor, int side)
{
    const bool left = (side < 0) != actor.flip;
    if (actor.f.form == Form::octopus)
        return actor.map ({ left ? 19 : 26, 35 });
    return actor.map ({ left ? 13 : 24, 34 });
}

void restFilament (Canvas& c, const CastPose& actor, int side)
{
    if (actor.f.form == Form::sprout)
    {
        // The resting leaves on 054 grow from different sides of the stem.
        const auto stem = actor.map ({ 21, 28 });
        if ((side < 0) != actor.flip)
            c.stamp (stem.x, stem.y - 1, { "#######.", "#oooooo#", ".#ooooo#", "..#####." }, side);
        else
            c.stamp (stem.x, stem.y - 2, { "...#####.", "###ooooo#", "#ooooooo#", ".#######." }, side);
        return;
    }
    const auto p = filamentBase (actor, side);
    // Curl the free strand outwards so it never looks like a third foot.
    c.stamp (p.x, p.y, { ".....#", ".#..#.", "..##.." }, side);
}

void drawFilament (Canvas& c, const CastPose& actor, int side, int u, int y, bool lifting)
{
    const int target = side > 0 ? u : 39 - u;
    if (actor.f.form == Form::sprout)
    {
        // Pivot a single short blade at the stem. Only the tool shaft may
        // grow to meet the work point. A bare reach has no shaft.
        const auto stem = actor.map ({ 21, 28 });
        const int tilt = y < stem.y - 1 ? -1 : y > stem.y + 1 ? 1 : 0;
        const bool lowLeaf = (side < 0) != actor.flip;
        const int tipX = stem.x + 6 * side;
        const int tipY = stem.y + (tilt != 0 ? 2 * tilt : lowLeaf ? 1 : -1);
        if (! lifting)
        {
            if (std::abs (target - tipX) > 1 || std::abs (y - tipY) > 1)
                c.stick (tipX, tipY, target, y);
            else if (target != tipX || y != tipY)
                c.dot (target, y, black); // Last pixel between the blade and the star jar.
        }
        if (tilt < 0)
            c.stamp (stem.x, stem.y - 3, { "....###", "..##oo#", ".#ooo#.", "####..." }, side);
        else if (tilt > 0)
            c.stamp (stem.x, stem.y, { "####...", ".#ooo#.", "..##oo#", "....###" }, side);
        else if (lowLeaf)
            c.stamp (stem.x, stem.y - 1, { ".####..", "#oooo#.", ".##ooo#", "...###." }, side);
        else
            c.stamp (stem.x, stem.y - 2, { "...###.", ".##ooo#", "#oooo#.", ".####.." }, side);
        return;
    }

    // Route the strand around the lower contour before turning upwards.
    // A loose end stays a single black pixel, even over a wide handle.
    const auto base = filamentBase (actor, side);
    const bool left = (side < 0) != actor.flip;
    const int edge = actor.f.form == Form::octopus ? (left ? 9 : 31) : (left ? 7 : 30);
    const int outer = actor.map ({ edge, 0 }).x;
    const int bend = side * std::max (side * outer, side * target + (lifting ? 1 : 0));
    const int endY = lifting ? std::max (y, base.y - 12) : y;
    auto from = base;
    const auto line = [&] (int x1, int y1)
    {
        const int dx = x1 - from.x, dy = y1 - from.y;
        const int n = std::max (std::abs (dx), std::abs (dy));
        for (int i = 1; i <= n; ++i)
        {
            const int x = from.x + juce::roundToInt ((float) (dx * i) / n);
            const int v = from.y + juce::roundToInt ((float) (dy * i) / n);
            if (juce::isPositiveAndBelow (x, 40) && juce::isPositiveAndBelow (v, 40)
                && c.pixels.getPixelColour (x, v).getAlpha() == 0)
                c.dot (x, v, black);
        }
        from = { x1, y1 };
    };
    line (base.x + side, base.y + 1);
    if (endY <= base.y - 2)
    {
        const int radius = std::clamp ((base.y - endY + 1) / 2, 2, 4);
        line (bend - radius * side, base.y + 1);
        line (bend - side, base.y);
        line (bend, base.y - radius + 1);
        line (bend, endY + 1);
    }
    line (target, endY);
}
