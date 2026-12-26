#pragma once

#include <JuceHeader.h>

class ModuleWorkspace;

// Owned by the editor, never by a preset. The transient peer can extend past a
// compact meter window without acquiring the host's native window controls.
class GlobalSettings final : public juce::Component, private juce::Timer
{
public:
    GlobalSettings (ModuleWorkspace& ws, bool plugin, juce::String version);
    ~GlobalSettings() override;

    void showAt (juce::Component& anchor);
    bool dismiss();
    std::function<void (bool)> onTrackVisibilityChanged;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;

private:
    class Form;
    std::unique_ptr<Form> form_;
    juce::Viewport viewport_;
    juce::Component::SafePointer<juce::Component> anchor_;
    bool listening_ = false;
    double lostFocusAt_ = 0.0;

    void timerCallback() override;
    bool hidePanel (bool returnFocus);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GlobalSettings)
};
