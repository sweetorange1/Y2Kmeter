// Draw on the original 40 px cel. Each face and flipper pose is held
// for a whole beat, regardless of the hardware sampler's refresh rate.
case Play::fan:
{
    using Part = y2k::sys::Metric;
    const auto part = static_cast<Part> (m.variant);
    const bool memory = part == Part::ram || part == Part::vram;
    const bool heater = part == Part::cpuTemp || part == Part::gpuTemp;
    const bool cooler = part == Part::cpu || part == Part::gpu;
    if (ready || finish)
    {
        if (front) needleHop (c);
        if (actor) for (int side : {-1,1}) actor->relax (c, side);
        break;
    }
    if (memory || heater)
    {
        if (actor)
        {
            for (int side : {-1,1})
            {
                if (heater)
                    actor->hold (c, side, 32, 26, Grasp::palm, true);
                else
                {
                    // The memory stack lands at row 16. Small hands squeeze
                    // the handles of a folding jack instead of long rods.
                    const int top = contact ? 16 : 14;
                    const int u = actor->f.tiny() ? 30 : 33;
                    const int y = std::max (top, actor->root (side).y - (actor->f.tiny() ? 4 : 7));
                    const int a = side > 0 ? u : 39 - u;
                    c.rect (a-1, top, 3, y-top+1, black);
                    c.rect (a, top+1, 1, y-top, cyan);
                    c.rect (a-3, top-1, 7, 2, black);
                    c.rect (a-2, top-1, 5, 1, pink);
                    c.rect (a-2, (y+top)/2, 5, 2, black);
                    c.rect (a-1, (y+top)/2, 3, 1, gold);
                    actor->hold (c, side, u, y, Grasp::palm);
                }
            }
        }
        if (front)
        {
            if (contact)
            {
                if (heater) happyEyes (c);
                else
                {
                    // Sink into the shoulders under the weight. Keep the
                    // feet and the lower belly on their original scan lines.
                    for (int y = 34; y >= 4; --y)
                        for (int u = 0; u < 40; ++u)
                            c.pixels.setPixelColour (u, y, c.pixels.getPixelColour (u, y - 4));
                    c.rect (0, 0, 40, 4, 0);
                    c.stamp (12, 22, { "#o.", "o##", "#o." });
                    c.stamp (24, 22, { ".o#", "##o", ".o#" });
                }
            }
            openArms (c, heater ? 26 : (contact ? 14 : 11));
            if (m.propFrame == 4) balanceStep (c, d);
        }
        if (contact && memory)
            prop (1, 6, { "...#..", "..#C#.", ".#CC#.", "#oCCC#", "#CCCB#", ".####." });
        if (heater && m.propFrame == 4)
            for (int u : { 2, 33 }) prop (u, 11, { "..#..", ".#C#.", "#oCC#", ".###." });
    }
    else if (cooler)
    {
        if (actor) actor->stretch (c, contact ? 17 : 28);
        if (front)
        {
            if (m.propFrame == 4)
            {
                happyEyes (c);
                openArms (c, 28);
            }
            else if (contact)
            {
                balanceStep (c, -d);
                openArms (c, 17);
                c.stamp (12, 18, { "#oo", "o##", "#oo" });
                c.stamp (24, 18, { "oo#", "##o", "oo#" });
            }
            else needleHop (c);
        }
        if (contact) prop (0, 7, { "..###...", ".#oCC##.", ".#CCCCB#", "..#####." });
    }
    else
    {
        // The package, disk or plug meets the open palm on the exact cel
        // in which the matching object reaches the sprite.
        const int y = part == Part::battery ? 30 : part == Part::disk ? 28 : contact ? 29 : 22;
        if (actor) actor->relax (c, -d);
        if (front)
        {
            loweredFin (c, -d);
            reach (d, y);
            if (contact) balanceStep (c, d);
        }
        grip (d, y, part == Part::battery ? Grasp::handle : Grasp::palm);
        if (part == Part::battery)
            prop (32, 26, { "......##", "###...#o", "#Y####..", "#YYYAA#.", "#YYYAA#.", "#Y####..", "###...#o", "......##" });
    }
    break;
}
