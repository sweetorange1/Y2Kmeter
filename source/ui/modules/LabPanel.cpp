#include "source/ui/modules/LabPanel.h"

struct LabPanel::Reader
{
    int64_t next=0, requested=-1;
    unsigned revision=0;
    int token=-1;
    int64_t lastCursor=-1;
    bool reset=true;
    float l[2048],r[2048];
};

LabPanel::LabPanel(ModuleType type,AnalyserHub& h):ModulePanel(type),labHub(h),reader(std::make_unique<Reader>())
{
    setMinSize(120,86); setDefaultSize(540,306);
    setControlPanelEnabled(true);
    labHub.lab.attach(type==ModuleType::timeMachine);
    labHub.lab.pump();
    reader->next=labHub.lab.head;
    reader->revision=labHub.lab.revision;
    reader->token=PinkXP::subscribeThemeChanged([this] {repaint();});
    startTimerHz(30);
}
LabPanel::~LabPanel() {
    stopTimer(); labStop();
    PinkXP::unsubscribeThemeChanged(reader->token);
    labHub.lab.detach(getModuleType()==ModuleType::timeMachine);
}
bool LabPanel::labPlay(const juce::AudioBuffer<float>& audio,double rate) {
    return labHub.playLabClip(this,audio,rate);
}
void LabPanel::labStop() { labHub.stopLabClip(this); }
bool LabPanel::labPlaying() const {return labHub.isPlayingLabClip(this);}
void LabPanel::timerCallback()
{
    auto& tape=labHub.lab;
    tape.pump();
    auto& r=*reader;
    const auto t=getModuleType();
    const bool linkedViaCursor=t==ModuleType::songMap || t==ModuleType::musicDNA
                            || t==ModuleType::groove || t==ModuleType::orbitField;
    const bool inspect=!linkedViaCursor && tape.reviewing() && getModuleType()!=ModuleType::timeMachine
                                      && getModuleType()!=ModuleType::programMeter;
    const auto end=inspect?tape.cursor:tape.head;
    if (inspect!=inspecting || (inspect && r.requested!=end) ||
        r.revision!=tape.revision || r.next<tape.oldest() || r.next>end) {
        inspecting=inspect; r.requested=inspect?end:-1;
        r.next=inspect?std::max<int64_t>(tape.oldest(),end-(int64_t)(tape.rate*.35)):
                      (r.revision==tape.revision && r.requested<0 && r.next>=tape.oldest() ? end:tape.oldest());
        r.revision=tape.revision; r.reset=true;
    }
    int budget=std::max(2048,(int)(tape.rate*.08));
    bool changed=r.lastCursor!=tape.cursor;
    r.lastCursor=tape.cursor;
    while (r.next<end && budget>0) {
        auto info=tape.at(r.next);
        const int n=std::min({(int)std::min<int64_t>(end-r.next,2048),budget,info.count});
        if(n<=0) break;
        tape.copy(r.l,r.r,r.next+n,n);
        processLab({r.l,r.r,n,info.channels,info.sampleRate,r.next,info.bpm,info.ppq,
                    info.numerator,info.denominator,r.reset});
        changed=true; r.next+=n; budget-=n; r.reset=false;
    }
    if(changed || getModuleType()==ModuleType::timeMachine || labPlaying()) repaint(getContentBounds());
}
juce::ValueTree LabPanel::saveModuleSpecificState() const
{
    juce::ValueTree s("state");
    std::vector<ParamDef> defs; buildParamDefs(defs);
    for(const auto& p:defs) {
        if (p.kind==ParamDef::Kind::text) s.setProperty(p.id,getParamText(p.id),nullptr);
        else s.setProperty(p.id,getParamValue(p.id),nullptr);
    }
    return s;
}
void LabPanel::restoreModuleSpecificState(const juce::ValueTree& s)
{
    std::vector<ParamDef> defs; buildParamDefs(defs);
    for(const auto& p:defs) if(s.hasProperty(p.id)){
        if(p.kind==ParamDef::Kind::text) setParamText(p.id,s[p.id].toString().substring(0,p.maxLength));
        else {
            const double v=(double)s[p.id];
            if(std::isfinite(v)) setParamValue(p.id,juce::jlimit(p.minV,p.maxV,v));
        }
    }
    repaint();
}
