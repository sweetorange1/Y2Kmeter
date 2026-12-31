#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; }
#endif
#include "source/ui/modules/LiveVisualModule.h"

// A software-rasterised implicit surface. Audio stays in LiveVisualModule;
// this module owns only motion, material and a bounded, reusable image.
class LiquidChromeModule final : public LiveVisualModule
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
    bool closestPetDrop (juce::Point<float> feet, juce::Point<float>& point) const;
   #endif

public:
    explicit LiquidChromeModule (AnalyserHub&);
    ~LiquidChromeModule() override;

    void buildParamDefs (std::vector<ParamDef>&) const override;
    double getParamValue (const juce::String&) const override;
    void setParamValue (const juce::String&, double) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool toyAccepts (juce::Point<int>) const override;
    bool toyHitTest (juce::Point<int>, ToyHit&) const override;
    void toyPoke (const ToyHit&, ToyContext&) override;
    void onToyInteractionEnabledChanged (bool) override;

protected:
    void themeExclusiveChanged() override;
    bool wantsIdleFrames() const noexcept override;
    void advanceVisual (float dt) override;
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;

private:
    struct Scene;
    void startRipple (juce::Point<float>, bool held);
    juce::Point<float> surfacePoint (juce::Point<float>) const;
    std::unique_ptr<Scene> scene;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiquidChromeModule)
};
