case Play::mirror:
    if (m.zone < 2)
    {
        if (! ginji) grip (d, contact ? 25 : 28);
        if (ginji && active)
            prop (32, contact ? 21 : 24, { "..##..", ".#oo#.", ".#oo#.", "#ooo#.", "oooo#.", "oooo#.", "#oo#..", ".##..." });
        else if (ginji) loweredFin (c, d);
        if (contact) c.sparkle (x (36), 17);
        if (ginji && m.propFrame == 4)
        {
            c.stamp (14, 23, { "oooooooooooo", "oooo####oooo", "oooo#oo#oooo", "oooo####oooo" });
            balanceStep (c, -d);
        }
    }
    else if (active)
    {
        if (m.zone == 3)
            prop (31, 23, { ".######.", "#YYYYYY#", "#YoYYVY#", "#YYVVYY#", "#YYYYYY#", ".######." });
        if (m.zone == 4 || m.zone == 2)
        {
            if (! actor) reach (-d, 23);
            // The beam and flags are outside the cut. Give round and
            // handless bodies the same tool sockets as a local prop.
            if (actor && actor->f.handsFree())
            {
                actor->hold (c, -d, 32, 23, Grasp::handle);
                actor->hold (c, d, 32, contact ? 25 : 28, Grasp::handle);
            }
            grip (-d, 23);
        }
        if (m.zone == 3 && m.propFrame == 4 && ginji)
        {
            c.stamp (12, 18, { "##o", "oo#", "##o" });
            c.stamp (27, 18, { "##o", "oo#", "##o" }, -1);
        }
        grip (d, contact ? 25 : 28);
    }
    else if (ginji) loweredFin (c, d);
    break;
case Play::keys:
    if (active && m.zone == 1)
    {
        if (actor && contact)
        {
            if (actor->f.handsFree() || actor->f.filaments())
                c.stamp (d > 0 ? 28 : 11, 36, { "..C.", ".C..", "..CY", "YY.." }, d);
            else c.stamp (d > 0 ? 22 : 17, 37, { "####.", "#ooo#", ".###." }, d);
        }
        if (front && contact) c.stamp (d > 0 ? 22 : 17, 36, { "#####...", "#ooo##__", "_####___", "________" }, d);
        if (ginji && m.propFrame == 4) happyEyes (c);
    }
    else if (active || (finish && (m.zone == 3 || m.zone == 4)))
    {
        if (ginji) reach (d, 27);
        if (m.zone == 2)
            prop (31, 23, { ".#######.", "#CCCCCCC#", "#CoooooC#", "#CVVVVVC#", "#CoooooC#", ".#######." });
        else if (actor && actor->f.handsFree())
            actor->hold (c, d, 32, 27, Grasp::handle);
        grip (d, 27);
        if (ginji && m.zone == 4 && m.propFrame == 4)
            c.stamp (14, 23, { "oooooooooooo", "oooo####oooo", "ooo#oooo#ooo" });
    }
    break;
