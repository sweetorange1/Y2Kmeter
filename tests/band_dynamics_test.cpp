#include "source/analysis/BandDynamics.h"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using y2k::bands::BandDynamics;
namespace
{
int checks = 0;
void require (bool success, const char* what)
{
    if (!success) throw std::runtime_error (what);
    ++checks;
}
void nearValue (float actual, double expected, double tolerance, const char* what)
{
    if (std::abs (actual - expected) > tolerance)
        std::cerr << what << " measured " << actual << ", expected " << expected << "\n";
    require (std::abs (actual - expected) <= tolerance,what);
}
constexpr double pi = 3.14159265358979323846;
std::vector<float> tone (int sr, double hz)
{
    std::vector<float> x ((size_t)sr);
    for (int i=0;i<sr;++i) x[(size_t)i] = (float)(.5*std::sin (2.*pi*hz*i/sr));
    return x;
}
double edge (int rate, double hz, double fc, bool high)
{
    const double q = std::pow (std::tan(pi*hz/rate) / std::tan(pi*fc/rate),4.);
    return (high ? q : 1.)/(1.+q);
}
void measure (int rate, int hz, int band, int low=200, int high=2000)
{
    const auto x = tone(rate,hz);
    std::vector<float> opposite = x;
    for (auto& v : opposite) v *= -1.f;
    BandDynamics meter;
    meter.prepare (rate,low,high);
    meter.ingest (x.data(),opposite.data(),rate,rate,1.);
    auto y = meter.latest();
    const auto amplitude = band==0 ? edge(rate,hz,low,false) : band==2 ? edge(rate,hz,high,true)
                          : edge(rate,hz,low,true) * edge(rate,hz,high,false);
    const double expected = 20.*std::log10 (.5*amplitude/std::sqrt(2.));
    nearValue (y.fast[(size_t)band],expected,.004,"LR4 fast RMS opposite polarity");
    nearValue (y.slow[(size_t)band],expected,.004,"LR4 300 ms RMS opposite polarity");
    require (meter.size() == BandDynamics::historyHz,"one second of history");
    meter.prepare (rate,low,high);
    // Deliberately overlap snapshots. Every sample should enter the integrator once.
    for (int offset=0; offset<rate;)
    {
        const int end = std::min(rate,offset+731), start = std::max(0,offset-205);
        meter.ingest (x.data()+start,nullptr,end-start,end,end/(double)rate);
        offset = end;
    }
    nearValue (meter.latest().fast[(size_t)band],expected,.004,"mono, overlapping snapshots");
    require (meter.size()==200,"no sample duplicated across callbacks");
    std::fill (opposite.begin(),opposite.end(),0.f);
    meter.prepare (rate,low,high);
    meter.ingest (x.data(),opposite.data(),rate,rate,1.);
    nearValue (meter.latest().slow[(size_t)band],expected-3.0103,.004,"one channel silent");
}
void continuity()
{
    constexpr int rate = 48000;
    const auto x = tone(rate,800);
    BandDynamics m;
    m.prepare(rate,200,2000);
    m.ingest(x.data(),nullptr,rate,rate,1.);
    require (m.at(2).fast[1]==m.silence && m.at(3).fast[1]>m.silence,"20ms warmup");
    require (m.at(8).fast[0]==m.silence && m.at(9).fast[0]>m.silence,"50ms warmup");
    require (m.at(58).slow[1]==m.silence && m.at(59).slow[1]>m.silence,"300ms warmup");
    require (!m.ingest(nullptr,nullptr,0,rate,1.05) && m.size()==200,"no duplicate by frame rate");
    std::vector<float> zeros ((size_t)rate,0.f);
    m.ingest(zeros.data(),nullptr,rate,rate*2,2.);
    require (m.at(210).fast[1]<-90 && m.at(210).slow[1]>-20,"release times remain distinct");
    require (m.latest().fast[1]==m.silence && m.latest().slow[1]==m.silence,"silent tail");
    m.ingest(x.data(),nullptr,rate,rate*3,3.);
    require (m.ingest(nullptr,nullptr,0,rate*3,3.51) && m.size()==0,"stopped sample clock clears history");
    m.ingest(x.data(),nullptr,2400,rate*3+2400,3.56);
    require (m.size()==10,"resume from new input");
    m.ingest(x.data(),nullptr,2400,2400,3.61);
    require (m.size()==10,"rewound sample clock");
    m.ingest(x.data(),nullptr,4800,24000,3.8);
    require (m.size()==20,"history overrun starts new epoch");
    m.ingest(x.data(),nullptr,2400,26400,8.);
    require (m.size()==10,"wall clock interruption");
    m.prepare(rate,200,2000);
    zeros[0]=std::numeric_limits<float>::quiet_NaN();
    zeros[23]=std::numeric_limits<float>::infinity();
    m.ingest(zeros.data(),nullptr,rate,rate,1.);
    require (m.latest().fast[1]==m.silence,"nonfinite inputs");
    for (int i=1;i<=18;++i) m.ingest(x.data(),nullptr,rate,(i+1)*rate,i+1.);
    require (m.at(201).fast[1]==m.silence && m.at(m.size()-3200).fast[1]>-20.f,"bounded ring");
}
}
int main()
{
    try
    {
        for (int sr : {44100,48000,88200,96000,192000})
        {
            measure(sr,40,0);
            measure(sr,800,1);
            measure(sr,6000,2);
            measure(sr,200,0);
            measure(sr,2000,2);
            measure(sr,100,0,100,3500);
        }
        continuity();
        std::cout << checks << " band dynamics checks passed\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
