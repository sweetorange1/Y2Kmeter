#pragma once

// Non-contiguous plots never supply footholds. A theme can explicitly
// force the time trace even if the saved selector still says XY.
static int scopeRoomStyle (const OscilloscopeModule& m)
{
    if (m.usesTimeTrace()) return 0;
    return m.displayMode == OscilloscopeModule::DisplayMode::lissajous ? 2 : 1;
}

static void sampleScatter (const OscilloscopeModule& m, RoomCue& cue, juce::Point<float> feet, int scale)
{
    cue.style = scopeRoomStyle (m);
    cue.hold = m.isHoldActive() && m.isHoldFreezeEnabled();
    cue.anchored = false;
    const bool listen = cue.active && ! cue.hold && cue.style != 0;
    cue.active = false;
    if (! listen) return;

    const auto canvas = m.getToyCanvasBounds();
    const auto clip = canvas.getIntersection (cue.bounds).toFloat();
    if (clip.isEmpty()) return;
    thread_local std::vector<OscilloscopeModule::XYPoint> cloud;
    m.collectXYPoints (canvas, cue.style == 2, cloud);

    // Pick an actual lit sample near an outstretched hand. Avoid the
    // zero-amplitude centre pixel left on screen between songs.
    const auto centre = canvas.reduced (6).getCentre().toFloat();
    const float reach = 19.f * scale;
    float bestScore = std::numeric_limits<float>::infinity();
    float spreadX = 0.f, spreadY = 0.f;
    for (const auto& dot : cloud)
    {
        if (! clip.contains (dot.x, dot.y) || dot.alpha <= 0.f) continue;
        const float rx = dot.x - centre.x, ry = dot.y - centre.y;
        if (rx * rx + ry * ry < 1.f) continue;
        spreadX += std::abs (rx);
        spreadY += std::abs (ry);
        const float dx = std::abs (dot.x - feet.x) - reach;
        const float dy = dot.y - (feet.y - 25.f * scale);
        const float score = dx * dx + .42f * dy * dy;
        if (score >= bestScore) continue;
        bestScore = score;
        cue.aim ({ dot.x, dot.y });
        cue.variant = (int) (dot.col.getARGB() & 0x00ffffffu);
        cue.active = true;
    }
    // A narrow mono figure winds a tall loop; wider stereo opens it out.
    if (cue.active && cue.style == 2)
        cue.bias = (spreadX - spreadY) / juce::jmax (1.f, spreadX + spreadY);
}

// Included in InstrumentProbe. Coordinates are local to the panel, already
// adjusted for the theme, selected channel, current time window and gain.
static void scopeSurface (const OscilloscopeModule& m, TraceSurface& out)
{
    if (! m.usesTimeTrace()) return;
    const auto canvas = m.getToyCanvasBounds();
    const auto clip = canvas.getIntersection (out.bounds);
    if (clip.isEmpty() || canvas.getWidth() <= 8 || canvas.getHeight() <= 8) return;

    // Keep each lane separate at crossings. A silent or hidden lane must
    // not become an invisible walkable baseline.
    thread_local std::vector<float> column;
    const int x0 = clip.getX(), x1 = clip.getRight() - 1;
    const auto clear = [&] { column.assign ((size_t) clip.getWidth(), (float) clip.getBottom()); };
    const auto sample = [&] (int x, float y)
    {
        if (x < x0 || x > x1 || y < (float) clip.getY()) return;
        auto& top = column[(size_t) (x - x0)];
        if (y < top) top = y;
    };
    const auto emit = [&] (int lane)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const float y = column[(size_t) (x - x0)];
            if (y < (float) clip.getBottom()) out.point ((float) x, y, lane);
        }
    };

    const auto& tokens = PinkXP::getSkinTokens();
    // OscilloscopeModule.cpp owns the sample-locked interpolation and the
    // clipping / peak-preserving simplification shared by CPU and GL.
    using Paths = std::array<std::vector<juce::Point<float>>, 2>;
    thread_local Paths lanes;
    const auto inner = canvas.reduced (4);
    if (inner.getWidth() < 2 || inner.getHeight() < 2) return;
    scopeRoomContours (m.waveTraceL, m.waveTraceR, m.waveTraceInfo.startOffset,
                       m.waveTraceInfo.exactSpanSamples, inner, m.waveChannel,
                       m.waveGainDb, m.lineWidth, m.isThemeExclusive(), lanes);
    const float halfStroke = .5f * juce::jmax (.8f, m.lineWidth * tokens.strokeWidthScale);
    for (int lane = 0; lane < 2; ++lane)
    {
        const auto& path = lanes[(size_t) lane];
        if (path.size() < 2) continue;
        clear();
        for (size_t i = 1; i < path.size(); ++i)
        {
            auto a = path[i - 1], b = path[i];
            if (a.x > b.x) std::swap (a, b);
            const int first = juce::jmax (x0, (int) std::floor (a.x + .5f));
            const int last = juce::jmin (x1, (int) std::floor (b.x + .5f));
            if (first > last) continue;
            // Include vertical stair edges and subpixel extrema, even when
            // several real samples share one screen column.
            const float dx = b.x - a.x;
            if (dx < 1.e-5f)
            {
                sample (first, juce::jmin (a.y, b.y) - halfStroke);
                continue;
            }
            const float slope = (b.y - a.y) / dx;
            for (int x = first; x <= last; ++x)
            {
                const float edge = (float) x + (slope < 0.f ? .5f : -.5f);
                const float wx = juce::jlimit (a.x, b.x, edge);
                sample (x, a.y + slope * (wx - a.x) - halfStroke);
            }
        }
        emit (lane);
    }
}
