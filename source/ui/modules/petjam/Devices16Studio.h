// Prop coordinates are in sprite pixels. Only the mechanism travels.
// The musical readout and the recording controls remain fully functional.
{
    const float u = phase;
    const auto move = [&] (float t, int x, int y)
    {
        const float k = std::floor (unit (t) * 12.f) / 12.f;
        return juce::Point<int> (px (target.x * (1 - k) + x * k), px (target.y * (1 - k) + y * k));
    };
    if (cue.play == Play::metronome)
    {
        const bool key = cue.zone == 2 || cue.style == 2;
        const int n = std::min (5, int (u * 6.f));
        const float deploy = std::min (u * 6, (1 - u) * 6);
        // The player steps nine pixels along the row. Even at that
        // closest step the first pipe meets the mallet, not the face.
        const int stem = floor.x + (key ? 42 : 34) * d;
        const auto at = move (deploy, stem, -33);
        if (cue.anchored)
        {
            box (target.x - 8, target.y - 2, 17, 4, dark);
            box (target.x - 7, target.y - 1, 15, 2, key ? mint : sun);
            wire (target.x, target.y, at.x, at.y, key ? white : sun);
        }
        if (! key)
        {
            // The left counter unwinds a pendulum. Each measured pulse
            // tips the weight in the opposite direction and rings a bell.
            const int side = (n & 1) ? -d : d;
            const int bob = at.x + (n == 0 || n == 5 ? 0 : side * 11);
            wire (at.x, at.y, bob, at.y + 15, white);
            box (at.x - 3, at.y - 3, 7, 7, dark);
            box (at.x - 2, at.y - 2, 5, 5, pink);
            box (at.x - 1, at.y - 2, 2, 1, white);
            int y = at.y + 15;
            box (bob - 4, y - 8, 9, 4, dark);
            box (bob - 6, y - 6, 13, 8, dark);
            box (bob - 7, y, 15, 4, dark);
            box (bob - 9, y + 3, 19, 4, dark);
            box (bob - 2, y + 7, 5, 3, dark);
            box (bob - 1, y + 7, 3, 2, pink);
            box (bob - 3, y - 7, 7, 2, sun);
            box (bob - 5, y - 5, 11, 8, sun);
            box (bob - 6, y + 1, 13, 3, sun);
            box (bob - 8, y + 4, 17, 2, sun);
            box (bob - 4, y - 4, 2, 5, white);
            if (n > 0 && n < 5)
            {
                for (int i : {-1, 1}) wire (bob + side * 10, y + i, bob + side * 14, y + i * 4, pink);
                glint (bob - side * 8, y - 6, mint);
            }
        }
        else
        {
            // Seven bells, rotated around the measured tonic. Minor thirds
            // hang a little lower. An unresolved key keeps the bells muted.
            constexpr Ink spectrum[] { pink, sun, mint, blue, 0xffca82ff, 0xffff9156, white };
            const auto root = std::max (0, int (cue.pattern[0]) - 1);
            const bool minor = cue.pattern[1] != 0;
            box (at.x - 16, at.y - 2, 33, 4, dark);
            box (at.x - 15, at.y - 1, 31, 2, white);
            for (int j = 0; j < 7; ++j)
            {
                const int index = (j + root) % 7;
                const bool struck = n > 0 && n < 5 && (j == n - 1 || (n > 2 && j == n + 2));
                const auto ink = cue.pattern[0] == 0 ? white : spectrum[index];
                const int x = at.x + d * (j - 3) * 5;
                const int y = at.y + (struck ? 5 : 2);
                const int len = 22 - j * 2 + (minor && j == 2 ? 3 : 0);
                box (x - 2, y, 5, len, dark);
                box (x - 1, y + 1, 3, len - 2, ink);
                box (x, y + 2, 1, 3, white);
                if (struck) glint (x, y + len + 1, ink);
            }
            if (n == 5) glint (at.x, at.y - 7, mint);
        }
    }
    else
    {
        const bool waiting = cue.pattern[0] != 0;
        const bool transport = cue.zone == 2 || cue.zone == 12;
        const auto ink = waiting ? mint : 0xffff3958u;
        // During a live take the player leans up to 15 px into the deck.
        // Let the cartridge slide along with that last push, maintaining
        // clearance for the tally stick held just in front of its edge.
        const int endX = waiting ? floor.x + 30 * d
                                 : d * std::max (36, floor.x * d + 36);
        const auto p = move (std::min (u / .21f, (1.f - u) / .17f), endX, -15);
        const int x = p.x, y = p.y;
        if (cue.anchored && u < .84f)
        {
            box (target.x - 5, target.y - 1, 11, 3, dark);
            box (target.x - 4, target.y, 9, 1, ink);
            if (u > .03f && u < .22f)
                for (int step = 1; step < 4; ++step)
                    bead (target.x + (x - target.x) * step / 4, target.y + (y - target.y) * step / 4, ink);
        }
        if (waiting && transport)
        {
            // A folding, black-and-white clapboard. Never turn on the real
            // record light and never touch a take while rehearsing.
            box (x - 13, y - 6, 27, 17, dark);
            box (x - 12, y - 5, 25, 3, white);
            for (int i = 0; i < 4; ++i)
                line (x - 12 + i * 7, y - 3, x - 9 + i * 7, y - 5, dark);
            const int angle = frame == 1 ? 11 : 0;
            for (int j = 0; j < 26; ++j)
            {
                int top = y - 10 - angle * j / 25;
                box (x - 13 + j, top, 1, 5, dark);
                if (j % 7 < 4) box (x - 13 + j, top + 1, 1, 3, white);
            }
            box (x - 8, y + 1, 16, 2, white);
            box (x - 8, y + 5, 10, 2, mint);
            if (beat) glint (x + d * 14, y - 9, sun);
        }
        else
        {
            // The upper instrument ejects its own cartridge. The transport
            // in a live take instead feeds a red leader tape from the dot.
            if (transport && ! waiting && u < .84f)
                wire (target.x, target.y, x, y - 7, pink);
            box (x - 15, y - 10, 31, 21, dark);
            box (x - 14, y - 9, 29, 19, cue.style == 2 ? blue : white);
            box (x - 12, y - 7, 25, 14, dark);
            if (cue.style == 2)
            {
                for (int side : {-1, 1})
                {
                    const int hub = x + 7 * side;
                    box (hub - 4, y - 4, 9, 8, white);
                    box (hub - 3, y - 3, 7, 6, blue);
                    box (hub - 1, y - 2, 3, 4, dark);
                    box (hub + (beat ? 1 : -2), y - 4, 2, 3, sun);
                }
                if (u > .22f && u < .82f)
                {
                    // An escaped ribbon runs back to the hand.
                    wire (x, y + 8, x, -1, blue);
                    wire (x, -1, d * 16, -2, blue);
                    wire (d * 16, -2, d * 14, -12, blue);
                }
            }
            else if (cue.style == 1)
            {
                for (int i = 0; i < 2; ++i)
                    for (int k = 0; k < 4 + (i == beat ? 3 : 0) + px (pan * 3); ++k)
                        box (x - 10 + 2 * k, y - 5 + i * 6, 1, 4, k > 6 ? pink : mint);
            }
            else if (cue.style == 3)
            {
                for (int k = 0; k < 2; ++k)
                {
                    const int needle = x - 6 + 12 * k;
                    box (needle - 5, y - 5, 11, 10, sun);
                    line (needle, y + 4, needle + (k == beat ? -3 : 3), y - 4, dark);
                    box (needle + 2, y - 5, 3, 1, pink);
                }
            }
            else
            {
                for (int k = 0; k < 11; ++k)
                {
                    const int h = 1 + (k * 3 + 2 * beat) % 5;
                    box (x - 10 + 2 * k, y - h, 1, 2 * h, mint);
                }
            }
            if (! waiting)
            {
                box (x - 3, y - 15, 7, 6, dark);
                box (x - 2, y - 14, 5, 4, beat ? pink : ink);
            }
            else if (frame == 2) glint (x + d * 15, y - 10, sun);
        }
    }
}
