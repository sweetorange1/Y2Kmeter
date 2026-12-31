// One scoop from a real ridge or history lane. Everything except the
// returning glints uses the same latched spectrum as the held pose.
{
    const bool history = cue.play == Play::cart;
    const bool vertical = history && (style & 2) != 0;
    const Ink dye = cue.ink && juce::Colour (cue.ink).getBrightness() > .3f ? cue.ink : mint;
    const auto at = cue.anchored ? target : juce::Point<int> (d * 32, -52);
    const auto click = [&] (float a, float b, int count)
    {
        return std::floor (unit ((phase - a) / (b - a)) * count) / count;
    };
    const auto carry = [&] (int x, int y, float u, int arc)
    {
        return juce::Point<int> (px (at.x + (x - at.x) * u),
            px (at.y + (y - at.y) * u - 4 * arc * u * (1.f - u)));
    };
    if (history)
    {
        const auto sample = [&] (int x, int y, bool upright)
        {
            for (int j = 0; j < 12; ++j)
            {
                const int h = 1 + cue.pattern[(size_t) j];
                const int low = (style & 8) ? h : 2;
                const int offset = (j - 6) * ((style & 1) ? -2 : 2);
                if (upright) box (x - h, y + offset, low + h, 2, dark);
                else box (x + offset, y - h, 2, low + h, dark);
                if (upright) box (x - h + 1, y + offset, low + h - 2, 1, dye);
                else box (x + offset, y - h + 1, 1, low + h - 2, dye);
            }
        };
        // The cart's pantograph reaches the selected trace, clamps on and
        // folds back into the drive. Twin-lane tape has two visible reels.
        if (phase < .57f)
        {
            const float reach = click (.03f, .22f, 9) - click (.32f, .54f, 11);
            // Even fully folded the inner claw stops at the cart's
            // fender. The jaws and the driver's cheek stay separate.
            const auto elbow = carry (33 * d, -10, 1.f - reach, 9);
            const int u = elbow.x, v = elbow.y;
            wire (d * 16, -9, u, v, sun);
            wire (d * 14, -5, u - 3 * d, v, blue);
            const int jaw = phase < .22f ? 17 : 13;
            for (int side : { -1, 1 })
            {
                if (vertical)
                {
                    wire (u - 4, v + jaw * side, u + 4, v + jaw * side, sun);
                    wire (u + 4, v + jaw * side, u + 4, v + (jaw - 4) * side, white);
                }
                else
                {
                    wire (u + jaw * side, v - 4, u + jaw * side, v + 3, sun);
                    wire (u + jaw * side, v - 4, u + (jaw - 4) * side, v - 4, white);
                }
            }
            if (phase > .21f) sample (u, v, vertical && reach > .45f);
            if (phase > .19f && phase < .33f) glint (u, v - 11, sun);
        }
        if (phase > .47f)
        {
            const float out = click (.47f, .78f, 8);
            // The 31 px cassette rolls out of the rear bumper. Showing
            // it at half-width from the centre hid it under the driver.
            const int cx = -d * (32 + px (out * 14)), cy = -10 - px (5 * out * (1.f - out) * 4);
            if (phase < .8f) wire (-12 * d, -6, cx, cy + 4, pink);
            if (cue.zone == 2)
            {
                // An open reel keeps spinning as the cart rides away.
                // The selected right-channel envelope meters its tape tail.
                const int y = std::min (-13, cy);
                for (int j = -13; j <= 13; ++j)
                {
                    const int x = px (std::sqrt ((float) (169 - j * j)));
                    box (cx - x, y + j, x * 2 + 1, 1, dark);
                    if (x > 2) box (cx - x + 1, y + j, x * 2 - 1, 1, dye);
                }
                for (int k = 0; k < 3; ++k)
                {
                    const float phi = px (phase * 22) * .44f + k * 2.0944f;
                    const int u = cx + px (std::cos (phi) * 7), v = y + px (std::sin (phi) * 7);
                    box (u - 2, v - 3, 5, 7, dark);
                    box (u - 3, v - 2, 7, 5, dark);
                    box (u - 1, v - 2, 2, 2, white);
                }
                bead (cx, y, sun);
                for (int k = 0; k < 11; ++k)
                {
                    const int h = (int) cue.pattern[(size_t) k] / 2;
                    box (cx - d * (k * 2 + 1), y + 11 - h, 2, h + 2, dark);
                    box (cx - d * (k * 2 + 1), y + 11 - h, 1, h + 1, pink);
                }
                if (phase > .76f) glint (cx - d * 11, y - 10, sun);
                break;
            }
            box (cx - 15, cy - 9, 31, 19, dark);
            box (cx - 14, cy - 8, 29, 17, dye);
            box (cx - 12, cy - 6, 25, 10, white);
            box (cx - 9, cy - 4, 19, 6, dark);
            for (int side : { -1, 1 })
            {
                const int hub = cx + side * 7;
                box (hub - 2, cy - 3, 5, 5, white);
                box (hub - 1, cy - 2, 3, 3, dark);
                box (hub + (px (phase * 13) & 1), cy - 1, 1, 1, sun);
            }
            for (int k = 0; k < 12; ++k)
            {
                const int h = 1 + cue.pattern[(size_t) k] / 3;
                box (cx - 11 + k * 2, cy + 8 - h, 1, h, dark);
            }
            if (cue.zone != 0)
            {
                const int mark = cx + (cue.zone == 1 ? -11 : 10);
                box (mark, cy - 6, 2, 2, cue.zone == 1 ? blue : pink);
            }
            if (phase > .76f) glint (cx - d * 16, cy - 10, sun);
        }
        break;
    }

    // Snow belongs to every winter camp activity, never the tape cart.
    // Sparse, stepped flakes keep the central silhouette and tool clear.
    const int snowfall = (int) (phase * 18.f);
    for (int i = 0; i < 6; ++i)
    {
        const int drift = (snowfall + 5 * i) % 14;
        // Keep the leading flakes inside the scene even on the long skid.
        const int side = i & 1 ? 1 : -1;
        const int x = side * (24 + (side == d ? 5 : 12) * (i / 2)) - d * (drift / 3);
        const int y = -48 + drift * 3;
        if (i == 0 || i == 3)
        {
            box (x - 2, y, 5, 1, white);
            box (x, y - 2, 1, 5, white);
            for (int side : {-1, 1})
            {
                box (x + side, y - 1, 1, 1, 0xff97d3ff);
                box (x + side, y + 1, 1, 1, 0xff97d3ff);
            }
        }
        else
            box (x, y, 2, 2, i & 1 ? white : 0xff97d3ff);
    }

    if (phase < .27f && cue.anchored)
    {
        for (int i = 0; i < 12; ++i)
            box (at.x - 12 + i * 2, at.y - (int) cue.pattern[(size_t) i], 2, 2, i & 1 ? dye : white);
        glint (at.x, at.y, sun);
    }
    if (style == 0 || style == 2)
    {
        // A ball from the mountain (or a pulse on the dark ridges)
        // hits the tail of the skis. Powder flies while the pet brakes.
        const auto p = carry (-d * 30, -12, click (.07f, .30f, 10), 12);
        const int radius = 5 + px (unit (phase / .3f) * 6 + level * 2);
        if (phase < .55f)
        {
            for (int j = -radius; j <= radius; ++j)
            {
                const int dx = px (std::sqrt ((float) (radius * radius - j * j)));
                box (p.x - dx, p.y + j, 2 * dx + 1, 1, dark);
                if (dx > 1 && std::abs (j) < radius)
                    box (p.x - dx + 1, p.y + j, 2 * dx - 1, 1, style == 2 ? (j % 3 == 0 ? mint : blue)
                         : (j > 4 ? 0xff97d3ff : white));
            }
            glint (p.x - 3, p.y - 3, style == 2 ? white : blue);
        }
        if (phase > .30f)
            for (int i = 0; i < 7; ++i)
            {
                const int age = (px (phase * 24) + i * 4) % 13;
                const int u = -d * (15 + 3 * age), v = -3 - i % 3 - (age * (12 - age)) / 3;
                box (u, v, 3, 3, blue);
                box (u, v, 2, 2, white);
            }
    }
    else if (style == 1)
    {
        // A loose thread balloons into a pair of bow loops at the collar.
        const float u = click (.06f, .44f, 13);
        for (int k = 0; k < 7; ++k)
        {
            const auto point = carry (d * 21, -17, unit (u * 1.45f - k * .075f), 9);
            const int y = point.y + (k % 3 - 1) * 3;
            box (point.x - 3, y, 8, 5, dark);
            box (point.x - 2, y + 1, 6, 3, k & 1 ? pink : dye);
        }
        if (phase >= .46f)
            for (int side : { -1, 1 })
                for (int k = 0; k < 9; ++k)
                {
                    const int x = side * (9 + k), y = -27 + k / 3;
                    box (x, y - k / 2, 1, 3 + k, dark);
                    if (k < 8) box (x, y - k / 2 + 1, 1, k + 1, k % 2 ? dye : pink);
                }
    }
    else if (style == 3)
    {
        const float flight = click (.07f, .33f, 8) - click (.65f, .98f, 8) * .74f;
        const auto p = carry (d * 30, -34, flight, 18);
        wire (d * 16, -16, p.x, p.y + 10, sun);
        for (int side : { -1, 1 })
        {
            wire (p.x, p.y - 10, p.x + side * 9, p.y, white);
            wire (p.x + side * 9, p.y, p.x, p.y + 12, mint);
        }
        wire (p.x, p.y - 10, p.x, p.y + 12, pink);
        wire (p.x - 8, p.y, p.x + 8, p.y, dye);
    }
    else if (style == 4)
    {
        const int x = d * 28, y = -17;
        wire (d * 16, -12, x, -12, sun);
        wire (x - 6, y - 10, x, y - 17, sun);
        wire (x, y - 17, x + 6, y - 10, sun);
        box (x - 7, y - 12, 15, 24, dark);
        box (x - 9, y - 8, 19, 18, dark);
        box (x - 7, y - 7, 15, 16, phase > .48f ? sun : blue);
        box (x - 5, y - 11, 11, 2, pink);
        box (x - 5, y + 10, 11, 1, pink);
        box (x - 1, y + 12, 3, 4, dark);
        for (int k = 0; k < 6; ++k)
        {
            const auto p = carry (x - 4 + k % 3 * 4, y - 5 + k / 3 * 8, click (.03f * k, .33f + .056f * k, 10), 17);
            if (phase < .55f) bead (p.x, p.y, k % 2 ? white : pink);
        }
        if (phase > .55f)
        {
            glint (x, y, pink);
            for (int side : { -1, 1 }) wire (x + side * 5, y - 6, x + side * 5, y + 7, white);
        }
        if (phase > .55f) for (int k : { -1, 1 }) glint (x + k * 11, y - 15, sun);
    }
    else
    {
        for (int k = 0; k < 4; ++k)
        {
            const int tip = px (click (.73f, .91f, 5) * k * 6) * d;
            const auto p = carry (d * 25 + tip, -6 - k * 10 + std::abs (tip), click (.1f * k, .26f + .11f * k, 9), 6);
            box (p.x - 6, p.y - 5, 13, 11, dark);
            box (p.x - 5, p.y - 4, 11, 9, k % 2 ? blue : dye);
            wire (p.x - 4, p.y - 3, p.x + 3, p.y - 3, white);
            box (p.x + 3, p.y, 2, 3, mint);
        }
    }
    break;
}
