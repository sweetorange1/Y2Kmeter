#include "source/ui/GlobalSettings.h"
#include "source/ui/LanguageDropdownBox.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/palette/ModulePalette.h"

namespace
{
    using PinkXP::ui;
    using Area = juce::Rectangle<int>;
    namespace guard = y2k::ui::popup_guard;

    // ComboBox IDs must be positive. Zero is the existing unlimited cap.
    constexpr int unlimited = 1;

    class TrackSwitch final : public juce::Button
    {
    public:
        TrackSwitch() : juce::Button ("") {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            auto area = getLocalBounds();
            const auto on = getToggleState();
            const auto accent = PinkXP::getCurrentThemeId() == PinkXP::ThemeId::blackPink
                              ? y2k::palette::synthDualSecondaryOn (PinkXP::content) : PinkXP::accent2;
            const auto bg = on ? accent : PinkXP::btnFace;
            const auto fg = PinkXP::readableInkOn (bg);
            g.fillAll (bg);
            g.setColour (over || hasKeyboardFocus (false) ? fg : PinkXP::dark);
            g.drawRect (area, 2);
            if (down) area.translate (1, 1);
            area.reduce (ui (6), 1);
            g.setColour (fg);
            if (on)
            {
                const auto tick = area.removeFromLeft (ui (16)).getCentre();
                for (int i = 0; i < 4; ++i)
                    g.fillRect (tick.x - 6 + i, tick.y + i, 3, 3);
                for (int i = 0; i < 9; ++i)
                    g.fillRect (tick.x - 3 + i, tick.y + 3 - i, 3, 3);
            }
            const auto text = y2k::tr (getButtonText());
            g.setFont (PinkXP::captionFont (text, 11.5f));
            g.drawFittedText (text, area, juce::Justification::centred, 1, 0.75f);
        }
    };
}

class GlobalSettings::Form final : public juce::Component
{
public:
    Form (GlobalSettings& parent, ModuleWorkspace& ws, bool inPlugin, juce::String build)
        : owner (parent), workspace (&ws), plugin (inPlugin),
          version (build.startsWithIgnoreCase ("Y2Kmeter") ? build : "Y2Kmeter " + build)
    {
        auto init = [this] (juce::Component& c, const char* id, int order)
        {
            addAndMakeVisible (c);
            c.setComponentID (id);
            c.setWantsKeyboardFocus (true);
            c.setExplicitFocusOrder (order);
        };
        init (language, "settings-language", 1);
        if (! plugin)
        {
            init (track, "settings-track", 2);
            init (wizard, "settings-wizard", 4);
            init (obs, "settings-obs", 5);
        }
        init (cap, "settings-fps", 3);
        init (copy, "settings-version", 6);
        init (close, "settings-close", 7);

        cap.setScrollWheelEnabled (false);
        cap.setJustificationType (juce::Justification::centredLeft);
        cap.addItem ("30 FPS", 30);
        cap.addItem ("60 FPS", 60);
        cap.addItem ("120 FPS", 120);
        cap.addItem ("no limit", unlimited);
        cap.onChange = [this]
        {
            if (workspace == nullptr || cap.getSelectedId() == 0) return;
            const int hz = cap.getSelectedId() == unlimited ? 0 : cap.getSelectedId();
            if (hz == workspace->getFpsLimit()) return;
            workspace->setFpsLimit (hz);
            if (auto callback = workspace->onFpsLimitChanged) callback (workspace->getFpsLimit());
        };
        language.onLanguageSelected = [this] (const juce::String&)
        {
            refreshLabels();
            if (language.isShowing()) language.grabKeyboardFocus();
        };
        track.setClickingTogglesState (true);
        track.onClick = [this]
        {
            const bool visible = track.getToggleState();
            y2k::prefs::setBool ("showTitleTrack", visible);
            updateToggle();
            if (auto callback = owner.onTrackVisibilityChanged) callback (visible);
        };
        wizard.onClick = [this]
        {
            if (workspace == nullptr) return;
            auto callback = workspace->onOnboardingWizardClicked;
            owner.dismiss();
            if (callback) callback();
        };
        obs.onClick = [this]
        {
            if (workspace == nullptr) return;
            auto callback = workspace->onOpenObsGuideClicked;
            owner.dismiss();
            if (callback) callback();
        };
        copy.onClick = [this]
        {
            juce::SystemClipboard::copyTextToClipboard (version);
            copiedUntil = juce::Time::getMillisecondCounterHiRes() + 1500.0;
            copy.setButtonText ("Copied");
        };
        close.onClick = [this] { owner.dismiss(); };
        prepare();
    }

    int desiredHeight() const { return ui (plugin ? 220 : 350); }

    void prepare()
    {
        if (! plugin)
        {
            track.setToggleState (y2k::prefs::getBool ("showTitleTrack", true), juce::dontSendNotification);
            wizard.setEnabled (workspace != nullptr && workspace->onOnboardingWizardClicked != nullptr);
            obs.setEnabled (workspace != nullptr && workspace->onOpenObsGuideClicked != nullptr);
        }
        copiedUntil = 0.0;
        copy.setButtonText ("Copy");
        language.syncFromCurrentLanguage();
        refreshLabels();
        syncReadouts();
    }

    void updateToggle()
    {
        track.setButtonText (track.getToggleState() ? "Enabled" : "Off");
        track.setTitle (y2k::tr ("Show track in title bar") + "  " + y2k::tr (track.getButtonText()));
    }

    void refreshLabels()
    {
        generation = y2k::i18n::getGeneration();
        appearance = PinkXP::getAppearanceGeneration();
        language.setTitle (y2k::tr ("Language"));
        cap.setTitle (y2k::tr ("Frame rate cap"));
        close.setTooltip (y2k::tr ("Close"));
        close.setTitle (y2k::tr ("Close"));
        copy.setTitle (y2k::tr ("Copy version"));
        copy.setTooltip (version);
        updateToggle();
        wizard.setTitle (y2k::tr ("Quick Setup Wizard"));
        obs.setTitle (y2k::tr ("OBS guide"));
        const auto fg = PinkXP::readableInkOn (PinkXP::btnFace);
        cap.setColour (juce::ComboBox::textColourId, fg);
        cap.setColour (juce::ComboBox::arrowColourId, fg);
        cap.setColour (juce::ComboBox::backgroundColourId, PinkXP::btnFace);
        cap.setColour (juce::ComboBox::outlineColourId, PinkXP::dark);
        owner.setTitle (y2k::tr ("Settings"));
        sendLookAndFeelChange();
        repaint();
    }

    void syncReadouts()
    {
        if (workspace == nullptr) return;
        if (generation != y2k::i18n::getGeneration() || appearance != PinkXP::getAppearanceGeneration())
            refreshLabels();
        const int limit = workspace->getFpsLimit() > 0 ? workspace->getFpsLimit() : unlimited;
        if (! cap.isPopupActive() && cap.getSelectedId() != limit)
            cap.setSelectedId (limit, juce::dontSendNotification);
        const auto current = workspace->getMeasuredFpsDisplay();
        if (current != measured)
        {
            measured = current;
            repaint (readoutArea);
        }
        if (copiedUntil > 0.0 && juce::Time::getMillisecondCounterHiRes() >= copiedUntil)
        {
            copiedUntil = 0.0;
            copy.setButtonText ("Copy");
        }
    }

    void resized() override
    {
        const int pad = ui (14), width = getWidth() - 2 * pad;
        header = getLocalBounds().removeFromTop (ui (32));
        close.setBounds (PinkXP::computeTitleBarCloseButtonBounds (header, 20, 6));
        auto row = [&] (int y, int h) { return Area (pad, ui (y), width, ui (h)); };
        const int fieldW = juce::jmin (ui (152), width / 2);
        languageArea = row (43, 30);
        language.setBounds (languageArea.removeFromRight (fieldW));
        int top = 85;
        if (! plugin)
        {
            trackArea = row (94, 28);
            track.setBounds (trackArea.removeFromRight (ui (99)));
            hintArea = row (125, 33);
            top += 80;
        }
        capArea = row (top + 9, 30);
        cap.setBounds (capArea.removeFromRight (fieldW));
        readoutArea = row (top + 41, 26);
        top += 74;
        if (! plugin)
        {
            auto shortcuts = row (top + 9, 32);
            wizard.setBounds (shortcuts.removeFromLeft (juce::roundToInt (0.61f * (float) width)));
            shortcuts.removeFromLeft (ui (6));
            obs.setBounds (shortcuts);
            top += 50;
        }
        aboutArea = row (top + 6, 48);
        copy.setBounds (aboutArea.removeFromRight (ui (99)).withSizeKeepingCentre (ui (99), ui (29)));
    }

    void paint (juce::Graphics& g) override
    {
        const auto surface = PinkXP::face;
        const auto ink = PinkXP::readableInkOn (surface);
        const auto subtle = ink.interpolatedWith (surface, 0.16f);
        g.fillAll (surface);
        PinkXP::drawPinkTitleBar (g, header, y2k::tr ("Settings"), 11.0f);
        auto label = [&] (const juce::String& text, Area area, float size, bool muted = false, int lines = 1)
        {
            g.setColour (muted ? subtle : ink);
            g.setFont (PinkXP::fitFontToHeight (PinkXP::captionFont (text, size), (float) area.getHeight() - 2.0f));
            g.drawFittedText (text, area.withTrimmedRight (ui (6)), juce::Justification::centredLeft, lines, 0.81f);
        };
        auto rule = [&] (int y)
        {
            g.setColour (PinkXP::skinHairlineOn (surface, 0.3f));
            g.fillRect (ui (14), y, getWidth() - 2 * ui (14), 2);
        };
        const auto languageLabel = y2k::tr ("Language");
        label (languageLabel == "Language" ? languageLabel : languageLabel + " / Language", languageArea, 10.5f);
        rule (ui (82));
        if (! plugin)
        {
            label (y2k::tr ("Show track in title bar"), trackArea, 10.5f, false, 2);
            label (y2k::tr ("Turn off to hide the song and playback button."), hintArea, 9.0f, true, 2);
            rule (ui (162));
        }
        label (y2k::tr ("Frame rate cap"), capArea, 10.5f);
        label (y2k::tr ("Real frame rate") + "   " + measured, readoutArea, 9.5f, true);
        rule (readoutArea.getBottom() + ui (5));
        label (y2k::tr ("About"), aboutArea.withHeight (ui (20)), 9.5f);
        label (version, aboutArea.withTrimmedTop (ui (19)), 9.0f, true, 2);
    }

    bool menuActive() const { return language.isPopupActive() || cap.isPopupActive(); }

    GlobalSettings& owner;
    juce::Component::SafePointer<ModuleWorkspace> workspace;
    const bool plugin;
    const juce::String version;
    y2k::ui::LanguageDropdownBox language;
    juce::ComboBox cap;
    TrackSwitch track;
    juce::TextButton wizard { "Quick Setup Wizard" }, obs { "OBS guide" }, copy { "Copy" };
    PinkXP::TitleBarCloseButton close;
    juce::String measured;
    Area header, languageArea, trackArea, hintArea, capArea, readoutArea, aboutArea;
    double copiedUntil = 0.0;
    juce::uint32 generation = 0, appearance = 0;
};

GlobalSettings::GlobalSettings (ModuleWorkspace& ws, bool plugin, juce::String version)
    : form_ (std::make_unique<Form> (*this, ws, plugin, std::move (version)))
{
    setComponentID ("global-settings");
    setLookAndFeel (&getPinkXPLookAndFeel());
    setOpaque (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    viewport_.setViewedComponent (form_.get(), false);
    viewport_.setScrollBarsShown (true, false);
    viewport_.setScrollBarThickness (ui (10));
    addAndMakeVisible (viewport_);
    setSize (ui (408), form_->desiredHeight() + 4);
}

GlobalSettings::~GlobalSettings()
{
    hidePanel (false);
    viewport_.setViewedComponent (nullptr, false);
    setLookAndFeel (nullptr);
}

void GlobalSettings::showAt (juce::Component& anchor)
{
    if (isVisible()) { dismiss(); return; }
    if (form_->workspace == nullptr) return;
    anchor_ = &anchor;
    form_->prepare();
    auto ref = anchor.getScreenBounds();
    const auto monitor = guard::resolveAnchor (&anchor, ref);
    const int width = ui (408), height = form_->desiredHeight() + 4, gap = ui (5);
    const auto work = monitor.logicalWorkArea;
    int y = ref.getBottom() + gap;
    if (y + height > work.getBottom() && ref.getY() - height - gap >= work.getY())
        y = ref.getY() - height - gap;
    const auto placement = guard::placeTopLevelWindowRectOnSingleMonitor (
        *this, { ref.getRight() - width, y, width, height }, ref, &anchor, 5);
    viewport_.setViewPosition (0, 0);
    setAlwaysOnTop (anchor.getTopLevelComponent()->isAlwaysOnTop());
    addToDesktop (juce::ComponentPeer::windowIsTemporary);
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1) peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    guard::finalizeTopLevelPopupPlacement (*this, placement, true, 5);
    juce::Desktop::getInstance().addGlobalMouseListener (this);
    listening_ = true;
    lostFocusAt_ = 0.0;
    toFront (true);
    form_->language.grabKeyboardFocus();
    startTimerHz (5);
}

bool GlobalSettings::dismiss()
{
    return hidePanel (true);
}

bool GlobalSettings::hidePanel (bool returnFocus)
{
    if (! listening_ && ! isVisible() && ! isOnDesktop()) return false;
    stopTimer();
    if (listening_) juce::Desktop::getInstance().removeGlobalMouseListener (this);
    listening_ = false;
    form_->language.hidePopup();
    form_->cap.hidePopup();
    setVisible (false);
    removeFromDesktop();
    auto anchor = anchor_;
    anchor_ = nullptr;
    if (returnFocus && anchor != nullptr && anchor->isShowing() && anchor->isEnabled())
        anchor->grabKeyboardFocus();
    return true;
}

void GlobalSettings::paint (juce::Graphics& g)
{
    g.fillAll (PinkXP::face);
    g.setColour (PinkXP::dark);
    g.drawRect (getLocalBounds(), 2);
}

void GlobalSettings::resized()
{
    viewport_.setBounds (getLocalBounds().reduced (2));
    const int h = form_->desiredHeight();
    const int scroll = h > viewport_.getHeight() ? viewport_.getScrollBarThickness() : 0;
    form_->setSize (juce::jmax (1, viewport_.getWidth() - scroll), h);
}

void GlobalSettings::mouseDown (const juce::MouseEvent& e)
{
    if (! listening_ || form_->menuActive() || e.eventComponent == this
        || isParentOf (e.eventComponent) || getScreenBounds().contains (e.getScreenPosition())) return;
    if (anchor_ != nullptr && anchor_->getScreenBounds().contains (e.getScreenPosition())) return;
    hidePanel (false);
}

bool GlobalSettings::keyPressed (const juce::KeyPress& key)
{
    if (key.isKeyCode (juce::KeyPress::escapeKey)) return dismiss();
    if (key.isKeyCode (juce::KeyPress::spaceKey))
        if (auto* b = dynamic_cast<juce::Button*> (juce::Component::getCurrentlyFocusedComponent()))
            if (isParentOf (b) && b->isEnabled()) { b->triggerClick(); return true; }
    return false;
}

void GlobalSettings::focusOfChildComponentChanged (FocusChangeType)
{
    if (! listening_) return;
    lostFocusAt_ = hasKeyboardFocus (true) ? 0.0 : juce::Time::getMillisecondCounterHiRes();
}

void GlobalSettings::timerCallback()
{
    if (anchor_ == nullptr || form_->workspace == nullptr || ! anchor_->getTopLevelComponent()->isShowing())
    {
        hidePanel (false);
        return;
    }
    if (form_->menuActive() || hasKeyboardFocus (true)) lostFocusAt_ = 0.0;
    else if (lostFocusAt_ > 0.0 && juce::Time::getMillisecondCounterHiRes() - lostFocusAt_ > 240.0)
    {
        hidePanel (false);
        return;
    }
    form_->syncReadouts();
}
