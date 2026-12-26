#pragma once

#include <JuceHeader.h>

class ModuleWorkspace;

// One preview session spans all three pages, including the palette editor.
// Closing the peer (except when visiting that editor) abandons the session.
class AppearancePanel final : public juce::Component, private juce::Timer
{
public:
    explicit AppearancePanel (ModuleWorkspace&);
    ~AppearancePanel() override;
    void showAt (juce::Component&);
    bool dismiss();
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;

private:
    class Form;
    std::unique_ptr<Form> form;
    juce::Viewport viewport;
    std::unique_ptr<juce::TooltipWindow> tips;
    juce::Component::SafePointer<juce::Component> anchor;
    bool active = false, inPalette = false, peeking = false;
    double lostFocusAt = 0.0;

    friend struct AppearancePanelTest;
    void beginSession (juce::Component&);
    void showForm();
    void editPalette();
    void peek (bool);
    bool finish (bool commit, bool focus);
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AppearancePanel)
};
