#pragma once

#include <JuceHeader.h>
#include "source/standalone/StandaloneClosePolicy.h"

class ModuleWorkspace;

// Owned by the editor, never by a preset. The transient peer can extend past a
// compact meter window without acquiring the host's native window controls.
class GlobalSettings final : public juce::Component, private juce::Timer
{
public:
    GlobalSettings (ModuleWorkspace& ws, bool plugin, juce::String version);
    ~GlobalSettings() override;

    // These accessors read and mutate the standalone app's existing tray state.
    // Hosted editors never receive accessors or load OS startup code.
    template <typename T>
    struct Preference
    {
        std::function<T()> read;
        std::function<void (T)> write;
        bool available() const noexcept { return read && write; }
    };
    struct DesktopOptions
    {
        Preference<y2k::standalone::CloseActionPref> close;
        Preference<y2k::standalone::CloseWithPetPref> closeWithPet;
        Preference<bool> minimizeToTray, powerSaving, autostart, startInTray, viaSteam;
    };

    void setDesktopOptions (DesktopOptions);
    void showAt (juce::Component& anchor);
    bool dismiss();
    std::function<void (bool)> onTrackVisibilityChanged;
    std::function<void()> onWebsiteRequested;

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
