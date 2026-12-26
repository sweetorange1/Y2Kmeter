#include "source/analysis/MixLabAnalysis.h"
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

using namespace y2k::mix;
namespace
{
int checks = 0;
void expect (bool ok, const char* name)
{
    if (!ok) throw std::runtime_error (name);
    ++checks;
}
void nearValue (double got, double expected, double epsilon, const char* name)
{
    if (!(std::abs (got-expected) <= epsilon)) std::cerr << name << ": got " << got << ", expected " << expected << "\n";
    expect (std::abs (got-expected) <= epsilon, name);
}
struct Source
{
    explicit Source (int sr) : rate (sr), left ((size_t) sr*2), right (left.size()) {}
    int rate;
    std::vector<float> left,right;
    View v() const { return {left.data(),right.data(),(int) left.size(),(double) rate}; }
    float tone (double hz, int i) const { return (float) std::sin (2*pi*hz*i/rate); }
};
void frequencyChecks (int rate)
{
    Source src (rate);
    for (int i = 0; i < rate*2; ++i)
    {
        src.left[(size_t)i] = .5f * src.tone (1000.,i);
        src.right[(size_t)i] = -src.left[(size_t)i];
    }
    const int b = bandAt (1000.);
    const auto s = spectrum (src.v());
    nearValue (s.db[b], -9.0309, .05, "stereo power remains measurable when L = -R");
    expect (s.loss[b] > 100.f && s.width[b] > 99.99f, "opposite polarity loses all energy in mono");
    auto d = dynamics (src.v());
    nearValue (d.crest[0],3.0103,.09,"sinusoid crest factor");
    nearValue (d.rms[0],-9.0309,.01,"sinusoid RMS");
    expect (d.size() == 400,"200 Hz time base");
    for (auto& x : src.left) x *= .5f;
    src.right = src.left;
    auto quieter = spectrum (src.v());
    nearValue (quieter.loss[b], 0., .001,"centre mono loss");
    nearValue (quieter.width[b], 0., .001,"centre side power");
    auto gainDb = matchDb (-9.f,-15.0206f);
    nearValue (s.db[b]+gainDb[0], quieter.db[b]+gainDb[1], .015,"AB level compensation");
    expect (gainDb[1] == 0.f && matchDb (-144.f,-10.f)[1] == 0.f,"never boost or use invalid level");
    auto monoGains = matchDb (-15.0103f, -12.f, true, false);
    nearValue (monoGains[0]-monoGains[1],0.,.001,"mono duplicated to two speakers");
    auto overlap = compare (s,quieter);
    expect (overlap.strongestBand == b, "overlap identifies correct band");
    nearValue (overlap.seconds[b],2.,.001,"overlap duration");
    for (int i = 0; i < rate*2; ++i) src.left[(size_t)i] = .5f*src.tone (120.,i);
    src.right = src.left;
    expect (compare (s,spectrum (src.v())).seconds[b] < .06f,"separated frequencies");
    auto v = src.v().slice (1.5,2.);
    nearValue (v.duration(),.5,.0001,"bounded clip");
    expect (v.l == src.left.data() + rate * 3 / 2,"preserve start position");
}
void resonanceAndSolo()
{
    Source src (48000);
    for (int i=0; i<96000; ++i)
        src.left[(size_t)i] = .5f * src.tone (431.2,i) + .23f * src.tone (862.4,i);
    src.right = src.left;
    auto s = spectrum (src.v(),{},true);
    expect (s.peaks.size() >= 2,"detect narrow tones");
    nearValue (s.peaks[0].hz,431.2,.4,"sub-bin peak interpolation");
    nearValue (s.peaks[1].hz,862.4,.4,"harmonic interpolation");
    expect (s.peaks[1].harmonic == 2 && s.peaks[0].proportion > .95f,"harmonic relation and occupancy");
    auto levels = partials (s,s.peaks[0].hz);
    nearValue (levels[0]-levels[1],ampDb (.5/.23),.15,"measured partial ratio");
    expect (levels[2]==floorDb,"missing harmonic stays blank");
    for (auto mode : {Listen::solo, Listen::reject, Listen::harmonics})
    {
        Monitor filter (48000,{},mode,431.2f,20.f);
        double fundamental = 0., harmonic = 0.;
        for (int i=0; i<96000; ++i)
        {
            auto y = filter.step (src.left[(size_t)i]);
            if (i >= 48000) { fundamental += y * src.tone (431.2,i); harmonic += y * src.tone (862.4,i); }
        }
        expect ((std::abs (fundamental) > 5000.) == (mode != Listen::reject),"fundamental monitor");
        expect ((std::abs (harmonic) > 2000.) == (mode != Listen::solo),"harmonic monitor");
    }
    std::mt19937 rng (7);
    for (auto& x : src.left) x = std::uniform_real_distribution<float> (-.4f,.4f) (rng);
    src.right = src.left;
    expect (spectrum (src.v(),{},true).peaks.empty(),"noise has no persistent peak");
}
void events()
{
    Source a (48000), b (48000);
    for (int i=0;i<96000;++i)
    {
        double t = (i % 24000) / 48000.;
        a.left[(size_t)i] = t >= .2 && t < .4 ? (float) (.85*std::exp (-22.*(t-.2))*a.tone (75.,i)) : 0.f;
        b.left[(size_t)i] = (t>=.2 && t<.32 ? .02f : .45f)*b.tone (50.,i);
    }
    a.right = a.left; b.right = b.left;
    const auto d = dynamics (a.v());
    expect (d.hits[1].size() == 4,"kick count");
    expect (d.contrast[1] > 6.f && d.contrast[1] < 20.f,"transient / body contrast");
    auto rel = lowRelations (d, dynamics (b.v()));
    expect (rel.size()==4,"four recovery events");
    for (const auto& e : rel)
    {
        nearValue (e.recoveryMs,120.,15.,"recovery timing");
        expect (e.kickTailMs > 65 && e.overlapMs < e.kickTailMs,"separate tail and overlap length");
    }
    for (int i=0;i<96000;++i) b.left[(size_t)i] = .5f*b.tone (50.,i);
    b.right = b.left;
    expect (!lowRelations (d,dynamics (b.v())).front().hasDip,"no recovery fabricated on steady bass");
    expect (activeRange ({-144.f,-25.f,-15.f,-144.f},-60.f)==8.f,"active percentile range");
    expect (spectrum (a.v(),{},true,[]{return true;}).frames.empty(),"cancel spectrum");
    expect (dynamics (a.v(),{},[]{return true;}).ticks.empty(),"cancel dynamics");
    Source silence (44100);
    silence.left[1] = std::numeric_limits<float>::quiet_NaN();
    silence.right[3] = std::numeric_limits<float>::infinity();
    auto silent = spectrum (silence.v(),{},true);
    expect (silent.peaks.empty() && compare (silent,silent).strongestBand == -1,"silence and non-finite PCM");
    expect (dynamics (silence.v()).hits[0].empty(),"no events in silence");
}
}
int main()
{
    try
    {
        for (int sr : { 44100,48000,96000 }) frequencyChecks (sr);
        for (int i = 0; i<bandCount; ++i)
        {
            nearValue (xForHz (centreHz (i)),(i+.5)/bandCount,.00001,"graph centre");
            nearValue (hzForX (xForHz (centreHz (i))),centreHz (i),.001,"graph inverse");
        }
        resonanceAndSolo();
        events();
        std::cout << checks << " MixLab checks passed\n";
        return 0;
    }
    catch (const std::exception& error) { std::cerr << "FAIL " << error.what() << "\n"; return 1; }
}
