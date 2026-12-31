// Inside RoomPlay::paint, in the local, unscaled pixel grid. Positions
// prefixed "floor" stay fixed when the resident steps back or braces.
using Part = y2k::sys::Metric;
const auto part = static_cast<Part> (cue.variant);
const bool gpu = part == Part::gpu || part == Part::gpuTemp || part == Part::vram;
const bool cooler = part == Part::cpu || part == Part::gpu;
const bool thermal = part == Part::cpuTemp || part == Part::gpuTemp;
const bool ram = part == Part::ram || part == Part::vram;
const bool mail = part == Part::netDown || part == Part::netUp;
const Ink ink = gpu ? pink : mint;
const int tick = int (phase * 26.f);
const int ceiling = local (cue.bounds.getTopLeft().toFloat()).y;
auto port = cue.anchored ? target : floor.translated (d * 35, -40);
const int stand = floor.x + d * (gpu ? 53 : 47);
if (cooler && ! cue.region.isEmpty())
{
    const auto left = local (cue.region.getTopLeft()).x;
    const auto right = local (cue.region.getTopRight()).x;
    const auto inset = std::min (11, (right - left) / 2);
    port.x = std::clamp (stand, left + inset, right - inset);
}
const auto progressOf = [&] (float begin, float end)
{
    return std::floor (unit ((phase - begin) / (end - begin)) * 7.f) / 7.f;
};
const auto deliver = [&] (float t, int x, int y)
{
    return juce::Point<int> (px (port.x + t * (x - port.x)), px (port.y + t * (y - port.y)));
};

// The slot is physically attached to the selected tile's edge. A short
// inset uses the same visual language as its panel (rail, graph or LED).
if (cue.anchored && phase < .93f)
{
    const int x = port.x, y = std::max (ceiling + 2, port.y);
    const bool compact = style == 3;
    const int r = compact ? 6 : 10;
    box (x - r, y - 2, r * 2 + 1, compact ? 4 : 5, dark);
    if (style == 2)
        for (int i = -7; i <= 7; i += 2)
            box (x + i, y + (std::abs (i) % 4 == 1 ? -1 : 0), 2, 2, ink);
    else if (style == 1)
        for (int i = -8; i <= 8; i += 4)
            box (x + i, y - 1, 2, 3, ink);
    else
        box (x - r + 2, y - 1, 2 * r - 3, 1, ink);
    box (x - r + 1 + tick % (2 * r - 2), y, 2, 1, sun);
}

if (cooler)
{
    // The case unfolds on the floor. The rotor, kickback and spray all
    // use the same load sample, held from the start of this encounter.
    const int rotor = gpu ? 10 : 14;
    const int half = gpu ? 24 : 17;
    const int h = rotor + 3;
    const float unfold = phase < .84f ? progressOf (0.f, .19f) : 1.f - progressOf (.84f, .99f);
    const auto centre = deliver (unfold, stand, -h - 2);
    const int x = centre.x, y = std::max (ceiling + h + 2, centre.y);
    const int spin = int (phase * (9.f + 18.f * level));
    if (unfold > 0.f)
    {
        // Lower it on a powered lead that plugs into the chosen row.
        // Along a vertical run, a two-pixel rail costs two fills even on
        // a tall display. Three visible pulses show the direction of power.
        const int span = y - h - port.y - 3;
        if (span > 7)
        {
            if (x == port.x)
            {
                box (x - 1, port.y + 3, 2, span, dark);
                box (x, port.y + 3, 1, span, 0xff888298);
            }
            else wire (port.x, port.y + 3, x, y - h, dark);
            for (int j = 0; j < 3; ++j)
            {
                const int hop = ((tick + j * 4) % 12) * span / 12;
                const int a = port.x + (x - port.x) * hop / span;
                box (a - 2, port.y + 3 + hop, 5, 5, dark);
                box (a - 1, port.y + 4 + hop, 3, 3, ink);
            }
            box (x - 4, y - h - 3, 9, 4, dark);
            box (x - 3, y - h - 2, 7, 1, sun);
        }
        box (x - half + 2, y - h, 2 * half - 3, 2 * h + 1, dark);
        box (x - half, y - h + 2, 2 * half + 1, 2 * h - 3, dark);
        box (x - half + 1, y - h + 1, 2 * half - 1, 2 * h - 1, gpu ? 0xff64316c : 0xff30446a);
        box (x - half + 2, y - h + 1, 2 * half - 3, 1, ink);
        for (int ix : { -1, 1 })
        {
            for (int iy : { -1, 1 })
                box (x + ix * (half - 2), y + iy * (h - 2), 1, 1, white);
            box (x + ix * (half - 4) - 2, y + h, 5, 2, dark);
        }
        const auto fan = [&] (int cx)
        {
            for (int i = -rotor; i <= rotor; ++i)
            {
                const int radius = std::min (rotor, rotor + rotor / 2 - std::abs (i));
                box (cx - radius, y + i, radius * 2 + 1, 1, dark);
            }
            for (int k = 0; k < 4; ++k)
            {
                const float angle = (float) (k * 4 + spin % 4) * juce::MathConstants<float>::pi / 8.f;
                const float cs = std::cos (angle), sn = std::sin (angle);
                for (int i = 3; i < rotor - 1; ++i)
                {
                    const int curl = std::max (0, i - rotor / 2);
                    const int a = cx + px (i * cs - curl * sn);
                    const int b = y + px (i * sn + curl * cs);
                    box (a - 2, b - 2, 5, 5, gpu ? 0xffb12e7d : blue);
                    box (a - 1, b - 1, 4, 4, ink);
                    if (i > rotor / 2) box (a, b, 2, 2, white);
                }
            }
            box (cx - 3, y - 3, 7, 7, dark);
            box (cx - 2, y - 2, 5, 5, white);
            box (cx - 1, y - 1, 3, 3, level > .75f ? pink : blue);
        };
        if (gpu) { fan (x - 11); fan (x + 11); }
        else fan (x);

        if (unfold == 1.f && phase < .76f)
        {
            const int from = x - d * (half + 2);
            for (int row = -1; row <= 1; ++row)
            {
                const int r = y + row * (rotor - 3);
                const int end = d * (15 + ((spin + 4 + row) % 3) * 2);
                const int head = from - d * ((spin + 4 + row) % 3) * 2;
                wire (head, r, end, r, white);
                wire (end, r, end - 2 * d, r - 2, ink);
                if (row != 0) box (end - 3 * d - 1, r - 4, 3, 2, blue);
            }
            for (int i = 0; i < 2 + int (level * 3); ++i)
            {
                const int a = -d * (19 + (tick * 3 + 11 * i) % 21);
                const int b = -22 + i * 4;
                wire (a, b, a - d * (4 + i), b - 1, ink);
            }
        }
    }
}
else if (ram)
{
    // Real memory use determines how many DIMMs the pet must carry.
    // Squeeze the stack to fit a compact row, never clip the whole load.
    const int count = std::min (1 + int (level * 3.9f), std::clamp ((-ceiling - 24) / 11, 1, 4));
    for (int i = 0; i < count; ++i)
    {
        const float begin = .035f + .115f * i;
        if (phase < begin) continue;
        const float arrive = progressOf (begin, begin + .175f);
        const float tip = progressOf (.70f, .89f);
        const float spill = progressOf (.89f, .98f);
        if (spill >= 1.f) continue;
        const int endX = d * (i % 2 ? -1 : 1) * (35 + i);
        const int endY = -24 - i * 11;
        const auto pos = deliver (arrive, px (endX * tip), px (endY * (1.f - tip) - (i / 2) * 11.f * tip - 35.f * tip * (1.f - tip)));
        const int x = pos.x - 18, y = pos.y - 11;
        if (spill > 0.f)
        {
            glint (pos.x, y - int (spill * 8.f), ink);
            continue;
        }
        box (x, y, 37, 11, dark);
        box (x + 1, y + 1, 35, 7, gpu ? 0xffbe609f : 0xff21aa75);
        box (x + 1, y + 1, 35, 1, ink);
        for (int j = 0; j < 5; ++j)
        {
            box (x + 3 + j * 6, y + 2, 5, 5, dark);
            box (x + 4 + j * 6, y + 3, 3, 1, 0xff7181ae);
        }
        box (x + 33, y + 3, 2, 2, white);
        for (int j = 2; j < 34; j += 3)
            if (j != 17) box (x + j, y + 8, 2, 2, sun);
        if (tip > 0.f) glint (pos.x + 11, y - 1, sun);
    }
}
else if (thermal)
{
    const float melt = progressOf (.28f, .93f - .26f * level);
    const auto cube = deliver (progressOf (.03f, .27f), 0, -28);
    const int h = px ((1 - melt) * 15.f);
    const int x = cube.x, y = cube.y - h;
    if (h >= 3)
    {
        box (x - 12, y, 25, h, dark);
        box (x - 11, y + 1, 23, h - 2, blue);
        box (x - 10, y + 1, 20, h - 3, mint);
        line (x - 10, y + 2, x - 2, y + 2, white);
        line (x - 8, y + h - 2, x - 8 + (h - 3), y + 1, white);
        glint (x + 10, y + 1, white);
    }
    for (int side : { -1, 1 })
    {
        if (melt > 0 && phase < .88f)
        {
            bead (side * 15, -28 + (tick * 4 + side * 5) % 25, blue);
            const int span = 4 + px (melt * 9);
            box (side * 14 - span / 2, -1, span, 2, blue);
            box (side * 15 - span / 2, -2, span, 1, mint);
        }
        if (level > .48f && phase < .74f)
        {
            const int u = side * (14 + tick % 3);
            wire (u, -34, u + 3 * side, -38, white);
            wire (u + 3 * side, -38, u, -43, white);
        }
    }
}
else if (mail)
{
    const bool send = part == Part::netUp;
    const float path = send ? 1.f - progressOf (.39f, .82f) : progressOf (.04f, .43f);
    // The envelope is 23 px wide. Land its inner corner on the open
    // palm at row 29, leaving the cheeks and muzzle clear.
    const auto packet = deliver (path, d * 26, -11);
    const int x = packet.x, y = packet.y;
    if (phase < .91f && (! send || path > 0))
    {
        box (x - 11, y - 7, 23, 15, dark);
        box (x - 10, y - 6, 21, 13, send ? sun : white);
        line (x - 10, y + 6, x, y, blue);
        line (x + 10, y + 6, x, y, blue);
        wire (x - 10, y - 6, x, y + 1, pink);
        wire (x + 10, y - 6, x, y + 1, pink);
        box (x - 2, y, 5, 4, dark);
        box (x - 1, y, 3, 3, pink);
        if (path > 0 && path < 1)
            for (int i = 0; i <= int (level * 2.f); ++i)
                wire (x - 7 + i * 6, y + (send ? 9 : -9), x - 7 + i * 6, y + (send ? 13 : -13), mint);
    }
    if (phase >= .82f) glint (x, y, sun);
}
else if (part == Part::disk)
{
    // A 3.5-inch floppy travels from the disk activity row to the drive.
    // The drive light only flashes while the shutter is engaged.
    const int drive = floor.x + d * 41;
    const float slot = progressOf (.39f, .58f);
    const auto disk = deliver (progressOf (0.f, .25f), d * 24, -19);
    const int x = disk.x + px (slot * (drive - disk.x));
    const int y = disk.y + px (slot * 14.f);
    if (phase < .58f)
    {
        box (x - 9, y - 10, 19, 21, dark);
        box (x - 8, y - 9, 17, 19, blue);
        box (x - 6, y - 9, 12, 7, white);
        box (x + 1, y - 8, 3, 5, dark);
        box (x - 6, y, 13, 9, white);
        box (x - 6, y, 13, 2, pink);
        for (int i : { 4, 6 }) box (x - 4, y + i, 9, 1, blue);
    }
    box (drive - 15, -13, 31, 13, dark);
    box (drive - 14, -12, 29, 10, 0xff988fa9);
    box (drive - 13, -11, 27, 1, white);
    box (drive - 11, -9, 23, 3, dark);
    box (drive - 11, -4, 5, 2, slot >= 1.f && int (phase * (12 + level * 18)) % 2 ? mint : dark);
    box (drive + 6, -4, 6, 2, dark);
}
else if (part == Part::numMetrics)
{
    // No sensor data. The two halves of the lead fail to click together.
    const int prongs = d * 17;
    const int socket = d * (frame == 2 ? 32 : 39);
    const int y = -15;
    box (prongs - 4, y - 4, 9, 8, dark);
    box (prongs - 3, y - 3, 7, 6, mint);
    box (socket - 5, y - 5, 11, 10, dark);
    box (socket - 4, y - 4, 9, 8, pink);
    wire (socket, y + 5, socket + d * 8, -2, blue);
    for (int v : { -2, 1 }) wire (prongs + d * 4, y + v, prongs + d * 8, y + v, white);
    if (frame == 4 || frame == 2)
    {
        const int x = d * 21;
        box (x - 4, -38, 9, 3, dark);
        box (x + 2, -36, 3, 6, dark);
        box (x - 1, -31, 6, 3, dark);
        box (x - 1, -29, 3, 3, dark);
        box (x - 1, -24, 3, 3, dark);
        box (x - 3, -37, 7, 1, sun);
        box (x + 3, -37, 1, 8, sun);
        box (x, -30, 4, 1, sun);
        box (x, -30, 1, 3, sun);
        box (x, -23, 1, 1, sun);
    }
}
else if (part == Part::battery)
{
    const bool charging = pan > 0;
    const auto pack = deliver (progressOf (.02f, .25f), floor.x + d * 39, -13);
    const int x = pack.x, y = pack.y;
    if (phase > .25f)
    {
        wire (d * 18, -10, d * 23, -7, blue);
        wire (d * 23, -7, x - d * 10, y, blue);
    }
    box (x - 12, y - 7, 25, 15, dark);
    box (x - 11, y - 6, 23, 13, white);
    box (x - d * 14 - 1, y - 3, 4, 7, dark);
    for (int i = 0; i < 5; ++i)
        box (x - 10 + i * 4, y - 5, 3, 11, i < px (level * 5) ? (level < .21f ? pink : mint) : dark);
    if (charging && phase > .25f)
    {
        const int u = x + tick % 3;
        for (int i : { 0, 1 })
        {
            wire (u + i, y - 23, u - 4 + i, y - 16, sun);
            wire (u - 4 + i, y - 16, u + 2 + i, y - 16, sun);
            wire (u + 2 + i, y - 16, u - 2 + i, y - 9, sun);
        }
    }
}
