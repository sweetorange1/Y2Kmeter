// A stage cue is latched once at the start. A sweeping scanner, a bass
// spike or a drag can choose the next show without shaking this one.
{
    using Mode = VisualStageModule::Mode;
    const auto point = cue.anchored ? target : juce::Point<int> (d * 26, -46);
    const auto click = [&] (float a, float b, int count)
    {
        return std::floor (unit ((phase - a) / (b - a)) * count) / count;
    };
    const auto shuttle = [&] (int x, int y, float t, float bend)
    {
        return juce::Point<int> (px (point.x + (x - point.x) * t + 4 * bend * t * (1.f - t)),
                                 px (point.y + (y - point.y) * t));
    };
    const auto hoop = [&] (int x, int y, int rx, int ry, int corners, Ink colour, float angle)
    {
        int prevX = x + px (std::cos (angle) * rx), prevY = y + px (std::sin (angle) * ry);
        for (int k = 1; k <= corners; ++k)
        {
            const float a = angle + k * juce::MathConstants<float>::twoPi / corners;
            const int u = x + px (std::cos (a) * rx), v = y + px (std::sin (a) * ry);
            wire (prevX, prevY, u, v, k % 3 ? colour : white);
            prevX = u;
            prevY = v;
        }
    };
    const int tick = px (phase * 18.f);
    const float angle = tick * .35f;
    const int origin = floor.x + 35 * d;
    const float in = click (.07f, .41f, 11), out = click (.68f, .97f, 9);
    if (cue.play == Play::prism)
    {
        // The centre is in the visible GL viewport. The twin copies only
        // this pet's bitmap; there is no texture readback or preset load.
        constexpr Ink colours[] { 0xff5fffe0, 0xffff60ad, 0xffffdf60, 0xff749aff, 0xffbc8bff };
        const auto id = (unsigned int) cue.variant;
        const auto colour = colours[id % 5];
        const int sides = 4 + (int) (id % 5);
        const bool autoMode = style > 0;
        const int y = point.y - 1;
        const float opening = click (.01f, .17f, 5) - click (.83f, .97f, 5);
        if (opening > 0.f)
        {
            hoop (point.x, y, px (19 * opening), px (22 * opening), sides, colour, angle);
            hoop (point.x, y, px (13 * opening), px (16 * opening), sides, blue, -angle);
        }
        for (int k = 0; k < (autoMode ? 2 : 1); ++k)
        {
            const float u = click (.14f + k * .08f, .46f + k * .08f, 10);
            if (u <= 0.f) continue;
            const int side = (cue.zone == 1 ? -1 : 1) * (k ? -1 : 1);
            const int stride = 42 + (int) (id % 3) * 4;
            const float merge = click (.67f + k * .06f, .89f + k * .06f, 8);
            if (merge >= 1.f) continue;
            const auto p = shuttle (side * stride, -15, u, side * (autoMode ? 19.f : 8.f));
            const int cx = px (p.x * (1.f - merge));
            const int cy = std::min (0, px ((p.y + 15) * (1.f - merge)));
            echo (cx, cy, k == 0, ((k ? pink : colour) & 0x00ffffffu) | 0xc8000000u);
            glint (cx + side * 11, cy - 26, white);
            if (u >= 1.f && merge < .2f)
            {
                const int t = cy - 38, hop = (tick & 1) ? 2 : 0;
                // The automatic twin carries the trigger's own sign.
                if (style == 1)
                {
                    hoop (cx, t, 5, 5, 8, sun, 0.f);
                    wire (cx, t, cx + hop, t - 3, white);
                }
                else if (style == 2)
                    for (int j = -2; j <= 2; ++j) box (cx + j * 3, t - 5 + std::abs (j) * 2, 2, 5 - std::abs (j) + hop, sun);
                else if (style == 3)
                {
                    wire (cx, t - 5, cx, t + 3, mint);
                    for (int j : {-1,1}) wire (cx, t + 3, cx + j * 4, t - 1, white);
                }
                else if (style == 4) hoop (cx, t, 5 + hop, 3 + hop, 8, pink, 0.f);
                else if (style == 5)
                {
                    bead (cx, t, sun);
                    wire (cx + 2, t, cx + 2, t - 6, sun);
                    wire (cx + 2, t - 6, cx + 5, t - 4, sun);
                }
            }
        }
        if (phase >= .9f)
            for (int i : {-1,1}) glint (i * 17, -27, colour);
        break;
    }

    if (phase < .18f)
        for (int side : { -1, 1 })
            glint (point.x + side * 7, point.y - 2, side < 0 ? mint : pink);
    const int symmetry = std::min (2, (int) cue.pattern[0]);
    const int folds = symmetry < 2 ? 6 + symmetry * 2 : 12;
    const auto mode = static_cast<Mode> (cue.variant);
    switch (mode)
    {
        case Mode::sonicSonar:
        {
            // The sweep detects a saucer. It scans the raised receiver,
            // picks up one blinking pixel and flees back to the sweep.
            const auto p = shuttle (0, -48, in - out, 18 * d);
            if (phase > .31f && phase < .72f)
            {
                for (int sign : {-1,1})
                    wire (p.x + sign * 4, p.y + 6, sign * 15, -16, mint);
                bead (d * (18 - px (click (.38f, .68f, 9) * 18)),
                      -18 - px (click (.38f, .68f, 9) * 24), sun);
            }
            box (p.x - 12, p.y, 25, 6, dark);
            box (p.x - 10, p.y - 2, 21, 6, dark);
            box (p.x - 6, p.y - 6, 13, 7, dark);
            box (p.x - 4, p.y - 8, 9, 3, dark);
            box (p.x - 5, p.y - 5, 11, 5, blue);
            box (p.x - 3, p.y - 7, 7, 5, mint);
            box (p.x - 3, p.y - 5, 2, 3, dark);
            box (p.x + 2, p.y - 5, 2, 3, dark);
            box (p.x - 10, p.y, 21, 2, white);
            for (int i = -2; i <= 2; ++i) box (p.x + 4 * i - 1, p.y + 3, 3, 2, (tick + i) & 1 ? pink : sun);
            break;
        }
        case Mode::wireframe3D:
        {
            // The chosen model unfolds like a flat-pack toy. Crank its
            // two wire faces apart, then feed the finished solid back.
            const auto p = shuttle (33 * d, -14, in - out, -10 * d);
            const int n = cue.pattern[1] == 2 ? 10 : cue.pattern[1] == 3 ? 3 : 4;
            const int depth = 1 + px (click (.39f, .59f, 5) * 7);
            for (int i = 0; i < 2; ++i)
                hoop (p.x + d * depth * i, p.y - i * depth, 10, 10, n, i ? pink : mint, .7854f);
            for (int i = 0; i < n; ++i)
            {
                const float phi = i * juce::MathConstants<float>::twoPi / n + .7854f;
                const int x = p.x + px (10 * std::cos (phi)), y = p.y + px (10 * std::sin (phi));
                wire (x, y, x + d * depth, y - depth, white);
            }
            if (phase > .51f && phase < .67f) glint (p.x, p.y - 17, sun);
            break;
        }
        case Mode::polarWave:
        {
            // Pluck the L/R ribbon like a two-string harp. The two
            // disturbances return along separate paths to the plot.
            const auto p = shuttle (d * 18, -19, in - out, 8 * d);
            for (int side : {-1,1})
            {
                const Ink ink = side < 0 ? mint : pink;
                int u = point.x + side * 4, v = point.y;
                for (int k = 1; k <= 12; ++k)
                {
                    const float s = k / 12.f;
                    const int x = px (point.x + (p.x - point.x) * s + side * (3 + std::sin (angle + s * 8) * (6 + 6 * level)));
                    const int y = px (point.y + (p.y - point.y) * s);
                    wire (u, v, x, y, ink);
                    if (k == 2 + tick % 9) glint (x, y, white);
                    u = x; v = y;
                }
            }
            break;
        }
        case Mode::lissajousRose:
        {
            const auto seed = shuttle (origin, -5, click (.02f, .30f, 9), d * 11.f);
            if (phase < .3f) { bead (seed.x, seed.y, pink); break; }
            box (origin - 8, -8, 17, 8, dark);
            box (origin - 7, -7, 15, 5, pink);
            if (phase < .68f)
                for (int k = 0; k < 3; ++k)
                {
                    const float t = (1 + 2 * k + (tick & 1)) / 7.f;
                    box (px (19 * d + (origin - 19 * d) * t), -15 + px (7 * t * t), 2, 2, blue);
                }
            const int y = -8 - px (click (.32f, .66f, 7) * 26);
            wire (origin, -8, origin, y, mint);
            if (phase > .45f) for (int side : { -1, 1 }) wire (origin, -14, origin + 7 * side, -19, mint);
            if (phase > .55f)
            {
                const int petals = 3 + 2 * symmetry;
                for (int i = 0; i < petals; ++i)
                {
                    const float phi = i * juce::MathConstants<float>::twoPi / petals + pan;
                    const int x = origin + px (7 * std::cos (phi)), v = y + px (7 * std::sin (phi));
                    box (x - 4, v - 4, 9, 9, dark);
                    box (x - 3, v - 3, 7, 7, pink);
                    box (x - 1, v - 2, 3, 3, white);
                }
                bead (origin, y, sun);
                if (phase > .72f)
                {
                    const auto pollen = shuttle (origin, y, 1.f - click (.72f, .99f, 7), 18 * d);
                    glint (pollen.x, pollen.y, sun);
                }
            }
            break;
        }
        case Mode::vortexTunnel:
        {
            for (int i = 0; i < 3; ++i)
            {
                const float t = click (.03f + .13f * i, .54f + .13f * i, 9);
                if (t >= 1.f) continue;
                const auto p = shuttle (16 * d, -18, t, -14 * d);
                hoop (p.x, p.y, 4 + px (t * 11), 4 + px (t * 11), folds, i & 1 ? pink : mint, angle);
            }
            if (phase > .29f)
                for (int i = 0; i < 4; ++i)
                {
                    const int x = -d * (18 + ((i * 7 + tick * 3) % 22));
                    wire (x, -6 - i * 6, x - d * (7 + i * 2), -5 - i * 6, i % 2 ? blue : white);
                }
            break;
        }
        case Mode::gravityNebula:
        {
            // A magnet tugs the constellation out of the nearest particle.
            const auto p = shuttle (43 * d, -20, in - out, -12 * d);
            int x = d * 19, y = -19;
            for (int i = 0; i < 6; ++i)
            {
                const int u = p.x + px (std::cos (angle + i * 1.05f) * (12 + i * 2));
                const int v = p.y + px (std::sin (angle + i * 1.05f) * 15);
                wire (x, y, u, v, blue);
                bead (u, v, i % 2 ? mint : sun);
                x = u; y = v;
            }
            break;
        }
        case Mode::prismKaleido:
            for (int i = 0; i < folds; ++i)
            {
                const float phi = i * juce::MathConstants<float>::twoPi / folds + angle;
                const auto p = shuttle (px (35 * std::cos (phi)), -20 + px (20 * std::sin (phi)),
                                        in - out, 12 * std::sin (phi));
                hoop (p.x, p.y, 4, 6, 4, i % 2 ? mint : pink, 0);
            }
            break;
        default:
        {
            // A satellite drops into a floor orbit, then slingshots home.
            const auto p = shuttle (px (44 * std::cos (angle)), -25 + px (18 * std::sin (angle)), in - out, d * 22.f);
            if (phase > .3f && phase < .8f) hoop (0, -25, 44, 18, 18, mint, 0);
            for (int side : {-1,1})
            {
                box (p.x + side * 10 - 5, p.y - 4, 11, 9, dark);
                box (p.x + side * 10 - 4, p.y - 3, 9, 7, blue);
                wire (p.x + side * 10, p.y - 3, p.x + side * 10, p.y + 3, mint);
            }
            box (p.x - 5, p.y - 6, 11, 13, dark);
            box (p.x - 4, p.y - 5, 9, 11, sun);
            glint (p.x, p.y - 7, white);
            break;
        }
    }
    break;
}
