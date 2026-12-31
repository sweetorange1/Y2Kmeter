#include "PetRoomMotion.h"
#include "MeterPlay.h"
#include "LadderPlay.h"
#include "ScatterPlay.h"
#include "DeskPlay.h"
#include "DynamicsPlay.h"
#include "ScorePlay.h"
#include <algorithm>
#include <cmath>

namespace y2k::petjam
{
namespace
{
using Vec = juce::Point<float>;
using Pose = RoomMotion::Activity;

float smooth (float f) { return f * f * (3.f - 2.f * f); }
float clip (float t) { return std::clamp (t, 0.f, 1.f); }
Vec interpolate (Vec a, Vec b, float t) { return a + (b - a) * t; }
bool isTrace (const RoomCue& c)
{
    return (c.play == Play::rope && c.style == 0) || (c.play == Play::towers && c.style < 10);
}
}

void RoomPlay::advance (const RoomCue& in, int size, int seat, double dt, Vec& feet, RoomMotion& pose,
                        const TraceSurface* trace)
{
    const float s = (float) size;
    const float bottom = (float) in.bounds.getBottom() - std::min ((float) in.bounds.getHeight(), 2 * s);
    const float top = std::min (bottom, (float) (in.bounds.getY() + std::min (40 * size, 3 * in.bounds.getHeight() / 4)));
    const float pad = (float) std::min (in.bounds.getWidth() / 2, 20 * size);
    const float left = in.bounds.getX() + pad, right = in.bounds.getRight() - pad;
    const auto ground = [&] (float x) -> Vec { return { std::clamp (x, left, right), bottom }; };
    const auto clamp = [&] (Vec p) -> Vec
    {
        return { std::clamp (p.x, left, right), std::clamp (p.y, top, bottom) };
    };
    const auto kind = in.play;
    const bool direct = trace && isTrace (in);
    const bool event = kind == Play::record || kind == Play::gadget || kind == Play::stamp
                    || kind == Play::tape || kind == Play::prism;
    quiet = in.active ? 0. : quiet + dt;
    active = in.active ? active + dt : 0.;
    const bool shortNote = kind == Play::keys && cue.active && cue.variant > 0 && age < approach + 3.1;
    const bool changed = cue.play != kind || cue.style != in.style || cue.zone != in.zone
        || (in.active != cue.active && ! shortNote && (event || active > .24 || quiet > 1. || (kind == Play::keys && in.active)))
        || ((kind == Play::stamp || kind == Play::tape || kind == Play::gadget || kind == Play::prism)
            && in.variant != cue.variant);
    const auto done = [&]
    {
        ++visits;
        visible = onStage = false;
        cue = {};
        descent = -1;
        foot = feet = ground (feet.x);
        pose = {};
        pose.facing = facing;
    };
    const auto release = [&]
    {
        // Retire the old prop immediately, even if a style change made
        // the underlying contour disappear. Never snap to the new anchor.
        visible = false;
        goal = feet;
        descent = 0.;
        down = std::clamp (.38f + (bottom - feet.y) / (195.f * s), .5f, 1.95f);
    };
    if (running() && changed && descent < 0)
    {
        if (std::abs (feet.y - bottom) > .5f) release();
        else { done(); return; }
    }
    if (descent >= 0)
    {
        descent += dt;
        const float t = clip ((float) descent / down);
        pose = {};
        pose.activity = t < 1.f ? Pose::fall : Pose::land;
        pose.facing = facing;
        foot = feet = clamp (interpolate (goal, ground (goal.x), smooth (t)));
        if (descent >= down + .45) done();
        return;
    }

    if (! running())
    {
        cue = in;
        scale = size;
        age = 0;
        frame = 0;
        phase = progress = 0;
        visible = onStage = false;
        start = ground (feet.x);
        pan = in.bias;
        level = in.value;
        facing = ((visits + seat) & 1) == 0 ? 1 : -1;
        if (std::abs (pan) > .18f && cue.active) facing = pan > 0 ? 1 : -1;
        if (in.anchored && in.active && std::abs (in.anchor.x - feet.x) > 5 * s)
            facing = in.anchor.x < feet.x ? -1 : 1;
        if (start.x + facing * 27 * s < left || start.x + facing * 27 * s > right)
            facing = start.x > (left + right) * .5f ? -1 : 1;
        const float reach = (16.f + 4.f * ((visits + seat) % 4)) * s;
        float dx = facing * reach;
        if (in.active)
        {
            if (direct && in.anchored) dx = std::clamp (in.anchor.x - start.x, -reach, reach);
            else if (kind == Play::lift && in.anchored)
            {
                dx = std::clamp (in.anchor.x - start.x, -48.f * s, 48.f * s);
                if (std::abs (dx) > s) facing = dx < 0.f ? -1 : 1;
            }
            else if (kind == Play::cart)
            {
                if ((in.style & 2) == 0) facing = (in.style & 1) != 0 ? -1 : 1;
                if (start.x + facing * 36 * s < left || start.x + facing * 36 * s > right) facing = -facing;
                dx = 0;
            }
            else if (! direct)
            {
                const bool seek = kind == Play::keys || kind == Play::chrome || kind == Play::rope
                               || kind == Play::scarf || kind == Play::cable || kind == Play::ski;
                dx = seek && in.anchored ? std::clamp (in.anchor.x - start.x, -reach, reach)
                   : kind == Play::mirror || kind == Play::tape || kind == Play::fan ? facing * 8 * s : 0;
            }
        }
        if (kind == Play::beam && in.zone != 0)
            facing = in.zone == 1 ? -1 : 1;
        if (kind == Play::towers && in.style >= 10 && in.anchored)
        {
            const bool rain = in.style < 20;
            facing = rain ? (start.x < (left + right) * .5f ? 1 : -1) : (in.anchor.x < start.x ? -1 : 1);
            dx = std::clamp (in.anchor.x - facing * (rain ? 10.f : 48.f) * s - start.x, -reach, reach);
        }
        if (kind == Play::scarf && in.zone == 3 && in.anchored)
            facing = in.anchor.x < start.x ? -1 : 1;
        if (kind == Play::traffic && in.active && in.anchored)
        {
            if (in.style == 0)
            {
                // Race into open floor. The bouncing audio mark chooses the
                // preferred direction only if there is room for a real run.
                const auto room = facing > 0 ? right - start.x : start.x - left;
                if (room < 112 * s) facing = start.x > (left + right) * .5f ? -1 : 1;
                dx = 0;
            }
            else
                dx = std::clamp (in.anchor.x - start.x, -reach, reach);
        }
        if (! in.region.isEmpty())
        {
            // Allow a walk back from outside a resized strip. Do not snap
            // a just-released pet to the centre of the selected control.
            const float margin = std::min (17 * s, .5f * in.region.getWidth());
            const float x0 = in.region.getX() + margin;
            const float x1 = std::max (x0, in.region.getRight() - margin);
            dx = std::clamp (std::clamp (start.x + dx, x0, x1) - start.x, -48 * s, 48 * s);
            if (std::abs (dx) > s) facing = dx > 0 ? 1 : -1;
        }
        takeoff = ground (start.x + dx);
        approach = std::max (.05f, std::ceil (std::abs (takeoff.x - start.x) / (4 * s)) * .25f);
        prop = goal = takeoff;
    }

    age += dt;
    const float notice = (kind == Play::record && cue.active ? .05f : .72f) + .18f * (seat % 4);
    const float time = (float) age;
    const float elapsed = time - notice - approach;
    pose = {};
    pose.facing = facing;
    pose.phase = (int (age) & 1) ? .75f : .25f;
    pose.variant = cue.variant;
    pose.style = cue.style;
    pose.zone = cue.zone;
    pose.live = cue.active;
    if (time < notice)
    {
        foot = feet = start;
        pose.activity = Pose::notice;
        return;
    }
    visible = true;
    pose.play = kind;
    if (elapsed < 0)
    {
        const auto steps = std::max (1.f, std::ceil (std::abs (takeoff.x - start.x) / (4.f * s)));
        foot = feet = interpolate (start, takeoff, std::floor (clip ((time - notice) / approach) * steps) / steps);
        pose.activity = std::abs (takeoff.x - start.x) > .5f ? Pose::walk : Pose::idle;
        return;
    }

    if (! cue.active)
    {
        foot = feet = takeoff;
        pose.propFrame = frame = elapsed < 1.f ? 0 : (elapsed < 2.f ? 1 : 3);
        pose.activity = (kind == Play::tape || kind == Play::cart || (visits & 1)) ? Pose::rest : Pose::idle;
        if (elapsed >= 2.7f) done();
        return;
    }

    if (! onStage)
    {
        onStage = true;
        if (in.active && (in.anchored || ! cue.anchored)) cue = in;
        level = cue.value;
        pan = cue.bias;
        prop = cue.anchored ? cue.anchor : takeoff;
        if (direct)
        {
            if (! in.active || ! ride.begin (*trace, takeoff)) { done(); return; }
            goal = ride.foot;
            if (kind == Play::rope && (goal.x + 32 * s * facing < left || goal.x + 32 * s * facing > right))
                facing = goal.x > (left + right) * .5f ? -1 : 1;
            up = std::clamp (.88f + (bottom - goal.y) / (215.f * s), 1.f, 2.6f);
        }
    }
    pose.variant = cue.variant;
    if (direct)
    {
        // These two games alone stand on a measured live contour.
        progress = elapsed - up;
        phase = clip (progress / 3.2f);
        if (phase >= 1.f || ! ride.follow (*trace, facing, progress, (float) dt))
        {
            release();
            pose = {};
            pose.activity = Pose::fall;
            return;
        }
        goal = clamp (ride.foot.translated (0.f, -ride.lift));
        const bool seated = progress >= 0.f && ride.planted && ride.lift == 0.f && ride.tucked <= 0.f;
        pose.propFrame = frame = seated ? 1 + ((int) (3.f * phase) & 1) : 0;
        if (seated && kind == Play::towers) pose.cueStep = 1 + (int) (3.f * phase);
        pose.phase = frame == 2 ? .75f : .25f;
        pose.activity = seated ? (kind == Play::rope ? Pose::walk : Pose::grab) : Pose::jump;
        const float t = clip (elapsed / up);
        auto pos = interpolate (takeoff, goal, smooth (t));
        pos.y -= std::min ((bottom - top) * .28f, 16.f * s) * 4 * t * (1 - t);
        foot = feet = clamp (pos);
        return;
    }

    RoomAct act { cue, in, pose, takeoff, elapsed, s, bottom, top, left, right,
                  facing, visits, seat, foot, phase };
    foot = takeoff;
    switch (kind)
    {
        case Play::lift: playLadder (act); break;
        case Play::spring: playDynamics (act); break;
        case Play::keys: case Play::mirror: playScore (act); break;
        case Play::rope:
            if (cue.style != 0) { pose.variant = 0; playScatter (act); break; }
            [[fallthrough]];
        case Play::towers:
        {
            const float t = elapsed / 5.4f;
            const int cel = t < .40f ? 1 : t < .62f ? 2 : t < .85f ? 1 : 3;
            const float recoil = cue.style < 20 ? 3.f : 5.f + std::round (cue.value * 10.f);
            act.show (cel, cel == 2 ? Pose::crouch : cel == 3 ? Pose::cheer : Pose::grab, t);
            act.move (cel == 2 ? -facing * recoil : 0.f, 0);
            act.done = t >= 1.f;
            break;
        }
        case Play::metronome: case Play::record: case Play::fan: case Play::gadget:
        case Play::tape: case Play::stamp: case Play::orbit: case Play::prism:
            playDesk (act);
            break;
        default: playMeter (act); break;
    }
    if (! cue.region.isEmpty())
    {
        const auto x0 = std::min (takeoff.x, cue.region.getX() + 8 * s);
        const auto x1 = std::max (takeoff.x, cue.region.getRight() - 8 * s);
        foot.x = std::clamp (foot.x, x0, x1);
    }
    frame = pose.propFrame;
    feet = foot;
    if (act.done) done();
}
}
