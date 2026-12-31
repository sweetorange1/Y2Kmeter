#pragma once
#include <juce_graphics/juce_graphics.h>
#include "TraceSurface.h"

namespace y2k::petjam
{
// One interaction per instrument family. Legacy split panels share their
// parent instrument's action without changing the saved ModuleType IDs.
enum class Play
{
    none, towers, ski, lift, rope, cart, scarf, mirror, spring, beam, cable,
    keys, metronome, record, fan, gadget, tape, stamp, orbit, chrome, prism, traffic
};

struct RoomCue
{
    Play play = Play::none;
    juce::Rectangle<int> bounds;
    bool active = false, hold = false;
    float value = 0, bias = 0;
    int variant = 0;
    int style = 0, zone = 0;
    juce::Rectangle<float> region;
    std::array<unsigned char, 12> pattern {};
    juce::uint32 ink = 0;
    juce::Rectangle<float> detail;
    juce::Point<float> anchor;
    bool anchored = false;
    void aim (juce::Point<float> pt) { anchor = pt; anchored = true; }
};

struct RoomMotion;
struct RoomPlay
{
    using Vec = juce::Point<float>;
    using Rect = juce::Rectangle<int>;
    void advance (const RoomCue&, int scale, int seat, double dt, Vec& feet, RoomMotion&, const TraceSurface*);
    void paint (juce::Graphics&, const juce::Image&) const;
    void paintForeground (juce::Graphics&) const;
    Rect extent() const;
    int cycles() const { return visits; }
    const RoomCue& storyCue() const noexcept { return cue; }
    bool running() const { return cue.play != Play::none; }

    // Landing owns the padded floor geometry. Apply its exact transform to
    // the rest of the scene even if HOLD has stopped the simulation clock.
    template <typename Map>
    void remap (Rect bounds, int size, const Map& map)
    {
        if (! running()) return;
        start = map (start);
        takeoff = map (takeoff);
        goal = map (goal);
        // Plot pixels, especially the split line and outer keys, can be
        // outside the walkable inset. Clamping them like feet is lossy.
        const auto plot = [&] (Vec p) -> Vec
        {
            return { bounds.getX() + (p.x - cue.bounds.getX()) * bounds.getWidth() / std::max (1, cue.bounds.getWidth()),
                     bounds.getY() + (p.y - cue.bounds.getY()) * bounds.getHeight() / std::max (1, cue.bounds.getHeight()) };
        };
        prop = plot (prop);
        foot = map (foot);
        ride.foot = map (ride.foot);
        ride.origin = map (ride.origin);
        ride.velocity = {};
        if (cue.anchored) cue.anchor = plot (cue.anchor);
        if (! cue.detail.isEmpty()) cue.detail = { plot (cue.detail.getTopLeft()), plot (cue.detail.getBottomRight()) };
        if (! cue.region.isEmpty()) cue.region = { plot (cue.region.getTopLeft()), plot (cue.region.getBottomRight()) };
        cue.bounds = bounds;
        scale = size;
    }
private:
    void paintLayer (juce::Graphics&, const juce::Image&, bool foreground) const;
    RoomCue cue;
    TraceRide ride;
    Vec start, takeoff, goal, foot, prop;
    int facing = 1, visits = 0, frame = 0, scale = 1;
    double age = 0, quiet = 0, active = 0, descent = -1;
    float approach = 0, up = 0, down = 0;
    float progress = 0, phase = 0, level = 0, pan = 0;
    bool visible = false, onStage = false;
};
}
