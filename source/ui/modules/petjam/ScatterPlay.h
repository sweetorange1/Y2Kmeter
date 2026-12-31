#pragma once
#include "RoomAct.h"

namespace y2k::petjam
{
// Only the light leaves the plot. Lock the catch for a whole gesture,
// including the colour of a particular layer in three-band mode.
inline void playScatter (RoomAct& a)
{
    using Pose = RoomMotion::Activity;
    const bool bottle = a.cue.style == 1;
    const float span = bottle ? 5.5f : 5.f;
    const float t = a.t / span;
    const int side = a.facing;
    const auto step = [&] (float x) { a.place (a.base.x + side * x * a.s, a.bottom); };
    if (bottle)
    {
        // Hold out a jar, lean back at the flash, then let the fireflies out.
        const int frame = t < .43f ? 1 : t < .72f ? 2 : 3;
        step (frame == 2 ? -3.f : 0.f);
        a.show (frame, frame == 1 ? Pose::notice : frame == 2 ? Pose::grab : Pose::cheer, t);
    }
    else
    {
        // Work the two lobes in opposite directions with a small weight
        // transfer. The wrist turns once per lobe, never on audio samples.
        const int frame = t < .21f ? 1 : t < .51f ? 2 : t < .81f ? 1 : 3;
        step (frame == 2 ? 3.f : t >= .51f && frame == 1 ? -3.f : 0.f);
        a.show (frame, frame == 3 ? Pose::rest : Pose::grab, t);
    }
    a.done = t >= 1.f;
}
}
