// A hand is part of the held cel. A very high tool has a longer handle
// instead of stretching a small animal's arms all the way to the rim.
void CastPose::hold (Canvas& c, int side, int u, int y, Grasp grip, bool lifting) const
{
    if (f.handsFree())
    {
        if (! lifting && grip != Grasp::bar) attachTool (c, *this, side, u, y);
        return;
    }
    if (f.filaments())
    {
        mark (side);
        drawFilament (c, *this, side, u, y, lifting);
        return;
    }
    const Point start = root (side);
    Point palm { side == 1 ? u : 39 - u, y };
    const int length = std::max (std::abs (palm.x - start.x), std::abs (y - start.y));
    const int limit = f.tiny() ? 4 : 8;
    if (length > limit)
    {
        Point shortened = start + Point ((palm.x - start.x) * limit / length,
                                         (palm.y - start.y) * limit / length);
        if (! lifting) c.stick (shortened.x, shortened.y, palm.x, palm.y);
        palm = shortened;
    }
    const int x = palm.x, v = palm.y;
    const int n = std::max (1, std::max (std::abs (x - start.x), std::abs (v - start.y)));
    const auto interpolate = [=] (int i) {
        const float t = (float) i / n;
        const int bend = juce::roundToInt (4.f * t * (1 - t));
        return Point (juce::roundToInt (start.x + (x - start.x) * t),
                      juce::roundToInt (start.y + (v - start.y) * t) + bend);
    };
    if (f.tiny() || f.form == Form::pup)
    {
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i <= n; ++i)
            {
                const auto p = interpolate (i);
                const int w = (pass ? 0 : 1);
                c.rect (p.x-w, p.y-w, 1+2*w, 1+2*w, pass ? white : black);
            }
    }
    else c.arm (start.x, start.y, x, v);

    // Hook, thumb or upturned palm. The shaft shows through the notch.
    if (grip == Grasp::bar)
    {
        c.stamp (x - 2*side, v - 3, { "..##.", ".#oo#", "#oo#.", "oo#..", ".#..." }, side);
    }
    else if (grip == Grasp::palm)
    {
        c.stamp (x - 2*side, v - 2, { "....#.", ".#.#o#", "ooo#o#", ".#oo#.", "..##.." }, side);
    }
    else if (f.form == Form::puppy || f.form == Form::bear || f.form == Form::rabbit)
    {
        c.stamp (x - 2*side, v - 3, { ".#.#.", "#o#o#", "ooo#.", "ooo#.", ".##.." }, side);
    }
    else
        c.stamp (x - 2*side, v - 2, { "..##.", ".#oo#", "ooo#.", ".##.." }, side);
}

void CastPose::headwear (Canvas& c, int outfit, bool original) const
{
    if (outfit <= 0) return;
    auto head = map (f.crown);
    const bool mini = f.tiny() || f.form == Form::sprout;
    const int span = mini ? 6 : f.form == Form::whiskers || f.form == Form::puppy ? 10 : 9;
    // A walking / sleeping native cel can have a very different crown.
    // Obtain its bounds before the first decorative pixel is added.
    if (original)
    {
        head = c.hair (false);
        head.x = std::clamp (head.x, 13, 26);
    }
    if (original && f.form == Form::rabbit) head.y += 6;
    if (original && f.form == Form::whiskers) head.y += 4;
    const int x = head.x, y = std::min (head.y, 32);
    if (outfit == 1)
    {
        const int edge = std::max (0, y - 4);
        const int pad = original ? y + (mini ? 3 : 5) : map (f.eye2).y;
        c.rect (x-span+3, edge, 2*span-5, 3, black);
        c.rect (x-span+3, edge+1, 2*span-5, 1, cyan);
        for (int d : {-1,1})
        {
            const int q = x + d*span;
            c.stamp (q-3*d, edge, { "#...", "C##.", "#BC#", ".#B#", "..##" }, d);
            for (int v = edge+4; v < pad; ++v)
            {
                c.dot (q, v, black);
                c.dot (q-d, v, blue);
            }
            // A side view leaves the beak/nose clear of the far cup.
            if (f.profile && d == (flip ? 1 : -1)) continue;
            if (mini)
                c.stamp (q, pad-2, { ".##.", "#PP#", "#oPV", "#PC#", "#VV#", ".##." }, d);
            else
                c.stamp (q-d, pad-3, { ".###.", "#PPV#", "#PoPV", "#PCPV", "#PPPV", "#VVV#", ".###." }, d);
        }
    }
    else if (outfit == 2)
        c.stamp (x-5, std::max (0,y-6), { ".....#.....", ".#..#Y#..#.", "#Y##YoY##Y#",
                  "#oYYYYYYoY#", ".#YYYPYYY#.", ".#AAAAAAA#.", "..#######.." });
    else if (outfit == 3)
    {
        const int side = flip ? -1 : 1;
        c.stamp (x+side*(mini ? 1 : 3), std::max (0, y-3), {
            "...#...", "..#Y#..", "##YoY##", "#YYYYY#", ".#AYA#.", ".#Y#Y#.", ".##.##." }, side);
    }
    else if (outfit == 4)
        c.stamp (x-6, std::max (0, y-5), { ".###.....###.", "#oPP##.##PPo#", "#PPPV###VPPP#",
            "#PPPP#P#PPPP#", ".#PPV###VPP#.", "..###P.P###..", "...#P#.#P#...", "...##...##..." });
    else if (outfit == 5)
        c.stamp (x-4, std::max (0,y-8), { ".....###.", "....#oCC#", "....#CBV#", ".....###.",
            "....#o#..", "...#o#...", "..#####..", ".#oCCPB#.", "#########" });
}
