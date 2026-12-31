case Play::mirror:
{
    const auto wristY = [&] (int side) { return side == d ? (beat ? -15 : -12) : -17; };
    if (cue.zone == 2)
    {
        // The needle fires a semaphore pennant. Raise the matching flag
        // with the other flipper, then hoist the first back up its halyard.
        const bool together = level >= .5f;
        const int side = together ? 1 : -1;
        const auto ink = together ? mint : pink;
        const auto p = toHand (std::min (phase / .30f, (1.f - phase) / .24f), side * 22, -21);
        if (cue.anchored)
        {
            // The hoisted flag travels along the taut half of the line.
            // On the held cel its pole still connects to the near wrist.
            if (frame != 3) wire (side * 12, wristY (side), p.x, p.y, white);
            wire (p.x, p.y, target.x, target.y, white);
            if (phase < .18f || phase > .83f) glint (target.x, target.y, ink);
        }
        const auto flag = [&] (int x, int y, int sign, Ink colour)
        {
            wire (x, y, x, y - 15, white);
            for (int i = 0; i < 11; ++i)
            {
                box (x + sign * i, y - 15 + i / 2, 1, 11 - i, dark);
                if (i > 0 && i < 9) box (x + sign * i, y - 14 + i / 2, 1, 9 - i, colour);
            }
        };
        flag (p.x, p.y, side, ink);
        if (phase >= .3f && phase <= .77f)
        {
            flag (-side * 20, -18, -side, mint);
            wire (-side * 12, wristY (-side), -side * 20, -18, white);
        }
    }
    else if (cue.zone == 3)
    {
        // Pull the hook out to the actual width mark. It recoils into
        // its case in five short steps with a burst at the catch.
        const auto p = toHand (unit ((phase - .67f) * 7.f) + unit (1.f - phase / .31f), d * 16, -14);
        const int x = d * 16, y = -14;
        wire (x, y, p.x, p.y, sun);
        wire (x, y - 3, p.x, p.y - 3, cue.variant == 0 ? sun : white);
        const int ticks = std::clamp (std::max (std::abs (p.x - x), std::abs (p.y - y)) / 5, 1, 72);
        for (int k = 1; k < ticks; ++k)
            box (x + (p.x - x) * k / ticks, y - 3 + (p.y - y) * k / ticks, 1, k % 4 ? 2 : 4, dark);
        box (p.x - 2, p.y - 8, 5, 12, dark);
        box (p.x - 1, p.y - 7, 3, 10, mint);
        if (phase > .78f && phase < .91f) glint (d * 23, -20, sun);
    }
    else if (cue.zone == 4)
    {
        // A pair of weights falls out of the selected balance rail.
        const int tilt = px (pan * (phase > .29f && phase < .75f ? 7.f : 2.f));
        wire (-24, -17 - tilt, 24, -17 + tilt, sun);
        for (int side : {-1, 1})
        {
            const int x = side * 24, y = -17 + tilt * side;
            if (frame != 3) wire (side * 12, wristY (side), side * 17, -17 + tilt * side * 17 / 24, sun);
            wire (x, y, x - 6, y + 7, white);
            wire (x, y, x + 6, y + 7, white);
            box (x - 7, y + 7, 15, 3, dark);
            box (x - 6, y + 7, 13, 1, side < 0 ? mint : pink);
            const int weight = std::clamp (2 + px (pan * side * 2), 1, 4);
            const auto p = toHand (std::min (phase / .33f, (1.f - phase) / .22f), x, y + 6);
            for (int i = 0; i < weight; ++i)
            {
                box (p.x - 5, p.y - 3 * i - 2, 11, 4, dark);
                box (p.x - 4, p.y - 3 * i - 1, 9, 2, side == 1 ? pink : mint);
            }
        }
    }
    else if (cue.anchored)
    {
        // A twin peels out of the phase display, tries a high five,
        // and dissolves back into the same plot. Poor correlation misses.
        const int gap = level > .62f ? 34 : 53;
        const auto p = toHand (std::min (phase / .34f, (1.f - phase) / .29f), d * gap, 0);
        const auto tint = level > .62f ? 0xdd32dfd3u : 0xddff6193u;
        if (style == 1) echo (p.x + d * 7, p.y - 4, true, 0x66798fff);
        if (sprite.isValid())
        {
            g.setColour (juce::Colours::white);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImageTransformed (sprite, juce::AffineTransform::scale (-1.f, 1.f)
                .translated ((float) (p.x + 20), (float) (p.y - 40)), false);
            echo (p.x, p.y, true, (tint & 0x00ffffffu) | 0x70000000u);
        }
        if (phase < .29f || phase > .74f)
            for (int i : { -1, 1 }) glint (target.x + i * 14, target.y, i > 0 ? pink : mint);
        if (beat && phase > .32f)
        {
            if (gap == 34)
            {
                glint (d * 17, -17, sun);
                for (int k : { -1, 1 }) wire (d * (17 + k * 3), -24, d * (17 + k * 6), -29, pink);
            }
            else
            {
                wire (d * 24, -25, d * 31, -17, pink);
                wire (d * 24, -17, d * 31, -25, pink);
            }
        }
    }
    break;
}
case Play::keys:
{
    const auto ink = (cue.variant & 1) ? pink : mint;
    const auto note = [&] (int x, int y)
    {
        box (x - 4, y - 2, 8, 5, dark);
        box (x - 3, y - 3, 6, 7, dark);
        box (x - 3, y - 1, 6, 3, ink);
        box (x - 2, y - 2, 4, 5, ink);
        wire (x + 3, y, x + 3, y - 11, ink);
        wire (x + 3, y - 11, x + 8, y - 8, ink);
    };
    if (cue.zone == 4)
    {
        // The fork rings up to the sampled tuner LED. A bent fork
        // springs straight, and the tuning error changes the spark colour.
        const int sway = px (pan * (frame == 1 ? 6 : frame == 2 ? -3 : 0));
        const int x = d * 21;
        for (int side : {-1, 1}) wire (x + side * 4, -22, x + side * 4 + sway, -37, mint);
        wire (x - 4, -22, x + 4, -22, mint);
        wire (x, -22, d * 12, -13, white);
        if (cue.anchored)
        {
            const auto p = toHand (unit (1.f - (phase - .24f) * 2.4f), x + sway, -37);
            if (phase >= .24f && phase < .76f)
                for (int i : { -1, 1 })
                    for (int j = -3; j <= 3; ++j)
                        box (p.x + i * (8 - std::abs (j)), p.y + 2 * j, 2, 2, std::abs (pan) < .11f ? mint : pink);
            if (phase > .64f) glint (target.x, target.y, std::abs (pan) < .11f ? mint : pink);
        }
    }
    else if (cue.zone == 3)
    {
        // The pitch class caught on the real circle drives a hand crank.
        const int x = d * 27;
        const int tooth = (cue.pattern[0] + 12 - px (unit (1.f - phase / .64f) * 8)) % 12;
        for (int i = 0; i < 12; ++i)
        {
            const float angle = (i - 3) * juce::MathConstants<float>::pi / 6.f;
            const int u = x + px (11 * std::cos (angle)), v = -16 + px (11 * std::sin (angle));
            if (i == tooth)
            {
                wire (x, -16, u, v, sun);
                if (cue.anchored && phase < .78f) wire (u, v, target.x, target.y, ink);
                bead (u, v, sun);
            }
            else { box (u - 1, v - 1, 4, 4, dark); box (u, v, 2, 2, white); }
        }
        wire (d * 12, -13, x, -16, white);
        bead (x, -16, mint);
        if (cue.anchored) glint (target.x, target.y, ink);
        if (phase > .64f && phase < .9f) note (x, -37);
    }
    else if (cue.zone == 1)
    {
        // A note bounces off the pedal and flies back to the active key.
        const int pedal = beat ? -4 : -7;
        const auto p = toHand (std::min (phase / .32f, (1.f - phase) / .43f), d * 22, pedal - 3);
        const float u = unit ((phase - .36f) / .64f);
        wire (d * 4, -2, d * 25, pedal, sun);
        box (d * 6 - 2, -3, 5, 3, dark);
        box (d * 6 - 1, -2, 3, 1, mint);
        if (cue.anchored)
        {
            const int hop = px (4 * u * (1 - u) * 25.f);
            note (p.x + d * hop / 2, p.y - hop);
            if (phase < .13f || phase > .89f) glint (target.x, target.y, sun);
        }
        if (beat) for (int side : {-1, 1}) box (d * (22 + side * 7), -14, 2, 4, sun);
    }
    else
    {
        // Feed the selected note into the punch, then unwind the eight
        // neighbouring columns as a perforated tape. Each dot is sampled.
        const auto p = toHand (phase * 3.3f, d * 18, -13);
        if (cue.anchored && phase < .3f) note (p.x, p.y);
        const int width = px (unit ((phase - .21f) * 1.95f) * 8.f);
        const int top = -21 + (frame == 3 ? 3 : 0);
        if (width)
        {
            const int edge = d > 0 ? 17 : -17 - 4 * width;
            box (edge - 1, top - 1, 4 * width + 3, 15, dark);
            box (edge, top, 4 * width + 1, 13, 0xfffff5d1);
        }
        for (int i = 0; i < width; ++i)
        {
            const int x = d * (19 + 4 * i);
            box (x, top + 1, 1, 1, blue);
            box (x, top + 11, 1, 1, blue);
            for (int j = 0; j < 3; ++j)
                if (cue.pattern[(size_t) i] & (1 << j)) box (x - 1, top + 3 + j * 3, 3, 2, dark);
        }
        if (width && frame == 4) glint (d * 21, -24, sun);
    }
    break;
}
