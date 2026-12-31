#include "PetRoomMotion.h"

#if defined(Y2K_PETJAM_INTEGRATED)
#include "../FineSplitModules.h"
#include "../SpectrogramModule.h"
#include "../StereoSpeakersModule.h"
#include "InstrumentProbe.h"
#include "DeviceProbe.h"
#endif
#include <algorithm>
#include <cmath>

namespace y2k::petjam
{
namespace
{
using Point = juce::Point<int>;
using Rect = juce::Rectangle<int>;
using Position = juce::Point<float>;
using Activity = RoomMotion::Activity;

float ease (float t) { return t * t * (3.f - 2.f * t); }

Position between (Position a, Position b, float t) { return a + (b - a) * t; }

// Same fall as the native desktop pet: add 1.35 px at each 20 Hz tick
// until terminal speed. Interpolate the path for the instrument refresh.
float fallDistance (double seconds)
{
    const auto ticks = static_cast<float> (seconds * 20.);
    const auto accelerating = std::min (26.f, ticks);
    return .675f * accelerating * (accelerating + 1.f) + 36.f * (ticks - accelerating);
}

// Leave room for a full 40px sprite where possible. Even narrow columns and
// very short panels must yield a valid interval for clamping a landing.
struct Field
{
    Field (Rect b, int scale)
    {
        const int pad = std::min (b.getWidth() / 2, 20 * scale);
        left = static_cast<float> (b.getX() + pad);
        right = static_cast<float> (std::max (b.getX() + pad, b.getRight() - pad));
        bottom = static_cast<float> (b.getBottom() - std::min (b.getHeight(), 2 * scale));
        top = std::min (bottom, static_cast<float> (b.getY() + std::min (40 * scale, 3 * b.getHeight() / 4)));
    }
    float x (float u) const { return std::clamp (u, left, right); }
    Position limit (Position p) const { return { x (p.x), std::clamp (p.y, top, bottom) }; }
    Position ground (float u) const { return { x (u), bottom }; }
    float left, right, bottom, top;
};

// Sample in the pet's neighbourhood, measured in original sprite pixels.
// Start from where its feet can go, then add the net's reach. This also
// keeps the star in reach when a single bright bin is far across the plot.
struct StarRange
{
    StarRange (const Field& field, float centre, float scale)
        : x (field.x (centre)), y (field.bottom - 31.f * scale), s (scale),
          left (x - field.left), right (field.right - x),
          high (std::min (24.f * s, field.bottom - field.top))
    {}
    Position sample (float side, float distance, float lift) const
    {
        const bool goRight = std::min (left, right) < 18.f * s ? right > left : side > .5f;
        const float space = goRight ? right : left;
        const float dx = std::min (space, 18.f * s) + distance * std::clamp (space - 18.f * s, 0.f, 14.f * s);
        const float low = std::min (9.f * s, high);
        return { x + (goRight ? dx + 14.f * s : -dx - 15.f * s), y - (low + lift * (high - low)) };
    }
    bool contains (Position p) const
    {
        const float travel = p.x > x ? p.x - x - 14.f * s : x - p.x - 15.f * s;
        const float room = p.x > x ? right : left;
        return travel >= std::min (18.f * s, room) && travel <= std::min (32.f * s, room)
            && p.y >= y - high && p.y <= y - std::min (9.f * s, high);
    }
    float x, y, s, left, right, high;
};

#if defined(Y2K_PETJAM_INTEGRATED)
float readSpark (const SpectrogramModule& plot, Rect bounds, Point pixel)
{
    if (! bounds.contains (pixel)) return 0.f;
    using Dir = SpectrogramModule::Direction;
    const float x = (pixel.x - bounds.getX()) / static_cast<float> (bounds.getWidth());
    const float y = (pixel.y - bounds.getY()) / static_cast<float> (bounds.getHeight());
    switch (plot.petJamDirection())
    {
        case Dir::Left:  return plot.petJamLevel (1.f - x, y);
        case Dir::Right: return plot.petJamLevel (x, y);
        case Dir::Up:    return plot.petJamLevel (1.f - y, 1.f - x);
        case Dir::Down:  return plot.petJamLevel (y, 1.f - x);
    }
    return 0.f;
}
#endif
}

void Landing::dropAt (Point screenFeet)
{
    *this = {};
    pending = true;
    drop = screenFeet;
}

bool Landing::droppingOrLanded() const noexcept
{
    // A speaker strike also uses Activity::land. Only a release should use
    // the original pet's fall/impact frames, dust and squash.
    return pending || (started && (step == Step::dropping || step == Step::impact));
}

#if defined(Y2K_PETJAM_INTEGRATED)
Rect Landing::floorBounds (ModulePanel& panel)
{
    const auto content = panel.getContentBounds().getIntersection (panel.getLocalBounds());
    if (auto* plot = dynamic_cast<SpectrogramModule*> (&panel))
    {
        const auto canvas = content.getIntersection (plot->getToyCanvasBounds().reduced (2));
        if (! canvas.isEmpty()) return canvas;
    }
    return content;
}

Point Landing::eggFeet (ModulePanel& panel, int scale) const
{
    const auto area = floorBounds (panel);
    const auto uv = selection.x < 0 ? Position (.5f, .5f) : selection;
    const auto centre = area.getPosition().toFloat()
                      + Position (area.getWidth() * uv.x, area.getHeight() * uv.y);
    // The egg occupies the same 40-pixel cell as the new arrival. Centre
    // it at the click, but keep the whole cell over the room floor.
    const auto feet = Field (area, scale).limit (centre.translated (0.f, 20.f * scale));
    return panel.localPointToGlobal (feet.roundToInt());
}

Play interactionFor (ModuleType type)
{
    switch (type)
    {
        case ModuleType::spectrum: return Play::towers;
        case ModuleType::spectrogram3d: return Play::ski;
        case ModuleType::loudness: case ModuleType::lufsRealtime: case ModuleType::truePeak: return Play::lift;
        case ModuleType::oscilloscope: case ModuleType::oscilloscopeWave: return Play::rope;
        case ModuleType::waveform: return Play::cart;
        case ModuleType::wovenScope: return Play::scarf;
        case ModuleType::phase: case ModuleType::phaseCorrelation: case ModuleType::phaseBalance: return Play::mirror;
        case ModuleType::dynamics: case ModuleType::dynamicsMeters:
        case ModuleType::dynamicsDr: case ModuleType::dynamicsCrest: return Play::spring;
        case ModuleType::stereoField: return Play::beam;
        case ModuleType::stereoMap: return Play::cable;
        case ModuleType::harmonicRoll: return Play::keys;
        case ModuleType::tempoKey: return Play::metronome;
        case ModuleType::recorder: return Play::record;
        case ModuleType::systemMonitor: return Play::fan;
        case ModuleType::utility: return Play::gadget;
        case ModuleType::winampPlayer: return Play::tape;
        case ModuleType::trackCard: return Play::stamp;
        case ModuleType::visualStage: return Play::orbit;
        case ModuleType::liquidChrome: return Play::chrome;
        case ModuleType::milkdrop: return Play::prism;
        default: return Play::none; // Original VU, stars and speaker kit keep their existing controllers.
    }
}

Point Landing::locate (ModulePanel& panel, int scale, double dt, bool hasAudio, int seat, float energy, float balance)
{
    // Vary live visits. The offline advance() path retains its fixed seed.
    if (! started) seed ^= juce::Time::getMillisecondCounter();
    dt = std::clamp (dt, 0., .12);
    RoomInput in;
    in.bounds = floorBounds (panel);
    in.scale = std::clamp (scale, 1, 4);
    in.hasAudio = hasAudio;
    in.seat = std::max (0, seat);
    if (auto* plot = dynamic_cast<SpectrogramModule*> (&panel))
    {
        in.room = 0;
        in.hold = plot->isHoldActive();
        scroll = (int) plot->petJamDirection();
        if (hasAudio && ! in.hold && ! in.bounds.isEmpty() && dt > 0 && clock + dt >= nextProbe
            && clock + dt >= nextStar
            && (step == Step::wander || (step == Step::waiting && age + dt >= span)))
        {
            // Pick an actual bright sample, biased toward brighter bins but
            // never re-target the pet once it has started to chase a star.
            nextProbe = clock + .15;
            const StarRange nearPet (Field (in.bounds, in.scale), feet.x, static_cast<float> (in.scale));
            float weight = 0;
            for (int i = 0; i < 48; ++i)
            {
                const auto sideRoll = random01(), distance = random01(), lift = random01();
                const auto p = nearPet.sample (sideRoll, distance, lift);
                const auto brightness = readSpark (*plot, in.bounds, p.roundToInt());
                if (brightness < .14f) continue;
                const float score = brightness * brightness;
                weight += score;
                if (random01() * weight <= score)
                {
                    in.spark = p;
                    in.brightness = brightness;
                }
            }
        }
    }
    else if (auto* vu = dynamic_cast<VuMeterModule*> (&panel))
    {
        in.room = 1;
        bool bar = false;
        vu->petJamContact (in.needle, bar, false, in.seat, &in.needleTravel, in.scale);
        vu->petJamContact (in.restingNeedle, bar, true, in.seat, nullptr, in.scale);
        if (bar)
        {
            auto& c = in.cue;
            c.play = Play::traffic;
            c.bounds = in.bounds;
            c.style = (int) vu->getPetBarStyle();
            c.active = hasAudio && ! in.needle.isOrigin();
            c.value = in.needleTravel;
            if (c.active) c.aim (in.needle);
        }
    }
    else if (auto* speakers = dynamic_cast<StereoSpeakersModule*> (&panel))
    {
        in.room = 2;
        speakers->petJamCones (in.cones, in.energy, &in.coneCentres);
    }
    if (in.bounds.isEmpty()) return pending ? drop : panel.localPointToGlobal (feet.roundToInt());
    if (in.room == 3)
    {
        if (! started && selection.x < 0)
        {
            const float slot = in.seat == 0 ? .5f : (in.seat & 1) ? .18f : .82f;
            const auto at = pending ? panel.getLocalPoint (nullptr, drop)
                                    : Point (in.bounds.getX() + juce::roundToInt (slot * in.bounds.getWidth()), in.bounds.getCentreY());
            const auto offset = at - in.bounds.getPosition();
            selection = { std::clamp ((float) offset.x / in.bounds.getWidth(), 0.f, 1.f),
                          std::clamp ((float) offset.y / in.bounds.getHeight(), 0.f, 1.f) };
        }
        // Direct foot contact needs the current display geometry. Other
        // gestures can keep the original eight samples per second.
        untilSample -= dt;
        const auto kind = interactionFor (panel.getModuleType());
        const auto* scope = kind == Play::rope ? dynamic_cast<OscilloscopeModule*> (&panel) : nullptr;
        const int scopeStyle = scope ? InstrumentProbe::scopeRoomStyle (*scope) : 0;
        const auto* spectrum = kind == Play::towers ? dynamic_cast<SpectrumModule*> (&panel) : nullptr;
        const int spectrumStyle = spectrum ? InstrumentProbe::spectrumStyle (*spectrum) : 0;
        const bool direct = (kind == Play::rope && scopeStyle == 0) || (kind == Play::towers && spectrumStyle < 10);
        if (direct) in.trace = &surface;
        if (direct || (scope && sample.style != scopeStyle) || (spectrum && sample.style != spectrumStyle) || untilSample <= 0
            || sample.bounds != in.bounds || sample.play != kind || ! started)
        {
            sample = {};
            sample.play = kind;
            sample.bounds = in.bounds;
            sample.active = hasAudio;
            sample.value = energy;
            sample.bias = balance;
            auto probe = started ? feet : in.bounds.getCentre().toFloat();
            // The pointer chooses a control or plot once. A falling pet,
            // a probe sampling its next footstep or an idle turn must not
            // turn an upper row into a bottom-row interaction.
            if (kind == Play::lift || kind == Play::spring || kind == Play::keys || kind == Play::mirror
                || kind == Play::scarf || kind == Play::cart || kind == Play::stamp || kind == Play::metronome
                || kind == Play::tape || kind == Play::fan || kind == Play::cable || kind == Play::beam
                || kind == Play::record || kind == Play::gadget || kind == Play::ski
                || kind == Play::orbit || kind == Play::prism || (spectrum && ! direct))
                probe = { in.bounds.getX() + std::min (in.bounds.getWidth() - 1.f, selection.x * in.bounds.getWidth()),
                          in.bounds.getY() + std::min (in.bounds.getHeight() - 1.f, selection.y * in.bounds.getHeight()) };
            if (direct || spectrum) InstrumentProbe::readSurface (panel, sample, probe, in.scale, surface);
            else if (scope) InstrumentProbe::sampleScatter (*scope, sample, probe, in.scale);
            else if (kind <= Play::keys) sampleInstrument (panel, sample, probe, in.scale);
            else sampleDevice (panel, sample, probe, in.scale);
            sample.bounds = in.bounds;
            sample.value = std::isfinite (sample.value) ? std::clamp (sample.value, 0.f, 1.f) : 0.f;
            sample.bias = std::isfinite (sample.bias) ? std::clamp (sample.bias, -1.f, 1.f) : 0.f;
            if (sample.anchored && (! std::isfinite (sample.anchor.x) || ! std::isfinite (sample.anchor.y)))
                sample.anchored = false;
            untilSample = .125;
        }
        in.cue = sample;
        in.hold = sample.hold;
    }
    const auto original = drop;
    if (pending) drop = panel.getLocalPoint (nullptr, original);
    const bool released = frozen && ! in.hold;
    const bool firstDrop = pending;
    const Point result = advance (in, dt);
    if (released) sinceRelease = juce::Time::getMillisecondCounterHiRes() * .001;
    return firstDrop && pose.activity == Activity::fall ? original : panel.localPointToGlobal (result);
}
#endif

float Landing::random01()
{
    seed = 1664525u * seed + 1013904223u;
    return static_cast<float> (seed >> 8) / 16777216.f;
}

void Landing::begin (Step next, Vec destination, double duration)
{
    // A chase, a whole ride or a drum performance is one action. Neither
    // changing feet nor the individual drum strokes start another one.
    if (next == Step::notice || next == Step::ride || next == Step::flight
        || (next == Step::drumming && step != Step::drumming))
        ++speechAction_;
    from = feet;
    to = destination;
    step = next;
    age = 0;
    span = std::max (.001, duration);
    if (std::abs (to.x - from.x) > 1.f) pose.facing = to.x < from.x ? -1 : 1;
}

Point Landing::advance (const RoomInput& in, double dt)
{
    if (in.bounds.isEmpty()) return pending ? drop : feet.roundToInt();
    const int scale = std::clamp (in.scale, 1, 4);
    const Field field (in.bounds, scale);
    if (frozen && ! in.hold) sinceRelease = clock;
    // HOLD pauses the instrument interaction, never a hand-released fall.
    frozen = in.hold && ! droppingOrLanded();
    if (! started)
    {
        area = in.bounds;
        scaleNow = scale;
        seed ^= 0x9e3779b9u * static_cast<unsigned> (in.seat);
        started = true;
        const int offset = in.seat == 0 ? 0 : (in.seat % 2 == 1 ? -1 : 1);
        const bool released = pending;
        // Keep the bottom-centre numerical display visible on restore. A
        // hand release always takes precedence over these resting positions.
        constexpr float vuSpots[] { .29f, .71f, .13f, .87f };
        const float start = in.room == 1 ? vuSpots[in.seat % 4]
                          : in.room == 3 && selection.x >= 0 ? selection.x : .5f + offset * .32f;
        feet = released ? drop.toFloat() : field.ground (area.getX() + start * area.getWidth());
        pending = false;
        // Preserve the exact release position in the air. On a near-floor
        // release the first impact frame must already touch the floor.
        const Vec ground = field.ground (feet.x);
        if (released)
        {
            // Match the desktop's 18 px near-surface landing tolerance.
            // Never flash a falling cel when put directly on the floor.
            if (ground.y - feet.y > 18.f)
            {
                begin (Step::dropping, ground, 1.);
                pose.activity = Activity::fall;
            }
            else
            {
                feet = ground;
                begin (Step::impact, ground, 1.);
                pose.activity = Activity::land;
            }
        }
        else begin (Step::waiting, ground, 1.);
        return feet.roundToInt();
    }
    if (area != in.bounds || scaleNow != scale)
    {
        const Field old (area, scaleNow);
        const auto remap = [] (float p, float a, float b, float lo, float hi)
        {
            return lo + (hi - lo) * (b > a ? std::clamp ((p - a) / (b - a), 0.f, 1.f) : .5f);
        };
        const auto resize = [&] (Vec p) -> Vec
        {
            return { remap (p.x, old.left, old.right, field.left, field.right),
                     p.y == old.bottom ? field.bottom : remap (p.y, old.top, old.bottom, field.top, field.bottom) };
        };
        feet = resize (feet);
        from = resize (from);
        to = resize (to);
        if (step == Step::drumming) strokeTarget = resize (strokeTarget);
        for (auto& point : catchesAt)
            if (! point.isOrigin()) point = resize (point);
        play.remap (in.bounds, scale, resize);
        const Vec reach { (pose.netSide > 0 ? 14.f : -15.f) * scale, -31.f * scale };
        if (starVisible)
            star = resize (star - reach * (static_cast<float> (scaleNow) / scale)) + reach;
        height *= (field.bottom - field.top) / std::max (1.f, old.bottom - old.top);
        area = in.bounds;
        scaleNow = scale;
    }
    if (! frozen && dt > 0 && std::isfinite (dt))
    {
        const double elapsed = std::min (dt, 1.);
        const int steps = std::max (1, static_cast<int> (std::ceil (elapsed * 60.)));
        for (int n = 0; n < steps; ++n) tick (in, elapsed / steps);
    }
    return feet.roundToInt();
}

void Landing::tick (const RoomInput& in, double dt)
{
    const Field f (area, scaleNow);
    const float s = static_cast<float> (scaleNow);
    const float w = f.right - f.left, h = f.bottom - f.top;
    clock += dt;
    silent = in.hasAudio ? 0 : silent + dt;
    age += dt;
    const float t = static_cast<float> (std::min (1., age / span));
    const bool done = age >= span;
    const bool quiet = silent >= .6;
    const auto activity = [&] (Activity a)
    {
        pose.activity = a;
        // Hold each physical cut for a second, independent of UI refresh
        // rate. Only feet and the meter contact move between the two cuts.
        // Do not flash the next cel for a single tick on a state boundary.
        const double heldTime = step == Step::ride ? age : std::min (age, std::max (0., span - .5));
        pose.phase = std::fmod (heldTime, 2.) < 1. ? .25f : .75f;
    };
    const auto stride = [&] (bool running)
    {
        // Short, evenly spaced steps on the pixel grid, never a single
        // teleport across the panel. Keep reactive needle tracking smooth.
        const float stepSize = (in.room == 0 || in.room == 3 ? 4.f : 8.f) * s;
        const float steps = std::max (1.f, std::ceil (std::abs (to.x - from.x) / stepSize));
        feet = between (from, to, std::floor (t * steps) / steps);
        activity (running ? Activity::run : Activity::walk);
    };
    const auto runTime = [&] (float x, bool running)
    {
        const float speed = running ? std::max (72.f * s, w * .48f) : std::max (30.f * s, w * .26f);
        return std::clamp (std::abs (x - feet.x) / speed, 1.f, running ? 2.2f : 3.f);
    };
    const auto jump = [&]
    {
        feet = between (from, to, t);
        // Unequal endpoints need enough lift to decelerate on the way
        // up, even when a cone sits right at the top of a short panel.
        const float distance = std::abs (to.y - from.y);
        float lift = std::max (height, .33f * distance);
        // Leave headroom during the approach as well as at contact. A
        // quarter of the rise is the largest monotonic parabolic lift.
        // Spend any remaining clearance on the arc, never on a second hop.
        if (step == Step::hopOnNeedle)
        {
            const float ceiling = area.getY() + 40.f * s;
            lift = std::min (lift, .25f * distance + std::max (0.f, std::min (from.y, to.y) - ceiling));
        }
        feet.y -= lift * (4.f * t * (1.f - t));
        // The real needle tip may be above the safe walking area.
        if (step != Step::hopOnNeedle) feet = f.limit (feet);
        pose.activity = Activity::jump;
        pose.phase = .75f;
    };
    const auto wait = [&] (double seconds) { begin (Step::waiting, feet, seconds); };

    // All rooms, including a playing speaker or a frozen spectrogram, share
    // the same physical floor. Finish the fall, stay down for a full cel,
    // then get to the feet before the instrument may choose an action.
    if (step == Step::dropping)
    {
        const float distance = to.y - from.y;
        const float fallen = fallDistance (age);
        if (fallen < distance)
        {
            feet = { from.x + (to.x - from.x) * ease (fallen / distance), from.y + fallen };
            activity (Activity::fall);
        }
        else
        {
            feet = to;
            begin (Step::impact, feet, 1.);
            activity (Activity::land);
        }
        return;
    }
    if (step == Step::impact)
    {
        feet = to;
        if (done) wait (.35);
        activity (done ? Activity::idle : Activity::land);
        return;
    }
    if (in.room == 1 && in.cue.play == Play::traffic && step != Step::waiting)
    {
        if (feet.y < f.bottom - 1)
        {
            begin (Step::dropping, f.ground (feet.x), 1.);
            activity (Activity::fall);
            return;
        }
        wait (.35);
    }
    if (in.room == 1 && in.cue.play == Play::none && (play.running() || pose.play == Play::traffic))
    {
        play = {};
        pose = {};
        spokenCycle_ = -1;
        needleDeadline = clock + 5.;
        wait (.35);
    }
    if ((in.room == 3 || in.room == 1) && in.cue.play != Play::none)
    {
        if (step == Step::waiting && ! done) { activity (Activity::idle); return; }
        play.advance (in.cue, scaleNow, in.seat, dt, feet, pose, in.trace);
        if (pose.play != Play::none && pose.propFrame > 0 && spokenCycle_ != play.cycles())
        {
            spokenCycle_ = play.cycles();
            ++speechAction_;
        }
        return;
    }
    const auto needle = in.needle;
    const bool validNeedle = ! needle.isOrigin() && area.toFloat().contains (needle);
    if (in.room == 1 && ! validNeedle)
    {
        // A dial style or size change can retire the seat. Never chase a
        // missing contact to the panel origin or off the edge of a bar.
        if (step == Step::ride || step == Step::hopOnNeedle)
        {
            begin (Step::dropping, f.ground (feet.x), 1.);
            activity (Activity::fall);
            return;
        }
        if (step == Step::walkToNeedle)
        {
            wait (1.);
            activity (Activity::idle);
            return;
        }
    }
    const auto hopOnNeedle = [&]
    {
        height = std::min (12.f * s, h * .22f);
        begin (Step::hopOnNeedle, needle, 1.);
        pose.activity = Activity::jump;
        pose.phase = .75f;
    };
    const auto moveToward = [&] (Vec p, Vec target)
    {
        const float distance = p.getDistanceFrom (target);
        if (distance < .65f) return target;
        const float speed = std::max (360.f * s, 3.f * w);
        const float amount = std::min (1.f - std::exp (-static_cast<float> (dt) * 25.f),
                                       speed * static_cast<float> (dt) / distance);
        return between (p, target, amount);
    };

    const auto cone = [&] (int index)
    {
        auto p = in.cones[static_cast<size_t> (index)];
        if (p.isOrigin()) p = { f.left + (.22f + .56f * index) * w, f.top + h * .53f };
        if (in.seat > 0)
        {
            // Leave the centre for the first pet. The next two sit on
            // opposite shoulders of the cone, with a small height offset.
            const int shoulder = (in.seat % 2 == 1 ? 1 : -1) * (index == 0 ? 1 : -1);
            p.x += shoulder * std::min (34.f * s, .155f * area.getWidth());
            p.y += (in.seat % 2 == 1 ? 1 : -1) * std::min (11.f * s, .21f * h);
        }
        return f.limit (p);
    };
    const auto hopToCone = [&]
    {
        // Latch a single landing point on takeoff. Neither the vibrating
        // cone nor a new signal can pull this pet sideways in midair.
        const auto landing = cone (side);
        height = std::max (0.f, std::min (std::min (feet.y, landing.y) - f.top,
                                         h * (.22f + .16f * random01())));
        begin (Step::flight, landing, 1.);
    };
    const auto hitDrum = [&]
    {
        const size_t k = static_cast<size_t> (side);
        pose.drum = {};
        pose.accent = {};
        pose.drum[k] = 2;
        strokeTarget = in.coneCentres[k].isOrigin() ? cone (side) : in.coneCentres[k];
        pose.accent[k] = power[k] > .42f || power[k] > power[1 - k] + .12f;
        pose.activity = Activity::drum;
        pose.phase = k == 0 ? .25f : .75f;
        power = {};
        begin (Step::drumming, feet, 1.);
    };
    const auto unpackDrums = [&]
    {
        side = std::abs (power[1] - power[0]) < .06f ? (in.seat & 1) : (power[1] > power[0] ? 1 : 0);
        hitDrum();
    };
    if (in.room == 2)
    {
        // Capture peaks once per stroke. No dependence on cone position or
        // continuous motion of the drum kit while the music is playing.
        if (in.hasAudio)
        {
            for (size_t k = 0; k < 2; ++k)
                power[k] = std::max (power[k], std::min (1.f, std::abs (in.energy[k])));
            if (step != Step::flight && step != Step::drumming && (step != Step::waiting || done))
            {
                unpackDrums();
                return;
            }
        }
        else if (silent >= 1.) power = {};
    }

    // Deadline is measured from release, not from the last brief dip in
    // level. A quiet walk already under way may finish at the resting tip.
    if (in.room == 1 && validNeedle && clock >= needleDeadline && ! quiet
        && (step == Step::waiting || step == Step::wander || step == Step::walkToNeedle))
    {
        hopOnNeedle();
        return;
    }

    // Decisions are made only on the ground. A target or a beat cannot
    // interrupt another leap and cause a discontinuity at its apex.
    if ((step == Step::waiting && done) || step == Step::wander)
    {
        if (in.room == 0 && in.hasAudio && clock >= nextStar)
        {
            const StarRange nearPet (f, feet.x, s);
            if (in.brightness > 0 && nearPet.contains (in.spark))
                star = in.spark;
            else
            {
                const auto sideRoll = random01(), distance = random01(), lift = random01();
                star = nearPet.sample (sideRoll, distance, lift);
            }
            pose.netSide = pose.facing = star.x > feet.x ? 1 : -1;
            pose.starY = 9;
            starVisible = true;
            begin (Step::notice, feet, 1.);
            activity (Activity::notice);
            return;
        }
        if (in.room == 1 && validNeedle && quiet)
        {
            const auto rest = in.restingNeedle.isOrigin() ? needle : in.restingNeedle;
            const auto foot = f.ground (rest.x - std::min (w * .16f, 19.f * s));
            begin (Step::walkToNeedle, foot, runTime (foot.x, false));
            return;
        }
        if (in.room == 2)
        {
            side = feet.x < (f.left + f.right) * .5f ? 0 : 1;
            const auto foot = f.ground (cone (side).x + (side ? -1 : 1) * std::min (.16f * w, 22.f * s));
            if (std::abs (foot.y - feet.y) < 1.f && std::abs (foot.x - feet.x) > 4.f * s)
                begin (Step::approach, foot, runTime (foot.x, true));
            else hopToCone();
            return;
        }
        if (step == Step::waiting)
        {
            if (in.room == 3)
            {
                // Short walks separated by time spent looking around. Don't
                // scale the travel distance with the width of a large module.
                int direction = random01() < .28f ? -pose.facing : pose.facing;
                const float length = s * (16.f + 12.f * random01());
                if (feet.x + direction * length > f.right || feet.x + direction * length < f.left)
                    direction = feet.x > (f.right + f.left) * .5f ? -1 : 1;
                const auto target = f.ground (feet.x + direction * length);
                if (std::abs (target.x - feet.x) > 2.f) begin (Step::wander, target, 2.);
                else wait (1.);
                return;
            }
            const float range = in.room == 0 ? s * (16.f + 12.f * random01()) : w * (.2f + .25f * random01());
            const auto foot = f.ground (feet.x + (feet.x > (f.right + f.left) * .5f ? -range : range));
            if (std::abs (foot.x - feet.x) > 2.f) begin (Step::wander, foot, in.room == 0 ? 2. : runTime (foot.x, false));
            else wait (1.);
            return;
        }
    }

    switch (step)
    {
        case Step::dropping:
        case Step::impact:
            break; // Shared floor handled before any audio decisions.

        case Step::waiting:
            activity (Activity::idle);
            break;

        case Step::wander:
            stride (false);
            if (done)
            {
                if (in.room == 3 && in.hasAudio && random01() < .4f) begin (Step::rest, feet, 2.);
                else wait (1. + .55 * random01());
            }
            break;

        case Step::rest:
            activity (Activity::rest);
            if (done) wait (1.);
            break;

        case Step::notice:
        {
            activity (Activity::notice);
            if (! done) break;
            const float contactX = star.x - (pose.netSide > 0 ? 14.f : -15.f) * s;
            const float runway = std::min ({ 4.f * s, contactX - f.left, f.right - contactX,
                                             std::abs (contactX - feet.x) * .18f });
            const auto foot = f.ground (contactX + (feet.x < contactX ? -runway : runway));
            begin (Step::chase, foot, 2.);
            break;
        }

        case Step::chase:
        {
            stride (false);
            if (! done) break;
            const float contactX = star.x - (pose.netSide > 0 ? 14.f : -15.f) * s;
            height = std::max (0.f, f.bottom - star.y - 31.f * s);
            begin (Step::scoop, f.ground (2.f * contactX - feet.x), 1.);
            pose.facing = pose.netSide;
            break;
        }

        case Step::scoop:
            jump();
            pose.netStep = t < .5f ? 4 : 5;
            if (t >= .5f && starVisible)
            {
                starVisible = false;
                catchesAt[(size_t) collected % 3] = star;
                ++collected;
                pose.stars = 1 + (collected - 1) % 3;
            }
            if (done)
            {
                pose.netStep = 0;
                starShow = clock;
                begin (Step::celebrate, feet, 1.);
                activity (Activity::cheer);
            }
            break;

        case Step::celebrate:
            activity (Activity::cheer);
            if (done)
            {
                if (collected % 3 == 0) pose.stars = 0;
                nextStar = clock + 1. + .45 * random01();
                wait (nextStar - clock);
            }
            break;

        case Step::approach:
            stride (true);
            if (done) hopToCone();
            break;

        case Step::flight:
            jump();
            if (done)
            {
                ++hits;
                if (in.hasAudio) unpackDrums();
                else
                {
                    begin (Step::strike, feet, 1. + .28 * random01());
                    activity (Activity::land);
                }
            }
            break;

        case Step::strike:
            activity (Activity::land);
            if (done)
            {
                side = 1 - side;
                hopToCone();
            }
            break;

        case Step::drumming:
            // Hold through breaks between notes. A full second of silence
            // packs the kit away and sends the pet to the opposite cone.
            if (silent >= 1.)
            {
                pose.drum = {};
                pose.accent = {};
                side = feet.x < (f.left + f.right) * .5f ? 1 : 0;
                hopToCone();
                pose.activity = Activity::jump;
                pose.phase = .75f;
            }
            else if (done && in.hasAudio)
            {
                side = 1 - side;
                hitDrum();
            }
            break;

        case Step::walkToNeedle:
            stride (false);
            if (done) hopOnNeedle();
            break;

        case Step::hopOnNeedle:
            // Ease onto the live contact, even if the needle swung while
            // airborne, and meet it exactly on the final frame.
            to = between (moveToward (to, needle), needle, ease (std::max (0.f, t * 4.f - 3.f)));
            jump();
            if (done)
            {
                begin (Step::ride, feet, 14.);
                lastBalanceBeat = 0;
                pose.cueStep = juce::roundToInt (4.f * in.needleTravel) - 2;
                activity (Activity::balance);
            }
            break;

        case Step::ride:
            feet = moveToward (feet, needle);
            // Read the current dial once per held cel. The bubble on the
            // pole never shakes with the fast needle ballistics.
            if ((int) age != lastBalanceBeat)
            {
                lastBalanceBeat = (int) age;
                pose.cueStep = juce::roundToInt (4.f * in.needleTravel) - 2;
            }
            activity (Activity::balance);
            if (done)
            {
                // Let go once. Following the moving tip during descent would
                // pull the feet sideways as the signal changes.
                const float sideOfDial = feet.x < area.getCentreX() ? -1.f : 1.f;
                const float away = std::max (std::abs (feet.x - area.getCentreX()), .18f * w);
                begin (Step::hopOffNeedle, f.ground (area.getCentreX() + sideOfDial * away), .85);
            }
            break;

        case Step::hopOffNeedle:
            feet = between (from, to, t * t);
            feet.y -= std::min (9.f * s, std::max (0.f, from.y - area.getY() - 40.f * s)) * (4.f * t * (1.f - t));
            activity (Activity::jump);
            if (done)
            {
                feet = to;
                needleDeadline = clock + 5.;
                wait (1.);
                activity (Activity::idle);
            }
            break;
    }
}

Point Landing::beatPosition() const
{
    // The kick hands a note to the selected speaker. Only the note leaves
    // the drum kit. Latch the dust cap at impact, ignoring later cone travel.
    const float t = std::floor (std::clamp ((float) age / .63f, 0.f, 1.f) * 9.f) / 9.f;
    const auto stick = feet + Vec (side ? 15.f : -15.f, side ? -24.f : -21.f) * (float) scaleNow;
    auto pt = between (stick, strokeTarget, t);
    pt.y -= 4.f * t * (1.f - t) * std::min (22.f * scaleNow, area.getHeight() * .14f);
    return area.getConstrainedPoint (pt.roundToInt());
}

Rect Landing::overlayBounds (int scale) const
{
    if (play.running()) return play.extent();
    const int s = std::clamp (scale, 1, 4);
    const auto box = [this, s] (Point p, int rx, int ry)
    {
        return area.getIntersection ({ p.x - rx * s, p.y - ry * s, (2 * rx + 1) * s, (2 * ry + 1) * s });
    };
    if (starVisible) return box (starPosition(), 16, 16);
    if (step == Step::drumming && age < 1.)
    {
        auto pulse = box (beatPosition(), 35, 35);
        if (age < .36 && (pose.accent[0] || pose.accent[1]))
            pulse = pulse.getUnion (box (feet.roundToInt(), 32, 42));
        return pulse;
    }
    if (showingCatch())
        return box (feet.roundToInt().translated (0, -50 * s), 65, 56);
    if (step == Step::strike) return box (feet.roundToInt(), 25, 10);
    return {};
}

void Landing::paintOverlay (juce::Graphics& g, int scale, const juce::Image& sprite) const
{
    const auto clip = overlayBounds (scale);
    if (clip.isEmpty()) return;
    juce::Graphics::ScopedSaveState scope (g);
    if (! g.reduceClipRegion (clip)) return;
    if (play.running()) { play.paint (g, sprite); return; }
    const int s = std::clamp (scale, 1, 4);
    const auto origin = starVisible ? starPosition() : feet.roundToInt();
    const auto dot = [&] (int x, int y, juce::uint32 colour)
    {
        g.setColour (juce::Colour (colour));
        g.fillRect (origin.x + x * s, origin.y + y * s, s, s);
    };
    constexpr juce::uint32 ink = 0xff160f26, gold = 0xffffdb47, white = 0xfff8f8f8;
    constexpr juce::uint32 blue = 0xff59fff0, pink = 0xffff5aa9;
    if (step == Step::drumming && age < 1.)
    {
        const auto centre = beatPosition();
        const int dx = (centre.x - origin.x) / s, dy = (centre.y - origin.y) / s;
        const auto colour = side ? pink : blue;
        const bool punch = pose.accent[(size_t) side];
        if (age < .63)
        {
            // Left and right have opposite stems, so colour is not the
            // only indication of the destination on monochrome skins.
            const int sign = side ? -1 : 1;
            constexpr const char* note[] = {
                ".....####.", ".....#CC#.", ".....#CCC#", ".....#C#C#",
                ".....#C#.#", ".....#C#..", "..####C#..", ".#ooCCC#..",
                "#oCCCCC#..", "#CCCCC#...", ".#####...." };
            for (int y = 0; y < 11; ++y)
                for (int x = 0; x < 10; ++x)
                {
                    const char ch = note[y][x];
                    if (ch != '.') dot (dx + (x - 5) * sign, dy + y - 5, ch == '#' ? ink : ch == 'o' ? white : colour);
                }
            if (punch) for (int i : {1, 2, 3}) dot (dx - sign * (5+i), dy + i + 1, gold);
        }
        else
        {
            const int wave = std::min (2, (int) ((age - .63) * 8.2));
            const int radius = (punch ? 13 : 9) + 7 * wave;
            constexpr float turn = juce::MathConstants<float>::pi / 8.f;
            for (int i = 0; i < 16; ++i)
            {
                const int x = dx + juce::roundToInt (radius * std::cos (i * turn));
                const int y = dy + juce::roundToInt (radius * std::sin (i * turn));
                for (int j : {-1, 1}) { dot (x + j, y, colour); dot (x, y + j, colour); }
                dot (x, y, i % 2 == 0 ? white : gold);
            }
            if (wave == 0)
                for (int i = -4; i <= 4; ++i) { dot (dx + i, dy, white); dot (dx, dy + i, white); }
        }
        if (! punch || age >= .36) return;
        // A held accent sends a pair of sound rings out of the struck
        // cymbal, independent of the much faster woofer excursion.
        const int d = pose.accent[0] ? -1 : 1;
        const int cy = d < 0 ? -21 : -24;
        for (int i = 0; i < 2; ++i)
        {
            const int x = d * (22 + i * 4);
            const auto colour = i == 0 ? gold : (d > 0 ? pink : blue);
            for (int j = -2 - i; j <= 2 + i; ++j) dot (x, cy + j, colour);
            for (int sign : {-1, 1}) dot (x - d, cy + sign * (3 + i), colour);
        }
    }
    else if (! starVisible && showingCatch())
    {
        #include "StarJar.h"
    }
    else if (starVisible)
    {
        constexpr const char* shape[] {
            "....#....", "...#o#...", "...#Y#...", "###YoY###", "#oYYYYYY#",
            ".#YYYYA#.", "..#YYA#..", ".#YA#YA#.", ".##...##."
        };
        const bool glint = std::fmod (clock, 2.) < 1.;
        // The tail follows the scroll direction even in a vertical plot.
        const int dx = scroll == 0 ? 1 : scroll == 1 ? -1 : 0;
        const int dy = scroll == 2 ? 1 : scroll == 3 ? -1 : 0;
        for (int i = 6; i < (glint ? 15 : 11); ++i)
        {
            dot (dx * i, dy * i, i < 9 ? gold : white);
            if ((i & 1) == 0) dot (dx * i + 2 * dy, dy * i + 2 * dx, pink);
        }
        for (int j = 0; j < 9; ++j)
            for (int i = 0; i < 9; ++i)
            {
                const auto c = shape[j][i];
                if (c == '.') continue;
                dot (i - 4, j - 4, c == '#' ? ink : c == 'o' ? white : c == 'A' ? 0xffe48021 : gold);
            }
        for (int d : { -1, 1 })
        {
            const int x = d * (glint ? 7 : 6), y = d * 5;
            dot (x, y, white);
            if (glint) { dot (x - 1, y, gold); dot (x + 1, y, gold); dot (x, y - 1, gold); dot (x, y + 1, gold); }
        }
    }
    else
    {
        for (int d : { -1, 1 })
        {
            const int x = d * 17;
            const auto tint = side == 0 ? blue : pink;
            dot (x, -1, tint);
            dot (x + d, -2, white);
            dot (x - 2 * d, 2, tint);
        }
    }
}
}
