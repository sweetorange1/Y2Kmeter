{
    const int zone = m.zone;
    if (ginji) loweredFin (c, -d);
    if (zone == 3 || zone == 4)
    {
        // The tray has one sliding handle. Its far end joins the spring
        // outside the cut, while the near end clips to a handless body.
        const int handle = contact ? 31 : m.propFrame == 4 ? 28 : 23;
        if (actor) actor->relax (c, -d);
        if (ginji && contact)
        {
            c.stamp (12, 18, { "##o", "oo#", "##o" });
            c.stamp (27, 18, { "##o", "oo#", "##o" }, -1);
            prop (31, 13, { "..#..", ".#C#.", "#oCC#", ".###." });
        }
        if (contact)
        {
            // Compress the waist with the spring. Soles stay planted.
            const int n = actor && actor->f.tiny() ? 1 : 2;
            const int waist = actor ? std::min (37, actor->f.belt) : 32;
            for (int v = waist; v >= n; --v)
                for (int u = 0; u < 40; ++u)
                    c.pixels.setPixelColour (u, v, c.pixels.getPixelColour (u, v-n));
            c.rect (0, 0, 40, n, 0);
        }
        if (ginji) reach (d, handle);
        prop (31, handle-1, { "#########", "#oCCCCCCC", "#########" });
        grip (d, handle);
        break;
    }
    const int y = zone >= 10 ? (zone == 12 ? 23 : 27) + (contact ? 2 : 0)
                : zone >= 8 ? (contact ? 25 : 26)
                : zone >= 5 ? (contact ? 29 : 27)
                            : (contact ? 24 : 29);
    if (ginji && m.propFrame == 4 && zone <= 2) happyEyes (c);
    if (ginji) reach (d, y);
    if (zone == 1 || zone == 2)
    {
        c.stick (x (32), y, x (36), contact ? 31 : 15);
        prop (32, contact ? 30 : 12, { ".######.", "#oYYYYA#", "#YYAAAB#", ".######." });
    }
    else if (zone == 8 || zone == 9)
    {
        c.stick (x (32), 20, x (38), 30);
        c.dot (x (38), 30, white);
    }
    else if (zone >= 10)
    {
        // Keep the handle on the paw. The shaft and head swing outside
        // the 40px cut so a raised mallet never rests against the mouth.
        c.stick (x (31), y, x (35), y);
    }
    else
    {
        c.stick (x (32), y, x (36), 27);
        prop (34, 23, { ".####.", "#oCCB#", "#oPPB#", "#oCCB#", "#oPPB#", "#oCCB#", "#oPPB#", ".####." });
    }
    grip (d, y);
    if (front && contact && zone == 7) happyEyes (c);
}
