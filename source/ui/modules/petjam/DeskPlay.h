#pragma once
#include "RoomAct.h"
#include "source/system/SystemStats.h"
#include "../UtilityTools.h"
#include "../VisualStageModule.h"
#include <cmath>

namespace y2k::petjam
{
// The player's feet stay on the room floor. The desk devices produce their
// own rhythm, direction and length of movement. Signal samples select a
// gesture at its start; an analyser spike cannot shake a planted foot.
inline void playDesk (RoomAct& a)
{
    using Pose = RoomMotion::Activity;
    using Tool = y2k::util::ToolKind;
    using Mode = VisualStageModule::Mode;
    using Metric = y2k::sys::Metric;
    const auto& cue = a.cue;
    const float t = a.t;
    const auto ramp = [] (float x) { return std::clamp (x, 0.f, 1.f); };
    const auto steps = [&] (float count, float x)
    {
        return 3.f * std::floor (count * ramp (x));
    };
    const auto poseAt = [&] (float length, float x, int cel, Pose action)
    {
        const bool ending = t >= length;
        a.move (x * a.facing, 0.f);
        a.show (ending ? 3 : cel, ending ? Pose::idle : action, t / length);
        a.done = t >= length + .52f;
    };
    switch (cue.play)
    {
        case Play::metronome:
        {
            const bool key = cue.zone == 2 || cue.style == 2;
            // Two beats per wind-up. Keep the spring frequency from the
            // moment we took hold of the bell, through detector updates.
            const float beat = key ? .95f : cue.variant > 0
                ? std::clamp (120.f / cue.variant, .78f, 1.36f) : 1.f;
            const int phase = std::min (5, int (t / beat));
            const float dx = key ? 3.f * (phase < 4 ? phase : 6 - phase)
                                 : phase == 0 ? 0.f : phase % 2 ? -6.f : 3.f;
            poseAt (6.f * beat, dx, phase == 5 ? 3 : 1 + (phase & 1),
                    phase == 0 ? Pose::notice : key ? Pose::grab : Pose::balance);
            break;
        }
        case Play::record:
        {
            const bool idle = cue.pattern[0] != 0;
            const int tick = idle ? int (t) : std::max (int (t), a.in.variant - cue.variant);
            const int cel = t < 1.3f ? 1 : t < 2.15f ? 2 : t > 5.1f ? 3 : 1 + (tick & 1);
            const float stretch = steps (5, (t - .85f) / 2.6f) - steps (5, (t - 3.55f) / 1.5f);
            const float drift = idle ? (t < 1.3f ? 0.f : t < 2.15f ? -7.f : t < 4.3f ? -3.f : 0.f)
                              : cue.style == 2 ? -stretch : cue.style == 0 ? stretch
                              : t > 1.3f && t < 5.1f ? (cel == 2 ? -3.f : 2.f) : 0.f;
            poseAt (6.1f, drift, cel, idle && cel == 2 ? Pose::crouch : Pose::grab);
            break;
        }
        case Play::fan:
        {
            // One packet remains in flight for the entire act even if the
            // sampler reverses direction or reports a burst halfway through.
            const auto kind = static_cast<Metric> (cue.variant);
            const float u = ramp (t / 6.4f);
            const auto shift = [&] (float low, float high, int n)
            {
                return 3.f * std::floor (n * ramp ((u - low) / (high - low)));
            };
            float offset = 0.f;
            int cel = 1;
            auto pose = Pose::notice;
            if (kind == Metric::cpu || kind == Metric::gpu)
            {
                const int gust = 2 + int (7.f * cue.value);
                offset = -shift (.20f, .58f, gust) + shift (.68f, 1.f, gust);
                if (u >= .2f && u < .77f)
                {
                    cel = cue.value > .38f ? 2 : 4;
                    pose = cel == 2 ? Pose::balance : Pose::rest;
                }
                else if (u >= .77f) cel = 2;
            }
            else if (kind == Metric::cpuTemp || kind == Metric::gpuTemp)
            {
                cel = u < .27f ? 1 : u < .69f ? 2 : 4;
                pose = cel == 2 ? Pose::crouch : Pose::notice;
                offset = cel == 2 ? -3.f : 0.f;
            }
            else if (kind == Metric::ram || kind == Metric::vram)
            {
                cel = u < .21f ? 1 : u < .71f ? 2 : 4;
                pose = cel == 2 ? Pose::crouch : Pose::grab;
                if (cel == 2) offset = -shift (.31f, .66f, 3);
                if (cel == 4) offset = -9.f + shift (.71f, .91f, 3);
            }
            else if (kind == Metric::netDown || kind == Metric::netUp)
            {
                const bool send = kind == Metric::netUp;
                offset = shift (.08f, .29f, 3) - shift (.51f, .84f, 4);
                const bool holding = send ? u < .39f : u >= .43f;
                cel = holding ? 2 : 1;
                pose = holding ? Pose::grab : Pose::balance;
            }
            else if (kind == Metric::disk)
            {
                offset = shift (.22f, .45f, 4) - shift (.61f, .84f, 4);
                cel = u < .24f ? 1 : u < .51f ? 2 : 4;
                pose = cel == 4 ? Pose::notice : Pose::grab;
            }
            else if (kind == Metric::numMetrics)
            {
                offset = shift (.11f, .33f, 3) - shift (.51f, .67f, 4);
                cel = u < .29f ? 1 : u < .58f ? 2 : 4;
                pose = cel == 2 ? Pose::grab : Pose::notice;
            }
            else if (kind == Metric::battery)
            {
                offset = -shift (.12f, .48f, 4) + shift (.54f, .85f, 4);
                cel = u < .25f ? 1 : u < .78f ? 2 : 4;
                pose = cel == 2 ? Pose::balance : Pose::grab;
            }
            a.move (offset * a.facing, 0.f);
            a.show (u >= .91f ? 3 : cel, u >= .91f ? Pose::cheer : pose, u);
            a.done = t >= 6.75f;
            break;
        }
        case Play::gadget:
        {
            // Tool selection does not require reading notes, pixels or user input.
            const int beat = 1 + (int (t) & 1);
            switch (static_cast<Tool> (cue.variant))
            {
                case Tool::colourPicker:
                    poseAt (5.3f, -steps (5, (t - .6f) / 3.8f), beat, Pose::grab);
                    break;
                case Tool::stopwatch:
                    poseAt (4.7f, steps (9, (t - 1.1f) / 2.7f), t < 1.1f ? 1 : 2, Pose::walk);
                    break;
                case Tool::timer:
                    poseAt (4.8f, t < 3.6f ? 0.f : -6.f, t < 2.4f ? 1 : 2, Pose::notice);
                    break;
                case Tool::converter:
                    poseAt (4.8f, steps (6, (t - .6f) / 3.0f), beat, Pose::walk);
                    break;
                case Tool::clock:
                    poseAt (5.f, t < 4.f ? (beat == 1 ? 4.f : -4.f) : 0.f, beat, Pose::balance);
                    break;
                case Tool::notes:
                    poseAt (5.5f, t < 2.8f ? -steps (2, t / 2.f) : 2.f,
                            t < 1.4f || t >= 2.8f ? 1 : 2, Pose::grab);
                    break;
                default:
                    poseAt (4.4f, t < 3.f ? 0.f : -3.f, beat, Pose::grab);
                    break;
            }
            break;
        }
        case Play::tape:
        {
            // Each deck has a separate mechanical job. A paused/stopped
            // transport is not a playing turntable, even over system audio.
            const bool quiet = cue.pattern[0] != 0;
            const int stroke = int (t / .85f) & 1;
            int cel = t < 1.5f ? 1 : t < 4.9f ? 1 + stroke : 3;
            float dx = 0.f;
            if (cue.zone == 2)
            {
                dx = steps (3, (t - .6f) / 1.3f) - steps (3, (t - 4.f) / 1.6f);
                if (cel == 2) dx -= 4.f;
            }
            else if (cue.zone == 3)
            {
                dx = -steps (4, (t - 1.f) / 2.7f);
                cel = t < 1.9f ? 1 : t < 4.5f ? 2 : 3;
            }
            else if (cue.zone == 4)
                dx = t < 1.8f ? 0.f : t < 3.65f ? -5.f : 3.f;
            else
                dx = t < 1.6f ? 0.f : t < 2.5f ? -7.f : t < 4.8f ? (quiet ? -3.f : stroke ? -6.f : 2.f) : 0.f;
            poseAt (6.4f, dx, cel, cel == 1 ? Pose::notice : cel == 3 ? Pose::cheer : Pose::grab);
            break;
        }
        case Play::stamp:
        {
            // A record leaves its sleeve, drops into a DJ deck, gets scratched
            // twice and slides home. Feet recoil only at the point of contact.
            if (cue.zone < 2)
            {
                const int cel = t < 1.7f ? 1 : t < 2.5f ? 2 : t < 3.4f ? 1
                              : t < 4.3f ? 2 : t < 5.15f ? 1 : 3;
                const float nudge = t < 1.7f ? 0.f : t < 2.5f ? -7.f : t < 4.3f ? -3.f : 0.f;
                poseAt (6.6f, nudge, cel, cel == 3 ? Pose::cheer : t < 1.7f ? Pose::notice : Pose::grab);
            }
            else if (cue.zone == 2)
            {
                // A little karaoke sway. Alternate open mouth / raised mic.
                const int step = int (t / .82f);
                poseAt (5.8f, step % 2 ? 3.f : -2.f, step < 6 ? 1 + step % 2 : 3, Pose::cheer);
            }
            else if (cue.zone == 3)
            {
                // Focus, press the shutter, shake out the developing photo.
                const int cel = t < 1.35f ? 1 : t < 2.35f ? 2 : t < 3.55f ? 1 : 3;
                poseAt (5.8f, cel == 2 ? -6.f : cel == 3 ? -3.f : 0.f, cel, Pose::grab);
            }
            else if (cue.zone == 4)
            {
                const float period = cue.pattern[0] ? std::clamp (120.f / cue.pattern[0], .7f, 1.45f) : 1.f;
                const int pulse = int (t / period) & 1;
                poseAt (period * 5.f, pulse ? 2.f : 0.f, pulse + 1, Pose::balance);
            }
            else
            {
                const int step = std::min (5, int (t / .8f));
                poseAt (5.15f, (step < 3 ? step : 5 - step) * 4.f, 1 + step % 2, Pose::grab);
            }
            break;
        }
        case Play::orbit:
        {
            const float u = t / 6.4f;
            const auto pull = [&] (int n, float when, float span) { return steps (n, (u - when) / span); };
            const auto mode = static_cast<Mode> (cue.variant);
            const int cel = u < .29f ? 1 : u < .51f ? 2 : u < .79f ? 4 : 3;
            float x = 0;
            auto pose = Pose::grab;
            switch (mode)
            {
                case Mode::sonicSonar:    x = u < .29f ? 0 : u < .51f ? -7.f : -3.f; pose = Pose::notice; break;
                case Mode::wireframe3D:   x = pull (6, .29f, .35f); break;
                case Mode::polarWave:     x = -pull (5, .18f, .36f) + pull (3, .59f, .3f); break;
                case Mode::lissajousRose: x = u < .28f ? 0.f : u < .64f ? 4.f : -4.f; break;
                case Mode::vortexTunnel:  x = -pull (9, .19f, .34f) + pull (6, .57f, .36f); pose = Pose::balance; break;
                case Mode::gravityNebula: x = pull (3, .07f, .25f) - pull (5, .34f, .2f); break;
                case Mode::prismKaleido:  pose = Pose::cheer; break;
                default: x = (int (t) & 1) ? -3.f : 3.f; pose = Pose::balance; break;
            }
            poseAt (6.4f, x, cel, cel == 3 ? Pose::cheer : pose);
            break;
        }
        case Play::prism:
        {
            // A reflected twin escapes through a preset-coloured portal.
            // A second twin joins only when auto transition is armed.
            const float u = t / 6.8f;
            const float x = steps (3, (u - .05f) / .2f) - steps (6, (u - .28f) / .24f)
                            + steps (3, (u - .62f) / .26f);
            const int cel = u < .27f ? 1 : u < .51f ? 2 : u < .78f ? 4 : 3;
            poseAt (6.8f, x, cel, cel == 2 ? Pose::notice : Pose::balance);
            break;
        }
        default: break;
    }
}
}
