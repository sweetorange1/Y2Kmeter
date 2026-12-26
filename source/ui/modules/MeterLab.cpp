#include "source/ui/modules/MeterLab.h"
#include "source/analysis/ProgramScan.h"
#include "source/ui/SkinCraft.h"
#include <thread>
#include <numeric>

namespace {
using Rect = juce::Rectangle<int>;
using Text = juce::String;
namespace skin=PinkXP::Craft;
Text stamp(double t) {
    if(t<0 || !std::isfinite(t)) return "--:--";
    const auto ms = (int64_t)std::llround(t*1000);
    return Text(ms/60000)+":"+Text((ms/1000)%60).paddedLeft('0',2)+"."+Text(ms%1000).paddedLeft('0',3);
}
Text db(float f) {return (!std::isfinite(f) || f<=-143) ? Text("--") : Text(f,1);}
void label(juce::Graphics& g,Rect r,const Text& s,juce::Colour c,float h,int align=juce::Justification::centredLeft) {
    if(r.getWidth()<5 || r.getHeight()<4) return;
    g.setColour(c); g.setFont(PinkXP::getAxisFont(h+2.8f));
    g.drawFittedText(s,r,align,1,.76f);
}
struct FileJob {
    std::thread worker;
    std::atomic<bool> stop{false},done{false};
    std::atomic<int> progress{0};
    std::unique_ptr<ProgramScan> result;
    Text name;
    ~FileJob() {stop=true; if(worker.joinable()) worker.join();}
    void scan(juce::File file) {
        name=file.getFileName();
        worker=std::thread([this,file]{
            juce::AudioFormatManager fm;fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> input(fm.createReaderFor(file));
            if(input && input->numChannels>0 && input->numChannels<=2 && input->sampleRate>=8000 &&
               input->sampleRate<=384000 && input->lengthInSamples>0) {
                auto scan=std::make_unique<ProgramScan>(input->sampleRate,(int)input->numChannels);
                juce::AudioBuffer<float> block(2,8192);
                int64_t p=0;
                while(p<input->lengthInSamples && !stop.load()) {
                    const auto n=(int)std::min<int64_t>(8192,input->lengthInSamples-p);
                    if(!input->read(&block,0,n,p,true,true)) break;
                    scan->push(block.getReadPointer(0),block.getReadPointer(input->numChannels==1?0:1),n,false);
                    p+=n; progress=(int)(100.0*p/input->lengthInSamples);
                }
                if(p==input->lengthInSamples && !stop) {scan->finish();result=std::move(scan);}
            }
            done.store(true,std::memory_order_release);
        });
    }
};
}

struct MeterLab::State : juce::Timer {
    explicit State(MeterLab& view):panel(view),timeline(view.getModuleType()==ModuleType::timeMachine) {}
    ~State() override {stopTimer(); job.reset();}
    MeterLab& panel;
    const bool timeline;
    bool running=true, dragging=false, grid=true, showTP=true, showM=true;
    int span=30, detail=1, replay=4, trace=0;
    double target=-14, warn=-1, floor=-48, cursor=-1;
    unsigned revision=0;
    Text source;
    std::unique_ptr<ProgramScan> data;
    std::unique_ptr<FileJob> job;
    std::shared_ptr<juce::FileChooser> picker;
    std::array<Rect,4> buttons;
    Rect plot;
    int64_t origin=0;
    double lo=0,hi=0;
    void timerCallback() override {
        if(job && job->done.load(std::memory_order_acquire)) {
            if(job->result) {data=std::move(job->result);source=job->name;}
            else source=y2k::tr("Cannot read mono / stereo file");
            job.reset();stopTimer();
        }
        panel.repaint();
    }
};
MeterLab::MeterLab(ModuleType type,AnalyserHub& h):LabPanel(type,h),state(std::make_unique<State>(*this)) {
    setDefaultSize(620,266);
    if(state->timeline) for(int i=0;i<(int)AnalyserHub::Kind::NumKinds;++i) h.retain((AnalyserHub::Kind)i);
}
MeterLab::~MeterLab(){
    if(state->timeline) for(int i=0;i<(int)AnalyserHub::Kind::NumKinds;++i) labHub.release((AnalyserHub::Kind)i);
}
void MeterLab::reset(bool run) {
    auto& s=*state; s.stopTimer();s.job.reset();s.source.clear(); s.cursor=-1;
    s.data.reset(); s.running=run; s.dragging=false;
    if(s.timeline) labHub.lab.seek(-1);
    labStop();repaint();
}
void MeterLab::processLab(const LabBlock& b) {
    auto& s=*state;
    if(!s.running) return;
    if(s.data && (b.reset || s.data->rate!=b.sampleRate || s.data->channels!=b.channels)) {
        if(!s.timeline) {
            s.data->finish();s.running=false;s.source=y2k::tr("Input changed");return;
        }
        s.data.reset();
    }
    if(!s.data) {
        s.data=std::make_unique<ProgramScan>(b.sampleRate,b.channels);
        s.origin=b.start; s.revision=labHub.lab.revision;
    }
    s.data->push(b.left,b.right,b.count,s.timeline);
}
bool MeterLab::isInterestedInFileDrag(const juce::StringArray& files) {
    return !state->timeline && files.size()==1 && juce::File(files[0]).hasFileExtension("wav;aif;aiff;flac;mp3;ogg");
}
void MeterLab::filesDropped(const juce::StringArray& files,int,int) {
    if(isInterestedInFileDrag(files)) load(juce::File(files[0]));
}
void MeterLab::load(juce::File file) {
    if(!file.existsAsFile()) return;
    reset(false); auto& s=*state;
    s.job=std::make_unique<FileJob>(); s.job->scan(file); s.startTimerHz(10);
}

void MeterLab::buildParamDefs(std::vector<ParamDef>& defs) const {
    auto add=[&](ParamDef d){defs.push_back(d.in("Timeline"));};
    if(state->timeline) {
        add(ParamDef::slider("spanSec","History (seconds)",3,30,1," s"));
        add(ParamDef::slider("previewSec","Audition length",1,15,1," s"));
    }
    else {
        add(ParamDef::slider("goalLU","Target LUFS",-36,-5,.5," LUFS"));
        add(ParamDef::slider("minLU","Loudness scale minimum",-90,-36,3," LUFS"));
        add(ParamDef::toggle("showM","Momentary curve"));
    }
    add(ParamDef::slider("peakWarn","Peak warning",-12,0,.1," dBTP"));
    add(ParamDef::choice("curveMode","Envelope style",{"Bars","Trace","Both"}));
    add(ParamDef::slider("detailPx","Column spacing",1,6,1," px"));
    add(ParamDef::toggle("showTP","True peak markers"));
    add(ParamDef::toggle("showGrid","Show grid"));
}
double MeterLab::getParamValue(const Text& id) const {
    const auto& s=*state;
    if(id=="spanSec")return s.span;
    if(id=="previewSec")return s.replay;
    if(id=="goalLU")return s.target;
    if(id=="minLU")return s.floor;
    if(id=="peakWarn")return s.warn;
    if(id=="curveMode")return s.trace;
    if(id=="detailPx")return s.detail;
    if(id=="showM")return s.showM;
    if(id=="showTP")return s.showTP;
    if(id=="showGrid")return s.grid;
    return 0;
}
void MeterLab::setParamValue(const Text& id,double v) {
    if(!std::isfinite(v))return;
    auto& s=*state;
    if(id=="spanSec")s.span=(int)juce::jlimit(3.,30.,v);
    if(id=="previewSec")s.replay=(int)juce::jlimit(1.,15.,v);
    if(id=="goalLU")s.target=juce::jlimit(-36.,-5.,v);
    if(id=="minLU")s.floor=juce::jlimit(-90.,-36.,v);
    if(id=="peakWarn")s.warn=juce::jlimit(-12.,0.,v);
    if(id=="curveMode")s.trace=(int)juce::jlimit(0.,2.,v);
    if(id=="detailPx")s.detail=(int)juce::jlimit(1.,6.,v);
    if(id=="showM")s.showM=v>=.5;
    if(id=="showTP")s.showTP=v>=.5;
    if(id=="showGrid")s.grid=v>=.5;
    repaint();
}


void MeterLab::paintContent(juce::Graphics& g,Rect bounds) {
    auto& s=*state; const bool tm=s.timeline;
    auto& tape=labHub.lab;
    const bool key=PinkXP::isGreenScreenBackdrop();
    const auto ink=PinkXP::ink, canvas=PinkXP::content;
    auto readable=[&](juce::Colour c) {
        return std::abs(canvas.getPerceivedBrightness()-c.getPerceivedBrightness())<.26f
               ? c.interpolatedWith(ink,.45f):c;
    };
    const auto accent=skin::readableAccentOn(PinkXP::chartAnchor,canvas,4.5f);
    const auto alt=skin::readableAccentOn(PinkXP::accent2,canvas,4.5f);
    const auto dim=ink.withAlpha(.71f);
    if(key) {g.setColour(PinkXP::chromaKeyGreen());g.fillRect(bounds);}
    else if(!PinkXP::shouldHideModuleBackplate()) skin::drawPanelWell(g,bounds,canvas);
    auto r=bounds.reduced(6,4);
    s.buttons={};s.plot={};
    if(r.getWidth()<40||r.getHeight()<15)return;
    const bool compactView=r.getWidth()<330, tall=r.getHeight()>137;
    bool standalone=juce::JUCEApplicationBase::isStandaloneApp();
    if(!isMeterOnlyMode() && r.getHeight()>55) {
        auto buttons=r.removeFromTop(std::min(23,r.getHeight()/4));
        const bool playing=labPlaying();
        const Text names[]={tm?"Live input":(s.running?"Hold result":"Start"),tm?(playing?"Stop":"Listen"):"Reset",tm?"Max TP":"File",tm?"Over":"Max TP"};
        const int number=buttons.getWidth()>225?4:3;
        const int width=std::min(78,buttons.getWidth()/number);
        for (int i=0;i<number;++i) {
            if(tm && i==1 && !standalone) continue;
            auto box=s.buttons[(size_t)i]=buttons.removeFromLeft(width).reduced(1,0);
            const bool active=tm?((!tape.reviewing() && i==0)||(playing && i==1)):(s.running&&i==0);
            skin::drawTabButton(g,box,active,box.contains(getMouseXYRelative()),y2k::tr(names[i]),10.5f);
        }
        const auto status=s.job?Text(s.job->progress.load())+"%":s.source.isNotEmpty()?s.source:
               tm?(tape.reviewing()?Text("REVIEW"):Text("LIVE")):s.running?Text("LUFS-I"):Text("HOLD");
        label(g,buttons.reduced(3,0),status,accent,9.2f,juce::Justification::centredRight);
        r.removeFromTop(4);
    }
    const ProgramScan* scan=s.data.get();
    if(!scan || scan->points.empty()) {
        s.plot=r;
        if(s.grid) for(int i=1;i<=5;++i) {
            const float x=(float)(r.getX()+i*r.getWidth()/6);
            skin::drawGridLine(g,x,(float)r.getY(),x,(float)r.getBottom(),true,ink);
        }
        const auto message=s.job?y2k::tr("Scanning audio")+"  "+Text(s.job->progress.load())+"%":
             s.source.isNotEmpty()?s.source:y2k::tr(tm?"Waiting for input":"Play audio or drop a file");
        label(g,r,message,ink,10,juce::Justification::centred);
        return;
    }
    const auto& data=*scan;
    const auto& points=data.points;
    const auto& reading=data.read;
    s.hi=points.back().end; s.lo=std::max(0.,points.front().end-.1);
    if(tm) s.lo=std::max(s.lo,s.hi-s.span);
    const double selected=tm?(tape.reviewing()?(tape.cursor-s.origin)/data.rate:-1.):s.cursor;
    if(tm && selected>=0 && selected<s.lo) {
        s.lo=std::max(points.front().end-.1,selected-s.span*.5);
        s.hi=std::min(s.hi,s.lo+s.span);
    }
    const auto window=tm?data.region(s.lo,s.hi):ProgramScan::Region{};
    const double extent=std::max(.001,s.hi-s.lo);
    const double at=selected>=0?selected:s.hi;
    auto hit=std::lower_bound(points.begin(),points.end(),at,[](const ProgramScan::Point& p,double t){return p.end<t;});
    if(hit==points.end())--hit;
    auto metrics=r.removeFromTop(juce::jlimit(15,45,r.getHeight()/4));
    const int n=compactView?2:(r.getWidth()>=470?4:3);
    const int cell=metrics.getWidth()/n;
    const bool focus=selected>=0;
    const Text captions[]={tm||focus?"TIME":"LUFS-I",focus?"TP  /  dBTP":"MAX  /  dBTP",
                           tm||focus?"SHORT  /  LUFS":"LRA  /  LU",tm?"OVER":"TP  @ "};
    const float displayedPeak=focus?hit->tp:(tm?window.tp:reading.maxTruePeak);
    const Text values[]={tm||focus?stamp(at):db(reading.lufsI),db(displayedPeak),
        tm||focus?db(hit->s):data.lra>=0?Text(data.lra,1):Text("--"),
        tm?Text(window.overs):reading.maxTruePeak>-144?stamp(reading.maxPeakTime):Text("--")};
    for(int i=0;i<n;++i) {
        auto m=metrics.removeFromLeft(cell).reduced(3,0);
        if(m.getHeight()>26)label(g,m.removeFromTop(14),captions[i],dim,9.0f);
        const bool red=i==1 && displayedPeak>=s.warn;
        label(g,m,values[i],red?PinkXP::danger:i==0?accent:ink,std::min(19.f,m.getHeight()*.70f));
    }
    if(r.getHeight()<12)return;
    r.removeFromTop(3);
    auto axis=tall?r.removeFromBottom(19):Rect{};
    const auto plot=s.plot=r;
    auto X=[&](double t){return (float)(r.getX()+std::clamp((t-s.lo)/extent,0.,1.)*(r.getWidth()-1));};
    auto Y=[&](double v){return (float)(r.getBottom()-2-std::clamp((v-s.floor)/(0.-s.floor),0.,1.)*(r.getHeight()-4));};
    if(s.grid) {
        for(int i=0;i<=8;++i) {
            const float x=X(s.lo+extent*i/8);
            skin::drawGridLine(g,x,(float)r.getY(),x,(float)r.getBottom(),i%2==0,ink);
        }
        for(int i=1;i<4;++i){
            const float y=(float)(r.getY()+i*r.getHeight()/4);
            skin::drawGridLine(g,(float)r.getX(),y,(float)r.getRight(),y,i==2,ink);
        }
    }
    if(!tm) {
        g.setColour(alt.withAlpha(.7f));
        g.drawHorizontalLine(juce::roundToInt(Y(s.target)),(float)r.getX(),(float)r.getRight());
    }
    juce::Graphics::ScopedSaveState saved(g);
    const int maxCols=std::max(1,r.getWidth()/(s.detail+1));
    const int steps=std::max(1,(int)std::ceil(extent*10/maxCols));
    auto first=std::upper_bound(points.begin(),points.end(),s.lo+.000001,[](double t,const ProgramScan::Point& p){return t<p.end;});
    juce::Path wave,shortTerm;
    bool pen=false,penS=false;
    const float mid=(float)r.getCentreY();
    for(auto i=first;i<points.end() && i->end<=s.hi+.0001;) {
        const auto j=i+std::min<decltype(points.end()-i)>(steps,points.end()-i);
        float mx=0,peak=-144.f;
        for(auto k=i;k!=j;++k){ mx=std::max(mx,k->peak);peak=std::max(peak,k->tp); }
        const auto& p=*(j-1);
        const float a=X(i->end-.1),b=X(p.end),x=(a+b)*.5f;
        const float thick=std::max(1.f,b-a-s.detail);
        const float h=std::min(.48f,std::sqrt(mx)*.45f)*r.getHeight();
        const float y=tm?mid-h:Y(p.m);
        const auto col=p.end<=at&&focus?alt:accent;
        if(tm||s.showM) {
            if(s.trace!=1 && (tm?mx>1.e-6f:p.m>s.floor)) {
                auto rect=juce::Rectangle<float>(a,y,thick,tm?std::max(1.f,h*2):r.getBottom()-y);
                skin::drawMeterCell(g,rect,col.withMultipliedAlpha(tm?.92f:.46f),true);
            }
            if(s.trace!=0) {
                if(!pen)wave.startNewSubPath(x,y);else wave.lineTo(x,y);
                pen=true;
            }
        }
        if(!tm) {
            if(p.s<=-143.f)penS=false;
            else {if(!penS)shortTerm.startNewSubPath(x,Y(p.s));else shortTerm.lineTo(x,Y(p.s));penS=true;}
        }
        if(s.showTP && peak>=s.warn) {
            g.setColour(PinkXP::danger);
            g.fillRect(a,(float)r.getY(),thick,3.f);
        }
        i=j;
    }
    if(!wave.isEmpty())skin::drawStyledStroke(g,wave,accent,1.4f);
    if(!shortTerm.isEmpty())skin::drawStyledStroke(g,shortTerm,readable(PinkXP::pink700),2.1f);
    if(focus) {
        const int x=juce::roundToInt(X(at));
        g.setColour(ink);g.drawVerticalLine(x,(float)plot.getY(),(float)plot.getBottom());
        g.fillRect(x-3,plot.getY(),7,4);
    }
    if(tall) {
        label(g,axis,stamp(s.lo),dim,8.7f);
        label(g,axis,stamp(s.hi),dim,8.7f,juce::Justification::centredRight);
        if(!compactView) label(g,axis,tm?y2k::tr("Drag to review"):("M / S    "+Text(s.target,1)+" LUFS     "+Text(data.overs)+" OVER"),dim,8.8f,juce::Justification::centred);
    }
    if(!key)skin::drawCanvasFinishOverlay(g,bounds.reduced(2));
}


void MeterLab::inspect(int x) {
    auto& s=*state;
    if(!s.data || s.hi<=s.lo) return;
    const auto f=juce::jlimit(0.,1.,(x-s.plot.getX())/(double)std::max(1,s.plot.getWidth()-1));
    s.cursor=s.lo+f*(s.hi-s.lo);
    if(s.timeline) labHub.lab.seek(s.origin+(int64_t)std::llround(s.cursor*s.data->rate));
    repaint();
}
void MeterLab::mouseDown(const juce::MouseEvent& e) {
    auto& s=*state;auto& tape=labHub.lab;
    if(!e.mods.isLeftButtonDown() || isResizeEdgePoint(e.getPosition()) || !getContentBounds().contains(e.getPosition()))
        return ModulePanel::mouseDown(e);
    for(int i=0;i<4;++i) if(s.buttons[(size_t)i].contains(e.getPosition())) {
        if(!s.timeline) {
            if(i==0) {
                if(s.running) {s.running=false; if(s.data)s.data->finish();}
                else reset(true);
            }
            if(i==1)reset(true);
            if(i==2) {
                s.picker=std::make_shared<juce::FileChooser>(y2k::tr("Analyze audio file"),juce::File{},"*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
                s.picker->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                    [safe=juce::Component::SafePointer<MeterLab>(this)](const juce::FileChooser& p){
                        if(safe) safe->load(p.getResult());
                    });
            }
            if(i==3 && s.data && s.data->read.maxTruePeak>-144) s.cursor=s.cursor<0?s.data->read.maxPeakTime:-1;
        } else if(i==0) {
            labStop(); tape.seek(-1);
        } else if(i==1) {
            if(labPlaying()) labStop();
            else {
                const int64_t end=std::min(tape.head,tape.endSample()+(int64_t)(tape.rate*(s.replay*.5)));
                const int n=(int)std::min(end-tape.oldest(),(int64_t)(tape.rate*s.replay));
                if(n>0){
                    juce::AudioBuffer<float> buf(2,n);
                    tape.copy(buf.getWritePointer(0),buf.getWritePointer(1),end,n);
                    labPlay(buf,tape.rate);
                }
            }
        } else if(s.data) {
            const auto& d=*s.data;
            int64_t where=-1;
            if(i==2) {
                auto region=d.region(s.lo,s.hi);
                if(region.peakIndex>=0)where=s.origin+region.peakIndex+1;
            } else {
                auto event=std::find_if(d.events.rbegin(),d.events.rend(),[&](int64_t t){
                    return t/d.rate>=s.lo && t/d.rate<s.hi && t+s.origin>=tape.oldest()
                        && (!tape.reviewing() || t+s.origin+1<tape.endSample());});
                if(event!=d.events.rend())where=*event+s.origin+1;
            }
            if(where>=0)tape.seek(where);
        }
        repaint();return;
    }
    if(s.plot.contains(e.getPosition()) && s.data) {
        s.dragging=true;inspect(e.x);return;
    }
    ModulePanel::mouseDown(e);
}
void MeterLab::mouseDrag(const juce::MouseEvent& e) {
    if(state->dragging)inspect(e.x);else ModulePanel::mouseDrag(e);
}
void MeterLab::mouseUp(const juce::MouseEvent& e) {
    if(state->dragging)state->dragging=false;else ModulePanel::mouseUp(e);
}
