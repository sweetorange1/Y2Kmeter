#pragma once
#include "RoomAct.h"
#include "VuSprint.h"
#include <cmath>

namespace y2k::petjam
{
// A prop can travel to a sample. The pet itself needs a physical reason
// to leave the floor. The four held cels are independent of the audio rate.
inline void playMeter (RoomAct& a)
{
    using A = RoomMotion::Activity;
    const auto& c = a.cue;
    const auto t = a.t;
    const int style = c.style, d = a.facing;
    const auto unit = [] (float x) { return std::clamp (x, 0.f, 1.f); };
    const auto walk = [&] (float x, float distance)
    {
        return 3.f * std::floor (unit (x) * distance / 3.f);
    };
    const auto poseAt = [&] (float span, float x, int cel, A activity)
    {
        a.move (d * x, 0.f);
        a.show (cel, activity, t / span);
        a.done = t >= span;
    };
    switch (c.play)
    {
        case Play::traffic:
        {
            // One set in the VU gym. Sample the load at the
            // beginning of the set. The eyes and feet hold each pose
            // through the intervening meter samples, including peaks.
            const int load = c.value > .78f ? 2 : c.value > .42f ? 1 : 0;
            const int beat = std::min (4, int (t));
            const int cel = beat == 0 ? 1 : beat == 2 ? 4 : beat == 4 ? 3 : 2;
            const bool push = cel == 2;
            a.pose.variant = load;
            a.pose.cueStep = beat < 2 ? 1 : 2;
            A activity = cel == 3 ? A::cheer : A::grab;
            if (style == 0)
            {
                const auto run = VuSprint::lane (c, a.base.x, d, a.s);
                // One count to get set, six held running cuts, then a
                // whole count to see the runner beyond the stationary flag.
                const int tick = std::clamp ((int) std::floor ((t - 1.f) * 4.f), 0, 24);
                const int distance = (run.stop * tick + 12) / 24;
                a.move ((float) (d * distance), 0.f);
                const bool ready = t < 1.f, finished = t >= 7.f;
                a.show (ready ? 1 : finished ? 3 : 2, ready ? A::walk : finished ? A::cheer : A::run,
                        t / VuSprint::duration);
                a.pose.cueStep = distance >= run.finish ? 2 : 1;
                a.pose.phase = (int (t) & 1) ? .75f : .25f;
                a.done = t >= VuSprint::duration;
                break;
            }
            else if (style == 2 || style == 4)
            {
                const bool high = style == 2;
                const float height = (float) (high ? 12 + load * 5 : 6 + load * 2);
                // Short, deliberate rises, with a held apex and a clean
                // landing. Only these two exercises leave the floor.
                const float u = unit (t - (float) beat);
                const float rise = push ? unit (std::min (u, 1.f-u) * 3.f) : 0.f;
                a.move (0.f, -std::round (height * rise * (2.f-rise)));
                if (beat < 4) activity = push ? A::jump : A::crouch;
            }
            a.show (cel, activity, t / 5.f);
            a.done = t >= 5.f;
            break;
        }
        case Play::chrome:
        {
            // One boot sticks. Pull the other one free, get swallowed to the
            // eyebrows, push from inside twice, then peel the last drop off.
            const int cel = t < 1.15f ? 1 : t < 2.15f ? 2 : t < 3.05f ? 4
                          : t < 4.15f ? 5 : t < 5.1f ? 6 : t < 6.f ? 7 : 3;
            const float x = cel == 1 ? 0.f : cel == 2 ? -3.f : cel == 5 ? -2.f
                          : cel == 6 ? 2.f : cel == 3 ? -7.f : -1.f;
            poseAt (7.35f, x, cel, cel == 3 ? A::rest : cel == 7 ? A::cheer : A::grab);
            break;
        }
        case Play::ski:
        {
            // A surveyed point on the front row sheds one object. Keep
            // the feet planted until the release actually reaches the pet.
            const bool ridge = style == 0 || style == 2;
            const float span = ridge ? 6.6f : 6.9f;
            const float u = t / span;
            const int cel = u < .30f ? 1 : u < .53f ? 2 : u < .79f ? 4 : 3;
            float dx;
            if (ridge)
            {
                // The snowball pushes the board, then the edge bites.
                dx = u < .3f ? -walk (u / .3f, 6) :
                    -6.f + walk ((u - .3f) / .44f, (style == 0 ? 42.f : 30.f) + c.value * 12.f)
                         - walk ((u - .76f) / .12f, 6.f);
            }
            else if (style == 1)
                dx = t < 2.f ? 0.f : t < 4.f ? -5.f : t < 5.5f ? 3.f : 0.f;
            else if (style == 4)
                dx = walk (u / .3f, 12) - walk ((u - .48f) / .32f, 15);
            else if (style == 3)
                dx = -walk ((u - .35f) / .46f, 24);
            else
                dx = u < .28f ? 0.f : u < .56f ? -3.f : u < .79f ? -6.f : -12.f;
            poseAt (span, dx, cel, cel == 3 ? A::cheer : ridge ? A::balance : A::grab);
            break;
        }
        case Play::cart:
        {
            // A 12-bin slice of the chosen channel is lifted by a boom,
            // fed through the cart and ejected as a tiny cassette / reel.
            const float u = t / 6.8f;
            const bool vertical = (style & 2) != 0, twinB = c.zone == 2;
            const float travel = 24.f + std::floor (c.value * 4) * 3.f;
            const float head = walk (u / .20f, vertical ? 9.f : 15.f);
            const float dx = head - walk ((u - .24f) / .15f, twinB ? 9.f : 6.f)
                              + walk ((u - .53f) / .33f, vertical ? 15.f : travel);
            const int cel = u < .26f ? 1 : u < .50f ? 2 : u < .79f ? 4 : 3;
            poseAt (6.8f, dx, cel, cel == 2 ? A::crouch : A::walk);
            break;
        }
        case Play::scarf:
        {
            if (c.zone == 1 || c.zone == 2)
            {
                // Ink the roller, pull a contact print from the history,
                // then tear the strip away. Bars use a hole punch instead.
                const int mark = std::min (5, (int) (t / .78f));
                const float x = c.zone == 2 ? -3.f * mark : -walk ((t - .85f) / 3.45f, 18.f);
                poseAt (5.65f, x, t > 4.63f ? 3 : 1 + (mark & 1), t > 4.63f ? A::cheer : A::grab);
                break;
            }
            if (c.zone == 3)
            {
                const int pull = std::min (4, (int) (t / .88f));
                poseAt (5.3f, pull & 1 ? -4.f : 0.f, t > 4.4f ? 3 : 1 + (pull & 1),
                        t > 4.4f ? A::cheer : A::grab);
                break;
            }
            const bool knot = (style & 7) == 3 || (style & 7) == 5;
            const int stitch = (int) (t / (knot ? .74f : .95f));
            const float x = t < 4.45f ? -(3.f * (stitch / 2) + (stitch & 1 ? 3.f : 0.f)) : -4.f;
            poseAt (5.7f, x, t < 4.45f ? 1 + (stitch & 1) : 3, t < 4.45f ? A::grab : A::cheer);
            break;
        }
        case Play::beam:
        {
            // Cast into the chosen half of the radar. One held reading
            // decides the bite strength. A missing echo means an empty hook.
            const float pull = c.anchored ? 9.f + 3.f * std::floor (4 * c.value) : 3.f;
            const float x = t < 1.5f ? walk (t / 1.5f, 6.f) : t < 2.75f ? 6.f
                          : t < 4.5f ? 6.f - walk ((t - 2.75f) / 1.25f, pull)
                          : 6.f - pull + walk ((t - 4.5f) / 1.55f, pull);
            poseAt (6.4f, x, t < 2.75f ? 1 : t < 4.5f ? 2 : t < 5.7f ? 4 : 3,
                    t < 2.75f ? A::notice : t < 4.5f ? A::balance : c.anchored ? A::cheer : A::rest);
            break;
        }
        case Play::cable:
        {
            const bool patch = style >= 3;
            // Tug opposite the strongest channel, or patch a cancelling
            // band in two strokes. A bass cable has the heaviest pull.
            const int weight = 2 - c.pattern[0];
            const float lead = (c.bias < 0.f ? -1.f : 1.f) * d;
            const float tension = 6.f + 3.f * (weight + std::floor (2 * std::abs (c.bias)));
            const float x = patch ? walk ((t - .5f) / 1.6f, 9.f) - walk ((t - 3.6f) / 1.2f, 12.f)
                            : lead * (walk ((t - 1.35f) / 1.35f, tension) - walk ((t - 2.95f) / 1.4f, tension + 6.f));
            poseAt (6.f, x, t < 1.65f ? 1 : t < 3.f ? 2 : t < 4.45f ? 4 : 3,
                    patch ? A::grab : t > 4.45f ? A::rest : A::balance);
            break;
        }
        default: a.done = true; break;
    }
}
}
