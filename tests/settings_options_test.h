#pragma once

#include "source/ui/GlobalSettings.h"
#include "source/ui/ModuleWorkspace.h"

namespace
{
    void check (bool, const juce::String&);

    // Drive the real panel against an in-memory tray. Never register a real
    // login item, launch the site, or touch a running application in this test.
    void checkSystemSettings (GlobalSettings& panel)
    {
        using Close = y2k::standalone::CloseActionPref;
        using Pet = y2k::standalone::CloseWithPetPref;
        struct Tray
        {
            Close close = y2k::standalone::CloseActionPref::minimizeToTray;
            Pet pet = y2k::standalone::CloseWithPetPref::keepPet;
            bool minimize = true, power = true, login = false, tray = false, steam = false;
            bool denyLogin = false;
            int changes = 0, visits = 0;
        };
        auto tray = std::make_shared<Tray>();
        GlobalSettings::DesktopOptions prefs;
        prefs.close = { [tray] { return tray->close; }, [tray] (Close action) { tray->close = action; ++tray->changes; } };
        prefs.closeWithPet = { [tray] { return tray->pet; }, [tray] (Pet action) { tray->pet = action; ++tray->changes; } };
        auto toggle = [tray] (bool Tray::*member) -> GlobalSettings::Preference<bool>
        {
            return { [tray, member] { return (*tray).*member; },
                     [tray, member] (bool on)
                     {
                         if ((member == &Tray::login || member == &Tray::steam) && tray->denyLogin) return;
                         (*tray).*member = on;
                         ++tray->changes;
                     } };
        };
        prefs.minimizeToTray = toggle (&Tray::minimize);
        prefs.powerSaving = toggle (&Tray::power);
        prefs.autostart = toggle (&Tray::login);
        prefs.startInTray = toggle (&Tray::tray);
        prefs.viaSteam = toggle (&Tray::steam);
        panel.setDesktopOptions (prefs);

        auto find = [] (GlobalSettings& target, const char* id) -> juce::Component*
        {
            for (auto* child : target.getChildren())
                if (auto* view = dynamic_cast<juce::Viewport*> (child))
                    if (auto* form = view->getViewedComponent())
                        return form->findChildWithID (id);
            return nullptr;
        };
        auto button = [&] (const char* id) { return dynamic_cast<juce::Button*> (find (panel, id)); };
        auto combo = [&] (const char* id) { return dynamic_cast<juce::ComboBox*> (find (panel, id)); };
        auto* close = combo ("settings-close-action");
        auto* pet = combo ("settings-pet-close");
        auto* minimize = button ("settings-minimize-tray");
        auto* power = button ("settings-power");
        auto* login = button ("settings-autostart");
        auto* window = combo ("settings-startup-window");
        auto* steam = combo ("settings-steam-startup");
        auto* site = button ("settings-website");
        const bool ready = close && pet && minimize && power && login && window && steam && site;
        check (ready && ! find (panel, "settings-version"), "Settings expose system actions and replace Copy");
        if (! ready) return;
        check (close->getSelectedId() == 2 && pet->getSelectedId() == 2 && minimize->getToggleState()
               && power->getToggleState() && ! login->getToggleState() && window->getSelectedId() == 1
               && steam->getSelectedId() == 1 && tray->changes == 0, "Settings read tray values without writes");

        auto press = [] (juce::Button* b)
        {
            b->setToggleState (! b->getToggleState(), juce::dontSendNotification);
            b->onClick();
        };
        close->setSelectedId (3, juce::sendNotificationSync);
        pet->setSelectedId (3, juce::sendNotificationSync);
        press (power);
        press (minimize);
        check (tray->close == Close::exit && tray->pet == Pet::stashBothToTray && ! tray->power
               && ! tray->minimize && tray->changes == 4, "Close, pet, minimize and power are independent");
        window->setSelectedId (2, juce::sendNotificationSync);
        steam->setSelectedId (2, juce::sendNotificationSync);
        check (tray->tray && tray->steam && ! tray->login, "Configuring startup modes never enables login");
        tray->denyLogin = true;
        steam->setSelectedId (1, juce::sendNotificationSync);
        check (tray->steam && steam->getSelectedId() == 2, "Denied login mode retains the old Steam setting");
        press (login);
        check (! tray->login && ! login->getToggleState(), "Failed OS autostart writes restore actual state");
        tray->denyLogin = false;
        press (login);
        check (tray->login && login->getToggleState() && tray->changes == 7, "Autostart accepted once");

        panel.onWebsiteRequested = [tray] { ++tray->visits; };
        site->onClick();
        check (tray->visits == 1, "Website opens through editor callback");

        // Simulate external tray changes and a build without Steam startup.
        tray->close = Close::ask;
        tray->pet = Pet::ask;
        tray->power = true;
        tray->tray = tray->steam = false;
        auto local = prefs;
        local.viaSteam = {};
        panel.setDesktopOptions (local);
        check (! steam->isVisible() && close->getSelectedId() == 1 && pet->getSelectedId() == 1
               && power->getToggleState() && tray->changes == 7, "Tray changes refresh without feedback or Steam rows");
        panel.setDesktopOptions (prefs);
        check (steam->isVisible() && steam->getSelectedId() == 1 && tray->changes == 7,
               "Steam startup row follows backend availability");

        ModuleWorkspace hosted;
        GlobalSettings plugin (hosted, true, "vTest");
        plugin.setDesktopOptions (prefs);
        check (! find (plugin, "settings-close-action") && ! find (plugin, "settings-power")
               && ! find (plugin, "settings-autostart") && ! find (plugin, "settings-steam-startup")
               && find (plugin, "settings-website"), "Hosted editors ignore desktop settings bindings");
    }
}
