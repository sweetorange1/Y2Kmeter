// Included inside RoomPlay::paint in the translated sprite coordinate system.
// Keep the sampled colour even for custom three-band palettes.
const Ink tint = 0xff000000u | ((Ink) cue.variant & 0x00ffffffu);
const auto dot = local (cue.anchor);
const auto pixel = [] (float f) { return juce::roundToInt (f); };
const auto unit = [] (float t) { return std::clamp (t, 0.f, 1.f); };
const auto mote = [&] (int x, int y)
{
    box (x - 2, y - 1, 5, 3, dark);
    box (x - 1, y - 2, 3, 5, dark);
    glint (x, y, tint);
    box (x, y - 1, 1, 1, white);
};
const int wrist = d * 14, jar = d * 22;
if (cue.style == 1)
{
    // XY: uncorked glass jar. A point from the actual cloud drops in,
    // illuminates the glass, then escapes as a flock of three tiny lights.
    const bool full = phase >= .43f && phase < .72f;
    wire (wrist, -13, jar - 4 * d, -13, mint);
    box (jar - 3, -22, 7, 4, dark);
    box (jar - 4, -22, 9, 2, dark);
    box (jar - 3, -21, 7, 1, white);
    box (jar - 5, -17, 11, 10, dark);
    box (jar - 4, -18, 9, 12, dark);
    box (jar - 3, -17, 7, 10, full ? tint : 0xff395175u);
    box (jar - 4, -16, 1, 8, mint);
    box (jar + 4, -16, 1, 8, blue);
    box (jar - 3, -16, 1, 4, white);
    box (jar - 2, -8, 5, 1, mint);
    box (jar - 2, -20, 1, 3, mint);
    box (jar + 2, -20, 1, 3, blue);
    if (phase < .43f && cue.anchored)
    {
        const float t = unit ((phase - .12f) / .31f);
        const float fall = t * t;
        const auto drift = [&] (float u)
        {
            return pixel (dot.x + (jar - dot.x) * u + 16.f * d * u * (1.f - u));
        };
        const auto dropY = [&] (float u) { return pixel (dot.y + (-16.f - dot.y) * u); };
        for (int k : { 1, 2, 3 })
        {
            const float u = unit (fall - k * .04f);
            box (drift (u), dropY (u), 1, 1, k == 2 ? white : tint);
        }
        mote (drift (fall), dropY (fall));
    }
    else if (full)
    {
        glint (jar, -13, white);
        glint (jar + 8 * d, -21, tint);
        box (jar - 3, -23, 7, 3, dark);
        box (jar - 2, -23, 5, 2, sun);
    }
    else if (phase > .72f)
    {
        for (int k = 0; k < 3; ++k)
        {
            const float u = unit ((phase - .72f - .035f * k) / .205f);
            if (u <= 0.f || u >= 1.f) continue;
            const int x = jar + d * pixel ((k * 10.f + 2.f) * u);
            const int y = -22 - pixel ((26.f - k * 4.f) * u);
            const int flap = (int (10.f * u) & 1) ? 1 : 3;
            box (x - 3, y - flap, 2, 2, white);
            box (x + 2, y - flap, 2, 2, white);
            mote (x, y);
        }
    }
}
else
{
    // Mid/side: reel in one point and turn its spool through a figure
    // eight. Both lobes keep the aspect of the sampled stereo image.
    const float width = 11.f + 5.f * cue.bias;
    const float height = 8.f - 2.f * cue.bias;
    const float spool = unit ((phase - .21f) / .60f);
    const auto loop = [&] (float u)
    {
        const float theta = u * 6.2831853f;
        return juce::Point<int> { d * pixel (39.f + width * std::sin (theta)),
                                 pixel (-16.f - height * std::sin (theta * 2.f)) };
    };
    auto ball = loop (spool);
    if (phase < .21f && cue.anchored)
    {
        const float u = unit ((phase - .03f) / .18f);
        ball = { pixel (dot.x + (ball.x - dot.x) * u), pixel (dot.y + (ball.y - dot.y) * u) };
    }
    else if (phase >= .81f)
    {
        const float u = unit ((phase - .81f) / .13f);
        ball.x += pixel ((jar - ball.x) * u);
        ball.y += pixel ((-13 - ball.y) * u);
    }
    else
    {
        for (int k = 1; k <= 12; ++k)
        {
            if (k > spool * 36.f) break;
            const auto p = loop (spool - k / 36.f);
            box (p.x, p.y, k < 4 ? 2 : 1, 1, k % 3 ? tint : white);
        }
    }
    if (phase >= .21f)
    {
        wire (wrist, -13, ball.x, ball.y, white);
        box (ball.x - 4, ball.y - 2, 9, 5, dark);
        box (ball.x - 2, ball.y - 4, 5, 9, dark);
        box (ball.x - 3, ball.y - 2, 7, 5, tint);
        box (ball.x - 1, ball.y - 3, 3, 7, tint);
        box (ball.x - 1, ball.y - 1, 3, 3, dark);
        box (ball.x - 2, ball.y - 2, 2, 1, white);
        box (ball.x, ball.y, 1, 1, white);
    }
    else mote (ball.x, ball.y);
}
