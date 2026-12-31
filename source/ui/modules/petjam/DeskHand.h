        case Play::tape:
        {
            // A ticket or print rests on the palm below the mouth. Keep
            // the original crown pivot for hatchlings carrying it overhead.
            const bool onHead = c.propOffset != Point();
            const int lower = m.zone >= 3 && ! onHead ? 5 : 0;
            const int y = (contact ? 16 : 17) + lower;
            if (m.zone == 2)
            {
                // A tiny spanner seats on the selected equaliser slider.
                c.stick (x (32), 29, x (contact ? 36 : 34), y + 6);
                prop (contact ? 31 : 29, y, {
                    "..##..##.", ".#o#..#C#", "#oC####C#", "#CCCoCCB#",
                    ".#CCCCB#.", "..#BBB#..", "...###..." });
                grip (d, 28);
            }
            else if (m.zone == 3)
            {
                // The folded corner turns over as the next song is filed.
                prop (30, y, {
                    "..######..", ".#oPPPPP#.", "#oo#####o#", "#oooooooo#",
                    "#oBBBoBBo#", "#oooooooo#", "#oPPPPPoo#", "#oooooooo#",
                    "#oBBBoo###", "#ooooo#Y#.", ".######..." });
                if (contact) prop (32, y + 5, { "..#..#.", ".#C##C#", "..#CC#.", "...##.." });
                grip (d, 28 + lower, Grasp::palm);
            }
            else if (m.zone == 4)
            {
                prop (30, y, {
                    ".########.", "#YAAAAAAA#", "#A#oCCCC##", "#A#CCCoC##",
                    "#A#CYYCC##", "#A#YCCCC##", "#A#BCCCB##", "#A#BBBBB##",
                    "#A########", ".#YYYYYY#.", "..######.." });
                if (active) c.sparkle (x (contact ? 30 : 37), 14 + lower);
                grip (d, 28 + lower, Grasp::palm);
            }
            else
            {
                // The player supplies a live plug. Only the wardrobe can
                // put anything on the pet's ears.
                if (m.variant == 1)
                {
                    if (front && contact) happyEyes (c);
                    c.stick (x (32), 29, x (34), y+5);
                    prop (32, y-2, { "..##..", "..#Y..", "..##..", "..#Y..", ".####.", "#oCCC#", "#CBBB#", ".####." });
                    if (active) prop (30, y-6, { "...C..C", "C..C.C.", ".C....." });
                }
                else
                {
                    c.stick (x (32), 31, x (34), 21);
                    prop (31, y, { "..##..", "..#o..", ".####.", "#oYYY#", "#YAAY#", "#YAAY#", ".####." });
                    if (contact) c.sparkle (x (35), 13);
                }
                grip (d, 28, Grasp::handle);
            }
            break;
        }
        case Play::stamp:
        {
            const int hand = contact ? 29 : 24;
            if (ready) { grip (d, hand, Grasp::palm); break; }
            if (m.zone == 2)
            {
                // A chrome grille, ribbed stem and open vowel on the long note.
                const int y = hand - 13;
                if (actor && ! contact)
                    prop (2, 7, { "..###", "..#.#", "..#.#", "###.#", "###.." });
                c.stick (x (32), hand + 3, x (33), y + 9);
                prop (29, y, {
                    "...#####...", "..#oCCCBB#.", ".#ooCCCBVB#", ".#o#C#B#VB#",
                    ".#oCCCBVVV#", ".#o#C#B#VV#", "..#CCBBVV#.", "...#oBBB#..",
                    "....#VV#...", "....#PP#...", "....####..." });
                if (ginji)
                {
                    if (! contact)
                    {
                        happyEyes (c);
                        c.stamp (15, 22, { "oooooooooo", "o########o", "o########o",
                                          "oo#PPPP#oo", "ooo####ooo" });
                    }
                    else c.stamp (15, 22, { "oooooooooo", "oo######oo", "ooo#PP#ooo", "oooo##oooo" });
                }
                grip (d, hand);
            }
            else if (m.zone == 3)
            {
                if (! finish)
                {
                    // Keep the lens outside the cheek, even on a wide beak.
                    // Its flash belongs to the top corner of the camera.
                    const bool onHead = c.propOffset != Point();
                    const int y = (contact ? 15 : 17) + (onHead ? 0 : 5);
                    prop (onHead ? 27 : 29, y, {
                        ".###...###.", "#oYY###oCC#", "###########",
                        "#oCC###CCB#", "#CC#oCC#BB#", "#C#oBBBV#B#",
                        "#C#CBVVV#B#", "#BB#VVV#BB#", "#VBB###BVV#",
                        ".#VVVVVVV#.", "..#######.." });
                    if (contact) c.sparkle (x (31), y - 2);
                }
                else
                    prop (33, 15, { ".##.##.", "#PP#PP#", "#PPPPP#", ".#PPP#.", "..#P#..", "...#..." });
                grip (d, finish ? hand : contact ? 30 : 32, Grasp::palm);
            }
            else if (m.zone == 4)
            {
                c.stick (x (32), hand + 3, x (38), contact ? 21 : 11);
                prop (36, contact ? 19 : 9, { ".##.", "#YY#", "#AA#", ".##." });
                grip (d, hand);
            }
            else if (m.zone == 5)
            {
                if (contact && ginji) happyEyes (c);
                grip (d, hand, Grasp::palm);
            }
            else
            {
                // Follow the beat on the card without borrowing a shop item.
                if (active)
                    prop (30, contact ? 9 : 12, { "..#####", "..#CCB#", "..#####", "..#...#", "###.###", "#P#.#C#", ".#...#." });
                if (ginji)
                {
                    if (contact)
                    {
                        happyEyes (c);
                        c.stamp (17, 22, { "oooooo", "o####o", "o#PP#o", "oo##oo" });
                        balanceStep (c, -d);
                    }
                    else if (finish) c.sparkle (x (34), 13);
                }
                grip (d, hand, Grasp::palm);
            }
            break;
        }
