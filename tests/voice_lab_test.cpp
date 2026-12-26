// Standalone C++17. Link source/analysis/music/RealFft.cpp.
#include "source/analysis/VoiceLabHarmony.h"
#include <iostream>
#include <random>

using namespace y2k::voice;
static int failures = 0;
static void check (bool ok, const char* name)
{
    std::cout << (ok ? "[pass] " : "[FAIL] ") << name << '\n';
    failures += ! ok;
}
template <class Signal>
static std::vector<Frame> track (int sr, double duration, Signal signal, Settings cfg = {})
{
    VoiceEngine engine;
    engine.prepare (sr);
    std::vector<Frame> out;
    std::vector<float> buf ((size_t) std::round (sr * duration));
    for (size_t i = 0; i < buf.size(); ++i) buf[i] = (float) signal ((double) i / sr);
    for (int i = 0; i < (int) buf.size(); i += 413)
        engine.push (buf.data() + i, std::min (413, (int) buf.size() - i), cfg,
                     [&] (const Frame& f) { out.push_back (f); });
    return out;
}
int main()
{
    for (int sr : { 44100, 48000, 96000, 192000 })
    {
        auto frames = track (sr, 0.45, [] (double t) { return 0.25 * std::sin (2 * pi * 82.40689 * t); });
        check (frames.size() == 45 && std::abs (frames.back().midi - 40) < 0.035f, "low E2 within 3.5 cents across sample rates");
    }
    Settings s;
    double worst = 0;
    for (int midi : { 36, 45, 57, 69, 73, 82, 90, 95, 96 })
    {
        const auto hz = frequency ((float) midi);
        const auto tone = track (44100, 0.22, [=] (double t) { return 0.35 * std::sin (2 * pi * hz * t); });
        const double error = std::abs (tone.back().midi - midi) * 100.;
        std::cout << "MIDI " << midi << " pitch error " << error << " ct\n";
        worst = std::max (worst, error);
    }
    check (worst < 5., "C2-C7 synthetic pitch probes within five cents");
    s.a4 = 442;
    auto high = track (48000, 0.4, [] (double t) { return 0.25 * std::sin (2 * pi * 442 * t); }, s);
    check (std::abs (high.back().midi - 69) < 0.035, "user A4 calibration");
    s.minNote = 48;
    auto low = track (48000, 0.4, [] (double t) { return 0.25 * std::sin (2 * pi * 82.407 * t); }, s);
    check (! low.back().voiced(), "out-of-range voice is not moved up an octave");
    s = {};
    s.trackVibrato = true;
    double phase = 0;
    auto held = track (48000, 1.8, [&] (double t)
    {
        phase += 2 * pi * 220 * std::exp2 (0.04 * std::sin (2 * pi * 5.7 * t)) / 48000;
        return 0.25 * std::sin (phase);
    }, s);
    auto result = held.back().vib;
    std::cout << "Vibrato " << result.rate << " Hz, " << result.depth << " cents p-p\n";
    check (std::abs (result.rate - 5.7) < 0.12 && std::abs (result.depth - 96) < 10, "vibrato rate and peak-to-peak width");
    phase = 0;
    auto slide = track (48000, 1.6, [&] (double t)
    {
        phase += 2 * pi * 220 * std::exp2 (t * 0.45) / 48000;
        return 0.15 * std::sin (phase);
    }, s);
    auto phrase = summarise (slide, 0, 1.6);
    check (phrase.valid && phrase.attack > 35 && phrase.tail > 35 && ! slide.back().vib.valid(), "continuous slide is not vibrato");
    check (slide.back().midi - slide[10].midi > 7.5, "continuous notes cross semitone boundaries");
    phase = 0;
    auto release = track (48000, 1.0, [&] (double t)
    {
        phase += 2 * pi * 220 * std::exp2 (-std::max (0., t - 0.7)) / 48000;
        return 0.3 * std::sin (phase) * (1.0 - 3.0 * std::max (0., t - 0.7));
    });
    auto tail = summarise (release, 0, 1);
    check (tail.valid && tail.tail < -90 && tail.tailDb < -4, "tail drift and level independently measured");
    std::mt19937 rng (2002);
    std::normal_distribution<float> noise (0.f, 0.1f);
    auto hiss = track (48000, 1, [&] (double t) { return t < 0.65 ? noise (rng) : 0.f; }, s);
    check (std::none_of (hiss.begin(), hiss.end(), [] (const Frame& f) { return f.voiced(); }), "unvoiced gaps stay empty");
    auto edges = track (48000, 1, [] (double t)
    {
        return (t >= 0.2 && t < 0.3) ? 0.32 * std::sin (2 * pi * 7200 * t) :
               (t >= 0.6 && t < 0.68) ? 0.48 * std::sin (2 * pi * 60 * t) : 0.;
    });
    auto markers = summarise (edges, 0, 1);
    check (markers.sibilants == 1 && markers.pops == 1, "sibilance and LF burst event debounce");
    // Vowel-like source with three known resonant filters after a pulse train.
    std::array<double, 3> freq { 560, 1500, 2670 }, y1 {}, y2 {};
    int sample = 0;
    s = {};
    s.trackFormants = true;
    auto vowel = track (48000, 0.8, [&] (double)
    {
        double v = (sample++ % 400 == 0) ? 0.00003 : 0;
        const double pole = std::exp (-pi * 95 / 48000);
        for (int i = 0; i < 3; ++i)
        {
            v += 2 * pole * std::cos (2 * pi * freq[i] / 48000) * y1[i] - pole * pole * y2[i];
            y2[i] = y1[i]; y1[i] = v;
        }
        return v;
    }, s);
    const auto form = vowel.back().formant;
    std::cout << "Formants " << form[0] << " " << form[1] << " " << form[2] << " Hz\n";
    check (std::abs (form[0] - 560) < 100 && std::abs (form[1] - 1500) < 120 && std::abs (form[2] - 2670) < 140,
           "three LPC peaks on synthetic voiced vowel");
    HarmonyEngine harmonic;
    harmonic.prepare (48000);
    std::vector<float> pcm (48000);
    for (int i = 0; i < 48000; ++i)
        for (int midi : { 48, 52, 55 })
            pcm[i] += 0.16f * (float) std::sin (2 * pi * frequency ((float) midi) * i / 48000);
    HarmonyTimeline h;
    harmonic.push (pcm.data(), (int) pcm.size(), 1, 0.38f, [&] (HarmonyPoint p) { p.beat = p.time * 2; h.add (p); });
    check (! h.spans.empty() && h.spans.back().name == "C" && std::abs (h.points.back().bass - 48) < 0.4, "C major with measured C3 bass");
    for (int third : { 0, 3 })
    {
        h.reset();
        harmonic.prepare (48000);
        std::fill (pcm.begin(), pcm.end(), 0.f);
        for (int i = 0; i < 48000; ++i)
            for (int interval : { 0, 7, third })
                pcm[i] += 0.16f * (float) std::sin (2 * pi * frequency ((float) (48 + interval)) * i / 48000);
        harmonic.push (pcm.data(), (int) pcm.size(), 1, 0.38f, [&] (HarmonyPoint p) { p.beat = p.time * 2; h.add (p); });
        check (! h.spans.empty() && h.spans.back().name == (third == 0 ? "C5" : "Cm"),
               third == 0 ? "no invented third in a power chord" : "close minor third");
    }
    h.reset();
    harmonic.prepare (48000);
    double bassPhase = 0.;
    for (int i = 0; i < 48000; ++i)
    {
        bassPhase += 2 * pi * frequency (38.f + 4.f * i / 48000) / 48000;
        pcm[i] = 0.18f * (float) std::sin (bassPhase);
    }
    harmonic.push (pcm.data(), (int) pcm.size(), 1, 0.38f, [&] (HarmonyPoint p) { p.beat = p.time * 2; h.add (p); });
    check (h.points.size() > 8 && h.points.front().bass > 37 && h.points.front().bass < 39 &&
           h.points.back().bass > 41 && h.points.back().chord.empty(), "bass glissando remains a separate nonchord trajectory");
    h.reset();
    for (int i = 0; i < 60; ++i)
    {
        const bool second = i >= 30;
        h.add ({ i * 0.1, i * 0.2, second ? 7 : 0, 42, 1, second ? "G7" : "C" });
        h.observeKey (second ? 7 : 0, i * 0.1, i * 0.2);
    }
    check (h.spans.size() == 2 && std::abs (h.spans.front().endBeat - 6) < 0.01, "harmony span stores first detected onset and duration");
    check (h.keys.size() == 2 && h.keys.back().key == 7, "key history excludes transient changes");
    auto& span = h.spans.back();
    check (span.degree (-1).empty() && span.degree (0) == "V7", "Roman degree only follows confirmed key");
    span.correct (2, "m7");
    check (span.degree (0) == "ii7", "manual correction changes harmonic function");
    span.restore();
    check (span.name == "G7" && ! span.edited, "revert manual chord");
    check (std::abs (alignmentShift (1.25, 9.5, 4, 120) - 0.125) < 1.e-6, "A/B preserves phase relative to bar");
    return failures == 0 ? 0 : 1;
}
