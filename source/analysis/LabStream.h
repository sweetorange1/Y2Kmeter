#pragma once
#include <JuceHeader.h>
#include <deque>
#include <atomic>
#include <algorithm>
#include <cstdint>
#include <cmath>

// One producer (the active analysis input), one message-thread consumer.
// Memory is allocated when the first instrument is attached. Audio never
// blocks, allocates, calls into a component, or modifies the review cursor.
class LabStream
{
public:
    struct Block {
        int64_t start=0;
        int count=0, channels=2;
        double sampleRate=0, bpm=0, ppq=0;
        int numerator=4, denominator=4;
        unsigned generation=0;
        bool playing=false;
    };
    static constexpr int packet=1024, capacity=512;
    struct Slot { Block info; float data[2][packet]; };
    void attach(bool timeline) {
        if (!fifo) fifo.reset(new Slot[capacity]);
        if (users++==0) { ++generation; active.store(true,std::memory_order_release); }
        if (timeline) ++timelines;
    }
    void detach(bool timeline) {
        if (timeline && --timelines==0) { seek(-1); trim(); }
        if (--users==0) {
            active.store(false,std::memory_order_release);
            clear();
            consumed.store(published.load(std::memory_order_acquire),std::memory_order_release);
        }
    }
    void split() noexcept { ++generation; }
    // Producer only. PPQ is in quarter notes, including under compound meters.
    void clock(double bpm,double ppq,int n,int d,bool playing,bool hasPpq=true) noexcept {
        const bool sync=playing && hasPpq && bpm>0 && std::isfinite(ppq) && std::isfinite(bpm);
        if (sync) {
            if (haveEndPpq && std::abs(pos.ppq-ppq)>0.1) split();
            pos.bpm=bpm; pos.ppq=ppq; haveEndPpq=true;
        } else {
            // Preserve the last playing endpoint across pause, but never interpret
            // a missing PPQ as a seek to beat zero or advance phase during pause.
            if (playing) haveEndPpq=false;
            pos.bpm=0;
        }
        pos.numerator=n>0?n:4; pos.denominator=d>0?d:4; pos.playing=sync;
    }
    void push(const float* l,const float* r,int n,int ch,double rate) noexcept {
        if (!active.load(std::memory_order_acquire) || rate<1000 || !std::isfinite(rate)) return;
        const auto gen=generation.load(std::memory_order_relaxed);
        if (pos.generation!=gen || pos.sampleRate!=rate || pos.channels!=ch) pos.start=0;
        pos.generation=gen; pos.sampleRate=rate; pos.channels=ch;
        auto w=published.load(std::memory_order_relaxed);
        for (int k=0;k<n;) {
            if (w-consumed.load(std::memory_order_acquire)>=capacity) {
                pos.start+=n-k; pos.ppq+=(n-k)*pos.bpm/(60*rate); break;
            }
            Slot& s=fifo[w%capacity]; const int m=std::min(packet,n-k);
            s.info=pos; s.info.count=m;
            for (int i=0;i<m;++i) {
                s.data[0][i]=std::isfinite(l[k+i])?l[k+i]:0;
                s.data[1][i]=std::isfinite(r[k+i])?r[k+i]:0;
            }
            k+=m; pos.start+=m; pos.ppq+=m*pos.bpm/(60*rate);
            published.store(++w,std::memory_order_release);
        }
    }
    // Below here all reads/writes are on the message thread.
    void pump() {
        if (users==0) return;
        auto i=consumed.load(std::memory_order_relaxed);
        const auto end=published.load(std::memory_order_acquire);
        for (;i<end;++i) {
            const Slot& s=fifo[i%capacity]; const auto& b=s.info;
            if (b.generation!=generation.load(std::memory_order_relaxed)) continue;
            if (b.start!=head || b.generation!=lastGeneration || b.sampleRate!=rate || b.channels!=channels) {
                clear(); lastGeneration=b.generation; rate=b.sampleRate; channels=b.channels;
            }
            metas.push_back(b);
            for (int i=0;i<b.count;) {
                const int offset=(int)((b.start+i)%packet);
                if (offset==0 || audio.empty()) audio.emplace_back();
                const int take=std::min(packet-offset,b.count-i);
                for(int c=0;c<2;++c) std::copy_n(s.data[c]+i,take,audio.back()[c].data()+offset);
                i+=take;
            }
            head=b.start+b.count;
            trim();
        }
        consumed.store(i,std::memory_order_release);
        if (!metas.empty() && lastGeneration!=generation.load(std::memory_order_relaxed)) clear();
    }
    void seek(int64_t index) {
        cursor=index<0||metas.empty()?-1:std::clamp(index,oldest()+1,head);
    }
    int64_t oldest() const { return metas.empty()?head:metas.front().start; }
    bool reviewing() const {return cursor>=0;}
    int64_t endSample() const {return reviewing()?cursor:head;}
    Block at(int64_t index) const {
        auto it=std::lower_bound(metas.begin(),metas.end(),index,[](const Block& b,int64_t i){return b.start+b.count<=i;});
        if(it==metas.end() || index<it->start) return {};
        auto b=*it;
        b.ppq+=(index-b.start)*b.bpm/(60*b.sampleRate);
        b.count-=static_cast<int>(index-b.start); b.start=index;
        return b;
    }
    // Zero-pad outside the retained range. Historical windows end at 'end'.
    void copy(float* l,float* r,int64_t end,int count) const {
        if (count<=0) return;
        for (int c=0;c<2;++c) {
            auto* dst=c?r:l; if(!dst) continue;
            const int64_t a=std::max(oldest(),end-count),z=std::min(head,end);
            if(z-a<count) std::fill_n(dst,count,0.0f);
            for(auto p=a;p<z;) {
                const int offset=(int)(p%packet);
                const int n=(int)std::min<int64_t>(packet-offset,z-p);
                std::copy_n(audio[(size_t)(p/packet-oldest()/packet)][c].data()+offset,n,dst+(p-(end-count)));
                p+=n;
            }
        }
    }
    int users=0,timelines=0,channels=2;
    int64_t head=0,cursor=-1;
    double rate=44100;
    unsigned revision=0;
private:
    void trim() {
        const int64_t keep=static_cast<int64_t>(rate*(timelines?32:2));
        while(!metas.empty() && head-(metas.front().start+metas.front().count)>=keep) {
            if ((metas.front().start+metas.front().count)/packet > metas.front().start/packet) audio.pop_front();
            metas.pop_front();
        }
        if (cursor>=0 && cursor<=oldest()) seek(-1);
    }
    void clear() {
        ++revision; metas.clear(); audio.clear();
        head=0; cursor=-1;
    }
    Block pos;
    bool haveEndPpq=false;
    std::unique_ptr<Slot[]> fifo;
    std::atomic<bool> active{false};
    std::atomic<unsigned> published{0},consumed{0},generation{1};
    unsigned lastGeneration=0;
    std::deque<Block> metas;
    std::deque<std::array<std::array<float,packet>,2>> audio;
};
