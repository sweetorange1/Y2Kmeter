#pragma once
#include "PetRoomMotion.h"
#include <algorithm>

namespace y2k::petjam
{
// Coordinates in the module are physical pixels. Individual gestures use
// small offsets in the sprite's native pixel grid, measured from the feet.
struct RoomAct
{
    using Vec = juce::Point<float>;
    const RoomCue& cue;
    const RoomCue& in;
    RoomMotion& pose;
    Vec base;
    float t, s, bottom, top, left, right;
    int facing, visits, seat;
    Vec& foot;
    float& phase;
    bool done = false;

    void place (float x, float y)
    {
        foot = { std::clamp (x, left, right), std::clamp (y, top, bottom) };
    }
    void move (float dx, float dy) { place (base.x + dx * s, base.y + dy * s); }
    void show (int frame, RoomMotion::Activity action, float normalised)
    {
        pose.propFrame = frame;
        pose.activity = action;
        pose.phase = frame == 2 ? .75f : .25f;
        phase = std::clamp (normalised, 0.f, 1.f);
    }
};
}
