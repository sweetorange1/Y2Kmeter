{
    const int z = cue.zone;
    if (z == 1 || z == 2)
    {
        // A fairground strength tester: hit the pad, follow the plunger
        // to the actual peak mark. Its bell flashes when the plunger arrives.
        const int side = z == 1 ? 1 : -1;
        const int hx = side * 16;
        box (hx - 7, -4, 15, 5, dark);
        box (hx - 6, -3, 13, 2, blue);
        box (hx - 4, beat ? -6 : -9, 9, beat ? 3 : 6, dark);
        box (hx - 3, beat ? -5 : -8, 7, beat ? 1 : 3, pink);
        if (cue.anchored)
        {
            const float t = phase < .55f ? unit ((phase - .23f) / .27f) : unit ((.87f - phase) / .22f);
            const auto ball = toHand (1.f - t, hx, -7);
            const int x = target.x, y = target.y;
            if (phase > .22f && phase < .87f)
            {
                line (hx, -6, ball.x, ball.y, sun);
                box (ball.x - 5, ball.y - 2, 11, 5, dark);
                box (ball.x - 4, ball.y - 1, 9, 3, mint);
            }
            for (int i = 0; i < 9; ++i)
            {
                const int half = i < 2 ? 1 : i < 6 ? 4 : 6;
                box (x - half - 1, y - 11 + i, half * 2 + 3, 1, dark);
                if (i && i < 8) box (x - half, y - 11 + i, half * 2 + 1, 1, sun);
            }
            box (x - 1, y - 2, 3, 2, dark);
            if (t >= .99f)
                for (int dir : { -1, 1 })
                {
                    wire (x + dir * 9, y - 8, x + dir * 12, y - 11, sun);
                    wire (x + dir * 10, y - 4, x + dir * 13, y - 4, pink);
                }
        }
    }
    else if (z == 3 || z == 4)
    {
        // The RMS mark becomes a brass calibration weight. The three
        // heights match the handle drawn on the cut, including rebound.
        const int side = z == 3 ? 1 : -1; // Same inward turn as playDynamics.
        const int x = side * 29, tray = beat ? -10 : frame == 4 ? -13 : -18;
        const int coils = beat ? 2 : 4;
        for (int i = 0; i < coils; ++i)
        {
            const int h = tray + 3, dx = (i & 1) ? 4 : -4;
            wire (x+dx, h + (-3-h)*i/coils, x-dx, h + (-3-h)*(i+1)/coils, sun);
        }
        box (x-10, -4, 21, 4, dark);
        box (x-9, -3, 19, 2, blue);
        box (x-10, tray, 21, 3, dark);
        box (x-9, tray+1, 19, 1, mint);
        const float travel = unit (std::min (phase / .22f, (1.f-phase) / .21f));
        if (travel > 0.f)
        {
            const auto p = toHand (travel, x, tray);
            const int base = p.y - px (travel * (1.f-travel) * 36);
            const int rows = 1 + px (level * 2.f);
            const int top = base - 6 - rows*2;
            box (p.x-2, top-4, 5, 5, dark);
            box (p.x-1, top-3, 3, 3, sun);
            box (p.x-4, top, 9, 4, dark);
            box (p.x-3, top+1, 7, 3, sun);
            box (p.x-6, top+3, 13, base-top-3, dark);
            box (p.x-5, top+4, 11, base-top-5, sun);
            box (p.x-4, top+4, 1, base-top-5, white);
            for (int i = 0; i < rows; ++i)
                box (p.x-1, base-3-i*2, 5, 1, dark);
            if (beat) glint (x+side*9, top, pink);
        }
    }
    else if (z == 8 || z == 9)
    {
        // A seismograph stylus pulls a real 12-column excerpt off the crest
        // graph. The little print retains both the curve and fill style.
        const auto p = toHand (unit (phase / .31f), d * 18, -7);
        const int cols = px (12.f * unit ((phase - .15f) * 2.1f));
        const int x = p.x - (d < 0 ? 2 * cols : 0);
        box (x - 1, p.y - 13, 2 * cols + 3, 16, dark);
        box (x, p.y - 12, 2 * cols + 1, 14, white);
        for (int i = 0; i < cols; ++i)
        {
            const int v = (int) cue.pattern[(size_t) i];
            box (x + 2 * i, p.y - v, 2, z == 8 ? v + 1 : 1, z == 8 ? blue : dark);
            if (i % 2 == 0) box (x + 2 * i, p.y - 11, 1, 1, pink);
        }
        const int pen = p.x;
        wire (d * 18, -10, pen, p.y - 3, sun);
        glint (pen, p.y - 3, pink);
    }
    else if (z >= 10)
    {
        // Bass drum, snare and cymbal. Strike a different surface in
        // each band, and launch matching pulses back into its lane.
        const Ink tint = z == 10 ? pink : z == 11 ? mint : sun;
        // Plant the instrument on the floor while the drummer rocks back.
        const int x = floor.x + 28 * d, y = z == 10 ? -11 : z == 11 ? -8 : -20;
        if (z < 12)
        {
            box (x - 9, y - 4, 19, -y + 3, dark);
            box (x - 8, y - 3, 17, -y + 1, tint);
            for (int i = -6; i < 7; i += 6) box (x + i, y, 2, -y, dark);
        }
        else wire (x, y, x, -2, dark);
        wire (x - 11, y - 5, x + 11, y - 5 + (beat ? 2 : 0), z == 12 ? sun : white);
        const int gripY = (z == 12 ? -17 : -13) + (beat ? 2 : 0);
        const int headX = beat ? x : d * 22;
        const int headY = y - (beat ? 7 : 17);
        wire (d * 15, gripY, headX, headY, sun);
        box (headX - 3, headY - 2, 7, 5, dark);
        box (headX - 2, headY - 3, 5, 7, dark);
        box (headX - 2, headY - 1, 5, 3, sun);
        box (headX - 1, headY - 2, 3, 5, sun);
        box (headX - 1, headY - 1, 2, 1, white);
        if (beat && cue.anchored)
        {
            const float stroke = phase * (z - 5);
            const auto p = toHand (1.f - unit ((stroke - std::floor (stroke)) * 1.5f), x, y - 7);
            for (int i = 0; i < z - 8; ++i) bead (p.x + d * 5 * i, p.y - i * 3, tint);
        }
    }
    else
    {
        // The readout winds a spring. Its cap rides the expansion and
        // flicks a luminous piston back towards the measured DR row.
        const int width = (beat ? 9 : 19) + px (level * 8.f);
        const int x = d * 19, y = -13;
        for (int i = 0; i < 5; ++i)
        {
            const int u = x + d * width * i / 5;
            wire (u, y - 4, u + d * width / 10, y + 4, pink);
            wire (u + d * width / 10, y + 4, x + d * width * (i + 1) / 5, y - 4, mint);
        }
        const int end = x + d * width;
        box (end - 2, y - 8, 5, 17, dark);
        box (end - 1, y - 7, 3, 15, sun);
        if (cue.anchored)
        {
            const auto p = toHand (.5f + .5f * std::cos (phase * juce::MathConstants<float>::twoPi * (z == 6 ? 2 : 3)), end, y);
            box (p.x - 4, p.y - 4, 9, 9, dark);
            box (p.x - 3, p.y - 3, 7, 7, z == 5 ? mint : z == 6 ? blue : pink);
            if (z == 7 && beat) glint (p.x, p.y - 6, sun);
            if (style == 1) box (p.x - 2, p.y, 5, 1, white);
        }
    }
}
