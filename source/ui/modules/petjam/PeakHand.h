// Only edit the 40px cut. The penultimate pixel of each tool touches
// the leading toe without adding a ledge or shifting the foot anchor.
if (! m.cueStep)
{
    grip (d, flagGrip, Grasp::palm);
    break;
}
if (m.style == 2 || m.style == 5)
{
    // Lift a charged cell from a stepped column and unplug the cord.
    const int y = contact ? 18 : m.cueStep == 3 ? 7 : 10;
    if (m.cueStep < 3)
    {
        c.stick (x (33), flagGrip + 2, x (29), 38);
        prop (27, 37, { ".###.", "#oCC#", "#####" });
    }
    c.stick (x (36), y + 8, x (32), flagGrip + 1);
    prop (32, y, { "..####..", "..#oo#..", ".######.", "#oVVVVB#", "#oVVVVB#",
                   "#oVVVVB#", "#oVVVVB#", "#oVVVVB#", "#oVVVVB#", "#oVVVVB#",
                   "#oVVVVB#", "#oVVVVB#", ".######." });
    for (int k = 0; k < m.cueStep; ++k)
        c.rect (d > 0 ? 34 : 2, y + 9 - 3 * k, 4, 2, k == 2 ? gold : cyan);
    if (m.cueStep == 3) c.sparkle (x (32), 5);
}
else if (m.cueStep == 1)
{
    c.stick (x (32), 26, x (35), 11);
    prop (27, 7, { "....#####....", "..##oCCCC##..", ".#oCC#AA#CB#.",
                   "#oB##.##.##B#", "###.......###" });
}
else if (m.cueStep == 2)
{
    c.stick (x (33), 26, x (29), 36);
    prop (24, 34, { "....#####....", "..##oCCCC##..", ".#oCC#AA#CB#.",
                    "#oB##.##.##B#", "###.......###" });
    c.sparkle (x (37), 30);
    if (front) c.rect (13, 19, 3, 1, black);
}
else
{
    if (c.propOffset == Point()) c.stick (x (35), 21, x (32), flagGrip);
    prop (32, 14, { ".######.", "#oo#CoC#", "#CC#CCB#",
                     "########", "#C#CC#B#", ".#CCCC#.",
                     "..#CB#..", "..#CB#..", "...##..." });
    if (m.style == 3 || m.style == 4)
        c.rect (x (35), 18, 1, 3, pink);
    else if (m.style == 6)
    {
        // The reflected half of the peak becomes a rose facet.
        prop (36, 15, { "#oP#", "#PP#", "####", "P#P.", "P#..", "#..." });
        c.sparkle (x (37), 9);
    }
    c.sparkle (x (32), 11);
    if (front) happyEyes (c);
}
grip (d, flagGrip, m.cueStep == 3 ? Grasp::palm : Grasp::handle);
