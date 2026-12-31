#pragma once

#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace y2k::petjam
{
// A disposable copy of the two visible outlines, in panel coordinates.
// Nothing in here is painted. Empty columns really are holes.
struct TraceSurface
{
    using Vec = juce::Point<float>;
    struct Column { float y = std::numeric_limits<float>::infinity(); bool peak = false; };
    struct Contact { Vec p; int lane = -1; };
    juce::Rectangle<int> bounds;
    std::array<std::vector<Column>, 2> data;
    bool spectrum = false, stepped = false;
    int scale = 1;

    void begin (juce::Rectangle<int> area, int s, bool spectrumMode)
    {
        bounds = area;
        scale = s;
        spectrum = spectrumMode;
        stepped = false;
        for (auto& row : data) row.assign ((size_t) bounds.getWidth(), {});
    }

    void point (float x, float y, int lane = 0, bool peak = false)
    {
        if (! std::isfinite (x) || ! std::isfinite (y) || lane < 0 || lane > 1
            || ! bounds.toFloat().contains (x, y)) return;
        const auto index = juce::roundToInt (x) - bounds.getX();
        auto& row = data[(size_t) lane];
        if (index < 0 || index >= (int) row.size()) return;
        auto& c = row[(size_t) index];
        if (y < c.y) c = { y, peak };
        else if (peak && y <= c.y + .5f) c.peak = true;
    }

    void crest (float x, float y, int lane = 0) { point (x, y, lane, true); }

    // Mark the centre of a flat summit once. A complete horizontal
    // baseline, the end of the graph and an empty valley are never peaks.
    void findSummits()
    {
        if (! spectrum) return;
        for (auto& row : data)
        {
            const int n = (int) row.size();
            for (int i = 1; i + 1 < n; ++i)
            {
                const float y = row[(size_t) i].y;
                if (! std::isfinite (y) || row[(size_t) (i - 1)].y <= y) continue;
                int j = i;
                while (j + 1 < n && row[(size_t) (j + 1)].y == y) ++j;
                if (j + 1 < n && row[(size_t) (j + 1)].y > y)
                {
                    const auto descends = [&] (int from, int d)
                    {
                        for (int k = 1; k <= 14 * scale; ++k)
                        {
                            const int x = from + d * k;
                            if (x < 0 || x >= n) return false;
                            const float side = row[(size_t) x].y;
                            if (! std::isfinite (side) || side + .25f < y) return false;
                            if (side > y + 1.5f) return true;
                        }
                        return false;
                    };
                    if (descends (i, -1) && descends (j, 1))
                        row[(size_t) ((i + j) / 2)].peak = true;
                }
                i = j;
            }
        }
    }

    // Initial selection prefers a nearby summit. Once airborne, stay on
    // the same channel and prefer continuity over the strongest signal.
    Contact choose (Vec aim, int lane = -1, float radius = 55.f, bool shoulder = false) const
    {
        Contact best;
        float cost = std::numeric_limits<float>::infinity();
        const int pad = 20 * scale;
        const int x0 = std::max (bounds.getX() + pad, (int) std::ceil (aim.x - radius * scale));
        const int x1 = std::min (bounds.getRight() - pad, (int) std::floor (aim.x + radius * scale));
        const float top = (float) (bounds.getY() + 40 * scale);
        const float bottom = (float) (bounds.getBottom() - 7 * scale);
        for (int l = 0; l < 2; ++l)
        {
            if (lane >= 0 && l != lane) continue;
            for (int x = x0; x <= x1; ++x)
            {
                const auto& col = data[(size_t) l][(size_t) (x - bounds.getX())];
                if ((spectrum && ! shoulder && ! col.peak) || col.y < top || col.y > bottom) continue;
                const float dx = std::abs (x - aim.x);
                const float dy = std::abs (col.y - aim.y);
                const float score = lane < 0
                    ? dx + (spectrum ? .19f * (col.y - top) : 4.f * l)
                    : dx + (shoulder ? 1.25f : .79f) * std::max (0.f, dy - 1.5f);
                if (score < cost) { cost = score; best = { { (float) x, col.y }, l }; }
            }
        }
        return best;
    }

    bool underSole (Vec p, int lane) const
    {
        const int mid = juce::roundToInt (p.x) - bounds.getX();
        for (int i = std::max (0, mid - 2 * scale); i <= std::min (bounds.getWidth() - 1, mid + 2 * scale); ++i)
        {
            const float y = data[(size_t) lane][(size_t) i].y;
            if (y >= p.y - 1.9f * scale && y <= p.y + 2.6f * scale) return true;
        }
        return false;
    }
};

// A separate controller for standing on a changing trace. The display
// never waits for a pet and the pet never inherits raw sample velocity.
struct TraceRide
{
    using Vec = TraceSurface::Vec;
    Vec foot, origin, velocity;
    float lost = 0.f, empty = 0.f, missed = 0.f, lift = 0.f, liftStart = -2.f;
    float lastYStep = 0, lastYTime = -1.f;
    float unsupported = 0.f, tucked = 0.f;
    bool planted = false;
    int lane = -1;

    bool begin (const TraceSurface& surface, Vec from)
    {
        const auto picked = surface.choose (from);
        foot = origin = picked.p;
        lane = picked.lane;
        lost = empty = unsupported = tucked = 0;
        liftStart = -2.f;
        missed = lift = 0;
        lastYStep = 0;
        lastYTime = -1.f;
        planted = false;
        velocity = {};
        return lane >= 0;
    }

    bool follow (const TraceSurface& surface, int direction, float progress, float dt)
    {
        const float s = (float) surface.scale;
        if (surface.bounds.getWidth() < 40.f * s || surface.bounds.getHeight() < 47.f * s)
            return false;
        const bool peak = surface.spectrum;
        const bool flying = progress < 0;
        // A transient hole between FFT bins is normal. When *all* support
        // beneath both feet has fallen away, tuck both feet and stow the
        // tool. A quick recovery can still land the same hop. Keep the
        // normal lost-contact grace period and velocity cap.
        if (peak && ! flying && planted)
        {
            const auto& contour = surface.data[(size_t) lane];
            const int x = juce::roundToInt (foot.x) - surface.bounds.getX();
            const int radius = 7 * surface.scale;
            bool nearFoot = false;
            for (int i = std::max (0, x - radius); i <= std::min ((int) contour.size()-1, x + radius); ++i)
                if (contour[(size_t) i].y <= foot.y + 24.f * s) { nearFoot = true; break; }
            unsupported = nearFoot ? 0.f : unsupported + std::min (.04f, dt);
            tucked = unsupported >= .05f ? .18f : std::max (0.f, tucked - dt);
        }
        if (! flying)
        {
            // A transient hole in a fast passage warrants one deliberate
            // step over the gap, never a flurry of up/down pose changes.
            if (! surface.underSole (foot, lane)) missed += dt;
            else missed = std::max (0.f, missed - dt * 2.f);
            // A single LED cell turning off can move the top by six
            // pixels. Stay on the same bar while the feet catch up.
            if (! surface.stepped && missed > .15f && liftStart < 0.f && progress > .42f && progress < 2.22f)
                liftStart = progress;
            const float t = std::clamp ((progress - liftStart) / .82f, 0.f, 1.f);
            lift = 4.f * t * (1.f - t) * s * (peak ? 11.f : 7.f);
            if (lift > 0.f) missed = 0.f;
        }
        Vec aim = foot;
        if (! peak)
        {
            // Count steps on one channel. Near a steep section a neighbouring
            // column can keep the shoe on the trace with much less vertical travel.
            const float t = std::clamp (progress / 3.2f, 0.f, 1.f);
            aim.x = origin.x + direction * s * 32.f * t;
            aim.x = std::clamp (aim.x, (float) surface.bounds.getX() + 20 * s,
                                (float) surface.bounds.getRight() - 20 * s);
        }
        // The FFT summit can disappear entirely on the next drum hit.
        // During ascent allow a neighbouring summit in the same small
        // patch, then let one shoe step down its shoulder between beats.
        auto picked = surface.choose (aim, lane, peak ? (flying ? 27.f : 14.f) : 7.f);
        if (peak && ! flying && (picked.lane < 0 || picked.p.getDistanceFrom (foot) > 5.f * s))
        {
            const auto side = surface.choose (aim, lane, 6.f, true);
            if (side.lane >= 0 && side.p.getDistanceFrom (foot) < 6.f * s) picked = side;
        }
        if (picked.lane < 0)
        {
            empty += dt;
            return empty < (flying ? .38f : .15f);
        }
        empty = 0;
        if (! flying && lift <= 0.f)
        {
            // On steep waves the closest supporting pixel is often
            // beside the nominal x, not vertically below it. Prefer a
            // reachable piece of the same trace before moving the body.
            const auto nearby = surface.choose (foot, lane, 5.f, true);
            if (nearby.lane >= 0 && nearby.p.getDistanceFrom (foot) < 6.f * s
                && ! surface.underSole (foot, lane)) picked = nearby;
        }
        const Vec delta = picked.p - foot;
        const auto step = [&] (float error, float& v, float speed)
        {
            // One pixel of play prevents flip-flopping on bin boundaries.
            // Near the contact patch, land precisely. Larger corrections
            // accelerate and brake, including when the signal reverses.
            if (std::abs (error) < .72f) { v = 0.f; return 0.f; }
            const float limit = speed * s;
            const float target = std::clamp (error * 48.f, -limit, limit);
            const float acceleration = (flying ? 18.f : 25.f) * limit * dt;
            v += std::clamp (target - v, -acceleration, acceleration);
            if (v * error < 0.f) return 0.f;
            return std::copysign (std::min (std::abs (error), std::abs (v) * dt), error);
        };
        foot.x += step (delta.x, velocity.x, flying && peak ? 65.f : 48.f);
        float dy = step (delta.y, velocity.y, flying ? 120.f : lift > 0.f ? 56.f : 78.f);
        if (! flying)
        {
            // At a 40 Hz display tick, leave at least one still frame
            // before reversing a vertical move. A loud alternating pair
            // of bins must not become a two-frame shake.
            if (dy * lastYStep < 0.f && progress - lastYTime < .049f)
                dy = velocity.y = 0.f;
            if (std::abs (dy) > .001f)
            {
                lastYStep = dy;
                lastYTime = progress;
            }
        }
        foot.y += dy;
        if (flying) return true;
        // Don't unfold the flag or start walking until a real contour
        // reaches the sole. Give up a slow catch instead of hanging in air.
        if (! planted && surface.underSole (foot, lane)) planted = true;
        if (! planted && progress > .28f) return false;
        const float residual = foot.getDistanceFrom (picked.p);
        if (residual > 6.f * s) lost += dt;
        else lost = std::max (0.f, lost - 3.f * dt);
        return lost < .24f;
    }
};
}
