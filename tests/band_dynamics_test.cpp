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
void pixelGrid()
{
    constexpr int left = 93;
    for (float scale : {.5f,.75f,1.f,1.1f,1.25f,1.5f,1.75f,2.f,2.25f,3.f,4.f})
        for (int width : {5,101,227,980,1753})
        {
            const y2k::bands::BarGrid grid (left,width,scale);
            const auto pixelWidth = grid.barWidth()*scale;
            const auto pitch = (grid.xAt(1)-grid.xAt(0))*scale;
            require (grid.count>=1 && pixelWidth>=.9999f && pitch>pixelWidth+.999f,"fixed positive bar and gap");
            require (grid.xAt(0)>=left-.001f && grid.xAt(grid.count-1)+grid.barWidth()<=left+width+.001f,
                     "columns stay inside the viewport");
            bool aligned = true;
            for (int i=0;i<grid.count;++i)
            {
                const float x = grid.xAt(i)*scale;
                aligned &= std::abs (x-std::round(x))<.001f && std::abs (x+pixelWidth-std::round(x+pixelWidth))<.001f;
                aligned &= std::abs ((grid.xAt(i+1)-grid.xAt(i))*scale-pitch)<.001f;
            }
            require (aligned,"constant integer device-pixel pitch and edges");
        }
}
double energy (float db)
{
    return db<=BandDynamics::silence ? 0. : std::pow (10.,db*.1);
}
void projection()
{
    constexpr int rate = 48000;
    constexpr int ticks = BandDynamics::historyHz;
    BandDynamics m;
    m.prepare (rate,200,2000);
    const auto tonal = tone (rate,800.);
    m.ingest (tonal.data(),nullptr,rate,rate,1.);
    m.ingest (tonal.data(),nullptr,rate,rate*2,2.);
    std::vector<BandDynamics::Reading> out (1001);
    const auto ref = m.latest();
    for (int frame=1;frame<=13;++frame)
    {
        const int end = rate*2+67*frame;
        m.ingest (tonal.data()+67*(frame-1),nullptr,67,end,end/(double)rate);
        m.project (out.data(),(int)out.size(),ticks);
        bool stable = true;
        for (const auto& value : out)
            for (size_t k=0;k<3;++k)
                stable &= std::abs(value.fast[k]-ref.fast[k])<.001f && std::abs(value.slow[k]-ref.slow[k])<.001f;
        require (stable,"steady tone stays constant on every sub-tick and column");
    }

    // Keep one transient well away from both boundaries, then advance the audio
    // by less than one history tick. No column split may gain or lose power.
    m.prepare (rate,200,2000);
    std::vector<float> pulse (rate,0.f);
    pulse[rate/4]=1.f;
    m.ingest (pulse.data(),nullptr,rate,rate,1.);
    double power=0., slowPower=0., moment=0.;
    for (int i=0;i<ticks;++i)
    {
        const auto point = m.at(i);
        const auto p = energy (point.fast[2]);
        power += p;
        slowPower += energy (point.slow[2]);
        moment += p*(i+.5);
    }
    require (power>0. && slowPower>0.,"impulse energy recorded");
    for (int frame=1;frame<=13;++frame)
    {
        const int end = rate+67*frame;
        m.ingest (pulse.data(),nullptr,67,end,end/(double)rate);
        for (int count : {1,19,137,200,1001})
        {
            m.project (out.data(),count,ticks);
            const auto width = ticks/(double)count;
            double sum=0., slowSum=0., projectedMoment=0.;
            for (int i=0;i<count;++i)
            {
                const auto p = energy (out[(size_t)i].fast[2])*width;
                sum += p;
                slowSum += energy (out[(size_t)i].slow[2])*width;
                projectedMoment += p*(i+.5)*width;
            }
            nearValue ((float)(sum/power),1.,.00001,"integrated fast energy invariant with zoom and phase");
            nearValue ((float)(slowSum/slowPower),1.,.00001,"integrated slow energy invariant with zoom and phase");
            if (count==ticks)
                nearValue ((float)(projectedMoment/sum),moment/power-67.*frame*ticks/rate,.0001,"sub-tick sample clock");
        }
    }
    m.ingest (nullptr,nullptr,0,rate+13*67,2.);
    m.project (out.data(),(int)out.size(),ticks);
    require (std::all_of (out.begin(),out.end(),[] (const auto& v) {
        return v.fast[2]==BandDynamics::silence && v.slow[2]==BandDynamics::silence;
    }),"stopped projection clears every bar and line");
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
        pixelGrid();
        projection();
        std::cout << checks << " band dynamics checks passed\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
