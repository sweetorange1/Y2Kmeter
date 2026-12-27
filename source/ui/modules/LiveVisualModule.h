#pragma once

#include "source/ui/ModuleWorkspace.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/PinkXPStyle.h"
#include <memory>

// All animation and signal processing below happen on the frame dispatcher.
// Values are visual envelopes, never presented as calibrated measurements.
class LiveVisualModule : public ModulePanel, public AnalyserHub::FrameListener
{
public:
    struct Channel
    {
        float low = 0, mid = 0, high = 0, level = 0, hit = 0, wave = 0;
    };
    struct Drive : Channel
    {
        Channel left, right;
        float balance = 0;
    };
    LiveVisualModule (ModuleType, AnalyserHub&);
    ~LiveVisualModule() override;
    void onFrame (const AnalyserHub::FrameSnapshot&) override;
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree&) override;
protected:
    const Drive& drive() const noexcept { return current; }
    virtual void advanceVisual (float) {}
    // Mouse-driven motion can outlast audio. Let it settle on the same frame clock.
    virtual bool wantsIdleFrames() const noexcept { return false; }
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }
private:
    struct Analysis;
    std::unique_ptr<Analysis> analysis;
    Drive current;
    AnalyserHub& source;
    int themeToken = -1;
};
