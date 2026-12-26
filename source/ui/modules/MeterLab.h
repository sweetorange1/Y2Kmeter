#pragma once
#include "source/ui/modules/LabPanel.h"

class MeterLab final : public LabPanel, public juce::FileDragAndDropTarget {
public:
    MeterLab(ModuleType,AnalyserHub&);
    ~MeterLab() override;
    void buildParamDefs(std::vector<ParamDef>&) const override;
    double getParamValue(const juce::String&) const override;
    void setParamValue(const juce::String&,double) override;
    void paintContent(juce::Graphics&,juce::Rectangle<int>) override;
    void processLab(const LabBlock&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&,int,int) override;
private:
    struct State;
    std::unique_ptr<State> state;
    void inspect(int x);
    void load(juce::File);
    void reset(bool run);
};
