// Main transport, the nearest EQ thumb, a visible playlist slot and the
// cover have separate animations. All coordinates are local to this pet.
{
    const auto dest = [&] (float t, int x, int y)
    {
        float q = std::floor (unit (t) * 18.f) / 18.f;
        return juce::Point<int> (px (target.x + (x - target.x) * q),
                                 px (target.y + (y - target.y) * q));
    };
    // At the end of the cover flourish the actor leans 3 px forward.
    // Keep a gap between the large sleeve and the little print in hand.
    const int base = floor.x + (cue.zone == 4 ? 40 : 34) * d;
    const bool compact = style == 1;
    const int dy = compact ? -13 : -19;
    const float k = std::min (phase / .31f, (1 - phase) / .19f);
    const auto p = dest (k, base, dy);
    const auto slot = [&] (Ink tint)
    {
        box (target.x - 9, target.y - 2, 19, 5, dark);
        box (target.x - 8, target.y - 1, 17, 3, tint);
        box (target.x - 6, target.y, 12, 1, white);
    };
    if (cue.zone == 2)
    {
        // Lower a tiny copy of the selected slider to the wrench. The
        // electrical lead goes back to the exact thumb, including preamp.
        const Ink tint = level > .55f ? pink : level < .45f ? blue : mint;
        slot (tint);
        const int y = p.y + (beat ? 2 : 0);
        const int x = p.x;
        wire (target.x, target.y + 2, x, y - 11, tint);
        box (x - 9, y - 12, 19, 26, dark);
        box (x - 8, y - 11, 17, 24, white);
        box (x - 3, y - 10, 7, 22, dark);
        for (int j = -9; j <= 9; j += 3)
            for (int side : {-1, 1}) box (x + 6 * side - 1, y + j, 2, 1, dark);
        const int thumb = y + 7 - px (level * 14);
        box (x - 7, thumb - 3, 15, 7, dark);
        box (x - 6, thumb - 2, 13, 5, tint);
        box (x - 4, thumb, 9, 1, white);
        if (beat && k >= .98f)
        {
            wire (15 * d, -19, x - d * 6, thumb, sun);
            glint (x - d * 7, thumb - 2, sun);
        }
    }
    else if (cue.zone == 3)
    {
        // The list lends a song ticket. A vacant slot gets a question
        // mark and opens an empty filing box, never invents a track.
        const bool empty = pan < 0.f;
        const auto tint = empty ? sun : (cue.pattern[2] & 1) ? mint : pink;
        slot (tint);
        const int x = p.x, y = p.y - (k >= .98f ? 4 : 0);
        box (x - 8, y - 10, 17, 19, dark);
        box (x - 7, y - 9, 15, 17, white);
        box (x - 5, y - 7, 11, 2, tint);
        if (empty)
        {
            box (x - 3, y - 4, 6, 2, dark);
            box (x + 2, y - 3, 2, 4, dark);
            box (x, y, 2, 3, dark);
            box (x, y + 4, 2, 2, dark);
        }
        else
        {
            box (x, y - 4, 2, 8, dark);
            box (x + 1, y - 4, 4, 3, dark);
            box (x - 4, y + 2, 6, 4, dark);
        }
        box (base - 15, -14, 31, 15, dark);
        box (base - 14, -13, 29, 11, blue);
        box (base - 12, -13, 25, 4, dark);
        box (base - 5, -8, 11, 5, white);
        box (base - 3, -7, 7, 3, tint);
        if (phase > .37f && phase < .79f)
            glint (base + d * 11, -17, tint);
    }
    else if (cue.zone == 4)
    {
        // A tiny album in a contact sheet travels from the cover.
        const int x = p.x, y = p.y;
        box (x - 13, y - 13, 27, 27, dark);
        box (x - 12, y - 12, 25, 25, white);
        box (x - 10, y - 10, 21, 19, blue);
        box (x - 7, y - 8, 6, 6, sun);
        for (int j = 0; j < 9; ++j)
            box (x + 2 - j, y + j, 2 * j + 1, 1, j % 3 ? mint : pink);
        if (beat) glint (x - 10, y - 10, sun);
    }
    else
    {
        // The real seek thumb acts as a jack. A loose cable is a stopped
        // player, a paused one has two sleeping bars, and a running deck
        // sends a signal down to a miniature speaker.
        const bool idle = cue.pattern[0] == 2, pause = cue.pattern[0] == 1;
        const Ink tint = idle ? sun : pause ? blue : style == 2 ? pink : mint;
        if (cue.anchored && style != 2) slot (tint);
        if (style == 2) glint (target.x, target.y, tint);
        const int x = base, y = compact ? -10 : -16;
        const int w = compact ? 10 : 13;
        const int jackX = x, jackY = y - w - 2 - (idle ? 6 : 0);
        const auto plug = dest (k, jackX, jackY);
        const int mid = plug.y - (plug.y - target.y) / 3;
        wire (target.x, target.y, target.x, mid, tint);
        wire (target.x, mid, plug.x, mid, tint);
        wire (plug.x, mid, plug.x, plug.y, tint);
        if (! idle && ! pause && k >= .98f)
        {
            const auto tap = dest (std::fmod (phase * 5.f, 1.f), jackX, jackY);
            bead (tap.y < mid ? target.x : jackX, tap.y, sun);
        }
        box (plug.x - 3, plug.y - 8, 7, 9, dark);
        box (plug.x - 2, plug.y - 7, 5, 6, tint);
        box (plug.x - 1, plug.y, 3, 4, dark);
        box (plug.x, plug.y, 1, 3, sun);
        box (x - w, y - w, w * 2 + 1, w * 2 + 2, dark);
        box (x - w + 1, y - w + 1, w * 2 - 1, w * 2, tint);
        box (x - w + 2, y - w + 2, w * 2 - 3, w * 2 - 2, dark);
        if (pause)
            for (int side : {-1,1}) box (x + side * 4 - 1, y - 6, 3, 12, white);
        else
        {
            int rim = w - (beat && ! idle ? 4 : 6);
            for (int j = -rim; j <= rim; ++j)
            {
                const int half = std::min (rim, (rim * 3) / 2 - std::abs (j));
                box (x - half, y + j, 2 * half + 1, 1, 0xff646184);
            }
            box (x - 3, y - 3, 7, 7, dark);
            box (x - 2, y - 2, 5, 5, white);
        }
        if (beat && k > .98f && ! pause && ! idle)
        {
            for (int j : {-1, 0, 1})
                wire (x + d * (w + 2), y + j * 3, x + d * (w + 10), y + j * 8, pink);
            glint (x - d * (w + 3), y, sun);
        }
        if (idle && k > .98f) glint (jackX, jackY + 3, sun);
    }
}
