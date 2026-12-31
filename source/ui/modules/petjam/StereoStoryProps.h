// Radar fishing and split-channel patch cords. An action keeps its
// initial target even while the stereo image changes on every audio frame.
{
    const auto point = [&] (int x, int y, float amount)
    {
        const auto u = std::floor (unit (amount) * 14.f) / 14.f;
        return juce::Point<int> (px (x + (target.x - x) * u), px (y + (target.y - y) * u));
    };
    if (cue.play == Play::beam)
    {
        const bool caught = cue.anchored && phase >= .35f;
        const int tipX = d * (frame == 2 ? 21 : 37);
        const int tipY = frame == 2 ? -55 : -39;
        if (frame != 3)
        {
            wire (d * 16, -18, tipX, tipY, sun);
            box (tipX - 2, tipY - 2, 5, 4, dark);
            box (tipX - 1, tipY - 1, 3, 2, mint);
        }
        auto at = point (d * 34, -18, phase < .43f ? phase / .27f : 1.f - (phase - .43f) / .25f);
        if (! cue.anchored) at = { d * 36, -17 };
        const int x = at.x, y = std::min (-6, at.y);
        if (frame != 3)
        {
            const int sag = phase < .22f ? 8 : 0;
            line (tipX, tipY, (tipX + x) / 2, (tipY + y) / 2 + sag, dark);
            line ((tipX + x) / 2, (tipY + y) / 2 + sag, x, y, dark);
            box (x - 2, y - 6, 5, 8, dark);
            box (x - 1, y - 5, 3, 3, pink);
            box (x - 1, y - 2, 3, 3, white);
        }
        if (cue.anchored && phase >= .22f && phase < .49f)
        {
            // Radar fan pings in two rings, while luminous dots twinkle.
            const int r = 8 + 4 * ((int) (phase * 15) % 3);
            for (int i = 0; i < 12; ++i)
            {
                const float angle = (float) i * juce::MathConstants<float>::pi / 6.f;
                const int ax = target.x + px (r * std::cos (angle)), ay = target.y + px (r * std::sin (angle));
                if (style == 1 && i % 3 == 0) glint (ax, ay, sun);
                else box (ax, ay, 2, 2, mint);
                if (style == 2) box (2 * ax - target.x, 2 * ay - target.y, 2, 2, blue);
            }
        }
        if (! caught)
        {
            if (frame == 4) { wire (x, y, x + 4, y + 3, white); wire (x + 4, y + 3, x + 6, y, white); }
            break;
        }
        const int side = cue.zone == 1 ? -1 : cue.zone == 2 ? 1 : d;
        const auto ink = cue.zone == 1 ? mint : cue.zone == 2 ? pink : sun;
        const int jump = frame == 3 ? 6 : 0;
        const int fx = x + jump * d, fy = frame == 3 ? -8 : y + 3;
        const int tail = int (phase * 10) % 2 == 1 ? 1 : -1;
        // A short round body and forked tail. A strong echo yields a larger fish.
        const int w = 11 + px (level * 5);
        for (int i = 0; i < w; ++i)
        {
            const int h = std::min ({ 5, 2 + i, 1 + w - i });
            box (fx + i * side, fy - h, 1, 2 * h + 1, dark);
            box (fx + i * side, fy - h + 1, 1, 2 * h - 1, i % 5 == 4 ? white : ink);
        }
        for (int i = 0; i < 5; ++i)
        {
            const int tx = fx + (w + i) * side;
            box (tx, fy - i + tail, 1, i * 2 + 1, dark);
            if (i > 0 && i < 4) box (tx, fy - i + tail + 1, 1, i * 2 - 1, ink);
        }
        box (fx + side * 3, fy - 2, 2, 2, dark);
        if (frame == 4) glint (fx + 7 * side, fy - 10, sun);
        break;
    }

    const bool repair = style >= 3;
    const int bank = std::clamp (int (cue.pattern[0]), 0, 2);
    const int pull = px (pan * 12.f);
    if (! cue.anchored)
    {
        // No active bin on this side of the spectrum. Leave both leads loose.
        for (int side : { -1, 1 }) wire (side * 14, -23, side * 29, -3, side < 0 ? mint : pink);
        break;
    }
    for (int side : { -1, 1 })
    {
        const auto ink = side < 0 ? mint : pink;
        const int hx = 14 * side, hy = -23;
        // The resident handles the selected side first and retrieves it
        // last. An L and R drop are distinguishable even on a centred mix.
        const bool early = (cue.zone == 1) == (side < 0);
        const float delay = early ? 0.f : .105f;
        const float throwOut = phase < .6f ? (phase - delay) / .23f : (1.f - phase - delay) / .2f;
        auto pin = point (hx, hy, throwOut);
        const int spread = repair ? (phase > .49f && phase < .82f ? 3 : 11) : 10 + bank * 3;
        const int x = pin.x + side * spread;
        const int y = pin.y + (repair ? 0 : side * pull);
        const int slack = phase < .28f || phase > .77f ? 9 : 0;
        const int elbow = (hx + x) / 2 + side * (7 + slack);
        wire (hx, hy, elbow, (hy + y) / 2 + slack, ink);
        wire (elbow, (hy + y) / 2 + slack, x, y, ink);
        if (repair)
        {
            const int edge = side == 1 ? x : x - 8;
            box (edge, y - 4, 9, 9, dark);
            box (edge + 1, y - 3, 7, 7, ink);
            for (int k = 1; k <= 3; ++k) box (x + k * 2 * side, y - 2, 1, 4, dark);
            if (side < 0) wire (x, y, x + 5, y, sun);
        }
        else
        {
            // A line uses a pulley, a filled band has handles and the
            // bar display has clips which close around the selected band.
            if (style == 0)
            {
                box (x - 4, y - 4, 9, 9, dark);
                box (x - 3, y - 3, 7, 7, ink);
                box (x - 1, y - 1, 3, 3, dark);
            }
            else if (style == 1) { box (x - 4, y - 4, 9, 9, dark); box (x - 3, y - 3, 7, 7, ink); }
            else { wire (x, y - 5, x, y + 5, ink); wire (x, y - 5, x - side * 4, y - 5, ink); }
            if (phase > .33f && phase < .7f) wire (x, y, pin.x, pin.y, ink);
        }
        if (phase > .28f && phase < .69f)
        {
            const int n = (int (phase * 18) + side + 8) % 7;
            bead (elbow + (x - elbow) * n / 7, (hy + y) / 2 + (y - hy) * n / 14, white);
        }
    }
    if (phase > .28f && phase < .8f)
    {
        if (repair && phase > .49f)
        {
            const int yy = target.y + (target.y - local (cue.bounds.getTopLeft().toFloat()).y < 16 ? 20 : 0);
            wire (target.x - 5, yy - 9, target.x - 1, yy - 5, mint);
            wire (target.x - 1, yy - 5, target.x + 6, yy - 13, mint);
        }
        else glint (target.x, target.y, sun);
    }
}
