#pragma once
#include "source/analysis/AnalyserHub.h"
#include <deque>
#include <numeric>

// The same meter backs file and live measurements. Fixed 100 ms sample-clock
// blocks keep the short-term distribution independent of DAW buffer sizes.
class ProgramScan final
{
public:
    struct Point {
        double end=0;
        float peak=0,m=-144,s=-144,tp=-144;
        int64_t peakIndex=-1;
        int overCount=0;
    };
    explicit ProgramScan(double sr,int ch):rate(sr),channels(ch),hop(std::max(1,(int)std::lround(sr/10))) {
        meter.prepare(sr,hop); meter.setAutoReset(false);
    }
    void push(const float* left,const float* right,int count,bool rolling) {
        while (count>0) {
            const int n=std::min(count,hop-used);
            meter.pushStereo(left,right,n,channels);
            for(int i=0;i<n;++i) {
                const float a=std::max(std::abs(left[i]),std::abs(right[i]));
                if(!std::isfinite(a)) continue;
                current.peak=std::max(a,current.peak);
                if(a>=1.f) {
                    if(!inOver) { ++current.overCount; ++overs; lastOver=samples+i; if(events.size()==4096)events.pop_front(); events.push_back(lastOver);}
                    ++overSamples;
                }
                inOver=a>=1.f;
            }
            left+=n;right+=n;count-=n;used+=n;samples+=n;
            if(used!=hop) continue;
            used=0;
            read=meter.getSnapshot();
            current.end=seconds(); current.m=read.lufsM;
            current.s=samples>=3*hop*10?read.lufsS:-144.f;
            current.tp=std::max(read.truePeakL,read.truePeakR);
            current.peakIndex=read.blockPeakIndex;
            points.push_back(current); current={};
            const auto limit=rolling?320u:108000u;
            if(points.size()>limit) points.pop_front();
            if (samples%(hop*10)==0 && samples>=30*hop && read.lufsS>=-70) {
                const auto x=std::clamp((int)std::lround((read.lufsS+70)*10),0,1000);
                ++hist[(size_t)x]; ++valid; sum+=std::pow(10.0,read.lufsS*.1);
                if (valid>=10) lra=range();
            }
        }
    }
    void finish() {
        // The interpolator has five samples of delay. Flush its tail separately
        // so zero padding cannot create a new program loudness block.
        meter.flushSnapshot(); read=meter.getSnapshot();
        float pad[12]={}; meter.pushStereo(pad,pad,12,channels);meter.flushSnapshot();
        const auto tail=meter.getSnapshot();
        if(tail.maxTruePeak>read.maxTruePeak) {
            read.maxTruePeak=tail.maxTruePeak;
            read.maxPeakTime=std::min(seconds(),tail.maxPeakTime);
        }
        if(used>0) {
            current.end=seconds(); current.tp=std::max(read.truePeakL,read.truePeakR);
            current.peakIndex=read.blockPeakIndex;
            current.m=read.lufsM;current.s=seconds()>=3?read.lufsS:-144.f;
            points.push_back(current);current={};used=0;
        }
        if (!points.empty() && std::max(tail.truePeakL,tail.truePeakR)>points.back().tp) {
            points.back().tp=std::max(tail.truePeakL,tail.truePeakR);
            points.back().peakIndex=std::min(samples-1,tail.blockPeakIndex);
        }
    }
    // The review controls and readout must refer to the same visible interval.
    struct Region { float tp=-144; int64_t peakIndex=-1, overs=0; };
    Region region(double lo,double hi) const {
        Region result;
        for (const auto& p:points) {
            if (p.end<=lo+1.e-7 || p.end>hi+1.e-7) continue;
            result.overs+=p.overCount;
            if (p.tp>result.tp && p.peakIndex>=0 && p.peakIndex/rate>=lo-1.e-7) {
                result.tp=p.tp; result.peakIndex=p.peakIndex;
            }
        }
        return result;
    }
    double seconds() const { return samples/rate; }
    LoudnessMeter::Snapshot read;
    std::deque<Point> points;
    std::deque<int64_t> events;
    const double rate;
    const int channels,hop;
    int64_t samples=0,overs=0,overSamples=0,lastOver=-1;
    double lra=-1;
private:
    double range() const {
        const int lo=std::clamp((int)std::ceil((10*std::log10(sum/valid)+50)*10),0,1000);
        const int n=std::accumulate(hist.begin()+lo,hist.end(),0);
        auto quantile=[&](double f) {
            int count=0;
            for(int i=lo;i<=1000;++i)
                if((count+=hist[(size_t)i])>=std::ceil(f*n)) return i;
            return 1000;
        };
        return n>1?(quantile(.95)-quantile(.10))*.1:-1;
    }
    LoudnessMeter meter;
    Point current;
    bool inOver=false;
    int used=0,valid=0;
    double sum=0;
    std::array<int,1001> hist{};
};
