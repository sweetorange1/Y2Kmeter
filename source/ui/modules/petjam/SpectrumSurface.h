#pragma once

// Included inside InstrumentProbe so the renderer keeps its buffers private.
// Both this probe and SpectrumModule::buildGlSnapshot run on the UI thread.
static int spectrumStyle (const SpectrumModule& m)
{
    return m.direction * 10 + (m.usesHardwareBands() ? 2 : (int) m.fillStyle);
}

static void spectrumSurface (const SpectrumModule& m, TraceSurface& out, RoomCue* wall, juce::Point<float> pick)
{
    using Pt = juce::Point<float>;
    using Style = SpectrumModule::FillStyle;
    const auto plot = m.orientation (m.getToyCanvasBounds());
    const auto canvas = plot.logicalBounds();
    const auto inner = canvas.reduced (2).toFloat();
    if (canvas.getWidth() <= 8 || canvas.getHeight() <= 8 || m.smoothedDb.size() < 2) return;

    const auto left = inner.getX(), top = inner.getY(), bottom = inner.getBottom();
    const auto width = inner.getWidth(), height = inner.getHeight();
    const bool snapshot = m.isGlHostAvailable() && m.glStaticBgCanvas_ == canvas;
    const bool hardware = m.usesHardwareBands();
    const bool led = m.fillStyle == Style::led;
    const bool mirror = ! hardware && m.fillStyle == Style::mirror;
    const bool bands = hardware || led || m.fillStyle == Style::bars;
    out.stepped = bands;

    // On a rotated plot gravity cannot hold the pet on a peak. Sample
    // the end of the selected band for a falling drop or a side volley.
    float nearest = std::numeric_limits<float>::max();
    const auto sampleBand = [&] (Pt logical)
    {
        const auto p = plot.toScreen (logical);
        if (! wall->bounds.toFloat().contains (p)) return;
        const float db = std::clamp ((bottom - logical.y) / height, 0.f, 1.f);
        const float delta = m.direction == y2k::PlotOrientation::down ? pick.x - p.x : pick.y - p.y;
        const float score = std::abs (delta) - 18.f * db;
        if (score < nearest)
        {
            wall->aim (p);
            wall->value = db;
            nearest = score;
        }
    };

    // Emit in screen space, including the reverse-frequency and transposed
    // layouts. Keep sharp sub-pixel crests and fill wide low-frequency gaps.
    const auto segment = [&] (Pt a, Pt b, int lane)
    {
        if (wall) { sampleBand (a); sampleBand (b); return; }
        a = plot.toScreen (a);
        b = plot.toScreen (b);
        if (! std::isfinite (a.x + a.y + b.x + b.y)) return;
        const int steps = juce::jmax (1, (int) std::ceil (std::abs (b.x - a.x)));
        for (int i = 0; i < steps; ++i)
        {
            const float t = (float) i / (float) steps;
            out.point (a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), lane);
        }
        out.point (b.x, b.y, lane);
    };

    if (bands)
    {
        const int n = m.getBarBandCount();
        thread_local std::vector<float> local;
        const bool ready = snapshot && (int) m.bandLevelScratch_.size() == n;
        if (! ready) m.computeBandLevels (local, nullptr, nullptr);
        const auto& levels = ready ? m.bandLevelScratch_ : local;
        const float stride = width / (float) n;

        // Perspective skins draw a real dB contour only for a probe, held
        // peaks or a second channel. Don't invent a flat row of columns.
        if (hardware)
        {
            if (m.hoverActive || m.peakHoldEnabled || m.hasSecondaryCurve())
            {
                const auto edge = [&] (int i)
                {
                    const float v = juce::jlimit (0.f, 1.f, (levels[(size_t) i] - m.floorDb)
                                                        / juce::jmax (1.f, m.ceilDb - m.floorDb));
                    return Pt { left + (i + .5f) * stride, bottom - v * height };
                };
                for (int i = 1; i < n; ++i)
                {
                    const auto a = edge (i - 1), b = edge (i);
                    if (a.y < bottom || b.y < bottom) segment (a, b, 0);
                }
            }
        }
        else
        {
            // Match the renderer's pixel snapping and the *top lit brick*,
            // excluding peak-hold caps and the air between adjacent bars.
            const auto& skin = PinkXP::getSkinTokens();
            const bool snap = skin.pixelSnapped;
            const auto cellGap = (float) juce::jmax (1, skin.defaultCellGapPx);
            const auto gap = snap ? (stride >= 3 ? 1.f : 0.f)
                           : stride >= (led ? 5.f : 6.f) ? juce::jmin (cellGap, stride * (led ? .25f : .24f))
                           : stride >= 3 ? 1.f : led ? .5f : juce::jmax (.4f, stride * .2f);
            const float barWidth = snap ? juce::jmax (1.f, std::floor (stride - gap))
                                        : juce::jmax (led ? 1.2f : 1.f, stride - gap);
            const auto space = ! snap && height >= 130.f ? cellGap : 1.f;
            const auto brick = juce::jlimit (2.f, 5.f, std::floor (height / 34.f) - space + 1.f);
            const float pitch = brick + space;
            const int rows = juce::jmax (1, (int) std::floor ((height + space) / pitch));
            for (int i = 0; i < n; ++i)
            {
                const float db = levels[(size_t) i];
                float x = left + i * stride + .5f * gap;
                float y = m.dbToY (db, canvas);
                if (snap) x = std::floor (x);
                if (led)
                {
                    if (db <= m.floorDb + .35f) continue;
                    const float lit = juce::jlimit (0.f, 1.f, (bottom - y) / height);
                    const int count = juce::jlimit (1, rows, (int) std::floor (lit * rows + .25f));
                    y = bottom - (float) (count - 1) * pitch - brick;
                }
                else if (snap) y = std::floor (y);
                if (bottom - y <= .5f) continue;
                y = juce::jmax (top, y);
                if (wall) { sampleBand ({ x + .5f * barWidth, y }); continue; }
                const auto centre = plot.toScreen ({ x + .5f * barWidth, y });
                out.crest (centre.x, centre.y, 0);
                if (barWidth > 1.f) segment ({ x + .5f, y }, { x + barWidth - .5f, y }, 0);
            }
        }
    }

    const auto contour = [&] (const auto& db, const auto& hz, const auto& drawX, const auto& drawY, int lane)
    {
        // GL uses these exact message-thread points. Detached CPU panels and
        // unpainted frames must sample the current readings, never an old path.
        thread_local std::vector<float> localX, localY;
        const bool ready = snapshot && drawX.size() >= 2 && drawX.size() == drawY.size();
        if (! ready)
        {
            // Software contours draw the cubic directly, except for mirror
            // mode which shares the exact GL tessellation.
            const int subdivisions = ! snapshot && ! mirror ? 8 : m.splineSubdiv();
            m.buildSubdividedCurve (db, hz, canvas, canvas.reduced (2), m.useSpline(),
                                    subdivisions, localX, localY);
        }
        const auto& xs = ready ? drawX : localX;
        const auto& ys = ready ? drawY : localY;
        const auto edge = [&] (size_t i, float sign)
        {
            const float y = juce::jlimit (top, bottom, ys[i]);
            return Pt { xs[i], mirror ? inner.getCentreY() + sign * .5f * (bottom - y) : y };
        };
        for (size_t i = 1; i < xs.size(); ++i)
        {
            if (ys[i - 1] >= bottom && ys[i] >= bottom) continue;
            segment (edge (i - 1, -1.f), edge (i, -1.f), lane);
            if (mirror) segment (edge (i - 1, 1.f), edge (i, 1.f), lane);
        }
    };
    if (! bands) contour (m.smoothedDb, m.smoothedHz, m.subX_, m.subY_, 0);
    if (m.hasSecondaryCurve() && m.secondaryDb.size() >= 2)
        contour (m.secondaryDb, m.secondaryHz, m.subX2_, m.subY2_, 1);
}
