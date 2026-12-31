#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>
#include "PetRoomScene.h"

class ModulePanel;

namespace y2k::petjam
{
// A compact pose, copied by value. No panel or audio pointers reach the artist.
struct RoomMotion
{
    enum class Activity { idle, notice, walk, run, crouch, jump, fall, land, cheer, rest, grab, balance, drum };
    Activity activity = Activity::idle;
    Play play = Play::none;
    int propFrame = 0, variant = 0, style = 0, zone = 0;
    bool live = false;
    int facing = 1, gripY = 12, cueStep = 0;
    float phase = 0; // two held poses, .25 and .75, per two-second cycle
    int netSide = 1, netStep = 0, starY = 7, stars = 0;
    std::array<int, 2> drum {};
    std::array<bool, 2> accent {};
};

// One local-coordinate sample. The simulator has no references to a panel,
// user input, a random device or a clock. Supply brightness > 0 for a star.
struct RoomInput
{
    int room = 3, scale = 1; // 0 spectrogram, 1 VU, 2 speakers, 3 ordinary room
    juce::Rectangle<int> bounds;
    bool hasAudio = false, hold = false;
    juce::Point<float> needle;
    std::array<juce::Point<float>, 2> cones {};
    std::array<float, 2> energy {};
    juce::Point<float> spark;
    float brightness = 0;
    juce::Point<float> restingNeedle;
    float needleTravel = .5f;
    std::array<juce::Point<float>, 2> coneCentres {};
    int seat = 0;
    RoomCue cue;
    const TraceSurface* trace = nullptr; // valid for a single advance() only
};

struct Landing
{
    void dropAt (juce::Point<int> screenFeet);
    static juce::Rectangle<int> floorBounds (ModulePanel&);
    juce::Point<int> eggFeet (ModulePanel&, int scale) const;
    bool droppingOrLanded() const noexcept;
    juce::Point<int> locate (ModulePanel&, int scale, double dt, bool hasAudio, int seat = 0,
                             float energy = .35f, float balance = 0.f);
    void paintOverlay (juce::Graphics&, int scale, const juce::Image& sprite = {}) const;
    void paintForeground (juce::Graphics& g) const { play.paintForeground (g); }
    int playCycles() const { return play.cycles(); }
    const RoomCue& storyCue() const noexcept { return play.storyCue(); }
    unsigned speechAction() const noexcept { return speechAction_; }
    RoomCue lastCue() const { return sample; }
    // Pick a sub-panel with the pointer. Gravity acts on the feet separately.
    juce::Point<float> selection { -1, -1 };
    juce::Rectangle<int> overlayBounds (int scale) const;

    // Offline playback: pass local coordinates to both dropAt and advance.
    // A zero timestep freezes the action, including any pending cooldowns.
    juce::Point<int> advance (const RoomInput&, double dt);
    int catches() const noexcept { return collected; }
    int bounces() const noexcept { return hits; }
    bool hasStar() const noexcept { return starVisible; }
    juce::Point<int> starPosition() const noexcept { return star.roundToInt(); }

    bool frozen = false;
    double sinceRelease = -1;
    RoomMotion pose;

private:
    using Vec = juce::Point<float>;
    enum class Step { dropping, impact, waiting, wander, rest, notice, chase, scoop, celebrate,
                      approach, flight, strike, drumming, walkToNeedle, hopOnNeedle, ride, hopOffNeedle };
    void begin (Step, Vec destination, double duration);
    void tick (const RoomInput&, double dt);
    juce::Point<int> beatPosition() const;
    float random01();
    bool pending = false, started = false, starVisible = false;
    juce::Point<int> drop;
    juce::Rectangle<int> area;
    int scaleNow = 1, collected = 0, hits = 0, side = 0, scroll = 0;
    unsigned seed = 0x29a43u;
    Step step = Step::dropping;
    Vec feet, from, to, star;
    Vec strokeTarget;
    std::array<Vec, 3> catchesAt {};
    double starShow = -10.;
    bool showingCatch() const { return clock - starShow < (collected % 3 == 0 ? 1.93 : .98); }
    int lastBalanceBeat = -1;
    unsigned speechAction_ = 0;
    int spokenCycle_ = -1;
    std::array<float, 2> power {};
    double clock = 0, age = 0, span = 0, silent = 0, nextStar = 0, nextProbe = 0;
    double needleDeadline = 5.;
    float height = 0;
    RoomPlay play;
    RoomCue sample;
    TraceSurface surface;
    double untilSample = 0;
};
}
