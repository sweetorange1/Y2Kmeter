#include "source/ui/GlobalSettings.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/PopupChrome.h"
#include "source/ui/LanguageDropdownBox.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/Paper.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/UiPrefs.h"

namespace
{
    using PinkXP::ui;
    using Area = juce::Rectangle<int>;
    namespace guard = y2k::ui::popup_guard;

    // ComboBox IDs must be positive. Zero is the existing unlimited cap.
    constexpr int unlimited = 1;
    constexpr int panelWidth = 436;

    // Keep the current skin's control edges and an explicit check, so that the
    // state remains legible with a monochrome or custom user palette as well.
    class SettingsSwitch final : public juce::Button
    {
    public:
        SettingsSwitch() : juce::Button ("")
        {
            setClickingTogglesState (true);
            getProperties().set ("y2k.dialogButton", true);
        }

        void setValue (bool value)
        {
            setToggleState (value, juce::dontSendNotification);
            setButtonText (value ? "Enabled" : "Off");
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const bool on = getToggleState();
            getLookAndFeel().drawButtonBackground (g, *this, PinkXP::btnFace, over || hasKeyboardFocus (false), down);
            const auto fill = PinkXP::Paper::enabled() ? (on ? PinkXP::sel : PinkXP::Paper::paper())
                                                      : (on || down ? PinkXP::pink100 : PinkXP::btnFace);
            g.setColour (PinkXP::Desktop::enabled() ? PinkXP::Desktop::bodyInk() : PinkXP::readableInkOn (fill));
            auto bounds = getLocalBounds().reduced (ui (8), 2);
            if (down) bounds.translate (1, 1);
            const auto p = bounds.removeFromLeft (ui (17)).getCentre().toFloat();
            const auto unit = (float) ui (5);
            if (PinkXP::Millennium::enabled())
            {
                juce::Graphics::ScopedSaveState state (g);
                const auto sz = ui (12);
                const auto mark = Area (0, 0, sz, sz).withCentre (p.roundToInt());
                PinkXP::Millennium::drawGlyph (g, mark, on ? PinkXP::Millennium::Glyph::tick
                                                           : PinkXP::Millennium::Glyph::minimise,
                                               PinkXP::readableInkOn (fill), y2k::ui::devicePanel::detail (fill));
            }
            else if (on)
            {
                g.drawLine (p.x - unit, p.y, p.x - 0.25f * unit, p.y + 0.75f * unit, 2.0f);
                g.drawLine (p.x - 0.4f * unit, p.y + 0.75f * unit, p.x + unit, p.y - unit, 2.0f);
            }
            else
                g.drawLine (p.x - unit, p.y, p.x + unit, p.y, 2.0f);
            const auto text = y2k::tr (getButtonText());
            g.setFont (PinkXP::captionFont (text, 11.0f));
            g.drawFittedText (text, bounds, juce::Justification::centred, 1, 0.72f);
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
        init (cap, "settings-fps", 3);
        if (! plugin)
        {
            init (track, "settings-track", 2);
            init (power, "settings-power", 4);
            init (closeAction, "settings-close-action", 5);
            init (petClose, "settings-pet-close", 6);
            init (minimize, "settings-minimize-tray", 7);
            init (autostart, "settings-autostart", 8);
            init (startupWindow, "settings-startup-window", 9);
            init (steamStartup, "settings-steam-startup", 10);
            init (wizard, "settings-wizard", 11);
            init (obs, "settings-obs", 12);
            setOptions ({});
        }
        init (website, "settings-website", 13);
        init (close, "settings-close", 14);

        for (auto* box : boxes)
        {
            box->setScrollWheelEnabled (false);
            box->setJustificationType (juce::Justification::centredLeft);
        }
        for (auto* button : { &website, &wizard, &obs })
            button->getProperties().set ("y2k.dialogButton", true);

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
            syncReadouts();
            if (language.isShowing()) language.grabKeyboardFocus();
        };
        track.onClick = [this]
        {
            const bool visible = track.getToggleState();
            y2k::prefs::setBool ("showTitleTrack", visible);
            track.setValue (visible);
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
        website.onClick = [this]
        {
            auto callback = owner.onWebsiteRequested;
            owner.dismiss();
            if (callback) callback();
        };
        close.onClick = [this] { owner.dismiss(); };
        prepare();
    }

    void setOptions (DesktopOptions next)
    {
        options = std::move (next);
        bindChoice (closeAction, options.close);
        bindChoice (petClose, options.closeWithPet);
        bindChoice (startupWindow, options.startInTray);
        bindChoice (steamStartup, options.viaSteam);
        bindSwitch (minimize, options.minimizeToTray);
        bindSwitch (power, options.powerSaving);
        bindSwitch (autostart, options.autostart);
        syncOptions();
    }

    template <typename T>
    void bindChoice (juce::ComboBox& box, Preference<T>& pref)
    {
        box.setVisible (pref.available());
        box.onChange = [this, &box, &pref]
        {
            // Each list follows its policy enum's declaration order, starting at zero.
            const int index = box.getSelectedItemIndex();
            if (! pref.available() || index < 0) return;
            const auto requested = static_cast<T> (index);
            if (pref.read() != requested) pref.write (requested);
            if (&box == &steamStartup) showStartupResult (pref.read() == requested);
            syncOptions();
        };
    }

    void bindSwitch (SettingsSwitch& button, Preference<bool>& pref)
    {
        button.setVisible (pref.available());
        button.onClick = [this, &button, &pref]
        {
            if (! pref.available()) return;
            const bool requested = button.getToggleState();
            if (pref.read() != requested) pref.write (requested);
            if (&button == &autostart) showStartupResult (pref.read() == requested);
            syncOptions();
        };
    }

    void showStartupResult (bool ok)
    {
        errorUntil = ok ? 0.0 : juce::Time::getMillisecondCounterHiRes() + 4000.0;
        repaint();
    }

    void syncOptions()
    {
        if (plugin) return;
        auto syncChoice = [] (juce::ComboBox& box, const auto& pref)
        {
            if (! pref.available() || box.isPopupActive()) return;
            const int index = static_cast<int> (pref.read());
            if (box.getSelectedItemIndex() != index)
                box.setSelectedItemIndex (index, juce::dontSendNotification);
        };
        syncChoice (closeAction, options.close);
        syncChoice (petClose, options.closeWithPet);
        syncChoice (startupWindow, options.startInTray);
        syncChoice (steamStartup, options.viaSteam);
        if (options.minimizeToTray.available()) minimize.setValue (options.minimizeToTray.read());
        if (options.powerSaving.available()) power.setValue (options.powerSaving.read());
        if (options.autostart.available()) autostart.setValue (options.autostart.read());
    }

    void prepare()
    {
        if (! plugin)
        {
            track.setValue (y2k::prefs::getBool ("showTitleTrack", true));
            wizard.setEnabled (workspace != nullptr && workspace->onOnboardingWizardClicked != nullptr);
            obs.setEnabled (workspace != nullptr && workspace->onOpenObsGuideClicked != nullptr);
        }
        errorUntil = 0.0;
        language.syncFromCurrentLanguage();
        refreshLabels();
        syncReadouts();
    }

    void refreshLabels()
    {
        generation = y2k::i18n::getGeneration();
        appearance = PinkXP::getAppearanceGeneration();
        language.setTitle (y2k::tr ("Language"));
        cap.setTitle (y2k::tr ("Frame rate cap"));
        close.setTooltip (y2k::tr ("Close"));
        close.setTitle (y2k::tr ("Close"));
        website.setTitle (y2k::tr ("Author website"));
        website.setTooltip ("https://iisaacbeats.cn");
        track.setTitle (y2k::tr ("Show track in title bar"));
        track.setTooltip (y2k::tr ("Turn off to hide the song and playback button."));
        wizard.setTitle (y2k::tr ("Quick Setup Wizard"));
        obs.setTitle (y2k::tr ("OBS guide"));
        power.setTitle (y2k::tr ("Smart power saving"));
        power.setTooltip (y2k::tr ("Smart Power Save (Game Freeze / Eco)"));
        closeAction.setTitle (y2k::tr ("Close Button"));
        petClose.setTitle (y2k::tr ("When VirtuPet Is On Desktop"));
        minimize.setTitle (y2k::tr ("Minimize to Tray"));
        autostart.setTitle (y2k::tr ("Start at Login"));
        startupWindow.setTitle (y2k::tr ("Startup window"));
        steamStartup.setTitle (y2k::tr ("Steam startup"));
        steamStartup.setTooltip (y2k::tr ("Steam: Silent Resident (Recommended)") + "\n"
                               + y2k::tr ("Steam: Launch via Steam (Track Playtime & Achievements)"));

        auto choices = [] (juce::ComboBox& box, std::initializer_list<const char*> labels)
        {
            box.clear (juce::dontSendNotification);
            int id = 0;
            for (auto* text : labels) box.addItem (y2k::tr (text), ++id);
        };
        choices (closeAction, { "Ask Every Time", "Hide to System Tray", "Quit Completely" });
        choices (petClose, { "Ask Every Time", "Keep Pet on Desktop", "Hide Both to Tray", "Quit All (With Pet)" });
        choices (startupWindow, { "Restore desktop layout", "Start in tray" });
        choices (steamStartup, { "Run independently", "Launch via Steam" });
        cap.clear (juce::dontSendNotification);
        for (int fps : { 30, 60, 120 }) cap.addItem (juce::String (fps) + " FPS", fps);
        cap.addItem (y2k::tr ("no limit"), unlimited);
        const auto fg = PinkXP::readableInkOn (PinkXP::btnFace);
        for (auto* box : boxes)
        {
            box->setColour (juce::ComboBox::textColourId, fg);
            box->setColour (juce::ComboBox::arrowColourId, fg);
            box->setColour (juce::ComboBox::backgroundColourId, PinkXP::btnFace);
            box->setColour (juce::ComboBox::outlineColourId, PinkXP::dark);
        }
        owner.setTitle (y2k::tr ("Settings"));
        sendLookAndFeelChange();
        repaint();
    }

    void syncReadouts()
    {
        if (workspace == nullptr) return;
        if (generation != y2k::i18n::getGeneration() || appearance != PinkXP::getAppearanceGeneration())
            refreshLabels();
        syncOptions();
        const int limit = workspace->getFpsLimit() > 0 ? workspace->getFpsLimit() : unlimited;
        if (! cap.isPopupActive() && cap.getSelectedId() != limit)
            cap.setSelectedId (limit, juce::dontSendNotification);
        const auto current = workspace->getMeasuredFpsDisplay();
        if (current != measured)
        {
            measured = current;
            repaint (readoutArea);
        }
        if (errorUntil > 0.0 && juce::Time::getMillisecondCounterHiRes() >= errorUntil)
        {
            errorUntil = 0.0;
            repaint();
        }
    }

    int desiredHeight() { return layout (false); }
    void resized() override { layout (true); }

    // Measuring and laying out the form use the same optional rows. Missing
    // platform capabilities leave no empty headings, gaps, or disabled buttons.
    int layout (bool place)
    {
        const int pad = ui (14), width = juce::jmax (1, getWidth() - 2 * pad);
        const int fieldW = juce::jmin (ui (215), width * 55 / 100);
        if (place)
        {
            header = y2k::ui::popup::layoutTitle (getLocalBounds(), close);
            rules.clear();
        }
        int y = PinkXP::meterTitleHeight() + ui (8);
        auto gap = [&]
        {
            if (place) rules.push_back (y + ui (4));
            y += ui (9);
        };
        auto row = [&] (juce::Component& c, int h = 35, int w = 0)
        {
            if (! c.isVisible()) return;
            if (place)
            {
                const int field = w == 0 ? fieldW : juce::jmin (fieldW, ui (w));
                c.setBounds (pad + width - field, y + (ui (h) - ui (28)) / 2, field, ui (28));
            }
            y += ui (h);
        };
        row (language);
        row (track, 35, 120);
        gap();
        row (cap, 42);
        if (place) readoutArea = Area (pad, y - ui (21), width - fieldW - ui (8), ui (18));
        row (power, 35, 120);
        if (closeAction.isVisible() || petClose.isVisible() || minimize.isVisible()) gap();
        row (closeAction);
        row (petClose);
        row (minimize, 35, 120);
        if (autostart.isVisible() || startupWindow.isVisible() || steamStartup.isVisible()) gap();
        row (autostart, 35, 120);
        row (startupWindow);
        row (steamStartup);
        gap();
        if (! plugin)
        {
            if (place)
            {
                auto shortcuts = Area (pad, y + ui (4), width, ui (29));
                wizard.setBounds (shortcuts.removeFromLeft (width * 60 / 100));
                obs.setBounds (shortcuts.withTrimmedLeft (ui (8)));
            }
            y += ui (37);
        }
        row (website, 40, 158);
        return y + ui (7);
    }

    void paint (juce::Graphics& g) override
    {
        const auto surface = PinkXP::face;
        const auto ink = PinkXP::readableInkOn (surface);
        const auto subtle = ink.interpolatedWith (surface, 0.16f);
        if (! PinkXP::Liquid::enabled()) g.fillAll (surface);
        y2k::ui::popup::drawTitle (g, header, y2k::tr ("Settings"));
        g.setColour (PinkXP::skinHairlineOn (surface, 0.32f));
        for (int y : rules)
            if (PinkXP::Millennium::enabled())
                y2k::ui::devicePanel::rule (g, {ui (14), y - 2, getWidth() - 2 * ui (14), 5}, surface);
            else
                g.fillRect (ui (14), y, getWidth() - 2 * ui (14), 1);

        auto label = [&] (const juce::String& text, Area area, float size = 10.5f, bool muted = false, int lines = 2)
        {
            g.setColour (muted ? subtle : ink);
            g.setFont (PinkXP::fitFontToHeight (PinkXP::captionFont (text, size), (float) area.getHeight() - 2.0f));
            g.drawFittedText (text, area, juce::Justification::centredLeft, lines, 0.72f);
        };
        auto left = [] (const juce::Component& c)
        {
            return Area (ui (14), c.getY(), c.getX() - ui (22), c.getHeight());
        };
        const auto lang = language.getTitle();
        label (lang == "Language" ? lang : lang + " / Language", left (language));
        label (cap.getTitle(), readoutArea.translated (0, -ui (18)), 10.5f, false, 1);
        label (y2k::tr ("Real frame rate") + "   " + measured, readoutArea, 9.5f, true, 1);
        auto preference = [&] (const juce::Component& c)
        {
            if (c.isVisible()) label (c.getTitle(), left (c));
        };
        preference (track);
        preference (power);
        preference (closeAction);
        preference (petClose);
        preference (minimize);
        if (errorUntil > 0.0)
            label (y2k::tr ("Could not change launch at login"), left (autostart), 10.0f);
        else
            preference (autostart);
        preference (startupWindow);
        preference (steamStartup);
        label (version, left (website), 9.5f, true);
    }

    bool menuActive() const
    {
        if (language.isPopupActive()) return true;
        for (auto* box : boxes)
            if (box->isPopupActive()) return true;
        return false;
    }

    void closeMenus()
    {
        language.hidePopup();
        for (auto* box : boxes) box->hidePopup();
    }

    GlobalSettings& owner;
    juce::Component::SafePointer<ModuleWorkspace> workspace;
    const bool plugin;
    const juce::String version;
    DesktopOptions options;
    y2k::ui::LanguageDropdownBox language;
    juce::ComboBox cap, closeAction, petClose, startupWindow, steamStartup;
    juce::ComboBox* const boxes[5] { &cap, &closeAction, &petClose, &startupWindow, &steamStartup };
    SettingsSwitch track, power, minimize, autostart;
    juce::TextButton wizard { "Quick Setup Wizard" }, obs { "OBS guide" }, website { "Author website" };
    PinkXP::TitleBarCloseButton close;
    juce::String measured;
    Area header, readoutArea;
    std::vector<int> rules;
    double errorUntil = 0.0;
    juce::uint32 generation = 0, appearance = 0;
};

void GlobalSettings::setDesktopOptions (DesktopOptions options)
{
    if (form_->plugin) return;
    form_->setOptions (std::move (options));
    setSize (ui (panelWidth), form_->desiredHeight() + 4);
    form_->resized();
    form_->repaint();
}

GlobalSettings::GlobalSettings (ModuleWorkspace& ws, bool plugin, juce::String version)
    : form_ (std::make_unique<Form> (*this, ws, plugin, std::move (version)))
{
    setComponentID ("global-settings");
    setLookAndFeel (&getPinkXPLookAndFeel());
    setOpaque (false);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    viewport_.setCachedComponentImage (new y2k::ui::popup::ViewportClip (viewport_));
    viewport_.setViewedComponent (form_.get(), false);
    viewport_.setScrollBarsShown (true, false);
    viewport_.setScrollBarThickness (ui (10));
    addAndMakeVisible (viewport_);
    setSize (ui (panelWidth), form_->desiredHeight() + 4);
}

GlobalSettings::~GlobalSettings()
{
    hidePanel (false);
    viewport_.setCachedComponentImage (nullptr);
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
    const int width = ui (panelWidth), height = form_->desiredHeight() + 4, gap = ui (5);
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
    form_->closeMenus();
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
    y2k::ui::popup::drawFrame (g, getLocalBounds());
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
