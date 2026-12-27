#pragma once
#include "source/ui/modules/LiveVisualModule.h"

// A software-rasterised implicit surface. Audio stays in LiveVisualModule;
// this module owns only motion, material and a bounded, reusable image.
class LiquidChromeModule final : public LiveVisualModule
{
public:
    explicit LiquidChromeModule (AnalyserHub&);
    ~LiquidChromeModule() override;

    void buildParamDefs (std::vector<ParamDef>&) const override;
    double getParamValue (const juce::String&) const override;
    void setParamValue (const juce::String&, double) override;

protected:
    void advanceVisual (float dt) override;
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;

private:
    struct Scene;
    std::unique_ptr<Scene> scene;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiquidChromeModule)
};
