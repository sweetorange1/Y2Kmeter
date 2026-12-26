#include <JuceHeader.h>
#include "source/ui/modules/MeterLab.h"
#include "source/ui/modules/VoiceLab.h"
#include "source/ui/modules/MixLab.h"
#include "source/ui/modules/SongLab.h"
#include "source/analysis/ProgramScan.h"
#include <iostream>
#include <set>

namespace {
int fails=0, checks=0;
void expect(bool ok,const juce::String& msg) {
    ++checks; if(!ok){++fails;std::cerr<<"FAIL "<<msg.toStdString()<<std::endl;}
}
void writePng(const juce::Image& img,juce::File f) {
    juce::FileOutputStream out(f);
    out.setPosition(0);out.truncate();
    expect(out.openedOk()&&juce::PNGImageFormat().writeImageToStream(img,out),"PNG");
}
void checkProgram(){
    for(int rate:{44100,48000,96000,192000}){
        std::vector<float> x((size_t)rate);
        for(size_t i=0;i<x.size();++i)x[i]=.1f*(float)std::sin(i*juce::MathConstants<double>::twoPi*1000/rate);
        auto p=std::make_unique<ProgramScan>(rate,2);
        auto q=std::make_unique<ProgramScan>(rate,1);
        for(int i=0;i<4;++i) {
            p->push(x.data(),x.data(),rate,false);
            q->push(x.data(),x.data(),rate,false);
        }
        auto first=p->read.lufsI;
        std::cout<<"rate "<<rate<<" 1k stereo "<<first<<" mono "<<q->read.lufsI<<" TP "<<p->read.maxTruePeak<<std::endl;
        expect(std::abs(first+20)<.16,"1 kHz stereo LUFS");
        expect(std::abs(first-q->read.lufsI-3.0103)<.04,"mono weight");
        expect(std::abs(p->read.maxTruePeak+20)<.06,"1 kHz TP");
        std::fill(x.begin(),x.end(),0.f);
        for(int i=0;i<4;++i)p->push(x.data(),x.data(),rate,false);
        expect(p->read.integrated && p->read.lufsI>-24,"program survives silent break");
        x[rate-1]=1.1f;
        p->push(x.data(),x.data(),rate,false);p->finish();
        expect(p->overs==1 && p->overSamples==1 && p->lastOver==9*rate-1,"sample over");
        expect(p->read.maxTruePeak>.81f && std::abs(p->read.maxPeakTime-9.)<.001,"last sample peak");
    }
    auto rolling=std::make_unique<ProgramScan>(48000,2);
    std::vector<float> probes(48000);
    probes[500]=1.12f; probes[27000]=.5f;
    rolling->push(probes.data(),probes.data(),48000,true);
    auto recent=rolling->region(.5,1.);
    expect(recent.overs==0 && std::abs(recent.tp+6.0206)<.01 && std::abs(recent.peakIndex-27000)<=1,
           "peak and overloads confined to visible history");
    expect(rolling->region(0,.5).overs==1 && rolling->region(.7,1.).peakIndex<0,"silence has no peak marker");
    auto p=std::make_unique<ProgramScan>(48000,2);
    std::vector<float> x(48000);
    for(int j=0;j<34;++j) {
        for(size_t i=0;i<x.size();++i) x[i]=(j<17?.1f:.02f)*(float)std::sin(i*juce::MathConstants<double>::twoPi/48.);
        p->push(x.data(),x.data(),48000,false);
    }
    expect(std::abs(p->lra-14)<.16,"14 LU LRA");
}
void checkStream() {
    LabStream stream;
    stream.attach(true); std::vector<float> x(781);
    int64_t n=0;
    for(int b=0;b<2020;++b) {
        for(int i=0;i<781;++i) x[(size_t)i]=(float)((n+i)%1023);
        stream.clock(120,n/24000.,4,4,true);
        stream.push(x.data(),x.data(),781,2,48000);
        if(b%8==0)stream.pump();
        n+=781;
    }
    stream.pump(); expect(stream.oldest()>0 && stream.head==n,"ring wrap");
    stream.seek(n-70000);
    stream.copy(x.data(),nullptr,stream.cursor,781);
    for(int i=0;i<781;++i)expect(x[(size_t)i]==(float)((n-70000-781+i)%1023),"random access");
    expect(std::abs(stream.at(stream.cursor).ppq-stream.cursor/24000.)<.000001,"PPQ");
    stream.split();stream.push(x.data(),x.data(),781,1,44100);stream.pump();
    expect(!stream.reviewing() && stream.head==781 && stream.channels==1,"reset on source change");
    stream.detach(true);expect(stream.head==0,"detach");
    stream.attach(true); x.resize(4096);
    auto host=[&](double beat,bool playing,bool supplied) {
        stream.clock(120,beat,4,4,playing,supplied);
        stream.push(x.data(),x.data(),4096,2,48000); stream.pump();
    };
    host(0,true,false); host(0,true,false);
    expect(stream.head==8192 && stream.at(4096).bpm==0,"missing PPQ at large buffer");
    host(100,true,true); host(0,false,true); host(100+4096/24000.,true,true);
    expect(stream.head==5*4096,"pause and resume at endpoint");
    host(0,false,true); host(2,true,true);
    expect(stream.head==4096 && stream.at(0).ppq==2,"paused transport seek");
    stream.detach(true);
}
}
int main(int argc,char** argv) {
    juce::ScopedJuceInitialiser_GUI init;
    checkProgram();checkStream();
    y2k::i18n::setLanguage("zh-CN");
    PinkXP::setUiScale(1.f);
    auto hub=std::make_unique<AnalyserHub>();
    hub->prepare(48000,512);
    std::vector<std::unique_ptr<LabPanel>> panels;
#define Y2K_LAB(tag,key,title,group,factory,w,h) panels.push_back(std::make_unique<factory>(ModuleType::tag,*hub));
#include "source/ui/modules/LabCatalog.inc"
#undef Y2K_LAB
    expect(panels.size()==15,"catalog");
    for(auto& p:panels){
        const auto t=p->getModuleType();bool ok=false;
        auto id=moduleTypeToString(t);
        expect(stringToModuleType(id,&ok)==t&&ok,id);
        expect(y2k::tr(getModuleDisplayName(t))!=getModuleDisplayName(t),id+" zh");
        std::vector<ParamDef> defs;
        p->buildParamDefs(defs);expect(defs.size()>=3,id+" parameters");
        std::set<std::string> seen;
        for(const auto& d:defs) {
            expect(seen.insert(d.id.toStdString()).second,id+" key "+d.id);
            if(d.kind==ParamDef::Kind::text)continue;
            auto before=p->getParamValue(d.id);
            expect(std::isfinite(before)&&before>=d.minV-.001&&before<=d.maxV+.001,id+" range "+d.id);
            auto copy=p->saveModuleSpecificState();
            p->setParamValue(d.id,before==d.minV?d.maxV:d.minV);
            p->restoreModuleSpecificState(copy);
            expect(std::abs(p->getParamValue(d.id)-before)<.001,id+" restore "+d.id);
        }
        p->setSize(492,260);
    }
    std::cout<<"parameters checked"<<std::endl;
    // Synthetic test fixture, fixed fundamental with modulated pitch plus periodic impulses.
    auto grab=[&](int lane) {
        for(auto& p:panels) {
            const auto t=p->getModuleType();
            if(t!=ModuleType::referenceAB && t!=ModuleType::masking && t!=ModuleType::kickBass)continue;
            juce::Image im(juce::Image::ARGB,492,260,true,juce::SoftwareImageType());
            juce::Graphics g(im);p->paintEntireComponent(g,true);
            auto box=p->getContentBounds().reduced(3);
            const float w=(float)box.getWidth()/(t==ModuleType::referenceAB?6.f:5.f);
            const juce::Point<float> pos((float)box.getX()+w*(lane?2.5f:.5f),(float)box.getY()+12);
            const auto now=juce::Time::getCurrentTime();
            juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(),pos,
                juce::ModifierKeys::leftButtonModifier,0,0,0,0,0,p.get(),p.get(),now,pos,now,1,false);
            p->mouseDown(event);p->mouseUp(event);
        }
    };
    for (auto& p:panels) if(dynamic_cast<MixLab*>(p.get())) p->setParamValue("duration",2);
    double phase=0;
    for(int j=0;j<146;++j) {
        float l[1600],r[1600];
        hub->lab.clock(120.,j/15.,4,4,true);
        for(int i=0;i<1600;++i) {
            const double t=(j*1600+i)/48000.;
            phase+=juce::MathConstants<double>::twoPi*(220.+3.*std::sin(34.*t))/48000.;
            const auto f=(float)((t<2.4?.12:.24)*std::sin(phase)+.085*std::sin(phase*2)+.045*std::sin(phase*3)+
                        (t<2.4?.08:.005)*std::sin(phase*16));
            const double beat=std::fmod(t,.5);
            const float pulse=(float)(std::exp(-beat*26.)*(t<2.4?.55:.08)*std::sin(400.*beat));
            l[i]=(float)(f*(1+.54*std::sin(4*t))+pulse);r[i]=(float)(f*(1-.54*std::sin(4*t))+pulse);
        }
        hub->pushStereo(l,r,1600,2);
        hub->dispatchFrameNow(j/30.);
        for(auto& p:panels)p->drainForAnalysisTest();
        if(j==70)grab(0);
    }
    grab(1);
    juce::Timer::callAfterDelay(700,[]{ juce::MessageManager::getInstance()->stopDispatchLoop(); });
    juce::MessageManager::getInstance()->runDispatchLoop();
    auto& stream=hub->lab;
    stream.seek(80000);hub->dispatchFrameNow(6.);
    const auto captured=hub->getLatestFrame();
    expect(captured && captured->oscTotalSamples==80000,"history linked to scope");
    float buf[2048];
    stream.copy(buf,nullptr,80000,2048);
    expect(captured && std::equal(buf,buf+2048,captured->oscL.begin()),"historical PCM");
    stream.seek(-1);hub->dispatchFrameNow(6.1);
    expect(hub->getLatestFrame()->oscTotalSamples>80000,"back to live");
    std::cout<<"timeline checked"<<std::endl;
    int renders=0,styles=0;
    juce::File root;
    if(argc>1) {root=juce::File(juce::String(argv[1]));root.createDirectory();}
    for(const auto& style:PinkXP::getAllSkins()) {
        int variants=(style.id==PinkXP::SkinId::pinkXP||style.id==PinkXP::SkinId::chrome)?2:1;
        for(int v=0;v<variants;++v) {
            PinkXP::applySkinVariant(style.id,v); ++styles;
            const auto& colours=PinkXP::getAllThemes();
            for(size_t k=0;k<=colours.size();++k) {
                auto theme=k<colours.size()?colours[k].id:PinkXP::ThemeId::custom;
                if(theme==PinkXP::ThemeId::custom)
                    PinkXP::applyCustomTheme(juce::Colour(0xff301245),juce::Colour(0xffcbff6c));
                else
                    PinkXP::applyTheme(theme);
                PinkXP::initCustomTypeface(PinkXP::loadActiveTypeface());
                juce::Image sheet(juce::Image::RGB,1512,1360,true,juce::SoftwareImageType());
                juce::Graphics atlas(sheet);atlas.fillAll(PinkXP::face);
                int i=0;
                for(auto& p:panels) {
                    for(int width:{204,492}) {
                        auto height=width==204?126:260;
                        p->setSize(width,height);
                        juce::Image im(juce::Image::ARGB,width,height,true,juce::SoftwareImageType());
                        juce::Graphics g(im);p->paintEntireComponent(g,true);
                        if(width==492)atlas.drawImageAt(im,6+(i%3)*504,6+(i/3)*272);
                        int visible=0;
                        for(int x=8;x<width-8;x+=13)for(int y=32;y<height-8;y+=11)
                            visible+=im.getPixelAt(x,y).getAlpha()>0;
                        expect(visible>4,"render "+moduleTypeToString(p->getModuleType()));
                        ++renders;
                    }
                    ++i;
                }
                if(argc>1 && (theme==PinkXP::ThemeId::bubblegum || theme==PinkXP::ThemeId::starlight))
                    writePng(sheet,root.getChildFile(juce::String(styles)+(theme==PinkXP::ThemeId::bubblegum?"-pink":"-night")+".png"));
            }
        }
    }
    panels.clear();hub.reset();PinkXP::releaseChromaHoverTracker();
    expect(renders==styles*30*int(PinkXP::getAllThemes().size()+1),"complete skin, palette and size matrix");
    std::cout<<"modules=15 finishes="<<styles<<" palettes="<<(PinkXP::getAllThemes().size()+1)<<" renders="<<renders<<" checks="<<checks<<" failures="<<fails<<std::endl;
    return fails?1:0;
}
