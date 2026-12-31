#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>
#include "PetRoomMotion.h"

namespace y2k::petjam
{
enum class PilotPose { seated, cheer, jumpLeft, crouch, stand, stepA, stepB, jumpRight };

// Keep one instance per pet. Its pose cache and 40px cuts belong to that pet.
class GinjiArt final
{
public:
    GinjiArt();
    void setRole (const juce::String& name);
    void setMotion (const Landing& landing) noexcept { motion = landing.pose; }
    juce::Image pilot (PilotPose pose, int outfit, double time);

    // room -1 preserves the desktop's exact input frame. Pass {} in the
    // spectrogram (0), VU (1), speakers (2), shop (3), pinball (4)
    // and instrument rooms (5, selected via RoomMotion::play).
    // Action 3 marks the single held cel after unfreezing the spectrogram.
    // Pinball cheers at time (seconds), with extra stars for action > 0.
    // outfit 0 original, 1 headphones, 2 crown, 3 star clip, 4 bow, 5 antenna.
    // 40x40 transparent image, with local foot anchor at (20, 40).
    juce::Image frame (juce::Image original, int room, int action, float phase,
                       double time, int outfit, bool frozen, float wet);

private:
    juce::String role;
    bool ginji = true;
    int figure = -1;
    juce::Image working, resting, takeoff, landing;
    juce::Image standing, seated;
    std::array<juce::Image, 2> stride, dash;
    RoomMotion motion;
    juce::Image lastDesktop, dressed, lastPose;
    std::array<int, 24> lastKey {};
    int lastOutfit = 0;
};
}
