#include "source/ui/modules/VoiceLab.h"
#include "source/analysis/VoiceLabHarmony.h"
#include "source/analysis/music/KeyEstimator.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/LabRenderUtils.h"

namespace
{
using Type = ModuleType;
using R = juce::Rectangle<int>;
using S = juce::String;
using Col = juce::Colour;
using namespace y2k::voice;
using y2k::tr;
namespace Art = PinkXP::Craft;
using Series = std::deque<Frame>;
S pc (int n) { return y2k::harmonic::pitchClassName (n); }
S noteName (float m) { return m > 0 ? S (y2k::harmonic::midiToName (juce::roundToInt (m))) : S ("--"); }
S delta (float v) { return S (v >= 0.5f ? "+" : "") + S (juce::roundToInt (v)); }
S keyName (int k) { return k < 0 ? S ("--") : pc (k) + (k >= 12 ? "m" : ""); }
bool standalone() { return juce::JUCEApplicationBase::isStandaloneApp(); }

struct Take
{
    Series frames;
    juce::AudioBuffer<float> audio;
    double rate = 0, duration = 0, bpm = 0, bar = 4, firstBeat = 0;
    bool valid() const { return ! frames.empty(); }
};

struct Palette
{
    Col bg = PinkXP::content;
    Col ink = PinkXP::readableInkOn (bg);
    Col quiet = ink.withAlpha (0.72f);
    Col a = Art::readableAccentOn (y2k::lab::primaryAccent(), bg, 3.2f);
    Col b = Art::readableAccentOn (y2k::lab::secondaryAccent(), bg, 3.2f);
    Col c = Art::readableAccentOn (PinkXP::chartRamp[5], bg, 4.8f);
    bool key = PinkXP::isGreenScreenBackdrop();
    bool transparent = key || PinkXP::isTransparentBackdrop();
    explicit Palette (int style)
    {
        if (style == 1) b = Art::readableAccentOn (y2k::lab::secondaryAccent (true), bg, 3.2f);
        if (style == 2) std::swap (a, b);
    }
};
void text (juce::Graphics& g, R box, const S& label, Col col, float size = 12,
           int alignment = juce::Justification::centredLeft)
{
    if (box.getWidth() < 7 || box.getHeight() < 6 || label.isEmpty()) return;
    const auto shown = tr (label);
    auto font = PinkXP::getAxisFont (std::min (size, (float) box.getHeight() - 1));
    g.setColour (col);
    g.setFont (font);
    g.drawFittedText (shown, box, juce::Justification (alignment), 1, 0.65f);
}
void horizontal (juce::Graphics& g, R r, int y, bool major, Col c)
{
    Art::drawGridLine (g, (float) r.getX(), (float) y, (float) r.getRight(), (float) y, major, c);
}
void vertical (juce::Graphics& g, R r, int x, bool major, Col c)
{
    Art::drawGridLine (g, (float) x, (float) r.getY(), (float) x, (float) r.getBottom(), major, c);
}
void stroke (juce::Graphics& g, const juce::Path& line, Col c, float width)
{
    if (! line.isEmpty()) Art::drawStyledStroke (g, line, c, width);
}
struct Trace
{
    juce::Path path;
    bool linked = false;
    void point (float x, float y, bool valid)
    {
        if (valid)
        {
            if (linked) path.lineTo (x, y);
            else path.startNewSubPath (x, y);
        }
        linked = valid;
    }
};
struct VoiceActionBox { R r; int id; };
struct VoiceEventHit { int x; int which; double seconds; };
struct VoiceChordHit { R r; double start; };
enum Action { pinA = 1, pinB, playA, playB, clear, tap, half, normal, twice, hold };
} // namespace

struct VoiceLab::Impl
{
    explicit Impl (Type t) : type (t)
    {
        if (t == Type::chordTimeline)
        {
            harmony = std::make_unique<HarmonyEngine>();
            key = std::make_unique<y2k::music::KeyEstimator>();
        }
        else
        {
            voice = std::make_unique<VoiceEngine>();
            config.trackVibrato = t == Type::vibrato;
            config.trackFormants = t == Type::formants;
            if (config.trackVibrato) seconds = 4;
        }
    }
    const Type type;
    Settings config;
    std::unique_ptr<VoiceEngine> voice;
    std::unique_ptr<HarmonyEngine> harmony;
    std::unique_ptr<y2k::music::KeyEstimator> key;
    HarmonyTimeline timeline;
    Series frames;
    Take a, b;
    // Rolling RAM only, only in Vocal Pitch. One channel matches the detector input.
    std::vector<float> ring, mono;
    int write = 0, available = 0;
    int64_t samples = 0;
    double sr = 0, hostBpm = 0, bar = 4, anchor = 0, lastTap = -1;
    int tapIntervals = 0;
    double seconds = 8, bpm = 120, offsetMs = 0;
    int style = 0, target = 0, tonic = -1, speed = 1, bars = 4, channel = 0;
    int manualBar = 4, range = 12, vibratoSpan = 150, formantTop = 4000;
    float strength = 1, gate = 0.38f, width = 2.f;
    bool grid = true, events = true, level = true, useHost = true, holdChart = false, resume = false;
    bool overlay = true, showEnvelope = true, showKeys = true;
    R chart;
    juce::Point<int> mouse { -999, -999 };
    std::vector<VoiceActionBox> buttons;
    std::vector<VoiceEventHit> markers;
    std::vector<VoiceChordHit> editable;
    double shownDuration = 0, shownOffset = 0;
    S notice;
    double noticeUntil = 0;
    void message (const S& value)
    {
        notice = value;
        noticeUntil = juce::Time::getMillisecondCounterHiRes() + 2400;
    }
    double now() const { return sr > 0 ? (double) samples / sr : 0; }
    double multiplier() const { return speed == 0 ? 0.5 : speed == 2 ? 2.0 : 1.0; }

    void reset (double rate)
    {
        sr = rate; samples = write = available = 0;
        frames.clear();
        timeline.reset();
        if (voice) voice->prepare (sr);
        if (harmony)
        {
            harmony->prepare (sr);
            key->prepare (sr);
            key->reset();
            lastTap = -1;
            tapIntervals = 0;
            anchor = 0;
        }
        if (type == Type::vocalPitch) ring.resize ((size_t) std::ceil (sr * 16));
    }
    void process (const LabBlock& block)
    {
        if (holdChart) { resume = true; return; }
        if (block.count <= 0 || block.left == nullptr || ! std::isfinite (block.sampleRate)
            || block.sampleRate < 8000 || block.sampleRate > 384000) return;
        if (resume || block.reset || sr != block.sampleRate) { reset (block.sampleRate); resume = false; }
        mono.resize ((size_t) block.count);
        for (int i = 0; i < block.count; ++i)
        {
            const auto l = block.left[i], r = block.channels > 1 && block.right ? block.right[i] : l;
            const auto x = channel == 1 ? l : channel == 2 ? r : 0.5f * (l + r);
            mono[(size_t) i] = std::isfinite (x) ? x : 0.f;
            if (! ring.empty())
            {
                ring[(size_t) write] = mono[(size_t) i];
                if (++write == (int) ring.size()) write = 0;
                available = std::min (available + 1, (int) ring.size());
            }
        }
        const double start = now();
        samples += block.count;
        hostBpm = useHost && block.bpm > 0 && std::isfinite (block.bpm) && std::isfinite (block.ppq) ? block.bpm : 0;
        bar = hostBpm > 0 ? std::clamp (4.0 * block.numerator / std::max (1, block.denominator), 0.5, 64.) : manualBar;
        auto beatAt = [&] (double time)
        {
            return hostBpm > 0 ? block.ppq + (time - start) * hostBpm / 60. : time * bpm / 60.;
        };
        if (voice)
        {
            voice->push (mono.data(), block.count, config, [&] (Frame f)
            {
                f.beat = beatAt (f.time);
                frames.push_back (f);
            });
            while (! frames.empty() && frames.front().time < now() - 16.01) frames.pop_front();
        }
        if (harmony)
        {
            key->pushAudio (mono.data(), block.count);
            harmony->push (mono.data(), block.count, strength, gate, [&] (HarmonyPoint p)
            {
                p.beat = beatAt (p.time);
                timeline.add (p);
                const int k = key->hasKey() && key->confidence() >= 0.45f ? key->root() + (key->minor() ? 12 : 0) : -1;
                timeline.observeKey (k, p.time, p.beat);
            });
        }
    }
    Take snapshot (double duration) const
    {
        Take t;
        if (sr <= 0 || frames.empty()) return t;
        const int count = std::min (available, (int) std::round (duration * sr));
        if (count < sr * 0.2) return t;
        t.rate = sr;
        t.duration = count / sr;
        t.bar = bar;
        t.bpm = hostBpm;
        t.audio.setSize (1, count);
        auto* out = t.audio.getWritePointer (0);
        int index = (write + (int) ring.size() - count) % (int) ring.size();
        for (int i = 0; i < count; ++i)
        {
            out[i] = ring[(size_t) index];
            if (++index == (int) ring.size()) index = 0;
        }
        const double start = now() - t.duration;
        for (auto f : frames)
            if (f.time >= start)
            {
                f.time -= start;
                t.frames.push_back (f);
            }
        if (t.valid()) t.firstBeat = t.frames.front().beat - t.frames.front().time * hostBpm / 60.;
        return t;
    }
    double shift() const
    {
        if (! b.valid() || ! a.valid()) return 0;
        const double phase = useHost && std::abs (a.bpm - b.bpm) < 0.5 && a.bar == b.bar ?
            alignmentShift (a.firstBeat, b.firstBeat, b.bar, b.bpm) : 0;
        return phase + offsetMs * 0.001;
    }

    void header (juce::Graphics& g, R area, const Palette& p, const S& main, const S& detail, double quality)
    {
        if (area.isEmpty()) return;
        const int w = area.getWidth();
        if (w > 225)
        {
            const R led = area.removeFromRight (60).reduced (2, 0).withSizeKeepingCentre (56, 9);
            for (int k = 0; k < 8; ++k)
                Art::drawMeterCell (g, R (led.getX() + k * 7, led.getY(), 5, 9), k < 6 ? p.a : p.b,
                                   quality >= (k + 1) / 8.0);
        }
        auto data = area.removeFromLeft (w >= 215 ? std::min (area.getWidth() * 45 / 100, 176) : area.getWidth());
        text (g, data, main, p.a, std::min (27.f, area.getHeight() * .86f));
        if (area.getWidth() > 70)
        {
            const bool activeNotice = juce::Time::getMillisecondCounterHiRes() < noticeUntil;
            text (g, area.reduced (4, 0), activeNotice ? notice : detail, activeNotice ? p.b : p.ink, 13);
        }
    }
    void button (juce::Graphics& g, R rect, int id, const S& label, bool selected)
    {
        if (rect.getWidth() < 12 || rect.getHeight() < 11) return;
        buttons.push_back ({ rect, id });
        Art::drawTabButton (g, rect, selected, rect.contains (mouse), tr (label), rect.getWidth() < 60 ? 8.3f : 9.5f);
    }
    void controls (juce::Graphics& g, R area, bool playing)
    {
        const bool compactRow = area.getWidth() < 320;
        if (type == Type::vocalPitch)
        {
            int count = standalone() && area.getWidth() >= 185 ? 5 : 3;
            auto add = [&] (int id, S label, bool active)
            {
                button (g, area.removeFromLeft (area.getWidth() / count--).reduced (1, 0), id, label, active);
            };
            add (pinA, compactRow ? "A" : "Pin A", a.valid());
            add (pinB, compactRow ? "B" : "Pin B", b.valid());
            if (count == 3)
            {
                add (playA, compactRow ? ">A" : "Play A", playing);
                add (playB, compactRow ? ">B" : "Play B", playing);
            }
            add (clear, compactRow ? "X" : "Live input", ! a.valid() && ! b.valid());
        }
        else if (type == Type::chordTimeline)
        {
            const int w = area.getWidth() / 5;
            button (g, area.removeFromLeft (w).reduced (1, 0), tap, hostBpm > 0 ? "DAW" : "Tap 1", false);
            button (g, area.removeFromLeft (w).reduced (1, 0), half, "1/2", speed == 0);
            button (g, area.removeFromLeft (w).reduced (1, 0), normal, "1x", speed == 1);
            button (g, area.removeFromLeft (w).reduced (1, 0), twice, "2x", speed == 2);
            button (g, area.reduced (1, 0), hold, holdChart ? "Live input" : "Freeze trace", holdChart);
        }
        else button (g, area.removeFromRight (std::min (98, area.getWidth() / 2)), hold, holdChart ? "Live input" : "Freeze trace", holdChart);
    }
    void paintPitch (juce::Graphics&, R, R, R, const Palette&);
    void paintVoice (juce::Graphics&, R, R, R, const Palette&);
    void paintChords (juce::Graphics&, R, R, R, const Palette&);
};

VoiceLab::VoiceLab (ModuleType t, AnalyserHub& hub) : LabPanel (t, hub), impl (std::make_unique<Impl> (t))
{
    setControlPanelEnabled (true);
}
VoiceLab::~VoiceLab() = default;
void VoiceLab::processLab (const LabBlock& block) { impl->process (block); }

void VoiceLab::paintContent (juce::Graphics& g, R bounds)
{
    auto& v = *impl;
    const Palette p (v.style);
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (bounds);
    if (p.key) { g.setColour (PinkXP::chromaKeyGreen()); g.fillRect (bounds); }
    else if (! p.transparent) Art::drawPanelWell (g, bounds, p.bg, PinkXP::WellKind::canvas);
    v.buttons.clear(); v.markers.clear(); v.editable.clear(); v.chart = {};
    R area = bounds.reduced (bounds.getWidth() > 320 ? 8 : 4, 4);
    if (area.getWidth() < 44 || area.getHeight() < 22) return;
    const auto head = area.removeFromTop (std::clamp (area.getHeight() / 7, 16, 36));
    R foot;
    if (area.getHeight() > 54 && ! isMeterOnlyMode())
    {
        const bool narrow = v.type == Type::vibrato || v.type == Type::formants;
        R row = area.removeFromBottom (std::clamp (area.getHeight() / 8, 18, 25));
        v.controls (g, row, labPlaying());
        area.removeFromBottom (4);
        if (narrow) foot = row.withTrimmedRight (std::min (98, row.getWidth() / 2) + 5);
        else if (area.getHeight() > 68) foot = area.removeFromBottom (20);
    }
    if (area.getHeight() < 15)
    {
        text (g, head, v.frames.empty() ? getTitleText() : noteName (v.frames.back().midi), p.a);
        return;
    }
    area.reduce (0, 2);
    if (v.type == Type::vocalPitch) v.paintPitch (g, head, area, foot, p);
    else if (v.type == Type::chordTimeline) v.paintChords (g, head, area, foot, p);
    else v.paintVoice (g, head, area, foot, p);
}

void VoiceLab::Impl::paintPitch (juce::Graphics& g, R head, R area, R foot, const Palette& p)
{
    const bool pinnedB = b.valid(), pinnedA = a.valid(), dual = pinnedB && pinnedA;
    const auto& focus = pinnedB ? b.frames : pinnedA ? a.frames : frames;
    const auto& front = pinnedA ? a.frames : frames;
    const double duration = pinnedA ? a.duration : pinnedB ? b.duration : seconds;
    const double origin = pinnedA || pinnedB ? 0 : now() - duration;
    shownDuration = duration; shownOffset = shift();
    const auto& recent = focus.empty() ? Frame {} : focus.back();
    const auto stats = summarise (focus, origin, origin + duration);
    const float current = pinnedA || pinnedB ? stats.centre : recent.midi;
    const S label = target > 0 ? noteName ((float) target) + "   " + (current > 0 ? delta ((current - target) * 100) + " ct" : S ("--")) :
        current > 0 ? S (frequency (current, config.a4), 1) + " Hz" : tr ("Dry vocal input");
    const S source = dual ? S ("A / B") : pinnedA ? S ("A") : pinnedB ? S ("B") : tr ("Live input");
    header (g, head, p, source + "   " + noteName (current), label + "   " + S (duration, 1) + " s", recent.confidence);

    const R axis = area.removeFromLeft (area.getWidth() > 175 ? 32 : 0);
    chart = area;
    if (chart.isEmpty()) return;
    float low = 128, high = -1;
    auto bounds = [&] (const Series& data)
    {
        for (const auto& f : data) if (f.time >= origin && f.voiced())
        {
            low = std::min (low, f.midi); high = std::max (high, f.midi);
        }
    };
    if (! pinnedB || pinnedA) bounds (front);
    if (pinnedB) bounds (b.frames);
    if (target > 0) { low = std::min (low, (float) target); high = std::max (high, (float) target); }
    if (high < 0) low = high = 60;
    const int span = std::max (range, (int) std::ceil (high - low + 2));
    const int centre = juce::roundToInt ((low + high) / 2);
    low = (float) (centre - span / 2);
    auto y = [&] (float m) { return chart.getBottom() - 2.f - (m - low) * (chart.getHeight() - 4) / span; };
    auto x = [&] (double t) { return chart.getX() + (float) ((t - origin) / duration * (chart.getWidth() - 1)); };
    const int step = span * 12 > chart.getHeight() ? (span * 6 > chart.getHeight() ? 6 : 3) : 1;
    for (int i = 1; i < span; ++i)
    {
        const int m = (int) low + i;
        const int yy = juce::roundToInt (y ((float) m));
        if (grid) horizontal (g, chart, yy, m % 12 == 0, p.ink);
        if (m % step == 0)
            text (g, R (axis.getX(), yy - 6, std::max (0, axis.getWidth() - 3), 12), noteName ((float) m),
                  m == target ? p.a : p.quiet, 10, juce::Justification::centredRight);
    }
    if (grid)
        for (int i = 0; i < (int) std::ceil (duration); ++i)
            vertical (g, chart, juce::roundToInt (x (origin + i)), i % 2 == 0, p.ink);
    if (target > 0)
    {
        g.setColour (p.c.withAlpha (0.65f));
        const int yy = juce::roundToInt (y ((float) target));
        for (int i = chart.getX(); i < chart.getRight() - 3; i += 7) g.fillRect (i, yy, 4, 1);
    }
    auto draw = [&] (const Series& data, Col colour, int which, double offset)
    {
        Trace pitch, gain;
        float lastNote = 0;
        for (const auto& f : data)
        {
            if (f.time < origin) continue;
            const auto xx = x (f.time + offset);
            if (std::abs (f.midi - lastNote) > 2.f) pitch.linked = false;
            pitch.point (xx, y (f.midi), f.voiced());
            lastNote = f.midi;
            if (level) gain.point (xx, chart.getBottom() - std::clamp ((f.rms + 60.f) / 60.f, 0.f, 1.f) * chart.getHeight() * .22f, true);
            if (events && (f.sibilant || f.pop) && xx >= chart.getX() && xx <= chart.getRight())
            {
                const int ix = juce::roundToInt (xx);
                markers.push_back ({ ix, which, f.time - origin });
                const int top = chart.getY() + (which == 2 ? 15 : 0);
                text (g, R (ix - 6, top, 12, 13), f.sibilant ? "S" : "P", colour, 11, juce::Justification::centred);
                g.setColour (colour.withAlpha (0.50f)); g.fillRect (ix, top + 13, 1, 5);
            }
        }
        if (level) stroke (g, gain.path, colour.withAlpha (0.48f), 1.2f);
        stroke (g, pitch.path, colour, width);
    };
    {
        juce::Graphics::ScopedSaveState scoped (g);
        g.reduceClipRegion (chart);
        if (! pinnedB || pinnedA) draw (front, p.a, pinnedA ? 1 : 0, 0);
        if (pinnedB) draw (b.frames, p.b, 2, shownOffset);
    }
    S info;
    if (stats.valid)
    {
        info = tr ("Entry") + " " + delta (stats.attack) + " ct     " + tr ("Tail") + " "
               + delta (stats.tail) + " ct    " + delta (stats.tailDb) + " dB";
        if (dual)
        {
            const auto first = summarise (a.frames, 0, duration);
            if (first.valid)
                info = "A / B   " + tr ("Tail") + " " + delta (first.tail) + " / " + delta (stats.tail)
                     + " ct    " + tr ("Entry") + " " + delta ((float) ((stats.start + shownOffset - first.start) * 1000)) + " ms";
        }
        else if (events && foot.getWidth() > 355)
            info += "    S " + S (stats.sibilants) + "   P " + S (stats.pops);
    }
    else info = tr ("Pin the last phrase to compare takes");
    if (chart.contains (mouse))
    {
        const auto secondsAt = (mouse.x - chart.getX()) * duration / chart.getWidth();
        g.setColour (p.ink.withAlpha (0.52f)); g.fillRect (mouse.x, chart.getY(), 1, chart.getHeight());
        auto lookup = [&] (const Series& series, double t)
        {
            const auto it = std::lower_bound (series.begin(), series.end(), t, [] (const Frame& f, double at) { return f.time < at; });
            if (it == series.end() || ! it->voiced() || it->time - t > 0.02) return S ("--");
            return noteName (it->midi) + " " + S (it->hz, 1) + " Hz";
        };
        info = S (secondsAt, 2) + " s   ";
        if (! pinnedB || pinnedA) info += (pinnedA ? S ("A ") : S()) + lookup (front, origin + secondsAt);
        if (pinnedB) info += "   B " + lookup (b.frames, secondsAt - shownOffset);
    }
    text (g, foot, info, p.ink, 12);
}

void VoiceLab::Impl::paintVoice (juce::Graphics& g, R head, R area, R foot, const Palette& p)
{
    const bool vibrato = type == Type::vibrato;
    const Frame f = frames.empty() ? Frame {} : frames.back();
    if (vibrato)
    {
        header (g, head, p, f.vib.valid() ? S (f.vib.rate, 2) + " Hz" : S ("-- Hz"),
                f.vib.valid() ? S (juce::roundToInt (f.vib.depth)) + " ct  p-p  /  " + noteName (f.vib.centre) : tr ("Sustain a note"), f.vib.score);
    }
    else
    {
        auto value = [&] (int k) { return f.formant[k] > 0 ? S (juce::roundToInt (f.formant[k])) : S ("--"); };
        header (g, head, p, "F1  " + value (0), "F2  " + value (1) + "    F3  " + value (2) + " Hz", f.confidence);
    }
    R spectrum;
    if (! vibrato && showEnvelope && area.getWidth() > 292)
    {
        spectrum = area.removeFromRight (area.getWidth() / 4);
        area.removeFromRight (6);
    }
    const R axis = area.removeFromLeft (area.getWidth() > 154 ? 35 : 0);
    chart = area;
    auto y = [&] (float hz)
    {
        const float t = vibrato ? 0.5f + hz / (vibratoSpan * 2.f) : hz / formantTop;
        return chart.getBottom() - 1.f - t * (chart.getHeight() - 2);
    };
    auto x = [&] (double time) { return chart.getRight() - 1.f - (float) ((now() - time) / seconds * chart.getWidth()); };
    for (int k = 1; k < 8; ++k)
    {
        const auto hz = vibrato ? (k - 4) * vibratoSpan / 4.f : formantTop * k / 8.f;
        const int yy = juce::roundToInt (y (hz));
        if (grid)
        {
            horizontal (g, area, yy, k % 2 == 0, p.ink);
            if (! spectrum.isEmpty()) horizontal (g, spectrum, yy, k % 2 == 0, p.ink);
        }
        if ((k % 2 == 0 || area.getHeight() > 140) && (k == 4 || area.getHeight() > 55))
            text (g, R (axis.getX(), yy - 6, std::max (0, axis.getWidth() - 3), 12),
                  vibrato ? delta (hz) : S (juce::roundToInt (hz)), p.quiet, 10, juce::Justification::centredRight);
    }
    if (grid)
        for (int k = 1; k <= (int) seconds; ++k)
            vertical (g, chart, juce::roundToInt (x (now() - k)), k % 2 == 0, p.ink);

    std::array<Trace, 3> lines;
    const std::array<Col, 3> colours { p.a, p.b, p.c };
    float centre = 0;
    std::array<float, 45> notes {};
    int n = 0;
    for (auto it = frames.rbegin(); it != frames.rend() && n < 45; ++it)
        if (it->voiced()) notes[(size_t) n++] = it->midi;
    if (n)
    {
        auto median = notes.begin() + n / 2;
        std::nth_element (notes.begin(), median, notes.begin() + n);
        centre = *median;
    }
    if (f.vib.valid()) centre = f.vib.centre;
    {
        juce::Graphics::ScopedSaveState scoped (g);
        g.reduceClipRegion (chart);
        for (const auto& pt : frames)
        {
            if (pt.time < now() - seconds) continue;
            const float xx = x (pt.time);
            if (vibrato)
            {
                const float baseline = pt.vib.valid() ? pt.vib.centre : centre;
                const float dev = (pt.midi - baseline) * 100;
                lines[0].point (xx, y (dev), pt.voiced() && std::abs (dev) <= vibratoSpan);
                if (overlay)
                {
                    const bool within = pt.vib.valid() && pt.vib.depth < 2 * vibratoSpan;
                    lines[1].point (xx, y (pt.vib.depth / 2), within);
                    lines[2].point (xx, y (-pt.vib.depth / 2), within);
                }
            }
            else for (int k = 0; k < 3; ++k)
                lines[k].point (xx, y (pt.formant[k]), pt.formant[k] > 0 && pt.formant[k] < formantTop);
        }
        for (int k = 2; k >= 0; --k)
        {
            const bool guide = vibrato && k > 0;
            stroke (g, lines[k].path, guide ? p.b.withAlpha (0.58f) : colours[k], guide ? 1.f : width);
        }
    }
    if (! spectrum.isEmpty())
    {
        const auto& env = voice->formants();
        const float peak = *std::max_element (env.envelope.begin(), env.envelope.end());
        vertical (g, spectrum, spectrum.getX(), true, p.a);
        if (f.formant[0] > 0)
        {
            Trace curve;
            for (int k = 0; k <= Resonances::bins; ++k)
            {
                const float hz = env.topHz * k / Resonances::bins;
                if (hz >= formantTop) break;
                const float t = std::clamp (1.f + (env.envelope[k] - peak) / 50.f, 0.f, 1.f);
                curve.point (spectrum.getX() + 1.f + (spectrum.getWidth() - 4) * t, y (hz), true);
            }
            stroke (g, curve.path, p.a, width);
            for (int k = 0; k < 3; ++k)
                if (f.formant[k] > 0 && f.formant[k] < formantTop)
                {
                    const int yy = juce::roundToInt (y (f.formant[k]));
                    Art::drawMeterCell (g, R (spectrum.getX(), yy - 2, 5, 5), colours[k], true);
                    text (g, R (spectrum.getX() + 7, yy - 6, 22, 12), S ("F") + S (k + 1), colours[k], 10);
                }
        }
    }
    S info = vibrato ? tr ("Pitch deviation") + "   +/- " + S (vibratoSpan) + " ct" :
                f.hz > 520 ? tr ("High pitch, no reliable estimate") : tr ("Vowel envelope") + "   LPC   /   Hz";
    if (chart.contains (mouse))
    {
        const double ago = (double) (chart.getRight() - mouse.x) * seconds / chart.getWidth();
        g.setColour (p.ink.withAlpha (0.5f)); g.fillRect (mouse.x, chart.getY(), 1, chart.getHeight());
        const auto it = std::lower_bound (frames.begin(), frames.end(), now() - ago, [] (const Frame& pt, double at) { return pt.time < at; });
        if (it != frames.end() && it->time - (now() - ago) < 0.02)
        {
            info = "-" + S (ago, 2) + " s   ";
            if (vibrato) info += it->vib.valid() ? S (it->vib.rate, 2) + " Hz / " + S (it->vib.depth, 0) + " ct" : S ("--");
            else for (int i = 0; i < 3; ++i) info += "  F" + S (i + 1) + " " + (it->formant[i] > 0 ? S (it->formant[i], 0) : S ("--"));
        }
    }
    text (g, foot, info, p.quiet);
}

void VoiceLab::Impl::paintChords (juce::Graphics& g, R head, R area, R foot, const Palette& p)
{
    const double factor = multiplier();
    auto beatAt = [&] (double time, double ppq)
    {
        return factor * (hostBpm > 0 ? ppq : (time - anchor) * bpm / 60.);
    };
    const auto& points = timeline.points;
    const double end = points.empty() ? 0 : beatAt (points.back().time, points.back().beat);
    const double start = end - bar * bars;
    const double speedBpm = (hostBpm > 0 ? hostBpm : bpm) * factor;
    const auto& spans = timeline.spans;
    const auto title = spans.empty() || spans.back().name.empty() ? S ("--") : S (spans.back().name);
    const int detected = timeline.keys.empty() ? -1 : timeline.keys.back().key;
    const auto keyText = tonic >= 0 ? keyName (tonic) : keyName (detected) + "?";
    header (g, head, p, title, keyText + "   " + S (speedBpm, 1) + " BPM   " + (hostBpm > 0 ? S ("DAW") : tr ("Manual")),
            points.empty() ? 0 : points.back().confidence);
    R ruler = area.removeFromTop (area.getHeight() >= 65 ? 15 : 0);
    R keyLane = area.removeFromBottom (showKeys && area.getHeight() > 94 ? 19 : 0);
    R chordLane = area.removeFromTop (std::min (58, std::max (16, area.getHeight() * 43 / 100)));
    chart = area;
    auto x = [&] (double beat)
    {
        return ruler.getX() + (float) ((beat - start) / (end - start) * (ruler.getWidth() - 1));
    };
    auto y = [&] (float m) { return area.getBottom() - 3.f - (m - 21) * std::max (1, area.getHeight() - 6) / 40; };
    const double spacing = bar * bars > 32 ? bar : bar / std::max (1, juce::roundToInt (bar));
    for (double at = std::ceil (start / spacing) * spacing; at <= end + 1.e-6; at += spacing)
    {
        const bool major = std::abs (at / bar - std::round (at / bar)) < 0.001;
        const int xx = juce::roundToInt (x (at));
        if (grid)
        {
            vertical (g, area, xx, major, p.ink);
            vertical (g, chordLane, xx, major, p.ink);
        }
        if (major && at >= -0.001)
            text (g, R (xx + 2, ruler.getY(), 34, ruler.getHeight()).getIntersection (ruler),
                  S (1 + juce::roundToInt (at / bar)), p.quiet, 10);
        if (! ruler.isEmpty())
        {
            g.setColour (major ? p.a : p.quiet.withAlpha (.38f));
            g.fillRect (xx, ruler.getBottom() - (major ? 6 : 3), 1, major ? 6 : 3);
        }
    }
    S hovered;
    for (const auto& span : spans)
    {
        const auto first = beatAt (span.start, span.beat), last = beatAt (span.end, span.endBeat);
        if (last <= start) continue;
        const int x1 = std::max (chordLane.getX(), juce::roundToInt (x (first)));
        const int x2 = std::min (chordLane.getRight(), juce::roundToInt (x (last)));
        const R block (x1, chordLane.getY() + 1, std::max (0, x2 - x1 - 1), chordLane.getHeight() - 2);
        if (block.getWidth() < 2) continue;
        editable.push_back ({ block, span.start });
        const bool selected = block.contains (mouse);
        const auto colour = span.edited ? p.c : (span.root % 2 == 0 ? p.a : p.b);
        const auto fill = p.bg.interpolatedWith (colour, selected ? .40f : .17f);
        if (! span.name.empty() || selected)
        {
            if (! p.transparent) Art::drawReadoutCard (g, block, fill);
            g.setColour (colour); g.fillRect (block.withHeight (span.edited ? 4 : 2));
        }
        const S name = span.name.empty() ? S ("--") : S (span.name) + (span.edited ? "*" : "");
        const S duration = S (last - first, 1) + " q";
        const S degree (span.degree (tonic));
        if (block.getWidth() > 18)
        {
            R top = block.reduced (2, 1);
            if (block.getWidth() > 30 && block.getHeight() > 33)
            {
                R below = top.removeFromBottom (15);
                text (g, below, degree.isEmpty() ? duration : degree + " " + duration, p.ink, 10, juce::Justification::centred);
            }
            text (g, top, name, p.transparent ? p.ink : PinkXP::readableInkOn (fill), 16, juce::Justification::centred);
        }
        if (selected) hovered = name + "   " + degree + "    " + duration + "    " + tr ("Click to correct");
    }
    if (area.getHeight() > 6)
    {
        juce::Graphics::ScopedSaveState scoped (g);
        g.reduceClipRegion (area);
        for (int m : { 24, 36, 48, 60 })
        {
            const int yy = juce::roundToInt (y ((float) m));
            if (grid) horizontal (g, chart, yy, true, p.ink);
            if (area.getHeight() > 54)
                text (g, R (area.getX() + 1, std::clamp (yy - 6, area.getY(), area.getBottom() - 12), 30, 12),
                      noteName ((float) m), p.quiet, 10);
        }
        Trace bass;
        float previous = 0;
        for (const auto& pt : points)
        {
            const double beat = beatAt (pt.time, pt.beat);
            if (beat < start) continue;
            if (std::abs (previous - pt.bass) > 2.5f) bass.linked = false;
            bass.point (x (beat), y (pt.bass), pt.bass > 0);
            previous = pt.bass;
        }
        stroke (g, bass.path, p.b, width);
        if (chart.contains (mouse))
        {
            g.setColour (p.ink.withAlpha (0.56f)); g.fillRect (mouse.x, chart.getY(), 1, chart.getHeight());
            for (auto it = points.rbegin(); it != points.rend(); ++it)
                if (x (beatAt (it->time, it->beat)) <= mouse.x)
                {
                    hovered = tr ("Bass") + "   " + noteName (it->bass);
                    if (it->bass > 0) hovered += "   " + S (frequency (it->bass), 1) + " Hz   " + delta ((it->bass - std::round (it->bass)) * 100) + " ct";
                    break;
                }
        }
    }
    if (! keyLane.isEmpty())
    {
        for (size_t i = 0; i < timeline.keys.size(); ++i)
        {
            const auto& k = timeline.keys[i];
            const int left = std::max (keyLane.getX(), juce::roundToInt (x (beatAt (k.time, k.beat))));
            const int right = i + 1 < timeline.keys.size()
                ? juce::roundToInt (x (beatAt (timeline.keys[i + 1].time, timeline.keys[i + 1].beat))) : keyLane.getRight();
            if (right - left < 4) continue;
            g.setColour (p.a.withAlpha (.7f)); g.fillRect (left, keyLane.getY(), right - left - 2, 2);
            text (g, R (left + 2, keyLane.getY() + 1, right - left - 2, 17), keyName (k.key) + "?", p.a, 11);
        }
    }
    if (hovered.isEmpty()) hovered = tr ("Bass") + "   " + (points.empty() ? S ("--") : noteName (points.back().bass))
        + "      " + (tonic >= 0 ? tr ("Click to correct") : tr ("Set key for degrees"));
    text (g, foot, hovered, p.ink);
}

void VoiceLab::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    impl->mouse = e.getPosition();
    repaint();
}
void VoiceLab::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    impl->mouse = { -999, -999 };
    repaint();
}
void VoiceLab::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (isPanelChromePointerActive() || ! e.mods.isLeftButtonDown() || e.mods.isAltDown()) return;
    auto& v = *impl;
    const auto pos = e.getPosition();
    auto play = [&] (const Take& t, double from)
    {
        if (labPlaying()) { labStop(); return; }
        if (! t.valid()) { v.message (tr ("Pin a take first")); return; }
        const int i = std::clamp ((int) std::round (std::max (0., from) * t.rate), 0, t.audio.getNumSamples() - 1);
        juce::AudioBuffer<float> part (1, t.audio.getNumSamples() - i);
        part.copyFrom (0, 0, t.audio, 0, i, part.getNumSamples());
        if (! labPlay (part, t.rate)) v.message (tr ("Playback unavailable"));
    };
    for (auto btn : v.buttons) if (btn.r.contains (pos))
    {
        const int id = btn.id;
        if (labInspecting() && (id == pinA || id == pinB)) { v.message (tr ("Return to live input")); return; }
        if (id == clear)
        {
            labStop(); v.a = {}; v.b = {};
        }
        if (id == pinA || id == pinB)
        {
            const auto length = id == pinB && v.a.valid() ? v.a.duration : v.seconds;
            auto t = v.snapshot (length);
            if (! t.valid() || (id == pinB && v.a.valid() && t.duration + 0.002 < length))
            {
                v.message (tr ("Waiting for more audio")); return;
            }
            if (id == pinA) { v.a = std::move (t); v.b = {}; }
            else v.b = std::move (t);
            v.message (id == pinA ? tr ("Sing again, then pin B") : tr ("Take B pinned"));
        }
        if (id == playA) play (v.a, 0);
        if (id == playB) play (v.b, 0);
        if (id == hold) v.holdChart = ! v.holdChart;
        if (id == tap && v.hostBpm <= 0)
        {
            const double interval = v.now() - v.lastTap;
            if (v.lastTap >= 0 && interval >= 0.25 && interval <= 1.5)
            {
                ++v.tapIntervals;
                v.bpm = std::round (600. * v.tapIntervals / (v.now() - v.anchor)) * 0.1;
            }
            else
            {
                v.anchor = v.now();
                v.tapIntervals = 0;
            }
            v.lastTap = v.now();
            refreshControlPanel();
        }
        if (id >= half && id <= twice) { v.speed = id - half; refreshControlPanel(); }
        repaint(); return;
    }
    if (v.type == Type::vocalPitch && v.chart.contains (pos) && standalone())
    {
        int which = v.b.valid() ? 2 : v.a.valid() ? 1 : 0;
        double time = (pos.x - v.chart.getX()) * v.shownDuration / v.chart.getWidth();
        if (which == 2) time -= v.shownOffset;
        int distance = 7;
        for (const auto& marker : v.markers)
        {
            if (std::abs (marker.x - pos.x) >= distance) continue;
            distance = std::abs (marker.x - pos.x); time = marker.seconds; which = marker.which;
        }
        if (which == 0)
        {
            const auto t = v.snapshot (v.seconds);
            play (t, time - (v.seconds - t.duration) - .18);
        }
        else play (which == 1 ? v.a : v.b, time - .18);
        return;
    }
    for (const auto& hit : v.editable) if (hit.r.contains (pos))
    {
        juce::PopupMenu menu;
        constexpr const char* suffixes[] = { "", "m", "7", "maj7", "m7", "sus2", "sus4", "dim", "aug", "5" };
        menu.addItem (1, tr ("Restore detection"));
        menu.addItem (2, tr ("No chord"));
        menu.addSeparator();
        for (int root = 0; root < 12; ++root)
        {
            juce::PopupMenu choices;
            for (int k = 0; k < 10; ++k)
                choices.addItem (100 + root * 10 + k, pc (root) + suffixes[k]);
            menu.addSubMenu (pc (root), choices);
        }
        auto safe = juce::Component::SafePointer<VoiceLab> (this);
        const auto start = hit.start;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe, start] (int result)
        {
            if (safe == nullptr || result <= 0) return;
            for (auto& s : safe->impl->timeline.spans) if (s.start == start)
            {
                constexpr const char* names[] = { "", "m", "7", "maj7", "m7", "sus2", "sus4", "dim", "aug", "5" };
                if (result == 1) s.restore();
                else if (result == 2) s.correct (-1, "");
                else if (result >= 100 && result < 220) s.correct ((result - 100) / 10, names[result % 10]);
                safe->repaint(); break;
            }
        });
        return;
    }
}

void VoiceLab::buildParamDefs (std::vector<ParamDef>& d) const
{
    const auto type = impl->type;
    d.push_back (ParamDef::choice ("input", "Input channel", { "Mono sum", "Left", "Right" }).in ("Analysis"));
    if (type == Type::chordTimeline)
    {
        juce::StringArray keys { "Unconfirmed" };
        for (int k = 0; k < 24; ++k) keys.add (keyName (k));
        d.push_back (ParamDef::choice ("tonic", "Confirmed key", keys, "Confirm a tonic to show degrees. The lower lane keeps estimated key changes.").in ("Analysis"));
        d.push_back (ParamDef::slider ("strength", "Sensitivity", .4, 2.4, .05, "x").in ("Analysis"));
        d.push_back (ParamDef::slider ("gate", "Chord stability", .28, 1, .01).in ("Analysis"));
        d.push_back (ParamDef::toggle ("host", "Follow host tempo").in ("Beat grid"));
        d.push_back (ParamDef::slider ("bpm", "Manual tempo", 40, 240, .1, " BPM", "Tap once on the downbeat or tap successive beats to set tempo.").in ("Beat grid"));
        d.push_back (ParamDef::slider ("beats", "Quarters per bar", 1, 12, 1).in ("Beat grid"));
        d.push_back (ParamDef::choice ("speed", "Tempo factor", { "1/2", "1x", "2x" }).in ("Beat grid"));
        d.push_back (ParamDef::choice ("bars", "Measure count", { "2", "4", "8", "16" }).in ("Beat grid"));
        d.push_back (ParamDef::toggle ("keys", "Key change history", "A question mark marks an estimate. Mixed audio can be ambiguous.").in ("Display"));
    }
    else
    {
        auto pitch = [] (double v) { return v <= 0 ? tr ("Off") : noteName ((float) v); };
        if (type == Type::vocalPitch)
        {
            d.push_back (ParamDef::slider ("target", "Target note", 23, 96, 1, "", "Off shows relative motion without judging intonation.")
                          .format ([] (double v) { return v < 24 ? tr ("Off") : noteName ((float) v); }).in ("Analysis"));
            d.push_back (ParamDef::slider ("sib", "Sibilant threshold", -70, -6, 1, " dBFS").in ("Events"));
            d.push_back (ParamDef::slider ("pop", "Plosive threshold", -70, -6, 1, " dBFS").in ("Events"));
            d.push_back (ParamDef::toggle ("events", "Mark S and P", "S marks high-frequency bursts. P marks sudden bass bursts. Click to audition in standalone.").in ("Events"));
            d.push_back (ParamDef::slider ("offset", "Take B offset", -1500, 1500, 1, " ms", "Fine alignment after matching the host bar phase.").in ("Takes"));
            d.push_back (ParamDef::toggle ("host", "Align takes to host bar").in ("Takes"));
            d.push_back (ParamDef::slider ("range", "Minimum note span", 4, 48, 1, " st").in ("Display"));
            d.push_back (ParamDef::toggle ("level", "Level trace").in ("Display"));
        }
        d.push_back (ParamDef::slider ("low", "Lowest note", 24, 95, 1).format (pitch).in ("Analysis"));
        d.push_back (ParamDef::slider ("high", "Highest note", 25, 96, 1).format (pitch).in ("Analysis"));
        d.push_back (ParamDef::slider ("tune", "Concert A", 415, 466, .1, " Hz").in ("Analysis"));
        d.push_back (ParamDef::slider ("floor", "Voice gate", -85, -18, 1, " dBFS").in ("Analysis"));
        d.push_back (ParamDef::slider ("clarity", "Pitch clarity", .55, .98, .01).in ("Analysis"));
        if (type == Type::formants)
        {
            d.push_back (ParamDef::slider ("top", "Formant ceiling", 2500, 5000, 100, " Hz").in ("Display"));
            d.push_back (ParamDef::toggle ("envelope", "LPC envelope", "For sustained vowels. Estimates are suppressed above 520 Hz fundamental.").in ("Display"));
        }
        if (type == Type::vibrato)
        {
            d.push_back (ParamDef::slider ("extent", "Deviation range", 50, 400, 10, " ct").in ("Display"));
            d.push_back (ParamDef::toggle ("overlay", "Vibrato depth guides", "Width is peak-to-peak in cents, measured across at least three cycles.").in ("Display"));
        }
        d.push_back (ParamDef::slider ("seconds", "History length", 2, 16, 1, " s").in ("Display"));
    }
    d.push_back (ParamDef::choice ("style", "Trace colours", { "Theme", "Dual Accent", "Swap accents" }).in ("Display"));
    d.push_back (ParamDef::slider ("width", "Trace width", 1, 4, .25, " px").in ("Display"));
    d.push_back (ParamDef::toggle ("grid", "Reference grid").in ("Display"));
}

double VoiceLab::getParamValue (const juce::String& id) const
{
    const auto& v = *impl;
    const auto& s = v.config;
    if (id == "input") return v.channel;
    if (id == "tonic") return v.tonic + 1;
    if (id == "strength") return v.strength;
    if (id == "gate") return v.gate;
    if (id == "host") return v.useHost;
    if (id == "bpm") return v.bpm;
    if (id == "beats") return v.manualBar;
    if (id == "speed") return v.speed;
    if (id == "bars") return std::log2 (v.bars) - 1;
    if (id == "keys") return v.showKeys;
    if (id == "target") return v.target > 0 ? v.target : 23;
    if (id == "sib") return s.sibDb;
    if (id == "pop") return s.popDb;
    if (id == "events") return v.events;
    if (id == "offset") return v.offsetMs;
    if (id == "range") return v.range;
    if (id == "level") return v.level;
    if (id == "low") return s.minNote;
    if (id == "high") return s.maxNote;
    if (id == "tune") return s.a4;
    if (id == "floor") return s.floorDb;
    if (id == "clarity") return s.clarity;
    if (id == "top") return v.formantTop;
    if (id == "envelope") return v.showEnvelope;
    if (id == "extent") return v.vibratoSpan;
    if (id == "overlay") return v.overlay;
    if (id == "seconds") return v.seconds;
    if (id == "style") return v.style;
    if (id == "grid") return v.grid;
    if (id == "width") return v.width;
    return 0;
}

void VoiceLab::setParamValue (const juce::String& id, double value)
{
    if (! std::isfinite (value)) return;
    const int i = juce::roundToInt (std::clamp (value, -100000., 100000.));
    const bool on = value >= .5;
    const auto f = (float) value;
    auto& v = *impl;
    auto& s = v.config;
    if (id == "input")
    {
        const int ch = std::clamp (i, 0, 2);
        if (v.channel != ch) { v.channel = ch; v.resume = true; }
    }
    else if (id == "tonic") v.tonic = std::clamp (i, 0, 24) - 1;
    else if (id == "strength") v.strength = std::clamp (f, .4f, 2.4f);
    else if (id == "gate") v.gate = std::clamp (f, .28f, 1.f);
    else if (id == "host") v.useHost = on;
    else if (id == "bpm") v.bpm = std::clamp (value, 40., 240.);
    else if (id == "beats") v.manualBar = std::clamp (i, 1, 12);
    else if (id == "speed") v.speed = std::clamp (i, 0, 2);
    else if (id == "bars") v.bars = 2 << std::clamp (i, 0, 3);
    else if (id == "keys") v.showKeys = on;
    else if (id == "target") v.target = i < 24 ? 0 : std::min (96, i);
    else if (id == "sib") s.sibDb = std::clamp (f, -70.f, -6.f);
    else if (id == "pop") s.popDb = std::clamp (f, -70.f, -6.f);
    else if (id == "events") v.events = on;
    else if (id == "offset") v.offsetMs = std::clamp (value, -1500., 1500.);
    else if (id == "range") v.range = std::clamp (i, 4, 48);
    else if (id == "level") v.level = on;
    else if (id == "low") s.minNote = std::clamp (i, 24, s.maxNote - 1);
    else if (id == "high") s.maxNote = std::clamp (i, s.minNote + 1, 96);
    else if (id == "tune") s.a4 = std::clamp (f, 415.f, 466.f);
    else if (id == "floor") s.floorDb = std::clamp (f, -85.f, -18.f);
    else if (id == "clarity") s.clarity = std::clamp (f, .55f, .98f);
    else if (id == "top") v.formantTop = std::clamp (i, 2500, 5000);
    else if (id == "envelope") v.showEnvelope = on;
    else if (id == "extent") v.vibratoSpan = std::clamp (i, 50, 400);
    else if (id == "overlay") v.overlay = on;
    else if (id == "seconds") v.seconds = std::clamp (value, 2., 16.);
    else if (id == "style") v.style = std::clamp (i, 0, 2);
    else if (id == "grid") v.grid = on;
    else if (id == "width") v.width = std::clamp (f, 1.f, 4.f);
    repaint();
}
