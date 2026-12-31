#pragma once
#include "RoomAct.h"
#include <cmath>

namespace y2k::petjam
{
// Read one column per gesture. Impact, effort and release are held poses,
// never an attempt to chase a new value while the racket is in motion.
inline void playDynamics (RoomAct& a)
{
    using A = RoomMotion::Activity;
    const int z = a.cue.zone;
    const bool history = z == 8 || z == 9;
    const float duration = z <= 2 ? 5.8f : z <= 4 ? 6.1f : history ? 6.4f : 6.f;
    const float u = a.t / duration;
    int cel = u < .23f ? 1 : u < .51f ? 2 : u < .79f ? 4 : 3;
    float dx = 0;
    A act = A::grab;
    if (z <= 4)
    {
        a.pose.facing = z & 1 ? 1 : -1;
        const bool strike = z <= 2;
        if (cel == 2)
        {
            dx = (strike ? -3 : 2) * a.pose.facing;
            act = strike ? A::crouch : A::balance;
        }
        else if (cel == 4)
        {
            dx = (strike ? -6 : -2) * a.pose.facing;
            act = strike ? A::notice : A::crouch;
        }
    }
    else if (history)
    {
        const float q = std::clamp ((u - .24f) / .5f, 0.f, 1.f);
        dx = a.facing * 3.f * std::floor (q * 8.f);
        act = A::walk;
    }
    else
    {
        const float rate = z == 6 ? 4.f : z == 7 ? 6.f : z >= 10 ? 5.f + z - 10 : 5.f;
        const int stroke = int (u * rate);
        if (u < .82f) cel = (stroke & 1) ? 2 : 1;
        dx = cel == 2 ? -a.facing * (3.f + std::round (a.cue.value * 6.f)) : 0.f;
        if (z >= 10) dx = cel == 2 ? -3.f * a.facing : 0.f;
        if (cel == 2) act = A::crouch;
    }
    if (u > .86f) { cel = 3; act = A::rest; }
    a.move (dx, 0.f);
    a.show (cel, act, u);
    a.done = u >= 1.f;
}
}
