#pragma once
#include "PetRoomDialogue.h"
#include "RoomLines.h"

namespace y2k::petjam
{
struct RoomSpeech
{
    unsigned seen = 0;
    double remaining = 0;
    const RoomLines* previous = nullptr;
    int last = -1;

    bool talking() const noexcept { return remaining > 0; }

    // Consume the serial on both hits and misses, before checking the HUD.
    // A hidden pet or a blocked line never gets a second draw on resume.
    template <class Rng>
    bool draw (unsigned action, Rng& random)
    {
        if (action == seen) return false;
        seen = action;
        return action && random.nextInt (10) == 0;
    }

    bool finish (double dt, unsigned action, bool enabled)
    {
        remaining -= dt;
        if (remaining > 0 && action == seen && enabled) return false;
        remaining = 0;
        return true;
    }

    const char* pick (int room, const Landing& motion, juce::Random& random, bool chinese)
    {
        const auto cue = roomDialogue (room, motion.pose, random.nextInt (6), true,
                                       motion.storyCue(), motion.frozen);
        if (! cue.line) return nullptr;
        const auto* group = choicesFor (cue.line);
        if (! group) return nullptr;
        const bool same = previous == group;
        int n = random.nextInt (same ? 4 : 5);
        if (same && n >= last) ++n;
        last = n;
        previous = group;
        remaining = 2.5;
        return chinese ? group->zh[n] : group->en[n];
    }
};
}
