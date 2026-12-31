// One star returns to the glass jar on each scoop. When three are caught,
// turn their actual positions into a tiny hanging constellation. Quantise
// the prop animation separately from the held cels of the original pet.
const float t = static_cast<float> (clock - starShow);
const int d = pose.netSide > 0 ? 1 : -1;
const auto twinkle = [&] (int x, int y, juce::uint32 tint, int size)
{
    // Keep the glint legible on both paper and neon spectrograms.
    for (int i = -size - 1; i <= size + 1; ++i)
    {
        const int row = std::abs (i);
        const int inside = row == 0 ? size : row == 1 ? 1 : row <= size ? 0 : -1;
        const int outside = row == 1 ? size : inside + 1;
        for (int k = -outside; k <= outside; ++k)
            dot (x + k, y + i, std::abs (k) <= inside ? tint : ink);
    }
    dot (x, y, white);
};
if (t < .51f)
{
    const float f = std::floor (t * 14.f) / 7.f;
    const int x = d * juce::roundToInt (14 - 22 * f);
    const int y = juce::roundToInt (-30 - 15 * std::sin (f * juce::MathConstants<float>::pi));
    twinkle (x, y, gold, 4);
    for (int i : {1, 2, 3}) dot (x + i * d, y + 3, white);
}
else if (collected % 3 == 0)
{
    const float rise = ease (std::clamp (std::floor ((t - .51f) * 10.f) / 5.f, 0.f, 1.f));
    const int drift = std::clamp ((int) ((t - 1.48f) * 20.f), 0, 8);
    const int dx = scroll == 0 ? -drift : scroll == 1 ? drift : 0;
    const int dy = scroll == 2 ? -drift : scroll == 3 ? drift : 0;
    constexpr juce::uint32 hues[] { blue, gold, pink };
    Point nodes[3];
    const int room = std::max (0, (origin.y - area.getY()) / s - 5);
    for (int k = 0; k < 3; ++k)
    {
        const auto sample = catchesAt[(size_t) k];
        const float shift = std::clamp ((sample.x - feet.x) / s * .16f, -8.f, 8.f);
        const float lift = std::clamp ((feet.y - sample.y) / s * .2f, 6.f, 18.f);
        const float x = (k - 1) * 27.f + shift + dx;
        const float y = (k == 1 ? 61.f : 40.f) + lift - dy;
        nodes[k] = { juce::roundToInt (-8 * d * (1.f - rise) + rise * x),
                     -std::min (room, juce::roundToInt (14.f + (y - 14.f) * rise)) };
        nodes[k].x = std::clamp (nodes[k].x, (area.getX() - origin.x) / s,
                                 (area.getRight() - origin.x - 1) / s);
    }
    if (rise >= 1 && drift < 5)
        for (int k = 0; k < 2; ++k)
        {
            const auto diff = nodes[k + 1] - nodes[k];
            const int n = std::max (std::abs (diff.x), std::abs (diff.y));
            for (int i = 1; i < n; i += 2)
            {
                const int px = nodes[k].x + diff.x * i / n;
                const int py = nodes[k].y + diff.y * i / n;
                dot (px, py + 1, ink);
                dot (px, py, i % 4 == 1 ? white : blue);
            }
        }
    for (int k = 0; k < 3; ++k)
        twinkle (nodes[k].x, nodes[k].y, hues[k], drift > 5 ? 2 : k == 1 ? 7 : 4);
}
else if (t < .98f)
{
    const int n = static_cast<int> ((t - .5f) * 10.f);
    for (int k = 0; k < 1 + (collected - 1) % 3; ++k)
        twinkle (-d * (20 + n * 2), -17 - n * 3 - k * 10, k == 0 ? gold : blue, 3);
}
