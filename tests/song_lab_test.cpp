// Standalone C++17, no JUCE or external audio data required.
#include "source/analysis/SongLabDSP.h"
#include <iostream>
#include <cstdlib>
#include <string>
using namespace y2k::songlab;

static int checks = 0;
static void check (bool ok, const char* message)
{
    ++checks;
    if (! ok) { std::cerr << "FAIL: " << message << "\n"; std::exit (1); }
}
static void tone (Stream& s, double hz, double t, float l, float r)
{
    std::vector<float> a (257), b (257);
    int64_t len = (int64_t) std::llround (t*s.rate());
    for (int64_t pos = 0; pos < len; pos += 257)
    {
        const int n = (int) std::min<int64_t> (len-pos, 257);
        for (int k = 0; k < n; ++k)
        {
            const float z = (float) std::sin (2*3.14159265358979*hz*(pos+k)/s.rate());
            a[(size_t) k] = z*l;
            b[(size_t) k] = z*r;
        }
        s.push (a.data(), b.data(), n);
    }
}
static bool event (const Stream& s, Change c, double t)
{
    for (const auto& e : s.events()) if (e.type == c && std::abs (e.time-t) <= 0.101) return true;
    return false;
}
int main()
{
    for (const double fs : { 44100., 48000., 96000., 192000. })
    {
        Stream s (fs);
        tone (s, 60, 1.53, 0.5f, 0.5f);
        s.finish();
        auto a = s.describe (0, s.seconds());
        check (std::abs (a.length - 1.53) < 1e-5, "fractional tail");
        check (std::abs (a.rms + 9.03f) < .04f && std::abs (a.crest-3.01f) < .04f, "sine RMS / crest");
        check (a.share[0] > .98 && a.occupied > .98 && a.side < .0001, "centered low sine");
        check (s.frames().size() == 31 && s.frames()[19].time == .95, "sample-clock alignment");
        check (a.perSecond < 1, "steady low tone does not retrigger");
    }
    Stream a;
    tone (a, 60, 4, .5f, .5f);
    tone (a, 6500, 4, .5f, 0);
    tone (a, 60, 4, .5f, .5f);
    auto split = a.structure();
    check (split.size() == 3, "three contrasting sections");
    check (split[0].label != split[1].label && split[2].previous == 0, "A-B-A contour");
    check (event (a, Change::bassIn, 8) && event (a, Change::bassOut, 4), "bass changes located");
    const auto left = a.describe (4.2, 7.9);
    check (left.share[2] > .98 && left.pan < -.999 && std::abs (left.side-.5) < 1e-5, "left-only power");
    Stream b;
    tone (b, 900, 2, .2f, .2f);
    tone (b, 900, 2, .2f, -.2f);
    tone (b, 0, 2, 0, 0);
    tone (b, 900, 2, .2f, .2f);
    check (event (b, Change::opens, 2), "stereo opening");
    check (event (b, Change::hush, 4) && event (b, Change::breakIn, 6), "silence boundaries");
    check (b.describe (2, 4).side > .999, "anti-phase");
    check (! b.describe (4, 6).valid && b.describe (4, 6).spaces > .93, "no false silent fingerprint");
    check (b.describe (6.01, 7.95).occupied < .01, "no continuous bass on mid tone");
    for (int mode : { 0, 1, 2 })
    {
        Grid g;
        g.bars = 4;
        g.divisions = mode == 2 ? 3 : 2;
        g.swing = mode == 1 ? .64 : .50;
        Stream pulses;
        std::vector<float> pcm (48000*8);
        const int count = 16 * g.divisions;
        for (int i = 0; i < count; ++i)
            pcm[(size_t) std::llround ((g.step (i)*.5+.014)*48000)] = i%2 == 0 ? 1.f : .2f;
        pulses.push (pcm.data(), nullptr, (int) pcm.size());
        auto groove = pulses.measure (g, pulses.seconds());
        check (groove.count == count, "groove count");
        check (std::abs (groove.meanMs - 14) < .022 && groove.spreadMs < .022, "straight / swing / triplet alignment");
        check (groove.hits[1].level - groove.hits[0].level > 13, "accent readout");
        g.latencyMs = 14;
        check (std::abs (pulses.measure (g, pulses.seconds()).meanMs) < .022, "latency compensation");
    }
    for (const int rate : { 44100, 48000, 96000 })
    {
        Grid g;
        g.origin = .1;
        g.beats = 3;
        g.denominator = 8;
        Stream jitter (rate);
        std::vector<float> pcm ((size_t) (rate*3.1));
        for (int i=0; i<12; ++i)
        {
            const double t = .1 + .25*i + (i%2 == 0 ? -.013 : .017);
            pcm[(size_t) std::llround (t * rate)] = .45f;
        }
        jitter.push (pcm.data(), nullptr, (int) pcm.size());
        auto groove = jitter.measure (g, jitter.seconds());
        check (groove.count == 12 && std::abs (groove.start-.1) < 1e-6, "3/8 origin and count");
        check (std::abs (groove.meanMs - 2) < .025 && std::abs (groove.spreadMs - 15) < .025,
               "irregular vs constant late timing");
    }
    Stream bass;
    tone (bass, 70, .2, .8f, .8f);
    tone (bass, 0, .3, 0, 0);
    tone (bass, 70, .49, .8f, .8f);
    bass.finish();
    Grid grid;
    grid.bars = 1;
    auto beats = bass.measure (grid, .99);
    std::cout << "Bass gap: " << beats.cells[0].tailGap << " / duty: " << beats.cells[1].active << "\n";
    check (beats.cells[0].tailGap > .4 && beats.cells[1].active > .9, "per-beat air versus sustain");
    Stream bad (std::numeric_limits<double>::quiet_NaN());
    float x[3] = { std::numeric_limits<float>::infinity(), std::nanf (""), 0 };
    bad.push (x, nullptr, 3);
    bad.finish();
    check (! bad.describe (0, 1).valid && bad.frames().size() == 1, "non-finite input and tiny tail");
    check (bad.structure().size() == 1 && bad.events().empty(), "tiny file");
    std::cout << "Song Lab DSP: " << checks << " checks passed\n";
}
