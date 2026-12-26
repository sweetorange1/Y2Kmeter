#pragma once
#include "source/ui/modules/LabPanel.h"

class VoiceLab final : public LabPanel
{
public:
    VoiceLab (ModuleType, AnalyserHub&);
    ~VoiceLab() override;
    void buildParamDefs (std::vector<ParamDef>&) const override;
    double getParamValue (const juce::String&) const override;
    void setParamValue (const juce::String&, double) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

protected:
    void processLab (const LabBlock&) override;
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceLab)
};
