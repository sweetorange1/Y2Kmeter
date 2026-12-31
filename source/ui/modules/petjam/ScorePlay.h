#pragma once
#include "RoomAct.h"

namespace y2k::petjam
{
inline void playScore (RoomAct& a)
{
    using A = RoomMotion::Activity;
    const auto& c = a.cue;
    const bool music = c.play == Play::keys;
    const int z = c.zone;
    const float span = music ? (z == 2 ? 6.8f : 6.f) : (z == 1 ? 6.6f : 6.2f);
    const float u = a.t / span;
    const auto stride = [u] (float start, float end, int n) {
        return 3.f * std::floor (std::clamp ((u - start) / (end - start), 0.f, 1.f) * n);
    };
    int frame = u < .28f ? 1 : u < .52f ? 2 : u < .79f ? 4 : 3;
    float x = 0.f;
    auto action = A::grab;
    if (music)
    {
        if (z == 1)
        {
            // The held key drops a quaver; its stem acts as the foot pedal.
            x = stride (.05f, .23f, 2) - stride (.44f, .65f, 3);
            action = frame == 2 ? A::balance : A::notice;
        }
        else if (z == 3)
        {
            x = stride (.2f, .48f, 4) - stride (.52f, .8f, 4);
            if (u > .52f && u < .76f) frame = 1;
        }
        else if (z == 4)
        {
            x = std::round (c.bias * 12.f) * a.facing * (u < .3f ? .33f : u < .62f ? 1.f : 0.f);
            action = A::balance;
        }
        else
        {
            x = stride (.32f, .74f, 6) - stride (.79f, .93f, 3);
            action = frame == 4 ? A::walk : A::grab;
        }
    }
    else if (z == 2)
    {
        x = std::round ((c.value - .5f) * 24.f) * a.facing * (u < .23f ? .2f : u < .58f ? 1.f : .4f);
        action = A::balance;
    }
    else if (z == 3)
    {
        // Tape unrolls, locks at the sampled width then snaps shut.
        x = -stride (.12f, .48f, 2 + (int) (c.value * 5)) + stride (.69f, .78f, 4);
        if (u > .69f) action = A::notice;
    }
    else if (z == 4)
    {
        x = std::round (c.bias * 16.f) * a.facing * (u < .29f ? 0.f : u < .62f ? 1.f : .2f);
        action = A::balance;
    }
    else
    {
        x = stride (.12f, .39f, 4) - stride (.65f, .83f, 4);
        action = frame == 1 ? A::walk : A::grab;
    }
    a.move (x * a.facing, 0);
    a.show (frame, frame == 3 ? A::cheer : action, u);
    a.done = u >= 1.f;
}
}
