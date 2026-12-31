// Every tool gives up a different toy. No user notes, calculator input,
// screen samples or live timers are copied into these little tableaux.
{
    using Tool = y2k::util::ToolKind;
    // Reserve room for the 18 px measuring stride and for the cuckoo's
    // beak when it pops all the way out of its door.
    const auto tool = static_cast<Tool> (cue.variant);
    const int clearance = tool == Tool::converter ? 47 : tool == Tool::clock ? 45
                        : tool == Tool::calculator ? 39 : 33;
    const int x = floor.x + d * clearance;
    const auto lerp = [&] (int from, int to, float u)
    {
        return from + px ((to - from) * (std::floor (unit (u) * 20.f) / 20.f));
    };
    const auto carrier = [&] (int dx, int dy, float u)
    {
        return juce::Point<int> (lerp (target.x, dx, u), lerp (target.y, dy, u));
    };
    const auto tint = cue.pattern[0] ? mint : pink;
    const auto send = carrier (x, -16, phase * 3.f);
    if (cue.anchored && phase < .86f)
    {
        box (target.x - 6, target.y - 1, 13, 4, dark);
        box (target.x - 5, target.y, 11, 2, tint);
    }
    switch (tool)
    {
        case Tool::colourPicker:
        {
            // Three drops come from the pipette tab and splash into the
            // palette holes. The resident backs away from the last splash.
            for (int i = 0; i < 3; ++i)
            {
                const Ink drop = cue.pattern[1] == 1 ? (i == 0 ? 0xffff485fu : i == 1 ? 0xff5dfa92u : blue)
                              : cue.pattern[1] == 2 ? (i == 0 ? 0xffb971fau : i == 1 ? pink : 0xfffec49bu)
                              : i == 0 ? tint : i == 1 ? sun : cue.pattern[0] ? pink : mint;
                const float u = unit ((phase - .23f * i) / .3f);
                if (u <= 0.f) continue;
                const auto p = carrier (x - d * 9 * i, -5, u * u);
                if (u < 1.f)
                {
                    box (p.x - 3, p.y - 2, 7, 6, dark);
                    box (p.x - 2, p.y - 5, 5, 7, dark);
                    box (p.x - 2, p.y - 1, 5, 4, drop);
                    box (p.x - 1, p.y - 4, 3, 5, drop);
                    box (p.x - 1, p.y - 2, 1, 2, white);
                }
                else
                {
                    box (p.x - 5, -5, 11, 5, dark);
                    box (p.x - 4, -4, 9, 3, drop);
                    if (phase < .42f + .23f * i) glint (p.x, -10, drop);
                }
            }
            break;
        }
        case Tool::stopwatch:
        {
            // Unroll a finish line. The runner's flipper tears the ribbon.
            const int pole = floor.x + 39 * d;
            const auto p = carrier (pole, -30, phase * 4.5f);
            wire (p.x, p.y, pole, -1, white);
            for (int i = 0; i < 20; ++i)
                box (p.x + (d > 0 ? 2 : -5) + d * 4 * (i % 5), p.y + 3 * (i / 5), 4, 3,
                     (i % 5 + i / 5) % 2 ? dark : white);
            if (phase < .63f) wire (pole, -12, pole - d * 12, -12, pink);
            else
                for (int i = 0; i < 9; ++i)
                    box (pole + (i * 7 % 29) - 12, -34 + int (phase * 26) - (i * 3 % 19), 3, 2, i % 2 ? pink : mint);
            break;
        }
        case Tool::timer:
        {
            // A spring alarm empties in three beats. Both bells jump
            // at once; this silent gag does not fire a real reminder.
            const int ox = send.x, oy = send.y;
            const bool ring = phase >= .74f;
            box (ox - 11, oy - 10, 23, 21, dark);
            box (ox - 10, oy - 9, 21, 19, sun);
            box (ox - 8, oy - 8, 17, 17, dark);
            for (int i = 0; i < 3; ++i)
                box (ox - 6 + i * 5, oy - 5, 3, 11, phase * 4 < 3 - i ? mint : pink);
            for (int side : {-1,1})
            {
                int bell = ox + 8 * side;
                int y = oy - (ring ? 17 : 13);
                box (bell - 4, y, 9, 6, dark);
                box (bell - 3, y + 1, 7, 4, pink);
                if (ring) glint (ox + side * 16, oy - 15, sun);
            }
            break;
        }
        case Tool::converter:
        {
            // The long ruler rolls out from its case. A single long
            // unit splits cleanly into ten small ones, then retracts.
            const int len = px (40 * unit (std::min ((phase - .2f) * 2.5f, (1.f - phase) * 6.f)));
            box (send.x - 8, send.y - 7, 17, 16, dark);
            box (send.x - 7, send.y - 6, 15, 14, sun);
            box (send.x - 4, send.y - 3, 9, 8, dark);
            box (send.x - 2, send.y - 1, 5, 4, white);
            for (int j = 0; j < len; ++j)
            {
                int u = floor.x + d * (17 + j);
                box (u, -7, 1, 7, dark);
                box (u, -6, 1, 5, sun);
                if (j % 4 == 0) box (u, -6, 1, j % 20 ? 2 : 4, dark);
            }
            break;
        }
        case Tool::clock:
        {
            const int x0 = send.x;
            const int y0 = send.y - 9;
            const int side = beat ? 1 : -1;
            if (cue.pattern[1] == 0)
            {
                // Flip-clock segments make the same face as the resident,
                // never a fictitious time or a flashing user notification.
                box (x0 - 16, y0 - 9, 33, 21, dark);
                box (x0 - 15, y0 - 8, 31, 19, blue);
                box (x0 - 14, y0 - 7, 29, 17, dark);
                for (int eye : {-6, 6})
                {
                    box (x0 + eye - 2, y0 - 3, 5, 2, mint);
                    if (! beat)
                    {
                        box (x0 + eye - 2, y0 - 2, 2, 3, mint);
                        box (x0 + eye + 1, y0 - 2, 2, 3, mint);
                    }
                }
                box (x0 - 6, y0 + 6, 13, 1, mint);
                for (int col : {-7, 7}) box (x0 + col, y0 + (beat ? 4 : 5), 1, 2, mint);
                for (int col : {-10,10}) box (x0 + col, y0 + 12, 3, 3, dark);
                if (beat) glint (x0 + d * 20, y0, sun);
                break;
            }
            box (x0 - 12, y0 - 9, 25, 20, dark);
            box (x0 - 11, y0 - 8, 23, 18, sun);
            box (x0 - 8, y0 - 6, 17, 15, dark);
            // A gable and a dark beak outline keep the bird legible even
            // when the clock face is pure white.
            for (int j = 0; j < 8; ++j)
            {
                const int y = y0 - 16 + j;
                box (x0 - 2 * j - 1, y, 4 * j + 3, 1, dark);
                if (j > 0 && j < 7) box (x0 - 2 * j + 1, y, 4 * j - 1, 1, pink);
            }
            if (phase > .35f)
            {
                const int u = x0 - d * (beat ? 10 : 2);
                box (u - 7, y0 - 3, 15, 9, dark);
                box (u - 5, y0 - 5, 11, 13, dark);
                box (u - 6, y0 - 2, 13, 7, white);
                box (u - 4, y0 - 4, 9, 11, white);
                box (u - 3 * d - 1, y0 - 2, 2, 3, dark);
                box (u + 3 * d - 2, y0 + 2, 5, 3, mint);
                box (u - 8 * d - 3, y0 + 1, 7, 4, dark);
                box (u - 8 * d - 2, y0 + 2, 5, 2, pink);
            }
            wire (x0, y0 + 10, x0 + side * 8, y0 + 21, white);
            bead (x0 + side * 8, y0 + 21, sun);
            break;
        }
        case Tool::notes:
        {
            if (phase < .27f)
            {
                const auto p = carrier (d * 16, -19, phase / .27f);
                box (p.x - 7, p.y - 8, 15, 17, dark);
                box (p.x - 6, p.y - 7, 13, 15, sun);
                box (p.x + 2, p.y + 3, 5, 5, white);
            }
            if (phase < .52f) break;
            const float u = unit ((phase - .52f) / .46f);
            auto p = carrier (d * 20, -19, 1.f - u);
            p.x += px ((cue.zone == 1 ? 1 : -1) * u * (1 - u) * 68);
            const int y = p.y - px (u * (1 - u) * 65);
            for (int j = 0; j < 7; ++j)
            {
                box (p.x - 10 + j * 2, y + j, 22 - 3 * j, 1, dark);
                if (j > 0) box (p.x - 9 + j * 2, y + j, 20 - 3 * j, 1, j < 3 ? white : mint);
            }
            for (int j = 0; j < 3; ++j) box (p.x - d * (13 + 4 * j), y + 4 + j, 2, 1, dark);
            break;
        }
        default:
        {
            // Calculator lends two numeral tiles, then takes the sum back.
            for (int i = 0; i < (phase < .61f ? 2 : 1); ++i)
            {
                const bool sum = phase >= .61f;
                const float u = sum ? 1.f - unit ((phase - .76f) / .24f)
                                    : (phase - i * .22f) / .27f;
                if (u < 0) continue;
                const auto p = carrier (x + (sum ? 0 : i ? 10 : -10), -13, u);
                box (p.x - 6, p.y - 8, 13, 17, dark);
                box (p.x - 5, p.y - 7, 11, 15, sum ? sun : white);
                if (sum)
                {
                    for (int j = -5; j <= 5; j += 5) box (p.x - 3, p.y + j, 7, 2, dark);
                    box (p.x + 2, p.y - 4, 2, 5, dark);
                    box (p.x - 3, p.y, 2, 6, dark);
                    if (phase < .77f) glint (p.x + 9, p.y - 10, pink);
                }
                else
                {
                    box (p.x - 1, p.y - 5, 2, 11, dark);
                    box (p.x - 3, p.y - 4, 2, 2, dark);
                    box (p.x - 3, p.y + 5, 6, 1, dark);
                    if (phase > .47f)
                    {
                        box (x - 2, -17, 5, 1, dark);
                        box (x, -19, 1, 5, dark);
                    }
                }
            }
            break;
        }
    }
}
