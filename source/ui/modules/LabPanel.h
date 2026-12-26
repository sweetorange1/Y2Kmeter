#pragma once
#include "source/ui/ModuleWorkspace.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/PinkXPStyle.h"
#include "source/i18n/Localisation.h"

struct LabBlock {
    const float *left, *right;
    int count, channels;
    double sampleRate;
    int64_t start; // first sample of this block in the current stream
    double bpm, ppq; // first sample, bpm = 0 when unavailable
    int numerator, denominator;
    bool reset; // first block / rate change / history discontinuity
};

// Timer drains contiguous stereo analysis PCM in <=2048-frame batches on message thread.
// Don't do heavy work here. Override processLab and paintContent. Repaint is automatic.
// When timeline scrubs, the panel receives a reset + historical PCM ending at cursor.
// labInspecting() distinguishes historical playback. Don't mutate user captures in review.
class LabPanel : public ModulePanel, private juce::Timer
{
public:
    LabPanel(ModuleType, AnalyserHub&);
    ~LabPanel() override;
    void drainForAnalysisTest() { timerCallback(); }
    juce::ValueTree saveModuleSpecificState() const override; // numeric ParamDefs auto saved
    void restoreModuleSpecificState(const juce::ValueTree&) override;
protected:
    virtual void processLab(const LabBlock&) = 0;
    bool labInspecting() const noexcept { return inspecting; }
    bool labPlay(const juce::AudioBuffer<float>&, double sampleRate); // copies on UI, standalone only
    void labStop();
    bool labPlaying() const;
    AnalyserHub& labHub;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }
private:
    void timerCallback() override;
    struct Reader;
    std::unique_ptr<Reader> reader;
    bool inspecting = false;
};
