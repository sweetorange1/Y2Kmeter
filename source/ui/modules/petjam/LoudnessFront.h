// Inside RoomPlay::paintLayer, after the character. The paper and the
// printer use the same latched row, even while the live digits change.
if (! cue.anchored || cue.zone < 10 || cue.zone > 14 || phase < .09f) return;
const int metric = cue.zone - 10;
const bool hot = cue.pattern[0] != 0, upward = cue.pattern[1] != 0;
const auto slot = local (cue.detail.getCentre());
constexpr Ink stripes[] { mint, 0xff8ed5ff, 0xffdfb2ff, sun, 0xffffafc6 };
const Ink stripe = hot ? pink : stripes[metric];
const Ink paper = hot ? 0xffffe3c8 : 0xfffff8dd;
const auto ticket = [&] (int x, int y)
{
    // Black keyline, coloured header, punched sides and a serrated tear.
    box (x - 14, y, 29, 28, dark);
    box (x - 13, y + 1, 27, 26, paper);
    box (x - 13, y + 1, 27, 7, stripe);
    for (int i = -12; i <= 12; i += 4)
    {
        box (x + i - 1, y + 27, 3, 2, dark);
        box (x + i, y + 27, 1, 1, paper);
    }
    for (int side : {-1, 1})
        for (int i = 1; i <= 3; ++i)
            box (x + 13 * side, y + 4 * i + 6, 1, 2, dark);

    // Five labels in a 3x5 dot-matrix print head. No font rasterisation
    // or heap allocation per paint.
    constexpr int L = 044447, U = 055557, F = 074644, S = 074717, M = 057555;
    constexpr int I = 072227, T = 072222, P = 075744, R = 075655, dash = 000700;
    constexpr int names[][6] = { { L,U,F,S,dash,M }, { L,U,F,S,dash,S },
                                 { L,U,F,S,dash,I }, { T,P }, { R,M,S } };
    const int count = metric == 3 ? 2 : metric == 4 ? 3 : 6;
    for (int i = 0; i < count; ++i)
    {
        if (metric == 0 && i == 5)
        {
            box (x + 8, y + 2, 1, 5, dark);
            box (x + 12, y + 2, 1, 5, dark);
            box (x + 9, y + 3, 1, 1, dark);
            box (x + 11, y + 3, 1, 1, dark);
            box (x + 10, y + 4, 1, 1, dark);
            continue;
        }
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 3; ++col)
                if (names[metric][i] & (1 << (14 - row * 3 - col)))
                    box (x - 2 * count + 1 + 4 * i + col, y + 2 + row, 1, 1, dark);
    }

    // Stamp the captured tenths. A signed value is independent of both
    // the user's meter floor and the normalised bar length.
    const int value = std::min (1399, std::abs (cue.variant));
    const int whole = value / 10;
    const int places = whole >= 100 ? 3 : whole >= 10 ? 2 : 1;
    const Ink dye = hot ? 0xffb4122f : dark;
    int pen = x - ((places + 1) * 5 + 2 + (cue.variant < 0 ? 4 : 0)) / 2;
    if (cue.variant < 0) { box (pen, y + 14, 3, 1, dye); pen += 4; }
    const auto digit = [&] (int n)
    {
        constexpr int segments[] { 63, 6, 91, 79, 102, 109, 125, 7, 127, 111 };
        const int bits = segments[n];
        if (bits & 1)  box (pen,     y + 10, 4, 1, dye);
        if (bits & 2)  box (pen + 3, y + 10, 1, 5, dye);
        if (bits & 4)  box (pen + 3, y + 14, 1, 5, dye);
        if (bits & 8)  box (pen,     y + 18, 4, 1, dye);
        if (bits & 16) box (pen,     y + 14, 1, 5, dye);
        if (bits & 32) box (pen,     y + 10, 1, 5, dye);
        if (bits & 64) box (pen,     y + 14, 4, 1, dye);
        pen += 5;
    };
    if (places == 3) digit (whole / 100);
    if (places > 1) digit (whole / 10 % 10);
    digit (whole % 10);
    box (pen, y + 17, 1, 2, dye);
    pen += 2;
    digit (value % 10);
    // The same summit pennant as the lit ladder. Ink only the steps
    // reached by this reading, leaving a faint route to the top.
    const int reached = px (unit (cue.value) * 5.f);
    for (int i = 0; i < 5; ++i)
        box (x - 11 + i * 3, y + 25 - i, 3, i + 1, i < reached ? dye : 0xffbcada1);
    box (x + 4, y + 20, 1, 6, dark);
    for (int i = 0; i < 3; ++i)
        box (x + 5, y + 20 + i, i == 1 ? 6 : 4, 1, hot ? dye : 0xffd42772);
};

if (phase < .36f)
{
    // Feed in four clicks, clipping at the lip rather than scaling text.
    const int rows = std::min (29, 5 + 6 * (int) ((phase - .09f) / .045f));
    const int top = upward ? slot.y - rows : slot.y + 1;
    juce::Graphics::ScopedSaveState guard (g);
    if (g.reduceClipRegion (slot.x - 14, top, 29, rows))
        ticket (slot.x, upward ? top : top + rows - 29);
}
else if (phase < .64f)
{
    const float t = std::floor (unit ((phase - .36f) / .14f) * 9.f) / 9.f;
    const int flutter = px (4.f * std::sin (t * juce::MathConstants<float>::twoPi));
    const int x = px (slot.x * (1.f - t)) + flutter;
    const float start = (float) (slot.y + (upward ? -29 : 1));
    const int y = px (start * (1.f - t * t) - 36.f * t * t - 20.f * t * (1.f - t));
    ticket (x, y);
    if (frame == 2)
        for (int side : {-1, 1})
        {
            line (side * 18, -32, side * 21, -36, dark);
            line (side * 20, -28, side * 25, -29, dark);
            glint (side * 22, -34, hot ? pink : sun);
            if (hot)
            {
                box (side * 18 - 1, -45, 3, 7, dark);
                box (side * 18, -44, 1, 4, pink);
                box (side * 18 - 1, -37, 3, 2, dark);
            }
        }
}
else if (phase < .90f)
{
    // A little split, then two halves. The gap reveals the pet's actual
    // eyes (and any outfit) instead of painting another face over it.
    const int gap = phase < .705f ? 3 : phase < .77f ? 10 : 15;
    for (int side : {-1, 1})
    {
        const int edge = side * gap;
        const int y = -36 + (frame == 5 ? 3 : 2 * side);
        {
            juce::Graphics::ScopedSaveState guard (g);
            if (g.reduceClipRegion (edge + (side < 0 ? -14 : 0), y, 15, 29))
                ticket (edge, y);
        }
        for (int i = 0; i < 28; i += 2)
            box (edge - (i % 4 ? 0 : side), y + i, 1, 2, dark);
    }
}
else
{
    const int drift = std::min (4, (int) ((phase - .90f) * 50.f));
    for (int side : {-1, 1})
    {
        const int x = side * (19 + 3 * drift), y = -16 + drift * 3;
        box (x - 4, y, 9, 5, dark);
        box (x - 3, y + 1, 7, 3, paper);
        box (x - 2, y + 1, 3, 1, stripe);
        glint (side * (15 + drift * 2), -30 - drift, stripe);
    }
}
