// VU gym, cut layer. All co-ordinates are on the native 40 px grid.
// No arm or glove may be added to a hands-free species. The two elastic
// machines connect directly to its existing body sockets instead.
const bool freeBody = actor && actor->f.handsFree();
const auto rest = [&]
{
    if (ginji) needleHop (c);
    if (actor) for (int side : {-1, 1}) actor->relax (c, side);
};
if (ready || (finish && m.style != 1 && m.style != 3 && m.style != 4))
{
    rest();
    if (finish) c.sparkle (x (34), 8);
    break;
}
if (m.style == 1)
{
    // A loop handle and two luminous plates cut from the LED bank.
    // A beak lifts the near edge, a smooth body carries a clip.
    const int y = contact ? (actor && actor->f.tiny() ? 23 : 19) : m.propFrame == 4 ? 26 : 29;
    if (ginji)
    {
        loweredFin (c, -d);
        reach (d, y, 32);
    }
    if (actor) actor->relax (c, -d);
    prop (28, y-2, {
        "...#####...", "..##ooo##..", "..#o###o#..",
        "..#C#.#C#..", "..#B###B#..", ".#########.",
        "#oBBBBBBBV#", "#CCCCCCCCV#", "#BBBBBBBBV#",
        "#oPPPPPPPV#", ".#VVVVVVV#.", "..#######.." });
    if (m.variant > 0) prop (31, y+5, { "YYYYY" });
    if (m.variant == 2) prop (31, y+7, { "YYYYY" });
    if (ginji) flipperTip (c, d, y, Grasp::handle);
    else if (actor) actor->hold (c, d, 32, y-1, Grasp::handle);
    if (contact)
    {
        prop (29, y-7, { "..Y....Y", "...Y..Y." });
        if (m.cueStep == 2) c.sparkle (x (34), y-10);
    }
    break;
}
if (m.style == 2)
{
    // Tuck, touch the height mark, recover. The outer strands or the
    // blades themselves reach up, without lengthening a phantom handle.
    if (contact)
    {
        if (ginji) openArms (c, 17);
        else if (actor && ! freeBody)
            for (int side : {-1,1})
                actor->hold (c, side, actor->f.tiny() ? 29 : 34,
                             actor->root (side).y-8, Grasp::palm, true);
        prop (32, 8, { ".#..Y", ".Y...", "...Y." });
    }
    else
    {
        rest();
        if (ginji) balanceStep (c, d);
        // The body squats two pixels without moving the soles, cropping
        // the waist only. A short pet needs just one pixel of compression.
        const int n = actor && actor->f.tiny() ? 1 : 2;
        const int waist = actor ? std::min (37, actor->f.belt) : 32;
        for (int v = waist; v >= n; --v)
            for (int u = 0; u < 40; ++u)
                c.pixels.setPixelColour (u, v, c.pixels.getPixelColour (u, v-n));
        c.rect (0, 0, 40, n, 0);
    }
    break;
}
if (m.style == 3 || m.style == 4)
{
    const bool band = m.style == 3;
    for (int side : {-1,1})
    {
        const auto mirror = [side] (int u) { return side > 0 ? u : 39-u; };
        const int u = band ? (contact ? 27 : 33) : 33;
        const int h = actor ? std::min (35, actor->root (side).y) : 27;
        Point p {mirror (u), h};
        if (freeBody)
        {
            p = toolSocket (*actor, side);
            p.x += side;
        }
        const int edge = band ? mirror (39) : mirror (37);
        const auto ink = band && side > 0 ? pink : cyan;
        // One end goes to a fixed gym anchor or to the skipping loop.
        // Its outer pixel meets the same co-ordinate on the scene layer.
        const int steps = std::max (1, std::abs (edge-p.x));
        for (int i = 0; i <= steps; ++i)
        {
            const int q = p.x+side*i;
            const int v = p.y + (30-p.y)*i/steps;
            c.rect (q,v-1,1,3,black);
            c.dot (q,v,ink);
        }
        if (! freeBody)
        {
            if (ginji) reach (side, h, u);
            else if (actor) actor->hold (c, side, u, h, Grasp::handle);
        }
        if (freeBody)
        {
            c.rect (p.x-1,p.y-1,3,3,black);
            c.dot (p.x,p.y,ink);
        }
        else
        {
            // Small striped end caps either side of the grasp.
            for (int k : {-1,1})
            {
                c.rect (p.x-1,p.y+k*3-1,3,3,black);
                c.dot (p.x,p.y+k*3,k < 0 ? gold : ink);
            }
        }
    }
    if (band && contact)
        prop (31, 15, { ".#.", "#o#", "#C#", ".#." });
    break;
}
rest();
