#pragma once
#include "PetRoomScene.h"
#include <algorithm>
#include <cmath>

namespace y2k::petjam
{
// Both the simulated feet and the flag use the same latched starting line.
// Distances are native sprite pixels. A resize changes both in one pass.
struct VuSprint
{
    int finish, stop;
    static constexpr float duration = 8.f;
    static VuSprint lane (const RoomCue& c, float start, int facing, float scale)
    {
        const auto edge = facing > 0 ? c.bounds.getRight() : c.bounds.getX();
        const int room = std::max (0, (int) std::floor (facing * (edge-start) / scale) - 22);
        const int travel = std::min (room, 128 + (int) std::round (32 * std::clamp (c.value, 0.f, 1.f)));
        // Leave a full half-sprite after the line. In a tiny room the
        // checkered banner still hangs high, never on the pet's mouth.
        return { travel - std::min (23, travel / 3), travel };
    }
};
}
