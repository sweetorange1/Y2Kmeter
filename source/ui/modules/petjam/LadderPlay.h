#pragma once
#include "RoomAct.h"
#include <cmath>

namespace y2k::petjam
{
// Keep the column and the top of the lit stack from the first grip.
// Program material can change the next climb, never shake this one.
inline void playLadder (RoomAct& a)
{
    using Action = RoomMotion::Activity;
    const auto& c = a.cue;
    const float s = a.s;
    const float targetX = c.anchored ? std::clamp (c.anchor.x, a.left, a.right) : a.base.x;
    a.pose.variant = c.style;

    if (c.style != 0)
    {
        // One reading, one little accident. Hold the feet still as the
        // paper feeds, then the face catches it. Only TP can overload.
        const bool overload = c.pattern[0] != 0;
        const float u = a.t / (overload ? 7.2f : 6.6f);
        const int cel = u < .5f ? 1 : u < .64f ? 2 : u < .77f ? 4 : u < .90f ? 5 : 3;
        const float twist = cel == 4 ? (u < .705f ? -2.f : 2.f)
                          : cel == 2 && overload ? -4.f * a.facing : 0.f;
        // On a tiny bottom card, step to one side so the head cannot
        // cover the print slot. The slip will drift sideways to catch up.
        float sidestep = 0.f;
        if (c.pattern[2])
        {
            const float walk = std::clamp ((c.anchor.x - a.base.x) / s + 19.f, 0.f, 48.f);
            sidestep = std::floor (8.f * std::min (1.f, u / .30f)) * walk / 8.f;
        }
        else if (a.bottom - c.anchor.y < 35.f * s && std::abs (a.base.x - c.anchor.x) < 30.f * s)
        {
            const float side = a.base.x - a.left >= 32.f * s ? -1.f : 1.f;
            sidestep = std::floor (4.f * std::min (1.f, u / .16f)) * side * 8.f;
        }
        a.move (sidestep + twist, 0.f);
        a.show (cel, cel == 1 ? Action::notice : cel == 2 ? Action::crouch
                    : cel == 3 ? Action::cheer : Action::grab, u);
        a.done = u >= 1.f;
        return;
    }

    const float delta = targetX - a.base.x;
    const int steps = (int) std::ceil (std::abs (delta) / (4.f * s));
    const float approach = steps * .2f;
    if (! c.detail.isEmpty() && a.t < approach)
    {
        // A sparse meter may only have one lit column. Walk there over
        // several visits if necessary, never climb an empty slot.
        const int stride = std::min (6, (int) (a.t / .2f));
        a.place (a.base.x + delta * (float) stride / (float) steps, a.bottom);
        a.show (1 + (stride / 3) % 2, Action::walk, 0.f);
        a.done = stride == 6;
        return;
    }

    // The real LED pitch is in panel pixels, not pet pixels. A taller pet
    // simply skips a few of the bottom cells to get its first handhold.
    const float pitch = (float) std::clamp (c.variant, 2, 7);
    const float maxRise = a.bottom - std::max (a.top, c.detail.getY() + 15.f * s);
    if (c.detail.isEmpty() || maxRise < pitch || std::abs (targetX - c.anchor.x) > 14.f * s)
    {
        // No lit cell (or too little headroom): crouch to inspect the row.
        // This also covers the old split-panel format with no grid geometry.
        a.pose.variant = 2;
        a.place (c.detail.isEmpty() ? a.base.x : targetX, a.bottom);
        a.show (a.t < .85f ? 1 : a.t < 2.1f ? 2 : 3, Action::crouch, a.t / 2.9f);
        a.done = a.t >= 2.9f;
        return;
    }

    const int limit = 14 + (a.seat + a.visits + c.zone) % 3;
    const float skipped = std::max (0.f, std::ceil (maxRise / pitch) - limit);
    const float rise = maxRise - skipped * pitch;
    const int count = std::max (1, (int) std::ceil (rise / pitch));
    const float t = a.t - approach;
    const bool peak = c.zone == 4 || c.zone == 5;
    const float period = peak ? .39f : c.zone == 1 ? .43f : c.zone == 2 ? .48f : c.zone == 3 ? .52f : .46f;
    const float climb = count * period;
    const float slide = t - climb - (peak ? .58f : c.zone == 3 ? 1.45f : .86f);
    if (t < climb)
    {
        const int rung = std::min (count - 1, (int) (t / period));
        a.place (targetX, a.bottom - rise + pitch * (float) (count - 1 - rung));
        a.show (1 + (rung & 1), Action::grab, .68f * t / climb);
    }
    else if (slide < 0.f)
    {
        a.place (targetX, a.bottom - rise);
        a.show (count % 2 ? 2 : 1, Action::grab, .74f);
    }
    else if (slide < 1.f)
    {
        // Grip slips. Keep both hands on the same column all the way down.
        a.pose.variant = 3;
        a.place (targetX, a.bottom - rise * (1.f - slide * slide));
        a.show (2, Action::grab, .8f + .17f * slide);
    }
    else
    {
        a.place (targetX, a.bottom);
        a.show (3, Action::crouch, 1.f);
        a.done = slide >= 1.63f;
    }
}
}
