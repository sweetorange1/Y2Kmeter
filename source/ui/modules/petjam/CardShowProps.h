// RoomPlay::paint, in the native 40 px coordinate space. The record, word
// cursor and snapshot borrow real card geometry. Only the actor's art moves.
{
    const int zone = cue.zone;
    const int t = px (phase * 36.f);
    const auto ink = (cue.variant & 1) ? pink : mint;
    const auto note = [&] (int x, int y, Ink colour)
    {
        box (x - 3, y - 2, 6, 5, dark);
        box (x - 2, y - 1, 4, 3, colour);
        box (x + 1, y - 9, 3, 10, dark);
        box (x + 2, y - 8, 1, 9, colour);
        box (x + 3, y - 9, 4, 5, dark);
        box (x + 3, y - 8, 3, 3, colour);
    };
    const auto pos = [&] (int from, int to, float mix)
    {
        return from + px ((to - from) * unit (mix));
    };
    if (zone == 2)
    {
        const auto x0 = local (cue.detail.getTopLeft()).x;
        const auto x1 = local (cue.detail.getTopRight()).x;
        const int y = target.y;
        const float sweep = unit ((phase - .04f) * 1.24f);
        const int cursor = pos (x0, x1, sweep);
        if (cue.anchored && x1 > x0 && phase < .91f)
        {
            // Leave the name fully readable. The bouncing ball and the
            // coloured trail are placed just under the printed characters.
            box (x0, y, x1 - x0, 2, dark);
            box (x0, y, cursor - x0, 1, pink);
            const int top = local (cue.detail.getTopLeft()).y;
            bead (cursor, top - 3 - t % 3, sun);
        }
        for (int i = 0; i < 3; ++i)
        {
            const float u = unit ((phase - .06f - i * .225f) / .305f);
            if (u <= 0.f || u >= 1.f) continue;
            const int from = pos (x0, x1, (.08f + i * .225f) * 1.24f);
            note (pos (from, 17 * d, u) + px (d * 55.f * u * (1.f - u)),
                  pos (y + 9, -21, u), i == 1 ? sun : mint);
        }
        if (frame == 3)
            for (int i = 0; i < 3; ++i)
                note (d * (22 + i * 11), -28 - (i & 1) * 7, i == 1 ? pink : mint);
        break;
    }
    if (zone == 3)
    {
        // Frame the artist credit, flash once, eject a pocket photo.
        if (cue.anchored && phase < .39f)
        {
            const int x0 = local (cue.detail.getTopLeft()).x;
            const int x1 = local (cue.detail.getTopRight()).x;
            for (int side : { -1, 1 })
            {
                const int a = (side < 0 ? x0 : x1) + 2 * side;
                box (a, target.y - 6, 2, 8, dark);
                box (a - (side > 0 ? 6 : 0), target.y, 8, 2, dark);
                box (a, target.y - 5, 1, 6, sun);
                // Brief viewfinder guides bridge tall, empty lower thirds.
                // Widely spaced dashes stay readable over other card controls.
                if (phase > .07f && phase < .30f)
                {
                    const int tip = d * 15;
                    const int len = std::max (std::abs (tip - a), std::abs (target.y + 21));
                    const int count = std::clamp (len / 10, 1, 28);
                    const int limit = px (count * unit ((phase - .07f) / .11f));
                    for (int i = 1; i <= limit; ++i)
                    {
                        const float f = (float) i / (count + 1.f);
                        const int x = pos (tip, a, f);
                        const int y = pos (-14, target.y + 3, f);
                        box (x - 1, y, 3, 2, dark);
                        box (x - 1, y, 2, 1, frame == 2 ? white : sun);
                    }
                }
            }
        }
        const int lens = 14 * d;
        if (phase >= .23f && phase < .33f)
        {
            glint (lens, -23, white);
            for (int i = -1; i <= 1; ++i)
                wire (lens + d * (4 + i * 5), -25, lens + d * (6 + i * 10), -35 + i * 3, sun);
            glint (target.x, target.y + 4, sun);
        }
        if (phase > .32f)
        {
            // The exposure comes straight out of the credit. The paper
            // wobbles on the way down, then develops in the pet's hand.
            const float u = unit ((phase - .32f) / .38f);
            const float fall = u * u * (3.f - 2.f * u);
            const int flutter = px (std::sin (u * 12.56637f) * (1.f - u) * 14.f);
            const int x = pos (target.x, d * 29, u) + flutter;
            const int y = pos (target.y + 3, -20, fall);
            const int h = px (unit (u * 4.f) * 20.f);
            box (x - 9, y - 1, 19, h + 2, dark);
            box (x - 8, y, 17, h, white);
            if (h > 13)
            {
                box (x - 7, y + 1, 15, 13, 0xff392656);
                if (phase > .68f)
                {
                    box (x - 4, y + 4, 9, 8, white);
                    box (x - 6, y + 7, 13, 3, white);
                    box (x - 3, y + 3, 7, 1, white);
                    for (int k : { -2, 2 }) box (x + k, y + 5, 1, 2, dark);
                    box (x - 1, y + 8, 3, 1, dark);
                    box (x - 5, y + 16, 11, 1, pink);
                    glint (x + 8, y, sun);
                }
            }
        }
        break;
    }
    if (zone == 4)
    {
        const int x = d * 27;
        const int end = x + d * (beat ? -9 : 9);
        // Brass metronome. The real BPM cell blinks when the weight hits.
        for (int j = 0; j < 7; ++j)
        {
            box (x - j - 3, -24 + 3 * j, 7 + 2 * j, 3, dark);
            box (x - j - 2, -24 + 3 * j, 5 + 2 * j, 3, 0xffb35868);
        }
        box (x - 11, -5, 23, 5, dark);
        box (x - 9, -4, 19, 2, sun);
        wire (x, -7, end, -30, white);
        const int u = x + (end - x) * 2 / 3;
        box (u - 3, -24, 7, 5, dark);
        box (u - 2, -23, 5, 3, sun);
        if (beat && cue.anchored) glint (target.x, target.y, sun);
        if (frame != 3) glint (end, -30, beat ? mint : pink);
        break;
    }
    if (zone == 5)
    {
        const int key = cue.pattern[0] % 7;
        const int pressed = (key + std::min (4, int (phase * 6))) % 7;
        const int start = d > 0 ? 11 : -46;
        box (start - 2, -14, 39, 14, dark);
        for (int i = 0; i < 7; ++i)
        {
            const int x = start + 5 * i;
            box (x, -12, 4, 10, pressed == i ? mint : white);
            if (i != 2 && i != 6) box (x + 3, -12, 3, 6, dark);
            if (i == key) box (x, -3, 4, 2, cue.pattern[1] ? sun : pink);
        }
        if (beat && cue.anchored) glint (target.x, target.y, mint);
        note (start + 5 * pressed + 2, -22 - (t % 4), mint);
        break;
    }

    // Pull a disc out of the actual sleeve. The platter sits a hand's
    // width away; its contact edge is under the tapping flipper.
    const float drop = unit ((phase - .04f) / .22f);
    const float back = unit ((phase - .78f) / .215f);
    const float height = drop - back;
    const int platter = 29 * d;
    const int u = pos (target.x, platter, drop - back);
    const int y = pos (target.y, -17, drop * drop - back) - px (20 * back * (1 - back));
    const bool deck = phase >= .255f && phase < .78f;
    if (! deck && height > .08f && height < .97f)
    {
        // Two offset rims make a moving CD stand out against its much
        // larger parent disc. Their direction reverses as it goes home.
        const int dir = back > 0.f ? 1 : -1;
        for (int i : { 1, 2 })
        {
            const int z = y + dir * 7 * i;
            const int x = u + dir * i * d * 3;
            const Ink rim = i == 1 ? mint : pink;
            box (x - 6, z + dir * 11, 13, 3, dark);
            box (x - 5, z + dir * 11 + 1, 11, 1, rim);
            for (int s : { -1, 1 })
                wire (x + s * 6, z + dir * 11 + 1, x + s * 11, z + dir * 6, rim);
        }
    }
    if (phase >= .10f && phase < .85f)
    {
        box (platter - 16, -6, 33, 6, dark);
        box (platter - 15, -5, 31, 2, mint);
        for (int i = 0; i < 3; ++i) box (platter + 6 + 3 * i, -3, 2, 2, i < 2 ? pink : sun);
    }
    if (cue.anchored && (height < .94f || deck))
    {
        // A blinking eject key marks the source while the tiny record spins.
        const int h = target.y + 8;
        box (target.x - 5, h, 11, 2, dark);
        for (int row = 0; row < 4; ++row)
            box (target.x - row, h - 5 + row, 2 * row + 1, 1, beat ? sun : white);
    }
    if (phase > .985f || phase < .025f) break;
    const int tick = (t + (beat ? 3 : 0)) & 7;
    if (style == 5)
    {
        box (u - 14, y - 10, 29, 20, dark);
        box (u - 13, y - 9, 27, 17, mint);
        box (u - 12, y - 7, 25, 11, dark);
        box (u - 10, y + 6, 21, 2, pink);
        for (int side : { -7, 7 })
        {
            box (u + side - 3, y - 5, 7, 7, white);
            box (u + side - 1, y - 3, 3, 3, dark);
            box (u + side + (tick % 3 - 1), y - 6, 1, 2, pink);
        }
    }
    else
    {
        const bool cd = style == 2;
        const int r = 12;
        for (int j = -r; j <= r; ++j)
        {
            const int half = int (std::sqrt (float (r * r - j * j)));
            box (u - half - 1, y + j, 2 * half + 3, 1, dark);
            box (u - half, y + j, 2 * half + 1, 1, cd ? 0xffcabffc : 0xff27223c);
        }
        const Ink label[] { ink, sun, blue, mint, pink, blue, white };
        const Ink accent = label[std::clamp (style, 0, 6)];
        for (int j = -4; j <= 4; ++j)
        {
            const int w = std::abs (j) > 2 ? 5 : 9;
            box (u - w / 2, y + j, w, 1, accent);
        }
        box (u - 1, y - 1, 3, 3, dark);
        box (u, y, 1, 1, white);
        constexpr int offsets[] { 0, 6, 9, 6, 0, -6, -9, -6 };
        const int x = offsets[tick], z = offsets[(tick + 2) & 7];
        for (int side : { -1, 1 })
        {
            line (u + side * x, y + side * z, u + side * x + z / 3, y + side * z - x / 3, white);
            line (u + side * (x * 3 / 4), y + side * (z * 3 / 4),
                  u + side * (x * 3 / 4) + z / 3, y + side * (z * 3 / 4) - x / 3, cd ? pink : blue);
        }
        if (style == 3)
            for (int i = -2; i <= 2; ++i) box (u - 9, y + i * 4, 19, 1, 0xff3ca074);
        if (style == 4)
        {
            box (u - 8, y + 4, 17, 5, white);
            box (u - 5, y + 6, 11, 1, pink);
        }
        if (style == 1 && deck)
        {
            wire (platter + d * 13, -5, platter + d * 15, -22, white);
            wire (platter + d * 15, -22, platter + d * 8, -20, sun);
        }
    }
    if (deck && beat)
    {
        for (int i = 0; i < 3; ++i)
            wire (u + d * 15, y - 4 + i * 4, u + d * 21, y - 7 + i * 7, sun);
        note (u + 10 * d, y - 19, mint);
    }
}
