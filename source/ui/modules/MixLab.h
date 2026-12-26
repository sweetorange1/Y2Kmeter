#pragma once

#include "source/ui/modules/LabPanel.h"

// Five independent modules. Only numeric display/analysis settings are serialized.
// Neither captured audio nor paths are saved in layouts, presets or workshop items.
class MixLab final : public LabPanel
{
public:
    MixLab (ModuleType, AnalyserHub&);
    ~MixLab() override;

    void buildParamDefs (std::vector<ParamDef>&) const override;
    double getParamValue (const juce::String&) const override;
    void setParamValue (const juce::String&, double) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

protected:
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    void processLab (const LabBlock&) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixLab)
};
