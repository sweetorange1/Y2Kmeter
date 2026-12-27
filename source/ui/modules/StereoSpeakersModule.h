#pragma once
#include "source/ui/modules/LiveVisualModule.h"

class StereoSpeakersModule final : public LiveVisualModule
{
public:
    explicit StereoSpeakersModule (AnalyserHub&);
    ~StereoSpeakersModule() override;

    void buildParamDefs (std::vector<ParamDef>&) const override;
    double getParamValue (const juce::String&) const override;
    void setParamValue (const juce::String&, double) override;
    void restoreModuleSpecificState (const juce::ValueTree&) override;

    bool toyAccepts (juce::Point<int>) const override;
    bool toyHitTest (juce::Point<int>, ToyHit&) const override;
    void toyPoke (const ToyHit&, ToyContext&) override;

protected:
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    void themeExclusiveChanged() override;
    void advanceVisual (float dt) override;
    bool wantsIdleFrames() const noexcept override;
    void onToyInteractionEnabledChanged (bool) override;

private:
    struct Speakers;
    std::unique_ptr<Speakers> speakers;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoSpeakersModule)
};
