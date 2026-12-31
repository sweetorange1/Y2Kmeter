        {
            // The palm stays at (32, 28) in the unmirrored cut. Long tools
            // pass through its notch, with the fingertips drawn last.
            const int y = contact ? 15 : 16;
            if (ginji && m.propFrame == 4)
            {
                if (m.style == 1 || m.style == 5 || m.style == 6)
                {
                    c.rect (14, 23, 12, 2, white);
                    c.stamp (18, 22, { ".##.", "#oo#", ".##." });
                    balanceStep (c, -d);
                    prop (2, 9, { "..#..", ".#C#.", ".#C#.", "#oCC#", "#CCB#", ".###." });
                }
                else happyEyes (c);
            }
            // Keep the working end beyond the cheek, even on the wide
            // profile cuts. The short shaft meets the palm from outside.
            // A crown-mounted instrument has no shaft below its base.
            if (c.propOffset == Point())
                c.stick (x (35), 24, x (32), 28);
            switch (m.style)
            {
                case 1: // Radar dial with a moving sweep.
                    prop (32, y, {
                        "..####..", ".#oCCC#.", "#C####C#", "#B#BB#C#",
                        "#B####C#", "#B##o#C#", "#B####C#", ".#BBBB#.",
                        "..####..", "...#B#..", "..#VVV#.", "..#####." });
                    if (active)
                    {
                        c.dot (x (contact ? 35 : 36), y + 4, cyan);
                        c.dot (x (contact ? 34 : 37), y + 3, cyan);
                        c.dot (x (contact ? 37 : 34), y + 5, gold);
                    }
                    grip (d, 28, Grasp::palm);
                    break;
                case 2: // Near corner of the wireframe.
                    prop (32, y, {
                        "...##...", ".##oC##.", "#oC##CP#", "#C#..#P#",
                        "#C.##.P#", "#C.#P.P#", "#C.#P.P#", "#C.#P.P#",
                        "#B.#V.V#", ".#B##V#.", "..#BV#..", "...##..." });
                    c.dot (x (contact ? 38 : 33), y + 4, white);
                    grip (d, 28, Grasp::palm);
                    break;
                case 3: // Stereo tuning fork.
                    prop (32, y, {
                        "###..###", "#o#..#o#", "#C#..#P#", "#C#..#P#",
                        "#C#..#P#", "#C####P#", ".#oCCP#.", "..#Y##..",
                        "..#A#...", "..###..." });
                    if (active) c.dot (x (contact ? 36 : 35), y - 2, contact ? cyan : pink);
                    grip (d, 28);
                    break;
                case 4: // Pour from the outer tip, clear of the bill.
                    prop (32, y + 1, {
                        ".###....", "#oCB#...", "#C#B#.##", "#C###.o#",
                        "#oCC##C#", "#CCCB#C#", "#CCCB#B.", "#CCCB#..",
                        ".#BB#...", ".####..." });
                    if (active)
                    {
                        const int drop = contact ? 27 : 24;
                        prop (37, drop, { ".C.", "#oC", ".B." });
                        c.dot (x (39), drop + 4, cyan);
                    }
                    grip (d, 28, Grasp::palm);
                    break;
                case 5: // The axle stays put while the blades turn.
                    c.stick (x (35), 20, x (35), 25);
                    if (contact)
                        prop (31, 16, {
                            "....###..", "....#oP#.", ".#..#P#..",
                            "#o###P#..", "#CCCoYYY#", ".###B##A#",
                            "...#B#.##", "..#VB#...", "...###..." });
                    else
                        prop (31, 16, {
                            ".###.....", ".#oP#..##", "..#P##YY#",
                            "...#PYYA#", "...#o###.", ".#CC#B#..",
                            "#oC#.#B#.", "#C#..#V#.", "##....##." });
                    grip (d, 28);
                    break;
                case 6: // Exposed poles face the cloud.
                    prop (32, y + 1, {
                        "..######", ".#oPP#o#", "#PPPV#C#", "#PV#####",
                        "#V#.....", "#B#.....", "#BB#####", ".#BBB#o#",
                        "..#VV#C#", "..######", "...###.." });
                    if (active) c.dot (x (contact ? 37 : 39), y + 5, gold);
                    grip (d, 28, Grasp::palm);
                    break;
                case 7: // Coloured facets.
                    prop (32, y, {
                        "...##...", "..#oo#..", "..#CY#..", ".#C#YA#.",
                        ".#C#AA#.", "#o#oo#A#", "#B#oo#A#", ".#B#VV#.",
                        ".#B#VP#.", "..#BV#..", "..#VV#..", "...##..." });
                    if (active) c.sparkle (x (contact ? 36 : 33), y - 3);
                    grip (d, 28, Grasp::palm);
                    break;
                default:
                    prop (32, contact ? 18 : 19, {
                        "...###..", "..#oYY#.", ".#oYYY##", ".#YYA#C#",
                        ".#AA#CC#", "##CC##A#", "#CC#AA#.", ".##VA#..", "...##..." });
                    grip (d, 28, Grasp::palm);
                    if (active) c.sparkle (x (contact ? 33 : 36), 11);
                    break;
            }
        }
