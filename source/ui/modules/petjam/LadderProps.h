// Inside RoomPlay::paint, coordinates relative to the feet. The module
// itself supplies every rung and progress strip. Add only contact cues.
{
    if (frame == 1 || frame == 2)
    {
        if (cue.style != 0 && cue.anchored && phase < .4f)
        {
            // A little slotted printer snaps onto the selected reading.
            // Keep the roller in the background when the paper comes off.
            const auto slot = local (cue.detail.getCentre());
            const int x = slot.x, y = slot.y;
            const auto pulse = cue.pattern[0] ? pink : phase < .28f ? sun : mint;
            box (x - 18, y - 3, 37, 7, dark);
            box (x - 17, y - 2, 35, 5, blue);
            box (x - 17, y - 2, 35, 1, white);
            box (x - 15, y - 1, 31, 3, dark);
            box (x - 17, y - 1, 2, 2, pulse);
            box (x + 16, y - 1, 2, 2, pulse);
            if (phase < .1f || phase > .35f)
            {
                line (x - 21, y, x - 24, y, dark);
                line (x + 21, y, x + 24, y, dark);
                for (int side : {-1, 1}) glint (x + side * 22, y - 4, pulse);
            }
        }
        else if (cue.style == 0 && ! cue.detail.isEmpty() && phase > 0.f)
        {
            if (phase >= .8f)
            {
                for (int side : { -1, 1 })
                {
                    box (side * 15, -25, 1, 5, white);
                    box (side * 18, -29, 1, 3, mint);
                }
            }
            else if (phase > .7f)
            {
                // Plant the flag beside the last grip. Turn it inward on
                // an outside column so the panel edge doesn't cut it off.
                const int side = foot.x < cue.bounds.getCentreX() ? 1 : -1;
                const int pole = side * 17;
                box (pole - 1, -38, 3, 15, dark);
                box (pole, -37, 1, 13, white);
                for (int row = 0; row < 7; ++row)
                {
                    const int width = 9 - 2 * std::abs (3 - row);
                    const int x = side > 0 ? pole + 1 : pole - width;
                    box (x, -38 + row, width, 1, dark);
                    if (row > 0 && row < 6)
                        box (x + (side > 0 ? 0 : 2), -38 + row, width - 2, 1, pink);
                }
                glint (pole + side * 5, -27, cue.zone == 4 || cue.zone == 5 ? pink : sun);
                if (cue.zone == 2 || cue.zone == 3)
                    for (int i = 0; i < cue.zone; ++i) box (-side * (12 + 3 * i), -23 + 2 * i, 2, 2, mint);
            }
        }
    }
}
