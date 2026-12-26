#pragma once
#include "source/ui/WelcomeInput.h"
#include "source/ui/NavigationFocus.h"
#include "source/ui/LanguageDropdownBox.h"
#include "source/ui/ModuleWorkspace.h"

namespace y2k::onboarding
{
class WelcomePanel final : public juce::Component, private juce::Timer
{
public:
    enum class Page { input, styles };
    struct Actions
    {
        std::function<void()> close, chooseScene;
        std::function<void (const juce::String&)> selectInput;
        std::function<bool (const juce::File&)> playFile;
        juce::File bundledTrack;
        bool fromTitle = false;
    };

    WelcomePanel (ModuleWorkspace&, AnalyserHub&, bool setup, Page, Actions);
    ~WelcomePanel() override;
    void show();
    void refresh();
    bool inSetup() const noexcept { return setup; }
    Page currentPage() const noexcept { return page; }
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void userTriedToCloseWindow() override;
    juce::Rectangle<int> desiredBounds (juce::Rectangle<int> anchor, juce::Rectangle<int> area) const;
    void setPage (Page);
private:
    using Rect = juce::Rectangle<int>;
    class Tile;
    juce::Component::SafePointer<ModuleWorkspace> workspace;
    AnalyserHub& hub;
    const bool setup;
    Page page;
    Actions actions;
    y2k::ui::LanguageDropdownBox language;
    struct ActionButton final : y2k::ui::NavigationControl<juce::TextButton>
    {
        bool advancesSetup = false;
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    ActionButton file, source, back, next, resetButton, more, skip, output, match;
    PinkXP::TitleBarCloseButton closeButton;
    juce::OwnedArray<Tile> styles, colours;
    std::unique_ptr<WelcomeInput> probe;
    WelcomeInput::Levels levels;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Component::SafePointer<juce::Component> loweredOwner;
    bool trackRejected = false;
    std::unique_ptr<juce::TooltipWindow> tips;
    Rect meter, heading, tip, progress, previousAnchor, previousArea;
    juce::String lastSource, lastPaintedSource;
    bool failed = false, closing = false;
    juce::uint32 lastMonitorPollMs = 0;
    int lastPaintedLitL = -1, lastPaintedLitR = -1;
    bool lastPaintedAudible = false, lastPaintedShowTip = false, lastPaintedFailed = false;
    juce::uint32 lastPaintedAppGen = 0, lastPaintedFontGen = 0, lastPaintedLangGen = 0;
    float zoom = 1.f;
    int unit (int n) const noexcept { return juce::roundToInt (zoom * (float) n); }
    double waitingSince = 0;
    void timerCallback() override;
    void followAnchor (bool force);
    void selectInput (const juce::String&);
    void openFile();
    void playSelection (const juce::File&);
    void restoreOwnerPin();
    void advance();
    void finish (bool goToScene);
    void syncButtons();
    void drawMeter (juce::Graphics&);
    void resetProbe();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WelcomePanel)
};
}
