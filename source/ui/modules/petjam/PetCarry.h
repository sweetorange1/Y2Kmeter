// Contact points on the original 054 outlines. A beak holds the end of
// a shaft along the actual split of the bill. A case clips to the opposite
// flank. None of these species has a palm, wrist or shoulder.
Point toolSocket (const CastPose& actor, int side)
{
    const bool left = (side < 0) != actor.flip;
    const auto anchor = [&] (int x1, int x2, int y) { return actor.map ({ left ? x1 : x2, y }); };
    switch (actor.f.form)
    {
        case Form::duckling: return anchor (12,28,33);
        case Form::fry:      return anchor (13,29,34);
        case Form::snake:    return anchor (13,29,27);
        case Form::ball:     return anchor (14,26,34);
        case Form::point:    return anchor (13,27,32);
        case Form::bud:      return anchor (13,27,35);
        case Form::mask:     return anchor (10,30,27);
        case Form::whiskers: return anchor (9,29,30);
        case Form::lips:     return anchor (14,25,23);
        default:             return actor.root (side);
    }
}

void attachTool (Canvas& c, const CastPose& actor, int side, int u, int y)
{
    auto p = toolSocket (actor, side);
    const int tip = side > 0 ? u : 39-u;
    // Find the closest part of the actual tool, never the head or outfit.
    // The old grip co-ordinate can lie a few pixels below an object.
    Point end { tip, y };
    int distance = 1000;
    for (int j = std::max (0, y-6); j <= std::min (39, y+3); ++j)
        for (int i = std::max (28, u-3); i <= std::min (39, u+4); ++i)
        {
            const int x = side > 0 ? i : 39-i;
            if (side * (x - p.x) < 1 || c.pixels.getPixelColour (x,j).getAlpha() == 0) continue;
            const int score = (x-tip)*(x-tip) + (j-y)*(j-y);
            if (score < distance) { end = {x,j}; distance = score; }
        }
    // Short coloured pins belong to the tool. The mouth stays visible
    // between the two tips of a bill, even when it faces the other way.
    if (p.getDistanceSquaredFrom (end) > 2)
        c.stick (p.x,p.y,end.x,end.y);
    const bool bite = (actor.f.beak() && ((side < 0) != actor.flip)) || actor.f.form == Form::lips;
    if (bite)
    {
        c.dot (p.x-side,p.y,black);
        c.dot (p.x,p.y,amber);
        c.dot (p.x+side,p.y,gold);
    }
    else
    {
        c.rect (p.x-1,p.y-1,3,3,black);
        c.dot (p.x,p.y,cyan);
    }
}

// Small round pets balance loose objects on the crown, rocking one pixel
// from side to side on contact. A worn accessory keeps its entire silhouette:
// the cargo then moves to a flank. Instruments reaching a world-space cue
// (nets, pens, mallets, cables) must keep the original tip co-ordinates.
Point crownCargo (const CastPose& actor, const RoomMotion& m, int outfit, int side)
{
    if (outfit != 0 || ! actor.f.handsFree()) return {};
    const bool compact = actor.f.dome();
    const bool hit = m.propFrame == 2;
    int base = 0, mid = 34;
    if (m.play == Play::tape && m.zone >= 3) base = (hit ? 16 : 17) + 10;
    else if (m.play == Play::prism && compact) base = 26;
    else if (m.play == Play::orbit && (compact || actor.f.beak()))
    {
        const int y = hit ? 15 : 16;
        if (m.style == 1 || m.style == 2 || m.style == 6 || m.style == 7) base = y + 11;
        else if (m.style == 0) base = hit ? 26 : 27;
    }
    else if (m.play == Play::gadget && compact && m.variant != 1 && m.variant != 6)
        base = (hit ? 17 : 18) + (m.variant == 0 ? 10 : 9);
    else if (m.play == Play::towers && compact && m.style < 10 && m.style != 2
             && m.style != 5 && m.cueStep == 3) base = 22;
    else if (m.play == Play::stamp && m.zone == 3 && compact && (m.propFrame == 1 || hit))
    {
        mid = 32;
        base = (hit ? 15 : 17) + 10;
    }
    if (! base || actor.f.crown.y < 19) return {};
    const auto crown = actor.map (actor.f.crown);
    return { crown.x + (hit ? side : -side) - (side > 0 ? mid : 39-mid), crown.y-1-base };
}

// A small body can ride an LED like an inchworm. Alternate a compact
// outline with a tall one. Keep the eyes and the ground line fixed and do
// this before the wardrobe pass, so hats never get squashed.
void climbWithoutHands (Canvas& c, const CastPose& actor, bool push, bool sliding)
{
    const auto& f = actor.f;
    const bool feet = f.form == Form::mask || f.form == Form::lips
                   || f.form == Form::whiskers || f.form == Form::point;
    if (push && ! sliding)
    {
        if (feet && f.form != Form::point)
        {
            // Bend just one leg below its own hip. The walking cuts have
            // different bellies and would leave an extra horizontal seam.
            const int hip = f.form == Form::mask ? 13 : f.form == Form::lips ? 11 : 12;
            c.rect (8,35,9,5,0);
            c.stamp (hip-3,35, { "..#..", ".#...", "..#..", "####." });
        }
        else if (f.form == Form::snake)
        {
            // Curl the very end of the tail back up the lit column.
            const int sign = actor.flip ? -1 : 1;
            c.rect (actor.flip ? 9 : 21,37,10,3,0);
            c.stamp (actor.flip ? 18 : 21,37, { "......##", "#######.", "###....." }, sign);
        }
        else if (f.form == Form::ball || f.form == Form::bud)
        {
            const int radius = f.form == Form::ball ? 5 : 6;
            for (const int sign : {-1,1})
            {
                c.dot (20+sign*(radius+1),37,black);
                c.dot (20+sign*radius,37,white);
                c.dot (20+sign*radius,38,black);
            }
        }
    }
    const int side = push ? 1 : -1;
    if (sliding)
        for (int s : {-1,1})
            c.stamp (20+13*s, f.eye2.y-5, { "C..", "C..", ".o.", "...", ".C." }, s);
    else
        c.stamp (20+side*(feet ? 11 : 10), 35, { "...C", ".oC.", "....", ".YY." }, side);
}

// Jack plugs snap into two colour-coded sockets. The short flexible
// patch cord hangs below the socket instead of growing a pair of limbs.
void patchLead (Canvas& c, const CastPose& actor, int side, juce::uint32 ink, bool pull)
{
    auto p = toolSocket (actor, side);
    if (actor.f.form == Form::lips) p = {side < 0 ? 10 : 28,29};
    const int x = side > 0 ? 34 : 5;
    const int y = std::min (37, p.y + (pull ? 1 : 3));
    const int n = std::max (1, std::abs (x-p.x));
    for (int i = 0; i <= n; ++i)
    {
        const int v = p.y + juce::roundToInt ((float) (y-p.y)*i*(2*n-i)/(n*n));
        c.dot (p.x+i*side,v,black);
        c.dot (p.x+i*side,v+1,ink);
    }
    c.rect (x-1,21,3,y-20,black);
    c.rect (x,21,1,y-20,ink);
    c.rect (p.x-1,p.y-1,3,3,black);
    c.dot (p.x,p.y,ink);
}

// A real prop must exist before we can mount anything. In particular the
// receipt, mirror and loose confetti are separate scene layers.
bool localTool (const RoomMotion& m, int side)
{
    switch (m.play)
    {
        case Play::towers: return m.style >= 10 || m.cueStep != 0;
        case Play::lift: case Play::rope: return false;
        case Play::mirror: return m.zone == 3;
        case Play::stamp: return m.propFrame != 0 && (m.zone == 2 || m.zone == 4
                                || (m.zone == 3 && m.propFrame != 3));
        case Play::keys: return m.zone == 2;
        case Play::record: return m.zone != 2;
        case Play::metronome: return side == m.facing || m.zone == 2 || m.style == 2;
        case Play::fan: return static_cast<y2k::sys::Metric> (m.variant) == y2k::sys::Metric::battery;
        case Play::spring: return (m.zone != 3 && m.zone != 4) || side == m.facing;
        default: return true;
    }
}
